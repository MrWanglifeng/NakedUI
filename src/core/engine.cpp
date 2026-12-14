#include "nakedui/core/engine.h"

#include "concurrency/thread_pool.h"

#include <memory>
#include <thread>

namespace nui {

namespace {

EngineConfig g_config;

std::unique_ptr<ThreadPool> g_pool;
int g_poolSize = 0;

} // namespace

EngineConfig& engineConfig() { return g_config; }

void setEngineConfig(const EngineConfig& cfg) { g_config = cfg; }

int hardwareThreadCount() {
    const unsigned n = std::thread::hardware_concurrency();
    return n > 0 ? static_cast<int>(n) : 1;
}

TaskScheduler* effectiveScheduler() {
    if (!g_config.multithreaded) return nullptr;
    if (g_config.scheduler) return g_config.scheduler;

    int want = g_config.threadCount > 0 ? g_config.threadCount : hardwareThreadCount() - 1;
    if (want < 1) want = 1;
    if (want > 32) want = 32;

    if (!g_pool || g_poolSize != want) {
        g_pool = std::make_unique<ThreadPool>(want);
        g_poolSize = want;
    }
    return g_pool.get();
}

} // namespace nui