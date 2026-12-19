#pragma once
#include "nakedui/widgets/filedialog.h"

namespace nui::files {
void installBrowser(Dialog&, FileDialogOptions, std::function<void(std::vector<std::string>)>);
}
