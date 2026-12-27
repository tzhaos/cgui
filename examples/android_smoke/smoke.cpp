import cgui;
import std;

namespace {

using namespace cgui;

int run_cgui_android_smoke() {
    constexpr std::int32_t kWidth = 320;
    constexpr std::int32_t kHeight = 180;

    App app;
    WindowOptions opts;
    opts.title = "cgui_android_smoke";
    opts.size = size(px(static_cast<float>(kWidth)), px(static_cast<float>(kHeight)));
    opts.renderer = RendererBackend::Cpu;

    auto handle = app.open_window(opts, [](Window&) -> AnyElement {
        return into_any_element(
            div()
                .flex()
                .flex_col()
                .size_full()
                .p_3()
                .gap_3()
                .bg(hex(0x161B22))
                .child(
                    div()
                        .flex()
                        .items_center()
                        .h(px(40.0f))
                        .px_3()
                        .rounded_md()
                        .bg(hex(0x1F6FEB))
                        .child(text("cgui Android C++23 Module").size(px(16.0f)).color(white())))
                .child(
                    div()
                        .flex()
                        .flex_row()
                        .flex_1()
                        .gap_3()
                        .child(
                            div()
                                .flex()
                                .flex_1()
                                .p_3()
                                .rounded_md()
                                .bg(hex(0x238636))
                                .child(text("Yoga + CPU").size(px(14.0f)).color(white())))
                        .child(
                            div()
                                .flex()
                                .flex_1()
                                .p_3()
                                .rounded_md()
                                .bg(hex(0x8957E5))
                                .child(text("Vulkan Ready").size(px(14.0f)).color(white())))));
    });

    Window* window = handle.get(app);
    if (!window) {
        return 1;
    }

    window->draw_frame();

    const RenderStats win_stats = window->last_stats();
    if (win_stats.quads == 0 || win_stats.mono_sprites == 0) {
        return 2;
    }

    bool window_frame_ok = false;
    window->read_frame([&](BgraFrame frame) -> bool {
        if (frame.size.width.value != kWidth || frame.size.height.value != kHeight) {
            return false;
        }
        if (frame.stride < static_cast<std::uint32_t>(kWidth * 4) || !frame.pixels) {
            return false;
        }
        std::size_t non_zero = 0;
        std::uint32_t first_pixel = 0;
        bool has_variation = false;
        for (std::int32_t y = 0; y < kHeight; ++y) {
            const auto* row = frame.pixels + static_cast<std::size_t>(y) * frame.stride;
            for (std::int32_t x = 0; x < kWidth; ++x) {
                std::uint32_t px_val = 0;
                std::memcpy(&px_val, row + static_cast<std::size_t>(x) * 4u, 4u);
                if (x == 0 && y == 0) {
                    first_pixel = px_val;
                } else if (px_val != first_pixel) {
                    has_variation = true;
                }
                if (px_val != 0u) {
                    ++non_zero;
                }
            }
        }
        window_frame_ok = (non_zero == static_cast<std::size_t>(kWidth * kHeight)) && has_variation;
        return window_frame_ok;
    });
    if (!window_frame_ok) {
        return 3;
    }

    // Exercise standalone offscreen create_cpu_renderer with explicit Quad + Scene.
    Scene offscreen_scene;
    Quad q;
    q.bounds = Bounds<ScaledPixels>{
        Point<ScaledPixels>{ScaledPixels{24.0f}, ScaledPixels{24.0f}},
        Size<ScaledPixels>{ScaledPixels{160.0f}, ScaledPixels{80.0f}}};
    q.corner_radii = Corners<ScaledPixels>::all(ScaledPixels{12.0f});
    q.background = rgb(0xF78166);
    offscreen_scene.insert_quad(q);
    offscreen_scene.finish();

    auto cpu = create_cpu_renderer(Size<DevicePixels>{DevicePixels{kWidth}, DevicePixels{kHeight}});
    if (!cpu || cpu->backend() != RendererBackend::Cpu) {
        return 4;
    }
    cpu->draw(offscreen_scene, nullptr, rgb(0x0D1117));

    bool offscreen_ok = false;
    cpu->read_frame([&](BgraFrame frame) -> bool {
        if (frame.size.width.value != kWidth || frame.size.height.value != kHeight || !frame.pixels) {
            return false;
        }
        const auto* corner_px = frame.pixels;
        const auto* quad_px = frame.pixels + static_cast<std::size_t>(60) * frame.stride + static_cast<std::size_t>(80) * 4u;
        const bool non_zero_quad = (quad_px[0] | quad_px[1] | quad_px[2] | quad_px[3]) != 0u;
        const bool differs_from_bg =
            corner_px[0] != quad_px[0] || corner_px[1] != quad_px[1] || corner_px[2] != quad_px[2];
        offscreen_ok = non_zero_quad && differs_from_bg;
        return offscreen_ok;
    });
    if (!offscreen_ok) {
        return 5;
    }

    return 0;
}

} // namespace

extern "C" __attribute__((visibility("default"))) int cgui_android_smoke_run() {
    return run_cgui_android_smoke();
}
