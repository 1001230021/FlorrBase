#include "pack_internal.h"
#include <map>
#include <set>

namespace pack_catalog
{
namespace fs = std::filesystem;
namespace detail
{
using namespace content_json;

void Name(std::string_view name)
{
    if (name.empty() || name.size() > 48 ||
        name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-") != name.npos)
        throw Error("invalid pack name or local id: " + std::string(name));
}

std::string Pack::Id(std::string_view id, bool parent) const
{
    const auto split = id.find(':');
    const auto ns = split == id.npos ? dir.filename().string() : std::string(id.substr(0,split));
    const auto local = split == id.npos ? id : id.substr(split+1);
    Name(ns);
    Name(local);
    if (ns != dir.filename().string() && !(parent && dependencies.contains(ns)))
        throw Error("undeclared or foreign namespace: " + ns);
    return ns + ":" + std::string(local);
}

Json Document(const fs::path& file)
{
    try
    {
        auto doc = Read(file);
        if (json_integer_value(json_object_get(doc.get(),"format")) != 1) throw Error("expected format 1");
        return doc;
    }
    catch (const Error& ex) { throw Error(file.string() + ": " + ex.what()); }
}

json_int_t Revision(json_t* node)
{
    const auto n = json_integer_value(node);
    if (n < 1 || n > 2147483647) throw Error("invalid revision");
    return n;
}

Pack Manifest(const fs::path& dir)
{
    auto doc = Document(dir / "pack.json");
    auto* root = doc.get();
    Fields(root, {"format","namespace","revision","dependencies","content","priority"});
    if (Text(root,"namespace") != dir.filename().string()) throw Error("namespace must match folder");
    Pack pack;
    pack.dir = dir;
    if (auto* value = json_object_get(root,"priority"))
    {
        if (!json_is_integer(value) || json_integer_value(value) < 0 || json_integer_value(value) > 1000000)
            throw Error("priority must be an integer in [0,1000000]");
        pack.priority = static_cast<int>(json_integer_value(value));
    }
    pack.revision = Revision(json_object_get(root,"revision"));
    auto* deps = json_object_get(root,"dependencies");
    auto* sections = json_object_get(root,"content");
    if (!json_is_object(deps) || !json_is_array(sections)) throw Error("expected dependencies and content");
    json_t* value;
    const char* key;
    json_object_foreach(deps,key,value)
    {
        Name(key);
        pack.dependencies.emplace(key,Revision(value));
    }
    size_t i;
    json_array_foreach(sections,i,value)
    {
        const std::string section = json_is_string(value) ? json_string_value(value) : "";
        if ((section != "petals" && section != "mobs" && section != "mob_drops" && section != "modes" && section != "overrides") ||
            !pack.content.insert(section).second)
            throw Error("invalid or repeated section: " + section);
    }
    return pack;
}

void Directory(const fs::path& dir)
{
    if (!fs::is_directory(fs::symlink_status(dir))) throw Error("expected directory: " + dir.string());
}

Names ParseNames(json_t* values)
{
    if (!json_is_array(values) || json_array_size(values) > 64) throw Error("expected up to 64 namespaces");
    Names result;
    size_t i;
    json_t* value;
    json_array_foreach(values,i,value)
    {
        if (!json_is_string(value)) throw Error("expected namespace string");
        const std::string name(json_string_value(value),json_string_length(value));
        Name(name);
        if (!result.insert(name).second) throw Error("duplicate namespace: " + name);
    }
    return result;
}

Selection ReadSelection(const fs::path& root)
{
    Directory(root);
    Selection state;
    for (const auto& item : fs::directory_iterator(root))
    {
        const auto ns = item.path().filename().string();
        if (ns == ".selection.json" || ns == ".selection.json.tmp" || ns == ".selection.lock") continue;
        if (state.installed.size() >= 64) throw Error("too many packs");
        Directory(item.path());
        Name(ns);
        state.installed.insert(ns);
    }
    if (state.installed.empty()) throw Error("empty pack directory");
    const auto file = root / ".selection.json";
    if (fs::symlink_status(file).type() == fs::file_type::not_found)
    {
        state.enabled = state.installed;
        return state;
    }
    auto doc = Document(file);
    Fields(doc.get(),{"format","enabled","presets"});
    state.enabled = ParseNames(json_object_get(doc.get(),"enabled"));
    auto* presets = json_object_get(doc.get(),"presets");
    if (!json_is_object(presets) || json_object_size(presets) > 12) throw Error("expected up to 12 presets");
    const char* key;
    json_t* values;
    json_object_foreach(presets,key,values)
    {
        Name(key);
        state.presets.emplace(key,ParseNames(values));
    }
    return state;
}

std::vector<Pack> Discover(const fs::path& root, const Names& enabled)
{
    Directory(root);
    std::map<std::string,Pack> packs;
    for (const auto& ns : enabled)
    {
        const auto dir = root / ns;
        Name(ns);
        Directory(dir);
        try { packs.emplace(ns,Manifest(dir)); }
        catch (const Error& ex) { throw Error(ns + ": " + ex.what()); }
    }
    std::set<std::string> visiting, done;
    std::vector<Pack> ordered;
    auto visit = [&](auto& self, const std::string& name) -> void {
        if (done.contains(name)) return;
        if (!visiting.insert(name).second) throw Error("dependency cycle: " + name);
        const auto& pack = packs.at(name);
        for (const auto& [dep,rev] : pack.dependencies)
        {
            if (!packs.contains(dep) || packs.at(dep).revision < rev)
                throw Error(name + " requires " + dep + " revision >= " + std::to_string(rev));
            if (packs.at(dep).priority > pack.priority)
                throw Error(name + ": priority below dependency " + dep);
            self(self,dep);
        }
        visiting.erase(name);
        done.insert(name);
        ordered.push_back(pack);
    };
    for (const auto& entry : packs) visit(visit,entry.first);
    std::stable_sort(ordered.begin(),ordered.end(),[](const Pack& a, const Pack& b) {
        return a.priority < b.priority;
    });
    return ordered;
}

std::vector<Pack> Discover(const fs::path& root)
{
    return Discover(root,ReadSelection(root).enabled);
}

const std::vector<Pack>& StartupPacks()
{
    static const auto packs = Discover("data/packs");
    return packs;
}

// Copy only modified object branches. Arrays and scalar values replace the parent.
void Merge(json_t* target, json_t* source, unsigned depth = 0)
{
    if (depth > 32) throw Error("prototype nesting limit");
    const char* key;
    json_t* value;
    json_object_foreach(source,key,value)
    {
        if (!depth && (std::string_view(key) == "extends" || std::string_view(key) == "abstract")) continue;
        auto* old = json_object_get(target,key);
        if (json_is_object(value))
        {
            Json branch(json_is_object(old) ? json_copy(old) : json_object(),json_decref);
            if (!branch) throw std::bad_alloc();
            Merge(branch.get(),value,depth+1);
            if (json_object_set(target,key,branch.get())) throw std::bad_alloc();
        }
        else if (json_object_set(target,key,value)) throw std::bad_alloc();
    }
}

using Sources = std::map<std::string,std::string>;

struct Patch
{
    int priority;
    std::string source;
    Json value;
};

// Object branches may be shared at one priority, but leaf writes are exclusive.
struct Writer
{
    std::string source;
    bool object;
};

void Record(json_t* object, const std::string& source, Sources* origins,
            std::map<std::string,Writer>* writers, const std::string& prefix, unsigned depth = 0, std::vector<std::string>* conflicts = nullptr)
{
    if (depth > 32) throw Error("override nesting limit: " + source);
    const char* key;
    json_t* value;
    json_object_foreach(object,key,value)
    {
        const std::string_view name(key);
        if (writers && (name.empty() || name.size() > 128 || name.find_first_of("/~") != name.npos))
            throw Error(source + ": invalid override field");
        const auto path = prefix + "/" + key;
        const bool branch = json_is_object(value);
        if (writers)
        {
            if (branch && !json_object_size(value)) throw Error(source + ": empty override " + path);
            auto [it, inserted] = writers->try_emplace(path,Writer{source,branch});
            if (!inserted && (!branch || !it->second.object))
            {
                auto message = "conflict " + path + " between " + it->second.source + " and " + source;
                if (!conflicts) throw Error(message);
                if (conflicts->size() < 101) conflicts->push_back(std::move(message));
            }
        }
        if (branch) Record(value,source,origins,writers,path,depth+1,conflicts);
        else if (origins)
        {
            const auto nested = path + "/";
            auto it = origins->lower_bound(nested);
            while (it != origins->end() && it->first.starts_with(nested)) it = origins->erase(it);
            (*origins)[path] = source;
        }
        if (origins && branch) origins->erase(path);
    }
}

struct Layers
{
    std::map<std::string,std::vector<Patch>> patches;
    std::ostream* trace;

    Layers(const std::vector<Pack>& packs, bool modes, std::ostream* output) : trace(output)
    {
        for (const auto& pack : packs)
        {
            const auto ns = pack.dir.filename().string();
            if (trace && !modes) *trace << "load " << ns << " priority=" << pack.priority
                                      << " revision=" << pack.revision << '\n';
            if (!pack.content.contains("overrides")) continue;
            const auto file = pack.dir / "overrides.json";
            auto doc = Document(file);
            Fields(doc.get(),{"format","petals","mobs","mob_drops","modes"});
            if (json_object_size(doc.get()) == 1) throw Error(file.string() + ": empty overrides");
            for (const std::string kind : {"petals","mobs","mob_drops","modes"})
            {
                auto* entries = json_object_get(doc.get(),kind.c_str());
                if (!entries || modes != (kind == "modes")) continue;
                if (!json_object_size(entries)) throw Error(file.string() + ": expected nonempty " + kind);
                const char* key;
                json_t* patch;
                json_object_foreach(entries,key,patch)
                {
                    const std::string id(key);
                    const auto target = kind + "/" + id;
                    const auto source = ns + "/overrides.json@" + std::to_string(pack.priority);
                    if (!pack.dependencies.contains(id.substr(0,id.find(':'))) || id != pack.Id(id,true))
                        throw Error(source + ": target requires direct dependency " + target);
                    if (!json_object_size(patch)) throw Error(source + ": empty patch " + target);
                    for (const char* field : {"id","abstract","extends","format"})
                        if (json_object_get(patch,field)) throw Error(source + ": protected " + target + "/" + field);
                    if (patches.size() >= 1024 && !patches.contains(target)) throw Error("too many override targets");
                    patches[target].push_back({pack.priority,source,Json(json_incref(patch),json_decref)});
                }
            }
        }
    }

    void Apply(const std::string& target, json_t* row, const std::string& original, Sources& origins)
    {
        if (trace && !original.empty()) Record(row,original,&origins,nullptr,target);
        auto found = patches.find(target);
        if (found != patches.end())
        {
            int priority = -1;
            std::map<std::string,Writer> writers;
            for (const auto& patch : found->second)
            {
                if (priority != patch.priority) writers.clear();
                priority = patch.priority;
                Record(patch.value.get(),patch.source,trace ? &origins : nullptr,&writers,target);
                if (target.starts_with("modes/") &&
                    json_integer_value(json_object_get(patch.value.get(),"revision")) <=
                    json_integer_value(json_object_get(row,"revision")))
                    throw Error(patch.source + ": increase revision for " + target);
                Merge(row,patch.value.get());
                if (trace) *trace << "override " << target << " <- " << patch.source << '\n';
            }
            patches.erase(found);
        }
        if (trace)
            for (const auto& [path,source] : origins) *trace << path << " <- " << source << '\n';
    }

    void Finish() const
    {
        if (!patches.empty())
            throw Error(patches.begin()->second.front().source + ": unknown target " + patches.begin()->first);
    }
};

std::vector<std::string> Conflicts(const std::vector<Pack>& packs)
{
    std::vector<std::string> result;
    for (bool modes : {false,true})
    {
        const Layers layers(packs,modes,nullptr);
        for (const auto& [target,patches] : layers.patches)
        {
            int priority = -1;
            std::map<std::string,Writer> writers;
            for (const auto& patch : patches)
            {
                if (priority != patch.priority) writers.clear();
                priority = patch.priority;
                Record(patch.value.get(),patch.source,nullptr,&writers,target,0,&result);
                if (result.size() > 100) return result;
            }
        }
    }
    return result;
}

struct Row
{
    Sources origins;
    Json source{nullptr,json_decref}, result{nullptr,json_decref};
    std::string parent;
    bool abstract{}, visiting{};
    unsigned depth{};
};

Json Prototypes(const std::vector<Pack>& packs, const char* kind, Layers& layers)
{
    std::map<std::string,Row> rows;
    for (const auto& pack : packs)
    {
        if (!pack.content.contains(kind)) continue;
        auto doc = Document(pack.dir / (std::string(kind)+".json"));
        Fields(doc.get(),{"format",kind});
        auto* array = json_object_get(doc.get(),kind);
        if (!json_is_array(array)) throw Error(std::string("expected array: ") + kind);
        json_t* value;
        size_t i;
        json_array_foreach(array,i,value)
        {
            const auto id = pack.Id(Text(value,"id"));
            if (rows.size() >= 256 || rows.contains(id)) throw Error("duplicate or excessive prototypes: " + id);
            auto& row = rows[id];
            row.source.reset(json_incref(value));
            if (json_object_get(value,"extends")) row.parent = pack.Id(Text(value,"extends"),true);
            if (auto* flag = json_object_get(value,"abstract"))
            {
                if (!json_is_boolean(flag)) throw Error(id + ": invalid abstract flag");
                row.abstract = json_is_true(flag);
            }
        }
    }
    auto resolve = [&](auto& self, const std::string& id, unsigned level) -> Row& {
        if (!rows.contains(id)) throw Error("unknown prototype: " + id);
        auto& row = rows.at(id);
        if (level > 16 || row.visiting) throw Error("prototype cycle or depth exceeded: " + id);
        if (row.result) return row;
        row.visiting = true;
        row.depth = 1;
        if (!row.parent.empty())
        {
            auto& parent = self(self,row.parent,level+1);
            row.depth += parent.depth;
            if (row.depth > 16) throw Error("prototype depth exceeded: " + id);
            row.result.reset(json_copy(parent.result.get()));
            if (layers.trace)
            {
                const auto prefix = std::string(kind) + "/" + row.parent;
                for (const auto& [path,source] : parent.origins)
                    row.origins.emplace(std::string(kind) + "/" + id + path.substr(prefix.size()),source);
            }
        }
        else row.result.reset(json_object());
        if (!row.result) throw std::bad_alloc();
        Merge(row.result.get(),row.source.get());
        if (json_object_set_new(row.result.get(),"id",json_string(id.c_str()))) throw std::bad_alloc();
        const auto target = std::string(kind) + "/" + id;
        if (layers.trace)
        {
            Record(row.source.get(),id.substr(0,id.find(':')) + "/" + kind + ".json#" + id,
                   &row.origins,nullptr,target);
            row.origins.erase(target + "/abstract");
            row.origins.erase(target + "/extends");
        }
        layers.Apply(target,row.result.get(),"",row.origins);
        row.visiting = false;
        return row;
    };
    Json doc(json_pack("{s:i,s:[]}","format",1,kind),json_decref);
    for (auto& [id,row] : rows)
    {
        resolve(resolve,id,1);
        if (!row.abstract && json_array_append(json_object_get(doc.get(),kind),row.result.get()))
            throw std::bad_alloc();
    }
    return doc;
}

Json Drops(const std::vector<Pack>& packs, Layers& layers)
{
    Json result(json_pack("{s:i,s:{}}","format",1,"drops"),json_decref);
    auto* target = json_object_get(result.get(),"drops");
    for (const auto& pack : packs)
    {
        if (!pack.content.contains("mob_drops")) continue;
        auto doc = Document(pack.dir / "mob_drops.json");
        Fields(doc.get(),{"format","drops"});
        auto* tables = json_object_get(doc.get(),"drops");
        if (!json_is_object(tables)) throw Error("expected drops object");
        const char* key;
        json_t* value;
        json_object_foreach(tables,key,value)
        {
            const auto id = pack.Id(key);
            if (json_object_get(target,id.c_str())) throw Error("duplicate drops: " + id);
            if (!json_is_object(value)) throw Error("invalid drops: " + id);
            Sources origins;
            layers.Apply("mob_drops/" + id,value,pack.dir.filename().string() + "/mob_drops.json",origins);
            if (json_object_set(target,id.c_str(),value)) throw std::bad_alloc();
        }
    }
    return result;
}

struct Catalog
{
    Json petals, mobs, drops;
    explicit Catalog(const std::vector<Pack>& packs, std::ostream* trace = nullptr)
        : petals(nullptr,json_decref), mobs(nullptr,json_decref), drops(nullptr,json_decref)
    {
        Layers layers(packs,false,trace);
        petals = Prototypes(packs,"petals",layers);
        mobs = Prototypes(packs,"mobs",layers);
        drops = Drops(packs,layers);
        layers.Finish();
    }
    Json Get(Kind kind) const
    {
        auto* doc = (kind == Kind::Petals ? petals : kind == Kind::Mobs ? mobs : drops).get();
        return Json(json_incref(doc),json_decref);
    }
};

Native Resolve(const std::vector<Pack>& packs, std::ostream* trace)
{
    Catalog data(packs,trace);
    return {std::move(data.petals),std::move(data.mobs),std::move(data.drops)};
}
}

using namespace detail;

bool Installed()
{
    std::error_code ec;
    return fs::symlink_status("data/packs",ec).type() != fs::file_type::not_found;
}

content_json::Json Input(const fs::path& path, Kind kind) try
{
    if (path != "data/packs")
    {
        std::error_code ec;
        if (!fs::is_directory(fs::symlink_status(path,ec))) return Read(path);
        return Catalog(Discover(path)).Get(kind);
    }
    // Native definitions are immutable until restart. Live mode reloads discover their own files.
    static const Catalog startup(StartupPacks());
    return startup.Get(kind);
}
catch (const fs::filesystem_error& ex) { throw Error(ex.what()); }

ModeFiles detail::ReadModes(const fs::path& directory, const std::vector<Pack>& packs, std::ostream* trace)
{
    ModeFiles files;
    auto collect = [&](const fs::path& dir, const std::string& ns) {
        Directory(dir);
        const auto before = files.size();
        for (const auto& item : fs::directory_iterator(dir))
        {
            if (item.path().extension() != ".json") continue;
            if (files.size() >= 256 || !fs::is_regular_file(item.symlink_status()))
                throw Error("too many modes or invalid file: " + item.path().string());
            files.push_back({item.path(),ns});
        }
        if (before == files.size()) throw Error("no .json packs: " + dir.string());
        std::sort(files.begin()+before,files.end(),[](const ModeFile& a, const ModeFile& b) {
            return a.file < b.file;
        });
    };
    const bool unified = !packs.empty() || directory.empty();
    if (!unified) collect(directory,"");
    for (const auto& pack : packs)
        if (pack.content.contains("modes")) collect(pack.dir/"modes",pack.dir.filename().string());
    Layers layers(packs,true,trace);
    for (auto& [file,ns,root] : files)
    {
        try
        {
            root = Read(file);
            if (!unified) continue;
            const auto id = std::string(Text(root.get(),"id"));
            if (!id.starts_with(ns + ":")) throw Error("mode outside namespace " + ns);
            Sources origins;
            layers.Apply("modes/" + id,root.get(),file.generic_string(),origins);
        }
        catch (const Error& ex) { throw Error(file.string() + ": " + ex.what()); }
    }
    layers.Finish();
    return files;
}

ModeFiles Modes(const fs::path& directory, bool unified, std::ostream* trace)
{
    if (!unified) return ReadModes(directory,{},trace);
    const auto selection = ReadSelection(directory);
    // Bind reload to the same selection that produced the immutable native tables.
    // Use the checked set below even if another process publishes a selection meanwhile.
    if (directory == "data/packs")
    {
        Names startup;
        for (const auto& pack : StartupPacks()) startup.insert(pack.dir.filename().string());
        if (startup != selection.enabled) throw Error("Pack selection changed: restart before reloading modes");
    }
    return ReadModes({},Discover(directory,selection.enabled),trace);
}

void Trace(const fs::path& directory, std::ostream& output)
{
    const Catalog catalog(Discover(directory),&output);
    Modes(directory,true,&output);
}
}
