#include "gameplay_events.h"
#include "../gamecontext.h"
#include "../gameworld.h"
#include "../player.h"
#include <algorithm>
#include <limits>
#include <stdexcept>
#include <type_traits>

namespace
{
void CheckText(const std::string& value)
{
    if (value.size() > 256) throw std::invalid_argument("Gameplay fact text exceeds 256 bytes");
}
void CheckSubject(const SGameplaySubject& subject)
{
    CheckText(subject.character_id);
    CheckText(subject.progress_scope);
}
}

CGameplayEventStream::CGameplayEventStream(CGameWorld& world, std::size_t capacity)
    : m_world(world), m_capacity(std::clamp<std::size_t>(capacity, 1, 4096)) {}

std::uint64_t CGameplayEventStream::Publish(TGameplayFact fact)
{
    std::visit([](const auto& payload) {
        using T = std::decay_t<decltype(payload)>;
        CheckText(payload.reason);
        if constexpr (std::is_same_v<T, SEnemyDefeated>) CheckSubject(payload.source);
        else if constexpr (std::is_same_v<T, SItemGranted>)
        { CheckSubject(payload.recipient); CheckText(payload.grant_id); }
        else
        {
            CheckSubject(payload.actor);
            if constexpr (std::is_same_v<T, SPlayerDefeated>) CheckSubject(payload.victim);
            if constexpr (std::is_same_v<T, SInteractionCompleted>)
            { CheckText(payload.action_id); CheckText(payload.request_id); }
        }
    }, fact);
    if (m_sequence == std::numeric_limits<std::uint64_t>::max())
        throw std::overflow_error("Gameplay fact sequence exhausted");
    const auto sequence = m_sequence + 1;
    auto event = std::make_shared<const SGameplayFact>(SGameplayFact{
        sequence, {m_world.GetId(), m_world.GetInstanceGeneration()}, m_world.GetMapName(), std::move(fact)});
    m_events.push_back(event);
    if (m_track_defeats && std::holds_alternative<SPlayerDefeated>(event->payload))
    {
        // Keep diagnostic churn independent of the scoring budget.
        if (m_defeats.size() == 4096) m_overflow = true;
        else
        {
            try { m_defeats.push_back(event); }
            catch (...) { m_events.pop_back(); throw; }
        }
    }
    m_sequence = sequence;
    if (m_events.size() > m_capacity) m_events.pop_front();
    return sequence;
}

SGameplayFactBatch CGameplayEventStream::ReadAfter(std::uint64_t sequence, std::size_t max_count) const
{
    SGameplayFactBatch result{{m_world.GetId(), m_world.GetInstanceGeneration()}, m_sequence};
    result.history_lost = sequence > m_sequence || (m_events.empty() ? sequence < m_sequence
        : sequence < m_events.front()->sequence - 1);
    if (!max_count || m_events.empty() || sequence >= m_sequence) return result;
    // Publish commits consecutive sequence numbers; eviction only removes a prefix.
    // Reset keeps the sequence, so compute the offset from the retained front.
    const auto first = m_events.front()->sequence;
    const auto offset = sequence < first ? std::size_t{0} : static_cast<std::size_t>(sequence - first + 1);
    const auto count = std::min(max_count, m_events.size() - offset);
    result.events.reserve(count);
    for (std::size_t i = 0; i < count; ++i) result.events.push_back(m_events[offset + i]);
    return result;
}

void CGameplayEventStream::Reset() { m_events.clear(); }

SGameplaySubject CaptureGameplaySubject(CGameWorld& world, const SEntityHandle& entity)
{
    SGameplaySubject subject{entity};
    if (CGameContext* context = world.GameContext())
        if (CEntity* live = world.ResolveEntity(entity))
            if (CPlayer* player = context->FindPlayerFromEntity(live))
            {
                subject.character_id = player->CharacterId();
                subject.progress_scope = player->GetProgressAccountName();
            }
    return subject;
}
