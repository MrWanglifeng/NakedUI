#pragma once

#include <jni.h>
#include <cstdint>
#include <string>

namespace nui { class Window; }
namespace nui::android {
// 仅主线程访问。句柄单调分配，失效句柄不能再次命中新视图。
Window* windowFor(std::int64_t id);
std::string fromJava(JNIEnv* env, jstring input);
jstring toJava(JNIEnv* env, const std::string& input);
}
