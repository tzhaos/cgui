export module cgui:atlas;

import std;

import :geometry;

export namespace cgui {

enum class AtlasKind : std::uint8_t {
    Monochrome, // 1 byte per pixel (R8_UNORM)
    Polychrome, // 4 bytes per pixel (B8G8R8A8_UNORM)
    Subpixel,   // 4 bytes per pixel (B8G8R8A8_UNORM ClearType RGB coverage mask)
};

struct AtlasKey {
    std::uint64_t high = 0;
    std::uint64_t low = 0;

    constexpr bool operator==(const AtlasKey&) const noexcept = default;
};

struct AtlasKeyHash {
    std::size_t operator()(const AtlasKey& k) const noexcept {
        return static_cast<std::size_t>(k.high ^ (k.low * 0x9E3779B97F4A7C15ull));
    }
};

struct AtlasTile {
    std::uint32_t texture_id = 0;
    AtlasKind kind = AtlasKind::Monochrome;
    Bounds<DevicePixels> bounds{};

    constexpr bool operator==(const AtlasTile&) const noexcept = default;
    constexpr bool valid() const noexcept { return texture_id != 0 && !bounds.is_empty(); }
};

struct AtlasTexturePage {
    std::uint32_t id = 0;
    AtlasKind kind = AtlasKind::Monochrome;
    std::int32_t width = 0;
    std::int32_t height = 0;
    std::uint64_t revision = 0;
    std::vector<std::uint8_t> pixels;
    std::vector<Bounds<DevicePixels>> writes;

    Bounds<DevicePixels> dirty_since(std::uint64_t uploaded) const noexcept {
        if (!uploaded || uploaded < revision - writes.size()) {
            return {{}, {DevicePixels{width}, DevicePixels{height}}};
        }
        Bounds<DevicePixels> dirty;
        for (auto index = writes.size() - (revision - uploaded); index < writes.size(); ++index) {
            dirty = dirty.union_with(writes[index]);
        }
        return dirty;
    }

    std::size_t bytes_per_pixel() const noexcept { return kind == AtlasKind::Monochrome ? 1u : 4u; }
};

class TextureAtlas {
public:
    explicit TextureAtlas(std::int32_t page_size = 1024)
        : page_size_(std::max<std::int32_t>(256, page_size)) {}

    std::uint64_t generation() const noexcept { return generation_; }
    std::size_t allocated_bytes() const noexcept { return allocated_bytes_; }

    void begin_frame() {
        if (fresh_) {
            limit_ = std::max(default_limit, allocated_bytes_ + allocated_bytes_ / 4);
            fresh_ = false;
        } else if (allocated_bytes_ > limit_) {
            clear();
        }
    }

    std::optional<AtlasTile> get(AtlasKey key) const noexcept {
        if (const auto it = tiles_.find(key); it != tiles_.end()) {
            return it->second;
        }
        return std::nullopt;
    }

    AtlasTile insert(
        AtlasKey key,
        AtlasKind kind,
        Size<DevicePixels> tile_size,
        std::span<const std::uint8_t> src_pixels) {
        if (const auto existing = get(key)) {
            return *existing;
        }
        if (tile_size.is_empty()) {
            return {};
        }

        const std::size_t bpp = (kind == AtlasKind::Monochrome) ? 1u : 4u;
        const std::int32_t w = tile_size.width.value;
        const std::int32_t h = tile_size.height.value;
        if (src_pixels.size() < static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * bpp) {
            return {};
        }

        const std::int32_t pad = 1;
        const std::int32_t alloc_w = w + pad;
        const std::int32_t alloc_h = h + pad;

        PageState* target = nullptr;
        Point<DevicePixels> pos{};

        for (auto& p : pages_) {
            if (p.page.kind != kind) {
                continue;
            }
            if (try_allocate_in_page(p, alloc_w, alloc_h, pos)) {
                target = &p;
                break;
            }
        }

        if (!target) {
            PageState ps;
            ps.page.id = static_cast<std::uint32_t>(pages_.size() + 1);
            ps.page.kind = kind;
            ps.page.width = std::max(page_size_, alloc_w);
            ps.page.height = std::max(page_size_, alloc_h);
            ps.page.pixels.resize(static_cast<std::size_t>(ps.page.width) * ps.page.height * bpp);
            allocated_bytes_ += ps.page.pixels.size();
            pages_.push_back(std::move(ps));
            target = &pages_.back();
            (void)try_allocate_in_page(*target, alloc_w, alloc_h, pos);
        }

        const std::size_t dst_stride = static_cast<std::size_t>(target->page.width) * bpp;
        const std::size_t src_stride = static_cast<std::size_t>(w) * bpp;
        for (std::int32_t row = 0; row < h; ++row) {
            const std::size_t dst_off =
                static_cast<std::size_t>(pos.y.value + row) * dst_stride +
                static_cast<std::size_t>(pos.x.value) * bpp;
            const std::size_t src_off = static_cast<std::size_t>(row) * src_stride;
            std::memcpy(target->page.pixels.data() + dst_off, src_pixels.data() + src_off, src_stride);
        }
        if (target->page.writes.size() == 1024) target->page.writes.clear();
        target->page.writes.emplace_back(pos, tile_size);
        ++target->page.revision;

        AtlasTile tile{
            target->page.id,
            kind,
            Bounds<DevicePixels>{pos, tile_size}};
        tiles_.emplace(key, tile);
        return tile;
    }

    const AtlasTexturePage* find_page(std::uint32_t texture_id) const noexcept {
        if (texture_id == 0 || texture_id > pages_.size()) return nullptr;
        return &pages_[texture_id - 1].page;
    }

    std::size_t page_count() const noexcept { return pages_.size(); }
    std::size_t tile_count() const noexcept { return tiles_.size(); }

    void clear() {
        pages_.clear();
        allocated_bytes_ = 0;
        fresh_ = true;
        tiles_.clear();
        generation_ = next_generation_.fetch_add(1, std::memory_order_relaxed);
    }

private:
    struct Shelf {
        std::int32_t y = 0;
        std::int32_t height = 0;
        std::int32_t cursor_x = 0;
    };

    struct PageState {
        AtlasTexturePage page;
        std::vector<Shelf> shelves;
        std::int32_t used_y = 0;
    };

    static bool try_allocate_in_page(
        PageState& ps,
        std::int32_t w,
        std::int32_t h,
        Point<DevicePixels>& out_pos) {
        // First-fit best-height shelf
        Shelf* best = nullptr;
        std::int32_t best_waste = 1 << 30;
        for (auto& shelf : ps.shelves) {
            if (shelf.height >= h && shelf.cursor_x + w <= ps.page.width) {
                const std::int32_t waste = shelf.height - h;
                if (waste < best_waste) {
                    best_waste = waste;
                    best = &shelf;
                }
            }
        }
        if (best && best_waste <= std::max<std::int32_t>(8, h / 2)) {
            out_pos = Point<DevicePixels>{DevicePixels{best->cursor_x}, DevicePixels{best->y}};
            best->cursor_x += w;
            return true;
        }
        // Open a new shelf
        if (ps.used_y + h <= ps.page.height && w <= ps.page.width) {
            ps.shelves.push_back(Shelf{ps.used_y, h, w});
            out_pos = Point<DevicePixels>{DevicePixels{0}, DevicePixels{ps.used_y}};
            ps.used_y += h;
            return true;
        }
        if (best) {
            out_pos = Point<DevicePixels>{DevicePixels{best->cursor_x}, DevicePixels{best->y}};
            best->cursor_x += w;
            return true;
        }
        return false;
    }

    static constexpr std::size_t default_limit = 64 * 1024 * 1024;
    std::size_t limit_ = default_limit;
    std::size_t allocated_bytes_ = 0;
    bool fresh_ = true;
    std::int32_t page_size_ = 1024;
    inline static std::atomic<std::uint64_t> next_generation_{1};
    std::uint64_t generation_ = next_generation_.fetch_add(1, std::memory_order_relaxed);
    std::vector<PageState> pages_;
    std::unordered_map<AtlasKey, AtlasTile, AtlasKeyHash> tiles_;
};

} // namespace cgui
