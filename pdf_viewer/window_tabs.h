#pragma once
#include <algorithm>
#include <optional>
#include <string>
#include <vector>

// Each window owns its order and view states; documents/annotations remain shared.
template<class State> class WindowTabs {
    struct Tab { std::wstring path; std::optional<State> state; };
    std::vector<Tab> entries;
    int selected = -1;
    std::vector<std::wstring> recent;
    // Independent alternate-tab stacks. Window focus and Ctrl+Tab still use recent.
    std::vector<std::wstring> pane_recent[2];
    std::vector<std::wstring> cycle_order;
    int cycle_index = 0;
    bool selected_during_cycle = false;
    bool registered(const std::wstring& path) const {
        return std::find(recent.begin(), recent.end(), path) != recent.end();
    }
    void promote(const std::wstring& path) {
        recent.erase(std::remove(recent.begin(), recent.end(), path), recent.end());
        recent.insert(recent.begin(), path);
    }
public:
    void visit_pane(bool second, const std::wstring& path) {
        if (!registered(path)) return;
        auto& order = pane_recent[second];
        order.erase(std::remove(order.begin(), order.end(), path), order.end());
        order.insert(order.begin(), path);
    }
    std::wstring alternate(bool second, const std::wstring& current) const {
        for (const auto& path : pane_recent[second])
            if (path != current) return path;
        return {};
    }
    const std::vector<std::wstring>& pane_history(bool second) const { return pane_recent[second]; }
    void swap_pane_history() { pane_recent[0].swap(pane_recent[1]); }
    void reset_second_history() { pane_recent[1].clear(); }

    enum class Visit { Record, Preserve };
    const std::vector<std::wstring>& cycling_paths() const { return cycle_order; }
    int cycling_index() const { return cycle_order.empty() ? -1 : cycle_index; }
    void finish_cycle() {
        if (cycle_order.empty()) return;
        cycle_order.clear();
        if (selected_during_cycle && selected >= 0) promote(entries[selected].path);
        selected_during_cycle = false;
    }
    std::wstring cycle_recent(const std::wstring& current, bool backwards) {
        if (recent.empty()) return {};
        if (cycle_order.empty()) {
            const bool known = registered(current);
            if (known) promote(current);
            cycle_order = recent;
            cycle_index = known || backwards ? 0 : int(recent.size()) - 1;
        }
        const int count = int(cycle_order.size());
        cycle_index = (cycle_index + (backwards ? count - 1 : 1)) % count;
        return cycle_order[cycle_index];
    }
    int index(const std::wstring& path) const {
        for (int i = 0; i < int(entries.size()); ++i) if (entries[i].path == path) return i;
        return -1;
    }
    const std::vector<std::wstring>& recent_paths() const { return recent; }
    void restore_recent(const std::vector<std::wstring>& paths) {
        finish_cycle();
        std::vector<std::wstring> restored;
        auto append = [&](const std::wstring& path) {
            if (registered(path) && std::find(restored.begin(), restored.end(), path) == restored.end())
                restored.push_back(path);
        };
        for (const auto& path : paths) append(path);
        for (const auto& path : recent) append(path);
        recent = std::move(restored);
    }
    int active() const { return selected; }
    std::vector<std::wstring> paths() const {
        std::vector<std::wstring> result;
        for (const auto& tab : entries) result.push_back(tab.path);
        return result;
    }
    void add(const std::wstring& path, bool select = true) {
        if (path.empty()) return;
        int i = index(path);
        if (i < 0) {
            finish_cycle();
            i = int(entries.size()); entries.push_back({path, {}});
            recent.push_back(path);
        }
        if (select) {
            if (!cycle_order.empty() && cycle_order[cycle_index] != path) finish_cycle();
            selected = i;
            if (cycle_order.empty()) promote(path);
            else selected_during_cycle = true;
        }
    }
    // Canvases participate in switching without occupying a numbered slot.
    void select_hidden(const std::wstring& path, Visit visit = Visit::Record) {
        if (path.empty()) return;
        if (visit == Visit::Record) {
            finish_cycle();
            promote(path);
        } else if (!registered(path)) recent.push_back(path);
    }
    // Layout restoration can select an existing tab without inventing a visit.
    // This is deliberately separate from add(path, false), which only registers
    // membership and leaves the current selection untouched.
    void select(const std::wstring& path, Visit visit = Visit::Record) {
        if (visit == Visit::Record) { add(path); return; }
        add(path, false);
        const int i = index(path);
        if (i >= 0) selected = i;
    }
    void save(const std::wstring& path, const State& state) {
        int i = index(path);
        if (i >= 0) entries[i].state = state;
    }
    bool move(const std::wstring& path, int direction) {
        const int from = index(path);
        if (from < 0 || (direction != -1 && direction != 1)) return false;
        const int to = from + direction;
        if (to < 0 || to >= int(entries.size())) return false;
        std::swap(entries[from], entries[to]);
        if (selected == from) selected = to;
        else if (selected == to) selected = from;
        return true;
    }
    std::optional<State> state(const std::wstring& path) const {
        int i = index(path);
        return i < 0 ? std::optional<State>{} : entries[i].state;
    }
    void remove(const std::wstring& path) {
        int i = index(path);
        if (i < 0) return;
        finish_cycle();
        recent.erase(std::remove(recent.begin(), recent.end(), path), recent.end());
        for (auto& order : pane_recent)
            order.erase(std::remove(order.begin(), order.end(), path), order.end());
        entries.erase(entries.begin() + i);
        if (i < selected) --selected;
        else if (i == selected) {
            selected = -1;
            for (const auto& candidate : recent)
                if ((selected = index(candidate)) >= 0) break;
        }
    }
    void rename(const std::wstring& old_path, const std::wstring& new_path) {
        finish_cycle();
        int i = index(old_path);
        if (i >= 0) entries[i].path = new_path;
        for (auto& path : recent) if (path == old_path) path = new_path;
        for (auto& order : pane_recent)
            for (auto& path : order) if (path == old_path) path = new_path;
    }
};
