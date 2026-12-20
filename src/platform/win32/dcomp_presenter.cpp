#include "platform/win32/dcomp_presenter.h"

#include <algorithm>
#include <cstring>

namespace nui {
namespace win32 {

namespace {

template <typename T>
void releaseCom(T*& p) {
    if (p) {
        p->Release();
        p = nullptr;
    }
}

// MinGW 的 dcomp.h 只声明接口，不导出该 IID 常量；直接给出定义避免依赖 libuuid。
const GUID kIID_IDCompositionDevice = {
    0xc37ea93a, 0xe7aa, 0x450d, {0xb1, 0x6f, 0x97, 0x46, 0xcb, 0x04, 0x07, 0xf3}};

} // namespace

DcompPresenter::~DcompPresenter() { release(); }

void DcompPresenter::releaseSizeDependent() {
    releaseCom(staging_);
    if (visual_ && swapChain_) {
        visual_->SetContent(nullptr);
    }
    if (swapChain_) {
        if (visual_ && dcomp_ && visualAttached_) dcomp_->Commit();
        swapChain_->Release();
        swapChain_ = nullptr;
    }
    visualAttached_ = false;
    width_ = 0;
    height_ = 0;
}

void DcompPresenter::release() {
    releaseSizeDependent();
    releaseCom(visual_);
    releaseCom(target_);
    releaseCom(dcomp_);
    releaseCom(context_);
    releaseCom(device_);
    hwnd_ = nullptr;
}

bool DcompPresenter::initialize(HWND hwnd) {
    release();
    if (!hwnd) return false;
    hwnd_ = hwnd;

    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, levels,
                                   static_cast<UINT>(std::size(levels)), D3D11_SDK_VERSION, &device_,
                                   nullptr, &context_);
    if (FAILED(hr)) {
        hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags, levels,
                               static_cast<UINT>(std::size(levels)), D3D11_SDK_VERSION, &device_,
                               nullptr, &context_);
    }
    if (FAILED(hr) || !device_ || !context_) {
        release();
        return false;
    }

    IDXGIDevice* dxgiDevice = nullptr;
    hr = device_->QueryInterface(IID_IDXGIDevice, reinterpret_cast<void**>(&dxgiDevice));
    if (FAILED(hr) || !dxgiDevice) {
        release();
        return false;
    }
    hr = DCompositionCreateDevice(dxgiDevice, kIID_IDCompositionDevice, reinterpret_cast<void**>(&dcomp_));
    dxgiDevice->Release();
    if (FAILED(hr) || !dcomp_) {
        release();
        return false;
    }

    hr = dcomp_->CreateTargetForHwnd(hwnd_, TRUE, &target_);
    if (FAILED(hr) || !target_) {
        release();
        return false;
    }
    hr = dcomp_->CreateVisual(&visual_);
    if (FAILED(hr) || !visual_) {
        release();
        return false;
    }
    hr = target_->SetRoot(visual_);
    if (FAILED(hr)) {
        release();
        return false;
    }
    dcomp_->Commit();
    return true;
}

bool DcompPresenter::recreate(HWND hwnd) { return initialize(hwnd); }

bool DcompPresenter::createStagingTexture(int width, int height) {
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = static_cast<UINT>(width);
    desc.Height = static_cast<UINT>(height);
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.SampleDesc.Quality = 0;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = 0;
    desc.CPUAccessFlags = 0;
    desc.MiscFlags = 0;
    const HRESULT hr = device_->CreateTexture2D(&desc, nullptr, &staging_);
    if (FAILED(hr) || !staging_) {
        releaseCom(staging_);
        return false;
    }
    return true;
}

bool DcompPresenter::createSwapChain(int width, int height) {
    if (!device_ || !context_ || !dcomp_ || !visual_) return false;
    if (width <= 0 || height <= 0) return false;

    IDXGIDevice* dxgiDevice = nullptr;
    HRESULT hr = device_->QueryInterface(IID_IDXGIDevice, reinterpret_cast<void**>(&dxgiDevice));
    if (FAILED(hr) || !dxgiDevice) return false;
    IDXGIAdapter* adapter = nullptr;
    hr = dxgiDevice->GetAdapter(&adapter);
    dxgiDevice->Release();
    if (FAILED(hr) || !adapter) return false;
    IDXGIFactory2* factory = nullptr;
    hr = adapter->GetParent(IID_IDXGIFactory2, reinterpret_cast<void**>(&factory));
    adapter->Release();
    if (FAILED(hr) || !factory) return false;

    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width = static_cast<UINT>(width);
    desc.Height = static_cast<UINT>(height);
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.Stereo = FALSE;
    desc.SampleDesc.Count = 1;
    desc.SampleDesc.Quality = 0;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 2;
    desc.Scaling = DXGI_SCALING_STRETCH;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    desc.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;

    hr = factory->CreateSwapChainForComposition(device_, &desc, nullptr, &swapChain_);
    factory->Release();
    if (FAILED(hr) || !swapChain_) {
        releaseCom(swapChain_);
        return false;
    }

    if (!createStagingTexture(width, height)) {
        swapChain_->Release();
        swapChain_ = nullptr;
        return false;
    }

    width_ = width;
    height_ = height;
    visualAttached_ = false;
    return true;
}

bool DcompPresenter::resizeSwapChain(int width, int height) {
    if (!swapChain_ || width <= 0 || height <= 0) return false;
    // 原地调整交换链缓冲：visual 始终挂着同一个交换链，不向 DWM 提交“空内容”，
    // Acrylic 窗口在拖动缩放的每一帧之间都能继续显示上一帧，不再闪透明/黑底。
    const HRESULT hr = swapChain_->ResizeBuffers(2, static_cast<UINT>(width), static_cast<UINT>(height),
                                                 DXGI_FORMAT_UNKNOWN, 0);
    if (FAILED(hr)) return false;
    width_ = width;
    height_ = height;
    releaseCom(staging_);
    if (!createStagingTexture(width, height)) {
        // 交换链已经改了尺寸但临时纹理没建成：清空记录尺寸，让下一次 present 重新走 ResizeBuffers 重试。
        width_ = 0;
        height_ = 0;
        return false;
    }
    return true;
}

bool DcompPresenter::attachVisual() {
    if (visualAttached_) return true;
    if (!visual_ || !swapChain_ || !dcomp_) return false;
    HRESULT hr = visual_->SetContent(swapChain_);
    if (FAILED(hr)) return false;
    hr = dcomp_->Commit();
    if (FAILED(hr)) return false;
    visualAttached_ = true;
    return true;
}

bool DcompPresenter::upload(const Surface& surface, const std::vector<Rect>& dirtyRects) {
    (void)dirtyRects;
    if (!staging_ || !context_ || surface.isEmpty()) return false;
    if (surface.width != width_ || surface.height != height_) return false;
    if (surface.format != PixelFormat::BGRA8) return false;

    const size_t rowBytes = static_cast<size_t>(surface.width) * sizeof(uint32_t);
    const auto* src = reinterpret_cast<const uint8_t*>(surface.pixels);
    const size_t srcPitch = static_cast<size_t>(surface.stride) * sizeof(uint32_t);
    context_->UpdateSubresource(staging_, 0, nullptr, src,
                                srcPitch < rowBytes ? static_cast<UINT>(rowBytes) : static_cast<UINT>(srcPitch),
                                0);
    return true;
}

bool DcompPresenter::present(const Surface& surface, const std::vector<Rect>& dirtyRects) {
    if (!valid() || surface.isEmpty()) return false;
    if (!swapChain_) {
        if (!createSwapChain(surface.width, surface.height)) return false;
    } else if (surface.width != width_ || surface.height != height_) {
        if (!resizeSwapChain(surface.width, surface.height)) return false;
    }
    if (!upload(surface, dirtyRects)) return false;

    ID3D11Texture2D* backBuffer = nullptr;
    HRESULT hr = swapChain_->GetBuffer(0, IID_ID3D11Texture2D, reinterpret_cast<void**>(&backBuffer));
    if (FAILED(hr) || !backBuffer) return false;
    context_->CopyResource(backBuffer, staging_);
    backBuffer->Release();

    hr = swapChain_->Present(1, 0);
    if (FAILED(hr) && hr != DXGI_STATUS_OCCLUDED) return false;
    // 首次展示时等第一帧已经进入交换链，再把交换链挂到 visual 上，
    // 避免像旧逻辑那样先把空交换链 Commit 给 DWM 再等第一帧。
    if (!attachVisual()) return false;
    if (hr == DXGI_STATUS_OCCLUDED) return true;
    return true;
}

bool DcompPresenter::present(const Surface& surface) {
    static const std::vector<Rect> kEmpty;
    return present(surface, kEmpty);
}

} // namespace win32
} // namespace nui