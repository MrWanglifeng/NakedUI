// NakedUI 示例：控件画廊
#include "showcase.h"
#include "nakedui/nakedui.h"
#include "nakedui/widgets/spinbox.h"
#include "nakedui/widgets/splitter.h"
#include "nakedui/widgets/dialog.h"
#include "nakedui/widgets/toast.h"
#include "nakedui/core/visual.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <cstdint>
#include <cwchar>
#include <cmath>
#include <memory>
#include <numeric>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

using namespace nui;

namespace {

std::unique_ptr<Window> g_window;
int g_clicks = 0;
int g_themeIndex = 0;
std::vector<Button*> g_themeButtons;

void applyThemeIndex(int index) {
    if (index < 0 || index >= Theme::builtinThemeCount()) return;
    g_themeIndex = index;
    const ThemePresetInfo info = Theme::builtinThemeInfo(index);
    Application::instance().setTheme(Theme::builtinTheme(index));
    for (Button* b : g_themeButtons) {
        if (b) b->setText("主题：" + info.name);
    }
}
Label* g_fpsLabel = nullptr;
VirtualList* g_vlist = nullptr;
Widget* g_root = nullptr;
Label* g_scrollCount = nullptr;
std::unique_ptr<TableModel> g_tableSrc;            // 104 万行程序生成表（类定义在表格卡那节）
std::unique_ptr<FilterTableModel> g_tableFilter;   // 夹在 View 与源 Model 之间的筛选代理
Label* g_tableStatus = nullptr;
int g_picked = -1;

// 虚拟列表底部那行状态：池大小 / 总行数 / 上次点中的行号。
// 点击是事件驱动的，必须当场刷；只有"持续变化"的量（池大小随滚动变）才值得节流。
// 之前这里全靠 500ms 的 FPS 节流窗口顺带更新，点一下平均要等 250ms、最坏 500ms 才出字 ——
// 看起来像框架反应慢，其实只是标签忘了立刻刷。
void refreshVirtualLabel() {
    if (!g_vlist || !g_scrollCount) return;
    g_scrollCount->setText("池 " + std::to_string(g_vlist->poolSize()) + " 个控件 / 共 " +
                           std::to_string(g_vlist->itemCount()) + " 行" +
                           (g_picked > 0 ? " · 点中第 " + std::to_string(g_picked) + " 行" : ""));
}

// 动画演示控件：旋转点阵 + 实测帧率
// 只做两件事——animate() 里推进相位并 update()，paint() 里按相位画点。
class Spinner : public Widget {
public:
    explicit Spinner(Widget* parent) : Widget(parent) {
        setFixedSize(Size(28, 28));
        setAnimated(true);  // 打开后窗口按显示器刷新率驱动它
    }

    Size sizeHint() const override { return Size(28, 28); }
    Size minimumSizeHint() const override { return Size(28, 28); }

    bool animate(double dtMs) override {
        angle_ += dtMs * 0.30;  // 3.3 秒一圈
        if (angle_ >= 360.0) angle_ -= 360.0;

        accumMs_ += dtMs;
        ++frames_;
        if (accumMs_ >= 500.0) {
            const double fps = frames_ * 1000.0 / accumMs_;
            accumMs_ = 0.0;
            frames_ = 0;
            if (g_fpsLabel) {
                g_fpsLabel->setText("动画 " + std::to_string(static_cast<int>(fps + 0.5)) + " FPS / 屏 " +
                                    std::to_string(static_cast<int>(Application::instance().refreshRate() + 0.5)) +
                                    " Hz");
            }
            if (g_vlist && g_scrollCount) {
                refreshVirtualLabel();   // 池大小会随滚动变，这里只补这种持续量
            }
        }
        update();
        return true;  // 永不停止
    }

    void paint(Canvas& c) override {
        const float s = c.scaleFactor();
        const float cx = width() * 0.5f;
        const float cy = height() * 0.5f;
        const float radius = std::min(width(), height()) * 0.5f - 4.0f * s;
        const float dot = 2.2f * s;
        const Color base = theme().accent;
        for (int i = 0; i < 12; ++i) {
            const double rad = (angle_ + i * 30.0) * 3.14159265358979323846 / 180.0;
            const float x = cx + static_cast<float>(std::cos(rad)) * radius;
            const float y = cy + static_cast<float>(std::sin(rad)) * radius;
            const float t = 1.0f - static_cast<float>(i) / 12.0f;
            const int alpha = static_cast<int>(30.0f + 225.0f * t * t);
            c.fillEllipse(Rect(static_cast<int>(x - dot), static_cast<int>(y - dot), static_cast<int>(dot * 2.0f),
                               static_cast<int>(dot * 2.0f)),
                          base.withAlpha(alpha));
        }
    }

private:
    double angle_ = 0.0;
    double accumMs_ = 0.0;
    int frames_ = 0;
};

Label* makeLabel(const std::string& text, int fontSize, const Color& color, Widget* parent) {
    auto* label = new Label(text, parent);
    label->setFontSize(fontSize);
    label->setColor(color);
    return label;
}

// 菜单：直接用库里的 Menu（浮层控件）
// - 坐标是窗口客户区坐标，绘制在主树之上，命中测试优先于主树
// - 悬停带 submenu 的项会在右侧展开下一层，右侧放不下自动翻到左侧
// - 点外部 / Esc 把整条链一起关掉，焦点还给打开它的按钮
const char* menuName(int id) {
    switch (id) {
    case 11: return "新建窗口";
    case 12: return "新建对话框";
    case 13: return "新建面板";
    case 2: return "刷新视图";
    case 31: return "主题 · 深色";
    case 321: return "字体 · 等宽";
    case 322: return "字体 · 微软雅黑";
    case 33: return "语言 · 中文";
    case 4: return "关于 NakedUI";
    default: return "未知项";
    }
}

std::vector<MenuItem> mainMenuItems() {
    return {
        MenuItem{"新建", 11, true, false, false, {{"窗口", 11}, {"对话框", 12}, {"面板", 13}}},
        MenuItem{"刷新视图", 2},
        MenuItem{"设置", 31, true, false, false,
                 {{"主题", 31}, {"字体", 32, true, false, false, {{"等宽", 321}, {"雅黑", 322}}},
                  {"语言", 33}}},
        MenuItem{"", 0, true, true},
        MenuItem{"关于 NakedUI", 4, true, false, true},
    };
}
// P1 演示卡：样式 token 派生出的控件 + 运行时换主题 + tween 淡入。
// 注意这里**没有一处**写死颜色：全部由 Theme token → Style → paint 三级派生，
// 所以点「换主题」时它们会跟着变，而旧卡片里 setBackground(theme().surface) 抓走的是当时的值，不会变。
class FadeBox : public Widget {
public:
    explicit FadeBox(Widget* parent = nullptr) : Widget(parent) {}

    void play() {
        setOpacity(0.f);
        auto* a = anim::presets::fadeIn(this, 260);
        a->start();
    }

    void paint(Canvas& c) override {
        const Theme& t = theme();
        const Rect r = rect();
        c.fillRoundRect(r, dp(t.radiusSmall + 2), withAlpha(t.accent, 220));
        c.setFont(FontSpec{t.fontFamily, t.fontSmall, true, false});
        c.drawText(r, "tween", Color(255, 255, 255, 235), AlignHCenter | AlignVCenter);
    }
};

Panel* makeStyleCard(FadeBox** fadeOut) {
    auto* card = new Panel();  // 不写死背景：跟随 resolvePanel(theme())
    auto* layout = new Layout(Layout::Vertical, Margins(20, 16, 16, 14), 8);
    card->setLayout(std::unique_ptr<Layout>(layout));

    auto* title = new Label("样式 · 主题 · 动画", card);
    title->setBold(true);
    title->setFontSize(13);
    layout->addWidget(title);

    auto* desc = new Label("四种按钮变体全部由 token 派生；点「换主题」整棵树按新 token 重解析，控件代码零改动。", card);
    desc->setWordWrap(true);
    desc->setMuted(true);
    desc->setAlignment(AlignLeft | AlignTop);
    layout->addWidget(desc, 1);

    auto* variants = new Widget(card);
    auto* vl = new Layout(Layout::Horizontal, Margins(0), 6);
    variants->setLayout(std::unique_ptr<Layout>(vl));

    auto* bPrimary = new Button("Primary", variants);
    bPrimary->setVariant(ButtonVariant::Primary);
    auto* bGhost = new Button("Ghost", variants);
    bGhost->setVariant(ButtonVariant::Ghost);
    auto* bDanger = new Button("Danger", variants);
    bDanger->setVariant(ButtonVariant::Danger);
    vl->addWidget(bPrimary);
    vl->addWidget(bGhost);
    vl->addWidget(bDanger);
    vl->addStretch(1);
    layout->addWidget(variants);

    auto* actions = new Widget(card);
    auto* al = new Layout(Layout::Horizontal, Margins(0), 6);
    actions->setLayout(std::unique_ptr<Layout>(al));

    auto* themeBtn = new Button("主题：" + Theme::builtinThemeInfo(g_themeIndex).name, actions);
    themeBtn->setVariant(ButtonVariant::Secondary);
    g_themeButtons.push_back(themeBtn);
    auto* fadeBtn = new Button("淡入", actions);
    fadeBtn->setVariant(ButtonVariant::Ghost);
    auto* box = new FadeBox(actions);
    box->setFixedSize(Size(66, 30));
    al->addWidget(themeBtn);
    al->addWidget(fadeBtn);
    al->addStretch(1);
    al->addWidget(box);
    layout->addWidget(actions);

    // 换主题：在内置主题之间循环（现代深色 / 工业深色 + 5 亮 5 暗现代主题）。
// setTheme 会广播给整棵树，各控件只把缓存的 Style 标脏，下一帧重新解析。
themeBtn->clicked.connect([] {
        applyThemeIndex((g_themeIndex + 1) % Theme::builtinThemeCount());
    });

    fadeBtn->clicked.connect([box]() { box->play(); });

    if (fadeOut) *fadeOut = box;
    return card;
}

Panel* makeCard(const std::string& heading, const std::string& body, const Color& accent) {
    auto* card = new Panel();
    card->setBackground(theme().surface);
    card->setBorderColor(theme().border);
    card->setAccentBar(true);
    card->setAccentColor(accent);

    auto* layout = new Layout(Layout::Vertical, Margins(20, 16, 16, 14), 6);
    card->setLayout(std::unique_ptr<Layout>(layout));

    auto* title = makeLabel(heading, 13, theme().textPrimary, card);
    title->setBold(true);
    layout->addWidget(title);

    auto* desc = new Label(body, card);
    desc->setWordWrap(true);
    desc->setColor(theme().textSecondary);
    desc->setAlignment(AlignLeft | AlignTop);
    layout->addWidget(desc, 1);

    return card;
}

// 虚拟列表演示：5 万行，常驻控件只有一屏。
// 行控件由 VirtualList 持有（池子），滚出视口后会被改成别的行——
// 所以行的全部内容都得在 binder 里按 index 重新灌一遍。
class VirtualRow : public Widget {
public:
    explicit VirtualRow(VirtualList* owner) : Widget(), owner_(owner) {}

    Size sizeHint() const override { return Size(120, 34); }
    Size minimumSizeHint() const override { return Size(40, 34); }

    void setIndex(int i) { idx_ = i; }

    void paint(Canvas& c) override {
        const Theme& t = theme();
        const bool cur = owner_ && owner_->currentIndex() == idx_;
        Color bg = (idx_ % 2) ? t.surface : t.surfaceAlt;
        if (cur) {
            bg = t.accent.withAlpha(40);
        } else if (hovered_) {
            bg = t.controlHover;
        }
        c.fillRect(rect(), bg);
        if (cur || hovered_) c.fillRect(Rect(0, 0, 3, height()), t.accent);
        c.drawText(rect().adjusted((cur || hovered_) ? 14 : 11, 0, 8, 0),
                   "行 " + std::to_string(idx_ + 1) + " / " + std::to_string(owner_ ? owner_->itemCount() : 0),
                   (cur || hovered_) ? t.textPrimary : t.textSecondary, AlignLeft | AlignVCenter);
    }

    void enterEvent() override {
        hovered_ = true;
        update();
    }
    void leaveEvent() override {
        hovered_ = false;
        update();
    }

private:
    VirtualList* owner_ = nullptr;
    int idx_ = 0;
    bool hovered_ = false;
};

// ---------------- 视觉原料演示：渐变 / 圆角裁剪 / 组透明 ----------------

// 纯色方块：用来证明"父级圆角裁剪真的把直角切掉了"
class SolidBlock : public Widget {
public:
    explicit SolidBlock(const Color& c, Widget* parent = nullptr) : Widget(parent), color_(c) {}
    void paint(Canvas& c) override { c.fillRect(rect(), color_); }

private:
    Color color_;
};

// 三个互相重叠的圆：整组透明度 0.55。
// 校验点——重叠处和单个圆的亮度必须一致（真组透明），而不是越叠越深。
class DotsRow : public Widget {
public:
    explicit DotsRow(Widget* parent = nullptr) : Widget(parent) {
        setOpacity(0.55f);
        setToolTip("组透明度 0.55：三个圆重叠处与单圆同亮度（内部无二次衰减）");
    }
    void paint(Canvas& c) override {
        const int d = dp(46);
        for (int i = 0; i < 3; ++i) {
            c.fillEllipse(Rect(i * d / 2, 0, d, d), Color::fromHex(0x6BA1FF));
        }
    }
};

// 圆角裁剪容器：里面塞一个"比它宽"的直角方块，四个角被裁圆、右边缘被切平
class ClipBox : public Widget {
public:
    explicit ClipBox(Widget* parent = nullptr) : Widget(parent) {
        setClipRadius(18);
        setToolTip("圆角裁剪 18dp + 矩形裁剪：里面的方块是直角的");
        block_ = new SolidBlock(Color::fromHex(0x2FC18C), this);
    }
    void paint(Canvas& c) override { c.fillRect(rect(), Color::rgba(0, 0, 0, 60)); }
    void resizeEvent(const Size&) override {
        // 方块故意比容器宽：右边被矩形裁剪切平，四个角被圆角裁剪切圆
        block_->setGeometry(Rect(0, 0, dp(220), height()));
    }

private:
    Widget* block_ = nullptr;
};

// 渐变卡片：整块竖向渐变底 + 圆角，内部放上面两个证据控件
class VisualCard : public Widget {
public:
    explicit VisualCard(Widget* parent = nullptr) : Widget(parent) {
        setMinimumSize(Size(280, 250));
        auto* box = new ClipBox(this);
        box->setGeometry(Rect(dp(18), dp(44), dp(150), dp(84)));
        auto* dots = new DotsRow(this);
        dots->setGeometry(Rect(dp(18), dp(148), dp(140), dp(46)));
    }
    void paint(Canvas& c) override {
        const Rect r = rect();
        c.fillRoundRect(r, 12, Brush::linear(r, true)
                                    .stop(0.f, Color::fromHex(0x3A5A96))
                                    .stop(1.f, Color::fromHex(0x141A24)));
        c.strokeRoundRect(r, 12, Color::rgba(120, 160, 255, 45), visualStroke(c, 1));
        c.setFont(FontSpec{theme().fontFamily, theme().fontHeading, true, false});
        c.drawText(Rect(dp(18), dp(14), r.w - dp(36), dp(24)), "视觉原料", theme().textPrimary, AlignLeft | AlignVCenter);
    }
};

// 虚拟列表卡片：标题 + 5 万行 + 池子计数
Panel* makeVirtualCard(VirtualList** outList, Label** outCount) {
    auto* card = new Panel();
    card->setMinimumSize(Size(300, 190));
    card->setBackground(theme().surface);
    card->setBorderColor(theme().border);
    card->setAccentBar(true);
    card->setAccentColor(Color::fromHex(0x2FC18C));

    auto* layout = new Layout(Layout::Vertical, Margins(18, 14, 12, 14), 6);
    card->setLayout(std::unique_ptr<Layout>(layout));

    auto* title = makeLabel("虚拟列表 · 50,000 行", 13, theme().textPrimary, card);
    title->setBold(true);
    layout->addWidget(title);

    auto* list = new VirtualList(card);
    list->setRowHeight(34);
    list->setOverscan(1);
    list->setItemCount(50000);
    list->setItemFactory([list]() {
        auto* row = new VirtualRow(list);
        row->setToolTip("行控件是复用的：滚出视口后，这个控件会被改成别的行");
        return row;
    });
    list->setItemBinder([](Widget* w, int i) { static_cast<VirtualRow*>(w)->setIndex(i); });
    list->itemClicked.connect([](int i) {
        g_picked = i + 1;
        refreshVirtualLabel();   // 点击立刻出字，不等节流窗口
    });
    list->setToolTip("滚轮 / 拖滑块 / 点一行选中；点过后按 ↑↓ Home End 换当前行");
    layout->addWidget(list, 1);

    auto* count = new Label("池 0 个控件 / 共 50000 行", card);
    count->setFontSize(9);
    count->setColor(theme().textDisabled);
    layout->addWidget(count);

    *outList = list;
    *outCount = count;
    return card;
}

// 图标条：证明 SVG 路径自绘 + 主题着色 + 任意尺寸
// 读一张素材图：先在 exe 同级的 assets\ 找（分发时的布局），
// 再退到 exe 目录的 ..\assets\（开发时 exe 在 build\ 里的布局）。
// 都找不到就返回空——画廊不该因为缺图就崩。
ImageRef loadAssetPng(const wchar_t* name) {
    wchar_t exe[MAX_PATH] = {0};
    const DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH);
    if (n == 0) return nullptr;
    std::wstring dir(exe, n);
    const size_t slash = dir.find_last_of(L"\\/");
    if (slash != std::wstring::npos) dir.resize(slash);

    std::FILE* f = nullptr;
    for (const wchar_t* rel : {L"\\assets\\", L"\\..\\assets\\"}) {
        const std::wstring full = dir + rel + name;
        f = _wfopen(full.c_str(), L"rb");
        if (f) break;
    }
    if (!f) return nullptr;
    std::fseek(f, 0, SEEK_END);
    const long size = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    std::vector<uint8_t> buf(static_cast<size_t>(size > 0 ? size : 0));
    const size_t got = buf.empty() ? 0 : std::fread(buf.data(), 1, buf.size(), f);
    std::fclose(f);
    if (got == 0) return nullptr;
    buf.resize(got);
    return png::decodePng(buf.data(), buf.size());
}

Panel* makeMeterCard() {
    auto* card = new Panel();
    card->setBackground(theme().surface);
    card->setBorderColor(theme().border);

    auto* lay = new Layout(Layout::Vertical, Margins(18, 12, 18, 12), 8);
    card->setLayout(std::unique_ptr<Layout>(lay));

    auto* title = makeLabel("进度与开关 · ProgressBar / Switch", 11, theme().textPrimary, card);
    title->setBold(true);
    lay->addWidget(title);

    auto* desc = new Label("进度条是输出控件：不吃鼠标、不进焦点链、确定态零动画成本。开关和勾选框同语义，只换外形。",
                           card);
    desc->setWordWrap(true);
    desc->setColor(theme().textSecondary);
    desc->setAlignment(AlignLeft | AlignTop);
    lay->addWidget(desc);

    // 每行 = 左标签 + 进度条。文字**不放条右边**：这张卡在滚动内容里，
    // 内容总宽比窗口宽，贴右的元素会跑到窗口外（标签页那张卡踩过同一个坑）。
    auto makeRow = [card, lay](const std::string& caption, ProgressBar* bar) {
        auto* row = new Widget(card);
        auto* rl = new Layout(Layout::Horizontal, Margins(0), 10);
        row->setLayout(std::unique_ptr<Layout>(rl));
        auto* cap = makeLabel(caption, 9, theme().textSecondary, row);
        cap->setMinimumSize(Size(58, 0));
        rl->addWidget(cap);
        rl->addWidget(bar, 1);
        lay->addWidget(row);
        return bar;
    };

    // 0%：一句"排队中"比一个 0% 更有信息量
    auto* queue = new ProgressBar(card);
    queue->setValue(0);
    makeRow("排队中", queue);

    // 手拖那条：滑块（输入）→ 进度条（输出）
    auto* driven = new ProgressBar(card);
    driven->setValue(42);
    makeRow("42%", driven);

    // 100%：样式覆盖把填充换成成功色（同一个控件，不另做"已完成"变体）
    auto* done = new ProgressBar(card);
    done->setValue(100);
    ProgressStyle ok = done->style();
    ok.fill = theme().success;
    done->setStyle(ok);
    makeRow("完成", done);

    // 不确定态：后台在跑，但不知道还要多久
    auto* busy = new ProgressBar(card);
    busy->setIndeterminate(true);
    makeRow("连接中", busy);

    auto* slider = new Slider(card);
    slider->setRange(0, 100);
    slider->setValue(42);
    slider->valueChanged.connect([driven](int v) { driven->setValue(v); });
    lay->addWidget(slider);

    auto* swRow = new Widget(card);
    auto* swl = new Layout(Layout::Horizontal, Margins(0), 12);
    swRow->setLayout(std::unique_ptr<Layout>(swl));
    auto* sw = new Switch("自动更新", swRow);
    sw->setChecked(true);  // 默认开：一进场就能看到"开态"（轨道染强调色 + 滑块在右）
    auto* sw2 = new Switch("只读模式", swRow);
    sw2->setChecked(true);
    sw2->setEnabled(false);  // 禁用态：滑块仍在开位，颜色转暗
    auto* status = makeLabel("已开启", 9, theme().textSecondary, swRow);
    sw->toggled.connect([status](bool on) { status->setText(on ? "已开启" : "已关闭"); });
    swl->addWidget(sw);
    swl->addWidget(sw2);
    swl->addWidget(status);
    swl->addStretch(1);
    lay->addWidget(swRow);

    return card;
}

Panel* makeIconCard() {
    // ---- 业务字形自检：逐图元 fill / stroke 语义（registerIconPaths）----
    // 图标包里一半图标是 stroke 画的（线宽 2~6 / 64 网格）。把中心线当轮廓填，
    // 屏幕上就是空心双线；这里的三个示例用来肉眼确认"描边按 viewBox 线宽外扩"。
    static IconId strokeDemo = IconId::None;
    static IconId mixedDemo = IconId::None;
    if (strokeDemo == IconId::None) {
        // 纯描边：64 网格上 stroke-width 4 的圆 + 斜十字
        const IconPathSpec strokeOnly[] = {
            {"M32,4 A28,28 0 1 1 31.9,4 Z", false, 4.f},
            {"M12,12 L52,52", false, 4.f},
            {"M52,12 L12,52", false, 4.f},
        };
        strokeDemo = registerIconPaths(strokeOnly, 3, 64.f);
        // 复合：实心圆角方块 + 描边对角线（模拟"软盘 + 铅笔"这类角标图标）
        const IconPathSpec mixed[] = {
            {"M6,6 L58,6 L58,58 L6,58 Z", true, 0.f},
            {"M16,48 L48,16", false, 6.f},
        };
        mixedDemo = registerIconPaths(mixed, 2, 64.f);
    }
    auto* card = new Panel();
    card->setBackground(theme().surface);
    card->setBorderColor(theme().border);
    card->setMinimumSize(Size(0, 160));

    auto* lay = new Layout(Layout::Vertical, Margins(18, 10, 18, 10), 6);
    card->setLayout(std::unique_ptr<Layout>(lay));

    auto* head = new Widget(card);
    auto* hl = new Layout(Layout::Horizontal, Margins(0), 8);
    head->setLayout(std::unique_ptr<Layout>(hl));
    auto* t = makeLabel("矢量图标 + 位图 · 同一个 Canvas", 11, theme().textPrimary, head);
    t->setBold(true);
    hl->addWidget(t);
    hl->addStretch(1);
    auto* hint = makeLabel("上排 SVG 路径自绘（换主题不换图）· 下排 PNG 解码 ~1 ms / 400×240 + 缩放 blit", 9,
                           theme().textDisabled, head);
    hl->addWidget(hint);
    lay->addWidget(head);

    auto* row = new Widget(card);
    auto* rl = new Layout(Layout::Horizontal, Margins(0), 9);
    row->setLayout(std::unique_ptr<Layout>(rl));

    // 前段：中性色（说明"跟随主题"），后段：任意着色（说明"颜色是参数不是资源"）
    const IconId neutral[] = {IconId::Minimize,   IconId::Maximize, IconId::Restore,
                              IconId::Close,      IconId::ChevronDown, IconId::ChevronRight,
                              IconId::Check,      IconId::Search,   IconId::Settings,
                              IconId::Grid,       IconId::Layers,   IconId::Folder,
                              IconId::Save,       IconId::Trash};
    for (IconId id : neutral) {
        auto* ic = new Icon(id, row);
        ic->setIconSize(15);
        ic->setToolTip(iconName(id));
        rl->addWidget(ic);
    }
    const Color tints[] = {theme().accent,  theme().success, theme().warning,
                           theme().danger,  theme().textPrimary};
    const IconId tinted[] = {IconId::Eye, IconId::Info, IconId::Warning, IconId::Success,
                             IconId::Play};
    for (int i = 0; i < 5; ++i) {
        auto* ic = new Icon(tinted[i], row);
        ic->setIconSize(15);
        ic->setColor(tints[i]);
        ic->setToolTip(iconName(tinted[i]));
        rl->addWidget(ic);
    }
    // 大尺寸同一个图标：几何按设备像素现算，不是把 16px 图拉大
    auto* big = new Icon(IconId::Settings, row);
    big->setIconSize(28);
    big->setColor(theme().accent);
    big->setToolTip("同一个图标 28dp：按设备像素重新生成几何，边缘依旧干净");
    rl->addWidget(big);

    // 业务字形：注册通道的两种画法（描边 / 实心+描边），与内置图标同一个 Icon 控件
    for (int size : {16, 24, 40}) {
        auto* s1 = new Icon(strokeDemo, row);
        s1->setIconSize(size);
        s1->setColor(theme().accent);
        s1->setToolTip("registerIconPaths：纯描边字形（stroke-width 4 / 64 网格）");
        rl->addWidget(s1);
        auto* s2 = new Icon(mixedDemo, row);
        s2->setIconSize(size);
        s2->setColor(theme().success);
        s2->setToolTip("registerIconPaths：实心块 + 描边线混排");
        rl->addWidget(s2);
    }
    rl->addStretch(1);
    lay->addWidget(row);

    // ---- 第二行：位图。同一个 Canvas、同一条指令流，只是换了个源 ----
    auto* irow = new Widget(card);
    auto* il = new Layout(Layout::Horizontal, Margins(0), 10);
    irow->setLayout(std::unique_ptr<Layout>(il));

    const ImageRef demo = loadAssetPng(L"demo.png");
    const ImageRef frame = loadAssetPng(L"frame.png");
    const Size box(card->dp(58), card->dp(58));

    struct FitDemo {
        ImageFit fit;
        const char* tip;
    };
    const FitDemo fits[] = {
        {ImageFit::Contain, "Contain：保比例装进去，四周留空"},
        {ImageFit::Cover, "Cover：保比例铺满，超出部分裁掉"},
        {ImageFit::Stretch, "Stretch：硬拉，比例会变形"},
        {ImageFit::Original, "Original：1 图 1 设备像素，多出来的裁掉"},
    };
    for (const FitDemo& f : fits) {
        auto* img = new Image(demo, irow);
        img->setFit(f.fit);
        img->setFixedSize(box);
        img->setPlaceholder(theme().surfaceAlt, theme().border);
        img->setToolTip(f.tip);
        il->addWidget(img);
    }

    // 九宫格：48×48 皮肤拉到任意尺寸，圆角保 1:1，只有边和中心被拉伸
    auto* np = new Image(frame, irow);
    np->setNinePatch(18, 18, 18, 18);
    np->setFixedSize(Size(card->dp(120), card->dp(58)));
    np->setPlaceholder(theme().surfaceAlt, theme().border);
    np->setToolTip("NinePatch：四角原尺寸，四边单向拉伸，中心双向拉伸——按钮皮肤既不糊也不变形");
    il->addWidget(np);

    auto* np2 = new Image(frame, irow);
    np2->setNinePatch(18, 18, 18, 18);
    np2->setFixedSize(Size(card->dp(56), card->dp(58)));
    np2->setPlaceholder(theme().surfaceAlt, theme().border);
    np2->setToolTip("同一张图拉得更窄：四角纹丝不动，只是中间那条被压窄");
    il->addWidget(np2);

    il->addStretch(1);
    lay->addWidget(irow);
    return card;
}

// 网格卡里的色块：只画一个圆角底 + 居中文案。
// 它的存在就是为了让人一眼看出 GridLayout 算出来的格子矩形对不对。
class GridTile : public Widget {
public:
    GridTile(const std::string& text, const Color& color, Widget* parent = nullptr)
        : Widget(parent), text_(text), color_(color) {}

    Size sizeHint() const override { return Size(dp(56), dp(32)); }
    Size minimumSizeHint() const override { return Size(dp(40), dp(26)); }

    void paint(Canvas& c) override {
        const Theme& t = theme();
        c.fillRoundRect(rect(), dp(t.radiusSmall), color_);
        c.setFont(FontSpec{t.fontFamily, t.fontSmall, false, false});
        c.drawText(rect(), text_, Color(255, 255, 255, 235), AlignHCenter | AlignVCenter);
    }

private:
    std::string text_;
    Color color_;
};

// 网格布局卡：中间列 Stretch、两侧 Content、三行 Fixed，
// 外加一个跨 2 列和一个跨 2 行的格子。
Panel* makeGridCard() {
    auto* card = new Panel();
    card->setBackground(theme().surface);
    card->setBorderColor(theme().border);
    // 不写 setMinimumSize：卡片的最小高度由内部布局算（三行固定高 + 标题 + 说明），
    // 手写一个偏小的下限会让根布局在空间不足时把它压扁，把最后一行网格裁掉。

    auto* lay = new Layout(Layout::Vertical, Margins(18, 12, 18, 12), 8);
    card->setLayout(std::unique_ptr<Layout>(lay));

    auto* title = makeLabel("网格布局 · GridLayout", 11, theme().textPrimary, card);
    title->setBold(true);
    lay->addWidget(title);

    auto* desc = makeLabel("列 0/2 取内容、列 1 弹性、三行固定高度；跨行列的缺口平摊给弹性轨道。每个格子就是普通子控件。", 9,
                           theme().textSecondary, card);
    lay->addWidget(desc);

    auto* host = new Widget(card);
    auto* grid = new GridLayout(Margins(0), card->dp(8), card->dp(8));
    host->setLayout(std::unique_ptr<Layout>(grid));
    grid->setColumnMode(0, GridLayout::Content);
    grid->setColumnMode(1, GridLayout::Stretch);
    grid->setColumnMode(2, GridLayout::Content);
    for (int r = 0; r < 3; ++r) grid->setRowHeight(r, card->dp(34));

    const Color blue = Color::fromHex(0x4C8DFF);
    const Color green = Color::fromHex(0x2FC18C);
    const Color violet = Color::fromHex(0x7C5CFF);
    const Color amber = Color::fromHex(0xE0A63C);

    grid->addWidget(new GridTile("跨 2 列", blue, host), 0, 0, 1, 2);
    grid->addWidget(new GridTile("1×1", green, host), 0, 2);
    grid->addWidget(new GridTile("跨 2 行", violet, host), 1, 0, 2, 1);
    grid->addWidget(new GridTile("弹性列", amber, host), 1, 1);
    grid->addWidget(new GridTile("1×1", green, host), 1, 2);
    grid->addWidget(new GridTile("1×1", blue, host), 2, 1);
    grid->addWidget(new GridTile("1×1", violet, host), 2, 2);

    lay->addWidget(host);
    return card;
}

// ---- 标签页：标签不建控件，页面是真控件 ----
Panel* makeTabCard() {
    auto* card = new Panel();
    card->setBackground(theme().surface);
    card->setBorderColor(theme().border);

    auto* lay = new Layout(Layout::Vertical, Margins(18, 12, 18, 12), 8);
    card->setLayout(std::unique_ptr<Layout>(lay));

    auto* title = makeLabel("标签页 · TabWidget", 11, theme().textPrimary, card);
    title->setBold(true);
    lay->addWidget(title);

    auto* desc = new Label(
        "标签栏不建控件（一次绘制 + 一个矩形命中），页面是真控件、切页只 setVisible。", card);
    desc->setWordWrap(true);
    desc->setColor(theme().textSecondary);
    desc->setAlignment(AlignLeft | AlignTop);
    lay->addWidget(desc);

    auto* tabs = new TabWidget(card);
    lay->addWidget(tabs);

    // 每页都是一棵普通子树（不是"一个字符串"）
    auto makePage = [](const std::string& heading, const std::string& body) {
        auto* page = new Widget();
        auto* l = new Layout(Layout::Vertical, Margins(14, 12, 14, 12), 6);
        page->setLayout(std::unique_ptr<Layout>(l));
        auto* h = makeLabel(heading, 10, theme().textPrimary, page);
        h->setBold(true);
        l->addWidget(h);
        auto* b = new Label(body, page);
        b->setWordWrap(true);
        b->setColor(theme().textSecondary);
        b->setAlignment(AlignLeft | AlignTop);
        l->addWidget(b);
        return page;
    };

    auto* p1 = makePage("概览", "这一页只有文字。切到别的页再回来，几何与可见性都是原样恢复的。");
    auto* p2 = makePage("输入", "页面状态会保留：");
    auto* edit = new LineEdit(p2);
    edit->setPlaceholder("在这里输入点什么，然后切页再切回来");
    p2->layout()->addWidget(edit);
    auto* p3 = makePage("设置", "勾选框也是真控件，勾选状态随页面一起留着。");

    p3->layout()->addWidget(new CheckBox("自动保存", p3));
    auto* r1 = new RadioButton("按行号排序", p3);
    auto* r2 = new RadioButton("按时间排序", p3);
    r1->setChecked(true);
    p3->layout()->addWidget(r1);
    p3->layout()->addWidget(r2);

    tabs->addTab("概览", p1);
    tabs->addTab("输入", p2);
    tabs->addTab("设置", p3);
    tabs->setTabIcon(0, IconId::Grid);
    tabs->setTabIcon(1, IconId::File);
    tabs->setTabIcon(2, IconId::Settings);
    tabs->setTabsClosable(true);

    auto* footer = new Widget(card);
    auto* fl = new Layout(Layout::Horizontal, Margins(0), 8);
    footer->setLayout(std::unique_ptr<Layout>(fl));

    auto* status = makeLabel("当前页 index=0", 9, theme().textSecondary, footer);
    auto* seq = new int(0);

    auto* addBtn = new Button("新增标签", footer);
    addBtn->setFontSize(9);
    fl->addWidget(addBtn);

    auto* closeBtn = new Button("关闭当前", footer);
    closeBtn->setFontSize(9);
    closeBtn->setVariant(ButtonVariant::Ghost);
    fl->addWidget(closeBtn);
    fl->addWidget(status);
    fl->addStretch(1);

    tabs->currentChanged.connect([status](int i) {
        status->setText(i < 0 ? "没有标签了" : "当前页 index=" + std::to_string(i));
    });

    // 关闭只发信号：删不删、什么时候删由调用方定（页面已经摘链，这里直接 delete 安全）
    tabs->tabCloseRequested.connect([tabs, status](int i) {
        Widget* page = tabs->pageAt(i);
        tabs->removeTab(i);
        delete page;
        status->setText("关掉了第 " + std::to_string(i) + " 个标签");
    });

    addBtn->clicked.connect([tabs, status, seq, makePage]() {
        ++*seq;
        const std::string n = std::to_string(*seq);
        const int i = tabs->addTab("新建 " + n, makePage("新页面 " + n, "addTab 现场建的页面，所有权归标签页，切页不重建。"));
        tabs->setTabIcon(i, IconId::Plus);
        tabs->setCurrentIndex(i);
        status->setText("新增第 " + std::to_string(i) + " 个标签");
    });

    closeBtn->clicked.connect([tabs, status]() {
        const int i = tabs->currentIndex();
        if (i < 0) {
            status->setText("没有标签了");
            return;
        }
        Widget* page = tabs->pageAt(i);
        tabs->removeTab(i);
        delete page;
        status->setText("关掉了当前页（index=" + std::to_string(i) + "）");
    });

    lay->addWidget(footer);
    return card;
}

// ---- 104 万行：数据是算出来的，不是存出来的 ----
//
// 真按 VectorTableModel 存 104 万 × 8 个 std::string，光 string 对象就 560 MB，
// 加上每个短串的堆块（多半 >15 字节要走堆）与 vector 扩容峰值，实测 2 GB 起步，
// 建表本身十几秒。这里反过来：一行都不存，cellText 现拼。
//
// 之所以撑得住，靠三件事，缺一个都塌：
//   1. cellText 返回 string_view，视口里那十几行才拼串，滚出视口立刻丢；
//   2. rowMatches 覆写成算术判定（r % 8 查表），筛一列不拼整行（实测比默认实现快 7%，
//      真正省的是"筛一列只算一列"，但别指望它把 104 万行的重扫变成 0 成本）；
//   3. 内存只随"被改过的格子"涨：overrides_ 平时是空的，编辑一格才进一条。
class SyntheticTableModel : public TableModel, public SortableTableModel {
public:
    // 104 万行：1000 万时"一帧"的成本被行数掩盖，104 万才是现实里会遇到的顶格表。
    static constexpr int kRows = 1040000;
    static constexpr int kCols = 8;   // 第 8 列「操作」是格内部件演示列，文本为空

    // SortableTableModel：百万行不能真搬数据，用一张"显示行 → 物理行"的置换表。
    // 排序只动这张 int 表（4 MB），数据行一行都不搬。
    bool sortByColumn(int col, SortOrder order, const CellComparator* cmp) override {
        if (col < 0 || col >= kCols) return false;
        if (order == SortOrder::None) {
            // 三态的第三下：清空置换表 = 回到导入顺序
            if (order_.empty()) return true;
            order_.clear();
            changed.emit();
            return true;
        }
        if (order_.empty()) {
            order_.resize(kRows);
            std::iota(order_.begin(), order_.end(), 0);
        }
        // 排的是"显示行号"（0..n-1）：cellText(显示行) 内部已经过置换表映射，
        // 排完再把显示行按新顺序映射回物理行，写进下一版置换表。
        std::vector<int> idx(static_cast<std::size_t>(kRows));
        std::iota(idx.begin(), idx.end(), 0);
        const NumberComparator num;
        const TextComparator txt;
        const CellComparator* use = cmp;
        if (!use) use = columnLooksNumeric(*this, col) ? static_cast<const CellComparator*>(&num)
                                                       : static_cast<const CellComparator*>(&txt);
        if (!sortRowsByColumn(idx, *this, col, *use, order)) return false;
        std::vector<int> next(static_cast<std::size_t>(kRows));
        for (int r = 0; r < kRows; ++r)
            next[static_cast<std::size_t>(r)] = order_[static_cast<std::size_t>(idx[static_cast<std::size_t>(r)])];
        order_ = std::move(next);
        changed.emit();
        return true;
    }

    static std::string_view nameAt(int r) {
        static const char* const v[] = {"对焊法兰", "弯头 90°", "同心异径管", "闸阀",
                                        "截止阀",   "等径三通", "盲板",       "管帽"};
        return v[r % 8];
    }
    static std::string_view specAt(int r) {
        static const char* const v[] = {"DN100 PN16", "DN80 Sch40", "DN150×100", "DN50 PN25",
                                        "DN200 PN10"};
        return v[r % 5];
    }
    static std::string_view stateAt(int r) {
        static const char* const v[] = {"已入库", "待检验", "已发料", "冻结"};
        return v[r % 4];
    }

    int rowCount() const override { return kRows; }
    int columnCount() const override { return kCols; }

    std::string_view headerText(int col) const override {
        static const char* const h[kCols] = {"编号", "名称",   "规格",   "数量",
                                            "单价", "状态", "备注", "操作"};
        return (col >= 0 && col < kCols) ? std::string_view(h[col]) : std::string_view();
    }

    // 格内部件：不建任何控件，只给几何。框架按 kind 调样式函数画，
    // 命中走同一棵树（所以拖完列宽也不会错位）。
    void cellLayout(int row, int col, const CellMetrics& m, CellLayout& lay) const override {
        const int p = phys(row);
        if (col == 5) {   // 状态：徽标，替掉默认文字
            const int h = m.h - 10 > 8 ? m.h - 10 : m.h;
            lay.add(-1, Rect(m.w - m.padX - 62, (m.h - h) / 2, 62, h), CellKind::Badge, 20,
                    static_cast<std::uint8_t>(CellPartFlags::CellClip | CellPartFlags::CellEnabled),
                    stateAt(p));
        } else if (col == 7) {   // 操作：三层嵌套，专门用来压 CellLayout 的容器能力
            //   root(行容器，带裁剪)
            //     ├「A 级」徽标        —— 够宽才放
            //     ├ 竖排容器 → 两个 Label（第三层：容器 → 容器 → 部件）
            //     ├ 勾选框（id 71）
            //     └ 按钮（id 72，撤销/确认）
            // 两个规矩：
            //   1) 全左对齐。右对齐时一旦末列被视口右缘切掉，按钮整块消失（踩过）。
            //   2) 按可用宽度分档退化：全量 → 去掉徽标 → 只剩勾选+按钮，绝不溢出到隔壁列。
            const int bh = std::min(28, std::max(14, m.h - 16));
            const int cy = (m.h - bh) / 2;
            const int gap = m.gap;
            const int stackW = 44;
            const int btnW = 42;
            const int badgeW = 46;
            const int needFull = badgeW + gap + stackW + gap + bh + gap + btnW;
            const int needMid = stackW + gap + bh + gap + btnW;
            const int needMin = bh + gap + btnW;
            const int avail = m.w - m.padX * 2;   // padX 已被 View 按格宽夹过，不会算出负可用宽
            const bool withBadge = avail >= needFull;
            const bool withText = withBadge || avail >= needMid;
            const bool withAny = withText || avail >= needMin;
            if (!withAny) return;

            const int cw = withBadge ? needFull : (withText ? needMid : needMin);
            const int root = lay.add(-1, Rect(m.padX, 0, cw, m.h), CellKind::Container, 0,
                                     static_cast<std::uint8_t>(CellPartFlags::CellClip));
            if (root < 0) return;
            const std::uint8_t clipOn =
                static_cast<std::uint8_t>(CellPartFlags::CellClip | CellPartFlags::CellEnabled);
            int x = 0;
            if (withBadge) {
                lay.add(root, Rect(0, cy, badgeW, bh), CellKind::Badge, 0, clipOn, "A 级");
                x = badgeW + gap;
            }
            if (withText) {
                const int stack = lay.add(root, Rect(x, 0, stackW, m.h), CellKind::Container, 0, clipOn);
                if (stack >= 0) {
                    const int lh = std::max(10, m.h / 2 - 2);
                    lay.add(stack, Rect(0, m.h / 2 - lh, stackW, lh), CellKind::Label, 0, clipOn, "复检");
                    lay.add(stack, Rect(0, m.h / 2, stackW, lh), CellKind::Label, 0, clipOn, "免检");
                }
                x += stackW + gap;
            }

            const bool on = done_.count(key(p, 7)) != 0;
            lay.add(root, Rect(x, cy, bh, bh), CellKind::Check, 71,
                    static_cast<std::uint8_t>(CellPartFlags::CellClip | CellPartFlags::CellEnabled |
                                              CellPartFlags::CellHoverable |
                                              (on ? CellPartFlags::CellChecked : 0)));
            lay.add(root, Rect(x + bh + gap, cy, btnW, bh), CellKind::Button, 72,
                    static_cast<std::uint8_t>(CellPartFlags::CellClip | CellPartFlags::CellEnabled |
                                              CellPartFlags::CellHoverable),
                    on ? "撤销" : "确认");
        }
    }

    // 勾选列走 Model 自己处理（返回 true，View 不再发 cellPartClicked）
    bool cellPartActivated(int row, int col, std::uint16_t id) override {
        if (col != 7 || (id != 71 && id != 72)) return false;
        const int p = phys(row);
        if (done_.erase(key(p, 7)) == 0) done_.insert(key(p, 7));
        cellChanged.emit(row, 7);   // 只脏一格
        return true;
    }

    int cellAlign(int, int col) const override {
        return (col == 3 || col == 4) ? (AlignRight | AlignVCenter) : (AlignLeft | AlignVCenter);
    }

    std::string_view cellText(int row, int col) const override {
        if (row < 0 || row >= kRows || col < 0 || col >= kCols) return {};
        const int p = phys(row);
        const auto it = overrides_.find(key(p, col));
        if (it != overrides_.end()) return it->second;
        return generated(p, col);
    }

    bool setCellText(int row, int col, std::string text) override {
        if (row < 0 || row >= kRows || col < 0 || col >= kCols) return false;
        const int p = phys(row);
        if (text == std::string(generated(p, col))) {   // 改回原值 = 删掉这条覆盖
            if (overrides_.erase(key(p, col)) == 0) return false;
        } else {
            overrides_[key(p, col)] = std::move(text);
        }
        cellChanged.emit(row, col);
        return true;
    }

    // 筛选的算术版：被筛的列已知就查表，不拼整行。
    // 用默认实现（逐列 cellText 再比）在这里是 104 万 × 拼串，秒级；这个版本是毫秒级。
    bool rowMatches(int row, const TableFilter& f) const override {
        if (f.empty()) return true;
        for (int c = 0; c < kCols; ++c) {
            // 「一个值都不允许」（面板里把勾全取消）和"这一列没筛"都是空 values，
            // 先判 none，否则全不选会被当成不筛 → 表格一行不少
            if (f.columnBlocked(c)) return false;
            if (f.columnValues(c).empty()) continue;
            const auto it = overrides_.find(key(phys(row), c));
            const std::string_view v =
                (it != overrides_.end()) ? std::string_view(it->second) : generated(row, c);
            if (!f.accepts(v, c)) return false;
        }
        return true;
    }

    std::size_t overrideCount() const { return overrides_.size(); }
    std::size_t memoryBytes() const { return overrides_.size() * (sizeof(std::string) + 64); }

private:
    static std::size_t key(int row, int col) {
        return static_cast<std::size_t>(row) * kCols + static_cast<std::size_t>(col);
    }

    // 现拼一格。拼串走环形缓冲（4 个槽），返回的 view 足够"绘制一次"或"两两比较一次"；
    // ——正好够 Canvas::drawText 用一次，这也是 TableView 只在一帧内用它的原因。
    std::string_view generated(int row, int col) const {
        std::string& b = nextBuf();
        switch (col) {
        case 0:
            b.assign("DN-");
            b += std::to_string(100000 + row);
            return b;
        case 1:
            return nameAt(row);
        case 2:
            return specAt(row);
        case 3:
            b.assign(std::to_string(1 + row % 240));
            return b;
        case 4:
            b.assign(std::to_string(100 + (row * 37) % 900));
            b += '.';
            b += std::to_string(row % 100);
            return b;
        case 5:
            return stateAt(row);
        case 7:
            return {};   // 操作列整格交给 cellLayout，别画文字
        default:
            b.assign("库位 ");
            b += static_cast<char>('A' + row % 6);
            b += '-';
            b += std::to_string(row % 40);
            b += " 号货架 · 批次 2026-";
            b += std::to_string(1 + row % 12);
            b += '-';
            b += std::to_string(1 + row % 28);
            b += " · 检验员 王工 · 复检合格 · 需避光存放，先进先出 · 领用需车间主任签字";
            return b;
        }
    }

    // 显示行 → 物理行。排序前是恒等映射（空表表示"没排过"）。
    int phys(int row) const {
        return order_.empty() ? row : order_[static_cast<std::size_t>(row)];
    }

    // 拼串复用的环形缓冲：排序比较器一次要同时持有两个格子的文本视图，
    // 单缓冲会被后一次拼串覆盖（读到的就是别人的字）。4 个足够绘制和两两比较。
    mutable std::string bufs_[4];
    mutable int bufNext_ = 0;
    std::string& nextBuf() const {
        std::string& b = bufs_[bufNext_];
        bufNext_ = (bufNext_ + 1) % 4;
        b.clear();
        return b;
    }
    std::vector<int> order_;                         // 排序置换表（空 = 恒等）
    std::unordered_map<std::size_t, std::string> overrides_;   // 只有被编辑过的格子在这里
    std::unordered_set<std::size_t> done_;           // 「操作」列勾过的行，演示 Model 侧状态
};

// 列宽合计 1260dp：乘上 125% 缩放后仍小于视口，否则「操作」列会被竖滚动条压掉一半
const std::vector<int> kTableWidths = {110, 240, 150, 70, 90, 110, 280, 190};

// 表格卡：104 万行 × 8 列。行是数据不是控件。
// 数据 → SyntheticTableModel → FilterTableModel(代理) → TableView。
Panel* makeTableCard() {
    auto* card = new Panel();
    card->setBackground(theme().surface);
    card->setBorderColor(theme().border);

    auto* lay = new Layout(Layout::Vertical, Margins(18, 12, 18, 12), 8);
    card->setLayout(std::unique_ptr<Layout>(lay));

    auto* title = makeLabel("表格 · TableView 虚拟化 — 1,040,000 行 × 8 列", 11, theme().textPrimary, card);
    title->setBold(true);
    lay->addWidget(title);

    auto* desc = makeLabel(
        "行是数据不是控件：一帧只问 Model 要视口里那十几行，常驻子控件 0 个。数据是算出来的（不存一行），"
        "「状态」「操作」两列是格内部件（徽标 / 三层嵌套容器 + 勾选 + 按钮），同样零控件；"
        "点表头右端漏斗弹值集合面板（联动候选值、勾选即时生效、行内「仅筛选此项」）。",
        9, theme().textSecondary, card);
    desc->setWordWrap(true);   // 不换行的话这行长文字会顶住卡片最小宽度，整页横向溢出
    lay->addWidget(desc);

    g_tableSrc = std::make_unique<SyntheticTableModel>();
    g_tableFilter = std::make_unique<FilterTableModel>();
    g_tableFilter->setSource(g_tableSrc.get());

    // ---- 工具栏第一行：查找 / 替换 ----
    auto* findRowHost = new Widget(card);
    auto* findRow = new Layout(Layout::Horizontal, Margins(0), 8);
    findRowHost->setLayout(std::unique_ptr<Layout>(findRow));
    lay->addWidget(findRowHost);

    auto* findEdit = new LineEdit(card);
    findEdit->setPlaceholder("查找：输入后点「下一个」");
    findEdit->setMinimumSize(Size(card->dp(190), card->dp(28)));
    findRow->addWidget(findEdit, 2);

    auto* colCombo = new ComboBox(card);
    colCombo->setItems({"编号", "名称", "规格", "数量", "单价", "状态", "备注"});
    colCombo->setCurrentIndex(0);
    colCombo->setMinimumSize(Size(card->dp(96), card->dp(28)));
    colCombo->setToolTip("查找/替换限定在这一列；选「编号」最快（只扫一列）");
    findRow->addWidget(colCombo);

    auto* nextBtn = new Button("下一个", card);
    nextBtn->setMinimumSize(Size(card->dp(72), card->dp(28)));
    findRow->addWidget(nextBtn);

    auto* prevBtn = new Button("上一个", card);
    prevBtn->setMinimumSize(Size(card->dp(72), card->dp(28)));
    findRow->addWidget(prevBtn);

    auto* replEdit = new LineEdit(card);
    replEdit->setPlaceholder("替换为");
    replEdit->setMinimumSize(Size(card->dp(150), card->dp(28)));
    findRow->addWidget(replEdit, 1);

    auto* replBtn = new Button("替换", card);
    replBtn->setMinimumSize(Size(card->dp(64), card->dp(28)));
    findRow->addWidget(replBtn);

    auto* replAllBtn = new Button("全部替换", card);
    replAllBtn->setMinimumSize(Size(card->dp(90), card->dp(28)));
    findRow->addWidget(replAllBtn);

    // ---- 工具栏第二行：筛选 / 编辑 / 换行 ----
    auto* optRowHost = new Widget(card);
    auto* optRow = new Layout(Layout::Horizontal, Margins(0), 10);
    optRowHost->setLayout(std::unique_ptr<Layout>(optRow));
    lay->addWidget(optRowHost);

    auto* clearBtn = new Button("清除筛选", card);
    clearBtn->setMinimumSize(Size(card->dp(84), card->dp(28)));
    clearBtn->setToolTip("清掉所有列的值集合筛选，回到 104 万行");
    optRow->addWidget(clearBtn);

    auto* editBox = new CheckBox("可编辑（双击单元格）", card);
    editBox->setChecked(true);
    editBox->setMinimumSize(Size(card->dp(170), card->dp(28)));
    optRow->addWidget(editBox);

    auto* wrapBox = new CheckBox("自动换行", card);
    wrapBox->setChecked(true);
    wrapBox->setMinimumSize(Size(card->dp(110), card->dp(28)));
    optRow->addWidget(wrapBox);
    optRow->addStretch(1);   // 弹簧，把左边的内容顶住

    auto* table = new TableView(card);
    table->setRowHeight(card->dp(46));   // 换行默认开，行高给到两行
    table->setCellWrap(true);
    table->setEditable(true);
    table->setColumnWidths(kTableWidths);
    // 列宽走 QHeaderView 那套：默认全部 Interactive（拖到多宽就是多宽），末列铺满吃剩下的空间。
    // 想要"所有列平分剩余"就 setResizeMode(ResizeMode::Stretch)，想按内容算就 ResizeToContents。
    table->setStretchLastSection(true);
    // 自动行高：1M 行超过 autoRowHeightLimit，走"懒量"——只量视口附近这段，
    // 拖列宽/滚动时补量，其余行按当前行高估。全量量文字对 1M 行不现实。
    table->setAutoRowHeight(true);
    table->setSelectionMode(TableView::SelectionMode::Range);
    table->setModel(g_tableFilter.get());
    table->setMinimumSize(Size(0, card->dp(300)));
    table->setToolTip("滚轮滚动、Shift+滚轮横向；点表头排序，拖表头列边界改列宽，单元格里拖动框选，双击编辑，F2/回车也进编辑");
    lay->addWidget(table);

    g_tableStatus = makeLabel("常驻子控件 0 · 1,040,000 行 · 内存只存被改过的格子", 9,
                              theme().textDisabled, card);
    lay->addWidget(g_tableStatus);

    auto setStatus = [](const std::string& s) {
        if (g_tableStatus) g_tableStatus->setText(s);
    };
    auto msSince = [](std::chrono::steady_clock::time_point t0) {
        return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0)
            .count();
    };
    auto lastHit = std::make_shared<int>(-1);   // 上次命中的显示行号，供"下一个/替换"接力

    // 表头漏斗：开关打开才会画、才可点（关着时 --verify 的像素完全不受影响）。
    // Model 是 FilterTableModel，它实现了 FilterValueProvider，所以**点漏斗 TableView
    // 自己就把面板弹出来**（候选值、级联、勾选即时生效、仅筛选此项都在面板里）。
    // 调用方只需要接 filterClicked 更新状态栏，不需要自己弹任何东西。
    table->setFilterEnabled(true);
    table->filterClicked.connect([setStatus](int col) {
        static const char* const h[8] = {"编号", "名称",   "规格",   "数量",
                                         "单价", "状态", "备注", "操作"};
        if (col < 0 || col >= 8) return;
        setStatus(std::string("「") + h[col] + "」列的筛选面板已打开 · 勾选即时生效（104 万行全表重扫）· "
                  "行内悬停右端「仅筛选此项」= 只看这个值");
    });

    nextBtn->clicked.connect([table, findEdit, colCombo, lastHit, setStatus, msSince]() {
        if (findEdit->text().empty()) {
            setStatus("先输入要查找的内容");
            return;
        }
        TableView::FindSpec spec;
        spec.text = findEdit->text();
        spec.column = colCombo->currentIndex();
        const auto t0 = std::chrono::steady_clock::now();
        const int start = *lastHit >= 0 ? *lastHit + 1 : 0;
        const int hit = table->findNext(spec, start);
        const auto ms = msSince(t0);
        if (hit < 0) {
            *lastHit = -1;
            setStatus("「" + spec.text + "」没找到 · 扫到表尾 " + std::to_string(ms) + " ms");
            return;
        }
        *lastHit = hit;
        setStatus("命中 第 " + std::to_string(hit) + " 行 · 第 " + std::to_string(spec.column) +
                  " 列 · 用时 " + std::to_string(ms) + " ms（查找是 O(行数)，虚拟化救不了它）");
    });

    prevBtn->clicked.connect([table, findEdit, colCombo, lastHit, setStatus, msSince]() {
        if (findEdit->text().empty()) {
            setStatus("先输入要查找的内容");
            return;
        }
        TableView::FindSpec spec;
        spec.text = findEdit->text();
        spec.column = colCombo->currentIndex();
        spec.backwards = true;
        const auto t0 = std::chrono::steady_clock::now();
        const int start = *lastHit >= 0 ? *lastHit - 1 : table->model()->rowCount() - 1;
        const int hit = table->findNext(spec, start);
        const auto ms = msSince(t0);
        if (hit < 0) {
            *lastHit = -1;
            setStatus("「" + spec.text + "」没找到 · 扫到表头 " + std::to_string(ms) + " ms");
            return;
        }
        *lastHit = hit;
        setStatus("命中 第 " + std::to_string(hit) + " 行（向上）· 用时 " + std::to_string(ms) + " ms");
    });

    replBtn->clicked.connect([table, findEdit, replEdit, colCombo, lastHit, setStatus]() {
        if (*lastHit < 0) {
            setStatus("先「下一个」定位到一格，再替换");
            return;
        }
        const int col = colCombo->currentIndex();
        const bool ok = table->replaceAt(*lastHit, col, findEdit->text(), replEdit->text(), false);
        setStatus(ok ? ("替换 第 " + std::to_string(*lastHit) + " 行 · 第 " + std::to_string(col) + " 列")
                     : "这一格不含查找内容，没替换");
    });

    replAllBtn->clicked.connect([table, findEdit, replEdit, colCombo, setStatus, msSince]() {
        if (findEdit->text().empty()) {
            setStatus("先输入要查找的内容");
            return;
        }
        const auto t0 = std::chrono::steady_clock::now();
        const int n = table->replaceAll(findEdit->text(), replEdit->text(), false,
                                        colCombo->currentIndex(), 2000);
        const auto ms = msSince(t0);
        setStatus("全部替换 " + std::to_string(n) + " 格（上限 2000）· 用时 " + std::to_string(ms) + " ms");
    });

    clearBtn->clicked.connect([table, setStatus, msSince]() {
        const auto t0 = std::chrono::steady_clock::now();
        table->closeFilterPanel();
        g_tableFilter->clearFilters();
        for (int c = 0; c < 8; ++c) table->setColumnFiltered(c, false);
        const auto ms = msSince(t0);
        setStatus("已清除全部筛选 · 回到 104 万行 · 用时 " + std::to_string(ms) + " ms");
    });

    editBox->toggled.connect([table, setStatus](bool on) {
        table->setEditable(on);
        setStatus(on ? "编辑已开：双击单元格、或选中后按 F2 / 回车；Esc 取消，点别的格子自动提交"
                     : "编辑已关：双击不再进编辑");
    });

    wrapBox->toggled.connect([table, card, setStatus](bool on) {
        table->setCellWrap(on);
        table->setRowHeight(on ? card->dp(46) : card->dp(28));
        setStatus(on ? "自动换行：行高 46dp，超出仍按格子裁（行高不变才能 O(1) 定位行）"
                     : "换行已关：超出部分省略号");
    });

    // 排序是 View 的内建行为（三态：升 → 降 → 取消），这里只同步底部状态文字。
    // 别再调 setSortIndicator() 覆盖 View 的状态，否则三态会被外面"拨"成两态。
    table->sortChanged.connect([setStatus](int col, SortOrder order) {
        static const char* const h[8] = {"编号", "名称",   "规格",   "数量",
                                         "单价", "状态", "备注", "操作"};
        if (col < 0 || col >= 8) return;
        const char* dir = order == SortOrder::Ascending    ? "升序 ↑"
                          : order == SortOrder::Descending ? "降序 ↓"
                                                           : "已取消排序（回到导入顺序）";
        setStatus(std::string("「") + h[col] + "」" + dir + " · 三态：升序 → 降序 → 取消");
    });

    table->rowSelected.connect([table, setStatus](int row) {
        setStatus("选中第 " + std::to_string(row) + " 行 · " + std::string(g_tableFilter->cellText(row, 0)) +
                  " " + std::string(g_tableFilter->cellText(row, 1)) + " · 常驻子控件 " +
                  std::to_string(table->liveChildren()) + " · 覆盖层 " +
                  std::to_string(g_tableSrc ? static_cast<SyntheticTableModel*>(g_tableSrc.get())->overrideCount() : 0) +
                  " 格");
    });

    return card;
}

// 自动行高演示卡：200 行小表。大表（104 万行）超过 setAutoRowHeightLimit，
// 按设计退回固定行高 —— 想看见"拖列宽 → 行高实时变"就必须用一张行数在限内的表。
std::unique_ptr<VectorTableModel> g_autoHeightModel;

Panel* makeAutoHeightCard() {
    auto* card = new Panel();
    card->setBackground(theme().surface);
    card->setBorderColor(theme().border);

    auto* lay = new Layout(Layout::Vertical, Margins(18, 12, 18, 12), 8);
    card->setLayout(std::unique_ptr<Layout>(lay));

    auto* title = makeLabel("自动行高 · 拖表头列边界实时重排", 11, theme().textPrimary, card);
    title->setBold(true);
    lay->addWidget(title);

    auto* desc = makeLabel(
        "200 行 × 3 列，换行开、自动行高开。把「备注」列拖窄，行高按折行行数长高；拖宽再回落，"
        "滚动条范围同步更新。上一张 104 万行的表超过 autoRowHeightLimit（默认 5000 行），按设计走固定行高。",
        9, theme().textSecondary, card);
    desc->setWordWrap(true);
    lay->addWidget(desc);

    g_autoHeightModel = std::make_unique<VectorTableModel>();
    g_autoHeightModel->setHeaders({"名称", "备注", "数量"});
    g_autoHeightModel->setColumnCount(3);
    g_autoHeightModel->setRowCount(200);
    for (int r = 0; r < 200; ++r) {
        std::string note = "DN" + std::to_string(50 + r % 200) + " 同心异径管 20# GB/T 12459 · 批次 2026-" +
                           std::to_string(1 + r % 12) + "-" + std::to_string(1 + r % 28);
        if (r % 3 == 0) note += " · 需避光存放，先进先出，领用需车间主任签字";
        g_autoHeightModel->setRow(r, {"管件 " + std::to_string(r), note, std::to_string(1 + r % 240)});
    }

    auto* table = new TableView(card);
    table->setModel(g_autoHeightModel.get());
    table->setRowHeight(card->dp(26));
    table->setCellWrap(true);
    table->setAutoRowHeight(true);
    table->setColumnWidths({160, 300, 80});
    table->setStretchLastColumn(false);
    table->setMinimumSize(Size(0, card->dp(240)));
    table->setToolTip("拖表头列边界改列宽：行高随折行行数实时变化");
    lay->addWidget(table);

    return card;
}

// 表单控件卡：勾选框 / 单选框 / 下拉框
Panel* makeFormCard() {
    auto* card = new Panel();
    card->setBackground(theme().surface);
    card->setBorderColor(theme().border);
    card->setMinimumSize(Size(0, 70));

    auto* lay = new Layout(Layout::Horizontal, Margins(18, 10, 18, 10), 14);
    card->setLayout(std::unique_ptr<Layout>(lay));

    auto* title = makeLabel("表单控件", 11, theme().textPrimary, card);
    title->setBold(true);
    lay->addWidget(title);

    auto* c1 = new CheckBox("自动保存", card);
    c1->setChecked(true);
    lay->addWidget(c1);

    auto* c2 = new CheckBox("显示网格", card);
    // 这里原来挂了一个"必填"红框装饰做演示，但它在表单行里太像焦点环，
    // 每次看截图都得先分辨"这是 defect 还是 demo"。decor 能力改由下方
    // 视觉函数卡里的「装饰」按钮演示（右上角红点），这里保持干净。
    lay->addWidget(c2);

    // 三态：空白 → 勾 → 半选 → 空白
    auto* c3 = new CheckBox("三态", card);
    c3->setTristate(true);
    c3->setIndeterminate(true);
    c3->setToolTip("三态勾选框：点一下在 空 → 勾 → 半选 之间循环");
    lay->addWidget(c3);

    auto* c4 = new CheckBox("禁用", card);
    c4->setChecked(true);
    c4->setEnabled(false);
    lay->addWidget(c4);

    // 单选组：同一个父控件下自动互斥
    auto* r1 = new RadioButton("线性", card);
    auto* r2 = new RadioButton("角度", card);
    auto* r3 = new RadioButton("弧长", card);
    r2->setChecked(true);
    r1->setToolTip("单选框按父控件自动分组：要分两组，就各自包一个 Panel");
    lay->addWidget(r1);
    lay->addWidget(r2);
    lay->addWidget(r3);

    auto* combo = new ComboBox(card);
    combo->setItems({"暗色 · 现代", "暗色 · 工业", "浅色 · 高对比", "跟随系统", "自定义品牌"});
    combo->setCurrentIndex(0);
    combo->setToolTip("点开是浮层列表：下方放不下会自动翻到上方，点外部或 Esc 关闭，↑↓ 可换");
    lay->addWidget(combo);

    // 可输入模式：能直接键入列表外的值，候选随输入过滤（对齐 QComboBox::setEditable）
    auto* editable = new ComboBox(card);
    editable->setItems({"暗色 · 现代", "暗色 · 工业", "浅色 · 高对比", "跟随系统", "自定义品牌"});
    editable->setEditable(true);
    editable->setCurrentText("暗色 · 现代");
    editable->setToolTip("可输入下拉：直接打字就能填列表外的值，候选按输入过滤，↑↓ 选、回车确认");
    lay->addWidget(editable);

    auto* fonts = new FontComboBox(card);
    fonts->setCurrentFamily(theme().fontFamily);
    lay->addWidget(fonts);

    lay->addStretch(1);

    auto* echo = makeLabel("", 9, theme().textSecondary, card);
    lay->addWidget(echo);
    combo->currentIndexChanged.connect([combo, echo](int) { echo->setText("已选：" + combo->currentText()); });
    editable->textChanged.connect([echo](const std::string& t) { echo->setText("可输入：" + t); });
    fonts->familyChanged.connect([echo](const std::string& family) { echo->setText("字体：" + family); });
    c2->toggled.connect([echo](bool on) { echo->setText(on ? "网格：开" : "网格：关"); });

    return card;
}

// ---- 数字输入：SpinBox ----
Panel* makeSpinCard() {
    auto* card = new Panel();
    card->setBackground(theme().surface);
    card->setBorderColor(theme().border);
    auto* lay = new Layout(Layout::Vertical, Margins(20, 16, 16, 14), 8);
    card->setLayout(std::unique_ptr<Layout>(lay));

    auto* title = makeLabel("数字输入 · SpinBox", 11, theme().textPrimary, card);
    title->setBold(true);
    lay->addWidget(title);

    auto* desc = new Label(
        "值永远落在范围里：输错了回车就退回上一个有效值。按住箭头 400ms 后连发，越按越快。",
        card);
    desc->setWordWrap(true);
    desc->setColor(theme().textSecondary);
    lay->addWidget(desc);

    auto* row = new Widget(card);
    auto* rl = new Layout(Layout::Horizontal, Margins(0), 10);
    row->setLayout(std::unique_ptr<Layout>(rl));

    auto* sp1 = new SpinBox(row);
    sp1->setRange(1, 2000);
    sp1->setValue(120);
    sp1->setSuffix(" mm");
    sp1->setSingleStep(5);
    sp1->setMinimumSize(Size(card->dp(130), card->dp(30)));
    rl->addWidget(sp1);

    auto* sp2 = new SpinBox(row);
    sp2->setRange(0, 100);
    sp2->setValue(42);
    sp2->setPrefix("Qty ");
    sp2->setWrapping(true);
    sp2->setToolTip("wrapping：到 100 再往上就是 0");
    sp2->setMinimumSize(Size(card->dp(110), card->dp(30)));
    rl->addWidget(sp2);

    auto* sp3 = new SpinBox(row);
    sp3->setRange(-50, 50);
    sp3->setValue(0);
    sp3->setButtonSymbols(SpinBox::ButtonSymbols::PlusMinus);
    sp3->setMinimumSize(Size(card->dp(100), card->dp(30)));
    rl->addWidget(sp3);

    rl->addStretch(1);
    lay->addWidget(row);

    auto* echo = makeLabel("拖动/输入都会同步到这里", 9, theme().textDisabled, card);
    lay->addWidget(echo);
    auto sync = [sp1, sp2, sp3, echo]() {
        echo->setText("mm=" + std::to_string(sp1->value()) + "  qty=" + std::to_string(sp2->value()) +
                      "  offset=" + std::to_string(sp3->value()));
    };
    sp1->valueChanged.connect([sync](int) { sync(); });
    sp2->valueChanged.connect([sync](int) { sync(); });
    sp3->valueChanged.connect([sync](int) { sync(); });

    return card;
}

// ---- 分隔器：Splitter ----
Panel* makeColorPane(Widget* parent, const Color& bg, const std::string& text) {
    auto* p = new Panel(parent);
    p->setBackground(bg);
    // 只填充不描边：主题里的 Panel 边框是给"卡片"用的，套在有色的分栏块上会成一条黑边
    p->setBorderColor(Color(0, 0, 0, 0));
    auto* l = new Layout(Layout::Vertical, Margins(12), 0);
    p->setLayout(std::unique_ptr<Layout>(l));
    auto* lab = new Label(text, p);
    lab->setColor(Color::fromHex(0xFFFFFF));
    lab->setAlignment(AlignLeft | AlignVCenter);
    l->addWidget(lab, 1);
    return p;
}

Panel* makeSplitterCard() {
    auto* card = new Panel();
    card->setBackground(theme().surface);
    card->setBorderColor(theme().border);
    auto* lay = new Layout(Layout::Vertical, Margins(20, 16, 16, 14), 8);
    card->setLayout(std::unique_ptr<Layout>(lay));

    auto* title = makeLabel("分隔器 · Splitter", 11, theme().textPrimary, card);
    title->setBold(true);
    lay->addWidget(title);

    auto* desc = new Label(
        "拖中间的握把只挪相邻两格，总长守恒；窗口缩放按拖出来的比例还原，不会缩回均分。",
        card);
    desc->setWordWrap(true);
    desc->setColor(theme().textSecondary);
    lay->addWidget(desc);

    auto* sp = new Splitter(Splitter::Orientation::Horizontal, card);
    sp->setMinimumSize(Size(0, card->dp(110)));
    sp->addWidget(makeColorPane(sp, Color::fromHex(0x3B4A66), "左栏 · 树 / 导航"));
    sp->addWidget(makeColorPane(sp, Color::fromHex(0x2F5D50), "中栏 · 编辑区"));
    sp->addWidget(makeColorPane(sp, Color::fromHex(0x5A4A6E), "右栏 · 属性"));
    sp->setSizes({220, 520, 260});
    lay->addWidget(sp, 1);

    auto* echo = makeLabel("拖一下中间的握把试试", 9, theme().textDisabled, card);
    lay->addWidget(echo);
    sp->splitterMoved.connect([sp, echo](int idx) {
        const auto s = sp->sizes();
        std::string t = "动了第 " + std::to_string(idx) + " 个握把：";
        for (size_t i = 0; i < s.size(); ++i) t += (i ? " / " : "") + std::to_string(s[i]);
        echo->setText(t);
    });

    return card;
}

// ---- 工具条：Toolbar ----
Panel* makeToolbarCard() {
    auto* card = new Panel();
    card->setBackground(theme().surface);
    card->setBorderColor(theme().border);
    auto* lay = new Layout(Layout::Vertical, Margins(20, 16, 16, 14), 8);
    card->setLayout(std::unique_ptr<Layout>(lay));

    auto* title = makeLabel("工具条 · Toolbar", 11, theme().textPrimary, card);
    title->setBold(true);
    lay->addWidget(title);

    auto* desc = new Label(
        "按钮不建控件：一次绘制 + 一个矩形命中。放不下时末尾出「»」把装不下的收进菜单；"
        "分隔条分组、弹性空白把后面的项顶到右端、addWidget 可以塞真控件。",
        card);
    desc->setWordWrap(true);
    desc->setColor(theme().textSecondary);
    lay->addWidget(desc);

    auto* echo = makeLabel("点一下任意按钮", 9, theme().textDisabled, card);

    // 1) 图标按钮 + 分隔 + 文字按钮 + 下拉
    auto* bar = new Toolbar(Toolbar::Orientation::Horizontal, card);
    bar->setButtonStyle(Toolbar::ButtonStyle::TextBesideIcon);
    bar->addButton(1, "", IconId::Save, "保存");
    bar->addButton(2, "", IconId::Undo, "撤销");
    bar->addButton(3, "", IconId::Redo, "重做");
    bar->addSeparator();
    bar->addToggle(4, "", IconId::Eye, "显示网格（可切换）");
    bar->addButton(5, "", IconId::Search, "查找");
    bar->addSeparator();
    bar->addDropDown(6, "导出", IconId::Folder,
                     {MenuItem{"导出 PNG", 61}, MenuItem{"导出 PDF", 62}, MenuItem{"导出 SVG", 63}}, "导出（带菜单）");
    bar->addSpacer();
    bar->addButton(7, "设置", IconId::Settings, "右端的设置：被弹性空白顶过去了");
    lay->addWidget(bar);

    bar->clicked.connect([echo](int id) { echo->setText("clicked id=" + std::to_string(id)); });
    bar->toggled.connect([echo, bar](int id, bool on) {
        echo->setText("toggled id=" + std::to_string(id) + " → " + (on ? "开" : "关"));
        // 选中态由控件自己管，这里只跟一个视觉联动演示"能读到状态"
        (void)bar;
    });
    bar->menuTriggered.connect([echo](int itemId, int chosen) {
        echo->setText("菜单 id=" + std::to_string(itemId) + " 选了 " + std::to_string(chosen));
    });

    // 2) 同一套条：文字在图标下方（TextUnderIcon）
    auto* bar2 = new Toolbar(Toolbar::Orientation::Horizontal, card);
    bar2->setButtonStyle(Toolbar::ButtonStyle::TextUnderIcon);
    bar2->setItemHeight(44);
    bar2->addButton(11, "新建", IconId::Plus);
    bar2->addButton(12, "打开", IconId::Folder);
    bar2->addButton(13, "保存", IconId::Save);
    bar2->addSpacer();
    bar2->addDropDown(14, "更多", IconId::Menu, {MenuItem{"首选项", 141}, MenuItem{"关于", 142}});
    lay->addWidget(bar2);
    bar2->clicked.connect([echo](int id) { echo->setText("大按钮 clicked id=" + std::to_string(id)); });

    // 3) 溢出：放进一个固定宽的格子（520dp），塞 14 个按钮，末尾自动出「»
    //    注意：工具条的 sizeHint 报的是"全放得下的宽"（和 QToolBar 一样），
    //    所以不能指望它自己收窄 —— 要限宽得由外部布局负责，这里用 GridLayout 的一列固定宽
    auto* narrowHost = new Widget(card);
    auto* narrowGrid = new GridLayout(Margins(0), 0, 0);
    narrowHost->setLayout(std::unique_ptr<Layout>(narrowGrid));
    auto* narrow = new Toolbar(Toolbar::Orientation::Horizontal, narrowHost);
    for (int i = 0; i < 20; ++i) {
        narrow->addButton(100 + i, "", i % 2 ? IconId::Folder : IconId::File, "溢出演示第 " + std::to_string(i + 1) + " 项");
    }
    narrowGrid->addWidget(narrow, 0, 0);
    narrowGrid->setColumnWidth(0, card->dp(520));
    narrowGrid->setRowHeight(0, narrow->sizeHint().h);
    lay->addWidget(narrowHost);
    narrow->clicked.connect([echo](int id) { echo->setText("从「»」里选中的 id=" + std::to_string(id)); });

    auto* hint = makeLabel("第三行只有 520dp 宽：装不下的收进了「»」，点它从菜单里选；悬停图标看单项提示", 9,
                           theme().textDisabled, card);
    lay->addWidget(hint);

    // 4) 自动换行：同一个固定宽（520dp）的格子里，给两行高 → 先换行，两行还装不下才出「»
    //    换行要靠高度，所以 setPreferredRows(2) 让 sizeHint 报两行高（外层才肯给空间）
    auto* wrapHost = new Widget(card);
    auto* wrapGrid = new GridLayout(Margins(0), 0, 0);
    wrapHost->setLayout(std::unique_ptr<Layout>(wrapGrid));
    auto* wrapBar = new Toolbar(Toolbar::Orientation::Horizontal, wrapHost);
    wrapBar->setWrapEnabled(true);
    wrapBar->setPreferredRows(2);
    wrapBar->setMaxRows(2);
    for (int i = 0; i < 30; ++i) {
        wrapBar->addButton(200 + i, "", i % 2 ? IconId::Folder : IconId::File,
                           "换行演示第 " + std::to_string(i + 1) + " 项");
    }
    wrapGrid->addWidget(wrapBar, 0, 0);
    wrapGrid->setColumnWidth(0, card->dp(520));
    wrapGrid->setRowHeight(0, wrapBar->sizeHint().h);
    lay->addWidget(wrapHost);
    wrapBar->clicked.connect([echo](int id) { echo->setText("换行条 clicked id=" + std::to_string(id)); });

    auto* wrapHint = makeLabel("第四行开了自动换行：520dp 里两行能装下就换行，两行也装不下才收进「»」（maxRows=2）", 9,
                               theme().textDisabled, card);
    lay->addWidget(wrapHint);

    lay->addWidget(echo);

    return card;
}

// 样式函数演示：卡里一个控件都没有，全部是 paint 时直接调样式函数画出来的。
// 这就是「外观脱离实例」的直接证据 —— 表格委托、自绘面板、托盘菜单都能这么做。
class VisualDemo : public Widget {
public:
    explicit VisualDemo(Widget* parent = nullptr) : Widget(parent) {}

    void paint(Canvas& c) override {
        const Theme& t = theme();
        const auto ls = resolveLabel(t, false, true);
        VisualState plain;

        paintLabelVisual(c, Rect(4, 12, 186, 56), t, ls, plain, "按钮 / 滑块 / 下拉\n全部由样式函数绘制\n没有控件对象", AlignLeft | AlignTop, true);

        // 按钮四态
        const ButtonStyle bs = resolveButton(t, ButtonVariant::Primary);
        VisualState st;
        int x = 204;
        paintButtonVisual(c, Rect(x, 22, 90, 34), t, bs, st, "常态");
        st.hovered = true;
        st.hover01 = 1.f;
        paintButtonVisual(c, Rect(x + 98, 22, 90, 34), t, bs, st, "悬停");
        st.pressed = true;
        paintButtonVisual(c, Rect(x + 196, 22, 90, 34), t, bs, st, "按下");
        st.pressed = false;
        st.hovered = false;
        st.hover01 = 0.f;
        st.enabled = false;
        paintButtonVisual(c, Rect(x + 294, 22, 90, 34), t, bs, st, "禁用");

        c.drawLine(Point(600, 8), Point(600, 70), t.border, visualStroke(c, 1));

        // 滑块两条（不同值，同样没有 Slider 实例）
        const SliderStyle ss = resolveSlider(t);
        VisualState sst;
        paintSliderVisual(c, Rect(616, 4, 210, 26), t, ss, sst, 0.34f, true, t.accent);
        paintSliderVisual(c, Rect(616, 42, 210, 26), t, ss, sst, 0.78f, true, t.accent);
        paintLabelVisual(c, Rect(830, 6, 90, 20), t, ls, sst, "0.34", AlignLeft | AlignTop, false);
        paintLabelVisual(c, Rect(830, 44, 90, 20), t, ls, sst, "0.78", AlignLeft | AlignTop, false);

        c.drawLine(Point(930, 8), Point(930, 70), t.border, visualStroke(c, 1));

        // 下拉框（打开态 + 关闭态）
        const ComboStyle cs = resolveCombo(t);
        VisualState cst;
        paintComboVisual(c, Rect(946, 22, 150, 34), t, cs, cst, "样式函数绘制", true, false);
        cst.focused = true;
        paintComboVisual(c, Rect(1106, 22, 96, 34), t, cs, cst, "聚焦", true, true);

        // ---- 右侧：四个自定义入口（形状 / 渐变 / 内容槽 / 装饰）----
        c.drawLine(Point(1206, 8), Point(1206, 70), t.border, visualStroke(c, 1));

        int cx = 1222;

        // 1) shape 接管底板：斜切角（内置圆角矩形整段跳过，文字仍由库里排）
        ButtonStyle cut = bs;
        cut.shape = makeVisualPaint([](Canvas& c, const Rect& r, const VisualState& st) {
            PathData p;
            p.beginContour();
            p.addPoint(static_cast<float>(r.x + 9), static_cast<float>(r.y));
            p.addPoint(static_cast<float>(r.right()), static_cast<float>(r.y));
            p.addPoint(static_cast<float>(r.right()), static_cast<float>(r.bottom() - 9));
            p.addPoint(static_cast<float>(r.right() - 9), static_cast<float>(r.bottom()));
            p.addPoint(static_cast<float>(r.x), static_cast<float>(r.bottom()));
            p.addPoint(static_cast<float>(r.x), static_cast<float>(r.y + 9));
            p.computeBounds(1);
            c.fillPath(std::make_shared<PathData>(std::move(p)), Point(0, 0),
                       st.enabled ? Color(0x3A, 0x7B, 0xD5) : Color(0x33, 0x38, 0x42));
        });
        paintButtonVisual(c, Rect(cx, 22, 110, 34), t, cut, plain, "形状");

        // 2) 画刷：竖向品牌渐变，替掉 bg 的单色
        ButtonStyle grad = bs;
        grad.hasBrush = true;
        grad.brush = Brush::linear(Rect(cx + 120, 22, 110, 34), true);
        grad.brush.stop(0.f, Color(0x7B, 0x5C, 0xE0)).stop(1.f, Color(0x35, 0x7B, 0xD8));
        paintButtonVisual(c, Rect(cx + 120, 22, 110, 34), t, grad, plain, "渐变");

        // 3) 内容槽：图标 + 文字，居中排布
        ButtonContent bc;
        bc.text = "图标";
        bc.icon = IconId::Settings;
        bc.iconPx = 14;
        bc.gap = 6;
        paintButtonVisual(c, Rect(cx + 240, 22, 110, 34), t, bs, plain, bc);

        // 4) 装饰：默认底板 + 右上角标（decor 在内容之后追加）
        ButtonStyle badge = bs;
        badge.decor = makeVisualPaint([](Canvas& c, const Rect& r, const VisualState&) {
            c.fillEllipse(Rect(r.right() - 7, r.y - 3, 9, 9), Color(0xF2, 0x53, 0x53));
        });
        paintButtonVisual(c, Rect(cx + 360, 22, 110, 34), t, badge, plain, "装饰");

        paintLabelVisual(c, Rect(cx, 58, 470, 16), t, ls, plain,
                         "shape 接管底板 / 渐变画刷 / 内容槽 / decor 角标",
                         AlignLeft | AlignTop, false, 9);
    }
};

// 功能区：页签条 + 分组 + 大/小项。组不是控件、按钮也不是控件，只有 addWidget 挂的是真控件
Panel* makeRibbonCard() {
    auto* card = new Panel();
    card->setBackground(theme().surface);
    card->setBorderColor(theme().border);
    auto* lay = new Layout(Layout::Vertical, Margins(20, 16, 16, 14), 8);
    card->setLayout(std::unique_ptr<Layout>(lay));

    auto* title = makeLabel("功能区 · Ribbon（v1.44）", 11, theme().textPrimary, card);
    title->setBold(true);
    lay->addWidget(title);

    auto* desc = new Label(
        "页签条自绘 + 矩形命中；每页一个真控件（切页只 setVisible，状态不丢）。组内大项独占一列、"
        "小项往下堆，组标题贴底边。密度三档（3/2/1 行）；放不下时末尾组先折成「组名按钮」，"
        "点开是整组面板、双击恢复；实在放不下才收进右端「»」。滚动档则是大项压成单行 + 左右箭头。",
        card);
    desc->setWordWrap(true);
    desc->setColor(theme().textSecondary);
    lay->addWidget(desc);

    auto* echo = makeLabel("点一下按钮 / 切个页试试", 9, theme().textDisabled, card);

    auto* bar = new RibbonBar(card);
    // Quick Access：贴在页签条右端，纯图标，勾选态由外部维护
    bar->addQuickAccess(91, IconId::Save, "保存（Quick Access）");
    bar->addQuickAccess(92, IconId::Undo, "撤销（Quick Access）");
    RibbonPage* home = bar->addPage("开始", IconId::Grid);
    const int gFile = home->addGroup("文件");
    home->addLargeButton(gFile, 1, "新建", IconId::NewSymbol, "新建图纸");
    home->addLargeButton(gFile, 2, "打开", IconId::Open, "打开已有文件");
    const int gClip = home->addGroup("剪贴板");
    home->addSmallButton(gClip, 3, "粘贴", IconId::Paste);
    home->addSmallButton(gClip, 4, "修剪", IconId::Trim);
    home->addSmallButton(gClip, 5, "复制", IconId::Copy);
    home->addSeparator(gClip);
    home->addSmallButton(gClip, 6, "格式", IconId::DrawingStyle);
    home->setGroupDialogLauncher(gClip, true);
    const int gView = home->addGroup("视图");
    home->addSmallToggle(gView, 7, "网格", IconId::Grid, "显示网格");
    home->addSmallToggle(gView, 8, "标尺", IconId::Leader, "显示标尺");
    const int gZoom = home->addGroup("缩放");
    home->addLargeButton(gZoom, 9, "放大", IconId::ZoomIn);
    home->addLargeButton(gZoom, 10, "缩小", IconId::ZoomOut);

    RibbonPage* insert = bar->addPage("插入", IconId::Plus);
    const int gShape = insert->addGroup("形状");
    insert->addLargeButton(gShape, 21, "矩形", IconId::Rect);
    insert->addLargeButton(gShape, 22, "圆形", IconId::Circle);
    const int gText = insert->addGroup("文本");
    insert->addSmallButton(gText, 23, "文本框", IconId::Text);
    insert->addSmallButton(gText, 24, "标注", IconId::Leader);
    // 画廊：首屏 2 列 × 行，条目多于首屏时右侧出「展开」
    const int gStyle = insert->addGroup("线型");
    std::vector<RibbonGalleryEntry> styles;
    const char* styleNames[] = {"线型 1", "线型 2", "线型 3", "线型 4", "线型 5", "线型 6"};
    for (int i = 0; i < 6; ++i) {
        RibbonGalleryEntry e;
        e.id = 200 + i;
        e.text = styleNames[i];
        e.icon = IconId::Layers;
        if (i >= 4) e.section = "更多线型";
        styles.push_back(e);
    }
    const int galleryItem = insert->addGallery(gStyle, styles);
    insert->setGalleryColumns(galleryItem, 3);

    RibbonPage* view = bar->addPage("视图", IconId::Eye);
    const int gTheme = view->addGroup("主题");
    view->addSmallButton(gTheme, 31, "浅色", IconId::File);
    view->addSmallButton(gTheme, 32, "深色", IconId::File);

    for (RibbonPage* pg : {home, insert, view}) {
        pg->clicked.connect([echo](int id) { echo->setText("clicked id=" + std::to_string(id)); });
        pg->toggled.connect([echo](int id, bool on) {
            echo->setText("toggled id=" + std::to_string(id) + " → " + (on ? "开" : "关"));
        });
        pg->dialogLauncherClicked.connect([echo](int g) {
            echo->setText("dialog launcher：第 " + std::to_string(g) + " 组");
        });
    }
    bar->currentChanged.connect([echo, bar](int i) {
        echo->setText("当前页 = " + bar->pageTitle(i));
    });
    bar->quickAccessClicked.connect([echo](int id) {
        echo->setText("Quick Access 点了 id=" + std::to_string(id));
    });

    // 密度 / 溢出两档的现场切换
    auto* modeRow = new Widget(card);
    auto* modeLay = new Layout(Layout::Horizontal, Margins(0), 6);
    modeRow->setLayout(std::unique_ptr<Layout>(modeLay));
    auto* bLoose = new Button("宽松（3 行）", modeRow);
    auto* bNormal = new Button("常规（2 行）", modeRow);
    auto* bCompact = new Button("紧凑（1 行）", modeRow);
    auto* bOverflow = new Button("溢出：滚动档", modeRow);
    for (Button* b : {bLoose, bNormal, bCompact, bOverflow}) {
        b->setFontSize(9);
        modeLay->addWidget(b);
    }
    modeLay->addStretch(1);
    bLoose->clicked.connect([bar, echo]() {
        bar->setDensity(RibbonDensity::Loose);
        echo->setText("密度 = 宽松：3 行、组标题 16dp、页高 104dp");
    });
    bNormal->clicked.connect([bar, echo]() {
        bar->setDensity(RibbonDensity::Normal);
        echo->setText("密度 = 常规：2 行、页高 70dp");
    });
    bCompact->clicked.connect([bar, echo]() {
        bar->setDensity(RibbonDensity::Compact);
        echo->setText("密度 = 紧凑：1 行、不画组标题、大项退成小项");
    });
    bOverflow->clicked.connect([bar, echo, bOverflow]() {
        const bool scroll = bar->overflowMode() != RibbonOverflowMode::ScrollCompact;
        bar->setOverflowMode(scroll ? RibbonOverflowMode::ScrollCompact : RibbonOverflowMode::AutoCollapse);
        bOverflow->setText(scroll ? "溢出：折叠档" : "溢出：滚动档");
        echo->setText(scroll ? "溢出 = 滚动档：不折叠，大项压成单行，超宽出左右箭头 + 滚轮"
                             : "溢出 = 折叠档：末尾组折成组名按钮，再放不下才收进「»」");
    });
    lay->addWidget(modeRow);

    // 直接交给纵向布局：宽按可用宽给（stretch=1 才是"铺满整行"），高按 sizeHint
    // （stretch=0 时布局只给它 sizeHint 那么宽 —— 页签居中看着正常，但页面区比行窄，组就被折了）
    lay->addWidget(bar, 1);

    // 同一个条再放一份到 560dp 宽的格子里：看「»」怎么把末尾的组收起来
    auto* narrowHost = new Widget(card);
    auto* narrowGrid = new GridLayout(Margins(0), 0, 0);
    narrowHost->setLayout(std::unique_ptr<Layout>(narrowGrid));
    auto* narrow = new RibbonBar(narrowHost);
    RibbonPage* nHome = narrow->addPage("开始");
    for (int i = 0; i < 8; ++i) {
        const int g = nHome->addGroup("组" + std::to_string(i + 1));
        nHome->addLargeButton(g, 100 + i, "项", IconId::Save);
    }
    narrowGrid->addWidget(narrow, 0, 0);
    narrowGrid->setColumnWidth(0, card->dp(480));
    narrowGrid->setRowHeight(0, narrow->sizeHint().h);
    lay->addWidget(narrowHost);

    // 同一个「溢出档」开关也管这条 480dp 的窄条：切到滚动档后它不再折组名按钮，
    // 而是左右箭头 + 滚轮横向滚动 —— 折叠和滚动就是同一个模式位的两种表现。
    bOverflow->clicked.connect([narrow]() {
        narrow->setOverflowMode(narrow->overflowMode() == RibbonOverflowMode::ScrollCompact
                                    ? RibbonOverflowMode::AutoCollapse
                                    : RibbonOverflowMode::ScrollCompact);
    });

    auto* hint = makeLabel("下面那条只有 480dp 宽：末尾的组建不下了就折成竖排「组名按钮」，单击它从弹层里选整组、"
                           "双击恢复；再窄才收进「»」。双击任意页签可折叠 / 展开整条",
                           9, theme().textDisabled, card);
    hint->setWordWrap(true);
    lay->addWidget(hint);
    lay->addWidget(echo);
    // 富余高度全给末尾的弹簧：不加的话 Layout 会把余量均分给每个孩子，功能区下方会空一条
    lay->addStretch(1);

    return card;
}

// 表格式的「外观复用」：这张卡本身是个容器，里面的"按钮"一个都没实例化
Panel* makeVisualCard() {
    auto* card = new Panel();
    card->setBackground(theme().surface);
    card->setBorderColor(theme().border);
    card->setMinimumSize(Size(0, 92));

    auto* lay = new Layout(Layout::Horizontal, Margins(16, 8, 16, 8), 0);
    card->setLayout(std::unique_ptr<Layout>(lay));
    auto* demo = new VisualDemo(card);
    demo->setMinimumSize(Size(0, 76));
    lay->addWidget(demo, 1);
    return card;
}

void buildUi(Window* win) {
    // ---- 无边框 + 自绘标题栏 ----
    // setFrameless 之后客户区铺满整个窗口；缩放/吸附/最大化过渡仍由系统完成，
    // 标题栏只是"顶替"了系统标题栏的样子。
    win->setFrameless(true);

    // 窗口根布局：让根面板铺满客户区
    win->setLayout(std::unique_ptr<Layout>(new Layout(Layout::Vertical, Margins(0), 0)));

    auto* bar = new TitleBar(win->title(), win);
    win->layout()->addWidget(bar);

    // ---- 标题栏插槽演示 ----
    // 插槽按控件自己的 sizeHint 取宽，不是写死长度：文字变长按钮就变宽，
    // 中间剩下的空白仍然是 HTCAPTION（拖动窗口 / 双击最大化 / 贴边吸附）。
    auto* slotCount = new int(0);
    auto* wsBtn = new Button("项目", bar);
    wsBtn->setVariant(ButtonVariant::Ghost);
    wsBtn->setFontSize(11);
    wsBtn->clicked.connect([bar, wsBtn, slotCount, win]() {
        // 每点一次文字变长一点：插槽跟着内容变宽，能直接看出"不是固定长度"；
        // 标题同时改，顺带验证标题区会让开插槽。
        const int n = ++*slotCount;
        wsBtn->setText(n == 1 ? "项目" : "项目 " + std::to_string(n));
        const std::string t = "NakedUI · 插槽点击 " + std::to_string(n);
        bar->setTitle(t);
        win->setTitle(t + " [n=" + std::to_string(n) + "]");
    });
    bar->addLeadingWidget(wsBtn);

    auto* themeBtn = new Button("主题：" + Theme::builtinThemeInfo(g_themeIndex).name, bar);
    themeBtn->setVariant(ButtonVariant::Ghost);
    themeBtn->setFontSize(11);
    g_themeButtons.push_back(themeBtn);
    themeBtn->clicked.connect([themeBtn] {
        Window* win = themeBtn->window();
        if (!win) return;
        if (win->topOverlay()) {
            win->dismissAllOverlays();
            return;
        }
        std::vector<MenuItem> items;
        for (int i = 0; i < Theme::builtinThemeCount(); ++i) {
            const ThemePresetInfo info = Theme::builtinThemeInfo(i);
            items.push_back(MenuItem{info.name + (i == g_themeIndex ? "  ●" : ""), 1000 + i});
        }
        Menu* menu = Menu::popup(themeBtn, items, Placement::Below);
        if (!menu) return;
        menu->triggered.connect([](int id) {
            if (id >= 1000) applyThemeIndex(id - 1000);
        });
    });
    bar->addTrailingWidget(themeBtn);

    auto* setBtn = new Button("设置", bar);
    setBtn->setVariant(ButtonVariant::Ghost);
    setBtn->setFontSize(11);
    // 同上：计数同步到 Win32 窗口标题，方便外部断言"点了 N 次就是 N 次"
    auto* setCount = new int(0);
    setBtn->clicked.connect([bar, setCount, win]() {
        const int n = ++*setCount;
        const std::string t = "NakedUI · 点到了「设置」 " + std::to_string(n);
        bar->setTitle(t);
        win->setTitle(t + " [set=" + std::to_string(n) + "]");
    });
    bar->addTrailingWidget(setBtn);

    // ---- 滚动视口 ----
    // 页面已经比窗口高了，整页挂进 ScrollArea：滚动只改 childOffset，内容的 geometry 一条不动，
    // 所以滚一帧不触发任何重排。滚动条由 ScrollView 自己画、自己拖、自己吃滚轮。
    auto* scroll = new ScrollArea(win);
    win->layout()->addWidget(scroll, 1);
    auto* indexButton = new Button("示例索引", bar);
    indexButton->setVariant(ButtonVariant::Ghost);
    indexButton->clicked.connect([scroll] { scroll->setScrollOffset(0, 0); });
    bar->addTrailingWidget(indexButton);

    auto* root = new Panel();  // 内容不直接挂窗口：由 setContent 接管所有权
    // 纯容器：底色和边框全关。只要 border 还留着，Panel 就会描一圈 r=12dp 的圆角边框，
    // 那个圆角的右上角正好落在标题栏下方 —— 就是被当成"标题栏下方圆角"的那道弧。
    root->setBackground(Color(0, 0, 0, 0));
    root->setBorderColor(Color(0, 0, 0, 0));
    auto* rootLayout = new Layout(Layout::Vertical, Margins(28, 18, 28, 12), 10);
    root->setLayout(std::unique_ptr<Layout>(rootLayout));
    scroll->setContent(root);

    // ---- 标题区 ----
    auto* title = new Label("NakedUI", root);
    title->setFontSize(28);
    title->setBold(true);
    rootLayout->addWidget(title);

    auto* subtitle = new Label("C++20 桌面界面库 · 软件光栅、自研文本排版和 Windows UI Automation", root);
    subtitle->setColor(theme().textSecondary);
    rootLayout->addWidget(subtitle);
    auto* exampleNav = new Toolbar(Toolbar::Orientation::Horizontal, root);
    exampleNav->setAccessibleLabel("示例分类");
    exampleNav->setButtonStyle(Toolbar::ButtonStyle::TextOnly);
    rootLayout->addWidget(exampleNav);
    std::vector<Widget*> sections;
    const auto registerExample = [&](const std::string& title, Widget* target) {
        sections.push_back(target);
        exampleNav->addButton(static_cast<int>(sections.size()), title);
    };

    auto* dialogShowcase = gallery::makeDialogShowcase();
    rootLayout->addWidget(dialogShowcase);
    registerExample("对话框与文件", dialogShowcase);
    auto* effectsShowcase = gallery::makeEffectsShowcase(*win);
    rootLayout->addWidget(effectsShowcase);
    registerExample("动画与材质", effectsShowcase);
    auto* workspaceShowcase = gallery::makeWorkspaceShowcase();
    rootLayout->addWidget(workspaceShowcase);
    registerExample("Ribbon 与停靠", workspaceShowcase);

    // ---- 按钮行 ----
    auto* row = new Widget(root);
    auto* rowLayout = new Layout(Layout::Horizontal, Margins(0), 10);
    row->setLayout(std::unique_ptr<Layout>(rowLayout));

    auto* primary = new Button("主要按钮", row);
    primary->setPrimary(true);
    rowLayout->addWidget(primary);

    auto* secondary = new Button("次要按钮", row);
    rowLayout->addWidget(secondary);

    auto* menuButton = new Button("打开菜单", row);
    rowLayout->addWidget(menuButton);

    primary->setToolTip("点击计数 +1：鼠标停在这里约 0.6 秒会弹出提示");
    secondary->setToolTip("次要按钮：只改标签文字，不计数");
    menuButton->setToolTip("浮层菜单：锚点下方放不下时会自动翻到上方");

    // 动画控件：证明帧时钟真的在跑
    auto* spinner = new Spinner(row);
    spinner->setToolTip("animate(dtMs) 驱动的旋转点阵，帧率跟随显示器刷新率");
    rowLayout->addWidget(spinner);

    auto* counter = new Label("点击次数：0", row);
    counter->setColor(theme().textSecondary);
    rowLayout->addWidget(counter);
    rowLayout->addStretch(1);
    rootLayout->addWidget(row);
    registerExample("基础控件", row);

    primary->clicked.connect([counter]() {
        ++g_clicks;
        counter->setText("点击次数：" + std::to_string(g_clicks));
    });
    secondary->clicked.connect([counter]() { counter->setText("次要按钮被点击"); });

    // 浮层统一入口：位置全部交给 placeOverlay，锚点靠近边缘时会翻转 + 夹紧
    auto openMenu = [counter](Widget* anchorWidget, Placement pref) {
        Window* win = anchorWidget->window();
        if (!win) return;
        if (win->topOverlay()) {
            win->dismissAllOverlays();  // 已经开着：再点一次收起整条链
            return;
        }
        Menu* menu = Menu::popup(anchorWidget, mainMenuItems(), pref);
        if (!menu) return;
        menu->triggered.connect(
            [counter](int id) { counter->setText(std::string("菜单选择：") + menuName(id)); });
    };

    menuButton->clicked.connect([openMenu, menuButton]() { openMenu(menuButton, Placement::Below); });

    // ---- 卡片行 ----
    auto* cards = new Widget(root);
    auto* cardsLayout = new Layout(Layout::Horizontal, Margins(0), 14);
    cards->setLayout(std::unique_ptr<Layout>(cardsLayout));

    cardsLayout->addWidget(
        makeCard("控件树", "Widget 以父子关系持有子控件，几何、可见性与坐标变换沿树逐级传递，绘制与命中测试都走同一条链路。",
                 Color::fromHex(0x4C8DFF)),
        1);
    // 第二张卡是静态内容 → 开图层缓存（每帧只 blit，不重跑轮廓与文字）
    auto* slotCard = makeCard("信号槽", "轻量 Signal<Args...> 基于 std::function，无需 moc 与元对象系统，连接返回 ID 可断开，槽内可安全断开自身。",
                              Color::fromHex(0x7C5CFF));
    slotCard->setLayered(true);
    cardsLayout->addWidget(slotCard, 1);
    cardsLayout->addWidget(makeVirtualCard(&g_vlist, &g_scrollCount), 2);
    cardsLayout->addWidget(new VisualCard(cards), 2);
    rootLayout->addWidget(cards, 2);

    rootLayout->addWidget(makeTabCard());
    rootLayout->addWidget(makeMeterCard());
    rootLayout->addWidget(makeIconCard());
    auto* formCard = makeFormCard();
    rootLayout->addWidget(formCard);
    registerExample("表单与字体", formCard);
    rootLayout->addWidget(makeSpinCard());
    rootLayout->addWidget(makeSplitterCard());
    rootLayout->addWidget(makeToolbarCard());
    rootLayout->addWidget(makeRibbonCard());
    rootLayout->addWidget(makeGridCard());
    auto* tableCard = makeTableCard();
    rootLayout->addWidget(tableCard);
    registerExample("数据视图", tableCard);
    rootLayout->addWidget(makeAutoHeightCard());
    rootLayout->addWidget(makeVisualCard());

    // ---- 下半区：滑块/输入（左，宽）+ 样式主题动画（右，窄）----
    auto* lower = new Widget(root);
    auto* lowerLayout = new Layout(Layout::Horizontal, Margins(0), 14);
    lower->setLayout(std::unique_ptr<Layout>(lowerLayout));

    auto* sliderCard = new Panel(lower);
    sliderCard->setBackground(theme().surface);
    sliderCard->setBorderColor(theme().border);
    auto* sliderLayout = new Layout(Layout::Vertical, Margins(20, 14, 20, 14), 8);
    sliderCard->setLayout(std::unique_ptr<Layout>(sliderLayout));

    auto* sliderHeader = new Widget(sliderCard);
    auto* headerLayout = new Layout(Layout::Horizontal, Margins(0), 8);
    sliderHeader->setLayout(std::unique_ptr<Layout>(headerLayout));

    auto* sliderTitle = new Label("数值滑块", sliderHeader);
    sliderTitle->setBold(true);
    sliderHeader->layout()->addWidget(sliderTitle);
    sliderHeader->layout()->addStretch(1);

    auto* valueLabel = new Label("40", sliderHeader);
    valueLabel->setColor(theme().accent);
    valueLabel->setBold(true);
    sliderHeader->layout()->addWidget(valueLabel);
    sliderLayout->addWidget(sliderHeader);

    auto* slider = new Slider(sliderCard);
    slider->setRange(0, 100);
    slider->setValue(40);
    sliderLayout->addWidget(slider);

    slider->valueChanged.connect([valueLabel](int v) { valueLabel->setText(std::to_string(v)); });

    // ---- 文本输入（含输入法）----
    auto* editHeader = new Widget(sliderCard);
    auto* editHeaderLayout = new Layout(Layout::Horizontal, Margins(0), 8);
    editHeader->setLayout(std::unique_ptr<Layout>(editHeaderLayout));
    auto* editTitle = makeLabel("文本输入 · 输入法", 11, theme().textPrimary, editHeader);
    editTitle->setBold(true);
    editHeaderLayout->addWidget(editTitle);
    editHeaderLayout->addStretch(1);
    auto* editHint = makeLabel("点一下，用拼音打中文", 9, theme().textDisabled, editHeader);
    editHeaderLayout->addWidget(editHint);
    sliderLayout->addWidget(editHeader);

    auto* edit = new LineEdit(sliderCard);
    edit->setPlaceholder("在这里输入：支持中文输入法 / 选区 / Ctrl+C V X A");
    edit->setToolTip("插入光标闪烁由内核定时器驱动；候选窗位置来自 inputMethodRect()");
    sliderLayout->addWidget(edit);

    auto* editState = makeLabel("未输入", 9, theme().textDisabled, sliderCard);
    sliderLayout->addWidget(editState);
    edit->textChanged.connect([editState](const std::string& s) {
        editState->setText(s.empty() ? "未输入" : "当前内容：" + s);
    });
    edit->returnPressed.connect([editState]() { editState->setText("按了回车（returnPressed）"); });

    lowerLayout->addWidget(sliderCard, 2);
    lowerLayout->addWidget(makeStyleCard(nullptr), 1);
    rootLayout->addWidget(lower, 3);

    // ---- 多行纯文本：行号 / 软换行 / 撤销 / 输入法，全在一个控件里 ----
    auto* noteCard = new Panel(root);
    noteCard->setBackground(theme().surface);
    noteCard->setBorderColor(theme().border);
    auto* noteLayout = new Layout(Layout::Vertical, Margins(20, 14, 20, 14), 8);
    noteCard->setLayout(std::unique_ptr<Layout>(noteLayout));

    auto* noteHeader = new Widget(noteCard);
    auto* noteHeaderLayout = new Layout(Layout::Horizontal, Margins(0), 8);
    noteHeader->setLayout(std::unique_ptr<Layout>(noteHeaderLayout));
    auto* noteTitle = makeLabel("多行纯文本 · PlainTextEdit", 11, theme().textPrimary, noteHeader);
    noteTitle->setBold(true);
    noteHeaderLayout->addWidget(noteTitle);
    noteHeaderLayout->addStretch(1);
    auto* noteHint = makeLabel("行号 / 软换行 / Ctrl+Z 撤销 / 输入法", 9, theme().textDisabled, noteHeader);
    noteHeaderLayout->addWidget(noteHint);
    noteLayout->addWidget(noteHeader);

    auto* notes = new PlainTextEdit(noteCard);
    notes->setLineNumbersVisible(true);
    notes->setMaxLength(20000);
    notes->setPlaceholder("备注、脚本片段、日志都放这里；Ctrl+Z 撤销，Shift+Tab 反缩进");
    notes->setMinimumSize(Size(0, 160));
    notes->setPlainText(
        "// 管道单线图备注\n"
        "管段 DN150 走 3 号轴，焊缝编号 W-001 ~ W-014。\n"
        "批次：2026-12 第 2 批，检验：RT 抽检 20%。\n"
        "这一行故意写得很长，用来验证软换行：在窄窗口里应当自动折成多行，行号栏只标逻辑行号，不跟着折。");
    noteLayout->addWidget(notes);

    auto* noteState = makeLabel("就绪", 9, theme().textDisabled, noteCard);
    noteLayout->addWidget(noteState);
    notes->textChanged.connect([noteState, notes](const std::string&) {
        noteState->setText("行数 " + std::to_string(notes->lineCount()) + " · 视觉行 " +
                           std::to_string(notes->visualLineCount()) + " · 字节 " +
                           std::to_string(notes->byteLength()));
    });
    notes->cursorPositionChanged.connect(
        [noteState, notes](int) { noteState->setText("行数 " + std::to_string(notes->lineCount()) + " · 视觉行 " +
                                                     std::to_string(notes->visualLineCount()) + " · 光标字节 " +
                                                     std::to_string(notes->cursorPosition())); });

    rootLayout->addWidget(noteCard);

    // ---- 取色：ColorButton 点开浮层取色器（色板 / 色相 / 透明度 / 数值 / 预设） ----
    auto* colorCard = new Panel(root);
    colorCard->setBackground(theme().surface);
    colorCard->setBorderColor(theme().border);
    auto* colorLayout = new Layout(Layout::Vertical, Margins(20, 14, 20, 14), 8);
    colorCard->setLayout(std::unique_ptr<Layout>(colorLayout));

    auto* colorHeader = new Widget(colorCard);
    auto* colorHeaderLayout = new Layout(Layout::Horizontal, Margins(0), 8);
    colorHeader->setLayout(std::unique_ptr<Layout>(colorHeaderLayout));
    auto* colorTitle = makeLabel("取色 · ColorButton / ColorPickerPopup", 11, theme().textPrimary, colorHeader);
    colorTitle->setBold(true);
    colorHeaderLayout->addWidget(colorTitle);
    colorHeaderLayout->addStretch(1);
    auto* colorHint = makeLabel("点色块弹出浮层；点外部或 Esc 关闭", 9, theme().textDisabled, colorHeader);
    colorHeaderLayout->addWidget(colorHint);
    colorLayout->addWidget(colorHeader);

    auto* colorRow = new Widget(colorCard);
    auto* colorRowLayout = new Layout(Layout::Horizontal, Margins(0), 12);
    colorRow->setLayout(std::unique_ptr<Layout>(colorRowLayout));

    auto* colorState = makeLabel("", 9, theme().textDisabled, colorRow);

    auto addColorButton = [&](const char* name, Color initial) {
        auto* btn = new ColorButton(colorRow);
        btn->setColor(initial);
        btn->setToolTip(std::string(name) + "：点开取色器");
        colorRowLayout->addWidget(btn);
        btn->colorChanged.connect([colorState, name](const Color& c) {
            colorState->setText(std::string(name) + " = " + formatHexColor(c, c.a < 255) + "（A " +
                                std::to_string(c.a) + "）");
        });
        return btn;
    };
    addColorButton("线色", Color::fromHex(0x2FC18C));
    addColorButton("填充", Color::rgba(0x4C, 0x8D, 0xFF, 0xB4));
    addColorButton("标注", Color::fromHex(0xE8A33D));

    colorRowLayout->addWidget(colorState, 1);
    colorLayout->addWidget(colorRow);
    colorState->setText("线色 / 填充 / 标注：点开取色器试试（填充那条带透明度）");

    rootLayout->addWidget(colorCard);
    registerExample("取色与绘制", colorCard);

    // ---- 分组：一个控件两种外观（Frame 描边框 / Card 卡片 + 标题带 + 强调条） ----
    auto* groupCard = new Panel(root);
    groupCard->setBackground(theme().surface);
    groupCard->setBorderColor(theme().border);
    auto* groupCardLayout = new Layout(Layout::Vertical, Margins(20, 14, 20, 14), 10);
    groupCard->setLayout(std::unique_ptr<Layout>(groupCardLayout));

    auto* groupHeader = new Widget(groupCard);
    auto* groupHeaderLayout = new Layout(Layout::Horizontal, Margins(0), 8);
    groupHeader->setLayout(std::unique_ptr<Layout>(groupHeaderLayout));
    auto* groupTitle = makeLabel("分组 · GroupBox / CardGroupBox", 11, theme().textPrimary, groupHeader);
    groupTitle->setBold(true);
    groupHeaderLayout->addWidget(groupTitle);
    groupHeaderLayout->addStretch(1);
    auto* groupHint = makeLabel("setLook(Frame / Card)；Card 就是原 CardGroupBox", 9, theme().textDisabled,
                               groupHeader);
    groupHeaderLayout->addWidget(groupHint);
    groupCardLayout->addWidget(groupHeader);

    auto* groupRow = new Widget(groupCard);
    auto* groupRowLayout = new Layout(Layout::Horizontal, Margins(0), 14);
    groupRow->setLayout(std::unique_ptr<Layout>(groupRowLayout));

    auto* frameBox = new GroupBox("线型与标注", groupRow);
    frameBox->addContentWidget(new Button("线宽  0.35 mm"));
    frameBox->addContentWidget(new Button("线型  实线"));
    frameBox->addContentWidget(new Button("标注  箭头 + 文字"));

    auto* cardBox = new CardGroupBox("打印设置", groupRow);
    cardBox->addContentWidget(new Button("纸张  A3 横向"));
    cardBox->addContentWidget(new Button("比例  1:100"));
    cardBox->addContentWidget(new Button("输出  PDF"));

    groupRowLayout->addWidget(frameBox, 1);
    groupRowLayout->addWidget(cardBox, 1);
    groupCardLayout->addWidget(groupRow);
    rootLayout->addWidget(groupCard);

    // ---- 折叠：Expander 是"能收起的 GroupBox"，AccordionMenu 是一列互斥折叠段 ----
    auto* collapseCard = new Panel(root);
    collapseCard->setBackground(theme().surface);
    collapseCard->setBorderColor(theme().border);
    auto* collapseLayout = new Layout(Layout::Vertical, Margins(20, 14, 20, 14), 10);
    collapseCard->setLayout(std::unique_ptr<Layout>(collapseLayout));

    auto* collapseHeader = new Widget(collapseCard);
    auto* collapseHeaderLayout = new Layout(Layout::Horizontal, Margins(0), 8);
    collapseHeader->setLayout(std::unique_ptr<Layout>(collapseHeaderLayout));
    auto* collapseTitle = makeLabel("折叠 · Expander / AccordionMenu", 11, theme().textPrimary, collapseHeader);
    collapseTitle->setBold(true);
    collapseHeaderLayout->addWidget(collapseTitle);
    collapseHeaderLayout->addStretch(1);
    auto* collapseHint = makeLabel("点标题带 / 空格 / 回车切换；手风琴默认互斥，可关", 9, theme().textDisabled,
                                  collapseHeader);
    collapseHeaderLayout->addWidget(collapseHint);
    collapseLayout->addWidget(collapseHeader);

    auto* collapseRow = new Widget(collapseCard);
    auto* collapseRowLayout = new Layout(Layout::Horizontal, Margins(0), 14);
    collapseRow->setLayout(std::unique_ptr<Layout>(collapseRowLayout));

    auto* accordion = new AccordionMenu(collapseRow);
    accordion->setTitle("导航");
    accordion->setTitleIcon(IconId::Grid);
    accordion->addSection("常规");
    accordion->setSectionIcon(0, IconId::Settings);
    accordion->addSectionAction(0, "单位  毫米");
    accordion->addSectionAction(0, "精度  0.01");
    accordion->addSection("显示");
    accordion->setSectionIcon(1, IconId::Eye);
    accordion->section(1)->addContentWidget(new Button("栅格  显示"));
    accordion->section(1)->addContentWidget(new Button("捕捉  开启"));
    accordion->addSection("输出");
    accordion->setSectionIcon(2, IconId::External);
    accordion->section(2)->addContentWidget(new Button("格式  PDF"));

    auto* expanderColumn = new Widget(collapseRow);
    auto* expanderLayout = new Layout(Layout::Vertical, Margins(0), 10);
    expanderColumn->setLayout(std::unique_ptr<Layout>(expanderLayout));
    auto* cardExpander = new Expander("图层（展开）", expanderColumn);
    cardExpander->addContentWidget(new Button("墙线"));
    cardExpander->addContentWidget(new Button("标注"));
    auto* frameExpander = new Expander("高级（收起，点我）", expanderColumn);
    frameExpander->setLook(GroupBoxLook::Frame);
    frameExpander->addContentWidget(new Button("缓存  512 MB"));
    frameExpander->setExpanded(false);
    expanderLayout->addWidget(cardExpander);
    expanderLayout->addWidget(frameExpander);
    // 让多余高度落到末尾弹簧上：否则父布局会把剩余高度均分给两个 Expander，
    // 折叠动画写入的 sizeHint 高度被父布局拉回，动画看起来半程就跳到收起态。
    expanderLayout->addStretch(1);

    collapseRowLayout->addWidget(accordion);
    collapseRowLayout->addWidget(expanderColumn, 1);
    collapseLayout->addWidget(collapseRow);
    rootLayout->addWidget(collapseCard);
    registerExample("手风琴与导航", collapseCard);

    // ---- 容器与导航：ContentPanel / SegmentedControl / BreadcrumbBar / StatusBar ----
    auto* navCard = new Panel(root);
    navCard->setBackground(theme().surface);
    navCard->setBorderColor(theme().border);
    auto* navLayout = new Layout(Layout::Vertical, Margins(20, 14, 20, 14), 10);
    navCard->setLayout(std::unique_ptr<Layout>(navLayout));

    auto* navHeader = new Widget(navCard);
    auto* navHeaderLayout = new Layout(Layout::Horizontal, Margins(0), 8);
    navHeader->setLayout(std::unique_ptr<Layout>(navHeaderLayout));
    auto* navTitle = makeLabel("容器与导航 · ContentPanel / SegmentedControl / BreadcrumbBar / StatusBar", 11,
                               theme().textPrimary, navHeader);
    navTitle->setBold(true);
    navHeaderLayout->addWidget(navTitle);
    navHeaderLayout->addStretch(1);
    auto* navHint = makeLabel("面包屑点段跳转、双击进编辑；状态栏左右槽位按 sizeHint 摆位", 9, theme().textDisabled,
                              navHeader);
    navHeaderLayout->addWidget(navHint);
    navLayout->addWidget(navHeader);

    auto* navRow = new Widget(navCard);
    auto* navRowLayout = new Layout(Layout::Horizontal, Margins(0), 14);
    navRow->setLayout(std::unique_ptr<Layout>(navRowLayout));

    // 左列：分段控件 + 面包屑 + 内容面板
    auto* navLeft = new Widget(navRow);
    auto* navLeftLayout = new Layout(Layout::Vertical, Margins(0), 10);
    navLeft->setLayout(std::unique_ptr<Layout>(navLeftLayout));

    auto* seg = new SegmentedControl(navLeft);
    seg->addItem("单页");
    seg->addItem("连续");
    seg->addItem("对开");
    seg->setCurrentIndex(1);
    navLeftLayout->addWidget(seg);

    auto* segEcho = makeLabel("currentIndex = 1（连续）", 9, theme().textSecondary, navLeft);
    navLeftLayout->addWidget(segEcho);
    seg->currentChanged.connect([segEcho](int i) {
        static const char* names[] = {"单页", "连续", "对开"};
        segEcho->setText("currentIndex = " + std::to_string(i) + "（" +
                         (i >= 0 && i < 3 ? names[i] : "未选") + "）");
    });

    auto* crumb = new BreadcrumbBar(navLeft);
    crumb->setPath("D:/QtProject/NakedUI/docs/HANDOFF.md");
    navLeftLayout->addWidget(crumb);

    auto* crumbEcho = makeLabel("点任意一段 → pathActivated；双击 → editRequested", 9, theme().textDisabled, navLeft);
    navLeftLayout->addWidget(crumbEcho);
    crumb->pathActivated.connect([crumbEcho](std::string p) {
        crumbEcho->setText("已激活：" + (p.empty() ? std::string("（根条目）") : p));
    });
    crumb->editRequested.connect([crumbEcho]() { crumbEcho->setText("editRequested：这里可以换成可编辑输入框"); });

    auto* navPanel = new ContentPanel(navLeft);
    navPanel->addContentWidget(new Button("面板内：对齐与边距由 ContentPanel 统一给"));
    navPanel->addContentWidget(new Button("圆角裁剪贴着面板走，子控件不外溢"));
    navLeftLayout->addWidget(navPanel);

    // 右列：状态栏 + flush 内容面板
    auto* navRight = new Widget(navRow);
    auto* navRightLayout = new Layout(Layout::Vertical, Margins(0), 10);
    navRight->setLayout(std::unique_ptr<Layout>(navRightLayout));

    auto* navBar = new StatusBar(navRight);
    navBar->showMessage("已连接 · 8 个对象已选中");
    navBar->addPermanentWidget(new Button("100%"));
    navBar->addPermanentWidget(new Button("毫米"));
    navRightLayout->addWidget(navBar);

    auto* flushPanel = new ContentPanel(navRight);
    flushPanel->setContentPadding(0);
    flushPanel->setContentRadius(0);
    flushPanel->addContentWidget(new Button("contentPadding(0) + contentRadius(0)：铺满、不裁角"));
    navRightLayout->addWidget(flushPanel);

    navRowLayout->addWidget(navLeft, 3);
    navRowLayout->addWidget(navRight, 2);
    navLayout->addWidget(navRow);
    rootLayout->addWidget(navCard);

    // ---- 页脚 ----
    auto* footerRow = new Widget(root);
    footerRow->setLayout(std::unique_ptr<Layout>(new Layout(Layout::Horizontal, Margins(0), 8)));
    auto* footerHint = new Label("鼠标悬停 0.6 秒看提示气泡；菜单可点外部或按 Esc 关闭", footerRow);
    footerHint->setFontSize(9);
    footerHint->setColor(theme().textDisabled);
    footerRow->layout()->addWidget(footerHint);
    footerRow->layout()->addStretch(1);

    // 锚点贴着窗口底部：菜单放不下，placeOverlay 会把它翻到按钮上方
    auto* bottomMenu = new Button("底部菜单（会上翻）", footerRow);
    bottomMenu->setToolTip("锚点贴近窗口底部，菜单会自动翻到上方");
    footerRow->layout()->addWidget(bottomMenu);
    bottomMenu->clicked.connect([openMenu, bottomMenu]() { openMenu(bottomMenu, Placement::Auto); });

    g_fpsLabel = new Label("动画 — FPS", footerRow);
    g_fpsLabel->setFontSize(9);
    g_fpsLabel->setColor(theme().accent);
    footerRow->layout()->addWidget(g_fpsLabel);
    rootLayout->addWidget(footerRow);
    exampleNav->clicked.connect([scroll, sections = std::move(sections)](int id) {
        if (id > 0 && id <= static_cast<int>(sections.size())) {
            scroll->setScrollOffset(0, sections[static_cast<size_t>(id - 1)]->y());
        }
    });
}

// L5 自检：一份高对比的 OverlayStyle，验证"浮层换皮"是否真的落在绘制上。
// 只在环境变量 NAKEDUI_OVERLAY_DEMO=1 时启用（不走参数，避免 Start-Process 引号问题）。
void applyOverlaySkinDemo() {
    OverlayStyle s = g_window->overlayStyle();
    s.cardBg = Color(18, 26, 46);
    // 对话框现在吃独立的 dialogBg / dialogHeaderBg 两级底，换皮时一并改掉
    s.dialogBg = Color(18, 26, 46);
    s.dialogHeaderBg = Color(26, 38, 66);
    s.cardBorder = Color(0, 180, 220);
    s.borderWidth = 3;
    s.text = Color(235, 244, 255);
    s.textMuted = Color(150, 178, 210);

    s.dialogRadius = 14;
    s.tooltipRadius = 10;
    s.toastRadius = 12;

    s.shadow = Color(0, 0, 0, 130);
    s.shadowPad = 6;
    s.shadowDx = 4;
    s.shadowDy = 6;

    s.scrim = Color(2, 6, 14, 190);
    s.titleText = Color(255, 196, 74);
    s.closeHoverBg = Color(60, 30, 20);
    s.closeGlyph = Color(160, 190, 225);
    s.closeGlyphHover = Color(255, 120, 90);
    s.headerLine = Color(0, 140, 180);
    s.footerSeparator = true;
    s.footerLine = Color(0, 140, 180);

    s.toastBorder = Color(0, 200, 240);
    s.toastShadow = Color(0, 0, 0, 120);
    s.toastStripe = 5;
    s.toastStripeInset = 6;
    s.toastInfo = Color(0, 200, 240);
    s.toastSuccess = Color(80, 220, 140);
    s.toastWarning = Color(255, 196, 74);
    s.toastError = Color(255, 110, 90);

    g_window->setOverlayStyle(s);
}

int runApp() {
    Application& app = Application::instance();
    if (!app.init()) return 1;
    app.setAppName("NakedUI Gallery");
    Settings::instance().loadDefault();

    g_window = std::make_unique<Window>("NakedUI · 控件与工作台示例");
    buildUi(g_window.get());
    const Rect screen = app.screenRect(0);
    g_window->resize(screen.isEmpty() ? 1280 : std::min(1760, screen.w * 9 / 10),
                     screen.isEmpty() ? 850 : std::min(1100, screen.h * 9 / 10));
    g_window->centerOnScreen();
    g_window->show();

    // 浮层自检：换一份浮层皮，同时弹一个对话框 + 一条 toast（toast 抬在模态之上）
    if (const char* mode = std::getenv("NAKEDUI_OVERLAY_DEMO")) {
        applyOverlaySkinDemo();
        if (std::string(mode) != "toast") {
            auto* dlg = new Dialog(g_window.get(), "浮层与窗口级样式 · OverlayStyle");
            dlg->setMessage("卡片底、描边、圆角、投影、标题色、分隔线、按钮区上沿都来自 OverlayStyle；\n"
                            "这一份是 Window::setOverlayStyle 一次性盖到整块窗口的浮层上的。");
            dlg->addButton("知道了", ButtonVariant::Primary, {});
            dlg->open(std::string(mode) == "native" ? DialogPresentation::NativeWindow : DialogPresentation::Overlay);
        }
        if (std::string(mode) != "dialog") {
            Toast::show(g_window.get(), "Toast 也吃同一份皮：底/边/圆角/左竖条颜色", ToastKind::Success, 60000);
        }
    }

    const int code = app.exec();
    Settings::instance().sync();
    g_window.reset();
    return code;
}

} // namespace

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) { return runApp(); }




