#include "bridge.h"
#include "nakedui/core/window.h"
#include "nakedui/widgets/lineedit.h"
#include "nakedui/widgets/plaintextedit.h"
#include "nakedui/widgets/scrollview.h"
#include <algorithm>
#include <limits>

namespace nui::android {
namespace {
// All offsets on the Java side are UTF-16. Only the C++ editors manipulate byte positions.
struct Editor {
    Window* window;
    LineEdit* line = nullptr;
    PlainTextEdit* plain = nullptr;
    explicit Editor(jlong id, jlong generation = 0) : window(windowFor(id)) {
        if (!window || (generation && window->focusGeneration() != static_cast<uint64_t>(generation))) return;
        auto* w = window->focusWidget();
        if (!w || !w->isEnabled()) return;
        line = dynamic_cast<LineEdit*>(w);
        plain = dynamic_cast<PlainTextEdit*>(w);
    }
    explicit operator bool() const { return line || plain; }
    bool readOnly() const { return line ? line->isReadOnly() : plain->isReadOnly(); }
    bool secret() const { return line && line->echoMode() != LineEdit::EchoMode::Normal; }
    std::string text() const { return line ? line->text() : plain->plainText(); }
    int start() const { return line ? static_cast<int>(line->selectionStart()) : plain->selectionStart(); }
    int end() const { return line ? static_cast<int>(line->selectionEnd()) : plain->selectionEnd(); }
    Rect rect(int pos) { return line ? line->textPositionRect(pos) : plain->textPositionRect(pos); }
    void select(int a, int b) {
        if (line) line->setSelectionUtf16(a, b);
        else plain->setSelectionUtf16(a, b);
    }
};
}

#define EDIT_JNI(name) JNICALL Java_org_nakedui_EditorBridge_##name
extern "C" {
JNIEXPORT jlong EDIT_JNI(focused)(JNIEnv*, jclass, jlong id) {
    Editor e(id);
    return e ? static_cast<jlong>(e.window->focusGeneration()) : 0;
}
JNIEXPORT jint EDIT_JNI(flags)(JNIEnv*, jclass, jlong id, jlong gen) {
    Editor e(id, gen);
    if (!e) return 0;
    return (e.plain ? 1 : 0) | (e.secret() ? 2 : 0) | (e.readOnly() ? 4 : 0) |
           (e.line && e.line->keyboard() != LineEdit::Keyboard::Text ? 8 : 0) |
           (e.line && e.line->keyboard() == LineEdit::Keyboard::Decimal ? 16 : 0);
}
JNIEXPORT jstring EDIT_JNI(content)(JNIEnv* env, jclass, jlong id, jlong gen) {
    Editor e(id, gen);
    if (!e) return nullptr;
    auto text = e.text();
    // 密码仅向 Java 层提供长度等价的占位符，不把明文送给输入法和选择菜单。
    if (e.secret()) text.assign(utf16Length(text), '*');
    return toJava(env, text);
}
JNIEXPORT jintArray EDIT_JNI(selection)(JNIEnv* env, jclass, jlong id, jlong gen, jboolean reveal) {
    Editor e(id, gen);
    if (!e) return nullptr;
    if (reveal) {
        for (Widget* w = e.window->focusWidget()->parent(); w; w = w->parent()) {
            if (auto* scroll = dynamic_cast<ScrollView*>(w)) {
                auto caret = e.window->imeCaretRect();
                const auto bounds = w->windowRect();
                auto offset = w->childOffset();
                caret.x -= bounds.x + offset.x;
                caret.y -= bounds.y + offset.y;
                scroll->ensureVisible(caret);
            }
        }
    }
    const auto text = e.text();
    int start = e.start(), end = e.end();
    auto a = e.rect(start), b = e.rect(end), caret = e.window->imeCaretRect();
    const jint fields[] = {static_cast<int>(utf8ByteToUtf16(text, start)),
        static_cast<int>(utf8ByteToUtf16(text, end)), a.x, a.y, a.h, b.x, b.y, b.h,
        caret.x, caret.y, caret.h};
    auto result = env->NewIntArray(11);
    if (result) env->SetIntArrayRegion(result, 0, 11, fields);
    return result;
}
JNIEXPORT jint EDIT_JNI(offsetAt)(JNIEnv*, jclass, jlong id, jlong gen, jint x, jint y) {
    Editor e(id, gen);
    if (!e) return -1;
    const Point pos(x, y);
    const auto byte = e.line ? e.line->textOffsetAt(pos) : e.plain->textOffsetAt(pos);
    return static_cast<jint>(utf8ByteToUtf16(e.text(), byte));
}
JNIEXPORT jboolean EDIT_JNI(select)(JNIEnv*, jclass, jlong id, jlong gen, jint a, jint b) {
    Editor e(id, gen);
    if (!e || a < 0 || b < 0) return false;
    e.select(a, b);
    return true;
}
JNIEXPORT jboolean EDIT_JNI(replace)(JNIEnv* env, jclass, jlong id, jlong gen, jint a, jint b, jstring text) {
    Editor e(id, gen);
    if (!e || e.readOnly() || a < 0 || b < 0) return false;
    auto data = fromJava(env, text);
    e.window->frameComposition("", false);
    e.select(a, b);
    // 选择变化可能同步触发应用回调，再检查一次焦点归属。
    Editor target(id, gen);
    if (!target || target.readOnly()) return false;
    if (target.line) {
        data.erase(std::remove_if(data.begin(), data.end(), [](char c) { return c == '\r' || c == '\n'; }), data.end());
        target.line->replaceSelectionFromPlatform(data);
    } else target.plain->replaceSelectionFromPlatform(data);
    return true;
}
JNIEXPORT jboolean EDIT_JNI(compose)(JNIEnv* env, jclass, jlong id, jlong gen, jstring text, jint cursor) {
    Editor e(id, gen);
    if (!e || e.readOnly()) return false;
    auto value = fromJava(env, text);
    if (e.secret()) value.assign(utf16Length(value), '*');
    e.window->frameComposition(value, false, cursor);
    return true;
}
JNIEXPORT jboolean EDIT_JNI(key)(JNIEnv*, jclass, jlong id, jlong gen, jint code, jint mods) {
    Editor e(id, gen);
    if (!e) return false;
    e.window->frameKeyPress(code, mods);
    return true;
}
JNIEXPORT void EDIT_JNI(blur)(JNIEnv*, jclass, jlong id, jlong gen) {
    Editor e(id, gen);
    if (e) {
        e.window->frameComposition("", false);
        e.window->setFocusWidget(nullptr);
    }
}
}
} // namespace nui::android
