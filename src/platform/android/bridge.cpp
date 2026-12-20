#include "bridge.h"
#include "backend.h"
#include "pixels.h"
#include "nakedui/android/page.h"
#include "nakedui/core/application.h"
#include "nakedui/core/dispatch.h"
#include "nakedui/core/view_state.h"
#include "nakedui/core/window.h"
#include "nakedui/graphics/font.h"
#include "raster/display_list_canvas.h"
#include "raster/renderer.h"
#include "text/directory_font_catalog.h"
#include "text/ttf_font_engine.h"

#include <android/asset_manager_jni.h>
#include <android/bitmap.h>
#include <android/log.h>
#include <chrono>
#include <map>
#include <utility>

namespace nui::android {
namespace {
// 唯一的跨线程路径是 platformWake。只保留 Application 级对象，绝不持有 Activity。
JavaVM* vm = nullptr;
jclass host = nullptr;
jmethodID wakeId, frameId, timerId, readId, writeId, publishId;
jobject assetRef = nullptr;
AAssetManager* assets = nullptr;
std::int64_t nextId = 0;

void fail(JNIEnv* env, const char* message) {
    if (!env->ExceptionCheck()) env->ThrowNew(env->FindClass("java/lang/IllegalStateException"), message);
}

JNIEnv* uiEnv() {
    JNIEnv* env = nullptr;
    if (!vm || vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) != JNI_OK) return nullptr;
    return env;
}

std::vector<uint8_t> readAsset(const std::string& name) {
    if (!assets || name.empty()) return {};
    std::unique_ptr<AAsset, decltype(&AAsset_close)> file(
        AAssetManager_open(assets, name.c_str(), AASSET_MODE_BUFFER), AAsset_close);
    if (!file) return {};
    const auto* data = static_cast<const uint8_t*>(AAsset_getBuffer(file.get()));
    if (!data) return {};
    return {data, data + AAsset_getLength64(file.get())};
}

struct ViewWindow final : Window {
    ViewWindow() { setFrameBorderVisible(false); }
};

struct Session {
    std::string pageId, viewId;
    std::unique_ptr<Page> page;
    ViewWindow window; // 先销毁控件树，回调捕获的 page 仍然有效
    ViewState state;
    bool scrollPending = false;
    std::vector<uint32_t> pixels;
    DisplayList list;
    Renderer renderer;
    uint64_t frameCount = 0, renderNs = 0, convertNs = 0;
    AndroidWindow& backend() { return *static_cast<AndroidWindow*>(window.nativeHandle()); }
    void releaseBuffer() {
        std::vector<uint32_t>().swap(pixels);
        list.clear();
        window.invalidateAll();
    }
};
std::map<int64_t, std::unique_ptr<Session>> views;
Session* lookup(int64_t id) {
    auto it = views.find(id);
    return it != views.end() ? it->second.get() : nullptr;
}
void publish(int64_t id, const std::string& value) {
    if (!lookup(id)) return;
    auto* env = uiEnv();
    jstring text = toJava(env, value);
    if (!text) return;
    env->CallStaticVoidMethod(host, publishId, static_cast<jlong>(id), text);
    env->DeleteLocalRef(text);
}
} // namespace

Window* windowFor(int64_t id) {
    auto* session = lookup(id);
    return session ? &session->window : nullptr;
}

std::string fromJava(JNIEnv* env, jstring str) {
    if (!str) return {};
    const jsize length = env->GetStringLength(str);
    const jchar* units = env->GetStringChars(str, nullptr);
    if (!units) return {};
    std::string out;
    out.reserve(length);
    // JNI 的 Modified UTF-8 不能直接用于四字节字符或内嵌 NUL。
    for (jsize i = 0; i < length; ++i) {
        uint32_t cp = units[i];
        if (cp >= 0xd800 && cp <= 0xdfff) {
            if (cp < 0xdc00 && i + 1 < length && units[i + 1] >= 0xdc00 && units[i + 1] <= 0xdfff)
                cp = 0x10000 + ((cp - 0xd800) << 10) + (units[++i] - 0xdc00);
            else cp = 0xfffd;
        }
        if (cp < 128) out += static_cast<char>(cp);
        else {
            if (cp < 0x800) out += static_cast<char>(0xc0 | (cp >> 6));
            else {
                if (cp < 0x10000) out += static_cast<char>(0xe0 | (cp >> 12));
                else {
                    out += static_cast<char>(0xf0 | (cp >> 18));
                    out += static_cast<char>(0x80 | ((cp >> 12) & 63));
                }
                out += static_cast<char>(0x80 | ((cp >> 6) & 63));
            }
            out += static_cast<char>(0x80 | (cp & 63));
        }
    }
    env->ReleaseStringChars(str, units);
    return out;
}

jstring toJava(JNIEnv* env, const std::string& text) {
    std::vector<jchar> out;
    out.reserve(text.size());
    for (uint32_t cp : decodeUtf8(text)) {
        if (cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff)) cp = 0xfffd;
        if (cp >= 0x10000) {
            cp -= 0x10000;
            out.push_back(0xd800 + (cp >> 10));
            cp = 0xdc00 + (cp & 1023);
        }
        out.push_back(static_cast<jchar>(cp));
    }
    return env->NewString(out.data(), static_cast<jsize>(out.size()));
}

bool registerAssetFont(const std::string& path) {
    auto data = readAsset(path);
    return !data.empty() && registerFontMemory(path, std::move(data));
}

Bitmap loadAssetBitmap(const std::string& path) {
    auto data = readAsset(path);
    return data.empty() ? Bitmap() : Bitmap::loadMemory(data.data(), data.size());
}

void wake() {
    if (!vm || !host) return;
    JNIEnv* env = uiEnv();
    const bool attach = env == nullptr;
    if (attach && vm->AttachCurrentThread(&env, nullptr) != JNI_OK) {
        __android_log_write(ANDROID_LOG_ERROR, "NakedUI", "Cannot attach task producer to JVM");
        return;
    }
    env->CallStaticVoidMethod(host, wakeId);
    if (attach) {
        if (env->ExceptionCheck()) env->ExceptionDescribe();
        vm->DetachCurrentThread();
    }
}
void postFrame() { if (host) uiEnv()->CallStaticVoidMethod(host, frameId); }
void scheduleTimer(int id, int delay) { uiEnv()->CallStaticVoidMethod(host, timerId, id, delay); }
std::string readClipboard() {
    auto* env = uiEnv();
    auto s = static_cast<jstring>(env->CallStaticObjectMethod(host, readId));
    if (!s) return {};
    auto text = fromJava(env, s);
    env->DeleteLocalRef(s);
    return text;
}
void writeClipboard(const std::string& text) {
    auto* env = uiEnv();
    auto s = toJava(env, text);
    if (!s) return;
    env->CallStaticVoidMethod(host, writeId, s);
    env->DeleteLocalRef(s);
}

#define NUI_JNI(name) JNICALL Java_org_nakedui_NakedUIView_##name
extern "C" {
JNIEXPORT void NUI_JNI(init)(JNIEnv* env, jclass type, jobject manager, jstring files, jint width,
                            jint height, jfloat scale, jfloat hz) {
    if (!host) {
        env->GetJavaVM(&vm);
        host = static_cast<jclass>(env->NewGlobalRef(type));
        assetRef = env->NewGlobalRef(manager);
        assets = AAssetManager_fromJava(env, assetRef);
        wakeId = env->GetStaticMethodID(type, "wake", "()V");
        frameId = env->GetStaticMethodID(type, "postFrame", "()V");
        timerId = env->GetStaticMethodID(type, "scheduleTimer", "(II)V");
        readId = env->GetStaticMethodID(type, "readClipboard", "()Ljava/lang/String;");
        writeId = env->GetStaticMethodID(type, "writeClipboard", "(Ljava/lang/String;)V");
        publishId = env->GetStaticMethodID(type, "publish", "(JLjava/lang/String;)V");
        if (env->ExceptionCheck()) return;
        static TtfFontEngine fonts(&directoryResolveFontFiles);
        setFontEngine(&fonts);
        Application::instance().theme().fontFamily = "Roboto";
    }
    configureScreen(width, height, scale, hz, fromJava(env, files));
    if (!Application::instance().init()) fail(env, "NakedUI initialization failed");
}

JNIEXPORT jlong NUI_JNI(create)(JNIEnv* env, jclass, jstring page, jstring view, jstring model, jstring snapshot) {
    const auto id = ++nextId;
    try {
        auto s = std::make_unique<Session>();
        s->pageId = fromJava(env, page);
        s->viewId = fromJava(env, view);
        s->page = createPage(s->pageId, s->viewId);
        if (!s->page) {
            fail(env, "Unknown NakedUI page or view identifier");
            return 0;
        }
        s->backend().id = id;
        s->window.setPopupPanelMode(Window::PopupPanelMode::Overlay);
        s->page->build(s->window, fromJava(env, model), [id](const std::string& value) {
            publish(id, value);
        });
        if (snapshot && s->page->acceptsSavedWidgets())
            s->scrollPending = s->state.restore(s->window, s->pageId, s->viewId, fromJava(env, snapshot));
        s->window.show();
        views.emplace(id, std::move(s));
        return id;
    } catch (const std::exception& error) {
        fail(env, error.what());
        return 0;
    }
}
JNIEXPORT void NUI_JNI(destroy)(JNIEnv*, jclass, jlong id) {
    auto entry = views.extract(id);
    if (entry) entry.mapped()->window.hide();
}
JNIEXPORT void NUI_JNI(setActive)(JNIEnv*, jclass, jlong id, jboolean active, jboolean detach) {
    if (auto* s = lookup(id)) {
        s->backend().attached = active;
        if (!active) {
            s->window.frameTouchCancel();
            s->window.setFocusWidget(nullptr);
        }
        if (detach) s->releaseBuffer();
        if (active) s->window.invalidateAll();
    }
}
JNIEXPORT void NUI_JNI(position)(JNIEnv*, jclass, jlong id, jint x, jint y, jfloat scale) {
    if (auto* s = lookup(id)) {
        s->backend().origin = Point(x, y);
        if (scale > 0 && scale != s->backend().scale) {
            s->backend().scale = scale;
            s->window.frameDpiChanged(scale);
            s->window.invalidateAll();
        }
    }
}
JNIEXPORT jboolean NUI_JNI(render)(JNIEnv* env, jclass, jlong id, jobject bitmap) {
    auto* s = lookup(id);
    if (!s || s->backend().isMinimized()) return false;
    AndroidBitmapInfo info{};
    if (AndroidBitmap_getInfo(env, bitmap, &info) != ANDROID_BITMAP_RESULT_SUCCESS ||
        info.format != ANDROID_BITMAP_FORMAT_RGBA_8888 || !info.width || !info.height ||
        info.width > 32768 || info.height > 32768 || info.stride < info.width * 4) {
        fail(env, "NakedUI requires a writable ARGB_8888 Bitmap");
        return false;
    }
    auto& backend = s->backend();
    const int w = static_cast<int>(info.width), h = static_cast<int>(info.height);
    const bool resized = s->pixels.empty() || backend.size.w != w || backend.size.h != h;
    if (!resized && !backend.dirty) return true;
    const auto start = std::chrono::steady_clock::now();
    if (resized) {
        s->pixels.resize(static_cast<size_t>(w) * h);
        backend.size = Size(w, h);
        s->window.frameResize(backend.size);
        s->window.invalidateAll();
    }
    backend.dirty = false;
    const bool full = s->window.beginFrame(backend.size);
    const auto& regions = s->window.frameDirtyRects();
    s->list.clear();
    DisplayListCanvas canvas(s->list, Rect(0, 0, w, h), backend.scale);
    s->window.framePaint(canvas, backend.size);
    auto surface = Surface::fromBuffer(s->pixels.data(), w, h, w, PixelFormat::BGRA8);
    s->renderer.render(surface, s->list, regions);
    const auto converted = std::chrono::steady_clock::now();
    void* target = nullptr;
    if (AndroidBitmap_lockPixels(env, bitmap, &target) != ANDROID_BITMAP_RESULT_SUCCESS) {
        s->window.endFrame();
        s->window.invalidateAll();
        fail(env, "Cannot lock Android Bitmap pixels");
        return false;
    }
    if (full) copyRgba(surface, target, info.stride, surface.bounds());
    else for (const auto& r : regions) copyRgba(surface, target, info.stride, r);
    const int status = AndroidBitmap_unlockPixels(env, bitmap);
    s->window.endFrame();
    if (status != ANDROID_BITMAP_RESULT_SUCCESS) {
        s->window.invalidateAll();
        fail(env, "Cannot unlock Android Bitmap pixels");
        return false;
    }
    if (s->scrollPending) {
        s->scrollPending = false;
        s->state.restoreScroll(s->window);
        s->window.invalidateAll();
    }
    const auto end = std::chrono::steady_clock::now();
    ++s->frameCount;
    s->renderNs += std::chrono::duration_cast<std::chrono::nanoseconds>(converted - start).count();
    s->convertNs += std::chrono::duration_cast<std::chrono::nanoseconds>(end - converted).count();
    return true;
}

JNIEXPORT jlongArray NUI_JNI(statistics)(JNIEnv* env, jclass, jlong id) {
    auto* s = lookup(id);
    if (!s) return nullptr;
    const jlong data[] = {jlong(s->frameCount), jlong(s->renderNs), jlong(s->convertNs), jlong(s->pixels.capacity() * 4)};
    auto result = env->NewLongArray(4);
    if (result) env->SetLongArrayRegion(result, 0, 4, data);
    return result;
}
JNIEXPORT jboolean NUI_JNI(dirty)(JNIEnv*, jclass, jlong id) {
    auto* s = lookup(id);
    return s && s->backend().dirty && !s->backend().isMinimized();
}
JNIEXPORT jboolean NUI_JNI(frame)(JNIEnv*, jclass, jdouble dt) { return tick(dt); }
JNIEXPORT void NUI_JNI(timer)(JNIEnv*, jclass, jint id) { runTimer(id); }
JNIEXPORT void NUI_JNI(drain)(JNIEnv*, jclass) { detail::dispatchDrain(); }
JNIEXPORT jboolean NUI_JNI(dismiss)(JNIEnv*, jclass, jlong id) {
    auto* window = windowFor(id);
    return window && window->dismissTopOverlay();
}
JNIEXPORT void NUI_JNI(receive)(JNIEnv* env, jclass, jlong id, jstring text) {
    if (auto* s = lookup(id)) s->page->receive(fromJava(env, text));
}
JNIEXPORT jstring NUI_JNI(save)(JNIEnv* env, jclass, jlong id, jboolean business) {
    auto* s = lookup(id);
    if (!s) return nullptr;
    auto data = business ? s->page->saveModel() : ViewState::save(s->window, s->pageId, s->viewId);
    if (data.size() > (business ? 16384u : 65536u)) {
        __android_log_write(ANDROID_LOG_WARN, "NakedUI", "Oversized view state skipped");
        return nullptr;
    }
    return toJava(env, data);
}
}
} // namespace nui::android
