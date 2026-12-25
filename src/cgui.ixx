export module cgui;

import std;

export import :geometry;
export import :color;
export import :arena;
export import :slot_map;
export import :frame;
export import :app;
export import :platform;
export import :style;
export import :styled;
export import :layout;
export import :atlas;
export import :text;
export import :hitbox;
export import :focus;
export import :scene;
export import :element;
export import :animation;
export import :scroll;
export import :text_element;
export import :svg_element;
export import :list_element;
export import :canvas;
export import :div;
export import :overlay;
export import :renderer;
export import :executor;
export import :window;

export namespace cgui {

constexpr std::string_view version() noexcept {
    return "0.1.0";
}

} // namespace cgui
