// NakedUI - 多行纯文本编辑框
//
// 与 LineEdit 的分工：LineEdit 是单行，编辑状态全在一个字符串上；这里是多行，
// 多一层「文档模型」——按行存、行首偏移表、每行视觉行数（软换行）前缀和。
// 排版只碰可见行，所以十万行文档打开后第一帧也只量一屏。
//
// 平台层仍然只做两件事：把按键/字符送进来，把输入法组合串翻译成 compositionEvent。
// 光标闪烁、选区、撤销、剪贴板全在内核。
//
// 对外位置一律是「全文 UTF-8 字节偏移」，落在码点边界上；内部用 (行, 行内字节) 定位。
#pragma once

#include "nakedui/graphics/font.h"
#include "nakedui/theme/style.h"
#include "nakedui/core/widget.h"

#include <algorithm>
#include <string>
#include <vector>

namespace nui {

class PlainTextEdit : public Widget {
public:
    explicit PlainTextEdit(Widget* parent = nullptr);
    ~PlainTextEdit() override;

    // ---- 文本 ----
    std::string plainText() const;
    void setPlainText(const std::string& text);   // \r\n / \r 一律归一成 \n
    void insertPlainText(const std::string& text); // 在光标处插入（有选区先替换）
    void appendPlainText(const std::string& text); // 末尾追加一段（自动补换行）；光标在末尾时跟到底
    void clear();
    int byteLength() const;

    // 0 = 不限。超长时按码点边界截断，不会插半个汉字
    int maxLength() const { return maxLength_; }
    void setMaxLength(int bytes);

    bool isReadOnly() const { return readOnly_; }
    void setReadOnly(bool on);

    // 软换行：默认开（按控件宽度断行）。关掉后每条逻辑行恒定一行，长行走横向滚动。
    bool wordWrap() const { return wrap_; }
    void setWordWrap(bool on);

    // Tab 键插入的空格数（默认 4）。字面 '\t' 显示时按一格宽算，见 .cpp 的说明。
    int tabWidth() const { return tabWidth_; }
    void setTabWidth(int spaces);

    bool lineNumbersVisible() const { return lineNumbers_; }
    void setLineNumbersVisible(bool on);

    const std::string& placeholder() const { return placeholder_; }
    void setPlaceholder(std::string s);

    // ---- 光标 / 选区（全文 UTF-8 字节偏移）----
    int cursorPosition() const;
    void setCursorPosition(int byteOffset);
    int selectionStart() const;   // 无选区时等于光标位置
    int selectionEnd() const;
    bool hasSelection() const;
    std::string selectedText() const;
    // 平台选区以 UTF-16 码元计，命中与定位保持原有 UTF-8 字节和窗口坐标。
    void replaceSelectionFromPlatform(const std::string& text);
    void setSelectionUtf16(size_t start, size_t end);
    int textOffsetAt(Point windowPoint);
    Rect textPositionRect(int byte);
    void selectAll();
    void clearSelection();
    void selectRange(int fromByte, int toByte);
    void selectLine(int line);    // 选一整行（0 基）
    void deleteSelection();

    // ---- 编辑 ----
    bool canUndo() const { return !undo_.empty(); }
    bool canRedo() const { return !redo_.empty(); }
    void undo();
    void redo();
    void clearUndoHistory();
    void cut();
    void copy();
    void paste();

    // ---- 视图 ----
    int lineCount() const { return static_cast<int>(lines_.size()); }
    int visualLineCount();        // 软换行后的视觉行数（未测量的行按 1 行估）
    int firstVisibleLine() const;
    int scrollOffsetX() const { return scrollX_; }
    int scrollOffsetY() const { return scrollY_; }
    void setScrollOffset(int x, int y);
    void ensureCursorVisible();
    void scrollToLine(int line);
    void scrollToBottom();

    bool acceptsFocus() const override { return true; }
    bool isTextInput() const override { return true; }
    bool isComposing() const override { return !composition_.empty(); }
    int shadowExtent() const override { return dp(10); }
    bool focusGlow(FocusGlowSpec& out) const override;
    Size sizeHint() const override;
    Size minimumSizeHint() const override;
    void paint(Canvas& c) override;
    Rect inputMethodRect() const override;

    // 外观沿用 LineEditStyle：输入框这一族共用一套 token，换主题只改一处
    void setStyle(const LineEditStyle& s);
    const LineEditStyle& style() const;
    void notifyStyleChanged() override;

    bool mousePressEvent(MouseEvent& e) override;
    bool mouseReleaseEvent(MouseEvent& e) override;
    bool mouseMoveEvent(MouseEvent& e) override;
    bool mouseDoubleClickEvent(MouseEvent& e) override;
    bool wheelEvent(MouseEvent& e) override;
    bool keyPressEvent(KeyEvent& e) override;
    bool charInputEvent(KeyEvent& e) override;
    void compositionEvent(const std::string& preedit, bool commit) override;
    void compositionCursorEvent(int utf16Offset) override;
    void focusInEvent() override;
    void focusOutEvent() override;
    void enterEvent() override;
    void leaveEvent() override;
    void resizeEvent(const Size& oldSize) override;

    Signal<const std::string&> textChanged;
    Signal<int> cursorPositionChanged;   // 参数是全文 UTF-8 字节偏移
    Signal<> selectionChanged;

private:
    // 文档内位置：第 line 行的第 col 个字节（col 永远落在码点边界）
    struct Pos {
        int line = 0;
        int col = 0;
    };

    // 一次编辑的逆操作。存"被删的串 + 插入的串"而不是整篇快照：
    // 十万行文档里连打一万个字，撤销栈也只有几十 KB。
    struct Edit {
        Pos at;
        std::string removed;
        std::string inserted;
        Pos caretBefore;
        Pos anchorBefore;
        Pos caretAfter;
        Pos anchorAfter;
        bool typing = false;   // 连续打字段，可以和后一条合并
    };

    // 滚动条几何（每次绘制/命中前按当前内容重算，和 ScrollView 同一口径）
    struct Bar {
        bool visible = false;
        bool scrollable = false;
        Rect track;
        Rect thumb;
        Rect zone;
    };

    // ---- 文档 ----
    int totalLines() const { return static_cast<int>(lines_.size()); }
    int lineLen(int line) const;
    int lastLine() const { return static_cast<int>(lines_.size()) - 1; }
    void afterEdit(int fromLine);          // 行结构/行长变了：重算偏移、作废视觉行
    void rebuildOffsets(int fromLine);
    bool validPos(const Pos& p) const;
    Pos normPos(Pos p) const;
    static int cmpPos(const Pos& a, const Pos& b);
    Pos selBegin() const;
    Pos selEnd() const;
    int byteOf(const Pos& p) const;
    Pos posOfByte(int offset) const;
    Pos endOf(const Pos& at, const std::string& text) const;  // 在 at 处插入 text 之后的位置

    // 唯一的底层改写入口：把 [a, b) 换成 text，不碰撤销栈、不发信号。
    // 撤销/重做只靠它做逆操作，边界逻辑只写一份。
    void replaceRange(Pos a, Pos b, const std::string& text);
    void replaceSelectionWith(const std::string& text, bool typing);
    void pushEdit(const Edit& e);

    // ---- 排版与几何 ----
    FontSpec editFontSpec() const;
    int lineHeight() const;
    int innerPadding() const;
    int gutterWidth() const;               // 行号栏宽（没开时 0）
    int scrollBarThickness() const;
    Rect areaRect() const;                 // 文本区（控件坐标，已扣内边距/行号栏/滚动条）
    int wrapWidth() const;                 // 软换行宽度；<=0 表示不限
    TextLayout layoutLine(int line) const; // 该行的排版（与绘制同一口径）
    std::string displayLine(int line) const;  // 含输入法组合串；'\t' 换成单格
    void measureRows(int line);            // 量软换行后的视觉行数并缓存
    int rowsOf(int line);                  // 视觉行数（未测量就现量）
    void invalidateRowsFrom(int line);
    void ensureRowPrefix();
    int rowBefore(int line);               // 该行之前的视觉行数
    int totalRows() const;
    static std::string removedBetween(const std::vector<std::string>& lines, const Pos& b, const Pos& e);
    int rowAtContentY(int y);              // 内容 y -> 视觉行号
    int lineOfRow(int row);                // 视觉行号 -> 逻辑行
    int rowInLine(int line, int col);      // 行内第 col 个字节所在的视觉行
    int caretX() const;
    int displayCaretCp() const;
    int caretContentY();                   // 光标顶端的内容 y
    int cpIndexAt(int line, int col) const;   // 行内字节 -> 码点下标（排版口径）
    int colAtCp(int line, int cp) const;      // 码点下标 -> 行内字节
    int xAt(int line, int col);            // 行内字节 -> 行内 x
    Pos posAt(int x, int y);               // 内容坐标 -> 文档位置
    int maxScrollX();
    int maxScrollY();
    void layoutBars();
    int visibleRows() const { return std::max(1, areaRect().h / std::max(1, lineHeight())); }

    // ---- 光标 ----
    void setCaretPos(Pos p, bool extendSelection);
    void breakTypingMerge() { typingMerge_ = false; }
    void moveCaretBy(int dir, bool extend, bool byWord);
    void moveVertical(int deltaRows, bool extend);
    void movePage(int dir, bool extend);
    void moveToLineEdge(bool toEnd, bool extend, bool smartHome);
    void resetGoalX() { goalX_ = -1; }

    void ensureVisiblePos(const Pos& p, bool centerIfFar = false);
    void clampScroll();
    void noteWidest(int px);

    // ---- 绘制 / 输入 ----
    void paintText(Canvas& c, const Rect& area, const LineEditStyle& s);
    void paintGutter(Canvas& c, const Rect& area, const LineEditStyle& s);
    void paintBars(Canvas& c);
    void notifyCaretMoved();
    void emitChanged();
    void resetBlink();
    void startBlink();
    void stopBlink();
    void onBlinkTimer();
    bool onBarPress(const Point& p);
    bool onBarDrag(const Point& p);

    void insertText(const std::string& text, bool typing);
    void backspace();
    void deleteForward();
    void insertNewline();
    void insertTab(bool shift);

    // ---- 文档数据 ----
    std::vector<std::string> lines_{std::string()};
    std::vector<int> lineStart_{0, 0};   // 行首字节偏移，size = n+1
    std::vector<int> rows_{-1};         // 每行视觉行数；-1 = 未测量（按 1 估）
    std::vector<int> rowPrefix_{0, 1};  // 视觉行前缀和，size = n+1
    int rowDirtyFrom_ = 0;              // 前缀和从这一行起作废

    // ---- 编辑状态 ----
    Pos caret_;
    Pos anchor_;
    std::string composition_;           // 输入法 preedit（UTF-8）
    size_t compositionCursor_ = 0;      // preedit 内光标（UTF-16 码元，相对串首）

    int scrollX_ = 0;
    int scrollY_ = 0;
    int goalX_ = -1;                    // 连续上下移动时的目标横向位置

    int tabWidth_ = 4;
    int maxLength_ = 0;
    bool wrap_ = true;
    bool readOnly_ = false;
    bool lineNumbers_ = false;
    bool hovered_ = false;
    std::string placeholder_;

    // 视口里见过的最宽一行（横向滚动范围用它，不去全量量十万行）
    int widestSeen_ = 0;

    // ---- 交互状态 ----
    bool blink_ = true;
    int blinkTimer_ = 0;
    bool dragging_ = false;
    bool dragByLine_ = false;
    double lastClickMs_ = 0.0;
    Point lastClickPos_;
    int clickCount_ = 0;

    bool dragVBar_ = false;
    bool dragHBar_ = false;
    int dragGrab_ = 0;
    bool barHover_ = false;
    float barHoverLevel_ = 0.f;
    Bar vBar_;
    Bar hBar_;

    // ---- 撤销栈 ----
    std::vector<Edit> undo_;
    std::vector<Edit> redo_;
    bool typingMerge_ = false;
    static constexpr size_t kUndoLimit = 500;

    // ---- 样式 ----
    mutable LineEditStyle style_;
    mutable bool styleDirty_ = true;
    bool hasStyle_ = false;
    float hover01_ = 0.f;
    float focus01_ = 0.f;   // 焦点边框/光晕过渡（LineEditStyle.focus）
};

} // namespace nui
