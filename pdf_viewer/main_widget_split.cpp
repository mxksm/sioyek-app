// Split-pane geometry and focus. Layout transitions deliberately preserve
// recent-tab order; explicit focus/navigation commands record visits.
#include "main_widget.h"
#include "document.h"
#include "document_view.h"
#include "pdf_view_opengl_widget.h"
#include "blank_canvas.h"
#include "ui.h"
#include "utils.h"
#include <QScopedValueRollback>
#include <QResizeEvent>
#include <QSplitterHandle>
#include <QTabBar>
#include <QTimer>
#include <set>
extern std::vector<MainWidget*> windows;
extern float DARK_MODE_CONTRAST;
extern bool COMPACT_STATUS_BAR;
extern int STATUS_BAR_FONT_SIZE;

namespace {
class PdfSplitHandle final : public QSplitterHandle {
    MainWidget* owner_;
public:
    PdfSplitHandle(Qt::Orientation orientation, QSplitter* splitter, MainWidget* owner)
        : QSplitterHandle(orientation, splitter), owner_(owner) {}
protected:
    void mouseMoveEvent(QMouseEvent* event) override {
        owner_->resize_split_preserving_zoom([&] { QSplitterHandle::mouseMoveEvent(event); });
    }
    void mouseReleaseEvent(QMouseEvent* event) override {
        owner_->resize_split_preserving_zoom([&] { QSplitterHandle::mouseReleaseEvent(event); });
    }
};
class PdfSplitter final : public QSplitter {
    MainWidget* owner_;
public:
    PdfSplitter(Qt::Orientation orientation, MainWidget* owner)
        : QSplitter(orientation, owner), owner_(owner) {}
protected:
    QSplitterHandle* createHandle() override {
        return new PdfSplitHandle(orientation(), this, owner_);
    }
};
}

MainWidget* MainWidget::active_pane() {
    MainWidget* owner = tab_owner();
    return owner->focused_pane_ ? owner->focused_pane_.data() : owner;
}

void MainWidget::update_split_focus() {
    MainWidget* owner = tab_owner();
    QString edge_color;
    if (owner->split_pane_) {
        MainWidget* active = owner->active_pane();
        float background[3];
        active->opengl_widget->get_background_color(background);
        if (active->opengl_widget->get_current_color_mode() == PdfViewOpenGLWidget::ColorPalette::Dark) {
            background[0] = background[1] = background[2] = fz_clamp((1.0f - DARK_MODE_CONTRAST) * 0.5f, 0.0f, 1.0f);
        }
        // The divider and focus marker share the tab bar separator's theme color.
        const float foreground = 0.2126f * background[0] + 0.7152f * background[1]
            + 0.0722f * background[2] < 0.5f ? 1.0f : 0.0f;
        edge_color = QColor::fromRgbF(background[0] * 0.84f + foreground * 0.16f,
            background[1] * 0.84f + foreground * 0.16f,
            background[2] * 0.84f + foreground * 0.16f).name();
        if (owner->pdf_splitter_) {
            const QString style = QString("QSplitter::handle { background: %1; }").arg(edge_color);
            if (owner->pdf_splitter_->styleSheet() != style) owner->pdf_splitter_->setStyleSheet(style);
        }
    }
    for (MainWidget* pane : {owner, owner->split_pane_.data()}) {
        if (!pane) continue;
        const bool active = owner->split_pane_ && (owner->linked_navigation_ || owner->active_pane() == pane);
        const QString badge_style = (active ? get_selected_stylesheet(true) : get_ui_stylesheet(true)) +
            QString(" font-size: %1px; border: 0; border-radius: 0;").arg(STATUS_BAR_FONT_SIZE > 0 ? STATUS_BAR_FONT_SIZE : 12);
        if (COMPACT_STATUS_BAR) {
            if (pane->status_label->styleSheet()!=badge_style) pane->status_label->setStyleSheet(badge_style);
            if (pane->status_label_left->styleSheet()!=badge_style) pane->status_label_left->setStyleSheet(badge_style);
            if (pane->status_label_right->styleSheet()!=badge_style) pane->status_label_right->setStyleSheet(badge_style);
        }
        if (!owner->split_pane_) {
            if (pane->pane_focus_indicator_) pane->pane_focus_indicator_->hide();
            continue;
        }
        if (!pane->pane_focus_indicator_) {
            pane->pane_focus_indicator_ = new QLabel(pane);
            add_panel_shadow(pane->pane_focus_indicator_);
            pane->pane_focus_indicator_->setAttribute(Qt::WA_TransparentForMouseEvents);
        }
        auto marker = static_cast<QLabel*>(pane->pane_focus_indicator_);
        marker->setText(owner->linked_navigation_ ? "LINKED" : "ACTIVE");
        marker->setFont(pane->status_label_left->font());
        marker->setAlignment(Qt::AlignCenter);
        marker->setStyleSheet(badge_style + " padding: 4px 8px; font-weight: bold;");
        marker->resize(marker->sizeHint().width(),pane->status_label_left->sizeHint().height()+8);
        const QRect area(pane->central_widget->mapTo(pane,QPoint()),pane->central_widget->size());
        const auto alignment = status_badge_alignment();
        QRect bounds(alignment.testFlag(Qt::AlignLeft) ? area.left()+badge_inset : area.right()-marker->width()+1-badge_inset,
            alignment.testFlag(Qt::AlignTop) ? area.top()+badge_inset : area.bottom()-marker->height()+1-badge_inset,
            marker->width(),marker->height());
        auto tabs = owner->floating_tabs_;
        if (tabs && tabs->isVisible()) {
            const QRect tab_area(pane->mapFromGlobal(tabs->mapToGlobal(QPoint())),tabs->size());
            if (bounds.intersects(tab_area)) {
                if (alignment.testFlag(Qt::AlignTop)) bounds.moveTop(tab_area.bottom()+9);
                else bounds.moveBottom(tab_area.top()-9);
            }
        }
        marker->setGeometry(bounds);
        // Automatic badges fade independently; keep the focus cue steady beside them.
        marker->setVisible(active && (pane->status_visibility_mode()!=1 || !pane->status_label->isVisible()));
        pane->update_status_geometry();
        pane->pane_focus_indicator_->raise();
    }
}

void MainWidget::mirror_navigation(Command* command) {
    auto owner=tab_owner();
    if(!owner->linked_navigation_ || !owner->split_pane_ || owner->replaying_linked_navigation_) return;
    static const std::set<std::string> names={
        "move_up", "move_down", "move_left", "move_right", "next_page", "previous_page",
        "screen_up", "screen_down", "goto_beginning", "goto_end", "goto_top_of_page", "goto_bottom_of_page",
        "zoom_in", "zoom_out", "center_page", "fit_to_page_width", "fit_to_page_height", "fit_to_page_smart",
        "fit_to_page_width_smart", "fit_to_page_height_smart", "fit_to_page_width_ratio",
        "rotate_clockwise", "rotate_counterclockwise"
    };
    if(!names.count(command->get_name())) return;
    MainWidget* other=this==owner?owner->split_pane_.data():owner;
    if(!other->doc()) return;
    auto mirrored=command_manager->get_command_with_name(other,command->get_name());
    if(!mirrored) return;
    owner->replaying_linked_navigation_=true;
    mirrored->set_num_repeats(command->get_num_repeats());
    // Each primitive is mirrored, including navigation inside custom macros.
    mirrored->run();
    owner->replaying_linked_navigation_=false;
}

void MainWidget::toggle_linked_navigation() {
    auto owner = tab_owner();
    if (!owner->split_pane_) owner->toggle_split();
    owner->linked_navigation_ = !owner->linked_navigation_;
    owner->update_split_focus(); owner->invalidate_render();
}

void MainWidget::focus_split_pane(int side) {
    MainWidget* owner = tab_owner();
    if (!owner->split_pane_) return;
    MainWidget* target = side == 0 ? owner : side == 1 ? owner->split_pane_.data()
        : owner->active_pane() == owner ? owner->split_pane_.data() : owner;
    MainWidget* previous = owner->active_pane();
    previous->stop_temporary_eraser();
    if (previous->is_drawing) previous->finish_drawing(previous->mapFromGlobal(QCursor::pos()));
    ++owner->split_focus_generation_;
    owner->focused_pane_ = target;
    target->setFocus(Qt::ShortcutFocusReason);
    if (target->doc()) {
        const auto& path = target->doc()->get_path();
        const auto visit = owner->rearranging_panes_ ? WindowTabs<OpenedBookState>::Visit::Preserve : WindowTabs<OpenedBookState>::Visit::Record;
        if (is_blank_canvas(path)) owner->window_tabs.select_hidden(path, visit);
        else owner->window_tabs.select(path, visit);
    }
    owner->update_split_focus();
    owner->refresh_titlebar();
}

void MainWidget::swap_split_panes() {
    auto owner = tab_owner();
    auto other = owner->split_pane_.data();
    if (!other || !owner->doc() || !other->doc()) return;
    const bool focused_first = owner->active_pane() == owner;
    for (auto pane : {owner, other}) {
        pane->stop_temporary_eraser();
        if (pane->is_drawing) pane->finish_drawing(pane->mapFromGlobal(QCursor::pos()));
        pane->remember_current_tab();
    }
    owner->finish_recent_tab_cycle(false);
    QScopedValueRollback<bool> rearranging(owner->rearranging_panes_, true);
    const auto first = owner->main_document_view->get_state();
    const auto second = other->main_document_view->get_state();
    owner->window_tabs.swap_pane_history();
    owner->open_document(second);
    other->open_document(first);
    // Preserve independent views even when both panes contain the same PDF.
    owner->main_document_view->set_book_state(second.book_state);
    other->main_document_view->set_book_state(first.book_state);
    owner->focus_split_pane(focused_first ? 1 : 0);
    owner->fit_split_panes_to_width();
}

void MainWidget::fit_split_panes_to_width() {
    auto owner = tab_owner();
    if (!owner->split_pane_ || !owner->pdf_splitter_) return;
    for (auto pane : {owner, owner->split_pane_.data()}) {
        if (!pane->doc()) continue;
        // Use the resized widget geometry even if its next GL resize/paint has
        // not run yet. Fitting width leaves the vertical reading offset alone.
        pane->main_document_view->on_view_size_change(
            pane->opengl_widget->width(), pane->opengl_widget->height());
        pane->handle_fit_to_page_width(false);
        pane->invalidate_render();
    }
}

void MainWidget::resize_split_preserving_zoom(const std::function<void()>& resize) {
    auto owner = tab_owner();
    auto other = owner->split_pane_.data();
    if (!other || !owner->pdf_splitter_) { resize(); return; }
    // Snapshot before Qt delivers resize events, which can otherwise run the
    // window's fit-width macro. GL viewport sizes may already be new afterwards.
    const std::array<MainWidget*, 2> panes{owner, other};
    const std::array<OpenedBookState, 2> states{
        owner->main_document_view->get_state().book_state,
        other->main_document_view->get_state().book_state};
    const std::array<int, 2> widths{owner->opengl_widget->width(), other->opengl_widget->width()};
    QScopedValueRollback<bool> resizing(owner->resizing_split_, true);
    resize();
    for (size_t i = 0; i < panes.size(); ++i) {
        auto pane = panes[i];
        auto view = pane->main_document_view;
        const int width = pane->opengl_widget->width();
        view->on_view_size_change(width, pane->opengl_widget->height());
        if (pane->doc() && widths[i] > 0 && width > 0) {
            view->set_zoom_level(states[i].zoom_level * float(width) / widths[i], false, false);
            view->set_offset_x(states[i].offset_x);
            view->set_offset_y(states[i].offset_y);
        }
        pane->invalidate_render();
    }
    owner->update_split_focus();
}

void MainWidget::adjust_split_divider(int steps, Qt::Orientation orientation) {
    auto owner = tab_owner();
    if (!owner->split_pane_ || !owner->pdf_splitter_) return;
    auto splitter = owner->pdf_splitter_;
    if (steps && splitter->orientation() != orientation) return;
    const auto sizes = splitter->sizes();
    if (sizes.size() != 2 || sizes[0] + sizes[1] <= 0) return;
    const int total = sizes[0] + sizes[1];
    const double fraction = steps ? double(sizes[0]) / total + 0.05 * std::clamp(steps, -20, 20) : 0.5;
    const int first = qRound(total * std::clamp(fraction, 0.0, 1.0));
    // QSplitter enforces each pane's minimum size. Resizing must not navigate
    // either PDF or move keyboard focus away from the current pane.
    owner->resize_split_preserving_zoom([&] { splitter->setSizes({first, total - first}); });
    const auto actual = splitter->sizes();
    owner->remembered_split_fraction_[splitter->orientation() == Qt::Vertical] =
        double(actual[0]) / (actual[0] + actual[1]);
    owner->update_split_focus();
}

void MainWidget::toggle_local_canvas() {
    auto owner = tab_owner();
    if (owner != this) { owner->toggle_local_canvas(); return; }
    finish_recent_tab_cycle(false);
    auto source = active_pane();
    auto other = source == this ? split_pane_.data() : this;
    if (!source->doc()) return;
    if (is_blank_canvas(source->doc()->get_path())) std::swap(source, other);
    if (!source || !source->doc() || is_blank_canvas(source->doc()->get_path())) {
        show_error_message(L"Open a PDF to use its canvas.");
        return;
    }
    const auto path = local_canvas_path(source->doc()->get_path());
    if (other && other->doc() && other->doc()->get_path() == path.toStdWString()) {
        focus_split_pane(source == this ? 0 : 1);
        toggle_split(pdf_splitter_->orientation());
        return;
    }
    QString error;
    if (!ensure_blank_canvas(error, path)) { show_error_message(error.toStdWString()); return; }
    if (!other) {
        remembered_split_view_.reset();
        toggle_split(Qt::Horizontal);
        other = split_pane_;
        if (!other) return;
        handle_fit_to_page_width(false);
    }
    linked_navigation_ = false;
    other->handle_goto_tab(path.toStdWString());
    focus_split_pane(other == this ? 0 : 1);
    persist(true);
}

void MainWidget::toggle_split(Qt::Orientation orientation) {
#ifndef SIOYEK_ANDROID
    MainWidget* owner = tab_owner();
    if (owner != this) { owner->toggle_split(orientation); return; }
    finish_recent_tab_cycle(false);
    QScopedValueRollback<bool> rearranging(rearranging_panes_, true);
    auto sync_selection = [&] {
        auto pane = active_pane();
        if (pane->doc() && !is_blank_canvas(pane->doc()->get_path()))
            window_tabs.select(pane->doc()->get_path(), WindowTabs<OpenedBookState>::Visit::Preserve);
    };
    auto remember_divider = [&] {
        const auto sizes = pdf_splitter_->sizes();
        if (sizes.size() == 2 && sizes[0] + sizes[1] > 0)
            remembered_split_fraction_[pdf_splitter_->orientation() == Qt::Vertical] =
                double(sizes[0]) / (sizes[0] + sizes[1]);
    };
    auto restore_divider = [&] {
        const int extent = orientation == Qt::Horizontal ? pdf_splitter_->width() : pdf_splitter_->height();
        const int available = std::max(0, extent - pdf_splitter_->handleWidth());
        const int first = qRound(available * remembered_split_fraction_[orientation == Qt::Vertical]);
        pdf_splitter_->setSizes({first, available - first});
    };
    if (split_pane_ && pdf_splitter_->orientation() != orientation) {
        // Reorient the existing viewports, preserving tabs, ink, focus and positions.
        const auto first = main_document_view->get_state().book_state;
        const auto second = split_pane_->main_document_view->get_state().book_state;
        remember_divider();
        pdf_splitter_->setOrientation(orientation);
        restore_divider();
        main_document_view->set_book_state(first);
        split_pane_->main_document_view->set_book_state(second);
        update_split_focus();
        invalidate_render(); split_pane_->invalidate_render();
        return;
    }
    if (split_pane_) {
        remember_divider();
        QString workspace_error;
        if (!persist_workspace_reading_state(workspace_error))
            qWarning("Could not save workspace reading state: %s", qPrintable(workspace_error));
        MainWidget* right = split_pane_;
        remembered_split_focus_second_ = active_pane() == right;
        // Keep the surviving pane in slot zero while the split is hidden.
        if (remembered_split_focus_second_) window_tabs.swap_pane_history();
        MainWidget* companion = remembered_split_focus_second_ ? this : right;
        remembered_split_view_.reset();
        if (companion->doc() && window_tabs.index(companion->doc()->get_path()) >= 0)
            remembered_split_view_ = companion->main_document_view->get_state();
        right->remember_current_tab();
        right->main_document_view->persist(true);
        if (active_pane() == right && right->doc()) {
            auto state = right->main_document_view->get_state();
            remember_current_tab();
            open_document(state.document_path);
            main_document_view->set_book_state(state.book_state);
        }
        // Preserve tabs opened in either pane; only remove the extra viewport.
        focused_pane_ = this;
        right->hide();
        right->validation_interval_timer->stop();
        if (right->helper_opengl_widget_) {
            delete right->helper_opengl_widget_;
            right->helper_opengl_widget_ = nullptr;
        }
        right->remove_self_from_windows();
        split_pane_.clear();
        linked_navigation_ = false;
        QSplitter* splitter = pdf_splitter_;
        takeCentralWidget();
        central_widget->setParent(this);
        pdf_splitter_ = nullptr;
        setCentralWidget(central_widget);
        splitter->deleteLater();
        central_widget->show();
        // Reparenting raises the canvas above sibling overlays. Restore it
        // beneath the menus/status UI, including selectors opened later.
        central_widget->lower();
        QResizeEvent paneResize(size(), size());
        resizeEvent(&paneResize);
        update_split_focus();
        setFocus();
        sync_selection();
        refresh_titlebar();
        invalidate_render();
        return;
    }
    if (!doc()) return;
    remember_current_tab();
    auto state = main_document_view->get_state();
    auto companion_state = state;
    bool restoring_companion = false;
    if (remembered_split_view_ && window_tabs.index(remembered_split_view_->document_path) >= 0 &&
        QFileInfo(QString::fromStdWString(remembered_split_view_->document_path)).isFile()) {
        companion_state = *remembered_split_view_;
        restoring_companion = true;
    }
    const bool focus_second = !restoring_companion || remembered_split_focus_second_;
    if (restoring_companion && focus_second) {
        std::swap(state, companion_state);
        window_tabs.swap_pane_history();
        open_document(state.document_path);
    }
    remembered_split_view_.reset();
    auto right = new MainWidget(mupdf_context, db_manager, document_manager, config_manager,
        command_manager, input_handler, checksummer, should_quit, pdf_renderer, this);
    split_pane_ = right;
    focused_pane_ = this;
    right->status_visibility_override_ = status_visibility_override_;
    right->should_show_status_label_ = should_show_status_label_;
    right->status_label->setVisible(should_show_status_label_);
    right->freehand_thickness = freehand_thickness;
    right->current_freehand_type = current_freehand_type;
    const auto mode = opengl_widget->get_current_color_mode();
    if (mode == PdfViewOpenGLWidget::ColorPalette::Dark) right->set_dark_mode();
    else if (mode == PdfViewOpenGLWidget::ColorPalette::Custom) right->set_custom_color_mode();
    else right->set_light_mode();
    right->open_document(companion_state.document_path);
    if (!restoring_companion) window_tabs.reset_second_history();
    window_tabs.visit_pane(false, state.document_path);
    window_tabs.visit_pane(true, companion_state.document_path);
    right->main_document_view->set_book_state(companion_state.book_state);
    windows.push_back(right);

    takeCentralWidget();
    // Only interactive handle moves and explicit divider commands scale zoom.
    // Session/workspace setSizes() calls retain their saved document views.
    pdf_splitter_ = new PdfSplitter(orientation, this);
    pdf_splitter_->setChildrenCollapsible(false);
    pdf_splitter_->setHandleWidth(3);
    pdf_splitter_->addWidget(central_widget);
    pdf_splitter_->addWidget(right);
    central_widget->setMinimumWidth(120);
    right->setMinimumWidth(120);
    central_widget->setMinimumHeight(120);
    right->setMinimumHeight(120);
    setCentralWidget(pdf_splitter_);
    pdf_splitter_->lower();
    // The new central widget initially has placeholder geometry. Size it before
    // restoring the ratio so Qt's minimum pane sizes do not clamp it to 50/50.
    pdf_splitter_->setGeometry(contentsRect());
    restore_divider();
    right->show();
    main_document_view->set_book_state(state.book_state);
    right->main_document_view->set_book_state(companion_state.book_state);
    status_label->raise();
    text_command_line_edit_container->raise();
    command_hints_label->raise();
    update_split_focus();
    focus_split_pane(focus_second ? 1 : 0);
    sync_selection();
    // Showing/reparenting the second QMainWindow can queue a focus event.
    // Restore the intended focus once those layout events have completed.
    if (restoring_companion) QTimer::singleShot(0, this,
        [this, pane = QPointer<MainWidget>(right), focus_second, generation = split_focus_generation_] {
            // A swap or explicit focus change may already have superseded this
            // layout request. Never focus the old side or promote its PDF then.
            if (!pane || split_pane_ != pane || generation != split_focus_generation_) return;
            QScopedValueRollback<bool> rearranging(rearranging_panes_, true);
            focus_split_pane(focus_second ? 1 : 0);
        });
    invalidate_render();
#endif
}
