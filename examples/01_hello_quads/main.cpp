#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <string_view>

import cgui;

using namespace cgui;

int main(int argc, char** argv) {
    int max_frames = -1;
    for (int i = 1; i + 1 < argc; ++i) {
        if (std::string_view{argv[i]} == "--frames") {
            max_frames = std::atoi(argv[i + 1]);
        }
    }

    auto platform = create_platform();
    WindowOptions opts;
    opts.title = "cgui — 01_hello_quads";
    opts.size = size(px(1120.0f), px(720.0f));
    opts.borderless = true;
    opts.visible = true;

    auto window = platform->open_window(opts);
    auto renderer = create_renderer(*window);

    Scene scene;
    int frame_index = 0;
    const auto start_time = std::chrono::steady_clock::now();

    WindowCallbacks cb;
    cb.on_hit_test = [&](Point<Pixels> p) -> HitTestArea {
        const float w = window->content_size().width.value;
        if (p.y.value < 40.0f && p.x.value < w - 138.0f) {
            return HitTestArea::Caption;
        }
        return HitTestArea::Client;
    };
    cb.on_mouse_down = [&](const MouseDownEvent& ev) {
        if (ev.button != MouseButton::Left || ev.position.y.value >= 40.0f) {
            return;
        }
        const float w = window->content_size().width.value;
        if (ev.position.x.value >= w - 46.0f) {
            window->close();
        } else if (ev.position.x.value >= w - 92.0f) {
            window->toggle_maximize();
        } else if (ev.position.x.value >= w - 138.0f) {
            window->minimize();
        }
    };
    cb.on_resize = [&](Size<Pixels>, float) {
        renderer->resize(window->drawable_size());
        window->request_frame();
    };
    cb.on_close = [&]() { platform->quit(); };
    cb.on_request_frame = [&]() {
        const float scale = window->scale_factor();
        const Size<Pixels> cs = window->content_size();
        const float elapsed =
            std::chrono::duration<float>(std::chrono::steady_clock::now() - start_time).count();

        scene.clear();

        // Top frameless titlebar
        Quad titlebar;
        titlebar.bounds = Bounds<Pixels>{point(px(0.0f), px(0.0f)), size(cs.width, px(40.0f))}.scale(scale);
        titlebar.background = rgb(0x161822);
        titlebar.border_color = rgb(0x282C3E);
        titlebar.border_widths = Edges<Pixels>{px(0), px(0), px(1), px(0)}.scale(scale);
        scene.insert_quad(titlebar);

        // Window control buttons (minimize / maximize / close)
        const float btn_w = 46.0f;
        const std::uint32_t btn_colors[3] = {0x262A38u, 0x262A38u, 0xB91C1Cu};
        for (int i = 0; i < 3; ++i) {
            Quad btn;
            btn.bounds = Bounds<Pixels>{
                point(px(cs.width.value - btn_w * static_cast<float>(3 - i)), px(0.0f)),
                size(px(btn_w), px(39.0f))}
                             .scale(scale);
            btn.background = rgb(btn_colors[i]).with_alpha(i == 2 ? 0.85f : 0.4f);
            scene.insert_quad(btn);
        }

        // Elevated showcase cards with analytic Gaussian shadows
        for (int i = 0; i < 3; ++i) {
            const float x = 28.0f + static_cast<float>(i) * 356.0f;
            const float y = 64.0f + std::sin(elapsed * 2.0f + static_cast<float>(i)) * 4.0f;
            const auto card_bounds = Bounds<Pixels>{point(px(x), px(y)), size(px(332.0f), px(140.0f))}.scale(scale);

            Shadow sh;
            sh.bounds = Bounds<Pixels>{point(px(x), px(y + 8.0f)), size(px(332.0f), px(140.0f))}.scale(scale);
            sh.corner_radii = Corners<Pixels>::all(px(14.0f)).scale(scale);
            sh.blur_radius = px(22.0f).scale(scale);
            sh.color = Rgba{0.0f, 0.0f, 0.0f, 0.48f};
            scene.insert_shadow(sh);

            Quad card;
            card.bounds = card_bounds;
            card.corner_radii = Corners<Pixels>::all(px(14.0f)).scale(scale);
            card.background = hsla(0.58f + static_cast<float>(i) * 0.11f, 0.65f, 0.24f, 1.0f).to_rgba();
            card.background_end = hsla(0.64f + static_cast<float>(i) * 0.11f, 0.72f, 0.38f, 1.0f).to_rgba();
            card.has_gradient = true;
            card.gradient_angle_rad = 0.6f;
            card.border_color = Rgba{1.0f, 1.0f, 1.0f, 0.14f};
            card.border_widths = Edges<Pixels>::all(px(1.0f)).scale(scale);
            scene.insert_quad(card);
        }

        // Rounded ContentMask container stressing 5,000+ instanced quads in 1 draw call
        const auto panel_bounds = Bounds<Pixels>{
            point(px(28.0f), px(232.0f)),
            size(px(std::max(100.0f, cs.width.value - 56.0f)), px(std::max(100.0f, cs.height.value - 260.0f)))}
                                      .scale(scale);
        const auto panel_radii = Corners<Pixels>::all(px(18.0f)).scale(scale);

        Shadow panel_sh;
        panel_sh.bounds = panel_bounds;
        panel_sh.bounds.origin.y += px(6.0f).scale(scale);
        panel_sh.corner_radii = panel_radii;
        panel_sh.blur_radius = px(20.0f).scale(scale);
        panel_sh.color = Rgba{0.0f, 0.0f, 0.0f, 0.4f};
        scene.insert_shadow(panel_sh);

        Quad panel_bg;
        panel_bg.bounds = panel_bounds;
        panel_bg.corner_radii = panel_radii;
        panel_bg.background = rgb(0x131620);
        panel_bg.border_color = rgb(0x2B3044);
        panel_bg.border_widths = Edges<Pixels>::all(px(1.0f)).scale(scale);
        scene.insert_quad(panel_bg);

        scene.push_content_mask(ContentMask{panel_bounds, panel_radii});
        constexpr int cols = 100;
        constexpr int rows = 50;
        const float cell_w = (cs.width.value - 56.0f) / static_cast<float>(cols);
        const float cell_h = (cs.height.value - 260.0f) / static_cast<float>(rows);
        for (int r = 0; r < rows; ++r) {
            for (int c = 0; c < cols; ++c) {
                Quad cell;
                cell.bounds = Bounds<Pixels>{
                    point(px(28.0f + static_cast<float>(c) * cell_w + 1.0f),
                          px(232.0f + static_cast<float>(r) * cell_h + 1.0f)),
                    size(px(std::max(1.0f, cell_w - 2.0f)), px(std::max(1.0f, cell_h - 2.0f)))}
                                  .scale(scale);
                cell.corner_radii = Corners<Pixels>::all(px(2.5f)).scale(scale);
                const float hue =
                    std::fmod(static_cast<float>(c) / static_cast<float>(cols) + elapsed * 0.15f, 1.0f);
                const float lum = 0.25f + 0.35f * (static_cast<float>(r) / static_cast<float>(rows));
                cell.background = hsla(hue, 0.65f, lum, 0.92f).to_rgba();
                scene.insert_quad(cell);
            }
        }
        scene.pop_content_mask();

        scene.finish();
        renderer->draw(scene, rgb(0x0D0F16));
        ++frame_index;

        if (max_frames > 0 && frame_index >= max_frames) {
            const auto st = renderer->last_stats();
            std::cout << "[01_hello_quads] rendered " << frame_index << " frames, last frame: "
                      << st.quads << " quads, " << st.shadows << " shadows, "
                      << st.draw_calls << " draw calls\n";
            platform->quit();
            return;
        }
        window->request_frame();
    };

    window->set_callbacks(std::move(cb));
    window->request_frame();
    platform->run();
    return 0;
}
