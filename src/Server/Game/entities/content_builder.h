#pragma once

#include "content_json.h"
#include <array>

namespace content_builder
{
// The immutable binding pins the identity and entity factory together. Only
// the builder sees the borrowed parameters. The registry owns the result.
template<class Id, class Prototype>
struct Binding
{
    std::string_view key;
    Id id;
    std::string_view name;
    Prototype (*build)(json_t* params);
    bool (*publish)(Id, Prototype);
};

template<class Id, class Prototype, size_t N>
consteval bool Valid(const Binding<Id, Prototype> (&entries)[N])
{
    for (size_t i = 0; i < N; ++i)
    {
        const auto& a = entries[i];
        if (a.key.empty() || a.name.empty() || !a.build || !a.publish) return false;
        for (size_t j = 0; j < i; ++j)
            if (entries[j].id == a.id || entries[j].key == a.key) return false;
    }
    return true;
}

template<class Id, class Prototype, size_t N, class Slot, size_t M>
consteval bool Disjoint(const Binding<Id, Prototype> (&entries)[N], const Slot (&slots)[M],
                        std::string_view Slot::* key, Id Slot::* id)
{
    for (const auto& entry : entries)
        for (const auto& slot : slots)
            if (entry.key == slot.*key || entry.id == slot.*id) return false;
    return true;
}

// Local to one compilation. Rows belong to the JSON root until staging ends.
template<class Id, class Prototype, size_t N>
class Batch
{
    const Binding<Id, Prototype> (&m_entries)[N];
    std::array<json_t*, N> m_rows{};

  public:
    explicit Batch(const Binding<Id, Prototype> (&entries)[N]) : m_entries(entries) {}

    bool Accept(std::string_view key, json_t* row)
    {
        using namespace content_json;
        for (size_t i = 0; i < N; ++i)
        {
            if (m_entries[i].key != key) continue;
            Fields(row, {"id", "builder", "params"});
            if (m_rows[i]) throw Error("duplicate id");
            if (Text(row, "builder") != m_entries[i].name)
                throw Error("expected builder " + std::string(m_entries[i].name));
            if (auto* params = json_object_get(row, "params"); params && !json_is_object(params))
                throw Error("params must be an object");
            m_rows[i] = row;
            return true;
        }
        return false;
    }

    template<class Definitions>
    void Stage(Definitions& staged, std::string& context) const
    {
        for (size_t i = 0; i < N; ++i)
        {
            const auto& entry = m_entries[i];
            context = entry.key;
            auto* params = m_rows[i] ? json_object_get(m_rows[i], "params") : nullptr;
            staged.push_back({entry.id, entry.build(params), m_rows[i] != nullptr});
        }
    }
};
}
