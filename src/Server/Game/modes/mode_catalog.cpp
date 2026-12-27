#include "mode_catalog.h"
#include "../controllers/world_controller_factory.h"
#include "../controllers/deathmatch/deathmatch_controller.h"
#include "../../HotReload/snapshot_archive.h"
#include "../../../Shared/game_config.h"
#include <array>
#include <cmath>
#include <algorithm>
#include <fstream>
#include <initializer_list>
#include <stdexcept>

namespace
{
using namespace fbs::mode;
namespace fs = std::filesystem;
constexpr std::size_t max_bytes = 64 * 1024;

void Fields(json_t* obj, std::string_view path, std::initializer_list<std::string_view> allowed)
{
    if (!json_is_object(obj)) throw std::invalid_argument(std::string(path) + ": expected object");
    const char* key;
    json_t* value;
    json_object_foreach(obj, key, value)
        if (std::find(allowed.begin(), allowed.end(), key) == allowed.end())
            throw std::invalid_argument(std::string(path) + "." + key + ": unknown field");
}

std::string Text(const json_t* obj, const char* key)
{
    auto* value = json_object_get(obj, key);
    if (!json_is_string(value) || !json_string_length(value) || json_string_length(value) > 128)
        throw std::invalid_argument(std::string(key) + ": expected 1..128 bytes");
    return json_string_value(value);
}

int Number(const json_t* obj, const char* key, int maximum)
{
    auto* value = json_object_get(obj, key);
    if (!json_is_integer(value) || json_integer_value(value) <= 0 || json_integer_value(value) > maximum)
        throw std::invalid_argument(std::string(key) + ": expected integer 1.." + std::to_string(maximum));
    return static_cast<int>(json_integer_value(value));
}

SModePack Parse(json_t* root);

SModePack Read(const fs::path& file)
{
    std::ifstream input(file, std::ios::binary);
    if (!input) throw std::invalid_argument("cannot open");
    std::string bytes(max_bytes + 1, '\0');
    input.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    if (input.bad() || !input.eof()) throw std::invalid_argument("read failed or exceeds 64 KiB");
    json_error_t error{};
    std::unique_ptr<json_t, decltype(&json_decref)> root(
        json_loadb(bytes.data(), input.gcount(), JSON_REJECT_DUPLICATES, &error), json_decref);
    if (!root) throw std::invalid_argument(std::to_string(error.line) + ":" +
                                            std::to_string(error.column) + ": " + error.text);
    return Parse(root.get());
}

constexpr std::array triggers{"phase_start", "second", "zone_held", "player_defeated"};
constexpr std::array actions{"add_team_score", "add_round", "set_round", "add_player", "set_player"};

template<class E, size_t N>
E Choice(const std::array<const char*, N>& values, const std::string& value)
{
    const auto it = std::find(values.begin(), values.end(), value);
    if (it == values.end()) throw std::invalid_argument("unknown event or action: " + value);
    return static_cast<E>(it - values.begin());
}

int SignedValue(const json_t* obj, const char* key)
{
    auto* value = json_object_get(obj, key);
    if (!json_is_integer(value) || json_integer_value(value) < -1000000 || json_integer_value(value) > 1000000)
        throw std::invalid_argument(std::string(key) + ": expected integer within +/-1000000");
    return static_cast<int>(json_integer_value(value));
}

TVars Variables(json_t* obj)
{
    if (!json_is_object(obj) || json_object_size(obj) > 16) throw std::invalid_argument("invalid variables");
    TVars vars;
    const char* key;
    json_t* item;
    json_object_foreach(obj,key,item) vars.emplace(key,SignedValue(obj,key));
    return vars;
}

SRule ParseRule(json_t* rule)
{
    Fields(rule,"rule",{"when","if","then"});
    auto* condition = json_object_get(rule,"if");
    auto* action = json_object_get(rule,"then");
    Fields(condition,"if",{"zone","remaining_ms_lte","round_gte","player_gte"});
    Fields(action,"then",{"action","variable","value"});
    SRule r;
    r.when = Choice<ETrigger>(triggers,Text(rule,"when"));
    if (json_object_get(condition,"zone")) r.zone = Text(condition,"zone");
    if (json_object_get(condition,"remaining_ms_lte"))
        r.remaining_ms_lte = Number(condition,"remaining_ms_lte",86400000);
    const auto read_test = [&](const char* key, std::string& name, int& minimum) {
        if (auto* test = json_object_get(condition,key))
        {
            Fields(test,key,{"variable","value"});
            name = Text(test,"variable");
            minimum = SignedValue(test,"value");
        }
    };
    read_test("round_gte",r.round_gte,r.round_min);
    read_test("player_gte",r.player_gte,r.player_min);
    r.action = Choice<EAction>(actions,Text(action,"action"));
    if (json_object_get(action,"variable")) r.variable = Text(action,"variable");
    r.value = SignedValue(action,"value");
    return r;
}

void ReadTeamPack(json_t* root, SModePack& pack)
{
    auto* teams = json_object_get(root,"teams");
    Fields(teams,"teams",{"count","respawn_ms"});
    if (Number(teams,"count",2) != 2) throw std::invalid_argument("expected two teams");
    pack.respawn_ms = Number(teams,"respawn_ms",60000);
    auto* vars = json_object_get(root,"variables");
    Fields(vars,"variables",{"round","player"});
    pack.round = Variables(json_object_get(vars,"round"));
    pack.player = Variables(json_object_get(vars,"player"));
    auto* zones = json_object_get(root,"zones");
    auto* phases = json_object_get(root,"phases");
    if (!json_is_array(zones) || json_array_size(zones)>8 || !json_is_array(phases) || json_array_size(phases)>8)
        throw std::invalid_argument("expected up to eight zones and phases");
    size_t i;
    json_t* item;
    json_array_foreach(zones,i,item)
    {
        Fields(item,"zone",{"id","x","y","radius"});
        pack.zones.push_back({Text(item,"id"),SignedValue(item,"x"),SignedValue(item,"y"),Number(item,"radius",10000)});
    }
    json_array_foreach(phases,i,item)
    {
        Fields(item,"phase",{"id","duration_ms","on_timeout","victory","rules"});
        auto* timeout = json_object_get(item,"on_timeout");
        Fields(timeout,"on_timeout",{"action"});
        const auto action = Text(timeout,"action");
        SPhase phase{Text(item,"id"),std::chrono::milliseconds(Number(item,"duration_ms",86400000)),
            action == "next_phase" ? ETimeout::NextPhase :
            action == "finish_round" ? ETimeout::FinishRound : ETimeout::Unspecified};
        if (auto* victory = json_object_get(item,"victory"))
        {
            Fields(victory,"victory",{"type","score_limit"});
            if (Text(victory,"type") != "team_score") throw std::invalid_argument("expected team_score");
            phase.victory = EVictory::TeamScore;
            phase.score_limit = Number(victory,"score_limit",1000000);
        }
        auto* rules = json_object_get(item,"rules");
        if (!json_is_array(rules) || json_array_size(rules)>16) throw std::invalid_argument("invalid rules");
        for (size_t j=0; j<json_array_size(rules); ++j) phase.rules.push_back(ParseRule(json_array_get(rules,j)));
        pack.phases.push_back(std::move(phase));
    }
}

CJsonOwner WriteVariables(const TVars& vars)
{
    auto obj = MakeJsonObject();
    for (const auto& [key,value] : vars) CSnapshotWriter(obj.get()).Field(key,value);
    return obj;
}

CJsonOwner WriteTeamPack(const SModePack& pack)
{
    auto data = MakeJsonObject();
    CSnapshotWriter root(data.get());
    root.Field("format",2);
    root.Field("id",pack.id);
    root.Field("revision",pack.revision);
    root.Node("worlds",json_pack("{s:{s:s}}","arena","controller",pack.controller.c_str()));
    root.Node("teams",json_pack("{s:i,s:i}","count",2,"respawn_ms",pack.respawn_ms));
    root.Node("variables",json_pack("{s:o,s:o}","round",WriteVariables(pack.round).release(),
                                   "player",WriteVariables(pack.player).release()));
    auto zones = MakeJsonArray();
    for (const auto& z : pack.zones)
        AppendJson(zones.get(),json_pack("{s:s,s:i,s:i,s:i}","id",z.id.c_str(),"x",z.x,"y",z.y,"radius",z.radius));
    root.Node("zones",zones.release());
    auto phases = MakeJsonArray();
    for (const auto& phase : pack.phases)
    {
        auto item = MakeJsonObject();
        CSnapshotWriter out(item.get());
        out.Field("id",phase.id);
        out.Field("duration_ms",static_cast<int>(phase.duration.count()));
        out.Node("on_timeout",json_pack("{s:s}","action",phase.on_timeout == ETimeout::NextPhase ? "next_phase" : "finish_round"));
        if (phase.score_limit) out.Node("victory",json_pack("{s:s,s:i}","type","team_score","score_limit",int(phase.score_limit)));
        auto rules = MakeJsonArray();
        for (const auto& r : phase.rules)
        {
            auto condition = MakeJsonObject(), action = MakeJsonObject();
            CSnapshotWriter test(condition.get()), then(action.get());
            if (!r.zone.empty()) test.Field("zone",r.zone);
            if (r.remaining_ms_lte) test.Field("remaining_ms_lte",r.remaining_ms_lte);
            if (!r.round_gte.empty()) test.Node("round_gte",json_pack("{s:s,s:i}","variable",r.round_gte.c_str(),"value",r.round_min));
            if (!r.player_gte.empty()) test.Node("player_gte",json_pack("{s:s,s:i}","variable",r.player_gte.c_str(),"value",r.player_min));
            then.Field("action",actions.at(static_cast<size_t>(r.action)));
            then.Field("value",r.value);
            if (!r.variable.empty()) then.Field("variable",r.variable);
            AppendJson(rules.get(),json_pack("{s:s,s:o,s:o}","when",triggers.at(static_cast<size_t>(r.when)),
                       "if",condition.release(),"then",action.release()));
        }
        out.Node("rules",rules.release());
        AppendJson(phases.get(),item.release());
    }
    root.Node("phases",phases.release());
    return data;
}

SModePack Parse(json_t* root)
{
    SModePack pack;
    pack.format = Number(root, "format", 2);
    if (pack.format == 2) Fields(root,"pack",{"format","id","revision","worlds","phases","teams","zones","variables"});
    else Fields(root, "pack", {"format", "id", "revision", "worlds", "phases"});
    pack.id = Text(root, "id");
    if (pack.id == CModeCatalog::manual_id) throw std::invalid_argument("id: reserved for manual settings");
    pack.revision = Number(root, "revision", 2147483647);
    auto* worlds = json_object_get(root, "worlds");
    Fields(worlds, "worlds", {"arena"});
    auto* arena = json_object_get(worlds, "arena");
    Fields(arena, "worlds.arena", {"controller"});
    pack.controller = Text(arena, "controller");
    if (pack.format == 2) { ReadTeamPack(root,pack); return pack; }
    auto* phases = json_object_get(root, "phases");
    if (!json_is_array(phases) || json_array_size(phases) != 1)
        throw std::invalid_argument("phases: deathmatch requires one play phase");
    auto* play = json_array_get(phases, 0);
    Fields(play, "phases[0]", {"id", "duration_ms", "on_timeout", "victory", "rules"});
    auto* timeout = json_object_get(play, "on_timeout");
    Fields(timeout, "on_timeout", {"action"});
    if (Text(timeout, "action") != "finish_round" || Text(play, "id") != "play")
        throw std::invalid_argument("phases[0]: expected play with finish_round");
    const int ms = Number(play, "duration_ms", CDeathmatchController::max_round_seconds * 1000);
    if (ms % 1000) throw std::invalid_argument("duration_ms: expected whole seconds");
    SPhase phase{"play", std::chrono::milliseconds(ms), ETimeout::FinishRound};
    if (auto* victory = json_object_get(play, "victory"))
    {
        Fields(victory, "victory", {"type", "score_limit"});
        if (Text(victory, "type") != "score_race") throw std::invalid_argument("victory.type: expected score_race");
        phase.victory = EVictory::ScoreRace;
        phase.score_limit = Number(victory, "score_limit", CDeathmatchController::max_score_limit);
    }
    if (auto* rules = json_object_get(play, "rules"))
    {
        if (!json_is_array(rules) || json_array_size(rules) != 1)
            throw std::invalid_argument("phases[0].rules: expected one elimination rule");
        auto* rule = json_array_get(rules, 0);
        Fields(rule, "rules[0]", {"when", "if", "then"});
        auto* condition = json_object_get(rule, "if");
        auto* action = json_object_get(rule, "then");
        Fields(condition, "rules[0].if", {"remaining_ms_lte"});
        Fields(action, "rules[0].then", {"action", "target", "value"});
        if (Text(rule, "when") != "player_defeated" || Text(action, "action") != "add_score" ||
            Text(action, "target") != "attacker")
            throw std::invalid_argument("rules[0]: expected player_defeated and add_score for attacker");
        phase.bonus = SEliminationBonus{std::chrono::milliseconds(Number(condition, "remaining_ms_lte", ms)),
                                        static_cast<std::uint32_t>(Number(action, "value", 100))};
    }
    pack.phases.push_back(std::move(phase));
    return pack;
}
}

CModeCatalog::Definition CModeCatalog::Find(std::string_view id) const
{
    const auto it = m_entries.find(id);
    return it == m_entries.end() ? nullptr : it->second;
}

bool CModeCatalog::Load(const fs::path& directory, std::chrono::milliseconds step, std::string& error)
{
    error.clear();
    auto current = directory;
    try
    {
        std::vector<fs::path> files;
        for (const auto& entry : fs::directory_iterator(directory))
        {
            if (entry.path().extension() != ".json") continue;
            if (files.size() >= 256) throw std::invalid_argument("too many packs (max 256)");
            if (entry.is_symlink() || !entry.is_regular_file())
                throw std::invalid_argument(entry.path().filename().string() + ": expected regular file");
            files.push_back(entry.path());
        }
        if (files.empty()) throw std::invalid_argument("no .json packs");
        std::sort(files.begin(), files.end());
        decltype(m_entries) next;
        for (const auto& file : files)
        {
            current = file;
            const auto pack = Read(file);
            std::string reason;
            auto definition = Compile(pack, step, reason);
            if (!definition) throw std::invalid_argument(reason);
            if (!next.emplace(pack.id, std::move(definition)).second)
                throw std::invalid_argument("duplicate id " + pack.id);
            if (auto old = Find(pack.id))
            {
                const auto& before = old->Pack();
                if (pack.revision < before.revision || (pack.revision == before.revision && pack != before))
                    throw std::invalid_argument(pack.id + ": increase revision for changed rules");
                if (pack.revision == before.revision && old->Step() == step) next.at(pack.id) = old;
            }
        }
        m_entries.swap(next);
        return true;
    }
    catch (const std::filesystem::filesystem_error& e) { error = e.what(); }
    catch (const std::invalid_argument& e) { error = current.string() + ": " + e.what(); }
    return false;
}

CModeCatalog::Definition CModeCatalog::Compile(const SModePack& pack, std::chrono::milliseconds step,
                                                std::string& error)
{
    constexpr std::string_view keys[]{world_controller_keys::deathmatch};
    CGameMode::Catalog catalog;
    if (!CGameMode::Compile({&pack, 1}, keys, step, catalog, error)) return {};
    return catalog.front();
}

int CModeCatalog::StepMs()
{
    const float dt = game_config::server_fixed_dt;
    if (!std::isfinite(dt) || dt <= 0.f || dt > 86400.f) return 0;
    const int ms = static_cast<int>(std::round(static_cast<double>(dt) * 1000.0));
    return static_cast<float>(ms / 1000.0) == dt ? ms : 0;
}

bool CModeCatalog::Matches(const CGameMode& mode, std::string_view controller, const CControllerParams& params)
{
    const auto& phase = mode.Pack().phases.back();
    return mode.Pack().controller == controller && mode.Step().count() == StepMs() &&
           params.Get("round_seconds") == std::to_string(mode.Pack().Seconds()) &&
           params.Get("score_limit") == std::to_string(phase.score_limit);
}

void CModeCatalog::CaptureSelection(const CGameMode& mode, CSnapshotWriter& writer)
{
    const auto& pack = mode.Pack();
    if (pack.format == 2)
    {
        writer.Node("mode_pack",WriteTeamPack(pack).release());
        writer.Field("mode_step_ms",static_cast<int>(mode.Step().count()));
        return;
    }
    const auto& phase = pack.phases.front();
    CJsonOwner data(json_pack("{s:i,s:s,s:i,s:{s:{s:s}},s:[{s:s,s:i,s:{s:s}}]}",
        "format", static_cast<int>(pack.format), "id", pack.id.c_str(), "revision", static_cast<int>(pack.revision),
        "worlds", "arena", "controller", pack.controller.c_str(), "phases", "id", phase.id.c_str(),
        "duration_ms", static_cast<int>(phase.duration.count()), "on_timeout", "action", "finish_round"));
    if (!data) throw std::runtime_error("Cannot encode selected mode");
    if (phase.score_limit && json_object_set_new(json_array_get(json_object_get(data.get(), "phases"), 0),
        "victory", json_pack("{s:s,s:i}", "type", "score_race", "score_limit", static_cast<int>(phase.score_limit))))
        throw std::runtime_error("Cannot encode selected score rule");
    if (phase.bonus)
    {
        auto* rules = json_pack("[{s:s,s:{s:i},s:{s:s,s:s,s:i}}]",
            "when", "player_defeated", "if", "remaining_ms_lte",
            static_cast<int>(phase.bonus->remaining_at_most.count()), "then", "action", "add_score",
            "target", "attacker", "value", static_cast<int>(phase.bonus->extra_points));
        if (!rules || json_object_set_new(json_array_get(json_object_get(data.get(), "phases"), 0), "rules", rules))
            throw std::runtime_error("Cannot encode selected bonus rule");
    }
    writer.Node("mode_pack", data.release());
    writer.Field("mode_step_ms", static_cast<int>(mode.Step().count()));
}

bool CModeCatalog::ReadSelection(const CSnapshotReader& data, std::uint32_t version,
                                 const CControllerParams& params, Definition& result, std::string& error)
{
    result.reset();
    if (version == 1 && !data.Has("mode_pack") && !data.Has("mode_step_ms")) return true;
    if (version != 2 || !json_is_object(data.Node("mode_pack")) || !json_is_integer(data.Node("mode_step_ms")) ||
        data.Int("mode_step_ms") != StepMs())
    { error = "Invalid waiting mode pack version, definition or step"; return false; }
    try
    {
        const auto pack = Parse(const_cast<json_t*>(data.Node("mode_pack")));
        auto compiled = Compile(pack, std::chrono::milliseconds(StepMs()), error);
        if (!compiled) return false;
        if (!Matches(*compiled, data.String("game_controller_key"), params))
        { error = "Selected mode and waiting parameters disagree"; return false; }
        result = compiled;
        return true;
    }
    catch (const std::invalid_argument& e) { error = std::string("Invalid waiting mode: ") + e.what(); return false; }
}

void CModeCatalog::WriteTeamRound(const CGameMode& mode, const STeamState& state, CSnapshotWriter& out)
{
    out.Node("definition",WriteTeamPack(mode.Pack()).release());
    out.Node("round_vars",WriteVariables(state.round).release());
    auto roster = MakeJsonArray();
    for (const auto& [id,player] : state.players)
        AppendJson(roster.get(),json_pack("{s:s,s:i,s:i,s:o}", "character",id.c_str(),"side",player.side,
            "respawn_steps",player.respawn_steps,"vars",WriteVariables(player.variables).release()));
    out.Node("roster",roster.release());
}

CModeCatalog::Definition CModeCatalog::ReadTeamRound(const CSnapshotReader& saved, STeamState& state)
{
    const auto pack = Parse(const_cast<json_t*>(saved.Node("definition")));
    std::string error;
    auto mode = Compile(pack,std::chrono::milliseconds(StepMs()),error);
    if (!mode || pack.format != 2) throw std::invalid_argument("invalid team definition " + error);
    state.round = Variables(const_cast<json_t*>(saved.Node("round_vars")));
    auto* roster = saved.Node("roster");
    if (!json_is_array(roster) || json_array_size(roster)>256) throw std::invalid_argument("invalid roster");
    for (size_t i=0; i<json_array_size(roster); ++i)
    {
        auto* row = json_array_get(roster,i);
        Fields(row,"participant",{"character","side","respawn_steps","vars"});
        auto* id = json_object_get(row,"character");
        if (!json_is_string(id) || json_string_length(id)>256 || json_string_length(id)!=std::string_view(json_string_value(id)).size() ||
            !state.players.emplace(json_string_value(id),SParticipant{Number(row,"side",2),SignedValue(row,"respawn_steps"),
                Variables(json_object_get(row,"vars"))}).second) throw std::invalid_argument("invalid or duplicate participant");
    }
    if (!CGameSession::ValidTeamState(pack,state,StepMs())) throw std::invalid_argument("invalid team progress");
    return mode;
}
