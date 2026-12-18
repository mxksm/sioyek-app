#include "workspace_store.h"
#include "persistent_file.h"
#include <QFileInfo>
#include <QJsonParseError>

namespace persistence {
namespace {
bool decode_catalog(const QByteArray& bytes, QJsonObject& catalog, QString& error) {
    QJsonParseError parse;
    const auto json = QJsonDocument::fromJson(bytes, &parse);
    if (parse.error != QJsonParseError::NoError || !json.isObject() ||
        json.object()["version"].toInt() != 1 || !json.object()["workspaces"].isObject()) {
        error = "Cannot read workspaces.json: invalid or unsupported workspace data.";
        return false;
    }
    catalog = json.object();
    return true;
}
void promote_workspace(QJsonObject& catalog, const QString& name) {
    auto recent = catalog["recent_workspaces"].toArray();
    for (int i = recent.size()-1; i >= 0; --i)
        if (recent[i].toString() == name) recent.removeAt(i);
    recent.prepend(name);
    catalog["recent_workspaces"] = recent;
}
QJsonObject empty_catalog() { return {{"version", 1}, {"workspaces", QJsonObject()}}; }
}
bool WorkspaceStore::read(QJsonObject& catalog, QString& error) const {
    QByteArray bytes;
    if (!read_file(path_, bytes, error)) return false;
    if (!QFileInfo::exists(path_)) { catalog = empty_catalog(); return true; }
    return decode_catalog(bytes, catalog, error);
}
bool WorkspaceStore::list(std::vector<WorkspaceSummary>& entries, QString& error) const {
    QJsonObject catalog;
    if (!read(catalog, error)) return false;
    entries.clear();
    auto append = [&](const QString& name, const QJsonObject& snapshot) {
        entries.push_back({name, int(snapshot["tabs"].toArray().size()), int(snapshot["panes"].toArray().size()), snapshot});
    };
    if (catalog["previous"].isObject()) append({}, catalog["previous"].toObject());
    auto named = catalog["workspaces"].toObject();
    for (const auto& value : catalog["recent_workspaces"].toArray()) {
        const auto name = value.toString();
        if (named.contains(name)) append(name, named.take(name).toObject());
    }
    // Older catalogs have no usage order; retain alphabetical order for those entries.
    for (auto it = named.begin(); it != named.end(); ++it) append(it.key(), it.value().toObject());
    return true;
}
bool WorkspaceStore::update(const std::function<bool(QJsonObject&, QString&)>& edit, QString& error) const {
    return update_file(path_, [&](QByteArray& bytes, QString& failure) {
        auto catalog = empty_catalog();
        // An existing empty/corrupt file is not a new store. Never overwrite it.
        if (QFileInfo::exists(path_) && !decode_catalog(bytes, catalog, failure)) return false;
        const auto before = catalog;
        if (!edit(catalog, failure)) return false;
        if (catalog != before) bytes = QJsonDocument(catalog).toJson();
        return true;
    }, error);
}
bool WorkspaceStore::valid_name(const QString& name, QString& error) {
    if (name.isEmpty() || name.size() > 120 || name.contains('\n') || name.contains('\r')) {
        error = "Use a workspace name of 1–120 characters on one line.";
        return false;
    }
    return true;
}
bool WorkspaceStore::save(const QString& name, const WorkspaceSnapshot& snapshot, QString& error) const {
    if (!valid_name(name, error)) return false;
    if (!WorkspaceSnapshot::from_json(snapshot.to_json(), error)) return false;
    return update([&](QJsonObject& catalog, QString&) {
        auto named = catalog["workspaces"].toObject();
        named[name] = snapshot.to_json();
        catalog["workspaces"] = named;
        promote_workspace(catalog, name);
        return true;
    }, error);
}
std::optional<WorkspaceSnapshot> WorkspaceStore::load(const QString& name, QString& restored_name, QString& error) const {
    QJsonObject catalog;
    if (!read(catalog, error)) return {};
    // Materialize a value; operator[] on the temporary workspaces object returns
    // a reference that would otherwise dangle at the end of this statement.
    const QJsonValue target = name.isEmpty() ? catalog["previous"] : catalog["workspaces"].toObject()[name];
    if (!target.isObject()) { error = "Workspace not found."; return {}; }
    auto result = WorkspaceSnapshot::from_json(target.toObject(), error);
    if (result) restored_name = name.isEmpty() ? catalog["previous_name"].toString() : name;
    return result;
}
bool WorkspaceStore::save_previous(const WorkspaceSnapshot& snapshot, const QString& name, QString& error) const {
    return update([&](QJsonObject& catalog, QString&) {
        catalog["previous"] = snapshot.to_json();
        catalog["previous_name"] = name;
        return true;
    }, error);
}
bool WorkspaceStore::save_reading(const QString& name, const WorkspaceSnapshot& live,
    const std::optional<WorkspaceSnapshot>& baseline, QString& error) const {
    return update([&](QJsonObject& catalog, QString& failure) {
        auto named = catalog["workspaces"].toObject();
        if (!named.contains(name)) return true; // Another window deleted it.
        auto saved = WorkspaceSnapshot::from_json(named[name].toObject(), failure);
        if (!saved) return false;
        merge_reading_state(*saved, live, baseline);
        named[name] = saved->to_json();
        catalog["workspaces"] = named;
        return true;
    }, error);
}
bool WorkspaceStore::mark_used(const QString& name, QString& error) const {
    if (name.isEmpty()) return true;
    return update([&](QJsonObject& catalog, QString&) {
        if (catalog["workspaces"].toObject().contains(name)) promote_workspace(catalog, name);
        return true;
    }, error);
}
bool WorkspaceStore::remove(const QString& name, QString& error) const {
    return update([&](QJsonObject& catalog, QString&) {
        if (name.isEmpty()) {
            catalog.remove("previous");
            catalog.remove("previous_name");
        } else {
            auto named = catalog["workspaces"].toObject();
            named.remove(name);
            catalog["workspaces"] = named;
            auto recent = catalog["recent_workspaces"].toArray();
            for (int i = recent.size()-1; i >= 0; --i)
                if (recent[i].toString() == name) recent.removeAt(i);
            catalog["recent_workspaces"] = recent;
            if (catalog["previous_name"].toString() == name) catalog.remove("previous_name");
        }
        return true;
    }, error);
}
}
