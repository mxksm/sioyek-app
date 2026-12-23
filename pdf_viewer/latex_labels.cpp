#include "latex_labels.h"
#include "document.h"
#include "document_view.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QRegularExpression>
#include <QSet>
#include <QUrl>
#include <memory>

#ifndef SIOYEK_ANDROID
#include "synctex/synctex_parser.h"
#endif

// Resolve the compiler output only for LaTeX lookups. The reader keeps
// the opened path for the tab name, history and workspace.
QString latex_pdf_path(const QString& path) {
    const QFileInfo file(path);
    if (!file.isSymLink()) return path;
    const auto target = file.canonicalFilePath();
    return target.isEmpty() ? path : target;
}

QString resolve_synctex_source(const QString& pdf, const QString& source) {
    // A build directory can sit below the root used for relative TeX inputs.
    QDir dir = QFileInfo(pdf).absoluteDir();
    do {
        QFileInfo file(dir, source);
        if (file.isFile()) return file.absoluteFilePath();
    } while (QFileInfo(source).isRelative() && dir.cdUp());
    return {};
}

QString latex_main_source(const QString& opened) {
    const auto pdf = latex_pdf_path(opened);
    const QFileInfo output(pdf);
    if (output.suffix().compare("pdf", Qt::CaseInsensitive)) return {};
    const auto base = output.absoluteDir().filePath(output.completeBaseName());

    // latexmk's recorder lists the root input before packages and chapters.
    // Use the compiler's working directory even when the PDF is in build/.
    QFile recorder(base + ".fls");
    if (QFileInfo(recorder).isFile() && recorder.open(QIODevice::ReadOnly)) {
        QDir root = output.absoluteDir();
        while (!recorder.atEnd()) {
            const auto line = QString::fromUtf8(recorder.readLine()).trimmed();
            if (line.startsWith("PWD ")) root = QDir(line.mid(4));
            if (!line.startsWith("INPUT ") || !line.endsWith(".tex", Qt::CaseInsensitive)) continue;
            const QFileInfo input(root, line.mid(6));
            if (input.isFile()) return input.absoluteFilePath();
            break;
        }
    }
#ifndef SIOYEK_ANDROID
    if (QFileInfo::exists(base + ".synctex.gz") || QFileInfo::exists(base + ".synctex")) {
        const auto path = output.absoluteFilePath().toUtf8();
        std::unique_ptr<std::remove_pointer_t<synctex_scanner_p>, decltype(&synctex_scanner_free)>
            scanner(synctex_scanner_new_with_output_file(path.constData(), nullptr, 1), synctex_scanner_free);
        // Input 1 is the main file, even when the visible page came from an include.
        const auto input = QString::fromUtf8(synctex_scanner_get_name(scanner.get(), 1));
        if (input.endsWith(".tex", Qt::CaseInsensitive)) {
            const auto source = resolve_synctex_source(pdf, input);
            if (!source.isEmpty()) return source;
        }
    }
#endif
    // Cleaned projects often keep just the PDF and its matching source.
    const QFileInfo sibling(base + ".tex");
    if (sibling.isFile()) return sibling.absoluteFilePath();
    auto dir = output.absoluteDir();
    const QStringList build_dirs{"build", "out", "output", "latex.out", "_build"};
    if (build_dirs.contains(dir.dirName(), Qt::CaseInsensitive) && dir.cdUp()) {
        const QFileInfo parent(dir, sibling.fileName());
        if (parent.isFile()) return parent.absoluteFilePath();
    }
    return {};
}

namespace {
// The third field of a hyperref record often contains nested LaTeX commands.
// Consume balanced groups without interpreting any TeX.
QString group(QStringView& input) {
    input = input.trimmed();
    if (!input.startsWith('{')) return {};
    int depth = 1;
    for (qsizetype i = 1; i < input.size(); ++i) {
        if (input[i] == '\\') { ++i; continue; }
        if (input[i] == '{') ++depth;
        if (input[i] == '}' && --depth == 0) {
            const auto value = input.mid(1, i - 1).toString();
            input = input.mid(i + 1);
            return value;
        }
    }
    input = {};
    return {};
}

QMap<QString, QString> read_references(const QFileInfo& pdf) {
    QMap<QString, QString> refs;
    const auto dir = pdf.absoluteDir();
    QStringList pending{pdf.completeBaseName() + ".aux"};
    QSet<QString> visited;
    while (!pending.isEmpty()) {
        const auto path = QFileInfo(dir, pending.takeLast()).canonicalFilePath();
        if (path.isEmpty() || visited.contains(path) || !path.startsWith(dir.canonicalPath() + "/")) continue;
        visited.insert(path);
        QFile file(path);
        if (!QFileInfo(path).isFile() || !file.open(QIODevice::ReadOnly)) continue;
        while (!file.atEnd()) {
            const auto line = QString::fromUtf8(file.readLine());
            QStringView input(line);
            if (input.startsWith(u"\\@input{")) {
                input = input.mid(7);
                const auto child = group(input);
                if (child.endsWith(".aux")) pending.append(child);
                continue;
            }
            if (!input.startsWith(u"\\newlabel{")) continue;
            input = input.mid(9);
            const auto key = group(input);
            if (key.isEmpty() || key.endsWith("@cref")) continue;
            const auto fields = group(input);
            QStringView data(fields);
            group(data); // reference number
            group(data); // printed page number, which can differ from the PDF page
            group(data); // caption
            refs.insert(key, group(data));
        }
    }
    return refs;
}

DocumentPos destination_position(Document* doc, const QString& name) {
    const auto uri = "#nameddest=" + QUrl::toPercentEncoding(name);
    auto ctx = doc->get_mupdf_context();
    fz_link_dest dest = fz_make_link_dest_none();
    fz_try(ctx) {
        dest = fz_resolve_link_dest(ctx, doc->doc, uri.constData());
    }
    fz_catch(ctx) {
        return {-1, 0, 0};
    }
    return {dest.loc.page, std::isfinite(dest.x) ? dest.x : 0, dest.y};
}

#ifndef SIOYEK_ANDROID
void locate_source_labels(const QFileInfo& pdf, const QMap<QString, QString>& refs,
                          QMap<QString, DocumentPos>& positions) {
    const auto base = pdf.absoluteDir().filePath(pdf.completeBaseName());
    if (!QFileInfo::exists(base + ".synctex.gz") && !QFileInfo::exists(base + ".synctex")) return;
    const auto path = pdf.absoluteFilePath().toUtf8();
    std::unique_ptr<std::remove_pointer_t<synctex_scanner_p>, decltype(&synctex_scanner_free)>
        scanner(synctex_scanner_new_with_output_file(path.constData(), nullptr, 1), synctex_scanner_free);
    if (!scanner) return;
    static const QRegularExpression label(R"(\\label\s*\{([^{}\\%#]+)\})");
    for (auto input = synctex_scanner_input(scanner.get()); input; input = synctex_node_sibling(input)) {
        const char* name = synctex_node_get_name(input);
        const auto source = QString::fromUtf8(name);
        if (!source.endsWith(".tex", Qt::CaseInsensitive)) continue;
        QFile file(resolve_synctex_source(pdf.absoluteFilePath(), source));
        if (file.fileName().isEmpty() || !file.open(QIODevice::ReadOnly)) continue;
        int number = 0;
        while (!file.atEnd()) {
            ++number;
            auto line = QString::fromUtf8(file.readLine());
            for (qsizetype i = 0; i < line.size(); ++i) {
                if (line[i] == '\\') ++i;
                else if (line[i] == '%') { line.truncate(i); break; }
            }
            auto matches = label.globalMatch(line);
            while (matches.hasNext()) {
                const auto key = matches.next().captured(1);
                if ((!refs.isEmpty() && !refs.contains(key)) || positions.contains(key)) continue;
                if (synctex_display_query(scanner.get(), name, number, 0, 0) <= 0) continue;
                if (auto node = synctex_scanner_next_result(scanner.get())) {
                    positions.insert(key, {synctex_node_page(node) - 1, synctex_node_box_visible_h(node),
                        synctex_node_box_visible_v(node) - synctex_node_box_visible_height(node)});
                }
            }
        }
    }
}
#endif
}

std::vector<LatexLabel> visible_latex_labels(DocumentView* view) {
    std::vector<LatexLabel> labels;
    auto doc = view->get_document();
    if (!doc) return labels;
    const QFileInfo pdf(latex_pdf_path(QString::fromStdWString(doc->get_path())));
    if (pdf.suffix().compare("pdf", Qt::CaseInsensitive)) return labels;
    const auto refs = read_references(pdf);
    QMap<QString, DocumentPos> positions;
    std::vector<int> pages;
    view->get_visible_pages(view->get_view_height(), pages);
    for (auto it = refs.cbegin(); it != refs.cend(); ++it) {
        if (it.value().isEmpty() || it.value() == "Doc-Start") continue;
        const auto pos = destination_position(doc, it.value());
        if (pos.page >= 0 && std::isfinite(pos.y)) positions.insert(it.key(), pos);
    }
#ifndef SIOYEK_ANDROID
    if (refs.isEmpty() || positions.size() < refs.size())
        locate_source_labels(pdf, refs, positions);
#endif
    for (auto it = positions.cbegin(); it != positions.cend(); ++it) {
        const auto& pos = it.value();
        if (std::find(pages.begin(), pages.end(), pos.page) == pages.end() ||
            !std::isfinite(pos.x) || !std::isfinite(pos.y)) continue;
        const auto left = view->document_to_window_pos_in_pixels_uncentered({pos.page, 0, pos.y});
        const auto right = view->document_to_window_pos_in_pixels_uncentered({pos.page, doc->get_page_width(pos.page), pos.y});
        if (left.x >= view->get_view_width() || right.x <= 0) continue;
        const auto point = view->document_to_window_pos_in_pixels_uncentered(pos);
        if (point.y < 0 || point.y >= view->get_view_height()) continue;
        labels.push_back({it.key(), pos});
    }
    std::stable_sort(labels.begin(), labels.end(), [](const LatexLabel& a, const LatexLabel& b) {
        return std::tie(a.position.page, a.position.y, a.position.x) <
               std::tie(b.position.page, b.position.y, b.position.x);
    });
    return labels;
}

QString selected_latex_source(const QString& opened, const std::vector<DocumentRect>& lines,
                              const QString& selected, QString& error) {
    error = "No SyncTeX data. Compile with -synctex=1.";
#ifndef SIOYEK_ANDROID
    const auto pdf = latex_pdf_path(opened);
    const auto path = pdf.toUtf8();
    std::unique_ptr<std::remove_pointer_t<synctex_scanner_p>, decltype(&synctex_scanner_free)>
        scanner(synctex_scanner_new_with_output_file(path.constData(), nullptr, 1), synctex_scanner_free);
    if (!scanner) return {};
    QString source;
    int first = INT_MAX, last = -1;
    error = "No matching LaTeX source for this selection";
    for (const auto& line : lines) {
        auto point = line.rect.center();
        if (synctex_edit_query(scanner.get(), line.page + 1, point.x, point.y) <= 0) return {};
        bool found = false;
        while (auto node = synctex_scanner_next_result(scanner.get())) {
            const auto name = synctex_scanner_get_name(scanner.get(), synctex_node_tag(node));
            const int index = synctex_node_line(node) - 1;
            if (!name || index < 0) continue;
            const auto filename = resolve_synctex_source(pdf, QString::fromUtf8(name));
            if (!filename.endsWith(".tex", Qt::CaseInsensitive)) continue;
            if (!source.isEmpty() && filename != source) {
                error = "Selection spans multiple LaTeX files";
                return {};
            }
            source = filename;
            first = std::min(first, index);
            last = std::max(last, index);
            found = true;
            break;
        }
        if (!found) return {};
    }
    QFile file(source);
    if (source.isEmpty() || !file.open(QIODevice::ReadOnly | QIODevice::Text)) return {};
    const auto rows = QString::fromUtf8(file.readAll()).split('\n');
    if (last >= rows.size()) return {};

    // TeX often maps a whole display to the closing delimiter. Include
    // the balanced display, even if SyncTeX only returned that last line.
    static const QRegularExpression delimiter(
        R"(\\(begin|end)\{((?:equation|alignat|align|flalign|gather|multline|displaymath|eqnarray)\*?)\}|\\(\[|\])|(?<!\\)\$\$)");
    QString opening;
    int begin = -1;
    static const QRegularExpression comment_start(R"((?<!\\)%)");
    for (int i = 0; i < rows.size(); ++i) {
        auto row = rows[i];
        const auto comment = row.indexOf(comment_start);
        if (comment >= 0) row.truncate(comment);
        auto matches = delimiter.globalMatch(row);
        while (matches.hasNext()) {
            auto m = matches.next();
            const auto kind = !m.captured(2).isEmpty() ? m.captured(2) :
                m.captured(3).isEmpty() ? QString("$$") : QString("bracket");
            if (m.captured(1) == "begin" || m.captured(3) == "[" || (kind == "$$" && begin < 0)) {
                opening = kind;
                begin = i;
            } else if (begin >= 0 && opening == kind) {
                if (begin <= first && last <= i) return rows.mid(begin, i - begin + 1).join('\n').trimmed();
                begin = -1;
            }
        }
        if (i >= last && begin < 0) break;
    }
    // SyncTeX usually has line precision. Narrow verbatim prose when safe.
    const auto mapped = rows.mid(first, last - first + 1).join('\n').trimmed();
    const auto literal = selected.trimmed();
    if (!literal.isEmpty() && mapped.contains(literal) && !mapped.contains('$') && !mapped.contains('\\'))
        return literal;
    return mapped;
#else
    return {};
#endif
}
