export module cgui:color;

import std;

export namespace cgui {

struct Hsla;

struct Rgba {
    float r = 0.0f;
    float g = 0.0f;
    float b = 0.0f;
    float a = 1.0f;

    constexpr Rgba() noexcept = default;
    constexpr Rgba(float red, float green, float blue, float alpha = 1.0f) noexcept
        : r(red), g(green), b(blue), a(alpha) {}

    constexpr bool operator==(const Rgba&) const noexcept = default;

    constexpr bool is_transparent() const noexcept { return a <= 0.0f; }

    constexpr Rgba with_alpha(float alpha) const noexcept {
        return Rgba{r, g, b, std::clamp(alpha, 0.0f, 1.0f)};
    }

    constexpr std::uint32_t to_u32_rgba() const noexcept {
        const auto ch = [](float v) noexcept -> std::uint32_t {
            const float c = std::clamp(v, 0.0f, 1.0f);
            return static_cast<std::uint32_t>(c * 255.0f + 0.5f);
        };
        return (ch(r) << 24) | (ch(g) << 16) | (ch(b) << 8) | ch(a);
    }

    constexpr Rgba blend_over(Rgba dst) const noexcept {
        const float inv_a = 1.0f - a;
        const float out_a = a + dst.a * inv_a;
        if (out_a <= 1e-6f) {
            return Rgba{0.0f, 0.0f, 0.0f, 0.0f};
        }
        return Rgba{
            (r * a + dst.r * dst.a * inv_a) / out_a,
            (g * a + dst.g * dst.a * inv_a) / out_a,
            (b * a + dst.b * dst.a * inv_a) / out_a,
            out_a};
    }

    Hsla to_hsla() const noexcept;
};

constexpr Rgba rgb(std::uint32_t hex) noexcept {
    return Rgba{
        static_cast<float>((hex >> 16) & 0xFFu) / 255.0f,
        static_cast<float>((hex >> 8) & 0xFFu) / 255.0f,
        static_cast<float>(hex & 0xFFu) / 255.0f,
        1.0f};
}

constexpr Rgba rgba(std::uint32_t hex) noexcept {
    return Rgba{
        static_cast<float>((hex >> 24) & 0xFFu) / 255.0f,
        static_cast<float>((hex >> 16) & 0xFFu) / 255.0f,
        static_cast<float>((hex >> 8) & 0xFFu) / 255.0f,
        static_cast<float>(hex & 0xFFu) / 255.0f};
}

struct Hsla {
    float h = 0.0f; // [0, 1]
    float s = 0.0f; // [0, 1]
    float l = 0.0f; // [0, 1]
    float a = 1.0f; // [0, 1]

    constexpr Hsla() noexcept = default;
    constexpr Hsla(float hue, float saturation, float lightness, float alpha = 1.0f) noexcept
        : h(hue), s(saturation), l(lightness), a(alpha) {}

    constexpr bool operator==(const Hsla&) const noexcept = default;

    constexpr bool is_transparent() const noexcept { return a <= 0.0f; }

    constexpr Hsla opacity(float factor) const noexcept {
        return Hsla{h, s, l, std::clamp(a * factor, 0.0f, 1.0f)};
    }

    constexpr Hsla with_alpha(float new_alpha) const noexcept {
        return Hsla{h, s, l, std::clamp(new_alpha, 0.0f, 1.0f)};
    }

    constexpr Hsla lighten(float amount) const noexcept {
        return Hsla{h, s, std::clamp(l + amount, 0.0f, 1.0f), a};
    }

    constexpr Hsla darken(float amount) const noexcept {
        return Hsla{h, s, std::clamp(l - amount, 0.0f, 1.0f), a};
    }

    constexpr Hsla saturate(float amount) const noexcept {
        return Hsla{h, std::clamp(s + amount, 0.0f, 1.0f), l, a};
    }

    constexpr Hsla desaturate(float amount) const noexcept {
        return Hsla{h, std::clamp(s - amount, 0.0f, 1.0f), l, a};
    }

    constexpr Hsla mix(Hsla other, float t) const noexcept {
        const float u = std::clamp(t, 0.0f, 1.0f);
        if (a <= 1e-6f && other.a > 1e-6f) {
            return Hsla{other.h, other.s, other.l, std::clamp(other.a * u, 0.0f, 1.0f)};
        }
        if (other.a <= 1e-6f && a > 1e-6f) {
            return Hsla{h, s, l, std::clamp(a * (1.0f - u), 0.0f, 1.0f)};
        }
        if (a <= 1e-6f && other.a <= 1e-6f) {
            return Hsla{other.h, other.s, other.l, 0.0f};
        }
        const bool a_gray = s <= 1e-6f;
        const bool b_gray = other.s <= 1e-6f;
        float hh = h;
        if (a_gray && !b_gray) {
            hh = other.h;
        } else if (!a_gray && !b_gray) {
            float dh = other.h - h;
            if (dh > 0.5f) dh -= 1.0f;
            if (dh < -0.5f) dh += 1.0f;
            hh = h + dh * u;
            if (hh < 0.0f) hh += 1.0f;
            if (hh >= 1.0f) hh -= 1.0f;
        }
        return Hsla{
            hh,
            std::clamp(s + (other.s - s) * u, 0.0f, 1.0f),
            std::clamp(l + (other.l - l) * u, 0.0f, 1.0f),
            std::clamp(a + (other.a - a) * u, 0.0f, 1.0f)};
    }

    constexpr bool is_dark() const noexcept { return l < 0.5f; }

    Rgba to_rgba() const noexcept {
        const float hue = h - std::floor(h);
        const float sat = std::clamp(s, 0.0f, 1.0f);
        const float lig = std::clamp(l, 0.0f, 1.0f);

        if (sat <= 1e-6f) {
            return Rgba{lig, lig, lig, a};
        }

        const float q = lig < 0.5f ? lig * (1.0f + sat) : lig + sat - lig * sat;
        const float p = 2.0f * lig - q;
        const auto hue_to_rgb = [p, q](float t) noexcept {
            if (t < 0.0f) {
                t += 1.0f;
            }
            if (t > 1.0f) {
                t -= 1.0f;
            }
            if (t < 1.0f / 6.0f) {
                return p + (q - p) * 6.0f * t;
            }
            if (t < 0.5f) {
                return q;
            }
            if (t < 2.0f / 3.0f) {
                return p + (q - p) * (2.0f / 3.0f - t) * 6.0f;
            }
            return p;
        };

        return Rgba{
            hue_to_rgb(hue + 1.0f / 3.0f),
            hue_to_rgb(hue),
            hue_to_rgb(hue - 1.0f / 3.0f),
            a};
    }

    Hsla blend(Hsla over) const noexcept {
        return over.to_rgba().blend_over(to_rgba()).to_hsla();
    }
};

inline Hsla Rgba::to_hsla() const noexcept {
    const float max_c = std::max({r, g, b});
    const float min_c = std::min({r, g, b});
    const float l = (max_c + min_c) * 0.5f;
    const float d = max_c - min_c;

    if (d <= 1e-6f) {
        return Hsla{0.0f, 0.0f, l, a};
    }

    const float s = l > 0.5f ? d / (2.0f - max_c - min_c) : d / (max_c + min_c);
    float h = 0.0f;
    if (max_c == r) {
        h = (g - b) / d + (g < b ? 6.0f : 0.0f);
    } else if (max_c == g) {
        h = (b - r) / d + 2.0f;
    } else {
        h = (r - g) / d + 4.0f;
    }
    h /= 6.0f;
    return Hsla{h, s, l, a};
}

constexpr Hsla hsla(float h, float s, float l, float a = 1.0f) noexcept {
    return Hsla{h, s, l, a};
}

inline Hsla hex(std::uint32_t value) noexcept {
    return rgb(value).to_hsla();
}

constexpr Hsla transparent_black() noexcept { return Hsla{0.0f, 0.0f, 0.0f, 0.0f}; }
constexpr Hsla black() noexcept { return Hsla{0.0f, 0.0f, 0.0f, 1.0f}; }
constexpr Hsla white() noexcept { return Hsla{0.0f, 0.0f, 1.0f, 1.0f}; }
constexpr Hsla red() noexcept { return Hsla{0.0f, 1.0f, 0.5f, 1.0f}; }
constexpr Hsla green() noexcept { return Hsla{1.0f / 3.0f, 1.0f, 0.5f, 1.0f}; }
constexpr Hsla blue() noexcept { return Hsla{2.0f / 3.0f, 1.0f, 0.5f, 1.0f}; }

inline float srgb_to_linear(float c) noexcept {
    const float v = std::clamp(c, 0.0f, 1.0f);
    return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f);
}

inline float linear_to_srgb(float c) noexcept {
    const float v = std::clamp(c, 0.0f, 1.0f);
    return v <= 0.0031308f ? v * 12.92f : 1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f;
}

} // namespace cgui
