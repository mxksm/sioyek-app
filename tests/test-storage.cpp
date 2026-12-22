#include "../pdf_viewer/persistent_file.h"
#include "../pdf_viewer/workspace_store.h"
#include "../pdf_viewer/session_store.h"
#include "../pdf_viewer/window_tabs.h"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <QThread>
#include <QProcess>
#include <QJsonDocument>
#include <QFile>
#include <cassert>
#include <limits>
#include <iostream>
#include <memory>

using namespace persistence;
static QString error;
static QByteArray bytes(const QString& path) {
    QByteArray result; assert(read_file(path, result, error)); return result;
}
static WorkspaceSnapshot example() {
    WorkspaceSnapshot s;
    s.tabs = {"/a.pdf", "/b.pdf", "/c.pdf"};
    s.recent_tabs = {"/c.pdf", "/a.pdf", "/b.pdf"};
    s.focus = 1; s.orientation = Qt::Vertical; s.split_fraction = .35;
    for (auto path : {"/a.pdf", "/b.pdf"}) {
        PaneSnapshot pane;
        pane.path = path; pane.view = {1.5f, 12.0f, 400.0f};
        pane.view.presentation_page = 2;
        pane.tab_views["/a.pdf"] = pane.view;
        pane.tab_views["/b.pdf"] = {2.0f, 0.0f, 700.0f};
        pane.tab_views["/c.pdf"] = {1.0f, 0.0f, 100.0f};
        pane.navigation_history = {{"entries", QJsonArray{QJsonObject{{"path", "/a.pdf"}, {"zoom", 1}, {"x", 0}, {"y", 200}}}},
            {"current", 0}, {"sidebar_mode", 2}};
        s.panes.push_back(pane);
    }
    return s;
}
static void test_sessions() {
    auto s = decode_session("/a.pdf\n/b.pdf\n");
    assert(s.size() == 1 && s[0].tabs.size() == 2 && s[0].selected_tab() == 0);
    s = decode_session("[window] abc\r\n[active] 1\r\n/a.pdf\r\n/b.pdf\r\n[window] def\n/c.pdf\n");
    assert(s.size() == 2 && s[0].geometry_hex == "abc" && s[1].geometry_hex == "def");
    assert(s[0].selected_tab() == 1 && s[0].tabs[1] == L"/b.pdf");
    for (const auto invalid : {"-1", "999", "invalid", "1oops"}) {
        s = decode_session(QByteArray("[active] ") + invalid + "\n/a.pdf\n/b.pdf\n");
        assert(s[0].selected_tab() == 0 && s[0].tabs.size() == 2);
    }
    WindowState w;
    w.tabs = {L"/Users/α/Documents/a file.pdf", L"/b.pdf"}; w.active_tab = 1;
    w.geometry_hex = "ab1234"; w.recent_tabs = {w.tabs[1], w.tabs[0]};
    w.layout = example().to_json(); w.layout["workspace_name"] = "数学 / topology";
    for (bool geometry : {false, true}) {
        s = decode_session(encode_session({w}, geometry));
        assert(s.size() == 1 && s[0].tabs == w.tabs && s[0].recent_tabs == w.recent_tabs);
        assert(s[0].layout == w.layout && s[0].selected_tab() == 1);
        assert(s[0].geometry_hex == (geometry ? w.geometry_hex : ""));
    }
    s = decode_session("[future-metadata] ignored\n[layout] broken\n/a.pdf\n");
    assert(s.size() == 1 && s[0].tabs == std::vector<std::wstring>{L"/a.pdf"} && s[0].layout.isEmpty());
    assert(decode_session("").empty());
    std::cout << "PASS: legacy/current sessions, Unicode, CRLF, bad selection, metadata and both startup modes\n";
}
static void test_codec() {
    auto s = example();
    s.extra["future_field"] = "preserve me"; s.panes[0].extra["future_pane_field"] = 42;
    const auto json = s.to_json();
    const auto decoded = WorkspaceSnapshot::from_json(json, error);
    assert(decoded && decoded->to_json() == json);
    auto legacy = json; legacy.remove("split_layout"); legacy.remove("recent_tabs");
    const auto old = WorkspaceSnapshot::from_json(legacy, error);
    assert(old && old->orientation == Qt::Horizontal && old->recent_tabs.empty());
    for (const auto& bad : {QJsonObject(), QJsonObject{{"tabs", QJsonArray()}, {"panes", QJsonArray()}}})
        assert(!WorkspaceSnapshot::from_json(bad, error));
    for (const auto bad_path : {"", "relative.pdf", "@canvas"}) {
        auto invalid = json; invalid["tabs"] = QJsonArray{bad_path};
        assert(!WorkspaceSnapshot::from_json(invalid, error));
    }
    auto invalid = json; invalid["tabs"] = QJsonArray{"/a.pdf", "/a.pdf"};
    assert(!WorkspaceSnapshot::from_json(invalid, error));
    for (double zoom : {0., -1., 10001., std::numeric_limits<double>::infinity()})
        assert(!view_from_json(QJsonObject{{"zoom", zoom}, {"x", 0}, {"y", 0}}));
    assert(!view_from_json(QJsonObject{{"zoom", 1}, {"x", "zero"}, {"y", 0}}));
    auto filtered = s.available([](const QString& path) { return path == "/a.pdf"; });
    assert(filtered.tabs == QStringList{"/a.pdf"} && filtered.needs_canvas());
    assert(filtered.panes[0].path == "/a.pdf" && filtered.panes[1].path == "@canvas");
    assert(filtered.panes[1].view.zoom_level == 1 && filtered.panes[1].tab_views.size() == 1);
    assert(s.to_json() == json); // Availability filtering never edits the saved snapshot.
    assert(store_path(L"/home/me/docs/a.pdf", "/home/me", "/data/blank.pdf") == "~/docs/a.pdf");
    assert(store_path(L"/home/mee/a.pdf", "/home/me", "/data/blank.pdf") == "/home/mee/a.pdf");
    assert(restore_path("~/docs/a.pdf", "/home/me", "/data/blank.pdf") == L"/home/me/docs/a.pdf");
    assert(restore_path("@canvas", "/home/me", "/data/blank.pdf") == L"/data/blank.pdf");
    std::cout << "PASS: workspace codec validation, extensions, portable paths and missing PDFs\n";
}
static void test_merge() {
    const auto baseline = example(); auto live = baseline, saved = baseline;
    saved.panes[0].tab_views["/c.pdf"].offset_y = 999; // A different window saved this.
    live.tabs = {"/c.pdf", "/a.pdf", "/temporary.pdf"}; // B closed, new temporary tab.
    live.panes[0].view.offset_y = 800;
    live.panes[1].view.zoom_level = 3;
    live.panes[0].tab_views["/temporary.pdf"] = {4, 0, 2000};
    live.recent_tabs = {"/temporary.pdf", "/a.pdf"}; live.focus = 0; live.split_fraction = .8;
    merge_reading_state(saved, live, baseline);
    assert((saved.tabs == QStringList{"/c.pdf", "/b.pdf", "/a.pdf"}));
    assert(saved.panes[0].view.offset_y == 800 && saved.panes[1].view.zoom_level == 3);
    assert(saved.panes[0].tab_views["/c.pdf"].offset_y == 999);
    assert(!saved.panes[0].tab_views.contains("/temporary.pdf"));
    assert(saved.focus == live.focus && saved.recent_tabs == baseline.recent_tabs && saved.split_fraction == live.split_fraction);
    assert(saved.panes[0].navigation_history == baseline.panes[0].navigation_history);
    const auto before = saved.to_json(); merge_reading_state(saved, live, live); assert(saved.to_json() == before);
    auto only_recent = baseline; only_recent.recent_tabs.clear();
    assert(same_reading_state(only_recent, baseline));
    auto focused = baseline; focused.focus = 0;
    assert(!same_reading_state(focused, baseline));
    auto selected = baseline;
    selected.panes[0].path = "/c.pdf";
    selected.panes[0].view = selected.panes[0].tab_views["/c.pdf"];
    assert(!same_reading_state(selected, baseline));
    merge_reading_state(saved, selected, baseline);
    assert(saved.panes[0].path == "/c.pdf" && saved.panes[0].view.offset_y == 999);
    assert(saved.focus == 0 && saved.split_fraction == .8);
    auto temporary = selected;
    temporary.panes[0].path = "/temporary.pdf";
    merge_reading_state(saved, temporary, selected);
    assert(saved.panes[0].path == "/c.pdf");
    only_recent.panes[0].view.offset_y += 1; assert(!same_reading_state(only_recent, baseline));
    std::cout << "PASS: three-way reading merge, temporary tabs, independent panes and concurrent edits\n";
}
static void test_files(const QString& dir) {
    const auto file = dir + "/nested/state";
    assert(write_file(file, "original", error));
    assert(!update_file(file, [](QByteArray& value, QString& failure) { value = "wrong"; failure = "rejected"; return false; }, error));
    assert(bytes(file) == "original");
    {
        QFile existing(file); assert(existing.open(QIODevice::ReadWrite));
        assert(existing.setFileTime(QDateTime::currentDateTimeUtc().addDays(-1), QFileDevice::FileModificationTime));
        existing.close();
        const auto modified = QFileInfo(file).lastModified();
        assert(write_file(file, "original", error));
        assert(QFileInfo(file).lastModified() == modified); // No autosave/watch churn.
    }
    QByteArray large(150000, 'a');
    assert(write_file(dir + "/large", large, error));
    large[149999] = 'b';
    assert(write_file(dir + "/large", large, error) && bytes(dir + "/large") == large);
    {
        QLockFile lock(file + ".lock"); assert(lock.tryLock());
        assert(!write_file(file, "locked", error));
        assert(bytes(file) == "original");
    }
    const auto prefs = dir + "/prefs_local.config";
    assert(write_file(prefs, "# keep comment\ntheme_name old\nlibrary_path ~/Documents\ntheme_name duplicate\n", error));
    assert(save_preference(prefs, "theme_name", "graphite", error));
    assert(bytes(prefs) == "# keep comment\nlibrary_path ~/Documents\ntheme_name graphite\n");
    assert(save_preference(prefs, "status_badge_position", "top_left", error));
    assert(!save_preference(prefs, "bad\nkey", "value", error));
    assert(!save_preference(prefs, "theme_name", "bad\nother_setting value", error));
    WorkspaceStore store(dir + "/workspaces.json");
    assert(store.save("Math", example(), error));
    assert(store.save_previous(example(), "Math", error));
    QString name;
    auto read = store.load("", name, error); assert(read && name == "Math");
    assert(store.remove("Math", error));
    assert(store.save_reading("Math", example(), {}, error)); // Deleted stays deleted.
    assert(!store.load("Math", name, error));
    read = store.load("", name, error); assert(read && name.isEmpty());
    assert(store.remove("", error)); assert(!store.load("", name, error));
    assert(!store.save("", example(), error));
    for (const auto& corrupt : {QByteArray(), QByteArray("broken"), QByteArray("{\"version\":2,\"workspaces\":{}}")}) {
        QFile raw(dir + "/workspaces.json"); assert(raw.open(QIODevice::WriteOnly)); raw.write(corrupt); raw.close();
        assert(!store.save("Lost?", example(), error));
        assert(bytes(dir + "/workspaces.json") == corrupt);
    }
    SessionStore sessions(dir + "/session.txt");
    WindowState window; window.tabs = {L"/a.pdf"}; window.layout = example().to_json();
    assert(sessions.save({window}, true, error));
    std::vector<WindowState> windows; assert(sessions.read(windows, error));
    assert(windows.size() == 1 && windows[0].layout == window.layout);
    std::cout << "PASS: atomic updates, rejected edits, locking, preference preservation and corrupt-store protection\n";
}
static void test_concurrent_preferences(const QString& dir) {
    const auto path = dir + "/concurrent.config";
    std::vector<std::unique_ptr<QProcess>> children;
    for (int i = 0; i < 5; ++i) {
        auto child = std::make_unique<QProcess>();
        child->start(QCoreApplication::applicationFilePath(), {"--write-setting", path, QString("key_%1").arg(i)});
        assert(child->waitForStarted()); children.push_back(std::move(child));
    }
    for (auto& child : children) assert(child->waitForFinished(15000) && child->exitCode() == 0);
    const auto result = bytes(path);
    for (int i = 0; i < 5; ++i) assert(result.contains(QString("key_%1 value\n").arg(i).toUtf8()));
    std::cout << "PASS: separate processes cannot lose each other's preference updates\n";
    children.clear();
    const auto workspaces = dir + "/concurrent-workspaces.json";
    for (int i = 0; i < 5; ++i) {
        auto child = std::make_unique<QProcess>();
        child->start(QCoreApplication::applicationFilePath(), {"--save-workspace", workspaces, QString("Workspace %1").arg(i)});
        assert(child->waitForStarted()); children.push_back(std::move(child));
    }
    for (auto& child : children) assert(child->waitForFinished(15000) && child->exitCode() == 0);
    WorkspaceStore store(workspaces);
    for (int i = 0; i < 5; ++i) { QString name; assert(store.load(QString("Workspace %1").arg(i), name, error)); }
    std::cout << "PASS: separate processes preserve independently saved workspaces\n";
}
int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    const auto args = app.arguments();
    if (args.size() == 4 && args[1] == "--write-setting")
        return save_preference(args[2], args[3], "value", error) ? 0 : 1;
    if (args.size() == 4 && args[1] == "--save-workspace")
        return WorkspaceStore(args[2]).save(args[3], example(), error) ? 0 : 1;
    test_sessions();
    if (args.contains("--sessions-only")) return 0;
    QTemporaryDir temp; assert(temp.isValid());
    test_codec(); test_merge(); test_files(temp.path()); test_concurrent_preferences(temp.path());
}
