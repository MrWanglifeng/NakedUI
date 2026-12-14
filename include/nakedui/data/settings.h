// NakedUI - 配置持久化（JSON 落地）
//
// 对齐 QSettings 里真正被用到的那一小块：按 key 存取值、读时给默认值、退出时落盘。
// 载体是库自带的 Json（对象 + 插入顺序稳定），文件是纯文本，出问题能手改。
//
//   nui::Settings& s = nui::Settings::instance();
//   s.loadDefault();                                  // %LOCALAPPDATA%\<appName>\settings.json
//   const Rect r = s.getRect("main/geometry", Rect(0, 0, 1280, 900));
//   s.setRect("main/geometry", window->geometry());
//   s.sync();                                          // 有改动才写盘
//
// 三条约定：
//   1. key 用 '/' 分段（写法对齐 QSettings），落到 JSON 里是嵌套对象；
//   2. 所有 get 都带默认值，读不到/类型不符一律返回默认值，不抛异常；
//   3. 只有在 set 之后 dirty() 才为真，sync() 才真的写盘——宿主随手 sync() 不会 IO 抖动。
#pragma once

#include "nakedui/graphics/geometry.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace nui {

class Settings {
public:
    static Settings& instance();

    // 指定文件并立即读取（不存在视为空配置，照样返回 true）。
    bool load(const std::string& path);
    // 用 %LOCALAPPDATA%\<Application::appName()>\settings.json；没有任何已知目录时返回 false。
    bool loadDefault();
    // 有改动才写盘。返回 false 表示没有改动或写失败。
    bool sync();
    // 强制写到指定路径（"导出设置"用），不影响当前 path。
    bool saveTo(const std::string& path) const;

    const std::string& path() const;
    bool dirty() const;
    void clear();

    // ---- 值 ----
    void set(const std::string& key, const std::string& value);
    void setInt(const std::string& key, long long value);
    void setDouble(const std::string& key, double value);
    void setBool(const std::string& key, bool value);
    void setRect(const std::string& key, const Rect& value);
    // 字符串列表（最近文件、列宽数组这类）
    void setStringList(const std::string& key, const std::vector<std::string>& values);

    std::string get(const std::string& key, const std::string& def = {}) const;
    long long getInt(const std::string& key, long long def = 0) const;
    double getDouble(const std::string& key, double def = 0.0) const;
    bool getBool(const std::string& key, bool def = false) const;
    Rect getRect(const std::string& key, const Rect& def = Rect()) const;
    std::vector<std::string> getStringList(const std::string& key) const;

    bool contains(const std::string& key) const;
    void remove(const std::string& key);

    ~Settings();

private:
    Settings();
    Settings(const Settings&) = delete;
    Settings& operator=(const Settings&) = delete;

    struct Impl;
    std::unique_ptr<Impl> impl_;   // Json 是内核内部头，公共头只留一个前向实现
};

} // namespace nui
