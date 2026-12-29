#include "main_widget.h"
#include "workspace_store.h"
#include "document.h"
#include "database.h"
#include "checksum.h"
#include "document_view.h"
#include "pdf_view_opengl_widget.h"
#include "ui.h"
#include "pdf_picker.h"
#include <QBoxLayout>
#include "utils.h"
#include <QScopedValueRollback>

extern bool FUZZY_SEARCHING;
extern bool SHOW_WORKSPACE_PREVIEWS;

namespace {
// Do not construct the picker until release: even a masked search field
// can acquire focus and draw a native focus ring outside the widget.
class WorkspaceKeyHold final : public QObject {
    MainWidget* pane_;
public:
    WorkspaceKeyHold(MainWidget* pane, QWidget* target) : QObject(pane), pane_(pane) {
        target->installEventFilter(this);
    }

    bool eventFilter(QObject* target, QEvent* event) override {
        if (event->type() == QEvent::FocusOut) {
            target->removeEventFilter(this);
            deleteLater();
            pane_->pending_command_instance.reset();
            return false;
        }
        if (event->type() != QEvent::KeyPress && event->type() != QEvent::KeyRelease) return false;
        auto key = static_cast<QKeyEvent*>(event);
        if (key->isAutoRepeat()) return true;
        const bool release = event->type() == QEvent::KeyRelease && key->key() == Qt::Key_P;
        const bool enter = key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter;
        if (!release && !(event->type() == QEvent::KeyPress && (enter || key->key() == Qt::Key_Escape)))
            return true;

        target->removeEventFilter(this);
        deleteLater();
        auto& command = pane_->pending_command_instance;
        if (!command) return true;
        if (release) pane_->handle_open_workspace();
        else if (enter) {
            command->set_generic_requirement(QString());
            pane_->advance_command(std::move(command));
        } else command.reset();
        return true;
    }
};

QString stored_path(const std::wstring& path) {
    return persistence::store_path(path, QDir::homePath(), blank_canvas_path());
}
std::wstring restored_path(const QString& path) {
    return persistence::restore_path(path, QDir::homePath(), blank_canvas_path());
}

class WorkspacePreview final : public QWidget {
    QBoxLayout* layout_;
    PdfPickerPreview* panes_[2];
    QMap<QString, QJsonObject> snapshots_;
    std::optional<QString> selected_;
public:
    WorkspacePreview(DocumentPicker* picker, PdfViewOpenGLWidget* reader,
                     const std::vector<persistence::WorkspaceSummary>& entries) : QWidget(picker) {
        setObjectName("workspacePreview");
        layout_ = new QBoxLayout(QBoxLayout::LeftToRight, this);
        layout_->setContentsMargins(0,0,0,0);
        layout_->setSpacing(5);
        for (auto& pane : panes_) {
            pane = new PdfPickerPreview(this, reader);
            pane->setMinimumWidth(0);
            layout_->addWidget(pane);
            pane->hide();
        }
        for (const auto& entry : entries) snapshots_.insert(entry.name, entry.snapshot);
    }

    void select(const std::optional<QString>& name) {
        if (name == selected_) return;
        selected_ = name;
        for (auto pane : panes_) pane->hide();
        if (!name) return;
        QString error;
        auto saved = persistence::WorkspaceSnapshot::from_json(snapshots_.value(*name), error);
        if (!saved) return;
        layout_->setDirection(saved->orientation == Qt::Horizontal ? QBoxLayout::LeftToRight : QBoxLayout::TopToBottom);
        const int percent = std::clamp(qRound(saved->split_fraction * 100), 1, 99);
        for (int i = 0; i < int(saved->panes.size()) && i < 2; ++i) {
            const auto& pane = saved->panes[i];
            layout_->setStretch(i, i == 0 ? percent : 100 - percent);
            panes_[i]->select_position(QString::fromStdWString(restored_path(pane.path)),
                pane.view.offset_y, saved->focus == i);
            panes_[i]->show();
        }
    }
};
}

// Capture only reads model state. Flushing drawings and ending a tab cycle are
// explicit operations performed by the caller when an explicit save needs them.
persistence::WorkspaceSnapshot MainWidget::workspace_snapshot() {
    auto owner = tab_owner();
    persistence::WorkspaceSnapshot snapshot;
    std::vector<MainWidget*> panes{owner};
    if (owner->split_pane_) panes.push_back(owner->split_pane_);
    const auto paths = owner->window_tabs.paths();
    for (const auto& path : paths) snapshot.tabs.append(stored_path(path));
    for (auto pane : panes) {
        if (!pane->doc()) continue;
        persistence::PaneSnapshot saved;
        saved.path = stored_path(pane->doc()->get_path());
        saved.view = pane->main_document_view->get_state().book_state;
        saved.navigation_history = pane->navigation_history_json();
        for (const auto& path : owner->window_tabs.pane_history(pane != owner))
            saved.recent_tabs.append(stored_path(path));
        for (const auto& path : paths) {
            auto state = pane->window_tabs.state(path);
            if (pane->doc()->get_path() == path) state = saved.view;
            if (!state) state = owner->window_tabs.state(path);
            if (!state && owner->split_pane_) state = owner->split_pane_->window_tabs.state(path);
            if (!state) {
                const auto hash = pane->checksummer->get_checksum_fast(path);
                std::vector<OpenedBookState> previous;
                if (hash && pane->db_manager->select_opened_book(*hash, previous) && !previous.empty()) state = previous.front();
            }
            if (state) saved.tab_views[stored_path(path)] = *state;
        }
        snapshot.panes.push_back(std::move(saved));
    }
    if (owner->pdf_splitter_) {
        const auto sizes = owner->pdf_splitter_->sizes();
        if (sizes.size() == 2 && sizes[0] + sizes[1] > 0)
            snapshot.split_fraction = double(sizes[0]) / (sizes[0] + sizes[1]);
        snapshot.orientation = owner->pdf_splitter_->orientation();
    }
    for (const auto& path : owner->window_tabs.recent_paths()) snapshot.recent_tabs.append(stored_path(path));
    snapshot.focus = owner->active_pane() == owner ? 0 : 1;
    return snapshot;
}

void MainWidget::prepare_workspace_snapshot() {
    auto owner = tab_owner();
    owner->finish_recent_tab_cycle(false);
    for (auto pane : {owner, owner->split_pane_.data()}) if (pane) {
        pane->remember_current_tab();
        pane->main_document_view->persist(true);
    }
}
QJsonObject MainWidget::capture_workspace(bool prepare_snapshot) {
    if (prepare_snapshot) prepare_workspace_snapshot();
    return workspace_snapshot().to_json();
}

bool MainWidget::persist_workspace_reading_state(QString& error) {
    auto owner = tab_owner();
    if (owner->workspace_name_.isEmpty() || owner->workspace_restoring_) return true;
    const auto live = owner->workspace_snapshot();
    if (live.panes.empty() || (owner->workspace_reading_baseline_ &&
        persistence::same_reading_state(live, *owner->workspace_reading_baseline_))) return true;
    if (!workspace_store().save_reading(owner->workspace_name_, live, owner->workspace_reading_baseline_, error)) return false;
    owner->workspace_reading_baseline_ = live;
    return true;
}

bool MainWidget::save_workspace(QString name, QString& error) {
    auto owner = tab_owner();
    name = name.trimmed();
    if (!persistence::WorkspaceStore::valid_name(name, error)) return false;
    if (!owner->persist_workspace_reading_state(error)) return false;
    owner->prepare_workspace_snapshot();
    const auto snapshot = owner->workspace_snapshot();
    if (snapshot.panes.empty()) { error = "Open a PDF or the blank canvas first."; return false; }
    if (!workspace_store().save(name, snapshot, error)) return false;
    owner->workspace_name_ = name;
    owner->workspace_reading_baseline_ = snapshot;
    owner->set_status_message(("Saved workspace: " + name).toStdWString());
    return true;
}

bool MainWidget::apply_workspace(const QJsonObject& json, QString& error, bool persist_session) {
    const auto snapshot = persistence::WorkspaceSnapshot::from_json(json, error);
    return snapshot && apply_workspace_snapshot(*snapshot, error, persist_session);
}

bool MainWidget::apply_workspace_snapshot(const persistence::WorkspaceSnapshot& saved, QString& error, bool persist_session) {
    auto owner = tab_owner();
    if (saved.panes.empty() || saved.panes.size() > 2) {
        error = "A workspace must contain one or two panes.";
        return false;
    }
    const auto snapshot = saved.available([](const QString& path) {
        const QFileInfo file(QString::fromStdWString(restored_path(path)));
        return file.isFile() && file.isReadable();
    });
    if (snapshot.needs_canvas() && !ensure_blank_canvas(error)) return false;
    QScopedValueRollback<bool> restoring(owner->workspace_restoring_, true);
    owner->finish_recent_tab_cycle(false);
    owner->pop_all_widgets();
    if (owner->split_pane_) {
        owner->split_pane_->pop_all_widgets();
        owner->focus_split_pane(0);
        owner->toggle_split(owner->pdf_splitter_->orientation());
    }
    std::vector<std::wstring> paths;
    for (const auto& path : snapshot.tabs) paths.push_back(restored_path(path));
    owner->window_tabs = {};
    owner->remembered_split_view_.reset();
    owner->open_tabs(paths);
    auto restore_recent_path = [&](const QString& token) {
        const auto path = get_canonical_path(restored_path(token));
        if (is_blank_canvas(path))
            owner->window_tabs.select_hidden(path, WindowTabs<OpenedBookState>::Visit::Preserve);
        return path;
    };
    auto open_pane = [&](MainWidget* pane, const persistence::PaneSnapshot& state) {
        const auto path = restored_path(state.path);
        pane->open_document(path);
        if (!pane->doc() || pane->doc()->get_path() != get_canonical_path(path)) {
            error = "Could not open workspace PDF: " + QString::fromStdWString(path);
            return false;
        }
        // Opening remembers the outgoing view. Seed saved positions afterward.
        pane->window_tabs = {};
        pane->open_tabs(paths);
        for (auto it = state.tab_views.cbegin(); it != state.tab_views.cend(); ++it)
            pane->window_tabs.save(restored_path(it.key()), *it);
        pane->main_document_view->set_book_state(state.view);
        for (auto it = state.recent_tabs.crbegin(); it != state.recent_tabs.crend(); ++it)
            owner->window_tabs.visit_pane(pane != owner, restore_recent_path(*it));
        pane->record_current_tab(false);
        pane->restore_navigation_history(state.navigation_history);
        pane->invalidate_render();
        return true;
    };
    if (!open_pane(owner, snapshot.panes[0])) return false;
    if (snapshot.panes.size() == 2) {
        owner->toggle_split(snapshot.orientation);
        if (!owner->split_pane_) { error = "Could not create the workspace split."; return false; }
        // The temporary clone used to create the split was never visited.
        owner->window_tabs.reset_second_history();
        if (!open_pane(owner->split_pane_, snapshot.panes[1])) return false;
        // Size the central widget before applying a ratio; a new Qt widget still
        // has placeholder geometry until the next event loop.
        owner->pdf_splitter_->setGeometry(owner->contentsRect());
        const int extent = snapshot.orientation == Qt::Vertical ? owner->pdf_splitter_->height() : owner->pdf_splitter_->width();
        owner->pdf_splitter_->setSizes({int(extent * snapshot.split_fraction), int(extent * (1 - snapshot.split_fraction))});
        owner->main_document_view->set_book_state(snapshot.panes[0].view);
        owner->split_pane_->main_document_view->set_book_state(snapshot.panes[1].view);
        owner->focus_split_pane(snapshot.focus);
    } else owner->setFocus();
    std::vector<std::wstring> recent;
    for (const auto& path : snapshot.recent_tabs) recent.push_back(restore_recent_path(path));
    owner->window_tabs.restore_recent(recent);
    owner->active_pane()->reveal_navigation_ui(true);
    owner->refresh_titlebar();
    if (persist_session) owner->persist(true);
    return true;
}

bool MainWidget::load_workspace(const QString& name, QString& error) {
    auto owner = tab_owner();
    if (!owner->persist_workspace_reading_state(error)) return false;
    QString restored_name;
    const auto snapshot = workspace_store().load(name, restored_name, error);
    if (!snapshot) return false;
    owner->prepare_workspace_snapshot();
    const auto before = owner->workspace_snapshot();
    if (!workspace_store().save_previous(before, owner->workspace_name_, error)) return false;
    if (!owner->apply_workspace_snapshot(*snapshot, error, false)) {
        QString rollback_error;
        owner->apply_workspace_snapshot(before, rollback_error, false);
        if (!rollback_error.isEmpty()) error += "\nCould not restore previous layout: " + rollback_error;
        return false;
    }
    if (!workspace_store().mark_used(restored_name, error))
        owner->show_error_message(error.toStdWString());
    owner->workspace_name_ = restored_name;
    owner->workspace_reading_baseline_ = owner->workspace_snapshot();
    owner->persist(true);
    return true;
}
void MainWidget::handle_open_workspace() {
    std::vector<persistence::WorkspaceSummary> saved;
    QString error;
    if (!workspace_store().list(saved, error)) { show_error_message(error.toStdWString()); return; }
    auto target = QApplication::focusWidget();
    if (workspace_p_pressed_ && target && !saved.empty() && saved.front().name.isEmpty()) {
        new WorkspaceKeyHold(this, target);
        return;
    }
    std::vector<DocumentPickerEntry> entries;
    for (const auto& entry : saved) {
        const auto label = entry.name.isEmpty() ? QString("Previous session (automatic)") : entry.name;
        const auto description = QString("%1 PDF%2 · %3").arg(entry.tabs).arg(entry.tabs == 1 ? "" : "s")
            .arg(entry.panes == 2 ? "split view" : "single pane");
        entries.push_back({label, description, {}, entry.name, false});
    }
    auto picker = new DocumentPicker("Workspaces", FUZZY_SEARCHING, this, std::move(entries),
        [this](QString name) {
            if (pending_command_instance) {
                pending_command_instance->set_generic_requirement(name);
                advance_command(std::move(pending_command_instance));
            }
        }, [this](QString name) {
            QString error;
            if (!workspace_store().remove(name, error)) {
                show_error_message(error.toStdWString());
                return false;
            }
            if (!name.isEmpty() && tab_owner()->workspace_name_ == name)
                tab_owner()->workspace_name_.clear();
            return true;
        }, false);
    if (SHOW_WORKSPACE_PREVIEWS && !saved.empty()) {
        auto panel = new WorkspacePreview(picker, opengl_widget, saved);
        picker->set_side_preview(panel, [panel](auto name) { panel->select(name); });
    }
    set_current_widget(picker);
    show_current_widget();
}

void MainWidget::restore_session_layout(const QJsonObject& layout) {
    if (layout.isEmpty()) return; // Sessions saved before layouts were included.
    QString error;
    if (apply_workspace(layout, error, false)) {
        tab_owner()->workspace_name_ = layout["workspace_name"].toString();
        // The quit session can be newer than its named workspace snapshot.
        tab_owner()->workspace_reading_baseline_.reset();
        if (!persist_workspace_reading_state(error))
            qWarning("Could not save restored workspace reading state: %s", qPrintable(error));
    } else qWarning("Could not restore saved session layout: %s", qPrintable(error));
}
