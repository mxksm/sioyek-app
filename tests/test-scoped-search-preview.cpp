#define main sioyek_application_main
#include "../pdf_viewer/main.cpp"
#undef main
#include "../pdf_viewer/pdf_text_cursor.h"
#include <QTemporaryDir>
#include <QEventLoop>
#include <stdexcept>
extern bool ALPHABETIC_LINK_TAGS;
static int result = 1;
static void check(bool ok, const char* message) { if (!ok) throw std::runtime_error(message); }
static void settle() { QEventLoop loop; QTimer::singleShot(60, &loop, &QEventLoop::quit); loop.exec(); }
static void type(MainWidget* pane, const QString& text) {
    for (auto c : text) { QKeyEvent key(QEvent::KeyPress,c.toUpper().unicode(),c.isUpper()?Qt::ShiftModifier:Qt::NoModifier,QString(c)); pane->key_event(false,&key,false); settle(); }
}
static QByteArray fixture() {
    const QByteArray stream = "BT /F1 16 Tf 60 700 Td (left needle ) Tj 270 0 Td (right needle) Tj -270 -50 Td (preview page two) Tj 0 -50 Td (external website) Tj ET";
    const QByteArray second = "BT /F1 16 Tf 60 700 Td (another needle) Tj ET";
    QList<QByteArray> objects = {
        "<< /Type /Catalog /Pages 2 0 R >>",
        "<< /Type /Pages /Kids [3 0 R 5 0 R] /Count 2 >>",
        "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 600 800] /Resources << /Font << /F1 7 0 R >> >> /Contents 4 0 R /Annots [8 0 R 9 0 R] >>",
        "<< /Length " + QByteArray::number(stream.size()) + " >>\nstream\n" + stream + "\nendstream",
        "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 600 800] /Resources << /Font << /F1 7 0 R >> >> /Contents 6 0 R >>",
        "<< /Length " + QByteArray::number(second.size()) + " >>\nstream\n" + second + "\nendstream",
        "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>",
        "<< /Type /Annot /Subtype /Link /Rect [60 646 220 669] /Dest [5 0 R /XYZ 60 700 null] >>",
        "<< /Type /Annot /Subtype /Link /Rect [60 596 220 619] /A << /S /URI /URI (https://example.com) >> >>"
    };
    QByteArray pdf = "%PDF-1.4\n"; QList<int> offsets;
    for (int i=0; i<objects.size(); ++i) { offsets << pdf.size(); pdf += QByteArray::number(i+1)+" 0 obj\n"+objects[i]+"\nendobj\n"; }
    const int xref = pdf.size(); pdf += "xref\n0 10\n0000000000 65535 f \n";
    for (int offset : offsets) pdf += QByteArray::number(offset).rightJustified(10,'0')+" 00000 n \n";
    return pdf+"trailer\n<< /Size 10 /Root 1 0 R >>\nstartxref\n"+QByteArray::number(xref)+"\n%%EOF\n";
}
static void test_preview_navigation(MainWidget* pane) {
    const auto original = pane->dv()->get_state().book_state;
    auto owner = pane->tab_owner();
    auto other = owner->split_pane_ ? (pane==owner ? owner->split_pane_.data() : owner) : nullptr;
    const auto otherOriginal = other ? other->dv()->get_state().book_state : original;
    owner->linked_navigation_ = other != nullptr;
    auto state = [&]() { return *pane->opengl_widget->get_overview_page(); };
    auto page = [&]() { return pane->doc()->get_offset_page_number(state().absolute_offset_y); };
    auto unchanged = [&]() {
        auto current = pane->dv()->get_state().book_state;
        check(std::abs(current.offset_x-original.offset_x)<0.01 && std::abs(current.offset_y-original.offset_y)<0.01 && current.zoom_level==original.zoom_level,
            "preview commands preserve underlying PDF position and zoom");
        if (other) {
            current=other->dv()->get_state().book_state;
            check(std::abs(current.offset_x-otherOriginal.offset_x)<0.01 && std::abs(current.offset_y-otherOriginal.offset_y)<0.01 && current.zoom_level==otherOriginal.zoom_level,
                "preview navigation is not mirrored to linked split pane");
        }
    };
    type(pane,"gg"); check(page()==0,"gg goes to first preview page"); unchanged();
    type(pane,"G"); check(page()==1,"G goes to last preview page"); unchanged();
    auto previous=state(); type(pane,"d"); check(std::abs(state().absolute_offset_y-previous.absolute_offset_y)<0.01,"last preview page stops d"); unchanged();
    type(pane,"l"); check(page()==0,"l goes to preceding preview page"); unchanged();
    previous=state(); type(pane,"l"); check(std::abs(state().absolute_offset_y-previous.absolute_offset_y)<0.01,"first preview page stops l");
    type(pane,"d"); check(page()==1,"d goes to next preview page"); unchanged();
    type(pane,"gg"); previous=state(); type(pane,"j"); check(state().absolute_offset_y>previous.absolute_offset_y,"j scrolls preview down");
    type(pane,"k"); check(std::abs(state().absolute_offset_y-previous.absolute_offset_y)<0.1,"k reverses preview scroll"); unchanged();
    previous=state(); type(pane,"K"); check(state().zoom_level>previous.zoom_level,"K zooms preview in");
    previous=state(); type(pane,"r"); check(state().absolute_offset_x<previous.absolute_offset_x,"r pans preview");
    previous=state(); type(pane,"e"); check(state().absolute_offset_x>previous.absolute_offset_x,"e pans preview in the opposite direction"); unchanged();
    previous=state(); type(pane,"J"); check(state().zoom_level<previous.zoom_level,"J zooms preview out"); unchanged();
    type(pane,"zz"); check(std::abs(state().absolute_offset_x)<0.01,"zz centers preview"); unchanged();
    type(pane,"p"); check(pane->text_command_line_edit_container->isVisible(),"p opens preview page prompt");
    pane->text_command_line_edit->setText("2");
    QKeyEvent enter(QEvent::KeyPress,Qt::Key_Return,Qt::NoModifier); QApplication::sendEvent(pane->text_command_line_edit,&enter); settle();
    check(page()==1,"p2 jumps only the preview"); unchanged();
    for (const auto& name : {"screen_up","screen_down","fit_to_page_height","fit_to_page_width","goto_top_of_page","goto_bottom_of_page"}) {
        pane->advance_command(pane->command_manager->get_command_with_name(pane,name)); unchanged();
    }
    type(pane,"p"); pane->handle_escape();
    check(pane->opengl_widget->get_overview_page() && !pane->pending_command_instance && !pane->text_command_line_edit_container->isVisible(),"canceling page prompt keeps the preview open");
    owner->linked_navigation_=false;
}
static void test(MainWidget* pane) {
    pane->setFocus(); pane->dv()->goto_page(0); pane->dv()->set_zoom_level(0.7f, true); pane->validate_render(); settle();
    for (int i=0; i<100 && !pane->doc()->is_super_fast_index_ready(); ++i) settle();
    check(pane->doc()->is_super_fast_index_ready(), "search index becomes ready");
    auto region = DocumentRect(fz_rect{50,70,240,120},0).to_absolute(pane->doc());
    auto scope = pane->make_search_scope({region});
    check(!scope.ranges.empty(), "rectangle maps to indexed text");
    pane->perform_search(L"needle", false, false, scope);
    check(pane->opengl_widget->get_num_search_results()==1, "scoped indexed search excludes adjacent column and other page");
    pane->opengl_widget->cancel_search(); pane->opengl_widget->goto_search_result(1); settle();
    check(pane->opengl_widget->get_num_search_results()==1, "n restores restricted search after Escape");
    pane->opengl_widget->goto_search_result(-1);
    check(pane->opengl_widget->get_num_search_results()==1, "N retains scope");
    pane->perform_search(L"needle");
    check(pane->opengl_widget->get_num_search_results()==3, "regular search remains document-wide");

    auto secondRegion = DocumentRect(fz_rect{50,70,240,120},1).to_absolute(pane->doc());
    auto multiple = pane->make_search_scope({region,secondRegion});
    pane->perform_search(L"needle",false,false,multiple);
    check(pane->opengl_widget->get_num_search_results()==2,"disjoint selection can span pages without admitting neighboring columns");
    const auto& indexed = pane->doc()->get_page_index(0);
    auto firstLetter = DocumentRect(indexed.rects.at(indexed.text.find(L"needle")),0).to_absolute(pane->doc());
    pane->perform_search(L"needle",false,false,pane->make_search_scope({firstLetter}));
    check(pane->opengl_widget->get_num_search_results()==0,"partial word selection does not admit a whole-word match outside its boundary");
    pane->perform_search(L"<1,1>needle");
    check(pane->opengl_widget->get_num_search_results()==2,"explicit first-page search uses one-based page numbers");
    pane->perform_search(L"needle",true,false,scope);
    check(pane->opengl_widget->get_num_search_results()==1,"regex path also respects scope");

    // Exercise the asynchronous search path independently of index readiness.
    std::vector<SearchResult> matches; std::mutex mutex; float progress=0; bool searching=true;
    auto cancelled = std::make_shared<std::atomic<bool>>(false);
    pane->pdf_renderer->add_request(pane->doc()->get_path(),0,L"needle",false,&matches,&progress,&searching,&mutex,{},cancelled,scope);
    for (;;) { { std::lock_guard<std::mutex> lock(mutex); if (!searching) break; } settle(); }
    check(matches.size()==1 && scope.contains(matches.front()), "background search enforces the same character scope");

    pane->handle_escape(); pane->dv()->goto_page(0);
    const auto& index = pane->doc()->get_page_index(0);
    const auto character = index.rects.at(index.text.find(L"needle"));
    pane->pdf_text_cursor_ = std::make_unique<PdfTextCursor>(pane->doc(),DocumentPos{0,(character.x0+character.x1)/2,(character.y0+character.y1)/2});
    pane->pdf_text_cursor_->move("iw"); pane->update_pdf_text_selection(false);
    check(pane->get_selected_text()==L"needle","fixture has real Vim word selection");
    pane->input_handler->reload_config_files(default_keys_path,user_keys_paths);
    type(pane," /");
    check(pane->pending_command_instance && pane->pending_command_instance->get_name()=="search_selection","Space / works from PDF visual mode");
    check(pane->text_command_line_edit_container->isVisible() && !pane->text_command_line_edit->isReadOnly(), "selection search opens ready to type");
    pane->text_command_line_edit->setText("needle");
    QKeyEvent enter(QEvent::KeyPress,Qt::Key_Return,Qt::NoModifier); QApplication::sendEvent(pane->text_command_line_edit,&enter); settle();
    check(!pane->pending_command_instance && pane->opengl_widget->get_num_search_results()==1,"selection command submits restricted query");
    pane->handle_escape(); pane->dv()->selected_character_rects.clear(); pane->clear_selected_rect();
    pane->advance_command(pane->command_manager->get_command_with_name(pane,"search_selection"));
    check(pane->rect_select_mode && pane->pending_command_instance,"no selection requests rectangle");
    pane->pending_command_instance->set_rect_requirement(region);
    pane->advance_command(std::move(pane->pending_command_instance)); settle();
    check(pane->text_command_line_edit_container->isVisible(),"rectangle leads to query prompt");
    pane->handle_escape(); pane->handle_escape();
    check(!pane->rect_select_mode && !pane->pending_command_instance,"Escape cancels restricted search cleanly");

    pane->dv()->goto_page(0); pane->validate_render(); settle();
    check(pane->num_visible_links()==2,"fixture links visible");
    auto before = pane->dv()->get_offset_y();
    type(pane," fp");
    check(pane->is_waiting_for_symbol(),"preview asks for numbered link");
    pane->pending_command_instance->set_symbol_requirement('0');
    pane->advance_command(std::move(pane->pending_command_instance)); settle();
    check(pane->opengl_widget->get_overview_page().has_value(),"internal link opens preview");
    check(std::abs(pane->dv()->get_offset_y()-before)<0.01,"preview preserves reading position");
    test_preview_navigation(pane);
    pane->handle_escape();
    check(!pane->opengl_widget->get_overview_page(),"Escape closes preview");
    pane->advance_command(pane->command_manager->get_command_with_name(pane,"overview_link"));
    pane->pending_command_instance->set_symbol_requirement('1');
    pane->advance_command(std::move(pane->pending_command_instance)); settle();
    check(!pane->opengl_widget->get_overview_page(),"external link is not interpreted as a PDF page");
    pane->handle_escape();
    pane->dv()->goto_page(1); pane->validate_render(); settle();
    check(pane->num_visible_links()==0,"second page has no links");
    type(pane," fp");
    check(!pane->pending_command_instance && !pane->opengl_widget->get_overview_page(),"no-link preview does not leave a waiting command");
    pane->handle_escape();
}
static void run() {
    try {
        ALPHABETIC_LINK_TAGS=false; auto owner=windows.front(); owner->resize(1200,900); owner->activateWindow(); settle();
        test(owner); owner->toggle_split(); settle(); check(owner->split_pane_,"split created"); test(owner->split_pane_);
        qInfo("PASS: indexed/background scoped search, whole-document reset, search resume, selection/rectangle commands, preview navigation and Escape in both panes");
        result=0;
    } catch(const std::exception& e) { qCritical("FAIL: %s",e.what()); }
    QCoreApplication::exit(result);
}
static void schedule(){QTimer::singleShot(1200,qApp,run);} Q_COREAPP_STARTUP_FUNCTION(schedule)
int main(int,char** argv) {
    QStandardPaths::setTestModeEnabled(true); QTemporaryDir dir; QByteArray path=(dir.path()+"/references.pdf").toUtf8();
    QFile file(QString::fromUtf8(path)); file.open(QIODevice::WriteOnly); file.write(fixture()); file.close();
    char option[]="--instance-name",name[]="sioyek-scoped-preview-test"; char* args[]={argv[0],path.data(),option,name};
    sioyek_application_main(4,args); return result;
}
