#include "Engine/map_types.h"
#include "Server/Game/extensions/extension_runtime.h"
#include "test_framework.h"

// The fixture only needs an empty directory. No player is instantiated.
class CPlayer {};
namespace
{
struct Host final : IPlayerDirectory, IChatDelivery, IPartyDelivery
{
    std::vector<std::unique_ptr<CPlayer>> players;
    const std::vector<std::unique_ptr<CPlayer>>& GetPlayers() const override { return players; }
    CPlayer* FindPlayerById(std::uint32_t) const override { return nullptr; }
    bool DeliverChat(CPlayer&, const SChatEntry&) override { return false; }
    bool DeliverParty(CPlayer&, const SPartyState&) override { return false; }
};

constexpr std::string_view deps[]{"base"};
constexpr SExtensionDescriptor base{"base", EExtensionScope::Server, 1};
constexpr SExtensionDescriptor child{"child", EExtensionScope::Server, 1, deps};
constexpr SExtensionDescriptor local{"local", EExtensionScope::World, 1, deps};

struct Probe final : CExtension, ITickExtension, IMaintainedExtension
{
    const SExtensionDescriptor& descriptor;
    std::string& trace;
    Probe(const SExtensionDescriptor& d, std::string& t) : descriptor(d), trace(t) {}
    const SExtensionDescriptor& Descriptor() const override { return descriptor; }
    bool OnAttach(CExtensionContext&, std::string&) override { trace += descriptor.key; return true; }
    void OnDetach() noexcept override { trace += '-'; trace += descriptor.key; }
    void Tick(float) override { trace += 'T'; }
    void Refresh() override { trace += 'R'; }
};

CExtensionRuntime::TFactory Factory(const SExtensionDescriptor& d, std::string& trace)
{
    return [&d,&trace](SWorldHandle, const SWorldExtensionConfig&) {
        return std::make_unique<Probe>(d, trace);
    };
}
}

TEST(ExtensionDependencyOrderAndReverseShutdown)
{
    Host host;
    std::string trace, error;
    CExtensionRuntime runtime;
    CHECK(runtime.RegisterFactory(child, Factory(child,trace),error));
    CHECK(runtime.RegisterFactory(base, Factory(base,trace),error));
    CHECK(runtime.Init(host,host,host,error));
    CHECK(trace == "basechild");
    runtime.Tick(.05f);
    CHECK(trace == "basechildTTRR");
    runtime.ShutDown();
    runtime.ShutDown();
    CHECK(trace == "basechildTTRR-child-base");
}

TEST(ExtensionRejectsMissingDependencies)
{
    Host host;
    std::string trace, error;
    CExtensionRuntime runtime;
    CHECK(runtime.RegisterFactory(child, Factory(child,trace),error));
    CHECK(!runtime.Init(host,host,host,error));
    CHECK(!error.empty() && trace.empty());
}

TEST(ExtensionViewsRespectWorldGeneration)
{
    Host host;
    std::string trace, error;
    CExtensionRuntime runtime;
    CHECK(runtime.RegisterFactory(base, Factory(base,trace),error));
    CHECK(runtime.RegisterFactory(local, Factory(local,trace),error));
    CHECK(runtime.Init(host,host,host,error));
    const auto old = runtime.AttachWorld({7,1},{});
    CHECK(old.Find<Probe>() != nullptr);
    runtime.AttachWorld({7,1},{});
    CHECK(trace == "baselocal");
    const auto active = runtime.AttachWorld({7,2},{});
    CHECK(old.Find<Probe>() == nullptr);
    runtime.DetachWorld({7,1});
    CHECK(active.Find<Probe>() != nullptr);
    runtime.DetachWorld({7,2});
    CHECK(active.Find<Probe>() == nullptr);
    CHECK(runtime.Globals().Find<Probe>() != nullptr);
}

TEST(ShortcutLayerAndWallMask)
{
    CHECK(MapLayerRole("shortcut") == EMapLayerRole::Shortcut);
    CHECK(MapLayerRole("shortcut_cover") == EMapLayerRole::ShortcutCover);
    CHECK(MapLayerRole("floor") == EMapLayerRole::Terrain);
    FbsMap::Wall wall;
    CHECK(IncludesWall(EWallQuery::Solid,wall.category));
    wall.category = EWallQuery::Shortcut;
    CHECK(!IncludesWall(EWallQuery::Solid,wall.category));
    CHECK(IncludesWall(EWallQuery::All,wall.category));
}

TEST(ShortcutContactTransitions)
{
    SCapabilityState state;
    const auto touch = [&](bool controlled, bool inside) {
        return state.Set(ERestrictionSource::Shortcut,CShortcutRule::Restrictions(controlled,inside));
    };
    CHECK(!touch(false,true));
    CHECK(touch(true,true));
    CHECK(!touch(true,true));
    CHECK(state.Restricted(ECapabilityRestriction::Petals));
    CHECK(state.Restricted(ECapabilityRestriction::StatModifiers));
    CHECK(touch(true,false));
    CHECK(!state.Restricted(ECapabilityRestriction::Petals));
    CHECK(!state.Restricted(ECapabilityRestriction::StatModifiers));
}
