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

    App app;
    WindowOptions opts;
    opts.title = "cgui — 02_flexbox_layout";
    opts.size = size(px(1160.0f), px(720.0f));
    opts.borderless = true;
    opts.visible = true;

    auto handle = app.open_window(opts, [](Window&) -> AnyElement {
        auto sidebar = div()
                           .flex()
                           .flex_col()
                           .w(px(230.0f))
                           .h_full()
                           .p_3()
                           .gap_2()
                           .bg(hex(0x11151F))
                           .border_r_1()
                           .border_color(hex(0x22283A));
        for (int i = 0; i < 6; ++i) {
            sidebar = std::move(sidebar).child(div()
                                                   .h(px(34.0f))
                                                   .w_full()
                                                   .rounded_md()
                                                   .bg(i == 0 ? hex(0x2563EB) : hex(0x191F2E))
                                                   .border_1()
                                                   .border_color(i == 0 ? hex(0x60A5FA) : hex(0x252D42)));
        }

        auto cards_row = div().flex().flex_row().w_full().gap_4();
        const std::uint32_t accents[3] = {0x3B82F6u, 0x10B981u, 0x8B5CF6u};
        for (int i = 0; i < 3; ++i) {
            cards_row = std::move(cards_row).child(
                div()
                    .flex()
                    .flex_col()
                    .flex_1()
                    .h(px(140.0f))
                    .p_4()
                    .gap_3()
                    .bg(hex(0x141926))
                    .border_1()
                    .border_color(hex(0x273046))
                    .rounded_xl()
                    .shadow_md()
                    .child(div().size(px(36.0f)).rounded_lg().bg(hex(accents[i])))
                    .child(div().w(pct(70.0f)).h(px(12.0f)).rounded_sm().bg(hex(0x334155)))
                    .child(div().w(pct(45.0f)).h(px(10.0f)).rounded_sm().bg(hex(0x1E293B))));
        }

        auto workspace = div()
                             .flex()
                             .flex_col()
                             .flex_1()
                             .h_full()
                             .p_6()
                             .gap_6()
                             .child(std::move(cards_row))
                             .child(div()
                                        .flex()
                                        .flex_row()
                                        .flex_1()
                                        .w_full()
                                        .gap_4()
                                        .child(div()
                                                   .flex_1()
                                                   .h_full()
                                                   .bg(hex(0x141926))
                                                   .border_1()
                                                   .border_color(hex(0x273046))
                                                   .rounded_xl()
                                                   .shadow_md()
                                                   .overflow_hidden())
                                        .child(div()
                                                   .w(px(280.0f))
                                                   .h_full()
                                                   .bg(hex(0x141926))
                                                   .border_1()
                                                   .border_color(hex(0x273046))
                                                   .rounded_xl()
                                                   .shadow_md()));

        return into_any_element(
            div()
                .flex()
                .flex_col()
                .size_full()
                .bg(hex(0x0B0E14))
                .child(div()
                           .flex()
                           .flex_row()
                           .h(px(40.0f))
                           .w_full()
                           .items_center()
                           .justify_end()
                           .bg(hex(0x131722))
                           .border_b_1()
                           .border_color(hex(0x22283A))
                           .child(div()
                                      .id("win-min")
                                      .w(px(46.0f))
                                      .h_full()
                                      .bg(hex(0x1B2030))
                                      .hover([](auto& s) { s.bg(hex(0x273046)); })
                                      .on_click([](const ClickEvent&, Window& w, App&) { w.minimize(); }))
                           .child(div()
                                      .id("win-max")
                                      .w(px(46.0f))
                                      .h_full()
                                      .bg(hex(0x1B2030))
                                      .hover([](auto& s) { s.bg(hex(0x273046)); })
                                      .on_click([](const ClickEvent&, Window& w, App&) { w.toggle_maximize(); }))
                           .child(div()
                                      .id("win-close")
                                      .w(px(46.0f))
                                      .h_full()
                                      .bg(hex(0x991B1B))
                                      .hover([](auto& s) { s.bg(hex(0xDC2626)); })
                                      .on_click([](const ClickEvent&, Window& w, App&) { w.close(); })))
                .child(div().flex().flex_row().flex_1().w_full().child(std::move(sidebar)).child(std::move(workspace))));
    });

    handle.with_window(app, [&](Window& window) {
        window.set_clear_color(rgb(0x0B0E14));
        window.set_on_hit_test([&window](Point<Pixels> p) -> HitTestArea {
            const float w = window.viewport_size().width.value;
            return (p.y.value < 40.0f && p.x.value < w - 138.0f) ? HitTestArea::Caption : HitTestArea::Client;
        });
        window.set_on_frame_presented([&app, &window, max_frames](std::uint64_t frame, const RenderStats& st) {
            if (max_frames > 0 && static_cast<int>(frame) >= max_frames) {
                std::cout << "[02_flexbox_layout] frames=" << frame << " quads=" << st.quads
                          << " shadows=" << st.shadows << " draw_calls=" << st.draw_calls
                          << " arena_bytes=" << window.last_arena_bytes() << "\n";
                app.quit();
                return;
            }
            if (max_frames > 0) {
                window.refresh();
            }
        });
    });

    app.run();
    return 0;
}
