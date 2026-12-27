export module cgui:element;

import std;

import :geometry;
import :color;
import :arena;
import :app;
import :frame;
import :platform;
import :style;
import :layout;
import :atlas;
import :text;
import :hitbox;
import :focus;
import :scene;

export namespace cgui {

class Window;
class AnyElement;

// Persistent per-ElementId state store across frames (GPUI `Window::with_element_state`).
class ElementStateStore {
public:
    void begin_frame() noexcept { ++generation_; }

    void end_frame() {
        const std::uint64_t gen = generation_;
        std::erase_if(entries_, [gen](const auto& kv) { return kv.second.last_seen_generation != gen; });
    }

    template <typename S>
    S& get_or_create(ElementId id) {
        auto& entry = entries_[id];
        entry.last_seen_generation = generation_;
        if (!entry.payload.has_value() || entry.payload.type() != typeid(S)) {
            entry.payload = S{};
        }
        return *std::any_cast<S>(&entry.payload);
    }

    template <typename S, typename Fn>
    decltype(auto) with_state(ElementId id, Fn&& fn) {
        return std::forward<Fn>(fn)(get_or_create<S>(id));
    }

    bool contains(ElementId id) const noexcept { return entries_.contains(id); }
    std::size_t size() const noexcept { return entries_.size(); }
    void clear() noexcept { entries_.clear(); }

private:
    struct Entry {
        std::uint64_t last_seen_generation = 0;
        std::any payload;
    };

    std::uint64_t generation_ = 0;
    std::unordered_map<ElementId, Entry, ElementIdHash> entries_;
};

struct TypedDragSession {
    ElementId source_element_id{};
    Point<Pixels> start_position{};
    Point<Pixels> current_position{};
    std::type_index payload_type = std::type_index(typeid(void));
    std::any payload;
    std::function<AnyElement(Point<Pixels>, Window&, App&)> build_preview;
};

struct DropTargetEntry {
    HitboxId hitbox{};
    std::type_index payload_type = std::type_index(typeid(void));
    std::function<bool(const std::any&, Point<Pixels>, Window&, App&)> can_drop;
    std::function<void(const std::any&, Point<Pixels>, Window&, App&)> on_drop;
};

struct TooltipEntry {
    HitboxId hitbox{};
    ElementId element_id{};
    Bounds<Pixels> target_bounds{};
    TextStyle inherited_text_style{};
    std::function<AnyElement(Window&, App&)> build;
};

struct FrameInput {
    struct ScrollTarget {
        std::function<void()> refresh;
        std::uint64_t frame = 0;
    };

    std::shared_ptr<ScrollTarget> scroll_target;
    HitboxList hitboxes;
    std::vector<MouseDownListener> mouse_down_listeners;
    std::vector<MouseDownOutListener> mouse_down_out_listeners;
    std::vector<MouseUpListener> mouse_up_listeners;
    std::vector<MouseMoveListener> mouse_move_listeners;
    std::vector<HoverListener> hover_listeners;
    std::vector<ScrollWheelListener> scroll_listeners;
    std::vector<ActionHandlerEntry> action_handlers;
    std::vector<InputHandlerEntry> input_handlers;
    std::vector<TooltipEntry> tooltips;
    std::vector<DropTargetEntry> drop_targets;
    std::unordered_map<FocusHandle, std::vector<std::string>, FocusHandleHash> focus_contexts;
    FocusTree* focus_tree = nullptr;
    Point<Pixels> mouse_position{px(-1e6f), px(-1e6f)};
    bool left_mouse_down = false;
    bool focus_claimed_this_click = false;
    bool click_target_claimed = false;
    ElementId active_element_id{};
    HitboxId pressed_hitbox_id{};
    std::uint32_t pressed_click_count = 1;
    std::function<void(const MouseMoveEvent&, Bounds<Pixels>, Window&, App&)> active_drag_handler;
    Bounds<Pixels> active_drag_bounds{};
    std::optional<CursorStyle> active_drag_cursor;

    // Cross-frame typed Drag & Drop session state:
    std::optional<TypedDragSession> pending_typed_drag;
    std::optional<TypedDragSession> active_typed_drag;

    // Cross-frame Tooltip hover state:
    ElementId active_tooltip_element{};
    std::chrono::steady_clock::time_point tooltip_hover_start{};
    std::chrono::milliseconds tooltip_delay{350};

    bool is_dragging() const noexcept { return static_cast<bool>(active_drag_handler); }
    bool has_active_typed_drag() const noexcept { return active_typed_drag.has_value(); }

    void begin_drag(
        Bounds<Pixels> bounds,
        std::optional<CursorStyle> cursor,
        std::function<void(const MouseMoveEvent&, Bounds<Pixels>, Window&, App&)> handler) {
        active_drag_bounds = bounds;
        active_drag_cursor = cursor;
        active_drag_handler = std::move(handler);
    }

    void end_drag() noexcept {
        active_drag_handler = nullptr;
        active_drag_cursor.reset();
        active_drag_bounds = {};
    }

    void end_typed_drag() noexcept {
        pending_typed_drag.reset();
        active_typed_drag.reset();
    }

    bool can_drop_on(HitboxId hid, Point<Pixels> pos, Window& win, App& app) const {
        if (!active_typed_drag.has_value() || !hid.valid()) {
            return false;
        }
        for (const auto& dt : drop_targets) {
            if (dt.hitbox == hid && dt.payload_type == active_typed_drag->payload_type) {
                if (!dt.can_drop || dt.can_drop(active_typed_drag->payload, pos, win, app)) {
                    return true;
                }
            }
        }
        return false;
    }

    void index_listeners() {
        const auto order = [](auto& listeners) {
            const auto by_hitbox = [](const auto& entry) { return entry.hitbox.value; };
            if (!std::ranges::is_sorted(listeners, {}, by_hitbox)) std::ranges::stable_sort(listeners, {}, by_hitbox);
        };
        order(mouse_down_listeners);
        order(mouse_up_listeners);
        order(mouse_move_listeners);
        order(scroll_listeners);
        order(hover_listeners);
        order(tooltips);
    }

    template <typename Listener>
    static auto for_hitbox(const std::vector<Listener>& entries, HitboxId id) {
        return std::ranges::equal_range(entries, id.value, {}, [](const auto& entry) { return entry.hitbox.value; });
    }

    void clear() {
        if (scroll_target) ++scroll_target->frame;
        hitboxes.clear();
        mouse_down_listeners.clear();
        mouse_down_out_listeners.clear();
        mouse_up_listeners.clear();
        mouse_move_listeners.clear();
        hover_listeners.clear();
        scroll_listeners.clear();
        action_handlers.clear();
        input_handlers.clear();
        tooltips.clear();
        drop_targets.clear();
        focus_contexts.clear();
    }
};

class FrameContext;

template <typename T>
concept ElementLike = requires(T& elem, Bounds<Pixels> bounds, FrameContext& cx) {
    { elem.request_layout(cx) } -> std::same_as<LayoutId>;
    { elem.prepaint(bounds, cx) } -> std::same_as<void>;
    { elem.paint(bounds, cx) } -> std::same_as<void>;
};

} // namespace cgui

namespace cgui::detail {

inline FrameArena*& tls_frame_arena() noexcept {
    static thread_local FrameArena* current = nullptr;
    return current;
}

template <typename T>
struct is_entity_handle : std::false_type {};

template <typename V>
struct is_entity_handle<Entity<V>> : std::true_type {
    using value_type = V;
};

} // namespace cgui::detail

export namespace cgui {

class ScopedFrameArena {
public:
    explicit ScopedFrameArena(FrameArena& arena) noexcept
        : prev_(detail::tls_frame_arena()) {
        detail::tls_frame_arena() = &arena;
    }

    ~ScopedFrameArena() noexcept { detail::tls_frame_arena() = prev_; }

    ScopedFrameArena(const ScopedFrameArena&) = delete;
    ScopedFrameArena& operator=(const ScopedFrameArena&) = delete;

private:
    FrameArena* prev_ = nullptr;
};

inline FrameArena* active_frame_arena() noexcept {
    return detail::tls_frame_arena();
}

class AnyElement {
public:
    AnyElement() noexcept = default;

    ~AnyElement() { reset(); }

    AnyElement(const AnyElement&) = delete;
    AnyElement& operator=(const AnyElement&) = delete;

    AnyElement(AnyElement&& other) noexcept
        : ptr_(std::exchange(other.ptr_, nullptr)),
          vtable_(std::exchange(other.vtable_, nullptr)),
          layout_id_(std::exchange(other.layout_id_, LayoutId{})),
          heap_owned_(std::exchange(other.heap_owned_, false)) {}

    AnyElement& operator=(AnyElement&& other) noexcept {
        if (this != &other) {
            reset();
            ptr_ = std::exchange(other.ptr_, nullptr);
            vtable_ = std::exchange(other.vtable_, nullptr);
            layout_id_ = std::exchange(other.layout_id_, LayoutId{});
            heap_owned_ = std::exchange(other.heap_owned_, false);
        }
        return *this;
    }

    template <typename E>
        requires ElementLike<std::remove_cvref_t<E>> && (!std::same_as<std::remove_cvref_t<E>, AnyElement>)
    static AnyElement make(E&& elem) {
        using T = std::remove_cvref_t<E>;
        AnyElement out;
        out.vtable_ = &vtable_for<T>();
        if (FrameArena* arena = active_frame_arena()) {
            out.ptr_ = arena->emplace<T>(std::forward<E>(elem));
            out.heap_owned_ = false;
        } else {
            out.ptr_ = new T(std::forward<E>(elem));
            out.heap_owned_ = true;
        }
        return out;
    }

    bool valid() const noexcept { return ptr_ != nullptr && vtable_ != nullptr; }
    bool is_arena_backed() const noexcept { return valid() && !heap_owned_; }

    LayoutId request_layout(FrameContext& cx);
    void prepaint(FrameContext& cx);
    void paint(FrameContext& cx);
    void prepare(FrameContext& cx);

    LayoutId layout_id() const noexcept { return layout_id_; }

private:
    struct VTable {
        LayoutId (*request_layout)(void*, FrameContext&);
        void (*prepaint)(void*, Bounds<Pixels>, FrameContext&);
        void (*paint)(void*, Bounds<Pixels>, FrameContext&);
        void (*destroy_heap)(void*) noexcept;
    };

    template <typename T>
    static const VTable& vtable_for() noexcept {
        static constexpr VTable kVTable{
            [](void* p, FrameContext& cx) -> LayoutId { return static_cast<T*>(p)->request_layout(cx); },
            [](void* p, Bounds<Pixels> b, FrameContext& cx) { static_cast<T*>(p)->prepaint(b, cx); },
            [](void* p, Bounds<Pixels> b, FrameContext& cx) { static_cast<T*>(p)->paint(b, cx); },
            [](void* p) noexcept { delete static_cast<T*>(p); },
        };
        return kVTable;
    }

    void reset() noexcept {
        if (heap_owned_ && ptr_ && vtable_) {
            vtable_->destroy_heap(ptr_);
        }
        ptr_ = nullptr;
        vtable_ = nullptr;
        layout_id_ = {};
        heap_owned_ = false;
    }

    void* ptr_ = nullptr;
    const VTable* vtable_ = nullptr;
    LayoutId layout_id_{};
    bool heap_owned_ = false;
};

class FrameContext {
public:
    struct DeferredDrawEntry {
        std::int32_t priority = 0;
        std::uint32_t sequence = 0;
        std::int32_t resolved_z = 0;
        Point<Pixels> anchor_origin{};
        Bounds<Pixels> anchor_bounds{};
        TextStyle inherited_text_style{};
        bool suppress_hitboxes = false;
        bool auto_position_at_origin = false;
        Pixels snap_margin = px(0.0f);
        AnyElement element;
    };

    FrameContext(
        FrameArena& arena,
        LayoutEngine& layout,
        Scene& scene,
        Size<Pixels> viewport_size,
        float scale_factor,
        Pixels rem_size,
        TextureAtlas* atlas,
        TextSystem* text_system,
        FrameInput* input,
        Window& window,
        App& app,
        ElementStateStore& state_store,
        std::chrono::steady_clock::time_point frame_time)
        : arena_(arena),
          layout_(layout),
          scene_(&scene),
          viewport_size_(viewport_size),
          scale_factor_(scale_factor),
          rem_size_(rem_size),
          atlas_(atlas),
          text_system_(text_system),
          input_(input),
          window_(window),
          app_(app),
          state_store_(state_store),
          frame_time_(frame_time) {
        text_style_stack_.push_back(TextStyle{});
    }

    FrameArena& arena() noexcept { return arena_; }
    LayoutEngine& layout() noexcept { return layout_; }
    Scene& scene() noexcept { return *scene_; }

    template <typename Fn>
    [[nodiscard]] bool paint_into(Scene& layer, Fn&& paint) {
        struct RestoreScene {
            Scene*& current;
            Scene* previous;
            ~RestoreScene() { current = previous; }
        } restore{scene_, std::exchange(scene_, &layer)};
        // Replaying commands would skip live reads and lose their subscription on the next paint.
        const auto before = app_.dependencies_.read_count();
        std::forward<Fn>(paint)();
        return before == app_.dependencies_.read_count();
    }
    TextureAtlas* atlas() noexcept { return atlas_; }
    TextSystem* text_system() noexcept { return text_system_; }
    FrameInput* input() noexcept { return input_; }
    Window& window() noexcept { return window_; }
    App& app() noexcept { return app_; }
    ElementStateStore& state_store() noexcept { return state_store_; }

    std::chrono::steady_clock::time_point frame_time() const noexcept { return frame_time_; }
    void request_next_animation_frame() noexcept { needs_animation_frame_ = true; }
    bool needs_animation_frame() const noexcept { return needs_animation_frame_; }
    void request_repaint_after(std::chrono::milliseconds delay) noexcept {
        if (!repaint_delay_ || delay < *repaint_delay_) repaint_delay_ = delay;
    }
    std::optional<std::chrono::milliseconds> repaint_delay() const noexcept { return repaint_delay_; }
    std::optional<std::chrono::milliseconds> render_delay() const noexcept { return render_delay_; }
    bool has_deferred_draws() const noexcept { return deferred_seq_ != 0; }

    template <typename S>
    S& element_state(ElementId id) {
        return state_store().get_or_create<S>(id);
    }

    template <typename S, typename Fn>
    decltype(auto) with_element_state(ElementId id, Fn&& fn) {
        return state_store().with_state<S>(id, std::forward<Fn>(fn));
    }

    const TextStyle& current_text_style() const noexcept { return text_style_stack_.back(); }

    void push_text_style(const Style& style) {
        TextStyle next = text_style_stack_.back();
        if (style.text_color) next.color = *style.text_color;
        if (style.font_size) next.font_size = *style.font_size;
        if (style.font_weight) next.font.weight = *style.font_weight;
        text_style_stack_.push_back(std::move(next));
    }

    void push_resolved_text_style(TextStyle style) { text_style_stack_.push_back(std::move(style)); }

    void pop_text_style() noexcept {
        if (text_style_stack_.size() > 1) {
            text_style_stack_.pop_back();
        }
    }

    void push_paint_text_color(Hsla color) { paint_text_color_stack_.push_back(color); }
    void pop_paint_text_color() noexcept {
        if (!paint_text_color_stack_.empty()) {
            paint_text_color_stack_.pop_back();
        }
    }
    std::optional<Hsla> paint_text_color_override() const noexcept {
        if (paint_text_color_stack_.empty()) {
            return std::nullopt;
        }
        return paint_text_color_stack_.back();
    }

    void invalidate_paint_hit_cache() noexcept { paint_hit_cache_.reset(); }

    bool is_hitbox_hovered(HitboxId id) {
        if (!input_ || !id.valid()) {
            return false;
        }
        if (!paint_hit_cache_.has_value()) {
            paint_hit_cache_ = input_->hitboxes.hit_test(input_->mouse_position);
        }
        return paint_hit_cache_->contains(id);
    }

    void push_group_hover(std::string name, bool hovered) {
        group_hover_stack_.push_back(GroupHoverEntry{std::move(name), hovered});
    }

    void pop_group_hover() noexcept {
        if (!group_hover_stack_.empty()) {
            group_hover_stack_.pop_back();
        }
    }

    bool is_group_hovered(std::string_view name) const noexcept {
        for (auto it = group_hover_stack_.rbegin(); it != group_hover_stack_.rend(); ++it) {
            if (it->name == name) {
                return it->hovered;
            }
        }
        return false;
    }

    Point<Pixels> current_deferred_origin() const noexcept { return current_deferred_origin_; }
    Bounds<Pixels> current_deferred_bounds() const noexcept { return current_deferred_bounds_; }

    void defer_draw(
        std::int32_t priority,
        Bounds<Pixels> anchor_bounds,
        AnyElement element,
        bool suppress_hitboxes = false,
        bool auto_position_at_origin = false,
        Pixels snap_margin = px(0.0f)) {
        if (!element.valid()) {
            return;
        }
        pending_deferred_.push_back(DeferredDrawEntry{
            priority,
            ++deferred_seq_,
            0,
            anchor_bounds.origin,
            anchor_bounds,
            current_text_style(),
            suppress_hitboxes,
            auto_position_at_origin,
            snap_margin,
            std::move(element)});
    }

    void defer_draw(
        std::int32_t priority,
        Point<Pixels> anchor_origin,
        AnyElement element,
        bool suppress_hitboxes = false,
        bool auto_position_at_origin = false,
        Pixels snap_margin = px(0.0f)) {
        defer_draw(
            priority,
            Bounds<Pixels>{anchor_origin, Size<Pixels>{px(0.0f), px(0.0f)}},
            std::move(element),
            suppress_hitboxes,
            auto_position_at_origin,
            snap_margin);
    }

    void prepare_system_overlays() {
        if (!input_) {
            return;
        }

        // 1. Active typed Drag & Drop floating preview ghost (highest priority = 2000).
        if (input_->active_typed_drag.has_value() && input_->active_typed_drag->build_preview) {
            input_->active_tooltip_element = {};
            const Point<Pixels> cursor = input_->active_typed_drag->current_position;
            AnyElement ghost = input_->active_typed_drag->build_preview(cursor, window_, app_);
            if (ghost.valid()) {
                defer_draw(
                    2000,
                    Point<Pixels>{px(cursor.x.value + 12.0f), px(cursor.y.value + 12.0f)},
                    std::move(ghost),
                    /*suppress_hitboxes=*/true,
                    /*auto_position_at_origin=*/true,
                    px(4.0f));
            }
            return;
        }

        // 2. Hovered element `.tooltip(...)` (priority = 1000).
        if (input_->left_mouse_down || input_->is_dragging() || input_->tooltips.empty()) {
            input_->active_tooltip_element = {};
            return;
        }

        const auto hit = input_->hitboxes.hit_test(input_->mouse_position);
        const TooltipEntry* matched = nullptr;
        for (const HitboxId hid : hit.hit_ids) {
            for (const auto& te : input_->tooltips) {
                if (te.hitbox == hid && te.build) {
                    matched = &te;
                    break;
                }
            }
            if (matched) {
                break;
            }
        }

        if (!matched) {
            input_->active_tooltip_element = {};
            return;
        }

        const auto now = frame_time_;
        if (input_->active_tooltip_element != matched->element_id) {
            input_->active_tooltip_element = matched->element_id;
            input_->tooltip_hover_start = now;
        }

        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - input_->tooltip_hover_start);
        if (elapsed >= input_->tooltip_delay) {
            push_resolved_text_style(matched->inherited_text_style);
            AnyElement tip = matched->build(window_, app_);
            if (tip.valid()) {
                const Point<Pixels> tip_origin{
                    px(std::max(matched->target_bounds.left().value, input_->mouse_position.x.value + 8.0f)),
                    px(matched->target_bounds.bottom().value + 6.0f)};
                defer_draw(
                    1000,
                    tip_origin,
                    std::move(tip),
                    /*suppress_hitboxes=*/true,
                    /*auto_position_at_origin=*/true,
                    px(8.0f));
            }
            pop_text_style();
        } else {
            render_delay_ = input_->tooltip_delay - elapsed;
        }
    }

    void flush_and_prepaint_deferred() {
        std::int32_t wave_order = 0;
        while (!pending_deferred_.empty()) {
            std::vector<DeferredDrawEntry> wave = std::move(pending_deferred_);
            pending_deferred_.clear();

            std::sort(wave.begin(), wave.end(), [](const DeferredDrawEntry& a, const DeferredDrawEntry& b) {
                if (a.priority != b.priority) {
                    return a.priority < b.priority;
                }
                return a.sequence < b.sequence;
            });

            for (auto& entry : wave) {
                ++wave_order;
                entry.resolved_z = 100'000 + entry.priority * 128 + wave_order;

                const Point<Pixels> prev_origin = current_deferred_origin_;
                const Bounds<Pixels> prev_bounds = current_deferred_bounds_;
                current_deferred_origin_ = entry.anchor_origin;
                current_deferred_bounds_ = entry.anchor_bounds;
                push_resolved_text_style(entry.inherited_text_style);

                bool prev_suppressed = false;
                if (input_) {
                    prev_suppressed = input_->hitboxes.is_suppressed();
                    if (entry.suppress_hitboxes) {
                        input_->hitboxes.set_suppressed(true);
                    }
                    input_->hitboxes.push_absolute_layer(entry.resolved_z);
                }

                const LayoutId root_id = entry.element.request_layout(*this);
                if (root_id.valid()) {
                    if (entry.auto_position_at_origin) {
                        layout_.compute_layout(
                            root_id,
                            Size<AvailableSpace>{AvailableSpace::max_content(), AvailableSpace::max_content()},
                            entry.anchor_origin);
                        const Bounds<Pixels> b = layout_.layout_bounds(root_id);
                        const float m = entry.snap_margin.value;
                        const float max_x = std::max(m, viewport_size_.width.value - b.size.width.value - m);
                        const float max_y = std::max(m, viewport_size_.height.value - b.size.height.value - m);
                        const Point<Pixels> clamped{
                            px(std::clamp(entry.anchor_origin.x.value, m, max_x)),
                            px(std::clamp(entry.anchor_origin.y.value, m, max_y))};
                        if (std::abs(clamped.x.value - entry.anchor_origin.x.value) > 0.5f ||
                            std::abs(clamped.y.value - entry.anchor_origin.y.value) > 0.5f) {
                            layout_.compute_layout(
                                root_id,
                                Size<AvailableSpace>{AvailableSpace::max_content(), AvailableSpace::max_content()},
                                clamped);
                        }
                    } else {
                        layout_.compute_layout(
                            root_id,
                            Size<AvailableSpace>{
                                AvailableSpace::definite(viewport_size_.width),
                                AvailableSpace::definite(viewport_size_.height)});
                    }
                    entry.element.prepaint(*this);
                }

                if (input_) {
                    input_->hitboxes.pop_layer();
                    input_->hitboxes.set_suppressed(prev_suppressed);
                }
                pop_text_style();
                current_deferred_origin_ = prev_origin;
                current_deferred_bounds_ = prev_bounds;

                if (root_id.valid()) {
                    finalized_deferred_.push_back(std::move(entry));
                }
            }
        }
    }

    void paint_deferred() {
        if (finalized_deferred_.empty()) {
            return;
        }
        std::sort(
            finalized_deferred_.begin(),
            finalized_deferred_.end(),
            [](const DeferredDrawEntry& a, const DeferredDrawEntry& b) { return a.resolved_z < b.resolved_z; });

        for (auto& entry : finalized_deferred_) {
            const Point<Pixels> prev_origin = current_deferred_origin_;
            const Bounds<Pixels> prev_bounds = current_deferred_bounds_;
            current_deferred_origin_ = entry.anchor_origin;
            current_deferred_bounds_ = entry.anchor_bounds;
            push_resolved_text_style(entry.inherited_text_style);
            scene_->push_override_content_mask(ContentMask::infinite());
            scene_->push_absolute_layer(entry.resolved_z);

            entry.element.paint(*this);

            scene_->pop_layer();
            scene_->pop_content_mask();
            pop_text_style();
            current_deferred_origin_ = prev_origin;
            current_deferred_bounds_ = prev_bounds;
        }
        finalized_deferred_.clear();
    }

    Size<Pixels> viewport_size() const noexcept { return viewport_size_; }
    float scale_factor() const noexcept { return scale_factor_; }
    Pixels rem_size() const noexcept { return rem_size_; }

    Bounds<Pixels> layout_bounds(LayoutId id) const noexcept { return layout_.layout_bounds(id); }

private:
    struct GroupHoverEntry {
        std::string name;
        bool hovered = false;
    };

    FrameArena& arena_;
    LayoutEngine& layout_;
    Scene* scene_;
    Size<Pixels> viewport_size_{};
    float scale_factor_ = 1.0f;
    Pixels rem_size_ = px(16.0f);
    TextureAtlas* atlas_ = nullptr;
    TextSystem* text_system_ = nullptr;
    FrameInput* input_ = nullptr;
    Window& window_;
    App& app_;
    ElementStateStore& state_store_;
    std::chrono::steady_clock::time_point frame_time_{};
    bool needs_animation_frame_ = false;
    std::optional<std::chrono::milliseconds> repaint_delay_;
    std::optional<std::chrono::milliseconds> render_delay_;
    std::vector<TextStyle> text_style_stack_;
    std::vector<Hsla> paint_text_color_stack_;
    std::vector<GroupHoverEntry> group_hover_stack_;
    std::optional<HitTestResult> paint_hit_cache_;
    Point<Pixels> current_deferred_origin_{};
    Bounds<Pixels> current_deferred_bounds_{};
    std::uint32_t deferred_seq_ = 0;
    std::vector<DeferredDrawEntry> pending_deferred_;
    std::vector<DeferredDrawEntry> finalized_deferred_;
};

inline LayoutId AnyElement::request_layout(FrameContext& cx) {
    if (!valid()) {
        return {};
    }
    layout_id_ = vtable_->request_layout(ptr_, cx);
    return layout_id_;
}

inline void AnyElement::prepaint(FrameContext& cx) {
    if (!valid() || !layout_id_.valid()) {
        return;
    }
    vtable_->prepaint(ptr_, cx.layout_bounds(layout_id_), cx);
}

inline void AnyElement::paint(FrameContext& cx) {
    if (!valid() || !layout_id_.valid()) {
        return;
    }
    vtable_->paint(ptr_, cx.layout_bounds(layout_id_), cx);
}

inline void AnyElement::prepare(FrameContext& cx) {
    const LayoutId root_id = request_layout(cx);
    if (!root_id.valid()) {
        return;
    }
    cx.layout().compute_layout(
        root_id,
        Size<AvailableSpace>{
            AvailableSpace::definite(cx.viewport_size().width),
            AvailableSpace::definite(cx.viewport_size().height)});
    prepaint(cx);
    cx.prepare_system_overlays();
    cx.flush_and_prepaint_deferred();
}

class RenderOnce {};

template <typename C>
concept RenderOnceComponent = requires(std::remove_cvref_t<C>&& comp, Window& window, App& app) {
    std::move(comp).render_once(window, app);
};

template <typename T>
concept RenderableEntity =
    detail::is_entity_handle<std::remove_cvref_t<T>>::value &&
    requires(
        typename detail::is_entity_handle<std::remove_cvref_t<T>>::value_type& view,
        Window& window,
        Context<typename detail::is_entity_handle<std::remove_cvref_t<T>>::value_type>& cx) {
        view.render(window, cx);
    };

template <typename T>
concept IntoElement =
    std::same_as<std::remove_cvref_t<T>, AnyElement> ||
    ElementLike<std::remove_cvref_t<T>> ||
    RenderOnceComponent<T> ||
    RenderableEntity<T> ||
    requires(T&& v) {
        { std::forward<T>(v).into_any_element() } -> std::same_as<AnyElement>;
    };

template <IntoElement T>
AnyElement into_any_element(T&& value);

template <typename C>
class RenderOnceElement {
public:
    explicit RenderOnceElement(C component) : component_(std::move(component)) {}

    LayoutId request_layout(FrameContext& cx) {
        if (!component_.has_value()) {
            return {};
        }
        C comp = std::move(*component_);
        component_.reset();
        rendered_ = into_any_element(std::move(comp).render_once(cx.window(), cx.app()));
        return rendered_.request_layout(cx);
    }

    void prepaint(Bounds<Pixels>, FrameContext& cx) { rendered_.prepaint(cx); }
    void paint(Bounds<Pixels>, FrameContext& cx) { rendered_.paint(cx); }

private:
    std::optional<C> component_;
    AnyElement rendered_;
};

template <typename V>
class EntityElement {
public:
    explicit EntityElement(Entity<V> entity) noexcept : entity_(std::move(entity)) {}

    LayoutId request_layout(FrameContext& cx) {
        if (!entity_.valid()) {
            return {};
        }
        rendered_ = entity_.update(cx.app(), [&](V& view, Context<V>& vcx) -> AnyElement {
            return into_any_element(view.render(cx.window(), vcx));
        });
        return rendered_.request_layout(cx);
    }

    void prepaint(Bounds<Pixels>, FrameContext& cx) { rendered_.prepaint(cx); }
    void paint(Bounds<Pixels>, FrameContext& cx) { rendered_.paint(cx); }

private:
    Entity<V> entity_;
    AnyElement rendered_;
};

template <IntoElement T>
AnyElement into_any_element(T&& value) {
    using Raw = std::remove_cvref_t<T>;
    if constexpr (std::same_as<Raw, AnyElement>) {
        return std::forward<T>(value);
    } else if constexpr (requires { std::forward<T>(value).into_any_element(); }) {
        return std::forward<T>(value).into_any_element();
    } else if constexpr (RenderOnceComponent<Raw>) {
        return AnyElement::make(RenderOnceElement<Raw>{std::forward<T>(value)});
    } else if constexpr (RenderableEntity<Raw>) {
        using V = typename detail::is_entity_handle<Raw>::value_type;
        return AnyElement::make(EntityElement<V>{std::forward<T>(value)});
    } else {
        return AnyElement::make(std::forward<T>(value));
    }
}

} // namespace cgui
