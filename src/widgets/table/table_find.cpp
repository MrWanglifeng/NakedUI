#include "nakedui/widgets/tableview.h"

#include "nakedui/core/application.h"
#include "nakedui/core/window.h"
#include "nakedui/widgets/button.h"
#include "nakedui/widgets/checkbox.h"
#include "nakedui/widgets/label.h"
#include "nakedui/widgets/lineedit.h"
#include "nakedui/widgets/titlebar.h"

#include <algorithm>

namespace nui {
namespace {

char lowerAscii(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

bool wordByte(unsigned char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c >= 0x80;
}

// 每次操作只处理一次查找串。区分大小写或不含英文字母时直接走 string_view::find。
class CellMatcher {
public:
    explicit CellMatcher(const TableView::FindSpec& spec)
        : text_(spec.text), wholeCell_(spec.wholeCell), wholeWord_(spec.wholeWord) {
        if (!spec.matchCase) {
            for (char& ch : text_) {
                ch = lowerAscii(ch);
                if (ch >= 'a' && ch <= 'z') fold_ = true;
            }
        }
    }

    std::size_t find(std::string_view cell, std::size_t start = 0) const {
        constexpr auto none = std::string_view::npos;
        if (wholeCell_ && (start || cell.size() != text_.size())) return none;
        if (text_.empty() || text_.size() > cell.size()) return none;
        while (start <= cell.size() - text_.size()) {
            if (fold_) {
                const auto it = std::search(cell.begin() + start, cell.end(), text_.begin(), text_.end(),
                                            [](char a, char b) { return lowerAscii(a) == b; });
                if (it == cell.end()) return none;
                start = static_cast<std::size_t>(it - cell.begin());
            } else {
                start = cell.find(text_, start);
                if (start == none) return none;
            }
            const auto end = start + text_.size();
            if (!wholeWord_ || ((!start || !wordByte(cell[start - 1])) &&
                                (end == cell.size() || !wordByte(cell[end])))) return start;
            ++start;
        }
        return none;
    }

    bool replace(TableModel& model, int row, int col, const std::string& with) const {
        const auto cell = model.cellText(row, col);
        auto pos = find(cell);
        if (pos == std::string_view::npos) return false;
        std::string out;
        out.reserve(cell.size());
        std::size_t start = 0;
        do {
            out.append(cell.substr(start, pos - start));
            out.append(with);
            start = pos + text_.size();
            pos = find(cell, start);
        } while (pos != std::string_view::npos);
        out.append(cell.substr(start));
        return cell != out && model.setCellText(row, col, std::move(out));
    }

private:
    std::string text_;
    bool wholeCell_, wholeWord_;
    bool fold_ = false;
};

struct BatchEdit {
    explicit BatchEdit(TableModel& m) : model(m) { model.beginBatchEdit(); }
    ~BatchEdit() { model.endBatchEdit(); }
    TableModel& model;
};

} // namespace

int TableView::findNext(const FindSpec& spec, int fromRow) {
    return findFrom(spec, fromRow, spec.backwards ? columnCount() - 1 : 0);
}

// 按显示顺序逐格前进，最多绕一圈。同一行可以有多个命中，限定列时每行只读一格。
int TableView::findFrom(const FindSpec& spec, int row, int visual) {
    if (!model_ || spec.text.empty()) return -1;
    const int rows = model_->rowCount();
    const int cols = columnCount();
    if (rows <= 0 || cols <= 0 || spec.column >= cols) return -1;
    const CellMatcher match(spec);
    const int dir = spec.backwards ? -1 : 1;
    const int count = spec.column >= 0 ? 1 : cols;
    row = std::clamp(row, 0, rows - 1);
    if (spec.column >= 0) visual = 0;
    for (std::int64_t left = static_cast<std::int64_t>(rows) * count; left > 0; --left) {
        if (visual == count) {
            visual = 0;
            if (++row == rows) row = 0;
        } else if (visual < 0) {
            visual = count - 1;
            if (--row < 0) row = rows - 1;
        }
        const int col = spec.column >= 0 ? spec.column : logicalColumnIndex(visual);
        if (match.find(model_->cellText(row, col)) != std::string_view::npos) {
            setRangeFrom(row, col, row, col);
            setSelectedRow(row, false);
            const Rect cell = cellRect(row, col);
            const int x = cell.x - std::max(0, viewport().w - cell.w) / 2;
            const int y = cell.y - headerHeight() - std::max(0, bodyHeight() - cell.h) / 2;
            setScrollOffset(x, y);
            return row;
        }
        visual += dir;
    }
    return -1;
}

bool TableView::replaceAt(int row, int col, const std::string& find, const std::string& with, bool matchCase) {
    if (row < 0 || col < 0) return false;
    return replaceMatches({find, col, matchCase}, with, row, 1) != 0;
}

int TableView::replaceAll(const std::string& find, const std::string& with, bool matchCase, int column, int limit) {
    return replaceMatches({find, column, matchCase}, with, -1, limit);
}

int TableView::replaceMatches(const FindSpec& spec, const std::string& with, int row, int limit) {
    if (!model_ || spec.text.empty()) return 0;
    const int rows = model_->rowCount();
    const int cols = columnCount();
    if (rows <= 0 || cols <= 0 || row >= rows || spec.column >= cols) return 0;
    const CellMatcher match(spec);
    if (row >= 0) return spec.column >= 0 && match.replace(*model_, row, spec.column, with);

    // 代理在整批写完前保留原行映射，避免改掉筛选列时漏行或错写下一行。
    BatchEdit batch(*model_);
    const int first = std::max(0, spec.column);
    const int end = spec.column < 0 ? cols : first + 1;
    int done = 0;
    for (int r = 0; r < rows; ++r) {
        for (int c = first; c < end; ++c) {
            if (model_ != &batch.model) return done;
            if (!match.replace(batch.model, r, c, with)) continue;
            ++done;
            if (limit > 0 && done == limit) return done;
        }
    }
    return done;
}

// 独立非模态窗口。表格持有它，关闭只隐藏，重新打开时保留关键字和匹配选项。
class TableView::FindWindow final : public Window {
public:
    FindWindow(TableView& table, Window& owner) : Window("查找和替换"), table_(table) {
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
        find_->setAccessibleLabel("查找");
        replace_->setAccessibleLabel("替换为");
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
        replace_->textChanged.connect([this](const std::string&) { status_->setText(""); });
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
        const int w = owner.dp(460), h = owner.dp(206);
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
            find_->setText(std::string(table_.model_->cellText(row, table_.currentCol_)));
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
                   backwards ? table_.columnCount() - 1 : 0);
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
    void layoutFields() {
        const int margin = dp(16), gap = dp(10), label = dp(42), field = dp(30);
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
        matchCase_->setGeometry(Rect(margin, y, dp(94), options));
        whole_->setGeometry(Rect(matchCase_->geometry().right() + dp(16), y, dp(80), options));
        const int statusX = whole_->geometry().right() + gap;
        status_->setGeometry(Rect(statusX, y, width() - margin - statusX, options));
        const int buttonY = height() - margin - dp(28);
        int left = margin;
        auto place = [&](Button* button, int w) {
            button->setGeometry(Rect(left, buttonY, dp(w), dp(28)));
            left = button->geometry().right() + dp(8);
        };
        place(prev_, 88);
        place(next_, 88);
        place(one_, 58);
        place(all_, 78);
        left = width() - margin - dp(60);
        place(close_, 60);
    }

    void refreshActions() {
        status_->setText("");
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
        const bool found = table_.findFrom(spec, row, visual) >= 0;
        status_->setText(found ? "" : "未找到匹配项");
    }

    void replace(bool all) {
        if (!ready()) return;
        FindSpec spec = query();
        if (all) {
            const int changed = table_.replaceMatches(spec, replace_->text(), -1, 0);
            status_->setText("已替换 " + std::to_string(changed) + " 个单元格");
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
        if (changed) status_->setText("已替换 1 个单元格");
    }

    TableView& table_;
    TitleBar* title_ = new TitleBar(title(), this);
    Label* findLabel_ = new Label("查找", this);
    LineEdit* find_ = new LineEdit(this);
    Label* replaceLabel_ = new Label("替换为", this);
    LineEdit* replace_ = new LineEdit(this);
    CheckBox* matchCase_ = new CheckBox("区分大小写", this);
    CheckBox* whole_ = new CheckBox("全字匹配", this);
    Label* status_ = new Label("", this);
    Button* prev_ = new Button("查找上一个", this);
    Button* next_ = new Button("查找下一个", this);
    Button* one_ = new Button("替换", this);
    Button* all_ = new Button("全部替换", this);
    Button* close_ = new Button("关闭", this);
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
