#pragma once
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>

class CGameWorld;

// All calls are on the simulation thread. The writer receives owned bytes only.
class CWorldDemo
{
  public:
    CWorldDemo();
    ~CWorldDemo();
    bool Start(const CGameWorld& world, const std::filesystem::path& directory);
    bool Mark();
    bool Stop();
    bool Recording() const { return bool(m_session); }
    bool Matches(const CGameWorld& world) const;
    void Capture(const CGameWorld& world, float dt);
    std::string Status() const;
    const std::filesystem::path& Path() const { return m_path; }

  private:
    struct SSession;
    std::unique_ptr<SSession> m_session;
    std::filesystem::path m_path;
    std::string m_status = "idle";
};
