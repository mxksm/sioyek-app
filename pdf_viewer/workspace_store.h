#pragma once
#include "workspace_state.h"
#include "blank_canvas.h"
#include <functional>
#include <QJsonDocument>

namespace persistence {
struct WorkspaceSummary {
    QString name; // Empty denotes the automatic recovery entry.
    int tabs = 0;
    int panes = 0;
    QJsonObject snapshot;
};
// Owns the on-disk catalog; callers never implement their own JSON mutations.
class WorkspaceStore {
    QString path_;
public:
    explicit WorkspaceStore(QString path) : path_(std::move(path)) {}
    bool read(QJsonObject& catalog, QString& error) const;
    bool list(std::vector<WorkspaceSummary>& entries, QString& error) const;
    bool update(const std::function<bool(QJsonObject&, QString&)>& edit, QString& error) const;
    bool save(const QString& name, const WorkspaceSnapshot& snapshot, QString& error) const;
    std::optional<WorkspaceSnapshot> load(const QString& name, QString& restored_name, QString& error) const;
    bool save_previous(const WorkspaceSnapshot& snapshot, const QString& name, QString& error) const;
    bool save_reading(const QString& name, const WorkspaceSnapshot& live,
        const std::optional<WorkspaceSnapshot>& baseline, QString& error) const;
    bool mark_used(const QString& name, QString& error) const;
    bool remove(const QString& name, QString& error) const;
    static bool valid_name(const QString& name, QString& error);
};
}

// Resolve per-process paths at the application boundary, including isolated tests.
inline QString workspace_store_path() {
    return QDir(QString::fromStdWString(standard_data_path.get_path())).filePath("workspaces.json");
}
inline persistence::WorkspaceStore workspace_store() { return persistence::WorkspaceStore(workspace_store_path()); }
// Raw catalog access remains useful for diagnostics and migration fixtures.
inline bool read_workspace_store(QJsonObject& store, QString& error) { return workspace_store().read(store, error); }
inline bool update_workspace_store(const std::function<void(QJsonObject&)>& edit, QString& error) {
    return workspace_store().update([&](QJsonObject& store, QString&) { edit(store); return true; }, error);
}
