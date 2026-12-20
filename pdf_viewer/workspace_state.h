#pragma once

#include "book.h"
#include <QJsonArray>
#include <QMap>
#include <QStringList>
#include <functional>

namespace persistence {
// The codec is independent of widgets, database writes and file availability.
// Paths are portable storage paths (absolute, ~/..., or @canvas).
QString store_path(const std::wstring& path, const QString& home, const QString& canvas);
std::wstring restore_path(QString path, const QString& home, const QString& canvas);
QJsonObject view_to_json(const OpenedBookState& view);
std::optional<OpenedBookState> view_from_json(const QJsonValue& value);
bool same_view(const OpenedBookState& a, const OpenedBookState& b);
bool valid_view(const OpenedBookState& view);

struct PaneSnapshot {
    QString path;
    OpenedBookState view{1.0f, 0.0f, 0.0f};
    QMap<QString, OpenedBookState> tab_views;
    QJsonObject navigation_history;
    QStringList recent_tabs;
    QJsonObject extra;
    QMap<QString, OpenedBookState> reading_views() const;
};

struct WorkspaceSnapshot {
    QStringList tabs;
    QStringList recent_tabs;
    std::vector<PaneSnapshot> panes;
    int focus = 0;
    Qt::Orientation orientation = Qt::Horizontal;
    double split_fraction = 0.5;
    QJsonObject extra;

    QJsonObject to_json() const;
    static std::optional<WorkspaceSnapshot> from_json(const QJsonObject& json, QString& error);
    // Filter missing documents without touching the source snapshot. The caller
    // supplies availability and creates the canvas only if restoration needs it.
    WorkspaceSnapshot available(const std::function<bool(const QString&)>& exists) const;
    bool needs_canvas() const;
};

// Three-way merge: only changes made since this window's baseline are applied.
// Membership, active PDFs, layout, MRU and saved stops require explicit saving.
void merge_reading_state(WorkspaceSnapshot& saved, const WorkspaceSnapshot& live,
    const std::optional<WorkspaceSnapshot>& baseline);
bool same_reading_state(const WorkspaceSnapshot& a, const WorkspaceSnapshot& b);
}
