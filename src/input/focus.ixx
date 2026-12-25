export module cgui:focus;

import std;

import :geometry;
import :app;
import :platform;

export namespace cgui {

class Window;

struct FocusHandle {
    std::uint64_t id = 0;

    constexpr bool valid() const noexcept { return id != 0; }
    constexpr bool operator==(const FocusHandle&) const noexcept = default;
};

struct FocusHandleHash {
    std::size_t operator()(const FocusHandle& h) const noexcept { return static_cast<std::size_t>(h.id); }
};

class FocusTree {
public:
    FocusHandle create_handle() noexcept { return FocusHandle{++next_id_}; }

    void begin_frame() {
        parent_of_.clear();
        stack_.clear();
        tab_stops_.clear();
        next_dom_order_ = 0;
    }

    void push_node(FocusHandle handle) {
        if (!handle.valid()) {
            return;
        }
        if (!stack_.empty()) {
            parent_of_[handle] = stack_.back();
        }
        stack_.push_back(handle);
    }

    void pop_node() noexcept {
        if (!stack_.empty()) {
            stack_.pop_back();
        }
    }

    void register_tab_stop(FocusHandle handle, std::int32_t tab_index = 0) {
        if (!handle.valid() || tab_index < 0) {
            return;
        }
        for (auto& existing : tab_stops_) {
            if (existing.handle == handle) {
                existing.tab_index = tab_index;
                return;
            }
        }
        tab_stops_.push_back(TabStopEntry{handle, tab_index, ++next_dom_order_});
    }

    // Modal focus scoping: while set, Tab/Shift+Tab cycle only inside the trap's subtree.
    void set_focus_trap(FocusHandle handle) noexcept { trap_ = handle; }
    FocusHandle focus_trap() const noexcept { return trap_; }
    bool is_within_trap(FocusHandle handle) const noexcept {
        if (!trap_.valid()) return true;
        FocusHandle cur = handle;
        for (int depth = 0; depth < 128 && cur.valid(); ++depth) {
            if (cur == trap_) return true;
            const auto it = parent_of_.find(cur);
            if (it == parent_of_.end()) break;
            cur = it->second;
        }
        return false;
    }

    std::vector<FocusHandle> ordered_tab_stops() const {
        std::vector<TabStopEntry> sorted;
        sorted.reserve(tab_stops_.size());
        for (const auto& entry : tab_stops_) {
            if (is_within_trap(entry.handle)) sorted.push_back(entry);
        }
        std::stable_sort(sorted.begin(), sorted.end(), [](const TabStopEntry& a, const TabStopEntry& b) {
            const bool a_pos = a.tab_index > 0;
            const bool b_pos = b.tab_index > 0;
            if (a_pos != b_pos) {
                return a_pos; // positive tab_index comes before tab_index == 0
            }
            if (a_pos && a.tab_index != b.tab_index) {
                return a.tab_index < b.tab_index;
            }
            return a.dom_order < b.dom_order;
        });
        std::vector<FocusHandle> out;
        out.reserve(sorted.size());
        for (const auto& s : sorted) {
            out.push_back(s.handle);
        }
        return out;
    }

    bool focus_next() {
        const auto ring = ordered_tab_stops();
        if (ring.empty()) {
            return false;
        }
        auto it = std::find(ring.begin(), ring.end(), focused_);
        if (it == ring.end()) {
            focus(ring.front(), true);
        } else {
            const std::size_t idx = static_cast<std::size_t>(std::distance(ring.begin(), it));
            focus(ring[(idx + 1) % ring.size()], true);
        }
        return true;
    }

    bool focus_prev() {
        const auto ring = ordered_tab_stops();
        if (ring.empty()) {
            return false;
        }
        auto it = std::find(ring.begin(), ring.end(), focused_);
        if (it == ring.end()) {
            focus(ring.back(), true);
        } else {
            const std::size_t idx = static_cast<std::size_t>(std::distance(ring.begin(), it));
            focus(ring[(idx + ring.size() - 1) % ring.size()], true);
        }
        return true;
    }

    void focus(FocusHandle handle, bool visible = false) noexcept {
        focused_ = handle;
        focus_visible_ = visible;
    }

    void blur() noexcept {
        focused_ = {};
        focus_visible_ = false;
    }

    void set_focus_visible(bool visible) noexcept { focus_visible_ = visible; }
    bool is_focus_visible() const noexcept { return focus_visible_; }

    FocusHandle focused() const noexcept { return focused_; }

    bool is_focused(FocusHandle handle) const noexcept { return handle.valid() && focused_ == handle; }
    bool is_focus_visible(FocusHandle handle) const noexcept { return is_focused(handle) && focus_visible_; }

    bool contains_focused(FocusHandle ancestor) const noexcept {
        if (!ancestor.valid() || !focused_.valid()) {
            return false;
        }
        FocusHandle cur = focused_;
        for (int depth = 0; depth < 128 && cur.valid(); ++depth) {
            if (cur == ancestor) {
                return true;
            }
            const auto it = parent_of_.find(cur);
            if (it == parent_of_.end()) {
                break;
            }
            cur = it->second;
        }
        return false;
    }

    std::vector<FocusHandle> active_bubble_chain() const {
        std::vector<FocusHandle> chain;
        FocusHandle cur = focused_;
        for (int depth = 0; depth < 128 && cur.valid(); ++depth) {
            chain.push_back(cur);
            const auto it = parent_of_.find(cur);
            if (it == parent_of_.end()) {
                break;
            }
            cur = it->second;
        }
        return chain;
    }

private:
    struct TabStopEntry {
        FocusHandle handle{};
        std::int32_t tab_index = 0;
        std::uint32_t dom_order = 0;
    };

    std::uint64_t next_id_ = 0;
    std::uint32_t next_dom_order_ = 0;
    FocusHandle focused_{};
    FocusHandle trap_{};
    bool focus_visible_ = false;
    std::vector<FocusHandle> stack_;
    std::vector<TabStopEntry> tab_stops_;
    std::unordered_map<FocusHandle, FocusHandle, FocusHandleHash> parent_of_;
};

// Focused text input handler protocol (GPUI `EntityInputHandler`).
class TextInputHandler {
public:
    virtual ~TextInputHandler() = default;

    virtual bool handle_key_down(const KeyDownEvent& event, Window& window, App& app) = 0;
    virtual void handle_ime(const ImeEvent& event, Window& window, App& app) = 0;
    virtual std::optional<Bounds<Pixels>> caret_bounds(Window& window, App& app) = 0;
    virtual bool accepts_tab() const noexcept { return false; }
};

template <typename T>
class EntityInputHandler final : public TextInputHandler {
public:
    explicit EntityInputHandler(Entity<T> entity, bool accepts_tab_key = false) noexcept
        : entity_(std::move(entity)), accepts_tab_(accepts_tab_key) {}

    bool handle_key_down(const KeyDownEvent& event, Window& window, App& app) override {
        if (!entity_.valid()) {
            return false;
        }
        return entity_.update(app, [&](T& model, Context<T>& cx) -> bool {
            return model.handle_key_down(event, window, cx);
        });
    }

    void handle_ime(const ImeEvent& event, Window& window, App& app) override {
        if (!entity_.valid()) {
            return;
        }
        entity_.update(app, [&](T& model, Context<T>& cx) {
            if constexpr (requires { model.handle_ime(event, window, cx); }) {
                model.handle_ime(event, window, cx);
            }
        });
    }

    std::optional<Bounds<Pixels>> caret_bounds(Window& window, App& app) override {
        if (!entity_.valid()) {
            return std::nullopt;
        }
        const T& model = entity_.read(app);
        if constexpr (requires { model.caret_bounds(window); }) {
            return model.caret_bounds(window);
        } else {
            return std::nullopt;
        }
    }

    bool accepts_tab() const noexcept override { return accepts_tab_; }

private:
    Entity<T> entity_;
    bool accepts_tab_ = false;
};

template <typename T>
std::shared_ptr<TextInputHandler> make_entity_input_handler(Entity<T> entity, bool accepts_tab_key = false) {
    return std::make_shared<EntityInputHandler<T>>(std::move(entity), accepts_tab_key);
}

struct InputHandlerEntry {
    FocusHandle focus_handle{};
    std::shared_ptr<TextInputHandler> handler;
};

struct KeyStroke {
    std::string key;
    Modifiers modifiers{};

    bool operator==(const KeyStroke&) const noexcept = default;

    static KeyStroke parse(std::string_view spec) {
        KeyStroke out;
        std::size_t start = 0;
        while (start < spec.size()) {
            std::size_t dash = spec.find('-', start);
            std::string token(
                spec.substr(start, dash == std::string_view::npos ? spec.size() - start : dash - start));
            std::transform(token.begin(), token.end(), token.begin(), [](unsigned char c) {
                return static_cast<char>(std::tolower(c));
            });

            if (token == "ctrl" || token == "control") {
                out.modifiers.control = true;
            } else if (token == "shift") {
                out.modifiers.shift = true;
            } else if (token == "alt" || token == "opt") {
                out.modifiers.alt = true;
            } else if (token == "cmd" || token == "win" || token == "super") {
                out.modifiers.platform = true;
            } else if (!token.empty()) {
                out.key = std::move(token);
            }

            if (dash == std::string_view::npos) {
                break;
            }
            start = dash + 1;
        }
        return out;
    }

    static KeyStroke from_event(const KeyDownEvent& ev) {
        KeyStroke ks;
        ks.key = ev.key;
        std::transform(ks.key.begin(), ks.key.end(), ks.key.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        ks.modifiers = ev.modifiers;
        return ks;
    }
};

class KeyContext {
public:
    void add(std::string tag) { tags_.insert(std::move(tag)); }
    bool has(std::string_view tag) const { return tags_.contains(std::string{tag}); }

    bool matches(std::string_view expr) const {
        auto trim = [](std::string_view s) {
            while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
            while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
            return s;
        };

        expr = trim(expr);
        if (expr.empty()) {
            return true;
        }

        std::size_t pos = 0;
        while (pos < expr.size()) {
            const std::size_t sep = expr.find("&&", pos);
            std::string_view term =
                trim(expr.substr(pos, sep == std::string_view::npos ? expr.size() - pos : sep - pos));
            bool negate = false;
            if (!term.empty() && term.front() == '!') {
                negate = true;
                term = trim(term.substr(1));
            }
            const bool present = has(term);
            if (negate ? present : !present) {
                return false;
            }
            if (sep == std::string_view::npos) {
                break;
            }
            pos = sep + 2;
        }
        return true;
    }

private:
    std::unordered_set<std::string> tags_;
};

class Keymap {
public:
    template <typename Action>
    void bind(std::string_view stroke_spec, std::string context_expr = {}) {
        bindings_.push_back(Binding{
            KeyStroke::parse(stroke_spec),
            std::move(context_expr),
            std::type_index(typeid(Action))});
    }

    std::optional<std::type_index> match(const KeyStroke& stroke, const KeyContext& context) const {
        for (auto it = bindings_.rbegin(); it != bindings_.rend(); ++it) {
            if (it->stroke == stroke && context.matches(it->context_expr)) {
                return it->action_type;
            }
        }
        return std::nullopt;
    }

private:
    struct Binding {
        KeyStroke stroke;
        std::string context_expr;
        std::type_index action_type;
    };

    std::vector<Binding> bindings_;
};

struct ActionHandlerEntry {
    FocusHandle focus_handle{};
    std::type_index action_type;
    std::function<bool(Window&, App&)> invoke;
};

} // namespace cgui
