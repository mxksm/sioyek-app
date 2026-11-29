#pragma once
#include <QByteArray>
#include <QJsonObject>
#include <QString>
#include <string>
#include <vector>

struct WindowState {
    std::string geometry_hex;
    std::vector<std::wstring> tabs;
    std::vector<std::wstring> recent_tabs;
    QJsonObject layout;
    int active_tab = 0;
    int selected_tab() const { return active_tab >= 0 && active_tab < int(tabs.size()) ? active_tab : 0; }
};

namespace persistence {
// One codec serves both startup modes and every writer. The existing text
// envelope and embedded layout JSON stay compatible with older saved sessions.
QByteArray encode_window(const WindowState& window, bool include_geometry);
QByteArray encode_session(const std::vector<WindowState>& windows, bool include_geometry = true);
std::vector<WindowState> decode_session(const QByteArray& bytes);
class SessionStore {
    QString path_;
public:
    explicit SessionStore(QString path) : path_(std::move(path)) {}
    bool read(std::vector<WindowState>& windows, QString& error) const;
    bool save(const std::vector<WindowState>& windows, bool include_geometry, QString& error) const;
};
}
