// NakedUI - 单行文本输入框
// 编辑状态（插入光标 / 选区 / 水平滚动 / 输入法组合串）全在核心里算，
// 平台层只做两件事：把按键和字符送进来，把系统输入法的组合串翻译成 compositionEvent。
#pragma once

#include "nakedui/graphics/icon.h"
#include "nakedui/graphics/font.h"
#include "nakedui/theme/style.h"
#include "nakedui/core/widget.h"

#include <string>
#include <vector>

namespace nui {

class LineEdit : public Widget {
public:
    explicit LineEdit(Widget* parent = nullptr);
    // 焦点外圈光晕画在控件矩形之外（约 8dp）：让脏区/祖先绘制裁剪按这个外扩量放宽。
    int shadowExtent() const override { return dp(10); }
    bool focusGlow(FocusGlowSpec& out) const override;

    const std::string& text() const { return text_; }
    void setText(const std::string& text);

    const std::string& placeholder() const { return placeholder_; }
    void setPlaceholder(std::string s) {
        placeholder_ = std::move(s);
        update();
    }

    bool isReadOnly() const { return readOnly_; }
    void setReadOnly(bool on) {
        readOnly_ = on;
        update();
    }

    // ---- 回显模式（对齐 QLineEdit::EchoMode 的常用三档）----
    // 掩码只改"画出来的串"，text_ / 选区 / 剪贴板 / 输入法组合串都还是原文。
    // 掩码字符按原码点的字节数挑（1/2/3/4 字节各一个），这样显示串与原文字节长度
    // 逐码点相同 —— 内部所有"字节 ↔ 码点 ↔ 排版"换算都不必为掩码加特例，
    // 插入符、选区高亮、鼠标命中、水平滚动全都自然对齐。
    enum class EchoMode {
        Normal,
        NoEcho,     // 不显示内容（按码点留白，插入符位置照常）
        Password,   // 每个码点画一个掩码点
    };
    void setEchoMode(EchoMode m);
    EchoMode echoMode() const { return echo_; }

    // 换行：默认单行（滚动条跟着光标走）。开了之后按控件宽度折行，
    // 高度不够就纵向滚 —— 表格的单元格编辑靠它跟"自动换行"保持一致。
    // 行模型是一个度量表：每个码点边界记 (行内 x, 行号)，光标/选区/命中都从它算。
    void setWrap(bool on);
    bool wrap() const { return wrap_; }

    // 文本左右内边距（逻辑像素，默认 8）。表格编辑框用它对齐单元格的 12dp 内边距
    void setInnerPadding(int logicalPx);
    int innerPaddingLogical() const { return innerPadLogical_; }
    // 额外的左侧缩进（逻辑像素，默认 0）：表格名称格编辑时给左边的图标留位置
    void setLeftInset(int logicalPx);
    int leftInsetLogical() const { return leftInsetLogical_; }

    // ---- 内嵌引导图标 / 清空按钮 ----
    // 左侧引导图标（如放大镜）：画在文本区左侧并自动为文字留出空间；IconId::None 关闭
    void setLeadingIcon(IconId icon);
    IconId leadingIcon() const { return leadingIcon_; }
    // 清空按钮：有文本时右侧显示叉号，悬停变手型，点击清空（走 setText("")，会发 textChanged）
    void setClearButtonEnabled(bool on);
    bool isClearButtonEnabled() const { return clearButton_; }

    // 只读前缀 / 后缀（UTF-8 字节数，默认 0）：用于数字框的前缀后缀、重命名锁扩展名。
    // 光标 / 选区 / 删除 / 粘贴都不会越过可编辑区，全选也只选中间可编辑部分。
    void setReadOnlyPrefix(size_t byteCount);
    size_t readOnlyPrefix() const { return readOnlyPrefix_; }
    void setReadOnlySuffix(size_t byteCount);
    size_t readOnlySuffix() const { return readOnlySuffix_; }

    // 圆角覆盖（逻辑像素，<0 = 用样式里的半径）。
    // 表格的格内编辑框要直角：它盖在格子上，圆角会跟网格线、格子边界打架。
    void setCornerRadius(int logicalPx);
    int cornerRadius() const { return radiusOverride_; }

    // 光标与选区（都按 UTF-8 字节索引，永远是码点边界）
    size_t caret() const { return caret_; }
    void setCaret(size_t byteIndex);
    // 平台层用的 UTF-16 视图（Win32 的 SETCARET / IME 组合窗都按 UTF-16 码元计）。
    // 组合期间插入符在 preedit 里由输入法指定（可在串中间），所以这两个取的是"显示位置"。
    size_t caretUtf16() const;
    void setCaretUtf16(size_t offset);
    // 组合串内的光标（UTF-16 码元，相对 preedit 起点）。平台层收到 GCS_CURSORPOS 后调它。
    void setCompositionCursor(size_t utf16Offset);
    size_t compositionCursor() const { return compositionCursor_; }
    bool isComposing() const override { return !composition_.empty(); }
    bool hasSelection() const { return selBegin_ != selEnd_; }
    size_t selectionStart() const { return selBegin_; }
    size_t selectionEnd() const { return selEnd_; }
    enum class Keyboard { Text, Number, Decimal };
    void setKeyboard(Keyboard kind) { keyboard_ = kind; }
    Keyboard keyboard() const { return keyboard_; }
    std::string selectedText() const;
    // 平台选区以 UTF-16 码元计，命中与定位保持原有 UTF-8 字节和窗口坐标。
    void replaceSelectionFromPlatform(const std::string& text);
    void setSelectionUtf16(size_t start, size_t end);
    size_t textOffsetAt(Point windowPoint);
    Rect textPositionRect(size_t byte) const;
    void selectAll();
    void clearSelection();
    void selectRange(size_t from, size_t to);

    // 换行后一共几行（单行模式恒为 1）。诊断/测试用，也方便调用方按行排高度
    int lineCount() const;

    bool acceptsFocus() const override { return true; }
    bool isTextInput() const override { return true; }
    Size sizeHint() const override;
    Size minimumSizeHint() const override;
    void paint(Canvas& c) override;

    // 撤销 / 恢复。用快照栈实现：单行文本体量小，快照比"逆操作"简单得多，
    // 也不会因为边界计算错一处就把文本搞乱。
    bool canUndo() const { return !undoStack_.empty(); }
    bool canRedo() const { return !redoStack_.empty(); }
    void undo();
    void redo();
    void clearUndoHistory();

    // 显式样式覆盖
    void setStyle(const LineEditStyle& s) {
        style_ = s;
        hasStyle_ = true;
        styleDirty_ = false;
        update();
    }
    const LineEditStyle& style() const;
    void notifyStyleChanged() override;

    // 输入法候选窗位置（窗口客户区坐标）
    Rect inputMethodRect() const override;

    bool mousePressEvent(MouseEvent& e) override;
    bool mouseReleaseEvent(MouseEvent& e) override;
    bool mouseMoveEvent(MouseEvent& e) override;
    bool mouseDoubleClickEvent(MouseEvent& e) override;
    bool keyPressEvent(KeyEvent& e) override;
    bool charInputEvent(KeyEvent& e) override;
    void compositionEvent(const std::string& preedit, bool commit) override;
    void compositionCursorEvent(int utf16Offset) override;
    void enterEvent() override;
    void leaveEvent() override;
    void focusInEvent() override;
    void focusOutEvent() override;

    Signal<const std::string&> textChanged;
    Signal<> returnPressed;

    ~LineEdit() override;

private:
    // 度量表：排版结果就是权威口径（和渲染端同一个 layoutText），额外只记
    // "码点下标 → 显示串字节偏移"的换算表，用来在字节 API 和排版下标之间来回换。
    struct Metrics {
        mutable TextLayout layout;
        std::vector<size_t> cpByte;   // 码点 i 的字节偏移，size = 码点数 + 1
        bool valid = false;
    };
    // 编辑框自己的字体规格（度量与绘制的唯一来源，避免"量的字号和画的字号不一致"）
    FontSpec editFontSpec() const;
    int layoutMaxWidth() const;
    void measure(const std::string& s, Metrics& m) const;
    void refreshMetrics() const;
    size_t cpOfByte(size_t byte) const;      // 显示串字节 → 码点下标（夹到边界）
    size_t byteOfCp(size_t cp) const;        // 码点下标 → 显示串字节
    size_t displayCaretCp() const;
    // 密码掩码的圆点几何：圆点不是字形，是自己画的，所以"点径/中心间距"要单独给一份
    // 权威口径，绘制、光标、命中测试、横向滚动全部读它，避免各算一套后互相对不上。
    struct MaskDots {
        bool active = false;   // 只有 Password 且没有正在组合的输入法串时才算
        int count = 0;         // 码点数
        int origin = 0;        // 第 0 个圆点左边界（排版坐标）
        int pitch = 0;         // 相邻圆点中心间距
        int diameter = 0;      // 圆点直径
    };
    MaskDots maskDots() const;
    int dotCenterX(const MaskDots& dots, int cp) const;
    int caretX() const;
    int xAtByte(size_t byte) const;
    int lineOf(size_t byte) const;
    size_t lineStartByte(int line) const;
    size_t lineEndByte(int line) const;
    int lineWidth(int line) const;
    int lineIndexAtY(int contentY) const;      // 内容坐标 y -> 视觉行
    int textTop(const Rect& area) const;       // 首行顶部（行数不足时竖直居中）
    int contentY(int widgetY, const Rect& area) const;  // 控件 y → 排版坐标 y（含纵向滚动）
    int measureWidth(const std::string& s) const;
    int lineHeight() const;
    size_t byteAtX(int x) const;
    size_t byteAtPoint(int x, int y) const;    // 换行模式：先按 y 定行，再按 x 定字节
    void moveLine(int delta, bool extend);     // 上下键：换到相邻视觉行的同一横向位置
    // 显示串 = 文本 + 输入法组合串（组合串插在光标处，但还没有进 text_）
    std::string displayText() const;
    size_t displayCaret() const;
    void ensureCaretVisible();
    void resetBlink();
    void startBlink();
    void stopBlink();
    void onBlinkTimer();

    void insertText(const std::string& s, bool mergeTyping = true);
    void replaceSelection(const std::string& s, bool mergeTyping);
    void deleteSelection();
    void backspace();
    void deleteForward();
    void moveCaret(size_t byteIndex, bool extendSelection);
    void moveBy(int dir, bool extendSelection, bool byWord);

    // 撤销栈的一帧：文本 + 三个光标量，恢复时一起还原
    struct EditSnapshot {
        std::string text;
        size_t caret = 0;
        size_t selBegin = 0;
        size_t selEnd = 0;
    };
    static constexpr size_t kUndoLimit = 200;
    // mergeTyping=true 表示"这是连续打字的一段"，同一段里只在段首压一帧，
    // 于是连打 10 个字按一次 Ctrl+Z 退掉这一段，而不是退一个字。
    void pushUndoSnapshot(bool mergeTyping);
    void restoreSnapshot(const EditSnapshot& s);
    void afterTextEdit();

    std::vector<EditSnapshot> undoStack_;
    std::vector<EditSnapshot> redoStack_;
    bool typingMerge_ = false;   // 当前是否正处于"连续输入"这一段

    // 换行后一共几行（单行模式恒为 1）。诊断/测试用，也方便调用方按行排高度
    void resizeEvent(const Size& oldSize) override;
    int innerPadding() const;
    int leftPadding() const;
    int rightPadding() const;
    bool clearButtonVisible() const;
    Rect clearButtonRect() const;
    size_t editableStart() const;
    size_t editableEnd() const;
    size_t clampEditable(size_t byte) const;
    Rect textArea() const;

    std::string text_;
    std::string placeholder_;
    std::string composition_;  // 输入法 preedit（UTF-8）
    size_t compositionCursor_ = 0;  // preedit 内的光标（UTF-16 码元，相对串首；默认串尾）
    size_t caret_ = 0;
    size_t anchorByte_ = 0;  // 选区锚点（按 shift 延伸时的起点）
    size_t selBegin_ = 0;
    size_t selEnd_ = 0;
    int scrollX_ = 0;
    int scrollY_ = 0;          // 只有换行模式会用到：纵向滚到第几行
    int innerPadLogical_ = 6;
    int leftInsetLogical_ = 0;
    IconId leadingIcon_ = IconId::None;
    bool clearButton_ = false;
    bool clearHover_ = false;
    float clearLevel_ = 0.f;
    size_t readOnlyPrefix_ = 0;
    size_t readOnlySuffix_ = 0;
    int radiusOverride_ = -1;   // <0 = 跟随样式
    bool wrap_ = false;
    bool readOnly_ = false;
    EchoMode echo_ = EchoMode::Normal;
    Keyboard keyboard_ = Keyboard::Text;
    bool blink_ = true;
    int blinkTimer_ = 0;
    bool dragging_ = false;
    float hover01_ = 0.f;
    float focus01_ = 0.f;       // 焦点边框过渡系数（LineEditStyle.focus）
    int fontSize_ = 0;

    mutable Metrics metrics_;
    mutable bool metricsDirty_ = true;

    mutable LineEditStyle style_;
    mutable bool styleDirty_ = true;
    bool hasStyle_ = false;
};

} // namespace nui
