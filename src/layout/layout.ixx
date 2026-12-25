export module cgui:layout;

import std;

import :geometry;
import :style;
import :text;

export namespace cgui {

struct LayoutId {
    std::uint32_t value = 0;

    constexpr bool valid() const noexcept { return value != 0; }
    constexpr bool operator==(const LayoutId&) const noexcept = default;
};

enum class AvailableSpaceKind : std::uint8_t {
    Definite,
    MinContent,
    MaxContent,
};

struct AvailableSpace {
    AvailableSpaceKind kind = AvailableSpaceKind::MaxContent;
    Pixels value = px(0.0f);

    constexpr bool operator==(const AvailableSpace&) const noexcept = default;

    static constexpr AvailableSpace definite(Pixels p) noexcept {
        return AvailableSpace{AvailableSpaceKind::Definite, p};
    }
    static constexpr AvailableSpace min_content() noexcept {
        return AvailableSpace{AvailableSpaceKind::MinContent, px(0.0f)};
    }
    static constexpr AvailableSpace max_content() noexcept {
        return AvailableSpace{AvailableSpaceKind::MaxContent, px(0.0f)};
    }
};

using MeasureFn = std::function<Size<Pixels>(Size<AvailableSpace>)>;

struct TextMeasureInput {
    std::string_view text;
    const TextStyle& style;
    bool wrap;
    std::span<const TextHighlightRun> highlights{};

    TextMeasureInput(std::string_view content, const TextStyle& text_style, bool wrapped,
                     std::span<const TextHighlightRun> runs = {}) noexcept
        : text(content), style(text_style), wrap(wrapped), highlights(runs) {}
};

struct LayoutStats {
    std::uint32_t requested = 0;
    std::uint32_t reused = 0;
    std::uint32_t same_size_text = 0;
    std::uint32_t computed_roots = 0;
    std::uint32_t reused_roots = 0;
};

class LayoutEngine {
public:
    LayoutEngine();
    ~LayoutEngine();

    LayoutEngine(const LayoutEngine&) = delete;
    LayoutEngine& operator=(const LayoutEngine&) = delete;
    LayoutEngine(LayoutEngine&&) noexcept;
    LayoutEngine& operator=(LayoutEngine&&) noexcept;

    void clear();
    void set_rem_size(Pixels rem_size) noexcept;
    void set_scale_factor(float scale_factor) noexcept;

    LayoutId request_layout(const Style& style, std::span<const LayoutId> children);
    LayoutId request_measured_layout(
        const Style& style, MeasureFn measure, std::optional<TextMeasureInput> text = std::nullopt);
    LayoutStats stats() const noexcept;
    void push_list_item(LayoutId list, std::size_t index);
    void pop_list_item();

    void compute_layout(LayoutId root, Size<AvailableSpace> available, Point<Pixels> root_origin = {});
    Bounds<Pixels> layout_bounds(LayoutId id) const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace cgui
