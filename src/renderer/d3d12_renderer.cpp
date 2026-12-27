module;

#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <vector>

#include "graphics_library.hpp"
#include "cgui_dxil.hpp"

module cgui;
import :gpu_frame;

namespace cgui {
namespace {

using Microsoft::WRL::ComPtr;
using directx::require_success;

constexpr UINT kFrameCount = 2;
constexpr auto kColorFormat = DXGI_FORMAT_B8G8R8A8_UNORM;
constexpr auto kCommandType = D3D12_COMMAND_LIST_TYPE_DIRECT;
constexpr UINT kGlobalWords = sizeof(gpu::Globals) / sizeof(std::uint32_t);

struct AtlasResource {
    ComPtr<ID3D12Resource> image;
    std::uint64_t revision = 0;
};

struct FrameSlot {
    ComPtr<ID3D12CommandAllocator> commands;
    ComPtr<ID3D12Resource> target;
    ComPtr<ID3D12Resource> upload;
    ComPtr<ID3D12DescriptorHeap> textures;
    gpu::Streams resident;
    std::vector<std::uint8_t> atlas_views;
    std::vector<ComPtr<ID3D12Resource>> external_images;
    std::uint8_t* mapped = nullptr;
    std::size_t capacity = 0;
    std::uint64_t completion = 0;
    UINT descriptors = 0;

    ~FrameSlot() { if (mapped) upload->Unmap(0, nullptr); }
};

D3D12_RESOURCE_DESC texture_desc(UINT width, UINT height, DXGI_FORMAT format) noexcept {
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width = width;
    desc.Height = height;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.Format = format;
    desc.SampleDesc.Count = 1;
    return desc;
}

D3D12_RESOURCE_DESC buffer_desc(std::size_t bytes) noexcept {
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width = bytes;
    desc.Height = 1;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.SampleDesc.Count = 1;
    desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    return desc;
}

D3D12_TEXTURE_COPY_LOCATION subresource(ID3D12Resource* resource) noexcept {
    D3D12_TEXTURE_COPY_LOCATION location{};
    location.pResource = resource;
    location.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    return location;
}

D3D12_TEXTURE_COPY_LOCATION placed(ID3D12Resource* resource, std::size_t offset, DXGI_FORMAT format,
                                   UINT width, UINT height, UINT pitch) noexcept {
    D3D12_TEXTURE_COPY_LOCATION location{};
    location.pResource = resource;
    location.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    location.PlacedFootprint = {offset, {format, width, height, 1, pitch}};
    return location;
}

class D3D12Renderer final : public Renderer {
public:
    explicit D3D12Renderer(const PlatformWindow& window) {
        static const GraphicsLibrary runtime(L"d3d12.dll");
        const auto create = runtime.resolve<decltype(&D3D12CreateDevice)>("D3D12CreateDevice");
        require_success(create(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device_)), "D3D12CreateDevice");
        D3D12_COMMAND_QUEUE_DESC desc{};
        desc.Type = kCommandType;
        require_success(device_->CreateCommandQueue(&desc, IID_PPV_ARGS(&queue_)), "CreateCommandQueue");
        require_success(device_->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence_)), "CreateFence");
        for (auto& slot : slots_) {
            require_success(device_->CreateCommandAllocator(kCommandType, IID_PPV_ARGS(&slot.commands)), "CreateCommandAllocator");
        }
        require_success(device_->CreateCommandList(0, kCommandType, slots_[0].commands.Get(), nullptr,
                                                    IID_PPV_ARGS(&list_)), "CreateCommandList");
        require_success(list_->Close(), "Close");
        rtv_heap_ = make_heap(D3D12_DESCRIPTOR_HEAP_TYPE_RTV, kFrameCount);
        rtv_stride_ = device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        srv_stride_ = device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        sampler_stride_ = device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
        init_bindings(runtime);
        init_pipelines();
        const auto initial = window.drawable_size();
        width_ = static_cast<UINT>(std::max(1, initial.width.value));
        height_ = static_cast<UINT>(std::max(1, initial.height.value));
        if (window.native_handle()) init_swapchain(static_cast<HWND>(window.native_handle()));
        create_targets();
    }

    ~D3D12Renderer() override {
        if (fence_->GetCompletedValue() < sequence_) fence_->SetEventOnCompletion(sequence_, nullptr);
    }

    RendererBackend backend() const noexcept override { return RendererBackend::D3D12; }
    void* native_device() const noexcept override { return device_.Get(); }
    void* native_device_context() const noexcept override { return queue_.Get(); }
    RenderStats last_stats() const noexcept override { return frame_.stats; }

    void resize(Size<DevicePixels> size) override {
        if (size.is_empty()) return;
        const auto width = static_cast<UINT>(size.width.value);
        const auto height = static_cast<UINT>(size.height.value);
        if (width == width_ && height == height_) return;
        wait(sequence_);
        for (auto& slot : slots_) slot.target.Reset();
        readback_.Reset();
        ready_ = false;
        width_ = width;
        height_ = height;
        if (swapchain_) {
            require_success(swapchain_->ResizeBuffers(kFrameCount, width_, height_, kColorFormat, 0), "ResizeBuffers");
        }
        create_targets();
    }

    void draw(const Scene& scene, const TextureAtlas* atlas, Rgba clear) override {
        frame_.encode(scene, atlas, backend());
        const auto index = swapchain_ ? swapchain_->GetCurrentBackBufferIndex() : 0;
        auto& slot = slots_[index];
        begin(slot);
        if (atlas && atlas->generation() != generation_) {
            wait(sequence_);
            pages_.clear();
            for (auto& item : slots_) item.atlas_views.clear();
            generation_ = atlas->generation();
        }
        const auto page_count = atlas ? static_cast<UINT>(atlas->page_count()) : 0;
        if (pages_.size() <= page_count) pages_.resize(page_count + 1);
        frame_.plan_copies(D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT, D3D12_TEXTURE_DATA_PITCH_ALIGNMENT,
                           [this](const AtlasTexturePage& page) { return pages_[page.id].revision; });
        prepare_upload(slot);
        for (const auto& copy : frame_.copies) upload_texture(slot, copy);
        prepare_views(slot, page_count);

        if (swapchain_) transition(slot.target.Get(), D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET);
        const auto target = rtv(index);
        const auto rgba = gpu::premultiplied(clear);
        list_->OMSetRenderTargets(1, &target, FALSE, nullptr);
        list_->ClearRenderTargetView(target, rgba.data(), 0, nullptr);
        const D3D12_VIEWPORT viewport{0.0f, 0.0f, static_cast<float>(width_), static_cast<float>(height_), 0.0f, 1.0f};
        const D3D12_RECT scissor{0, 0, static_cast<LONG>(width_), static_cast<LONG>(height_)};
        list_->RSSetViewports(1, &viewport);
        list_->RSSetScissorRects(1, &scissor);
        list_->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        list_->SetGraphicsRootSignature(signature_.Get());
        ID3D12DescriptorHeap* heaps[]{slot.textures.Get(), samplers_.Get()};
        list_->SetDescriptorHeaps(2, heaps);
        std::size_t active = gpu::kPipelineCount;
        for (const auto& draw : frame_.draws) {
            if (active != draw.pipeline()) {
                active = draw.pipeline();
                list_->SetPipelineState(pipelines_[active].Get());
                list_->SetGraphicsRootShaderResourceView(1, slot.upload->GetGPUVirtualAddress() + slot.resident[active].offset);
            }
            const auto globals = draw.globals(width_, height_);
            list_->SetGraphicsRoot32BitConstants(0, kGlobalWords, &globals, 0);
            if (draw.page || draw.external) bind_texture(slot, draw, page_count);
            list_->DrawInstanced(draw.vertices, draw.instances, 0, 0);
        }
        if (swapchain_) transition(slot.target.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT);
        submit(slot);
        ready_ = true;
    }

    bool read_frame(const FrameReader& reader) override {
        if (swapchain_ || !ready_) return false;
        auto& slot = slots_[0];
        const auto pitch = static_cast<UINT>(gpu::align_up(width_ * 4, D3D12_TEXTURE_DATA_PITCH_ALIGNMENT));
        if (!readback_) {
            readback_ = make_resource(buffer_desc(static_cast<std::size_t>(pitch) * height_), D3D12_HEAP_TYPE_READBACK,
                                      D3D12_RESOURCE_STATE_COPY_DEST);
        }
        begin(slot);
        const auto source = subresource(slot.target.Get());
        const auto destination = placed(readback_.Get(), 0, kColorFormat, width_, height_, pitch);
        transition(slot.target.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
        list_->CopyTextureRegion(&destination, 0, 0, 0, &source, nullptr);
        transition(slot.target.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
        submit(slot);
        wait(slot.completion);
        void* pixels = nullptr;
        require_success(readback_->Map(0, nullptr, &pixels), "Map(readback)");
        struct ReadMapping {
            ID3D12Resource* buffer;
            ~ReadMapping() {
                const D3D12_RANGE empty{};
                buffer->Unmap(0, &empty);
            }
        } mapping{readback_.Get()};
        const Size<DevicePixels> size{DevicePixels{static_cast<int>(width_)}, DevicePixels{static_cast<int>(height_)}};
        return reader({size, pitch, static_cast<const std::uint8_t*>(pixels)});
    }

private:
    ComPtr<ID3D12Resource> make_resource(const D3D12_RESOURCE_DESC& desc, D3D12_HEAP_TYPE type,
                                        D3D12_RESOURCE_STATES state) const {
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = type;
        heap.CreationNodeMask = heap.VisibleNodeMask = 1;
        ComPtr<ID3D12Resource> result;
        require_success(device_->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, state, nullptr,
                                                         IID_PPV_ARGS(&result)), "CreateCommittedResource");
        return result;
    }

    ComPtr<ID3D12DescriptorHeap> make_heap(D3D12_DESCRIPTOR_HEAP_TYPE type, UINT count) const {
        D3D12_DESCRIPTOR_HEAP_DESC desc{};
        desc.Type = type;
        desc.NumDescriptors = count;
        if (type != D3D12_DESCRIPTOR_HEAP_TYPE_RTV) desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        ComPtr<ID3D12DescriptorHeap> result;
        require_success(device_->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&result)), "CreateDescriptorHeap");
        return result;
    }

    void wait(std::uint64_t completion) const {
        if (fence_->GetCompletedValue() < completion) {
            require_success(fence_->SetEventOnCompletion(completion, nullptr), "SetEventOnCompletion");
        }
    }

    void begin(FrameSlot& slot) {
        wait(slot.completion);
        slot.external_images.clear();
        require_success(slot.commands->Reset(), "Reset(allocator)");
        require_success(list_->Reset(slot.commands.Get(), nullptr), "Reset(command list)");
    }

    void submit(FrameSlot& slot) {
        require_success(list_->Close(), "Close(command list)");
        ID3D12CommandList* commands[]{list_.Get()};
        queue_->ExecuteCommandLists(1, commands);
        const auto presented = swapchain_ ? swapchain_->Present(1, 0) : S_OK;
        require_success(queue_->Signal(fence_.Get(), sequence_ + 1), "Signal");
        slot.completion = ++sequence_;
        require_success(presented, "Present");
    }

    void transition(ID3D12Resource* resource, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) {
        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition = {resource, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, before, after};
        list_->ResourceBarrier(1, &barrier);
    }

    void init_swapchain(HWND hwnd) {
        static const GraphicsLibrary runtime(L"dxgi.dll");
        const auto create = runtime.resolve<decltype(&CreateDXGIFactory2)>("CreateDXGIFactory2");
        ComPtr<IDXGIFactory4> factory;
        require_success(create(0, IID_PPV_ARGS(&factory)), "CreateDXGIFactory2");
        DXGI_SWAP_CHAIN_DESC1 desc{};
        desc.Width = width_;
        desc.Height = height_;
        desc.Format = kColorFormat;
        desc.SampleDesc.Count = 1;
        desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.BufferCount = kFrameCount;
        desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
        ComPtr<IDXGISwapChain1> swapchain;
        require_success(factory->CreateSwapChainForHwnd(queue_.Get(), hwnd, &desc, nullptr, nullptr, &swapchain),
                        "CreateSwapChainForHwnd");
        require_success(swapchain.As(&swapchain_), "IDXGISwapChain3");
        factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);
    }

    D3D12_CPU_DESCRIPTOR_HANDLE rtv(UINT index) const {
        auto handle = rtv_heap_->GetCPUDescriptorHandleForHeapStart();
        handle.ptr += static_cast<SIZE_T>(index) * rtv_stride_;
        return handle;
    }

    void create_targets() {
        for (UINT index = 0; index < (swapchain_ ? kFrameCount : 1u); ++index) {
            auto& target = slots_[index].target;
            if (swapchain_) {
                require_success(swapchain_->GetBuffer(index, IID_PPV_ARGS(&target)), "GetBuffer");
            } else {
                auto desc = texture_desc(width_, height_, kColorFormat);
                desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
                target = make_resource(desc, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_RENDER_TARGET);
            }
            device_->CreateRenderTargetView(target.Get(), nullptr, rtv(index));
        }
    }

    void init_bindings(const GraphicsLibrary& runtime) {
        const D3D12_DESCRIPTOR_RANGE texture{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 1, 0, 0};
        const D3D12_DESCRIPTOR_RANGE sampler{D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER, 1, 0, 0, 0};
        D3D12_ROOT_PARAMETER params[4]{};
        params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        params[0].Constants = {0, 0, kGlobalWords};
        params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
        params[1].Descriptor = {0, 0};
        params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        params[2].DescriptorTable = {1, &texture};
        params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        params[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        params[3].DescriptorTable = {1, &sampler};
        params[3].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_ROOT_SIGNATURE_DESC desc{};
        desc.NumParameters = 4;
        desc.pParameters = params;
        desc.Flags = D3D12_ROOT_SIGNATURE_FLAG_DENY_HULL_SHADER_ROOT_ACCESS |
                     D3D12_ROOT_SIGNATURE_FLAG_DENY_DOMAIN_SHADER_ROOT_ACCESS |
                     D3D12_ROOT_SIGNATURE_FLAG_DENY_GEOMETRY_SHADER_ROOT_ACCESS;
        const auto serialize = runtime.resolve<decltype(&D3D12SerializeRootSignature)>("D3D12SerializeRootSignature");
        ComPtr<ID3DBlob> blob;
        require_success(serialize(&desc, D3D_ROOT_SIGNATURE_VERSION_1, &blob, nullptr), "D3D12SerializeRootSignature");
        require_success(device_->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(),
                                                      IID_PPV_ARGS(&signature_)), "CreateRootSignature");
        samplers_ = make_heap(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER, 2);
        auto handle = samplers_->GetCPUDescriptorHandleForHeapStart();
        D3D12_SAMPLER_DESC state{};
        state.AddressU = state.AddressV = state.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        state.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
        state.MaxAnisotropy = 1;
        state.MaxLOD = D3D12_FLOAT32_MAX;
        state.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        device_->CreateSampler(&state, handle);
        state.Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
        handle.ptr += sampler_stride_;
        device_->CreateSampler(&state, handle);
    }

    void init_pipelines() {
        D3D12_GRAPHICS_PIPELINE_STATE_DESC desc{};
        desc.pRootSignature = signature_.Get();
        desc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        desc.RasterizerState.DepthClipEnable = TRUE;
        desc.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_ALWAYS;
        desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        desc.NumRenderTargets = 1;
        desc.RTVFormats[0] = kColorFormat;
        desc.SampleDesc.Count = 1;
        desc.SampleMask = 0xFFFFFFFFu;
        auto& blend = desc.BlendState.RenderTarget[0];
        blend.BlendEnable = TRUE;
        blend.BlendOp = blend.BlendOpAlpha = D3D12_BLEND_OP_ADD;
        blend.SrcBlendAlpha = D3D12_BLEND_ONE;
        blend.LogicOp = D3D12_LOGIC_OP_NOOP;
        blend.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
        for (std::size_t index = 0; index < pipelines_.size(); ++index) {
            const bool subpixel = index == static_cast<std::size_t>(PrimitiveKind::SubpixelSprite);
            blend.SrcBlend = subpixel ? D3D12_BLEND_ONE : D3D12_BLEND_SRC_ALPHA;
            blend.DestBlend = subpixel ? D3D12_BLEND_INV_SRC1_COLOR : D3D12_BLEND_INV_SRC_ALPHA;
            blend.DestBlendAlpha = subpixel ? D3D12_BLEND_INV_SRC1_ALPHA : D3D12_BLEND_INV_SRC_ALPHA;
            const auto& shaders = dxil::pipelines[index];
            desc.VS = {shaders.vertex.data(), shaders.vertex.size_bytes()};
            desc.PS = {shaders.pixel.data(), shaders.pixel.size_bytes()};
            require_success(device_->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&pipelines_[index])),
                            "CreateGraphicsPipelineState");
        }
    }

    void prepare_upload(FrameSlot& slot) {
        const bool replaced = slot.capacity < frame_.upload_size;
        if (replaced) {
            if (slot.mapped) {
                slot.upload->Unmap(0, nullptr);
                slot.mapped = nullptr;
            }
            slot.capacity = gpu::align_up(frame_.upload_size, 65536);
            slot.upload = make_resource(buffer_desc(slot.capacity), D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ);
            const D3D12_RANGE empty{};
            void* mapped = nullptr;
            require_success(slot.upload->Map(0, &empty, &mapped), "Map(upload)");
            slot.mapped = static_cast<std::uint8_t*>(mapped);
        }
        frame_.write(slot.mapped, slot.resident, replaced);
    }

    void upload_texture(FrameSlot& slot, const gpu::AtlasCopy& copy) {
        const auto& page = *copy.page;
        auto& entry = pages_[page.id];
        const auto format = page.kind == AtlasKind::Monochrome ? DXGI_FORMAT_R8_UNORM : kColorFormat;
        if (!entry.image) {
            const auto desc = texture_desc(page.width, page.height, format);
            entry.image = make_resource(desc, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COPY_DEST);
        } else {
            transition(entry.image.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_DEST);
        }
        const auto source = placed(slot.upload.Get(), copy.offset, format, copy.bounds.size.width.value,
                                   copy.bounds.size.height.value, static_cast<UINT>(copy.row_pitch));
        const auto destination = subresource(entry.image.Get());
        list_->CopyTextureRegion(&destination, copy.bounds.left().value, copy.bounds.top().value, 0, &source, nullptr);
        transition(entry.image.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        entry.revision = page.revision;
    }

    void prepare_views(FrameSlot& slot, UINT count) {
        const auto required = count + frame_.stats.external_textures + 1;
        if (slot.descriptors < required) {
            slot.descriptors = std::max(required, std::max(16u, slot.descriptors * 2));
            slot.textures = make_heap(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, slot.descriptors);
            slot.atlas_views.clear();
        }
        slot.atlas_views.resize(count + 1);
    }

    void bind_texture(FrameSlot& slot, const gpu::Draw& draw, UINT page_count) {
        UINT index = 0;
        ID3D12Resource* resource = nullptr;
        if (draw.external) {
            resource = static_cast<ID3D12Resource*>(draw.external->native_srv);
            slot.external_images.emplace_back(resource);
            index = page_count + static_cast<UINT>(slot.external_images.size());
        } else {
            index = draw.page->id;
            if (!slot.atlas_views[index]) {
                slot.atlas_views[index] = 1;
                resource = pages_[index].image.Get();
            }
        }
        const auto offset = static_cast<SIZE_T>(index) * srv_stride_;
        if (resource) {
            auto cpu = slot.textures->GetCPUDescriptorHandleForHeapStart();
            cpu.ptr += offset;
            device_->CreateShaderResourceView(resource, nullptr, cpu);
        }
        auto texture = slot.textures->GetGPUDescriptorHandleForHeapStart();
        texture.ptr += offset;
        list_->SetGraphicsRootDescriptorTable(2, texture);
        auto sampler = samplers_->GetGPUDescriptorHandleForHeapStart();
        if (draw.nearest) sampler.ptr += sampler_stride_;
        list_->SetGraphicsRootDescriptorTable(3, sampler);
    }

    ComPtr<ID3D12Device> device_;
    ComPtr<ID3D12CommandQueue> queue_;
    ComPtr<ID3D12Fence> fence_;
    ComPtr<ID3D12GraphicsCommandList> list_;
    ComPtr<IDXGISwapChain3> swapchain_;
    ComPtr<ID3D12RootSignature> signature_;
    ComPtr<ID3D12DescriptorHeap> samplers_;
    ComPtr<ID3D12DescriptorHeap> rtv_heap_;
    ComPtr<ID3D12Resource> readback_;
    std::array<ComPtr<ID3D12PipelineState>, gpu::kPipelineCount> pipelines_;
    std::array<FrameSlot, kFrameCount> slots_;
    std::vector<AtlasResource> pages_;
    gpu::Frame frame_;
    std::uint64_t sequence_ = 0;
    std::uint64_t generation_ = 0;
    UINT width_ = 0;
    UINT height_ = 0;
    UINT rtv_stride_ = 0;
    UINT srv_stride_ = 0;
    UINT sampler_stride_ = 0;
    bool ready_ = false;
};

}

std::unique_ptr<Renderer> create_d3d12_renderer(const PlatformWindow& window) {
    return std::make_unique<D3D12Renderer>(window);
}

}
