#include "console_completion.h"

#include "../../Shared/game_config.h"
#include "../../Shared/rarity.h"
#include "../Game/entities/mob.h"
#include "../Game/entities/petals/petal.h"
#include "../Game/gamecontext.h"
#include "../Game/gameworld.h"
#include "../Game/player.h"
#include "../server.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <sstream>
#include <string_view>

namespace
{
std::vector<std::string> RarityNames()
{
    std::vector<std::string> names;
    names.reserve(rarity_names.size() - 1);
    for (const std::string_view name : rarity_names)
    {
        if (name == "Null") continue;
        names.emplace_back(name);
    }
    return names;
}

std::vector<std::string> GetPetalNames()
{
    std::vector<std::string> names;
    names.reserve(GetPetalRegistry().size());
    for (const auto& [type, proto] : GetPetalRegistry())
    {
        if (proto && !proto->m_name.empty()) names.push_back(proto->m_name);
        else names.emplace_back(GetPetalTypeName(type));
    }
    std::sort(names.begin(), names.end());
    return names;
}

std::vector<std::string> GetMobNames()
{
    std::vector<std::string> names;
    names.reserve(GetMobRegistry().size());
    for (const auto& [type, proto] : GetMobRegistry())
    {
        if (proto && !proto->m_name.empty()) names.push_back(proto->m_name);
        else names.emplace_back(GetMobTypeName(type));
    }
    std::sort(names.begin(), names.end());
    return names;
}

size_t TokenIndexAt(const std::string& input, size_t replace_begin)
{
    if (replace_begin == 0) return 0;

    size_t index = 0;
    bool in_token = false;
    for (size_t i = 0; i < replace_begin; ++i)
    {
        if (std::isspace(static_cast<unsigned char>(input[i])))
        {
            if (in_token)
            {
                ++index;
                in_token = false;
            }
        } else
        {
            in_token = true;
        }
    }
    return index;
}

bool IsUnsignedInteger(std::string_view text)
{
    return !text.empty() &&
           std::all_of(text.begin(), text.end(), [](char ch) { return std::isdigit(static_cast<unsigned char>(ch)); });
}

std::vector<std::string> SplitWhitespace(const std::string& input);

std::vector<std::string> GetPlayerNames()
{
    std::vector<std::string> names;
    CServer* server = CServer::GetInstance();
    CGameContext* context = server ? server->GameContext() : nullptr;
    if (!context) return names;

    names.reserve(context->Players().size());
    for (const auto& player : context->Players())
    {
        if (player && !player->GetName().empty()) names.push_back(player->GetName());
    }
    std::sort(names.begin(), names.end());
    return names;
}

std::vector<std::string> WorldIds()
{
    std::vector<std::string> ids;
    CServer* server = CServer::GetInstance();
    if (!server) return ids;

    const std::vector<CGameWorld*> worlds = server->GetWorlds();
    ids.reserve(worlds.size());
    for (const CGameWorld* world : worlds)
    {
        if (world) ids.push_back(std::to_string(world->GetId()));
    }
    std::sort(ids.begin(), ids.end());
    return ids;
}

std::vector<std::string> WorldIdsAndMapNames()
{
    std::vector<std::string> values = WorldIds();
    CServer* server = CServer::GetInstance();
    if (!server) return values;

    for (const CGameWorld* world : server->GetWorlds())
    {
        if (world && !world->GetMapName().empty()) values.push_back(world->GetMapName());
    }
    std::sort(values.begin(), values.end());
    values.erase(std::unique(values.begin(), values.end()), values.end());
    return values;
}

// 游戏线程采集世界和实体，发布补全快照给界面线程。
void CollectEntityRefs(std::vector<std::string>& stubs, std::vector<std::string>& refs)
{
    CServer* server = CServer::GetInstance();
    if (!server) return;

    for (const CGameWorld* world : server->GetWorlds())
    {
        if (!world) continue;
        const std::string world_id = std::to_string(world->GetId());
        stubs.push_back(world_id + ":");
        world->ForEachEntity([&](const CEntity* entity) {
            if (entity) refs.push_back(world_id + ":" + std::to_string(entity->Id()));
        });
    }
    std::sort(stubs.begin(), stubs.end());
    std::sort(refs.begin(), refs.end());
}

// 界面线程仅查询已发布快照；未输入世界时先显示世界前缀。
std::vector<std::string> EntityRefsFromSnapshot(std::string_view prefix, const SCompletionSnapshot& snapshot)
{
    const size_t separator = prefix.find(':');
    if (separator == std::string_view::npos) return snapshot.entity_ref_stubs;

    const std::string world_prefix(prefix.substr(0, separator + 1));
    std::vector<std::string> refs;
    for (const std::string& ref : snapshot.entity_refs)
    {
        if (ref.rfind(world_prefix, 0) == 0) refs.push_back(ref);
    }
    return refs;
}

std::string CompletionKindAt(const CConsole& console, const std::string& command, const std::string& input,
                             size_t argument_index)
{
    if (command == "equip")
    {
        const std::vector<std::string> tokens = SplitWhitespace(input);
        const bool has_slot = tokens.size() > 2 && IsUnsignedInteger(tokens[2]);
        if (argument_index == 0) return "target";
        if (argument_index == (has_slot ? 2u : 1u)) return "petal";
        if (argument_index == (has_slot ? 3u : 2u)) return "rarity";
        return {};
    }
    if (command == "say")
    {
        const std::vector<std::string> tokens = SplitWhitespace(input);
        if (argument_index == 0) return "channel";
        if (tokens.size() < 2) return {};

        std::string channel = tokens[1];
        std::transform(channel.begin(), channel.end(), channel.begin(),
                       [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
        if (channel == "local" && argument_index == 1) return "world";
        if (channel == "whisper" && argument_index == 1) return "player";
        if (channel == "server" && argument_index == 1) return "player";
        return {};
    }
    if (command == "weather")
    {
        const std::vector<std::string> tokens = SplitWhitespace(input);
        if (argument_index == 0) return "weather_action";
        if (argument_index == 1 && tokens.size() > 1)
        {
            std::string action = tokens[1];
            std::transform(action.begin(), action.end(), action.begin(),
                           [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
            if (action == "set") return "weather_type";
        }
        return {};
    }

    const auto schema = console.CommandCompletionSchema(command);
    if (!schema) return {};
    const std::vector<std::string> kinds = SplitWhitespace(std::string(*schema));
    return argument_index < kinds.size() ? kinds[argument_index] : std::string{};
}

std::vector<std::string> CompletionCandidates(std::string_view kind, std::string_view prefix, CConsole& console,
                                              const SCompletionSnapshot& snapshot)
{
    if (kind == "command") return console.CommandNames();
    if (kind == "config") return game_config::ConfigNames();
    if (kind == "rarity") return RarityNames();
    if (kind == "petal") return GetPetalNames();
    if (kind == "mob") return GetMobNames();
    if (kind == "player" || kind == "target")
    {
        std::vector<std::string> candidates = snapshot.players;
        std::vector<std::string> refs = EntityRefsFromSnapshot(prefix, snapshot);
        candidates.insert(candidates.end(), refs.begin(), refs.end());
        return candidates;
    }
    if (kind == "entity") return EntityRefsFromSnapshot(prefix, snapshot);
    if (kind == "world") return snapshot.world_ids;
    if (kind == "world_or_map") return snapshot.world_ids_and_maps;
    if (kind == "bool") return { "0", "1" };
    if (kind == "channel") return { "global", "local", "server", "whisper" };
    if (kind == "packs_action") return { "list", "inspect", "conflicts", "tree", "export", "enable", "disable", "preset", "diff", "validate", "fingerprint", "help" };
    if (kind == "weather_action") return { "status", "set", "env", "derive", "auto", "time" };
    if (kind == "weather_type") return { "clear", "cloudy", "rain", "fog" };
    return {};
}

std::vector<std::string> SplitWhitespace(const std::string& input)
{
    std::istringstream stream(input);
    std::vector<std::string> tokens;
    std::string token;
    while (stream >> token)
    {
        tokens.push_back(token);
    }
    return tokens;
}

} // namespace

SCompletionSnapshot CaptureConsoleTargets()
{
    SCompletionSnapshot snapshot;
    snapshot.players = GetPlayerNames();
    snapshot.world_ids = WorldIds();
    snapshot.world_ids_and_maps = WorldIdsAndMapNames();
    CollectEntityRefs(snapshot.entity_ref_stubs, snapshot.entity_refs);

    return snapshot;
}

std::vector<std::string> ConsoleMatches(CConsole& m_console, const std::string& input, size_t cursor_index,
                                        const SCompletionSnapshot& snapshot)
{
    if (!cursor_index || cursor_index > input.size()) return {};
    const size_t token_begin = input.rfind(' ', cursor_index - 1);
    const size_t replace_begin = (token_begin == std::string::npos) ? 0 : token_begin + 1;
    const std::string prefix = input.substr(replace_begin, cursor_index - replace_begin);
    if (prefix.empty() && replace_begin == 0) return {};

    std::vector<std::string> source;
    const std::string command = input.substr(0, input.find(' '));
    const size_t token_index = TokenIndexAt(input, replace_begin);
    if (token_index == 0) source = m_console.CommandNames();
    else
    {
        source = CompletionCandidates(CompletionKindAt(m_console, command, input, token_index - 1), prefix, m_console,
                                      snapshot);
    }
    std::vector<std::string> matches;
    std::string normalized_prefix = prefix;
    std::transform(normalized_prefix.begin(), normalized_prefix.end(), normalized_prefix.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    for (const std::string& candidate : source)
    {
        if (candidate.empty() ||
            std::any_of(candidate.begin(), candidate.end(), [](unsigned char c) { return c < 32 || c == 127; }))
            continue;
        std::string normalized_candidate = candidate;
        std::transform(normalized_candidate.begin(), normalized_candidate.end(), normalized_candidate.begin(),
                       [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
        if (normalized_candidate.rfind(normalized_prefix, 0) == 0) matches.push_back(candidate);
    }
    std::sort(matches.begin(), matches.end());
    return matches;
}
