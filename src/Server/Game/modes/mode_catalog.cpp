#include "mode_catalog.h"
#include "../controllers/world_controller_factory.h"
#include "../controllers/deathmatch/deathmatch_controller.h"
#include <jansson.h>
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
    Fields(root.get(), "pack", {"format", "id", "revision", "worlds", "phases"});
    SModePack pack;
    pack.format = Number(root.get(), "format", 1);
    pack.id = Text(root.get(), "id");
    if (pack.id == "fbt:timed_deathmatch") throw std::invalid_argument("id: reserved for manual settings");
    pack.revision = Number(root.get(), "revision", 2147483647);
    auto* worlds = json_object_get(root.get(), "worlds");
    Fields(worlds, "worlds", {"arena"});
    auto* arena = json_object_get(worlds, "arena");
    Fields(arena, "worlds.arena", {"controller"});
    pack.controller = Text(arena, "controller");
    auto* phases = json_object_get(root.get(), "phases");
    if (!json_is_array(phases) || json_array_size(phases) != 1)
        throw std::invalid_argument("phases: deathmatch requires one play phase");
    auto* play = json_array_get(phases, 0);
    Fields(play, "phases[0]", {"id", "duration_ms", "on_timeout", "victory"});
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
        constexpr std::string_view keys[]{world_controller_keys::deathmatch};
        for (const auto& file : files)
        {
            current = file;
            const auto pack = Read(file);
            CGameMode::Catalog compiled;
            std::string reason;
            if (!CGameMode::Compile({&pack, 1}, keys, step, compiled, reason))
                throw std::invalid_argument(reason);
            if (!next.emplace(pack.id, compiled.front()).second)
                throw std::invalid_argument("duplicate id " + pack.id);
            if (auto old = Find(pack.id))
            {
                const auto& before = old->Pack();
                const auto& a = before.phases.front();
                const auto& b = pack.phases.front();
                if (pack.revision < before.revision || (pack.revision == before.revision &&
                    (a.duration != b.duration || a.score_limit != b.score_limit)))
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
