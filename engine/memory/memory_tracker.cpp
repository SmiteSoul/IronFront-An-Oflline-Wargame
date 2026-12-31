#include "engine/memory/memory_tracker.hpp"

#include <cstdlib>

#include "engine/platform/platform.hpp"

namespace engine::memory {
namespace {

bool g_initialized = false;
MemoryStats g_stats = {};

} // namespace

void initialize(std::size_t budget_bytes) noexcept {
    g_stats = MemoryStats{};
    g_stats.budget_bytes = (budget_bytes == 0) ? kDefaultMemoryBudgetBytes : budget_bytes;
    g_initialized = true;
}

void shutdown() noexcept {
    g_initialized = false;
}

bool is_initialized() noexcept {
    return g_initialized;
}

void reset_stats() noexcept {
    const std::size_t budget = g_stats.budget_bytes;
    g_stats = MemoryStats{};
    g_stats.budget_bytes = (budget == 0) ? kDefaultMemoryBudgetBytes : budget;
}

void set_budget_bytes(std::size_t budget_bytes) noexcept {
    g_stats.budget_bytes = (budget_bytes == 0) ? kDefaultMemoryBudgetBytes : budget_bytes;
}

MemoryStats get_stats() noexcept {
    return g_stats;
}

std::size_t get_process_memory_bytes() noexcept {
    return platform::get_process_memory_bytes();
}

bool is_within_budget() noexcept {
    return g_stats.current_bytes <= g_stats.budget_bytes;
}

void* allocate(std::size_t bytes) noexcept {
    if (bytes == 0) {
        return nullptr;
    }

    void* pointer = std::malloc(bytes);
    if (pointer == nullptr) {
        ++g_stats.allocation_failures;
        return nullptr;
    }

    record_allocation(bytes);
    return pointer;
}

void deallocate(void* pointer, std::size_t bytes) noexcept {
    if (pointer == nullptr) {
        return;
    }

    std::free(pointer);
    record_deallocation(bytes);
}

void record_allocation(std::size_t bytes) noexcept {
    g_stats.current_bytes += bytes;
    if (g_stats.current_bytes > g_stats.peak_bytes) {
        g_stats.peak_bytes = g_stats.current_bytes;
    }
    ++g_stats.total_allocations;
    ++g_stats.active_allocations;
}

void record_deallocation(std::size_t bytes) noexcept {
    if (bytes <= g_stats.current_bytes) {
        g_stats.current_bytes -= bytes;
    } else {
        g_stats.current_bytes = 0;
    }

    ++g_stats.total_deallocations;
    if (g_stats.active_allocations > 0) {
        --g_stats.active_allocations;
    }
}

} // namespace engine::memory
