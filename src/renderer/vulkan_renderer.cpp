module;

#ifdef _WIN32
#include <windows.h>
#define VK_USE_PLATFORM_WIN32_KHR
#elif defined(__ANDROID__)
#include <android/native_window.h>
#define VK_USE_PLATFORM_ANDROID_KHR
#endif
#define VOLK_IMPLEMENTATION
#include <volk.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "graphics_library.hpp"
#include "cgui_spirv.hpp"

module cgui;
import :gpu_frame;

namespace cgui {
namespace {

constexpr VkFormat kAtlasBgraFormat = VK_FORMAT_B8G8R8A8_UNORM;
constexpr VkShaderStageFlags kShaderStages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
constexpr VkImageSubresourceRange kColorRange{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
constexpr VkImageSubresourceLayers kColorLayer{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
constexpr auto kForever = std::numeric_limits<std::uint64_t>::max();

void require_vk(VkResult result, const char* operation) {
    if (result != VK_SUCCESS) {
        throw std::runtime_error(std::string("cgui: ") + operation + " failed (VkResult " + std::to_string(result) + ")");
    }
}

struct VulkanLibrary {
#ifdef _WIN32
    GraphicsLibrary runtime{L"vulkan-1.dll"};
#elif defined(__ANDROID__)
    GraphicsLibrary runtime{"libvulkan.so"};
#else
    GraphicsLibrary runtime{"libvulkan.so.1"};
#endif
    std::mutex mutex;

    VulkanLibrary() { volkInitializeCustom(runtime.resolve<PFN_vkGetInstanceProcAddr>("vkGetInstanceProcAddr")); }
};

struct Buffer {
    VkBuffer handle{};
    VkDeviceMemory memory{};
    std::uint8_t* mapped = nullptr;
    VkDeviceSize capacity = 0;
};

struct Image {
    VkImage handle{};
    VkDeviceMemory memory{};
    VkImageView view{};
    std::uint64_t revision = 0;
};

struct Target {
    Image color;
    VkFramebuffer framebuffer{};
    VkSemaphore rendered{};
};

struct Binding {
    VkDescriptorSet set{};
    VkBuffer buffer{};
    VkDeviceSize offset = 0;
    VkDeviceSize size = 0;
    VkImageView image{};
    VkSampler sampler{};
};

struct Flight {
    VkCommandPool pool{};
    VkCommandBuffer commands{};
    VkFence fence{};
    VkSemaphore acquired{};
    VkDescriptorPool descriptors{};
    std::vector<Binding> bindings;
    std::vector<std::shared_ptr<void>> external_images;
    gpu::Streams resident;
    Buffer upload;
};

class VulkanRenderer final : public Renderer {
public:
    void initialize(const PlatformWindow& window) {
        create_device(window.native_handle());
        create_bindings();
        create_render_pass();
        create_pipelines();
        for (auto& flight : flights_) create_flight(flight);
        resize(window.drawable_size());
    }

    ~VulkanRenderer() override {
        if (device_) {
            api_.vkDeviceWaitIdle(device_);
            destroy_targets();
            for (auto& flight : flights_) {
                flight.external_images.clear();
                destroy_buffer(flight.upload);
                api_.vkDestroyDescriptorPool(device_, flight.descriptors, nullptr);
                api_.vkDestroySemaphore(device_, flight.acquired, nullptr);
                api_.vkDestroyFence(device_, flight.fence, nullptr);
                api_.vkDestroyCommandPool(device_, flight.pool, nullptr);
            }
            for (auto& page : pages_) destroy_image(page);
            for (const auto pipeline : pipelines_) api_.vkDestroyPipeline(device_, pipeline, nullptr);
            for (const auto sampler : samplers_) api_.vkDestroySampler(device_, sampler, nullptr);
            api_.vkDestroyRenderPass(device_, render_pass_, nullptr);
            api_.vkDestroyPipelineLayout(device_, pipeline_layout_, nullptr);
            api_.vkDestroyDescriptorSetLayout(device_, binding_layout_, nullptr);
            api_.vkDestroyDevice(device_, nullptr);
        }
        if (surface_) instance_api_.vkDestroySurfaceKHR(instance_, surface_, nullptr);
        if (instance_) instance_api_.vkDestroyInstance(instance_, nullptr);
    }

    RendererBackend backend() const noexcept override { return RendererBackend::Vulkan; }
    void* native_device() const noexcept override { return device_; }
    void* native_device_context() const noexcept override { return queue_; }
    RenderStats last_stats() const noexcept override { return frame_.stats; }

    void resize(Size<DevicePixels> size) override {
        if (requested_ == size) return;
        requested_ = size;
        rebuild_ = true;
        ready_ = false;
    }

    void draw(const Scene& scene, const TextureAtlas* atlas, Rgba clear) override {
        if (requested_.is_empty() || (rebuild_ && !create_targets())) return;
        auto& flight = flights_[next_flight_];
        wait(flight);
        std::uint32_t image_index = 0;
        if (surface_) {
            auto acquire = [&] {
                return api_.vkAcquireNextImageKHR(device_, swapchain_, kForever, flight.acquired, VK_NULL_HANDLE, &image_index);
            };
            auto status = acquire();
            if (status == VK_ERROR_OUT_OF_DATE_KHR) {
                rebuild_ = true;
                if (!create_targets()) return;
                status = acquire();
            }
            if (status == VK_SUBOPTIMAL_KHR) rebuild_ = true;
            else require_vk(status, "vkAcquireNextImageKHR");
        }
        frame_.encode(scene, atlas, backend(), storage_alignment_);
        if (atlas && atlas->generation() != generation_) {
            if (!pages_.empty()) {
                for (auto& pending : flights_) wait(pending);
                for (auto& page : pages_) destroy_image(page);
                pages_.clear();
                for (auto& pending : flights_) reset_bindings(pending);
            }
            generation_ = atlas->generation();
        }
        const auto page_count = atlas ? atlas->page_count() : 0;
        if (pages_.size() <= page_count) pages_.resize(page_count + 1);
        frame_.plan_copies(4, 1, [this](const AtlasTexturePage& page) { return pages_[page.id].revision; });
        flight.external_images.clear();
        const auto external_start = (page_count + 1) * gpu::kPipelineCount * 2;
        const bool replaced = frame_.upload_size > flight.upload.capacity;
        if (replaced) reset_bindings(flight);
        prepare_bindings(flight, external_start + frame_.stats.external_textures);
        ensure_buffer(flight.upload, frame_.upload_size, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
        frame_.write(flight.upload.mapped, flight.resident, replaced);
        begin(flight);
        for (const auto& copy : frame_.copies) upload_texture(flight, copy);
        const auto& target = targets_[image_index];
        render(flight, target, clear, external_start);
        submit(flight, surface_ ? &target : nullptr);
        if (surface_) {
            VkPresentInfoKHR info{}; info.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
            info.waitSemaphoreCount = 1;
            info.pWaitSemaphores = &target.rendered;
            info.swapchainCount = 1;
            info.pSwapchains = &swapchain_;
            info.pImageIndices = &image_index;
            const auto status = api_.vkQueuePresentKHR(queue_, &info);
            if (status == VK_ERROR_OUT_OF_DATE_KHR || status == VK_SUBOPTIMAL_KHR) rebuild_ = true;
            else require_vk(status, "vkQueuePresentKHR");
            next_flight_ = (next_flight_ + 1) % flights_.size();
        }
        ready_ = true;
    }

    bool read_frame(const FrameReader& reader) override {
        if (surface_ || !ready_) return false;
        auto& flight = flights_[0];
        wait(flight);
        const auto pitch = extent_.width * 4;
        ensure_buffer(readback_, static_cast<VkDeviceSize>(pitch) * extent_.height, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
        begin(flight);
        VkBufferImageCopy copy{};
        copy.imageSubresource = kColorLayer;
        copy.imageExtent = {extent_.width, extent_.height, 1};
        api_.vkCmdCopyImageToBuffer(flight.commands, targets_[0].color.handle, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                     readback_.handle, 1, &copy);
        VkMemoryBarrier barrier{}; barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
        api_.vkCmdPipelineBarrier(flight.commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                                  0, 1, &barrier, 0, nullptr, 0, nullptr);
        submit(flight, nullptr);
        wait(flight);
        return reader({requested_, pitch, readback_.mapped, std::nullopt});
    }

private:
    void create_device(void* native_handle) {
        static VulkanLibrary library;
        const std::lock_guard lock(library.mutex);
        VkApplicationInfo application{}; application.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
        application.pEngineName = "cgui";
        application.apiVersion = VK_API_VERSION_1_1;
#ifdef _WIN32
        const char* extensions[]{VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_WIN32_SURFACE_EXTENSION_NAME};
#elif defined(__ANDROID__)
        const char* extensions[]{VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_ANDROID_SURFACE_EXTENSION_NAME};
#else
        const char* extensions[]{VK_KHR_SURFACE_EXTENSION_NAME};
#endif
        VkInstanceCreateInfo info{}; info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
        info.pApplicationInfo = &application;
        if (native_handle) {
            info.enabledExtensionCount = static_cast<std::uint32_t>(std::size(extensions));
            info.ppEnabledExtensionNames = extensions;
        }
        require_vk(vkCreateInstance(&info, nullptr, &instance_), "vkCreateInstance");
        volkLoadInstanceTable(&instance_api_, instance_);
        if (native_handle) {
#ifdef _WIN32
            VkWin32SurfaceCreateInfoKHR surface{}; surface.sType = VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR;
            surface.hinstance = GetModuleHandleW(nullptr);
            surface.hwnd = static_cast<HWND>(native_handle);
            require_vk(instance_api_.vkCreateWin32SurfaceKHR(instance_, &surface, nullptr, &surface_), "vkCreateWin32SurfaceKHR");
#elif defined(__ANDROID__)
            VkAndroidSurfaceCreateInfoKHR surface{}; surface.sType = VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR;
            surface.window = static_cast<ANativeWindow*>(native_handle);
            require_vk(instance_api_.vkCreateAndroidSurfaceKHR(instance_, &surface, nullptr, &surface_), "vkCreateAndroidSurfaceKHR");
#endif
        }
        select_adapter();
        instance_api_.vkGetPhysicalDeviceMemoryProperties(adapter_, &memory_);
        const float priority = 1.0f;
        VkDeviceQueueCreateInfo queue{}; queue.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
        queue.queueFamilyIndex = queue_family_;
        queue.queueCount = 1;
        queue.pQueuePriorities = &priority;
        VkPhysicalDeviceFeatures enabled{};
        enabled.dualSrcBlend = dual_src_blend_ ? VK_TRUE : VK_FALSE;
        VkDeviceCreateInfo device{}; device.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
        device.queueCreateInfoCount = 1;
        device.pQueueCreateInfos = &queue;
        device.pEnabledFeatures = &enabled;
        const char* swapchain = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
        if (surface_) {
            device.enabledExtensionCount = 1;
            device.ppEnabledExtensionNames = &swapchain;
        }
        require_vk(instance_api_.vkCreateDevice(adapter_, &device, nullptr, &device_), "vkCreateDevice");
        volkLoadDeviceTable(&api_, device_);
        api_.vkGetDeviceQueue(device_, queue_family_, 0, &queue_);
    }

    void select_adapter() {
        std::uint32_t count = 0;
        require_vk(instance_api_.vkEnumeratePhysicalDevices(instance_, &count, nullptr), "vkEnumeratePhysicalDevices");
        std::vector<VkPhysicalDevice> devices(count);
        require_vk(instance_api_.vkEnumeratePhysicalDevices(instance_, &count, devices.data()), "vkEnumeratePhysicalDevices");

        auto try_select = [&](bool require_dual_src) -> bool {
            for (const auto device : devices) {
                VkPhysicalDeviceProperties properties{};
                VkPhysicalDeviceFeatures features{};
                instance_api_.vkGetPhysicalDeviceProperties(device, &properties);
                instance_api_.vkGetPhysicalDeviceFeatures(device, &features);
                if (properties.apiVersion < VK_API_VERSION_1_1) continue;
                if (require_dual_src && !features.dualSrcBlend) continue;
                VkSurfaceFormatKHR chosen{kAtlasBgraFormat, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR};
                if (surface_) {
                    const auto fmt = choose_surface_format(device);
                    if (!fmt) continue;
                    chosen = *fmt;
                }
                std::uint32_t families = 0;
                instance_api_.vkGetPhysicalDeviceQueueFamilyProperties(device, &families, nullptr);
                std::vector<VkQueueFamilyProperties> queues(families);
                instance_api_.vkGetPhysicalDeviceQueueFamilyProperties(device, &families, queues.data());
                for (std::uint32_t index = 0; index < families; ++index) {
                    if (!(queues[index].queueFlags & VK_QUEUE_GRAPHICS_BIT)) continue;
                    if (surface_) {
                        VkBool32 supported = VK_FALSE;
                        require_vk(instance_api_.vkGetPhysicalDeviceSurfaceSupportKHR(device, index, surface_, &supported),
                                   "vkGetPhysicalDeviceSurfaceSupportKHR");
                        if (!supported) continue;
                    }
                    adapter_ = device;
                    queue_family_ = index;
                    storage_alignment_ = static_cast<std::size_t>(properties.limits.minStorageBufferOffsetAlignment);
                    dual_src_blend_ = features.dualSrcBlend == VK_TRUE;
                    surface_format_ = chosen.format;
                    surface_color_space_ = chosen.colorSpace;
                    return true;
                }
            }
            return false;
        };

        if (try_select(true) || try_select(false)) return;
        throw std::runtime_error("cgui: Vulkan 1.1 graphics queue required");
    }

    std::optional<VkSurfaceFormatKHR> choose_surface_format(VkPhysicalDevice device) const {
        std::uint32_t count = 0;
        require_vk(instance_api_.vkEnumerateDeviceExtensionProperties(device, nullptr, &count, nullptr),
                   "vkEnumerateDeviceExtensionProperties");
        std::vector<VkExtensionProperties> extensions(count);
        require_vk(instance_api_.vkEnumerateDeviceExtensionProperties(device, nullptr, &count, extensions.data()),
                   "vkEnumerateDeviceExtensionProperties");
        if (std::ranges::none_of(extensions, [](const auto& extension) {
                return std::string_view(extension.extensionName) == VK_KHR_SWAPCHAIN_EXTENSION_NAME;
            })) return std::nullopt;
        count = 0;
        require_vk(instance_api_.vkGetPhysicalDeviceSurfaceFormatsKHR(device, surface_, &count, nullptr),
                   "vkGetPhysicalDeviceSurfaceFormatsKHR");
        if (count == 0) return std::nullopt;
        std::vector<VkSurfaceFormatKHR> formats(count);
        require_vk(instance_api_.vkGetPhysicalDeviceSurfaceFormatsKHR(device, surface_, &count, formats.data()),
                   "vkGetPhysicalDeviceSurfaceFormatsKHR");

#ifdef _WIN32
        constexpr VkFormat kPreferredFormats[] = {VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM};
#else
        constexpr VkFormat kPreferredFormats[] = {VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_B8G8R8A8_UNORM};
#endif
        if (formats.size() == 1 && formats[0].format == VK_FORMAT_UNDEFINED) {
            return VkSurfaceFormatKHR{kPreferredFormats[0], VK_COLOR_SPACE_SRGB_NONLINEAR_KHR};
        }
        for (const auto desired : kPreferredFormats) {
            for (const auto& candidate : formats) {
                if (candidate.format == desired && candidate.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
                    return candidate;
                }
            }
        }
        for (const auto desired : kPreferredFormats) {
            for (const auto& candidate : formats) {
                if (candidate.format == desired) return candidate;
            }
        }
        return formats.front();
    }

    VkDeviceMemory allocate(VkMemoryRequirements requirements, VkMemoryPropertyFlags flags) const {
        VkMemoryAllocateInfo info{}; info.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        info.allocationSize = requirements.size;
        for (std::uint32_t index = 0; index < memory_.memoryTypeCount; ++index) {
            if (!(requirements.memoryTypeBits & (1u << index))) continue;
            if ((memory_.memoryTypes[index].propertyFlags & flags) != flags) continue;
            info.memoryTypeIndex = index;
            VkDeviceMemory memory{};
            require_vk(api_.vkAllocateMemory(device_, &info, nullptr, &memory), "vkAllocateMemory");
            return memory;
        }
        throw std::runtime_error("cgui: no matching Vulkan memory type");
    }

    void destroy_buffer(Buffer& buffer) const {
        if (buffer.mapped) api_.vkUnmapMemory(device_, buffer.memory);
        api_.vkDestroyBuffer(device_, buffer.handle, nullptr);
        api_.vkFreeMemory(device_, buffer.memory, nullptr);
        buffer = {};
    }

    void ensure_buffer(Buffer& buffer, VkDeviceSize bytes, VkBufferUsageFlags usage) const {
        if (buffer.capacity >= bytes) return;
        destroy_buffer(buffer);
        VkBufferCreateInfo info{}; info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        info.size = gpu::align_up(static_cast<std::size_t>(bytes), 65536);
        info.usage = usage;
        info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        require_vk(api_.vkCreateBuffer(device_, &info, nullptr, &buffer.handle), "vkCreateBuffer");
        VkMemoryRequirements requirements{};
        api_.vkGetBufferMemoryRequirements(device_, buffer.handle, &requirements);
        buffer.memory = allocate(requirements, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        require_vk(api_.vkBindBufferMemory(device_, buffer.handle, buffer.memory, 0), "vkBindBufferMemory");
        void* mapped = nullptr;
        require_vk(api_.vkMapMemory(device_, buffer.memory, 0, VK_WHOLE_SIZE, 0, &mapped), "vkMapMemory");
        buffer.mapped = static_cast<std::uint8_t*>(mapped);
        buffer.capacity = info.size;
    }

    void create_view(Image& image, VkFormat format) const {
        VkImageViewCreateInfo info{}; info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        info.image = image.handle;
        info.viewType = VK_IMAGE_VIEW_TYPE_2D;
        info.format = format;
        info.subresourceRange = kColorRange;
        require_vk(api_.vkCreateImageView(device_, &info, nullptr, &image.view), "vkCreateImageView");
    }

    void create_image(Image& image, VkExtent2D extent, VkFormat format, VkImageUsageFlags usage) const {
        VkImageCreateInfo info{}; info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        info.imageType = VK_IMAGE_TYPE_2D;
        info.format = format;
        info.extent = {extent.width, extent.height, 1};
        info.mipLevels = info.arrayLayers = 1;
        info.samples = VK_SAMPLE_COUNT_1_BIT;
        info.tiling = VK_IMAGE_TILING_OPTIMAL;
        info.usage = usage;
        info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        require_vk(api_.vkCreateImage(device_, &info, nullptr, &image.handle), "vkCreateImage");
        VkMemoryRequirements requirements{};
        api_.vkGetImageMemoryRequirements(device_, image.handle, &requirements);
        image.memory = allocate(requirements, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        require_vk(api_.vkBindImageMemory(device_, image.handle, image.memory, 0), "vkBindImageMemory");
        create_view(image, format);
    }

    void destroy_image(Image& image, bool borrowed = false) const {
        api_.vkDestroyImageView(device_, image.view, nullptr);
        if (!borrowed) {
            api_.vkDestroyImage(device_, image.handle, nullptr);
            api_.vkFreeMemory(device_, image.memory, nullptr);
        }
        image = {};
    }

    void destroy_targets() {
        if (device_ && (!targets_.empty() || swapchain_)) {
            api_.vkDeviceWaitIdle(device_);
        }
        for (auto& target : targets_) {
            api_.vkDestroyFramebuffer(device_, target.framebuffer, nullptr);
            api_.vkDestroySemaphore(device_, target.rendered, nullptr);
            destroy_image(target.color, surface_ != VK_NULL_HANDLE);
        }
        targets_.clear();
        if (swapchain_) {
            api_.vkDestroySwapchainKHR(device_, swapchain_, nullptr);
            swapchain_ = VK_NULL_HANDLE;
        }
        destroy_buffer(readback_);
    }

    static VkCompositeAlphaFlagBitsKHR choose_composite_alpha(VkCompositeAlphaFlagsKHR supported) noexcept {
        constexpr VkCompositeAlphaFlagBitsKHR kCompositeAlphaOrder[] = {
            VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
            VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR,
            VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR,
            VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR,
        };
        for (const auto flag : kCompositeAlphaOrder) {
            if (supported & flag) return flag;
        }
        return VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    }

    bool create_targets() {
        VkExtent2D size{static_cast<std::uint32_t>(requested_.width.value), static_cast<std::uint32_t>(requested_.height.value)};
        VkSurfaceCapabilitiesKHR caps{};
        if (surface_) {
            require_vk(instance_api_.vkGetPhysicalDeviceSurfaceCapabilitiesKHR(adapter_, surface_, &caps),
                       "vkGetPhysicalDeviceSurfaceCapabilitiesKHR");
            if (caps.currentExtent.width == std::numeric_limits<std::uint32_t>::max()) {
                size.width = std::clamp(size.width, caps.minImageExtent.width, caps.maxImageExtent.width);
                size.height = std::clamp(size.height, caps.minImageExtent.height, caps.maxImageExtent.height);
            } else {
                size = caps.currentExtent;
            }
        }
        if (!size.width || !size.height) return false;
        if (!targets_.empty() || swapchain_) {
            require_vk(api_.vkDeviceWaitIdle(device_), "vkDeviceWaitIdle");
            destroy_targets();
        }
        extent_ = size;
        if (surface_) {
            VkSwapchainCreateInfoKHR info{}; info.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
            info.surface = surface_;
            info.minImageCount = caps.minImageCount + 1;
            if (caps.maxImageCount) info.minImageCount = std::min(info.minImageCount, caps.maxImageCount);
            info.imageFormat = surface_format_;
            info.imageColorSpace = surface_color_space_;
            info.imageExtent = extent_;
            info.imageArrayLayers = 1;
            info.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
            info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
            info.preTransform = (caps.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR)
                                    ? VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR
                                    : caps.currentTransform;
            info.compositeAlpha = choose_composite_alpha(caps.supportedCompositeAlpha);
            info.presentMode = VK_PRESENT_MODE_FIFO_KHR;
            info.clipped = VK_TRUE;
            require_vk(api_.vkCreateSwapchainKHR(device_, &info, nullptr, &swapchain_), "vkCreateSwapchainKHR");
            std::uint32_t count = 0;
            require_vk(api_.vkGetSwapchainImagesKHR(device_, swapchain_, &count, nullptr), "vkGetSwapchainImagesKHR");
            std::vector<VkImage> images(count);
            require_vk(api_.vkGetSwapchainImagesKHR(device_, swapchain_, &count, images.data()), "vkGetSwapchainImagesKHR");
            targets_.resize(count);
            for (std::uint32_t index = 0; index < count; ++index) {
                auto& target = targets_[index];
                target.color.handle = images[index];
                create_view(target.color, surface_format_);
                target.rendered = create_semaphore();
            }
        } else {
            targets_.resize(1);
            create_image(targets_[0].color, extent_, surface_format_,
                         VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
        }
        for (auto& target : targets_) {
            VkFramebufferCreateInfo info{}; info.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
            info.renderPass = render_pass_;
            info.attachmentCount = 1;
            info.pAttachments = &target.color.view;
            info.width = extent_.width;
            info.height = extent_.height;
            info.layers = 1;
            require_vk(api_.vkCreateFramebuffer(device_, &info, nullptr, &target.framebuffer), "vkCreateFramebuffer");
        }
        rebuild_ = false;
        return true;
    }

    void create_bindings() {
        const VkDescriptorSetLayoutBinding bindings[]{
            {0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, kShaderStages, nullptr},
            {1, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
            {2, VK_DESCRIPTOR_TYPE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}};
        VkDescriptorSetLayoutCreateInfo layout{}; layout.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        layout.bindingCount = 3;
        layout.pBindings = bindings;
        require_vk(api_.vkCreateDescriptorSetLayout(device_, &layout, nullptr, &binding_layout_), "vkCreateDescriptorSetLayout");
        const VkPushConstantRange constants{kShaderStages, 0, sizeof(gpu::Globals)};
        VkPipelineLayoutCreateInfo pipeline{}; pipeline.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        pipeline.setLayoutCount = 1;
        pipeline.pSetLayouts = &binding_layout_;
        pipeline.pushConstantRangeCount = 1;
        pipeline.pPushConstantRanges = &constants;
        require_vk(api_.vkCreatePipelineLayout(device_, &pipeline, nullptr, &pipeline_layout_), "vkCreatePipelineLayout");
        for (std::size_t index = 0; index < samplers_.size(); ++index) {
            VkSamplerCreateInfo sampler{}; sampler.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
            sampler.minFilter = sampler.magFilter = index ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
            sampler.addressModeU = sampler.addressModeV = sampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            sampler.maxLod = VK_LOD_CLAMP_NONE;
            require_vk(api_.vkCreateSampler(device_, &sampler, nullptr, &samplers_[index]), "vkCreateSampler");
        }
    }

    void create_render_pass() {
        VkAttachmentDescription color{};
        color.format = surface_format_;
        color.samples = VK_SAMPLE_COUNT_1_BIT;
        color.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        color.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        color.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        color.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        color.finalLayout = surface_ ? VK_IMAGE_LAYOUT_PRESENT_SRC_KHR : VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        const VkAttachmentReference target{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkSubpassDescription subpass{};
        subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        subpass.colorAttachmentCount = 1;
        subpass.pColorAttachments = &target;
        const VkSubpassDependency dependencies[]{
            {VK_SUBPASS_EXTERNAL, 0, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
             VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, 0},
            {0, VK_SUBPASS_EXTERNAL, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
             VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT, 0}};
        VkRenderPassCreateInfo info{}; info.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
        info.attachmentCount = 1;
        info.pAttachments = &color;
        info.subpassCount = 1;
        info.pSubpasses = &subpass;
        info.dependencyCount = surface_ ? 1 : 2;
        info.pDependencies = dependencies;
        require_vk(api_.vkCreateRenderPass(device_, &info, nullptr, &render_pass_), "vkCreateRenderPass");
    }

    VkShaderModule shader(std::span<const std::uint32_t> code) const {
        VkShaderModuleCreateInfo info{}; info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
        info.codeSize = code.size_bytes();
        info.pCode = code.data();
        VkShaderModule result{};
        require_vk(api_.vkCreateShaderModule(device_, &info, nullptr, &result), "vkCreateShaderModule");
        return result;
    }

    void create_pipelines() {
        VkPipelineVertexInputStateCreateInfo inputs{}; inputs.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
        VkPipelineInputAssemblyStateCreateInfo assembly{}; assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
        assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo viewport{}; viewport.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
        viewport.viewportCount = viewport.scissorCount = 1;
        VkPipelineRasterizationStateCreateInfo raster{}; raster.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
        raster.polygonMode = VK_POLYGON_MODE_FILL;
        raster.cullMode = VK_CULL_MODE_NONE;
        raster.lineWidth = 1.0f;
        VkPipelineMultisampleStateCreateInfo samples{}; samples.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
        samples.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        VkPipelineColorBlendAttachmentState blend{};
        blend.blendEnable = VK_TRUE;
        blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        blend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        VkPipelineColorBlendStateCreateInfo colors{}; colors.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
        colors.attachmentCount = 1;
        colors.pAttachments = &blend;
        const VkDynamicState states[]{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dynamic{}; dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
        dynamic.dynamicStateCount = 2;
        dynamic.pDynamicStates = states;
        VkPipelineShaderStageCreateInfo stages[2]{};
        stages[0].sType = stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
        stages[0].pName = "vs_main";
        stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
        stages[1].pName = "ps_main";
        VkGraphicsPipelineCreateInfo info{}; info.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
        info.stageCount = 2;
        info.pStages = stages;
        info.pVertexInputState = &inputs;
        info.pInputAssemblyState = &assembly;
        info.pViewportState = &viewport;
        info.pRasterizationState = &raster;
        info.pMultisampleState = &samples;
        info.pColorBlendState = &colors;
        info.pDynamicState = &dynamic;
        info.layout = pipeline_layout_;
        info.renderPass = render_pass_;
        for (std::size_t index = 0; index < pipelines_.size(); ++index) {
            const bool subpixel = index == static_cast<std::size_t>(PrimitiveKind::SubpixelSprite);
            if (subpixel && !dual_src_blend_) {
                pipelines_[index] = VK_NULL_HANDLE;
                continue;
            }
            blend.srcColorBlendFactor = subpixel ? VK_BLEND_FACTOR_ONE : VK_BLEND_FACTOR_SRC_ALPHA;
            blend.dstColorBlendFactor = subpixel ? VK_BLEND_FACTOR_ONE_MINUS_SRC1_COLOR : VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            blend.dstAlphaBlendFactor = subpixel ? VK_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA : VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            struct Modules {
                const VolkDeviceTable& api;
                VkDevice device;
                VkPipelineShaderStageCreateInfo* shaders;

                Modules(const VolkDeviceTable& table, VkDevice handle, VkPipelineShaderStageCreateInfo* pair)
                    : api(table), device(handle), shaders(pair) {}
                ~Modules() {
                    api.vkDestroyShaderModule(device, shaders[0].module, nullptr);
                    api.vkDestroyShaderModule(device, shaders[1].module, nullptr);
                }
            } modules{api_, device_, stages};
            stages[0].module = stages[1].module = VK_NULL_HANDLE;
            stages[0].module = shader(spirv::pipelines[index].vertex);
            stages[1].module = shader(spirv::pipelines[index].pixel);
            require_vk(api_.vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &info, nullptr, &pipelines_[index]),
                       "vkCreateGraphicsPipelines");
        }
    }

    VkSemaphore create_semaphore() const {
        VkSemaphoreCreateInfo info{}; info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        VkSemaphore result{};
        require_vk(api_.vkCreateSemaphore(device_, &info, nullptr, &result), "vkCreateSemaphore");
        return result;
    }

    void create_flight(Flight& flight) const {
        VkCommandPoolCreateInfo pool{}; pool.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        pool.queueFamilyIndex = queue_family_;
        pool.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
        require_vk(api_.vkCreateCommandPool(device_, &pool, nullptr, &flight.pool), "vkCreateCommandPool");
        VkCommandBufferAllocateInfo commands{}; commands.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        commands.commandPool = flight.pool;
        commands.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        commands.commandBufferCount = 1;
        require_vk(api_.vkAllocateCommandBuffers(device_, &commands, &flight.commands), "vkAllocateCommandBuffers");
        VkFenceCreateInfo fence{}; fence.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        fence.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        require_vk(api_.vkCreateFence(device_, &fence, nullptr, &flight.fence), "vkCreateFence");
        if (surface_) flight.acquired = create_semaphore();
    }

    void wait(const Flight& flight) const {
        require_vk(api_.vkWaitForFences(device_, 1, &flight.fence, VK_TRUE, kForever), "vkWaitForFences");
    }

    void begin(const Flight& flight) const {
        require_vk(api_.vkResetCommandPool(device_, flight.pool, 0), "vkResetCommandPool");
        VkCommandBufferBeginInfo info{}; info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        require_vk(api_.vkBeginCommandBuffer(flight.commands, &info), "vkBeginCommandBuffer");
    }

    void submit(const Flight& flight, const Target* present) const {
        require_vk(api_.vkEndCommandBuffer(flight.commands), "vkEndCommandBuffer");
        VkSubmitInfo info{}; info.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        const VkPipelineStageFlags stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        if (present) {
            info.waitSemaphoreCount = 1;
            info.pWaitSemaphores = &flight.acquired;
            info.pWaitDstStageMask = &stage;
            info.signalSemaphoreCount = 1;
            info.pSignalSemaphores = &present->rendered;
        }
        info.commandBufferCount = 1;
        info.pCommandBuffers = &flight.commands;
        require_vk(api_.vkResetFences(device_, 1, &flight.fence), "vkResetFences");
        require_vk(api_.vkQueueSubmit(queue_, 1, &info, flight.fence), "vkQueueSubmit");
    }

    void reset_bindings(Flight& flight) const {
        if (!flight.descriptors) return;
        require_vk(api_.vkResetDescriptorPool(device_, flight.descriptors, 0), "vkResetDescriptorPool");
        std::ranges::fill(flight.bindings, Binding{});
    }

    void prepare_bindings(Flight& flight, std::size_t required) const {
        if (flight.bindings.size() >= required) return;
        api_.vkDestroyDescriptorPool(device_, flight.descriptors, nullptr);
        flight.descriptors = VK_NULL_HANDLE;
        const auto count = static_cast<std::uint32_t>(std::max(required, flight.bindings.size() * 2));
        const VkDescriptorPoolSize sizes[]{{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, count},
                                            {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, count},
                                            {VK_DESCRIPTOR_TYPE_SAMPLER, count}};
        VkDescriptorPoolCreateInfo info{}; info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        info.maxSets = count;
        info.poolSizeCount = 3;
        info.pPoolSizes = sizes;
        require_vk(api_.vkCreateDescriptorPool(device_, &info, nullptr, &flight.descriptors), "vkCreateDescriptorPool");
        flight.bindings.assign(count, Binding{});
    }

    VkDescriptorSet bind(Flight& flight, const gpu::Draw& draw, std::size_t external_start) const {
        const auto& stream = flight.resident[draw.pipeline()];
        auto index = ((draw.page ? draw.page->id : 0) * gpu::kPipelineCount + draw.pipeline()) * 2 + draw.nearest;
        VkImageView view{};
        if (draw.external) {
            index = external_start + flight.external_images.size();
            flight.external_images.push_back(draw.external->native_owner);
            view = static_cast<VkImageView>(draw.external->native_srv);
        } else if (draw.page) {
            view = pages_[draw.page->id].view;
        }
        auto& binding = flight.bindings[index];
        const auto sampler = samplers_[draw.nearest];
        if (!binding.set) {
            VkDescriptorSetAllocateInfo alloc{}; alloc.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
            alloc.descriptorPool = flight.descriptors;
            alloc.descriptorSetCount = 1;
            alloc.pSetLayouts = &binding_layout_;
            require_vk(api_.vkAllocateDescriptorSets(device_, &alloc, &binding.set), "vkAllocateDescriptorSets");
        } else if (!draw.external && binding.buffer == flight.upload.handle && binding.offset == stream.offset &&
                   binding.size == stream.size() && binding.image == view && binding.sampler == sampler) {
            return binding.set;
        }
        binding.buffer = flight.upload.handle;
        binding.offset = stream.offset;
        binding.size = stream.size();
        binding.image = view;
        binding.sampler = sampler;
        const VkDescriptorBufferInfo buffer{binding.buffer, binding.offset, binding.size};
        const VkDescriptorImageInfo image{sampler, view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet writes[3]{};
        for (std::uint32_t slot = 0; slot < 3; ++slot) {
            writes[slot].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[slot].dstSet = binding.set;
            writes[slot].dstBinding = slot;
            writes[slot].descriptorCount = 1;
        }
        writes[0].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        writes[0].pBufferInfo = &buffer;
        writes[1].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
        writes[1].pImageInfo = &image;
        writes[2].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
        writes[2].pImageInfo = &image;
        api_.vkUpdateDescriptorSets(device_, view ? 3 : 1, writes, 0, nullptr);
        return binding.set;
    }

    void upload_texture(const Flight& flight, const gpu::AtlasCopy& copy) {
        const auto& page = *copy.page;
        auto& image = pages_[page.id];
        if (!image.handle) {
            const auto format = page.kind == AtlasKind::Monochrome ? VK_FORMAT_R8_UNORM : kAtlasBgraFormat;
            create_image(image, {static_cast<std::uint32_t>(page.width), static_cast<std::uint32_t>(page.height)},
                         format, VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
        }
        VkImageMemoryBarrier barrier{}; barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.image = image.handle;
        barrier.subresourceRange = kColorRange;
        barrier.oldLayout = image.revision ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED;
        barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barrier.srcAccessMask = image.revision ? VK_ACCESS_SHADER_READ_BIT : 0;
        barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        const auto source = image.revision ? VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
        api_.vkCmdPipelineBarrier(flight.commands, source, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                  0, 0, nullptr, 0, nullptr, 1, &barrier);
        VkBufferImageCopy region{};
        region.bufferOffset = copy.offset;
        region.imageSubresource = kColorLayer;
        region.imageOffset = {copy.bounds.left().value, copy.bounds.top().value, 0};
        region.imageExtent = {static_cast<std::uint32_t>(copy.bounds.size.width.value),
                              static_cast<std::uint32_t>(copy.bounds.size.height.value), 1};
        api_.vkCmdCopyBufferToImage(flight.commands, flight.upload.handle, image.handle,
                                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
        barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        api_.vkCmdPipelineBarrier(flight.commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                                  0, 0, nullptr, 0, nullptr, 1, &barrier);
        image.revision = page.revision;
    }

    void render(Flight& flight, const Target& target, Rgba clear, std::size_t external_start) const {
        VkClearValue background{};
        std::ranges::copy(gpu::premultiplied(clear), background.color.float32);
        VkRenderPassBeginInfo pass{}; pass.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        pass.renderPass = render_pass_;
        pass.framebuffer = target.framebuffer;
        pass.renderArea.extent = extent_;
        pass.clearValueCount = 1;
        pass.pClearValues = &background;
        const auto commands = flight.commands;
        api_.vkCmdBeginRenderPass(commands, &pass, VK_SUBPASS_CONTENTS_INLINE);
        const VkViewport viewport{0.0f, 0.0f, static_cast<float>(extent_.width), static_cast<float>(extent_.height), 0.0f, 1.0f};
        api_.vkCmdSetViewport(commands, 0, 1, &viewport);
        api_.vkCmdSetScissor(commands, 0, 1, &pass.renderArea);
        auto active = gpu::kPipelineCount;
        VkDescriptorSet bound{};
        for (const auto& draw : frame_.draws) {
            if (!pipelines_[draw.pipeline()]) continue;
            if (draw.pipeline() != active) {
                active = draw.pipeline();
                api_.vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines_[active]);
            }
            const auto descriptor = bind(flight, draw, external_start);
            if (bound != descriptor) {
                api_.vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_layout_,
                                             0, 1, &descriptor, 0, nullptr);
                bound = descriptor;
            }
            const auto globals = draw.globals(extent_.width, extent_.height);
            api_.vkCmdPushConstants(commands, pipeline_layout_, kShaderStages, 0, sizeof(globals), &globals);
            api_.vkCmdDraw(commands, draw.vertices, draw.instances, 0, 0);
        }
        api_.vkCmdEndRenderPass(commands);
    }

    VolkInstanceTable instance_api_{};
    VolkDeviceTable api_{};
    VkInstance instance_{};
    VkSurfaceKHR surface_{};
    VkPhysicalDevice adapter_{};
    VkPhysicalDeviceMemoryProperties memory_{};
    VkDevice device_{};
    VkQueue queue_{};
    std::uint32_t queue_family_ = 0;
    std::size_t storage_alignment_ = 16;
    bool dual_src_blend_ = false;
    VkFormat surface_format_ = kAtlasBgraFormat;
    VkColorSpaceKHR surface_color_space_ = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    VkSwapchainKHR swapchain_{};
    VkExtent2D extent_{};
    Size<DevicePixels> requested_{};
    VkRenderPass render_pass_{};
    VkPipelineLayout pipeline_layout_{};
    VkDescriptorSetLayout binding_layout_{};
    std::array<VkPipeline, gpu::kPipelineCount> pipelines_{};
    std::array<VkSampler, 2> samplers_{};
    std::vector<Target> targets_;
    std::array<Flight, 2> flights_{};
    std::size_t next_flight_ = 0;
    Buffer readback_;
    std::vector<Image> pages_;
    std::uint64_t generation_ = 0;
    gpu::Frame frame_;
    bool rebuild_ = true;
    bool ready_ = false;
};

}

std::unique_ptr<Renderer> create_vulkan_renderer(const PlatformWindow& window) {
    auto renderer = std::make_unique<VulkanRenderer>();
    renderer->initialize(window);
    return renderer;
}

}
