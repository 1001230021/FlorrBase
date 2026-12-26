#pragma once
#include "../extension.h" // SWorldHandle
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace fbs::mode
{
enum class ETimeout { Unspecified, NextPhase, FinishRound };
enum class EVictory { TimerOnly, TwoObjectives, ScoreRace };

// One optional player_defeated rule. The window uses time left at step start.
struct SEliminationBonus
{
    std::chrono::milliseconds remaining_at_most{};
    std::uint32_t extra_points = 0;
    bool operator==(const SEliminationBonus&) const = default;
};

struct SPhase
{
    std::string id;
    std::chrono::milliseconds duration{};
    ETimeout on_timeout = ETimeout::Unspecified;
    EVictory victory = EVictory::TimerOnly;
    std::uint32_t score_limit = 0;
    std::optional<SEliminationBonus> bonus{};
    bool operator==(const SPhase&) const = default;
};

struct SModePack
{
    std::string id;
    std::uint32_t revision = 0;
    std::string controller;
    std::vector<SPhase> phases;
    std::uint32_t format = 1;
    bool operator==(const SModePack&) const = default;
};

class CGameMode final
{
  public:
    using Definition = std::shared_ptr<const CGameMode>;
    using Catalog = std::vector<Definition>;

    // Publish the entire catalog only after every definition has passed validation.
    static bool Compile(std::span<const SModePack> packs, std::span<const std::string_view> controllers,
                        std::chrono::milliseconds step, Catalog& output, std::string& error);
    const SModePack& Pack() const { return m_pack; }
    std::chrono::milliseconds Step() const { return m_step; }

  private:
    friend class CGameSession;
    CGameMode(const SModePack&, std::chrono::milliseconds, std::vector<std::uint64_t>);
    CGameMode(const CGameMode&) = delete;
    SModePack m_pack;
    std::chrono::milliseconds m_step;
    std::vector<std::uint64_t> m_ticks;
};

// Facts describe objective losses, never a winner. A and B are mode-local sides.
enum class EFact { ObjectiveALost, ObjectiveBLost };
// Stable opaque participant IDs. One victim can concede at most one point per step.
struct SElimination
{
    std::string_view scorer;
    std::string_view victim;
};
using TScores = std::map<std::string, std::uint32_t, std::less<>>;
enum class EOutcome { TimeExpired, SideA, SideB, Draw, Winner };
struct SFinishRequest
{
    SWorldHandle arena;
    EOutcome outcome;
    std::uint64_t step;
    std::string winner{};
};

enum class EDelivery { Accepted, Retry, Invalidated };
class IFinishQueue
{
  public:
    virtual ~IFinishQueue() = default;
    // Validate the complete handle and room membership before accepting a copy.
    virtual EDelivery TryEnqueue(const SFinishRequest&) noexcept = 0;
};

enum class EAdvance { Advanced, PhaseChanged, Decided, Closed, WrongWorld, WrongStep, InvalidFact };
enum class EStatus { Running, Pending, Submitting, Accepted, Invalidated };

class CGameSession final
{
  public:
    // Resume only an unfinished single-phase timer or score race.
    CGameSession(CGameMode::Definition mode, SWorldHandle arena, std::uint64_t completed_timer_steps = 0,
                 TScores scores = {});
    const TScores& Scores() const { return m_scores; }
    std::uint64_t CompletedSteps() const { return m_completed; }
    CGameSession(const CGameSession&) = delete;
    CGameSession& operator=(const CGameSession&) = delete;

    // One complete batch per simulated step, numbered from 1 within this session.
    [[nodiscard]] EAdvance CompleteStep(SWorldHandle source, std::uint64_t step,
                                         std::span<const EFact> facts = {},
                                         std::span<const SElimination> eliminations = {});
    // Independent monotonic host boundary, starting at 1. Never retries in the same boundary.
    [[nodiscard]] EStatus SubmitFinish(std::uint64_t boundary, IFinishQueue& queue) noexcept;

    const CGameMode& Mode() const { return *m_mode; }
    const SPhase& Phase() const { return Mode().Pack().phases[m_phase]; }
    std::uint64_t RemainingSteps() const { return m_remaining; }
    EStatus Status() const { return m_status; }
    const std::optional<SFinishRequest>& Decision() const { return m_decision; }

  private:
    TScores m_scores;
    CGameMode::Definition m_mode;
    SWorldHandle m_arena;
    std::size_t m_phase = 0;
    std::uint64_t m_remaining = 0;
    std::uint64_t m_completed = 0;
    std::uint64_t m_last_attempt = 0;
    EStatus m_status = EStatus::Running;
    std::optional<SFinishRequest> m_decision;
};
} // namespace fbs::mode
