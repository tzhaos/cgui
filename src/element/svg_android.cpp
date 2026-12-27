module;

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

module cgui;

namespace cgui::detail {

bool rasterize_pbgra(
    std::string_view svg_xml,
    std::int32_t w,
    std::int32_t h,
    std::vector<std::uint8_t>& out_pbgra) {
    if (svg_xml.empty() || w <= 0 || h <= 0 || w > 4096 || h > 4096) {
        return false;
    }
    const auto rasterizer = cgui::get_svg_rasterizer();
    if (!rasterizer) {
        return false;
    }
    const std::size_t expected_bytes = static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u;
    if (!rasterizer(svg_xml, w, h, out_pbgra) || out_pbgra.size() < expected_bytes) {
        out_pbgra.clear();
        return false;
    }
    out_pbgra.resize(expected_bytes);
    return true;
}

std::vector<std::uint8_t> rasterize_svg_document_polychrome(
    std::string_view svg_xml,
    std::int32_t w,
    std::int32_t h) {
    std::vector<std::uint8_t> buf;
    if (!rasterize_pbgra(svg_xml, w, h, buf)) {
        return {};
    }
    // Convert premultiplied BGRA -> straight BGRA expected by cgui PolychromeSprite.
    for (std::size_t i = 0; i + 3 < buf.size(); i += 4) {
        const std::uint32_t a = buf[i + 3];
        if (a == 0u) {
            buf[i] = 0;
            buf[i + 1] = 0;
            buf[i + 2] = 0;
        } else if (a < 255u) {
            buf[i] = static_cast<std::uint8_t>(std::min<std::uint32_t>(255u, (buf[i] * 255u + (a >> 1)) / a));
            buf[i + 1] = static_cast<std::uint8_t>(std::min<std::uint32_t>(255u, (buf[i + 1] * 255u + (a >> 1)) / a));
            buf[i + 2] = static_cast<std::uint8_t>(std::min<std::uint32_t>(255u, (buf[i + 2] * 255u + (a >> 1)) / a));
        }
    }
    return buf;
}

std::vector<std::uint8_t> rasterize_svg_document_monochrome(
    std::string_view svg_xml,
    std::int32_t w,
    std::int32_t h) {
    std::vector<std::uint8_t> pbgra;
    if (!rasterize_pbgra(svg_xml, w, h, pbgra)) {
        return {};
    }
    const std::size_t count = static_cast<std::size_t>(w) * static_cast<std::size_t>(h);
    std::vector<std::uint8_t> alpha(count, 0u);
    for (std::size_t i = 0; i < count; ++i) {
        alpha[i] = pbgra[i * 4 + 3];
    }
    return alpha;
}

} // namespace cgui::detail
