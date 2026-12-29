#include "workspace_state.h"
#include <QDir>
#include <QFileInfo>
#include <cmath>
#include <QRegularExpression>

namespace persistence {
static bool canvas_token(const QString& path) {
    static const QRegularExpression local("^@canvas/[a-f0-9]{64}$");
    return path == "@canvas" || local.match(path).hasMatch();
}
QString store_path(const std::wstring& path, const QString& home, const QString& canvas) {
    auto text = QString::fromStdWString(path);
    if (QDir::cleanPath(text) == QDir::cleanPath(canvas)) return "@canvas";
    const auto folder = QFileInfo(canvas).dir().filePath("local/");
    if (text.startsWith(folder) && text.endsWith(".pdf")) {
        const auto token = "@canvas/" + text.mid(folder.size()).chopped(4);
        if (canvas_token(token)) return token;
    }
    if (text.startsWith(home + '/')) text.replace(0, home.size(), "~");
    return text;
}
std::wstring restore_path(QString path, const QString& home, const QString& canvas) {
    if (path == "@canvas") return canvas.toStdWString();
    if (canvas_token(path)) return QFileInfo(canvas).dir().filePath("local/" + path.mid(8) + ".pdf").toStdWString();
    if (path.startsWith("~/")) path.replace(0, 1, home);
    return path.toStdWString();
}
QJsonObject view_to_json(const OpenedBookState& view) {
    QJsonObject result{{"zoom", view.zoom_level}, {"x", view.offset_x}, {"y", view.offset_y}};
    if (view.presentation_page) result["presentation_page"] = *view.presentation_page;
    return result;
}
std::optional<OpenedBookState> view_from_json(const QJsonValue& value) {
    if (!value.isObject()) return {};
    const auto object = value.toObject();
    for (const auto key : {"zoom", "x", "y"})
        if (!object[key].isDouble() || !std::isfinite(object[key].toDouble())) return {};
    const double zoom = object["zoom"].toDouble();
    if (zoom <= 0 || zoom > 10000 || std::abs(object["x"].toDouble()) > 1e9 ||
        std::abs(object["y"].toDouble()) > 1e9) return {};
    OpenedBookState state{float(zoom), float(object["x"].toDouble()), float(object["y"].toDouble())};
    if (object["presentation_page"].isDouble() && object["presentation_page"].toInt(-1) >= 0)
        state.presentation_page = object["presentation_page"].toInt();
    return state;
}
bool same_view(const OpenedBookState& a, const OpenedBookState& b) {
    return a.zoom_level == b.zoom_level && a.offset_x == b.offset_x && a.offset_y == b.offset_y &&
        a.presentation_page == b.presentation_page;
}
bool valid_view(const OpenedBookState& view) {
    return std::isfinite(view.zoom_level) && std::isfinite(view.offset_x) && std::isfinite(view.offset_y) &&
        view.zoom_level > 0 && view.zoom_level <= 10000 && std::abs(view.offset_x) <= 1e9 && std::abs(view.offset_y) <= 1e9;
}
QMap<QString, OpenedBookState> PaneSnapshot::reading_views() const {
    auto result = tab_views;
    result[path] = view;
    return result;
}
QJsonObject WorkspaceSnapshot::to_json() const {
    auto result = extra;
    QJsonArray views;
    for (const auto& pane : panes) {
        auto item = pane.extra;
        QJsonArray states;
        for (const auto& path : tabs) {
            const auto found = pane.tab_views.constFind(path);
            if (found != pane.tab_views.cend())
                states.append(QJsonObject{{"path", path}, {"view", view_to_json(*found)}});
        }
        item["path"] = pane.path;
        item["view"] = view_to_json(pane.view);
        item["tab_views"] = states;
        item["navigation_history"] = pane.navigation_history;
        item["recent_tabs"] = QJsonArray::fromStringList(pane.recent_tabs);
        views.append(item);
    }
    result["tabs"] = QJsonArray::fromStringList(tabs);
    result["recent_tabs"] = QJsonArray::fromStringList(recent_tabs);
    result["panes"] = views;
    result["focus"] = focus;
    result["split_fraction"] = split_fraction;
    result["split_layout"] = orientation == Qt::Vertical ? "stacked" : "side_by_side";
    return result;
}
std::optional<WorkspaceSnapshot> WorkspaceSnapshot::from_json(const QJsonObject& json, QString& error) {
    error.clear();
    auto invalid = [&](const QString& reason) -> std::optional<WorkspaceSnapshot> { error = reason; return {}; };
    if (!json["tabs"].isArray() || !json["panes"].isArray()) return invalid("Invalid workspace layout.");
    const auto pane_items = json["panes"].toArray();
    if (pane_items.size() < 1 || pane_items.size() > 2) return invalid("A workspace must contain one or two panes.");
    WorkspaceSnapshot result;
    result.extra = json;
    for (const auto& item : json["tabs"].toArray()) {
        const auto path = item.toString();
        if (!item.isString() || path.isEmpty() || path == "@canvas" || result.tabs.contains(path))
            return invalid("Invalid workspace tab list.");
        if (!path.startsWith("~/") && !QFileInfo(path).isAbsolute())
            return invalid("Invalid workspace PDF path: " + path);
        result.tabs.append(path);
    }
    for (const auto& item : pane_items) {
        const auto object = item.toObject();
        PaneSnapshot pane;
        pane.extra = object;
        pane.path = object["path"].toString();
        const auto view = view_from_json(object["view"]);
        if ((!result.tabs.contains(pane.path) && !canvas_token(pane.path)) || !view)
            return invalid("Invalid workspace pane.");
        pane.view = *view;
        for (const auto& entry : object["tab_views"].toArray()) {
            const auto tab = entry.toObject();
            const auto path = tab["path"].toString();
            const auto state = view_from_json(tab["view"]);
            if (!result.tabs.contains(path) || !state) return invalid("Invalid saved tab position.");
            pane.tab_views[path] = *state;
        }
        pane.navigation_history = object["navigation_history"].toObject();
        for (const auto& entry : object["recent_tabs"].toArray()) {
            const auto path = entry.toString();
            if ((result.tabs.contains(path) || canvas_token(path)) && !pane.recent_tabs.contains(path)) pane.recent_tabs.append(path);
        }
        result.panes.push_back(std::move(pane));
    }
    for (const auto& item : json["recent_tabs"].toArray()) {
        const auto path = item.toString();
        if ((result.tabs.contains(path) || canvas_token(path)) && !result.recent_tabs.contains(path)) result.recent_tabs.append(path);
    }
    result.focus = result.panes.size() == 2 && json["focus"].toInt() == 1 ? 1 : 0;
    result.orientation = json["split_layout"].toString() == "stacked" ? Qt::Vertical : Qt::Horizontal;
    const double fraction = json["split_fraction"].toDouble(0.5);
    result.split_fraction = std::isfinite(fraction) ? std::clamp(fraction, 0.05, 0.95) : 0.5;
    return result;
}
WorkspaceSnapshot WorkspaceSnapshot::available(const std::function<bool(const QString&)>& exists) const {
    auto result = *this;
    result.tabs.clear();
    result.recent_tabs.clear();
    for (const auto& path : tabs) if (exists(path)) result.tabs.append(path);
    for (const auto& path : recent_tabs) if (result.tabs.contains(path) || canvas_token(path)) result.recent_tabs.append(path);
    for (auto& pane : result.panes) {
        pane.recent_tabs.removeIf([&](const auto& path) { return !result.tabs.contains(path) && !canvas_token(path); });
        for (auto it = pane.tab_views.begin(); it != pane.tab_views.end();) {
            if (!result.tabs.contains(it.key())) it = pane.tab_views.erase(it);
            else ++it;
        }
        if (!canvas_token(pane.path) && !result.tabs.contains(pane.path)) {
            pane.path = "@canvas";
            pane.view = {1.0f, 0.0f, 0.0f};
        }
    }
    return result;
}
bool WorkspaceSnapshot::needs_canvas() const {
    return std::any_of(panes.begin(), panes.end(), [](const PaneSnapshot& pane) { return pane.path == "@canvas"; });
}
bool same_reading_state(const WorkspaceSnapshot& a, const WorkspaceSnapshot& b) {
    if (a.tabs != b.tabs || a.panes.size() != b.panes.size() || a.focus != b.focus ||
        a.orientation != b.orientation || a.split_fraction != b.split_fraction) return false;
    for (size_t i = 0; i < a.panes.size(); ++i) {
        if (a.panes[i].path != b.panes[i].path) return false;
        const auto first = a.panes[i].reading_views(), second = b.panes[i].reading_views();
        if (first.size() != second.size()) return false;
        for (auto it = first.cbegin(); it != first.cend(); ++it) {
            const auto other = second.constFind(it.key());
            if (other == second.cend() || !same_view(*it, *other)) return false;
        }
    }
    return true;
}
void merge_reading_state(WorkspaceSnapshot& saved, const WorkspaceSnapshot& live,
    const std::optional<WorkspaceSnapshot>& baseline) {
    QStringList order, previous_order;
    for (const auto& path : live.tabs) if (saved.tabs.contains(path)) order.append(path);
    if (baseline) for (const auto& path : baseline->tabs) if (order.contains(path)) previous_order.append(path);
    if (order != previous_order) {
        int next = 0;
        for (auto& path : saved.tabs) if (order.contains(path)) path = order[next++];
    }
    // Only resize when this window changed the split. A background window
    // saving a scroll must not undo another window's layout.
    if (live.panes.empty() || saved.panes.empty()) return;
    const bool resized = !baseline || baseline->panes.size() != live.panes.size();
    if (resized && live.panes.size() != saved.panes.size()) {
        if (live.panes.size() == 1) {
            saved.panes.resize(1);
        } else {
            // A temporary PDF cannot become part of a saved workspace.
            // Seed the new pane with a valid fallback until a saved tab is selected.
            PaneSnapshot second;
            second.path = saved.panes.front().path;
            second.view = saved.panes.front().view;
            saved.panes.push_back(std::move(second));
        }
    }
    if (saved.panes.size() == live.panes.size()) {
        if (resized || live.focus != baseline->focus) saved.focus = live.focus;
        const bool reoriented = resized || live.orientation != baseline->orientation;
        if (reoriented) saved.orientation = live.orientation;
        if (reoriented || live.split_fraction != baseline->split_fraction)
            saved.split_fraction = live.split_fraction;
    }
    for (size_t i = 0; i < saved.panes.size() && i < live.panes.size(); ++i) {
        auto& pane = saved.panes[i];
        auto views = pane.reading_views();
        const auto& selected = live.panes[i];
        if ((resized || selected.path != baseline->panes[i].path) &&
            (saved.tabs.contains(selected.path) || canvas_token(selected.path)) && valid_view(selected.view)) {
            pane.path = selected.path;
            if (!views.contains(pane.path)) views[pane.path] = selected.view;
        }
        const auto current = live.panes[i].reading_views();
        const auto old = baseline && i < baseline->panes.size() ? baseline->panes[i].reading_views() : QMap<QString, OpenedBookState>();
        for (auto it = current.cbegin(); it != current.cend(); ++it) {
            if (!valid_view(*it)) continue;
            const auto previous = old.constFind(it.key());
            if (previous != old.cend() && same_view(*it, *previous)) continue;
            if (saved.tabs.contains(it.key()) || (canvas_token(it.key()) && pane.path == it.key())) views[it.key()] = *it;
        }
        pane.tab_views.clear();
        for (const auto& path : saved.tabs) if (views.contains(path)) pane.tab_views[path] = views[path];
        if (views.contains(pane.path)) pane.view = views[pane.path];
    }
}
}
