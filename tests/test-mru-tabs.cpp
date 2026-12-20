#define main sioyek_application_main
#include "../pdf_viewer/main.cpp"
#undef main
#include <QTemporaryDir>
#include <QEventLoop>
#include <QListWidget>
#include <stdexcept>

static QString directory;
static int result = 1;
static void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
static void settle(int milliseconds = 120) {
    QEventLoop loop;
    QTimer::singleShot(milliseconds, &loop, &QEventLoop::quit);
    loop.exec();
}
#ifdef Q_OS_MACOS
static const auto control = Qt::MetaModifier;
static const auto control_key = Qt::Key_Meta;
#else
static const auto control = Qt::ControlModifier;
static const auto control_key = Qt::Key_Control;
#endif
static void step(QWidget* target, bool backwards = false, bool repeat = false, int wait = 120) {
    auto modifiers = Qt::KeyboardModifiers(control);
    if (backwards) modifiers |= Qt::ShiftModifier;
    int key = backwards ? Qt::Key_Backtab : Qt::Key_Tab;
    QKeyEvent press(QEvent::KeyPress, key, modifiers, "\t", repeat);
    QApplication::sendEvent(target, &press);
    QKeyEvent release(QEvent::KeyRelease, key, modifiers, "\t", repeat);
    QApplication::sendEvent(target, &release);
    if (wait) settle(wait);
}
static void release_control(QWidget* target) {
    QKeyEvent release(QEvent::KeyRelease, control_key, Qt::NoModifier);
    QApplication::sendEvent(target, &release);
    settle();
}
static std::wstring path(int i) { return (directory + "/" + QString::number(i) + ".pdf").toStdWString(); }
static void expect(MainWidget* pane, int i) {
    if (!pane->doc() || pane->doc()->get_path() != path(i))
        qWarning() << "Expect" << i << "got" << (pane->doc() ? QString::fromStdWString(pane->doc()->get_path()) : "empty");
    check(pane->doc() && pane->doc()->get_path() == path(i), "expected MRU document in focused pane");
}
static void expect_choice(MainWidget* pane, int i) {
    const auto& tabs = pane->tab_owner()->window_tabs;
    check(tabs.cycling_index() >= 0 && tabs.cycling_paths()[tabs.cycling_index()] == path(i),
        "expected pending MRU choice");
}
static void run_test() {
    try {
        auto pane = windows.front();
        // Startup may seed a tutorial tab; keep this fixture independent of it.
        pane->window_tabs = {};
        pane->open_document(path(0));
        for (int i = 1; i < 4; ++i) pane->open_document(path(i));
        pane->select_tab(1); // MRU 1,3,2,0
        QApplication::setActiveWindow(pane);
        pane->setFocus(); settle();
        const auto visual_order = pane->window_tabs.paths();
        check(visual_order.size() == 4, "four fixture tabs loaded");
        step(pane, false, false, 0); expect(pane, 1); expect_choice(pane, 3);
        check(!pane->findChild<QWidget*>("recentTabSwitcher"), "quick switch does not create an overlay");
        release_control(pane); expect(pane, 3);
        settle(300);
        check(!pane->findChild<QWidget*>("recentTabSwitcher"), "release cancels delayed overlay");
        step(pane, false, false, 0); expect(pane, 3); expect_choice(pane, 1); release_control(pane); expect(pane, 1);
        qInfo("PASS: quick Control-Tab commits on release without showing or later flashing an overlay");
        step(pane); expect(pane, 1); expect_choice(pane, 3);
        check(!pane->findChild<QWidget*>("recentTabSwitcher"), "held cycle begins with a grace period");
        pane->refresh_titlebar(); // Rendering/theme updates must not bypass/reset the delay.
        settle(200);
        auto switcher = pane->findChild<QWidget*>("recentTabSwitcher");
        auto list = pane->findChild<QListWidget*>("recentTabList");
        check(switcher && switcher->isVisible() && list, "switcher appears while Control is held");
        check(QApplication::focusWidget() == pane, "switcher leaves PDF keyboard focus intact");
        const QStringList expected_labels = {"2: 1", "4: 3", "3: 2", "1: 0"};
        for (int i = 0; i < list->count(); ++i)
            check(list->item(i)->text() == expected_labels[i], "switcher displays MRU order with original tab numbers");
        check(list->currentRow() == 1, "switcher highlights the first preview");
        step(pane, false, true); expect(pane, 1); expect_choice(pane, 2);
        check(list->currentRow() == 2 && list->item(0)->text() == expected_labels[0], "highlight moves without reordering rows");
        step(pane); expect(pane, 1); expect_choice(pane, 0);
        step(pane); expect(pane, 1); expect_choice(pane, 1);
        step(pane, true); expect(pane, 1); expect_choice(pane, 0);
        step(pane, true); expect(pane, 1); expect_choice(pane, 2);
        release_control(pane); expect(pane, 2); // MRU 2,1,3,0
        check(!switcher->isVisible(), "Control release dismisses the switcher");
        step(pane, false, false, 0); expect(pane, 2); expect_choice(pane, 1);
        check(!switcher->isVisible(), "quick switch stays hidden after overlay was previously used");
        release_control(pane); expect(pane, 1);
        step(pane); expect(pane, 1); expect_choice(pane, 2); release_control(pane); expect(pane, 2);
        check(pane->window_tabs.paths() == visual_order, "MRU switching keeps tab numbers stable");
        qInfo("PASS: held Control cycles all tabs, wraps, reverses and commits on release");

        // Selectors must not steal Tab or swallow the Control release.
        pane->handle_goto_loaded_document(); settle();
        auto edit = QApplication::focusWidget();
        check(edit != pane, "selector has keyboard focus");
        step(edit); expect(pane, 2); expect_choice(pane, 1);
        release_control(QApplication::focusWidget()); expect(pane, 1);
        pane->pop_all_widgets(); pane->setFocus();
        step(pane); expect(pane, 1); expect_choice(pane, 2); release_control(pane); expect(pane, 2);
        qInfo("PASS: selector focus does not consume the tab-switch shortcut");

        pane->toggle_split(); settle();
        auto right = pane->split_pane_.data();
        check(right, "split pane exists");
        right->select_tab(3);
        pane->focus_split_pane(0);
        pane->select_tab(0);
        pane->focus_split_pane(1); // MRU starts with right's 3, then left's 0
        step(right); expect(right, 3); expect_choice(right, 0); expect(pane, 0);
        settle(200);
        check(switcher->parentWidget() == pane &&
            (switcher->geometry().center() - pane->rect().center()).manhattanLength() <= 2,
            "split view uses one switcher centered over the full window");
        check(QApplication::focusWidget() == right, "switcher preserves right-pane focus");
        step(right); expect(right, 3); expect_choice(right, 2); expect(pane, 0);
        release_control(right); expect(right, 2); expect(pane, 0);
        qInfo("PASS: shared MRU tabs switch only the focused split pane");

        QEvent deactivate(QEvent::WindowDeactivate);
        step(right); expect(right, 2); expect_choice(right, 3);
        QApplication::sendEvent(pane, &deactivate);
        check(!switcher->isVisible(), "deactivation dismisses switcher");
        release_control(right); expect(right, 2); // Canceled choice cannot commit later.
        step(right); expect_choice(right, 3); release_control(right); expect(right, 3);
        step(right); expect_choice(right, 2); release_control(right); expect(right, 2);
        pane->close_tab(path(3));
        step(right); expect(right, 2); expect_choice(right, 0); release_control(right); expect(right, 0);
        qInfo("PASS: window deactivation cancels the pending choice and closed tabs are skipped");

        // More tabs than visible rows must keep the highlighted choice in view.
        for (int i = 4; i < 14; ++i) {
            QFile::copy(QString::fromStdWString(path(0)), QString::fromStdWString(path(i)));
            right->open_document(path(i));
        }
        pane->resize(900, 640); settle();
        for (int i = 0; i < 11; ++i) { step(right); expect(right, 13); }
        check(list->currentRow() == 11, "long cycle reaches later MRU entries");
        check(list->viewport()->rect().contains(list->visualItemRect(list->currentItem()).center()),
            "long list scrolls to the highlighted entry");
        check(pane->rect().contains(switcher->geometry()), "switcher stays within resized window");
        if (qEnvironmentVariableIsSet("SIOYEK_MRU_SCREENSHOT"))
            pane->grab().save(qEnvironmentVariable("SIOYEK_MRU_SCREENSHOT"));
        const auto final_choice = list->currentItem()->data(Qt::UserRole).toString().toStdWString();
        release_control(right);
        check(right->doc()->get_path() == final_choice, "release opens only the final choice");
        step(right); settle(200);
        QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        QApplication::sendEvent(right, &escape);
        check(!switcher->isVisible(), "another command dismisses switcher");
        release_control(right);
        check(right->doc()->get_path() == final_choice, "Escape cancels without opening the pending choice");
        qInfo("PASS: MRU overlay order, highlight, focus, split centering, scrolling and dismissal");
        auto alternate = [&](int side, int left, int second) {
            pane->focus_split_pane(side);
            pane->active_pane()->execute_macro_if_enabled(L"goto_recent_tab");
            settle();
            expect(pane, left); expect(pane->split_pane_, second);
        };
        pane->select_tab(0); pane->select_tab(1);
        right->open_document(path(2)); right->open_document(path(3));
        alternate(0, 0, 3);
        alternate(1, 0, 2);
        alternate(0, 1, 2);
        alternate(1, 1, 3);
        pane->swap_split_panes(); settle();
        alternate(0, 2, 1);
        alternate(1, 2, 0);
        pane->toggle_split(); settle();
        pane->toggle_split(); settle();
        alternate(0, 3, 0);
        alternate(1, 3, 1);
        const auto split_workspace = pane->capture_workspace();
        QString split_error;
        check(pane->apply_workspace(split_workspace, split_error), "restore both alternate histories");
        settle();
        alternate(0, 2, 1);
        alternate(1, 2, 0);
        qInfo("PASS: alternate tabs follow each PDF through focus, swap and split reopen");
        // A workspace replaces the tab set but leaves document history behind.
        pane->toggle_split();
        pane->window_tabs = {};
        pane->open_document(path(0));
        pane->open_document(path(1));
        pane->open_document(path(2));
        pane->select_tab(1); // history 1,2,0 differs from visual 0,1,2
        const auto workspace = pane->capture_workspace();
        const auto history = pane->window_tabs.recent_paths();
        const auto session = pane->get_current_tabs_file_names();
        check(session.find(L"[recent] " + path(2)) != std::wstring::npos, "session includes MRU paths");
        pane->open_document(path(3));
        QString error;
        check(pane->apply_workspace(workspace, error), "restore fixture workspace");
        pane->execute_macro_if_enabled(L"goto_recent_tab");
        expect(pane, 2);
        pane->execute_macro_if_enabled(L"goto_recent_tab");
        expect(pane, 1);
        check(pane->window_tabs.paths().size() == 3, "recent switch never reopens old workspace files");
        check(!switcher->isVisible() && pane->window_tabs.cycling_index() < 0,
            "immediate recent switch leaves no overlay or pending cycle");
        check(pane->window_tabs.recent_paths() == history, "workspace preserves full MRU order");
        WindowState restored;
        restored.tabs = pane->window_tabs.paths();
        restored.active_tab = 1;
        restored.recent_tabs = history;
        auto reopened = MainWidget::create_restored_window(pane, restored);
        reopened->execute_macro_if_enabled(L"goto_recent_tab");
        expect(reopened, 2);
        check(reopened->window_tabs.paths() == restored.tabs, "session keeps visual tab order");
        pane->close_tab(path(0));
        pane->close_tab(path(2));
        pane->execute_macro_if_enabled(L"goto_recent_tab");
        expect(pane, 1);
        qInfo("PASS: immediate recent tab switching stays within restored workspace and handles one tab");
        result = 0;
        QCoreApplication::exit(0);
    } catch (const std::exception& error) {
        qCritical("FAIL: %s", error.what());
        QCoreApplication::exit(1);
    }
}
static void schedule_test() { QTimer::singleShot(1200, qApp, run_test); }
Q_COREAPP_STARTUP_FUNCTION(schedule_test)
int main(int argc, char** argv) {
    QStandardPaths::setTestModeEnabled(true);
    QTemporaryDir temp;
    directory = temp.path();
    for (int i = 0; i < 4; ++i) QFile::copy(QString::fromUtf8(argv[1]), QString::fromStdWString(path(i)));
    QByteArray first = QString::fromStdWString(path(0)).toUtf8();
    char option[] = "--instance-name";
    char name[] = "sioyek-mru-tabs-regression";
    char* args[] = {argv[0], first.data(), option, name};
    sioyek_application_main(4, args);
    return result;
}
