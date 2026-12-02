#include "surface.h"
#include "graphics.h"
#include "dwrite_measurer.h"
#include "dialogs.h"
#include <d3d11.h>
#include <dcomp.h>
#include <dxgi1_2.h>
#include <wincodec.h>
#include <cmath>

namespace px {
struct Surface::Buffers {
    ComPtr<ID2D1Factory> factory;
    ComPtr<IDXGISwapChain1> chain;
    ComPtr<IDCompositionDevice> composition;
    ComPtr<IDCompositionTarget> window;
    ComPtr<IDCompositionVisual> visual;
    ComPtr<ID2D1RenderTarget> screen;
    Painter painter;
    UINT width = 0, height = 0;
    bool painting = false;

    explicit Buffers(DirectWriteMeasurer& fonts) : painter(fonts) {}

    void releaseTarget() {
        painter.attach(nullptr);
        screen.Reset();
        width = height = 0;
    }
    void releaseDevice() {
        releaseTarget();
        visual.Reset();
        window.Reset();
        composition.Reset();
        chain.Reset();
    }
    HRESULT connect(HWND hwnd, UINT w, UINT h, D3D_DRIVER_TYPE driver) {
        ComPtr<ID3D11Device> device;
        HRESULT hr = D3D11CreateDevice(nullptr, driver, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0,
                                       D3D11_SDK_VERSION, &device, nullptr, nullptr);
        ComPtr<IDXGIDevice> dxgi;
        ComPtr<IDXGIAdapter> adapter;
        ComPtr<IDXGIFactory2> dxFactory;
        if (SUCCEEDED(hr)) hr = device.As(&dxgi);
        if (SUCCEEDED(hr)) hr = dxgi->GetAdapter(&adapter);
        if (SUCCEEDED(hr)) hr = adapter->GetParent(IID_PPV_ARGS(&dxFactory));
        DXGI_SWAP_CHAIN_DESC1 desc{};
        desc.Width = w;
        desc.Height = h;
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.BufferCount = 2;
        desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
        desc.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
        if (SUCCEEDED(hr)) hr = dxFactory->CreateSwapChainForComposition(device.Get(), &desc, nullptr, &chain);
        if (SUCCEEDED(hr)) hr = DCompositionCreateDevice(dxgi.Get(), IID_PPV_ARGS(&composition));
        if (SUCCEEDED(hr)) hr = composition->CreateTargetForHwnd(hwnd, FALSE, &window);
        if (SUCCEEDED(hr)) hr = composition->CreateVisual(&visual);
        if (SUCCEEDED(hr)) hr = visual->SetContent(chain.Get());
        if (SUCCEEDED(hr)) hr = window->SetRoot(visual.Get());
        return hr;
    }
    HRESULT resize(HWND hwnd, UINT w, UINT h, float dpi) {
        if (!factory) {
            auto hr = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory.GetAddressOf());
            if (FAILED(hr)) return hr;
        }
        if (screen && width == w && height == h) {
            screen->SetDpi(dpi, dpi);
            return S_OK;
        }
        releaseTarget();
        auto props = D2D1::RenderTargetProperties();
        props.dpiX = props.dpiY = dpi;
        HRESULT hr = S_OK;
        if (chain)
            hr = chain->ResizeBuffers(0, w, h, DXGI_FORMAT_UNKNOWN, 0);
        else {
            hr = connect(hwnd, w, h, D3D_DRIVER_TYPE_HARDWARE);
            if (FAILED(hr)) {
                releaseDevice();
                hr = connect(hwnd, w, h, D3D_DRIVER_TYPE_WARP);
            }
        }
        ComPtr<IDXGISurface> surface;
        if (SUCCEEDED(hr)) hr = chain->GetBuffer(0, IID_PPV_ARGS(&surface));
        props.pixelFormat = D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED);
        if (SUCCEEDED(hr)) hr = factory->CreateDxgiSurfaceRenderTarget(surface.Get(), props, &screen);
        if (SUCCEEDED(hr)) hr = painter.attach(screen.Get());
        if (SUCCEEDED(hr)) {
            width = w;
            height = h;
        }
        return hr;
    }
};
Surface::Surface(DirectWriteMeasurer& fonts) : buffers(std::make_unique<Buffers>(fonts)) {}
Surface::~Surface() = default;
bool Surface::paint(HWND hwnd, float dpi, PaintFn draw, void* context, Text& error, bool sync) {
    auto& b = *buffers;
    RECT rect{};
    if (!GetClientRect(hwnd, &rect)) {
        error = "Unable to measure the Studio window";
        return false;
    }
    if (rect.right <= 0 || rect.bottom <= 0 || b.painting) return true;
    struct Guard {
        bool& active;
        ~Guard() { active = false; }
    } guard{b.painting};
    b.painting = true;
    for (int attempt = 0; attempt < 3; ++attempt) {
        bool changed = b.width != UINT(rect.right) || b.height != UINT(rect.bottom);
        HRESULT hr = b.resize(hwnd, UINT(rect.right), UINT(rect.bottom), dpi);
        if (SUCCEEDED(hr)) {
            if (!b.painter.error().empty()) {
                error = b.painter.error();
                b.releaseDevice();
                return false;
            }
            b.screen->BeginDraw();
            b.screen->Clear(D2D1::ColorF(0u, 0.0f));
            draw(b.painter, rect.right * 96.f / dpi, rect.bottom * 96.f / dpi, context);
            hr = b.screen->EndDraw();
            if (SUCCEEDED(hr) && !b.painter.error().empty()) {
                error = b.painter.error();
                b.releaseDevice();
                return false;
            }
            if (SUCCEEDED(hr)) hr = b.chain->Present(0, 0);
            if (SUCCEEDED(hr) && (changed || sync)) {
                hr = b.composition->Commit();
                if (SUCCEEDED(hr) && sync) hr = b.composition->WaitForCommitCompletion();
            }
        }
        if (SUCCEEDED(hr)) return true;
        b.releaseDevice();
        if (hr != D2DERR_RECREATE_TARGET && hr != DXGI_ERROR_DEVICE_RESET && hr != DXGI_ERROR_DEVICE_REMOVED)
            return checkGraphics(hr, "Render Studio window", error);
    }
    return false;
}
namespace {
bool raster(const Text& path, float width, float height, unsigned dpi, PaintFn draw, void* context,
            Text& error) {
    if (!error.empty()) return false;
    if (!dpi || !(width > 0) || !(height > 0)) {
        error = "Invalid PNG dimensions";
        return false;
    }
    auto pixels = [dpi](float dip) {
        double px = std::round(double(dip) * dpi / 96);
        if (!(px >= 1 && px <= UINT_MAX)) return UINT(0);
        return UINT(px);
    };
    UINT w = pixels(width), h = pixels(height);
    if (!w || !h) {
        error = "PNG dimensions exceed bitmap limits";
        return false;
    }
    struct Apartment {
        HRESULT status = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        ~Apartment() {
            if (SUCCEEDED(status)) CoUninitialize();
        }
    } com;
    if (com.status != RPC_E_CHANGED_MODE && !checkGraphics(com.status, "Initialize PNG imaging", error))
        return false;
    ComPtr<IWICImagingFactory> wic;
    if (!checkGraphics(
            CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)),
            "Create WIC factory", error))
        return false;
    ComPtr<IWICBitmap> bitmap;
    if (!checkGraphics(wic->CreateBitmap(w, h, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &bitmap),
                       "Allocate PNG bitmap", error))
        return false;
    if (!checkGraphics(bitmap->SetResolution(dpi, dpi), "Set bitmap resolution", error)) return false;
    ComPtr<ID2D1Factory> factory;
    if (!checkGraphics(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory.GetAddressOf()),
                       "Create offscreen D2D factory", error))
        return false;
    auto props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_SOFTWARE,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), float(dpi), float(dpi));
    {
        ComPtr<ID2D1RenderTarget> target;
        if (!checkGraphics(factory->CreateWicBitmapRenderTarget(bitmap.Get(), props, &target),
                           "Create offscreen D2D target", error))
            return false;
        DirectWriteMeasurer fonts;
        Painter painter(fonts);
        if (!checkGraphics(painter.attach(target.Get()), "Create offscreen brush", error)) return false;
        if (!painter.error().empty()) {
            error = painter.error();
            return false;
        }
        target->BeginDraw();
        target->Clear(D2D1::ColorF(0xFFFFFF));
        draw(painter, width, height, context);
        if (!checkGraphics(target->EndDraw(), "Render PNG", error)) return false;
        if (!painter.error().empty()) {
            error = painter.error();
            return false;
        }
    }
    auto wide = widePath(path, error);
    if (!error.empty()) return false;
    ComPtr<IWICStream> stream;
    if (!checkGraphics(wic->CreateStream(&stream), "Create PNG stream", error)) return false;
    if (!checkGraphics(
            stream->InitializeFromFilename(wide.data(), GENERIC_WRITE),
            "Open PNG output", error))
        return false;
    ComPtr<IWICBitmapEncoder> encoder;
    if (!checkGraphics(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder), "Create PNG encoder",
                       error))
        return false;
    if (!checkGraphics(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache), "Initialize PNG encoder",
                       error))
        return false;
    ComPtr<IWICBitmapFrameEncode> frame;
    if (!checkGraphics(encoder->CreateNewFrame(&frame, nullptr), "Create PNG frame", error)) return false;
    if (!checkGraphics(frame->Initialize(nullptr), "Initialize PNG frame", error)) return false;
    if (!checkGraphics(frame->SetSize(w, h), "Set PNG dimensions", error)) return false;
    if (!checkGraphics(frame->SetResolution(dpi, dpi), "Set PNG resolution", error)) return false;
    WICPixelFormatGUID format = GUID_WICPixelFormat24bppBGR;
    if (!checkGraphics(frame->SetPixelFormat(&format), "Set PNG format", error)) return false;
    if (!checkGraphics(frame->WriteSource(bitmap.Get(), nullptr), "Write PNG pixels", error)) return false;
    if (!checkGraphics(frame->Commit(), "Commit PNG frame", error)) return false;
    return checkGraphics(encoder->Commit(), "Commit PNG file", error);
}
} // namespace
bool writePreviewPng(const Text& path, unsigned widthDip, unsigned heightDip, unsigned dpi, PaintFn draw,
                     void* context, Text& error) {
    return raster(path, float(widthDip), float(heightDip), dpi, draw, context, error);
}
} // namespace px
