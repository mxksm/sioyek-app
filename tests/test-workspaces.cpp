#define main sioyek_application_main
#include "../pdf_viewer/main.cpp"
#undef main
#include "../pdf_viewer/workspace_store.h"
#include "../pdf_viewer/ink_lasso.h"
#include <QTemporaryDir>
#include <QEventLoop>
#include <QLineEdit>
#include <QClipboard>
#include <QMessageBox>
#include <QListView>
#include <stdexcept>
#include <cmath>

static QString directory;
static int result = 1;
static void check(bool condition, const char* message) { if (!condition) throw std::runtime_error(message); }
static void settle(int ms = 150) { QEventLoop loop; QTimer::singleShot(ms, &loop, &QEventLoop::quit); loop.exec(); }
static void write(const QString& path, const QByteArray& bytes) {
    QFile file(path); check(file.open(QIODevice::WriteOnly), "open fixture"); check(file.write(bytes) == bytes.size(), "write fixture");
}
static QByteArray read(const QString& path) { QFile file(path); check(file.open(QIODevice::ReadOnly), "read fixture"); return file.readAll(); }
static void set_view(MainWidget* pane, float zoom, float x, float y) {
    pane->main_document_view->set_book_state(OpenedBookState{zoom,x,y}); pane->invalidate_render();
}
static void expect_view(MainWidget* pane, float zoom, float x, float y) {
    const auto v = pane->main_document_view->get_state().book_state;
    if (!(std::abs(v.zoom_level-zoom)<0.01 && std::abs(v.offset_x-x)<0.1 && std::abs(v.offset_y-y)<0.1))
        qInfo() << "VIEW" << v.zoom_level << v.offset_x << v.offset_y << "expected" << zoom << x << y;
    check(std::abs(v.zoom_level-zoom)<0.01 && std::abs(v.offset_x-x)<0.1 && std::abs(v.offset_y-y)<0.1,
        "exact saved zoom and offsets restored");
}
static void key(int code, Qt::KeyboardModifiers mods = Qt::NoModifier, QString text = {}) {
    auto target = QApplication::focusWidget();
    if (!target) qInfo() << "NO FOCUS FOR KEY" << code;
    check(target, "key target exists");
    QKeyEvent press(QEvent::KeyPress,code,mods,text); QApplication::sendEvent(target,&press);
    QKeyEvent release(QEvent::KeyRelease,code,mods,text);
    if (QApplication::focusWidget()) QApplication::sendEvent(QApplication::focusWidget(),&release);
    settle();
}
static void test_save_recent_tabs(MainWidget* owner, const std::wstring& a, const std::wstring& b) {
    const auto c = (directory + "/c.pdf").toStdWString();
    write(QString::fromStdWString(c), blank_canvas_pdf(14));
    if (owner->split_pane_) {
        owner->toggle_split(owner->pdf_splitter_->orientation()); settle();
    }
    for (int layout : {0, 1, 2}) for (int focused : {0, 1}) {
        if (!layout && focused) continue;
        owner->window_tabs = {};
        owner->remembered_split_view_.reset();
        owner->open_document(b); owner->open_document(a);
        if (layout) {
            owner->toggle_split(layout == 1 ? Qt::Horizontal : Qt::Vertical); settle();
            owner->split_pane_->open_document(focused ? a : b);
            owner->open_document(focused ? b : a);
            owner->focus_split_pane(focused); settle();
        }
        auto pane = owner->active_pane();
        QString error;
        check(pane->save_workspace("MRU save", error), "save initial A/B workspace");
        pane->open_document(c); settle();
        const auto recent = owner->window_tabs.recent_paths();
        check(recent == std::vector<std::wstring>({c,a,b}), "C has A as its previous PDF");
        key(Qt::Key_S, Qt::ControlModifier | Qt::ShiftModifier, "S");
        check(pane->text_command_line_edit_container->isVisible(), "save shortcut opens name prompt");
        check(owner->window_tabs.recent_paths() == recent, "opening save prompt preserves MRU");
        check(pane->text_command_line_edit->text() == "MRU save", "save prompt defaults to same workspace name");
        key(Qt::Key_Escape);
        key(Qt::Key_Escape);
        check(!pane->text_command_line_edit_container->isVisible(), "Escape cancels save prompt");
        check(owner->active_pane() == pane && owner->window_tabs.recent_paths() == recent,
            "canceling save prompt preserves pane and recent tabs");
        key(Qt::Key_S, Qt::ControlModifier | Qt::ShiftModifier, "S");
        key(Qt::Key_Return);
        check(!pane->text_command_line_edit_container->isVisible(), "Enter updates existing workspace");
        check(owner->active_pane() == pane && pane->doc()->get_path() == c, "workspace save preserves active PDF");
        check(owner->window_tabs.recent_paths() == recent, "workspace save preserves recent-tab order");
        pane->execute_macro_if_enabled(L"goto_recent_tab");
        check(pane->doc()->get_path() == a, "a after workspace save returns to A, not companion B");
        pane->execute_macro_if_enabled(L"goto_recent_tab");
        check(pane->doc()->get_path() == c, "repeated a returns to C after workspace save");
        check(owner->load_workspace("MRU save", error), "reload updated workspace"); settle();
        check(owner->window_tabs.recent_paths() == recent, "saved workspace stores the original MRU order");
        if (layout) owner->toggle_split(layout == 1 ? Qt::Horizontal : Qt::Vertical);
        settle();
    }
    qInfo("PASS: workspace save prompt preserves recent tabs in single, side-by-side and stacked views");
}

static void run() {
    try {
        standard_data_path = Path(directory.toStdWString());
        last_opened_file_address_path = standard_data_path.slash(L"session.txt");
        auto owner = windows.front(); owner->window_tabs = {};
        const auto keys = directory + "/keys.config";
        write(keys, "save_workspace <D-S>\nopen_workspace <D-P>\n");
        owner->input_handler->reload_config_files(default_keys_path, {Path(keys.toStdWString())});
        const auto a = (directory + "/a.pdf").toStdWString(), b = (directory + "/b.pdf").toStdWString();
        write(QString::fromStdWString(a), blank_canvas_pdf(10));
        write(QString::fromStdWString(b), blank_canvas_pdf(12));
        if (qEnvironmentVariableIsSet("SIOYEK_WORKSPACE_MRU_ONLY")) {
            test_save_recent_tabs(owner, a, b);
            result = 0; QCoreApplication::quit(); return;
        }
        owner->open_document(a); set_view(owner,1.5,10,1200);
        owner->open_document(b); set_view(owner,1.2,20,1800);
        owner->toggle_split(); settle();
        owner->focus_split_pane(0); owner->select_tab(0);
        set_view(owner,1.5,10,1200);
        owner->focus_split_pane(1); auto right = owner->split_pane_.data(); right->select_tab(1);
        owner->pdf_splitter_->setSizes({600,300}); settle();
        set_view(owner,1.5,10,1200); set_view(right,1.2,20,1800);
        QString error;
        check(right->save_workspace("Topology / α",error), "save named workspace from right pane");
        {
            persistence::WorkspaceStore store(directory + "/recency.json");
            const auto snapshot = owner->workspace_snapshot();
            check(store.save("Alpha",snapshot,error) && store.save("Zulu",snapshot,error), "save usage fixtures");
            std::vector<persistence::WorkspaceSummary> listed;
            check(store.list(listed,error) && listed[0].name=="Zulu", "newest saved workspace first");
            check(store.save_previous(snapshot,"Zulu",error), "save automatic previous workspace");
            check(store.list(listed,error) && listed[0].name.isEmpty() && listed[1].name=="Zulu", "previous session stays above most recently used workspaces");
            check(store.remove({},error), "remove automatic test entry");
            check(store.mark_used("Alpha",error), "record workspace use");
            persistence::WorkspaceStore reopened(directory + "/recency.json");
            check(reopened.list(listed,error) && listed[0].name=="Alpha", "usage order survives reopening store");
            check(store.save_reading("Zulu",snapshot,{},error), "background reading update");
            check(store.list(listed,error) && listed[0].name=="Alpha", "autosave does not reorder usage");
            check(store.remove("Alpha",error) && store.list(listed,error) && listed.size()==1 && listed[0].name=="Zulu", "deletion cleans usage order");
        }
        settle();check(owner->custom_status_message.find(L"Saved workspace:")==0,"workspace save shows confirmation");
        settle(3200);check(owner->custom_status_message.empty() && !owner->status_label_left->text().contains("Saved workspace:"),"workspace confirmation expires from UI");
        owner->set_status_message(L"Earlier",100);settle(50);
        owner->set_status_message(L"Newer",300);settle(100);
        check(owner->custom_status_message==L"Newer","old timeout cannot clear replacement notice");
        settle(250);check(owner->custom_status_message.empty(),"replacement notice expires on its own timer");
        owner->set_status_message(L"Persistent custom status",0);settle(150);
        check(owner->custom_status_message==L"Persistent custom status" && !owner->status_message_timer_->isActive(),"explicit persistent status stays");
        owner->set_status_message(L"");
        { InkLasso lasso(owner);
          QKeyEvent quote(QEvent::KeyPress,Qt::Key_QuoteDbl,Qt::NoModifier,"\"");lasso.handle_key(&quote);
          check(owner->custom_status_message==L"Ink register: a-z" && !owner->status_message_timer_->isActive(),"active register prompt does not expire");
          QKeyEvent reg(QEvent::KeyPress,Qt::Key_A,Qt::NoModifier,"a");lasso.handle_key(&reg);
          check(owner->custom_status_message.empty(),"register prompt clears when answered");
          lasso.handle_key(&quote);lasso.clear();check(owner->custom_status_message.empty(),"leaving lasso clears register prompt");
        }
        // Exercise raw snapshot restoration in an unnamed session so its
        // temporary layouts do not autosave over the named fixture.
        owner->workspace_name_.clear();
        const auto original = owner->capture_workspace();
        const auto inactive_b = owner->window_tabs.state(b).value();
        check(original["tabs"].toArray().size()==2 && original["panes"].toArray().size()==2 && original["focus"].toInt()==1,
            "snapshot captures entire window from either pane");
        owner->toggle_split(Qt::Vertical); settle();
        owner->pdf_splitter_->setSizes({200,400}); settle();
        set_view(owner,1.5,0,1200); set_view(owner->split_pane_,1.2,0,1800);
        const auto stacked = owner->capture_workspace();
        check(stacked["split_layout"].toString()=="stacked", "workspace stores stacked orientation");
        check(owner->apply_workspace(original,error), "switch from stacked workspace to side-by-side"); settle();
        check(owner->apply_workspace(stacked,error), "restore stacked workspace"); settle();
        check(owner->pdf_splitter_->orientation()==Qt::Vertical && owner->active_pane()==owner->split_pane_,
            "stacked workspace restores orientation and focus");
        const auto heights = owner->pdf_splitter_->sizes();
        check(std::abs(double(heights[0])/(heights[0]+heights[1])-stacked["split_fraction"].toDouble())<0.02,
            "stacked workspace restores height ratio");
        expect_view(owner,1.5,0,1200); expect_view(owner->split_pane_,1.2,0,1800);
        auto legacy = original; legacy.remove("split_layout");
        check(owner->apply_workspace(legacy,error), "older workspaces still load"); settle();
        check(owner->pdf_splitter_->orientation()==Qt::Horizontal, "old workspace defaults to side-by-side");
        qInfo("PASS: stacked workspace orientation, proportions, focus, positions and legacy compatibility");
        owner->focus_split_pane(0); owner->toggle_split(); owner->open_blank_canvas(); owner->window_tabs = {};
        const auto before_switch = owner->capture_workspace();
        check(owner->load_workspace("Topology / α",error), "restore named workspace"); settle();
        check(owner->window_tabs.paths() == std::vector<std::wstring>{a,b}, "tab order restored");
        check(owner->doc()->get_path()==a && owner->split_pane_ && owner->split_pane_->doc()->get_path()==b &&
            owner->active_pane()==owner->split_pane_, "split documents and focus restored");
        expect_view(owner,1.5,10,1200); expect_view(owner->split_pane_,1.2,20,1800);
        const auto sizes=owner->pdf_splitter_->sizes();
        qInfo() << "SPLIT" << sizes << "expected fraction" << original["split_fraction"].toDouble();
        check(std::abs(double(sizes[0])/(sizes[0]+sizes[1])-original["split_fraction"].toDouble())<0.02, "split ratio restored");
        QApplication::setActiveWindow(owner); owner->active_pane()->setFocus();
        struct PickerPaintSpy : QObject {
            int paints = 0;
            bool eventFilter(QObject* obj, QEvent* event) override {
                if (event->type() == QEvent::Paint && dynamic_cast<DocumentPicker*>(obj)) ++paints;
                return false;
            }
        } spy;
        qApp->installEventFilter(&spy);
        const auto mods = Qt::ControlModifier | Qt::ShiftModifier;
        QKeyEvent pressP(QEvent::KeyPress, Qt::Key_P, mods, "P");
        auto pdfFocus = QApplication::focusWidget();
        QApplication::sendEvent(pdfFocus, &pressP);
        settle(400);
        check(QApplication::focusWidget() == pdfFocus && owner->active_pane()->current_widget_stack.empty(), "held P leaves focus on PDF and picker hidden");
        check(spy.paints == 0, "holding P past 250 ms keeps picker hidden");
        key(Qt::Key_Return, mods);
        QKeyEvent releaseP(QEvent::KeyRelease, Qt::Key_P, Qt::NoModifier);
        QApplication::sendEvent(QApplication::focusWidget(), &releaseP);
        settle();
        check(spy.paints == 0, "quick workspace switch paints no popup");
        check(!owner->split_pane_ && owner->window_tabs.paths().empty() && is_blank_canvas(owner->doc()->get_path()),
            "previous scratch-only session restored without a numbered canvas tab");
        check(owner->load_workspace("Topology / α",error), "repeat workspace switch"); settle();
        owner->focus_split_pane(0); owner->select_tab(1); expect_view(owner,inactive_b.zoom_level,inactive_b.offset_x,inactive_b.offset_y);
        owner->select_tab(0); expect_view(owner,1.5,10,1200);
        owner->workspace_name_.clear();
        owner->focus_split_pane(1); owner->split_pane_->select_tab(0); set_view(owner->split_pane_,2.0,40,2500);
        check(owner->save_workspace("Same PDF",error), "save independent views of one PDF");
        owner->workspace_name_.clear();
        owner->open_blank_canvas();
        check(owner->load_workspace("Same PDF",error), "restore two views of the same PDF"); settle();
        check(owner->doc()==owner->split_pane_->doc(), "shared document object preserved");
        expect_view(owner,1.5,10,1200); expect_view(owner->split_pane_,2.0,40,2500);
        owner->split_pane_->open_blank_canvas();
        check(owner->save_workspace("Study + scratch",error), "save PDF with hidden scratch pane");
        check(owner->load_workspace("Topology / α",error) && owner->load_workspace("Study + scratch",error), "restore scratch split"); settle();
        check(owner->window_tabs.paths().size()==2 && is_blank_canvas(owner->split_pane_->doc()->get_path()), "canvas remains hidden after workspace restore");
        // A second window can read the on-disk store; loading it leaves the first window untouched.
        auto sibling = owner->handle_new_window(); settle();
        check(sibling->load_workspace("Topology / α",error), "workspaces are shared across windows"); settle();
        check(is_blank_canvas(owner->split_pane_->doc()->get_path()), "loading affects only the invoking window");
        sibling->close(); settle();
        // Missing files do not block available tabs or destroy the saved snapshot.
        check(QFile::rename(QString::fromStdWString(b),QString::fromStdWString(b)+".away"), "hide fixture PDF");
        check(owner->load_workspace("Topology / α",error), "workspace loads despite missing PDF");settle();
        check(owner->window_tabs.paths().size()==1 && owner->window_tabs.index(b)<0,"missing workspace tab omitted");
        check(is_blank_canvas(owner->split_pane_->doc()->get_path()),"missing pane opens canvas");
        check(owner->doc()->get_path()==a,"available pane restored");
        check(owner->save_workspace("Missing only",error),"save recovered layout");
        // Selecting a tab whose file vanished removes it without opening a broken document.
        owner->window_tabs.add(b,false);
        owner->select_tab(owner->window_tabs.index(b));
        check(owner->window_tabs.index(b)<0 && owner->doc()->get_path()==a,"select deleted tab removes stale entry and preserves current PDF");
        owner->window_tabs.add(b,false);
        owner->split_pane_->close_current_tab();
        check(owner->window_tabs.index(b)<0,"close from fallback canvas removes stale tabs");
        check(QFile::rename(QString::fromStdWString(b)+".away",QString::fromStdWString(b)), "restore fixture PDF");
        check(owner->load_workspace("Topology / α",error),"previously missing PDF returns when available");settle();
        check(owner->window_tabs.index(b)>=0,"saved workspace retains unavailable path");
        owner->workspace_name_.clear();
        auto missing_all=original;
        auto missing_tabs=missing_all["tabs"].toArray();
        for(int i=0;i<missing_tabs.size();++i) missing_tabs[i]=missing_tabs[i].toString()+".missing";
        auto missing_panes=missing_all["panes"].toArray();
        for(int i=0;i<missing_panes.size();++i) {
            auto p=missing_panes[i].toObject();p["path"]=p["path"].toString()+".missing";
            p["tab_views"]=QJsonArray();missing_panes[i]=p;
        }
        missing_all["tabs"]=missing_tabs;missing_all["panes"]=missing_panes;
        check(owner->apply_workspace(missing_all,error),"all missing workspace still opens");
        check(owner->window_tabs.paths().empty() && is_blank_canvas(owner->doc()->get_path()),"all missing workspace uses canvas");
        check(owner->load_workspace("Topology / α",error),"restore fixture workspace");settle();
        const auto store_bytes=read(workspace_store_path());
        write(workspace_store_path(),"broken json");
        check(!owner->save_workspace("New",error) && read(workspace_store_path())=="broken json", "corrupt store is not overwritten");
        write(workspace_store_path(),store_bytes);
        check(!owner->save_workspace("  ",error), "empty workspace name rejected");
        // Exercise the actual picker and deferred command from the disposable right pane.
        owner->focus_split_pane(1); QApplication::setActiveWindow(owner); owner->split_pane_->setFocus();
        key(Qt::Key_P, Qt::ControlModifier | Qt::ShiftModifier, "P");
        auto picker=dynamic_cast<DocumentPicker*>(owner->split_pane_->current_widget_stack.back()); check(picker,"workspace picker exists");
        check(spy.paints > 0,"workspace picker appears immediately on P release");
        qApp->removeEventFilter(&spy);
        auto search=picker->findChild<QLineEdit*>(); auto list=picker->findChild<QListView*>();
        check(search->isReadOnly() && picker->parentWidget()==owner,"workspace picker uses Vim normal mode and full-window overlay");
        search->setText("Topology / α"); settle();
        key(Qt::Key_Y, Qt::NoModifier, "y"); key(Qt::Key_Y, Qt::NoModifier, "y");
        check(QApplication::clipboard()->text() == "Topology / α", "yy copies the exact workspace name, preserving slashes and Unicode");
        check(list->model()->rowCount()==1 && list->model()->index(0,0).data().toString()=="Topology / α",
            "workspace names retain slashes and Unicode and are searchable");
        key(Qt::Key_Return); settle();
        check(owner->split_pane_ && owner->split_pane_->doc()->get_path()==b,"Enter switches workspace safely from right pane");
        key(Qt::Key_S, Qt::ControlModifier | Qt::ShiftModifier, "S");
        auto edit=qobject_cast<QLineEdit*>(QApplication::focusWidget());
        qInfo() << "SAVE PROMPT" << QApplication::focusWidget() << (edit ? edit->text() : "no edit");
        check(edit && edit->text()=="Topology / α", "save prompt prefills the last workspace name");
        key(Qt::Key_Escape);
        // Deletion uses the visible selection, persists immediately, and never closes PDFs.
        const auto layout_before_delete = owner->capture_workspace();
        check(owner->save_workspace("Delete B",error) && owner->save_workspace("Delete A",error), "save deletion fixtures");
        QApplication::setActiveWindow(owner); owner->active_pane()->setFocus(); settle();
        key(Qt::Key_P, Qt::ControlModifier | Qt::ShiftModifier, "P");
        picker=dynamic_cast<DocumentPicker*>(owner->active_pane()->current_widget_stack.back());
        check(picker,"deletion picker exists");
        search=picker->findChild<QLineEdit*>(); list=picker->findChild<QListView*>();
        search->setText("Delete"); settle();
        check(list->model()->rowCount()==2,"filtered deletion fixtures");
        key(Qt::Key_Backspace,Qt::ControlModifier);
        QJsonObject saved;
        check(read_workspace_store(saved,error) && !saved["workspaces"].toObject().contains("Delete A") &&
            saved["workspaces"].toObject().contains("Delete B"),"normal-mode deletion persists only selected workspace");
        check(list->currentIndex().data().toString()=="Delete B" && search->text()=="Delete","next result selected and query preserved");
        key(Qt::Key_I,Qt::NoModifier,"i");
        key(Qt::Key_Backspace,Qt::ControlModifier);
        check(list->model()->rowCount()==0 && search->text()=="Delete","insert-mode deletion preserves query");
        check(read_workspace_store(saved,error) && !saved["workspaces"].toObject().contains("Delete B"),"insert-mode deletion persisted");
        key(Qt::Key_Backspace,Qt::ControlModifier); // No selection: harmless.
        search->setText("Previous session"); settle();
        key(Qt::Key_Backspace,Qt::ControlModifier);
        check(read_workspace_store(saved,error) && !saved.contains("previous") && !saved.contains("previous_name"),"automatic recovery entry can be deleted");
        search->setText("Topology / α"); settle();
        const auto valid_store=read(workspace_store_path());
        write(workspace_store_path(),"broken json");
        QTimer::singleShot(100, [] {
            if (auto dialog = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) dialog->accept();
        });
        key(Qt::Key_Backspace,Qt::ControlModifier);
        check(list->model()->rowCount()==1 && read(workspace_store_path())=="broken json","failed deletion retains row and storage");
        write(workspace_store_path(),valid_store);
        QApplication::setActiveWindow(owner); search->setFocus(); settle();
        key(Qt::Key_Escape); key(Qt::Key_Escape);
        check(owner->capture_workspace()==layout_before_delete && QFileInfo::exists(QString::fromStdWString(a)) &&
            QFileInfo::exists(QString::fromStdWString(b)),"deletion leaves open layout and PDF files untouched");
        qInfo("PASS: named workspace persistence, split state, independent tab views, scratch canvas, previous session, validation and Vim picker");
        test_save_recent_tabs(owner, a, b);
        result=0; QCoreApplication::exit(0);
    } catch(const std::exception& e) { qCritical("FAIL: %s",e.what()); QCoreApplication::exit(1); }
}
static void schedule() { QTimer::singleShot(1200,qApp,run); }
Q_COREAPP_STARTUP_FUNCTION(schedule)
int main(int argc,char** argv) {
    QStandardPaths::setTestModeEnabled(true); QTemporaryDir temp; directory=temp.path();
    char option[]="--instance-name",name[]="sioyek-workspaces-test";
    char* args[]={argv[0],argv[1],option,name}; sioyek_application_main(4,args); return result;
}
