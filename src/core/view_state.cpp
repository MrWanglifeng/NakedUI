#include "nakedui/core/view_state.h"
#include "nakedui/core/widget.h"
#include "nakedui/data/json.h"
#include "nakedui/widgets/checkbox.h"
#include "nakedui/widgets/switch.h"
#include "nakedui/widgets/slider.h"
#include "nakedui/widgets/tabwidget.h"
#include "nakedui/widgets/virtuallist.h"
#include "nakedui/widgets/scrollview.h"
#include "nakedui/widgets/lineedit.h"
#include "nakedui/widgets/plaintextedit.h"

#include <cmath>
#include <cstdio>
#include <limits>
#include <map>
#include <unordered_set>

namespace nui {
namespace {
constexpr int kVersion = 1;
constexpr size_t kMaxBytes = 64 * 1024;
constexpr int kLineLimit = 4096, kPlainLimit = 16384;
using Index = std::map<std::string, Widget*>;

bool within(const JsonValue& value, int lo, int hi) {
    const double n = value.asNumber();
    return value.isNumber() && n >= lo && n <= hi && std::trunc(n) == n;
}

const char* kindOf(Widget& w) {
    if (dynamic_cast<CheckBox*>(&w)) return "check";
    if (dynamic_cast<Switch*>(&w)) return "switch";
    if (dynamic_cast<Slider*>(&w)) return "slider";
    if (dynamic_cast<TabWidget*>(&w)) return "tabs";
    if (dynamic_cast<VirtualList*>(&w)) return "list";
    if (dynamic_cast<ScrollView*>(&w)) return "scroll";
    if (auto* e = dynamic_cast<LineEdit*>(&w))
        return e->echoMode() == LineEdit::EchoMode::Normal && !e->isReadOnly() ? "line" : nullptr;
    if (auto* e = dynamic_cast<PlainTextEdit*>(&w)) return e->isReadOnly() ? nullptr : "plain";
    return nullptr;
}

Index indexTree(Widget& root, bool report) {
    Index out;
    size_t missing = 0, duplicates = 0;
    std::vector<Widget*> stack{&root};
    while (!stack.empty()) {
        Widget* w = stack.back();
        stack.pop_back();
        stack.insert(stack.end(), w->children().begin(), w->children().end());
        if (w->stateId().empty()) {
            if (kindOf(*w)) ++missing;
        } else {
            auto [it, unique] = out.emplace(w->stateId(), w);
            if (!unique) {
                it->second = nullptr; // 所有同名控件均跳过，包括先遇到的一个
                ++duplicates;
            }
        }
    }
    if (report && (missing || duplicates))
        std::fprintf(stderr, "NakedUI ViewState: skipped missing IDs=%zu, conflicting IDs=%zu\n", missing, duplicates);
    return out;
}

void putText(JsonValue& item, const std::string& text, int start, int end) {
    item.set("text", text);
    item.set("start", start);
    item.set("end", end);
}

JsonValue snapshot(Widget& w) {
    const char* kind = kindOf(w);
    if (!kind) return {};
    JsonValue item = JsonValue::object();
    item.set("id", w.stateId());
    item.set("kind", kind);
    if (auto* box = dynamic_cast<CheckBox*>(&w)) item.set("checked", box->isChecked());
    else if (auto* sw = dynamic_cast<Switch*>(&w)) item.set("checked", sw->isChecked());
    else if (auto* slider = dynamic_cast<Slider*>(&w)) item.set("value", slider->value());
    else if (auto* tabs = dynamic_cast<TabWidget*>(&w)) item.set("index", tabs->currentIndex());
    else if (auto* view = dynamic_cast<ScrollView*>(&w)) {
        item.set("x", view->scrollX());
        item.set("y", view->scrollY());
        if (auto* list = dynamic_cast<VirtualList*>(view)) item.set("index", list->currentIndex());
    } else if (auto* line = dynamic_cast<LineEdit*>(&w)) {
        if (line->text().size() > kLineLimit) return {};
        putText(item, line->text(), static_cast<int>(line->selectionStart()), static_cast<int>(line->selectionEnd()));
    } else if (auto* plain = dynamic_cast<PlainTextEdit*>(&w)) {
        if (plain->byteLength() > kPlainLimit) return {};
        putText(item, plain->plainText(), plain->selectionStart(), plain->selectionEnd());
        item.set("x", plain->scrollOffsetX());
        item.set("y", plain->scrollOffsetY());
    }
    return item;
}

bool textValid(const JsonValue& item, int limit) {
    if (!item["text"].isString()) return false;
    const auto& text = item["text"].asString();
    if (text.size() > static_cast<size_t>(limit)) return false;
    const int n = static_cast<int>(text.size());
    for (const char* key : {"start", "end"}) {
        if (!within(item[key], 0, n)) return false;
        const int pos = item[key].asInt();
        if (pos < n && (text[pos] & 0xc0) == 0x80) return false;
    }
    return item["start"].asInt() <= item["end"].asInt();
}

bool restoreValues(Widget& w, const JsonValue& item) {
    const auto& i = item["index"];
    if (auto* box = dynamic_cast<CheckBox*>(&w)) {
        if (item["checked"].isBool()) box->setChecked(item["checked"].asBool());
    } else if (auto* sw = dynamic_cast<Switch*>(&w)) {
        if (item["checked"].isBool()) sw->setChecked(item["checked"].asBool());
    } else if (auto* slider = dynamic_cast<Slider*>(&w)) {
        auto block = slider->valueChanged.block();
        if (within(item["value"], slider->minimum(), slider->maximum())) slider->setValue(item["value"].asInt());
    } else if (auto* tabs = dynamic_cast<TabWidget*>(&w)) {
        auto block = tabs->currentChanged.block();
        if (within(i, 0, tabs->count() - 1)) tabs->setCurrentIndex(i.asInt());
    } else if (auto* list = dynamic_cast<VirtualList*>(&w)) {
        auto block = list->currentChanged.block();
        if (!within(i, -1, list->itemCount() - 1)) return false;
        list->setCurrentIndex(i.asInt(), false);
    } else if (auto* line = dynamic_cast<LineEdit*>(&w)) {
        if (!textValid(item, kLineLimit)) return false;
        const auto& text = item["text"].asString();
        const auto& prior = line->text();
        const size_t a = line->readOnlyPrefix(), b = line->readOnlySuffix();
        if (text.size() < a + b || prior.size() < a + b ||
            text.compare(0, a, prior, 0, a) ||
            text.compare(text.size() - b, b, prior, prior.size() - b, b)) return false;
        auto block = line->textChanged.block();
        line->setText(text);
        line->selectRange(item["start"].asInt(), item["end"].asInt());
    } else if (auto* plain = dynamic_cast<PlainTextEdit*>(&w)) {
        if (!textValid(item, kPlainLimit)) return false;
        auto text = plain->textChanged.block();
        auto cursor = plain->cursorPositionChanged.block();
        auto selection = plain->selectionChanged.block();
        plain->setPlainText(item["text"].asString());
        plain->selectRange(item["start"].asInt(), item["end"].asInt());
    }
    return true;
}
} // namespace

std::string ViewState::save(Widget& root, const std::string& pageId, const std::string& viewId) {
    if (pageId.empty() || viewId.empty()) return {};
    JsonValue result = JsonValue::object();
    result.set("version", kVersion);
    result.set("page", pageId);
    result.set("view", viewId);
    JsonValue widgets = JsonValue::array();
    size_t used = result.dump(0).size() + 32;
    for (const auto& [id, w] : indexTree(root, true)) {
        if (!w) continue;
        auto item = snapshot(*w);
        if (item.isNull()) continue;
        const size_t bytes = item.dump(0).size() + 1;
        if (used + bytes > kMaxBytes) {
            std::fprintf(stderr, "NakedUI ViewState: snapshot budget reached, control skipped\n");
            continue;
        }
        used += bytes;
        widgets.push(std::move(item));
    }
    result.set("widgets", std::move(widgets));
    auto data = result.dump(0);
    return data.size() <= kMaxBytes ? data : std::string{};
}

bool ViewState::restore(Widget& root, const std::string& pageId, const std::string& viewId, const std::string& data) {
    pendingScroll_.clear();
    if (data.empty() || data.size() > kMaxBytes || pageId.empty() || viewId.empty()) return false;
    std::string error;
    const JsonValue result = JsonValue::parse(data, &error);
    const auto& items = result["widgets"];
    if (!error.empty() || !within(result["version"], kVersion, kVersion) ||
        result["page"].asString() != pageId || result["view"].asString() != viewId || !items.isArray()) return false;
    const auto tree = indexTree(root, true);
    std::unordered_set<std::string> seen, conflicts;
    for (size_t j = 0; j < items.size(); ++j) {
        const auto& id = items.at(j)["id"].asString();
        if (id.empty() || !items.at(j)["kind"].isString()) return false;
        if (!seen.insert(id).second) conflicts.insert(id);
    }
    if (!conflicts.empty()) std::fprintf(stderr, "NakedUI ViewState: duplicate snapshot IDs skipped\n");
    for (size_t j = 0; j < items.size(); ++j) {
        const auto& item = items.at(j);
        const auto& id = item["id"].asString();
        auto it = tree.find(id);
        if (it == tree.end() || !it->second || conflicts.count(id)) continue;
        Widget& w = *it->second;
        const char* kind = kindOf(w);
        if (!kind || item["kind"].asString() != kind || !restoreValues(w, item)) continue;
        if (within(item["x"], 0, std::numeric_limits<int>::max()) &&
            within(item["y"], 0, std::numeric_limits<int>::max()))
            pendingScroll_[id] = {item["x"].asInt(), item["y"].asInt()};
    }
    return true;
}

void ViewState::restoreScroll(Widget& root) {
    if (pendingScroll_.empty()) return;
    const auto tree = indexTree(root, false);
    for (const auto& [id, offset] : pendingScroll_) {
        auto it = tree.find(id);
        if (it == tree.end() || !it->second) continue;
        if (auto* view = dynamic_cast<ScrollView*>(it->second)) {
            auto block = view->scrolled.block();
            view->setScrollOffset(offset.first, offset.second);
        } else if (auto* edit = dynamic_cast<PlainTextEdit*>(it->second))
            edit->setScrollOffset(offset.first, offset.second);
    }
    pendingScroll_.clear();
}
} // namespace nui
