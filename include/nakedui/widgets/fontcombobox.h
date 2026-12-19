#pragma once

#include "nakedui/widgets/button.h"

#include <vector>

namespace nui {

class Popover;

class FontComboBox : public Button {
public:
    explicit FontComboBox(Widget* parent = nullptr);
    ~FontComboBox() override;

    const std::string& currentFamily() const { return family_; }
    void setCurrentFamily(std::string family);
    void openPopup();
    void closePopup();
    bool isPopupOpen() const { return popupLife_.alive(); }

    // 只在用户选中另一个字体家族时发出。
    Signal<std::string> familyChanged;

private:
    std::string family_;
    std::vector<std::string> recent_;
    Guard popupLife_;
    Popover* popup_ = nullptr;
};

} // namespace nui
