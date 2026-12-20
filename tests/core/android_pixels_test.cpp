#include "../../src/platform/android/pixels.h"
#include <cstdio>
#include <vector>

using namespace nui;
#define CHECK(test) do { if (!(test)) { std::fprintf(stderr, "FAIL %d: %s\n", __LINE__, #test); return 1; } } while (0)

int main() {
    constexpr uint32_t pad = 0xdeadbeef;
    std::vector<uint32_t> a(8), b(6, pad);
    Surface s = Surface::fromBuffer(a.data(), 2, 2, 4, PixelFormat::BGRA8);
    a[0] = 0xff0000ff;
    a[1] = 0x80000080;
    a[4] = 0xff00ff00;
    a[5] = 0xffff0000;
    CHECK(android::copyRgba(s, b.data(), 12, Rect(0,0,2,2)));
    CHECK(b[0] == 0xffff0000 && b[1] == 0x80800000);
    CHECK(b[3] == 0xff00ff00 && b[4] == 0xff0000ff);
    CHECK(b[2] == pad && b[5] == pad);
    CHECK(!android::copyRgba(s, b.data(), 4, Rect(0,0,1,1)));
    a[0] = a[1] = a[4] = a[5] = 0;
    CHECK(android::copyRgba(s, b.data(), 12, Rect(1,1,5,5)));
    CHECK(b[4] == 0 && b[0] == 0xffff0000 && b[3] == 0xff00ff00 && b[1] == 0x80800000);
    CHECK(b[2] == pad && b[5] == pad);
    std::puts("PASS BGRA to RGBA, premultiplied alpha, dirty rect, row padding");
}
