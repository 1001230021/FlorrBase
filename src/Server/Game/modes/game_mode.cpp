#include "game_mode.h"
#include <algorithm>
#include <array>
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
        if (pack.format == 2)
        {
            if (pack.phases.size() < 2 || pack.phases.size() > 8 || pack.zones.empty() ||
                pack.zones.size() > 8 || pack.respawn_ms < 1000 || pack.respawn_ms > 60000 ||
                pack.respawn_ms % step.count() || 1000 % step.count() ||
                pack.phases.back().victory != EVictory::TeamScore)
                return fail("format 2: invalid phases, teams, respawn or fixed step");
            for (const auto* vars : {&pack.round, &pack.player})
            {
                if (vars->size() > 16) return fail("variables: too many");
                for (const auto& [name, value] : *vars)
                    if (!ValidName(name) || name.size() > 32 || value < -1000000 || value > 1000000)
                        return fail("variables: invalid name or value");
            }
            std::unordered_set<std::string_view> zones;
            for (const auto& z : pack.zones)
            {
                if (!ValidName(z.id) || !zones.insert(z.id).second || z.x < 0 || z.y < 0 ||
                    z.x > 1000000 || z.y > 1000000 || z.radius < 1 || z.radius > 10000)
                    return fail("zones: invalid circle");
                for (const auto& other : pack.zones)
                {
                    if (&other == &z) break;
                    const double dx = z.x - other.x, dy = z.y - other.y, r = z.radius + other.radius;
                    if (dx*dx + dy*dy <= r*r) return fail("zones: overlapping circles");
                }
            }
            std::int64_t duration = 0;
            for (const auto& phase : pack.phases)
            {
                if (phase.duration.count() < 1000 || phase.duration.count() > 86400000 ||
                    phase.duration.count() % 1000 || (duration += phase.duration.count()) > 86400000 ||
                    phase.rules.size() > 16 || phase.bonus ||
                    (phase.victory != EVictory::TimerOnly && phase.victory != EVictory::TeamScore))
                    return fail("phases: invalid team phase");
                for (const auto& rule : phase.rules)
                {
                    const bool actor = rule.when == ETrigger::PlayerDefeated;
                    const bool player = rule.action == EAction::SetPlayer || rule.action == EAction::AddPlayer;
                    const bool score = rule.action == EAction::AddTeamScore;
                    if ((!rule.zone.empty() && (rule.when != ETrigger::ZoneHeld || !zones.contains(rule.zone))) ||
                        (!rule.round_gte.empty() && !pack.round.contains(rule.round_gte)) ||
                        (!rule.player_gte.empty() && (!actor || !pack.player.contains(rule.player_gte))) ||
                        rule.remaining_ms_lte < 0 || rule.remaining_ms_lte > phase.duration.count() ||
                        (rule.remaining_ms_lte && rule.remaining_ms_lte < step.count()) ||
                        rule.value < -1000000 || rule.value > 1000000 ||
                        (player && !actor) || (score && (phase.victory != EVictory::TeamScore ||
                        (!actor && rule.when != ETrigger::ZoneHeld) || !rule.variable.empty() ||
                        rule.value < 1 || rule.value > 100)) ||
                        (!score && !(player ? pack.player : pack.round).contains(rule.variable)))
                        return fail("rules: invalid target, variable, condition or event");
                }
            }
        }
        else if (pack.format != 1 || !pack.zones.empty() || !pack.round.empty() || !pack.player.empty() ||
                 pack.respawn_ms || std::any_of(pack.phases.begin(), pack.phases.end(),
                    [](const auto& p) { return !p.rules.empty() || p.victory == EVictory::TeamScore; }))
            return fail("format: unexpected mode fields");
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
            if (phase.victory == EVictory::ScoreRace || phase.victory == EVictory::TeamScore)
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
                           std::uint64_t completed_timer_steps, TScores scores, STeamState teams)
    : m_teams(std::move(teams)), m_scores(std::move(scores)), m_mode(std::move(mode)), m_arena(arena)
{
    if (!m_mode || !arena.generation || arena.id == (std::numeric_limits<std::uint32_t>::max)())
        throw std::invalid_argument("GameSession requires a compiled mode and a live arena handle");
    m_remaining = m_mode->m_ticks.front();
    if (Mode().Pack().format == 2)
    {
        const auto& pack = Mode().Pack();
        if (!completed_timer_steps && m_teams.round.empty()) m_teams.round = pack.round;
        if (!ValidTeamState(pack, m_teams, static_cast<int>(Mode().Step().count())))
            throw std::invalid_argument("Invalid team state");
        m_completed = completed_timer_steps;
        while (completed_timer_steps >= m_remaining)
        {
            completed_timer_steps -= m_remaining;
            if (++m_phase >= pack.phases.size()) throw std::invalid_argument("Finished team round");
            m_remaining = m_mode->m_ticks[m_phase];
        }
        m_remaining -= completed_timer_steps;
        for (const auto& [id, points] : m_scores)
            if ((id != "A" && id != "B") || !points || points >= Phase().score_limit ||
                m_remaining == m_mode->m_ticks[m_phase]) throw std::invalid_argument("Invalid team scores");
        return;
    }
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
                                    std::span<const SElimination> eliminations, std::span<const SPresence> participants)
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
    if (Mode().Pack().format == 2)
    {
        if (!facts.empty() || !ApplyTeamRules(participants, eliminations)) return EAdvance::InvalidFact;
        for (const auto& [id, points] : m_scores) if (points >= Phase().score_limit) reached = true;
    }
    else if (!participants.empty()) return EAdvance::InvalidFact;
    else if (!eliminations.empty())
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
    if (Phase().victory == EVictory::TeamScore && (reached || !m_remaining))
    {
        const auto a = m_scores["A"], b = m_scores["B"];
        outcome = a == b ? EOutcome::Draw : a > b ? EOutcome::SideA : EOutcome::SideB;
    }
    else if (Phase().victory == EVictory::ScoreRace && (reached || !m_remaining))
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

bool CGameSession::ValidTeamState(const SModePack& pack, const STeamState& state, int step_ms)
{
    const auto valid = [](const TVars& vars, const TVars& defaults) {
        if (vars.size() != defaults.size()) return false;
        for (const auto& [key, value] : vars)
            if (!defaults.contains(key) || value < -1000000 || value > 1000000) return false;
        return true;
    };
    if (step_ms <= 0 || !valid(state.round, pack.round) || state.players.size() > 256) return false;
    for (const auto& [id, player] : state.players)
        if (id.empty() || id.size() > 256 || id.find(char(0)) != std::string::npos ||
            (player.side != 1 && player.side != 2) || !valid(player.variables, pack.player) ||
            player.respawn_steps < 0 || player.respawn_steps > pack.respawn_ms / step_ms) return false;
    return true;
}

int CGameSession::Join(std::string_view id)
{
    if (Mode().Pack().format != 2 || id.empty() || id.size() > 256 || id.find(char(0)) != std::string::npos ||
        m_status != EStatus::Running) return 0;
    if (auto it = m_teams.players.find(id); it != m_teams.players.end()) return it->second.side;
    if (m_teams.players.size() >= 256) return 0;
    int balance = 0;
    for (const auto& [key, player] : m_teams.players) balance += player.side == 1 ? 1 : -1;
    const int side = balance <= 0 ? 1 : 2;
    m_teams.players.emplace(id, SParticipant{side, 0, Mode().Pack().player});
    return side;
}

bool CGameSession::ApplyTeamRules(std::span<const SPresence> present, std::span<const SElimination> hits)
{
    const auto& pack = Mode().Pack();
    if (present.size() > 256 || hits.size() > 4096) return false;
    std::array<int, 8> occupied{};
    std::array<SParticipant*, 256> actors{};
    // Validate the entire batch before publishing any counter or countdown.
    for (std::size_t i = 0; i < present.size(); ++i)
    {
        const auto& fact = present[i];
        const auto it = m_teams.players.find(fact.id);
        if (it == m_teams.players.end() || fact.zone < -2 || fact.zone >= static_cast<int>(pack.zones.size()))
            return false;
        actors[i] = &it->second;
        if (std::find(actors.begin(), actors.begin()+i, actors[i]) != actors.begin()+i) return false;
        if (fact.zone >= 0) occupied[fact.zone] |= it->second.side;
    }
    std::map<std::string_view, std::string_view> credits;
    for (const auto& [attacker, victim] : hits)
    {
        if (attacker.empty() || attacker == victim) continue;
        if (victim.empty() || victim.size() > 256 || attacker.size() > 256) return false;
        if (!m_teams.players.contains(attacker) || !m_teams.players.contains(victim)) continue;
        const auto [it, inserted] = credits.emplace(victim, attacker);
        if (!inserted && it->second != attacker) return false;
    }
    const auto step = Mode().Step().count();
    for (std::size_t i = 0; i < present.size(); ++i)
    {
        auto& timer = actors[i]->respawn_steps;
        if (present[i].zone != -2) timer = 0;
        else if (timer) --timer;
        else timer = static_cast<int>(pack.respawn_ms / step);
    }
    const auto fire = [&](ETrigger trigger, int side, std::string_view zone, SParticipant* actor) {
        for (const auto& r : Phase().rules)
        {
            if (r.when != trigger || (!r.zone.empty() && zone != r.zone) ||
                (r.remaining_ms_lte && m_remaining * step > static_cast<std::uint64_t>(r.remaining_ms_lte)) ||
                (!r.round_gte.empty() && m_teams.round.at(r.round_gte) < r.round_min) ||
                (!r.player_gte.empty() && (!actor || actor->variables.at(r.player_gte) < r.player_min))) continue;
            if (r.action == EAction::AddTeamScore) m_scores[side == 1 ? "A" : "B"] += r.value;
            else
            {
                const bool player = r.action == EAction::AddPlayer || r.action == EAction::SetPlayer;
                auto& value = (player ? actor->variables : m_teams.round).at(r.variable);
                const bool set = r.action == EAction::SetPlayer || r.action == EAction::SetRound;
                value = std::clamp((set ? 0 : value) + r.value, -1000000, 1000000);
            }
        }
    };
    const auto elapsed = m_mode->m_ticks[m_phase] - m_remaining;
    if (!elapsed) fire(ETrigger::PhaseStart, 0, {}, nullptr);
    for (const auto& [victim, scorer] : credits)
    {
        auto& actor = m_teams.players.find(scorer)->second;
        if (actor.side != m_teams.players.find(victim)->second.side)
            fire(ETrigger::PlayerDefeated, actor.side, {}, &actor);
    }
    if ((elapsed + 1) % (1000 / step) == 0)
    {
        fire(ETrigger::Second, 0, {}, nullptr);
        for (std::size_t i = 0; i < pack.zones.size(); ++i)
            if (occupied[i] == 1 || occupied[i] == 2)
                fire(ETrigger::ZoneHeld, occupied[i], pack.zones[i].id, nullptr);
    }
    return true;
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
