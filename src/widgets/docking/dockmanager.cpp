#include "nakedui/anim/hover.h"
#include "nakedui/widgets/dockmanager.h"

#include "nakedui/core/application.h"
#include "nakedui/core/dispatch.h"
#include <charconv>
#include "nakedui/graphics/canvas.h"
#include "nakedui/graphics/icon.h"
#include "nakedui/core/visual.h"
#include "nakedui/widgets/dockarea.h"
#include "nakedui/widgets/dockautohide.h"
#include "nakedui/widgets/dockcontainer.h"
#include "nakedui/widgets/dockwidget.h"
#include "nakedui/widgets/menu.h"
#include "nakedui/widgets/splitter.h"
#include "nakedui/core/window.h"
#include "dockpaint.h"

#include <algorithm>
#include <cstdio>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <filesystem>
#include <fstream>
#include <limits>
#include <set>

#ifdef _WIN32
#include <windows.h>
#include "raster/display_list_canvas.h"
#include "raster/renderer.h"
#endif

// 布局快照用 JSON（本库自带的极简实现：src/data/json.h）。
// 只在本文件与 dockcontainer.cpp 里出现，公共头不带任何第三方类型。
#include "data/json.h"
#include "platform/platform.h"

namespace nui {


// 独立逐像素透明窗，跟手窗和宿主的客户区都无需改变可见性。
class DockDropPreview {
public:
    ~DockDropPreview() {
#ifdef _WIN32
        if (hwnd_) DestroyWindow(hwnd_);
        if (bitmap_) DeleteObject(bitmap_);
        if (dc_) DeleteDC(dc_);
#endif
    }

    void hide() {
#ifdef _WIN32
        if (hwnd_) ShowWindow(hwnd_, SW_HIDE);
#endif
    }

    void show(DockContainer& container, const DockDropTarget& target, DockArea* hover,
              bool wholeArea, DockSides allowed) {
#ifdef _WIN32
        const Point position = container.mapToGlobal(Point(0, 0));
        const Rect frame(position.x, position.y, container.width(), container.height());
        if (!snap_ && visibleAt(frame) && hover == hover_ && target.area == target_.area && target.side == target_.side &&
            target.cell == target_.cell && target.tabIndex == target_.tabIndex) return;

        snap_ = false;
        hover_ = hover;
        target_ = target;
        present(container.window(), frame, container.scaleFactor(), [&](Canvas& canvas) {
            container.paintDropPreview(canvas, target, hover, wholeArea, allowed);
        });
#else
        (void)container;
        (void)target;
        (void)hover;
        (void)wholeArea;
        (void)allowed;
#endif
    }

    void showSnap(Window* host, const Rect& zone, float scale, Color fill, Color edge) {
#ifdef _WIN32
        const Rect frame = zone.adjusted(2, 2, 2, 2);
        if (snap_ && visibleAt(frame)) return;
        snap_ = true;
        present(host, frame, scale, [&](Canvas& canvas) {
            const Rect bounds(1, 1, frame.w - 2, frame.h - 2);
            const int radius = static_cast<int>(8 * scale);
            canvas.fillRoundRect(bounds, radius, fill);
            canvas.strokeRoundRect(bounds, radius, edge, std::max(1, static_cast<int>(1.5f * scale)));
        });
#else
        (void)host;
        (void)zone;
        (void)scale;
        (void)fill;
        (void)edge;
#endif
    }

    void showTabInsertion(Window* host, DockTitleBar& bar, const DockDropTarget& target) {
#ifdef _WIN32
        const Point origin = bar.mapToGlobal(Point(0, 0));
        const Rect frame(origin.x, origin.y, bar.width(), bar.height());
        if (!snap_ && visibleAt(frame) && target.area == target_.area && target.tabIndex == target_.tabIndex) return;
        snap_ = false;
        hover_ = nullptr;
        target_ = target;
        present(host, frame, bar.scaleFactor(), [&](Canvas& canvas) {
            bar.paintTabInsertion(canvas, target.tabIndex);
        });
#else
        (void)host;
        (void)bar;
        (void)target;
#endif
    }

private:
#ifdef _WIN32
    bool visibleAt(const Rect& frame) const { return hwnd_ && frame == frame_ && IsWindowVisible(hwnd_); }

    template <class Paint>
    void present(Window* host, const Rect& frame, float scale, Paint paint) {
        if (!host || !host->isShown() || frame.isEmpty()) return;
        if (!hwnd_) {
            hwnd_ = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
                L"STATIC", L"", WS_POPUP, 0, 0, 0, 0, static_cast<HWND>(host->nativeHandle()),
                nullptr, GetModuleHandleW(nullptr), nullptr);
        }
        if (!hwnd_) return;
        if (!dc_) dc_ = CreateCompatibleDC(nullptr);
        if (!dc_) return;
        if (!bitmap_ || frame.w != frame_.w || frame.h != frame_.h) {
            if (bitmap_) DeleteObject(bitmap_);
            BITMAPINFO info{};
            info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            info.bmiHeader.biWidth = frame.w;
            info.bmiHeader.biHeight = -frame.h;
            info.bmiHeader.biPlanes = 1;
            info.bmiHeader.biBitCount = 32;
            info.bmiHeader.biCompression = BI_RGB;
            void* bits = nullptr;
            bitmap_ = CreateDIBSection(dc_, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
            pixels_ = static_cast<uint32_t*>(bits);
        }
        if (!bitmap_ || !pixels_) return;
        frame_ = frame;

        Surface surface = Surface::fromBuffer(pixels_, frame.w, frame.h, frame.w, PixelFormat::BGRA8);
        std::fill_n(pixels_, static_cast<size_t>(frame.w) * frame.h, 0u);
        DisplayList list;
        DisplayListCanvas canvas(list, surface.clip, scale);
        paint(canvas);
        renderer_.render(surface, list);

        HGDIOBJ previous = SelectObject(dc_, bitmap_);
        POINT origin{0, 0};
        POINT screen{frame.x, frame.y};
        SIZE dimensions{frame.w, frame.h};
        BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
        if (UpdateLayeredWindow(hwnd_, nullptr, &screen, &dimensions, dc_, &origin, 0, &blend, ULW_ALPHA)) {
            SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        }
        SelectObject(dc_, previous);
    }
    bool snap_ = false;
    HWND hwnd_ = nullptr;
    HDC dc_ = nullptr;
    HBITMAP bitmap_ = nullptr;
    uint32_t* pixels_ = nullptr;
    Rect frame_;
    DockArea* hover_ = nullptr;
    DockDropTarget target_;
    Renderer renderer_;
#endif
};

namespace {

// 浮窗
Rect normalFrame(const Window& window) {
#ifdef _WIN32
    WINDOWPLACEMENT placement{};
    placement.length = sizeof(placement);
    HWND handle = static_cast<HWND>(window.nativeHandle());
    if (window.isMaximized() && GetWindowPlacement(handle, &placement)) {
        RECT r = placement.rcNormalPosition;
        MONITORINFO monitor{};
        monitor.cbSize = sizeof(monitor);
        if (GetMonitorInfoW(MonitorFromWindow(handle, MONITOR_DEFAULTTONEAREST), &monitor)) {
            OffsetRect(&r, monitor.rcWork.left - monitor.rcMonitor.left, monitor.rcWork.top - monitor.rcMonitor.top);
        }
        return Rect(r.left, r.top, r.right - r.left, r.bottom - r.top);
    }
#endif
    return window.frameGeometry();
}

Rect workAreaAt(const Point& point) {
#ifdef _WIN32
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    if (GetMonitorInfoW(MonitorFromPoint(POINT{point.x, point.y}, MONITOR_DEFAULTTONEAREST), &monitor)) {
        const RECT& r = monitor.rcWork;
        return Rect(r.left, r.top, r.right - r.left, r.bottom - r.top);
    }
#endif
    (void)point;
    return {};
}

struct SnapTarget {
    Rect frame;
    bool top = false;
    bool maximize = false;
};

SnapTarget snapAt(const Point& point, int band) {
    const Rect work = workAreaAt(point);
    if (work.isEmpty()) return {};
    const bool left = point.x <= work.x + band;
    const bool right = point.x >= work.x + work.w - band;
    const bool top = point.y <= work.y + band;
    const bool bottom = point.y >= work.y + work.h - band;
    if (left || right) {
        const int width = work.w / 2;
        const int height = top || bottom ? work.h / 2 : work.h;
        return {Rect(left ? work.x : work.x + work.w - width,
                     bottom && !top ? work.y + work.h - height : work.y, width, height), top, false};
    }
    return top ? SnapTarget{work, true, true} : SnapTarget{};
}

class DockFloatCaption : public Widget {
public:
    DockFloatCaption(DockManager* manager, DockArea* area, Window* floating)
        : Widget(floating), manager_(manager), area_(area), floating_(floating) {}

    // 浮窗的主区域换了（原主区域被拖回主窗 / 关闭），标题栏按钮要跟着换目标
    void setArea(DockArea* area) { area_ = area; }

    void paint(Canvas& c) override {
        const auto& colors = theme();
        const DockStyle& ds = manager_->dockStyle();
        c.fillRect(rect(), ds.floatTitleBg);
        c.setFont(FontSpec{colors.fontFamily, colors.fontNormal, true});
        const int left = dp(14);
        const Rect title(left, 0, std::max(0, button(0).x - dp(8) - left), height() - 1);
        if (!title.isEmpty()) {
            c.drawText(title, floating_->title(), ds.floatTitleText, AlignLeft | AlignVCenter | TextEllipsis | TextClip);
        }
        const IconId icons[] = {IconId::DockBack, IconId::Minimize,
                                floating_->isMaximized() ? IconId::Restore : IconId::Maximize, IconId::Close};
        for (int i = 0; i < 4; ++i) {
            const Rect box = button(i);
            if (const float level = fade_.level(i + 1); isEnabled() && level > 0)
                c.fillRect(box, ds.floatButtonHover.withAlpha(int(ds.floatButtonHover.a * level)));
            detail::paintDockButtonIcon(c, icons[i], box, ds.floatTitleText);
        }
        c.fillRect(Rect(0, height() - 1, width(), 1), ds.floatBorder);
    }

    bool mousePressEvent(MouseEvent& e) override {
        if (!isEnabled() || e.button() != MouseButton::Left) return false;
        if (!manager_->isDragging()) moving_ = false;
        pressed_ = true;
        start_ = e.globalPos();
        buttonDown_ = hit(e.pos());
        e.accept();
        return true;
    }

    bool mouseMoveEvent(MouseEvent& e) override {
        if (moving_) {
            if (manager_->isDragging()) {
                manager_->updateDockDrag(e.globalPos());
                return true;
            }
            // Esc 会清理捕获，松手可能已在标题栏之外。
            moving_ = false;
            pressed_ = false;
        }
        if (!(e.buttons() & LeftButton)) {
            pressed_ = false;
            buttonDown_ = -1;
        }
        if (pressed_ && buttonDown_ < 0 &&
            std::abs(e.globalPos().x - start_.x) + std::abs(e.globalPos().y - start_.y) > dp(5)) {
            moving_ = manager_->beginFloatingWindowMove(area_->currentDock(), e.globalPos());
            if (moving_) setToolTip({});
            return moving_;
        }
        hover_ = isEnabled() ? hit(e.pos()) : -1;
        fade_.move(this, hover_ + 1, {theme().motionFastMs, ease::outCubic()});
        const char* labels[] = {"停靠", "最小化", "最大化或还原", "关闭"};
        setToolTip(hover_ >= 0 ? labels[hover_] : "");
        update();
        return hover_ >= 0;
    }

    bool mouseReleaseEvent(MouseEvent& e) override {
        if (e.button() != MouseButton::Left) return false;
        const bool moving = std::exchange(moving_, false);
        const int pressedButton = std::exchange(buttonDown_, -1);
        pressed_ = false;
        if (moving) manager_->endDockDrag(e.globalPos());
        else if (pressedButton >= 0 && pressedButton == hit(e.pos())) {
            switch (pressedButton) {
            case 0: manager_->redockDockArea(area_); break;
            case 1: manager_->minimizeFloatWindow(floating_); break;
            case 2: floating_->toggleMaximize(); break;
            case 3: floating_->close(); break;
            }
        }
        return moving || pressedButton >= 0;
    }

    bool mouseDoubleClickEvent(MouseEvent& e) override {
        if (e.button() != MouseButton::Left || hit(e.pos()) >= 0) return false;
        floating_->toggleMaximize();
        return true;
    }

    void leaveEvent() override {
        hover_ = -1;
        fade_.move(this, 0, {theme().motionFastMs, ease::outCubic()});
        update();
    }

private:
    Rect button(int index) const {
        const int system = dp(46);
        const int slot = index == 0 ? dp(40) : system;
        const int right = width() - (index == 0 ? 3 : 3 - index) * system;
        return Rect(right - slot, 0, slot, height() - 1).intersected(rect());
    }
    int hit(const Point& pos) const {
        for (int i = 0; i < 4; ++i) if (button(i).contains(pos)) return i;
        return -1;
    }
    DockManager* manager_;
    DockArea* area_;
    Window* floating_;
    Point start_;
    detail::ItemHover<int> fade_;
    int hover_ = -1;
    int buttonDown_ = -1;
    bool pressed_ = false;
    bool moving_ = false;
};

class DockFloatWindow : public Window {
public:
    DockFloatWindow(DockManager* manager, DockArea* area, bool grouped)
        : manager_(manager), area_(area), caption_(new DockFloatCaption(manager, area, this)),
          titleWasVisible_(!area || area->titleBar()->isVisible()), grouped_(grouped) {
        setFrameless(true);
        setFrameBorder(detail::WindowFrameBorder::Native);
        setMinimumWindowSize(grouped ? Size(240, 160) : Size(280, 200));
        // 浮窗里的页签带规则交给区域自己：一页收起、多页露面（拖回来的页签能让它自己恢复）
        if (area) area->setTitleBarAutoHide(true);
        // 浮窗里自成一棵小停靠树：这样拖到窗内的四边才有地方切一刀（PipeUI 里浮窗也是容器）。
        // 只有一块区域时这棵树只挂一个子项，外观和直接用区域完全一样。
        content_ = new DockContainer(manager, this);
        content_->areaCreated.connect([](DockArea* fresh) {
            if (fresh) fresh->setTitleBarAutoHide(true);
        });
        layoutContent();
    }

    ~DockFloatWindow() override {
        if (area_ && titleConnection_) area_->currentChanged.disconnect(titleConnection_);
        if (area_ && tabsConnection_) area_->tabsChanged.disconnect(tabsConnection_);
        // 浮窗销毁时，容器里还挂着的区域绝不能跟着一起死：它们是管理器的资产
        // （areas_ / docks_ / floatOrigin_ 都还按指针引着），被顺手 delete 掉就会留下
        // 野指针，下一次重绘就是整片乱码（表现为拖分割条时炸在软件光栅化里）。
        // 管理器一并销毁时，由浮窗的控件树释放面板，不再把它们摘成孤立对象。
        if (content_ && manager_ && manager_->guard().alive()) {
            for (DockArea* a : content_->areas()) {
                if (!a) continue;
                a->setParent(nullptr);
                a->setTitleBarAutoHide(false);   // 回到主树就恢复"页签带常在"
                a->setTitleBarVisible(true);
                a->setContainer(manager_->container());
            }
        }
    }

    DockContainer* container() const { return content_; }
    DockArea* area() const { return area_; }

    // 把一块区域收进浮窗（区域可能刚从主树里摘下来）
    void adopt(DockArea* area) {
        if (!area) return;
        area->setContainer(content_);
        content_->reattachArea(area, DockAreaPlacement{});
        layoutContent();
        syncTabs();
    }

    // 把区域从浮窗容器里摘出来（它接下来要么进主树，要么被销毁）
    void release(DockArea* area) {
        if (!area) return;
        content_->detachArea(area);
        area->setTitleBarAutoHide(false);   // 回主树：页签带常在
        area->setTitleBarVisible(true);
        area->setContainer(manager_->container());
        syncTabs();
    }

    // 浮窗的"主区域"换成另一块（原来那块被摘走/关掉了）
    void rebindArea(DockArea* next) {
        area_ = next;
        titleWasVisible_ = true;   // 换了主区域就按"多页时该有页签带"重算
        if (caption_) caption_->setArea(next);
        syncTabs();
    }

    bool grouped() const { return grouped_ || (area_ && area_->count() > 1); }
    // ---- 最小化进任务栏（临时降格）----
    // 浮窗平时是 WS_EX_TOOLWINDOW + TOPMOST：不进任务栏、也不进 Alt+Tab，代价是
    // "最小化"之后没有任何入口能把它点回来（只会缩在桌面上）。所以点最小化那一刻
    // 先把这两样临时摘掉，让它变成一个普通的顶层窗口——有任务栏按钮、层级也让出来，
    // 从任务栏点回来之后再装回去（见 DockManager::pollTaskbarFloats）。
    bool taskbarMode() const { return taskbarMode_; }
    void setTaskbarMode(bool on) {
#ifdef _WIN32
        auto* handle = static_cast<HWND>(nativeHandle());
        if (!handle || taskbarMode_ == on) return;
        taskbarMode_ = on;
        // 任务栏上的按钮是 shell 在"窗口可见性变化"时重新评估的，光改 ex-style 不够：
        // 藏一下再露出来，按钮才会立刻出现/消失（代价是一次闪烁，已确认接受）。
        ShowWindow(handle, SW_HIDE);
        LONG_PTR ex = GetWindowLongPtrW(handle, GWL_EXSTYLE);
        ex = on ? (ex & ~static_cast<LONG_PTR>(WS_EX_TOOLWINDOW))
                : (ex | static_cast<LONG_PTR>(WS_EX_TOOLWINDOW));
        SetWindowLongPtrW(handle, GWL_EXSTYLE, ex);
        SetWindowPos(handle, on ? HWND_NOTOPMOST : HWND_TOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        ShowWindow(handle, SW_SHOWNA);
#else
        (void)on;
#endif
    }
    bool iconicNow() const {
#ifdef _WIN32
        auto* handle = static_cast<HWND>(nativeHandle());
        return handle && IsIconic(handle) != FALSE;
#else
        return false;
#endif
    }
    // 页签带的规矩（与 PipeUI 一致）：
    //   · 整扇浮窗只有一格、格子里也只有一页 → 收起页签带，就是一个普通单窗体；
    //   · 其余情况（多页，或者窗内切成了好几格）→ 每格都保留页签带，
    //     这样每格里的那一页还能被拖出来/拖进去，不会变成"看不见也抓不到"。
    // 具体开关挂在区域上（DockArea::setTitleBarAutoHide），页数一变区域自己重算，
    // 所以"拖出去再拖回来"不需要谁去记"原来要不要页签"。
    void syncTabs() {
        if (!content_) {
            if (area_) area_->setTitleBarAutoHide(true);
            return;
        }
        const auto live = content_->areas();
        const bool multiPane = live.size() > 1;
        for (DockArea* a : live)
            if (a) a->setTitleBarAutoHide(!multiPane);
        if (multiPane && area_) area_->setTitleBarAutoHide(false);
    }
    void setTitleConnection(int id) { titleConnection_ = id; }
    void setTabsConnection(int id) { tabsConnection_ = id; }
    void unbindArea() {
        if (area_ && titleConnection_) area_->currentChanged.disconnect(titleConnection_);
        if (area_ && tabsConnection_) area_->tabsChanged.disconnect(tabsConnection_);
        if (area_) {
            area_->setTitleBarAutoHide(false);
            area_->setTitleBarVisible(titleWasVisible_);
        }
        area_ = nullptr;
    }

    bool closeRequested() override {
        DockArea* area = area_;
        if (!area) return true;
        manager_->closeFloatingArea(area);
        return content_->areas().empty();
    }

    bool keyPressEvent(KeyEvent& e) override {
        return manager_->keyPressEvent(e) || Window::keyPressEvent(e);
    }

    void resizeEvent(const Size& oldSize) override {
        Window::resizeEvent(oldSize);
        const int captionHeight = std::min(height(), dp(34));
        if (caption_) caption_->setGeometry(Rect(0, 0, width(), captionHeight));
        layoutContent();
    }

private:
    void layoutContent() {
        if (!content_) return;
        const int captionHeight = std::min(height(), dp(34));
        content_->setGeometry(Rect(0, captionHeight, width(), std::max(0, height() - captionHeight)));
    }

    DockManager* manager_;
    DockArea* area_;
    DockFloatCaption* caption_;
    DockContainer* content_ = nullptr;
    bool titleWasVisible_;
    bool grouped_;
    bool taskbarMode_ = false;   // 已临时降格成普通顶层窗口（在任务栏里）
    int titleConnection_ = 0;
    int tabsConnection_ = 0;
};

// 浮窗标题 + 页签带跟着主区域的当前页/页数走。主区域被换掉（拆出、拖回、关闭）时要重绑。
void bindFloatCaption(DockFloatWindow* floating, DockArea* area) {
    auto updateTitle = [floating, area] {
        if (DockWidget* active = area->currentDock()) {
            floating->syncTabs();
            std::string title = active->title();
            if (area->count() > 1) title += " 等 " + std::to_string(area->count()) + " 个面板";
            floating->setTitle(title);
            floating->update();
        }
    };
    updateTitle();
    floating->setTitleConnection(area->currentChanged.connect(updateTitle));
    floating->setTabsConnection(area->tabsChanged.connect(updateTitle));
}

const char* sideName(DockSide s) {
    switch (s) {
    case DockSide::Left:
        return "left";
    case DockSide::Top:
        return "top";
    case DockSide::Bottom:
        return "bottom";
    default:
        return "right";
    }
}

// 持久化主键：空 id 退回标题（和 PipeUI 一致）
std::string dockId(const DockWidget* d) {
    if (!d) return std::string();
    return d->id().empty() ? d->title() : d->id();
}

}  // namespace

DockManager::DockManager(Widget* parent) : Widget(parent) {
    setCursor(CursorShape::Arrow);
    container_ = new DockContainer(this, this);
    addChild(container_);
    container_->areaCreated.connect([this](DockArea* area) {
        if (buttonFactory_) area->titleBar()->setCustomButtons(buttonFactory_(area));
    });

    for (DockSide s : {DockSide::Left, DockSide::Right, DockSide::Top, DockSide::Bottom}) {
        auto* bar = new DockAutoHideBar(this, s, this);
        addChild(bar);
        bar->activated.connect([this](DockWidget* d) { openAutoHideFlyout(d); });
        bars_.push_back(bar);
    }
    installWindowHooks();
}

DockManager::~DockManager() {
    lifetime_.reset();
    guard_.reset();
    cleanupDrag();
    closeAutoHideFlyout();
    for (const auto& entry : floatWindows_) delete entry.second;
    for (Widget* widget : pendingDelete_) delete widget;
}

// ---------------------------------------------------------------- 面板

DockWidget* DockManager::addDockWidget(DockSide side, DockWidget* dock, DockArea* ref) {
    if (!dock || (dock->owner_ && dock->owner_ != this)) return nullptr;
    if (dock->area()) return dock;
    if (!dock->id().empty() && dockWidget(dock->id()) && dockWidget(dock->id()) != dock) return nullptr;
    if (!dock->owner_) docks_.push_back(dock);
    dock->owner_ = this;
    dock->closed_ = false;
    if (!dock->parent()) addChild(dock);
    DockArea* area = container_->addDockWidget(side, dock, ref);
    modes_[dock] = ViewMode::Docked;
    if (area) area->setCurrentIndex(area->indexOf(dock));
    layoutBars();
    return dock;
}

void DockManager::removeDockWidget(DockWidget* dock, bool destroy) {
    if (!dock || dock->owner_ != this) return;
    if (dragging_ == dock) cancelDockDrag();
    DockArea* area = dock->area();
    if (area && expandedArea_ == area) closeAutoHideFlyout();
    if (dock == centralDock_ && destroy) setCentralDockWidget(nullptr);
    if (area) area->removeDockWidget(dock, false);
    dock->setVisible(false);
    dock->closed_ = true;
    modes_.erase(dock);
    if (destroy) {
        docks_.erase(std::remove(docks_.begin(), docks_.end(), dock), docks_.end());
        dock->owner_ = nullptr;
        dock->setParent(nullptr);
        scheduleDelete(dock);
    } else {
        dock->setParent(this);
    }
    refreshAutoHideBars();
}

void DockManager::restoreDockWidget(DockWidget* dock) {
    if (!dock || dock->area()) return;
    for (DockArea* area : container_->areas()) {
        if (isCentralArea(area)) continue;
        addDockWidget(DockSide::Center, dock, area);
        return;
    }
    addDockWidget(container_->isEmpty() ? DockSide::Center : DockSide::Right, dock);
    if (dock == centralDock_) applyCentralState();
}

DockWidget* DockManager::dockWidget(const std::string& id) const {
    if (id.empty()) return nullptr;
    for (DockWidget* d : docks_) {
        if (d && (d->id() == id || (d->id().empty() && d->title() == id))) return d;
    }
    return nullptr;
}

DockWidget* DockManager::dockWidgetByTitle(const std::string& title) const {
    for (DockWidget* d : docks_) {
        if (d && d->title() == title) return d;
    }
    return nullptr;
}

DockArea* DockManager::dockAreaAt(const Point& globalPos) const {
    if (!container_) return nullptr;
    const Point local = container_->mapFromGlobal(globalPos);
    return container_->areaAt(local);
}

// ---------------------------------------------------------------- 中央区

void DockManager::setCentralWidget(Widget* w) {
    if (!w) {
        setCentralDockWidget(nullptr);
        return;
    }
    DockWidget* dock = dockWidget(CentralDockId);
    if (!dock) dock = addDockWidget(container_->isEmpty() ? DockSide::Center : DockSide::Right,
                                    new DockWidget(CentralDockId, "工作区"));
    dock->setContent(w);
    setCentralDockWidget(dock);
}

void DockManager::setCentralDockWidget(DockWidget* dock) {
    if (dock && (dock->owner_ != this || !dock->area() || viewMode(dock) != ViewMode::Docked)) return;
    if (dock != centralDock_) {
        if (centralDock_) {
            centralDock_->setFeatures(centralFeatures_);
            if (auto* area = centralDock_->area()) area->setContentMargin(6);
        }
        if (dock && dock->area()->count() > 1) {
            DockArea* previous = dock->area();
            container_->applyAreaDrop({previous, DockSide::Right, {}, -1}, takeAreaFor(dock));
        }
        centralDock_ = dock;
        centralFeatures_ = dock ? dock->features() : 0;
    }
    central_ = dock ? dock->content() : nullptr;
    applyCentralState();
}

void DockManager::applyCentralState() {
    if (!centralDock_) return;
    const auto restricted = DockFeature::Movable | DockFeature::Floatable | DockFeature::AutoHideable;
    // 非受限位以"面板现在是什么"为准：钉住之后调用方还可能 setClosable / setFeatures，
    // 以前这里整份拿 centralFeatures_ 回写，会把刚设的位无声抹掉。
    centralFeatures_ = (centralDock_->features() & ~restricted) | (centralFeatures_ & restricted);
    centralDock_->setFeatures(centralFeatures_ & ~restricted);
    if (auto* area = centralDock_->area()) area->setContentMargin(0);
}


bool DockManager::isCentralArea(const DockArea* area) const {
    return area && centralDock_ && centralDock_->area() == area;
}

// 工作区 = 工作区内容里的一块内层 DockManager。只做两件事：把内容接上、记下它，
// 让快照/透视知道要连带存。内层自己那套树、浮窗、拖拽状态与这里完全无关，
// 所以"内部怎么拖"和"外面怎么拖"天然互不干扰，不用再加任何隔离判断。
void DockManager::setWorkspaceManager(DockManager* mgr) {
    if (mgr == this) return;
    workspace_ = mgr;
    if (!mgr) return;
    mgr->workspaceTabBar_ = true;
    mgr->update();
    setCentralWidget(mgr);
    // 工作区那枚面板自己不许关、不许浮、不许收边：它只是种"容器"，关的是里面的文档页
    if (centralDock_) centralDock_->setClosable(false);
    applyCentralState();
}

DockManager::ViewMode DockManager::viewMode(const DockWidget* dock) const {
    if (!dock) return ViewMode::Docked;
    const auto it = modes_.find(const_cast<DockWidget*>(dock));
    return it == modes_.end() ? ViewMode::Docked : it->second;
}

bool DockManager::isFloating(const DockWidget* dock) const { return viewMode(dock) == ViewMode::Floating; }

bool DockManager::isAutoHidden(const DockWidget* dock) const { return viewMode(dock) == ViewMode::AutoHidden; }

bool DockManager::isDockAreaFloating(const DockArea* area) const {
    return floatWindows_.contains(const_cast<DockArea*>(area));
}

bool DockManager::isManagedOutsideContainer(const DockArea* area) const {
    return isDockAreaFloating(area) || isDockAreaAutoHidden(area);
}

bool DockManager::canFloatArea(const DockArea* area) const {
    // 工作区是固定区域：内部的文档页/区域都不能浮出成独立窗口
    if (workspaceTabBar_) return false;
    return area && area->count() > 0 && !isCentralArea(area) &&
           std::ranges::all_of(area->docks(), [](const DockWidget* d) { return d->hasFeature(DockFeature::Floatable); });
}

bool DockManager::canAutoHideArea(const DockArea* area) const {
    // 工作区不支持自动隐藏收边
    if (workspaceTabBar_) return false;
    return area && area->count() > 0 && !isCentralArea(area) &&
           std::ranges::all_of(area->docks(), [](const DockWidget* d) { return d->hasFeature(DockFeature::AutoHideable); });
}

void DockManager::setTitleBarButtonFactory(TitleBarButtonFactory factory) {
    buttonFactory_ = std::move(factory);
    for (DockArea* area : container_->areas()) {
        area->titleBar()->setCustomButtons(buttonFactory_ ? buttonFactory_(area) : std::vector<Widget*>{});
    }
    for (const auto& entry : floatWindows_) {
        entry.first->titleBar()->setCustomButtons(buttonFactory_ ? buttonFactory_(entry.first) : std::vector<Widget*>{});
    }
    for (const auto& group : hiddenGroups_) {
        group.area->titleBar()->setCustomButtons(buttonFactory_ ? buttonFactory_(group.area) : std::vector<Widget*>{});
    }
}

void DockManager::setSplitterGripVisible(bool visible) {
    container_->setSplitterGripVisible(visible);
}

void DockManager::setViewMode(DockWidget* dock, ViewMode mode) {
    if (!dock) return;
    const ViewMode cur = viewMode(dock);
    if (cur == mode) return;
    if (mode == ViewMode::Floating) setDockWidgetFloating(dock, true);
    else if (mode == ViewMode::AutoHidden) setDockWidgetAutoHidden(dock, true);
    else {
        if (cur == ViewMode::Floating) setDockWidgetFloating(dock, false);
        else if (cur == ViewMode::AutoHidden) setDockWidgetAutoHidden(dock, false);
    }
}

// 把面板单独拆成一块区域（同组还有别的面板时，浮出的只是它自己）
DockArea* DockManager::takeAreaFor(DockWidget* dock) {
    DockArea* area = dock->area();
    if (!area) return nullptr;
    if (area->count() == 1) return area;

    DockArea* solo = container_->makeArea(nullptr);
    solo->addDockWidget(dock);   // addDockWidget 会把它从原区域摘掉
    return solo;
}

DockManager::FloatOrigin DockManager::detachWithOrigin(DockArea* area) {
    auto* splitter = dynamic_cast<Splitter*>(area->parent());
    FloatOrigin origin;
    if (container_->containsSplitter(splitter)) {
        origin.splitter = splitter;
        origin.path = container_->nodePath(splitter);
    }
    const auto placement = container_->detachArea(area);
    origin.index = placement.index;
    origin.sizes = placement.sizes;
    return origin;
}

DockAreaPlacement DockManager::resolveOrigin(const FloatOrigin& origin) const {
    if (origin.index < 0) return {};
    Splitter* splitter = origin.splitter ? origin.splitter : container_->splitterAt(origin.path);
    return container_->containsSplitter(splitter) ? DockAreaPlacement{splitter, origin.index, origin.sizes}
                                                   : DockAreaPlacement{};
}

void DockManager::setDockWidgetFloating(DockWidget* dock, bool on) {
    if (!dock || !dock->area() || workspaceTabBar_) return;
    if (!on) {
        if (isFloating(dock)) dockAreaBack(dock->area());
        return;
    }
    if (isFloating(dock) || isCentralArea(dock->area()) || !dock->hasFeature(DockFeature::Floatable)) return;
    if (isAutoHidden(dock)) restoreAutoHideDockArea(dock->area());

    DockArea* source = dock->area();
    auto* splitter = dynamic_cast<Splitter*>(source->parent());
    DockArea* solo = takeAreaFor(dock);
    if (solo != source && container_->containsSplitter(splitter)) {
        splitter->insertWidget(splitter->indexOf(source) + 1, solo);
    }
    floatDockArea(solo);
}

void DockManager::floatDockArea(DockArea* area) {
    if (!canFloatArea(area)) return;
    if (auto shown = floatWindows_.find(area); shown != floatWindows_.end()) {
        shown->second->raiseToFront();
        return;
    }
    if (isDockAreaAutoHidden(area)) restoreAutoHideDockArea(area);
    if (!hasPendingFloatSize_) {
        pendingFloatSize_ = floatingSize(area, area->count() > 1);
        hasPendingFloatSize_ = true;
    }
    Point pos = area->mapToGlobal(Point(0, 0));
    if (hasFloatDropPos_) {
        pos = floatDropPos_;
        hasFloatDropPos_ = false;
    }
    floatOrigin_[area] = detachWithOrigin(area);
    for (DockWidget* dock : area->docks()) modes_[dock] = ViewMode::Floating;
    floatArea(area, pos, area->count() > 1 || dragWholeArea_);
    layoutBars();
}

void DockManager::releaseFloatWindow(DockArea* area, FloatOrigin* keepOrigin) {
    auto it = floatWindows_.find(area);
    if (it == floatWindows_.end()) return;
    auto* floating = static_cast<DockFloatWindow*>(it->second);
    floatWindows_.erase(it);
    if (dragHost_ == floating) {
        floating->setMouseGrab(nullptr);
        dragHost_ = nullptr;
    }
    floating->unbindArea();
    floating->release(area);
    area->setParent(nullptr);
    area->setWindowContent(false);
    // 浮窗内拆分过：拿走一块不等于关窗，换一块区域继续当主区域
    const auto rest = floating->container()->areas();
    auto origin = floatOrigin_.extract(area);
    if (keepOrigin) *keepOrigin = origin.empty() ? FloatOrigin{} : origin.mapped();
    if (!rest.empty()) {
        DockArea* next = rest.front();
        floatWindows_[next] = floating;
        // 调用方要拿这块区域回主树时，origin 归它；否则挪给新的主区域，别丢了回停靠点的位置
        if (!keepOrigin && !origin.empty()) floatOrigin_[next] = origin.mapped();
        floating->rebindArea(next);
        bindFloatCaption(floating, next);
        floating->update();
        return;
    }
    floating->hide();
    scheduleDelete(floating);
}

void DockManager::dockAreaBack(DockArea* area) {
    if (!area || !floatWindows_.contains(area)) return;
    FloatOrigin origin;
    releaseFloatWindow(area, &origin);
    container_->reattachArea(area, origin.index < 0 ? DockAreaPlacement{} : resolveOrigin(origin));
    for (DockWidget* dock : area->docks()) modes_[dock] = ViewMode::Docked;
    area->setCurrentIndex(area->currentIndex());
    layoutBars();
}

void DockManager::redockDockArea(DockArea* area) {
    if (!area || !floatWindows_.contains(area) || area->count() == 0) return;
    if (static_cast<DockFloatWindow*>(floatWindows_.at(area))->grouped()) {
        dockAreaBack(area);
        return;
    }
    DockWidget* dock = area->currentDock();
    releaseFloatWindow(area);
    floatOrigin_.erase(area);
    area->takeDockWidgets();
    scheduleDelete(area);
    restoreDockWidget(dock);
}

void DockManager::closeFloatingArea(DockArea* area) {
    if (!area) return;
    const auto window = floatWindows_.find(area);
    if (window == floatWindows_.end()) return;
    // 浮窗里拆分过就关整扇窗：点标题栏的关闭/停靠按钮，语义是"这扇浮窗"而不是"某一格"
    DockContainer* fc = static_cast<DockFloatWindow*>(window->second)->container();
    // close() 会摘下标签，closed 回调还可能改变同窗其他页的归属和可关闭状态。
    const Guard containerLife = fc->guard();
    std::vector<std::pair<DockWidget*, Guard>> pending;
    for (DockArea* page : fc->areas()) {
        for (DockWidget* dock : page->docks()) {
            if (dock->closable()) pending.emplace_back(dock, dock->guard());
        }
    }
    for (const auto& [dock, life] : pending) {
        if (containerLife.expired()) break;
        if (life.alive() && dock->container() == fc && dock->closable()) dock->close();
    }
}

void DockManager::installWindowHooks() {
    Window* host = window();
    if (!host || host == closeHookHost_) return;
    closeHookHost_ = host;
    const std::weak_ptr<int> lifetime = lifetime_;
    host->aboutToClose.connect([this, lifetime, host] {
        if (lifetime.expired() || closeHookHost_ != host) return;
        cancelDockDrag();
        closeAutoHideFlyout();
        for (const auto& entry : floatWindows_) entry.second->hide();
    });
    host->addKeyListener([this, lifetime, host](int key, int modifiers) {
        if (lifetime.expired() || closeHookHost_ != host || host->hasModalOverlay()) return false;
        KeyEvent event(key, modifiers, {});
        return keyPressEvent(event);
    });
}

Size DockManager::floatingSize(const DockArea* area, bool whole) const {
    const int caption = dp(34);
    const int inset = dp(7);
    if (whole) {
        const int width = std::clamp(area->width(), dp(320), dp(900));
        const int height = std::clamp(area->height() + caption, dp(200), dp(720));
        return Size(width + 2 * inset, height + inset);
    }
    const Size content = area->currentDock()->sizeHint();
    return Size(std::clamp(content.w + dp(2), dp(280), dp(760)) + 2 * inset,
                std::clamp(content.h + caption, dp(200), dp(680)) + inset);
}

void DockManager::floatArea(DockArea* area, const Point& position, bool grouped) {
    auto* floating = new DockFloatWindow(this, area, grouped);
    area->setWindowContent(true);
    floating->adopt(area);
    const Size extent = hasPendingFloatSize_ ? pendingFloatSize_ : floatingSize(area, area->count() > 1);
    hasPendingFloatSize_ = false;
    showFloatWindow(floating, area, Rect(position.x, position.y, extent.w, extent.h));
}

void DockManager::showFloatWindow(Window* window, DockArea* area, const Rect& frame) {
    installWindowHooks();
    auto* floating = static_cast<DockFloatWindow*>(window);
    floating->addKeyListener([this, floating](int key, int modifiers) {
        if (floating->hasModalOverlay()) return false;
        KeyEvent event(key, modifiers, {});
        return keyPressEvent(event);
    });
    floatWindows_[area] = floating;
    bindFloatCaption(floating, area);
    floating->setGeometry(frame);
    area->setVisible(true);
    area->setCurrentIndex(area->currentIndex());
    if (dragging_ && !dragWindow_) floating->setNoActivate(true);
    floating->show();
    floating->setGeometry(frame);
#ifdef _WIN32
    if (auto handle = static_cast<HWND>(floating->nativeHandle())) {
        // 浮窗**不设 owner**：owner 被最小化时系统会把 owned 窗口一起藏起来，
        // 而浮窗要能独立显示。改用 WS_EX_TOOLWINDOW 换掉"任务栏 + Alt+Tab 里多一个"
        // 的副作用，层级靠 HWND_TOPMOST 保证压在主窗之上。
        const LONG_PTR ex = GetWindowLongPtrW(handle, GWL_EXSTYLE);
        SetWindowLongPtrW(handle, GWL_EXSTYLE, ex | WS_EX_TOOLWINDOW);
        SetWindowLongPtrW(handle, GWLP_HWNDPARENT, 0);
        SetWindowPos(handle, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }
#endif
}

void DockManager::floatGroup(const std::vector<DockWidget*>& group, const Rect& frame, int active, bool grouped) {
    if (group.empty()) return;
    DockArea* area = container_->makeArea(nullptr);
    for (DockWidget* dock : group) {
        area->addDockWidget(dock);
        modes_[dock] = ViewMode::Floating;
        dock->closed_ = false;
    }
    area->setCurrentIndex(active);
    pendingFloatSize_ = Size(frame.w, frame.h);
    hasPendingFloatSize_ = true;
    floatArea(area, Point(frame.x, frame.y), grouped);
}

DockAutoHideBar* DockManager::barForSide(DockSide side) const {
    for (DockAutoHideBar* bar : bars_) if (bar->side() == side) return bar;
    return nullptr;
}

DockSide DockManager::nearestSide(DockArea* area) const {
    if (!area || !container_->containsSplitter(dynamic_cast<Splitter*>(area->parent()))) return DockSide::Right;
    const Rect box = area->rectInContainer();
    const Rect host = container_->rect();
    const int distances[] = {box.x - host.x, host.w - box.x - box.w, box.y - host.y, host.h - box.y - box.h};
    const DockSide sides[] = {DockSide::Left, DockSide::Right, DockSide::Top, DockSide::Bottom};
    return sides[std::min_element(std::begin(distances), std::end(distances)) - distances];
}

bool DockManager::isDockAreaAutoHidden(const DockArea* area) const {
    return std::ranges::any_of(hiddenGroups_, [area](const HiddenGroup& group) { return group.area == area; });
}

void DockManager::setDockWidgetAutoHidden(DockWidget* dock, bool on) {
    setDockWidgetAutoHidden(dock, on, DockSide::None);
}

void DockManager::setDockWidgetAutoHidden(DockWidget* dock, bool on, DockSide side) {
    if (!dock || dock->owner_ != this || workspaceTabBar_ || (side != DockSide::None && !barForSide(side))) return;
    if (!on) {
        if (isAutoHidden(dock)) restoreAutoHideDockArea(dock->area());
        return;
    }
    if (isAutoHidden(dock) || isCentralArea(dock->area()) || !dock->hasFeature(DockFeature::AutoHideable)) return;
    if (isFloating(dock)) dockAreaBack(dock->area());

    DockArea* source = dock->area();
    if (side == DockSide::None) side = nearestSide(source);
    if (!dockSideAllowed(side, dock->allowedSides())) return;
    auto* splitter = source ? dynamic_cast<Splitter*>(source->parent()) : nullptr;
    DockArea* area = source ? takeAreaFor(dock) : container_->makeArea(dock);
    if (source && area != source && container_->containsSplitter(splitter)) {
        splitter->insertWidget(splitter->indexOf(source) + 1, area);
    }
    setDockAreaAutoHide(area, side);
}

void DockManager::setDockAreaAutoHide(DockArea* area, DockSide side) {
    if (!canAutoHideArea(area) || isDockAreaAutoHidden(area)) return;
    if (side == DockSide::None) side = nearestSide(area);
    if (!barForSide(side) || !std::ranges::all_of(area->docks(), [side](const DockWidget* dock) {
            return dockSideAllowed(side, dock->allowedSides());
        })) return;
    FloatOrigin origin;
    if (floatWindows_.contains(area)) {
        releaseFloatWindow(area);
        auto previous = floatOrigin_.extract(area);
        if (!previous.empty()) origin = std::move(previous.mapped());
    } else {
        origin = detachWithOrigin(area);
    }
    area->setParent(this);
    area->setVisible(false);
    for (DockWidget* dock : area->docks()) {
        modes_[dock] = ViewMode::AutoHidden;
        dock->setVisible(false);
        dock->closed_ = false;
    }
    hiddenGroups_.push_back({area, side, 300, std::move(origin)});
    refreshAutoHideBars();
}

void DockManager::restoreAutoHideDockArea(DockArea* area) {
    const auto it = std::ranges::find_if(hiddenGroups_, [area](const HiddenGroup& group) { return group.area == area; });
    if (it == hiddenGroups_.end()) return;
    if (expandedArea_ == area) closeAutoHideFlyout();
    const auto origin = std::move(it->origin);
    hiddenGroups_.erase(it);
    container_->reattachArea(area, resolveOrigin(origin));
    for (DockWidget* dock : area->docks()) modes_[dock] = ViewMode::Docked;
    area->setCurrentIndex(area->currentIndex());
    refreshAutoHideBars();
}

void DockManager::refreshAutoHideBars() {
    for (DockAutoHideBar* bar : bars_) {
        std::vector<DockArea*> areas;
        for (const HiddenGroup& group : hiddenGroups_) if (group.side == bar->side()) areas.push_back(group.area);
        bar->setAreas(std::move(areas), tabMode_, labelMode_, tabOrientation_);
    }
    layoutBars();
    update();
}

void DockManager::setAutoHideLabelMode(DockAutoHideLabelMode mode) {
    labelMode_ = mode;
    refreshAutoHideBars();
}

void DockManager::setAutoHideTabOrientation(DockAutoHideTabOrientation orientation) {
    tabOrientation_ = orientation;
    refreshAutoHideBars();
}

void DockManager::setAutoHideTabMode(DockAutoHideTabMode mode) {
    closeAutoHideFlyout();
    tabMode_ = mode;
    refreshAutoHideBars();
}

void DockManager::setAutoHideFlyoutResizable(bool enabled) {
    flyoutResizable_ = enabled;
    if (flyout_) flyout_->setResizable(enabled);
}

void DockManager::openAutoHideFlyout(DockWidget* dock) {
    if (!dock || !isAutoHidden(dock)) return;
    DockArea* area = dock->area();
    if (flyout_ && expandedArea_ == area && flyout_->dock() == dock) return;
    closeAutoHideFlyout();
    const auto it = std::ranges::find_if(hiddenGroups_, [area](const HiddenGroup& group) { return group.area == area; });
    if (it == hiddenGroups_.end() || !window()) return;

    area->setCurrentIndex(area->indexOf(dock));
    installWindowHooks();
    auto* fly = new DockFlyout(this, it->side, area, tabMode_ == DockAutoHideTabMode::DockTabs);
    fly->setResizable(flyoutResizable_);
    // 收边条的弹出层不走过场动画：它的落点是容器区（收边条右边一格），从窗口外滑进来
    // 会横穿收边条，那几帧里竖条被压住、悬停高亮又掉了，看着就是"鼠标一上去闪一下"。
    fly->setEnterAnimation(false);
    flyout_ = fly;
    expandedArea_ = area;
    window()->addOverlay(fly, Window::OverlayPolicy::Sticky);
    positionFlyout();
    if (auto* bar = barForSide(it->side)) bar->setActiveDock(dock);
    autoHideTimer_.startRepeating(140, [this] { checkAutoHideCollapse(); });
}

void DockManager::positionFlyout() {
    if (!flyout_) return;
    for (const HiddenGroup& group : hiddenGroups_) {
        if (group.area != expandedArea_) continue;
        const Point screen = container_->mapToGlobal(Point(0, 0));
        const Point local = window()->mapFromGlobal(screen);
        flyout_->position(Rect(local.x, local.y, container_->width(), container_->height()), group.extent);
        break;
    }
}

void DockManager::resizeAutoHideFlyout(int extent) {
    for (HiddenGroup& group : hiddenGroups_) {
        if (group.area != expandedArea_) continue;
        const bool vertical = group.side == DockSide::Left || group.side == DockSide::Right;
        const int available = vertical ? container_->width() : container_->height();
        group.extent = std::clamp(static_cast<int>(std::lround(extent / scaleFactor())), 60,
                                  std::max(60, static_cast<int>(available / scaleFactor()) - 40));
        positionFlyout();
        break;
    }
}

void DockManager::checkAutoHideCollapse() {
    if (!flyout_ || flyout_->isResizing()) return;
    int x = 0;
    int y = 0;
    detail::platformCursorPos(&x, &y);
    const Point screen(x, y);
    DockAutoHideBar* bar = barForSide(flyout_->side());
    if (!flyout_->rect().contains(flyout_->mapFromGlobal(screen)) &&
        !bar->rect().contains(bar->mapFromGlobal(screen))) closeAutoHideFlyout();
}

void DockManager::closeAutoHideFlyout() {
    if (!flyout_) return;
    autoHideTimer_.stop();
    DockFlyout* fly = flyout_;
    DockArea* area = expandedArea_;
    flyout_ = nullptr;
    expandedArea_ = nullptr;
    if (auto* bar = barForSide(fly->side())) bar->setActiveDock(nullptr);
    fly->detachArea();
    area->setParent(this);
    area->setVisible(false);
    for (DockWidget* dock : area->docks()) dock->setVisible(false);
    if (auto* host = fly->window()) host->closeOverlay(fly);
}

// ---------------------------------------------------------------- 布局

void DockManager::layoutBars() {
    Rect r = rect();
    int left = 0, right = 0, top = 0, bottom = 0;
    bool anyLeft = false, anyRight = false, anyTop = false, anyBottom = false;
    for (DockAutoHideBar* b : bars_) {
        if (!b) continue;
        const bool on = b->isVisible();
        switch (b->side()) {
        case DockSide::Left:
            anyLeft = on;
            break;
        case DockSide::Right:
            anyRight = on;
            break;
        case DockSide::Top:
            anyTop = on;
            break;
        default:
            anyBottom = on;
            break;
        }
    }
    if (anyLeft) left = barForSide(DockSide::Left)->extent();
    if (anyRight) right = barForSide(DockSide::Right)->extent();
    if (anyTop) top = barForSide(DockSide::Top)->extent();
    if (anyBottom) bottom = barForSide(DockSide::Bottom)->extent();

    if (container_) {
        container_->setGeometry(Rect(r.x + left, r.y + top, std::max(0, r.w - left - right),
                                     std::max(0, r.h - top - bottom)));
    }
    for (DockAutoHideBar* b : bars_) {
        if (!b) continue;
        const int e = b->extent();
        switch (b->side()) {
        case DockSide::Left:
            b->setGeometry(Rect(r.x, r.y + top, e, std::max(0, r.h - top - bottom)));
            break;
        case DockSide::Right:
            b->setGeometry(Rect(r.x + r.w - e, r.y + top, e, std::max(0, r.h - top - bottom)));
            break;
        case DockSide::Top:
            b->setGeometry(Rect(r.x + left, r.y, std::max(0, r.w - left - right), e));
            break;
        default:
            b->setGeometry(Rect(r.x + left, r.y + r.h - e, std::max(0, r.w - left - right), e));
            break;
        }
    }
}

Size DockManager::sizeHint() const { return Size(dp(800), dp(520)); }

void DockManager::setStyle(const DockStyle& s) {
    style_ = s;
    hasStyle_ = true;
    update();
}

void DockManager::clearStyle() {
    hasStyle_ = false;
    update();
}

const DockStyle& DockManager::dockStyle() const {
    if (hasStyle_) return style_;
    cachedStyle_ = resolveDock(theme());
    return cachedStyle_;
}

void DockManager::paint(Canvas& c) { c.fillRect(rect(), dockStyle().windowBg); }

void DockManager::notifyStyleChanged() {
    Widget::notifyStyleChanged();
    // 自动隐藏条靠边贴的厚度、浮层位置都是 dp 派生量；换主题或换屏后不重排就会
    // 在旧的厚度上画出新厚度的条，中间缝一条背景色。
    layoutBars();
    positionFlyout();
}

void DockManager::resizeEvent(const Size& oldSize) {
    Widget::resizeEvent(oldSize);
    installWindowHooks();
    layoutBars();
    positionFlyout();
}

void DockManager::scheduleDelete(Widget* w) {
    if (!w || std::ranges::find(pendingDelete_, w) != pendingDelete_.end()) return;
    pendingDelete_.push_back(w);
    setAnimated(true);
}

bool DockManager::animate(double dtMs) {
    (void)dtMs;
    bool busy = false;

    if (!pendingDelete_.empty()) {
        std::vector<Widget*> doomed;
        doomed.swap(pendingDelete_);
        for (Widget* w : doomed) {
            if (!w) continue;
            // 删之前先从父级布局里摘干净：父级（分割条）还留着这块已释放的指针，
            // 下一帧重绘就会按野指针的几何去画，直接越界读像素缓冲。
            if (auto* parent = dynamic_cast<Splitter*>(w->parent())) parent->removeWidget(w);
            else if (w->parent()) w->setParent(nullptr);
            delete w;
        }
        busy = true;
    }

    if (!busy) setAnimated(false);
    return busy;
}

// ---------------------------------------------------------------- 拖拽

bool DockManager::beginDockDrag(DockWidget* dock, const Point& globalPos) {
    return beginDockTabDrag(dock, globalPos, -1);
}

bool DockManager::beginDockTabDrag(DockWidget* dock, const Point& globalPos, int activeBeforePress) {
    if (!dock || !dock->area() || !window() || !dock->hasFeature(DockFeature::Movable) ||
        isCentralArea(dock->area()) || isAutoHidden(dock)) return false;
    // "拖这一页等于拖整扇浮窗"只对浮窗的**主格**成立（它才在 floatWindows_ 里挂着窗口）。
    // 窗内切出来的副格也是浮动态、通常也只有一页，但它没有自己的窗口可移动，
    // 拖它的页签要按"搬这一格"处理，否则按下去什么都不发生（页签看着能抓却抓不动）。
    if (isDockAreaFloating(dock->area()) && dock->area()->count() == 1) {
        return beginFloatingWindowMove(dock, globalPos);
    }
    cancelDockDrag();
    dragging_ = dock;
    dragSourceArea_ = dock->area();
    dragOriginArea_ = dragSourceArea_;
    dragOriginIndex_ = dragSourceArea_->indexOf(dock);
    dragOriginActive_ = activeBeforePress < 0 ? dragSourceArea_->currentIndex() : activeBeforePress;
    dragHost_ = dragSourceArea_->window();
    dragAnchor_ = Point(dp(80), dp(24));
    preview_ = std::make_unique<DockDropPreview>();
    refreshDragTarget(globalPos);
    return true;
}

bool DockManager::beginAreaDrag(DockArea* area, const Point& globalPos) {
    if (isDockAreaFloating(area)) return beginFloatingWindowMove(area->currentDock(), globalPos);
    if (!canFloatArea(area) || !std::ranges::all_of(area->docks(), [](const DockWidget* dock) {
            return dock->hasFeature(DockFeature::Movable);
        }) || !beginDockDrag(area->currentDock(), globalPos)) return false;
    dragWholeArea_ = true;
    const Point origin = area->mapToGlobal(Point(0, 0));
    dragAnchor_ = Point(globalPos.x - origin.x, globalPos.y - origin.y);
    detachDragWindow(globalPos);
    refreshDragTarget(globalPos);
    return isDragging();
}

bool DockManager::beginFloatingWindowMove(DockWidget* dock, const Point& globalPos) {
    if (!dock || !window() || !floatWindows_.contains(dock->area())) return false;
    cancelDockDrag();
    dragging_ = dock;
    dragArea_ = dock->area();
    dragHost_ = dragArea_->window();
    dragWindow_ = floatWindows_.at(dragArea_);
    dragWholeArea_ = static_cast<DockFloatWindow*>(dragWindow_)->grouped();
    dragFromFloat_ = true;
    dragWindowOriginal_ = normalFrame(*dragWindow_);
    dragWindowMaximized_ = dragWindow_->isMaximized();
    const Rect before = dragWindow_->frameGeometry();
    if (dragWindowMaximized_) dragWindow_->toggleMaximize();
    const Rect frame = dragWindow_->frameGeometry();
#ifdef _WIN32
    // 几扇浮窗都是 TOPMOST：同级窗口之间按 z 序叠放，正在拖的这扇必须提到最前面，
    // 否则会被另一扇（更晚创建/刚被激活的）压住，"拖着的窗反倒在下面"。
    if (void* handle = dragWindow_->nativeHandle()) {
        SetWindowPos(static_cast<HWND>(handle), HWND_TOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
#endif
    dragAnchor_ = Point(std::clamp(globalPos.x - before.x, 0, frame.w), std::max(0, globalPos.y - before.y));
    preview_ = std::make_unique<DockDropPreview>();
    startDragPolling();
    updateDockDrag(globalPos);
    return true;
}

// ------------------------------------------------------------------ 起手带
// 指针是否还压在"源区域"的页签带上。只有还在带上才允许"不脱窗"，
// 一旦离开就立刻脱出（PipeUI isOverSourceTitleBar 的同一套判定）。
bool DockManager::isOverSourceTitleBar(const Point& globalPos) const {
    if (!dragging_ || !dragSourceArea_ || dragSourceArea_->window() != dragHost_) return false;
    const DockTitleBar* bar = dragSourceArea_->titleBar();
    return bar->isVisible() && bar->rect().contains(bar->mapFromGlobal(globalPos));
}

void DockManager::updateDockDrag(const Point& globalPos) {
    if (!dragging_) return;
    if (!dragHost_ && !window()) return;

    // ① 已经脱出成真窗口：整扇窗跟着光标走（抓取点压在标题带上，和 PipeUI moveDragWindowTo 一致）
    if (dragWindow_) {
        const Rect g = dragWindow_->frameGeometry();
        const Point target(globalPos.x - dragAnchor_.x, globalPos.y - dragAnchor_.y);
        if (g.x != target.x || g.y != target.y) {
            dragWindow_->setGeometry(Rect(target.x, target.y, g.w, g.h));
        }
        refreshDragTarget(globalPos);
        return;
    }

    // ② 还在起手那条页签带上：只做页签重排/同组落点提示，先不脱出
    if (isOverSourceTitleBar(globalPos)) {
        refreshDragTarget(globalPos);
        return;
    }

    // ③ 离开页签带 = 立刻脱成真浮窗，再算落点（工作区不允许脱窗，只在区内换位/停靠）
    if (!workspaceTabBar_ && (dragWholeArea_ || dragging_->hasFeature(DockFeature::Floatable)))
        detachDragWindow(globalPos);
    refreshDragTarget(globalPos);
}

// 脱成真浮窗：走既有 setDockWidgetFloating（记 placements_ / floatOrigin_ / 建窗 / 注册），
// 位置给光标、尺寸保持原样，免得"起手先弹到别处再跟过来"。
void DockManager::detachDragWindow(const Point& globalPos) {
    if (!dragging_ || dragWindow_ || workspaceTabBar_) return;
    DockArea* area = dragging_->area();
    if (!area) return;

    const Size keep = floatingSize(area, dragWholeArea_);
    // 抓取点必须落在标题带上：从页签正中间抓起来时 x 可能超出窗宽，夹一夹
    // （PipeUI detachToFloatingWindow 里同一段 clamp）
    dragAnchor_.x = std::clamp(dragAnchor_.x, dp(16), std::max(dp(16), keep.w - dp(48)));
    dragAnchor_.y = std::clamp(dragAnchor_.y, dp(6), dp(28));

    floatDropPos_ = Point(globalPos.x - dragAnchor_.x, globalPos.y - dragAnchor_.y);
    hasFloatDropPos_ = true;
    pendingFloatSize_ = keep;
    hasPendingFloatSize_ = true;
    if (dragWholeArea_) floatDockArea(area);
    else if (isDockAreaFloating(area)) floatDockArea(takeAreaFor(dragging_));
    else setDockWidgetFloating(dragging_, true);

    auto it = floatWindows_.find(dragging_->area());
    if (it == floatWindows_.end() || !it->second) {
        // 建窗失败：这一趟当没发生
        cleanupDrag();
        return;
    }
    dragArea_ = dragging_->area();
    dragWindow_ = it->second;
    dragOwnsWindow_ = true;
    // 拖拽期间不抢激活：点它不激活，鼠标捕获还留在主窗；松手留在原处时再摘掉
    dragWindow_->setNoActivate(true);
    dragWindow_->setGeometry(Rect(globalPos.x - dragAnchor_.x, globalPos.y - dragAnchor_.y,
                                  dragWindow_->width(), dragWindow_->height()));

    // 源区域可能就是这块区域的最后一枚页签，摘掉后它的标题带连控件一起没了，
    // 后面的 mouse move/release 就收不到 —— 立刻切到轮询（PipeUI 同一处理）。
    startDragPolling();
}

void DockManager::startDragPolling() {
    dragPollTicks_ = 0;
    dragPollTimer_.startRepeating(16, [this] { pollDragCursor(); });
}

void DockManager::stopDragPolling() {
    dragPollTimer_.stop();
}

void DockManager::pollDragCursor() {
    if (!dragging_ || !dragWindow_) {
        stopDragPolling();
        return;
    }
    ++dragPollTicks_;
#ifdef _WIN32
    if (GetAsyncKeyState(VK_ESCAPE) & 0x8000) {
        cancelDockDrag();
        return;
    }
#endif
    int x = 0;
    int y = 0;
    detail::platformCursorPos(&x, &y);
    const Point cursor(x, y);
    if (detail::platformLeftButtonDown()) {
        updateDockDrag(cursor);
        return;
    }
    // 刚建窗的头两帧系统状态可能还没稳定，别急着当"松手"
    if (dragPollTicks_ <= 2) return;
    endDockDrag(cursor);
}

void DockManager::refreshDragTarget(const Point& globalPos) {
    refreshDragTargetImpl(globalPos);
    updateTabPlaceholders();
}

// 占位拖动：拖的是单页签、且落点就是它自己那条页签带时，让源条留一个空槽。
// 拷贝到别的区域（插页签 / 并组）时源条恢复原样，免得"这一页看着没了其实还在"。
void DockManager::updateTabPlaceholders() {
    DockArea* area = dragSourceArea_;
    if (!area) return;
    DockTitleBar* bar = area->titleBar();
    if (!bar) return;
    const bool onOwnStrip = !dragWholeArea_ && !dragWindow_ && target_.valid() &&
                            target_.side == DockSide::Center && target_.tabIndex >= 0 &&
                            target_.area == area && bar->isVisible();
    if (!onOwnStrip) {
        bar->clearDragState();
        return;
    }
    bar->setDragState(dragOriginIndex_, target_.tabIndex);
}

void DockManager::refreshDragTargetImpl(const Point& globalPos) {
    if (!dragging_ || !preview_) return;
    target_ = {};
    hoverArea_ = nullptr;
    dropContainer_ = container_;
    dragAutoHideSide_ = DockSide::None;
    dragAutoHideTarget_ = nullptr;
    dragAutoHideIndex_ = -1;
    DockSides allowed = dragging_->allowedSides();
    if (dragWholeArea_ && dragArea_) {
        for (DockWidget* dock : dragArea_->docks()) allowed &= dock->allowedSides();
    }
    for (DockAutoHideBar* bar : bars_) bar->setDropMarker(-1, false);

    // 源浮窗遮住主窗时，源页签带的重排优先于底下的停靠落点。
    if (!dragWindow_ && isDockAreaFloating(dragSourceArea_) && isOverSourceTitleBar(globalPos)) {
        DockTitleBar* bar = dragSourceArea_->titleBar();
        const int index = bar->tabInsertionIndex(bar->mapFromGlobal(globalPos));
        if (index >= 0) {
            target_ = {dragSourceArea_, DockSide::Center, {}, index};
            // 重排就发生在它现在这棵树里（主窗或某扇浮窗自己的容器），落地时不能把它摘出去
            dropContainer_ = dragSourceArea_->container() ? dragSourceArea_->container() : container_;
            preview_->showTabInsertion(window(), *bar, target_);
        } else {
            preview_->hide();
        }
        return;
    }

    const auto snap = dragWindow_ ? snapAt(globalPos, dragWindow_->dp(dragSnap_.isEmpty() ? 10 : 16)) : SnapTarget{};
    dragSnap_ = {};
    dragSnapMaximize_ = false;
    if (!snap.top) {
        for (DockAutoHideBar* bar : bars_) {
            if (!bar->isVisible() || !dockSideAllowed(bar->side(), allowed) ||
                !(dragWholeArea_ ? canAutoHideArea(dragArea_) : dragging_->hasFeature(DockFeature::AutoHideable))) continue;
            const Point local = bar->mapFromGlobal(globalPos);
            if (!bar->rect().contains(local)) continue;
            const int cell = bar->tabAt(local);
            dragAutoHideSide_ = bar->side();
            dragAutoHideTarget_ = dragWholeArea_ ? nullptr : bar->areaAt(cell);
            dragAutoHideIndex_ = cell < 0 ? bar->cellCount() : cell;
            if (cell >= 0 && !dragAutoHideTarget_) {
                const Rect bounds = bar->tabRect(cell);
                const bool vertical = bar->side() == DockSide::Left || bar->side() == DockSide::Right;
                if (vertical ? local.y >= bounds.y + bounds.h / 2 : local.x >= bounds.x + bounds.w / 2) {
                    ++dragAutoHideIndex_;
                }
            }
            bar->setDropMarker(dragAutoHideIndex_, !dragAutoHideTarget_);
            break;
        }
    }
    if (dragWindow_) {
        const float opacity = dragAutoHideSide_ == DockSide::None ? .88f : .66f;
        if (dragWindow_->opacity() != opacity) dragWindow_->setOpacity(opacity);
    }

    if (!snap.top && dragAutoHideSide_ == DockSide::None && dockSideAllowed(DockSide::Center, allowed)) {
        Window* under = detail::platformWindowAtPointBesides(globalPos.x, globalPos.y,
                                                              dragWindow_ ? dragWindow_->nativeHandle() : nullptr);
        for (const auto& entry : floatWindows_) {
            if (!under) {
                // 拿不到平台窗口（无原生句柄的单测环境）：退回按浮窗容器矩形命中，
                // 跳过跟着光标走的那扇窗，否则它永远压在自己下面
                if (entry.second == dragWindow_) continue;
            } else if (under != entry.second) {
                continue;
            }
            auto* floatWin = static_cast<DockFloatWindow*>(entry.second);
            DockContainer* fc = floatWin->container();
            const Point local = fc->mapFromGlobal(globalPos);
            if (!fc->rect().contains(local)) continue;
            DockArea* hover = nullptr;
            DockDropTarget t;
            // 只有"整组拖动"才排除源区域（把一组切到自己旁边没意义）；
            // 拖单页签和主窗一样正常参与十字判定：中央=并回这组，四边=在窗内切一刀
            DockArea* exclude = dragWholeArea_ ? dragSourceArea_ : nullptr;
            // 浮窗里也是一棵真的停靠树：四边（窗内切一刀）、页签带（插页签）、中央（并组）
            // 全都由容器自己算，和主窗走同一套判定，这才是"浮窗里也要有箭头"。
            fc->dropTargetAt(local, &t, &hover, exclude, allowed);
            // 整组拖动压在自己这扇窗上：保持"拆成独立窗口"的老语义，不给落点
            if (dragWholeArea_ && dragArea_ && dragArea_->container() == fc && t.side != DockSide::Center) {
                preview_->hide();
                return;
            }
            dropContainer_ = fc;
            target_ = t;
            hoverArea_ = hover;
            // 窗内页签条：和主窗一样画"插到两枚页签之间"的分割线
            if (!dragWholeArea_ && t.valid() && t.side == DockSide::Center && t.tabIndex >= 0 &&
                t.area && t.area->titleBar()->isVisible()) {
                preview_->showTabInsertion(window(), *t.area->titleBar(), t);
                raiseDragGhost();
                return;
            }
            // 和主窗一样：只要指针在窗里就把四边箭头画出来，不必等命中某一格
            preview_->show(*fc, t, hover, dragWholeArea_, allowed);
            raiseDragGhost();
            return;
        }
    }
    const Point local = container_->mapFromGlobal(globalPos);
    if (dragAutoHideSide_ != DockSide::None) {
        preview_->hide();
        return;
    }
    if (!snap.top && container_->rect().contains(local)) {
        container_->dropTargetAt(local, &target_, &hoverArea_, dragWholeArea_ ? dragSourceArea_ : nullptr, allowed);
        if (!areaSplitting_ && target_.valid()) {
            DockArea* area = target_.area ? target_.area : container_->firstArea();
            if (area) target_ = {area, DockSide::Center, {}, -1};
        }
        if (target_.side == DockSide::Center && isCentralArea(target_.area)) target_ = {};
        // 落点是"插到某两枚页签之间"：画页签条上那条分割线（和浮窗、和组内调页序同一套），
        // 而不是压一整片四边箭头上去
        if (!dragWholeArea_ && target_.valid() && target_.side == DockSide::Center &&
            target_.tabIndex >= 0 && target_.area && target_.area->titleBar()->isVisible()) {
            preview_->showTabInsertion(window(), *target_.area->titleBar(), target_);
            raiseDragGhost();
            return;
        }
    }
    if (!target_.valid() && !snap.frame.isEmpty()) {
        dragSnap_ = snap.frame;
        dragSnapMaximize_ = snap.maximize;
        preview_->showSnap(window(), snap.frame, scaleFactor(), dockStyle().snapFill, dockStyle().snapEdge);
    } else if (rect().contains(mapFromGlobal(globalPos))) {
        preview_->show(*container_, target_, hoverArea_, dragWholeArea_, allowed);
    } else {
        preview_->hide();
    }
    raiseDragGhost();
}

// 指示层本身是 TOPMOST 的层叠窗，每次刷新都会把自己提到最前；跟手窗（正在拖的那扇）
// 必须再提一次，否则会被指示层压在下面，看起来"拖着的窗被浮窗盖住了"。
void DockManager::raiseDragGhost() {
#ifdef _WIN32
    if (!dragWindow_) return;
    if (void* handle = dragWindow_->nativeHandle()) {
        SetWindowPos(static_cast<HWND>(handle), HWND_TOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
#endif
}

void DockManager::endDockDrag(const Point& globalPos) {
    if (!dragging_) return;
    updateDockDrag(globalPos);
    if (!dragging_) return;
    DockWidget* dock = dragging_;
    DockArea* source = dock->area();
    Window* floating = dragWindow_;
    const bool whole = dragWholeArea_;
    const auto target = target_;
    const Rect snap = dragSnap_;
    const bool maximize = dragSnapMaximize_;
    const auto landedMode = (dropContainer_ && dropContainer_ != container_) ? ViewMode::Floating : ViewMode::Docked;
    const DockSide barSide = dragAutoHideSide_;
    DockArea* merge = dragAutoHideTarget_;
    DockArea* insertBefore = barSide == DockSide::None ? nullptr : barForSide(barSide)->areaAt(dragAutoHideIndex_);
    DockContainer* dropInto = dropContainer_ ? dropContainer_ : container_;
    // 源区域可能躺在某扇浮窗自己的树里：落地前必须先从那个容器里摘出来
    auto unfloatSource = [&](DockArea* area) {
        if (!area) return;
        // 落点就在源区域所在的那棵树里（浮窗内重排页签 / 窗内切分）：原地的事，不能摘
        if (area->container() == dropInto) return;
        if (floatWindows_.contains(area)) {
            releaseFloatWindow(area);
            floatOrigin_.erase(area);
            return;
        }
        if (area->container() && area->container() != container_) {
            area->container()->detachArea(area);
            area->setTitleBarAutoHide(false);   // 换回主树：页签带恢复"常在"
            area->setTitleBarVisible(true);
            area->setContainer(container_);
        }
    };
    cleanupDrag();

    if (barSide != DockSide::None) {
        if (merge && merge != source) {
            closeAutoHideFlyout();
            merge->addDockWidget(dock);
            modes_[dock] = ViewMode::AutoHidden;
            merge->setCurrentIndex(merge->indexOf(dock));
            refreshAutoHideBars();
            openAutoHideFlyout(dock);
        } else {
            if (whole) setDockAreaAutoHide(source, barSide);
            else setDockWidgetAutoHidden(dock, true, barSide);
            auto added = std::ranges::find_if(hiddenGroups_, [dock](const HiddenGroup& group) { return group.area == dock->area(); });
            if (added != hiddenGroups_.end() && insertBefore && insertBefore != added->area) {
                HiddenGroup group = std::move(*added);
                hiddenGroups_.erase(added);
                auto before = std::ranges::find_if(hiddenGroups_, [insertBefore](const HiddenGroup& entry) { return entry.area == insertBefore; });
                hiddenGroups_.insert(before, std::move(group));
                refreshAutoHideBars();
            }
        }
    } else if (target.valid() && source && whole) {
        // 整组拖动 = **这一整扇浮窗**一起回来。浮窗窗内可能切了好几格，以前只搬被按下的
        // 那一格，另一格就留在原地变成一扇只剩一页的浮窗——"拖回来只回来一个标签"。
        std::vector<DockArea*> group{source};
        if (dropInto == container_ && floatWindows_.contains(source)) {
            if (DockContainer* fc = source->container(); fc && fc != container_) {
                const auto live = fc->areas();
                if (live.size() > 1) {
                    group = live;
                    std::erase(group, source);          // 主格排第一：落点方位由它占
                    group.insert(group.begin(), source);
                }
            }
        }
        if (group.size() == 1 && target.area == source) {
            // 整组压回自己这一格（并组到自己身上）：原地不动
        } else {
            // 副格先摘、主格最后摘：主格摘掉时浮窗才会发现容器空了并关掉自己
            for (size_t i = 1; i < group.size(); ++i) {
                unfloatSource(group[i]);
                for (DockWidget* page : group[i]->docks()) modes_[page] = landedMode;
            }
            unfloatSource(source);
            for (DockWidget* page : source->docks()) modes_[page] = landedMode;
            dropInto->applyAreaDrop(target, source);
            // 其余格子的页并进第一格当页签：整组回来就是"一组面板"
            for (size_t i = 1; i < group.size(); ++i) {
                dropInto->applyAreaDrop(DockDropTarget{source, DockSide::Center, {}, -1}, group[i]);
            }
            syncFloatTabs(dropInto);
        }
    } else if (target.valid() && source) {
        unfloatSource(source);
        modes_[dock] = landedMode;
        dropInto->applyDrop(target, dock, source);
        syncFloatTabs(dropInto);
    } else if (floating && !snap.isEmpty()) {
        if (maximize && !floating->isMaximized()) floating->toggleMaximize();
        else if (!maximize) floating->setGeometry(snap);
    }
    syncAllFloatTabs();
    layoutBars();
    update();
}

void DockManager::releaseAreaIfEmpty(DockArea* area) {
    if (!area || area->count() != 0) return;
    if (dragOriginArea_ == area) dragOriginArea_ = nullptr;
    if (dragSourceArea_ == area) dragSourceArea_ = nullptr;
    if (auto it = std::ranges::find_if(hiddenGroups_, [area](const HiddenGroup& group) { return group.area == area; });
        it != hiddenGroups_.end()) {
        if (expandedArea_ == area) closeAutoHideFlyout();
        hiddenGroups_.erase(it);
        area->setParent(nullptr);
        scheduleDelete(area);
        refreshAutoHideBars();
    } else if (floatWindows_.contains(area)) {
        auto* floating = static_cast<DockFloatWindow*>(floatWindows_.at(area));
        releaseFloatWindow(area);
        floatOrigin_.erase(area);
        scheduleDelete(area);
        if (floating->container()->areas().empty()) floating->close();
    } else {
        // 区域在哪个容器里就从哪个容器里摘：主树，或者某扇浮窗自己的树
        DockContainer* owner = area->container() ? area->container() : container_;
        owner->removeArea(area);
        if (owner != container_) {
            if (owner->areas().empty()) {
                for (auto& entry : floatWindows_) {
                    if (static_cast<DockFloatWindow*>(entry.second)->container() == owner) {
                        entry.second->close();
                        break;
                    }
                }
            } else {
                syncFloatTabs(owner);   // 少了一格：剩下那格可能又该收起页签带了
            }
        }
    }
}

void DockManager::syncFloatTabs(DockContainer* container) {
    if (!container) return;
    for (const auto& entry : floatWindows_) {
        auto* floating = static_cast<DockFloatWindow*>(entry.second);
        if (floating->container() == container) {
            floating->syncTabs();
            return;
        }
    }
}

void DockManager::syncAllFloatTabs() {
    for (const auto& entry : floatWindows_) static_cast<DockFloatWindow*>(entry.second)->syncTabs();
}

void DockManager::minimizeFloatWindow(Window* win) {
    DockFloatWindow* floating = nullptr;
    for (const auto& entry : floatWindows_) {
        if (entry.second == win) {
            floating = static_cast<DockFloatWindow*>(entry.second);
            break;
        }
    }
    if (!floating) {
        if (win) win->minimize();
        return;
    }
    // 先降格成普通顶层窗口（任务栏里出现按钮），再最小化；恢复由轮询负责。
    floating->setTaskbarMode(true);
    floating->minimize();
    taskbarPollTimer_.startRepeating(80, [this] { pollTaskbarFloats(); });
}

// iconic 的窗口收不到任何帧，只能靠定时器发现"用户从任务栏点回来了"。
void DockManager::pollTaskbarFloats() {
    bool anyLeft = false;
    std::vector<DockFloatWindow*> restored;
    for (const auto& entry : floatWindows_) {
        auto* floating = static_cast<DockFloatWindow*>(entry.second);
        if (!floating->taskbarMode()) continue;
        if (floating->iconicNow()) {
            anyLeft = true;
            continue;
        }
        restored.push_back(floating);
    }
    for (DockFloatWindow* floating : restored) {
        floating->setTaskbarMode(false);   // 装回工具浮窗身位（TOOLWINDOW + TOPMOST）
        floating->show();
        floating->raiseToFront();
    }
    if (!anyLeft) taskbarPollTimer_.stop();
}

void DockManager::cancelDockDrag() {
    DockWidget* dock = dragging_;
    DockArea* origin = dragOriginArea_;
    DockArea* floatingArea = dragArea_;
    Window* floating = dragWindow_;
    const int index = dragOriginIndex_;
    const int active = dragOriginActive_;
    const bool owns = dragOwnsWindow_;
    const bool moved = dragFromFloat_;
    const bool maximized = dragWindowMaximized_;
    const Rect frame = dragWindowOriginal_;
    cleanupDrag();
    if (owns && floatingArea && origin) {
        if (origin == floatingArea) {
            dockAreaBack(floatingArea);
        } else {
            origin->addDockWidget(dock, index);
            modes_[dock] = isDockAreaFloating(origin) ? ViewMode::Floating : ViewMode::Docked;
        }
        origin->setCurrentIndex(active);
    } else if (moved && floating) {
        floating->setGeometry(frame);
        if (maximized && !floating->isMaximized()) floating->toggleMaximize();
    } else if (origin) {
        origin->setCurrentIndex(active);
    }
    syncAllFloatTabs();
}

void DockManager::cleanupDrag() {
    stopDragPolling();
    // 占位拖动留下的空槽要收掉，否则条上会一直空着一格
    if (dragSourceArea_) {
        if (DockTitleBar* bar = dragSourceArea_->titleBar()) bar->clearDragState();
    }
    if (dragWindow_) {
        dragWindow_->setOpacity(1.f);
        dragWindow_->setNoActivate(false);
    }
    if (dragHost_) dragHost_->setMouseGrab(nullptr);
    preview_.reset();
    for (DockAutoHideBar* bar : bars_) bar->setDropMarker(-1, false);
    dragging_ = nullptr;
    dragSourceArea_ = nullptr;
    dragHost_ = nullptr;
    hoverArea_ = nullptr;
    target_ = {};
    dragWindow_ = nullptr;
    dragArea_ = nullptr;
    dragOwnsWindow_ = false;
    dragFromFloat_ = false;
    dragWholeArea_ = false;
    dragOriginArea_ = nullptr;
    dragOriginIndex_ = -1;
    dragOriginActive_ = -1;
    dragAutoHideSide_ = DockSide::None;
    dragAutoHideTarget_ = nullptr;
    dragAutoHideIndex_ = -1;
    dragSnap_ = {};
    dragSnapMaximize_ = false;
    hasFloatDropPos_ = false;
    hasPendingFloatSize_ = false;
}

// ---------------------------------------------------------------- 持久化

namespace {

bool integerIn(const json& value, int lo, int hi) {
    const double number = value.asNumber();
    return value.isNumber() && number >= lo && number <= hi && number == static_cast<int>(number);
}

bool validSizes(const json& values) {
    return values.isArray() && std::ranges::all_of(values, [](const json& value) {
        return integerIn(value, 0, 100000);
    });
}

bool recordDockId(const json& value, std::set<std::string>& placed) {
    return value.isString() && !value.asString().empty() && placed.insert(value.asString()).second;
}

bool validateTree(const json& tree, std::set<std::string>& placed, bool root = true) {
    if (!tree.isObject()) return false;
    const auto& type = tree["type"].asString();
    if (type == "area") {
        const auto& docks = tree["docks"];
        return docks.isArray() && !docks.empty() && integerIn(tree["current"], 0, static_cast<int>(docks.size()) - 1) &&
               std::ranges::all_of(docks, [&](const json& entry) { return recordDockId(entry["id"], placed); });
    }
    if (type != "split" || (tree["orientation"].asString() != "h" && tree["orientation"].asString() != "v")) return false;
    const auto& children = tree["children"];
    const auto& sizes = tree["sizes"];
    return children.isArray() && (root || !children.empty()) && validSizes(sizes) && sizes.size() == children.size() &&
           std::ranges::all_of(children, [&](const json& entry) { return validateTree(entry, placed, false); });
}

DockSide sideFromName(const std::string& name) {
    for (DockSide side : {DockSide::Left, DockSide::Right, DockSide::Top, DockSide::Bottom}) {
        if (name == sideName(side)) return side;
    }
    return DockSide::None;
}

bool validOrigin(const json& item) {
    if (!item.contains("origin")) return !item.contains("originIndex") && !item.contains("originSizes");
    if (!item["origin"].isString() || !integerIn(item["originIndex"], -1, 100000) ||
        !validSizes(item["originSizes"])) return false;
    const auto& path = item["origin"].asString();
    if (path.empty()) return true; // 根分割器
    for (size_t start = 0; start < path.size();) {
        const auto end = path.find('/', start);
        const auto* stop = path.data() + (end == std::string::npos ? path.size() : end);
        unsigned index = 0;
        const auto parsed = std::from_chars(path.data() + start, stop, index);
        if (parsed.ec != std::errc{} || parsed.ptr != stop || index > 100000) return false;
        if (end == std::string::npos) return true;
        start = end + 1;
    }
    return false;
}

bool recordGroup(const json& group, std::set<std::string>& placed) {
    const auto& ids = group["docks"];
    return ids.isArray() && !ids.empty() && integerIn(group["active"], 0, static_cast<int>(ids.size()) - 1) &&
           std::ranges::all_of(ids, [&](const json& id) { return recordDockId(id, placed); }) && validOrigin(group);
}

bool validateSnapshot(const json& snapshot) {
    if (!snapshot.isObject() || snapshot["format"].asString() != "nakedui.dock" ||
        !integerIn(snapshot["version"], 2, 4)) return false;
    const int version = snapshot["version"].get<int>();
    const auto& tree = snapshot["tree"];
    std::set<std::string> placed;
    if ((!tree.isNull() || version >= 3) && !validateTree(tree, placed)) return false;
    const auto& central = snapshot["central"];
    if (!central.isNull() && (!central.isString() || (version >= 3 && !placed.contains(central.asString())))) return false;

    if ((version == 4 || snapshot.contains("floating")) && !snapshot["floating"].isArray()) return false;
    for (const auto& group : snapshot["floating"]) {
        const auto& frame = group["rect"];
        if (version == 4) {
            // 主区域决定标题及原停靠位置。每个浮窗内的所有页签都要参与全局查重。
            std::set<std::string> local;
            if (!group["maximized"].isBool() || !group["grouped"].isBool() ||
                !validateTree(group["tree"], local) || !validOrigin(group) ||
                !local.contains(group["primary"].asString())) return false;
            for (const auto& id : local)
                if (!placed.insert(id).second) return false;
        } else if (!recordGroup(group, placed)) return false;
        if (!frame.isArray() || frame.size() != 4 ||
            !integerIn(frame[0], -1000000, 1000000) || !integerIn(frame[1], -1000000, 1000000) ||
            !integerIn(frame[2], 1, 100000) || !integerIn(frame[3], 1, 100000) ||
            (group.contains("maximized") && !group["maximized"].isBool()) ||
            (group.contains("grouped") && !group["grouped"].isBool())) return false;
    }
    const auto& hidden = snapshot["autoHide"];
    if (version == 2) {
        if (!hidden.isNull() && !hidden.isObject()) return false;
        for (const auto& entry : hidden.members()) {
            if (sideFromName(entry.first) == DockSide::None || !entry.second.isArray() ||
                !std::ranges::all_of(entry.second, [&](const json& id) { return recordDockId(id, placed); })) return false;
        }
    } else {
        if (!hidden.isArray()) return false;
        for (const auto& group : hidden) {
            if (!recordGroup(group, placed) || sideFromName(group["side"].asString()) == DockSide::None ||
                !integerIn(group["extent"], 1, 100000)) return false;
        }
    }
    return !snapshot.contains("workspace") || validateSnapshot(snapshot["workspace"]);
}

Rect keepOnScreen(Rect frame) {
    const Rect work = workAreaAt(Point(frame.x + frame.w / 2, frame.y + frame.h / 2));
    if (work.isEmpty()) return frame;
    frame.w = std::min(frame.w, work.w);
    frame.h = std::min(frame.h, work.h);
    frame.x = std::clamp(frame.x, work.x, work.x + work.w - frame.w);
    frame.y = std::clamp(frame.y, work.y, work.y + work.h - frame.h);
    return frame;
}

} // namespace

std::string DockManager::saveState() const {
    json snapshot = json::object();
    snapshot["format"] = "nakedui.dock";
    snapshot["version"] = 4;
    snapshot["tree"] = json::parse(container_->saveLayout());
    if (centralDock_ && centralDock_->area()) snapshot["central"] = dockId(centralDock_);

    auto saveOrigin = [this](const FloatOrigin& origin) {
        json group = json::object();
        const auto placement = resolveOrigin(origin);
        if (placement.valid()) {
            group["origin"] = container_->nodePath(placement.splitter);
            group["originIndex"] = placement.index;
            json sizes = json::array();
            for (int size : placement.sizes) sizes.push_back(size);
            group["originSizes"] = std::move(sizes);
        }
        return group;
    };

    snapshot["floating"] = json::array();
    std::set<DockArea*> saved;
    for (DockWidget* dock : docks_) {
        DockArea* area = dock->area();
        const auto window = floatWindows_.find(area);
        if (window == floatWindows_.end() || !saved.insert(area).second) continue;
        const auto origin = floatOrigin_.find(area);
        json group = saveOrigin(origin == floatOrigin_.end() ? FloatOrigin{} : origin->second);
        group["primary"] = dockId(area->currentDock());
        group["tree"] = json::parse(area->container()->saveLayout());
        const Rect frame = normalFrame(*window->second);
        group["rect"] = json::array({frame.x, frame.y, frame.w, frame.h});
        group["maximized"] = window->second->isMaximized();
        group["grouped"] = static_cast<DockFloatWindow*>(window->second)->grouped();
        snapshot["floating"].push_back(std::move(group));
    }

    snapshot["autoHide"] = json::array();
    for (const HiddenGroup& group : hiddenGroups_) {
        json entry = saveOrigin(group.origin);
        entry["docks"] = json::array();
        for (DockWidget* dock : group.area->docks()) entry["docks"].push_back(dockId(dock));
        entry["active"] = group.area->currentIndex();
        entry["side"] = sideName(group.side);
        entry["extent"] = group.extent;
        snapshot["autoHide"].push_back(std::move(entry));
    }
    // 工作区里是自己的另一套停靠树：连带存。透视本来就是 saveState 的命名副本，
    // 所以"透视包含工作区内部布局"这一条也顺带成立。
    if (workspace_) snapshot["workspace"] = json::parse(workspace_->saveState());
    return snapshot.dump(2);
}

bool DockManager::restoreState(const std::string& data) {
    const json snapshot = json::parse(data);
    if (!validateSnapshot(snapshot)) return false;

    const int version = snapshot["version"].get<int>();
    const json& tree = snapshot["tree"];
    const json& central = snapshot["central"];
    cancelDockDrag();
    closeAutoHideFlyout();
    setCentralDockWidget(nullptr);

    while (!floatWindows_.empty()) {
        DockArea* area = floatWindows_.begin()->first;
        releaseFloatWindow(area);
        area->takeDockWidgets();
        scheduleDelete(area);
    }
    for (HiddenGroup& group : hiddenGroups_) {
        group.area->takeDockWidgets();
        group.area->setParent(nullptr);
        scheduleDelete(group.area);
    }
    hiddenGroups_.clear();
    floatOrigin_.clear();
    modes_.clear();

    const std::string emptyTree = R"({"type":"split","orientation":"h","sizes":[],"children":[]})";
    container_->restoreLayout(tree.isNull() ? emptyTree : tree.dump());
    for (DockWidget* dock : docks_) {
        dock->closed_ = !dock->area();
        if (dock->closed_) dock->setParent(this);
    }

    auto restoreOrigin = [this](const json& group) {
        FloatOrigin origin;
        if (group.contains("origin")) {
            origin.path = group["origin"].asString();
            origin.index = group["originIndex"].get<int>();
            origin.splitter = container_->splitterAt(origin.path);
            if (!origin.splitter) origin.index = -1;
            for (const auto& size : group["originSizes"]) origin.sizes.push_back(size.get<int>());
        }
        return origin;
    };
    auto getGroup = [this](const json& group) {
        std::vector<DockWidget*> docks;
        int active = 0;
        int i = 0;
        for (const auto& id : group["docks"]) {
            if (auto* dock = dockWidget(id.asString())) {
                if (i <= group["active"].get<int>()) active = static_cast<int>(docks.size());
                docks.push_back(dock);
            }
            ++i;
        }
        return std::pair{std::move(docks), active};
    };

    for (const auto& group : snapshot["floating"]) {
        const auto& r = group["rect"];
        const Rect frame = keepOnScreen(Rect(r[0].get<int>(), r[1].get<int>(), r[2].get<int>(), r[3].get<int>()));
        if (version == 4) {
            auto floating = std::make_unique<DockFloatWindow>(this, nullptr, group["grouped"].asBool());
            floating->setGeometry(frame);
            DockContainer* content = floating->container();
            content->restoreLayout(group["tree"].dump());
            const auto panes = content->areas();
            if (panes.empty()) continue;   // 此浮窗中的面板在新版本里已全部注销
            DockWidget* saved = dockWidget(group["primary"].asString());
            DockArea* primary = saved && saved->area() ? saved->area() : panes.front();
            for (DockArea* pane : panes) {
                pane->setWindowContent(pane == primary);
                for (DockWidget* dock : pane->docks()) {
                    modes_[dock] = ViewMode::Floating;
                    dock->closed_ = false;
                }
            }
            floating->rebindArea(primary);
            floatOrigin_[primary] = restoreOrigin(group);
            showFloatWindow(floating.release(), primary, frame);
            if (group["maximized"].asBool()) floatWindows_.at(primary)->toggleMaximize();
            continue;
        }
        auto [docks, active] = getGroup(group);
        if (docks.empty()) continue;
        const bool grouped = group.contains("grouped") ? group["grouped"].asBool() : group["docks"].size() > 1;
        floatGroup(docks, frame, active, grouped);
        DockArea* area = docks.front()->area();
        floatOrigin_[area] = restoreOrigin(group);
        if (group["maximized"].asBool()) floatWindows_.at(area)->toggleMaximize();
    }
    auto hideGroup = [this](const std::vector<DockWidget*>& docks, int active, DockSide side, int extent, FloatOrigin origin) {
        if (docks.empty()) return;
        DockArea* area = container_->makeArea(nullptr);
        area->setParent(this);
        area->setVisible(false);
        for (DockWidget* dock : docks) {
            modes_[dock] = ViewMode::AutoHidden;
            dock->closed_ = false;
            area->addDockWidget(dock);
        }
        area->setCurrentIndex(active);
        for (DockWidget* dock : docks) dock->setVisible(false);
        hiddenGroups_.push_back({area, side, extent, std::move(origin)});
    };
    if (version == 2) {
        for (const auto& entry : snapshot["autoHide"].members()) {
            for (const auto& id : entry.second) {
                if (auto* dock = dockWidget(id.asString())) hideGroup({dock}, 0, sideFromName(entry.first), 300, {});
            }
        }
    } else {
        for (const auto& group : snapshot["autoHide"]) {
            auto [docks, active] = getGroup(group);
            hideGroup(docks, active, sideFromName(group["side"].asString()), group["extent"].get<int>(), restoreOrigin(group));
        }
    }
    setCentralDockWidget(dockWidget(central.asString()));
    refreshAutoHideBars();
    // 外层树摆好之后再恢复工作区里面那一棵（比例是按相对值存的，先恢复也不影响像素）
    if (workspace_ && snapshot.contains("workspace")) {
        workspace_->restoreState(snapshot["workspace"].dump());
    }
    return true;
}

void DockManager::addPerspective(const std::string& name) {
    if (!name.empty()) perspectives_[name] = saveState();
}

std::string DockManager::savePerspectives() const {
    json saved = json::object();
    for (const auto& entry : perspectives_) saved[entry.first] = json::parse(entry.second);
    return saved.dump(2);
}

bool DockManager::restorePerspectives(const std::string& data) {
    const json saved = json::parse(data);
    if (!saved.isObject()) return false;
    std::map<std::string, std::string> candidate;
    for (const auto& entry : saved.members()) {
        if (entry.first.empty() || !validateSnapshot(entry.second)) return false;
        candidate.emplace(entry.first, entry.second.dump(2));
    }
    perspectives_ = std::move(candidate);
    return true;
}

bool DockManager::restorePerspective(const std::string& name) {
    const auto it = perspectives_.find(name);
    if (it == perspectives_.end()) return false;
    return restoreState(it->second);
}

std::vector<std::string> DockManager::perspectives() const {
    std::vector<std::string> out;
    out.reserve(perspectives_.size());
    for (const auto& kv : perspectives_) out.push_back(kv.first);
    return out;
}

void DockManager::removePerspective(const std::string& name) { perspectives_.erase(name); }

bool DockManager::saveStateToFile(const std::string& path) const {
    if (path.empty()) return false;
    const auto destination = std::filesystem::path(std::u8string(path.begin(), path.end()));
    namespace fs = std::filesystem;
    const auto state = saveState();
    if (!validateSnapshot(json::parse(state))) return false;
    std::error_code ec;
    const auto read = [](const fs::path& file, std::string& data) {
        std::ifstream input(file, std::ios::binary);
        if (!input) return false;
        data.assign(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
        return !input.bad();
    };
    const bool exists = fs::exists(destination, ec);
    if (ec) return false;
    std::string original;
    if (exists) {
        if (!fs::is_regular_file(fs::symlink_status(destination, ec)) || ec || !read(destination, original)) return false;
        const json previous = json::parse(original);
        // 不覆盖未知版本或损坏的旧布局。同一份备份可重试，绝不覆盖同名的其他版本。
        if (!validateSnapshot(previous)) return false;
        const int version = previous["version"].get<int>();
        if (version < 4) {
            auto backup = destination;
            backup += ".v" + std::to_string(version) + ".bak";
            if (!fs::exists(backup, ec) && !ec)
                fs::copy_file(destination, backup, fs::copy_options::none, ec);
            if (ec || !fs::is_regular_file(fs::symlink_status(backup, ec)) || ec) return false;
            std::string copy;
            if (!read(backup, copy) || copy != original) return false;
        }
    }

    // 以独占创建的同级目录隔离并发保存，不打开或清理其他调用方的临时文件。
    auto staging = destination;
    staging += ".nui-" + std::to_string(nextTaskKey());
    if (!fs::create_directory(staging, ec)) return false;
    const auto temporary = staging / "state";
    std::ofstream stream(temporary, std::ios::binary);
    stream << state;
    stream.close();
    std::string current;
    bool saved = false;
    if (stream && (exists ? read(destination, current) && current == original : !fs::exists(destination, ec) && !ec)) {
        fs::rename(temporary, destination, ec);
        saved = !ec;
    }
    if (!saved) fs::remove(temporary, ec);
    fs::remove(staging, ec);
    return saved;
}

bool DockManager::loadStateFromFile(const std::string& path) {
    if (path.empty()) return false;
    std::ifstream stream(std::filesystem::path(std::u8string(path.begin(), path.end())), std::ios::binary);
    if (!stream) return false;
    return restoreState(std::string(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()));
}

void DockManager::clearLayout() {
    cancelDockDrag();
    closeAutoHideFlyout();
    for (DockWidget* dock : docks_) {
        if (dock != centralDock_) removeDockWidget(dock, false);
    }
    refreshAutoHideBars();
}

// ---------------------------------------------------------------- 菜单 / 键盘

void DockManager::showDockContextMenu(DockWidget* dock, const Point& globalPos) {
    if (!dock) return;
    std::vector<MenuItem> items;
    auto add = [&items](const std::string& label, int id) {
        MenuItem it;
        it.label = label;
        it.id = id;
        items.push_back(it);
    };
    auto addSeparator = [&items] {
        MenuItem it;
        it.separator = true;
        items.push_back(it);
    };
    // 工作区管理器的页签只保留"关闭/关闭其他/关闭全部"，
// 不提供浮出与自动隐藏入口（工作区是固定区域）。
    const bool workspace = workspaceTabBar_;
    if (!workspace) {
        add("浮动", 1);
        add("自动隐藏", 2);
        addSeparator();
    }
    add("关闭", 3);
    add("关闭其他", 4);
    add("关闭全部", 5);

    const Point local = mapFromGlobal(globalPos);
    Menu* menu = Menu::popupAt(this, Rect(local.x, local.y, 1, 1), items);
    if (!menu) return;
    const auto idForDock = dockId(dock);
    menu->triggered.connect([this, idForDock, workspace](int id) {
        auto* dock = dockWidget(idForDock);
        if (!dock) return;
        switch (id) {
        case 1:
            setDockWidgetFloating(dock, !isFloating(dock));
            break;
        case 2:
            setDockWidgetAutoHidden(dock, !isAutoHidden(dock));
            break;
        case 3:
            if (workspace || dock->hasFeature(DockFeature::Closable)) dock->close();
            break;
        case 4: {
            DockArea* area = dock->area();
            if (!area) break;
            const std::vector<DockWidget*> others = area->docks();
            for (DockWidget* d : others) {
                if (d && d != dock && (workspace || d->hasFeature(DockFeature::Closable))) d->close();
            }
            break;
        }
        case 5: {
            const std::vector<DockWidget*> all = docks_;
            for (DockWidget* d : all) {
                if (d && (workspace || d->hasFeature(DockFeature::Closable))) d->close();
            }
            break;
        }
        default:
            break;
        }
    });
}

namespace {

bool containsFocus(const DockArea* area) {
    Window* host = area->window();
    if (!host) return false;
#ifdef _WIN32
    if (host->isShown() && GetForegroundWindow() != static_cast<HWND>(host->nativeHandle())) return false;
#endif
    for (Widget* focus = host->focusWidget(); focus; focus = focus->parent()) if (focus == area) return true;
    return false;
}

Widget* firstFocusable(Widget* widget) {
    if (!widget || !widget->isVisible() || !widget->isEnabled()) return nullptr;
    if (widget->acceptsFocus()) return widget;
    for (Widget* child : widget->children()) {
        if (auto* target = firstFocusable(child)) return target;
    }
    return nullptr;
}

} // namespace

void DockManager::focusDock(DockWidget* dock) {
    if (!dock || !dock->area()) return;
    DockArea* area = dock->area();
    if (isAutoHidden(dock)) openAutoHideFlyout(dock);
    if (isFloating(dock)) dock->window()->raiseToFront();
    area->setCurrentIndex(area->indexOf(dock));
    if (auto* content = firstFocusable(dock->content())) content->setFocus();
    else dock->setFocus();
}

bool DockManager::focusNextArea(int delta) {
    const auto areas = container_->areas();
    const int count = static_cast<int>(areas.size());
    if (count == 0) return false;
    const auto current = std::ranges::find_if(areas, containsFocus);
    const int step = delta >= 0 ? 1 : -1;
    const int index = current == areas.end() ? (step > 0 ? 0 : count - 1)
        : (static_cast<int>(current - areas.begin()) + step + count) % count;
    focusDock(areas[index]->currentDock());
    return true;
}

bool DockManager::focusNextDock(int delta) {
    std::vector<DockWidget*> pages;
    for (DockArea* area : container_->areas()) if (area->currentDock()) pages.push_back(area->currentDock());
    std::set<DockArea*> included;
    for (DockWidget* dock : docks_) {
        const auto floating = floatWindows_.find(dock->area());
        if (floating == floatWindows_.end() || !floating->second->isShown() || !included.insert(floating->first).second) continue;
        const auto& group = floating->first->docks();
        pages.insert(pages.end(), group.begin(), group.end());
    }
    if (expandedArea_) {
        const auto& group = expandedArea_->docks();
        pages.insert(pages.end(), group.begin(), group.end());
    }

    const int count = static_cast<int>(pages.size());
    if (count < 2) return false;
    const auto current = std::ranges::find_if(pages, [](const DockWidget* dock) {
        return dock->area()->currentDock() == dock && containsFocus(dock->area());
    });
    const int step = delta >= 0 ? 1 : -1;
    const int index = current == pages.end() ? (step > 0 ? 0 : count - 1)
        : (static_cast<int>(current - pages.begin()) + step + count) % count;
    focusDock(pages[index]);
    return true;
}

bool DockManager::keyPressEvent(KeyEvent& e) {
    if (e.key() == Key_Escape && isDragging()) {
        cancelDockDrag();
        e.accept();
        return true;
    }
    if (e.key() == Key_Escape && flyout_) {
        closeAutoHideFlyout();
        e.accept();
        return true;
    }
    if (!keyboardNavigation_) return false;
    if (e.key() == 0x75) {  // VK_F6
        return focusNextArea((e.modifiers() & ShiftModifier) ? -1 : 1);
    }
    // Ctrl+Tab / Ctrl+Shift+Tab：与 PipeUI 的 QShortcut 同一语义（面板间轮换）
    if (e.key() == Key_Tab && (e.modifiers() & ControlModifier)) {
        e.accept();
        return focusNextDock((e.modifiers() & ShiftModifier) ? -1 : 1);
    }
    return false;
}

}  // namespace nui
