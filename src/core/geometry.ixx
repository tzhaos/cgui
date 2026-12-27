export module cgui:geometry;

import std;

export namespace cgui {

struct ScaledPixels;

struct Pixels {
    float value = 0.0f;

    constexpr Pixels() noexcept = default;
    constexpr explicit Pixels(float v) noexcept : value(v) {}

    constexpr Pixels operator+(Pixels rhs) const noexcept { return Pixels{value + rhs.value}; }
    constexpr Pixels operator-(Pixels rhs) const noexcept { return Pixels{value - rhs.value}; }
    constexpr Pixels operator-() const noexcept { return Pixels{-value}; }
    constexpr Pixels operator*(float s) const noexcept { return Pixels{value * s}; }
    constexpr Pixels operator/(float s) const noexcept { return Pixels{value / s}; }
    constexpr float operator/(Pixels rhs) const noexcept { return value / rhs.value; }

    constexpr Pixels& operator+=(Pixels rhs) noexcept {
        value += rhs.value;
        return *this;
    }
    constexpr Pixels& operator-=(Pixels rhs) noexcept {
        value -= rhs.value;
        return *this;
    }
    constexpr Pixels& operator*=(float s) noexcept {
        value *= s;
        return *this;
    }
    constexpr Pixels& operator/=(float s) noexcept {
        value /= s;
        return *this;
    }

    constexpr auto operator<=>(const Pixels&) const noexcept = default;
    constexpr bool operator==(const Pixels&) const noexcept = default;

    constexpr ScaledPixels scale(float factor) const noexcept;
    Pixels floor() const noexcept { return Pixels{std::floor(value)}; }
    Pixels ceil() const noexcept { return Pixels{std::ceil(value)}; }
    Pixels round() const noexcept { return Pixels{std::round(value)}; }
    constexpr Pixels max(Pixels other) const noexcept { return Pixels{value > other.value ? value : other.value}; }
    constexpr Pixels min(Pixels other) const noexcept { return Pixels{value < other.value ? value : other.value}; }
    constexpr Pixels clamp(Pixels lo, Pixels hi) const noexcept {
        return Pixels{std::clamp(value, lo.value, hi.value)};
    }
};

constexpr Pixels operator*(float s, Pixels p) noexcept {
    return Pixels{s * p.value};
}

constexpr Pixels px(float v) noexcept {
    return Pixels{v};
}

struct ScaledPixels {
    float value = 0.0f;

    constexpr ScaledPixels() noexcept = default;
    constexpr explicit ScaledPixels(float v) noexcept : value(v) {}

    constexpr ScaledPixels operator+(ScaledPixels rhs) const noexcept { return ScaledPixels{value + rhs.value}; }
    constexpr ScaledPixels operator-(ScaledPixels rhs) const noexcept { return ScaledPixels{value - rhs.value}; }
    constexpr ScaledPixels operator-() const noexcept { return ScaledPixels{-value}; }
    constexpr ScaledPixels operator*(float s) const noexcept { return ScaledPixels{value * s}; }
    constexpr ScaledPixels operator/(float s) const noexcept { return ScaledPixels{value / s}; }

    constexpr ScaledPixels& operator+=(ScaledPixels rhs) noexcept {
        value += rhs.value;
        return *this;
    }
    constexpr ScaledPixels& operator-=(ScaledPixels rhs) noexcept {
        value -= rhs.value;
        return *this;
    }

    constexpr auto operator<=>(const ScaledPixels&) const noexcept = default;
    constexpr bool operator==(const ScaledPixels&) const noexcept = default;

    ScaledPixels floor() const noexcept { return ScaledPixels{std::floor(value)}; }
    ScaledPixels ceil() const noexcept { return ScaledPixels{std::ceil(value)}; }
    ScaledPixels round() const noexcept { return ScaledPixels{std::round(value)}; }
    constexpr Pixels unscale(float factor) const noexcept { return Pixels{value / factor}; }
};

struct DevicePixels {
    std::int32_t value = 0;

    constexpr DevicePixels() noexcept = default;
    constexpr explicit DevicePixels(std::int32_t v) noexcept : value(v) {}

    constexpr DevicePixels operator+(DevicePixels rhs) const noexcept { return DevicePixels{value + rhs.value}; }
    constexpr DevicePixels operator-(DevicePixels rhs) const noexcept { return DevicePixels{value - rhs.value}; }
    constexpr DevicePixels operator-() const noexcept { return DevicePixels{-value}; }

    constexpr auto operator<=>(const DevicePixels&) const noexcept = default;
    constexpr bool operator==(const DevicePixels&) const noexcept = default;

    constexpr ScaledPixels to_scaled() const noexcept { return ScaledPixels{static_cast<float>(value)}; }
};

inline DevicePixels to_device_pixels_round(ScaledPixels sp) noexcept {
    return DevicePixels{static_cast<std::int32_t>(std::lround(sp.value))};
}

inline DevicePixels to_device_pixels_floor(ScaledPixels sp) noexcept {
    return DevicePixels{static_cast<std::int32_t>(std::floor(sp.value))};
}

inline DevicePixels to_device_pixels_ceil(ScaledPixels sp) noexcept {
    return DevicePixels{static_cast<std::int32_t>(std::ceil(sp.value))};
}

constexpr ScaledPixels Pixels::scale(float factor) const noexcept {
    return ScaledPixels{value * factor};
}

template <typename T>
struct Point {
    T x{};
    T y{};

    constexpr Point() noexcept = default;
    constexpr Point(T x_val, T y_val) noexcept : x(x_val), y(y_val) {}

    constexpr Point operator+(const Point& rhs) const noexcept { return Point{x + rhs.x, y + rhs.y}; }
    constexpr Point operator-(const Point& rhs) const noexcept { return Point{x - rhs.x, y - rhs.y}; }
    constexpr Point operator-() const noexcept { return Point{-x, -y}; }

    constexpr Point& operator+=(const Point& rhs) noexcept {
        x += rhs.x;
        y += rhs.y;
        return *this;
    }
    constexpr Point& operator-=(const Point& rhs) noexcept {
        x -= rhs.x;
        y -= rhs.y;
        return *this;
    }

    constexpr bool operator==(const Point&) const noexcept = default;

    template <typename U = T>
        requires std::same_as<U, Pixels>
    constexpr Point<ScaledPixels> scale(float factor) const noexcept {
        return Point<ScaledPixels>{x.scale(factor), y.scale(factor)};
    }
};

template <typename T>
constexpr Point<T> point(T x, T y) noexcept {
    return Point<T>{x, y};
}

template <typename T>
struct Size {
    T width{};
    T height{};

    constexpr Size() noexcept = default;
    constexpr Size(T w, T h) noexcept : width(w), height(h) {}

    constexpr Size operator+(const Size& rhs) const noexcept { return Size{width + rhs.width, height + rhs.height}; }
    constexpr Size operator-(const Size& rhs) const noexcept { return Size{width - rhs.width, height - rhs.height}; }

    constexpr bool operator==(const Size&) const noexcept = default;

    constexpr bool is_empty() const noexcept { return width <= T{} || height <= T{}; }

    template <typename U = T>
        requires std::same_as<U, Pixels>
    constexpr Size<ScaledPixels> scale(float factor) const noexcept {
        return Size<ScaledPixels>{width.scale(factor), height.scale(factor)};
    }
};

template <typename T>
constexpr Size<T> size(T w, T h) noexcept {
    return Size<T>{w, h};
}

template <typename T>
struct Bounds {
    Point<T> origin{};
    Size<T> size{};

    constexpr Bounds() noexcept = default;
    constexpr Bounds(Point<T> rect_origin, Size<T> rect_size) noexcept : origin(rect_origin), size(rect_size) {}

    static constexpr Bounds from_corners(Point<T> top_left, Point<T> bottom_right) noexcept {
        const T w = bottom_right.x > top_left.x ? (bottom_right.x - top_left.x) : T{};
        const T h = bottom_right.y > top_left.y ? (bottom_right.y - top_left.y) : T{};
        return Bounds{top_left, Size<T>{w, h}};
    }

    constexpr T left() const noexcept { return origin.x; }
    constexpr T top() const noexcept { return origin.y; }
    constexpr T right() const noexcept { return origin.x + size.width; }
    constexpr T bottom() const noexcept { return origin.y + size.height; }

    constexpr Point<T> top_left() const noexcept { return origin; }
    constexpr Point<T> top_right() const noexcept { return Point<T>{right(), top()}; }
    constexpr Point<T> bottom_left() const noexcept { return Point<T>{left(), bottom()}; }
    constexpr Point<T> bottom_right() const noexcept { return Point<T>{right(), bottom()}; }
    constexpr Point<T> center() const noexcept { return Point<T>{origin.x + size.width * 0.5f, origin.y + size.height * 0.5f}; }

    constexpr bool is_empty() const noexcept { return size.is_empty(); }

    constexpr bool contains(Point<T> p) const noexcept {
        return p.x >= left() && p.x < right() && p.y >= top() && p.y < bottom();
    }

    constexpr bool intersects(const Bounds& other) const noexcept {
        return left() < other.right() && right() > other.left() && top() < other.bottom() && bottom() > other.top();
    }

    constexpr Bounds intersect(const Bounds& other) const noexcept {
        const T l = left() > other.left() ? left() : other.left();
        const T t = top() > other.top() ? top() : other.top();
        const T r = right() < other.right() ? right() : other.right();
        const T b = bottom() < other.bottom() ? bottom() : other.bottom();
        return from_corners(Point<T>{l, t}, Point<T>{r, b});
    }

    constexpr Bounds union_with(const Bounds& other) const noexcept {
        if (is_empty()) {
            return other;
        }
        if (other.is_empty()) {
            return *this;
        }
        const T l = left() < other.left() ? left() : other.left();
        const T t = top() < other.top() ? top() : other.top();
        const T r = right() > other.right() ? right() : other.right();
        const T b = bottom() > other.bottom() ? bottom() : other.bottom();
        return from_corners(Point<T>{l, t}, Point<T>{r, b});
    }

    constexpr Bounds dilate(T amount) const noexcept {
        return from_corners(
            Point<T>{left() - amount, top() - amount},
            Point<T>{right() + amount, bottom() + amount});
    }

    constexpr Bounds inset(T amount) const noexcept { return dilate(-amount); }

    constexpr bool operator==(const Bounds&) const noexcept = default;

    template <typename U = T>
        requires std::same_as<U, Pixels>
    constexpr Bounds<ScaledPixels> scale(float factor) const noexcept {
        return Bounds<ScaledPixels>{origin.scale(factor), size.scale(factor)};
    }
};

inline Bounds<ScaledPixels> snap_to_device_grid(const Bounds<ScaledPixels>& b) noexcept {
    const float x0 = std::floor(b.left().value);
    const float y0 = std::floor(b.top().value);
    const float x1 = std::ceil(b.right().value);
    const float y1 = std::ceil(b.bottom().value);
    return Bounds<ScaledPixels>{
        Point<ScaledPixels>{ScaledPixels{x0}, ScaledPixels{y0}},
        Size<ScaledPixels>{ScaledPixels{x1 > x0 ? x1 - x0 : 0.0f}, ScaledPixels{y1 > y0 ? y1 - y0 : 0.0f}}};
}

template <typename T>
struct Corners {
    T top_left{};
    T top_right{};
    T bottom_right{};
    T bottom_left{};

    constexpr Corners() noexcept = default;
    constexpr Corners(T tl, T tr, T br, T bl) noexcept
        : top_left(tl), top_right(tr), bottom_right(br), bottom_left(bl) {}

    static constexpr Corners all(T v) noexcept { return Corners{v, v, v, v}; }

    constexpr bool operator==(const Corners&) const noexcept = default;

    template <typename U = T>
        requires std::same_as<U, Pixels>
    constexpr Corners<ScaledPixels> scale(float factor) const noexcept {
        return Corners<ScaledPixels>{
            top_left.scale(factor),
            top_right.scale(factor),
            bottom_right.scale(factor),
            bottom_left.scale(factor)};
    }

    template <typename U = T>
        requires(std::same_as<U, Pixels> || std::same_as<U, ScaledPixels>)
    constexpr Corners<U> clamp_radii_for_quad_size(Size<U> quad_size) const noexcept {
        const float max_r = std::max(0.0f, std::min(quad_size.width.value, quad_size.height.value) * 0.5f);
        return Corners<U>{
            U{std::clamp(top_left.value, 0.0f, max_r)},
            U{std::clamp(top_right.value, 0.0f, max_r)},
            U{std::clamp(bottom_right.value, 0.0f, max_r)},
            U{std::clamp(bottom_left.value, 0.0f, max_r)}};
    }
};

template <typename T>
struct Edges {
    T top{};
    T right{};
    T bottom{};
    T left{};

    constexpr Edges() noexcept = default;
    constexpr Edges(T t, T r, T b, T l) noexcept : top(t), right(r), bottom(b), left(l) {}

    static constexpr Edges all(T v) noexcept { return Edges{v, v, v, v}; }
    static constexpr Edges hv(T horizontal, T vertical) noexcept { return Edges{vertical, horizontal, vertical, horizontal}; }

    constexpr bool any_positive() const noexcept {
        return top > T{} || right > T{} || bottom > T{} || left > T{};
    }

    constexpr bool operator==(const Edges&) const noexcept = default;

    template <typename U = T>
        requires std::same_as<U, Pixels>
    constexpr Edges<ScaledPixels> scale(float factor) const noexcept {
        return Edges<ScaledPixels>{
            top.scale(factor),
            right.scale(factor),
            bottom.scale(factor),
            left.scale(factor)};
    }
};

} // namespace cgui
