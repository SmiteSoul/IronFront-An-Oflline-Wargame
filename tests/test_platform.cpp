#include "tests/test_harness.hpp"

#include <cstdint>

#include "engine/platform/platform.hpp"
#include "engine/platform/platform_info.hpp"

namespace engine::tests {

void test_platform_detection_and_primitives(TestContext& ctx) {
    const platform::PlatformInfo info = platform::get_platform_info();
    CHECK(ctx, info.pointer_size_bytes == 4 || info.pointer_size_bytes == 8);
    CHECK(ctx, platform::to_string(info.os) != nullptr);
    CHECK(ctx, platform::to_string(info.arch) != nullptr);
    CHECK(ctx, platform::to_string(info.build_type) != nullptr);

    CHECK(ctx, platform::initialize());
    CHECK(ctx, platform::is_initialized());
    CHECK(ctx, platform::get_backend_name() != nullptr);

    if (info.has_monotonic_clock) {
        const std::uint64_t t0 = platform::get_monotonic_time_ns();
        CHECK(ctx, t0 > 0);
        if (info.supports_blocking_sleep) {
            platform::sleep_milliseconds(10);
        }
        const std::uint64_t t1 = platform::get_monotonic_time_ns();
        CHECK(ctx, t1 >= t0);
        if (info.supports_blocking_sleep) {
            CHECK(ctx, (t1 - t0) >= 5000000ULL);
        }
    }

    // Memory query must not fail catastrophically; on Linux/Windows it returns > 0.
    const std::size_t rss = platform::get_process_memory_bytes();
    if (info.os == platform::OperatingSystem::Linux ||
        info.os == platform::OperatingSystem::Windows) {
        CHECK(ctx, rss > 0);
        CHECK(ctx, rss < (256ULL * 1024ULL * 1024ULL));
    }

    platform::shutdown();
    CHECK(ctx, !platform::is_initialized());
}

} // namespace engine::tests
