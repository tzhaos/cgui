export module cgui:animation;

import std;

import :geometry;
import :color;
import :layout;
import :hitbox;
import :element;

export namespace cgui {

namespace easing {

inline float linear(float t) noexcept {
    return std::clamp(t, 0.0f, 1.0f);
}

inline float ease_in_out(float t) noexcept {
    t = std::clamp(t, 0.0f, 1.0f);
    return t < 0.5f ? (2.0f * t * t) : (1.0f - std::pow(-2.0f * t + 2.0f, 2.0f) * 0.5f);
}

inline float ease_out_cubic(float t) noexcept {
    t = std::clamp(t, 0.0f, 1.0f);
    const float u = 1.0f - t;
    return 1.0f - u * u * u;
}

inline float ease_in_cubic(float t) noexcept {
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * t;
}

inline float ease_out_quart(float t) noexcept {
    t = std::clamp(t, 0.0f, 1.0f);
    const float u = 1.0f - t;
    return 1.0f - u * u * u * u;
}

inline float ease_out_expo(float t) noexcept {
    t = std::clamp(t, 0.0f, 1.0f);
    return t >= 1.0f ? 1.0f : (1.0f - std::pow(2.0f, -10.0f * t));
}

inline float ease_in_out_cubic(float t) noexcept {
    t = std::clamp(t, 0.0f, 1.0f);
    if (t < 0.5f) {
        return 4.0f * t * t * t;
    }
    const float u = -2.0f * t + 2.0f;
    return 1.0f - (u * u * u) * 0.5f;
}

inline std::function<float(float)> pulsating_between(float lo, float hi) {
    return [lo, hi](float t) noexcept -> float {
        const float wave = 0.5f * (1.0f - std::cos(2.0f * std::numbers::pi_v<float> * t));
        return lo + (hi - lo) * wave;
    };
}

} // namespace easing

using easing::ease_in_cubic;
using easing::ease_in_out;
using easing::ease_in_out_cubic;
using easing::ease_out_cubic;
using easing::ease_out_expo;
using easing::ease_out_quart;
using easing::linear;
using easing::pulsating_between;

struct Animation {
    std::chrono::milliseconds duration{240};
    bool oneshot = true;
    std::function<float(float)> easing_fn = easing::linear;

    Animation() = default;
    explicit Animation(std::chrono::milliseconds dur) : duration(dur) {}

    static Animation new_(std::chrono::milliseconds dur) { return Animation{dur}; }

    Animation repeat() const {
        Animation copy = *this;
        copy.oneshot = false;
        return copy;
    }

    Animation with_easing(std::function<float(float)> fn) const {
        Animation copy = *this;
        copy.easing_fn = std::move(fn);
        return copy;
    }
};

namespace detail {

struct AnimationClockState {
    bool initialized = false;
    std::chrono::steady_clock::time_point start_time{};
};

struct FloatSpringState {
    bool initialized = false;
    float current = 0.0f;
    float start_value = 0.0f;
    float target = 0.0f;
    float velocity = 0.0f;
    std::chrono::steady_clock::time_point last_time{};
};

struct ColorAnimState {
    bool initialized = false;
    Hsla current{};
    Hsla from{};
    Hsla target{};
    float progress = 1.0f;
    std::chrono::steady_clock::time_point start_time{};
};

struct PresenceAnimState {
    bool initialized = false;
    std::uint64_t last_key = 0;
    float progress = 1.0f;
    std::chrono::steady_clock::time_point start_time{};
};

struct BoundsFlipState {
    bool initialized = false;
    Bounds<Pixels> prev_bounds{};
    Point<Pixels> offset{};
    float vel_x = 0.0f;
    float vel_y = 0.0f;
    std::chrono::steady_clock::time_point last_time{};
};

constexpr ElementId derive_anim_id(ElementId base, std::uint64_t salt) noexcept {
    const std::uint64_t h = (base.hash ^ salt) * 0x9E3779B97F4A7C15ull;
    return ElementId{h == 0 ? 1ull : h};
}

inline void step_critically_damped_spring(
    float& current,
    float& velocity,
    float target,
    float duration_sec,
    float dt) noexcept {
    const float omega = 4.6f / std::max(0.016f, duration_sec);
    const float x0 = current - target;
    const float v0 = velocity;
    const float exp_term = std::exp(-omega * dt);
    const float c = v0 + omega * x0;
    current = target + exp_term * (x0 + c * dt);
    velocity = exp_term * (v0 - c * omega * dt);
}

bool window_animations_enabled(const Window& window) noexcept;
bool window_is_live_resizing(const Window& window) noexcept;

} // namespace detail

float animate_float(
    Window& window,
    ElementId id,
    float target,
    std::chrono::milliseconds duration = std::chrono::milliseconds{170});

float animate_float(
    Window& window,
    std::string_view id,
    float target,
    std::chrono::milliseconds duration = std::chrono::milliseconds{170});

Hsla animate_color(
    Window& window,
    ElementId id,
    Hsla target,
    std::chrono::milliseconds duration = std::chrono::milliseconds{150});

float animate_presence(
    Window& window,
    ElementId id,
    std::uint64_t key,
    std::chrono::milliseconds duration = std::chrono::milliseconds{150});

template <typename E>
class AnimationElement {
public:
    template <typename Fn>
    AnimationElement(E element, ElementId anim_id, Animation animation, Fn&& animator)
        : element_(std::move(element)),
          anim_id_(anim_id),
          animation_(std::move(animation)),
          animator_([fn = std::forward<Fn>(animator)](E el, float delta) mutable -> AnyElement {
              if constexpr (std::is_invocable_v<Fn&, E&, float> &&
                            std::is_void_v<std::invoke_result_t<Fn&, E&, float>>) {
                  fn(el, delta);
                  return into_any_element(std::move(el));
              } else {
                  return into_any_element(fn(std::move(el), delta));
              }
          }) {}

    LayoutId request_layout(FrameContext& cx) {
        if (!element_.has_value()) {
            return {};
        }

        auto& st = cx.element_state<detail::AnimationClockState>(anim_id_);
        const auto now = cx.frame_time();
        if (!st.initialized) {
            st.initialized = true;
            st.start_time = now;
        }

        const double elapsed_ms =
            std::max(0.0, std::chrono::duration<double, std::milli>(now - st.start_time).count());
        const double dur_ms = std::max(1.0, static_cast<double>(animation_.duration.count()));

        float raw_t = 1.0f;
        if (!animation_.oneshot) {
            raw_t = static_cast<float>(std::fmod(elapsed_ms / dur_ms, 1.0));
            cx.request_next_animation_frame();
        } else {
            raw_t = static_cast<float>(std::clamp(elapsed_ms / dur_ms, 0.0, 1.0));
            if (elapsed_ms + 0.01 < dur_ms) {
                cx.request_next_animation_frame();
            }
        }

        const float delta = animation_.easing_fn ? animation_.easing_fn(raw_t) : raw_t;
        E el = std::move(*element_);
        element_.reset();
        resolved_ = animator_(std::move(el), delta);
        return resolved_.request_layout(cx);
    }

    void prepaint(Bounds<Pixels>, FrameContext& cx) { resolved_.prepaint(cx); }
    void paint(Bounds<Pixels>, FrameContext& cx) { resolved_.paint(cx); }

private:
    std::optional<E> element_;
    ElementId anim_id_{};
    Animation animation_;
    std::function<AnyElement(E, float)> animator_;
    AnyElement resolved_;
};

template <IntoElement E, typename Fn>
AnimationElement<std::remove_cvref_t<E>> with_animation(
    E&& element,
    ElementId anim_id,
    Animation animation,
    Fn&& animator) {
    return AnimationElement<std::remove_cvref_t<E>>{
        std::forward<E>(element), anim_id, std::move(animation), std::forward<Fn>(animator)};
}

template <IntoElement E, typename Fn>
AnimationElement<std::remove_cvref_t<E>> with_animation(
    E&& element,
    std::string_view anim_name,
    Animation animation,
    Fn&& animator) {
    return with_animation(
        std::forward<E>(element), ElementId::from_string(anim_name), std::move(animation), std::forward<Fn>(animator));
}

} // namespace cgui
