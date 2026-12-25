export module cgui:overlay;

import std;

import :geometry;
import :style;
import :layout;
import :element;
import :div;

export namespace cgui {

enum class Corner : std::uint8_t {
    TopLeft,
    TopRight,
    BottomLeft,
    BottomRight,
};

enum class AnchoredFitMode : std::uint8_t {
    SwitchAnchor,
    SnapToWindow,
};

enum class AnchoredPlacement : std::uint8_t {
    CornerOffset,
    BelowAnchor,
    AboveAnchor,
};

// Floating overlay positioner (GPUI `anchored()`).
// Resolves intrinsic child size in screen coordinates, anchors against either an explicit
// `.position(...)` or the live enclosing `deferred(...)` anchor rectangle (`current_deferred_bounds()`),
// aligns cleanly on overflow (right-aligning to the trigger's right edge rather than jumping outside it),
// flips vertically above/below the trigger rect when constrained, and snaps to integer pixels inside window margins.
class Anchored : public ParentElement {
public:
    Anchored() = default;

    std::vector<AnyElement>& children_mut() noexcept { return children_; }
    const std::vector<AnyElement>& children() const noexcept { return children_; }

    Anchored&& position(Point<Pixels> pos) && noexcept {
        explicit_position_ = pos;
        return std::move(*this);
    }

    Anchored&& offset(Point<Pixels> delta) && noexcept {
        offset_ = delta;
        return std::move(*this);
    }

    Anchored&& anchor(Corner c) && noexcept {
        anchor_ = c;
        return std::move(*this);
    }

    Anchored&& attach_below(Pixels gap = px(3.0f)) && noexcept {
        placement_ = AnchoredPlacement::BelowAnchor;
        gap_ = gap;
        return std::move(*this);
    }

    Anchored&& attach_above(Pixels gap = px(3.0f)) && noexcept {
        placement_ = AnchoredPlacement::AboveAnchor;
        gap_ = gap;
        return std::move(*this);
    }

    Anchored&& match_anchor_width(bool match = true) && noexcept {
        match_anchor_width_ = match;
        return std::move(*this);
    }

    Anchored&& fit_mode(AnchoredFitMode mode) && noexcept {
        fit_mode_ = mode;
        return std::move(*this);
    }

    Anchored&& snap_to_window() && noexcept {
        snap_to_window_ = true;
        return std::move(*this);
    }

    Anchored&& snap_to_window_with_margin(Pixels margin) && noexcept {
        snap_to_window_ = true;
        margin_ = Pixels{std::max(0.0f, margin.value)};
        return std::move(*this);
    }

    LayoutId request_layout(FrameContext& cx) {
        Style placeholder;
        placeholder.position = Position::Absolute;
        placeholder.inset.left = Length::px(0.0f);
        placeholder.inset.top = Length::px(0.0f);
        placeholder.width = Length::px(0.0f);
        placeholder.height = Length::px(0.0f);
        return cx.layout().request_layout(placeholder, {});
    }

    void prepaint(Bounds<Pixels>, FrameContext& cx) {
        if (children_.empty()) {
            return;
        }

        const Bounds<Pixels> anchor = explicit_position_
                                          ? Bounds<Pixels>{*explicit_position_, Size<Pixels>{px(0.0f), px(0.0f)}}
                                          : cx.current_deferred_bounds();
        const bool has_anchor_rect = !explicit_position_.has_value() && anchor.size.width.value > 0.5f &&
                                     anchor.size.height.value > 0.5f;

        std::vector<LayoutId> child_ids;
        child_ids.reserve(children_.size());
        for (auto& ch : children_) {
            const LayoutId cid = ch.request_layout(cx);
            if (cid.valid()) {
                child_ids.push_back(cid);
            }
        }
        if (child_ids.empty()) {
            return;
        }

        Style box_style;
        box_style.display = Display::Flex;
        box_style.flex_direction = FlexDirection::Column;
        if (match_anchor_width_ && has_anchor_rect) {
            box_style.min_width = Length::px(anchor.size.width.value);
            box_style.align_items = AlignItems::Stretch;
        } else {
            box_style.align_items = AlignItems::FlexStart;
        }
        inner_id_ = cx.layout().request_layout(box_style, child_ids);

        const Size<AvailableSpace> intrinsic{AvailableSpace::max_content(), AvailableSpace::max_content()};
        cx.layout().compute_layout(inner_id_, intrinsic, Point<Pixels>{px(0.0f), px(0.0f)});
        const Size<Pixels> popup_size = cx.layout().layout_bounds(inner_id_).size;

        const Point<Pixels> base = anchor.origin;
        const Size<Pixels> vp = cx.viewport_size();
        const float m = margin_.value;
        Point<Pixels> origin{};

        if (placement_ == AnchoredPlacement::BelowAnchor || placement_ == AnchoredPlacement::AboveAnchor) {
            const bool right_pref = (anchor_ == Corner::TopRight || anchor_ == Corner::BottomRight);
            const float left_x = base.x.value + offset_.x.value;
            const float right_x = has_anchor_rect
                                      ? (base.x.value + anchor.size.width.value - popup_size.width.value + offset_.x.value)
                                      : (base.x.value - popup_size.width.value + offset_.x.value);
            origin.x = px(right_pref ? right_x : left_x);

            if (fit_mode_ == AnchoredFitMode::SwitchAnchor) {
                if (!right_pref && origin.x.value + popup_size.width.value > vp.width.value - m) {
                    if (right_x >= m || (vp.width.value - m - right_x) > (vp.width.value - m - left_x)) {
                        origin.x = px(right_x);
                    }
                } else if (right_pref && origin.x.value < m) {
                    if (left_x + popup_size.width.value <= vp.width.value - m) {
                        origin.x = px(left_x);
                    }
                }
            }

            const float below_y = base.y.value + anchor.size.height.value + gap_.value + offset_.y.value;
            const float above_y = base.y.value - popup_size.height.value - gap_.value - offset_.y.value;
            if (placement_ == AnchoredPlacement::BelowAnchor) {
                origin.y = px(below_y);
                if (fit_mode_ == AnchoredFitMode::SwitchAnchor &&
                    below_y + popup_size.height.value > vp.height.value - m) {
                    const float space_below = vp.height.value - m - (base.y.value + anchor.size.height.value);
                    const float space_above = base.y.value - m;
                    if (above_y >= m || space_above > space_below) {
                        origin.y = px(above_y);
                    }
                }
            } else {
                origin.y = px(above_y);
                if (fit_mode_ == AnchoredFitMode::SwitchAnchor && above_y < m) {
                    const float space_below = vp.height.value - m - (base.y.value + anchor.size.height.value);
                    const float space_above = base.y.value - m;
                    if (below_y + popup_size.height.value <= vp.height.value - m || space_below > space_above) {
                        origin.y = px(below_y);
                    }
                }
            }
        } else {
            origin = Point<Pixels>{
                px(base.x.value + offset_.x.value),
                px(base.y.value + offset_.y.value)};

            if (anchor_ == Corner::TopRight || anchor_ == Corner::BottomRight) {
                origin.x = px(has_anchor_rect
                                  ? (base.x.value + anchor.size.width.value - popup_size.width.value + offset_.x.value)
                                  : (origin.x.value - popup_size.width.value));
            }
            if (anchor_ == Corner::BottomLeft || anchor_ == Corner::BottomRight) {
                origin.y = px(origin.y.value - popup_size.height.value);
            }

            if (fit_mode_ == AnchoredFitMode::SwitchAnchor) {
                if (origin.y.value + popup_size.height.value > vp.height.value - m) {
                    const float flipped_y = base.y.value - popup_size.height.value -
                                            std::max(4.0f, offset_.y.value > 0.0f ? 4.0f : -offset_.y.value);
                    if (flipped_y >= m) {
                        origin.y = px(flipped_y);
                    }
                }
                if (origin.x.value + popup_size.width.value > vp.width.value - m) {
                    const float flipped_x = has_anchor_rect
                                                ? (base.x.value + anchor.size.width.value - popup_size.width.value)
                                                : (base.x.value - popup_size.width.value);
                    if (flipped_x >= m) {
                        origin.x = px(flipped_x);
                    }
                }
            }
        }

        if (snap_to_window_) {
            const float max_x = std::max(m, vp.width.value - popup_size.width.value - m);
            const float max_y = std::max(m, vp.height.value - popup_size.height.value - m);
            origin.x = px(std::floor(std::clamp(origin.x.value, m, max_x)));
            origin.y = px(std::floor(std::clamp(origin.y.value, m, max_y)));
        }

        cx.layout().compute_layout(inner_id_, intrinsic, origin);
        for (auto& ch : children_) {
            ch.prepaint(cx);
        }
    }

    void paint(Bounds<Pixels>, FrameContext& cx) {
        if (!inner_id_.valid()) {
            return;
        }
        for (auto& ch : children_) {
            ch.paint(cx);
        }
    }

private:
    std::optional<Point<Pixels>> explicit_position_;
    Point<Pixels> offset_{px(0.0f), px(0.0f)};
    Corner anchor_ = Corner::TopLeft;
    AnchoredPlacement placement_ = AnchoredPlacement::CornerOffset;
    Pixels gap_ = px(3.0f);
    bool match_anchor_width_ = false;
    AnchoredFitMode fit_mode_ = AnchoredFitMode::SwitchAnchor;
    bool snap_to_window_ = true;
    Pixels margin_ = px(6.0f);
    LayoutId inner_id_{};
    std::vector<AnyElement> children_;
};

inline Anchored anchored() {
    return Anchored{};
}

// Top-layer overlay promoter (GPUI `deferred(child).with_priority(n)`).
// Escapes all ancestor `overflow_hidden` / `overflow_y_scroll` content masks and renders
// in an elevated priority pass on top of the main element tree.
class Deferred {
public:
    explicit Deferred(AnyElement child, std::int32_t priority = 0) noexcept
        : child_(std::move(child)), priority_(priority) {}

    Deferred&& with_priority(std::int32_t priority) && noexcept {
        priority_ = priority;
        return std::move(*this);
    }

    Deferred&& priority(std::int32_t p) && noexcept {
        priority_ = p;
        return std::move(*this);
    }

    LayoutId request_layout(FrameContext& cx) {
        Style anchor_probe;
        anchor_probe.position = Position::Absolute;
        anchor_probe.inset.left = Length::px(0.0f);
        anchor_probe.inset.top = Length::px(0.0f);
        anchor_probe.inset.right = Length::px(0.0f);
        anchor_probe.inset.bottom = Length::px(0.0f);
        return cx.layout().request_layout(anchor_probe, {});
    }

    void prepaint(Bounds<Pixels> bounds, FrameContext& cx) {
        if (child_.valid()) {
            cx.defer_draw(priority_, bounds, std::move(child_));
        }
    }

    void paint(Bounds<Pixels>, FrameContext&) {}

private:
    AnyElement child_;
    std::int32_t priority_ = 0;
};

template <IntoElement E>
Deferred deferred(E&& child) {
    return Deferred{into_any_element(std::forward<E>(child))};
}

} // namespace cgui
