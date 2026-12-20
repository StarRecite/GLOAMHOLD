#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

/** Value-only record delivered after a player sword hit has been accepted. */
struct CombatHitNotice
{
    float X = 0.0f;
    float Y = 0.0f;
    float Z = 0.0f;
    float Damage = 0.0f;
    int FeedbackKind = 0;
    int ComboStage = 0;
};

/**
 * Same-frame, game-thread notification for optional hit observers.
 * Owners must unsubscribe before destruction. Changes made during Publish
 * affect the next callback, while new subscriptions start with the next hit.
 */
class CombatHitSignal
{
public:
    using Subscription = std::uint64_t;
    using Handler = std::function<void(const CombatHitNotice&)>;

    /** Returns zero for an invalid owner or exhausted IDs. One owner has one subscription. */
    Subscription Subscribe(const void* owner, Handler handler)
    {
        if (!owner || !handler || m_Next == 0) return 0;
        for (const auto& entry : m_Entries)
            if (entry.Active && entry.Owner == owner) return entry.Id;
        const Subscription id = m_Next++;
        m_Entries.push_back({id, owner, std::move(handler), true});
        return id;
    }

    void Unsubscribe(Subscription id)
    {
        if (id == 0) return;
        for (auto& entry : m_Entries)
            if (entry.Id == id) entry.Active = false;
        if (!m_Dispatching) Prune();
    }

    /** Returns false for a recursive notification. No event is queued. */
    bool Publish(const CombatHitNotice& notice)
    {
        if (m_Dispatching) return false;
        m_Dispatching = true;
        struct DispatchEnd
        {
            CombatHitSignal& Signal;
            ~DispatchEnd() { Signal.m_Dispatching = false; Signal.Prune(); }
        } finish{*this};

        const std::size_t initialCount = m_Entries.size();
        const Subscription lastExistingId = m_Next - 1;
        for (std::size_t index = 0; index < initialCount && index < m_Entries.size(); ++index)
        {
            if (!m_Entries[index].Active || m_Entries[index].Id > lastExistingId) continue;
            Handler callback = m_Entries[index].Callback;
            callback(notice);
        }
        return true;
    }

    void Clear() { m_Entries.clear(); }

    /** Stores a value for delivery after Game finishes its object visitors. */
    void Queue(const CombatHitNotice& notice) { m_Pending.push_back(notice); }

    /** Drops notifications from the old scene, including the rest of an active delivery. */
    void DiscardPending()
    {
        ++m_Revision;
        m_Pending.clear();
    }

    void DeliverPending()
    {
        if (m_IsDelivering) return;
        m_IsDelivering = true;
        struct DeliveryEnd
        {
            CombatHitSignal& Signal;
            ~DeliveryEnd() { Signal.m_Delivering.clear(); Signal.m_IsDelivering = false; }
        } finish{*this};
        m_Pending.swap(m_Delivering);
        m_IsDelivering = true;
        const std::uint64_t revision = m_Revision;
        for (const CombatHitNotice& notice : m_Delivering)
        {
            if (revision != m_Revision) break;
            Publish(notice);
        }
    }

    std::size_t SubscriberCount() const
    {
        return static_cast<std::size_t>(std::count_if(m_Entries.begin(), m_Entries.end(),
            [](const Entry& entry) { return entry.Active; }));
    }

private:
    struct Entry
    {
        Subscription Id;
        const void* Owner;
        Handler Callback;
        bool Active;
    };

    void Prune()
    {
        std::erase_if(m_Entries, [](const Entry& entry) { return !entry.Active; });
    }

    std::vector<Entry> m_Entries;
    std::vector<CombatHitNotice> m_Pending;
    std::vector<CombatHitNotice> m_Delivering;
    Subscription m_Next = 1;
    std::uint64_t m_Revision = 0;
    bool m_Dispatching = false;
    bool m_IsDelivering = false;
};
