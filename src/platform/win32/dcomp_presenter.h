// NakedUI Win32 后端：DirectComposition + D3D11 透明合成呈现器
//
// 仅用于启用 Windows 11 原生 Acrylic 的普通顶层窗口：
// CPU 光栅结果（32bpp 预乘 BGRA，允许背景像素 alpha < 255）上传到 D3D11 纹理，
// 再通过 composition swap chain 交给 DWM 合成；透明像素处透出系统 Acrylic 材质。
// 普通窗口仍走 ScreenTarget + GDI BitBlt，不受影响。
#pragma once

#include "nakedui/graphics/surface.h"

#include <windows.h>

#include <d3d11.h>
#include <dxgi1_3.h>
#include <dcomp.h>

#include <vector>

namespace nui {
namespace win32 {

class DcompPresenter {
public:
    DcompPresenter() = default;
    ~DcompPresenter();

    DcompPresenter(const DcompPresenter&) = delete;
    DcompPresenter& operator=(const DcompPresenter&) = delete;

    // 创建设备、DirectComposition 目标与视觉树；交换链在首次 present 时按尺寸创建。
    bool initialize(HWND hwnd);
    void release();
    bool valid() const { return device_ != nullptr && context_ != nullptr && dcomp_ != nullptr && target_ != nullptr; }

    // 把预乘 BGRA 表面提交到交换链并呈现。尺寸变化时用 ResizeBuffers 原地调整，
    // 不解除 visual 与交换链的绑定，避免透明窗口在缩放时出现空帧闪烁。
    bool present(const Surface& surface);
    bool present(const Surface& surface, const std::vector<Rect>& dirtyRects);

    // 设备丢失或交换链失效时重建。
    bool recreate(HWND hwnd);
    int width() const { return width_; }
    int height() const { return height_; }

private:
    bool createSwapChain(int width, int height);
    bool resizeSwapChain(int width, int height);
    bool createStagingTexture(int width, int height);
    bool attachVisual();
    void releaseSizeDependent();
    bool upload(const Surface& surface, const std::vector<Rect>& dirtyRects);

    HWND hwnd_ = nullptr;
    ID3D11Device* device_ = nullptr;
    ID3D11DeviceContext* context_ = nullptr;
    IDXGISwapChain1* swapChain_ = nullptr;
    ID3D11Texture2D* staging_ = nullptr;
    IDCompositionDevice* dcomp_ = nullptr;
    IDCompositionTarget* target_ = nullptr;
    IDCompositionVisual* visual_ = nullptr;
    bool visualAttached_ = false;
    int width_ = 0;
    int height_ = 0;
};

} // namespace win32
} // namespace nui