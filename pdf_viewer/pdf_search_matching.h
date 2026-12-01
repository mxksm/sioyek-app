#pragma once
#include <QStringList>
#include <QRegularExpression>
#include "rapidfuzz_amalgamated.hpp"

inline QString normalized_pdf_phrase(const QString& text) {
    QString result;
    result.reserve(text.size());
    bool space = false;
    for (QChar c : text) {
        if (c.isSpace()) {
            if (!space) result += ' ';
            space = true;
        } else {
            result += c;
            space = false;
        }
    }
    return result == " " ? QString() : result;
}

// Require every query word on the page, in any order. Return the actual
// matched text so preview highlighting uses the same matches as filtering.
inline QStringList fuzzy_pdf_terms(const QString& text, const QString& query) {
    static const QRegularExpression separator("[^\\p{L}\\p{N}]+");
    const auto words = query.toCaseFolded().split(separator, Qt::SkipEmptyParts);
    if (words.isEmpty()) return {};
    QStringList candidates, matched;
    for (const auto& word : words) {
        if (text.contains(word, Qt::CaseInsensitive)) {
            if (!matched.contains(word)) matched.append(word);
            continue;
        }
        if (word.size() < 4) return {};
        if (candidates.isEmpty()) {
            candidates = text.toCaseFolded().split(separator, Qt::SkipEmptyParts);
            candidates.removeDuplicates();
        }
        QStringList alternatives;
        const auto needle = word.toStdWString();
        for (const auto& candidate : candidates) {
            if (rapidfuzz::fuzz::ratio(needle, candidate.toStdWString(), 75.0) >= 75.0)
                alternatives.append(candidate);
        }
        if (alternatives.isEmpty()) return {};
        for (const auto& term : alternatives) if (!matched.contains(term)) matched.append(term);
    }
    return matched;
}
