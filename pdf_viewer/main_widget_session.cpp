// Application boundary for session persistence. Storage codecs never reach into widgets.
#include "main_widget.h"
#include "session_store.h"
#include "document.h"
#include "document_view.h"
#include "blank_canvas.h"
extern std::vector<MainWidget*> windows;
extern Path last_opened_file_address_path;
extern bool RESTORE_ALL_WINDOWS_ON_STARTUP;

void MainWidget::persist(bool persist_drawings) {
    if (split_owner_) { split_owner_->persist(persist_drawings); return; }
    // Collect model snapshots first; disk writes never call back into widgets.
    std::vector<MainWidget*> owners;
    if (RESTORE_ALL_WINDOWS_ON_STARTUP) {
        for (auto window : windows) if (!window->split_owner_) owners.push_back(window);
    } else owners.push_back(this);
    std::vector<WindowState> session;
    for (auto owner : owners) {
        for (auto pane : {owner, owner->split_pane_.data()})
            if (pane) pane->main_document_view->persist(persist_drawings);
        QString error;
        if (!owner->persist_workspace_reading_state(error))
            qWarning("Could not save workspace reading state: %s", qPrintable(error));
        if (owner->doc()) session.push_back(owner->session_snapshot());
    }
    // An empty single-window instance must not erase the previous document.
    if (!RESTORE_ALL_WINDOWS_ON_STARTUP && session.empty()) return;
    persistence::SessionStore store(QString::fromStdWString(last_opened_file_address_path.get_path()));
    QString error;
    if (!store.save(session, RESTORE_ALL_WINDOWS_ON_STARTUP, error))
        qWarning("Could not save session: %s", qPrintable(error));
}

WindowState MainWidget::session_snapshot() {
    auto owner = tab_owner();
    WindowState result;
    result.geometry_hex = owner->saveGeometry().toHex().toStdString();
    result.tabs = owner->window_tabs.paths();
    result.active_tab = owner->active_pane()->get_current_tab_index();
    auto active = owner->active_pane();
    if (active->doc() && is_blank_canvas(active->doc()->get_path())) {
        result.active_tab = int(result.tabs.size());
        result.tabs.push_back(active->doc()->get_path());
    }
    result.recent_tabs = owner->window_tabs.recent_paths();
    // Capture never ends Ctrl+Tab or persists documents as a side effect.
    result.layout = owner->workspace_snapshot().to_json();
    result.layout["workspace_name"] = owner->workspace_name_;
    return result;
}

std::wstring MainWidget::get_current_tabs_file_names() {
    return QString::fromUtf8(persistence::encode_window(session_snapshot(), false)).toStdWString();
}
