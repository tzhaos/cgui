module;

#include <windows.h>
#include <d3d11_1.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <unordered_map>
#include <utility>
#include <vector>

#include "graphics_library.hpp"
#include "gui_dxbc.hpp"

module cgui;
import :gpu_frame;

namespace cgui {

namespace {

using Microsoft::WRL::ComPtr;

using directx::require_success;

// Keep values only. Atlas pages and scene storage can move between frames.
struct DrawKey {
    PrimitiveKind kind;
    std::uint32_t first, count, page;
    std::uint64_t revision;
    bool operator==(const DrawKey&) const = default;
};

struct Damage {
    bool full;
    D3D11_RECT viewport;
    D3D11_RECT bounds{viewport.right, viewport.bottom, 0, 0};

    void include(const gpu::Float4& rect) {
        // quad.hlsl expands each edge by a device pixel for antialiasing.
        const auto x = [&](float v) { return static_cast<LONG>(std::clamp(v, 0.0f, static_cast<float>(viewport.right))); };
        const auto y = [&](float v) { return static_cast<LONG>(std::clamp(v, 0.0f, static_cast<float>(viewport.bottom))); };
        bounds.left = std::min(bounds.left, x(std::floor(rect[0] - 1.0f)));
        bounds.top = std::min(bounds.top, y(std::floor(rect[1] - 1.0f)));
        bounds.right = std::max(bounds.right, x(std::ceil(rect[0] + rect[2] + 1.0f)));
        bounds.bottom = std::max(bounds.bottom, y(std::ceil(rect[1] + rect[3] + 1.0f)));
    }

    void accumulate(PrimitiveKind kind, const gpu::Stream& before, const gpu::Stream& after, gpu::ChangedBytes range) {
        if (full) return;
        if (kind == PrimitiveKind::Path || kind == PrimitiveKind::Shadow || kind == PrimitiveKind::ExternalTexture ||
            before.size() != after.size()) {
            full = true;
            return;
        }
        // The first float4 of each quad, underline and sprite is its physical rectangle.
        for (auto pos = range.begin; pos < range.end; pos += after.stride) {
            if (std::memcmp(before.data() + pos, after.data() + pos, after.stride) == 0) continue;
            const auto index = pos / sizeof(gpu::Float4);
            include(before.values[index]);
            include(after.values[index]);
        }
    }

    bool partial() const {
        return !full && bounds.left < bounds.right && bounds.top < bounds.bottom && !EqualRect(&bounds, &viewport);
    }
};

struct Pipeline {
    ComPtr<ID3D11VertexShader> vertex;
    ComPtr<ID3D11PixelShader> pixel;
    ComPtr<ID3D11Buffer> buffer;
    ComPtr<ID3D11ShaderResourceView> srv;
    gpu::Stream previous;
    UINT capacity = 0;

    std::size_t upload(ID3D11Device* device, ID3D11DeviceContext* context, gpu::Stream& stream,
                       PrimitiveKind kind, Damage& damage) {
        if (stream.values.empty()) return 0;
        const auto bytes = static_cast<UINT>(stream.size());
        const bool replaced = bytes > capacity;
        if (replaced) {
            D3D11_BUFFER_DESC desc{};
            desc.ByteWidth = std::max(bytes, std::max(64u * stream.stride, capacity * 2));
            desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            desc.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
            desc.StructureByteStride = stream.stride;
            require_success(device->CreateBuffer(&desc, nullptr, buffer.ReleaseAndGetAddressOf()), "CreateBuffer(instances)");
            D3D11_SHADER_RESOURCE_VIEW_DESC view{};
            view.Format = DXGI_FORMAT_UNKNOWN;
            view.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
            view.Buffer.NumElements = desc.ByteWidth / desc.StructureByteStride;
            require_success(device->CreateShaderResourceView(buffer.Get(), &view, srv.ReleaseAndGetAddressOf()), "CreateSRV(instances)");
            capacity = desc.ByteWidth;
        }
        const auto changed = stream.changes(previous, replaced);
        if (!changed.size()) return 0;
        damage.accumulate(kind, previous, stream, changed);
        const D3D11_BOX range{static_cast<UINT>(changed.begin), 0, 0, static_cast<UINT>(changed.end), 1, 1};
        context->UpdateSubresource(buffer.Get(), 0, &range, stream.data() + changed.begin, 0, 0);
        std::swap(previous, stream);
        return changed.size();
    }
};

struct UploadedAtlasTexture {
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<ID3D11ShaderResourceView> srv;
    std::uint64_t revision = 0;
    std::int32_t width = 0;
    std::int32_t height = 0;
};

class D3D11Renderer final : public Renderer {
public:
    explicit D3D11Renderer(HWND hwnd, Size<DevicePixels> initial_size)
        : hwnd_(hwnd),
          width_(static_cast<UINT>(std::max<std::int32_t>(1, initial_size.width.value))),
          height_(static_cast<UINT>(std::max<std::int32_t>(1, initial_size.height.value))) {
        init_device();
        if (hwnd_) init_swapchain();
        init_common_states();
        init_pipelines();
        create_render_target();
    }

    void resize(Size<DevicePixels> new_size) override {
        const UINT w = static_cast<UINT>(std::max<std::int32_t>(1, new_size.width.value));
        const UINT h = static_cast<UINT>(std::max<std::int32_t>(1, new_size.height.value));
        if (w == width_ && h == height_ && rtv_) {
            return;
        }
        width_ = w;
        height_ = h;
        context_->OMSetRenderTargets(0, nullptr, nullptr);
        rtv_.Reset();
        if (swapchain_) {
            require_success(swapchain_->ResizeBuffers(0, width_, height_, DXGI_FORMAT_UNKNOWN, 0), "ResizeBuffers");
        }
        staging_.Reset();
        ready_ = false;
        create_render_target();
    }

    void draw(const Scene& scene, const TextureAtlas* atlas, Rgba clear_color) override {
        frame_.encode(scene, atlas, backend());
        stats_ = frame_.stats;
        const auto clear = gpu::premultiplied(clear_color);
        const bool new_atlas = atlas && atlas->generation() != atlas_generation_;
        if (new_atlas) {
            uploaded_atlases_.clear();
            atlas_generation_ = atlas->generation();
        }

        Damage damage{!can_present_regions_ || !ready_ || new_atlas || clear != last_clear_ || stats_.external_textures != 0,
                      {0, 0, static_cast<LONG>(width_), static_cast<LONG>(height_)}};
        if (can_present_regions_) {
            damage.full = damage.full || last_draws_.size() != frame_.draws.size();
            last_draws_.resize(frame_.draws.size());
            for (std::size_t i = 0; i < frame_.draws.size(); ++i) {
                const auto& draw = frame_.draws[i];
                const DrawKey key{draw.kind, draw.first, draw.elements(), draw.page ? draw.page->id : 0,
                                  draw.page ? draw.page->revision : 0};
                damage.full = damage.full || last_draws_[i] != key;
                last_draws_[i] = key;
            }
            last_clear_ = clear;
        }
        ready_ = false;
        for (std::size_t index = 0; index < pipelines_.size(); ++index) {
            stats_.instance_bytes_uploaded += pipelines_[index].upload(
                device_.Get(), context_.Get(), frame_.streams[index], static_cast<PrimitiveKind>(index), damage);
        }
        upload_globals();

        // Recompose every pixel in the dirty rectangle, including overlapping translucent draws.
        const bool partial = damage.partial();
        const auto& area = partial ? damage.bounds : damage.viewport;
        ID3D11RenderTargetView* rtv = rtv_.Get();
        context_->OMSetRenderTargets(1, &rtv, nullptr);
        if (partial) context_->ClearView(rtv, clear.data(), &area, 1);
        else context_->ClearRenderTargetView(rtv, clear.data());
        context_->RSSetScissorRects(1, &area);

        D3D11_VIEWPORT vp{};
        vp.TopLeftX = 0.0f;
        vp.TopLeftY = 0.0f;
        vp.Width = static_cast<float>(width_);
        vp.Height = static_cast<float>(height_);
        vp.MinDepth = 0.0f;
        vp.MaxDepth = 1.0f;
        context_->RSSetViewports(1, &vp);
        context_->RSSetState(rasterizer_state_.Get());
        context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context_->IASetInputLayout(nullptr);
        auto last_pipeline = gpu::pipeline_count;
        for (std::size_t index = 0; index < frame_.draws.size(); ++index) {
            const auto& draw = frame_.draws[index];
            const auto& pipeline = pipelines_[draw.pipeline()];
            if (last_pipeline != draw.pipeline()) {
                context_->VSSetShader(pipeline.vertex.Get(), nullptr, 0);
                context_->PSSetShader(pipeline.pixel.Get(), nullptr, 0);
                context_->VSSetShaderResources(0, 1, pipeline.srv.GetAddressOf());
                context_->PSSetShaderResources(0, 1, pipeline.srv.GetAddressOf());
                const bool subpixel = draw.kind == PrimitiveKind::SubpixelSprite;
                context_->OMSetBlendState(subpixel ? subpixel_blend_state_.Get() : blend_state_.Get(), nullptr, 0xFFFFFFFFu);
                last_pipeline = draw.pipeline();
            }
            const UINT first = static_cast<UINT>(index * constants_per_draw);
            context_->VSSetConstantBuffers1(0, 1, globals_cb_.GetAddressOf(), &first, &constants_per_draw);
            context_->PSSetConstantBuffers1(0, 1, globals_cb_.GetAddressOf(), &first, &constants_per_draw);
            if (draw.page || draw.external) {
                auto* texture = draw.external ? static_cast<ID3D11ShaderResourceView*>(draw.external->native_srv)
                                              : sync_atlas_texture(*draw.page);
                auto* sampler = draw.nearest ? point_sampler_.Get() : linear_sampler_.Get();
                context_->PSSetShaderResources(1, 1, &texture);
                context_->PSSetSamplers(0, 1, &sampler);
            }
            context_->DrawInstanced(draw.vertices, draw.instances, 0, 0);
        }
        ID3D11ShaderResourceView* empty = nullptr;
        context_->PSSetShaderResources(1, 1, &empty);

        if (swapchain_) {
            DXGI_PRESENT_PARAMETERS params{};
            if (partial) {
                params.DirtyRectsCount = 1;
                params.pDirtyRects = &damage.bounds;
            }
            const HRESULT hr = swapchain_->Present1(1, 0, &params);
            require_success(hr, "Present1");
            ready_ = hr == S_OK;
            stats_.partial_present = partial;
            stats_.present_pixels = static_cast<std::uint64_t>(area.right - area.left) * (area.bottom - area.top);
        } else {
            require_success(device_->GetDeviceRemovedReason(), "offscreen draw");
            ready_ = true;
        }
    }

    RendererBackend backend() const noexcept override { return RendererBackend::D3D11; }

    bool read_frame(const FrameReader& reader) override {
        if (swapchain_ || !ready_) return false;
        ComPtr<ID3D11Resource> target;
        rtv_->GetResource(&target);
        if (!staging_) {
            D3D11_TEXTURE2D_DESC desc{};
            desc.Width = width_;
            desc.Height = height_;
            desc.MipLevels = 1;
            desc.ArraySize = 1;
            desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            desc.SampleDesc.Count = 1;
            desc.Usage = D3D11_USAGE_STAGING;
            desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            if (FAILED(device_->CreateTexture2D(&desc, nullptr, &staging_))) return false;
        }
        context_->CopyResource(staging_.Get(), target.Get());
        D3D11_MAPPED_SUBRESOURCE pixels{};
        if (FAILED(context_->Map(staging_.Get(), 0, D3D11_MAP_READ, 0, &pixels))) return false;
        struct MappedFrame {
            ID3D11DeviceContext* context;
            ID3D11Texture2D* staging;
            ~MappedFrame() { context->Unmap(staging, 0); }
        } mapped{context_.Get(), staging_.Get()};
        const Size<DevicePixels> size{DevicePixels{static_cast<int>(width_)}, DevicePixels{static_cast<int>(height_)}};
        return reader(BgraFrame{size, pixels.RowPitch, static_cast<const std::uint8_t*>(pixels.pData)});
    }

    void* native_device() const noexcept override { return device_.Get(); }
    void* native_device_context() const noexcept override { return context_.Get(); }

    RenderStats last_stats() const noexcept override { return stats_; }

private:
    void init_device() {
        const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
        const UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
        static const GraphicsLibrary runtime(L"d3d11.dll");
        static const auto create = runtime.resolve<decltype(&D3D11CreateDevice)>("D3D11CreateDevice");
        ComPtr<ID3D11DeviceContext> context;
        require_success(create(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, levels, static_cast<UINT>(std::size(levels)),
                               D3D11_SDK_VERSION, &device_, nullptr, &context), "D3D11CreateDevice");
        require_success(context.As(&context_), "ID3D11DeviceContext1");
    }

    void init_swapchain() {
        ComPtr<IDXGIDevice> dxgi_device;
        ComPtr<IDXGIAdapter> adapter;
        ComPtr<IDXGIFactory2> factory;
        if (FAILED(device_.As(&dxgi_device)) || FAILED(dxgi_device->GetAdapter(&adapter)) ||
            FAILED(adapter->GetParent(IID_PPV_ARGS(&factory)))) {
            throw std::runtime_error("D3D11Renderer: failed to obtain IDXGIFactory2");
        }

        D3D11_FEATURE_DATA_D3D11_OPTIONS options{};
        require_success(device_->CheckFeatureSupport(D3D11_FEATURE_D3D11_OPTIONS, &options, sizeof(options)),
                        "CheckFeatureSupport(D3D11_OPTIONS)");
        can_present_regions_ = options.ClearView != FALSE;
        DXGI_SWAP_CHAIN_DESC1 desc{};
        desc.Width = width_;
        desc.Height = height_;
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.BufferCount = 2;
        desc.SwapEffect = can_present_regions_ ? DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL : DXGI_SWAP_EFFECT_FLIP_DISCARD;
        desc.Scaling = DXGI_SCALING_STRETCH;
        desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;

        if (FAILED(factory->CreateSwapChainForHwnd(
                device_.Get(), hwnd_, &desc, nullptr, nullptr, &swapchain_))) {
            throw std::runtime_error("D3D11Renderer: CreateSwapChainForHwnd failed");
        }
        factory->MakeWindowAssociation(hwnd_, DXGI_MWA_NO_ALT_ENTER);
    }

    void init_common_states() {
        D3D11_BLEND_DESC blend{};
        blend.RenderTarget[0].BlendEnable = TRUE;
        blend.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
        blend.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
        blend.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
        blend.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
        blend.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
        blend.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
        blend.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        if (FAILED(device_->CreateBlendState(&blend, &blend_state_))) {
            throw std::runtime_error("D3D11Renderer: CreateBlendState failed");
        }

        D3D11_BLEND_DESC sub_blend{};
        sub_blend.RenderTarget[0].BlendEnable = TRUE;
        sub_blend.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
        sub_blend.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC1_COLOR;
        sub_blend.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
        sub_blend.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
        sub_blend.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC1_ALPHA;
        sub_blend.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
        sub_blend.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        if (FAILED(device_->CreateBlendState(&sub_blend, &subpixel_blend_state_))) {
            throw std::runtime_error("D3D11Renderer: CreateBlendState(subpixel) failed");
        }

        D3D11_RASTERIZER_DESC rast{};
        rast.FillMode = D3D11_FILL_SOLID;
        rast.CullMode = D3D11_CULL_NONE;
        rast.DepthClipEnable = FALSE;
        rast.ScissorEnable = TRUE;
        if (FAILED(device_->CreateRasterizerState(&rast, &rasterizer_state_))) {
            throw std::runtime_error("D3D11Renderer: CreateRasterizerState failed");
        }

        D3D11_SAMPLER_DESC samp{};
        samp.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        samp.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
        samp.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
        samp.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        samp.ComparisonFunc = D3D11_COMPARISON_NEVER;
        samp.MinLOD = 0;
        samp.MaxLOD = D3D11_FLOAT32_MAX;
        if (FAILED(device_->CreateSamplerState(&samp, &linear_sampler_))) {
            throw std::runtime_error("D3D11Renderer: CreateSamplerState failed");
        }

        D3D11_SAMPLER_DESC pt_samp = samp;
        pt_samp.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
        if (FAILED(device_->CreateSamplerState(&pt_samp, &point_sampler_))) {
            throw std::runtime_error("D3D11Renderer: CreateSamplerState(point) failed");
        }

    }

    void init_pipelines() {
        for (std::size_t index = 0; index < pipelines_.size(); ++index) {
            auto& pipeline = pipelines_[index];
            const auto& shaders = dxbc::pipelines[index];
            require_success(device_->CreateVertexShader(shaders.vertex.data(), shaders.vertex.size_bytes(), nullptr,
                                                        &pipeline.vertex), "CreateVertexShader");
            require_success(device_->CreatePixelShader(shaders.pixel.data(), shaders.pixel.size_bytes(), nullptr,
                                                       &pipeline.pixel), "CreatePixelShader");
        }
    }

    void create_render_target() {
        ComPtr<ID3D11Texture2D> back_buffer;
        if (swapchain_) {
            if (FAILED(swapchain_->GetBuffer(0, IID_PPV_ARGS(&back_buffer)))) {
                throw std::runtime_error("D3D11Renderer: GetBuffer failed");
            }
        } else {
            // A platform window without a native handle renders into a texture, independent of the desktop.
            D3D11_TEXTURE2D_DESC desc{};
            desc.Width = width_;
            desc.Height = height_;
            desc.MipLevels = 1;
            desc.ArraySize = 1;
            desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            desc.SampleDesc.Count = 1;
            desc.BindFlags = D3D11_BIND_RENDER_TARGET;
            if (FAILED(device_->CreateTexture2D(&desc, nullptr, &back_buffer))) {
                throw std::runtime_error("D3D11Renderer: CreateTexture2D failed");
            }
        }
        if (FAILED(device_->CreateRenderTargetView(back_buffer.Get(), nullptr, &rtv_))) {
            throw std::runtime_error("D3D11Renderer: CreateRenderTargetView failed");
        }
    }

    static constexpr UINT constants_per_draw = 16;
    static constexpr UINT globals_stride = constants_per_draw * 16;

    void upload_globals() {
        if (frame_.draws.empty()) return;
        if (frame_.draws.size() > globals_capacity_) {
            globals_capacity_ = std::max<std::size_t>(frame_.draws.size(), std::max<std::size_t>(32, globals_capacity_ * 2));
            D3D11_BUFFER_DESC desc{};
            desc.ByteWidth = static_cast<UINT>(globals_capacity_ * globals_stride);
            desc.Usage = D3D11_USAGE_DYNAMIC;
            desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
            desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
            require_success(device_->CreateBuffer(&desc, nullptr, globals_cb_.ReleaseAndGetAddressOf()), "CreateBuffer(globals)");
        }
        D3D11_MAPPED_SUBRESOURCE mapped{};
        require_success(context_->Map(globals_cb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped), "Map(globals)");
        for (std::size_t index = 0; index < frame_.draws.size(); ++index) {
            const auto globals = frame_.draws[index].globals(width_, height_);
            std::memcpy(static_cast<std::uint8_t*>(mapped.pData) + index * globals_stride, &globals, sizeof(globals));
        }
        context_->Unmap(globals_cb_.Get(), 0);
    }

    ID3D11ShaderResourceView* sync_atlas_texture(const AtlasTexturePage& page) {
        auto& entry = uploaded_atlases_[page.id];
        const bool recreate = !entry.texture || entry.width != page.width || entry.height != page.height;
        if (recreate) {
            entry.texture.Reset();
            entry.srv.Reset();

            D3D11_TEXTURE2D_DESC td{};
            td.Width = static_cast<UINT>(page.width);
            td.Height = static_cast<UINT>(page.height);
            td.MipLevels = 1;
            td.ArraySize = 1;
            td.Format = (page.kind == AtlasKind::Monochrome) ? DXGI_FORMAT_R8_UNORM : DXGI_FORMAT_B8G8R8A8_UNORM;
            td.SampleDesc.Count = 1;
            td.Usage = D3D11_USAGE_DEFAULT;
            td.BindFlags = D3D11_BIND_SHADER_RESOURCE;

            D3D11_SUBRESOURCE_DATA init{};
            init.pSysMem = page.pixels.data();
            init.SysMemPitch = static_cast<UINT>(page.width * page.bytes_per_pixel());

            if (FAILED(device_->CreateTexture2D(&td, &init, &entry.texture)) ||
                FAILED(device_->CreateShaderResourceView(entry.texture.Get(), nullptr, &entry.srv))) {
                throw std::runtime_error("D3D11Renderer: CreateTexture2D(atlas) failed");
            }
            stats_.atlas_bytes_uploaded += page.pixels.size();
            entry.width = page.width;
            entry.height = page.height;
            entry.revision = page.revision;
        } else if (entry.revision != page.revision) {
            const auto dirty = page.dirty_since(entry.revision);
            stats_.atlas_bytes_uploaded += dirty.size.width.value * page.bytes_per_pixel() * dirty.size.height.value;
            const D3D11_BOX region{static_cast<UINT>(dirty.left().value), static_cast<UINT>(dirty.top().value), 0,
                                   static_cast<UINT>(dirty.right().value), static_cast<UINT>(dirty.bottom().value), 1};
            const auto pitch = static_cast<UINT>(page.width * page.bytes_per_pixel());
            const auto* pixels = page.pixels.data() + static_cast<std::size_t>(region.top) * pitch +
                                 region.left * page.bytes_per_pixel();
            context_->UpdateSubresource(entry.texture.Get(), 0, &region, pixels, pitch, 0);
            entry.revision = page.revision;
        }
        return entry.srv.Get();
    }

    HWND hwnd_ = nullptr;
    bool ready_ = false;
    bool can_present_regions_ = false;
    UINT width_ = 1;
    UINT height_ = 1;
    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11DeviceContext1> context_;
    ComPtr<IDXGISwapChain1> swapchain_;
    ComPtr<ID3D11RenderTargetView> rtv_;
    ComPtr<ID3D11Texture2D> staging_;
    std::size_t globals_capacity_ = 0;
    ComPtr<ID3D11BlendState> blend_state_;
    ComPtr<ID3D11BlendState> subpixel_blend_state_;
    ComPtr<ID3D11RasterizerState> rasterizer_state_;
    ComPtr<ID3D11SamplerState> linear_sampler_;
    ComPtr<ID3D11SamplerState> point_sampler_;
    ComPtr<ID3D11Buffer> globals_cb_;

    gpu::Frame frame_;
    std::vector<DrawKey> last_draws_;
    gpu::Float4 last_clear_{};
    std::array<Pipeline, gpu::pipeline_count> pipelines_;
    std::uint64_t atlas_generation_ = 0;
    std::unordered_map<std::uint32_t, UploadedAtlasTexture> uploaded_atlases_;
    RenderStats stats_{};
};

} // namespace

std::unique_ptr<Renderer> create_d3d11_renderer(const PlatformWindow& window) {
    auto* hwnd = static_cast<HWND>(window.native_handle());
    return std::make_unique<D3D11Renderer>(hwnd, window.drawable_size());
}

} // namespace cgui
