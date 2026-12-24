// Run against the real widgets and a PDF compiled with SyncTeX by the runner.
#define main sioyek_application_main
#include "../pdf_viewer/main.cpp"
#undef main
#include <QTemporaryDir>
#include <QEventLoop>
#include <QJsonDocument>
#include <QJsonArray>
#include <QClipboard>
#include <QMimeData>
#include "../pdf_viewer/synctex/synctex_parser.h"
#include <stdexcept>

static int result = 1;
static void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
static void settle(int ms = 100) {
    QEventLoop loop; QTimer::singleShot(ms, &loop, &QEventLoop::quit); loop.exec();
}
static QList<QByteArray> calls() {
    QFile file(qEnvironmentVariable("SIOYEK_TEST_OUTPUT"));
    if (!file.open(QIODevice::ReadOnly)) return {};
    auto lines = file.readAll().split('\n'); lines.removeAll({}); return lines;
}
static void wait_for_call(int count) {
    for (int i = 0; i < 40 && calls().size() < count; ++i) settle();
    settle(150);
    check(calls().size() == count, "one source jump per gesture");
    auto args = QJsonDocument::fromJson(calls().back()).array();
    check(args.size() == 3 && QFileInfo(args[0].toString()).canonicalFilePath() == QFileInfo(qEnvironmentVariable("SIOYEK_TEST_SOURCE")).canonicalFilePath(),
        "source path with spaces/apostrophe reaches the editor unchanged");
    check(args[1].toString().toInt() == 4 && args[2].toString().toInt() >= 0,
        "source line and column retain their numbered placeholders");
}
static void run() {
    try {
        check(!windows.empty() && windows.front()->doc(), "PDF loaded before testing pane geometry");
        auto owner = windows.front();
        const auto source = qEnvironmentVariable("SIOYEK_TEST_SOURCE");
        const auto pdf = owner->doc()->get_path();
        const auto pdf_path = QString::fromStdWString(pdf);
        const auto main_file = QFileInfo(source).canonicalFilePath();
        check(QFileInfo(latex_main_source(pdf_path)).canonicalFilePath() == main_file,
            "SyncTeX identifies the main source in a parent directory");
        auto build = QFileInfo(pdf_path).absoluteDir();
        check(latex_main_source(build.filePath("unknown.pdf")).isEmpty(), "do not open an unrelated source");
        QFile recorder(build.filePath("renamed.fls"));
        check(recorder.open(QIODevice::WriteOnly), "create compiler record");
        recorder.write("PWD " + QFileInfo(source).absolutePath().toUtf8() + "\nINPUT notes.tex\nINPUT chapter.tex\n");
        recorder.close();
        check(QFileInfo(latex_main_source(build.filePath("renamed.pdf"))).canonicalFilePath() == main_file,
            "recorder identifies root input despite a different output name");
        const auto alias = QFileInfo(source).dir().filePath("Topology notes.pdf");
        check(QFile::link(pdf_path, alias), "create renamed PDF symlink outside build directory");
        owner->open_document(alias.toStdWString()); settle();
        check(owner->doc()->get_path() == alias.toStdWString(), "preserve symlink name in the reader");
        check(QFileInfo(latex_main_source(alias)).canonicalFilePath() == main_file,
              "renamed link finds the real project source");
        auto math_page = owner->doc()->get_stext_with_page_number(owner->doc()->num_pages() - 1);
        auto visual_lines = get_source_line_rects(math_page);
        qInfo("Math fixture has %zu visual lines", visual_lines.size());
        check(visual_lines.size() == 9,
            "one hint per visual line for headings, inline/display math and short lines; columns remain separate");
        auto scanner = synctex_scanner_new_with_output_file(utf8_encode(pdf).c_str(), nullptr, 1);
        check(scanner, "fixture has SyncTeX data");
        check(synctex_display_query(scanner, "./notes.tex", 4, 0, 0) > 0, "locate source marker");
        auto node = synctex_scanner_next_result(scanner);
        check(node, "source marker has a PDF box");
        DocumentPos location{synctex_node_page(node) - 1,
            synctex_node_box_visible_h(node) + 10,
            synctex_node_box_visible_v(node) - synctex_node_box_visible_height(node) / 2};
        synctex_scanner_free(scanner);
        QString command = "\"" + qEnvironmentVariable("SIOYEK_TEST_PYTHON") + "\" \"" +
            qEnvironmentVariable("SIOYEK_TEST_CAPTURE") + "\" \"" +
            qEnvironmentVariable("SIOYEK_TEST_OUTPUT") + "\" \"%1\" %2 %3";
        owner->set_inverse_search_command(command.toStdWString());
        owner->resize(1000, 800);
        int count = 0;
        int launches = 0;
        bool tested_multi_letter = false;
        for (auto orientation : {Qt::Horizontal, Qt::Vertical}) {
            owner->toggle_split(orientation); settle();
            owner->pdf_splitter_->setSizes({420, 580}); settle();
            for (auto pane : {owner, owner->split_pane_.data()}) {
                pane->do_synctex_forward_search(Path(alias.toStdWString()), Path(source.toStdWString()), 4, 0);
                check(pane->doc()->get_path() == alias.toStdWString(), "forward search keeps alias");
                pane->dv()->set_zoom_level(0.35f, true);
                pane->dv()->set_offset_x(0);
                pane->dv()->set_offset_y(pane->doc()->document_to_absolute_y(location.page, location.y));
                pane->setFocus(); settle();
                auto position = pane->dv()->document_to_window_pos_in_pixels_uncentered(location);
                QPoint point(position.x, position.y);
                check(pane->rect().contains(point), "source marker is visible in each pane");
                if (pane->freehand_drawing_mode == DrawingMode::None) pane->toggle_freehand_drawing_mode();
                int ink = pane->doc()->num_freehand_drawings();
                auto mouse = [&](QEvent::Type type, Qt::MouseButton button, Qt::MouseButtons buttons) {
                    QMouseEvent event(type, point, pane->mapToGlobal(point), button, buttons, Qt::ControlModifier);
                    QApplication::sendEvent(pane, &event);
                };
                mouse(QEvent::MouseButtonPress, Qt::LeftButton, Qt::LeftButton);
                mouse(QEvent::MouseMove, Qt::NoButton, Qt::LeftButton);
                mouse(QEvent::MouseButtonRelease, Qt::LeftButton, Qt::NoButton);
                wait_for_call(++count);
                check(pane->doc()->num_freehand_drawings() == ink && !pane->is_drawing,
                    "Cmd+click does not draw or leave a drawing gesture active");
                auto key = [&](int code, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
                    QKeyEvent event(QEvent::KeyPress, code, modifiers,
                        code >= Qt::Key_A && code <= Qt::Key_Z ? QString(QChar(code + (modifiers.testFlag(Qt::ShiftModifier) ? 0 : 32))) : QString());
                    QApplication::sendEvent(pane, &event);
                };
                const auto log = build.filePath("notes.log");
                check(QFile::remove(log) && QFile::copy(QFileInfo(source).dir().filePath("notes.log"), log),
                    "install failed build log");
                settle(450);
                check(pane->latex_error_badge->isVisible() && pane->latex_error_badge->text().contains("notes.tex:4"),
                    "error badge shows file and line even without a PDF reload");
                const QRect viewport(pane->opengl_widget->mapTo(pane, QPoint()), pane->opengl_widget->size());
                const auto badge = pane->latex_error_badge->geometry();
                check(viewport.contains(badge) && std::abs(viewport.center().x() - badge.center().x()) <= 1 &&
                    badge.bottom() == viewport.bottom() - 8 && badge.height() == pane->status_label_left->sizeHint().height() + 8, "error stays bottom center in each unequal pane");
                key(Qt::Key_S);
                settle(500); // Include a log refresh while the status reads Awaiting key.
                check(pane->command_hints_label->isVisible(), "s displays shortcut hints");
                check(pane->latex_error_badge->geometry() == badge, "hints do not displace the error");
                check(pane->children().indexOf(pane->command_hints_label) > pane->children().indexOf(pane->latex_error_badge),
                    "hints stack above the error");
                key(Qt::Key_E);
                wait_for_call(++count);
                QFile clean(log);
                check(clean.open(QIODevice::WriteOnly), "replace log after successful build");
                clean.write("This is pdfTeX\nOutput written on notes.pdf\n");
                clean.close();
                settle(450);
                check(!pane->latex_error_badge->isVisible(), "successful build clears badge");
                key(Qt::Key_S); key(Qt::Key_O);
                // The CLI runs detached. Wait for its captured arguments before
                // sending more keys or tearing down the temporary bundle.
                ++launches;
                bool launched = false;
                for (int i = 0; i < 40 && !launched; ++i) {
                    settle();
                    QFile captured(qEnvironmentVariable("SIOYEK_TEST_TABS"));
                    launched = captured.open(QIODevice::ReadOnly) && captured.readAll().count('\n') == launches;
                }
                check(launched, "so launches the editor for a renamed PDF link");
                check(!pane->pending_command_instance, "so opens the project without a line prompt");
                key(Qt::Key_S); key(Qt::Key_D);
                check(pane->pending_command_instance && pane->pending_command_instance->get_name() == "synctex_select_line",
                    "sd waits for a line label instead of using the mouse");
                auto lines = pane->opengl_widget->get_highlight_word_rects();
                check(!lines.empty(), "visible text has line labels");
                tested_multi_letter |= lines.size() > 26;
                int target = -1;
                for (size_t i = 0; i < lines.size(); ++i) {
                    auto rect = lines[i].to_window(pane->dv());
                    check(rect.x0 >= -1 && rect.y0 >= -1 && rect.x1 <= pane->dv()->get_view_width()+1 &&
                        rect.y1 <= pane->dv()->get_view_height()+1, "line labels remain inside the focused pane");
                    if (point.x() >= rect.x0 && point.x() <= rect.x1 && point.y() >= rect.y0 && point.y() <= rect.y1)
                        target = static_cast<int>(i);
                }
                check(target >= 0, "source marker has one line label");
                key(Qt::Key_Z, Qt::ShiftModifier);
                check(calls().size() == count && pane->pending_command_instance, "invalid label does not navigate or jump");
                key(Qt::Key_Escape);
                check(!pane->pending_command_instance && calls().size() == count, "Escape cancels without launching the editor");
                key(Qt::Key_S); key(Qt::Key_D);
                const auto references = visible_latex_labels(pane->dv());
                check(references.size() == 2 && references[0].key == "def:walk" && references[1].key == "fig:walk",
                    "show definition and figure labels in page order");
                const auto tags = get_tags(lines.size() + references.size());
                // An existing VimTeX tab may never have registered an inverse command.
                owner->set_inverse_search_command(L"");
                const auto label = tags[target];
                for (char c : label) key(Qt::Key_A + c - 'a');
                wait_for_call(++count);
                owner->set_inverse_search_command(command.toStdWString());
                check(!pane->pending_command_instance, "label selection finishes the command");
                auto clipboard = QApplication::clipboard();
                auto saved = new QMimeData;
                if (const auto data = clipboard->mimeData()) {
                    for (const auto& format : data->formats()) saved->setData(format, data->data(format));
                }
                key(Qt::Key_S); key(Qt::Key_D);
                for (char c : tags.back()) key(Qt::Key_A + c - 'a');
                const auto copied = clipboard->text();
                clipboard->setMimeData(saved);
                check(copied == "fig:walk" && !pane->pending_command_instance && calls().size() == count,
                    "figure hint copies only its key without launching the editor");

            }
        }
        check(tested_multi_letter, "fixture exercises multi-letter line labels");
        owner->dv()->set_zoom_level(0.65f, true);
        owner->dv()->goto_page(0);
        settle();
        const auto aux = QString::fromStdWString(pdf).replace(".pdf", ".aux");
        check(QFile::rename(aux, aux + ".saved"), "temporarily hide aux file");
        auto fallback = visible_latex_labels(owner->dv());
        check(fallback.size() == 2, "SyncTeX finds labels in source and ignores comments without aux");
        check(QFile::rename(aux + ".saved", aux), "restore aux file");
        // A missing map produces useful feedback, not a null-scanner crash.
        QFile::remove(QString::fromStdWString(pdf).replace(".pdf", ".synctex.gz"));
        check(QFileInfo(latex_main_source(pdf_path)).canonicalFilePath() == main_file,
            "same-name source works after cleaning build metadata");
        check(visible_latex_labels(owner->dv()).size() == 2, "hyperref destinations work without SyncTeX");
        auto pos = owner->dv()->document_to_window_pos_in_pixels_uncentered(location);
        check(owner->synctex_under_pos(pos).empty(), "missing SyncTeX does not jump");
        settle();
        auto overlay=owner->findChild<QWidget*>("floatingErrorOverlay");
        bool explained=false;
        if(overlay && overlay->isVisible()) for(auto label:overlay->findChildren<QLabel*>())
            explained |= label->text().contains("-synctex=1");
        check(explained, "missing SyncTeX is explained inside the window");
        qInfo("PASS: Cmd+click and sd in both split orientations, line labels, cancellation, no accidental ink, one callback, source arguments, missing SyncTeX");
        result = 0;
    } catch (const std::exception& error) { qCritical("FAIL: %s", error.what()); }
    QCoreApplication::exit(result);
}
static void schedule() { QTimer::singleShot(1200, qApp, run); }
Q_COREAPP_STARTUP_FUNCTION(schedule)
int main(int, char** argv) {
    QStandardPaths::setTestModeEnabled(true);
    QTemporaryDir temp;
    qputenv("XDG_DATA_HOME", temp.path().toUtf8());
    char option[] = "--instance-name", name[] = "sioyek-synctex-test";
    char* args[] = {argv[0], argv[1], option, name};
    sioyek_application_main(4, args); return result;
}
