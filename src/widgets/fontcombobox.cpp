#include "nakedui/widgets/fontcombobox.h"

#include "motion_util.h"
#include "nakedui/core/layout.h"
#include "nakedui/graphics/canvas.h"
#include "nakedui/widgets/lineedit.h"
#include "nakedui/widgets/popover.h"
#include "nakedui/widgets/virtuallist.h"

#include <algorithm>
#include <utility>

namespace nui {
namespace {

std::string foldAscii(std::string value) {
    for (char& ch : value) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    }
    return value;
}

class FontRow final : public Widget {
public:
    FontRow() : Widget(nullptr) {}
    std::string family;
    bool current = false;
    bool hovered_ = false;
    float hover01_ = 0.f;

    void enterEvent() override {
        hovered_ = true;
        detail::animate01(this, hover01_, true, Motion{theme().motionFastMs, ease::outCubic()});
        update();
    }
    void leaveEvent() override {
        hovered_ = false;
        detail::animate01(this, hover01_, false, Motion{theme().motionFastMs, ease::outCubic()});
        update();
    }
    int shadowExtent() const override { return dp(10); }
    bool focusGlow(FocusGlowSpec& out) const override {
        if (!isVisible() || !isEnabled()) return false;
        const float strength = hover01_ * 0.45f;
        if (strength <= 0.001f) return false;
        const Color glow = theme().focusRing;
        if (glow.a <= 0) return false;
        out.rect = rect();
        out.radius = 4;
        out.color = glow;
        out.strength = std::min(strength, 0.95f);
        return true;
    }

    void paint(Canvas& canvas) override {
        const Color h = theme().controlHover;
        if (current) {
            // 与 focusGlow 的 out.radius = 4 同口径：Canvas 圆角传逻辑 dp。
            canvas.fillRoundRect(rect(), 4, h);
        } else if (hover01_ > 0.001f) {
            const Color to = h.withAlpha(static_cast<int>(static_cast<float>(h.a) * 0.65f));
            canvas.fillRoundRect(rect(), 4, detail::mix01(Color(h.r, h.g, h.b, 0), to, hover01_));
        }
        FontSpec font;
        font.family = family;
        font.pointSize = theme().fontNormal;
        canvas.setFont(font);
        canvas.drawText(rect().adjusted(dp(12), 0, -dp(12), 0), family,
                        theme().textPrimary, AlignLeft | AlignVCenter);
    }
};

class FontList final : public Widget {
public:
    FontList(std::vector<std::string> families, const std::vector<std::string>& recent,
             const std::string& selected)
        : Widget(nullptr), families_(std::move(families)), selected_(selected) {
        for (auto it = recent.rbegin(); it != recent.rend(); ++it) {
            const auto found = std::find(families_.begin(), families_.end(), *it);
            if (found != families_.end()) std::rotate(families_.begin(), found, found + 1);
        }
        auto layout = std::make_unique<Layout>(Layout::Vertical, Margins(0), 6);
        search_ = new LineEdit(this);
        search_->setPlaceholder("搜索字体");
        list_ = new VirtualList(this);
        list_->setAccessibleLabel("字体列表");
        list_->setRowHeight(36);
        list_->setItemFactory([] { return new FontRow; });
        list_->setItemBinder([this](Widget* widget, int index) {
            auto& row = static_cast<FontRow&>(*widget);
            row.family = families_[matches_[static_cast<size_t>(index)]];
            row.current = index == list_->currentIndex();
        });
        list_->currentChanged.connect([this](int) {
            list_->refreshRows(list_->firstVisibleRow(), list_->lastVisibleRow() - 1);
        });
        list_->itemClicked.connect([this](int row) { choose(row); });
        list_->itemActivated.connect([this](int row) { choose(row); });
        search_->textChanged.connect([this](const std::string& text) { filter(text); });
        search_->returnPressed.connect([this] { choose(list_->currentIndex()); });
        layout->addWidget(search_);
        layout->addWidget(list_, 1);
        setLayout(std::move(layout));
        filter({});
    }

    Size sizeHint() const override { return Size(dp(292), dp(348)); }
    // 点到面板空白处（搜索框与列表之外，或列表行下方空白）也收起面板
    bool mousePressEvent(MouseEvent& event) override {
        if (event.button() == MouseButton::Left) {
            const Point p = event.pos();
            if (!search_ || !search_->geometry().contains(p)) {
                cancelled.emit();
                event.accept();
                return true;
            }
        }
        return Widget::mousePressEvent(event);
    }
    bool keyPressEvent(KeyEvent& event) override {
        if (search_->hasFocus() && (event.key() == Key_Up || event.key() == Key_Down) && list_->itemCount() > 0) {
            list_->setCurrentIndex(event.key() == Key_Down
                ? std::max(0, list_->currentIndex()) : list_->itemCount() - 1);
            list_->setFocus();
            event.accept();
            return true;
        }
        return false;
    }
    Signal<std::string> chosen;
    Signal<> cancelled;

private:
    void filter(const std::string& text) {
        const std::string query = foldAscii(text);
        matches_.clear();
        int initial = -1;
        for (size_t i = 0; i < families_.size(); ++i) {
            if (foldAscii(families_[i]).find(query) == std::string::npos) continue;
            if (families_[i] == selected_) initial = static_cast<int>(matches_.size());
            matches_.push_back(i);
        }
        list_->setItemCount(static_cast<int>(matches_.size()));
        list_->setAccessibleRows([this](int row) { return families_[matches_[static_cast<size_t>(row)]]; });
        list_->setCurrentIndex(initial >= 0 ? initial : matches_.empty() ? -1 : 0);
        list_->refreshRows(0, static_cast<int>(matches_.size()) - 1);
    }

    void choose(int row) {
        if (row >= 0 && row < static_cast<int>(matches_.size())) {
            chosen.emit(families_[matches_[static_cast<size_t>(row)]]);
        }
    }

    std::vector<std::string> families_;
    std::vector<size_t> matches_;
    std::string selected_;
    LineEdit* search_ = nullptr;
    VirtualList* list_ = nullptr;
};

} // namespace

FontComboBox::FontComboBox(Widget* parent) : Button("选择字体 ▾", parent) {
    clicked.connect([this] { openPopup(); });
}

FontComboBox::~FontComboBox() { closePopup(); }

void FontComboBox::setCurrentFamily(std::string family) {
    if (family_ == family) return;
    family_ = std::move(family);
    setText(family_.empty() ? "选择字体 ▾" : family_ + " ▾");
}

void FontComboBox::openPopup() {
    if (isPopupOpen() || !window()) return;
    auto* content = new FontList(installedFontFamilies(), recent_, family_);
    popup_ = Popover::popup(this, content);
    if (!popup_) {
        delete content;
        return;
    }
    popupLife_ = popup_->guard();
    content->cancelled.connect(guard(), [this]() { closePopup(); });
    content->chosen.connect(guard(), [this](const std::string& family) {
        const bool changed = family != family_;
        setCurrentFamily(family);
        std::erase(recent_, family);
        recent_.insert(recent_.begin(), family);
        if (recent_.size() > 8) recent_.resize(8);
        closePopup();
        if (changed) familyChanged.emit(family);
    });
}

void FontComboBox::closePopup() {
    if (!isPopupOpen()) return;
    Popover* popup = std::exchange(popup_, nullptr);
    popupLife_ = {};
    popup->dismiss();
}

} // namespace nui
