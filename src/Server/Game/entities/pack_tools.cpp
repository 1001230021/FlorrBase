#include "pack_tools.h"
#include "pack_profiles.h"
#include <chrono>
#include <fstream>
#include <sstream>

namespace pack_tools
{
namespace
{
using namespace pack_catalog::detail;
using namespace content_json;

constexpr auto usage = "packs list | tree [namespace] | inspect <namespace> | inspect <petals|mobs|mob_drops|modes> <namespace:id> | conflicts | export | enable|disable <namespace> | preset list|save|use|delete [name] | diff|validate [preset] | fingerprint [preset|--loaded]";

std::string Dump(json_t* root)
{
    constexpr size_t flags = JSON_INDENT(2) | JSON_SORT_KEYS;
    const auto size = json_dumpb(root,nullptr,0,flags);
    if (!size || size > 32 * 1024 * 1024) throw Error("invalid or oversized export (32 MiB maximum)");
    std::string text(size,' ');
    if (json_dumpb(root,text.data(),text.size(),flags) != size) throw Error("cannot serialize configuration");
    return text;
}

std::string Save(const std::string& text)
{
    // Reserve a new directory, never open a caller-supplied path or overwrite an earlier export.
    const fs::path parent("artifacts/pack-exports");
    for (const auto& dir : {parent.parent_path(),parent})
    {
        fs::create_directory(dir);
        if (!fs::is_directory(fs::symlink_status(dir))) throw Error("invalid export directory");
    }
    const auto stamp = std::chrono::system_clock::now().time_since_epoch().count();
    const auto dir = parent / std::to_string(stamp);
    if (!fs::create_directory(dir)) throw Error("export directory already exists");
    const auto file = dir / "effective.json";
    std::ofstream stream(file, std::ios::binary);
    stream << text << '\n';
    stream.close();
    if (!stream)
    {
        std::error_code ec;
        fs::remove(file,ec);
        throw Error("export failed: " + file.string());
    }
    return "disk configuration exported to " + file.generic_string();
}

std::string Describe(const std::vector<Pack>& packs, const std::string& action, const std::string& name)
{
    std::map<std::string,const Pack*> index;
    std::set<std::string> dependencies, seen;
    for (const auto& pack : packs)
    {
        index.emplace(pack.dir.filename().string(),&pack);
        for (const auto& dep : pack.dependencies) dependencies.insert(dep.first);
    }
    if (!name.empty() && !index.contains(name)) throw Error("unknown namespace " + name);
    std::ostringstream out;
    out << "disk manifests";
    auto visit = [&](auto& self, const std::string& ns, int depth, json_int_t minimum) -> void {
        const auto& pack = *index.at(ns);
        out << '\n' << std::string(depth*2,' ') << ns << " r" << pack.revision << " priority=" << pack.priority;
        if (minimum) out << " requires>=" << minimum;
        if (action == "tree")
        {
            if (!seen.insert(ns).second) { out << " (shared)"; return; }
            for (const auto& [dep,rev] : pack.dependencies) self(self,dep,depth+1,rev);
            return;
        }
        out << " content:";
        for (const auto& section : pack.content) out << ' ' << section;
        if (action == "inspect")
        {
            out << "\nsource " << (pack.dir/"pack.json").generic_string();
            for (const auto& [dep,rev] : pack.dependencies) out << "\nrequires " << dep << ">=" << rev;
            for (const auto& item : packs)
                if (item.dependencies.contains(ns)) out << "\nrequired by " << item.dir.filename().string();
        }
    };
    if (!name.empty()) visit(visit,name,0,0);
    else for (const auto& pack : packs)
    {
        const auto ns = pack.dir.filename().string();
        if (action != "tree" || !dependencies.contains(ns)) visit(visit,ns,0,0);
    }
    return out.str();
}

}

Json Effective(const std::vector<Pack>& packs, std::ostream* trace, const std::string& kind,
               const pack_catalog::LoadedModes* loaded)
{
    using namespace pack_catalog;
    auto native = loaded ? Native{Input("data/packs",Kind::Petals),Input("data/packs",Kind::Mobs),
                                  Input("data/packs",Kind::Drops)}
                         : Resolve(packs,kind == "modes" ? nullptr : trace);
    const auto candidate = loaded ? ModeFiles{} : ReadModes({},packs,kind == "modes" ? trace : nullptr);
    const auto& files = loaded ? loaded->files : candidate;
    Json result(json_pack("{s:i,s:s,s:[],s:{s:[],s:[]},s:{}}","format",1,"source","disk",
                          "load_order","static_defaults","petals","mobs","modes"),json_decref);
    if (!result) throw std::bad_alloc();
    auto* defaults = json_object_get(result.get(),"static_defaults");
    petal_content::ValidatePack(native.petals.get(),json_object_get(defaults,"petals"));
    mob_content::ValidatePack(native.mobs.get(),native.drops.get(),json_object_get(defaults,"mobs"));
    ValidateModes(files);
    for (const auto& pack : packs)
        if (json_array_append_new(json_object_get(result.get(),"load_order"),
            json_pack("{s:s,s:I,s:i}","namespace",pack.dir.filename().string().c_str(),
                      "revision",pack.revision,"priority",pack.priority))) throw std::bad_alloc();
    if (json_object_set(result.get(),"petals",json_object_get(native.petals.get(),"petals")) ||
        json_object_set(result.get(),"mobs",json_object_get(native.mobs.get(),"mobs")) ||
        json_object_set(result.get(),"mob_drops",json_object_get(native.drops.get(),"drops"))) throw std::bad_alloc();
    for (const auto& mode : files)
        if (json_object_set(json_object_get(result.get(),"modes"),Text(mode.root.get(),"id").data(),mode.root.get()))
            throw std::bad_alloc();
    return result;
}

namespace
{
std::string Inspect(const std::vector<Pack>& packs, const std::string& kind, const std::string& id)
{
    if (kind != "mobs" && kind != "petals" && kind != "mob_drops" && kind != "modes") throw Error(usage);
    std::ostringstream trace;
    const auto effective = Effective(packs,&trace,kind);
    auto* collection = json_object_get(effective.get(),kind.c_str());
    auto* item = json_object_get(collection,id.c_str());
    if (json_is_array(collection))
    {
        size_t i;
        json_t* row;
        json_array_foreach(collection,i,row)
            if (Text(row,"id") == id) { item = row; break; }
    }
    const auto target = kind + "/" + id;
    if (!item) throw Error("unknown concrete JSON target " + target);
    std::ostringstream out;
    out << "disk " << target << '\n' << Dump(item);
    std::istringstream lines(trace.str());
    for (std::string line; std::getline(lines,line);)
        if (line.starts_with(target + "/") || line.starts_with("override " + target + " "))
            out << '\n' << line;
    return out.str();
}
}

Result Run(const fs::path& root, const std::vector<std::string>& args, bool console,
           const pack_catalog::LoadedModes* loaded) try
{
    const std::string action = args.empty() ? "list" : args[0];
    if (action == "help") return {true,usage};
    if (action == "enable" || action == "disable" || action == "preset" || action == "diff" ||
        action == "fingerprint" || action == "validate") return Profiles(root,args,loaded);
    const auto state = ReadSelection(root);
    const auto packs = Discover(root,state.enabled);
    if (action == "list" && args.size() <= 1)
    {
        auto text = Describe(packs,action,"");
        for (const auto& ns : state.installed)
            if (!state.enabled.contains(ns)) text += "\n" + ns + " [disabled]";
        return {true,std::move(text)};
    }
    if ((action == "tree" && args.size() <= 2) ||
        (action == "inspect" && args.size() == 2))
        return {true,Describe(packs,action,args.size() == 2 ? args[1] : "")};
    if (action == "inspect" && args.size() == 3) return {true,Inspect(packs,args[1],args[2])};
    if (action == "conflicts" && args.size() == 1)
    {
        const auto conflicts = Conflicts(packs);
        if (!conflicts.empty())
        {
            std::ostringstream out;
            for (size_t i=0; i<conflicts.size(); ++i)
                out << (i == 100 ? "further conflicts omitted" : conflicts[i]) << '\n';
            return {false,out.str()};
        }
        Effective(packs,nullptr);
        return {true,"disk: no conflicts, configuration validated"};
    }
    if (action == "export" && args.size() == 1)
    {
        auto text = Dump(Effective(packs,nullptr).get());
        if (console) text = Save(text);
        return {true,std::move(text)};
    }
    return {false,usage};
}
catch (const std::exception& ex) { return {false,ex.what()}; }
}
