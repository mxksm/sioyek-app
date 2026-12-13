#pragma once

#include "coordinates.h"
#include <QString>
#include <vector>

struct LatexLabel {
    QString key;
    DocumentPos position;
};

std::vector<LatexLabel> visible_latex_labels(DocumentView* view);
QString resolve_synctex_source(const QString& pdf, const QString& source);
QString latex_main_source(const QString& pdf);
