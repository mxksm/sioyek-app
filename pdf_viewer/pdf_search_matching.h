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

// Search and preview share the same choices, including the actual typo match.
struct PdfTextMatch {
    QStringList terms;
    int score = 0;
};

class PdfFuzzyQuery {
    const QRegularExpression separator{R"([^\p{L}\p{N}]+)"};
    QStringList words;
    QRegularExpression phrase;
public:
    explicit PdfFuzzyQuery(const QString& query)
        : words(query.toCaseFolded().split(separator, Qt::SkipEmptyParts)),
          phrase(R"((?<![\p{L}\p{N}]))" + words.join(separator.pattern()) + R"((?![\p{L}\p{N}]))",
                 QRegularExpression::CaseInsensitiveOption) {}

    PdfTextMatch match(const QString& text) const {
        if (words.isEmpty()) return {};
        QStringList terms;
        QString missing;
        for (const auto& word : words) {
            if (text.contains(word, Qt::CaseInsensitive)) {
                if (!terms.contains(word)) terms.append(word);
            } else {
                // One typo per query. Reject weak pages before tokenizing them.
                if (word.size() < 4 || !missing.isEmpty()) return {};
                missing = word;
            }
        }
        if (missing.isEmpty()) {
            const auto hit = phrase.match(text);
            if (hit.hasMatch()) {
                // Highlight the phrase itself instead of unrelated occurrences
                // of its individual words. MuPDF handles wrapped whitespace.
                return {{normalized_pdf_phrase(hit.captured())}, 3};
            }
            return {terms, 2};
        }
        const auto needle = missing.toStdWString();
        for (const auto& candidate : text.toCaseFolded().split(separator, Qt::SkipEmptyParts)) {
            if (std::abs(candidate.size() - missing.size()) > 1 || terms.contains(candidate)) continue;
            if (rapidfuzz::osa_distance(needle, candidate.toStdWString(), 1) <= 1) {
                terms.append(candidate);
                return {terms, 1};
            }
        }
        return {};
    }
};
