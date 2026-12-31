#include "tests/test_harness.hpp"

#include "engine/memory/memory_tracker.hpp"

namespace engine::tests {

void test_memory_tracking_and_budget(TestContext& ctx) {
    memory::initialize(memory::kDefaultMemoryBudgetBytes);
    CHECK(ctx, memory::is_initialized());
    CHECK(ctx, memory::is_within_budget());

    memory::MemoryStats stats = memory::get_stats();
    CHECK_EQ(ctx, stats.current_bytes, static_cast<std::size_t>(0));
    CHECK_EQ(ctx, stats.active_allocations, static_cast<std::uint64_t>(0));
    CHECK_EQ(ctx, stats.budget_bytes, memory::kDefaultMemoryBudgetBytes);

    // Zero-size allocation returns nullptr without incrementing counters.
    CHECK(ctx, memory::allocate(0) == nullptr);
    stats = memory::get_stats();
    CHECK_EQ(ctx, stats.total_allocations, static_cast<std::uint64_t>(0));

    void* block_a = memory::allocate(128);
    void* block_b = memory::allocate(256);
    CHECK(ctx, block_a != nullptr);
    CHECK(ctx, block_b != nullptr);

    stats = memory::get_stats();
    CHECK_EQ(ctx, stats.current_bytes, static_cast<std::size_t>(384));
    CHECK_EQ(ctx, stats.peak_bytes, static_cast<std::size_t>(384));
    CHECK_EQ(ctx, stats.total_allocations, static_cast<std::uint64_t>(2));
    CHECK_EQ(ctx, stats.active_allocations, static_cast<std::uint64_t>(2));

    memory::deallocate(block_a, 128);
    stats = memory::get_stats();
    CHECK_EQ(ctx, stats.current_bytes, static_cast<std::size_t>(256));
    CHECK_EQ(ctx, stats.peak_bytes, static_cast<std::size_t>(384));
    CHECK_EQ(ctx, stats.active_allocations, static_cast<std::uint64_t>(1));

    // Verify budget detection with a small threshold.
    memory::set_budget_bytes(100);
    CHECK(ctx, !memory::is_within_budget());

    memory::deallocate(block_b, 256);
    memory::deallocate(nullptr, 64);

    stats = memory::get_stats();
    CHECK_EQ(ctx, stats.current_bytes, static_cast<std::size_t>(0));
    CHECK_EQ(ctx, stats.active_allocations, static_cast<std::uint64_t>(0));
    CHECK_EQ(ctx, stats.total_deallocations, static_cast<std::uint64_t>(2));
    CHECK(ctx, memory::is_within_budget());

    memory::shutdown();
    CHECK(ctx, !memory::is_initialized());
}

} // namespace engine::tests
