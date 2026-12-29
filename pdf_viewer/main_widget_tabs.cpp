#include "recent_tab_switcher.h"
// Tab commands and the recent-tab overlay. WindowTabs owns ordering/state;
// these methods only translate user actions into document/view operations.
#include "main_widget.h"
#include "document.h"
#include "document_view.h"
#include "pdf_view_opengl_widget.h"
#include "blank_canvas.h"
#include "path_presentation.h"
#include "ui.h"
#include "utils.h"
#include <QTimer>

void MainWidget::finish_recent_tab_cycle(bool commit) {
    auto owner = tab_owner();
    const int index = owner->window_tabs.cycling_index();
    const auto next = commit && index >= 0 ? owner->window_tabs.cycling_paths()[index] : L"";
    auto pane = owner->active_pane();
    // Dismiss before opening the chosen PDF; intermediate choices never enter
    // document history or change either pane's view.
    owner->window_tabs.finish_cycle();
    owner->update_recent_tab_switcher();
    if (!next.empty() && (!pane->doc() || pane->doc()->get_path() != next))
        pane->handle_goto_tab(next);
}

void MainWidget::cycle_recent_tab(int direction) {
    auto owner = tab_owner();
    if (direction == 0) {
        owner->finish_recent_tab_cycle(true);
        return;
    }
    if (owner->window_tabs.cycling_index() < 0) {
        // A quick tap should commit on release without flashing the overlay.
        // Start once per held-Control cycle, not again for every Tab/refresh.
        owner->recent_tab_switcher_ready_ = false;
        if (!owner->recent_tab_switcher_timer_) {
            owner->recent_tab_switcher_timer_ = new QTimer(owner);
            owner->recent_tab_switcher_timer_->setSingleShot(true);
            owner->recent_tab_switcher_timer_->setTimerType(Qt::PreciseTimer);
            connect(owner->recent_tab_switcher_timer_, &QTimer::timeout, owner, [owner]() {
                owner->recent_tab_switcher_ready_ = true;
                owner->update_recent_tab_switcher();
            });
        }
        owner->recent_tab_switcher_timer_->start(250);
    }
    auto pane = owner->active_pane();
    const auto current = pane->doc() ? pane->doc()->get_path() : L"";
    owner->window_tabs.cycle_recent(current, direction < 0);
    owner->update_recent_tab_switcher();
}

void MainWidget::update_recent_tab_switcher() {
    if (split_owner_) { split_owner_->update_recent_tab_switcher(); return; }
    const auto& paths = window_tabs.cycling_paths();
    if (paths.size() < 2) {
        if (recent_tab_switcher_timer_) recent_tab_switcher_timer_->stop();
        recent_tab_switcher_ready_ = false;
        if (recent_tab_switcher_) recent_tab_switcher_->hide();
        return;
    }
    if (!recent_tab_switcher_ready_) return;
    if (!recent_tab_switcher_) recent_tab_switcher_ = new RecentTabSwitcher(this);
    auto popup = recent_tab_switcher_;
    auto list = popup->list;
    // Only rebuild on a new cycle/order; intermediate previews leave the list
    // fixed so the highlighted row moves through a predictable sequence.
    bool changed = list->count() != int(paths.size());
    for (int i = 0; !changed && i < list->count(); ++i)
        changed = list->item(i)->data(Qt::UserRole).toString() != QString::fromStdWString(paths[i]);
    if (changed) {
        list->clear();
        QHash<QString, QString> sources;
        for (const auto& pdf : window_tabs.paths())
            sources.insert(local_canvas_path(pdf), QString::fromStdWString(pdf));
        for (const auto& path : paths) {
            const auto filename = QString::fromStdWString(path);
            QString detail = PathPresentation().display(filename);
            QString label;
            if (filename == blank_canvas_path()) {
                label = detail = "Global canvas";
            } else if (is_local_canvas(QFileInfo(filename))) {
                const auto source = sources.value(filename);
                if (source.isEmpty()) {
                    label = detail = "Local canvas · " + QFileInfo(filename).baseName().left(8);
                } else {
                    label = "Canvas · " + QFileInfo(source).fileName();
                    detail = PathPresentation().display(source);
                }
            } else {
                label = QString("%1: %2").arg(window_tabs.index(path) + 1).arg(QFileInfo(filename).completeBaseName());
            }
            auto item = new QListWidgetItem(label, list);
            item->setData(Qt::UserRole, filename);
            item->setData(Qt::UserRole + 1, detail);
            item->setSizeHint(QSize(0, 36));
        }
    }
    // Use the same palette as the recent-files selector, including its separate
    // selected text color. Refreshing the titlebar also applies live theme changes.
    const QString style = QString(
        "QFrame#recentTabSwitcher, QFrame#recentTabSwitcher QLabel, QListWidget#recentTabList { %1 border-radius: 0; }"
        "QListWidget#recentTabList { outline: none; }"
        "QListWidget#recentTabList::item { padding-left: 10px; border-radius: 0; }"
        "QListWidget#recentTabList::item:selected { %2 }")
        .arg(get_ui_stylesheet(true), get_selected_stylesheet(true));
    if (popup->styleSheet() != style) popup->setStyleSheet(style);
    const int popup_width = std::max(1, std::min(560, width() - 48));
    const int selected = window_tabs.cycling_index();
    list->setCurrentRow(selected);
    popup->detail->setText(popup->detail->fontMetrics().elidedText(
        list->item(selected)->data(Qt::UserRole + 1).toString(), Qt::ElideMiddle, std::max(1, popup_width - 30)));
    popup->ensurePolished();
    const int popup_height = std::max(1, std::min(popup->preferred_height(std::min(8, int(paths.size()))), height() - 48));
    popup->setGeometry((width() - popup_width) / 2, (height() - popup_height) / 2, popup_width, popup_height);
    popup->show();
    popup->raise();
    list->scrollToItem(list->currentItem(), QAbstractItemView::EnsureVisible);
}

void MainWidget::open_blank_canvas() {
    auto pane = tab_owner()->active_pane();
    tab_owner()->finish_recent_tab_cycle(false);
    if (pane->doc() && pane->doc()->get_path() == blank_canvas_path().toStdWString()) return;
    QString error;
    if (!ensure_blank_canvas(error)) { show_error_message(error.toStdWString()); return; }
    pane->handle_goto_tab(blank_canvas_path().toStdWString());
    tab_owner()->persist(true);
}

void MainWidget::save_canvas_drawings() {
    if (doc() && is_blank_canvas(doc()->get_path())) doc()->persist_drawings();
}

int MainWidget::get_current_tab_index() {
    return doc() ? tab_owner()->window_tabs.index(doc()->get_path()) : -1;
}

void MainWidget::remember_current_tab() {
    if (ink_lasso_) ink_lasso_->clear();
    if (laser_pointer_) laser_pointer_->clear();
    if (is_drawing) finish_drawing(mapFromGlobal(QCursor::pos()));
    if (brush_eraser_enabled || temporary_eraser_active) stop_brush_eraser();
    if (doc()) window_tabs.save(doc()->get_path(), main_document_view->get_state().book_state);
}

void MainWidget::record_current_tab(bool restore_view) {
    if (!doc()) return;
    const auto path = doc()->get_path();
    if (restore_view) {
        auto state = window_tabs.state(path);
        if (state) main_document_view->set_book_state(*state);
    }
    const auto visit = tab_owner()->rearranging_panes_ ? WindowTabs<OpenedBookState>::Visit::Preserve : WindowTabs<OpenedBookState>::Visit::Record;
    if (is_blank_canvas(path)) {
        tab_owner()->window_tabs.select_hidden(path, visit);
    } else {
        window_tabs.select(path, visit);
        if (split_owner_) split_owner_->window_tabs.select(path, visit);
    }
    if (!tab_owner()->rearranging_panes_)
        tab_owner()->window_tabs.visit_pane(split_owner_ != nullptr, path);
    refresh_titlebar();
}

void MainWidget::select_tab(int index) {
    auto paths = tab_owner()->window_tabs.paths();
    if (index < 0 || index >= int(paths.size())) return;
    if (doc() && doc()->get_path() == paths[index]) return;
    handle_goto_tab(paths[index]);
}

void MainWidget::move_current_tab(int direction) {
    auto owner = tab_owner();
    auto pane = owner->active_pane();
    if (!pane->doc()) return;
    owner->finish_recent_tab_cycle(false);
    if (!owner->window_tabs.move(pane->doc()->get_path(), direction)) return;
    owner->refresh_titlebar();
    owner->persist(true);
}

void MainWidget::close_current_tab(AfterClose focus) {
    // A failed open may already have fallen back to the canvas. Remove stale
    // entries too, so closing cannot leave an unreachable tab behind.
    const auto current = doc() ? doc()->get_path() : std::wstring();
    const auto paths = tab_owner()->window_tabs.paths();
    bool removed_current = false;
    for (const auto& path : paths) {
        if (!QFileInfo::exists(QString::fromStdWString(path))) {
            removed_current |= path == current;
            close_tab(path, path == current ? focus : AfterClose::MostRecent);
        }
    }
    if (removed_current) return;
    if (doc() && is_blank_canvas(doc()->get_path())) {
        auto owner = tab_owner();
        owner->finish_recent_tab_cycle(false);
        // Closing a canvas still returns to the newest numbered PDF.
        for (const auto& path : owner->window_tabs.recent_paths()) {
            const int index = owner->window_tabs.index(path);
            if (index >= 0) { select_tab(index); break; }
        }
        owner->persist(true);
        return;
    }
    if (doc()) close_tab(doc()->get_path(), focus);
    else open_blank_canvas();
}

void MainWidget::close_tab(const std::wstring& path, AfterClose focus) {
    MainWidget* owner = tab_owner();
    int index = owner->window_tabs.index(path);
    if (index < 0) { persist(true); return; }
    if (owner->window_tabs.paths().size() == 1) {
        QString error;
        if (!ensure_blank_canvas(error)) { show_error_message(error.toStdWString()); return; }
    }
    owner->finish_recent_tab_cycle(false);
    QString workspace_error;
    if (!owner->persist_workspace_reading_state(workspace_error))
        qWarning("Could not save workspace reading state: %s", qPrintable(workspace_error));
    ClosedTab closed{path, owner->window_tabs.state(path), index};
    if (owner->remembered_split_view_ && owner->remembered_split_view_->document_path == path)
        owner->remembered_split_view_.reset();
    bool captured_live_state = false;
    std::vector<MainWidget*> panes = {owner};
    if (owner->split_pane_) panes.push_back(owner->split_pane_);
    for (auto pane : panes) {
        if (pane->doc() && pane->doc()->get_path() == path) {
            if (!captured_live_state || pane == owner->active_pane())
                closed.state = pane->main_document_view->get_state().book_state;
            captured_live_state = true;
            pane->remember_current_tab();
            pane->main_document_view->persist(true);
        }
        pane->window_tabs.remove(path);
    }
    if (owner->closed_tabs_.size() >= 100) owner->closed_tabs_.erase(owner->closed_tabs_.begin());
    owner->closed_tabs_.push_back(std::move(closed));
    auto paths = owner->window_tabs.paths();
    const int next_index = focus == AfterClose::Previous ? index - 1 : owner->window_tabs.active();
    const auto next = paths.empty() ? blank_canvas_path().toStdWString() : paths[std::max(0, next_index)];
    for (auto pane : panes)
        if (pane->doc() && pane->doc()->get_path() == path) pane->open_document(next);
    owner->refresh_titlebar();
    owner->persist(true);
}

void MainWidget::reopen_closed_tab() {
    auto owner = tab_owner();
    auto pane = owner->active_pane();
    owner->finish_recent_tab_cycle(false);
    while (!owner->closed_tabs_.empty()) {
        const auto closed = owner->closed_tabs_.back();
        owner->closed_tabs_.pop_back();
        if (!QFileInfo(QString::fromStdWString(closed.path)).isFile()) continue;
        // A manually reopened PDF is already a tab: select it without duplicating
        // it or replacing its more recent reading position.
        if (owner->window_tabs.index(closed.path) >= 0) {
            pane->handle_goto_tab(closed.path);
        } else {
            pane->open_document(closed.path, nullptr, true, closed.state);
            if (!pane->doc() || pane->doc()->get_path() != closed.path) continue;
            while (owner->window_tabs.index(closed.path) > closed.index)
                owner->window_tabs.move(closed.path, -1);
        }
        owner->refresh_titlebar();
        pane->invalidate_render();
        owner->persist(true);
        return;
    }
}

void MainWidget::open_tabs(const std::vector<std::wstring>& tabs) {
    for (const auto& tab : tabs) {
        auto path = get_canonical_path(tab);
        if (!path.empty() && !is_blank_canvas(path)) window_tabs.add(path, false);
    }
    refresh_titlebar();
}

void MainWidget::handle_goto_tab(const std::wstring& path) {
    if (!is_blank_canvas(path) && !QFileInfo::exists(QString::fromStdWString(path)) &&
        tab_owner()->window_tabs.index(path) >= 0) {
        close_tab(path);
        set_status_message(L"Removed tab: PDF no longer exists");
        return;
    }
    open_document(path);
}
