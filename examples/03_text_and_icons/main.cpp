#include <cstdlib>
#include <iostream>
#include <string_view>
#include <vector>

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
    opts.title = "cgui — 03_text_and_icons";
    opts.size = size(px(960.0f), px(620.0f));
    opts.borderless = true;
    opts.visible = true;

    auto handle = app.open_window(opts, [](Window&) -> AnyElement {
        std::vector<TextHighlightRun> code_runs{
            TextHighlightRun{0, 6, HighlightStyle{hex(0xC084FC), FontWeight::SemiBold}},
            TextHighlightRun{7, 11, HighlightStyle{hex(0x38BDF8), FontWeight::Bold}},
            TextHighlightRun{14, 33, HighlightStyle{hex(0xFDE047), FontWeight::Medium, false, hsla(0.13f, 0.9f, 0.5f, 0.22f)}},
        };

        return into_any_element(
            div()
                .flex()
                .flex_col()
                .size_full()
                .bg(hex(0x0B0F17))
                .text_color(hex(0xE2E8F0))
                .child(div()
                           .flex()
                           .flex_row()
                           .items_center()
                           .justify_between()
                           .h(px(40.0f))
                           .px_4()
                           .bg(hex(0x111827))
                           .border_b_1()
                           .border_color(hex(0x1F2937))
                           .child(div()
                                      .flex()
                                      .flex_row()
                                      .items_center()
                                      .gap_2()
                                      .child(svg_filled("M 6 4 L 20 12 L 6 20 Z").size_4().text_color(hex(0x22C55E)))
                                      .child(text("cgui — StyledText & Filled SVG").weight(FontWeight::SemiBold))))
                .child(div()
                           .flex()
                           .flex_col()
                           .flex_1()
                           .p_6()
                           .gap_4()
                           .child(text("GPU-Accelerated C++23 Named Modules UI 引擎")
                                      .size(px(24.0f))
                                      .weight(FontWeight::Bold)
                                      .color(hex(0xF8FAFC)))
                           .child(text("支持 DirectWrite 原生中英混排、局部多段高亮 StyledText、实心与描边 SVG 图集及帧时钟动画。")
                                      .size(px(15.0f))
                                      .color(hex(0x94A3B8)))
                           .child(styled_text("export cgui : C++23 Named Modules", std::move(code_runs))
                                      .font_family("Cascadia Mono")
                                      .size(px(14.0f))
                                      .color(hex(0xE2E8F0)))
                           .child(div()
                                      .flex()
                                      .flex_row()
                                      .gap_3()
                                      .p_4()
                                      .bg(hex(0x111827))
                                      .border_1()
                                      .border_color(hex(0x1E293B))
                                      .rounded_lg()
                                      .shadow_md()
                                      .child(svg_path("M 12 3 L 21 19 L 3 19 Z").size_5().text_color(hex(0xF59E0B)))
                                      .child(text("Diagnostic wavy underline preview — 波浪诊断下划线")
                                                 .wavy_underline(hex(0xEF4444))
                                                 .color(hex(0xFCA5A5))))));
    });

    handle.with_window(app, [&](Window& window) {
        window.set_clear_color(rgb(0x0B0F17));
        window.set_on_hit_test([&window](Point<Pixels> p) -> HitTestArea {
            const float w = window.viewport_size().width.value;
            return (p.y.value < 40.0f && p.x.value < w - 138.0f) ? HitTestArea::Caption : HitTestArea::Client;
        });
        window.set_on_frame_presented([&app, &window, max_frames](std::uint64_t frame, const RenderStats& st) {
            if (max_frames > 0 && static_cast<int>(frame) >= max_frames) {
                std::cout << "[03_text_and_icons] frames=" << frame << " mono_sprites=" << st.mono_sprites
                          << " underlines=" << st.underlines << " quads=" << st.quads
                          << " draw_calls=" << st.draw_calls << "\n";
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
