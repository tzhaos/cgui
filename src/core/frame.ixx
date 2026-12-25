export module cgui:frame;

import std;

import :slot_map;

export namespace cgui::detail {

enum class FrameRequest : std::uint8_t { Idle, Paint, Render };

class FrameScheduler {
  public:
    [[nodiscard]] bool dirty() const noexcept { return pending_ != FrameRequest::Idle; }
    [[nodiscard]] bool drawing() const noexcept { return drawing_; }

    // Only the idle edge needs a platform wake. Requests during drawing belong to the next frame.
    [[nodiscard]] bool request(FrameRequest reason) noexcept {
        const bool wake = !dirty() && !drawing_;
        pending_ = std::max(pending_, reason);
        return wake;
    }

    [[nodiscard]] FrameRequest begin() noexcept {
        drawing_ = true;
        return std::exchange(pending_, FrameRequest::Idle);
    }

    [[nodiscard]] bool finish() noexcept {
        drawing_ = false;
        return dirty();
    }

  private:
    FrameRequest pending_ = FrameRequest::Idle;
    bool drawing_ = false;
};

struct ReadSet {
    std::unordered_set<EntityId, EntityIdHash> entities;
    std::unordered_set<std::type_index> globals;

    void clear() {
        entities.clear();
        globals.clear();
    }
    void record(EntityId id) { entities.insert(id); }
    void record(std::type_index type) { globals.insert(type); }
    [[nodiscard]] bool contains(EntityId id) const { return entities.contains(id); }
    [[nodiscard]] bool contains(std::type_index type) const { return globals.contains(type); }
};

struct FrameInputs {
    ReadSet structure;
    ReadSet paint;
    std::function<void(FrameRequest)> invalidate;

    template <typename Key> void changed(Key key) const {
        if (structure.contains(key))
            invalidate(FrameRequest::Render);
        else if (paint.contains(key))
            invalidate(FrameRequest::Paint);
    }
};

// Each window owns its dependencies. Nested window draws restore the enclosing read set.
class FrameDependencies {
  public:
    class Recording {
      public:
        Recording(FrameDependencies& owner, ReadSet& reads)
            : owner_(owner), previous_(std::exchange(owner.active_, &reads)) {
            reads.clear();
        }
        ~Recording() { owner_.active_ = previous_; }
        Recording(const Recording&) = delete;
        Recording& operator=(const Recording&) = delete;

      private:
        FrameDependencies& owner_;
        ReadSet* previous_;
    };

    [[nodiscard]] std::shared_ptr<FrameInputs> watch(std::function<void(FrameRequest)> invalidate) {
        std::erase_if(windows_, [](const auto& entry) { return entry.expired(); });
        auto inputs = std::make_shared<FrameInputs>();
        inputs->invalidate = std::move(invalidate);
        windows_.push_back(inputs);
        return inputs;
    }

    [[nodiscard]] std::uint64_t read_count() const noexcept { return read_count_; }

    template <typename Key> void read(Key key) const {
        if (active_) {
            active_->record(key);
            ++read_count_;
        }
    }

    template <typename Key> void changed(Key key) const {
        for (const auto& weak : windows_) {
            if (auto inputs = weak.lock()) inputs->changed(key);
        }
    }

  private:
    mutable std::uint64_t read_count_ = 0;
    ReadSet* active_ = nullptr;
    std::vector<std::weak_ptr<FrameInputs>> windows_;
};

} // namespace cgui::detail
