#include "nakedui/data/settings.h"

#include "json.h"

#include "nakedui/core/application.h"
#include "nakedui/data/file.h"

#include <utility>

namespace nui {

struct Settings::Impl {
    Json root = Json::object();
    std::string path;
    bool dirty = false;
};

namespace {

// "/" 分段 → 逐层取（缺哪层补哪层）。空 key 直接返回根。
void splitKey(const std::string& key, std::vector<std::string>& out) {
    out.clear();
    std::string cur;
    for (const char c : key) {
        if (c == '/') {
            if (!cur.empty()) out.push_back(std::move(cur));
            cur.clear();
        } else {
            cur.push_back(c);
        }
    }
    if (!cur.empty()) out.push_back(std::move(cur));
}

// 读：只读，不创建
const Json* findValue(const Json& root, const std::string& key) {
    std::vector<std::string> parts;
    splitKey(key, parts);
    if (parts.empty()) return nullptr;
    const Json* node = &root;
    for (const std::string& p : parts) {
        if (!node->isObject() || !node->contains(p)) return nullptr;
        node = &(*node)[p];
    }
    return node;
}

// 写：沿途补对象
Json& ensureValue(Json& root, const std::string& key) {
    std::vector<std::string> parts;
    splitKey(key, parts);
    if (parts.empty()) return root;
    Json* node = &root;
    for (std::size_t i = 0; i + 1 < parts.size(); ++i) {
        Json& next = (*node)[parts[i]];
        if (!next.isObject()) next = Json::object();
        node = &next;
    }
    Json& leaf = (*node)[parts.back()];
    return leaf;
}

void removeValue(Json& root, const std::string& key) {
    std::vector<std::string> parts;
    splitKey(key, parts);
    if (parts.empty() || !root.isObject()) return;
    Json* node = &root;
    for (std::size_t i = 0; i + 1 < parts.size(); ++i) {
        if (!node->isObject() || !node->contains(parts[i])) return;
        node = &(*node)[parts[i]];
        if (!node->isObject()) return;
    }
    // Json 没有 erase：重建一份去掉该键的对象（配置项很少，代价可忽略）
    Json rebuilt = Json::object();
    for (const auto& kv : node->members()) {
        if (kv.first == parts.back()) continue;
        rebuilt[kv.first] = kv.second;
    }
    *node = std::move(rebuilt);
}

} // namespace

Settings::Settings() : impl_(std::make_unique<Impl>()) {}
Settings::~Settings() = default;

Settings& Settings::instance() {
    static Settings s;
    return s;
}

bool Settings::load(const std::string& path) {
    impl_->path = path;
    impl_->root = Json::object();
    impl_->dirty = false;

    bool ok = false;
    const std::string text = file::readAll(path, &ok);
    if (!ok || text.empty()) return true;   // 文件不存在 = 空配置，不是错误

    Json parsed = Json::parse(text);
    if (!parsed.isDiscarded() && parsed.isObject()) impl_->root = std::move(parsed);
    // 解析失败：保留空配置继续跑（坏文件不该让程序起不来），下次 sync 会覆盖它
    return true;
}

bool Settings::loadDefault() {
    const std::string dir = file::knownFolder("LocalAppData");
    const std::string& app = Application::instance().appName();
    if (dir.empty() || app.empty()) return false;
    return load(file::join(file::join(dir, app), "settings.json"));
}

bool Settings::sync() {
    if (!impl_->dirty || impl_->path.empty()) return false;
    const std::string text = impl_->root.dump(2);
    if (!file::writeAllAtomic(impl_->path, text)) return false;
    impl_->dirty = false;
    return true;
}

bool Settings::saveTo(const std::string& path) const {
    return file::writeAllAtomic(path, impl_->root.dump(2));
}

const std::string& Settings::path() const { return impl_->path; }
bool Settings::dirty() const { return impl_->dirty; }

void Settings::clear() {
    impl_->root = Json::object();
    impl_->dirty = true;
}

void Settings::set(const std::string& key, const std::string& value) {
    ensureValue(impl_->root, key) = Json(value);
    impl_->dirty = true;
}

void Settings::setInt(const std::string& key, long long value) {
    ensureValue(impl_->root, key) = Json(value);
    impl_->dirty = true;
}

void Settings::setDouble(const std::string& key, double value) {
    ensureValue(impl_->root, key) = Json(value);
    impl_->dirty = true;
}

void Settings::setBool(const std::string& key, bool value) {
    ensureValue(impl_->root, key) = Json(value);
    impl_->dirty = true;
}

void Settings::setRect(const std::string& key, const Rect& value) {
    Json& leaf = ensureValue(impl_->root, key);
    leaf = Json::object();
    leaf["x"] = Json(value.x);
    leaf["y"] = Json(value.y);
    leaf["w"] = Json(value.w);
    leaf["h"] = Json(value.h);
    impl_->dirty = true;
}

void Settings::setStringList(const std::string& key, const std::vector<std::string>& values) {
    Json arr = Json::array();
    for (const std::string& v : values) arr.push_back(Json(v));
    ensureValue(impl_->root, key) = std::move(arr);
    impl_->dirty = true;
}

std::string Settings::get(const std::string& key, const std::string& def) const {
    const Json* v = findValue(impl_->root, key);
    return v && v->isString() ? v->asString() : def;
}

long long Settings::getInt(const std::string& key, long long def) const {
    const Json* v = findValue(impl_->root, key);
    return v && v->isNumber() ? v->asInt() : def;
}

double Settings::getDouble(const std::string& key, double def) const {
    const Json* v = findValue(impl_->root, key);
    return v && v->isNumber() ? v->asNumber() : def;
}

bool Settings::getBool(const std::string& key, bool def) const {
    const Json* v = findValue(impl_->root, key);
    return v && v->isBool() ? v->asBool() : def;
}

Rect Settings::getRect(const std::string& key, const Rect& def) const {
    const Json* v = findValue(impl_->root, key);
    if (!v || !v->isObject()) return def;
    if (!v->contains("w") || !v->contains("h")) return def;
    return Rect(static_cast<int>((*v)["x"].asInt()), static_cast<int>((*v)["y"].asInt()),
                static_cast<int>((*v)["w"].asInt()), static_cast<int>((*v)["h"].asInt()));
}

std::vector<std::string> Settings::getStringList(const std::string& key) const {
    std::vector<std::string> out;
    const Json* v = findValue(impl_->root, key);
    if (!v || !v->isArray()) return out;
    out.reserve(v->size());
    for (const Json& item : v->items()) {
        if (item.isString()) out.push_back(item.asString());
    }
    return out;
}

bool Settings::contains(const std::string& key) const { return findValue(impl_->root, key) != nullptr; }

void Settings::remove(const std::string& key) {
    removeValue(impl_->root, key);
    impl_->dirty = true;
}

} // namespace nui
