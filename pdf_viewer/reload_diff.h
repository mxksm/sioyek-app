#pragma once
#include "main_widget.h"
#include "document_view.h"
#include "document.h"
#include "mupdf_locks.h"
#include "rapidfuzz_amalgamated.hpp"
#include <algorithm>
#include <QFileInfo>
#include <QDir>
#include <QDateTime>
#include <QThreadPool>
#include <QPointer>
#include <QApplication>
#include <QTimer>
#include <memory>
#include <vector>

extern bool SHOW_RELOAD_CHANGES;

// Compare the reading sequence across page breaks. Geometry belongs only to
// the new revision and is used to place the bars after matching is complete.
class ReloadDiff {
    struct Line {
        int page;
        float x, top, bottom;
    };
    struct Sample {
        std::vector<uint32_t> content;
        std::vector<Line> locations;
        unsigned revision;
        int first, last;

        void append(uint32_t value, Line line) {
            content.push_back(value);
            locations.push_back(line);
        }
    };
    QTimer* timer_ = nullptr;
    std::shared_ptr<const Sample> previous_;
    QString path_;
    unsigned revision_ = 0;
    unsigned request_ = 0;
    std::vector<int> pages_;

    static void read_page(fz_context* ctx, Sample& result, int page, fz_stext_page* text) {
        const auto box = text->mediabox;
        const float x = (box.x1 - box.x0) * 0.025f;
        auto location = [&](fz_rect rect) {
            return Line{page, x, rect.y0 - box.y0, rect.y1 - box.y0};
        };
        for (auto block = text->first_block; block; block = block->next) {
            if (block->type == FZ_STEXT_BLOCK_IMAGE) {
                // Keep embedded figures comparable without rendering the page.
                auto data = fz_compressed_image_buffer(ctx, block->u.i.image);
                if (data && data->buffer) {
                    unsigned char* bytes = nullptr;
                    const auto size = fz_buffer_storage(ctx, data->buffer, &bytes);
                    result.append(0x80000000u | uint32_t(qHashBits(bytes, size)), location(block->bbox));
                }
            }
            if (block->type != FZ_STEXT_BLOCK_TEXT) continue;
            for (auto line = block->u.t.first_line; line; line = line->next) {
                const auto pos = location(line->bbox);
                // A fixed page number would interrupt a paragraph or table
                // moving past the footer and look like a second edit.
                if ((!block->prev && !line->prev) || (!block->next && !line->next)) {
                    QString label;
                    for (auto c = line->first_char; c && label.size() < 12; c = c->next)
                        label += QChar(c->c);
                    if (label.trimmed() == QString::number(page + 1)) continue;
                }
                for (auto c = line->first_char; c; c = c->next) {
                    if (QChar::isSpace(c->c) || c->c == 0xad) continue;
                    if (!c->next && (c->c == '-' || c->c == 0x2010)) continue;
                    result.append(c->c, pos);
                }
            }
        }
    }

    static std::shared_ptr<Sample> sample(const QString& path, int first, int last, unsigned revision) {
        auto result = std::make_shared<Sample>();
        result->revision = revision;
        result->first = first;
        result->last = last;
        auto ctx = fz_new_context(nullptr, shared_mupdf_locks(), 16 << 20);
        if (!ctx) return {};
        fz_document* doc = nullptr;
        fz_stext_page* text = nullptr;
        fz_var(doc); fz_var(text);
        const auto filename = path.toUtf8();
        fz_stext_options options{};
        options.flags = FZ_STEXT_PRESERVE_IMAGES;
        fz_try(ctx) {
            fz_register_document_handlers(ctx);
            doc = fz_open_document(ctx, filename.constData());
            const int count = fz_count_pages(ctx, doc);
            for (int page = first; page <= last && page < count; ++page) {
                text = fz_new_stext_page_from_page_number(ctx, doc, page, &options);
                read_page(ctx, *result, page, text);
                fz_drop_stext_page(ctx, text);
                text = nullptr;
            }
        } fz_always(ctx) {
            fz_drop_stext_page(ctx, text);
            fz_drop_document(ctx, doc);
        } fz_catch(ctx) { result.reset(); }
        fz_drop_context(ctx);
        return result;
    }

    static std::vector<DocumentRect> compare(const Sample& before, const Sample& after, const std::vector<int>& pages) {
        if (before.first != after.first || before.last != after.last || after.content.empty()) return {};
        const auto& old = before.content;
        const auto& now = after.content;
        // Bound the bit matrix for unusually dense PDFs. A single edit only
        // needs the part between the unchanged prefix and suffix.
        size_t prefix = 0, suffix = 0;
        const auto common = std::min(old.size(), now.size());
        while (prefix < common && old[prefix] == now[prefix]) ++prefix;
        while (suffix < common - prefix && old[old.size()-1-suffix] == now[now.size()-1-suffix]) ++suffix;
        const auto removed = old.size() - prefix - suffix;
        const auto added = now.size() - prefix - suffix;
        if (removed * added > 96000000) return {};

        std::vector<Line> changed;
        auto mark = [&](size_t index) {
            const auto& line = after.locations[std::min(index, now.size()-1)];
            if (!std::binary_search(pages.begin(), pages.end(), line.page)) return;
            if (!changed.empty() && changed.back().page == line.page && changed.back().top == line.top &&
                changed.back().bottom == line.bottom) return;
            changed.push_back(line);
        };
        if (!added && removed) {
            mark(prefix); // A deletion leaves just the line where the text rejoins.
        } else if (added) {
            const auto edits = rapidfuzz::lcs_seq_editops(old.begin()+prefix, old.end()-suffix,
                                                          now.begin()+prefix, now.end()-suffix);
            for (const auto& edit : edits) mark(prefix + edit.dest_pos);
        }

        std::sort(changed.begin(), changed.end(), [](const Line& a, const Line& b) {
            return a.page == b.page ? a.top < b.top : a.page < b.page;
        });
        std::vector<DocumentRect> bars;
        for (const auto& line : changed) {
            if (!bars.empty() && bars.back().page == line.page && line.top <= bars.back().rect.y1 + 2) {
                bars.back().rect.y1 = std::max(bars.back().rect.y1, line.bottom);
            } else {
                bars.emplace_back(fz_rect{line.x, line.top, line.x+2, line.bottom}, line.page);
            }
        }
        return bars;
    }
public:
    void capture(MainWidget* pane, unsigned revision) {
        auto doc = pane->doc();
        if (!doc || pane->is_rotated() || !doc->num_pages()) return;
        auto view = pane->dv();
        const auto path = QString::fromStdWString(doc->get_path());
        std::vector<int> pages;
        view->get_visible_pages(view->get_view_height(), pages);
        if (pages.empty()) return;
        if (pages.size() > 6) pages = {view->get_center_page_number()};
        if (path == path_ && revision == revision_ && pages == pages_) return;
        if (doc->get_milies_since_last_document_update_time() > doc->get_milies_since_last_edit_time()) return;
        const QFileInfo file(path);
        const auto base = file.absoluteDir().filePath(file.completeBaseName());
        const auto modified = file.lastModified().toMSecsSinceEpoch();
        if (path != path_) previous_.reset();
        path_ = path; pages_ = pages; revision_ = revision;
        const auto request = ++request_;
        if (!QFileInfo::exists(base+".synctex.gz") && !QFileInfo::exists(base+".synctex") &&
            !QFileInfo::exists(base+".tex") && !QFileInfo::exists(base+".typ") &&
            !QFileInfo::exists(base+".fls")) return;
        // Include a page on either side so reflow across the edge of the
        // viewport is matched to its original source outside the viewport.
        const auto before = previous_;
        const int first = std::max(0, pages.front()-1);
        const int last = pages.back()+1;
        QPointer<MainWidget> owner(pane);
        QThreadPool::globalInstance()->start([=,this] {
            auto after = sample(path, first, last, revision);
            std::vector<DocumentRect> marks;
            if (before && after && before->revision != revision)
                marks = compare(*before, *after, pages);
            if (!qApp || QCoreApplication::closingDown()) return;
            QMetaObject::invokeMethod(qApp, [=,this] {
                if (!owner || owner->dv() != view || owner->doc() != doc || owner->reading_anchor_generation_ != revision ||
                    request != request_ || !SHOW_RELOAD_CHANGES || QFileInfo(path).lastModified().toMSecsSinceEpoch() != modified) return;
                previous_ = after;
                if (marks.empty()) return;
                view->reload_bars = marks;
                if (!timer_) {
                    timer_ = new QTimer(owner);
                    timer_->setSingleShot(true);
                    QObject::connect(timer_, &QTimer::timeout, owner, [owner,view] {
                        view->reload_bars.clear();
                        owner->invalidate_render();
                    });
                }
                timer_->start(4000);
                owner->invalidate_render();
            }, Qt::QueuedConnection);
        });
    }
};
