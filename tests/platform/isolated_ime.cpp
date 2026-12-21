// Optional ASan test setup for hosts with incompatible third-party input methods.
// Only the creating thread of this test process is affected. Never link into the library.
#include <windows.h>
#include <imm.h>
#include <cstdio>
#include <cstdlib>

namespace {
struct TestInputContext {
    TestInputContext() {
        if (!ImmDisableIME(0)) {
            std::fputs("Failed to isolate the IME for this test thread\n", stderr);
            std::abort();
        }
        std::puts("[test] IME disabled for this thread");
    }
} testInputContext;
}
