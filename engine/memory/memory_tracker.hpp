#ifndef ENGINE_MEMORY_MEMORY_TRACKER_HPP
#define ENGINE_MEMORY_MEMORY_TRACKER_HPP

#include <cstddef>
#include <cstdint>

namespace engine::memory {

/// Target memory ceiling for the bare engine foundation (256 MiB).
constexpr std::size_t kDefaultMemoryBudgetBytes = 256ULL * 1024ULL * 1024ULL;

/// Snapshot of explicit allocation tracking metrics.
struct MemoryStats {
    std::size_t current_bytes = 0;
    std::size_t peak_bytes = 0;
    std::size_t budget_bytes = kDefaultMemoryBudgetBytes;
    std::uint64_t total_allocations = 0;
    std::uint64_t total_deallocations = 0;
    std::uint64_t active_allocations = 0;
    std::uint64_t allocation_failures = 0;
};

/// Initializes the memory tracking utility with an optional budget ceiling in bytes.
/// If `budget_bytes` is 0, kDefaultMemoryBudgetBytes is used.
void initialize(std::size_t budget_bytes = kDefaultMemoryBudgetBytes) noexcept;

/// Resets internal tracking state and marks the module uninitialized.
void shutdown() noexcept;

/// Returns whether the memory tracker is initialized.
bool is_initialized() noexcept;

/// Resets counters and peak usage while keeping the current budget.
void reset_stats() noexcept;

/// Updates the soft memory budget in bytes (0 resets to kDefaultMemoryBudgetBytes).
void set_budget_bytes(std::size_t budget_bytes) noexcept;

/// Returns a copy of the current tracked allocation statistics.
MemoryStats get_stats() noexcept;

/// Queries the OS process resident/working-set memory usage via the platform layer.
std::size_t get_process_memory_bytes() noexcept;

/// Returns true if tracked active bytes are within the configured budget.
bool is_within_budget() noexcept;

/// Allocates `bytes` from the C heap and records the allocation.
/// Returns nullptr if `bytes == 0` or if allocation fails.
void* allocate(std::size_t bytes) noexcept;

/// Releases a block previously returned by allocate() and updates tracking counters.
/// Passing `nullptr` is safe and does nothing.
void deallocate(void* pointer, std::size_t bytes) noexcept;

/// Records an external allocation manually without allocating memory itself.
void record_allocation(std::size_t bytes) noexcept;

/// Records an external deallocation manually without freeing memory itself.
void record_deallocation(std::size_t bytes) noexcept;

} // namespace engine::memory

#endif // ENGINE_MEMORY_MEMORY_TRACKER_HPP
