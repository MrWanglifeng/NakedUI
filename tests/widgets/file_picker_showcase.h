#pragma once

namespace nui { class Panel; class Window; }
namespace gallery {
nui::Panel* makeDialogShowcase();
nui::Panel* makeEffectsShowcase(nui::Window& window);
nui::Panel* makeWorkspaceShowcase();
}
