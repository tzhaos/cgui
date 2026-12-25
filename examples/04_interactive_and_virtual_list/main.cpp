#include <cstdlib>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

import cgui;

using namespace cgui;

namespace {

struct JumpTopAction {};
struct JumpMidAction {};

struct DemoView {
    FocusHandle focus_handle{};
    ScrollHandle scroll{};
    std::size_t selected_row = 0;
    int clicks = 0;

    void jump_top(const JumpTopAction&, Window&, Context<DemoView>& cx) {
        selected_row = 0;
        scroll.scroll_to_item(0, px(30.0f));
        cx.notify();
    }

    void jump_mid_action(const JumpMidAction&, Window&, Context<DemoView>& cx) {
        selected_row = 500'000;
        scroll.scroll_to_item(500'000, px(30.0f));
        cx.notify();
    }

    void on_jump_button(const ClickEvent&, Window&, Context<DemoView>& cx) {
        ++clicks;
        selected_row = 500'000;
        scroll.scroll_to_item(500'000, px(30.0f));
        cx.notify();
    }

    AnyElement render(Window&, Context<DemoView>& cx) {
        return into_any_element(
            div()
                .flex()
                .flex_col()
                .size_full()
                .bg(hex(0x0B0F17))
                .text_color(hex(0xE2E8F0))
                .track_focus(focus_handle)
                .key_context("VirtualListDemo")
                .on_action<JumpTopAction>(cx.listener(&DemoView::jump_top))
                .on_action<JumpMidAction>(cx.listener(&DemoView::jump_mid_action))
                .child(div()
                           .flex()
                           .flex_row()
                           .items_center()
                           .justify_between()
                           .h(px(48.0f))
                           .px(px(16.0f))
                           .bg(hex(0x111827))
                           .border_b_1()
                           .border_color(hex(0x1F2937))
                           .child(text("1,000,000-Row Virtual List — Selected #" + std::to_string(selected_row) +
                                       " | Clicks: " + std::to_string(clicks))
                                      .weight(FontWeight::SemiBold))
                           .child(div()
                                      .flex()
                                      .flex_row()
                                      .gap_2()
                                      .child(div()
                                                 .id("jump-mid")
                                                 .px(px(12.0f))
                                                 .py(px(6.0f))
                                                 .rounded_md()
                                                 .bg(hex(0x2563EB))
                                                 .cursor_pointer()
                                                 .hover([](auto& s) { s.bg(hex(0x3B82F6)); })
                                                 .active([](auto& s) { s.bg(hex(0x1D4ED8)); })
                                                 .on_click(cx.listener(&DemoView::on_jump_button))
                                                 .child("Jump #500,000"))))
                .child(uniform_list(
                           1'000'000,
                           px(30.0f),
                           [cx_copy = cx, sel = selected_row](std::size_t start, std::size_t end) {
                               std::vector<AnyElement> rows;
                               rows.reserve(end - start);
                               for (std::size_t i = start; i < end; ++i) {
                                   const bool is_sel = (i == sel);
                                   rows.push_back(into_any_element(
                                       div()
                                           .id("vrow", i)
                                           .flex()
                                           .flex_row()
                                           .items_center()
                                           .justify_between()
                                           .w_full()
                                           .h(px(30.0f))
                                           .px(px(16.0f))
                                           .bg(is_sel ? hex(0x1D4ED8) : (i % 2 == 0 ? hex(0x0E131D) : hex(0x121826)))
                                           .cursor_pointer()
                                           .hover([is_sel](auto& s) {
                                               s.when(!is_sel, [](auto& st) { st.bg(hex(0x1E293B)); });
                                           })
                                           .on_click(cx_copy.listener(
                                               [i](DemoView& v, const ClickEvent&, Window&, Context<DemoView>& c) {
                                                   v.selected_row = i;
                                                   ++v.clicks;
                                                   c.notify();
                                               }))
                                           .child("Row #" + std::to_string(i))
                                           .child(text(is_sel ? "SELECTED" : "cgui virtualized")
                                                      .size(px(12.0f))
                                                      .color(is_sel ? hex(0xDBEAFE) : hex(0x64748B)))));
                               }
                               return rows;
                           })
                           .flex_1()
                           .w_full()
                           .track_scroll(scroll)));
    }
};

} // namespace

int main(int argc, char** argv) {
    int max_frames = -1;
    for (int i = 1; i + 1 < argc; ++i) {
        if (std::string_view{argv[i]} == "--frames") {
            max_frames = std::atoi(argv[i + 1]);
        }
    }

    App app;

    WindowOptions opts;
    opts.title = "cgui — 04_interactive_and_virtual_list";
    opts.size = size(px(960.0f), px(640.0f));
    opts.borderless = true;
    opts.visible = true;

    auto handle = app.open_window<DemoView>(opts, [](Window& win, Context<DemoView>&) {
        win.keymap().bind<JumpTopAction>("home", "VirtualListDemo");
        win.keymap().bind<JumpMidAction>("ctrl-m", "VirtualListDemo");
        DemoView v;
        v.focus_handle = win.create_focus_handle();
        win.focus(v.focus_handle);
        return v;
    });

    handle.with_window(app, [&](Window& window) {
        window.set_on_frame_presented([&app, &window, max_frames](std::uint64_t frame, const RenderStats& st) {
            if (max_frames > 0 && static_cast<int>(frame) >= max_frames) {
                std::cout << "[04_interactive_and_virtual_list] frames=" << frame
                          << " quads=" << st.quads << " mono_sprites=" << st.mono_sprites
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
