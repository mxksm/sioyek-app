#pragma once

#include "coordinates.h"
#include <QString>
#include <vector>

struct LatexLabel {
    QString key;
    DocumentPos position;
};

std::vector<LatexLabel> visible_latex_labels(DocumentView* view);
QString latex_pdf_path(const QString& path);
QString resolve_synctex_source(const QString& pdf, const QString& source);
QString latex_main_source(const QString& pdf);

// Map rendered selection lines to a contiguous range in one source file.
QString selected_latex_source(const QString& pdf, const std::vector<DocumentRect>& lines,
                              const QString& selected, QString& error);
