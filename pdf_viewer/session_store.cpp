#include "session_store.h"
#include "persistent_file.h"
#include <QJsonDocument>

namespace persistence {
QByteArray encode_window(const WindowState& window, bool include_geometry) {
    QByteArray bytes;
    if (include_geometry) bytes += "[window] " + QByteArray::fromStdString(window.geometry_hex) + '\n';
    bytes += "[active] " + QByteArray::number(window.selected_tab());
    for (const auto& path : window.recent_tabs) bytes += "\n[recent] " + QString::fromStdWString(path).toUtf8();
    for (const auto& path : window.tabs) bytes += '\n' + QString::fromStdWString(path).toUtf8();
    if (!window.layout.isEmpty()) bytes += "\n[layout] " + QJsonDocument(window.layout).toJson(QJsonDocument::Compact);
    return bytes;
}
QByteArray encode_session(const std::vector<WindowState>& windows, bool include_geometry) {
    QByteArray bytes;
    for (const auto& window : windows) {
        bytes += encode_window(window, include_geometry);
        bytes += '\n';
    }
    return bytes;
}
std::vector<WindowState> decode_session(const QByteArray& bytes) {
    std::vector<WindowState> windows;
    for (auto line : bytes.split('\n')) {
        if (line.endsWith('\r')) line.chop(1);
        if (line.isEmpty()) continue;
        if (line == "[window]" || line.startsWith("[window] ")) {
            windows.emplace_back();
            windows.back().geometry_hex = line.mid(9).toStdString();
            continue;
        }
        if (windows.empty()) windows.emplace_back();
        auto& window = windows.back();
        if (line.startsWith("[layout] ")) {
            window.layout = QJsonDocument::fromJson(line.mid(9)).object();
        } else if (line.startsWith("[recent] ")) {
            window.recent_tabs.push_back(QString::fromUtf8(line.mid(9)).toStdWString());
        } else if (line.startsWith("[active] ")) {
            bool ok = false;
            const int index = line.mid(9).toInt(&ok);
            window.active_tab = ok ? index : 0;
        } else if (!line.startsWith('[')) {
            window.tabs.push_back(QString::fromUtf8(line).toStdWString());
        }
        // Unknown metadata belongs to a newer reader, never a PDF tab.
    }
    return windows;
}
bool SessionStore::read(std::vector<WindowState>& windows, QString& error) const {
    QByteArray bytes;
    if (!read_file(path_, bytes, error)) return false;
    windows = decode_session(bytes);
    return true;
}
bool SessionStore::save(const std::vector<WindowState>& windows, bool include_geometry, QString& error) const {
    return write_file(path_, encode_session(windows, include_geometry), error);
}
}
