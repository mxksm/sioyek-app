#include <QOpenGLFunctions>
#include <iterator>
#include "pdf_renderer.h"
#include <limits>
#include <cmath>
#include "utils.h"
#include <qdatetime.h>

extern bool LINEAR_TEXTURE_FILTERING;
extern int NUM_V_SLICES;
extern int NUM_H_SLICES;
extern bool TOUCH_MODE;
//extern bool AUTO_EMBED_ANNOTATIONS;
extern bool CASE_SENSITIVE_SEARCH;
extern bool SMARTCASE_SEARCH;
extern float GAMMA;
extern float DARK_MODE_CONTRAST;
extern float CUSTOM_BACKGROUND_COLOR[3];
extern float CUSTOM_TEXT_COLOR[3];
extern float CUSTOM_COLOR_CONTRAST;
extern int MAX_PENDING_REQUESTS;
extern unsigned int CACHE_INVALID_MILIES;
extern int RENDER_CACHE_SIZE_MB;

PdfRenderer::PdfRenderer(int num_threads, bool* should_quit_pointer, fz_context* context_to_clone) : context_to_clone(context_to_clone),
pixmaps_to_drop(num_threads),
thread_busy_status(num_threads),
pixmap_drop_mutex(num_threads),
pixmap_cleanup_pending(num_threads),
thread_contexts(num_threads + 1),
thread_rendering_mutex(num_threads),
should_quit_pointer(should_quit_pointer),
num_threads(num_threads)
{

    // this interval must be less than cache invalidation time
    garbage_collect_timer.setInterval(1000);
    garbage_collect_timer.start();

    for (int i = 0; i < num_threads; i++) {
        thread_busy_status[i] = false;
        pixmap_cleanup_pending[i] = false;
    }
    QObject::connect(&garbage_collect_timer, &QTimer::timeout, [&]() {
        delete_old_pages();
        });
}

fz_context* PdfRenderer::init_context() {
    return fz_clone_context(context_to_clone);
}


void PdfRenderer::start_threads() {

    for (int i = 0; i < num_threads; i++) {
        worker_threads.push_back(std::thread([&, i]() {
            run(i);
            }));
    }
    search_thread = std::thread([&]() {
        run_search(num_threads);
        });
}

void PdfRenderer::join_threads()
{
    {
        std::lock_guard<std::mutex> lock(pending_requests_mutex);
        render_stopping = true;
    }
    render_requests_ready.notify_all();
    {
        std::lock_guard<std::mutex> lock(search_request_mutex);
        search_stopping = true;
    }
    search_requests_ready.notify_all();
    for (auto& worker : worker_threads) {
        worker.join();
    }
    search_thread.join();
}


void PdfRenderer::add_request(std::wstring document_path, int page, bool should_render_annotations, float zoom_level, float display_scale, int index, int num_h_slices, int num_v_slices, bool prefetch) {
    //fz_document* doc = get_document_with_path(document_path);
    if (document_path.size() > 0) {
        RenderRequest req;
        req.prefetch = prefetch;
        req.generation = document_generation.load();
        req.path = document_path;
        req.page = page;
        req.zoom_level = zoom_level;
        req.slice_index = index;
        req.num_h_slices = num_h_slices;
        req.num_v_slices = num_v_slices;
        req.display_scale = display_scale;
        req.should_render_annotations = should_render_annotations;

        // Preloading needs no GL upload, and must not duplicate a ready/in-flight image.
        {
            std::lock_guard<std::mutex> lock(cached_response_mutex);
            for (const auto& response : cached_responses)
                if (!response.invalid && response.request == req) return;
        }
        pending_requests_mutex.lock();
        // Discard obsolete speculative zooms, but preserve visible requests from
        // other panes that may show this same page at a different zoom.
        for (int i = pending_render_requests.size() - 1; i >= 0; i--) {
            if (pending_render_requests[i].path == req.path && pending_render_requests[i].page == req.page &&
                !prefetch && pending_render_requests[i].prefetch && (pending_render_requests[i].zoom_level != zoom_level)) {
                pending_render_requests.erase(pending_render_requests.begin() + i);
            }
        }
        bool should_add = true;
        for (size_t i = 0; i < pending_render_requests.size(); i++) {
            if (pending_render_requests[i] == req) {
                // A page that just became visible jumps ahead of background work.
                if (!prefetch) {
                    pending_render_requests.erase(pending_render_requests.begin() + i);
                    pending_render_requests.push_back(req);
                }
                should_add = false;
                break;
            }
        }
        if (should_add) {
            pending_render_requests.push_back(req);
        }
        if (pending_render_requests.size() > (size_t) MAX_PENDING_REQUESTS) {
            auto oldest_background = std::find_if(pending_render_requests.begin(), pending_render_requests.end(),
                [](const RenderRequest& queued) { return queued.prefetch; });
            pending_render_requests.erase(oldest_background == pending_render_requests.end() ?
                pending_render_requests.begin() : oldest_background);
        }
        pending_requests_mutex.unlock();
        if (should_add) render_requests_ready.notify_one();
    }
    else {
        std::wcout << "Error: could not find documnet" << std::endl;
    }
}
void PdfRenderer::add_request(std::wstring document_path,
    int page,
    std::wstring term,
    bool is_regex,
    std::vector<SearchResult>* out,
    float* percent_done,
    bool* is_searching,
    std::mutex* mut,
    std::optional<std::pair<int, int>> range,
    std::shared_ptr<std::atomic<bool>> cancelled, std::optional<SearchScope> scope) {

    //fz_document* doc = get_document_with_path(document_path);
    if (document_path.size() > 0) {

        SearchRequest req;
        req.cancelled = cancelled ? cancelled : std::make_shared<std::atomic<bool>>(false);
        req.path = document_path;
        req.start_page = page;
        req.search_term = term;
        req.search_results_mutex = mut;
        req.search_results = out;
        req.percent_done = percent_done;
        req.is_searching = is_searching;
        req.range = range;
        req.is_regex = is_regex;
        req.scope = std::move(scope);

        search_request_mutex.lock();
        pending_search_request = req;
        search_request_mutex.unlock();
        search_requests_ready.notify_one();
    }
    else {
        std::wcout << "Error: could not find document" << std::endl;
    }
}

//should only be called from the main thread

GLuint PdfRenderer::find_rendered_page(std::wstring path, int page, bool should_render_annotations, int index, int num_h_slices, int num_v_slices, float zoom_level, float display_scale, int* page_width, int* page_height, bool preview, QWidget* owner) {
    //fz_document* doc = get_document_with_path(path);
    if (path.size() > 0) {
        RenderRequest req;
        req.path = path;
        req.page = page;
        req.zoom_level = zoom_level;
        req.slice_index = index;
        req.num_h_slices = num_h_slices;
        req.num_v_slices = num_v_slices;
        req.display_scale = display_scale;
        req.should_render_annotations = should_render_annotations;
        cached_response_mutex.lock();
        req.generation = document_generation.load();
        GLuint result = 0;
        GLuint previous = 0;
        const auto frame = visible_textures.find(owner);
        for (auto& cached_resp : cached_responses) {
            if (cached_resp.pending) continue;
            // Only bridge a reload with a texture this pane actually displayed.
            // Match every render parameter except the document generation.
            if (cached_resp.invalid && cached_resp.texture && frame != visible_textures.end() &&
                frame->second.previous.count(cached_resp.texture)) {
                auto old = req;
                old.generation = cached_resp.request.generation;
                if (old == cached_resp.request) {
                    previous = cached_resp.texture;
                    if (page_width) *page_width = cached_resp.width;
                    if (page_height) *page_height = cached_resp.height;
                }
            }

            if ((cached_resp.request == req) && (cached_resp.invalid == false)) {
                cached_resp.last_access_time = QDateTime::currentMSecsSinceEpoch();

                if (page_width) *page_width = cached_resp.width;
                if (page_height) *page_height = cached_resp.height;

                // We can only use OpenGL in the main thread, so we can not upload the rendered
                // pixmap into a texture in the worker thread, so whenever we get a rendered page
                // in the main thread, we initialize its OpenGL texture if it is not initialized already
                if (cached_resp.texture != 0) {
                    result = cached_resp.texture;
                }
                else {
                    QOpenGLContext::currentContext()->functions()->glGenTextures(1, &result);
                    QOpenGLContext::currentContext()->functions()->glBindTexture(GL_TEXTURE_2D, result);

                    if (LINEAR_TEXTURE_FILTERING) {
                        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                    }
                    else {
                        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
                        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
                    }

#ifdef GL_CLAMP
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP);
#else
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
#endif


                    // OpenGL usually expects powers of two textures and since our pixmaps dimensions are
                    // often not powers of two, we set the unpack alignment to 1 (no alignment) 

                    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
                    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, cached_resp.pixmap->w, cached_resp.pixmap->h, 0, GL_RGB, GL_UNSIGNED_BYTE, cached_resp.pixmap->samples);
                    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);

                    // don't need the pixmap anymore
                    pixmap_drop_mutex[cached_resp.thread].lock();
                    pixmaps_to_drop[cached_resp.thread].push_back(cached_resp.pixmap);
                    pixmap_cleanup_pending[cached_resp.thread] = true;
                    cached_resp.pixmap = nullptr;
                    cached_resp.texture = result;
                    pixmap_drop_mutex[cached_resp.thread].unlock();

                }
                break;
            }
        }
        cached_response_mutex.unlock();
        wake_for_pixmap_cleanup();
        if (!result && previous) {
            // The old frame is display-only. Always queue the new revision.
            add_request(path, page, should_render_annotations, zoom_level, display_scale, index, num_h_slices, num_v_slices);
            result = previous;
        }
        if (result == 0) {
            auto fallback = try_closest_rendered_page(
                path,
                page,
                should_render_annotations,
                index,
                num_h_slices,
                num_v_slices,
                zoom_level,
                display_scale,
                page_width,
                page_height
            );
            // Keep newly exposed pages visible, but avoid rasterizing every pinch increment.
            if ((!preview || !fallback) && !(TOUCH_MODE && no_rerender))
                add_request(path, page, should_render_annotations, zoom_level, display_scale, index, num_h_slices, num_v_slices);
            return fallback;
        }
        // Refresh filtering on existing textures too (including a texture
        // previously used as a scaled fallback). Native-size pages stay crisp.
        QOpenGLContext::currentContext()->functions()->glBindTexture(GL_TEXTURE_2D, result);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, LINEAR_TEXTURE_FILTERING ? GL_LINEAR : GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, LINEAR_TEXTURE_FILTERING ? GL_LINEAR : GL_NEAREST);
        return result;
    }
    return 0;
}

GLuint PdfRenderer::try_closest_rendered_page(std::wstring doc_path, int page, bool should_render_annotations, int index, int num_h_slices, int num_v_slices, float zoom_level, float display_scale, int* page_width, int* page_height) {
    /*
    If the requested page is not available, we try to find the rendered page with the closest
    possible zoom level to our request and return that instead
    */
    cached_response_mutex.lock();

    float min_diff = std::numeric_limits<float>::infinity();
    float best_zoom = 0;
    GLuint best_texture = 0;

    for (const auto& cached_resp : cached_responses) {
        if (cached_resp.pending || cached_resp.invalid) continue;
        if ((cached_resp.request.slice_index == index) &&
            (cached_resp.request.num_h_slices == num_h_slices) &&
            (cached_resp.request.num_v_slices == num_v_slices) &&
            (cached_resp.request.path == doc_path) &&
            (cached_resp.request.display_scale == display_scale) &&
            (cached_resp.request.should_render_annotations == should_render_annotations) &&
            (cached_resp.request.page == page) &&
            (cached_resp.texture != 0)) {
            if (cached_resp.request.zoom_level <= 0 || zoom_level <= 0) continue;
            // Compare scale factors, not signed differences (which selected the
            // smallest image). Prefer downsampling when two scales are equally close.
            const float ratio = cached_resp.request.zoom_level / zoom_level;
            const float diff = std::max(ratio, 1.0f / ratio);
            if (diff < min_diff - 1e-6f ||
                (std::abs(diff - min_diff) <= 1e-6f && cached_resp.request.zoom_level > best_zoom)) {
                min_diff = diff;
                best_zoom = cached_resp.request.zoom_level;
                best_texture = cached_resp.texture;
                if (page_width) *page_width = static_cast<int>(cached_resp.width * zoom_level / cached_resp.request.zoom_level);
                if (page_height) *page_height = static_cast<int>(cached_resp.height * zoom_level / cached_resp.request.zoom_level);
            }
        }
    }
    cached_response_mutex.unlock();
    if (best_texture) {
        // This image is only temporary while the exact-size render completes.
        QOpenGLContext::currentContext()->functions()->glBindTexture(GL_TEXTURE_2D, best_texture);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    }
    return best_texture;
}

void PdfRenderer::begin_frame(QWidget* owner) {
    auto& frame = visible_textures[owner];
    frame.previous.clear();
    if (frame.owner == owner) frame.previous.swap(frame.textures);
    else frame.textures.clear();
    frame.owner = owner;
}
void PdfRenderer::protect_texture(QWidget* owner, GLuint texture) {
    if (texture) visible_textures[owner].textures.insert(texture);
}

void PdfRenderer::delete_old_pages(bool force_all, bool invalidate_all) {
    /*
    Deletes old cached pages. This function should only be called from the main thread.
    OpenGL textures are released immediately but pixmaps should be freed from the thread
    that created them, so we add old pixmaps to pixmaps_to_delete and delete them later from the worker thread
    */

    if (no_rerender && !force_all && !invalidate_all) {
        // don't release while resizing, can cause a blank screen
        return;
    }

    cached_response_mutex.lock();
    if (force_all || invalidate_all) {
        // Requests already in flight must never populate the new document's cache.
        ++document_generation;
    }
    std::vector<int> indices_to_delete;
    unsigned int now = QDateTime::currentMSecsSinceEpoch();
    std::set<GLuint> protected_textures;
    for (auto it=visible_textures.begin();it!=visible_textures.end();) {
        if (!it->second.owner || !it->second.owner->isVisible()) it=visible_textures.erase(it);
        else {
            protected_textures.insert(it->second.textures.begin(),it->second.textures.end());
            ++it;
        }
    }
    const size_t count_limit=size_t(std::max(0,num_cached_pages))*std::max(1,NUM_V_SLICES)*std::max(1,NUM_H_SLICES);
    const uint64_t byte_limit=uint64_t(std::max(1,RENDER_CACHE_SIZE_MB))*1024*1024;
    auto response_bytes=[](const RenderResponse& response) -> uint64_t {
        // RGB textures commonly occupy four bytes/pixel in the graphics driver.
        return uint64_t(std::max(0,response.width))*std::max(0,response.height)*4;
    };
    uint64_t bytes=0;
    std::vector<int> oldest_first;
    for (int i=0;i<int(cached_responses.size());++i) {
        bytes+=response_bytes(cached_responses[i]);oldest_first.push_back(i);
        if (invalidate_all) cached_responses[i].invalid=true;
    }
    std::stable_sort(oldest_first.begin(),oldest_first.end(),[&](int a,int b) {
        return (now-cached_responses[a].last_access_time)>(now-cached_responses[b].last_access_time);
    });
    size_t remaining=cached_responses.size();
    for (int index : oldest_first) {
        const auto& response=cached_responses[index];
        if (!force_all) {
            if (remaining<=count_limit && bytes<=byte_limit) break;
            if (response.pending || protected_textures.count(response.texture) ||
                (now-response.last_access_time)<=CACHE_INVALID_MILIES) continue;
        }
        indices_to_delete.push_back(index);
        bytes-=response_bytes(response);--remaining;
    }
    // Eviction order and vector erasure order differ, especially for tied timestamps.
    std::sort(indices_to_delete.begin(),indices_to_delete.end());

    // We erase from back to front so that erasing one element does not change
    // the index of other elements
    for (int j = indices_to_delete.size() - 1; j >= 0; j--) {
        int index_to_delete = indices_to_delete[j];
        RenderResponse resp = cached_responses[index_to_delete];

        pixmap_drop_mutex[resp.thread].lock();
        if (resp.texture == 0) {
            if (resp.pixmap) {
                pixmaps_to_drop[resp.thread].push_back(resp.pixmap);
                pixmap_cleanup_pending[resp.thread] = true;
            }
        }
        pixmap_drop_mutex[resp.thread].unlock();

        if (resp.texture != 0) {
            textures_to_delete.push_back(resp.texture);
        }

        cached_responses.erase(cached_responses.begin() + index_to_delete);
    }
    cached_response_mutex.unlock();
    wake_for_pixmap_cleanup();
    delete_old_textures();
}

void PdfRenderer::run_search(int thread_index)
{
    fz_context* mupdf_context = init_context();
    thread_contexts[thread_index] = mupdf_context;

    while (true) {
        {
            std::unique_lock<std::mutex> lock(search_request_mutex);
            search_requests_ready.wait(lock, [&] { return search_stopping || pending_search_request.has_value(); });
            if (search_stopping) break;
            SearchRequest req = std::move(*pending_search_request);
            pending_search_request.reset();
            search_is_busy = true;
            lock.unlock();

            SearchCaseSensitivity search_case_sensitivity = SearchCaseSensitivity::CaseInsensitive;
            if (CASE_SENSITIVE_SEARCH) search_case_sensitivity = SearchCaseSensitivity::CaseSensitive;
            if (SMARTCASE_SEARCH) search_case_sensitivity = SearchCaseSensitivity::SmartCase;

            if (req.cancelled->load()) { search_is_busy = false; continue; }
            search_is_busy = true;
            searching_mutex.lock();
            fz_document* doc = get_document_with_path(thread_index, mupdf_context, req.path);

            int num_pages_in_document = fz_count_pages(mupdf_context, doc);

            int page_begin = 0;
            int page_end = num_pages_in_document - 1;

            if (req.range) {
                page_begin = req.range.value().first - 1;
                page_end = req.range.value().second - 1;
            }
            // make sure page range is valid {
            if (page_begin < 0) page_begin = 0;
            if (page_begin > num_pages_in_document - 1) page_begin = num_pages_in_document - 1;
            if (page_end < 0) page_end = 0;
            if (page_end > num_pages_in_document - 1) page_end = num_pages_in_document - 1;
            //}

            int num_pages = page_end - page_begin + 1;

            req.search_results_mutex->lock();
            if (!req.cancelled->load()) {
                req.search_results->clear();
                *req.is_searching = true;
            }
            req.search_results_mutex->unlock();

            if (req.start_page > page_end || req.start_page < page_begin) {
                req.start_page = page_begin;
            }

            int num_handled_pages = 0;
            int i = req.start_page;
            while (num_handled_pages < num_pages && !req.cancelled->load() && !search_interrupted()) {
                num_handled_pages++;

                fz_stext_page* stext_page = fz_new_stext_page_from_page_number(mupdf_context, doc, i, nullptr);

                std::vector<fz_stext_char*> flat_chars;
                get_flat_chars_from_stext_page(stext_page, flat_chars, false);
                std::wstring page_text;
                std::vector<int> page_begin_indices;
                flat_char_prism2(flat_chars, i, page_text, page_begin_indices);
                req.search_results_mutex->lock();

                std::vector<SearchResult> page_results;
                if (req.is_regex == false) {
                    page_results = search_text_with_index(page_text, page_begin_indices, req.search_term, search_case_sensitivity, 0, 0, 0);
                }
                else {
                    page_results = search_regex_with_index(page_text, page_begin_indices, req.search_term, search_case_sensitivity, 0, 0, 0);
                }

                for (auto& pr : page_results) {
                    pr.page = i;
                }

                if (req.scope) std::erase_if(page_results, [&](const SearchResult& result) { return !req.scope->contains(result); });
                if (!req.cancelled->load())
                    req.search_results->insert(req.search_results->end(), page_results.begin(), page_results.end());
                if (!req.cancelled->load() && num_handled_pages % 16 == 0)
                    *req.percent_done = (float)num_handled_pages / num_pages;
                req.search_results_mutex->unlock();

                if (num_handled_pages % 16 == 0) {
                    //*invalidate_pointer = true;
                    emit search_advance();
                }

                fz_drop_stext_page(mupdf_context, stext_page);


                i++;
                if (i > page_end) {
                    i = page_begin;
                }
            }
            searching_mutex.unlock();
            req.search_results_mutex->lock();
            if (!req.cancelled->load()) *req.is_searching = false;
            //*invalidate_pointer = true;
            //if (on_search_invalidate) {
            //	on_search_invalidate();
            //}
            emit search_advance();
            req.search_results_mutex->unlock();
            search_is_busy = false;
        }
    }
    search_is_busy = false;
}

bool PdfRenderer::search_interrupted() {
    std::lock_guard<std::mutex> lock(search_request_mutex);
    return search_stopping || pending_search_request.has_value();
}

void PdfRenderer::delete_old_textures() {
    if (textures_to_delete.empty()) return;
    auto previous = QOpenGLContext::currentContext();
    auto shared = QOpenGLContext::globalShareContext();
    // All viewer windows share textures. Reuse a compatible current context
    // when painting; otherwise use our offscreen context for timer eviction.
    const bool can_use_current = previous && (!shared || QOpenGLContext::areSharing(previous, shared));
    QSurface* previous_surface = previous ? previous->surface() : nullptr;
    if (!can_use_current) {
        if (!shared) return; // Retain the IDs until a shared context is available.
        if (!cleanup_context) {
            auto context = std::make_unique<QOpenGLContext>();
            context->setFormat(shared->format());
            context->setShareContext(shared);
            if (!context->create()) return;
            auto surface = std::make_unique<QOffscreenSurface>();
            surface->setFormat(context->format());
            surface->create();
            if (!surface->isValid()) return;
            cleanup_context = std::move(context);
            cleanup_surface = std::move(surface);
        }
        if (!cleanup_context->makeCurrent(cleanup_surface.get())) return;
    }
    QOpenGLContext::currentContext()->functions()->glDeleteTextures(static_cast<GLsizei>(textures_to_delete.size()), textures_to_delete.data());
    textures_to_delete.clear();
    if (!can_use_current) {
        cleanup_context->doneCurrent();
        if (previous && previous_surface) previous->makeCurrent(previous_surface);
    }
}

PdfRenderer::~PdfRenderer() {
    // Workers have been joined before destruction, so their contexts can now
    // safely be used here to release the remaining cache and document handles.
    garbage_collect_timer.stop();
    delete_old_pages(true);
    for (int i = 0; i < num_threads; ++i) {
        if (thread_contexts[i]) delete_old_pixmaps(i, thread_contexts[i]);
    }
    for (auto& [key, opened] : opened_documents)
        fz_drop_document(thread_contexts[key.first], opened.document);
    opened_documents.clear();
    for (auto context : thread_contexts) if (context) fz_drop_context(context);
}

fz_document* PdfRenderer::get_document_with_path(int thread_index, fz_context* mupdf_context, std::wstring path) {

    std::pair<int, std::wstring> document_id = std::make_pair(thread_index, path);
    const uint64_t generation = document_generation.load();

    {
        std::lock_guard<std::mutex> lock(opened_documents_mutex);
        auto found = opened_documents.find(document_id);
        if (found != opened_documents.end()) {
            if (found->second.generation == generation) return found->second.document;
            // Only the owning worker closes its handle, between jobs. Another
            // worker (including search) may still be reading the previous file.
            fz_drop_document(mupdf_context, found->second.document);
            opened_documents.erase(found);
        }
    }

    fz_document* ret_val = nullptr;
    fz_try(mupdf_context) {
        //		ret_val = fz_open_document(mupdf_context, utf8_encode(path).c_str());
        ret_val = open_document_with_file_name(mupdf_context, path);

        if (fz_needs_password(mupdf_context, ret_val)) {
            if (document_passwords.find(path) != document_passwords.end()) {
                fz_authenticate_password(mupdf_context, ret_val, document_passwords[path].c_str());
            }
        }

        {

            std::lock_guard<std::mutex> lock(opened_documents_mutex);
            opened_documents[document_id] = {ret_val, generation};
        }
    }
    fz_catch(mupdf_context) {
        std::wcout << "Error: could not open document" << std::endl;
    }

    return ret_val;
}

void PdfRenderer::wake_for_pixmap_cleanup() {
    if (!std::any_of(pixmap_cleanup_pending.begin(), pixmap_cleanup_pending.end(),
        [](const auto& pending) { return pending.load(); })) return;
    // Called only after releasing the cache/drop locks. Synchronize with wait's
    // queue lock so cleanup posted between checking the predicate and sleeping
    // cannot be lost. Notify all: each pixmap belongs to a particular worker.
    std::lock_guard<std::mutex> lock(pending_requests_mutex);
    render_requests_ready.notify_all();
}

void PdfRenderer::delete_old_pixmaps(int thread_index, fz_context* mupdf_context) {
    // this function should only be called from the worker thread
    pixmap_drop_mutex[thread_index].lock();
    for (size_t i = 0; i < pixmaps_to_drop[thread_index].size(); i++) {
        fz_try(mupdf_context) {
            fz_drop_pixmap(mupdf_context, pixmaps_to_drop[thread_index][i]);
        }
        fz_catch(mupdf_context) {
            std::wcout << "Error: could not drop pixmap" << std::endl;
        }
    }
    pixmaps_to_drop[thread_index].clear();
    pixmap_cleanup_pending[thread_index] = false;
    pixmap_drop_mutex[thread_index].unlock();
}
void PdfRenderer::clear_cache() {
    delete_old_pages(false, true);
}

void PdfRenderer::run(int thread_index) {
    fz_context* mupdf_context = init_context();
    thread_contexts[thread_index] = mupdf_context;

    while (true) {
        std::unique_lock<std::mutex> queue_lock(pending_requests_mutex);

        while (pending_render_requests.empty() && !render_stopping) {
            queue_lock.unlock();
            cached_response_mutex.lock();
            for (int i = 0; i < std::ssize(cached_responses); i++) {
                if ((cached_responses[i].thread == thread_index) && (cached_responses[i].texture == 0) && (cached_responses[i].pixmap == nullptr)) {
                    cached_responses[i].invalid = true;
                }
            }
            cached_response_mutex.unlock();
            delete_old_pixmaps(thread_index, mupdf_context);
            thread_busy_status[thread_index] = false;
            queue_lock.lock();
            // Rendering and pixmap disposal both wake the owning worker.
            // Idle workers need no polling timer or repeated cache scans.
            render_requests_ready.wait(queue_lock, [&]() {
                return render_stopping || !pending_render_requests.empty() || pixmap_cleanup_pending[thread_index];
            });
        }
        if (render_stopping) break;
        //cout << "worker thread running ... pending requests: " << pending_render_requests.size() << endl;

        // Keep the newest visible request responsive even if preloads arrived later.
        size_t request_index = pending_render_requests.size() - 1;
        for (size_t i = pending_render_requests.size(); i > 0; --i) {
            if (!pending_render_requests[i - 1].prefetch) { request_index = i - 1; break; }
        }
        RenderRequest req = pending_render_requests[request_index];

        // if the request is already rendered, just return the previous result
        cached_response_mutex.lock();

        bool is_already_rendered = req.generation != document_generation.load();
        for (const auto& cached_rep : cached_responses) {
            if ((cached_rep.request == req) && (cached_rep.invalid == false)) is_already_rendered = true;
        }

        if (!is_already_rendered) {
            RenderResponse resp;
            resp.thread = thread_index;
            resp.request = req;
            resp.last_access_time = QDateTime::currentMSecsSinceEpoch();
            resp.texture = 0;
            resp.invalid = false;
            resp.pending = true;
            cached_responses.push_back(resp);
        }

        cached_response_mutex.unlock();
        thread_busy_status[thread_index] = true;
        pending_render_requests.erase(pending_render_requests.begin() + request_index);
        queue_lock.unlock();
        thread_rendering_mutex[thread_index].lock();

        if (!is_already_rendered) {
            fz_pixmap* rendered_pixmap = nullptr;
            fz_page* page = nullptr;
            fz_device* draw_device = nullptr;
            fz_var(rendered_pixmap);
            fz_var(page);
            fz_var(draw_device);
            fz_try(mupdf_context) {
                fz_matrix transform_matrix = fz_pre_scale(fz_identity, req.zoom_level * req.display_scale, req.zoom_level * req.display_scale);
                fz_document* doc = get_document_with_path(thread_index, mupdf_context, req.path);
                if (!doc) fz_throw(mupdf_context, FZ_ERROR_GENERIC, "document unavailable");

                //if (AUTO_EMBED_ANNOTATIONS) {
                //	fz_page* page = fz_load_page(mupdf_context, doc, req.page);
                //	rendered_pixmap = fz_new_pixmap_from_page_contents(mupdf_context, page, transform_matrix, fz_device_rgb(mupdf_context), 0);
                //	fz_drop_page(mupdf_context, page);
                //}
                //else {
                if (req.slice_index == -1) {
                    if (req.should_render_annotations) {
                        rendered_pixmap = fz_new_pixmap_from_page_number(mupdf_context, doc, req.page, transform_matrix, fz_device_rgb(mupdf_context), 0);
                    }
                    else {
                        page = fz_load_page(mupdf_context, doc, req.page);
                        rendered_pixmap = fz_new_pixmap_from_page_contents(mupdf_context, page, transform_matrix, fz_device_rgb(mupdf_context), 0);
                    }
                }
                else {
                    page = fz_load_page(mupdf_context, doc, req.page);
                    fz_rect rect = fz_bound_page(mupdf_context, page);

                    fz_irect bbox = get_index_irect(rect, req.slice_index, transform_matrix, req.num_h_slices, req.num_v_slices);

                    rendered_pixmap = fz_new_pixmap_with_bbox(mupdf_context, fz_device_rgb(mupdf_context), bbox, nullptr, 0); // todo: use alpha

                    fz_clear_pixmap_with_value(mupdf_context, rendered_pixmap, 0xFF);
                    draw_device = fz_new_draw_device(mupdf_context, transform_matrix, rendered_pixmap);

                    if (req.should_render_annotations) {
                        fz_run_page(mupdf_context, page, draw_device, fz_identity, nullptr); // todo: use cookie to report progress
                    }
                    else {
                        fz_run_page_contents(mupdf_context, page, draw_device, fz_identity, nullptr); // todo: use cookie to report progress
                    }

                    fz_close_device(mupdf_context, draw_device);

                }

                if (GAMMA != 1.0f) {
                    fz_gamma_pixmap(mupdf_context, rendered_pixmap, GAMMA);
                }

                RenderResponse resp;
                resp.thread = thread_index;
                resp.request = req;
                resp.texture = 0;
                resp.invalid = false;

                cached_response_mutex.lock();
                int index = get_pending_response_index_with_thread_index(req, thread_index);
                if (index >= 0) {
                    cached_responses[index].last_access_time = QDateTime::currentMSecsSinceEpoch();
                    cached_responses[index].pixmap = rendered_pixmap;
                    cached_responses[index].width = rendered_pixmap->w;
                    cached_responses[index].height = rendered_pixmap->h;
                    cached_responses[index].pending = false;
                    rendered_pixmap = nullptr; // ownership transferred to the cache
                }

                cached_response_mutex.unlock();

                emit render_advance();

            }
            fz_always(mupdf_context) {
                fz_drop_device(mupdf_context, draw_device);
                fz_drop_page(mupdf_context, page);
                fz_drop_pixmap(mupdf_context, rendered_pixmap);
            }
            fz_catch(mupdf_context) {
                std::cerr << "Error: could not render page" << std::endl;
                {
                    std::lock_guard<std::mutex> lock(cached_response_mutex);
                    int index = get_pending_response_index_with_thread_index(req, thread_index);
                    if (index >= 0) cached_responses.erase(cached_responses.begin() + index);
                }
                {
                    std::lock_guard<std::mutex> lock(opened_documents_mutex);
                    auto found = opened_documents.find({thread_index, req.path});
                    if (found != opened_documents.end()) {
                        fz_drop_document(mupdf_context, found->second.document);
                        opened_documents.erase(found);
                    }
                }
                // A producer may still be writing. Retry without needing a zoom
                // or mouse event, but avoid a tight loop while the file is invalid.
                sleep_ms(100);
                emit render_advance();
            }
        }
        thread_rendering_mutex[thread_index].unlock();

    }
}

void PdfRenderer::add_password(std::wstring path, std::string password) {
    document_passwords[path] = password;
    delete_old_pages(true, false);
}

bool operator==(const RenderRequest& lhs, const RenderRequest& rhs) {
    if (rhs.generation != lhs.generation) return false;
    if (rhs.path != lhs.path) {
        return false;
    }
    if (rhs.slice_index != lhs.slice_index) {
        return false;
    }
    if (rhs.num_h_slices != lhs.num_h_slices) {
        return false;
    }
    if (rhs.num_v_slices != lhs.num_v_slices) {
        return false;
    }
    if (rhs.page != lhs.page) {
        return false;
    }
    if (rhs.zoom_level != lhs.zoom_level) {
        return false;
    }
    if (rhs.display_scale != lhs.display_scale) {
        return false;
    }
    if (rhs.should_render_annotations != lhs.should_render_annotations) {
        return false;
    }
    return true;
}


bool PdfRenderer::is_search_busy() {
    std::lock_guard<std::mutex> lock(search_request_mutex);
    return pending_search_request.has_value() || search_is_busy;

}
bool PdfRenderer::is_busy() {
    std::lock_guard<std::mutex> lock(pending_requests_mutex);
    for (int i = 0; i < num_threads; i++) {
        if (thread_busy_status[i]) {
            return true;
        }
    }
    return pending_render_requests.size() > 0;
}

void PdfRenderer::free_all_resources_for_document(std::wstring doc_path) {
    searching_mutex.lock();
    for (int i = 0; i < num_threads; i++) {
        thread_rendering_mutex[i].lock();
    }
    
    delete_old_pages(true, true); // todo: this is overkill, just delete the pixmaps for the document

    {
        std::lock_guard<std::mutex> lock(opened_documents_mutex);
        for (int i = 0; i <= num_threads; i++) {
            auto index = std::make_pair(i, doc_path);
            if (opened_documents.find(index) != opened_documents.end()) {
                fz_drop_document(thread_contexts[i], opened_documents[index].document);
                opened_documents.erase(index);
            }
        }
    }

    for (int i = 0; i < num_threads; i++) {
        thread_rendering_mutex[i].unlock();
    }
    searching_mutex.unlock();
}

void PdfRenderer::debug() {
    cached_response_mutex.lock();
    for (auto resp : cached_responses) {
        std::wcout << resp.request.path << L" " << resp.request.page << " " << resp.request.slice_index << L" " << resp.request.zoom_level << "(" << resp.width << "*" << resp.height << ")" << std::endl;
    }
    std::wcout << "________________________________________\n";
    cached_response_mutex.unlock();
}

int PdfRenderer::get_pending_response_index_with_thread_index(const RenderRequest& req, int thread_index){
    // assumes we hold a lock on cached_response_mutex

    for (int i = 0; i < std::ssize(cached_responses); i++) {
        if (!cached_responses[i].invalid && cached_responses[i].pending &&
            (cached_responses[i].request == req) && (cached_responses[i].thread == thread_index)) {
            return i;
        }
    }
    return -1;
}

void PdfRenderer::set_num_cached_pages(int n_cached_pages) {
    num_cached_pages = n_cached_pages;
}
