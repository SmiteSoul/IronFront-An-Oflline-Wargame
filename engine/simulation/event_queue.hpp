#ifndef ENGINE_SIMULATION_EVENT_QUEUE_HPP
#define ENGINE_SIMULATION_EVENT_QUEUE_HPP

#include <cstddef>
#include <cstdint>
#include <vector>

#include "engine/simulation/simulation_event.hpp"

namespace engine::simulation {

/// Indexed binary min-heap storing discrete SimulationEvents in contiguous
/// memory with:
///  - O(1) peek of next chronological event
///  - O(log N) push, pop, and exact cancellation (no tombstones piling up)
///  - Zero per-event heap allocations
///  - Strict deterministic ordering independent of hash/container layout
class EventQueue {
public:
    static constexpr std::size_t kDefaultInitialCapacity = 256U;
    static constexpr std::size_t kInvalidHeapPos = static_cast<std::size_t>(-1);

    explicit EventQueue(std::size_t reserve_capacity = kDefaultInitialCapacity);

    void reserve(std::size_t capacity);
    void clear() noexcept;

    bool empty() const noexcept { return heap_.empty(); }
    std::size_t size() const noexcept { return heap_.size(); }
    std::size_t capacity() const noexcept { return slots_.capacity(); }

    /// Inserts a validated event into the queue. Returns false if invalid or duplicate ID.
    bool push(const SimulationEvent& event);

    /// Peeks the earliest pending event without removing it. Returns nullptr if empty.
    const SimulationEvent* peek() const noexcept;

    /// Pops the earliest pending event. Returns false if empty.
    bool pop(SimulationEvent& out_event) noexcept;

    /// Cancels and removes a pending event by unique EventId in O(log N) time.
    /// Returns true if found and removed, false otherwise.
    bool cancel(EventId id) noexcept;

    /// Returns true if an event with the given ID is currently pending.
    bool contains(EventId id) const noexcept;

    /// Copies up to max_count upcoming events sorted chronologically into out.
    /// Intended for technical dev panels; does not modify the queue.
    void peek_upcoming(std::vector<SimulationEvent>& out, std::size_t max_count) const;

    /// Exports all active events sorted deterministically (for state snapshots).
    void export_sorted(std::vector<SimulationEvent>& out) const;

private:
    struct Slot {
        SimulationEvent event = {};
        std::size_t heap_pos = kInvalidHeapPos;
        bool active = false;
    };

    struct IdEntry {
        EventId id = kInvalidEventId;
        std::size_t slot_index = 0;
    };

    void sift_up(std::size_t heap_pos) noexcept;
    void sift_down(std::size_t heap_pos) noexcept;
    void swap_heap_nodes(std::size_t a, std::size_t b) noexcept;
    void remove_at_heap_pos(std::size_t heap_pos) noexcept;

    std::size_t find_id_pos(EventId id) const noexcept;
    void insert_id_entry(EventId id, std::size_t slot_index);
    void erase_id_entry(std::size_t id_pos) noexcept;

    std::vector<Slot> slots_;
    std::vector<std::size_t> free_slots_;
    std::vector<std::size_t> heap_;       // Heap of indices into slots_
    std::vector<IdEntry> id_index_;       // Sorted flat map (EventId -> slot_index)
};

} // namespace engine::simulation

#endif // ENGINE_SIMULATION_EVENT_QUEUE_HPP
