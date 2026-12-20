// NakedUI 独立组件示例 —— 公共入口
//
// 每个可执行程序只编译同一个 app_main.cpp，通过 DEMO_PAGE / DEMO_ID 宏指定页面与标题。
// 这样新增一个组件示例只需要在页面文件里实现 builder，并在 CMakeLists.txt 增加一个 target。
#include "demo_app.h"
#include "pages.h"

#include <windows.h>

#ifndef DEMO_PAGE
#define DEMO_PAGE demo::makeButtonsPage
#endif
#ifndef DEMO_ID
#define DEMO_ID buttons
#endif

#define DEMO_STR_INNER(x) #x
#define DEMO_STR(x) DEMO_STR_INNER(x)

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) {
    return demo::runStandalone(DEMO_STR(DEMO_ID), "NakedUI 组件示例 · " DEMO_STR(DEMO_ID),
                               DEMO_PAGE);
}