# 基础设施层落地记录（2026-12-14）

> 对应 OnePDF 侧 `docs/NakedUI-INFRA-ADDITIONS.md` 的第 1～7 项。本文只记**已经进库的东西**：
> 文件、接口、定下的语义、验过的口径。没进库的在第 5 节列清楚，避免后面当成"已支持"。

## 一、分层（照旧守边界）

```
include/nakedui/{dispatch,guard,signal,file,settings,file_watcher}.h   公共头，零平台依赖
        ↓
src/core/{dispatch,file,settings}.cpp                                  队列 / 文件 / 配置，只用标准库
        ↓
src/platform/platform.h    platformWake() / platformProcessEvents()    平台只负责"把泵踢醒"
        ↓
src/platform/win32/win32_backend.cpp   PostThreadMessageW(WM_NULL) + 消息泵里 dispatchDrain()
```

关键取舍：**队列在内核，唤醒在平台**。内核对"怎么叫醒一条睡在 MsgWait 里的线程"一无所知，
平台对"队列里排了什么"也一无所知，两边只靠两个自由函数说话。这样 Android 后端只要实现
`platformWake()`（`ALooper_wake`）就能白拿整套投递能力。

## 二、新增的公共接口

### 2.1 跨线程投递 `nakedui/dispatch.h`

```cpp
enum class ConnectionType { Direct, Queued, Blocking, Unique };

void  markUiThread();              // Application::init() 内部调用
bool  isUiThread();
void  post(std::function<void()>);                       // 异步，排到当前消息之后
void  postUnique(std::uint64_t key, std::function<void()>); // 同 key 只留最后一份
void  invokeSync(std::function<void()>);                 // 阻塞等 UI 线程执行完
std::uint64_t nextTaskKey();
void  processEvents();                                   // 主动泵一轮（Application::processEvents）
```

平台侧新增：

```cpp
void platformWake();            // 任意线程可调，只做 PostThreadMessageW(ui, WM_NULL)
void platformProcessEvents();   // 同步泵一轮消息 + 定时器 + 队列，带 thread_local 重入保护
```

### 2.2 生命周期守卫 `nakedui/guard.h`

```cpp
class Guard {                 // 可拷贝的 atomic 令牌，跨线程只读
    static Guard make();
    bool alive() const;
    void reset();
};
class Trackable {             // 继承即有 guard()，析构自动置位
    const Guard& guard() const;
};
class Connection {            // RAII 断连（Signal 先死也安全，靠 weak_ptr）
    void disconnect();
};
```

`Widget` 已改成 `class Widget : public Trackable`，所以**每个控件天然带 guard()**。
`Signal` 新增：

```cpp
int connect(Slot, ConnectionType);
int connect(const Guard&, Slot, ConnectionType = Direct);
Connection scopedConnect(Slot, ConnectionType = Direct);
Connection scopedConnect(const Guard&, Slot, ConnectionType = Direct);
```

### 2.3 其它

| 头 | 内容 |
|---|---|
| `file_watcher.h` | `FileWatcher`：700ms 轮询 (mtime, size)，`Signal<const std::string&> changed`。轮询而不是 `ReadDirectoryChangesW`：不引入后台线程/句柄生命周期，文档类应用只要"变没变"。 |
| `file.h` | `nui::file::{readAll, writeAll, writeAllAtomic, exists, isFile, isDirectory, removeFile, makeDirs, modifiedTimeMs, fileSize, listDir, knownFolder, join, parentDir, fileName, fileTitle, extension, absolute}` |
| `settings.h` | `Settings`：`/` 分段 key、`get/set` 六种类型、`remove`、`dirty/sync`、`loadDefault()` → `%LOCALAPPDATA%\<appName>\settings.json` |
| `application.h` | `aboutToQuit`（`exec()` 返回前发一次，且先泵空队列）、`processEvents()`、`setAppName/appName()` |
| `timer.h` | `static Timer::singleShot(ms, fn)` |
| `event.h` / `widget.h` / `window.h` | `DropEvent`、`Widget::dropEvent(DropEvent&)`、`Window::dropFiles(files, clientPos)`；平台侧 `DragAcceptFiles` + `WM_DROPFILES` |

## 三、定下的语义（写在这里，别在别处再讨论一遍）

1. **UI 线程 post 也不内联执行**：等价 `QTimer(0)`。理由：在 paint、在遍历控件的循环里
   post 是常态，内联执行会当场重入。
2. **`invokeSync` 在 UI 线程上退化为直调**，否则就是自己等自己。
3. **`postUnique` 的 key 是 `uint64`**，0 表示"不合并"。合并只摘换成"还没跑"的那一份，
   位置与顺序不变；跑完之后同一个 key 可以再用。
4. **空 Guard ≠ 永久有效**：`connect(Guard{}, ...)` 表示"不要守卫"（内部 `guarded=false`），
   `connect(g, ...)` 里 g 已失效则连接永远不触发。这样漏传/传错都不会变成永久连接。
5. **Queued/Blocking 需要拷贝实参**：实参不可拷贝时编译期退化为 Direct（`kCopyable` 折叠表达式），
   不会偷偷丢参数。
6. **Unique 连接的合并 key 在 connect 时分配一次**，不是每次 emit 换一个。
7. **模态期间不接受拖入**（`dropFiles` 直接拒），拖放不改变 hover/焦点/抓取状态。
8. **`aboutToQuit` 之前先 `dispatchDrain()`**：退出前的最后一次投递不会被"存好盘又改回去"。

## 四、验收

```powershell
& "D:\CppToolchain\Ninja_V1.13.2\ninja.exe" -C build          # 零告警
.\build\nakedui_bench.exe --verify                            # 0 / 8294400 px differ
.\build\ut\dispatch_test.exe                                  # 新增，fails=0
# 41 套单测全绿（含新增 dispatch_test；treeview_test 的箭头断言已改成兼容 FillPath）
```

`tests/dispatch_test.cpp` 覆盖 9 组：

| 组 | 断言要点 |
|---|---|
| 线程判定 | 主线程 true / 工作线程 false |
| post | 不在工作线程内联、泵一轮后在 UI 线程跑 |
| 顺序与合并 | FIFO；同 key 只跑最后一份；跑完 key 可复用 |
| invokeSync | 工作线程能拿到结果、执行发生在 UI 线程；UI 线程上退化为直调 |
| 连接类型 | Queued 不内联、Direct 内联、Blocking 退化、Unique 连发三次只跑一次 |
| 守卫 | 失效后不触发并从表里剔除；**排队期间对象死掉的任务自动作废**；Trackable 析构即失效 |
| Connection | 作用域结束自动断连；Signal 先析构不崩 |
| Settings | 六种类型往返、缺 key / 类型不符返回默认值、remove、脏标记 |
| 文件工具 | 原子写、大小、**修改时间换算**、列目录过滤、FileWatcher 只在真变时报一次 |

改这一版时踩到的两个真坑（已修，留档）：

- `nui::fs` 与宿主的 `namespace fs = std::filesystem;` 撞车（`using namespace nui` 之后直接歧义），
  改名 `nui::file`。
- `file_clock` 的纪元是**实现自定义**的：硬编码 `11644473600`（1601 偏移）在 MSVC STL 上对，
  换个编译单元/标准库就算出 `-4640441104`。改成运行时用 `file_clock::now() - system_clock::now()`
  对一次纪元偏移，之后所有时间戳共用。

## 五、明确**没有**做的（别当成已支持）

| 项 | 原因 / 后续怎么接 |
|---|---|
| 事件对象 + `installEventFilter` + `postEvent(Event)` | 要改 `Window::framePointer/frameKeyPress` 的主派发路径，牵动 hover/焦点/抓取三条状态机；建议单独立项，配一轮视觉回归 |
| `IDropTarget`（带悬停反馈的 OLE 拖放） | 现只覆盖 `WM_DROPFILES`（松手才来）。`Widget::dropEvent` 的签名不变，接上后不用改业务代码 |
| 剪贴板图片/文件格式 + `clipboardChanged` | 文本已在平台层（`platformClipboardText/SetText`）给 `LineEdit` 用，但没公开；图片要 `ImageRef ↔ DIBV5` 转换 |
| 模型区间通知（`dataChanged(区间, roles)`） | 要同时改 `table_model` / `tree_model` / `view` 三处刷新路径，收益在"几万行改一格"，排后 |
| `Canvas::pushTransform/popTransform` | 变换栈会贯穿 `toDevice/clipRect/visible()`，属于渲染层（在 OnePDF 的渲染层清单里），不适合与基础设施同批 |
| macOS/Linux 后端 | `platformWake` / `platformProcessEvents` 两个函数即可接 |
