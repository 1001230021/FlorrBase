#include "hot_reload_snapshot_internal.h"

namespace hot_reload_snapshot_detail
{
CJsonOwner CaptureRng(CServer&, std::string&)
{
    CJsonOwner result = MakeJsonObject();
    CSnapshotWriter writer(result.get());
    std::ostringstream global_rng;
    global_rng << GetRng();
    writer.Field("global_mt19937", global_rng.str());
    std::ostringstream zone_rng;
    zone_rng << ZoneMobRng();
    writer.Field("zone_mt19937", zone_rng.str());
    return result;
}

bool RestoreWeatherDiurnal(CServer& server, const json_t* data, std::uint32_t version,
                           ESnapshotRestorePhase phase, std::string& error)
{
    if (phase != ESnapshotRestorePhase::RestoreState) return true;
    auto* weather = server.Extensions().Globals().Find<CWeatherExtension>();
    return weather && RestoreWeatherSnapshot(*weather, data, version, error);
}

CJsonOwner CaptureExtensions(CServer& server, std::string&)
{
    auto result = MakeJsonObject();
    CSnapshotWriter writer(result.get());
    server.Extensions().CaptureSnapshot(writer);
    return result;
}

bool RestoreExtensions(CServer& server, const json_t* data, std::uint32_t version,
                       ESnapshotRestorePhase phase, std::string& error)
{
    if (phase != ESnapshotRestorePhase::RestoreState) return true;
    return server.Extensions().RestoreSnapshot(CSnapshotReader(data), version, server.GetWorlds(), error);
}

bool MigrateWeatherDiurnal(std::uint32_t from_version, json_t* data, std::string& error)
{
    if (from_version < 1 || from_version > 3 || !json_is_object(data))
    {
        error = "Cannot migrate weather-diurnal section from version " + std::to_string(from_version);
        return false;
    }

    CSnapshotWriter writer(data);
    if (from_version == 1)
    {
        writer.UInt64("environment_revision", 1);
        const SMeteorology defaults;
        writer.Field("humidity", defaults.humidity);
        writer.Field("wind_direction_degrees", defaults.wind_direction_degrees);
        writer.Field("wind_speed", defaults.wind_speed);
        writer.Field("temperature_celsius", defaults.temperature_celsius);
        writer.Field("has_forced_weather", false);
        writer.Field("has_meteorology_override", false);
    }

    // 将旧版离散天气及过渡比例转换为版本 4 的分天气强度。
    {
        CSnapshotReader reader(data);
        const int weather_from = reader.Int("weather_from", static_cast<int>(EWeatherType::Clear));
        const int weather_to = reader.Int("weather_to", static_cast<int>(EWeatherType::Clear));
        const float transition = reader.Float("weather_transition", 1.f);
        float intensity[weather_type_count] = {};
        if (IsKnownWeatherType(static_cast<EWeatherType>(weather_from)))
            intensity[weather_from] = 1.f - transition;
        if (IsKnownWeatherType(static_cast<EWeatherType>(weather_to)))
            intensity[weather_to] = transition;
        for (int value = 0; value < static_cast<int>(EWeatherType::Count); ++value)
            writer.Field("weather_intensity_" + std::to_string(value), intensity[value]);
        writer.Field("has_forced_intensity", false);
    }

    writer.Field("day_duration_seconds", static_cast<double>(game_config::weather_diurnal_day_duration));
    return true;
}

CJsonOwner CaptureTitanForgeCooldowns(CServer& server, std::string& error)
{
    CJsonOwner entries = MakeJsonArray();
    if (!entries)
    {
        error = "Failed to allocate Titan forge cooldown array";
        return {};
    }

    const auto& deadlines = server.GetTitanForgeDeadlines();
    const auto now = SFrameTime::utc_clock::now();
    for (std::size_t i = static_cast<std::size_t>(EPetalType::None) + 1; i < deadlines.size(); ++i)
    {
        const auto remaining = static_cast<float>(SUtcDeadline{deadlines[i]}.Remaining(now));
        if (remaining <= 0.f) continue;
        CJsonOwner entry = MakeJsonObject();
        if (!entry)
        {
            error = "Failed to allocate Titan forge cooldown entry";
            return {};
        }
        CSnapshotWriter writer(entry.get());
        writer.Field("type", static_cast<int>(i));
        writer.Field("remaining_seconds", remaining);
        writer.Int64("deadline_utc_ms", deadlines[i]);
        if (!AppendJson(entries.get(), entry.release()))
        {
            error = "Failed to append Titan forge cooldown entry";
            return {};
        }
    }
    return entries;
}

bool RestoreTitanForgeCooldowns(CServer& server, const json_t* data, std::uint32_t version,
                                ESnapshotRestorePhase phase, std::string& error)
{
    if (version != 1 && version != 2)
    {
        error = "Unsupported Titan forge cooldown section version " + std::to_string(version);
        return false;
    }
    if (phase != ESnapshotRestorePhase::CreateObjects) return true;
    if (!json_is_array(data))
    {
        error = "Titan forge cooldown section must be an array";
        return false;
    }

    CServer::TTitanForgeCooldowns cooldowns{};
    CServer::TTitanForgeDeadlines deadlines{};
    std::unordered_set<int> seen_types;
    if (!CheckSnapshotArrayLimit(data, max_snapshot_array_entries, "Titan forge cooldown list", error)) return false;
    const size_t count = json_array_size(data);
    for (size_t i = 0; i < count; ++i)
    {
        CSnapshotReader reader(json_array_get(data, i));
        const json_t* type_value = reader.Node("type");
        const json_t* remaining_value = reader.Node("remaining_seconds");
        const int type = reader.Int("type", -1);
        const float remaining = reader.Float("remaining_seconds", -1.f);
        if (!reader.IsValid() || !json_is_integer(type_value) || !json_is_number(remaining_value) ||
            !IsKnownPetalTypeId(type) || !std::isfinite(remaining) || remaining < 0.f)
        {
            error = "Invalid Titan forge cooldown entry at index " + std::to_string(i);
            return false;
        }
        if (!seen_types.insert(type).second)
        {
            error = "Duplicate Titan forge cooldown type " + std::to_string(type);
            return false;
        }
        cooldowns[static_cast<std::size_t>(type)] = remaining;
        if (version >= 2)
        {
            const auto deadline = reader.Int64("deadline_utc_ms", -1);
            if (!json_is_string(reader.Node("deadline_utc_ms")) || deadline < 0)
            { error = "Invalid Titan forge UTC deadline at index " + std::to_string(i); return false; }
            deadlines[static_cast<std::size_t>(type)] = deadline;
        }
    }
    if (version >= 2) server.RestoreTitanForgeDeadlines(std::move(deadlines));
    else server.RestoreTitanForgeCooldowns(std::move(cooldowns));
    return true;
}

bool MigrateTitanForgeCooldowns(std::uint32_t from_version, json_t* data, std::string& error)
{
    if (from_version != 1 || !json_is_array(data) ||
        !CheckSnapshotArrayLimit(data, max_snapshot_array_entries, "Titan forge cooldown list", error))
    {
        if (error.empty()) error = "Unsupported legacy Titan forge cooldown section";
        return false;
    }
    const auto now = SFrameTime::utc_clock::now();
    for (std::size_t i = 0; i < json_array_size(data); ++i)
    {
        json_t* entry = json_array_get(data, i);
        const CSnapshotReader reader(entry);
        const float remaining = reader.Float("remaining_seconds", -1.f);
        if (!reader.IsValid() || !json_is_number(reader.Node("remaining_seconds")) ||
            !std::isfinite(remaining) || remaining < 0.f)
        { error = "Invalid legacy Titan forge cooldown entry"; return false; }
        CSnapshotWriter(entry).Int64("deadline_utc_ms", SUtcDeadline::After(remaining, now).unix_ms);
    }
    return true;
}

bool RestoreRng(CServer&, const json_t* data, std::uint32_t version, ESnapshotRestorePhase phase, std::string& error)
{
    if (version != 1)
    {
        error = "Unsupported RNG section version " + std::to_string(version);
        return false;
    }
    // 工厂重建会消耗随机数，待对象和引用恢复后再恢复随机流。
    if (phase != ESnapshotRestorePhase::RebuildDerivedData) return true;
    CSnapshotReader reader(data);
    std::istringstream global_rng(reader.String("global_mt19937"));
    global_rng >> GetRng();
    std::istringstream zone_rng(reader.String("zone_mt19937"));
    zone_rng >> ZoneMobRng();
    if (!global_rng || !zone_rng)
    {
        error = "Snapshot contains an invalid RNG state";
        return false;
    }
    return true;
}

CJsonOwner CaptureWorldTopology(CServer& server, std::string& error)
{
    IWorldModule* module = server.GetWorldModule();
    if (!module) { error = "World module unavailable"; return {}; }
    if (module->HasPendingEliminations())
    { error = "Cannot snapshot uncommitted deathmatch eliminations"; return {}; }
    const auto topology = module->CaptureTopology();
    CJsonOwner result = MakeJsonObject();
    CSnapshotWriter writer(result.get());
    writer.Field("main_world", topology.main_world);
    CJsonOwner worlds = MakeJsonArray();
    for (const auto& world : topology.worlds)
    {
        CJsonOwner value = MakeJsonObject();
        CSnapshotWriter entry(value.get());
        entry.Field("id", world.id);
        entry.UInt64("generation", world.generation);
        entry.Field("map_path", world.map_path);
        entry.Field("persistent_public", world.persistent_public);
        AppendJson(worlds.get(), value.release());
    }
    writer.Node("worlds", worlds.release());
    CJsonOwner rooms = MakeJsonArray();
    for (const auto& room : topology.rooms)
    {
        CJsonOwner value = MakeJsonObject();
        CSnapshotWriter entry(value.get());
        entry.Field("code", room.code);
        entry.Field("active_world", room.active_world);
        entry.Field("waiting_world", room.waiting_world);
        entry.Field("empty_seconds", room.empty_seconds);
        if (room.mode)
        {
            const auto& mode = *room.mode;
            auto node = MakeJsonObject();
            CSnapshotWriter saved(node.get());
            saved.Field("id", mode.id);
            saved.Field("revision", mode.revision);
            if (mode.pack_format) saved.Field("pack_format", mode.pack_format);
            if (mode.team_mode) CModeCatalog::WriteTeamRound(*mode.team_mode, mode.teams, saved);
            if (mode.bonus)
            {
                saved.Field("bonus_window_ms", static_cast<int>(mode.bonus->remaining_at_most.count()));
                saved.Field("bonus_points", mode.bonus->extra_points);
            }
            saved.UInt64("generation", mode.generation);
            saved.Field("seconds", mode.seconds);
            saved.Field("step_ms", mode.step_ms);
            saved.Field("completed", mode.completed);
            if (mode.score_limit)
            {
                if (mode.scores.size() > max_snapshot_players)
                { error = "Too many deathmatch scores for snapshot"; return {}; }
                saved.Field("score_limit", mode.score_limit);
                auto scores = MakeJsonArray();
                for (const auto& [id, points] : mode.scores)
                {
                    auto item = MakeJsonObject();
                    CSnapshotWriter row(item.get());
                    row.Field("character", id);
                    row.Field("points", points);
                    AppendJson(scores.get(), item.release());
                }
                saved.Node("scores", scores.release());
            }
            entry.Node("mode", node.release());
        }
        AppendJson(rooms.get(), value.release());
    }
    writer.Node("rooms", rooms.release());
    CJsonOwner mounts = MakeJsonArray();
    for (const auto& mount : topology.mounts)
    {
        CJsonOwner value = MakeJsonObject(); CSnapshotWriter entry(value.get());
        entry.Field("parent_id", mount.parent.id); entry.UInt64("parent_generation", mount.parent.generation);
        entry.Field("child_id", mount.child.id); entry.UInt64("child_generation", mount.child.generation);
        entry.Field("entrance_id", mount.entrance.id); entry.UInt64("entrance_generation", mount.entrance.generation);
        entry.Field("return_position", mount.return_position); entry.Field("empty_seconds", mount.empty_seconds);
        CJsonOwner participants = MakeJsonArray();
        for (const auto& participant : mount.participants)
        {
            CJsonOwner item = MakeJsonObject(); CSnapshotWriter participant_writer(item.get());
            participant_writer.Field("id", participant.id); participant_writer.UInt64("generation", participant.generation);
            participant_writer.Field("account", participant.account); AppendJson(participants.get(), item.release());
        }
        entry.Node("participants", participants.release()); AppendJson(mounts.get(), value.release());
    }
    writer.Node("mounts", mounts.release());
    return result;
}

bool ReadWorldTopology(const json_t* data, IWorldModule::STopologySnapshot& result, std::string& error)
{
    CSnapshotReader reader(data);
    if (!reader.IsValid() || !CheckSnapshotArrayLimit(reader.Node("worlds"), max_snapshot_worlds, "Topology worlds", error) ||
        !CheckSnapshotArrayLimit(reader.Node("rooms"), max_snapshot_worlds, "Topology rooms", error))
    { if (error.empty()) error = "Invalid world topology"; return false; }
    result.main_world = reader.UInt32("main_world", IWorldModule::SWorldRef::invalid_id);
    const json_t* worlds = reader.Node("worlds");
    for (size_t i = 0; i < json_array_size(worlds); ++i)
    {
        CSnapshotReader entry(json_array_get(worlds, i));
        result.worlds.push_back({entry.UInt32("id", IWorldModule::SWorldRef::invalid_id),
                                entry.UInt64("generation"), entry.String("map_path"), entry.Bool("persistent_public", false)});
    }
    const json_t* rooms = reader.Node("rooms");
    for (size_t i = 0; i < json_array_size(rooms); ++i)
    {
        CSnapshotReader entry(json_array_get(rooms, i));
        result.rooms.push_back({entry.Int("code"), entry.UInt32("active_world", IWorldModule::SWorldRef::invalid_id),
                               entry.UInt32("waiting_world", IWorldModule::SWorldRef::invalid_id), entry.Float("empty_seconds")});
        if (entry.Has("mode"))
        {
            CSnapshotReader saved(entry.Node("mode"));
            if (!saved.IsValid() || !json_is_integer(saved.Node("revision")) ||
                !json_is_integer(saved.Node("seconds")) || !json_is_integer(saved.Node("step_ms")) ||
                !json_is_integer(saved.Node("completed")))
            { error = "Malformed room mode progress"; return false; }
            result.rooms.back().mode = IWorldModule::SModeProgress{
                saved.String("id"), saved.UInt32("revision"), saved.UInt64("generation"),
                saved.Int("seconds"), saved.Int("step_ms"), saved.Int("completed", -1)};
            auto& progress = *result.rooms.back().mode;
            if (saved.Has("pack_format"))
            {
                if (!json_is_integer(saved.Node("pack_format")) || (saved.Int("pack_format") != 1 && saved.Int("pack_format") != 2))
                { error = "Invalid frozen mode format"; return false; }
                progress.pack_format = saved.Int("pack_format");
            }
            if (progress.pack_format == 2)
            {
                try { progress.team_mode = CModeCatalog::ReadTeamRound(saved,progress.teams); }
                catch (const std::invalid_argument& e) { error = e.what(); return false; }
            }
            else if (saved.Has("roster") || saved.Has("definition") || saved.Has("round_vars"))
            { error = "Team data requires format 2"; return false; }
            if (saved.Has("bonus_window_ms") || saved.Has("bonus_points"))
            {
                if (!progress.pack_format || !json_is_integer(saved.Node("bonus_window_ms")) ||
                    !json_is_integer(saved.Node("bonus_points")))
                { error = "Malformed mode bonus"; return false; }
                progress.bonus = fbs::mode::SEliminationBonus{
                    std::chrono::milliseconds(saved.Int("bonus_window_ms")), saved.UInt32("bonus_points")};
            }
            if (progress.pack_format ? saved.Has("score_limit") : progress.revision == 2)
            {
                const auto* scores = saved.Node("scores");
                progress.score_limit = saved.Int("score_limit", 0);
                if (!json_is_integer(saved.Node("score_limit")) || progress.score_limit <= 0 ||
                    !json_is_array(scores) || json_array_size(scores) > max_snapshot_players)
                { error = "Malformed deathmatch score table"; return false; }
                for (size_t j = 0; j < json_array_size(scores); ++j)
                {
                    CSnapshotReader row(json_array_get(scores, j));
                    const auto id = row.String("character");
                    if (!json_is_string(row.Node("character")) || json_string_length(row.Node("character")) != id.size() ||
                        !json_is_integer(row.Node("points")) ||
                        !progress.scores.emplace(id, row.UInt32("points")).second)
                    { error = "Malformed or duplicate deathmatch score"; return false; }
                }
            }
            else if (saved.Has("score_limit") || saved.Has("scores"))
            { error = "Unexpected score fields for timer"; return false; }
        }
    }
    const json_t* mounts = reader.Node("mounts");
    if (mounts && !CheckSnapshotArrayLimit(mounts, 256, "Mounted worlds", error)) return false;
    for (size_t i = 0; i < json_array_size(mounts); ++i)
    {
        CSnapshotReader entry(json_array_get(mounts, i)); IWorldModule::STopologySnapshot::SMount mount;
        mount.parent = {entry.UInt32("parent_id"), entry.UInt64("parent_generation")};
        mount.child = {entry.UInt32("child_id"), entry.UInt64("child_generation")};
        mount.entrance = {entry.Int("entrance_id", -1), entry.UInt64("entrance_generation"), mount.parent.id, mount.parent.generation};
        mount.return_position = entry.Vector2("return_position"); mount.empty_seconds = entry.Float("empty_seconds");
        const json_t* participants = entry.Node("participants");
        if (!CheckSnapshotArrayLimit(participants, 1024, "Mounted-world participants", error)) return false;
        for (size_t j = 0; j < json_array_size(participants); ++j)
        {
            CSnapshotReader item(json_array_get(participants, j));
            mount.participants.push_back({item.UInt32("id"), item.UInt64("generation"), item.String("account")});
        }
        result.mounts.push_back(std::move(mount));
    }
    // Older topology versions have no public-area marker. Migrate only known
    // built-in open areas, excluding every registered room and mounted child.
    for (std::size_t i = 0; i < result.worlds.size(); ++i)
    {
        if (CSnapshotReader(json_array_get(worlds, i)).Has("persistent_public")) continue;
        auto& world = result.worlds[i];
        const bool declared = std::any_of(map_declarations::kMaps.begin(), map_declarations::kMaps.end(), [&](const auto& map) {
            return map.map_path == world.map_path && map.controller_key == world_controller_keys::open;
        });
        const bool transient = std::any_of(result.rooms.begin(), result.rooms.end(), [&](const auto& room) {
            return room.active_world == world.id || room.waiting_world == world.id;
        }) || std::any_of(result.mounts.begin(), result.mounts.end(), [&](const auto& mount) { return mount.child.id == world.id; });
        world.persistent_public = declared && !transient;
    }
    return true;
}

bool RestoreWorldTopology(CServer& server, const json_t* data, std::uint32_t version,
                          ESnapshotRestorePhase phase, std::string& error)
{
    if (version != 1 && version != 2 && version != 3 && version != 4 && version != 5 && version != 6) { error = "Unsupported world topology version"; return false; }
    if (phase != ESnapshotRestorePhase::CreateObjects) return true;
    IWorldModule::STopologySnapshot topology;
    return server.GetWorldModule() && ReadWorldTopology(data, topology, error) &&
           server.GetWorldModule()->RestoreTopology(topology, error);
}

bool MigrateWorldTopology(std::uint32_t version, json_t* data, std::string& error)
{
    if (version == 5 && json_is_object(data))
    {
        const auto* rooms = json_object_get(data,"rooms");
        for (size_t i = 0; i < json_array_size(rooms); ++i)
            if (json_integer_value(json_object_get(json_object_get(json_array_get(rooms,i),"mode"),"pack_format")) == 2)
            { error = "Team modes require topology v6"; return false; }
        return true;
    }
    // v2 already carries mounts. Absence of mode means an unbound legacy room.
    if (version >= 1 && version <= 4 && json_is_object(data))
    {
        const auto* rooms = json_object_get(data, "rooms");
        for (size_t i = 0; i < json_array_size(rooms); ++i)
            if (json_object_get(json_object_get(json_array_get(rooms, i), "mode"), "pack_format"))
            { error = "Legacy topology cannot contain frozen modes"; return false; }
        if (version >= 2) return true;
    }
    if (version != 1 || !json_is_object(data))
    { error = "Unsupported legacy world topology"; return false; }
    return json_object_set_new(data, "mounts", json_array()) == 0;
}

void EnsureBuiltinSections()
{
    static std::once_flag once;
    std::call_once(once, []() {
        RegisterSnapshotSection({ "world_topology", 6, false, CaptureWorldTopology, RestoreWorldTopology, MigrateWorldTopology });
        RegisterSnapshotSection({ "rng", 1, true, CaptureRng, RestoreRng, {} });
        RegisterSnapshotSection(
            { "titan_forge_cooldowns", 2, false, CaptureTitanForgeCooldowns, RestoreTitanForgeCooldowns, MigrateTitanForgeCooldowns });
        RegisterSnapshotSection(
            { "weather_diurnal", 4, false, {}, RestoreWeatherDiurnal, MigrateWeatherDiurnal, false });
        RegisterSnapshotSection({ "worlds", 2, true, CaptureWorlds, RestoreWorlds, MigrateWorlds });
        RegisterSnapshotSection({ "players", 3, true, CapturePlayers, RestorePlayers, MigratePlayers });
        RegisterSnapshotSection({ "extensions", 1, false, CaptureExtensions, RestoreExtensions, {} });
    });
}

} // namespace hot_reload_snapshot_detail
