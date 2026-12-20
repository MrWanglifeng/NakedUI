#include "file_browser.h"
#include "nakedui/widgets/filedialog.h"
#include "file_commands.h"
#include "file_dialog_state.h"
#include "file_views.h"
#include "../motion_util.h"
#include "nakedui/widgets/splitter.h"

#include "nakedui/concurrency/task_queue.h"
#include "nakedui/core/dispatch.h"
#include "nakedui/core/application.h"
#include "nakedui/core/layout.h"
#include "nakedui/core/window.h"
#include "nakedui/data/file.h"
#include "nakedui/data/settings.h"
#include "nakedui/model/vector_tree_model.h"
#include "nakedui/graphics/canvas.h"
#include "nakedui/widgets/breadcrumb.h"
#include "nakedui/widgets/button.h"
#include "nakedui/widgets/combobox.h"
#include "nakedui/widgets/label.h"
#include "nakedui/widgets/lineedit.h"
#include "nakedui/widgets/menu.h"
#include "nakedui/widgets/treeview.h"
#include "nakedui/widgets/virtuallist.h"
#include "platform/platform.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <utility>

namespace nui {
namespace {

using namespace files;

class NavigationButton final : public Button {
public:
    NavigationButton(IconId icon, Widget* parent) : Button("", parent), icon_(icon) {
        setVariant(ButtonVariant::Ghost);
    }
    void trackPopup(Menu& menu) {
        // The window dismisses the popup before dispatching a press on its anchor.
        auto* host = window();
        const int token = host->addPressListener([this, life = guard()](Point pos) {
            if (life.alive()) closingPopup_ = windowRect().contains(pos);
        });
        menu.closed.connect([host, token] { host->removePressListener(token); });
    }
    bool mousePressEvent(MouseEvent& e) override {
        if (std::exchange(closingPopup_, false)) return true;
        return Button::mousePressEvent(e);
    }
    void paint(Canvas& canvas) override {
        // Keep the native ghost hover/focus feedback, but never paint a disabled button plate.
        if (isEnabled()) Button::paint(canvas);
        const int side = std::min({width(), height(), dp(icon_ == IconId::ChevronDown ? 13 : 17)});
        const auto glyph = iconGeometry(icon_, side, std::max(1.f, side / 10.f));
        if (glyph) canvas.fillPath(glyph, Point((width()-side)/2, (height()-side)/2),
                                   isEnabled() ? theme().textPrimary : theme().textDisabled);
    }
private:
    IconId icon_;
    bool closingPopup_ = false;
};

class BrowserTool final : public Button {
public:
    BrowserTool(Widget* parent, IconId icon, std::string label) : Button("", parent) {
        setVariant(ButtonVariant::Ghost);
        setAction(icon, std::move(label));
    }
    void setAction(IconId icon, std::string label) {
        icon_ = icon;
        label_ = std::move(label);
        update();
    }
    void paint(Canvas& c) override {
        if (isEnabled()) Button::paint(c);
        const auto& t = theme();
        const Color fg = !isEnabled() ? t.textDisabled : isPrimary() ? t.textOnAccent : t.textPrimary;
        FontSpec font;
        font.family = t.fontFamily;
        font.pointSize = t.fontNormal;
        c.setFont(font);
        const int side = dp(15), gap = dp(6);
        const int textWidth = measureTextStandalone(label_, font, scaleFactor()).w;
        const int x = std::max(dp(3), (width() - side - gap - textWidth) / 2);
        auto glyph = iconGeometry(icon_, side, std::max(1.f, side / 11.f));
        if (glyph) c.fillPath(glyph, Point(x, (height()-side)/2), fg);
        const int left = x + side + gap;
        c.drawText(Rect(left, 0, std::max(0, width()-left), height()), label_, fg,
                   AlignLeft | AlignVCenter | TextClip | TextEllipsis);
    }
private:
    IconId icon_;
    std::string label_;
};

class LocationBar final : public BreadcrumbBar {
public:
    using BreadcrumbBar::BreadcrumbBar;
    void enterEvent() override {
        BreadcrumbBar::enterEvent();
        detail::animate01(this, hover_, true, style().hover);
        update();
    }
    void leaveEvent() override {
        BreadcrumbBar::leaveEvent();
        detail::animate01(this, hover_, false, style().hover);
        update();
    }
    int shadowExtent() const override { return dp(10); }
    bool focusGlow(FocusGlowSpec& out) const override {
        if (!isEnabled() || hover_ <= .001f) return false;
        out.rect = rect();
        out.color = theme().accent;
        out.radius = theme().radiusSmall + 2;
        out.strength = .36f * hover_;
        return true;
    }
    void paint(Canvas& c) override {
        const auto& t = theme();
        const int radius = std::max(0, t.radiusSmall + 2);
        c.fillRoundRect(rect(), radius, t.controlBg);
        c.strokeRoundRect(rect().adjusted(0, 0, 1, 1), radius,
                          detail::mix01(t.border, t.accent, .36f * hover_), std::max(1, dp(t.borderWidth)));
        BreadcrumbBar::paint(c);
    }
private:
    float hover_ = 0.f;
};

class SearchField final : public LineEdit {
public:
    explicit SearchField(Widget* parent) : LineEdit(parent) { setLeftInset(22); }
    void paint(Canvas& c) override {
        LineEdit::paint(c);
        const int size = dp(15);
        if (width() < dp(48)) return;
        auto glyph = iconGeometry(IconId::Search, size, std::max(1.f, size / 10.f));
        if (glyph) c.fillPath(glyph, Point(dp(7), (height()-size)/2), theme().textSecondary);
    }
};

class AddressField final : public LineEdit {
public:
    using LineEdit::LineEdit;
    Signal<> lostFocus;
    void focusOutEvent() override {
        LineEdit::focusOutEvent();
        lostFocus.emit();
    }
};

SplitterStyle browserSplitterStyle(const Theme& theme) {
    auto style = resolveSplitter(theme);
    style.handleLogical = 9;
    style.handleIdle = style.handleHover = Color(0, 0, 0, 0);
    style.showGrip = true;
    style.dotSize = 3;
    style.dotGap = 5;
    style.dotCount = 3;
    style.gripIdle = theme.windowFrame;
    style.gripHover = theme.accent;
    // NakedZip uses a split hairline with a capsule around the three grip dots.
    style.decor = makeVisualPaint([](Canvas& c, const Rect& r, const VisualState& state) {
        const auto& t = Application::instance().theme();
        const auto color = state.hovered ? t.textSecondary : t.windowFrame;
        const int x = r.x + r.w/2;
        const int line = std::max(1,c.dp(1));
        const int w = c.dp(3) + 2*c.dp(2);
        const int h = std::min(r.h,c.dp(3) + 2*c.dp(5) + 2*c.dp(6));
        const int y = r.y + (r.h-h)/2;
        c.fillRect(Rect(x-line/2,r.y,line,y-r.y),color);
        c.fillRect(Rect(x-line/2,y+h,line,r.bottom()-y-h),color);
        c.strokeRoundRect(Rect(x-w/2,y,w,h),std::min(w,h)/2,color,line);
    });
    return style;
}

class FileList final : public TreeView {
public:
    FileList(Widget* parent, FileImages& images) : TreeView(parent), images_(images) {
        // 与 TableView 示例一致：滚动条以半透明浮层绘制，不占列宽/表头宽度。
        setBarPlacement(ScrollView::BarPlacement::Overlay);
    }
    Signal<int> renameClick;

    void paintCellIcon(Canvas& canvas, const Rect& bounds, int id, int col, IconId icon, Color fg) override {
        auto* files = dynamic_cast<VectorTreeModel*>(model());
        if (col == 0 && files) {
            auto image = images_.get(files->data(id), icon == IconId::Folder, false);
            if (image) {
                fitImage(canvas, bounds, image);
                return;
            }
        }
        TreeView::paintCellIcon(canvas, bounds, id, col, icon, fg);
    }

    bool mousePressEvent(MouseEvent& e) override {
        renameClick.emit(0);
        renameCandidate_ = 0;
        if (e.button() == MouseButton::Left && viewport().contains(e.pos())) {
            setFocus();
            const int id = idAt(e.pos());
            if (id && !e.modifiers() && isEditable() && isSelected(id) && selectedIds().size() == 1) {
                auto label = cellLabelRect(id, 0).translated(childOffset());
                FontSpec font;
                font.family = theme().fontFamily;
                font.pointSize = theme().fontNormal;
                label.w = std::min(label.w, measureTextStandalone(text(id), font, scaleFactor()).w + dp(3));
                if (label.contains(e.pos())) {
                    renameCandidate_ = id;
                    down_ = e.pos();
                }
            }
        }
        if (TreeView::mousePressEvent(e)) return true;
        if (e.button() == MouseButton::Left && viewport().contains(e.pos()) && !idAt(e.pos())) {
            if (!e.modifiers()) {
                setSelectedIds({});
                setCurrentId(0);
            }
            return true;
        }
        return false;
    }

    bool mouseMoveEvent(MouseEvent& e) override {
        if (renameCandidate_ && (std::abs(e.pos().x - down_.x) > dp(4) || std::abs(e.pos().y - down_.y) > dp(4)))
            renameCandidate_ = 0;
        return TreeView::mouseMoveEvent(e);
    }

    bool mouseReleaseEvent(MouseEvent& e) override {
        const int id = std::exchange(renameCandidate_, 0);
        if (TreeView::mouseReleaseEvent(e)) return true;
        if (id && e.button() == MouseButton::Left && !e.modifiers() && idAt(e.pos()) == id) {
            renameClick.emit(id);
            return true;
        }
        return false;
    }

    bool mouseDoubleClickEvent(MouseEvent& e) override {
        renameCandidate_ = 0;
        renameClick.emit(0);
        if (e.button() != MouseButton::Left || !viewport().contains(e.pos()))
            return TreeView::mouseDoubleClickEvent(e);
        // A filesystem row opens from any column. Header auto-sizing stays with TreeView.
        const int id = idAt(e.pos());
        if (id && !e.modifiers() && isEnabled()) {
            if (!isSelected(id)) selectWithModifiers(id, 0);
            activated.emit(id);
        }
        return true;
    }

    void onScrollChanged() override {
        renameCandidate_ = 0;
        renameClick.emit(0);
        TreeView::onScrollChanged();
    }

    void resizeEvent(const Size& old) override {
        TreeView::resizeEvent(old);
        sizeColumns();
    }
    void setDrives(bool drives) {
        if (drives_ == drives) return;
        drives_ = drives;
        setColumnTitle(1, drives ? "可用空间 / 总容量" : "修改日期");
        if (!drives) setColumnWidth(1, 143);
        setRowHeight(drives ? 44 : 24);
        sizeColumns();
    }
    bool keyPressEvent(KeyEvent& e) override {
        renameClick.emit(0);
        // Let the browser handle properties, navigation and renaming the name column only.
        if ((e.modifiers() & AltModifier) || e.key() == Key_F2) return false;
        return TreeView::keyPressEvent(e);
    }

private:
    void sizeColumns() {
        setColumnHidden(3, drives_ || width() < dp(460));
        setColumnHidden(2, drives_ || width() < dp(376));
        setColumnHidden(1, !drives_ && width() < dp(290));
        if (drives_) setColumnWidth(1, std::max(1, int(width() / scaleFactor() * .65)));
    }
    bool drives_ = false;
    FileImages& images_;
    int renameCandidate_ = 0;
    Point down_;
};

class FileBrowser final : public Widget {
public:
    FileBrowser(Dialog& dialog, FileDialogOptions options)
        : Widget(nullptr), dialog_(dialog), options_(std::move(options)) {
        auto tool = [this](const char* label, const char* hint, auto action) {
            auto* button = new Button(label, this);
            button->setVariant(ButtonVariant::Ghost);
            button->setToolTip(hint);
            button->setAccessibleLabel(hint);
            button->clicked.connect(action);
            return button;
        };
        auto nav = [this](IconId icon, const char* hint, auto action) {
            auto* button = new NavigationButton(icon, this);
            button->setToolTip(hint);
            button->setAccessibleLabel(hint);
            button->clicked.connect(action);
            return button;
        };
        backBtn_ = nav(IconId::ArrowLeft, "后退 (Alt+Left)", [this] { travel(false); });
        forwardBtn_ = nav(IconId::ArrowRight, "前进 (Alt+Right)", [this] { travel(true); });
        historyBtn_ = nav(IconId::ChevronDown, "最近浏览", [this] { showHistory(); });
        upBtn_ = nav(IconId::ArrowUp, "上一级 (Alt+Up)", [this] { up(); });
        locationBtn_ = tool("位置", "选择位置", [this] { choosePlace(); });
        auto commandTool = [this](IconId icon, const char* text, const char* hint, auto action) {
            auto* button = new BrowserTool(this, icon, text);
            button->setToolTip(hint);
            button->setAccessibleLabel(hint);
            button->clicked.connect(action);
            return button;
        };
        refreshBtn_ = commandTool(IconId::Refresh, "刷新", "刷新 (F5)", [this] { command(Refresh); });
        newBtn_ = commandTool(IconId::Plus, "新建文件夹", "新建文件夹 (Ctrl+Shift+N)", [this] { command(NewFolder); });
        // 常用文件操作从右键菜单移到下方操作栏横排，随手可点；右键菜单保留视图/排序/属性等。
        cutBtn_ = commandTool(IconId::Trim, "剪切", "剪切 (Ctrl+X)", [this] { command(Cut); });
        copyBtn_ = commandTool(IconId::Copy, "复制", "复制 (Ctrl+C)", [this] { command(Copy); });
        pasteBtn_ = commandTool(IconId::Paste, "粘贴", "粘贴 (Ctrl+V)", [this] { command(Paste); });
        renameBtn_ = commandTool(IconId::Text, "重命名", "重命名 (F2)", [this] { command(Rename); });
        deleteBtn_ = commandTool(IconId::Trash, "删除", "移到回收站 (Delete)", [this] { command(Recycle); });
        for (Button* b : {cutBtn_, copyBtn_, pasteBtn_, renameBtn_, deleteBtn_}) b->setEnabled(false);
        organize_ = tool("组织 ▾", "组织", [this] { menuAt(organize_); });
        viewBtn_ = commandTool(IconId::Grid, "图标", "切换详细信息和图标视图", [this] { setIconView(!iconView_); });
        previewBtn_ = commandTool(IconId::Eye, "预览", "预览窗格 (Alt+P)", [this] { togglePreview(); });
        clearBtn_ = tool("×", "清除搜索", [this] {
            clearSearch();
            load();
        });
        clearBtn_->setVisible(false);
        path_ = new AddressField(this);
        path_->lostFocus.connect([this] { endAddressEdit(); });
        path_->setAccessibleLabel("地址");
        path_->setPlaceholder("输入目录路径");
        path_->returnPressed.connect([this] {
            auto target = path_->text();
            if (target == "此电脑")
                target = computer;
            else if (target == "网络")
                target = network;
            else
                target = resolvedPath(directory_, target);
            if (!target.empty()) navigate(target);
        });
        path_->setVisible(false);
        breadcrumb_ = new LocationBar(this);
        breadcrumb_->pathActivated.connect([this](std::string value) {
            if (value.empty()) value = remote(directory_) || directory_ == network ? network : computer;
            if (value.size() == 2 && value[1] == ':') value += "/";
            navigate(value);
        });
        breadcrumb_->editRequested.connect([this] { editAddress(); });
        search_ = new SearchField(this);
        search_->setAccessibleLabel("搜索");
        search_->setPlaceholder("搜索");
        search_->returnPressed.connect([this] {
            if (searchTimer_) {
                Application::instance().stopTimer(searchTimer_);
                searchTimer_ = 0;
            }
            load();
        });
        search_->textChanged.connect([this](const std::string&) {
            layoutPanel();
            if (!suppressSearch_) scheduleSearch();
        });

        split_ = new Splitter(Splitter::Orientation::Horizontal, this);
        split_->setStyle(browserSplitterStyle(theme()));
        split_->setChildrenCollapsible(false);
        center_ = new ViewHost(split_);
        list_ = new FileList(center_, images_);
        list_->renameClick.connect([this](int id) { scheduleRename(id); });
        list_->setAccessibleName("文件列表");
        list_->setColumnTitle(0, "名称");
        list_->setColumnTitle(1, "修改日期");
        list_->setColumnTitle(2, "类型");
        list_->setColumnTitle(3, "大小");
        list_->setColumnWidth(1, 143);
        list_->setColumnWidth(2, 88);
        list_->setColumnWidth(3, 82);
        list_->setHeaderVisible(true);
        list_->setSortingEnabled(true);
        list_->setDefaultContextMenuEnabled(false);
        list_->setEditable(true);
        list_->setRubberBandSelectionEnabled(multi());
        list_->setSelectionMode(multi() ? TreeView::SelectionMode::Extended : TreeView::SelectionMode::Single);
        list_->setCellDecorator(0, [this](Canvas& canvas, const Rect& r, int id) {
            if (!model_ || !model_->contains(id)) return;
            auto label = list_->text(id);
            if (searching_) label += "   ·   " + file::parentDir(model_->data(id));
            canvas.drawText(r, label, theme().textPrimary,
                            AlignLeft | AlignVCenter | TextClip | TextEllipsis);
        });
        list_->setCellDecorator(1, [this](Canvas& c, const Rect& r, int id) {
            if (directory_ == computer && model_ && model_->contains(id)) {
                const auto* space = images_.spaceFor(model_->data(id));
                if (space && space->total)
                    paintUsage(c, Rect(r.x, r.y + dp(7), r.w, dp(5)), *space, theme());
                c.drawText(r.adjusted(0,dp(12),0,0), space ? spaceSummary(*space) : "正在读取…",
                           theme().textPrimary, AlignLeft | AlignVCenter | TextClip | TextEllipsis);
                return;
            }
            c.drawText(r, list_->text(id, 1).substr(0, 16), theme().textSecondary,
                       AlignLeft | AlignVCenter | TextClip | TextEllipsis);
        });
        list_->setCellDecorator(3, [this](Canvas& c, const Rect& r, int id) {
            c.drawText(r, formatSize(list_->text(id, 3)), theme().textSecondary,
                       AlignRight | AlignVCenter | TextClip);
        });
        list_->activated.connect([this](int id) { activate(id); });
        list_->contextMenuRequested.connect([this](int id, int, Point pos) { contextMenu(id, pos); });
        list_->editCommitted.connect([this](int id, int col, const std::string& name) {
            if (!col)
                rename(id, name);
            else
                load();
        });
        grid_ = new FileGrid(center_, images_);
        styleViews();
        grid_->opened.connect([this](int id) { activate(id); });
        grid_->contextRequested.connect([this](int id, Point pos) { contextMenu(id, pos); });
        grid_->picked.connect([this](int id, int mods) {
            if (id) list_->selectWithModifiers(id, mods);
            else {
                list_->setSelectedIds({});
                list_->setCurrentId(0);
            }
        });
        grid_->renameClick.connect([this](int id) { scheduleRename(id); });
        grid_->renamed.connect([this](int id, const std::string& name) { rename(id, name); });
        images_.ready.connect([this] {
            if (iconView_)
                grid_->update();
            else
                list_->update();
        });
        places_ = new Navigation(split_);
        places_->chosen.connect([this](const auto& path) { navigate(path); });
        preview_ = new Preview(split_);
        split_->addWidget(places_);
        split_->addWidget(center_);
        split_->addWidget(preview_);
        status_ = new Label("", this);
        status_->setMuted(true);
        nameLabel_ = new Label(folders() ? "文件夹(N)" : "文件名(N)", this);
        nameLabel_->setAlignment(AlignRight);
        name_ = new LineEdit(this);
        name_->setAccessibleLabel(folders() ? "文件夹" : "文件名");
        name_->setText(options_.suggestedName);
        name_->returnPressed.connect([this] { accept(); });
        name_->textChanged.connect([this](const std::string&) {
            if (!updatingName_) edited_ = true;
        });
        filter_ = new ComboBox(this);
        filter_->setAccessibleLabel("文件类型");
        std::vector<std::string> labels;
        for (const auto& f : options_.filters) labels.push_back(f.label);
        if (labels.empty()) labels.push_back("所有文件 (*.*)");
        filter_->setItems(std::move(labels));
        filter_->setCurrentIndex(0);
        if (!options_.rememberKey.empty()) {
            const auto index = Settings::instance().getInt(settingsKey() + "/filter", 0);
            if (index >= 0 && index < filter_->count()) filter_->setCurrentIndex(int(index));
            previewWanted_ = Settings::instance().getBool(settingsKey() + "/preview", false);
        }
        filter_->currentIndexChanged.connect([this](int) { load(); });
        list_->selectionChanged.connect([this] { selectionChanged(); });
        setIconView(!options_.rememberKey.empty() &&
                    Settings::instance().getBool(settingsKey() + "/icons", false));
        auto initial = options_.directory;
        if (initial.empty() && !options_.rememberKey.empty())
            initial = Settings::instance().get(settingsKey() + "/directory");
        if (initial.empty() || (!virtualLocation(initial) && !remote(initial) && !file::isDirectory(initial)))
            initial = file::knownFolder("Home");
        if (initial.empty()) initial = file::knownFolder("Current");
        navigate(initial);
        if (!options_.suggestedName.empty()) {
            name_->setText(options_.suggestedName);
            edited_ = true;
        }
    }

    ~FileBrowser() override {
        if (searchTimer_) {
            Application::instance().stopTimer(searchTimer_);
            searchTimer_ = 0;
        }
        job_.reset();
        navigation_.reset();
        resetting_ = true;
        grid_->sync(nullptr, list_);
        list_->setModel(nullptr);
    }

    Size sizeHint() const override { return Size(dp(884), dp(498)); }
    void resizeEvent(const Size& old) override {
        Widget::resizeEvent(old);
        layoutPanel();
    }
    void notifyStyleChanged() override {
        Widget::notifyStyleChanged();
        if (split_) split_->setStyle(browserSplitterStyle(theme()));
        if (grid_) styleViews();
        layoutPanel();
    }

    void styleViews() {
        auto view = resolveScrollView(theme());
        view.background = theme().windowBackground;
        list_->ScrollView::setStyle(view);
        grid_->setStyle(view);
    }

    void paint(Canvas& c) override {
        if (panel_.isEmpty()) return;
        const auto& t = theme();
        const auto split = split_->geometry();
        // 文件区域通栏铺色，不再画圆角描边与上下分隔线。
        c.fillRect(panel_, t.surfaceAlt);
        c.fillRect(Rect(0, split.y, width(), split.h), t.surface);
        const auto center = center_->geometry().translated(split.x, split.y);
        c.fillRect(center, t.windowBackground);
    }

    void layoutPanel() {
        const int w = width(), h = height(), gap = dp(6);
        if (!name_ || w <= 0 || h <= 0) return;
        grid_->setRowHeight(dp(88));
        const bool tiny = w < dp(435), narrow = w < dp(565);
        const bool tree = w >= dp(505);
        const bool preview = previewWanted_ && w >= dp(680);
        const int row = std::min(dp(theme().controlHeightSmall + 2), std::max(dp(20), h / 6));
        const int navHeight = row + gap;
        const int pad = h >= dp(260) ? dp(5) : dp(2);
        const int toolsY = navHeight + pad;
        int x = 0;
        const auto place = [&](Widget* widget, int width, int y, bool show = true) {
            widget->setVisible(show);
            if (!show) return;
            widget->setGeometry(Rect(x, y, std::max(1, width), row));
            x += width + gap;
        };
        place(backBtn_, row, 0);
        place(forwardBtn_, row, 0, w >= dp(290));
        place(historyBtn_, dp(22), 0, w >= dp(290));
        place(upBtn_, row, 0);
        const int searchW = narrow ? 0 : std::min(w / 4, dp(222));
        const int clearW = search_->text().empty() ? 0 : dp(26);
        const int trail = searchW ? searchW + gap : 0;
        Rect address(x, 0, std::max(1, w - x - trail), row);
        breadcrumb_->setGeometry(address);
        path_->setGeometry(address);
        breadcrumb_->setVisible(!path_->isVisible());
        x = address.right() + gap;
        const bool secondSearch = narrow && !tiny;
        x = narrow ? 0 : x;
        if (!narrow) {
            place(search_, searchW - (clearW ? clearW + gap : 0), 0);
            place(clearBtn_, clearW, 0, clearW);
        }
        x = pad;
        place(locationBtn_, dp(46), toolsY, !tree);
        place(organize_, dp(63), toolsY);
        place(newBtn_, dp(108), toolsY, !tiny);
        const int viewW = dp(72), refreshW = dp(72);
        const bool showRefresh = w >= dp(290);
        const bool showPreview = w >= dp(680);
        const bool showView = w >= dp(206);
        int rightGroupW = 0, rightItems = 0;
        const auto addRight = [&](bool show, int width) {
            if (!show) return;
            rightGroupW += (rightItems++ ? gap : 0) + width;
        };
        addRight(showRefresh, refreshW);
        addRight(showView, viewW);
        addRight(showPreview, viewW);
        if (narrow) {
            const int searchLeft = w - x - rightGroupW - (rightGroupW ? gap : 0) - pad;
            const int searchFieldW = searchLeft - (clearW ? clearW + gap : 0);
            const bool fitSearch = secondSearch && searchFieldW >= dp(70);
            place(search_, searchFieldW, toolsY, fitSearch);
            place(clearBtn_, clearW, toolsY, fitSearch && clearW);
        }
        previewBtn_->setEnabled(showPreview);
        previewBtn_->setVariant(preview ? ButtonVariant::Primary : ButtonVariant::Ghost);
        x = w - pad - rightGroupW;
        place(refreshBtn_, refreshW, toolsY, showRefresh);
        place(viewBtn_, viewW, toolsY, showView);
        place(previewBtn_, viewW, toolsY, showPreview);
        const int labelW = dp(72);
        const bool wrap = tiny && !folders() && h >= dp(246);
        int bottom = h - row;
        if (wrap) bottom -= navHeight;
        x = 0;
        place(nameLabel_, labelW, bottom, w >= dp(300));
        const int filterW = folders() || wrap ? 0 : std::min(dp(245), w / 3);
        place(name_, w - x - (filterW ? filterW + gap : 0), bottom);
        if (wrap) x = 0;
        place(filter_, wrap ? w : filterW, wrap ? bottom + navHeight : bottom, !folders());
        const int midTop = toolsY + row + pad + dp(1);
        const int statusH = h >= dp(205) ? dp(26) : 0;
        panel_ = Rect(0, navHeight, w, std::max(1, bottom - navHeight - gap - pad));
        status_->setVisible(statusH > 0);
        status_->setGeometry(Rect(dp(10), panel_.bottom()-statusH, w-dp(20), statusH));
        // 底部操作栏：剪切/复制/粘贴/重命名/删除横排，内容区在它上方结束。
        const int actionGap = dp(4);
        const int actionH = std::max(dp(22), row);
        const int actionY = std::max(midTop, panel_.bottom() - statusH - actionH - (statusH > 0 ? actionGap : 0));
        Widget* actions[] = {cutBtn_, copyBtn_, pasteBtn_, renameBtn_, deleteBtn_};
        const int actionCount = 5;
        const int natW[] = {dp(62), dp(62), dp(62), dp(76), dp(76)};
        int natTotal = 0;
        for (int i = 0; i < actionCount; ++i) natTotal += natW[i] + (i ? gap : 0);
        const int availW = std::max(1, w - pad * 2 - gap * (actionCount - 1));
        const bool useNatural = natTotal <= w - pad * 2;
        const int equalW = std::max(dp(24), availW / actionCount);
        int ax = pad;
        for (int i = 0; i < actionCount; ++i) {
            const int bw = useNatural ? natW[i] : equalW;
            actions[i]->setVisible(w >= dp(260));
            actions[i]->setGeometry(Rect(ax, actionY, std::max(1, bw), actionH));
            ax += bw + gap;
        }
        const int splitBottom = std::max(midTop, actionY - actionGap);
        const auto oldSizes = split_->sizes();
        if (showTree_ && oldSizes.size() == 3 && oldSizes[0] > 0) navWidth_ = oldSizes[0];
        if (showPreview_ && oldSizes.size() == 3 && oldSizes[2] > 0) previewWidth_ = oldSizes[2];
        split_->setGeometry(Rect(0, midTop, w, std::max(1, splitBottom - midTop)));
        places_->setVisible(tree);
        places_->setMinimumSize(Size(tree ? dp(95) : 0, 0));
        center_->setMinimumSize(Size(std::min(w / 2, dp(230)), 0));
        preview_->setMinimumSize(Size(preview ? dp(124) : 0, 0));
        const bool changed = showPreview_ != preview;
        preview_->setVisible(preview);
        if (changed || showTree_ != tree || !laidOut_) {
            const int left = tree ? std::min(w / 4, navWidth_ ? navWidth_ : dp(178)) : 0;
            const int right = preview ? std::min(w / 3, previewWidth_ ? previewWidth_ : dp(218)) : 0;
            split_->setSizes({left, w - left - right, right});
            showPreview_ = preview;
            showTree_ = tree;
            laidOut_ = true;
            if (changed) updatePreview();
        }
    }

    Signal<std::vector<std::string>> accepted;

    bool canAccept() const {
        return !directory_.empty() && (!(folders() || saving()) || !virtualLocation(directory_));
    }

    void accept() {
        if (directory_.empty()) return;
        if (saving()) {
            save();
            return;
        }
        std::vector<std::string> paths;
        if (edited_) {
            for (const auto& name : parseNames(name_->text(), multi())) {
                auto path = resolvedPath(directory_, name);
                if (path.empty()) {
                    status_->setText("请输入完整路径");
                    return;
                }
                paths.push_back(path);
            }
            if (paths.empty()) {
                status_->setText("请输入有效名称");
                return;
            }
        } else {
            if (loading_ && !searching_) return;
            for (int id : list_->selectedIds()) {
                if (folders() == isFolder(id)) paths.push_back(model_->data(id));
            }
            if (paths.empty()) {
                int id = list_->currentId();
                if (id && isFolder(id)) {
                    activate(id);
                    return;
                }
                if (folders() && !virtualLocation(directory_)) paths.push_back(directory_);
            }
        }
        if (paths.empty()) {
            status_->setText("请选择文件");
            return;
        }
        if (paths.size() == 1 && (virtualLocation(paths[0]) || (!folders() && file::isDirectory(paths[0])))) {
            navigate(paths[0]);
            return;
        }
        for (const auto& path : paths) {
            if (virtualLocation(path) || !(folders() ? file::isDirectory(path) : file::isFile(path))) {
                status_->setText("无法找到或访问 " + path);
                return;
            }
        }
        finish(std::move(paths));
    }

    bool keyPressEvent(KeyEvent& e) override {
        const bool alt = e.modifiers() & AltModifier, ctrl = e.modifiers() & ControlModifier;
        const bool shift = e.modifiers() & ShiftModifier;
        const int key = e.key();
        if (key == Key_Escape && path_->isVisible()) {
            path_->setVisible(false);
            breadcrumb_->setVisible(true);
            list_->setFocus();
        } else if (alt && key == Key_Left)
            travel(false);
        else if (alt && key == Key_Right)
            travel(true);
        else if (alt && key == Key_Up)
            up();
        else if (alt && key == 'P')
            togglePreview();
        else if ((ctrl && key == 'L') || (alt && key == 'D'))
            editAddress();
        else if (ctrl && key == 'F' && search_->isVisible()) {
            search_->setFocus();
            search_->selectAll();
        } else if (key == 0x74)
            command(Refresh);
        else if (ctrl && shift && key == 'N')
            command(NewFolder);
        else if (dynamic_cast<LineEdit*>(window()->focusWidget()))
            return false;
        else if (alt && key == Key_Return)
            command(Properties);
        else if (key == Key_F2)
            command(Rename);
        else if (key == Key_Delete)
            command(Recycle);
        else if (ctrl && key == 'C')
            command(shift ? CopyPath : Copy);
        else if (ctrl && key == 'X')
            command(Cut);
        else if (ctrl && key == 'V')
            command(Paste);
        else if (ctrl && key == 'A' && multi()) {
            std::vector<int> ids;
            for (int i = 0; i < list_->visibleRowCount(); ++i) ids.push_back(list_->idAtRow(i));
            list_->setSelectedIds(ids);
        } else
            return false;
        e.accept();
        return true;
    }

private:
    bool saving() const { return options_.mode == FileDialogMode::SaveFile; }
    bool folders() const { return options_.mode == FileDialogMode::SelectDirectory; }
    bool multi() const { return options_.mode == FileDialogMode::OpenFiles; }
    bool isFolder(int id) const { return model_ && model_->nodeIcon(id) == IconId::Folder; }
    std::string settingsKey() const { return "fileDialog/" + options_.rememberKey; }

    void setIconView(bool on) {
        pendingRename_.reset();
        iconView_ = on;
        list_->setVisible(!on);
        grid_->setVisible(on);
        viewBtn_->setAction(on ? IconId::Menu : IconId::Grid, on ? "详情" : "图标");
        if (on)
            grid_->sync(model_.get(), list_);
        else
            grid_->sync(nullptr, list_);
    }

    std::vector<std::string> selectedPaths() const {
        std::vector<std::string> paths;
        if (model_)
            for (int id : list_->selectedIds()) paths.push_back(model_->data(id));
        return paths;
    }

    void updatePreview() { preview_->showSelection(selectedPaths()); }

    void togglePreview() {
        previewWanted_ = !previewWanted_;
        layoutPanel();
    }

    void writeName(const std::string& value) {
        updatingName_ = true;
        name_->setText(value);
        updatingName_ = false;
        edited_ = false;
    }

    void selectionChanged() {
        pendingRename_.reset();
        if (resetting_) return;
        if (iconView_) grid_->refreshRows(grid_->firstVisibleRow(), grid_->lastVisibleRow() - 1);
        auto ids = list_->selectedIds();
        std::string text;
        for (int id : ids) {
            if (isFolder(id) != folders()) continue;
            auto value = model_->data(id);
            if (virtualLocation(value)) continue;
            if (!searching_ && !file::fileName(value).empty()) value = file::fileName(value);
            if (ids.size() > 1)
                text += (text.empty() ? "\"" : " \"") + value + "\"";
            else
                text = value;
        }
        if (!saving() || !text.empty())
            writeName(text);
        else if (!ids.empty())
            edited_ = false;
        if (folders()) {
            const bool usable =
                ids.empty() ? !virtualLocation(directory_) : !virtualLocation(model_->data(ids.front()));
            dialog_.setButtonEnabled(1, usable);
        }
        updatePreview();
        updateActions();
    }

    void updateActions() {
        if (!cutBtn_ || !copyBtn_ || !pasteBtn_ || !renameBtn_ || !deleteBtn_) return;
        const auto ids = list_->selectedIds();
        int realCount = 0;
        for (int id : ids) {
            if (!model_ || !model_->contains(id)) continue;
            if (!virtualLocation(model_->data(id))) ++realCount;
        }
        const bool writable = !directory_.empty() && !virtualLocation(directory_);
        cutBtn_->setEnabled(writable && realCount > 0);
        copyBtn_->setEnabled(writable && realCount > 0);
        pasteBtn_->setEnabled(writable);
        renameBtn_->setEnabled(writable && realCount == 1);
        deleteBtn_->setEnabled(writable && realCount > 0);
    }

    static std::string displayPath(const std::string& path) {
        return path == computer ? "此电脑" : path == network ? "网络" : path;
    }

    void endAddressEdit() {
        path_->setText(displayPath(directory_));
        path_->setVisible(false);
        breadcrumb_->setVisible(true);
    }

    void editAddress() {
        breadcrumb_->setVisible(false);
        path_->setVisible(true);
        path_->setFocus();
        path_->selectAll();
    }

    void up() {
        const auto parent = parentLocation(directory_);
        if (!parent.empty()) navigate(parent);
    }

    void showHistory() {
        std::vector<MenuItem> items;
        for (const auto& path : recent_) {
            MenuItem item;
            item.id = static_cast<int>(items.size());
            item.label = displayPath(path);
            item.checked = path == directory_;
            item.icon = IconId::Folder;
            items.push_back(std::move(item));
        }
        if (items.empty()) return;
        if (auto* menu = Menu::popup(historyBtn_, std::move(items))) {
            historyBtn_->trackPopup(*menu);
            menu->setAccessibleLabel("最近浏览");
            menu->triggered.connect(guard(), [this, paths = recent_](int index) {
                if (index < 0 || index >= static_cast<int>(paths.size()) || paths[index] == directory_) return;
                navigate(paths[index]);
            });
        }
    }

    void travel(bool forward) {
        const auto& from = forward ? forward_ : history_;
        if (!from.empty()) navigate(from.back(), forward ? 1 : -1);
    }

    void navigate(std::string target, int direction = 0) {
        if (target.empty()) return;
        navigation_.reset();
        navigation_ = Guard::make();
        if (target != network && target != computer) {
            std::replace(target.begin(), target.end(), '/', '\\');
            if (!remote(target)) target = file::absolute(target);
            if (remote(target) && !virtualLocation(target)) {
                status_->setText("正在连接…");
                const bool allowFile = directory_.empty() && !folders() && options_.suggestedName.empty();
                directoryQueue(true).postUnique(navigationKey_,
                    [this, job = navigation_, life = guard(), target, direction, allowFile, save = saving()] {
                        if (!job.alive() || !life.alive()) return;
                        auto location = target;
                        std::string leaf;
                        bool ok = file::isDirectory(target);
                        if (!ok && allowFile && !virtualLocation(file::parentDir(target)) &&
                            (save || file::isFile(target))) {
                            location = file::parentDir(target);
                            leaf = file::fileName(target);
                            ok = !leaf.empty() && file::isDirectory(location);
                        }
                        post([this, job, life, location, leaf, direction, ok] {
                            if (!job.alive() || !life.alive()) return;
                            if (!ok) {
                                status_->setText("网络位置不可用");
                                return;
                            }
                            enter(location, direction);
                            if (!leaf.empty()) name_->setText(leaf);
                        });
                    });
                return;
            }
            if (!virtualLocation(target) && !file::isDirectory(target)) {
                status_->setText("无法打开目录");
                return;
            }
        }
        enter(target, direction);
    }

    void enter(const std::string& target, int direction) {
        const bool changed = target != directory_;
        if (changed && !directory_.empty()) {
            if (direction) {
                auto& from = direction > 0 ? forward_ : history_;
                if (!from.empty()) from.pop_back();
            } else
                forward_.clear();
            (direction < 0 ? forward_ : history_).push_back(directory_);
        }
        directory_ = target;
        list_->setDrives(target == computer);
        std::erase(recent_, target);
        recent_.insert(recent_.begin(), target);
        if (recent_.size() > 20) recent_.pop_back();
        backBtn_->setEnabled(!history_.empty());
        forwardBtn_->setEnabled(!forward_.empty());
        upBtn_->setEnabled(!parentLocation(target).empty());
        endAddressEdit();
        breadcrumb_->setRootEntryText(remote(target) || target == network ? "网络" : "此电脑");
        breadcrumb_->setPath(target == computer || target == network ? "" : target);
        places_->highlight(target);
        clearSearch();
        newBtn_->setEnabled(!virtualLocation(directory_));
        list_->setEditable(!virtualLocation(directory_));
        if (changed && !saving()) writeName("");
        dialog_.setButtonEnabled(1, canAccept());
        updateActions();
        load(false);
    }

    std::vector<std::string> extensions() const {
        const int index = filter_->currentIndex();
        if (index < 0 || index >= int(options_.filters.size())) return {};
        auto values = options_.filters[index].extensions;
        for (auto& value : values) value = extensionToken(std::move(value));
        return values;
    }

    void scheduleSearch() {
        if (searchTimer_) Application::instance().stopTimer(searchTimer_);
        searchTimer_ = 0;
        const std::string query = search_->text();
        searchTimer_ = Application::instance().startTimer(160, [this, life = guard(), query] {
            searchTimer_ = 0;
            if (!life.alive() || suppressSearch_) return;
            if (search_->text() != query) return;
            load();
        });
    }

    void clearSearch() {
        if (searchTimer_) {
            Application::instance().stopTimer(searchTimer_);
            searchTimer_ = 0;
        }
        suppressSearch_ = true;
        search_->setText("");
        suppressSearch_ = false;
        layoutPanel();
    }

    void load(bool preserve = true) {
        if (directory_.empty()) return;
        pendingRename_.reset();
        job_.reset();
        job_ = Guard::make();
        const auto query = fold(search_->text());
        const bool incremental = !query.empty() && !virtualLocation(directory_);
        auto previous = preserve ? selectedPaths() : std::vector<std::string>{};
        searching_ = incremental;
        status_->setText(incremental ? "正在搜索…" : "正在读取…");
        loading_ = true;
        images_.reset();
        resetEntries();
        updateActions();
        preview_->showSelection({});
        list_->setEnabled(incremental);
        grid_->setEnabled(incremental);
        directoryQueue(remote(directory_) || directory_ == network)
            .postUnique(loadKey_, [this, life = guard(), job = job_, directory = directory_,
                                   filters = extensions(), query, incremental, onlyFolders = folders(),
                                   previous = std::move(previous)] {
                if (!life.alive() || !job.alive()) return;
                auto publish = [this, life, job](const std::vector<Entry>& rows, size_t start) {
                    std::vector<Entry> batch(rows.begin() + start, rows.end());
                    post([this, life, job, batch = std::move(batch)] {
                        if (!life.alive() || !job.alive()) return;
                        appendEntries(*model_, batch);
                        if (iconView_) grid_->sync(model_.get(), list_);
                        status_->setText("正在搜索… " + std::to_string(model_->nodeCount()) + " 项");
                    });
                };
                std::error_code error;
                auto entries = enumerate(directory, query, filters, onlyFolders, job, publish, error);
                if (!job.alive() || !life.alive()) return;
                post([this, life, job, entries = std::move(entries), previous = std::move(previous), error,
                      incremental] {
                    if (!life.alive() || !job.alive()) return;
                    loading_ = false;
                    list_->setEnabled(true);
                    grid_->setEnabled(true);
                    if (!incremental) populate(entries, previous);
                    else if (list_->selectedIds().empty()) restoreSelection(previous);
                    status_->setText(!error && entries.empty() && (directory_ == network || remote(directory_))
                                         ? "未找到项目，请检查网络或输入共享路径"
                                     : error ? "目录读取失败或结果不完整"
                                     : incremental && entries.size() >= 3000
                                         ? "显示前 3000 项，请缩小搜索范围"
                                         : std::to_string(entries.size()) + " 项");
                });
            });
    }

    void installModel(std::unique_ptr<VectorTreeModel> next) {
        resetting_ = true;
        grid_->sync(nullptr, list_);
        list_->setModel(next.get());
        model_ = std::move(next);
        resetting_ = false;
        if (iconView_) grid_->sync(model_.get(), list_);
    }

    void resetEntries() {
        auto model = std::make_unique<VectorTreeModel>();
        model->setColumnCount(4);
        installModel(std::move(model));
    }

    int appendEntries(VectorTreeModel& model, const std::vector<Entry>& entries) {
        int editId = 0;
        for (const auto& entry : entries) {
            const int id = model.addNode(0, entry.name);
            model.setText(id, entry.modified, 1);
            auto ext = file::extension(entry.path);
            if (ext.starts_with('.')) ext.erase(0, 1);
            for (char& ch : ext)
                if (ch >= 'a' && ch <= 'z') ch -= ('a' - 'A');
            model.setText(id, entry.directory ? "文件夹" : ext.empty() ? "文件" : ext + " 文件", 2);
            // Fixed-width model values sort numerically. The cell decorator renders KB.
            if (!entry.size.empty()) model.setText(id, std::string(20 - entry.size.size(), '0') + entry.size, 3);
            model.setIcon(id, entry.directory ? IconId::Folder : IconId::File);
            model.setData(id, entry.path);
            if (entry.path == editPath_) editId = id;
        }
        return editId;
    }

    void populate(const std::vector<Entry>& entries, const std::vector<std::string>& previous) {
        auto model = std::make_unique<VectorTreeModel>();
        model->setColumnCount(4);
        const int editId = appendEntries(*model, entries);
        installModel(std::move(model));
        if (editId) {
            list_->selectWithModifiers(editId, 0);
            list_->scrollToId(editId);
            beginRename(editId);
        } else {
            restoreSelection(previous);
        }
        editPath_.clear();
        updateActions();
    }

    void restoreSelection(const std::vector<std::string>& previous) {
        if (!previous.empty() && !edited_) {
            std::set<std::string> wanted(previous.begin(), previous.end());
            std::vector<int> ids;
            for (int row = 0; row < list_->visibleRowCount(); ++row) {
                int id = list_->idAtRow(row);
                if (wanted.contains(model_->data(id))) ids.push_back(id);
            }
            if (!ids.empty()) list_->setCurrentId(ids.front());
            list_->setSelectedIds(ids);
            if (ids.empty() && !saving()) writeName("");
        }
    }

    void activate(int id) {
        pendingRename_.reset();
        if (!model_ || !model_->contains(id)) return;
        const auto path = model_->data(id);
        if (isFolder(id))
            navigate(path);
        else if (saving()) {
            writeName(searching_ ? path : file::fileName(path));
            save();
        } else if (multi() && list_->isSelected(id))
            accept();
        else if (!folders() && file::isFile(path))
            finish({path});
    }

    void save() {
        if (virtualLocation(directory_)) return;
        const int current = list_->currentId();
        if (!edited_ && current && isFolder(current)) {
            activate(current);
            return;
        }
        if (name_->text().empty()) {
            status_->setText("请输入文件名");
            return;
        }
        fs::path path = nativePath(directory_) / nativePath(name_->text());
        if (file::isDirectory(utf8Path(path))) {
            navigate(utf8Path(path));
            return;
        }
        if (path.filename().empty() || utf8Path(path.filename()).find_first_of("<>:\"|?*") != std::string::npos) {
            status_->setText("文件名包含无效字符");
            return;
        }
        const auto values = extensions();
        const auto ext =
            std::ranges::find_if(values, [](const std::string& value) { return value.starts_with('.'); });
        if (!path.has_extension() && ext != values.end()) path += nativePath(*ext);
        const std::string target = file::absolute(utf8Path(path));
        if (!file::isDirectory(file::parentDir(target)) || file::isDirectory(target)) {
            status_->setText("保存路径无效");
        } else if (file::exists(target)) {
            auto* confirmation =
                showConfirmDialog(dialog_.window(), "覆盖文件", "是否覆盖 " + file::fileName(target) + "？", {});
            confirmation->finished.connect(guard(), [this, target](int result) {
                if (result == 1)
                    post([this, life = guard(), target] {
                        if (life.alive()) finish({target});
                    });
            });
        } else {
            finish({target});
        }
    }

    void finish(std::vector<std::string> paths) {
        if (!options_.rememberKey.empty()) {
            auto& settings = Settings::instance();
            settings.set(settingsKey() + "/directory", directory_);
            settings.setInt(settingsKey() + "/filter", filter_->currentIndex());
            settings.setBool(settingsKey() + "/icons", iconView_);
            settings.setBool(settingsKey() + "/preview", previewWanted_);
        }
        accepted.emit(std::move(paths));
    }

    void newFolder() {
        const fs::path dir = nativePath(directory_);
        for (int attempt = 1; attempt < 1000; ++attempt) {
            std::string name = "新建文件夹";
            if (attempt > 1) name += " (" + std::to_string(attempt) + ")";
            const auto path = dir / nativePath(name);
            std::error_code error;
            if (fs::create_directory(path, error)) {
                clearSearch();
                editPath_ = utf8Path(path);
                load();
                return;
            }
            if (error && error != std::errc::file_exists) break;
        }
        status_->setText("无法新建文件夹");
    }

    void scheduleRename(int id) {
        pendingRename_.reset();
        if (!id || !list_->isEditable() || list_->selectedIds().size() != 1 || !list_->isSelected(id)) return;
        pendingRename_ = Guard::make();
        Application::instance().startTimer(detail::fileDoubleClickIntervalMs(),
            [this, life = guard(), pending = pendingRename_, id] {
                if (!life.alive() || !pending.alive() || window()->topOverlay() != &dialog_) return;
                auto* focus = window()->focusWidget();
                if (focus != list_ && !dynamic_cast<FileTile*>(focus)) return;
                if (list_->isSelected(id) && list_->selectedIds().size() == 1) beginRename(id);
            });
    }

    void beginRename(int id) {
        pendingRename_.reset();
        if (!list_->isEditable() || !model_ || !model_->contains(id)) return;
        if (iconView_) {
            grid_->editName(id);
        } else if (list_->editItem(id, 0)) {
            if (auto* edit = dynamic_cast<LineEdit*>(window()->focusWidget()))
                selectBaseName(*edit, isFolder(id));
        }
    }

    void rename(int id, const std::string& name) {
        if (!model_ || !model_->contains(id) || name.empty()) return;
        const fs::path old = nativePath(model_->data(id));
        const fs::path leaf = nativePath(name);
        if (old.empty() || leaf != leaf.filename() || leaf == "." || leaf == ".." || old.filename() == leaf)
            return;
        const auto destination = old.parent_path() / leaf;
        std::error_code error;
        if (fs::exists(destination, error) || error) {
            status_->setText("名称已存在或无法访问");
            return;
        }
        if (!detail::platformRenamePath(utf8Path(old), utf8Path(destination)))
            status_->setText("无法重命名");
        else {
            model_->setData(id, utf8Path(destination));
            load();
        }
    }

    void contextMenu(int id, Point pos) {
        pendingRename_.reset();
        if (!id) {
            list_->setSelectedIds({});
            list_->setCurrentId(0);
        } else if (!list_->isSelected(id)) {
            list_->setCurrentId(id);
            list_->setSelectedIds({id});
        }
        const Point point = pos - window()->mapToGlobal(Point());
        menuAt(iconView_ ? static_cast<Widget*>(grid_) : list_, Rect(point.x, point.y, 1, 1));
    }

    void menuAt(Widget* anchor, Rect where = {}) {
        auto count = list_->selectedIds().size();
        sort_ = std::max(0, list_->sortColumn());
        ascending_ = list_->sortAscending();
        auto items = fileMenu(count != 0, count == 1, !directory_.empty() && !virtualLocation(directory_),
                              iconView_, sort_, ascending_);
        auto* menu = where.isEmpty() ? Menu::popup(anchor, std::move(items))
                                     : Menu::popupAt(anchor, where, std::move(items));
        if (menu)
            menu->triggered.connect(guard(), [this](int id) {
                post([this, life = guard(), id] {
                    if (life.alive()) command(id);
                });
            });
    }

    void choosePlace() {
        auto paths = places_->shortcuts;
        paths.push_back({"此电脑", computer});
        for (const auto& drive : detail::platformDriveRoots()) paths.push_back({drive, drive});
        paths.push_back({"网络", network});
        std::vector<MenuItem> items;
        for (const auto& entry : paths) {
            MenuItem item;
            item.label = entry.label;
            item.id = int(items.size());
            items.push_back(item);
        }
        if (auto* menu = Menu::popup(locationBtn_, std::move(items)))
            menu->triggered.connect(guard(), [this, paths](int index) {
                if (index >= 0 && index < int(paths.size())) navigate(paths[index].path);
            });
    }

    void command(int action) {
        const auto ids = list_->selectedIds();
        const bool writable = !directory_.empty() && !virtualLocation(directory_);
        if (action == Refresh) {
            places_->reload();
            load();
        } else if (action == NewFolder && writable)
            newFolder();
        else if (action == Details || action == Icons)
            setIconView(action == Icons);
        else if (action >= SortName && action <= Descending) {
            if (action == Ascending || action == Descending)
                ascending_ = action == Ascending;
            else
                sort_ = action - SortName;
            list_->sortByColumn(sort_, ascending_);
            if (iconView_) grid_->sync(model_.get(), list_);
        } else if (action == Paste && writable) {
            auto clip = detail::readFileClipboard(window()->nativeHandle());
            if (clip.paths.empty()) {
                status_->setText("剪贴板中没有可粘贴的文件");
                return;
            }
            pasteFiles(this, directory_, std::move(clip), [this] {
                load();
                places_->reload();
            });
        } else if (!ids.empty()) {
            if (action == Open) {
                if (ids.size() == 1)
                    activate(ids.front());
                else
                    accept();
            } else if (action == CopyPath) {
                std::string value;
                for (const auto& path : selectedPaths()) {
                    if (virtualLocation(path)) continue;
                    if (!value.empty()) value += "\r\n";
                    value += "\"" + path + "\"";
                }
                if (!value.empty()) detail::platformClipboardSetText(value);
            } else if (action == Properties && ids.size() == 1) {
                auto path = model_->data(ids[0]);
                if (!virtualLocation(path)) properties(window(), path);
            } else if (writable && action == Rename && ids.size() == 1) {
                beginRename(ids.front());
            } else if (writable && action == Recycle)
                recycleSelection();
            else if (writable && (action == Cut || action == Copy)) {
                if (!detail::putFileClipboard(window()->nativeHandle(), {selectedPaths(), action == Cut}))
                    status_->setText("无法写入剪贴板");
                else
                    status_->setText(action == Cut ? "已剪切，粘贴后移动" : "已复制");
            }
        }
    }

    void recycleSelection() {
        if (!model_) return;
        std::vector<std::string> paths;
        for (int id : list_->selectedIds()) {
            auto path = model_->data(id);
            if (!path.empty()) paths.push_back(std::move(path));
        }
        if (paths.empty()) return;
        const auto message = "将选中的 " + std::to_string(paths.size()) + " 项移到回收站？";
        auto* confirmation = showConfirmDialog(dialog_.window(), "移到回收站", message, {}, "移到回收站");
        confirmation->finished.connect(guard(), [this, paths = std::move(paths)](int result) {
            if (result != 1) return;
            post([this, life = guard(), paths] {
                if (!life.alive()) return;
                std::string failed;
                for (const auto& path : paths) {
                    if (!detail::platformRecyclePath(path)) failed += path + "\n";
                }
                load();
                if (!failed.empty()) showMessageDialog(dialog_.window(), {"无法移到回收站", failed, "关闭"});
            });
        });
    }

    Dialog& dialog_;
    FileDialogOptions options_;
    std::string directory_;
    std::string editPath_;
    std::vector<std::string> history_, recent_;
    Guard job_;
    std::unique_ptr<VectorTreeModel> model_;
    BreadcrumbBar* breadcrumb_ = nullptr;
    AddressField* path_ = nullptr;
    LineEdit* search_ = nullptr;
    int searchTimer_ = 0;
    bool suppressSearch_ = false;
    LineEdit* name_ = nullptr;
    FileList* list_ = nullptr;
    Guard pendingRename_;
    FileGrid* grid_ = nullptr;
    bool iconView_ = false;
    bool loading_ = false;
    bool searching_ = false;
    ComboBox* filter_ = nullptr;
    Label* status_ = nullptr;
    Label* nameLabel_ = nullptr;
    Button* backBtn_ = nullptr;
    Button* forwardBtn_ = nullptr;
    NavigationButton* historyBtn_ = nullptr;
    Button* upBtn_ = nullptr;
    Button* newBtn_ = nullptr;
    BrowserTool* viewBtn_ = nullptr;
    Button* refreshBtn_ = nullptr;
    Button* cutBtn_ = nullptr;
    Button* copyBtn_ = nullptr;
    Button* pasteBtn_ = nullptr;
    Button* renameBtn_ = nullptr;
    Button* deleteBtn_ = nullptr;
    Button* locationBtn_ = nullptr;
    Button* clearBtn_ = nullptr;
    Button* previewBtn_ = nullptr;
    Button* organize_ = nullptr;
    Rect panel_;
    Splitter* split_ = nullptr;
    ViewHost* center_ = nullptr;
    Navigation* places_ = nullptr;
    Preview* preview_ = nullptr;
    FileImages images_;
    Guard navigation_;
    const uint64_t navigationKey_ = nextTaskKey(), loadKey_ = nextTaskKey();
    std::vector<std::string> forward_;
    bool previewWanted_ = false, showTree_ = false, showPreview_ = false, laidOut_ = false;
    bool resetting_ = false, updatingName_ = false, edited_ = false, ascending_ = true;
    int navWidth_ = 0, previewWidth_ = 0, sort_ = 0;
};

} // namespace

void files::installBrowser(Dialog& dialog, FileDialogOptions options,
                           std::function<void(std::vector<std::string>)> accept) {
    const bool saving = options.mode == FileDialogMode::SaveFile;
    const bool directory = options.mode == FileDialogMode::SelectDirectory;
    auto* browser = new FileBrowser(dialog, std::move(options));
    dialog.setContent(browser);
    dialog.setWindowResizable(true);
    dialog.setReverseButtonOrder(true);
    dialog.addButton("取消", ButtonVariant::Secondary);
    dialog.addButton(
        saving      ? "保存"
        : directory ? "选择文件夹"
                    : "打开",
        ButtonVariant::Primary, [browser] { browser->accept(); }, false);
    dialog.setButtonEnabled(1, browser->canAccept());
    browser->accepted.connect(std::move(accept));
}

} // namespace nui
