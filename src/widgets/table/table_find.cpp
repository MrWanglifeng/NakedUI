#include "nakedui/core/language.h"
#include "nakedui/widgets/tableview.h"
#include "table_match.h"

#include "nakedui/core/application.h"
#include "nakedui/core/window.h"
#include "nakedui/widgets/button.h"
#include "nakedui/widgets/checkbox.h"
#include "nakedui/widgets/label.h"
#include "nakedui/widgets/lineedit.h"
#include "nakedui/widgets/titlebar.h"

#include <algorithm>
#include <cmath>

namespace nui {
namespace {

using table_detail::CellMatcher;

struct BatchEdit {
    explicit BatchEdit(TableModel& m) : life(m.modelGuard()), model(m) { model.beginBatchEdit(); }
    ~BatchEdit() { if (life.alive()) model.endBatchEdit(); }
    Guard life;
    TableModel& model;
};

} // namespace

int TableView::findNext(const FindSpec& spec, int fromRow) {
    return findFrom(spec, fromRow, spec.backwards ? visibleColumnCount() - 1 : 0);
}

// 按显示顺序逐格前进，最多绕一圈。同一行可以有多个命中，限定列时每行只读一格。
int TableView::findFrom(const FindSpec& spec, int row, int visual) {
    cancelQuery();
    if (!model_ || spec.column >= columnCount() || isColumnHidden(spec.column)) return -1;
    const auto hit = table_detail::scan(*model_, spec, row, visual, columnOrder_, visibleMerges(), [](auto) { return false; });
    if (hit.row >= 0) showFindHit(hit.row, hit.column);
    return hit.row;
}

void TableView::showFindHit(int row, int col) {
    const auto life = guard();
    const auto revision = modelRevision_;
    setRangeFrom(row, col, row, col);
    if (life.expired() || revision != modelRevision_) return;
    setSelectedRow(row, false);
    if (life.expired() || revision != modelRevision_) return;
    const Rect cell = cellRect(row, col);
    const int x = visualColumnIndex(col) < frozenColumns_ ? scrollX() :
        cell.x - frozenWidth() - std::max(0, viewport().w - frozenWidth() - cell.w) / 2;
    const int y = cell.y - headerHeight() - std::max(0, bodyHeight() - cell.h) / 2;
    setScrollOffset(x, y);
}

bool TableView::replaceAt(int row, int col, const std::string& find, const std::string& with, bool matchCase) {
    if (row < 0 || col < 0) return false;
    const auto pos = masterCell(row, col);
    return pos.valid() && replaceMatches({find, pos.column, matchCase}, with, pos.row, 1) != 0;
}

int TableView::replaceAll(const std::string& find, const std::string& with, bool matchCase, int column, int limit) {
    return replaceMatches({find, column, matchCase}, with, -1, limit);
}

int TableView::replaceMatches(const FindSpec& spec, const std::string& with, int row, int limit) {
    cancelQuery();
    if (!model_ || spec.text.empty()) return 0;
    const int rows = model_->rowCount();
    const int cols = columnCount();
    if (rows <= 0 || cols <= 0 || row >= rows || spec.column >= cols || isColumnHidden(spec.column)) return 0;
    const CellMatcher match(spec);
    TableOperation operation(*this);
    if (row >= 0) {
        const bool changed = spec.column >= 0 && match.replace(operation, *model_, row, spec.column, with);
        operation.finish("replace");
        return changed;
    }

    const auto life = guard();
    const auto revision = modelRevision_;
    int done = 0;
    {
        BatchEdit batch(*model_);
        const int first = spec.column < 0 ? 0 : visualColumnIndex(spec.column);
        const int end = spec.column < 0 ? visibleColumnCount() : first + 1;
        bool stop = false;
        for (int r = 0; r < rows && !stop; ++r) {
            for (int c = first; c < end; ++c) {
                if (life.expired() || batch.life.expired() || model_ != &batch.model || revision != modelRevision_) {
                    stop = true;
                    break;
                }
                const int col = logicalColumnIndex(c);
                if (!merges_.empty() && masterCell(r, col) != CellPosition{r, col}) continue;
                if (!match.replace(operation, batch.model, r, col, with)) continue;
                if (++done == limit && limit > 0) { stop = true; break; }
            }
        }
    }
    operation.finish("replace-all");
    return done;
}

// 独立非模态窗口。表格持有它，关闭只隐藏，重新打开时保留关键字和匹配选项。
class TableView::FindWindow final : public Window {
public:
    FindWindow(TableView& table, Window& owner) : Window(tr("find.title")), table_(table) {
        setDialogOwner(owner);
        setFrameless(true);
        setMaximizable(false);
        setTitleBarDoubleClickEnabled(false);
        setMinimumWindowSize(Size(460, 206));
        title_->setMinimizeVisible(false);
        title_->setMaximizeVisible(false);
        title_->setBarHeight(34);
        findLabel_->setAlignment(AlignRight);
        replaceLabel_->setAlignment(AlignRight);
        bindLanguage(*this, [this] {
            setTitle(tr("find.title"));
            title_->setTitle(title());
            findLabel_->setText(tr("find.text"));
            replaceLabel_->setText(tr("find.with"));
            find_->setAccessibleLabel(findLabel_->text());
            replace_->setAccessibleLabel(replaceLabel_->text());
            matchCase_->setText(tr("find.matchCase"));
            whole_->setText(tr("find.wholeCell"));
            prev_->setText(tr("find.previous"));
            next_->setText(tr("find.next"));
            one_->setText(tr("find.replace"));
            all_->setText(tr("find.all"));
            close_->setText(tr("common.close"));
            updateStatus(statusCode_);
            const int minWidth = requiredWidth();
            setMinimumWindowSize(Size(static_cast<int>(std::ceil(minWidth / scaleFactor())), 206));
            if (isShown() && width() < minWidth) resize(minWidth, height());
            layoutFields();
        });
        status_->setMuted(true);
        status_->setAlignment(AlignRight);
        next_->setPrimary(true);

        prev_->clicked.connect([this] { step(true); });
        next_->clicked.connect([this] { step(false); });
        one_->clicked.connect([this] { replace(false); });
        all_->clicked.connect([this] { replace(true); });
        close_->clicked.connect([this] { close(); });
        find_->returnPressed.connect([this] { step(false); });
        replace_->returnPressed.connect([this] { step(false); });
        find_->textChanged.connect([this](const std::string&) { refreshActions(); });
        table_.queryFinished.connect(guard(), [this](const TableQueryResult& result) {
            if (!isShown() || result.request != findRequest_) return;
            if (!result.error.empty()) status_->setText(result.error);
            else updateStatus(result.row < 0 ? -1 : -2);
        });
        replace_->textChanged.connect([this](const std::string&) { updateStatus(-2); });
        matchCase_->toggled.connect([this](bool) { refreshActions(); });
        whole_->toggled.connect([this](bool) { refreshActions(); });
        // 点击窗口空白处会清掉焦点，窗口级快捷键仍要生效。
        addKeyListener([this](int key, int modifiers) {
            if (key == Key_Escape) {
                close();
                return true;
            }
            if (key == Key_Return && !focusWidget()) {
                step(false);
                return true;
            }
            KeyEvent e(key, modifiers, "");
            return table_.handleFindKey(e);
        });
        owner.aboutToClose.connect(guard(), [this] { table_.closeFindReplace(); });
        refreshActions();

        const Rect frame = owner.frameGeometry();
        const Point center(frame.x + frame.w / 2, frame.y + frame.h / 2);
        const auto& app = Application::instance();
        const Rect screen = app.screenRect(app.screenAt(center));
        const int w = std::max(owner.dp(460), requiredWidth()), h = owner.dp(206);
        int x = center.x - w / 2;
        int y = frame.y + (frame.h - h) / 4;
        if (!screen.isEmpty()) {
            x = std::clamp(x, screen.x, std::max(screen.x, screen.right() - w));
            y = std::clamp(y, screen.y, std::max(screen.y, screen.bottom() - h));
        }
        setGeometry(Rect(x, y, w, h));
        layoutFields();
    }

    void focusFind() {
        const int row = currentRow();
        if (find_->text().empty() && row >= 0 && table_.currentCol_ >= 0)
            find_->setText(std::string(table_.cellText(row, table_.currentCol_)));
        raiseToFront();
        find_->setFocus();
        find_->selectAll();
        table_.update();
    }

    void step(bool backwards) {
        if (!ready()) return;
        const int row = currentRow();
        const int visual = table_.visualColumnIndex(table_.currentCol_);
        if (row < 0 || visual < 0) {
            search(backwards, backwards ? table_.model_->rowCount() - 1 : 0,
                   backwards ? table_.visibleColumnCount() - 1 : 0);
        } else {
            search(backwards, row, visual + (backwards ? -1 : 1));
        }
    }

protected:
    bool closeRequested() override {
        table_.closeFindReplace();
        table_.setFocus();
        return false;   // Window::close() 的一次性关闭状态不适用于可反复打开的窗口
    }

    void resizeEvent(const Size&) override { layoutFields(); }
    void notifyStyleChanged() override {
        Window::notifyStyleChanged();
        layoutFields();
    }

private:
    int requiredWidth() const {
        int buttons = dp(32 + 4 * 8);
        for (auto* b : {prev_, next_, one_, all_, close_}) buttons += b->sizeHint().w;
        return std::max({buttons, dp(460), matchCase_->sizeHint().w + whole_->sizeHint().w + dp(260),
                         std::max(findLabel_->sizeHint().w, replaceLabel_->sizeHint().w) + dp(230)});
    }
    void updateStatus(int count) {
        statusCode_ = count;
        status_->setText(count == -2 ? std::string{} : count < 0 ? tr("find.missing") :
                         tr("find.changed", {std::to_string(count)}));
    }

    void layoutFields() {
        const int margin = dp(16), gap = dp(10), label = std::max({dp(42), findLabel_->sizeHint().w, replaceLabel_->sizeHint().w}), field = dp(30);
        const int x = margin + label + gap;
        title_->setGeometry(Rect(0, 0, width(), dp(34)));
        int y = title_->height() + margin;
        findLabel_->setGeometry(Rect(margin, y, label, field));
        find_->setGeometry(Rect(x, y, width() - x - margin, field));
        y += field + gap;
        replaceLabel_->setGeometry(Rect(margin, y, label, field));
        replace_->setGeometry(Rect(x, y, width() - x - margin, field));
        y += field + gap;
        const int options = dp(22);
        matchCase_->setGeometry(Rect(margin, y, matchCase_->sizeHint().w, options));
        whole_->setGeometry(Rect(matchCase_->geometry().right() + dp(16), y, whole_->sizeHint().w, options));
        const int statusX = whole_->geometry().right() + gap;
        status_->setGeometry(Rect(statusX, y, width() - margin - statusX, options));
        const int buttonY = height() - margin - dp(28);
        int left = margin;
        for (auto* button : {prev_, next_, one_, all_, close_}) {
            const int w = button->sizeHint().w;
            if (button == close_) left = width() - margin - w;
            button->setGeometry(Rect(left, buttonY, w, dp(28)));
            left = button->geometry().right() + dp(8);
        }
    }

    void refreshActions() {
        if (findRequest_ && table_.query_.request() == findRequest_) table_.cancelQuery();
        updateStatus(-2);
        for (auto* b : {prev_, next_, one_, all_}) b->setEnabled(!find_->text().empty());
    }

    bool ready() {
        if (!isShown() || !table_.findReplaceEnabled_ || !table_.model_ || find_->text().empty()) return false;
        if (table_.isEditing()) table_.commitEdit();
        return isShown() && table_.model_ && table_.findReplaceEnabled_;
    }

    int currentRow() const {
        const int row = table_.selectionMode_ == SelectionMode::Range ? table_.activeRow_ : table_.selected_;
        return table_.model_ && row >= 0 && row < table_.model_->rowCount() ? row : -1;
    }

    FindSpec query() const {
        FindSpec spec;
        spec.text = find_->text();
        spec.matchCase = matchCase_->isChecked();
        spec.wholeCell = whole_->isChecked();
        return spec;
    }

    void search(bool backwards, int row, int visual) {
        FindSpec spec = query();
        spec.backwards = backwards;
        if (table_.asyncQueriesEnabled()) {
            if (auto ticket = table_.findFromAsync(spec, row, visual)) {
                findRequest_ = ticket.request();
                updateStatus(-2);
                return;
            }
        }
        const bool found = table_.findFrom(spec, row, visual) >= 0;
        updateStatus(found ? -2 : -1);
    }

    void replace(bool all) {
        if (!ready()) return;
        FindSpec spec = query();
        if (all) {
            const int changed = table_.replaceMatches(spec, replace_->text(), -1, 0);
            updateStatus(changed);
            return;
        }
        const int row = currentRow();
        spec.column = table_.currentCol_;
        if (row < 0 || spec.column < 0) {
            step(false);
            return;
        }
        const int rows = table_.model_->rowCount();
        const int next = table_.visualColumnIndex(spec.column) + 1;
        const bool changed = table_.replaceMatches(spec, replace_->text(), row, 1) != 0;
        if (!table_.model_) return;
        // 改动筛选列可能让当前行消失，原行号现在就是下一行。
        const int remaining = table_.model_->rowCount();
        if (remaining < rows) search(false, row < remaining ? row : 0, 0);
        else search(false, row, next);
        if (changed) updateStatus(1);
    }

    std::uint64_t findRequest_ = 0;
    int statusCode_ = -2; // -2 无提示，-1 无匹配，非负数是替换格数
    TableView& table_;
    TitleBar* title_ = new TitleBar(title(), this);
    Label* findLabel_ = new Label("", this);
    LineEdit* find_ = new LineEdit(this);
    Label* replaceLabel_ = new Label("", this);
    LineEdit* replace_ = new LineEdit(this);
    CheckBox* matchCase_ = new CheckBox("", this);
    CheckBox* whole_ = new CheckBox("", this);
    Label* status_ = new Label("", this);
    Button* prev_ = new Button("", this);
    Button* next_ = new Button("", this);
    Button* one_ = new Button("", this);
    Button* all_ = new Button("", this);
    Button* close_ = new Button("", this);
};

void TableView::setFindReplaceEnabled(bool on) {
    findReplaceEnabled_ = on;
    if (!on) closeFindReplace();
}

bool TableView::findReplaceOpen() const { return findWindow_ && findWindow_->isShown(); }

void TableView::openFindReplace() {
    if (!findReplaceEnabled_ || !window() || !model_) return;
    if (isEditing()) commitEdit();
    if (!findReplaceEnabled_ || !window() || !model_) return;
    if (!findWindow_) findWindow_ = std::make_unique<FindWindow>(*this, *window());
    static_cast<FindWindow&>(*findWindow_).focusFind();
}

void TableView::closeFindReplace() {
    if (!findReplaceOpen()) return;
    cancelQuery();
    findWindow_->setFocusWidget(nullptr);
    findWindow_->hide();
    update();
}

bool TableView::handleFindKey(KeyEvent& e) {
    if (!findReplaceEnabled_ || !window() || !model_) return false;
    const bool find = e.key() == 'F' && e.modifiers() == ControlModifier;
    const bool next = e.key() == Key_F3 && (e.modifiers() == NoModifier || e.modifiers() == ShiftModifier);
    if (!find && !next) return false;
    if (next && findReplaceOpen()) static_cast<FindWindow&>(*findWindow_).step(e.modifiers() == ShiftModifier);
    else openFindReplace();
    e.accept();
    return true;
}

} // namespace nui
