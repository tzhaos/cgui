export module cgui:arena;

import std;

export namespace cgui {

class FrameArena {
public:
    explicit FrameArena(std::size_t initial_slab_bytes = 256 * 1024)
        : default_slab_bytes_(std::max<std::size_t>(initial_slab_bytes, 4096)) {
        add_slab(default_slab_bytes_);
    }

    ~FrameArena() { reset(); }

    FrameArena(const FrameArena&) = delete;
    FrameArena& operator=(const FrameArena&) = delete;

    FrameArena(FrameArena&& other) noexcept
        : slabs_(std::move(other.slabs_)),
          current_slab_(other.current_slab_),
          default_slab_bytes_(other.default_slab_bytes_),
          dtor_head_(other.dtor_head_),
          total_used_(other.total_used_) {
        other.current_slab_ = 0;
        other.dtor_head_ = nullptr;
        other.total_used_ = 0;
    }

    FrameArena& operator=(FrameArena&& other) noexcept {
        if (this != &other) {
            reset();
            slabs_ = std::move(other.slabs_);
            current_slab_ = other.current_slab_;
            default_slab_bytes_ = other.default_slab_bytes_;
            dtor_head_ = other.dtor_head_;
            total_used_ = other.total_used_;
            other.current_slab_ = 0;
            other.dtor_head_ = nullptr;
            other.total_used_ = 0;
        }
        return *this;
    }

    void* alloc(std::size_t size, std::size_t align = alignof(std::max_align_t)) {
        const std::size_t effective_align = std::max<std::size_t>(align, alignof(void*));
        const std::size_t effective_size = std::max<std::size_t>(size, 1);

        for (std::size_t idx = current_slab_; idx < slabs_.size(); ++idx) {
            if (void* p = try_alloc_in_slab(slabs_[idx], effective_size, effective_align)) {
                current_slab_ = idx;
                return p;
            }
        }

        const std::size_t next_cap = std::max(default_slab_bytes_, effective_size + effective_align);
        add_slab(next_cap);
        current_slab_ = slabs_.size() - 1;
        return try_alloc_in_slab(slabs_.back(), effective_size, effective_align);
    }

    template <typename T, typename... Args>
    T* emplace(Args&&... args) {
        void* mem = alloc(sizeof(T), alignof(T));
        T* obj = ::new (mem) T(std::forward<Args>(args)...);
        if constexpr (!std::is_trivially_destructible_v<T>) {
            auto* node = static_cast<DtorNode*>(alloc(sizeof(DtorNode), alignof(DtorNode)));
            node->ptr = obj;
            node->destroy = [](void* p) noexcept { static_cast<T*>(p)->~T(); };
            node->next = dtor_head_;
            dtor_head_ = node;
        }
        return obj;
    }

    template <typename T>
        requires std::is_trivially_destructible_v<T>
    std::span<T> alloc_array(std::size_t count) {
        if (count == 0) {
            return {};
        }
        void* mem = alloc(sizeof(T) * count, alignof(T));
        T* ptr = static_cast<T*>(mem);
        if constexpr (!std::is_trivially_default_constructible_v<T>) {
            for (std::size_t i = 0; i < count; ++i) {
                ::new (ptr + i) T();
            }
        }
        return std::span<T>{ptr, count};
    }

    void reset() noexcept {
        for (DtorNode* node = dtor_head_; node != nullptr; node = node->next) {
            node->destroy(node->ptr);
        }
        dtor_head_ = nullptr;
        for (auto& slab : slabs_) {
            slab.offset = 0;
        }
        current_slab_ = 0;
        total_used_ = 0;
    }

    std::size_t bytes_used() const noexcept { return total_used_; }
    std::size_t slab_count() const noexcept { return slabs_.size(); }

private:
    struct DtorNode {
        void* ptr = nullptr;
        void (*destroy)(void*) noexcept = nullptr;
        DtorNode* next = nullptr;
    };

    struct Slab {
        std::unique_ptr<std::byte[]> data;
        std::size_t capacity = 0;
        std::size_t offset = 0;
    };

    void add_slab(std::size_t capacity) {
        Slab slab;
        slab.data = std::make_unique<std::byte[]>(capacity);
        slab.capacity = capacity;
        slab.offset = 0;
        slabs_.push_back(std::move(slab));
    }

    void* try_alloc_in_slab(Slab& slab, std::size_t size, std::size_t align) noexcept {
        std::byte* base = slab.data.get() + slab.offset;
        const auto addr = reinterpret_cast<std::uintptr_t>(base);
        const std::uintptr_t aligned = (addr + (align - 1)) & ~(static_cast<std::uintptr_t>(align) - 1);
        const std::size_t pad = static_cast<std::size_t>(aligned - addr);
        if (slab.offset + pad + size > slab.capacity) {
            return nullptr;
        }
        slab.offset += pad + size;
        total_used_ += pad + size;
        return reinterpret_cast<void*>(aligned);
    }

    std::vector<Slab> slabs_;
    std::size_t current_slab_ = 0;
    std::size_t default_slab_bytes_ = 256 * 1024;
    DtorNode* dtor_head_ = nullptr;
    std::size_t total_used_ = 0;
};

} // namespace cgui
