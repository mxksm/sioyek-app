// Exercise transition scheduling without requiring an exposed physical display.
// Native readiness is controlled here; test-display-sleep.mm covers Cocoa/GL.
#include "../pdf_viewer/OpenWithApplication.h"
#include <QEventLoop>
#include <functional>
#include <stdexcept>

static WId unavailable = 0;
void setDisplaySleepHandler(std::function<void(bool)>) {}
void setDisplayReconfigurationHandler(std::function<void(bool)>) {}
void setWindowPresentationHandler(std::function<void()>) {}
bool isWindowReadyForPresentation(WId id) { return id && id != unavailable; }
static void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
static void settle(int ms = 30) {
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
}
int main(int argc, char** argv) {
    OpenWithApplication app(argc, argv);
    try {
        QWidget moving, other, disabled;
        disabled.setUpdatesEnabled(false);
        moving.show(); other.show(); settle();
        check(moving.windowHandle()->isExposed() && moving.updatesEnabled(), "test window ready");
        auto move = [&] { moving.windowHandle()->screenChanged(moving.screen()); };
        move();
        check(!app.renderingSuspended() && !moving.updatesEnabled() && other.updatesEnabled(),
              "monitor move suspends only the moving window");
        QExposeEvent expose(QRegion(moving.rect()));
        QApplication::sendEvent(moving.windowHandle(), &expose);
        check(!moving.updatesEnabled(), "nested exposure cannot resume inside screen transition");
        move(); // Multiple queued notifications must all finish before resuming.
        settle();
        check(moving.updatesEnabled() && !disabled.updatesEnabled(), "move resumes without 500ms delay");
        QEvent dpi(QEvent::DevicePixelRatioChange);
        QApplication::sendEvent(moving.windowHandle(), &dpi);
        check(!moving.updatesEnabled() && !app.renderingSuspended(), "DPI change uses short window guard");
        settle();
        check(moving.updatesEnabled(), "DPI transition resumes promptly");

        unavailable = moving.internalWinId();
        move(); settle();
        check(!moving.updatesEnabled() && other.updatesEnabled(), "unavailable Space stays guarded");
        unavailable = 0;
        QApplication::sendEvent(moving.windowHandle(), &expose);
        check(moving.updatesEnabled(), "exposure resumes a ready window");

        move();
        app.setDisplayReconfiguring(true); settle();
        check(app.renderingSuspended() && !other.updatesEnabled() && !moving.updatesEnabled(),
              "hardware event overrides a queued ordinary-move resume");
        app.setDisplayReconfiguring(false); settle(300); move(); settle(300);
        check(app.renderingSuspended(), "trailing screen event extends hardware settle delay");
        settle(300);
        check(!app.renderingSuspended() && moving.updatesEnabled() && other.updatesEnabled(),
              "hardware reconfiguration resumes after settling");
        app.setDisplaySleeping(true); move(); settle(600);
        check(app.renderingSuspended(), "ordinary screen events cannot override sleep");
        app.setDisplaySleeping(false); settle(100);
        check(app.renderingSuspended(), "wake retains safety delay");
        settle(500);
        check(!app.renderingSuspended() && moving.updatesEnabled(), "wake resumes safely");
        auto transient = new QWidget;
        transient->show(); settle();
        transient->windowHandle()->screenChanged(transient->screen());
        delete transient; settle();
        check(other.updatesEnabled(), "deleting a transitioning window is safe");
        qInfo("PASS: immediate monitor/DPI moves, nested events, unavailable Spaces, topology debounce, sleep and deleted windows");
    } catch (const std::exception& e) {
        qCritical("FAIL: %s", e.what());
        return 1;
    }
}
