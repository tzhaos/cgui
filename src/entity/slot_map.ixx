export module cgui:slot_map;

import std;

export namespace cgui {

struct EntityId {
    std::uint32_t index = 0;
    std::uint32_t generation = 0;

    constexpr bool valid() const noexcept { return generation != 0; }
    constexpr bool operator==(const EntityId&) const noexcept = default;
};

struct EntityIdHash {
    std::size_t operator()(const EntityId& id) const noexcept {
        return (static_cast<std::size_t>(id.index) << 32) ^ static_cast<std::size_t>(id.generation);
    }
};

class EntitySlotMap {
public:
    template <typename T>
    class Lease {
    public:
        Lease(EntitySlotMap& map, EntityId id, T* ptr) noexcept : map_(&map), id_(id), ptr_(ptr) {}
        ~Lease() { release(); }

        Lease(const Lease&) = delete;
        Lease& operator=(const Lease&) = delete;

        Lease(Lease&& other) noexcept
            : map_(std::exchange(other.map_, nullptr)),
              id_(other.id_),
              ptr_(std::exchange(other.ptr_, nullptr)) {}

        T& operator*() const noexcept { return *ptr_; }
        T* operator->() const noexcept { return ptr_; }
        T* get() const noexcept { return ptr_; }

        void release() noexcept {
            if (map_) {
                map_->release_lease(id_);
                map_ = nullptr;
                ptr_ = nullptr;
            }
        }

    private:
        EntitySlotMap* map_ = nullptr;
        EntityId id_{};
        T* ptr_ = nullptr;
    };

    template <typename T>
    EntityId insert(T&& value) {
        using Raw = std::remove_cvref_t<T>;
        std::uint32_t idx = 0;
        if (!free_list_.empty()) {
            idx = free_list_.back();
            free_list_.pop_back();
        } else {
            idx = static_cast<std::uint32_t>(slots_.size());
            slots_.emplace_back();
        }

        Slot& slot = slots_[idx];
        if (slot.generation == 0) {
            slot.generation = 1;
        }
        slot.type = std::type_index(typeid(Raw));
        slot.ptr = std::shared_ptr<void>(new Raw(std::forward<T>(value)), [](void* p) { delete static_cast<Raw*>(p); });
        slot.alive = true;
        slot.leased = false;
        ++live_count_;
        return EntityId{idx, slot.generation};
    }

    bool contains(EntityId id) const noexcept {
        if (!id.valid() || id.index >= slots_.size()) {
            return false;
        }
        const Slot& s = slots_[id.index];
        return s.alive && s.generation == id.generation;
    }

    bool is_leased(EntityId id) const noexcept {
        if (!contains(id)) {
            return false;
        }
        return slots_[id.index].leased;
    }

    template <typename T>
    const T& read(EntityId id) const {
        const Slot& s = checked_slot(id, std::type_index(typeid(T)));
        if (s.leased) {
            throw std::logic_error("EntitySlotMap: cannot read entity while mutably leased");
        }
        return *static_cast<const T*>(s.ptr.get());
    }

    template <typename T>
    Lease<T> lease(EntityId id) {
        Slot& s = checked_slot(id, std::type_index(typeid(T)));
        if (s.leased) {
            throw std::logic_error("EntitySlotMap: re-entrant mutable lease of the same entity");
        }
        s.leased = true;
        return Lease<T>{*this, id, static_cast<T*>(s.ptr.get())};
    }

    bool remove(EntityId id) {
        if (!contains(id)) {
            return false;
        }
        Slot& s = slots_[id.index];
        if (s.leased) {
            throw std::logic_error("EntitySlotMap: cannot remove entity while leased");
        }
        s.ptr.reset();
        s.alive = false;
        s.generation = (s.generation == 0xFFFFFFFFu) ? 1u : (s.generation + 1u);
        free_list_.push_back(id.index);
        --live_count_;
        return true;
    }

    std::size_t live_count() const noexcept { return live_count_; }

private:
    struct Slot {
        std::uint32_t generation = 0;
        std::type_index type = std::type_index(typeid(void));
        std::shared_ptr<void> ptr;
        bool alive = false;
        bool leased = false;
    };

    Slot& checked_slot(EntityId id, std::type_index expected) {
        if (!contains(id)) {
            throw std::runtime_error("EntitySlotMap: stale or invalid EntityId");
        }
        Slot& s = slots_[id.index];
        if (s.type != expected) {
            throw std::runtime_error("EntitySlotMap: entity type mismatch");
        }
        return s;
    }

    const Slot& checked_slot(EntityId id, std::type_index expected) const {
        if (!contains(id)) {
            throw std::runtime_error("EntitySlotMap: stale or invalid EntityId");
        }
        const Slot& s = slots_[id.index];
        if (s.type != expected) {
            throw std::runtime_error("EntitySlotMap: entity type mismatch");
        }
        return s;
    }

    void release_lease(EntityId id) noexcept {
        if (contains(id)) {
            slots_[id.index].leased = false;
        }
    }

    std::vector<Slot> slots_;
    std::vector<std::uint32_t> free_list_;
    std::size_t live_count_ = 0;
};

} // namespace cgui
