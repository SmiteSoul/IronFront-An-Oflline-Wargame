#include "engine/simulation/event_queue.hpp"

#include <algorithm>

namespace engine::simulation {

EventQueue::EventQueue(std::size_t reserve_capacity) {
    if (reserve_capacity > 0) {
        reserve(reserve_capacity);
    }
}

void EventQueue::reserve(std::size_t capacity) {
    slots_.reserve(capacity);
    free_slots_.reserve(capacity);
    heap_.reserve(capacity);
    id_index_.reserve(capacity);
}

void EventQueue::clear() noexcept {
    slots_.clear();
    free_slots_.clear();
    heap_.clear();
    id_index_.clear();
}

std::size_t EventQueue::find_id_pos(EventId id) const noexcept {
    std::size_t lo = 0;
    std::size_t hi = id_index_.size();
    while (lo < hi) {
        const std::size_t mid = lo + (hi - lo) / 2U;
        if (id_index_[mid].id < id) {
            lo = mid + 1U;
        } else {
            hi = mid;
        }
    }
    return lo;
}

void EventQueue::insert_id_entry(EventId id, std::size_t slot_index) {
    const std::size_t pos = find_id_pos(id);
    id_index_.insert(id_index_.begin() + static_cast<std::ptrdiff_t>(pos), IdEntry{id, slot_index});
}

void EventQueue::erase_id_entry(std::size_t id_pos) noexcept {
    id_index_.erase(id_index_.begin() + static_cast<std::ptrdiff_t>(id_pos));
}

void EventQueue::swap_heap_nodes(std::size_t a, std::size_t b) noexcept {
    const std::size_t slot_a = heap_[a];
    const std::size_t slot_b = heap_[b];
    heap_[a] = slot_b;
    heap_[b] = slot_a;
    slots_[slot_b].heap_pos = a;
    slots_[slot_a].heap_pos = b;
}

void EventQueue::sift_up(std::size_t heap_pos) noexcept {
    while (heap_pos > 0U) {
        const std::size_t parent = (heap_pos - 1U) / 2U;
        if (!event_precedes(slots_[heap_[heap_pos]].event, slots_[heap_[parent]].event)) {
            break;
        }
        swap_heap_nodes(heap_pos, parent);
        heap_pos = parent;
    }
}

void EventQueue::sift_down(std::size_t heap_pos) noexcept {
    const std::size_t n = heap_.size();
    while (true) {
        const std::size_t left = heap_pos * 2U + 1U;
        if (left >= n) {
            break;
        }
        const std::size_t right = left + 1U;
        std::size_t smallest = left;
        if (right < n && event_precedes(slots_[heap_[right]].event, slots_[heap_[left]].event)) {
            smallest = right;
        }
        if (!event_precedes(slots_[heap_[smallest]].event, slots_[heap_[heap_pos]].event)) {
            break;
        }
        swap_heap_nodes(heap_pos, smallest);
        heap_pos = smallest;
    }
}

void EventQueue::remove_at_heap_pos(std::size_t heap_pos) noexcept {
    const std::size_t slot_index = heap_[heap_pos];
    const std::size_t last_pos = heap_.size() - 1U;

    const EventId removed_id = slots_[slot_index].event.id;
    const std::size_t id_pos = find_id_pos(removed_id);
    if (id_pos < id_index_.size() && id_index_[id_pos].id == removed_id) {
        erase_id_entry(id_pos);
    }

    slots_[slot_index].active = false;
    slots_[slot_index].heap_pos = kInvalidHeapPos;
    free_slots_.push_back(slot_index);

    if (heap_pos == last_pos) {
        heap_.pop_back();
        return;
    }

    heap_[heap_pos] = heap_[last_pos];
    slots_[heap_[heap_pos]].heap_pos = heap_pos;
    heap_.pop_back();

    // Maintain heap invariant regardless of whether replacement moves up or down.
    if (heap_pos > 0U &&
        event_precedes(slots_[heap_[heap_pos]].event, slots_[heap_[(heap_pos - 1U) / 2U]].event)) {
        sift_up(heap_pos);
    } else {
        sift_down(heap_pos);
    }
}

bool EventQueue::push(const SimulationEvent& event) {
    if (!event.is_valid()) {
        return false;
    }
    const std::size_t existing = find_id_pos(event.id);
    if (existing < id_index_.size() && id_index_[existing].id == event.id) {
        return false; // Reject duplicate unique EventId
    }

    std::size_t slot_index = 0;
    if (!free_slots_.empty()) {
        slot_index = free_slots_.back();
        free_slots_.pop_back();
    } else {
        slot_index = slots_.size();
        slots_.emplace_back();
    }

    const std::size_t heap_pos = heap_.size();
    slots_[slot_index].event = event;
    slots_[slot_index].heap_pos = heap_pos;
    slots_[slot_index].active = true;
    heap_.push_back(slot_index);

    insert_id_entry(event.id, slot_index);
    sift_up(heap_pos);
    return true;
}

const SimulationEvent* EventQueue::peek() const noexcept {
    if (heap_.empty()) {
        return nullptr;
    }
    return &slots_[heap_[0]].event;
}

bool EventQueue::pop(SimulationEvent& out_event) noexcept {
    if (heap_.empty()) {
        return false;
    }
    out_event = slots_[heap_[0]].event;
    remove_at_heap_pos(0U);
    return true;
}

bool EventQueue::cancel(EventId id) noexcept {
    if (id == kInvalidEventId) {
        return false;
    }
    const std::size_t id_pos = find_id_pos(id);
    if (id_pos >= id_index_.size() || id_index_[id_pos].id != id) {
        return false;
    }
    const std::size_t slot_index = id_index_[id_pos].slot_index;
    const std::size_t heap_pos = slots_[slot_index].heap_pos;
    if (!slots_[slot_index].active || heap_pos == kInvalidHeapPos) {
        return false;
    }
    remove_at_heap_pos(heap_pos);
    return true;
}

bool EventQueue::contains(EventId id) const noexcept {
    if (id == kInvalidEventId) {
        return false;
    }
    const std::size_t id_pos = find_id_pos(id);
    return id_pos < id_index_.size() && id_index_[id_pos].id == id;
}

void EventQueue::peek_upcoming(std::vector<SimulationEvent>& out, std::size_t max_count) const {
    out.clear();
    if (heap_.empty() || max_count == 0U) {
        return;
    }
    // Extract indices into a scratch buffer sorted chronologically so we never mutate the heap.
    std::vector<SimulationEvent> temp;
    temp.reserve(heap_.size());
    for (std::size_t slot_index : heap_) {
        temp.push_back(slots_[slot_index].event);
    }
    const std::size_t count = (max_count < temp.size()) ? max_count : temp.size();
    std::partial_sort(
        temp.begin(),
        temp.begin() + static_cast<std::ptrdiff_t>(count),
        temp.end(),
        event_precedes);
    out.assign(temp.begin(), temp.begin() + static_cast<std::ptrdiff_t>(count));
}

void EventQueue::export_sorted(std::vector<SimulationEvent>& out) const {
    out.clear();
    out.reserve(heap_.size());
    for (std::size_t slot_index : heap_) {
        out.push_back(slots_[slot_index].event);
    }
    std::sort(out.begin(), out.end(), event_precedes);
}

} // namespace engine::simulation
