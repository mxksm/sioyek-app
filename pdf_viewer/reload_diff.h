#pragma once
#include "main_widget.h"
#include "document_view.h"
#include "document.h"
#include "mupdf_locks.h"
#include <algorithm>
#include <QFileInfo>
#include <QDir>
#include <QDateTime>
#include <QThreadPool>
#include <QPointer>
#include <QApplication>
#include <QImage>
#include <map>
#include <cstring>
#include <QTimer>
#include <vector>

// Low-resolution page samples are independent of display scale, zoom, and
// theme. Only compare pages visible in both revisions, never scroll the view.
class ReloadDiff {
    using Samples = std::map<int, QImage>;
    QTimer* timer_ = nullptr;
    Samples previous_;
    QString path_;
    qint64 modified_ = -1;
    unsigned revision_ = 0;
    unsigned request_ = 0;
    std::vector<int> pages_;

    static Samples sample(const QString& path, const std::vector<int>& pages) {
        Samples result;
        auto ctx = fz_new_context(nullptr, shared_mupdf_locks(), 16 << 20);
        if (!ctx) return result;
        fz_document* doc = nullptr;
        fz_pixmap* pix = nullptr;
        fz_page* loaded = nullptr;
        fz_var(loaded); fz_var(doc); fz_var(pix);
        const auto filename = path.toUtf8();
        fz_try(ctx) {
            fz_register_document_handlers(ctx);
            doc = fz_open_document(ctx, filename.constData());
            const int count = fz_count_pages(ctx, doc);
            for (int page : pages) {
                if (page < 0 || page >= count) continue;
                loaded = fz_load_page(ctx, doc, page);
                const auto box = fz_bound_page(ctx, loaded);
                const auto scale = std::min(1.f, 1024.f / std::max(box.x1-box.x0, box.y1-box.y0));
                pix = fz_new_pixmap_from_page(ctx, loaded, fz_scale(scale, scale), fz_device_rgb(ctx), 0);
                result[page] = QImage(pix->samples, pix->w, pix->h, pix->stride, QImage::Format_RGB888).copy();
                fz_drop_pixmap(ctx,pix); pix = nullptr;
                fz_drop_page(ctx,loaded); loaded = nullptr;
            }
        } fz_always(ctx) {
            fz_drop_pixmap(ctx,pix);
            fz_drop_page(ctx,loaded);
            fz_drop_document(ctx,doc);
        } fz_catch(ctx) { result.clear(); }
        fz_drop_context(ctx);
        return result;
    }

    static std::vector<DocumentRect> compare(Document* doc, const Samples& before, const Samples& after) {
        std::vector<DocumentRect> bars;
        for (const auto& [page,image] : after) {
            auto old = before.find(page);
            if (old == before.end() || image.isNull() || old->second.size() != image.size() || page >= doc->num_pages()) continue;
            const float sy = doc->get_page_height(page) / image.height();
            const float x = doc->get_page_width(page) * 0.025f;
            int start = -1, last = -1;
            for (int y = 0; y <= image.height(); ++y) {
                if (y < image.height() && std::memcmp(image.constScanLine(y), old->second.constScanLine(y), image.width()*3)) {
                    if (start < 0) start = y;
                    last = y;
                } else if (start >= 0 && (y == image.height() || (y-last)*sy > 5)) {
                    bars.emplace_back(fz_rect{x, start*sy, x+2, (last+1)*sy}, page);
                    start = -1;
                }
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
        if (pages.size() > 6) pages = {view->get_center_page_number()};
        if (path == path_ && revision == revision_ && pages == pages_) return;
        if (doc->get_milies_since_last_document_update_time() > doc->get_milies_since_last_edit_time()) return;
        const QFileInfo file(path);
        const auto base = file.absoluteDir().filePath(file.completeBaseName());
        const auto modified = file.lastModified().toMSecsSinceEpoch();
        const bool compare_pages = path == path_ && revision != revision_ && modified_ != -1;
        if (path != path_) { previous_.clear(); modified_ = -1; }
        path_ = path; pages_ = pages; revision_ = revision;
        const auto request = ++request_;
        if (!QFileInfo::exists(base+".synctex.gz") && !QFileInfo::exists(base+".synctex") &&
            !QFileInfo::exists(base+".tex") && !QFileInfo::exists(base+".typ") &&
            !QFileInfo::exists(base+".fls")) return;
        QPointer<MainWidget> owner(pane);
        QThreadPool::globalInstance()->start([=,this] {
            auto images = sample(path, pages);
            if (!qApp || QCoreApplication::closingDown()) return;
            QMetaObject::invokeMethod(qApp, [=,this] {
                if (!owner || owner->dv() != view || owner->doc() != doc || owner->reading_anchor_generation_ != revision ||
                    request != request_ || QFileInfo(path).lastModified().toMSecsSinceEpoch() != modified) return;
                if (compare_pages && !images.empty()) {
                    auto marks = compare(doc, previous_, images);
                    if (!marks.empty()) {
                        view->reload_bars = std::move(marks);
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
                    }
                }
                if (!images.empty()) { previous_ = images; modified_ = modified; }
            }, Qt::QueuedConnection);
        });
    }
};
