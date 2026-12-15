#pragma once

// Opt-in counters for the serial diagnostic executable only. The regular
// renderer builds without clocks, TLS, atomics or profiling branches.
#ifdef NUI_RASTER_PROFILE
#include <chrono>
#include <cstdint>
namespace nui::profile {
using Clock = std::chrono::steady_clock;
struct Stats {
    Clock::duration geometry{}, curves{}, stroke{}, resources{}, edges{}, sweep{}, tinyBlend{}, blit{};
    uint64_t visited{}, visible{}, curvePaths{}, outlines{}, tinyPaths{}, cells{}, scratchBytes{};
    uint64_t maskPixels{}, simdRowPixels{}, blendPixels{}, allocations{}, bytes{};
};
inline thread_local Stats stats;
inline thread_local bool enabled = false;
inline thread_local bool useTiny = true;
class Scope {
    Clock::duration* metric;
    Clock::time_point start;
public:
    explicit Scope(Clock::duration& counter) : metric(enabled ? &counter : nullptr) {
        if (metric) start = Clock::now();
    }
    void next(Clock::duration& other) {
        if (!metric) return;
        const auto now = Clock::now();
        *metric += now-start;
        start = now;
        metric = &other;
    }
    ~Scope() { if (metric) *metric += Clock::now()-start; }
};
}
#define NUI_PROFILE_SCOPE(var, counter) ::nui::profile::Scope var(::nui::profile::stats.counter)
#define NUI_PROFILE_NEXT(var, counter) var.next(::nui::profile::stats.counter)
#define NUI_PROFILE_ADD(counter, delta) do { if (::nui::profile::enabled) ::nui::profile::stats.counter += (delta); } while (false)
#define NUI_PROFILE_TINY ::nui::profile::useTiny
#else
#define NUI_PROFILE_SCOPE(var, counter) ((void)0)
#define NUI_PROFILE_NEXT(var, counter) ((void)0)
#define NUI_PROFILE_ADD(counter, delta) ((void)0)
#define NUI_PROFILE_TINY true
#endif
