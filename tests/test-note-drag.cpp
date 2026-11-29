#define main sioyek_application_main
#include "../pdf_viewer/main.cpp"
#undef main
#include "../pdf_viewer/blank_canvas.h"
#include <QTemporaryDir>
#include <QEventLoop>
#include <stdexcept>

static int result = 1;
static void check(bool ok, const char* message) { if (!ok) throw std::runtime_error(message); }
static void settle(int ms = 100) { QEventLoop loop; QTimer::singleShot(ms, &loop, &QEventLoop::quit); loop.exec(); }
static void mouse(MainWidget* pane, QEvent::Type type, QPoint position, Qt::MouseButton button, Qt::MouseButtons buttons) {
    QMouseEvent event(type, position, pane->mapToGlobal(position), button, buttons, Qt::NoModifier);
    QApplication::sendEvent(pane, &event);
}
static void click(MainWidget* pane, QPoint point) {
    mouse(pane, QEvent::MouseButtonPress, point, Qt::LeftButton, Qt::LeftButton);
    mouse(pane, QEvent::MouseButtonRelease, point, Qt::LeftButton, Qt::NoButton);
}
static bool near(float a, float b) { return std::abs(a-b) < .05f; }
static void test(MainWidget* pane) {
    pane->tab_owner()->focus_split_pane(pane->split_owner_ ? 1 : 0);
    pane->setFocus(); pane->dv()->goto_page(0); pane->dv()->set_zoom_level(.8f, true); settle();
    pane->tab_owner()->activation_click_timestamp_ = 0;
    pane->tab_owner()->focus_only_mouse_buttons_ = {};
    const QPoint start(pane->width()/2, pane->height()/2);
    const auto anchor = pane->get_window_abspos(WindowPos(start));
    auto doc = pane->doc();
    float color[3] = {.2f, .3f, .4f};
    doc->add_freetext_bookmark_with_color(L"A movable note\nwith two lines", AbsoluteRect(fz_rect{anchor.x-60,anchor.y-30,anchor.x+60,anchor.y+30}), color, 14);
    const auto original = doc->get_bookmarks().back();
    const int index = doc->get_bookmark_index_with_uuid(original.uuid);
    pane->set_selected_bookmark_index(-1);
    click(pane, start);
    check(pane->selected_bookmark_index == index, "first click selects note");
    check(!pane->bookmark_move_data, "selection does not leave a drag active");
    mouse(pane, QEvent::MouseMove, start, Qt::NoButton, Qt::NoButton);
    check(pane->cursor().shape() == Qt::SizeAllCursor, "selected note shows move cursor");
    mouse(pane, QEvent::MouseButtonPress, start, Qt::LeftButton, Qt::LeftButton);
    mouse(pane, QEvent::MouseMove, start+QPoint(1,1), Qt::NoButton, Qt::LeftButton);
    mouse(pane, QEvent::MouseButtonRelease, start+QPoint(1,1), Qt::LeftButton, Qt::NoButton);
    check(near(doc->get_bookmarks()[index].begin_x, original.begin_x) && near(doc->get_bookmarks()[index].begin_y, original.begin_y), "click jitter never moves note");
    const QPoint end = start + QPoint(60,40);
    const auto destination = pane->get_window_abspos(WindowPos(end));
    const float dx = destination.x - anchor.x, dy = destination.y - anchor.y;
    mouse(pane, QEvent::MouseButtonPress, start, Qt::LeftButton, Qt::LeftButton);
    pane->brush_eraser_enabled = true; // Switching tools must not steal an existing note gesture.
    mouse(pane, QEvent::MouseMove, end, Qt::NoButton, Qt::LeftButton);
    const auto live = doc->get_bookmarks()[index];
    check(near(live.begin_x, original.begin_x+dx) && near(live.begin_y, original.begin_y+dy), "note follows cursor during drag");
    check(near(live.end_x-live.begin_x, original.end_x-original.begin_x) && near(live.end_y-live.begin_y, original.end_y-original.begin_y), "moving preserves note rectangle dimensions");
    mouse(pane, QEvent::MouseButtonRelease, end, Qt::LeftButton, Qt::NoButton);
    pane->brush_eraser_enabled = false;
    check(!pane->bookmark_move_data && !pane->is_selecting && !pane->is_dragging, "release ends note gesture without selecting or panning PDF");
    std::vector<BookMark> stored;
    check(pane->db_manager->select_bookmark(doc->get_checksum(), stored), "read persisted note");
    auto found = std::find_if(stored.begin(), stored.end(), [&](const auto& item) { return item.uuid == original.uuid; });
    check(found != stored.end() && near(found->begin_x, live.begin_x) && near(found->end_y, live.end_y), "database remembers moved note");
    doc->load_annotations(true);
    const auto restored = doc->get_bookmarks()[doc->get_bookmark_index_with_uuid(original.uuid)];
    check(near(restored.begin_x, live.begin_x) && near(restored.end_y, live.end_y) && restored.description == original.description && restored.font_size == original.font_size, "annotation reload retains position, text and font");
    mouse(pane, QEvent::MouseButtonDblClick, end, Qt::LeftButton, Qt::LeftButton);
    check(pane->text_command_line_edit_container->isVisible(), "double-click still edits moved note");
    auto key = [](int code, QString text = {}) {
        QKeyEvent press(QEvent::KeyPress, code, Qt::NoModifier, text);
        QApplication::sendEvent(QApplication::focusWidget(), &press);
    };
    key(Qt::Key_Escape); key(Qt::Key_Colon, ":"); key(Qt::Key_Q, "q"); key(Qt::Key_Return);
    check(!pane->text_command_line_edit_container->isVisible(), "note editor discards through :q");
    pane->is_selecting = false;
    // A deletion during a gesture must not move the next note or dereference a stale index.
    pane->set_selected_bookmark_index(doc->get_bookmark_index_with_uuid(original.uuid));
    mouse(pane, QEvent::MouseButtonPress, end, Qt::LeftButton, Qt::LeftButton);
    doc->delete_bookmark_with_index(doc->get_bookmark_index_with_uuid(original.uuid));
    mouse(pane, QEvent::MouseMove, end+QPoint(30,30), Qt::NoButton, Qt::LeftButton);
    mouse(pane, QEvent::MouseButtonRelease, end+QPoint(30,30), Qt::LeftButton, Qt::NoButton);
    check(!pane->bookmark_move_data, "deleting dragged note safely cancels movement");
}
static void run() {
    try {
        auto owner = windows.front(); owner->resize(1200,900); owner->activateWindow(); owner->setFocus(); settle();
        test(owner);
        owner->toggle_split(); settle(); test(owner->split_pane_);
        owner->toggle_split(Qt::Vertical); settle(); test(owner);
        qInfo("PASS: selected-note dragging, jitter threshold, live movement, persistence, editing, deletion safety and both split layouts");
        result = 0; QCoreApplication::exit(0);
    } catch (const std::exception& e) { qCritical("FAIL: %s",e.what()); QCoreApplication::exit(1); }
}
static void schedule() { QTimer::singleShot(1200,qApp,run); }
Q_COREAPP_STARTUP_FUNCTION(schedule)
int main(int, char** argv) {
    QStandardPaths::setTestModeEnabled(true); QTemporaryDir dir;
    const auto path = dir.path()+"/notes.pdf";
    QFile file(path); file.open(QIODevice::WriteOnly); file.write(blank_canvas_pdf(3)); file.close();
    QByteArray first = path.toUtf8(); char option[]="--instance-name", name[]="sioyek-note-drag-test";
    char* args[]={argv[0],first.data(),option,name}; sioyek_application_main(4,args); return result;
}
