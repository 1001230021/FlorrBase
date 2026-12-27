#include "pack_profiles.h"
#include "../../HotReload/snapshot_archive.h"
#include <climits>
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4804) // BLAKE2 C header uses division by a boolean for size assertions.
#endif
#include "../../../../externals/argon2/src/blake2/blake2.h"
#ifdef _MSC_VER
#pragma warning(pop)
#endif
#include <array>
#include <sstream>

namespace pack_tools
{
using namespace pack_catalog::detail;
using namespace content_json;

namespace
{
struct EditLock
{
    fs::path path;
    explicit EditLock(const fs::path& root) : path(root / ".selection.lock")
    {
        if (!fs::is_directory(fs::symlink_status(root))) throw Error("expected pack directory");
        if (!fs::create_directory(path)) throw Error("pack selection locked: " + path.string());
    }
    EditLock(const EditLock&) = delete;
    ~EditLock()
    {
        std::error_code ec;
        fs::remove(path,ec);
    }
};

Json NamesArray(const Names& names)
{
    Json array(json_array(),json_decref);
    if (!array) throw std::bad_alloc();
    for (const auto& name : names)
        if (json_array_append_new(array.get(),json_string(name.c_str()))) throw std::bad_alloc();
    return array;
}

void Save(const fs::path& root, const Selection& state)
{
    const auto file = root / ".selection.json";
    if (fs::symlink_status(root / ".selection.json.tmp").type() != fs::file_type::not_found)
        throw Error("existing .selection.json.tmp: check interrupted write");
    Json doc(json_pack("{s:i,s:{}}","format",1,"presets"),json_decref);
    if (!doc || json_object_set(doc.get(),"enabled",NamesArray(state.enabled).get())) throw std::bad_alloc();
    for (const auto& [key,names] : state.presets)
        if (json_object_set(json_object_get(doc.get(),"presets"),key.c_str(),NamesArray(names).get()))
            throw std::bad_alloc();
    std::string error;
    if (!WriteJsonAtomically(file,doc.get(),error)) throw Error(error);
}

std::string Fingerprint(json_t* config)
{
    blake2b_state hash{};
    std::array<unsigned char,64> digest{};
    const auto feed = [](const char* buf, size_t size, void* ctx) {
        return blake2b_update(static_cast<blake2b_state*>(ctx),buf,size);
    };
    if (blake2b_init(&hash,digest.size()) ||
        json_dump_callback(config,feed,&hash,JSON_SORT_KEYS | JSON_COMPACT) ||
        blake2b_final(&hash,digest.data(),digest.size()))
        throw Error("cannot compute content fingerprint");
    constexpr char hex[] = "0123456789abcdef";
    std::string result = "fbt1-blake2b512:";
    for (auto byte : digest)
    {
        result += hex[byte >> 4];
        result += hex[byte & 15];
    }
    return result;
}

std::string Brief(json_t* node)
{
    if (!node) return "(absent)";
    if (json_is_array(node)) return "array[" + std::to_string(json_array_size(node)) + "]";
    if (json_is_object(node))
    {
        if (json_is_string(json_object_get(node,"namespace")))
            return std::string(Text(node,"namespace")) + " r" +
                   std::to_string(json_integer_value(json_object_get(node,"revision")));
        return "object";
    }
    char bytes[160];
    const auto length = json_dumpb(node,bytes,sizeof(bytes),JSON_ENCODE_ANY | JSON_COMPACT);
    return length > sizeof(bytes) ? "(long value)" : std::string(bytes,length);
}

void Compare(json_t* before, json_t* after, const std::string& path, std::ostream& out, size_t& count)
{
    if (count >= 201 || json_equal(before,after)) return;
    if ((json_is_object(before) && json_is_object(after)) ||
        (json_is_array(before) && json_is_array(after)))
    {
        std::map<std::string,std::pair<json_t*,json_t*>> items;
        for (int side = 0; side < 2; ++side)
        {
            auto* src = side ? after : before;
            auto add = [&](const std::string& key, json_t* value) {
                auto& pair = items[key];
                (side ? pair.second : pair.first) = value;
            };
            const char* key;
            json_t* value;
            size_t i;
            if (json_is_object(src))
            {
                json_object_foreach(src,key,value) add(key,value);
            }
            else
            {
                json_array_foreach(src,i,value)
                {
                    if (path == "mobs" || path == "petals") add(std::string(Text(value,"id")),value);
                    else add(std::to_string(i),value);
                }
            }
        }
        for (const auto& [key,pair] : items)
        {
            Compare(pair.first,pair.second,path.empty() ? key : path + "/" + key,out,count);
            if (count >= 201) break;
        }
        return;
    }
    if (++count <= 200) out << '\n' << path << ": " << Brief(before) << " -> " << Brief(after);
    else out << "\nmore changes omitted";
}

const Names& Preset(const Selection& state, const std::string& name)
{
    auto it = state.presets.find(name);
    if (it == state.presets.end()) throw Error("unknown preset: " + name);
    return it->second;
}

Result Edit(const fs::path& root, const std::vector<std::string>& args)
{
    EditLock lock(root);
    auto state = ReadSelection(root);
    const auto& name = args.back();
    Name(name);
    if (args.front() == "preset")
    {
        if (args[1] == "save")
        {
            if (state.presets.size() >= 12) throw Error("maximum 12 presets");
            if (!state.presets.emplace(name,state.enabled).second) throw Error("preset already exists: " + name);
        }
        else if (args[1] == "use") state.enabled = Preset(state,name);
        else if (args[1] == "delete")
        {
            if (!state.presets.erase(name)) throw Error("unknown preset: " + name);
        }
        else throw Error("preset save|use|delete <name>");
    }
    else if (args.front() == "enable")
    {
        if (!state.installed.contains(name)) throw Error("unknown pack: " + name);
        if (!state.enabled.insert(name).second) return {true,name + " already enabled"};
    }
    else if (!state.enabled.erase(name))
    {
        if (!state.installed.contains(name)) throw Error("unknown pack: " + name);
        return {true,name + " already disabled"};
    }
    const auto config = Effective(Discover(root,state.enabled));
    const auto hash = Fingerprint(config.get());
    Save(root,state);
    return {true,"saved disk selection (" + std::to_string(state.enabled.size()) +
                 " enabled), restart to apply selection changes\n" + hash};
}
}

Result Profiles(const fs::path& root, const std::vector<std::string>& args,
                const pack_catalog::LoadedModes* loaded)
{
    const auto& action = args.front();
    if (((action == "enable" || action == "disable") && args.size() == 2) ||
        (action == "preset" && args.size() == 3)) return Edit(root,args);
    if (action == "fingerprint" && args.size() == 2 && args[1] == "--loaded")
    {
        if (!loaded) throw Error("no loaded baseline: use the server console");
        return {true,Fingerprint(Effective(StartupPacks(),nullptr,{},loaded).get())};
    }
    const auto state = ReadSelection(root);
    if (action == "preset" && (args.size() == 1 || (args.size() == 2 && args[1] == "list")))
    {
        std::ostringstream out;
        out << "disk presets: " << state.presets.size();
        for (const auto& [name,names] : state.presets)
        {
            out << '\n' << name << (names == state.enabled ? " [matches]" : "");
            for (const auto& ns : names) out << ' ' << ns;
        }
        return {true,out.str()};
    }
    if (args.size() > 2 || action == "enable" || action == "disable" || action == "preset")
        return {false,"packs enable|disable <namespace> | preset list|save|use|delete [name] | validate|diff|fingerprint [preset]"};
    const bool named = args.size() == 2;
    if (action == "diff")
    {
        if (!named && !loaded) throw Error("no loaded baseline: use packs diff <preset> offline");
        const auto before = named ? Effective(Discover(root,Preset(state,args[1]))) :
                                    Effective(StartupPacks(),nullptr,{},loaded);
        const auto after = Effective(Discover(root,state.enabled));
        std::ostringstream out;
        out << (named ? "preset " + args[1] : "loaded") << " -> disk";
        size_t count = 0;
        Compare(before.get(),after.get(),"",out,count);
        if (!count) out << ": no changes";
        return {true,out.str()};
    }
    const auto config = Effective(Discover(root,named ? Preset(state,args[1]) : state.enabled));
    const auto hash = Fingerprint(config.get());
    if (action == "validate") return {true,"validated " + (named ? "preset " + args[1] : std::string("disk")) + "\n" + hash};
    return {true,hash};
}
}
