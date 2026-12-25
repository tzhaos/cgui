module;

#include <Windows.h>
#include <d2d1_3.h>
#include <shlwapi.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <string_view>
#include <vector>

module cgui;

namespace cgui::svg_detail {

namespace {

using Microsoft::WRL::ComPtr;

class D2dSvgEngine {
public:
    static D2dSvgEngine& instance() {
        static D2dSvgEngine engine;
        return engine;
    }

    bool rasterize_pbgra(std::string_view svg_xml, std::int32_t w, std::int32_t h, std::vector<std::uint8_t>& out_pbgra) {
        if (svg_xml.empty() || w <= 0 || h <= 0 || w > 4096 || h > 4096) {
            return false;
        }

        std::lock_guard<std::mutex> lock(mutex_);
        if (!ensure_factories()) {
            return false;
        }
        if (!ensure_target(static_cast<UINT>(w), static_cast<UINT>(h))) {
            return false;
        }

        ComPtr<IStream> stream;
        stream.Attach(SHCreateMemStream(
            reinterpret_cast<const BYTE*>(svg_xml.data()),
            static_cast<UINT>(svg_xml.size())));
        if (!stream) {
            return false;
        }

        const D2D1_SIZE_F viewport = D2D1::SizeF(static_cast<float>(w), static_cast<float>(h));
        ComPtr<ID2D1SvgDocument> doc;
        HRESULT hr = dc5_->CreateSvgDocument(stream.Get(), viewport, &doc);
        if (FAILED(hr) || !doc) {
            return false;
        }

        ComPtr<ID2D1SvgElement> root;
        doc->GetRoot(&root);
        if (root) {
            const D2D1_SVG_LENGTH w_len{static_cast<float>(w), D2D1_SVG_LENGTH_UNITS_NUMBER};
            const D2D1_SVG_LENGTH h_len{static_cast<float>(h), D2D1_SVG_LENGTH_UNITS_NUMBER};
            (void)root->SetAttributeValue(L"width", w_len);
            (void)root->SetAttributeValue(L"height", h_len);
        }

        dc5_->BeginDraw();
        dc5_->SetTransform(D2D1::Matrix3x2F::Identity());
        dc5_->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        dc5_->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));
        dc5_->DrawSvgDocument(doc.Get());
        hr = dc5_->EndDraw();
        if (FAILED(hr)) {
            reset_target();
            return false;
        }

        const UINT stride = static_cast<UINT>(w) * 4u;
        out_pbgra.resize(static_cast<std::size_t>(stride) * static_cast<std::size_t>(h));
        const WICRect rect{0, 0, w, h};
        hr = wic_bitmap_->CopyPixels(&rect, stride, static_cast<UINT>(out_pbgra.size()), out_pbgra.data());
        return SUCCEEDED(hr);
    }

private:
    bool ensure_factories() {
        if (wic_factory_ && d2d_factory_) {
            return true;
        }
        const HRESULT co_hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        if (FAILED(co_hr) && co_hr != RPC_E_CHANGED_MODE) {
            return false;
        }
        if (!wic_factory_) {
            HRESULT hr = CoCreateInstance(
                CLSID_WICImagingFactory2, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic_factory_));
            if (FAILED(hr)) {
                hr = CoCreateInstance(
                    CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic_factory_));
            }
            if (FAILED(hr) || !wic_factory_) {
                return false;
            }
        }
        if (!d2d_factory_) {
            const HRESULT hr = D2D1CreateFactory(
                D2D1_FACTORY_TYPE_SINGLE_THREADED,
                __uuidof(ID2D1Factory6),
                nullptr,
                reinterpret_cast<void**>(d2d_factory_.GetAddressOf()));
            if (FAILED(hr) || !d2d_factory_) {
                return false;
            }
        }
        return true;
    }

    void reset_target() {
        dc5_.Reset();
        wic_bitmap_.Reset();
        target_w_ = 0;
        target_h_ = 0;
    }

    bool ensure_target(UINT w, UINT h) {
        if (dc5_ && wic_bitmap_ && target_w_ >= w && target_h_ >= h) {
            return true;
        }
        // Grow reusable offscreen surface with headroom to avoid reallocating across common icon sizes (12..64px).
        const UINT alloc_w = std::max<UINT>(64u, std::max(w, target_w_));
        const UINT alloc_h = std::max<UINT>(64u, std::max(h, target_h_));
        reset_target();

        ComPtr<IWICBitmap> bmp;
        HRESULT hr = wic_factory_->CreateBitmap(
            alloc_w, alloc_h, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &bmp);
        if (FAILED(hr) || !bmp) {
            return false;
        }

        const D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
            96.0f,
            96.0f);
        ComPtr<ID2D1RenderTarget> rt;
        hr = d2d_factory_->CreateWicBitmapRenderTarget(bmp.Get(), props, &rt);
        if (FAILED(hr) || !rt) {
            return false;
        }

        ComPtr<ID2D1DeviceContext5> dc5;
        hr = rt.As(&dc5);
        if (FAILED(hr) || !dc5) {
            return false;
        }

        wic_bitmap_ = std::move(bmp);
        dc5_ = std::move(dc5);
        target_w_ = alloc_w;
        target_h_ = alloc_h;
        return true;
    }

    std::mutex mutex_;
    ComPtr<IWICImagingFactory> wic_factory_;
    ComPtr<ID2D1Factory6> d2d_factory_;
    ComPtr<IWICBitmap> wic_bitmap_;
    ComPtr<ID2D1DeviceContext5> dc5_;
    UINT target_w_ = 0;
    UINT target_h_ = 0;
};

} // namespace

std::vector<std::uint8_t> rasterize_svg_document_polychrome(
    std::string_view svg_xml,
    std::int32_t w,
    std::int32_t h) {
    std::vector<std::uint8_t> buf;
    if (!D2dSvgEngine::instance().rasterize_pbgra(svg_xml, w, h, buf)) {
        return {};
    }
    // Convert Direct2D premultiplied BGRA -> straight BGRA expected by cgui PolychromeSprite.
    for (std::size_t i = 0; i + 3 < buf.size(); i += 4) {
        const std::uint32_t a = buf[i + 3];
        if (a == 0u) {
            buf[i] = 0;
            buf[i + 1] = 0;
            buf[i + 2] = 0;
        } else if (a < 255u) {
            buf[i] = static_cast<std::uint8_t>(std::min<std::uint32_t>(255u, (buf[i] * 255u + (a >> 1)) / a));
            buf[i + 1] = static_cast<std::uint8_t>(std::min<std::uint32_t>(255u, (buf[i + 1] * 255u + (a >> 1)) / a));
            buf[i + 2] = static_cast<std::uint8_t>(std::min<std::uint32_t>(255u, (buf[i + 2] * 255u + (a >> 1)) / a));
        }
    }
    return buf;
}

std::vector<std::uint8_t> rasterize_svg_document_monochrome(
    std::string_view svg_xml,
    std::int32_t w,
    std::int32_t h) {
    std::vector<std::uint8_t> pbgra;
    if (!D2dSvgEngine::instance().rasterize_pbgra(svg_xml, w, h, pbgra)) {
        return {};
    }
    const std::size_t count = static_cast<std::size_t>(w) * static_cast<std::size_t>(h);
    std::vector<std::uint8_t> alpha(count, 0u);
    for (std::size_t i = 0; i < count; ++i) {
        alpha[i] = pbgra[i * 4 + 3];
    }
    return alpha;
}

} // namespace cgui::svg_detail
