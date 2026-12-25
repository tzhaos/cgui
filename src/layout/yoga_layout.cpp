module;

#include <yoga/Yoga.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

module cgui;

namespace cgui {

namespace {

YGDisplay to_yg_display(Display d) noexcept {
    return d == Display::None ? YGDisplayNone : YGDisplayFlex;
}

YGPositionType to_yg_position(Position p) noexcept {
    return p == Position::Absolute ? YGPositionTypeAbsolute : YGPositionTypeRelative;
}

YGFlexDirection to_yg_direction(FlexDirection d) noexcept {
    switch (d) {
        case FlexDirection::Row: return YGFlexDirectionRow;
        case FlexDirection::Column: return YGFlexDirectionColumn;
        case FlexDirection::RowReverse: return YGFlexDirectionRowReverse;
        case FlexDirection::ColumnReverse: return YGFlexDirectionColumnReverse;
    }
    return YGFlexDirectionRow;
}

YGWrap to_yg_wrap(FlexWrap w) noexcept {
    switch (w) {
        case FlexWrap::NoWrap: return YGWrapNoWrap;
        case FlexWrap::Wrap: return YGWrapWrap;
        case FlexWrap::WrapReverse: return YGWrapWrapReverse;
    }
    return YGWrapNoWrap;
}

YGAlign to_yg_align(AlignItems a) noexcept {
    switch (a) {
        case AlignItems::Auto: return YGAlignAuto;
        case AlignItems::FlexStart: return YGAlignFlexStart;
        case AlignItems::Center: return YGAlignCenter;
        case AlignItems::FlexEnd: return YGAlignFlexEnd;
        case AlignItems::Stretch: return YGAlignStretch;
        case AlignItems::Baseline: return YGAlignBaseline;
    }
    return YGAlignStretch;
}

YGAlign to_yg_align_self(AlignSelf a) noexcept {
    switch (a) {
        case AlignSelf::Auto: return YGAlignAuto;
        case AlignSelf::FlexStart: return YGAlignFlexStart;
        case AlignSelf::Center: return YGAlignCenter;
        case AlignSelf::FlexEnd: return YGAlignFlexEnd;
        case AlignSelf::Stretch: return YGAlignStretch;
        case AlignSelf::Baseline: return YGAlignBaseline;
    }
    return YGAlignAuto;
}

YGJustify to_yg_justify(JustifyContent j) noexcept {
    switch (j) {
        case JustifyContent::FlexStart: return YGJustifyFlexStart;
        case JustifyContent::Center: return YGJustifyCenter;
        case JustifyContent::FlexEnd: return YGJustifyFlexEnd;
        case JustifyContent::SpaceBetween: return YGJustifySpaceBetween;
        case JustifyContent::SpaceAround: return YGJustifySpaceAround;
        case JustifyContent::SpaceEvenly: return YGJustifySpaceEvenly;
    }
    return YGJustifyFlexStart;
}

YGOverflow to_yg_overflow(Overflow ox, Overflow oy) noexcept {
    if (ox == Overflow::Scroll || oy == Overflow::Scroll) {
        return YGOverflowScroll;
    }
    if (ox == Overflow::Hidden || oy == Overflow::Hidden) {
        return YGOverflowHidden;
    }
    return YGOverflowVisible;
}

AvailableSpace from_yg_measure(float value, YGMeasureMode mode) noexcept {
    switch (mode) {
        case YGMeasureModeExactly:
        case YGMeasureModeAtMost:
            return std::isnan(value) ? AvailableSpace::max_content() : AvailableSpace::definite(px(value));
        case YGMeasureModeUndefined:
        default:
            return AvailableSpace::max_content();
    }
}

void apply_length_width(YGNodeRef node, Length len, Pixels rem_size) noexcept {
    switch (len.unit) {
        case LengthUnit::Auto: YGNodeStyleSetWidthAuto(node); break;
        case LengthUnit::Px: YGNodeStyleSetWidth(node, len.value); break;
        case LengthUnit::Rem: YGNodeStyleSetWidth(node, len.value * rem_size.value); break;
        case LengthUnit::Percent: YGNodeStyleSetWidthPercent(node, len.value); break;
    }
}

void apply_length_height(YGNodeRef node, Length len, Pixels rem_size) noexcept {
    switch (len.unit) {
        case LengthUnit::Auto: YGNodeStyleSetHeightAuto(node); break;
        case LengthUnit::Px: YGNodeStyleSetHeight(node, len.value); break;
        case LengthUnit::Rem: YGNodeStyleSetHeight(node, len.value * rem_size.value); break;
        case LengthUnit::Percent: YGNodeStyleSetHeightPercent(node, len.value); break;
    }
}

void apply_length_min_width(YGNodeRef node, Length len, Pixels rem_size) noexcept {
    switch (len.unit) {
        case LengthUnit::Auto: break;
        case LengthUnit::Px: YGNodeStyleSetMinWidth(node, len.value); break;
        case LengthUnit::Rem: YGNodeStyleSetMinWidth(node, len.value * rem_size.value); break;
        case LengthUnit::Percent: YGNodeStyleSetMinWidthPercent(node, len.value); break;
    }
}

void apply_length_min_height(YGNodeRef node, Length len, Pixels rem_size) noexcept {
    switch (len.unit) {
        case LengthUnit::Auto: break;
        case LengthUnit::Px: YGNodeStyleSetMinHeight(node, len.value); break;
        case LengthUnit::Rem: YGNodeStyleSetMinHeight(node, len.value * rem_size.value); break;
        case LengthUnit::Percent: YGNodeStyleSetMinHeightPercent(node, len.value); break;
    }
}

void apply_length_max_width(YGNodeRef node, Length len, Pixels rem_size) noexcept {
    switch (len.unit) {
        case LengthUnit::Auto: break;
        case LengthUnit::Px: YGNodeStyleSetMaxWidth(node, len.value); break;
        case LengthUnit::Rem: YGNodeStyleSetMaxWidth(node, len.value * rem_size.value); break;
        case LengthUnit::Percent: YGNodeStyleSetMaxWidthPercent(node, len.value); break;
    }
}

void apply_length_max_height(YGNodeRef node, Length len, Pixels rem_size) noexcept {
    switch (len.unit) {
        case LengthUnit::Auto: break;
        case LengthUnit::Px: YGNodeStyleSetMaxHeight(node, len.value); break;
        case LengthUnit::Rem: YGNodeStyleSetMaxHeight(node, len.value * rem_size.value); break;
        case LengthUnit::Percent: YGNodeStyleSetMaxHeightPercent(node, len.value); break;
    }
}

void apply_edge_margin(YGNodeRef node, YGEdge edge, Length len, Pixels rem_size) noexcept {
    switch (len.unit) {
        case LengthUnit::Auto: YGNodeStyleSetMarginAuto(node, edge); break;
        case LengthUnit::Px: YGNodeStyleSetMargin(node, edge, len.value); break;
        case LengthUnit::Rem: YGNodeStyleSetMargin(node, edge, len.value * rem_size.value); break;
        case LengthUnit::Percent: YGNodeStyleSetMarginPercent(node, edge, len.value); break;
    }
}

void apply_edge_padding(YGNodeRef node, YGEdge edge, Length len, Pixels rem_size) noexcept {
    switch (len.unit) {
        case LengthUnit::Auto: break;
        case LengthUnit::Px: YGNodeStyleSetPadding(node, edge, len.value); break;
        case LengthUnit::Rem: YGNodeStyleSetPadding(node, edge, len.value * rem_size.value); break;
        case LengthUnit::Percent: YGNodeStyleSetPaddingPercent(node, edge, len.value); break;
    }
}

void apply_edge_position(YGNodeRef node, YGEdge edge, Length len, Pixels rem_size) noexcept {
    switch (len.unit) {
        case LengthUnit::Auto: break;
        case LengthUnit::Px: YGNodeStyleSetPosition(node, edge, len.value); break;
        case LengthUnit::Rem: YGNodeStyleSetPosition(node, edge, len.value * rem_size.value); break;
        case LengthUnit::Percent: YGNodeStyleSetPositionPercent(node, edge, len.value); break;
    }
}

void apply_gap(YGNodeRef node, YGGutter gutter, Length len, Pixels rem_size) noexcept {
    switch (len.unit) {
        case LengthUnit::Auto: break;
        case LengthUnit::Px: YGNodeStyleSetGap(node, gutter, len.value); break;
        case LengthUnit::Rem: YGNodeStyleSetGap(node, gutter, len.value * rem_size.value); break;
        case LengthUnit::Percent: YGNodeStyleSetGapPercent(node, gutter, len.value); break;
    }
}

auto layout_key(const Style& style, Pixels rem, float scale) {
    return std::tuple{
        style.display, style.position, style.flex_direction, style.flex_wrap, style.align_items, style.align_self,
        style.justify_content, style.overflow_x, style.overflow_y, style.flex_grow, style.flex_shrink, style.flex_basis,
        style.width, style.height, style.min_width, style.min_height, style.max_width, style.max_height,
        style.gap_row, style.gap_column, style.inset, style.margin, style.padding, style.border_widths, rem, scale};
}

} // namespace

struct LayoutEngine::Impl {
    struct TextKey {
        struct Measurement {
            Size<AvailableSpace> constraint;
            Size<Pixels> size;
        };

        std::string text;
        TextStyle style;
        bool wrap;
        std::vector<TextHighlightRun> highlights;
        std::array<Measurement, 4> measurements{};
        std::size_t measured = 0;

        explicit TextKey(const TextMeasureInput& input)
            : text(input.text), style(input.style), wrap(input.wrap),
              highlights(input.highlights.begin(), input.highlights.end()) {}

        void record(Size<AvailableSpace> space, Size<Pixels> size) {
            if (measured > measurements.size()) return;
            for (std::size_t index = 0; index < measured; ++index) {
                if (measurements[index].constraint == space) return;
            }
            if (measured < measurements.size()) measurements[measured] = {space, size};
            ++measured;
        }

        bool same_size(const MeasureFn& measure) const {
            if (measured == 0 || measured > measurements.size()) return false;
            for (std::size_t index = 0; index < measured; ++index) {
                const auto& previous = measurements[index];
                if (measure(previous.constraint) != previous.size) return false;
            }
            return true;
        }

        bool matches(const TextMeasureInput& input) const {
            return text == input.text && wrap == input.wrap && style.font == input.style.font &&
                   style.font_size == input.style.font_size && style.line_height_ratio == input.style.line_height_ratio &&
                   style.ellipsis == input.style.ellipsis && std::ranges::equal(highlights, input.highlights);
        }
    };

    struct NodeRecord {
        YGNodeRef yg = nullptr;
        decltype(layout_key(Style{}, Pixels{}, 1.0f)) key{};
        std::unique_ptr<TextKey> text;
        MeasureFn measure;
        bool active = false;
        bool measured = false;
        bool changed = true;
        std::vector<std::uint32_t> children;
        std::optional<Size<AvailableSpace>> computed;
        std::uint32_t layout_root = 0;
        Point<Pixels> root_origin{};
        Bounds<Pixels> relative_bounds{};

        ~NodeRecord() { if (yg) YGNodeFree(yg); }
    };

    struct Sequence {
        std::vector<std::uint32_t> indices;
        std::size_t cursor = 0;
    };

    struct ListItem {
        LayoutId list;
        std::size_t row = 0;
        bool operator==(const ListItem&) const noexcept = default;
    };

    struct ListItemHash {
        std::size_t operator()(ListItem item) const noexcept {
            return item.row ^ (static_cast<std::size_t>(item.list.value) * 0x9E3779B97F4A7C15ull);
        }
    };

    YGConfigRef config = YGConfigNew();
    Pixels rem_size = px(16.0f);
    float scale_factor = 1.0f;
    std::deque<NodeRecord> nodes;
    std::vector<std::uint32_t> available_nodes;
    Sequence main_tree;
    std::unordered_map<ListItem, Sequence, ListItemHash> rows;
    std::vector<Sequence*> scopes;
    LayoutStats stats{};

    Impl() {
        YGConfigSetPointScaleFactor(config, 1.0f);
    }

    ~Impl() {
        nodes.clear();
        if (config) {
            YGConfigFree(config);
            config = nullptr;
        }
    }

    void rewind(Sequence& sequence) {
        for (std::size_t offset = 0; offset < sequence.indices.size(); ++offset) {
            const auto index = sequence.indices[offset];
            auto& node = nodes[index];
            node.active = false;
            node.measure = {};
            if (offset >= sequence.cursor) {
                YGNodeFree(node.yg);
                node.yg = nullptr;
                node.text.reset();
                node.children.clear();
                node.computed.reset();
                node.relative_bounds = {};
                available_nodes.push_back(index);
            }
        }
        sequence.indices.resize(sequence.cursor);
        sequence.cursor = 0;
    }

    void begin_frame() {
        scopes.clear();
        rewind(main_tree);
        for (auto iter = rows.begin(); iter != rows.end();) {
            rewind(iter->second);
            if (iter->second.indices.empty()) iter = rows.erase(iter);
            else ++iter;
        }
        stats = {};
    }

    std::uint32_t next_index() {
        auto& sequence = scopes.empty() ? main_tree : *scopes.back();
        if (sequence.cursor == sequence.indices.size()) {
            if (available_nodes.empty()) {
                sequence.indices.push_back(static_cast<std::uint32_t>(nodes.size()));
                nodes.emplace_back();
            } else {
                sequence.indices.push_back(available_nodes.back());
                available_nodes.pop_back();
            }
        }
        return sequence.indices[sequence.cursor++];
    }

    bool active(LayoutId id) const noexcept {
        return id.valid() && id.value <= nodes.size() && nodes[id.value - 1].active;
    }

    static void detach(YGNodeRef node) {
        if (auto* parent = YGNodeGetOwner(node)) YGNodeRemoveChild(parent, node);
    }

    LayoutId request(const Style& style, std::span<const LayoutId> children, MeasureFn measure,
                     std::optional<TextMeasureInput> text) {
        const auto slot = next_index();
        auto& node = nodes[slot];
        const auto key = layout_key(style, rem_size, scale_factor);
        const bool measured = static_cast<bool>(measure);
        const bool reset = !node.yg || node.key != key || node.measured != measured;
        if (reset) {
            if (node.yg) {
                detach(node.yg);
                YGNodeRemoveAllChildren(node.yg);
                YGNodeReset(node.yg);
                node.children.clear();
            } else {
                node.yg = YGNodeNewWithConfig(config);
            }
            node.key = key;
            node.measured = measured;
            node.text.reset();
            apply_style(node.yg, style);
            if (measured) {
                YGNodeSetContext(node.yg, &node);
                YGNodeSetMeasureFunc(node.yg, &yoga_measure_trampoline);
            }
        }
        node.changed = reset;
        if (measured) {
            node.measure = std::move(measure);
            if (!text || !node.text || !node.text->matches(*text)) {
                if (text && node.text && node.text->same_size(node.measure)) {
                    node.text->text = text->text;
                    node.text->style = text->style;
                    node.text->wrap = text->wrap;
                    node.text->highlights.assign(text->highlights.begin(), text->highlights.end());
                    ++stats.same_size_text;
                } else {
                    if (!reset) YGNodeMarkDirty(node.yg);
                    node.text = text ? std::make_unique<TextKey>(*text) : nullptr;
                    node.changed = true;
                }
            }
        }
        const bool same_children = YGNodeGetChildCount(node.yg) == children.size() &&
            std::ranges::equal(node.children, children, [](std::uint32_t index, LayoutId child) {
                return index + 1 == child.value;
            });
        if (!same_children) {
            YGNodeRemoveAllChildren(node.yg);
            node.children.clear();
            node.children.reserve(children.size());
            for (const auto child : children) {
                if (!active(child)) continue;
                auto& nested = nodes[child.value - 1];
                detach(nested.yg);
                YGNodeInsertChild(node.yg, nested.yg, node.children.size());
                node.children.push_back(child.value - 1);
            }
            node.changed = true;
        }
        for (const auto index : node.children) {
            auto& nested = nodes[index];
            nested.computed.reset();
            node.changed |= nested.changed;
        }
        if (node.changed) node.computed.reset();
        else ++stats.reused;
        ++stats.requested;
        node.active = true;
        return LayoutId{slot + 1};
    }

    static YGSize yoga_measure_trampoline(
        YGNodeConstRef node,
        float width,
        YGMeasureMode width_mode,
        float height,
        YGMeasureMode height_mode) {
        auto& record = *static_cast<NodeRecord*>(YGNodeGetContext(node));
        const Size<AvailableSpace> space{from_yg_measure(width, width_mode), from_yg_measure(height, height_mode)};
        const auto measured = record.measure(space);
        if (record.text) record.text->record(space, measured);
        return YGSize{measured.width.value, measured.height.value};
    }

    void apply_style(YGNodeRef node, const Style& s) const noexcept {
        YGNodeStyleSetDisplay(node, to_yg_display(s.display));
        YGNodeStyleSetPositionType(node, to_yg_position(s.position));
        YGNodeStyleSetFlexDirection(node, to_yg_direction(s.flex_direction));
        YGNodeStyleSetFlexWrap(node, to_yg_wrap(s.flex_wrap));
        YGNodeStyleSetAlignItems(node, to_yg_align(s.align_items));
        YGNodeStyleSetAlignSelf(node, to_yg_align_self(s.align_self));
        YGNodeStyleSetJustifyContent(node, to_yg_justify(s.justify_content));
        YGNodeStyleSetOverflow(node, to_yg_overflow(s.overflow_x, s.overflow_y));

        YGNodeStyleSetFlexGrow(node, s.flex_grow);
        YGNodeStyleSetFlexShrink(node, s.flex_shrink);
        switch (s.flex_basis.unit) {
            case LengthUnit::Auto: YGNodeStyleSetFlexBasisAuto(node); break;
            case LengthUnit::Px: YGNodeStyleSetFlexBasis(node, s.flex_basis.value); break;
            case LengthUnit::Rem: YGNodeStyleSetFlexBasis(node, s.flex_basis.value * rem_size.value); break;
            case LengthUnit::Percent: YGNodeStyleSetFlexBasisPercent(node, s.flex_basis.value); break;
        }

        apply_length_width(node, s.width, rem_size);
        apply_length_height(node, s.height, rem_size);
        apply_length_min_width(node, s.min_width, rem_size);
        apply_length_min_height(node, s.min_height, rem_size);
        apply_length_max_width(node, s.max_width, rem_size);
        apply_length_max_height(node, s.max_height, rem_size);

        apply_gap(node, YGGutterRow, s.gap_row, rem_size);
        apply_gap(node, YGGutterColumn, s.gap_column, rem_size);

        apply_edge_position(node, YGEdgeTop, s.inset.top, rem_size);
        apply_edge_position(node, YGEdgeRight, s.inset.right, rem_size);
        apply_edge_position(node, YGEdgeBottom, s.inset.bottom, rem_size);
        apply_edge_position(node, YGEdgeLeft, s.inset.left, rem_size);

        apply_edge_margin(node, YGEdgeTop, s.margin.top, rem_size);
        apply_edge_margin(node, YGEdgeRight, s.margin.right, rem_size);
        apply_edge_margin(node, YGEdgeBottom, s.margin.bottom, rem_size);
        apply_edge_margin(node, YGEdgeLeft, s.margin.left, rem_size);

        apply_edge_padding(node, YGEdgeTop, s.padding.top, rem_size);
        apply_edge_padding(node, YGEdgeRight, s.padding.right, rem_size);
        apply_edge_padding(node, YGEdgeBottom, s.padding.bottom, rem_size);
        apply_edge_padding(node, YGEdgeLeft, s.padding.left, rem_size);

        if (s.border_widths.top.value > 0.0f) YGNodeStyleSetBorder(node, YGEdgeTop, s.border_widths.top.value);
        if (s.border_widths.right.value > 0.0f) YGNodeStyleSetBorder(node, YGEdgeRight, s.border_widths.right.value);
        if (s.border_widths.bottom.value > 0.0f) YGNodeStyleSetBorder(node, YGEdgeBottom, s.border_widths.bottom.value);
        if (s.border_widths.left.value > 0.0f) YGNodeStyleSetBorder(node, YGEdgeLeft, s.border_widths.left.value);
    }

    void collect_bounds(std::uint32_t idx, std::uint32_t root, Point<Pixels> parent_origin = {}) noexcept {
        auto& rec = nodes[idx];
        const float l = YGNodeLayoutGetLeft(rec.yg);
        const float t = YGNodeLayoutGetTop(rec.yg);
        const float w = YGNodeLayoutGetWidth(rec.yg);
        const float h = YGNodeLayoutGetHeight(rec.yg);
        const Point<Pixels> origin{parent_origin.x + px(l), parent_origin.y + px(t)};
        rec.layout_root = root;
        rec.relative_bounds = Bounds<Pixels>{origin, Size<Pixels>{px(w), px(h)}};
        for (const std::uint32_t child_idx : rec.children) {
            collect_bounds(child_idx, root, origin);
        }
    }
};

LayoutEngine::LayoutEngine() : impl_(std::make_unique<Impl>()) {}
LayoutEngine::~LayoutEngine() = default;
LayoutEngine::LayoutEngine(LayoutEngine&&) noexcept = default;
LayoutEngine& LayoutEngine::operator=(LayoutEngine&&) noexcept = default;

void LayoutEngine::clear() {
    impl_->begin_frame();
}

void LayoutEngine::set_rem_size(Pixels rem_size) noexcept {
    impl_->rem_size = rem_size;
}

void LayoutEngine::set_scale_factor(float scale_factor) noexcept {
    if (impl_->scale_factor == scale_factor) return;
    impl_->scale_factor = scale_factor;
    YGConfigSetPointScaleFactor(impl_->config, scale_factor);
}

LayoutId LayoutEngine::request_layout(const Style& style, std::span<const LayoutId> children) {
    return impl_->request(style, children, {}, std::nullopt);
}

LayoutId LayoutEngine::request_measured_layout(
    const Style& style, MeasureFn measure, std::optional<TextMeasureInput> text) {
    return impl_->request(style, {}, std::move(measure), text);
}

LayoutStats LayoutEngine::stats() const noexcept { return impl_->stats; }

void LayoutEngine::push_list_item(LayoutId list, std::size_t index) {
    impl_->scopes.push_back(&impl_->rows[{list, index}]);
}

void LayoutEngine::pop_list_item() { impl_->scopes.pop_back(); }

void LayoutEngine::compute_layout(LayoutId root, Size<AvailableSpace> available, Point<Pixels> root_origin) {
    if (!impl_->active(root)) return;
    const std::uint32_t root_idx = root.value - 1;
    auto& node = impl_->nodes[root_idx];
    node.root_origin = root_origin;
    if (node.computed == available) {
        ++impl_->stats.reused_roots;
        return;
    }
    Impl::detach(node.yg);
    ++impl_->stats.computed_roots;
    const float avail_w =
        available.width.kind == AvailableSpaceKind::Definite ? available.width.value.value : YGUndefined;
    const float avail_h =
        available.height.kind == AvailableSpaceKind::Definite ? available.height.value.value : YGUndefined;

    YGNodeRef root_yg = node.yg;
    if (!std::isnan(avail_w) && !std::isnan(avail_h) &&
        YGNodeStyleGetPositionType(root_yg) == YGPositionTypeAbsolute) {
        YGNodeRef vp_node = YGNodeNewWithConfig(impl_->config);
        YGNodeStyleSetWidth(vp_node, avail_w);
        YGNodeStyleSetHeight(vp_node, avail_h);
        YGNodeInsertChild(vp_node, root_yg, 0);
        YGNodeCalculateLayout(vp_node, avail_w, avail_h, YGDirectionLTR);
        impl_->collect_bounds(root_idx, root_idx);
        node.computed = available;
        YGNodeRemoveChild(vp_node, root_yg);
        YGNodeFree(vp_node);
        return;
    }

    const YGValue rw = YGNodeStyleGetWidth(root_yg);
    const YGValue rh = YGNodeStyleGetHeight(root_yg);
    if (!std::isnan(avail_w) && rw.unit == YGUnitPercent) {
        YGNodeStyleSetWidth(root_yg, avail_w * (rw.value * 0.01f));
    }
    if (!std::isnan(avail_h) && rh.unit == YGUnitPercent) {
        YGNodeStyleSetHeight(root_yg, avail_h * (rh.value * 0.01f));
    }
    YGNodeCalculateLayout(root_yg, avail_w, avail_h, YGDirectionLTR);
    if (!std::isnan(avail_w) && rw.unit == YGUnitPercent) {
        YGNodeStyleSetWidthPercent(root_yg, rw.value);
    }
    if (!std::isnan(avail_h) && rh.unit == YGUnitPercent) {
        YGNodeStyleSetHeightPercent(root_yg, rh.value);
    }
    impl_->collect_bounds(root_idx, root_idx);
    node.computed = available;
}

Bounds<Pixels> LayoutEngine::layout_bounds(LayoutId id) const noexcept {
    if (!impl_->active(id)) {
        return {};
    }
    const auto& node = impl_->nodes[id.value - 1];
    auto bounds = node.relative_bounds;
    bounds.origin += impl_->nodes[node.layout_root].root_origin;
    return bounds;
}

} // namespace cgui
