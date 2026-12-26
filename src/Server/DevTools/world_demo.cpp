#include "world_demo.h"
#include "../Game/gameworld.h"
#include "../../Engine/logger.h"
#include "../../Engine/map_types.h"
#include <atomic>
#include <charconv>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <mutex>
#include <thread>
#include <unordered_map>

namespace
{
constexpr size_t queue_limit = 8 * 1024 * 1024;
constexpr size_t file_limit = 128 * 1024 * 1024;
constexpr unsigned key_interval = 100;

template<class T> void Number(std::string& out, T number)
{
    char buf[64];
    const auto result = std::to_chars(buf, buf + sizeof(buf), number);
    out.append(buf, result.ptr);
}

struct SRow
{
    std::uint64_t generation;
    int family, type, projectile, rarity, team;
    float x, y, radius, health, angle;
    int flags;
    bool operator==(const SRow&) const = default;

    void Append(std::string& out, int id) const
    {
        out += ",[";
        Number(out, id);
        out += ",\"";
        Number(out, generation);
        out += '"';
        for (int v : {family, type, projectile, rarity, team}) { out += ','; Number(out, v); }
        for (float v : {x, y, radius, health, angle}) { out += ','; Number(out, v); }
        out += ',';
        Number(out, flags);
        out += ']';
    }
};

std::string Header(const CGameWorld& world)
{
    auto name = world.GetMapName();
    for (auto& ch : name)
        if (ch < 32 || ch == '"' || ch == '\\') ch = '_';
    std::string out = "[\"FBT\",1," + std::to_string(world.GetId()) + ",\"" +
        std::to_string(world.GetInstanceGeneration()) + "\",\"" + name + "\",";
    const auto* map = world.GetMap();
    if (!map) return out + "0,0,[]]\n";
    Number(out, double(map->width) * map->tile_width);
    out += ',';
    Number(out, double(map->height) * map->tile_height);
    out += ",[";
    for (const auto& wall : map->walls)
    {
        if (out.back() == ']') out += ',';
        out += wall.closed ? "[1" : "[0";
        for (const auto& p : wall.vertices)
        {
            if (!std::isfinite(p.x) || !std::isfinite(p.y) || out.size() > queue_limit) return {};
            out += ','; Number(out, p.x);
            out += ','; Number(out, p.y);
        }
        out += ']';
    }
    return out + "]]\n";
}
}

struct CWorldDemo::SSession
{
    std::uint32_t world_id;
    std::uint64_t generation;
    unsigned frames = 0, last_marker = 0, markers = 0;
    size_t bytes = 0;
    struct SEntry { SRow row; unsigned seen; };
    std::unordered_map<int, SEntry> entities;
    std::unique_ptr<FILE, decltype(&std::fclose)> file{nullptr, &std::fclose};
    std::mutex mutex;
    std::condition_variable wake;
    std::deque<std::string> queue;
    size_t queued = 0;
    bool closing = false;
    std::atomic<bool> failed{false};
    std::thread worker;

    bool Push(std::string line)
    {
        if (line.empty() || failed || bytes + line.size() > file_limit) return false;
        {
            std::lock_guard lock(mutex);
            if (queued + line.size() > queue_limit) return false;
            queue.emplace_back(std::move(line));
            queued += queue.back().size();
            bytes += queue.back().size();
        }
        wake.notify_one();
        return true;
    }

    void Write()
    {
        for (;;)
        {
            std::unique_lock lock(mutex);
            wake.wait(lock, [&] { return closing || !queue.empty(); });
            if (queue.empty()) break;
            auto line = std::move(queue.front());
            queue.pop_front();
            queued -= line.size();
            lock.unlock();
            if (std::fwrite(line.data(), 1, line.size(), file.get()) != line.size())
            {
                failed = true;
                return;
            }
        }
    }
};

CWorldDemo::CWorldDemo() = default;
CWorldDemo::~CWorldDemo() { if (Recording()) Stop(); }

bool CWorldDemo::Matches(const CGameWorld& world) const
{
    return m_session && m_session->world_id == world.GetId() && m_session->generation == world.GetInstanceGeneration();
}

bool CWorldDemo::Start(const CGameWorld& world, const std::filesystem::path& directory)
{
    if (Recording()) return false;
    m_status = "cannot create demo";
    m_path.clear();
    std::error_code ec;
    std::filesystem::create_directories(directory, ec);
    if (ec) return false;
    auto s = std::make_unique<SSession>();
    s->world_id = world.GetId();
    s->generation = world.GetInstanceGeneration();
    if (!s->Push(Header(world))) { m_status = "invalid or oversized map"; return false; }
    const auto stamp = std::chrono::system_clock::now().time_since_epoch().count();
    const auto path = directory / ("world-" + std::to_string(s->world_id) + "-" + std::to_string(stamp) + ".fbtdemo");
#ifdef _WIN32
    s->file.reset(_wfopen(path.c_str(), L"wbx"));
#else
    s->file.reset(std::fopen(path.c_str(), "wbx"));
#endif
    if (!s->file) return false;
    m_path = path;
    try { s->worker = std::thread(&SSession::Write, s.get()); }
    catch (const std::system_error&) { m_status = "cannot start demo writer"; return false; }
    m_session = std::move(s);
    return true;
}

std::string CWorldDemo::Status() const
{
    if (!Recording()) return m_status;
    return std::string(m_session->failed ? "write failed " : "recording ") + m_path.string() +
        " frames=" + std::to_string(m_session->frames) + " bytes=" + std::to_string(m_session->bytes);
}

bool CWorldDemo::Mark()
{
    if (!Recording() || m_session->markers >= 256 || m_session->frames == m_session->last_marker) return false;
    auto& s = *m_session;
    if (!s.Push("[2," + std::to_string(s.frames) + "]\n")) return false;
    ++s.markers;
    s.last_marker = s.frames;
    return true;
}

bool CWorldDemo::Stop()
{
    if (!Recording()) return false;
    auto s = std::move(m_session);
    {
        std::lock_guard lock(s->mutex);
        s->closing = true;
    }
    s->wake.notify_one();
    s->worker.join();
    const bool footer = !s->failed && std::fprintf(s->file.get(), "[3,%u]\n", s->frames) > 0;
    const bool ok = std::fclose(s->file.release()) == 0 && footer;
    m_status = std::string(ok ? "saved " : "write failed ") + m_path.string() + " frames=" + std::to_string(s->frames);
    if (!ok) LOG_WARN("demo", m_status);
    return ok;
}

void CWorldDemo::Capture(const CGameWorld& world, float dt)
{
    if (!Matches(world) || !(dt > 0) || !std::isfinite(dt)) return;
    auto& s = *m_session;
    const bool key = s.frames % key_interval == 0;
    std::string line;
    line.reserve(64 + std::min<size_t>(world.GetEntityCount(), 65536) * 48);
    line += key ? "[1,1," : "[1,0,";
    Number(line, dt);
    bool valid = true;
    world.ForEachEntity([&](const CEntity* e) {
        if (!valid || e->IsMarkedForDes()) return;
        const auto h = e->GetHandle();
        const SRow row{h.generation, int(e->GetEntityType()), e->GetNetworkType(), int(e->GetProjectileType()),
            int(e->NetworkRarity()), e->Team(), e->Pos().x, e->Pos().y, e->Radius(), e->Health(),
            e->HasFacing() ? e->FacingAngle() : 0.f, int(e->HasFacing()) | (int(e->IsDead()) << 1)};
        if (!h.IsValid() || !std::isfinite(row.x) || !std::isfinite(row.y) || !std::isfinite(row.radius) ||
            !std::isfinite(row.health) || !std::isfinite(row.angle) || line.size() > queue_limit)
        { valid = false; return; }
        auto [it, added] = s.entities.try_emplace(h.id, SSession::SEntry{row, s.frames});
        if (key || added || !(it->second.row == row)) row.Append(line, h.id);
        it->second = {row, s.frames};
    });
    for (auto it = s.entities.begin(); it != s.entities.end();)
    {
        if (it->second.seen == s.frames) { ++it; continue; }
        if (!key) line += ",[" + std::to_string(it->first) + "]";
        it = s.entities.erase(it);
    }
    line += "]\n";
    if (valid && s.frames < 500000 && s.Push(std::move(line))) { ++s.frames; return; }
    Stop();
    m_status += valid ? " (capacity or writer limit)" : " (invalid or oversized frame)";
    LOG_WARN("demo", m_status);
}
