#define main sioyek_application_main
#include "../pdf_viewer/main.cpp"
#undef main
#include "../pdf_viewer/blank_canvas.h"
#include <QTemporaryDir>
#include <QEventLoop>
#include <stdexcept>

static int result = 1;
static void check(bool ok, const char* message) { if (!ok) throw std::runtime_error(message); }
static void settle() { QEventLoop loop; QTimer::singleShot(80, &loop, &QEventLoop::quit); loop.exec(); }
static bool near(float a, float b) { return std::abs(a-b) < .01f; }
static void key(int code, QString text = {}, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
    auto target = QApplication::focusWidget(); check(target, "keyboard target exists");
    QKeyEvent event(QEvent::KeyPress, code, modifiers, text); QApplication::sendEvent(target, &event); settle();
}
static void ex(const QString& command) {
    key(Qt::Key_Escape);
    for (auto c : ":" + command) key(c.toUpper().unicode(), QString(c));
    key(Qt::Key_Return);
}
static void scaled(const BookMark& before, const BookMark& after, float factor) {
    check(near(after.font_size, before.font_size*factor), "font size scales as actual font metrics");
    check(near(after.begin_x, before.begin_x) && near(after.begin_y, before.begin_y), "top-left anchor remains fixed");
    check(near(after.end_x-after.begin_x, (before.end_x-before.begin_x)*factor) &&
        near(after.end_y-after.begin_y, (before.end_y-before.begin_y)*factor), "box and font scale proportionally");
    check(after.description == before.description, "scaling preserves text");
    check(after.font_face == before.font_face, "scaling preserves font face");
    check(near(after.color[0], before.color[0]), "scaling preserves color");
    check(after.uuid == before.uuid, "scaling preserves identity");
}
static BookMark stored(MainWidget* pane, const std::string& uuid) {
    std::vector<BookMark> notes;
    check(pane->db_manager->select_bookmark(pane->doc()->get_checksum(), notes), "read saved notes");
    for (const auto& note : notes) if (note.uuid == uuid) return note;
    throw std::runtime_error("saved note missing");
}
static void test(MainWidget* pane) {
#ifdef Q_OS_MACOS
    const auto cmd = Qt::ControlModifier;
#else
    const auto cmd = Qt::MetaModifier;
#endif
    pane->tab_owner()->focus_split_pane(pane->split_owner_ ? 1 : 0);
    pane->setFocus(); settle();
    float color[3] = {.2f,.3f,.4f};
    pane->doc()->add_freetext_bookmark_with_color(L"A note\nwith two lines", AbsoluteRect(fz_rect{40,80,240,160}), color, 14);
    const auto original = pane->doc()->get_bookmarks().back();
    auto index = [&] { return pane->doc()->get_bookmark_index_with_uuid(original.uuid); };
    auto current = [&] { return pane->doc()->get_bookmarks()[index()]; };
    pane->set_selected_bookmark_index(index());
    const auto zoom = pane->dv()->get_zoom_level();
    key(Qt::Key_Equal, "=", cmd);
    scaled(original,current(),1.1f); scaled(original,stored(pane,original.uuid),1.1f);
    check(near(zoom,pane->dv()->get_zoom_level()), "note scaling never zooms the PDF");
    pane->doc()->load_annotations(true); scaled(original,current(),1.1f);
    key(Qt::Key_Minus,"-",cmd); scaled(original,current(),1);
    key(Qt::Key_Plus,"+",cmd|Qt::ShiftModifier); scaled(original,current(),1.1f);
    key(Qt::Key_Minus,"-",cmd); scaled(original,current(),1);

    auto edit = [&] {
        pane->set_selected_bookmark_index(index());
        pane->handle_command_types(pane->command_manager->get_command_with_name(pane,"edit_selected_bookmark"),0);
        settle(); check(pane->text_command_line_edit_container->isVisible(), "note editor opens");
    };
    edit(); key(Qt::Key_Plus,"+",cmd|Qt::ShiftModifier);
    scaled(original,current(),1.1f); scaled(original,stored(pane,original.uuid),1);
    ex("q"); scaled(original,current(),1); scaled(original,stored(pane,original.uuid),1);
    edit(); key(Qt::Key_Escape); key(Qt::Key_Equal,"=",cmd);
    scaled(original,current(),1.1f); ex("wq");
    scaled(original,stored(pane,original.uuid),1.1f);
    pane->doc()->persist_annotations(); pane->doc()->load_annotations(true); scaled(original,current(),1.1f);

    // A draft note has no database row yet; saving must retain its chosen size.
    pane->handle_command_types(pane->command_manager->get_command_with_name(pane,"add_freetext_bookmark"),0);
    pane->pending_command_instance->set_rect_requirement(AbsoluteRect(fz_rect{50,180,250,260}));
    pane->advance_command(std::move(pane->pending_command_instance)); settle();
    key(Qt::Key_N,"n"); key(Qt::Key_Equal,"=",cmd);
    const auto draft = pane->doc()->get_bookmarks().back();
    check(draft.font_size > 0, "new note acquires explicit scaled font size");
    ex("wq"); scaled(draft,stored(pane,draft.uuid),1);
    pane->set_selected_bookmark_index(-1);
    QKeyEvent plain(QEvent::KeyPress,Qt::Key_Plus,cmd,"+");
    check(!pane->handle_note_scale_key(&plain), "without selected note the normal shortcut remains available");
}
static void run() {
    try {
        auto owner=windows.front(); owner->resize(1200,900); owner->activateWindow(); owner->setFocus(); settle();
        test(owner); owner->toggle_split(); settle(); test(owner->split_pane_);
        owner->toggle_split(Qt::Vertical); settle(); test(owner);
        qInfo("PASS: note scale shortcuts, font/box proportions, persistence, new drafts, editor save/discard and both split layouts");
        result=0; QCoreApplication::exit(0);
    } catch(const std::exception& e) { qCritical("FAIL: %s",e.what()); QCoreApplication::exit(1); }
}
static void schedule() { QTimer::singleShot(1200,qApp,run); }
Q_COREAPP_STARTUP_FUNCTION(schedule)
int main(int, char** argv) {
    QStandardPaths::setTestModeEnabled(true); QTemporaryDir dir;
    auto path=dir.path()+"/notes.pdf"; QFile file(path); file.open(QIODevice::WriteOnly); file.write(blank_canvas_pdf(3)); file.close();
    QByteArray first=path.toUtf8(); char option[]="--instance-name", name[]="sioyek-note-scale-test";
    char* args[]={argv[0],first.data(),option,name}; sioyek_application_main(4,args); return result;
}
