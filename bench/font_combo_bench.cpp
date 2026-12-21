#include "nakedui/core/application.h"
#include "nakedui/core/engine.h"
#include "nakedui/core/window.h"
#include "nakedui/graphics/font.h"
#include "nakedui/widgets/fontcombobox.h"
#include "nakedui/widgets/lineedit.h"
#include "nakedui/widgets/virtuallist.h"

#include "raster/display_list_canvas.h"
#include <algorithm>
#include <windows.h>
#include <vector>
#include <chrono>
#include <cstdio>
#include <string>

using namespace nui;
namespace {
using Clock = std::chrono::steady_clock;
double elapsed(Clock::time_point start) {
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}
template<class T> T* descendant(Widget* root) {
    if (!root) return nullptr;
    if (auto* hit = dynamic_cast<T*>(root)) return hit;
    for (auto* child : root->children()) if (auto* hit = descendant<T>(child)) return hit;
    return nullptr;
}
}

int main(int argc, char** argv) {
    if (argc > 1 && std::string(argv[1]) == "--serial") {
        auto cfg = engineConfig();
        cfg.multithreaded = false;
        setEngineConfig(cfg);
    }
    if (argc == 3 && std::string(argv[1]) == "--threads") engineConfig().threadCount = std::stoi(argv[2]);
    if (!Application::instance().init()) return 2;
    auto& app = Application::instance();
    Window window("FontCombo benchmark");
    window.resize(720, 680); window.setPopupPanelMode(Window::PopupPanelMode::Overlay);
    auto* combo = new FontComboBox(&window);
    combo->setGeometry({20, 20, 280, 36});
    window.show();
    app.processEvents();

    const auto coldStart = Clock::now();
    const auto cold = installedFontFamilies();
    std::printf("catalog,cold_ms,%.3f,families,%zu\n", elapsed(coldStart), cold.size());
    double cachedTotal = 0;
    for (int i = 0; i < 20; ++i) {
        const auto start = Clock::now();
        const auto families = installedFontFamilies();
        cachedTotal += elapsed(start);
        if (families.size() != cold.size()) return 3;
    }
    std::printf("catalog,repeated_20_ms,%.3f,mean_ms,%.3f\n", cachedTotal, cachedTotal / 20.0);

    const auto paint = [&] {
        app.processEvents();
        UpdateWindow(static_cast<HWND>(window.nativeHandle()));
    };
    std::vector<double> openTimes, filterTimes, scrollTimes;
    int rows = 0;
    for (int pass = 0; pass < 20; ++pass) {
        const auto openStart = Clock::now();
        combo->openPopup();
        paint();
        openTimes.push_back(elapsed(openStart));
        auto* overlay = window.topOverlay();
        auto* list = descendant<VirtualList>(overlay);
        auto* search = descendant<LineEdit>(overlay);
        if (!list || !search) return 4;
        rows = list->itemCount();

        for (const char* query : {"a", "ar", "times", ""}) {
            const auto filterStart = Clock::now();
            search->setText(query);
            paint();
            filterTimes.push_back(elapsed(filterStart));
        }
        if (list->itemCount() != rows || !rows) return 5;

        const int bottom = std::max(0, rows * list->rowHeight() - list->height());
        for (int y : {0, bottom / 4, bottom / 2, (bottom * 3) / 4, bottom}) {
            const auto scrollStart = Clock::now();
            list->setScrollOffset(0, y);
            paint();
            scrollTimes.push_back(elapsed(scrollStart));
        }
        combo->closePopup();
        app.processEvents();
    }
    const auto report = [](const char* label, std::vector<double>& samples) {
        std::sort(samples.begin(), samples.end());
        const size_t n = samples.size();
        std::printf("%s n=%zu median_ms=%.4f p95_ms=%.4f max_ms=%.4f over_16ms=%zu over_25ms=%zu\n", label, n,
                    (samples[n/2-1]+samples[n/2])/2, samples[(n*95+99)/100-1], samples.back(),
                    size_t(samples.end()-std::upper_bound(samples.begin(),samples.end(),16.67)),
                    size_t(samples.end()-std::upper_bound(samples.begin(),samples.end(),25.0)));
    };
    report("open",openTimes);
    report("filter",filterTimes);
    report("scroll",scrollTimes);
    // 交互计时结束后再验证空闲恢复，避免把等待时间算入滚动样本。
    combo->openPopup();
    paint();
    auto* list = descendant<VirtualList>(window.topOverlay());
    if (!list) return 6;
    list->setScrollOffset(0, list->rowHeight() * (rows / 2));
    const auto start = Clock::now();
    int matched = 0, total = 0;
    do {
        Sleep(10);
        paint();
        matched = total = 0;
        for (auto* row : list->children()) {
            if (!row->isVisible() || row->geometry().translated(0, -list->scrollY()).intersected(list->viewport()).isEmpty()) continue;
            DisplayList recorded;
            DisplayListCanvas canvas(recorded, row->rect(), row->scaleFactor());
            row->paint(canvas);
            for (const auto& cmd : recorded.cmds) if (cmd.type == CmdType::Text && !cmd.text.empty()) {
                ++total;
                if (cmd.family == cmd.text) ++matched;
            }
        }
        if (total && matched == total) break;
    } while (elapsed(start) < 2500);
    std::printf("settled previews=%d/%d elapsed_ms=%.3f\n", matched, total, elapsed(start));
    if (!total || matched != total) return 7;
    combo->closePopup();
    window.close();
    app.quit();
    return 0;
}
