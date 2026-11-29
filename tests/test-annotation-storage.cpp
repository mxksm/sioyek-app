#define main sioyek_application_main
#include "../pdf_viewer/main.cpp"
#undef main
#include "../pdf_viewer/blank_canvas.h"
#include <QTemporaryDir>
#include <stdexcept>

static int result = 1;
static void check(bool ok, const char* message) { if (!ok) throw std::runtime_error(message); }
static QByteArray read(const QString& path) {
    QFile file(path); check(file.open(QIODevice::ReadOnly), "open annotation fixture"); return file.readAll();
}
static void run() {
    try {
        auto doc = windows.front()->doc();
        const auto annotations = QString::fromStdWString(doc->get_annotations_file_path());
        const auto drawings = QString::fromStdWString(doc->get_drawings_file_path());
        doc->persist_annotations(true);
        const auto before = read(annotations);
        doc->add_bookmark(L"Stored note: α", 100);
        {
            QLockFile lock(annotations + ".lock"); check(lock.tryLock(), "lock annotation fixture");
            doc->persist_annotations();
            check(read(annotations) == before, "failed annotation save preserves old file");
        }
        doc->persist_annotations(); // No force: dirty state must survive failure.
        check(read(annotations) != before && read(annotations).contains("Stored note"), "annotation retry saves retained dirty data");
        FreehandDrawing stroke;
        stroke.type = 'r'; stroke.alpha = .7f; stroke.creattion_time = QDateTime::currentDateTime();
        stroke.points = {{{100, 100}, 5}, {{200, 200}, 5}};
        check(doc->persist_drawings(true), "save initial drawings");
        const auto empty = read(drawings);
        doc->add_freehand_drawing(stroke);
        {
            QLockFile lock(drawings + ".lock"); check(lock.tryLock(), "lock drawing fixture");
            check(!doc->persist_drawings(), "drawing save reports lock failure");
            check(read(drawings) == empty, "failed drawing save preserves old file");
        }
        check(doc->persist_drawings() && read(drawings) != empty, "drawing retry saves retained dirty data");
        doc->load_drawings();
        const auto restored = doc->get_page_drawings(0);
        check(restored.size() == 1 && restored[0].points.size() == 2 && restored[0].points[0].thickness == 5,
            "stored strokes retain geometry and width");
        qInfo("PASS: annotation/ink save failure preserves disk data and retries without losing dirty edits");
        result = 0;
    } catch (const std::exception& e) { qCritical("FAIL: %s", e.what()); }
    QCoreApplication::exit(result);
}
static void schedule() { QTimer::singleShot(1200, qApp, run); }
Q_COREAPP_STARTUP_FUNCTION(schedule)
int main(int, char** argv) {
    QStandardPaths::setTestModeEnabled(true);
    QTemporaryDir dir;
    QFile file(dir.path() + "/annotations.pdf"); file.open(QIODevice::WriteOnly); file.write(blank_canvas_pdf(9)); file.close();
    auto path = file.fileName().toUtf8();
    char option[] = "--instance-name", instance[] = "sioyek-annotation-storage-test";
    char* args[] = {argv[0], path.data(), option, instance};
    sioyek_application_main(4, args); return result;
}
