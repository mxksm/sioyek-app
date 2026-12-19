#define main sioyek_application_main
#include "../pdf_viewer/main.cpp"
#undef main
#include "../pdf_viewer/workspace_store.h"
#include "../pdf_viewer/pdf_picker.h"
#include "../pdf_viewer/pdf_text_cursor.h"
#include <QClipboard>
#include <QMimeData>
#include <QSaveFile>
#include <QEventLoop>
#include <stdexcept>

static int result=1;
static void check(bool ok,const char* message) { if (!ok) throw std::runtime_error(message); }
static void settle(int ms=100) { QEventLoop loop; QTimer::singleShot(ms,&loop,&QEventLoop::quit);loop.exec(); }
static void run() {
    auto prior = std::make_unique<QMimeData>();
    if (const auto data = QApplication::clipboard()->mimeData())
        for (const auto& format : data->formats()) prior->setData(format, data->data(format));
    try {
    auto pane=windows.front();
    const auto path=QString::fromStdWString(pane->doc()->get_path());
    const auto dir=QFileInfo(path).absoluteDir();
    standard_data_path=Path(dir.path().toStdWString());
    last_opened_file_address_path=standard_data_path.slash(L"session.txt");
    auto other=dir.filePath("exercises.pdf");
    auto key=[&](int code,QString text,Qt::KeyboardModifiers mods=Qt::NoModifier){
        QKeyEvent event(QEvent::KeyPress,code,mods,text); pane->key_event(false,&event);settle(30);
    };
    pane->resize(1120,790);pane->setFocus();settle();
    auto view=pane->dv();
    view->set_zoom_level(2,true);
    view->set_offset_y(10);
    auto next=[&]{key(Qt::Key_BracketRight,"]");key(Qt::Key_S,"s");};
    auto check_centered=[&](int page){
        const float zoom=view->get_zoom_level(), x=view->get_offset_x(), y=view->get_offset_y();
        check(view->get_center_page_number()==page,"section page");
        key(Qt::Key_Z,"z");key(Qt::Key_Z,"z");
        check(std::abs(view->get_offset_y()-y)<1 && std::abs(view->get_offset_x()-x)<1 &&
              std::abs(view->get_zoom_level()-zoom)<0.001,"section jump matches zz");
    };
    next(); check_centered(0);
    const auto first=view->section_anchor_y;
    next(); check(view->section_anchor_y>first,"nested same-page section");
    key(Qt::Key_BracketLeft,"[");key(Qt::Key_S,"s");
    check(view->section_anchor_y==first,"previous section");
    for(int i=0;i<4;i++) next();
    check_centered(1);
    key(Qt::Key_BracketLeft,"[");key(Qt::Key_S,"s");
    check_centered(0);
    view->set_offset_y(320);
    pane->doc()->add_bookmark(L"One",450);
    pane->doc()->add_bookmark(L"Two",590);
    key(Qt::Key_BracketRight,"]");key(Qt::Key_A,"a");
    check(std::abs(view->get_offset_y()-450)<1,"next annotation");
    view->set_offset_y(680);
    key(Qt::Key_BracketLeft,"[");key(Qt::Key_A,"a");
    check(std::abs(view->get_offset_y()-590)<1,"previous annotation");
    qInfo("PASS: section and annotation navigation");
    const auto& index=pane->doc()->get_page_index(0);
    auto pos=index.text.find(L"Tv");
    check(pos!=std::wstring::npos,"formula characters");
    view->selected_character_rects={DocumentRect(index.rects[pos],0).to_absolute(pane->doc())};
    pane->selected_text=L"T";
    key(Qt::Key_Y,"Y",Qt::ShiftModifier);
    check(QApplication::clipboard()->text().contains("\\langle Tv,w\\rangle"),"Shift Y copies source math");
    pane->clear_selected_text();
    const auto point=DocumentRect(index.rects[pos],0).rect.center();
    pane->pdf_text_cursor_=std::make_unique<PdfTextCursor>(pane->doc(),DocumentPos{0,point.x,point.y});
    pane->update_pdf_text_selection(false);
    QApplication::clipboard()->clear();
    key(Qt::Key_Y,"Y",Qt::ShiftModifier);
    check(!pane->pdf_text_cursor_->selecting() && QApplication::clipboard()->text().contains("\\begin{equation}"),"visual yank");
    pane->finish_pdf_text_selection();
    pane->set_status_message(L"");
    qInfo("PASS: real SyncTeX display source");
    pane->open_document(other.toStdWString());
    pane->toggle_split();settle();
    pane->select_tab(0);auto right=pane->split_pane_.data();right->select_tab(1);
    pane->pdf_splitter_->setSizes({560,550});settle();
    view->set_zoom_level(0.55,true);view->set_offset_y(390);
    right->dv()->set_zoom_level(0.55,true);right->dv()->set_offset_y(1080);
    pane->focus_split_pane(0);
    QString error;
    auto saved=pane->workspace_snapshot();
    auto stacked=saved;stacked.orientation=Qt::Vertical;stacked.split_fraction=0.4;
    check(workspace_store().save("Seminar",stacked,error),"stacked fixture");
    auto single=saved;single.panes.resize(1);
    check(workspace_store().save("Reading list",single,error),"single fixture");
    check(workspace_store().save("Linear algebra",saved,error),"split fixture");
    pane->handle_open_workspace();settle();
    check(!pane->current_widget_stack.back()->findChild<QWidget*>("workspacePreview"),"workspace list defaults to no preview");
    pane->handle_escape();settle();
    check(pane->config_manager->deserialize_config("show_workspace_previews", L"1"),"enable optional previews");
    pane->handle_open_workspace();settle(900);
    auto picker=dynamic_cast<DocumentPicker*>(pane->current_widget_stack.back());
    auto panel=picker->findChild<QWidget*>("workspacePreview");
    check(panel,"workspace previews");
    auto previews=panel->findChildren<QWidget*>("pdfPickerPreview");
    check(previews.size()==2 && static_cast<PdfPickerPreview*>(previews[0])->has_preview() &&
        static_cast<PdfPickerPreview*>(previews[1])->current_page()==1,"preview shows saved second page");
    if (qEnvironmentVariableIsSet("SIOYEK_DEMO")) pane->grab().save("/tmp/sioyek-workspace-demo.png");
    picker->get_view()->setCurrentIndex(picker->get_view()->model()->index(1,0));settle();
    check(previews[1]->isHidden(),"single workspace hides second pane");
    picker->get_view()->setCurrentIndex(picker->get_view()->model()->index(2,0));settle(450);
    check(previews[1]->y()>previews[0]->y(),"stacked workspace");
    if (qEnvironmentVariableIsSet("SIOYEK_DEMO")) pane->grab().save("/tmp/sioyek-workspace-stacked.png");
    pane->handle_escape();settle();
    qInfo("PASS: workspace previews");
    QFile input(other);check(input.open(QIODevice::ReadOnly),"read replacement");
    QSaveFile output(path);check(output.open(QIODevice::WriteOnly),"open replacement");
    output.write(input.readAll());check(output.commit(),"commit replacement");
    pane->reload(false);settle(900);
    check(!view->reload_bars.empty(),"mark visual changes after reload");
    if (qEnvironmentVariableIsSet("SIOYEK_DEMO")) pane->grab().save("/tmp/sioyek-diff-demo.png");
    settle(4200);check(view->reload_bars.empty(),"diff expires");
    qInfo("PASS: temporary reload marks");

    pane->toggle_split();settle();
    auto original=dir.filePath("before.pdf");
    pane->open_document(original.toStdWString());
    view->set_zoom_level(0.5,true);
    view->set_offset_y(730);
    pane->invalidate_render();settle(800);
    check(pane->doc()->get_page_index(1).text.find(L"Agent")!=std::wstring::npos,"table starts on second page");
    QFile shorter(dir.filePath("after.pdf"));
    QSaveFile replace(original);
    check(shorter.open(QIODevice::ReadOnly) && replace.open(QIODevice::WriteOnly),"open reflow fixture");
    replace.write(shorter.readAll());
    check(replace.commit(),"commit reflow");
    pane->reload(false);settle(900);
    const auto& page=pane->doc()->get_page_index(0);
    check(page.text.find(L"Agent")!=std::wstring::npos,"table moved onto first page");
    const auto join=page.text.find(L"Therefore");
    check(join!=std::wstring::npos,"find deletion point");
    for(const auto& mark:view->reload_bars)
        qInfo("Reflow mark page %d, y %.1f to %.1f",mark.page+1,mark.rect.y0,mark.rect.y1);
    check(view->reload_bars.size()==1,"a sentence deletion should have just one marker");
    const auto& mark=view->reload_bars.front();
    check(mark.page==0 && mark.rect.y1-mark.rect.y0<24 &&
        std::abs(mark.rect.center().y-page.rects[join].center().y)<10,"only the deletion line is marked");
    if(qEnvironmentVariableIsSet("SIOYEK_DEMO")) pane->grab().save("/tmp/sioyek-reflow.png");
    qInfo("PASS: sentence deletion with a table moving across pages");
    result=0;
    } catch(const std::exception& e){qCritical("FAIL: %s",e.what());}
    QApplication::clipboard()->setMimeData(prior.release());
    QCoreApplication::exit(result);
}
static void schedule(){QTimer::singleShot(1000,qApp,run);}
Q_COREAPP_STARTUP_FUNCTION(schedule)
int main(int,char** argv){
    QStandardPaths::setTestModeEnabled(true);
    char opt[]="--instance-name",name[]="sioyek-research-test"; char* args[]={argv[0],argv[1],opt,name};
    sioyek_application_main(4,args);return result;
}
