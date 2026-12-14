#include "nakedui/widgets/dockwidget.h"

#include "dockpaint.h"
#include "nakedui/graphics/canvas.h"
#include "nakedui/core/visual.h"
#include "nakedui/widgets/dockarea.h"
#include "nakedui/widgets/dockcontainer.h"
#include "nakedui/widgets/dockmanager.h"

#include <algorithm>

namespace nui {

DockWidget::DockWidget(const std::string& id, const std::string& title, Widget* parent)
    : Widget(parent), id_(id), title_(title) {
    setCursor(CursorShape::Arrow);
}

DockWidget::~DockWidget() = default;

void DockWidget::setId(const std::string& id) {
    id_ = id;
    update();
}

void DockWidget::setTitle(const std::string& t) {
    if (title_ == t) return;
    title_ = t;
    titleChanged.emit();
    if (area_) area_->titleBar()->update();
    update();
}

void DockWidget::setIcon(int iconId) {
    iconId_ = iconId;
    if (area_) area_->titleBar()->update();
    update();
}

void DockWidget::setContent(Widget* content) {
    if (content_ == content) return;
    if (content_) {
        Widget* doomed = content_;
        content_ = nullptr;
        releaseChild(doomed);
        delete doomed;
    }
    content_ = content;
    if (content_) {
        addChild(content_);
        content_->setGeometry(rect());
    }
    update();
}

DockContainer* DockWidget::container() const {
    if (!area_) return nullptr;
    return area_->container();
}

DockManager* DockWidget::manager() const {
    return area_ ? area_->manager() : owner_;
}

void DockWidget::close() {
    if (closed_) return;
    closed_ = true;
    if (DockManager* m = manager()) {
        m->removeDockWidget(this, false);
    } else if (DockArea* a = area_) {
        a->removeDockWidget(this, false);
    }
    setVisible(false);
    closed.emit();
}

void DockWidget::toggleView(bool visible) {
    if (visible == !closed_) return;
    if (visible) {
        closed_ = false;
        if (DockManager* m = manager()) {
            m->restoreDockWidget(this);
        } else {
            setVisible(true);
        }
    } else {
        close();
    }
}

void DockWidget::setFloating(bool on) {
    if (DockManager* m = manager()) m->setDockWidgetFloating(this, on);
}

bool DockWidget::isFloating() const {
    DockManager* m = manager();
    return m && m->viewMode(this) == DockManager::ViewMode::Floating;
}

void DockWidget::setAutoHidden(bool on) {
    if (DockManager* m = manager()) m->setDockWidgetAutoHidden(this, on);
}

bool DockWidget::isAutoHidden() const {
    DockManager* m = manager();
    return m && m->viewMode(this) == DockManager::ViewMode::AutoHidden;
}

Size DockWidget::sizeHint() const {
    if (content_) {
        const Size s = content_->sizeHint();
        return Size(std::max(s.w, dp(160)), std::max(s.h, dp(80)));
    }
    return Size(dp(220), dp(140));
}

Size DockWidget::minimumSizeHint() const {
    if (content_) {
        const Size s = content_->minimumSize();
        return Size(std::max(s.w, dp(80)), std::max(s.h, dp(40)));
    }
    return Size(dp(80), dp(40));
}

void DockWidget::paint(Canvas& c) {
    const Theme& t = theme();
    const DockStyle& ds = detail::dockStyleOf(*this);
    c.fillRect(rect(), ds.frameBg);
    if (!content_) {
        // 占位：标题 + 一行说明，方便先搭布局
        c.setFont(FontSpec{t.fontFamily, t.fontNormal, false});
        c.drawText(rect(), title_ + "（未设置内容）", ds.emptyText,
                   AlignHCenter | AlignVCenter | TextEllipsis);
    }
}

void DockWidget::resizeEvent(const Size& oldSize) {
    Widget::resizeEvent(oldSize);
    if (content_) content_->setGeometry(rect());
}

bool DockWidget::keyPressEvent(KeyEvent& e) {
    // 面板自己不吃键：交给内容控件；内容也不吃就冒泡给窗口焦点链
    if (content_ && content_->keyPressEvent(e)) {
        e.accept();
        return true;
    }
    return false;
}

}  // namespace nui