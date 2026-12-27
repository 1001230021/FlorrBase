#include "pack_catalog.h"
#include <map>
#include <set>

namespace pack_catalog
{
namespace fs = std::filesystem;
namespace
{
using namespace content_json;

void Name(std::string_view name)
{
    if (name.empty() || name.size() > 48 ||
        name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-") != name.npos)
        throw Error("invalid pack name or local id: " + std::string(name));
}

struct Pack
{
    fs::path dir;
    json_int_t revision{};
    std::map<std::string, json_int_t> dependencies;
    std::set<std::string> content;

    std::string Id(std::string_view id, bool parent = false) const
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
};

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
    Fields(root, {"format","namespace","revision","dependencies","content"});
    if (Text(root,"namespace") != dir.filename().string()) throw Error("namespace must match folder");
    Pack pack;
    pack.dir = dir;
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
        if ((section != "petals" && section != "mobs" && section != "mob_drops" && section != "modes") ||
            !pack.content.insert(section).second)
            throw Error("invalid or repeated section: " + section);
    }
    return pack;
}

void Directory(const fs::path& dir)
{
    if (!fs::is_directory(fs::symlink_status(dir))) throw Error("expected directory: " + dir.string());
}

std::vector<Pack> Discover(const fs::path& root)
{
    Directory(root);
    std::map<std::string,Pack> packs;
    for (const auto& item : fs::directory_iterator(root))
    {
        if (packs.size() >= 64) throw Error("too many packs");
        Directory(item.path());
        const auto ns = item.path().filename().string();
        Name(ns);
        try { packs.emplace(ns,Manifest(item.path())); }
        catch (const Error& ex) { throw Error(ns + ": " + ex.what()); }
    }
    if (packs.empty()) throw Error("empty pack directory");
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
            self(self,dep);
        }
        visiting.erase(name);
        done.insert(name);
        ordered.push_back(pack);
    };
    for (const auto& entry : packs) visit(visit,entry.first);
    return ordered;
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

struct Row
{
    Json source{nullptr,json_decref}, result{nullptr,json_decref};
    std::string parent;
    bool abstract{}, visiting{};
    unsigned depth{};
};

Json Prototypes(const std::vector<Pack>& packs, const char* kind)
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
        }
        else row.result.reset(json_object());
        if (!row.result) throw std::bad_alloc();
        Merge(row.result.get(),row.source.get());
        if (json_object_set_new(row.result.get(),"id",json_string(id.c_str()))) throw std::bad_alloc();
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

Json Drops(const std::vector<Pack>& packs)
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
            if (json_object_set(target,id.c_str(),value)) throw std::bad_alloc();
        }
    }
    return result;
}

struct Catalog
{
    Json petals, mobs, drops;
    explicit Catalog(const std::vector<Pack>& packs)
        : petals(Prototypes(packs,"petals")), mobs(Prototypes(packs,"mobs")), drops(Drops(packs)) {}
    Json Get(Kind kind) const
    {
        auto* doc = (kind == Kind::Petals ? petals : kind == Kind::Mobs ? mobs : drops).get();
        return Json(json_incref(doc),json_decref);
    }
};
}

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
    static const Catalog startup(Discover(path));
    return startup.Get(kind);
}
catch (const fs::filesystem_error& ex) { throw Error(ex.what()); }

ModeFiles Modes(const fs::path& directory, bool unified)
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
            files.emplace_back(item.path(),ns);
        }
        if (before == files.size()) throw Error("no .json packs: " + dir.string());
        std::sort(files.begin()+before,files.end());
    };
    if (!unified) collect(directory,"");
    else for (const auto& pack : Discover(directory))
        if (pack.content.contains("modes")) collect(pack.dir/"modes",pack.dir.filename().string());
    return files;
}
}
