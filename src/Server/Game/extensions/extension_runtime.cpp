#include "extension_runtime.h"
#include <algorithm>
#include <set>
#include <stdexcept>
#include <utility>

// Standalone core: the host supplies the world handle and registers its factories.
CExtensionRuntime::~CExtensionRuntime() { ShutDown(); }

struct CExtensionRuntime::CDispatchGuard
{
    CExtensionRuntime& runtime;
    explicit CDispatchGuard(CExtensionRuntime& owner) : runtime(owner) { ++runtime.m_dispatch_depth; }
    ~CDispatchGuard() { if (--runtime.m_dispatch_depth == 0) runtime.ApplyDeferredTopology(); }
};

void CExtensionRuntime::ApplyDeferredTopology() noexcept
{
    if (m_pending_shutdown)
    { m_pending_shutdown = false; m_pending_detaches.clear(); ShutDown(); return; }
    auto pending = std::move(m_pending_detaches);
    m_pending_detaches.clear();
    for (auto world : pending) DetachWorld(world);
}

bool CExtensionRuntime::RegisterFactory(const SExtensionDescriptor& descriptor, TFactory factory, std::string& error)
{
    error.clear();
    if (m_context || descriptor.key.empty() || !descriptor.state_version || !factory ||
        (descriptor.scope != EExtensionScope::Server && descriptor.scope != EExtensionScope::World) ||
        std::any_of(m_factories.begin(), m_factories.end(), [&](const auto& item) { return item.key == descriptor.key; }))
    { error = "Invalid, duplicate or late extension registration"; return false; }
    SFactory entry{std::string(descriptor.key), descriptor.scope, std::move(factory), descriptor.state_version, {}, descriptor.required_state};
    for (auto dependency : descriptor.dependencies)
    {
        if (dependency.empty() || std::find(entry.dependencies.begin(), entry.dependencies.end(), dependency) != entry.dependencies.end())
        { error = "Empty or duplicate extension dependency"; return false; }
        entry.dependencies.emplace_back(dependency);
    }
    m_factories.push_back(std::move(entry));
    return true;
}

bool CExtensionRuntime::MatchesFactory(const SFactory& factory, const CExtension& extension) const
{
    const auto& actual = extension.Descriptor();
    return actual.key == factory.key && actual.scope == factory.scope && actual.state_version == factory.version &&
        actual.required_state == factory.required_state &&
        std::equal(factory.dependencies.begin(), factory.dependencies.end(), actual.dependencies.begin(), actual.dependencies.end());
}

bool CExtensionRuntime::OrderFactories(std::string& error)
{
    std::vector<size_t> order;
    std::vector<unsigned char> visited(m_factories.size(), 0);
    std::function<bool(size_t)> visit = [&](size_t index) {
        if (visited[index] == 2) return true;
        if (visited[index] == 1) { error = "Extension dependency cycle at " + m_factories[index].key; return false; }
        visited[index] = 1;
        const auto& factory = m_factories[index];
        for (const auto& key : factory.dependencies)
        {
            const auto dependency = std::find_if(m_factories.begin(), m_factories.end(), [&](const auto& item) { return item.key == key; });
            if (dependency == m_factories.end()) { error = "Unknown extension dependency: " + key; return false; }
            if (factory.scope == EExtensionScope::Server && dependency->scope == EExtensionScope::World)
            { error = "Global extension cannot depend on a world instance: " + key; return false; }
            if (!visit(static_cast<size_t>(dependency - m_factories.begin()))) return false;
        }
        visited[index] = 2; order.push_back(index); return true;
    };
    for (size_t i = 0; i < m_factories.size(); ++i) if (!visit(i)) return false;
    std::vector<SFactory> sorted; sorted.reserve(order.size());
    for (auto index : order) sorted.push_back(std::move(m_factories[index]));
    m_factories = std::move(sorted);
    return true;
}

bool CExtensionRuntime::Attach(SScope& scope, std::unique_ptr<CExtension> extension, std::string& error)
{
    const auto& descriptor = extension->Descriptor();
    if (descriptor.scope != (scope.world.generation ? EExtensionScope::World : EExtensionScope::Server))
    { error = "Extension scope mismatch"; return false; }
    for (const auto& existing : scope.instances)
        if (existing->Descriptor().key == descriptor.key) { error = "Duplicate extension key"; return false; }
    if (const auto* feature = dynamic_cast<const IClientFeatureExtension*>(extension.get()))
    {
        std::set<std::string_view> keys;
        for (const auto key : feature->FeatureKeys()) {
            if (key.empty() || key.size() > 64 || !keys.insert(key).second) { error = "Invalid feature key"; return false; }
            const auto duplicate = [&](const auto& values) {
                return std::any_of(values.begin(), values.end(), [&](const auto* item) {
                    const auto* other = dynamic_cast<const IClientFeatureExtension*>(item);
                    return other && std::find(other->FeatureKeys().begin(), other->FeatureKeys().end(), key) != other->FeatureKeys().end();
                });
            };
            if (duplicate(scope.view) || duplicate(m_globals.view)) { error = "Duplicate client feature key"; return false; }
        }
    }
    for (auto dependency : descriptor.dependencies)
    {
        const auto has = [&](const SScope& owner) {
            return std::any_of(owner.instances.begin(), owner.instances.end(), [&](const auto& value) {
                return value->Descriptor().key == dependency;
            }) || std::any_of(owner.view.begin(), owner.view.end(), [&](const auto* value) { return value->Descriptor().key == dependency; });
        };
        if (!has(scope) && !has(m_globals)) { error = "Missing extension dependency: " + std::string(dependency); return false; }
    }
    auto* commands = dynamic_cast<IPlayerCommandExtension*>(extension.get());
    if (commands) for (auto name : commands->Commands())
        if (scope.commands.contains(std::string(name)) ||
            (&scope != &m_globals && m_globals.commands.contains(std::string(name))))
        { error = "Duplicate extension command: " + std::string(name); return false; }
    try
    {
        if (!extension->OnAttach(*m_context, error)) { extension->OnDetach(); return false; }
    }
    catch (...) { extension->OnDetach(); throw; }
    if (commands) for (auto name : commands->Commands()) scope.commands.emplace(name, commands);
    scope.instances.push_back(std::move(extension));
    return true;
}
void CExtensionRuntime::Detach(SScope& scope) noexcept
{
    scope.view.clear();
    scope.commands.clear();
    for (auto it = scope.instances.rbegin(); it != scope.instances.rend(); ++it) if (*it) (*it)->OnDetach();
    scope.instances.clear();
}
bool CExtensionRuntime::Init(IPlayerDirectory& players, IChatDelivery& delivery, IPartyDelivery& parties, std::string& error)
{
    error.clear();
    if (m_context) { error = "Extensions already initialized"; return false; }
    if (!OrderFactories(error)) return false;
    CDispatchGuard guard(*this);
    m_context = std::make_unique<CExtensionContext>(CExtensionContext{players, delivery, parties, nullptr, this});
    try
    {
        for (const auto& factory : m_factories)
        {
            if (factory.scope != EExtensionScope::Server) continue;
            auto extension = factory.create({}, {});
            if (!extension || !MatchesFactory(factory, *extension) || !Attach(m_globals, std::move(extension), error))
            { if (error.empty()) error = "Invalid global extension factory"; ShutDown(); return false; }
            m_globals.view.push_back(m_globals.instances.back().get());
            m_context->chat = Globals().Find<IChatService>();
        }
    }
    catch (const std::exception& exception) { error = exception.what(); ShutDown(); return false; }
    catch (...) { error = "Extension initialization failed"; ShutDown(); return false; }
    if (m_pending_shutdown) { error = "Extension initialization was cancelled"; return false; }
    return true;
}
void CExtensionRuntime::ShutDown() noexcept
{
    if (m_dispatch_depth) { m_pending_shutdown = true; return; }
    CDispatchGuard guard(*this);
    for (auto& [id, scope] : m_worlds) Detach(scope);
    m_worlds.clear(); Detach(m_globals); m_context.reset();
}
void CExtensionRuntime::Tick(float dt)
{
    if (m_dispatch_depth) throw std::logic_error("Cannot recursively tick extension runtime");
    CDispatchGuard guard(*this);
    for (const auto& extension : m_globals.instances)
        if (auto* tick = dynamic_cast<ITickExtension*>(extension.get())) tick->Tick(dt);
    for (const auto& [id, scope] : m_worlds)
        for (const auto& extension : scope.instances)
            if (auto* tick = dynamic_cast<ITickExtension*>(extension.get())) tick->Tick(dt);
    RefreshAllWorlds();
}
CExtensionView CExtensionRuntime::AttachWorld(SWorldHandle handle, const SWorldExtensionConfig& config)
{
    if (m_dispatch_depth) throw std::logic_error("Extension topology changes require a dispatch boundary");
    CDispatchGuard guard(*this);
    if (!m_context) throw std::logic_error("Attach world before extension runtime initialization");
    if (!handle.generation) throw std::invalid_argument("World generation must be nonzero");
    auto found = m_worlds.find(handle.id);
    std::vector<std::unique_ptr<CExtension>> desired;
    for (const auto& factory : m_factories)
        if (factory.scope == EExtensionScope::World)
        {
            auto extension = factory.create(handle, config);
            if (extension && !MatchesFactory(factory, *extension)) throw std::logic_error("World extension factory descriptor mismatch");
            if (extension) desired.push_back(std::move(extension));
        }
    const bool same_instances = found != m_worlds.end() && found->second.instances.size() == desired.size() &&
        std::equal(desired.begin(), desired.end(), found->second.instances.begin(), [](const auto& a, const auto& b) {
            return a->Descriptor().key == b->Descriptor().key;
        });
    if (found != m_worlds.end() && found->second.world == handle && same_instances)
    {
        found->second.config = config;
        return {this, handle};
    }
    SScope staged; staged.world = handle; staged.config = config;
    struct SDetachStaged { SScope& scope; ~SDetachStaged() { CExtensionRuntime::Detach(scope); } } cleanup{staged};
    std::string error;
    const bool reuse = found != m_worlds.end() && found->second.world == handle;
    std::vector<CExtension*> ordered;
    ordered.reserve(desired.size() + m_globals.view.size());
    // 先验证新拓扑，再暂存新增实例；保留实例的状态和命令处理器。
    for (const auto& extension : desired)
        for (auto dependency : extension->Descriptor().dependencies)
            if (std::none_of(desired.begin(), desired.end(), [&](const auto& item) { return item->Descriptor().key == dependency; }) &&
                std::none_of(m_globals.view.begin(), m_globals.view.end(), [&](const auto* item) { return item->Descriptor().key == dependency; }))
                throw std::runtime_error("Missing world extension dependency");
    if (reuse)
        for (const auto& extension : found->second.instances)
            if (std::any_of(desired.begin(), desired.end(), [&](const auto& item) { return item->Descriptor().key == extension->Descriptor().key; }))
            {
                staged.view.push_back(extension.get());
                if (auto* commands = dynamic_cast<IPlayerCommandExtension*>(extension.get()))
                    for (auto name : commands->Commands()) staged.commands.emplace(name, commands);
            }
    for (auto& candidate : desired)
    {
        const auto kept = std::find_if(staged.view.begin(), staged.view.end(), [&](const auto* item) { return item->Descriptor().key == candidate->Descriptor().key; });
        if (kept != staged.view.end()) ordered.push_back(*kept);
        else
        {
            if (!Attach(staged, std::move(candidate), error)) throw std::runtime_error(error);
            auto* added = staged.instances.back().get(); staged.view.push_back(added); ordered.push_back(added);
        }
    }
    SScope replacement; replacement.world = handle; replacement.config = std::move(staged.config);
    replacement.instances.reserve(ordered.size());
    replacement.view = ordered;
    replacement.view.insert(replacement.view.end(), m_globals.view.begin(), m_globals.view.end());
    replacement.commands = std::move(staged.commands);
    if (found == m_worlds.end()) found = m_worlds.emplace(handle.id, SScope{}).first;
    for (auto* instance : ordered)
    {
        auto take = [&](auto& values) {
            const auto item = std::find_if(values.begin(), values.end(), [&](const auto& value) { return value.get() == instance; });
            if (item == values.end()) return false;
            replacement.instances.push_back(std::move(*item)); return true;
        };
        if (!take(staged.instances)) take(found->second.instances);
    }
    Detach(found->second);
    found->second = std::move(replacement);
    return {this, handle};
}
void CExtensionRuntime::DetachWorld(SWorldHandle world) noexcept
{
    if (m_dispatch_depth)
    {
        if (std::find(m_pending_detaches.begin(), m_pending_detaches.end(), world) == m_pending_detaches.end())
            m_pending_detaches.push_back(world);
        return;
    }
    CDispatchGuard guard(*this);
    const auto found = m_worlds.find(world.id);
    if (found == m_worlds.end() || found->second.world != world) return;
    Detach(found->second); m_worlds.erase(found);
}
void CExtensionRuntime::RefreshWorld(SWorldHandle world)
{
    CDispatchGuard guard(*this);
    const auto found = m_worlds.find(world.id);
    if (found == m_worlds.end() || found->second.world.generation != world.generation) return;
    for (const auto& extension : found->second.instances)
        if (auto* maintained = dynamic_cast<IMaintainedExtension*>(extension.get())) maintained->Refresh();
}
void CExtensionRuntime::RefreshAllWorlds()
{
    CDispatchGuard guard(*this);
    for (const auto& instance : m_globals.instances)
        if (auto* maintained = dynamic_cast<IMaintainedExtension*>(instance.get())) maintained->Refresh();
    for (auto& [id, scope] : m_worlds)
        for (const auto& instance : scope.instances)
            if (auto* maintained = dynamic_cast<IMaintainedExtension*>(instance.get())) maintained->Refresh();
}
std::span<CExtension* const> CExtensionRuntime::Instances(SWorldHandle world) const
{
    if (world.generation)
    {
        const auto found = m_worlds.find(world.id);
        if (found == m_worlds.end() || found->second.world != world) return {};
        return found->second.view;
    }
    return m_globals.view;
}
std::span<CExtension* const> CExtensionView::Instances() const
{
    return m_runtime ? m_runtime->Instances(m_world) : std::span<CExtension* const>{};
}
const ISquadView* CExtensionRuntime::FindSquads(SWorldHandle world) const
{
    if (!world.generation) return nullptr;
    for (const auto* instance : Instances(world))
        if (const auto* squads = dynamic_cast<const ISquadView*>(instance)) return squads;
    return nullptr;
}

IPartyService* CExtensionRuntime::Parties() const
{
    for (auto* instance : Instances({}))
        if (auto* party = dynamic_cast<IPartyService*>(instance)) return party;
    return nullptr;
}
bool CExtensionRuntime::HasClientFeature(SWorldHandle world, std::string_view key) const
{
    for (const auto* instance : Instances(world))
        if (const auto* feature = dynamic_cast<const IClientFeatureExtension*>(instance))
            if (std::find(feature->FeatureKeys().begin(), feature->FeatureKeys().end(), key) != feature->FeatureKeys().end()) return true;
    return false;
}

void CExtensionRuntime::BeginRestore()
{
    CDispatchGuard guard(*this);
    for (const auto& instance : m_globals.instances)
        if (auto* boundary = dynamic_cast<IRestoreBoundaryExtension*>(instance.get())) boundary->BeginRestore();
}
