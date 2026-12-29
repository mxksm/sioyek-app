#define main sioyek_application_main
#include "../pdf_viewer/main.cpp"
#undef main
#include "../pdf_viewer/workspace_store.h"
#include <QTemporaryDir>
#include <QSplitter>
#include <QEventLoop>
#include <cmath>
#include <stdexcept>

static QString directory;
static int result = 1;
static void check(bool ok, const char* message) { if (!ok) throw std::runtime_error(message); }
static void settle(int ms = 100) { QEventLoop loop; QTimer::singleShot(ms, &loop, &QEventLoop::quit); loop.exec(); }
static void view(MainWidget* pane, float zoom, float y) {
    pane->dv()->set_book_state(OpenedBookState{zoom, 0.0f, y}); pane->invalidate_render();
}
static void expect(MainWidget* pane, float zoom, float y) {
    check(std::abs(pane->dv()->get_zoom_level() - zoom) < .01 &&
        std::abs(pane->dv()->get_offset_y() - y) < .1, "latest reading position and zoom restored");
}
static void run() {
    try {
        standard_data_path = Path(directory.toStdWString());
        last_opened_file_address_path = standard_data_path.slash(L"session.txt");
        auto owner = windows.front();
        owner->workspace_name_.clear(); owner->window_tabs = {};
        std::vector<std::wstring> paths;
        for (const auto name : {"a", "b", "c", "d", "e"}) {
            QString path = directory + "/" + name + ".pdf";
            QFile file(path); check(file.open(QIODevice::WriteOnly), "create PDF");
            file.write(blank_canvas_pdf(10)); file.close(); paths.push_back(path.toStdWString());
        }
        const auto a=paths[0], b=paths[1], c=paths[2], d=paths[3];
        QString error;
        owner->open_document(a); view(owner,1.1,1100);
        owner->open_document(b); view(owner,1.2,1200);
        owner->open_document(c); view(owner,1.3,1300);
        check(owner->save_workspace("Reading",error), "save initial workspace");
        // Temporary additions must never detach the window from its workspace,
        // even after an autosave observes the extra tabs.
        owner->open_document(d); owner->open_document(paths[4]); settle(1300);
        owner->close_current_tab(); owner->close_current_tab();
        check(owner->workspace_name_ == "Reading" && owner->window_tabs.paths() == std::vector<std::wstring>{a,b,c},
            "closing temporary PDFs returns to the original workspace membership");
        owner->select_tab(0); view(owner,1.15,1150); settle(1300);
        QJsonObject after_temporary_tabs;
        check(read_workspace_store(after_temporary_tabs,error), "read workspace after temporary tabs close");
        const auto after_temporary = after_temporary_tabs["workspaces"].toObject()["Reading"].toObject();
        check(after_temporary["tabs"].toArray() == QJsonArray{QString::fromStdWString(a),QString::fromStdWString(b),QString::fromStdWString(c)},
            "temporary additions leave saved membership unchanged");
        bool progress_saved = false;
        for (const auto& entry : after_temporary["panes"].toArray()[0].toObject()["tab_views"].toArray()) {
            const auto object = entry.toObject(), state = object["view"].toObject();
            if (object["path"].toString() == QString::fromStdWString(a))
                progress_saved = std::abs(state["zoom"].toDouble()-1.15) < .01 && state["y"].toDouble() == 1150;
        }
        check(progress_saved, "reading progress autosaves after opening and closing temporary PDFs");
        check(owner->load_workspace("Reading",error), "reload after temporary additions are undone");
        owner->select_tab(0); expect(owner,1.15,1150);
        owner->select_tab(2);
        owner->move_current_tab(-1); // A C B
        owner->select_tab(2); view(owner,1.6,1600);
        owner->close_current_tab(); // B remains in the saved workspace.
        owner->open_document(d); view(owner,1.7,1700);
        owner->select_tab(1); owner->move_current_tab(-1); // C A D
        owner->select_tab(1); view(owner,1.8,1800);
        settle(1300); // Automatic save without a command, tab switch or explicit save.
        QJsonObject store; check(read_workspace_store(store,error), "read autosaved workspace");
        const auto saved = store["workspaces"].toObject()["Reading"].toObject();
        check(saved["tabs"].toArray() == QJsonArray{QString::fromStdWString(c),QString::fromStdWString(a),QString::fromStdWString(b)},
            "order updates while saved membership excludes additions and retains closed PDFs");
        const auto saved_views = saved["panes"].toArray()[0].toObject()["tab_views"].toArray();
        bool updated_a = false;
        for (const auto& item : saved_views) if (item.toObject()["path"].toString() == QString::fromStdWString(a))
            updated_a = std::abs(item.toObject()["view"].toObject()["zoom"].toDouble()-1.8) < .01;
        check(updated_a, "timer persists changed zoom before leaving the workspace");
        check(owner->load_workspace("Reading",error), "reload same workspace"); settle();
        check(owner->window_tabs.paths() == std::vector<std::wstring>{c,a,b}, "saved PDFs and new order restored");
        owner->select_tab(1); expect(owner,1.8,1800);
        owner->select_tab(2); expect(owner,1.6,1600);
        owner->select_tab(0); expect(owner,1.3,1300);
        // A second window that has not changed a view must not overwrite it.
        auto sibling = owner->handle_new_window(); settle();
        check(sibling->load_workspace("Reading",error), "load shared workspace in second window");
        sibling->select_tab(1); view(sibling,2.0,2000); sibling->persist(true);
        owner->persist(true);
        check(owner->load_workspace("Reading",error), "read updates made in other window");
        owner->select_tab(1); expect(owner,2.0,2000);
        sibling->close(); settle();
        // Switching workspaces flushes the latest change without waiting for the timer.
        check(owner->save_workspace("Other",error), "save second workspace");
        check(owner->load_workspace("Reading",error), "return to first workspace");
        owner->select_tab(2); view(owner,2.1,2100);
        check(owner->load_workspace("Other",error), "switch without saving");
        check(owner->load_workspace("Reading",error), "return without losing reading progress");
        check(owner->doc()->get_path()==b, "switch restores selected tab");
        expect(owner,2.1,2100);
        owner->close_current_tab(); owner->open_document(d);
        check(owner->save_workspace("Reading",error), "explicit save updates membership");
        check(owner->load_workspace("Reading",error), "reload new membership");
        check(owner->window_tabs.index(b)<0 && owner->window_tabs.index(d)>=0, "only explicit save adds/removes PDFs");
        owner->select_tab(owner->window_tabs.index(a)); owner->toggle_split(); settle();
        auto right = owner->split_pane_.data(); right->open_document(a);
        view(owner,1.2,1200); view(right,1.4,1400);
        check(owner->save_workspace("Split",error), "save independent split views");
        view(owner,2.2,2200); view(right,2.4,2400);
        check(owner->load_workspace("Split",error), "restore independent views"); settle();
        expect(owner,2.2,2200); expect(owner->split_pane_,2.4,2400);
        owner->focus_split_pane(0); owner->toggle_split(); settle();
        check(owner->load_workspace("Split",error) && !owner->split_pane_, "collapse autosaved");
        owner->toggle_split(); settle();
        owner->split_pane_->open_document(c);
        owner->focus_split_pane(0); settle();
        check(owner->load_workspace("Split",error) && owner->split_pane_, "opening split autosaved"); settle();
        check(owner->doc()->get_path()==a && owner->split_pane_->doc()->get_path()==c, "split selections restored");
        owner->swap_split_panes(); settle();
        owner->toggle_split(Qt::Vertical); settle();
        owner->pdf_splitter_->setSizes({300,600});
        owner->focus_split_pane(1); settle(1250);
        check(owner->load_workspace("Split",error), "reload swapped layout"); settle();
        check(owner->doc()->get_path()==c && owner->split_pane_->doc()->get_path()==a, "swap autosaved");
        check(owner->active_pane()==owner->split_pane_ && owner->pdf_splitter_->orientation()==Qt::Vertical,
              "stacked split and focus restored");
        check(std::abs(owner->workspace_snapshot().split_fraction-1.0/3)<.03, "divider restored");
        owner->focus_split_pane(1); owner->toggle_split(Qt::Vertical); settle();
        check(owner->load_workspace("Split",error) && !owner->split_pane_ && owner->doc()->get_path()==a,
              "collapse keeps focused PDF");
        view(owner,2.5,2500); owner->close();
        QJsonObject closed; check(read_workspace_store(closed,error), "read workspace after close");
        auto fresh = new MainWidget(owner); windows.push_back(fresh);
        check(fresh->load_workspace("Split",error), "restore workspace in fresh window after close");
        fresh->show(); settle(); expect(fresh,2.5,2500);
        auto session = fresh->capture_workspace(false);
        session["workspace_name"] = "Split";
        auto session_panes = session["panes"].toArray();
        auto session_first = session_panes[0].toObject();
        auto newer_view = session_first["view"].toObject();
        newer_view["zoom"] = 2.6; newer_view["y"] = 2600;
        session_first["view"] = newer_view; session_panes[0] = session_first;
        session["panes"] = session_panes;
        fresh->restore_session_layout(session);
        check(fresh->load_workspace("Split",error), "newer quit-session progress updates named workspace");
        expect(fresh,2.6,2600);
        const auto tabs = fresh->window_tabs.paths();
        fresh->toggle_local_canvas(); settle();
        auto canvas = fresh->split_pane_.data();
        check(canvas && canvas->doc()->get_path() == local_canvas_path(a).toStdWString(), "open local canvas");
        check(fresh->window_tabs.paths() == tabs && fresh->workspace_name_ == "Split", "canvas keeps workspace");
        view(canvas,1.5,1500);
        fresh->focus_split_pane(0);
        fresh->open_document(b); settle();
        check(canvas->doc()->get_path() == local_canvas_path(a).toStdWString(), "switching PDFs leaves canvas alone");
        fresh->toggle_local_canvas(); settle();
        check(canvas->doc()->get_path() == local_canvas_path(b).toStdWString(), "explicit canvas switch");
        canvas->open_blank_canvas();
        check(canvas->doc()->get_path() == blank_canvas_path().toStdWString(), "global canvas in right pane");
        canvas->execute_macro_if_enabled(L"goto_recent_tab");
        check(canvas->doc()->get_path() == local_canvas_path(b).toStdWString(), "alternate returns to local canvas");
        fresh->cycle_recent_tab(1); fresh->finish_recent_tab_cycle(true);
        check(canvas->doc()->get_path() == blank_canvas_path().toStdWString(), "cycle to global canvas");
        fresh->cycle_recent_tab(1); fresh->finish_recent_tab_cycle(true);
        check(canvas->doc()->get_path() == local_canvas_path(b).toStdWString() && fresh->doc()->get_path()==b,
              "cycle back to local canvas without changing left pane");
        check(fresh->window_tabs.index(canvas->doc()->get_path()) < 0 && fresh->window_tabs.index(blank_canvas_path().toStdWString()) < 0,
              "both canvases remain unnumbered");
        auto layout = fresh->capture_workspace(false);
        check(fresh->apply_workspace(layout,error,false), "restore local canvas layout");
        canvas = fresh->split_pane_.data();
        check(canvas && canvas->doc()->get_path() == local_canvas_path(b).toStdWString(), "restore correct canvas");
        check(fresh->window_tabs.alternate(true,canvas->doc()->get_path()) == blank_canvas_path().toStdWString(),
              "restore canvas alternate history");
#ifdef Q_OS_MACOS
        fresh->focus_split_pane(1);
        auto mouse = [&](QEvent::Type type, Qt::MouseButton button, QPoint global) {
            QMouseEvent e(type,canvas->mapFromGlobal(global),global,type == QEvent::MouseMove ? Qt::NoButton : button,
                          type == QEvent::MouseButtonRelease ? Qt::NoButton : button,Qt::NoModifier);
            QApplication::sendEvent(canvas,&e);
        };
        auto click = [&](Qt::MouseButton button) {
            mouse(QEvent::MouseButtonPress,button,QCursor::pos());
            mouse(QEvent::MouseButtonRelease,button,QCursor::pos());
        };
        click(Qt::MiddleButton);
        check(canvas->should_draw(false), "middle click starts drawing");
        click(Qt::BackButton);
        check(canvas->lasso_enabled_, "button four starts lasso");
        click(Qt::BackButton);
        check(canvas->should_draw(false), "button four returns to drawing");
        canvas->current_freehand_type = 'b';
        mouse(QEvent::MouseButtonPress,Qt::ForwardButton,QCursor::pos());
        check(QApplication::overrideCursor() && QApplication::overrideCursor()->shape() == Qt::BlankCursor,
              "button five reveals the wheel synchronously");
        mouse(QEvent::MouseMove,Qt::ForwardButton,QCursor::pos()-QPoint(0,50));
        mouse(QEvent::MouseButtonRelease,Qt::ForwardButton,QCursor::pos()-QPoint(0,50));
        check(canvas->current_freehand_type == 'r', "button five selects wheel color");
        click(Qt::MiddleButton);
        check(!canvas->should_draw(false), "middle click stops drawing");
        view(canvas,1.5,1800);
        const int page = canvas->dv()->get_center_page_number();
        const int left_page = fresh->dv()->get_center_page_number();
        click(Qt::ForwardButton);
        check(canvas->dv()->get_center_page_number() == page - 1, "button five moves up a page");
        click(Qt::BackButton);
        check(canvas->dv()->get_center_page_number() == page, "button four moves down a page");
        check(fresh->dv()->get_center_page_number() == left_page, "mouse navigation stays in the clicked pane");
#endif
        fresh->toggle_local_canvas(); settle();
        check(!fresh->split_pane_ && fresh->doc()->get_path()==b, "close from canvas keeps PDF");
        fresh->open_document(a); fresh->toggle_local_canvas(); settle();
        expect(fresh->split_pane_,1.5,1500);
        qInfo("PASS: automatic reading state, closed/open tab membership, reorder, independent windows/splits, workspace switches and exit");
        result = 0;
    } catch(const std::exception& e) { qCritical("FAIL: %s", e.what()); }
    QCoreApplication::exit(result);
}
static void schedule() { QTimer::singleShot(1200,qApp,run); }
Q_COREAPP_STARTUP_FUNCTION(schedule)
int main(int, char** argv) {
    QStandardPaths::setTestModeEnabled(true); QTemporaryDir temp; directory=temp.path();
    char option[]="--instance-name", name[]="sioyek-workspace-reading-test";
    char* args[]={argv[0],argv[1],option,name}; sioyek_application_main(4,args); return result;
}
