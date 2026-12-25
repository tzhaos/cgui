export module cgui:hitbox;

import std;

import :geometry;
import :platform;

export namespace cgui {

class App;
class Window;

struct ElementId {
    std::uint64_t hash = 0;

    constexpr ElementId() noexcept = default;
    constexpr explicit ElementId(std::uint64_t h) noexcept : hash(h) {}

    static constexpr ElementId from_string(std::string_view name) noexcept {
        std::uint64_t h = 14695981039346656037ull;
        for (const char c : name) {
            h ^= static_cast<std::uint8_t>(c);
            h *= 1099511628211ull;
        }
        return ElementId{h == 0 ? 1ull : h};
    }

    static constexpr ElementId indexed(std::string_view name, std::uint64_t index) noexcept {
        const auto base = from_string(name).hash;
        return ElementId{base ^ (index * 0x9E3779B97F4A7C15ull)};
    }

    constexpr bool valid() const noexcept { return hash != 0; }
    constexpr bool operator==(const ElementId&) const noexcept = default;
};

struct ElementIdHash {
    std::size_t operator()(const ElementId& id) const noexcept { return static_cast<std::size_t>(id.hash); }
};

struct HitboxId {
    std::uint32_t value = 0;

    constexpr bool valid() const noexcept { return value != 0; }
    constexpr bool operator==(const HitboxId&) const noexcept = default;
};

struct Hitbox {
    HitboxId id{};
    Bounds<Pixels> bounds{};
    bool opaque = false;
    std::optional<CursorStyle> cursor;
    std::int32_t z_order = 0;
};

enum class DispatchPhase : std::uint8_t {
    Capture,
    Bubble,
};

struct HitTestResult {
    std::vector<HitboxId> hit_ids;
    std::optional<CursorStyle> cursor;

    bool contains(HitboxId id) const noexcept {
        for (const auto h : hit_ids) {
            if (h == id) {
                return true;
            }
        }
        return false;
    }
};

class HitboxList {
public:
    void clear() noexcept {
        hitboxes_.clear();
        z_order_.clear();
        layer_stack_.clear();
        clips_.clear();
        has_non_zero_z_ = false;
        suppressed_ = false;
    }

    void set_suppressed(bool suppressed) noexcept { suppressed_ = suppressed; }
    bool is_suppressed() const noexcept { return suppressed_; }

    void push_clip(Bounds<Pixels> bounds) {
        clips_.push_back(clips_.empty() ? bounds : clips_.back().intersect(bounds));
    }

    void pop_clip() { clips_.pop_back(); }

    void push_layer(std::int32_t z_offset) { layer_stack_.push_back(current_layer() + z_offset); }
    void push_absolute_layer(std::int32_t z_layer) { layer_stack_.push_back(z_layer); }

    void pop_layer() noexcept {
        if (!layer_stack_.empty()) {
            layer_stack_.pop_back();
        }
    }

    std::int32_t current_layer() const noexcept {
        return layer_stack_.empty() ? 0 : layer_stack_.back();
    }

    HitboxId insert(Bounds<Pixels> bounds, bool opaque = false, std::optional<CursorStyle> cursor = std::nullopt) {
        if (suppressed_) {
            return {};
        }
        if (!clips_.empty()) bounds = bounds.intersect(clips_.back());
        const HitboxId id{static_cast<std::uint32_t>(hitboxes_.size() + 1)};
        const std::int32_t z = current_layer();
        if (z != 0) {
            has_non_zero_z_ = true;
        }
        z_order_.clear();
        hitboxes_.push_back(Hitbox{id, bounds, opaque, cursor, z});
        return id;
    }

    HitTestResult hit_test(Point<Pixels> point) const {
        HitTestResult result;
        const auto accept = [&](const Hitbox& box) {
            if (!box.bounds.contains(point)) return false;
            result.hit_ids.push_back(box.id);
            if (!result.cursor && box.cursor) result.cursor = box.cursor;
            return box.opaque;
        };
        if (!has_non_zero_z_) {
            for (auto iter = hitboxes_.rbegin(); iter != hitboxes_.rend(); ++iter) {
                if (accept(*iter)) break;
            }
        } else {
            if (z_order_.empty()) {
                z_order_.reserve(hitboxes_.size());
                for (const auto& box : hitboxes_) z_order_.push_back(box.id.value - 1);
                std::ranges::sort(z_order_, [&](auto left, auto right) {
                    const auto first = hitboxes_[left].z_order;
                    const auto second = hitboxes_[right].z_order;
                    return first != second ? first > second : left > right;
                });
            }
            for (const auto index : z_order_) {
                if (accept(hitboxes_[index])) break;
            }
        }
        return result;
    }

    const std::vector<Hitbox>& items() const noexcept { return hitboxes_; }

private:
    std::vector<Hitbox> hitboxes_;
    mutable std::vector<std::uint32_t> z_order_;
    std::vector<Bounds<Pixels>> clips_;
    std::vector<std::int32_t> layer_stack_;
    bool has_non_zero_z_ = false;
    bool suppressed_ = false;
};

struct MouseDownListener {
    HitboxId hitbox{};
    DispatchPhase phase = DispatchPhase::Bubble;
    std::function<void(const MouseDownEvent&, Window&, App&)> handler;
};

struct MouseDownOutListener {
    HitboxId hitbox{};
    std::function<void(const MouseDownEvent&, Window&, App&)> handler;
};

struct MouseUpListener {
    HitboxId hitbox{};
    DispatchPhase phase = DispatchPhase::Bubble;
    std::function<void(const MouseUpEvent&, Window&, App&)> handler;
};

struct MouseMoveListener {
    HitboxId hitbox{};
    DispatchPhase phase = DispatchPhase::Bubble;
    std::function<void(const MouseMoveEvent&, Window&, App&)> handler;
};

struct HoverListener {
    HitboxId hitbox{};
    ElementId element_id{};
    std::function<void(bool, Window&, App&)> handler;
};

struct ScrollWheelListener {
    HitboxId hitbox{};
    DispatchPhase phase = DispatchPhase::Bubble;
    std::function<void(const ScrollWheelEvent&, Window&, App&)> handler;
};

} // namespace cgui
