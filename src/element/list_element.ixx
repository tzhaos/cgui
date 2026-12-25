export module cgui:list_element;

import std;

import :geometry;
import :color;
import :app;
import :platform;
import :style;
import :styled;
import :layout;
import :hitbox;
import :scene;
import :text;
import :element;
import :scroll;

export namespace cgui {

class RowHeights {
public:
    explicit RowHeights(std::span<const Pixels> heights) {
        edges_.reserve(heights.size() + 1);
        edges_.push_back(0.0f);
        for (const auto height : heights) edges_.push_back(edges_.back() + std::max(1.0f, height.value));
    }

    std::size_t size() const noexcept { return edges_.size() - 1; }
    float offset(std::size_t index) const noexcept { return edges_[index]; }
    Pixels height(std::size_t index) const noexcept { return Pixels{edges_[index + 1] - edges_[index]}; }
    std::size_t first(float top) const {
        return static_cast<std::size_t>(std::upper_bound(edges_.begin() + 1, edges_.end(), top) - (edges_.begin() + 1));
    }
    std::size_t end(float bottom) const {
        return static_cast<std::size_t>(std::lower_bound(edges_.begin(), edges_.end() - 1, bottom) - edges_.begin());
    }

private:
    std::vector<float> edges_;
};

class UniformList : public Styled {
public:
    using RenderRangeFn = std::function<std::vector<AnyElement>(std::size_t start, std::size_t end)>;

    UniformList(std::size_t item_count, Pixels item_height, RenderRangeFn render_range)
        : item_count_(item_count),
          item_height_(Pixels{std::max(1.0f, item_height.value)}),
          render_range_(std::move(render_range)) {
        style_.overflow_y = Overflow::Scroll;
    }

    UniformList(std::shared_ptr<const RowHeights> heights, RenderRangeFn render_range)
        : UniformList(heights->size(), Pixels{1.0f}, std::move(render_range)) {
        heights_ = std::move(heights);
    }

    Style& style() noexcept { return style_; }
    const Style& style() const noexcept { return style_; }

    UniformList&& track_scroll(ScrollHandle handle) && noexcept {
        scroll_handle_ = std::move(handle);
        return std::move(*this);
    }

    UniformList&& reveal(std::size_t index) && noexcept {
        reveal_ = index;
        return std::move(*this);
    }

    UniformList&& overscan(std::size_t rows) && noexcept {
        overscan_ = rows;
        return std::move(*this);
    }

    UniformList&& show_scrollbar(bool show = true) && noexcept {
        show_scrollbar_ = show;
        return std::move(*this);
    }

    UniformList&& scrollbar_gutter(Pixels gutter) && noexcept {
        scrollbar_gutter_ = Pixels{std::max(0.0f, gutter.value)};
        return std::move(*this);
    }

    UniformList&& scrollbar_color(Hsla color) && noexcept {
        scrollbar_color_ = color;
        return std::move(*this);
    }

    LayoutId request_layout(FrameContext& cx) {
        inherited_text_style_ = cx.current_text_style();
        if (style_.text_color) inherited_text_style_.color = *style_.text_color;
        if (style_.font_size) inherited_text_style_.font_size = *style_.font_size;
        if (style_.font_weight) inherited_text_style_.font.weight = *style_.font_weight;
        layout_id_ = cx.layout().request_layout(style_, {});
        return layout_id_;
    }

    void prepaint(Bounds<Pixels> bounds, FrameContext& cx) {
        if (style_.display == Display::None) {
            return;
        }
        const float total_h = offset(item_count_);
        scroll_handle_.update_metrics(bounds.size, Size<Pixels>{bounds.size.width, Pixels{total_h}}, cx.input());

        if (reveal_ && *reveal_ < item_count_) {
            const auto position = scroll_handle_.offset();
            const auto top = offset(*reveal_);
            const auto bottom = offset(*reveal_ + 1);
            const auto min_scroll = std::min(top, bottom - bounds.size.height.value);
            scroll_handle_.set_offset({position.x, Pixels{std::clamp(position.y.value, min_scroll, top)}});
        }
        if (FrameInput* inp = cx.input()) {
            hitbox_id_ = inp->hitboxes.insert(bounds, false, style_.cursor);
            ScrollHandle handle = scroll_handle_;
            inp->scroll_listeners.push_back(ScrollWheelListener{
                hitbox_id_,
                DispatchPhase::Bubble,
                [handle](const ScrollWheelEvent& ev, Window&, App&) mutable {
                    const auto before = handle.offset();
                    handle.scroll_by(ev.delta);
                    if (handle.offset() != before) {
                        ev.stop_propagation();
                    }
                }});
        }

        if (item_count_ == 0 || bounds.size.height.value <= 0.0f || !render_range_) {
            return;
        }

        const float scroll_y = scroll_handle_.offset().y.value;
        const float bottom = scroll_y + bounds.size.height.value;
        const auto raw_first = heights_ ? heights_->first(scroll_y) : static_cast<std::size_t>(std::floor(scroll_y / item_height_.value));
        const auto raw_last = heights_ ? heights_->end(bottom) : static_cast<std::size_t>(std::ceil(bottom / item_height_.value));

        first_visible_ = raw_first > overscan_ ? (raw_first - overscan_) : 0;
        const std::size_t end_visible = std::min(item_count_, raw_last + std::min(item_count_, overscan_));
        if (first_visible_ >= end_visible) {
            return;
        }

        visible_items_ = render_range_(first_visible_, end_visible);
        if (visible_items_.size() > end_visible - first_visible_) visible_items_.resize(end_visible - first_visible_);

        const Pixels row_width = Pixels{std::max(1.0f, bounds.size.width.value)};
        if (cx.input()) cx.input()->hitboxes.push_clip(bounds);
        cx.push_resolved_text_style(inherited_text_style_);
        for (std::size_t i = 0; i < visible_items_.size(); ++i) {
            const std::size_t row_idx = first_visible_ + i;
            const auto row_height = heights_ ? heights_->height(row_idx) : item_height_;
            const float row_y = bounds.origin.y.value + offset(row_idx) - scroll_y;

            cx.layout().push_list_item(layout_id_, row_idx);
            const LayoutId child_id = visible_items_[i].request_layout(cx);
            if (child_id.valid()) {
                cx.layout().compute_layout(
                    child_id,
                    Size<AvailableSpace>{
                        AvailableSpace::definite(row_width),
                        AvailableSpace::definite(row_height)},
                    Point<Pixels>{bounds.origin.x, Pixels{row_y}});
                visible_items_[i].prepaint(cx);
            }
            cx.layout().pop_list_item();
        }
        cx.pop_text_style();
        if (cx.input()) cx.input()->hitboxes.pop_clip();

        if (show_scrollbar_) {
            if (FrameInput* inp = cx.input()) {
                scrollbar_hitbox_ = scroll_detail::register_scrollbar_drag(*inp, bounds, scroll_handle_);
            }
        }
    }

    void paint(Bounds<Pixels> bounds, FrameContext& cx) {
        if (style_.display == Display::None || style_.opacity <= 0.0f) {
            return;
        }
        const float scale = cx.scale_factor();
        const Bounds<ScaledPixels> scaled_bounds = bounds.scale(scale);
        const Corners<ScaledPixels> scaled_radii =
            style_.corner_radii.scale(scale).clamp_radii_for_quad_size(scaled_bounds.size);

        if (style_.background.has_value() || (style_.border_widths.any_positive() && style_.border_color.has_value())) {
            Quad bg;
            bg.bounds = scaled_bounds;
            bg.corner_radii = scaled_radii;
            bg.background = Rgba{0.0f, 0.0f, 0.0f, 0.0f};
            if (style_.background) bg.background = style_.background->opacity(style_.opacity).to_rgba();
            if (style_.border_color) {
                bg.border_color = style_.border_color->opacity(style_.opacity).to_rgba();
                bg.border_widths = style_.border_widths.scale(scale);
            }
            cx.scene().insert_quad(bg);
        }

        cx.scene().push_content_mask(ContentMask{scaled_bounds, scaled_radii});
        for (auto& item : visible_items_) {
            item.paint(cx);
        }

        if (show_scrollbar_) {
            scroll_detail::paint_vertical_scrollbar(bounds, scroll_handle_, scrollbar_hitbox_, scrollbar_color_, cx);
        }
        cx.scene().pop_content_mask();
    }

private:
    float offset(std::size_t index) const noexcept {
        return heights_ ? heights_->offset(index) : static_cast<float>(index) * item_height_.value;
    }

    std::shared_ptr<const RowHeights> heights_;
    std::optional<std::size_t> reveal_;
    std::size_t item_count_ = 0;
    Pixels item_height_ = Pixels{28.0f};
    RenderRangeFn render_range_;
    ScrollHandle scroll_handle_{};
    std::size_t overscan_ = 2;
    bool show_scrollbar_ = true;
    Pixels scrollbar_gutter_ = Pixels{0.0f};
    std::optional<Hsla> scrollbar_color_;
    Style style_{};
    TextStyle inherited_text_style_{};
    LayoutId layout_id_{};
    HitboxId hitbox_id_{};
    HitboxId scrollbar_hitbox_{};
    std::size_t first_visible_ = 0;
    std::vector<AnyElement> visible_items_;
};

inline UniformList uniform_list(
    std::size_t item_count,
    Pixels item_height,
    UniformList::RenderRangeFn render_range) {
    return UniformList{item_count, item_height, std::move(render_range)};
}

inline UniformList virtual_list(std::shared_ptr<const RowHeights> heights, UniformList::RenderRangeFn render_range) {
    return UniformList{std::move(heights), std::move(render_range)};
}

} // namespace cgui
