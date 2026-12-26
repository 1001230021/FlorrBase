#include "hot_reload_snapshot_internal.h"
#include <cmath>

namespace hot_reload_snapshot_detail
{
bool IsKnownEntitySnapshotKind(std::string_view kind)
{
    return kind == "mob" || kind == "drop" || kind == "portal" || kind == "blood_sacrifice_ritual" ||
           kind == "petal" || kind == "missile" || kind == "dandelion_missile" || kind == "trap_projectile" ||
           kind == "pollen_projectile" || kind == "chain";
}

// 破坏性恢复前先验证分节结构和身份，避免后续坏记录使服务器只恢复一半。
bool ValidateSnapshotStructure(CServer& server, const json_t* sections, std::string& error)
{
    std::unordered_map<std::uint32_t, std::string> topology_maps;
    IWorldModule::STopologySnapshot topology;
    const json_t* topology_section = json_object_get(sections, "world_topology");
    if (topology_section)
    {
        if (!ReadWorldTopology(CSnapshotReader(topology_section).Node("data"), topology, error) ||
            !server.GetWorldModule() || !server.GetWorldModule()->ValidateTopology(topology, error)) return false;
        for (const auto& world : topology.worlds) topology_maps.emplace(world.id, world.map_path);
    }
    const json_t* worlds_section = json_object_get(sections, "worlds");
    if (worlds_section)
    {
        CSnapshotReader section_reader(worlds_section);
        const json_t* worlds = section_reader.Node("data");
        if (!CheckSnapshotArrayLimit(worlds, max_snapshot_worlds, "World list", error)) return false;
        if (topology_section && json_array_size(worlds) != topology_maps.size())
        { error = "World topology and entity sections disagree"; return false; }

        std::unordered_map<std::uint32_t, const json_t*> controllers;
        std::unordered_map<std::uint32_t, CModeCatalog::Definition> selections;
        std::unordered_set<std::uint32_t> seen_world_ids;
        for (size_t world_index = 0; world_index < json_array_size(worlds); ++world_index)
        {
            CSnapshotReader world_reader(json_array_get(worlds, world_index));
            if (!world_reader.IsValid())
            {
                error = "World snapshot entry is not an object";
                return false;
            }

            if (!ReadWorldRng(world_reader, nullptr, error)) return false;
            const std::uint32_t world_id = world_reader.UInt32("world_id");
            if (!seen_world_ids.insert(world_id).second)
            {
                error = "Snapshot contains duplicate world ID " + std::to_string(world_id);
                return false;
            }
            controllers.emplace(world_id, world_reader.Node("controller"));
            CSnapshotReader control(world_reader.Node("controller"));
            if (control.String("type") == world_controller_keys::waiting)
            {
                CSnapshotReader config(control.Node("data"));
                CControllerParams params;
                params.RestoreSnapshot(config);
                CModeCatalog::Definition selected;
                if (!CModeCatalog::ReadSelection(config, control.UInt32("version", 1), params, selected, error))
                    return false;
                if (selected) selections.emplace(world_id, std::move(selected));
            }
            CGameWorld* world = server.FindWorldById(world_id);
            const auto blueprint = topology_maps.find(world_id);
            const std::string* expected_map = topology_section
                ? (blueprint == topology_maps.end() ? nullptr : &blueprint->second)
                : (world ? &world->GetMapPath() : nullptr);
            if (!expected_map)
            {
                error = "Snapshot references an unavailable world (legacy snapshots do not contain room topology)";
                return false;
            }
            if (*expected_map != world_reader.String("map_path"))
            {
                error = "World " + std::to_string(world_id) + " map does not match the running world";
                return false;
            }

            if (world_reader.Has("detachment_field"))
            {
                CDetachmentField validated_field;
                if (!RestoreDetachmentField(CSnapshotReader(world_reader.Node("detachment_field")),
                                            validated_field, nullptr, error))
                {
                    error = "World " + std::to_string(world_id) + " has invalid detachment field data: " + error;
                    return false;
                }
            }

            const json_t* entities = world_reader.Node("entities");
            if (!CheckSnapshotArrayLimit(entities, max_snapshot_entities_per_world, "World entity list", error))
                return false;
            std::unordered_set<int> seen_entity_ids;
            for (size_t entity_index = 0; entity_index < json_array_size(entities); ++entity_index)
            {
                const json_t* record = json_array_get(entities, entity_index);
                CSnapshotReader record_reader(record);
                if (!record_reader.IsValid() || record_reader.UInt32("version", 1) != 1)
                {
                    error = "Invalid entity snapshot record at world " + std::to_string(world_id);
                    return false;
                }
                const std::string kind = record_reader.String("kind");
                if (!IsKnownEntitySnapshotKind(kind))
                {
                    error = "Unknown entity snapshot kind: " + kind;
                    return false;
                }
                CSnapshotReader data(record_reader.Node("data"));
                if (!data.IsValid())
                {
                    error = "Entity snapshot data is not an object";
                    return false;
                }
                const auto valid_timer = [](const json_t* node, double maximum) {
                    return !node || (json_is_number(node) && json_number_value(node) >= 0. &&
                                     json_number_value(node) <= maximum);
                };
                if (!valid_timer(data.Node("orbit_hold"), static_cast<double>(.2f)))
                { error = "Invalid orbit hold"; return false; }
                for (auto key : {"controller", "suspended_controller"})
                {
                    const auto* state = json_object_get(data.Node(key), "data");
                    if (!valid_timer(json_object_get(state, "chase_elapsed"), 60.))
                    { error = "Invalid melee chase timer"; return false; }
                }
                if (const auto* impulse = data.Node("external_impulse"))
                {
                    const auto valid = [](const json_t* v) {
                        return json_is_number(v) && std::isfinite(static_cast<float>(json_number_value(v)));
                    };
                    if (json_array_size(impulse) != 2 || !valid(json_array_get(impulse, 0)) ||
                        !valid(json_array_get(impulse, 1)))
                    { error = "Invalid external impulse"; return false; }
                }
                CSnapshotReader common(record_reader.Node("common"));
                if (!common.IsValid() || !ValidateDeferredDetachment(common, error))
                {
                    if (error.empty()) error = "Entity snapshot common state is invalid";
                    return false;
                }
                int id = -1;
                std::uint64_t generation = 0;
                if (!ReadEntityIdentity(record, id, generation, error)) return false;
                if (!seen_entity_ids.insert(id).second)
                {
                    error = "Snapshot contains duplicate entity ID " + std::to_string(id) + " in world " +
                            std::to_string(world_id);
                    return false;
                }
            }
        }
        // Validate the saved pair before replacing any live worlds. The controller
        // key alone cannot distinguish timed rooms from legacy free play.
        for (const auto& room : topology.rooms)
        {
            if (room.active_world == room.waiting_world ||
                room.waiting_world == IWorldModule::SWorldRef::invalid_id) continue;
            CSnapshotReader waiting(controllers.at(room.waiting_world));
            CSnapshotReader config(waiting.Node("data"));
            CControllerParams params;
            params.RestoreSnapshot(config);
            const bool timed = config.String("game_controller_key") == world_controller_keys::deathmatch &&
                               params.GetInt("round_seconds", 0) > 0;
            const auto selected = selections.find(room.waiting_world);
            if ((selected != selections.end()) != (room.mode && room.mode->pack_format != 0) ||
                (selected != selections.end() && selected->second->Pack() != room.mode->Pack()))
            { error = "Active mode identity does not match frozen selection"; return false; }
            if (!room.mode && !timed) continue;
            if (!room.mode || !timed || params.GetInt("round_seconds", 0) != room.mode->seconds ||
                params.GetInt("score_limit", 0) != room.mode->score_limit ||
                waiting.String("type") != world_controller_keys::waiting ||
                config.Int("room_code") != room.code ||
                config.UInt32("destination_world_id", IWorldModule::SWorldRef::invalid_id) != room.active_world ||
                CSnapshotReader(controllers.at(room.active_world)).String("type") != world_controller_keys::deathmatch)
            { error = "Timed deathmatch and waiting room snapshot disagree"; return false; }
        }
    }

    const json_t* players_section = json_object_get(sections, "players");
    if (players_section)
    {
        CSnapshotReader section_reader(players_section);
        const json_t* players = section_reader.Node("data");
        if (!CheckSnapshotArrayLimit(players, max_snapshot_players, "Player list", error)) return false;
        std::unordered_set<std::uint32_t> seen_player_ids;
        std::unordered_set<std::uint64_t> controlled_entity_slots;
        for (size_t player_index = 0; player_index < json_array_size(players); ++player_index)
        {
            CSnapshotReader player_reader(json_array_get(players, player_index));
            const std::uint32_t player_id = player_reader.UInt32("player_id");
            if (!player_reader.IsValid() || player_id == 0 ||
                player_id >= static_cast<std::uint32_t>(std::numeric_limits<int>::max()) ||
                player_reader.String("account_name").empty())
            {
                error = "Invalid player snapshot entry";
                return false;
            }
            if (!seen_player_ids.insert(player_id).second)
            {
                error = "Snapshot contains duplicate player ID " + std::to_string(player_id);
                return false;
            }
            const int entity_id = player_reader.Int("entity_id", -1);
            if (entity_id >= 0)
            {
                const std::uint64_t slot = (std::uint64_t{player_reader.UInt32("world_id")} << 32u) |
                                           static_cast<std::uint32_t>(entity_id);
                if (!controlled_entity_slots.insert(slot).second)
                {
                    error = "Snapshot assigns the same controlled entity to multiple players";
                    return false;
                }
            }
            const json_t* checkpoints = player_reader.Node("checkpoints");
            if (checkpoints && !CheckSnapshotArrayLimit(checkpoints, max_snapshot_checkpoints,
                                                        "Player checkpoint list", error))
                return false;
        }
    }
    return true;
}

} // namespace hot_reload_snapshot_detail
