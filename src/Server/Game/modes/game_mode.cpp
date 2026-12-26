#include "game_mode.h"
#include <algorithm>
#include <limits>
#include <stdexcept>
#include <unordered_set>
#include <utility>

namespace fbs::mode
{
namespace
{
bool ValidName(std::string_view name)
{
    return !name.empty() && name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-") ==
                                std::string_view::npos;
}
}

CGameMode::CGameMode(const SModePack& pack, std::chrono::milliseconds step,
                     std::vector<std::uint64_t> ticks)
    : m_pack(pack), m_step(step), m_ticks(std::move(ticks))
{
}

bool CGameMode::Compile(std::span<const SModePack> packs, std::span<const std::string_view> controllers,
                        std::chrono::milliseconds step, Catalog& output, std::string& error)
{
    error.clear();
    if (step.count() <= 0 || packs.empty())
    {
        error = step.count() <= 0 ? "step: expected positive milliseconds" : "packs: empty catalog";
        return false;
    }

    Catalog candidate;
    std::unordered_set<std::string_view> ids;
    for (const auto& pack : packs)
    {
        const auto fail = [&](const std::string& message) {
            error = "pack '" + pack.id + "' " + message;
            return false;
        };
        const auto colon = pack.id.find(':');
        if (colon == std::string::npos || !ValidName(pack.id.substr(0, colon)) ||
            !ValidName(pack.id.substr(colon + 1)))
            return fail("id: expected namespace:name");
        if (!ids.insert(pack.id).second) return fail("id: duplicate");
        if (pack.format != 1) return fail("format: expected 1");
        if (!pack.revision) return fail("revision: expected positive version");
        if (pack.controller.empty() ||
            std::find(controllers.begin(), controllers.end(), pack.controller) == controllers.end())
            return fail("worlds.arena.controller: unavailable " + pack.controller);
        if (pack.phases.empty()) return fail("phases: missing entry phase");

        std::unordered_set<std::string_view> names;
        std::vector<std::uint64_t> phase_ticks;
        phase_ticks.reserve(pack.phases.size());
        std::uint64_t total = 0;
        for (std::size_t i = 0; i < pack.phases.size(); ++i)
        {
            const auto& phase = pack.phases[i];
            const auto field = "phases[" + std::to_string(i) + "].";
            if (!ValidName(phase.id) || !names.insert(phase.id).second)
                return fail(field + "id: invalid or duplicate");
            if (phase.duration.count() <= 0) return fail(field + "duration_ms: expected positive duration");
            const auto ticks = static_cast<std::uint64_t>(1 + (phase.duration.count() - 1) / step.count());
            if (ticks > (std::numeric_limits<std::uint64_t>::max)() - total)
                return fail(field + "duration_ms: total step count overflows");
            total += ticks;
            phase_ticks.push_back(ticks);
            // Only a forward edge to the immediate successor can be expressed.
            const bool last = i + 1 == pack.phases.size();
            if (phase.on_timeout != (last ? ETimeout::FinishRound : ETimeout::NextPhase))
                return fail(field + "on_timeout: expected " + (last ? "finish_round" : "next_phase"));
            if (phase.bonus && (phase.victory != EVictory::ScoreRace ||
                phase.bonus->remaining_at_most < step || phase.bonus->remaining_at_most > phase.duration ||
                !phase.bonus->extra_points || phase.bonus->extra_points > 100))
                return fail(field + "bonus: expected score race, one step through phase duration, 1..100 extra points");
            if (phase.victory == EVictory::ScoreRace)
            {
                if (!phase.score_limit || phase.score_limit > 1000000 || !last)
                    return fail(field + "score_limit: expected 1..1000000 in the final phase");
            }
            else if (phase.score_limit) return fail(field + "score_limit: requires ScoreRace");
            else if (phase.victory != EVictory::TimerOnly && phase.victory != EVictory::TwoObjectives)
                return fail(field + "victory: unknown rule");
        }
        candidate.push_back(Definition(new CGameMode(pack, step, std::move(phase_ticks))));
    }
    output.swap(candidate);
    return true;
}

CGameSession::CGameSession(CGameMode::Definition mode, SWorldHandle arena,
                           std::uint64_t completed_timer_steps, TScores scores)
    : m_scores(std::move(scores)), m_mode(std::move(mode)), m_arena(arena)
{
    if (!m_mode || !arena.generation || arena.id == (std::numeric_limits<std::uint32_t>::max)())
        throw std::invalid_argument("GameSession requires a compiled mode and a live arena handle");
    m_remaining = m_mode->m_ticks.front();
    if (!m_scores.empty() && (!completed_timer_steps || Phase().victory != EVictory::ScoreRace))
        throw std::invalid_argument("Unexpected mode scores");
    for (const auto& [id, points] : m_scores)
        if (id.empty() || id.size() > 256 || !points || points >= Phase().score_limit)
            throw std::invalid_argument("Invalid running score");
    if (completed_timer_steps)
    {
        if (m_mode->m_ticks.size() != 1 || Phase().victory == EVictory::TwoObjectives ||
            completed_timer_steps >= m_remaining)
            throw std::invalid_argument("Cannot resume this timer or an already completed round");
        m_completed = completed_timer_steps;
        m_remaining -= completed_timer_steps;
    }
}

EAdvance CGameSession::CompleteStep(SWorldHandle source, std::uint64_t step,
                                    std::span<const EFact> facts,
                                    std::span<const SElimination> eliminations)
{
    if (m_status != EStatus::Running) return EAdvance::Closed;
    if (source != m_arena) return EAdvance::WrongWorld;
    if (step != m_completed + 1) return EAdvance::WrongStep;

    bool lost_a = false, lost_b = false;
    for (const auto fact : facts)
    {
        switch (fact)
        {
        case EFact::ObjectiveALost: lost_a = true; break;
        case EFact::ObjectiveBLost: lost_b = true; break;
        default: return EAdvance::InvalidFact;
        }
    }

    bool reached = false;
    if (!eliminations.empty())
    {
        if (Phase().victory != EVictory::ScoreRace || eliminations.size() > 4096)
            return EAdvance::InvalidFact;
        // Validate the whole batch before modifying scores or the clock.
        std::map<std::string_view, std::string_view> credits;
        for (const auto& [scorer, victim] : eliminations)
        {
            if (scorer.empty() || scorer == victim) continue;
            if (victim.empty() || scorer.size() > 256 || victim.size() > 256) return EAdvance::InvalidFact;
            const auto [it, inserted] = credits.emplace(victim, scorer);
            if (!inserted && it->second != scorer) return EAdvance::InvalidFact;
        }
        std::uint32_t points = 1;
        if (const auto& bonus = Phase().bonus; bonus &&
            m_remaining <= static_cast<std::uint64_t>(bonus->remaining_at_most / Mode().Step()))
            points += bonus->extra_points;
        // At most 4096 credits of 101 points on top of a running score below 1,000,000.
        for (const auto& [victim, scorer] : credits)
            if ((m_scores[std::string(scorer)] += points) >= Phase().score_limit) reached = true;
    }

    m_completed = step;
    --m_remaining;
    EOutcome outcome = EOutcome::TimeExpired;
    std::string winner;
    if (Phase().victory == EVictory::ScoreRace && (reached || !m_remaining))
    {
        std::uint32_t best = 0;
        for (const auto& [id, score] : m_scores)
        {
            if (score > best) { best = score; winner = id; }
            else if (score == best) winner.clear();
        }
        outcome = winner.empty() ? EOutcome::Draw : EOutcome::Winner;
    }
    else if (Phase().victory == EVictory::TwoObjectives && (lost_a || lost_b))
    {
        // Facts from the last playable step take precedence over its timeout.
        if (lost_a && lost_b) outcome = EOutcome::Draw;
        else outcome = lost_a ? EOutcome::SideB : EOutcome::SideA;
    }
    else if (m_remaining) return EAdvance::Advanced;
    else if (Phase().on_timeout == ETimeout::NextPhase)
    {
        m_remaining = m_mode->m_ticks[++m_phase];
        return EAdvance::PhaseChanged;
    }

    m_decision = SFinishRequest{m_arena, outcome, step, std::move(winner)};
    m_status = EStatus::Pending;
    return EAdvance::Decided;
}

EStatus CGameSession::SubmitFinish(std::uint64_t boundary, IFinishQueue& queue) noexcept
{
    if (m_status != EStatus::Pending || boundary <= m_last_attempt) return m_status;
    m_last_attempt = boundary;
    m_status = EStatus::Submitting;
    switch (queue.TryEnqueue(*m_decision))
    {
    case EDelivery::Accepted: m_status = EStatus::Accepted; break;
    case EDelivery::Retry: m_status = EStatus::Pending; break;
    default: m_status = EStatus::Invalidated; break;
    }
    return m_status;
}
} // namespace fbs::mode
