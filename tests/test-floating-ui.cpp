#define main sioyek_application_main
#include "../pdf_viewer/main.cpp"
#undef main
#include "../pdf_viewer/blank_canvas.h"
#include "../pdf_viewer/ink_lasso.h"
#include <QTemporaryDir>
#include <QEventLoop>
#include <QClipboard>
#include <QGraphicsEffect>
#include <QTabBar>
#include <stdexcept>
extern std::wstring STATUS_BADGE_POSITION;
extern bool COMPACT_STATUS_BAR;
extern bool STATUS_BAR_SHOW_CHAPTER;
extern int STATUS_BADGE_VISIBILITY, TAB_BAR_VISIBILITY, NAVIGATION_UI_FADE_DURATION;
static int result=1;
static void check(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
static void settle(int ms=60){QEventLoop loop;QTimer::singleShot(ms,&loop,&QEventLoop::quit);loop.exec();}
static void key(int code,QString text={},Qt::KeyboardModifiers mods=Qt::NoModifier){
    auto owner=windows.front();
    auto target=owner->focusWidget();
    // Embedded split panes can lose native-window focus during synthetic input.
    // Continue dispatching to the visible picker whose initial focus was checked.
    if (!target) for (auto pane : {owner,owner->split_pane_.data()}) {
        if (pane && !pane->current_widget_stack.empty()) {
            auto menu=pane->current_widget_stack.back();
            if (menu->isVisible()) target=menu->findChild<QLineEdit*>();
        }
    }
    check(target,"focus exists");
    QKeyEvent event(QEvent::KeyPress,code,mods,text);QApplication::sendEvent(target,&event);settle();
}
static void type(QString text){for(auto c:text)key(c.toUpper().unicode(),QString(c));}
static void check_zoom_and_image(MainWidget* pane) {
    auto view = pane->dv();
    const WindowPos anchor{200,200};
    view->set_zoom_level(10,true);
    for (int i=0; i<200; ++i) {
        view->zoom_in_cursor(anchor,1.15f);
        view->zoom_in_cursor(anchor,0.94f);
        check(view->get_zoom_level()>9 && view->get_zoom_level()<10, "zoom reverses at cap");
        view->zoom_in_cursor(anchor,1.1f);
    }
    for (float invalid : {-2.f, 0.f, std::numeric_limits<float>::quiet_NaN(),
                          std::numeric_limits<float>::infinity()}) {
        view->zoom_in_cursor(anchor,invalid);
        view->set_zoom_level(invalid,true);
        check(view->get_zoom_level()==10 && std::isfinite(view->get_offset_y()), "invalid scale rejected");
    }
    view->set_zoom_level(1.5,true);
    view->set_offset_y(396);
    pane->validate_render();settle();
    auto doc = pane->doc();
    QImage image(120,60,QImage::Format_ARGB32);
    image.fill(QColor(249,17,149));
    QApplication::clipboard()->setImage(image);
    QKeyEvent paste(QEvent::KeyPress,Qt::Key_V,Qt::ControlModifier,"v");
    QApplication::sendEvent(pane,&paste);
    settle();
    check(pane->lasso_enabled_ && pane->ink_lasso_->has_selection(),"Cmd+V selects pasted image");
    const int page = view->get_center_page_number();
    auto items = doc->get_page_drawings(page);
    check(items.size()==1 && items.front().image, "one image pasted");
    const auto& corners = items.front().points;
    check(corners.size()==2 && std::abs(corners[1].pos.x-corners[0].pos.x-
        2*(corners[1].pos.y-corners[0].pos.y))<0.01,"aspect ratio preserved");
    pane->stop_ink_lasso();
    const auto frame = pane->opengl_widget->grabFramebuffer();
    const auto point = AbsoluteDocumentPos{(corners[0].pos.x+corners[1].pos.x)/2,
        (corners[0].pos.y+corners[1].pos.y)/2}.to_window(view);
    auto pixel = frame.pixelColor(qRound(point.x*pane->devicePixelRatioF()),qRound(point.y*pane->devicePixelRatioF()));
    check(pixel.red()>235 && pixel.green()<30 && pixel.blue()>130 && pixel.blue()<165,"image rendered at center");
    doc->undo_freehand_drawing();
    check(doc->get_page_drawings(page).empty(),"undo image paste");
    doc->redo_freehand_drawing();
    check(doc->persist_drawings(true),"save pasted image");
    doc->delete_all_drawings();
    doc->load_drawings();
    auto saved = doc->get_page_drawings(page);
    check(saved.size()==1 && saved.front().image && saved.front().image->pixels.pixelColor(0,0)==image.pixelColor(0,0),
          "image survives sidecar reload");
    doc->delete_all_drawings();
    doc->persist_drawings();
}
static void check_image_over_ink(MainWidget* pane) {
    auto doc = pane->doc();
    auto view = pane->dv();
    view->set_zoom_level(1.5,true);
    view->set_offset_x(0);
    view->set_offset_y(792+396);
    pane->validate_render(); settle();
    auto center = pane->laser_position(pane->central_widget->mapTo(pane, pane->central_widget->rect().center()));
    const float x = center.x(), y = center.y();
    FreehandDrawing stroke;
    stroke.type = 'r';
    stroke.creattion_time = QDateTime::currentDateTime();
    stroke.points = {{{x-95,y},10},{{x+95,y},10}};
    doc->add_freehand_drawing(stroke);
    auto sample = [&](int dx, int dy) {
        auto frame = pane->opengl_widget->grabFramebuffer();
        auto point = AbsoluteDocumentPos{x+dx,y+dy}.to_window(view);
        return frame.pixelColor(qRound(point.x*pane->devicePixelRatioF()), qRound(point.y*pane->devicePixelRatioF()));
    };
    auto ink = sample(0,0);
    check(ink.red()>ink.green()+60, "stroke visible before paste");
    // The viewport center is still on page two, but the pointer is on page three.
    view->set_offset_y(2*792-40);
    pane->validate_render(); settle();
    check(view->get_center_page_number()==1, "viewport straddles page two and three");
    QImage image(120,60,QImage::Format_ARGB32);
    image.fill(QColor(17,249,149));
    QApplication::clipboard()->setImage(image);
    auto target = view->document_to_window_pos_in_pixels_uncentered({2,306,90});
    InkLasso::paste_image(pane, pane->central_widget->mapToGlobal(QPoint(target.x,target.y)));
    auto items = doc->get_page_drawings(2);
    check(items.size()==1 && items.front().image, "image starts in right pane on third page");
    const auto& corners = items.front().points;
    pane->ink_lasso_->press({(corners[0].pos.x+corners[1].pos.x)/2,
                             (corners[0].pos.y+corners[1].pos.y)/2});
    pane->ink_lasso_->release(center);
    view->set_offset_y(y);
    pane->validate_render(); settle();
    check(doc->get_page_drawings(1).size()==2 && doc->get_page_drawings(2).empty(), "move preserves ink and transfers image");
    check(sample(0,12).green()>235 && sample(0,12).red()<35,"moved image visible");
    check(sample(0,0)==ink && sample(80,0)==ink,"ink visible on and beside moved image");
    pane->stop_ink_lasso();
    pane->set_status_message(L"");
    doc->delete_all_drawings();
    doc->persist_drawings();
}
static void check_pen_wheel(MainWidget* owner, MainWidget* pane) {
    owner->focus_split_pane(pane != owner);
    pane->set_hand_drawing_mode(true);
    pane->current_freehand_type = 'r';
    int strokes = pane->doc()->num_freehand_drawings();
    auto command = [&](QEvent::Type type) {
        QKeyEvent event(type, Qt::Key_Control, Qt::NoModifier);
        QApplication::sendEvent(pane, &event);
    };
    auto move = [&](QPoint offset) {
        QPoint pos = QCursor::pos() + offset;
        QMouseEvent event(QEvent::MouseMove, pane->mapFromGlobal(pos), pos,
                          Qt::NoButton, Qt::NoButton, Qt::ControlModifier);
        QApplication::sendEvent(pane, &event);
    };
    // Wake the app's independent idle cursor timer before testing wheel visibility.
    move({0,0});
    command(QEvent::KeyPress);
    check(!QApplication::overrideCursor(), "Command initially leaves the pointer visible");
    settle(320);
    check(!owner->pen_wheel_.isNull() && QApplication::overrideCursor() &&
          QApplication::overrideCursor()->shape() == Qt::BlankCursor, "wheel hides pointer");
    move({0,-60});
    move({60,0});
    check(pane->current_freehand_type == 'r', "preview waits for release");
    command(QEvent::KeyRelease);
    check(pane->current_freehand_type == 'y' && owner->pen_wheel_.isNull() &&
          !QApplication::overrideCursor(), "right sector commits and restores cursor");
    command(QEvent::KeyPress);
    move({0,60});
    move({1,1});
    command(QEvent::KeyRelease);
    check(pane->current_freehand_type == 'y', "dead zone restores initial ink");
    for (auto [code, ink] : {std::pair{Qt::Key_B,'n'}, {Qt::Key_R,'r'}, {Qt::Key_G,'g'}}) {
        command(QEvent::KeyPress);
        move({0,60});
        check(!QApplication::overrideCursor(), "quick shortcut skips wheel even with movement");
        QKeyEvent shortcut(QEvent::KeyPress, code, Qt::ControlModifier, QString(QChar(code)).toLower());
        QApplication::sendEvent(pane, &shortcut);
        check(owner->pen_wheel_.isNull(), "shortcut dismisses wheel");
        command(QEvent::KeyRelease);
        check(pane->current_freehand_type == ink, "Cmd+B/R/G overrides wheel");
    }
    settle(320);
    check(!QApplication::overrideCursor(), "cancelled wheel cannot appear later");
    check(pane->doc()->num_freehand_drawings() == strokes, "preview never draws");
    pane->set_hand_drawing_mode(false);

    auto doc = pane->doc();
    doc->delete_all_drawings();
    FreehandDrawing stroke;
    stroke.creattion_time = QDateTime::currentDateTime();
    for (auto [x, color] : {std::pair{10.f,'r'}, {150.f,'v'}, {50.f,'n'}}) {
        stroke.type = color;
        stroke.points = {{{x,100},5},{{x,120},5}};
        doc->add_freehand_drawing(stroke);
    }
    pane->toggle_ink_lasso();
    auto lasso = pane->ink_lasso_;
    lasso->press({0,80}); lasso->move({90,80}); lasso->move({90,140});
    lasso->move({0,140}); lasso->release({0,80});
    auto colors = [&]() {
        std::string result;
        for (const auto& drawing : doc->get_page_drawings(0)) result += drawing.type;
        return result;
    };
    check(lasso->has_selection() && colors() == "rvn", "mixed selection with unrelated middle stroke");
    command(QEvent::KeyPress);
    move({60,0}); move({0,0});
    command(QEvent::KeyRelease);
    check(colors() == "rvn", "cancel keeps mixed selection intact");
    command(QEvent::KeyPress);
    settle(320);
    move({60,0});
    check(colors() == "rvn", "wheel preview leaves selected strokes unchanged");
    command(QEvent::KeyRelease);
    check(colors() == "yvy" && pane->current_freehand_type == 'g', "wheel only recolors selected strokes");
    command(QEvent::KeyPress);
    QKeyEvent blue(QEvent::KeyPress, Qt::Key_B, Qt::ControlModifier, "b");
    QApplication::sendEvent(pane, &blue);
    command(QEvent::KeyRelease);
    check(colors() == "nvn" && lasso->has_selection() && pane->current_freehand_type == 'g',
          "shortcut reuses selection and preserves pen");
    pane->stop_ink_lasso();
    doc->undo_freehand_drawing();
    check(colors() == "yvy", "one undo per recolor");
    doc->undo_freehand_drawing();
    check(colors() == "rvn", "undo restores individual colors");
    doc->redo_freehand_drawing();
    check(colors() == "yvy", "redo restores group color");
    doc->delete_all_drawings();
    doc->persist_drawings();
}
static void check_shadow(QWidget* panel){
    auto effect = panel->graphicsEffect();
    QRectF rect(0, 0, 160, 40);
    check(effect && effect->boundingRectFor(rect).contains(rect.adjusted(-1,-1,1,1)),
          "shadow extends outside panel on all sides");
}
static void check_menu(MainWidget* pane){
    auto owner=pane->tab_owner();auto picker=dynamic_cast<FloatingListSelector*>(pane->current_widget_stack.back());
    check(picker,"legacy menu uses shared floating selector");
    check_shadow(picker);
    check(picker->parentWidget()==owner && owner->rect().contains(picker->geometry()) &&
        (picker->geometry().center()-owner->rect().center()).manhattanLength()<=2,"menu centered over full window");
    check(picker->width()==std::min(1050,owner->width()-48),"menu uses full floating width");
    auto edit=picker->findChild<QLineEdit*>();
    check(edit && edit->isReadOnly() && owner->focusWidget()==edit,"normal mode and focused editor by default");
    auto y=pane->dv()->get_offset_y();type("ggkkkkGjjjj");
    for(int i=0;i<4;++i){key(Qt::Key_Down);key(Qt::Key_Up);}
    check(y==pane->dv()->get_offset_y(),"menu navigation never scrolls PDF behind it");
    key(Qt::Key_Escape);check(pane->current_widget_stack.empty(),"Escape closes menu");
}
static void test_menus(MainWidget* pane){
    pane->handle_goto_bookmark();settle();check_menu(pane);
    pane->handle_goto_highlight();settle();check_menu(pane);
    pane->handle_show_marks();settle();check_menu(pane);
    pane->handle_goto_portal_list();settle();check_menu(pane);
    pane->handle_goto_window();settle();check_menu(pane);
    pane->handle_keys_user_all();settle();check_menu(pane);
    pane->handle_prefs_user_all();settle();check_menu(pane);
    pane->show_custom_option_list({L"Alpha",L"Beta"});settle();check_menu(pane);
    int selected=-1,deleted=-1;
    auto menu=new FilteredSelectTableWindowClass<int>(true,false,{{L"Alpha",L"Beta",L"Gamma"},{L"One",L"Two",L"Three"}},
        {10,20,30},1,[&](int* value){selected=*value;},pane,[&](int* value){deleted=*value;});
    pane->set_current_widget(menu);pane->show_current_widget("Test entries");settle();
    check(menu->get_view()->currentIndex().data().toString()=="Beta","initial selection uses proxy index");
    type("yy");check(QApplication::clipboard()->text()=="Beta","yy copies selected entry");
    type("iBeta");
    key(Qt::Key_Backspace,{},Qt::ControlModifier);
    check(deleted==20 && menu->findChild<QLineEdit*>()->text()=="Beta","Cmd Delete deletes filtered entry without deleting query");
    key(Qt::Key_Escape);type("ccGamma");key(Qt::Key_Escape);type("yy");
    check(QApplication::clipboard()->text()=="Gamma","yank remains correct after deletion");
    key(Qt::Key_Return);check(selected==30 && pane->current_widget_stack.empty(),"filtered selection maps to correct value and closes");
    auto single=new FilteredSelectWindowClass<int>(true,{L"Alpha",L"Beta"},{10,20},[&](int* value){selected=*value;},pane);
    pane->set_current_widget(single);pane->show_current_widget("Single-column menu");settle();type("jyy");
    check(QApplication::clipboard()->text()=="Beta","single-column yy copies entry");
    key(Qt::Key_Return);check(selected==20 && pane->current_widget_stack.empty(),"single-column dispatch closes");
}
static void check_status(MainWidget* pane){
    pane->should_show_status_label_=true;pane->validate_ui();
    check(pane->status_label->isVisible(),"compact status visible");
    check(pane->status_label->width()<pane->central_widget->width()/2,"status only occupies text width");
    QRect area(pane->central_widget->mapTo(pane,QPoint()),pane->central_widget->size());
    auto indicator = pane->pane_focus_indicator_;
    int inset = 8 + (indicator && indicator->isVisible() ? indicator->width()+6 : 0);
    check(area.contains(pane->status_label->geometry()) && area.right()-pane->status_label->geometry().right()==inset &&
        area.bottom()-pane->status_label->geometry().bottom()==8,"status sits in bottom-right of its own PDF pane");
    auto text=QString::fromStdWString(pane->get_status_string(false));
    check(!text.contains('[') && !text.contains("h:a") && text.contains(" / "),"plain page count without permanent highlight clutter");
}
static void check_badge_hints(MainWidget* owner){
    auto pane = owner->active_pane();
    auto marker = pane->pane_focus_indicator_;
    check(marker && marker->isVisible(), "split focus badge visible");
    check_shadow(marker);
    check_shadow(pane->status_label);
    auto saved = STATUS_BADGE_POSITION;
    std::unordered_map<std::string,std::vector<std::string>> hints{{"open_prev_doc", {"f"}}};
    for (auto position : {L"bottom_left", L"bottom_right"}) {
        STATUS_BADGE_POSITION = position;
        owner->update_split_focus();
        pane->show_command_hints(hints);
        auto panel = pane->command_hints_label->geometry();
        check(STATUS_BADGE_POSITION == L"bottom_left" ? panel.left() == marker->geometry().left()
              : panel.right() == marker->geometry().right(), "hints align with outer split badge edge");
        if (qEnvironmentVariableIsSet("SIOYEK_BADGE_SCREENSHOT") && STATUS_BADGE_POSITION == L"bottom_left")
            pane->grab(QRect(marker->x()-8, panel.y()-22, 360, panel.height()+68)).save(qEnvironmentVariable("SIOYEK_BADGE_SCREENSHOT"));
        pane->hide_command_hints();
    }
    STATUS_BADGE_POSITION = saved;
    owner->update_split_focus();
}
static void run(){try{
    STATUS_BADGE_VISIBILITY=TAB_BAR_VISIBILITY=1;NAVIGATION_UI_FADE_DURATION=0;
    auto owner=windows.front();owner->resize(1200,900);owner->activateWindow();QApplication::setActiveWindow(owner);owner->setFocus();settle();
    auto toggle = [owner] {
        auto command = owner->command_manager->get_command_with_name(owner, "toggle_shadows");
        check(bool(command), "shadow toggle is registered");
        owner->handle_command_types(std::move(command), 0);
        settle();
    };
    auto shadow_off = [](QWidget* panel) {
        QRectF rect(0, 0, 160, 40);
        return panel->graphicsEffect()->boundingRectFor(rect) == rect;
    };
    check(shadow_off(owner->floating_tabs_), "shadows default off");
    toggle();
    check_shadow(owner->floating_tabs_);
    check_shadow(owner->command_hints_label);
    check_shadow(owner->text_command_line_edit_container);
    check_zoom_and_image(owner);
    test_menus(owner);check_status(owner);
    owner->set_hand_drawing_mode(true);owner->set_freehand_thickness(5);owner->validate_ui();
    check(owner->status_label_right->text()=="Pen 5" && owner->status_ink_swatch_->isVisible(),"pen status shows width and ink swatch");
    owner->status_label->grab().save("/tmp/sioyek-status-pen.png");
    owner->set_hand_drawing_mode(false);owner->toggle_brush_eraser();owner->validate_ui();
    check(owner->status_label_right->text()=="Eraser" && !owner->status_ink_swatch_->isVisible(),"eraser replaces pen status");owner->stop_brush_eraser();
    owner->validate_ui();float zoom=owner->dv()->get_zoom_level();owner->dv()->set_zoom_level(zoom*1.1f,true);owner->validate_ui();
    check(QString::fromStdWString(owner->get_status_string(false)).contains('%'),"zoom appears after changing it");settle(1700);owner->validate_ui();
    check(!QString::fromStdWString(owner->get_status_string(false)).contains('%'),"zoom disappears after brief delay");
    owner->opengl_widget->search_text(L"absent");settle();owner->validate_ui();
    check(QString::fromStdWString(owner->get_status_string(false)).contains("Match 0 / 0"),"search exposes compact match counter");
    owner->toggle_statusbar();owner->validate_ui();settle();check(!owner->status_label->isVisible(),"sb hides status even during search");
    owner->opengl_widget->cancel_search();
    owner->toggle_statusbar(); // hidden -> automatic
    owner->toggle_statusbar(); // automatic -> visible for the remaining geometry checks
    owner->toggle_split();settle();auto right=owner->split_pane_.data();check(right,"split exists");
    owner->focus_split_pane(1); check_image_over_ink(right); owner->focus_split_pane(0);
    right->dv()->goto_page(2);right->validate_ui();check_status(owner);check_status(right);
    check(QString::fromStdWString(right->get_status_string(false)).startsWith("3 /"),"split panes have independent counters");
    owner->toggle_statusbar(); // hidden
    owner->toggle_statusbar(); // automatic shows the separate focus marker
    owner->update_split_focus();
    check_badge_hints(owner);
    owner->toggle_statusbar(); // visible
    test_menus(right);owner->pdf_splitter_->setSizes({400,600});settle();check_status(owner);check_status(right);
    owner->toggle_split(Qt::Vertical);settle();check_status(owner);check_status(right);
    owner->on_config_file_changed(nullptr);right->on_config_file_changed(nullptr);
    toggle();
    check(shadow_off(owner->floating_tabs_) && shadow_off(right->status_label) &&
          shadow_off(owner->command_hints_label), "toggle clears shadows across split panes");
    owner->grab().save("/tmp/sioyek-compact-status-window.png");
    check_pen_wheel(owner, owner);
    check_pen_wheel(owner, right);
    qInfo("PASS: zoom limits, clipboard images, floating list/table menus, Vim selection/deletion, compact status, zoom timeout, split geometry");result=0;QCoreApplication::exit(0);
}catch(const std::exception& e){qCritical("FAIL: %s",e.what());QCoreApplication::exit(1);}}
static void schedule(){QTimer::singleShot(1200,qApp,run);}Q_COREAPP_STARTUP_FUNCTION(schedule)
int main(int,char** argv){QStandardPaths::setTestModeEnabled(true);QTemporaryDir dir;auto path=dir.path()+"/menus.pdf";
QFile file(path);file.open(QIODevice::WriteOnly);file.write(blank_canvas_pdf(3));file.close();
QByteArray first=path.toUtf8();char option[]="--instance-name",name[]="sioyek-floating-ui-test";char* args[]={argv[0],first.data(),option,name};sioyek_application_main(4,args);return result;}
