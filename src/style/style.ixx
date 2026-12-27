export module cgui:style;

import std;

import :geometry;
import :color;
import :platform;

export namespace cgui {

enum class LengthUnit : std::uint8_t {
    Auto,
    Px,
    Rem,
    Percent,
};

struct Length {
    LengthUnit unit = LengthUnit::Auto;
    float value = 0.0f;

    static constexpr Length automatic() noexcept { return Length{LengthUnit::Auto, 0.0f}; }
    static constexpr Length px(float v) noexcept { return Length{LengthUnit::Px, v}; }
    static constexpr Length px(Pixels p) noexcept { return Length{LengthUnit::Px, p.value}; }
    static constexpr Length rem(float v) noexcept { return Length{LengthUnit::Rem, v}; }
    static constexpr Length percent(float v) noexcept { return Length{LengthUnit::Percent, v}; }

    constexpr bool is_auto() const noexcept { return unit == LengthUnit::Auto; }
    constexpr bool operator==(const Length&) const noexcept = default;

    constexpr Pixels resolve_definite(Pixels rem_size) const noexcept {
        switch (unit) {
            case LengthUnit::Px: return Pixels{value};
            case LengthUnit::Rem: return Pixels{value * rem_size.value};
            case LengthUnit::Percent:
            case LengthUnit::Auto: return Pixels{0.0f};
        }
        return Pixels{0.0f};
    }
};

constexpr Length rems(float v) noexcept {
    return Length::rem(v);
}

constexpr Length pct(float v) noexcept {
    return Length::percent(v);
}

enum class Display : std::uint8_t {
    Flex,
    None,
};

enum class Position : std::uint8_t {
    Relative,
    Absolute,
};

enum class FlexDirection : std::uint8_t {
    Row,
    Column,
    RowReverse,
    ColumnReverse,
};

enum class FlexWrap : std::uint8_t {
    NoWrap,
    Wrap,
    WrapReverse,
};

enum class AlignItems : std::uint8_t {
    Auto,
    FlexStart,
    Center,
    FlexEnd,
    Stretch,
    Baseline,
};

enum class AlignSelf : std::uint8_t {
    Auto,
    FlexStart,
    Center,
    FlexEnd,
    Stretch,
    Baseline,
};

enum class JustifyContent : std::uint8_t {
    FlexStart,
    Center,
    FlexEnd,
    SpaceBetween,
    SpaceAround,
    SpaceEvenly,
};

enum class Overflow : std::uint8_t {
    Visible,
    Hidden,
    Scroll,
};

enum class FontWeight : std::uint16_t {
    Thin = 100,
    ExtraLight = 200,
    Light = 300,
    Normal = 400,
    Medium = 500,
    SemiBold = 600,
    Bold = 700,
    ExtraBold = 800,
    Black = 900,
};

struct BoxShadow {
    Point<Pixels> offset{Pixels{0.0f}, Pixels{4.0f}};
    Pixels blur_radius = Pixels{12.0f};
    Pixels spread_radius = Pixels{0.0f};
    Hsla color = hsla(0.0f, 0.0f, 0.0f, 0.35f);

    constexpr bool operator==(const BoxShadow&) const noexcept = default;
};

class StyleRefinement;

// Fluent style builder mixin using C++23 deducing `this`.
// Works identically on types whose `.style()` returns `Style&` (e.g. `Div`, `Canvas`)
// and on types whose `.style()` returns `StyleRefinement&` (including `StyleRefinement` itself
// and all `RenderOnce` component builders).
class Styled {
public:
    template <typename Self, typename Fn>
    Self&& when(this Self&& self, bool condition, Fn&& fn) {
        if (condition) {
            if constexpr (std::is_invocable_v<Fn, Self&> && std::is_void_v<std::invoke_result_t<Fn, Self&>>) {
                std::forward<Fn>(fn)(self);
            } else if constexpr (std::is_invocable_v<Fn, Self&&>) {
                auto&& updated = std::forward<Fn>(fn)(std::forward<Self>(self));
                if (&updated != &self) {
                    self = std::forward<decltype(updated)>(updated);
                }
            } else {
                auto&& updated = std::forward<Fn>(fn)(self);
                if (&updated != &self) {
                    self = std::forward<decltype(updated)>(updated);
                }
            }
        }
        return std::forward<Self>(self);
    }

    template <typename Self, typename Opt, typename Fn>
        requires requires(Opt&& o) {
            static_cast<bool>(o);
            *std::forward<Opt>(o);
        }
    Self&& when_some(this Self&& self, Opt&& opt, Fn&& fn) {
        if (static_cast<bool>(opt)) {
            using ValRef = decltype(*std::forward<Opt>(opt));
            if constexpr (std::is_invocable_v<Fn, Self&, ValRef> &&
                          std::is_void_v<std::invoke_result_t<Fn, Self&, ValRef>>) {
                std::forward<Fn>(fn)(self, *std::forward<Opt>(opt));
            } else if constexpr (std::is_invocable_v<Fn, Self&&, ValRef>) {
                auto&& updated = std::forward<Fn>(fn)(std::forward<Self>(self), *std::forward<Opt>(opt));
                if (&updated != &self) {
                    self = std::forward<decltype(updated)>(updated);
                }
            } else {
                auto&& updated = std::forward<Fn>(fn)(self, *std::forward<Opt>(opt));
                if (&updated != &self) {
                    self = std::forward<decltype(updated)>(updated);
                }
            }
        }
        return std::forward<Self>(self);
    }

    template <typename Self, typename Fn>
    decltype(auto) map(this Self&& self, Fn&& fn) {
        if constexpr (std::is_invocable_v<Fn, Self&&> && !std::is_void_v<std::invoke_result_t<Fn, Self&&>>) {
            return std::forward<Fn>(fn)(std::forward<Self>(self));
        } else {
            std::forward<Fn>(fn)(self);
            return std::forward<Self>(self);
        }
    }

    template <typename Self, typename Ref>
    decltype(auto) refine_style(this Self&& self, const Ref& refinement) {
        auto& st = self.style();
        if constexpr (requires { st.refine(refinement); }) {
            st.refine(refinement);
        } else {
            st.refine(refinement.data());
        }
        return std::forward<Self>(self);
    }

    // Display & Position
    template <typename Self>
    decltype(auto) flex(this Self&& self) noexcept {
        self.style().display = Display::Flex;
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) hidden(this Self&& self) noexcept {
        self.style().display = Display::None;
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) relative(this Self&& self) noexcept {
        self.style().position = Position::Relative;
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) absolute(this Self&& self) noexcept {
        self.style().position = Position::Absolute;
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) top(this Self&& self, Length len) noexcept {
        auto& st = self.style();
        if constexpr (requires { st.inset.top = len; }) {
            st.inset.top = len;
        } else {
            st.inset_top = len;
        }
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) top(this Self&& self, Pixels p) noexcept {
        return std::forward<Self>(self).top(Length::px(p));
    }

    template <typename Self>
    decltype(auto) right(this Self&& self, Length len) noexcept {
        auto& st = self.style();
        if constexpr (requires { st.inset.right = len; }) {
            st.inset.right = len;
        } else {
            st.inset_right = len;
        }
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) right(this Self&& self, Pixels p) noexcept {
        return std::forward<Self>(self).right(Length::px(p));
    }

    template <typename Self>
    decltype(auto) bottom(this Self&& self, Length len) noexcept {
        auto& st = self.style();
        if constexpr (requires { st.inset.bottom = len; }) {
            st.inset.bottom = len;
        } else {
            st.inset_bottom = len;
        }
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) bottom(this Self&& self, Pixels p) noexcept {
        return std::forward<Self>(self).bottom(Length::px(p));
    }

    template <typename Self>
    decltype(auto) left(this Self&& self, Length len) noexcept {
        auto& st = self.style();
        if constexpr (requires { st.inset.left = len; }) {
            st.inset.left = len;
        } else {
            st.inset_left = len;
        }
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) left(this Self&& self, Pixels p) noexcept {
        return std::forward<Self>(self).left(Length::px(p));
    }

    template <typename Self>
    decltype(auto) inset(this Self&& self, Length len) noexcept {
        return std::forward<Self>(self).top(len).right(len).bottom(len).left(len);
    }

    template <typename Self>
    decltype(auto) inset(this Self&& self, Pixels p) noexcept {
        return std::forward<Self>(self).inset(Length::px(p));
    }

    template <typename Self>
    decltype(auto) inset_0(this Self&& self) noexcept {
        return std::forward<Self>(self).inset(Length::px(0.0f));
    }

    template <typename Self> decltype(auto) top_0(this Self&& self) noexcept { return std::forward<Self>(self).top(Length::px(0.0f)); }
    template <typename Self> decltype(auto) right_0(this Self&& self) noexcept { return std::forward<Self>(self).right(Length::px(0.0f)); }
    template <typename Self> decltype(auto) bottom_0(this Self&& self) noexcept { return std::forward<Self>(self).bottom(Length::px(0.0f)); }
    template <typename Self> decltype(auto) left_0(this Self&& self) noexcept { return std::forward<Self>(self).left(Length::px(0.0f)); }

    // Flex container & item properties
    template <typename Self>
    decltype(auto) flex_row(this Self&& self) noexcept {
        self.style().flex_direction = FlexDirection::Row;
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) flex_col(this Self&& self) noexcept {
        self.style().flex_direction = FlexDirection::Column;
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) flex_row_reverse(this Self&& self) noexcept {
        self.style().flex_direction = FlexDirection::RowReverse;
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) flex_col_reverse(this Self&& self) noexcept {
        self.style().flex_direction = FlexDirection::ColumnReverse;
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) flex_wrap(this Self&& self) noexcept {
        self.style().flex_wrap = FlexWrap::Wrap;
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) flex_nowrap(this Self&& self) noexcept {
        self.style().flex_wrap = FlexWrap::NoWrap;
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) flex_1(this Self&& self) noexcept {
        self.style().flex_grow = 1.0f;
        self.style().flex_shrink = 1.0f;
        self.style().flex_basis = Length::percent(0.0f);
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) flex_auto(this Self&& self) noexcept {
        self.style().flex_grow = 1.0f;
        self.style().flex_shrink = 1.0f;
        self.style().flex_basis = Length::automatic();
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) flex_none(this Self&& self) noexcept {
        self.style().flex_grow = 0.0f;
        self.style().flex_shrink = 0.0f;
        self.style().flex_basis = Length::automatic();
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) flex_grow(this Self&& self, float grow = 1.0f) noexcept {
        self.style().flex_grow = grow;
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) flex_shrink(this Self&& self, float shrink = 1.0f) noexcept {
        self.style().flex_shrink = shrink;
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) flex_shrink_0(this Self&& self) noexcept {
        self.style().flex_shrink = 0.0f;
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) items_start(this Self&& self) noexcept {
        self.style().align_items = AlignItems::FlexStart;
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) items_center(this Self&& self) noexcept {
        self.style().align_items = AlignItems::Center;
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) items_end(this Self&& self) noexcept {
        self.style().align_items = AlignItems::FlexEnd;
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) items_stretch(this Self&& self) noexcept {
        self.style().align_items = AlignItems::Stretch;
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) items_baseline(this Self&& self) noexcept {
        self.style().align_items = AlignItems::Baseline;
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) self_start(this Self&& self) noexcept {
        self.style().align_self = AlignSelf::FlexStart;
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) self_center(this Self&& self) noexcept {
        self.style().align_self = AlignSelf::Center;
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) self_end(this Self&& self) noexcept {
        self.style().align_self = AlignSelf::FlexEnd;
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) self_stretch(this Self&& self) noexcept {
        self.style().align_self = AlignSelf::Stretch;
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) justify_start(this Self&& self) noexcept {
        self.style().justify_content = JustifyContent::FlexStart;
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) justify_center(this Self&& self) noexcept {
        self.style().justify_content = JustifyContent::Center;
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) justify_end(this Self&& self) noexcept {
        self.style().justify_content = JustifyContent::FlexEnd;
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) justify_between(this Self&& self) noexcept {
        self.style().justify_content = JustifyContent::SpaceBetween;
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) justify_around(this Self&& self) noexcept {
        self.style().justify_content = JustifyContent::SpaceAround;
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) justify_evenly(this Self&& self) noexcept {
        self.style().justify_content = JustifyContent::SpaceEvenly;
        return std::forward<Self>(self);
    }

    // Sizing
    template <typename Self>
    decltype(auto) w(this Self&& self, Length len) noexcept {
        self.style().width = len;
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) w(this Self&& self, Pixels p) noexcept {
        return std::forward<Self>(self).w(Length::px(p));
    }

    template <typename Self>
    decltype(auto) w_auto(this Self&& self) noexcept {
        return std::forward<Self>(self).w(Length::automatic());
    }

    template <typename Self>
    decltype(auto) h(this Self&& self, Length len) noexcept {
        self.style().height = len;
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) h(this Self&& self, Pixels p) noexcept {
        return std::forward<Self>(self).h(Length::px(p));
    }

    template <typename Self>
    decltype(auto) h_auto(this Self&& self) noexcept {
        return std::forward<Self>(self).h(Length::automatic());
    }

    template <typename Self>
    decltype(auto) w_full(this Self&& self) noexcept {
        self.style().width = Length::percent(100.0f);
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) h_full(this Self&& self) noexcept {
        self.style().height = Length::percent(100.0f);
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) size_full(this Self&& self) noexcept {
        self.style().width = Length::percent(100.0f);
        self.style().height = Length::percent(100.0f);
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) size(this Self&& self, Length len) noexcept {
        self.style().width = len;
        self.style().height = len;
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) size(this Self&& self, Pixels p) noexcept {
        return std::forward<Self>(self).size(Length::px(p));
    }

    template <typename Self> decltype(auto) size_0(this Self&& self) noexcept { return std::forward<Self>(self).size(Length::px(0.0f)); }
    template <typename Self> decltype(auto) size_1(this Self&& self) noexcept { return std::forward<Self>(self).size(rems(0.25f)); }
    template <typename Self> decltype(auto) size_1_5(this Self&& self) noexcept { return std::forward<Self>(self).size(rems(0.375f)); }
    template <typename Self> decltype(auto) size_2(this Self&& self) noexcept { return std::forward<Self>(self).size(rems(0.5f)); }
    template <typename Self> decltype(auto) size_2_5(this Self&& self) noexcept { return std::forward<Self>(self).size(rems(0.625f)); }
    template <typename Self> decltype(auto) size_3(this Self&& self) noexcept { return std::forward<Self>(self).size(rems(0.75f)); }
    template <typename Self> decltype(auto) size_3_5(this Self&& self) noexcept { return std::forward<Self>(self).size(rems(0.875f)); }
    template <typename Self> decltype(auto) size_4(this Self&& self) noexcept { return std::forward<Self>(self).size(rems(1.0f)); }
    template <typename Self> decltype(auto) size_5(this Self&& self) noexcept { return std::forward<Self>(self).size(rems(1.25f)); }
    template <typename Self> decltype(auto) size_6(this Self&& self) noexcept { return std::forward<Self>(self).size(rems(1.5f)); }
    template <typename Self> decltype(auto) size_7(this Self&& self) noexcept { return std::forward<Self>(self).size(rems(1.75f)); }
    template <typename Self> decltype(auto) size_8(this Self&& self) noexcept { return std::forward<Self>(self).size(rems(2.0f)); }
    template <typename Self> decltype(auto) size_10(this Self&& self) noexcept { return std::forward<Self>(self).size(rems(2.5f)); }
    template <typename Self> decltype(auto) size_12(this Self&& self) noexcept { return std::forward<Self>(self).size(rems(3.0f)); }

    template <typename Self>
    decltype(auto) min_w(this Self&& self, Length len) noexcept {
        self.style().min_width = len;
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) min_w(this Self&& self, Pixels p) noexcept {
        return std::forward<Self>(self).min_w(Length::px(p));
    }

    template <typename Self>
    decltype(auto) min_w_0(this Self&& self) noexcept {
        return std::forward<Self>(self).min_w(Length::px(0.0f));
    }

    template <typename Self>
    decltype(auto) min_h(this Self&& self, Length len) noexcept {
        self.style().min_height = len;
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) min_h(this Self&& self, Pixels p) noexcept {
        return std::forward<Self>(self).min_h(Length::px(p));
    }

    template <typename Self>
    decltype(auto) min_h_0(this Self&& self) noexcept {
        return std::forward<Self>(self).min_h(Length::px(0.0f));
    }

    template <typename Self>
    decltype(auto) max_w(this Self&& self, Length len) noexcept {
        self.style().max_width = len;
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) max_w(this Self&& self, Pixels p) noexcept {
        return std::forward<Self>(self).max_w(Length::px(p));
    }

    template <typename Self>
    decltype(auto) max_h(this Self&& self, Length len) noexcept {
        self.style().max_height = len;
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) max_h(this Self&& self, Pixels p) noexcept {
        return std::forward<Self>(self).max_h(Length::px(p));
    }

    // Gap
    template <typename Self>
    decltype(auto) gap_x(this Self&& self, Length len) noexcept {
        self.style().gap_column = len;
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) gap_x(this Self&& self, Pixels p) noexcept {
        return std::forward<Self>(self).gap_x(Length::px(p));
    }

    template <typename Self>
    decltype(auto) gap_y(this Self&& self, Length len) noexcept {
        self.style().gap_row = len;
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) gap_y(this Self&& self, Pixels p) noexcept {
        return std::forward<Self>(self).gap_y(Length::px(p));
    }

    template <typename Self>
    decltype(auto) gap(this Self&& self, Length len) noexcept {
        return std::forward<Self>(self).gap_x(len).gap_y(len);
    }

    template <typename Self>
    decltype(auto) gap(this Self&& self, Pixels p) noexcept {
        return std::forward<Self>(self).gap(Length::px(p));
    }

    template <typename Self> decltype(auto) gap_0(this Self&& self) noexcept { return std::forward<Self>(self).gap(Length::px(0.0f)); }
    template <typename Self> decltype(auto) gap_0_5(this Self&& self) noexcept { return std::forward<Self>(self).gap(rems(0.125f)); }
    template <typename Self> decltype(auto) gap_1(this Self&& self) noexcept { return std::forward<Self>(self).gap(rems(0.25f)); }
    template <typename Self> decltype(auto) gap_1_5(this Self&& self) noexcept { return std::forward<Self>(self).gap(rems(0.375f)); }
    template <typename Self> decltype(auto) gap_2(this Self&& self) noexcept { return std::forward<Self>(self).gap(rems(0.5f)); }
    template <typename Self> decltype(auto) gap_2_5(this Self&& self) noexcept { return std::forward<Self>(self).gap(rems(0.625f)); }
    template <typename Self> decltype(auto) gap_3(this Self&& self) noexcept { return std::forward<Self>(self).gap(rems(0.75f)); }
    template <typename Self> decltype(auto) gap_4(this Self&& self) noexcept { return std::forward<Self>(self).gap(rems(1.0f)); }
    template <typename Self> decltype(auto) gap_5(this Self&& self) noexcept { return std::forward<Self>(self).gap(rems(1.25f)); }
    template <typename Self> decltype(auto) gap_6(this Self&& self) noexcept { return std::forward<Self>(self).gap(rems(1.5f)); }
    template <typename Self> decltype(auto) gap_8(this Self&& self) noexcept { return std::forward<Self>(self).gap(rems(2.0f)); }

    // Padding (single-side + axis + all)
    template <typename Self>
    decltype(auto) pt(this Self&& self, Length len) noexcept {
        auto& st = self.style();
        if constexpr (requires { st.padding.top = len; }) {
            st.padding.top = len;
        } else {
            st.padding_top = len;
        }
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) pt(this Self&& self, Pixels v) noexcept {
        return std::forward<Self>(self).pt(Length::px(v));
    }

    template <typename Self>
    decltype(auto) pr(this Self&& self, Length len) noexcept {
        auto& st = self.style();
        if constexpr (requires { st.padding.right = len; }) {
            st.padding.right = len;
        } else {
            st.padding_right = len;
        }
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) pr(this Self&& self, Pixels v) noexcept {
        return std::forward<Self>(self).pr(Length::px(v));
    }

    template <typename Self>
    decltype(auto) pb(this Self&& self, Length len) noexcept {
        auto& st = self.style();
        if constexpr (requires { st.padding.bottom = len; }) {
            st.padding.bottom = len;
        } else {
            st.padding_bottom = len;
        }
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) pb(this Self&& self, Pixels v) noexcept {
        return std::forward<Self>(self).pb(Length::px(v));
    }

    template <typename Self>
    decltype(auto) pl(this Self&& self, Length len) noexcept {
        auto& st = self.style();
        if constexpr (requires { st.padding.left = len; }) {
            st.padding.left = len;
        } else {
            st.padding_left = len;
        }
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) pl(this Self&& self, Pixels v) noexcept {
        return std::forward<Self>(self).pl(Length::px(v));
    }

    template <typename Self>
    decltype(auto) px(this Self&& self, Length len) noexcept {
        return std::forward<Self>(self).pl(len).pr(len);
    }

    template <typename Self>
    decltype(auto) px(this Self&& self, Pixels v) noexcept {
        return std::forward<Self>(self).px(Length::px(v));
    }

    template <typename Self>
    decltype(auto) py(this Self&& self, Length len) noexcept {
        return std::forward<Self>(self).pt(len).pb(len);
    }

    template <typename Self>
    decltype(auto) py(this Self&& self, Pixels v) noexcept {
        return std::forward<Self>(self).py(Length::px(v));
    }

    template <typename Self>
    decltype(auto) p(this Self&& self, Length len) noexcept {
        return std::forward<Self>(self).pt(len).pr(len).pb(len).pl(len);
    }

    template <typename Self>
    decltype(auto) p(this Self&& self, Pixels v) noexcept {
        return std::forward<Self>(self).p(Length::px(v));
    }

    template <typename Self> decltype(auto) p_0(this Self&& self) noexcept { return std::forward<Self>(self).p(Length::px(0.0f)); }
    template <typename Self> decltype(auto) p_0_5(this Self&& self) noexcept { return std::forward<Self>(self).p(rems(0.125f)); }
    template <typename Self> decltype(auto) p_1(this Self&& self) noexcept { return std::forward<Self>(self).p(rems(0.25f)); }
    template <typename Self> decltype(auto) p_1_5(this Self&& self) noexcept { return std::forward<Self>(self).p(rems(0.375f)); }
    template <typename Self> decltype(auto) p_2(this Self&& self) noexcept { return std::forward<Self>(self).p(rems(0.5f)); }
    template <typename Self> decltype(auto) p_2_5(this Self&& self) noexcept { return std::forward<Self>(self).p(rems(0.625f)); }
    template <typename Self> decltype(auto) p_3(this Self&& self) noexcept { return std::forward<Self>(self).p(rems(0.75f)); }
    template <typename Self> decltype(auto) p_4(this Self&& self) noexcept { return std::forward<Self>(self).p(rems(1.0f)); }
    template <typename Self> decltype(auto) p_5(this Self&& self) noexcept { return std::forward<Self>(self).p(rems(1.25f)); }
    template <typename Self> decltype(auto) p_6(this Self&& self) noexcept { return std::forward<Self>(self).p(rems(1.5f)); }
    template <typename Self> decltype(auto) p_8(this Self&& self) noexcept { return std::forward<Self>(self).p(rems(2.0f)); }

    template <typename Self> decltype(auto) px_1(this Self&& self) noexcept { return std::forward<Self>(self).px(rems(0.25f)); }
    template <typename Self> decltype(auto) px_1_5(this Self&& self) noexcept { return std::forward<Self>(self).px(rems(0.375f)); }
    template <typename Self> decltype(auto) px_2(this Self&& self) noexcept { return std::forward<Self>(self).px(rems(0.5f)); }
    template <typename Self> decltype(auto) px_2_5(this Self&& self) noexcept { return std::forward<Self>(self).px(rems(0.625f)); }
    template <typename Self> decltype(auto) px_3(this Self&& self) noexcept { return std::forward<Self>(self).px(rems(0.75f)); }
    template <typename Self> decltype(auto) px_4(this Self&& self) noexcept { return std::forward<Self>(self).px(rems(1.0f)); }
    template <typename Self> decltype(auto) px_6(this Self&& self) noexcept { return std::forward<Self>(self).px(rems(1.5f)); }

    template <typename Self> decltype(auto) py_0_5(this Self&& self) noexcept { return std::forward<Self>(self).py(rems(0.125f)); }
    template <typename Self> decltype(auto) py_1(this Self&& self) noexcept { return std::forward<Self>(self).py(rems(0.25f)); }
    template <typename Self> decltype(auto) py_1_5(this Self&& self) noexcept { return std::forward<Self>(self).py(rems(0.375f)); }
    template <typename Self> decltype(auto) py_2(this Self&& self) noexcept { return std::forward<Self>(self).py(rems(0.5f)); }
    template <typename Self> decltype(auto) py_3(this Self&& self) noexcept { return std::forward<Self>(self).py(rems(0.75f)); }
    template <typename Self> decltype(auto) py_4(this Self&& self) noexcept { return std::forward<Self>(self).py(rems(1.0f)); }

    template <typename Self> decltype(auto) pt_1(this Self&& self) noexcept { return std::forward<Self>(self).pt(rems(0.25f)); }
    template <typename Self> decltype(auto) pt_2(this Self&& self) noexcept { return std::forward<Self>(self).pt(rems(0.5f)); }
    template <typename Self> decltype(auto) pt_3(this Self&& self) noexcept { return std::forward<Self>(self).pt(rems(0.75f)); }
    template <typename Self> decltype(auto) pt_4(this Self&& self) noexcept { return std::forward<Self>(self).pt(rems(1.0f)); }

    template <typename Self> decltype(auto) pr_1(this Self&& self) noexcept { return std::forward<Self>(self).pr(rems(0.25f)); }
    template <typename Self> decltype(auto) pr_2(this Self&& self) noexcept { return std::forward<Self>(self).pr(rems(0.5f)); }
    template <typename Self> decltype(auto) pr_3(this Self&& self) noexcept { return std::forward<Self>(self).pr(rems(0.75f)); }
    template <typename Self> decltype(auto) pr_4(this Self&& self) noexcept { return std::forward<Self>(self).pr(rems(1.0f)); }

    template <typename Self> decltype(auto) pb_1(this Self&& self) noexcept { return std::forward<Self>(self).pb(rems(0.25f)); }
    template <typename Self> decltype(auto) pb_2(this Self&& self) noexcept { return std::forward<Self>(self).pb(rems(0.5f)); }
    template <typename Self> decltype(auto) pb_3(this Self&& self) noexcept { return std::forward<Self>(self).pb(rems(0.75f)); }
    template <typename Self> decltype(auto) pb_4(this Self&& self) noexcept { return std::forward<Self>(self).pb(rems(1.0f)); }

    template <typename Self> decltype(auto) pl_1(this Self&& self) noexcept { return std::forward<Self>(self).pl(rems(0.25f)); }
    template <typename Self> decltype(auto) pl_2(this Self&& self) noexcept { return std::forward<Self>(self).pl(rems(0.5f)); }
    template <typename Self> decltype(auto) pl_3(this Self&& self) noexcept { return std::forward<Self>(self).pl(rems(0.75f)); }
    template <typename Self> decltype(auto) pl_4(this Self&& self) noexcept { return std::forward<Self>(self).pl(rems(1.0f)); }

    // Margin (single-side + axis + all)
    template <typename Self>
    decltype(auto) mt(this Self&& self, Length len) noexcept {
        auto& st = self.style();
        if constexpr (requires { st.margin.top = len; }) {
            st.margin.top = len;
        } else {
            st.margin_top = len;
        }
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) mt(this Self&& self, Pixels v) noexcept {
        return std::forward<Self>(self).mt(Length::px(v));
    }

    template <typename Self>
    decltype(auto) mr(this Self&& self, Length len) noexcept {
        auto& st = self.style();
        if constexpr (requires { st.margin.right = len; }) {
            st.margin.right = len;
        } else {
            st.margin_right = len;
        }
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) mr(this Self&& self, Pixels v) noexcept {
        return std::forward<Self>(self).mr(Length::px(v));
    }

    template <typename Self>
    decltype(auto) mb(this Self&& self, Length len) noexcept {
        auto& st = self.style();
        if constexpr (requires { st.margin.bottom = len; }) {
            st.margin.bottom = len;
        } else {
            st.margin_bottom = len;
        }
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) mb(this Self&& self, Pixels v) noexcept {
        return std::forward<Self>(self).mb(Length::px(v));
    }

    template <typename Self>
    decltype(auto) ml(this Self&& self, Length len) noexcept {
        auto& st = self.style();
        if constexpr (requires { st.margin.left = len; }) {
            st.margin.left = len;
        } else {
            st.margin_left = len;
        }
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) ml(this Self&& self, Pixels v) noexcept {
        return std::forward<Self>(self).ml(Length::px(v));
    }

    template <typename Self>
    decltype(auto) mx(this Self&& self, Length len) noexcept {
        return std::forward<Self>(self).ml(len).mr(len);
    }

    template <typename Self>
    decltype(auto) mx(this Self&& self, Pixels v) noexcept {
        return std::forward<Self>(self).mx(Length::px(v));
    }

    template <typename Self>
    decltype(auto) my(this Self&& self, Length len) noexcept {
        return std::forward<Self>(self).mt(len).mb(len);
    }

    template <typename Self>
    decltype(auto) my(this Self&& self, Pixels v) noexcept {
        return std::forward<Self>(self).my(Length::px(v));
    }

    template <typename Self>
    decltype(auto) m(this Self&& self, Length len) noexcept {
        return std::forward<Self>(self).mt(len).mr(len).mb(len).ml(len);
    }

    template <typename Self>
    decltype(auto) m(this Self&& self, Pixels v) noexcept {
        return std::forward<Self>(self).m(Length::px(v));
    }

    template <typename Self> decltype(auto) m_auto(this Self&& self) noexcept { return std::forward<Self>(self).m(Length::automatic()); }
    template <typename Self> decltype(auto) mx_auto(this Self&& self) noexcept { return std::forward<Self>(self).mx(Length::automatic()); }
    template <typename Self> decltype(auto) my_auto(this Self&& self) noexcept { return std::forward<Self>(self).my(Length::automatic()); }
    template <typename Self> decltype(auto) mt_auto(this Self&& self) noexcept { return std::forward<Self>(self).mt(Length::automatic()); }
    template <typename Self> decltype(auto) mr_auto(this Self&& self) noexcept { return std::forward<Self>(self).mr(Length::automatic()); }
    template <typename Self> decltype(auto) mb_auto(this Self&& self) noexcept { return std::forward<Self>(self).mb(Length::automatic()); }
    template <typename Self> decltype(auto) ml_auto(this Self&& self) noexcept { return std::forward<Self>(self).ml(Length::automatic()); }

    template <typename Self> decltype(auto) m_0(this Self&& self) noexcept { return std::forward<Self>(self).m(Length::px(0.0f)); }
    template <typename Self> decltype(auto) m_1(this Self&& self) noexcept { return std::forward<Self>(self).m(rems(0.25f)); }
    template <typename Self> decltype(auto) m_2(this Self&& self) noexcept { return std::forward<Self>(self).m(rems(0.5f)); }
    template <typename Self> decltype(auto) m_3(this Self&& self) noexcept { return std::forward<Self>(self).m(rems(0.75f)); }
    template <typename Self> decltype(auto) m_4(this Self&& self) noexcept { return std::forward<Self>(self).m(rems(1.0f)); }

    template <typename Self> decltype(auto) mt_0_5(this Self&& self) noexcept { return std::forward<Self>(self).mt(rems(0.125f)); }
    template <typename Self> decltype(auto) mt_1(this Self&& self) noexcept { return std::forward<Self>(self).mt(rems(0.25f)); }
    template <typename Self> decltype(auto) mt_1_5(this Self&& self) noexcept { return std::forward<Self>(self).mt(rems(0.375f)); }
    template <typename Self> decltype(auto) mt_2(this Self&& self) noexcept { return std::forward<Self>(self).mt(rems(0.5f)); }
    template <typename Self> decltype(auto) mt_3(this Self&& self) noexcept { return std::forward<Self>(self).mt(rems(0.75f)); }
    template <typename Self> decltype(auto) mt_4(this Self&& self) noexcept { return std::forward<Self>(self).mt(rems(1.0f)); }

    template <typename Self> decltype(auto) mr_1(this Self&& self) noexcept { return std::forward<Self>(self).mr(rems(0.25f)); }
    template <typename Self> decltype(auto) mr_2(this Self&& self) noexcept { return std::forward<Self>(self).mr(rems(0.5f)); }
    template <typename Self> decltype(auto) mr_3(this Self&& self) noexcept { return std::forward<Self>(self).mr(rems(0.75f)); }
    template <typename Self> decltype(auto) mr_4(this Self&& self) noexcept { return std::forward<Self>(self).mr(rems(1.0f)); }

    template <typename Self> decltype(auto) mb_1(this Self&& self) noexcept { return std::forward<Self>(self).mb(rems(0.25f)); }
    template <typename Self> decltype(auto) mb_2(this Self&& self) noexcept { return std::forward<Self>(self).mb(rems(0.5f)); }
    template <typename Self> decltype(auto) mb_3(this Self&& self) noexcept { return std::forward<Self>(self).mb(rems(0.75f)); }
    template <typename Self> decltype(auto) mb_4(this Self&& self) noexcept { return std::forward<Self>(self).mb(rems(1.0f)); }

    template <typename Self> decltype(auto) ml_1(this Self&& self) noexcept { return std::forward<Self>(self).ml(rems(0.25f)); }
    template <typename Self> decltype(auto) ml_2(this Self&& self) noexcept { return std::forward<Self>(self).ml(rems(0.5f)); }
    template <typename Self> decltype(auto) ml_3(this Self&& self) noexcept { return std::forward<Self>(self).ml(rems(0.75f)); }
    template <typename Self> decltype(auto) ml_4(this Self&& self) noexcept { return std::forward<Self>(self).ml(rems(1.0f)); }

    template <typename Self> decltype(auto) mx_1(this Self&& self) noexcept { return std::forward<Self>(self).mx(rems(0.25f)); }
    template <typename Self> decltype(auto) mx_2(this Self&& self) noexcept { return std::forward<Self>(self).mx(rems(0.5f)); }
    template <typename Self> decltype(auto) mx_3(this Self&& self) noexcept { return std::forward<Self>(self).mx(rems(0.75f)); }
    template <typename Self> decltype(auto) mx_4(this Self&& self) noexcept { return std::forward<Self>(self).mx(rems(1.0f)); }

    template <typename Self> decltype(auto) my_1(this Self&& self) noexcept { return std::forward<Self>(self).my(rems(0.25f)); }
    template <typename Self> decltype(auto) my_2(this Self&& self) noexcept { return std::forward<Self>(self).my(rems(0.5f)); }
    template <typename Self> decltype(auto) my_3(this Self&& self) noexcept { return std::forward<Self>(self).my(rems(0.75f)); }
    template <typename Self> decltype(auto) my_4(this Self&& self) noexcept { return std::forward<Self>(self).my(rems(1.0f)); }

    // Background, Border, Radius, Shadow, Z-Index
    template <typename Self>
    decltype(auto) bg(this Self&& self, Hsla color) noexcept {
        self.style().background = color;
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) bg(this Self&& self, Rgba color) noexcept {
        self.style().background = color.to_hsla();
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) bg_gradient(this Self&& self, Hsla from, Hsla to, float angle_rad = 0.0f) noexcept {
        self.style().background = from;
        self.style().background_end = to;
        self.style().gradient_angle_rad = angle_rad;
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) border_color(this Self&& self, Hsla color) noexcept {
        self.style().border_color = color;
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) border_color(this Self&& self, Rgba color) noexcept {
        self.style().border_color = color.to_hsla();
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) border_t(this Self&& self, Pixels width) noexcept {
        auto& st = self.style();
        if constexpr (requires { st.border_widths.top = width; }) {
            st.border_widths.top = width;
        } else {
            st.border_top = width;
        }
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) border_r(this Self&& self, Pixels width) noexcept {
        auto& st = self.style();
        if constexpr (requires { st.border_widths.right = width; }) {
            st.border_widths.right = width;
        } else {
            st.border_right = width;
        }
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) border_b(this Self&& self, Pixels width) noexcept {
        auto& st = self.style();
        if constexpr (requires { st.border_widths.bottom = width; }) {
            st.border_widths.bottom = width;
        } else {
            st.border_bottom = width;
        }
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) border_l(this Self&& self, Pixels width) noexcept {
        auto& st = self.style();
        if constexpr (requires { st.border_widths.left = width; }) {
            st.border_widths.left = width;
        } else {
            st.border_left = width;
        }
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) border_x(this Self&& self, Pixels width) noexcept {
        return std::forward<Self>(self).border_l(width).border_r(width);
    }

    template <typename Self>
    decltype(auto) border_y(this Self&& self, Pixels width) noexcept {
        return std::forward<Self>(self).border_t(width).border_b(width);
    }

    template <typename Self>
    decltype(auto) border(this Self&& self, Pixels width) noexcept {
        return std::forward<Self>(self).border_t(width).border_r(width).border_b(width).border_l(width);
    }

    template <typename Self> decltype(auto) border_0(this Self&& self) noexcept { return std::forward<Self>(self).border(Pixels{0.0f}); }
    template <typename Self> decltype(auto) border_1(this Self&& self) noexcept { return std::forward<Self>(self).border(Pixels{1.0f}); }
    template <typename Self> decltype(auto) border_2(this Self&& self) noexcept { return std::forward<Self>(self).border(Pixels{2.0f}); }
    template <typename Self> decltype(auto) border_t_1(this Self&& self) noexcept { return std::forward<Self>(self).border_t(Pixels{1.0f}); }
    template <typename Self> decltype(auto) border_r_1(this Self&& self) noexcept { return std::forward<Self>(self).border_r(Pixels{1.0f}); }
    template <typename Self> decltype(auto) border_b_1(this Self&& self) noexcept { return std::forward<Self>(self).border_b(Pixels{1.0f}); }
    template <typename Self> decltype(auto) border_l_1(this Self&& self) noexcept { return std::forward<Self>(self).border_l(Pixels{1.0f}); }
    template <typename Self> decltype(auto) border_t_0(this Self&& self) noexcept { return std::forward<Self>(self).border_t(Pixels{0.0f}); }
    template <typename Self> decltype(auto) border_r_0(this Self&& self) noexcept { return std::forward<Self>(self).border_r(Pixels{0.0f}); }
    template <typename Self> decltype(auto) border_b_0(this Self&& self) noexcept { return std::forward<Self>(self).border_b(Pixels{0.0f}); }
    template <typename Self> decltype(auto) border_l_0(this Self&& self) noexcept { return std::forward<Self>(self).border_l(Pixels{0.0f}); }

    template <typename Self>
    decltype(auto) rounded_tl(this Self&& self, Pixels radius) noexcept {
        auto& st = self.style();
        if constexpr (requires { st.corner_radii.top_left = radius; }) {
            st.corner_radii.top_left = radius;
        } else {
            st.radius_top_left = radius;
        }
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) rounded_tr(this Self&& self, Pixels radius) noexcept {
        auto& st = self.style();
        if constexpr (requires { st.corner_radii.top_right = radius; }) {
            st.corner_radii.top_right = radius;
        } else {
            st.radius_top_right = radius;
        }
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) rounded_br(this Self&& self, Pixels radius) noexcept {
        auto& st = self.style();
        if constexpr (requires { st.corner_radii.bottom_right = radius; }) {
            st.corner_radii.bottom_right = radius;
        } else {
            st.radius_bottom_right = radius;
        }
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) rounded_bl(this Self&& self, Pixels radius) noexcept {
        auto& st = self.style();
        if constexpr (requires { st.corner_radii.bottom_left = radius; }) {
            st.corner_radii.bottom_left = radius;
        } else {
            st.radius_bottom_left = radius;
        }
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) rounded_t(this Self&& self, Pixels radius) noexcept {
        return std::forward<Self>(self).rounded_tl(radius).rounded_tr(radius);
    }

    template <typename Self>
    decltype(auto) rounded_b(this Self&& self, Pixels radius) noexcept {
        return std::forward<Self>(self).rounded_bl(radius).rounded_br(radius);
    }

    template <typename Self>
    decltype(auto) rounded_l(this Self&& self, Pixels radius) noexcept {
        return std::forward<Self>(self).rounded_tl(radius).rounded_bl(radius);
    }

    template <typename Self>
    decltype(auto) rounded_r(this Self&& self, Pixels radius) noexcept {
        return std::forward<Self>(self).rounded_tr(radius).rounded_br(radius);
    }

    template <typename Self>
    decltype(auto) rounded(this Self&& self, Pixels radius) noexcept {
        return std::forward<Self>(self).rounded_tl(radius).rounded_tr(radius).rounded_br(radius).rounded_bl(radius);
    }

    template <typename Self> decltype(auto) rounded_none(this Self&& self) noexcept { return std::forward<Self>(self).rounded(Pixels{0.0f}); }
    template <typename Self> decltype(auto) rounded_xs(this Self&& self) noexcept { return std::forward<Self>(self).rounded(Pixels{2.0f}); }
    template <typename Self> decltype(auto) rounded_sm(this Self&& self) noexcept { return std::forward<Self>(self).rounded(Pixels{4.0f}); }
    template <typename Self> decltype(auto) rounded_md(this Self&& self) noexcept { return std::forward<Self>(self).rounded(Pixels{6.0f}); }
    template <typename Self> decltype(auto) rounded_lg(this Self&& self) noexcept { return std::forward<Self>(self).rounded(Pixels{10.0f}); }
    template <typename Self> decltype(auto) rounded_xl(this Self&& self) noexcept { return std::forward<Self>(self).rounded(Pixels{14.0f}); }
    template <typename Self> decltype(auto) rounded_2xl(this Self&& self) noexcept { return std::forward<Self>(self).rounded(Pixels{18.0f}); }
    template <typename Self> decltype(auto) rounded_full(this Self&& self) noexcept { return std::forward<Self>(self).rounded(Pixels{9999.0f}); }

    template <typename Self> decltype(auto) rounded_t_sm(this Self&& self) noexcept { return std::forward<Self>(self).rounded_t(Pixels{4.0f}); }
    template <typename Self> decltype(auto) rounded_t_md(this Self&& self) noexcept { return std::forward<Self>(self).rounded_t(Pixels{6.0f}); }
    template <typename Self> decltype(auto) rounded_t_lg(this Self&& self) noexcept { return std::forward<Self>(self).rounded_t(Pixels{10.0f}); }
    template <typename Self> decltype(auto) rounded_b_sm(this Self&& self) noexcept { return std::forward<Self>(self).rounded_b(Pixels{4.0f}); }
    template <typename Self> decltype(auto) rounded_b_md(this Self&& self) noexcept { return std::forward<Self>(self).rounded_b(Pixels{6.0f}); }
    template <typename Self> decltype(auto) rounded_b_lg(this Self&& self) noexcept { return std::forward<Self>(self).rounded_b(Pixels{10.0f}); }
    template <typename Self> decltype(auto) rounded_l_sm(this Self&& self) noexcept { return std::forward<Self>(self).rounded_l(Pixels{4.0f}); }
    template <typename Self> decltype(auto) rounded_l_md(this Self&& self) noexcept { return std::forward<Self>(self).rounded_l(Pixels{6.0f}); }
    template <typename Self> decltype(auto) rounded_r_sm(this Self&& self) noexcept { return std::forward<Self>(self).rounded_r(Pixels{4.0f}); }
    template <typename Self> decltype(auto) rounded_r_md(this Self&& self) noexcept { return std::forward<Self>(self).rounded_r(Pixels{6.0f}); }

    template <typename Self>
    decltype(auto) shadow(this Self&& self, BoxShadow s) {
        auto& st = self.style();
        if constexpr (requires { st.box_shadows.push_back(s); }) {
            st.box_shadows.push_back(s);
        } else {
            if (!st.box_shadows) {
                st.box_shadows.emplace();
            }
            st.box_shadows->push_back(s);
        }
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) shadow_none(this Self&& self) {
        auto& st = self.style();
        if constexpr (requires { st.box_shadows.clear(); }) {
            st.box_shadows.clear();
        } else {
            st.box_shadows = std::vector<BoxShadow>{};
        }
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) shadow_sm(this Self&& self) {
        return std::forward<Self>(self).shadow(BoxShadow{
            Point<Pixels>{Pixels{0.0f}, Pixels{2.0f}}, Pixels{6.0f}, Pixels{0.0f}, hsla(0.0f, 0.0f, 0.0f, 0.22f)});
    }

    template <typename Self>
    decltype(auto) shadow_md(this Self&& self) {
        return std::forward<Self>(self).shadow(BoxShadow{
            Point<Pixels>{Pixels{0.0f}, Pixels{6.0f}}, Pixels{16.0f}, Pixels{0.0f}, hsla(0.0f, 0.0f, 0.0f, 0.35f)});
    }

    template <typename Self>
    decltype(auto) shadow_lg(this Self&& self) {
        return std::forward<Self>(self).shadow(BoxShadow{
            Point<Pixels>{Pixels{0.0f}, Pixels{12.0f}}, Pixels{28.0f}, Pixels{0.0f}, hsla(0.0f, 0.0f, 0.0f, 0.45f)});
    }

    template <typename Self>
    decltype(auto) opacity(this Self&& self, float value) noexcept {
        self.style().opacity = value;
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) z_index(this Self&& self, std::int32_t value) noexcept {
        self.style().z_index = value;
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) overflow_hidden(this Self&& self) noexcept {
        self.style().overflow_x = Overflow::Hidden;
        self.style().overflow_y = Overflow::Hidden;
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) overflow_x_hidden(this Self&& self) noexcept {
        self.style().overflow_x = Overflow::Hidden;
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) overflow_y_hidden(this Self&& self) noexcept {
        self.style().overflow_y = Overflow::Hidden;
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) overflow_visible(this Self&& self) noexcept {
        self.style().overflow_x = Overflow::Visible;
        self.style().overflow_y = Overflow::Visible;
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) cursor(this Self&& self, CursorStyle style) noexcept {
        self.style().cursor = style;
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) cursor_pointer(this Self&& self) noexcept {
        return std::forward<Self>(self).cursor(CursorStyle::PointingHand);
    }

    template <typename Self>
    decltype(auto) cursor_default(this Self&& self) noexcept {
        return std::forward<Self>(self).cursor(CursorStyle::Arrow);
    }

    template <typename Self>
    decltype(auto) cursor_text(this Self&& self) noexcept {
        return std::forward<Self>(self).cursor(CursorStyle::IBeam);
    }

    template <typename Self>
    decltype(auto) cursor_ew_resize(this Self&& self) noexcept {
        return std::forward<Self>(self).cursor(CursorStyle::ResizeLeftRight);
    }

    template <typename Self>
    decltype(auto) cursor_ns_resize(this Self&& self) noexcept {
        return std::forward<Self>(self).cursor(CursorStyle::ResizeUpDown);
    }

    template <typename Self>
    decltype(auto) cursor_not_allowed(this Self&& self) noexcept {
        return std::forward<Self>(self).cursor(CursorStyle::NotAllowed);
    }

    template <typename Self>
    decltype(auto) text_color(this Self&& self, Hsla color) noexcept {
        self.style().text_color = color;
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) text_color(this Self&& self, Rgba color) noexcept {
        self.style().text_color = color.to_hsla();
        return std::forward<Self>(self);
    }

    template <typename Self>
    decltype(auto) text_size(this Self&& self, Pixels size) noexcept {
        self.style().font_size = size;
        return std::forward<Self>(self);
    }

    template <typename Self> decltype(auto) text_xs(this Self&& self) noexcept { return std::forward<Self>(self).text_size(Pixels{11.0f}); }
    template <typename Self> decltype(auto) text_sm(this Self&& self) noexcept { return std::forward<Self>(self).text_size(Pixels{12.0f}); }
    template <typename Self> decltype(auto) text_base(this Self&& self) noexcept { return std::forward<Self>(self).text_size(Pixels{13.0f}); }
    template <typename Self> decltype(auto) text_lg(this Self&& self) noexcept { return std::forward<Self>(self).text_size(Pixels{15.0f}); }
    template <typename Self> decltype(auto) text_xl(this Self&& self) noexcept { return std::forward<Self>(self).text_size(Pixels{18.0f}); }

    template <typename Self>
    decltype(auto) font_weight(this Self&& self, FontWeight weight) noexcept {
        self.style().font_weight = weight;
        return std::forward<Self>(self);
    }

    template <typename Self> decltype(auto) font_normal(this Self&& self) noexcept { return std::forward<Self>(self).font_weight(FontWeight::Normal); }
    template <typename Self> decltype(auto) font_medium(this Self&& self) noexcept { return std::forward<Self>(self).font_weight(FontWeight::Medium); }
    template <typename Self> decltype(auto) font_semibold(this Self&& self) noexcept { return std::forward<Self>(self).font_weight(FontWeight::SemiBold); }
    template <typename Self> decltype(auto) font_bold(this Self&& self) noexcept { return std::forward<Self>(self).font_weight(FontWeight::Bold); }
};

struct StyleRefinementData {
    std::optional<Display> display;
    std::optional<Position> position;
    std::optional<FlexDirection> flex_direction;
    std::optional<FlexWrap> flex_wrap;
    std::optional<AlignItems> align_items;
    std::optional<AlignSelf> align_self;
    std::optional<JustifyContent> justify_content;
    std::optional<Overflow> overflow_x;
    std::optional<Overflow> overflow_y;

    std::optional<float> flex_grow;
    std::optional<float> flex_shrink;
    std::optional<Length> flex_basis;

    std::optional<Length> width;
    std::optional<Length> height;
    std::optional<Length> min_width;
    std::optional<Length> min_height;
    std::optional<Length> max_width;
    std::optional<Length> max_height;

    std::optional<Length> gap_row;
    std::optional<Length> gap_column;

    std::optional<Length> inset_top;
    std::optional<Length> inset_right;
    std::optional<Length> inset_bottom;
    std::optional<Length> inset_left;

    std::optional<Length> margin_top;
    std::optional<Length> margin_right;
    std::optional<Length> margin_bottom;
    std::optional<Length> margin_left;

    std::optional<Length> padding_top;
    std::optional<Length> padding_right;
    std::optional<Length> padding_bottom;
    std::optional<Length> padding_left;

    std::optional<Pixels> border_top;
    std::optional<Pixels> border_right;
    std::optional<Pixels> border_bottom;
    std::optional<Pixels> border_left;

    std::optional<Pixels> radius_top_left;
    std::optional<Pixels> radius_top_right;
    std::optional<Pixels> radius_bottom_right;
    std::optional<Pixels> radius_bottom_left;

    std::optional<Hsla> background;
    std::optional<Hsla> background_end;
    std::optional<float> gradient_angle_rad;
    std::optional<Hsla> border_color;
    std::optional<std::vector<BoxShadow>> box_shadows;
    std::optional<float> opacity;
    std::optional<CursorStyle> cursor;

    std::optional<Hsla> text_color;
    std::optional<Pixels> font_size;
    std::optional<FontWeight> font_weight;
    std::optional<std::int32_t> z_index;

    void refine(const StyleRefinementData& r) {
        if (r.display) display = r.display;
        if (r.position) position = r.position;
        if (r.flex_direction) flex_direction = r.flex_direction;
        if (r.flex_wrap) flex_wrap = r.flex_wrap;
        if (r.align_items) align_items = r.align_items;
        if (r.align_self) align_self = r.align_self;
        if (r.justify_content) justify_content = r.justify_content;
        if (r.overflow_x) overflow_x = r.overflow_x;
        if (r.overflow_y) overflow_y = r.overflow_y;
        if (r.flex_grow) flex_grow = r.flex_grow;
        if (r.flex_shrink) flex_shrink = r.flex_shrink;
        if (r.flex_basis) flex_basis = r.flex_basis;
        if (r.width) width = r.width;
        if (r.height) height = r.height;
        if (r.min_width) min_width = r.min_width;
        if (r.min_height) min_height = r.min_height;
        if (r.max_width) max_width = r.max_width;
        if (r.max_height) max_height = r.max_height;
        if (r.gap_row) gap_row = r.gap_row;
        if (r.gap_column) gap_column = r.gap_column;
        if (r.inset_top) inset_top = r.inset_top;
        if (r.inset_right) inset_right = r.inset_right;
        if (r.inset_bottom) inset_bottom = r.inset_bottom;
        if (r.inset_left) inset_left = r.inset_left;
        if (r.margin_top) margin_top = r.margin_top;
        if (r.margin_right) margin_right = r.margin_right;
        if (r.margin_bottom) margin_bottom = r.margin_bottom;
        if (r.margin_left) margin_left = r.margin_left;
        if (r.padding_top) padding_top = r.padding_top;
        if (r.padding_right) padding_right = r.padding_right;
        if (r.padding_bottom) padding_bottom = r.padding_bottom;
        if (r.padding_left) padding_left = r.padding_left;
        if (r.border_top) border_top = r.border_top;
        if (r.border_right) border_right = r.border_right;
        if (r.border_bottom) border_bottom = r.border_bottom;
        if (r.border_left) border_left = r.border_left;
        if (r.radius_top_left) radius_top_left = r.radius_top_left;
        if (r.radius_top_right) radius_top_right = r.radius_top_right;
        if (r.radius_bottom_right) radius_bottom_right = r.radius_bottom_right;
        if (r.radius_bottom_left) radius_bottom_left = r.radius_bottom_left;
        if (r.background) background = r.background;
        if (r.background_end) background_end = r.background_end;
        if (r.gradient_angle_rad) gradient_angle_rad = r.gradient_angle_rad;
        if (r.border_color) border_color = r.border_color;
        if (r.box_shadows) box_shadows = r.box_shadows;
        if (r.opacity) opacity = r.opacity;
        if (r.cursor) cursor = r.cursor;
        if (r.text_color) text_color = r.text_color;
        if (r.font_size) font_size = r.font_size;
        if (r.font_weight) font_weight = r.font_weight;
        if (r.z_index) z_index = r.z_index;
    }
};

class StyleRefinement : public Styled {
public:
    StyleRefinement() = default;

    StyleRefinementData& style() noexcept { return data_; }
    const StyleRefinementData& style() const noexcept { return data_; }

    const StyleRefinementData& data() const noexcept { return data_; }
    StyleRefinementData& data() noexcept { return data_; }

    void refine(const StyleRefinement& other) { data_.refine(other.data_); }

private:
    StyleRefinementData data_{};
};

inline void refine_style_data(StyleRefinementData& dst, const StyleRefinement& src) {
    dst.refine(src.data());
}

template <typename Fn>
concept StyleRefinementBuilder =
    std::invocable<Fn, StyleRefinement&> || std::invocable<Fn, StyleRefinement>;

template <StyleRefinementBuilder Fn>
StyleRefinement make_style_refinement(Fn&& fn) {
    StyleRefinement r;
    if constexpr (std::invocable<Fn, StyleRefinement&> &&
                  std::is_void_v<std::invoke_result_t<Fn, StyleRefinement&>>) {
        std::forward<Fn>(fn)(r);
    } else if constexpr (std::invocable<Fn, StyleRefinement&&>) {
        r = std::forward<Fn>(fn)(std::move(r));
    } else {
        r = std::forward<Fn>(fn)(r);
    }
    return r;
}

struct Style {
    Display display = Display::Flex;
    Position position = Position::Relative;
    FlexDirection flex_direction = FlexDirection::Row;
    FlexWrap flex_wrap = FlexWrap::NoWrap;
    AlignItems align_items = AlignItems::Stretch;
    AlignSelf align_self = AlignSelf::Auto;
    JustifyContent justify_content = JustifyContent::FlexStart;
    Overflow overflow_x = Overflow::Visible;
    Overflow overflow_y = Overflow::Visible;

    float flex_grow = 0.0f;
    float flex_shrink = 1.0f;
    Length flex_basis = Length::automatic();

    Length width = Length::automatic();
    Length height = Length::automatic();
    Length min_width = Length::automatic();
    Length min_height = Length::automatic();
    Length max_width = Length::automatic();
    Length max_height = Length::automatic();

    Length gap_row = Length::px(0.0f);
    Length gap_column = Length::px(0.0f);

    Edges<Length> inset{Length::automatic(), Length::automatic(), Length::automatic(), Length::automatic()};
    Edges<Length> margin{Length::px(0.0f), Length::px(0.0f), Length::px(0.0f), Length::px(0.0f)};
    Edges<Length> padding{Length::px(0.0f), Length::px(0.0f), Length::px(0.0f), Length::px(0.0f)};
    Edges<Pixels> border_widths{};
    Corners<Pixels> corner_radii{};

    std::optional<Hsla> background;
    std::optional<Hsla> background_end;
    float gradient_angle_rad = 0.0f;
    std::optional<Hsla> border_color;
    std::vector<BoxShadow> box_shadows;
    float opacity = 1.0f;
    std::optional<CursorStyle> cursor;

    std::optional<Hsla> text_color;
    std::optional<Pixels> font_size;
    std::optional<FontWeight> font_weight;
    std::int32_t z_index = 0;

    void refine(const StyleRefinementData& r) {
        if (r.display) display = *r.display;
        if (r.position) position = *r.position;
        if (r.flex_direction) flex_direction = *r.flex_direction;
        if (r.flex_wrap) flex_wrap = *r.flex_wrap;
        if (r.align_items) align_items = *r.align_items;
        if (r.align_self) align_self = *r.align_self;
        if (r.justify_content) justify_content = *r.justify_content;
        if (r.overflow_x) overflow_x = *r.overflow_x;
        if (r.overflow_y) overflow_y = *r.overflow_y;
        if (r.flex_grow) flex_grow = *r.flex_grow;
        if (r.flex_shrink) flex_shrink = *r.flex_shrink;
        if (r.flex_basis) flex_basis = *r.flex_basis;
        if (r.width) width = *r.width;
        if (r.height) height = *r.height;
        if (r.min_width) min_width = *r.min_width;
        if (r.min_height) min_height = *r.min_height;
        if (r.max_width) max_width = *r.max_width;
        if (r.max_height) max_height = *r.max_height;
        if (r.gap_row) gap_row = *r.gap_row;
        if (r.gap_column) gap_column = *r.gap_column;
        if (r.inset_top) inset.top = *r.inset_top;
        if (r.inset_right) inset.right = *r.inset_right;
        if (r.inset_bottom) inset.bottom = *r.inset_bottom;
        if (r.inset_left) inset.left = *r.inset_left;
        if (r.margin_top) margin.top = *r.margin_top;
        if (r.margin_right) margin.right = *r.margin_right;
        if (r.margin_bottom) margin.bottom = *r.margin_bottom;
        if (r.margin_left) margin.left = *r.margin_left;
        if (r.padding_top) padding.top = *r.padding_top;
        if (r.padding_right) padding.right = *r.padding_right;
        if (r.padding_bottom) padding.bottom = *r.padding_bottom;
        if (r.padding_left) padding.left = *r.padding_left;
        if (r.border_top) border_widths.top = *r.border_top;
        if (r.border_right) border_widths.right = *r.border_right;
        if (r.border_bottom) border_widths.bottom = *r.border_bottom;
        if (r.border_left) border_widths.left = *r.border_left;
        if (r.radius_top_left) corner_radii.top_left = *r.radius_top_left;
        if (r.radius_top_right) corner_radii.top_right = *r.radius_top_right;
        if (r.radius_bottom_right) corner_radii.bottom_right = *r.radius_bottom_right;
        if (r.radius_bottom_left) corner_radii.bottom_left = *r.radius_bottom_left;
        if (r.background) background = *r.background;
        if (r.background_end) background_end = *r.background_end;
        if (r.gradient_angle_rad) gradient_angle_rad = *r.gradient_angle_rad;
        if (r.border_color) border_color = *r.border_color;
        if (r.box_shadows) box_shadows = *r.box_shadows;
        if (r.opacity) opacity = std::clamp(*r.opacity, 0.0f, 1.0f);
        if (r.cursor) cursor = *r.cursor;
        if (r.text_color) text_color = *r.text_color;
        if (r.font_size) font_size = *r.font_size;
        if (r.font_weight) font_weight = *r.font_weight;
        if (r.z_index) z_index = *r.z_index;
    }

    void refine(const StyleRefinement& r) { refine(r.data()); }

    bool clips_content() const noexcept {
        return overflow_x != Overflow::Visible || overflow_y != Overflow::Visible;
    }
};

} // namespace cgui
