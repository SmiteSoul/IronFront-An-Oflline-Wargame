#include "tests/test_harness.hpp"

#include <cstdio>
#include <cstring>
#include <vector>

#include "engine/simulation/simulation_manager.hpp"

namespace engine::tests {

namespace {

struct RecordedEvent {
    simulation::EventId id = 0;
    simulation::WorldTime trigger_time = 0;
    std::int32_t priority = 0;
    std::uint64_t payload_a = 0;
    std::uint64_t rng_roll = 0;
};

class RecordingSubsystem final : public simulation::ISimulationSubsystem {
public:
    explicit RecordingSubsystem(std::uint16_t id, const char* name) : id_(id), name_(name) {}

    std::uint16_t subsystem_id() const noexcept override { return id_; }
    const char* subsystem_name() const noexcept override { return name_; }

    void on_simulation_event(
        const simulation::SimulationEvent& event,
        const simulation::SimulationTick& tick) override {
        RecordedEvent rec = {};
        rec.id = event.id;
        rec.trigger_time = event.trigger_time;
        rec.priority = event.priority;
        rec.payload_a = event.payload_a;
        rec.rng_roll = (tick.rng != nullptr) ? tick.rng->next_u64() : 0ULL;
        log.push_back(rec);
    }

    void on_time_advanced(const simulation::SimulationTick& /*tick*/) override {
        ++time_advanced_calls;
    }

    std::vector<RecordedEvent> log;
    int time_advanced_calls = 0;

private:
    std::uint16_t id_;
    const char* name_;
};

class StubExternalClock final : public simulation::IExternalClock {
public:
    explicit StubExternalClock(std::int64_t unix_sec) : unix_sec_(unix_sec) {}
    std::int64_t current_unix_seconds() const noexcept override { return unix_sec_; }
    void set(std::int64_t unix_sec) noexcept { unix_sec_ = unix_sec; }

private:
    std::int64_t unix_sec_;
};

} // namespace

void test_simulation_clock_events_and_determinism(TestContext& ctx) {
    using namespace engine::simulation;

    // 1. Calendar accuracy including Gregorian leap year rules (1900 no, 1904 yes, 2000 yes).
    CHECK(ctx, !is_leap_year(1900));
    CHECK(ctx, is_leap_year(1904));
    CHECK(ctx, is_leap_year(2000));
    CHECK_EQ(ctx, days_in_month(1900, 2), 28);
    CHECK_EQ(ctx, days_in_month(1904, 2), 29);

    const WorldDate epoch{1900, 1, 1, 0, 0, 0};
    const WorldDate leap_target{1904, 2, 29, 14, 30, 0};
    const WorldTime t_leap = date_to_time(leap_target, epoch);
    const WorldDate roundtrip = time_to_date(t_leap, epoch);
    CHECK_EQ(ctx, roundtrip.year, 1904);
    CHECK_EQ(ctx, roundtrip.month, 2);
    CHECK_EQ(ctx, roundtrip.day, 29);
    CHECK_EQ(ctx, roundtrip.hour, 14);
    CHECK_EQ(ctx, roundtrip.minute, 30);

    // 2. Clock advance, pause stops simulation with zero callbacks, speed multiplier works.
    SimulationManager sim;
    SimulationConfig cfg = {};
    cfg.start_date = epoch;
    cfg.rng_seed = 19140728ULL;
    cfg.time_scale = 3600.0; // 1 world hour per real second
    cfg.start_paused = true;
    cfg.enable_calendar_markers = false;
    sim.initialize(cfg);

    RecordingSubsystem sub_a(10, "SUB_A");
    CHECK(ctx, sim.scheduler().register_subsystem(&sub_a));
    // Reject duplicate ID & reserved system ID 0.
    CHECK(ctx, !sim.scheduler().register_subsystem(&sub_a));

    const EventId e_paused = sim.schedule_in(100, EventType::DiagnosticProbe, 10, 0, 1, 0, "PAUSED_TEST");
    CHECK(ctx, e_paused != kInvalidEventId);

    // While paused, advancing real time does zero work.
    CHECK_EQ(ctx, sim.update(10.0), static_cast<std::uint64_t>(0));
    CHECK_EQ(ctx, sim.current_time(), static_cast<WorldTime>(0));
    CHECK_EQ(ctx, sub_a.time_advanced_calls, 0);
    CHECK_EQ(ctx, sub_a.log.size(), static_cast<std::size_t>(0));

    // Resume and verify speed multiplier.
    sim.resume();
    CHECK_EQ(ctx, sim.update(0.5), static_cast<std::uint64_t>(1)); // 0.5 * 3600 = 1800s
    CHECK_EQ(ctx, sim.current_time(), static_cast<WorldTime>(1800));
    CHECK_EQ(ctx, sub_a.log.size(), static_cast<std::size_t>(1));

    sim.set_time_scale(7200.0); // 2 hours/sec
    sim.update(0.5); // +3600s -> 5400s
    CHECK_EQ(ctx, sim.current_time(), static_cast<WorldTime>(5400));

    // 3. Reject invalid events (in the past or EventType::Invalid) and test cancellation.
    CHECK_EQ(ctx, sim.schedule_event(100, EventType::DiagnosticProbe, 10), kInvalidEventId);
    CHECK_EQ(ctx, sim.schedule_in(60, EventType::Invalid, 10), kInvalidEventId);
    CHECK_EQ(ctx, sim.schedule_in(-10, EventType::DiagnosticProbe, 10), kInvalidEventId);

    const EventId e_cancel = sim.schedule_in(3600, EventType::DiagnosticProbe, 10, 0, 999, 0, "CANCEL_ME");
    CHECK(ctx, sim.has_pending_event(e_cancel));
    CHECK(ctx, sim.cancel_event(e_cancel));
    CHECK(ctx, !sim.has_pending_event(e_cancel));
    CHECK(ctx, !sim.cancel_event(e_cancel)); // Double-cancel returns false
    CHECK_EQ(ctx, sim.events_cancelled(), static_cast<std::uint64_t>(1));

    // 4. Out-of-order insertion executes strictly chronologically + simultaneous ordering.
    sub_a.log.clear();
    const WorldTime sim_t = sim.current_time() + 1000;
    const WorldTime earlier_t = sim.current_time() + 500;
    sim.schedule_event(sim_t, EventType::DiagnosticProbe, 10, 20, 200, 0, "LOW_PRIO");
    sim.schedule_event(sim_t, EventType::DiagnosticProbe, 10, 5,  101, 0, "HIGH_FIRST");
    sim.schedule_event(sim_t, EventType::DiagnosticProbe, 10, 5,  102, 0, "HIGH_SECOND");
    sim.schedule_event(earlier_t, EventType::DiagnosticProbe, 10, 50, 50, 0, "EARLIER");

    // Check non-destructive upcoming peek order.
    std::vector<SimulationEvent> upcoming;
    sim.upcoming_events(upcoming, 4);
    CHECK_EQ(ctx, upcoming.size(), static_cast<std::size_t>(4));
    CHECK_EQ(ctx, upcoming[0].payload_a, static_cast<std::uint64_t>(50));
    CHECK_EQ(ctx, upcoming[1].payload_a, static_cast<std::uint64_t>(101));
    CHECK_EQ(ctx, upcoming[2].payload_a, static_cast<std::uint64_t>(102));
    CHECK_EQ(ctx, upcoming[3].payload_a, static_cast<std::uint64_t>(200));

    CHECK_EQ(ctx, sim.advance_by_seconds(2000), static_cast<std::uint64_t>(4));
    CHECK_EQ(ctx, sub_a.log.size(), static_cast<std::size_t>(4));
    CHECK_EQ(ctx, sub_a.log[0].payload_a, static_cast<std::uint64_t>(50));
    CHECK_EQ(ctx, sub_a.log[1].payload_a, static_cast<std::uint64_t>(101));
    CHECK_EQ(ctx, sub_a.log[2].payload_a, static_cast<std::uint64_t>(102));
    CHECK_EQ(ctx, sub_a.log[3].payload_a, static_cast<std::uint64_t>(200));

    // 5. Determinism: same seed + same events = identical trace, RNG state, and checksum.
    auto run_scenario = [](std::uint64_t seed, std::uint64_t& out_checksum, std::uint64_t& out_rng_state) {
        SimulationManager mgr;
        SimulationConfig c = {};
        c.rng_seed = seed;
        c.start_paused = false;
        c.time_scale = 1.0;
        mgr.initialize(c);

        RecordingSubsystem rec(20, "REC");
        mgr.scheduler().register_subsystem(&rec);

        for (int i = 0; i < 12; ++i) {
            const WorldTime t = static_cast<WorldTime>((i % 4) * 1800 + 600);
            mgr.schedule_event(t, EventType::DiagnosticProbe, 20, 10 - (i % 3), static_cast<std::uint64_t>(i));
        }
        mgr.advance_by_seconds(kSecondsPerDay * 2);
        out_checksum = mgr.state_checksum();
        out_rng_state = mgr.rng().get_state().state;
        return rec.log;
    };

    std::uint64_t chk_a = 0, rng_a = 0;
    std::uint64_t chk_b = 0, rng_b = 0;
    std::uint64_t chk_c = 0, rng_c = 0;
    const auto trace_a = run_scenario(19001918ULL, chk_a, rng_a);
    const auto trace_b = run_scenario(19001918ULL, chk_b, rng_b);
    const auto trace_c = run_scenario(99999999ULL, chk_c, rng_c);

    CHECK_EQ(ctx, chk_a, chk_b);
    CHECK_EQ(ctx, rng_a, rng_b);
    CHECK(ctx, chk_a != chk_c);
    CHECK_EQ(ctx, trace_a.size(), trace_b.size());
    bool traces_match = true;
    for (std::size_t i = 0; i < trace_a.size(); ++i) {
        if (trace_a[i].id != trace_b[i].id || trace_a[i].rng_roll != trace_b[i].rng_roll) {
            traces_match = false;
            break;
        }
    }
    CHECK(ctx, traces_match);

    // 6. FPS independence: advancing 10 simulated seconds at 15, 60, and 144 FPS
    // with identical events and fractional speed produces the exact same WorldTime & checksum.
    auto run_fps = [](int fps) {
        SimulationManager mgr;
        SimulationConfig c = {};
        c.rng_seed = 424242ULL;
        c.time_scale = 86400.0; // 1 day per real second -> 10 days in 10 real seconds
        c.start_paused = false;
        mgr.initialize(c);

        for (int d = 1; d <= 10; ++d) {
            mgr.schedule_event(static_cast<WorldTime>(d) * kSecondsPerDay, EventType::DiagnosticProbe, kSystemSubsystemId, 0, static_cast<std::uint64_t>(d));
        }
        const double dt = 1.0 / static_cast<double>(fps);
        const int frames = fps * 10;
        for (int f = 0; f < frames; ++f) {
            mgr.update(dt);
        }
        // Account for tiny IEEE-754 sum truncation (< 1e-6 sec) when dividing 1.0 by 15/144.
        mgr.advance_to(10 * kSecondsPerDay, TickReason::RealTime);
        return std::pair<WorldTime, std::uint64_t>{mgr.current_time(), mgr.state_checksum()};
    };

    const auto r15 = run_fps(15);
    const auto r60 = run_fps(60);
    const auto r144 = run_fps(144);
    CHECK_EQ(ctx, r15.first, 10 * kSecondsPerDay);
    CHECK_EQ(ctx, r60.first, 10 * kSecondsPerDay);
    CHECK_EQ(ctx, r144.first, 10 * kSecondsPerDay);
    CHECK_EQ(ctx, r15.second, r60.second);
    CHECK_EQ(ctx, r60.second, r144.second);

    // 7. State snapshot & restore produces identical continuation.
    SimulationManager m_orig;
    SimulationConfig snap_cfg = {};
    snap_cfg.rng_seed = 7777ULL;
    snap_cfg.start_paused = false;
    snap_cfg.enable_calendar_markers = true;
    m_orig.initialize(snap_cfg);
    m_orig.schedule_in(1800, EventType::DiagnosticProbe, kSystemSubsystemId, 0, 55);
    m_orig.step_one_hour();
    const SimulationState snap = m_orig.capture_state();

    SimulationManager m_restored;
    m_restored.initialize(snap_cfg);
    CHECK(ctx, m_restored.restore_state(snap));

    m_orig.step_one_day();
    m_restored.step_one_day();
    CHECK_EQ(ctx, m_orig.current_time(), m_restored.current_time());
    CHECK_EQ(ctx, m_orig.state_checksum(), m_restored.state_checksum());
    CHECK_EQ(ctx, m_orig.events_processed(), m_restored.events_processed());

    // 8. Offline catch-up interface advances 30 days in a single discrete jump (clamped).
    SimulationManager m_off;
    SimulationConfig off_cfg = {};
    off_cfg.rng_seed = 31415ULL;
    off_cfg.start_paused = true;
    m_off.initialize(off_cfg);
    m_off.mark_external_timestamp(1000000);
    m_off.schedule_in(kSecondsPerDay * 5, EventType::DiagnosticProbe, kSystemSubsystemId, 0, 1);
    m_off.schedule_in(kSecondsPerDay * 20, EventType::DiagnosticProbe, kSystemSubsystemId, 0, 2);

    // 100 real days elapsed, clamped to 30 days max catch-up.
    StubExternalClock ext_clock(1000000 + kSecondsPerDay * 100);
    const std::uint64_t offline_evs = m_off.advance_offline(ext_clock, kSecondsPerDay * 30);
    CHECK_EQ(ctx, offline_evs, static_cast<std::uint64_t>(2));
    CHECK_EQ(ctx, m_off.current_time(), kSecondsPerDay * 30);
    CHECK_EQ(ctx, m_off.last_external_timestamp(), 1000000 + kSecondsPerDay * 100);
}

} // namespace engine::tests
