#include "bridge.h"
#include "nakedui/core/window.h"

namespace nui::android {
extern "C" JNIEXPORT jint JNICALL
Java_org_nakedui_TouchBridge_point(JNIEnv*, jclass, jlong id, jint action, jint pointer, jint x,
                                  jint y, jint slop, jboolean doubleTap) {
    auto* window = windowFor(id);
    if (!window || action < 0 || action > static_cast<int>(TouchAction::Cancel))
        return static_cast<jint>(TouchResponse::Ignored);
    return static_cast<jint>(window->frameTouch(
        {static_cast<TouchAction>(action), pointer, {x, y}, slop, doubleTap != JNI_FALSE}));
}

extern "C" JNIEXPORT void JNICALL
Java_org_nakedui_TouchBridge_scroll(JNIEnv* env, jclass, jlong id, jint x, jint y, jintArray consumed) {
    auto* window = windowFor(id);
    if (!window || !consumed || env->GetArrayLength(consumed) < 2) return;
    const Point delta = window->frameTouchScroll({x, y});
    const jint result[] = {delta.x, delta.y};
    env->SetIntArrayRegion(consumed, 0, 2, result);
}
} // namespace nui::android
