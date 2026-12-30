#pragma once

#include <vector>
#include <string>
#include <mupdf/fitz.h>
#include <mutex>
#include <condition_variable>
#include <variant>
#include <unordered_map>
#include <map>
#include <optional>
#include <iostream>
#include <functional>
#include <thread>
#include <atomic>
#include <cstdint>
#include <unordered_map>
#include <map>

#include <qobject.h>
#include <qtimer.h>
#include <QOffscreenSurface>
#include <QPointer>
#include <QWidget>
#include <set>
#include <QOpenGLContext>
#include <memory>

#include "book.h"


struct RenderRequest {
    bool prefetch = false; // Scheduling priority, not part of the rendered image identity.
    uint64_t generation = 0;
    std::wstring path;
    bool should_render_annotations = true;
    int page;
    float zoom_level;
    float display_scale;
    int slice_index = -1;
    int num_h_slices = 1;
    int num_v_slices = 1;
};

struct SearchRequest {
    std::shared_ptr<std::atomic<bool>> cancelled;
    std::wstring path;
    int start_page;
    std::wstring search_term;
    std::vector<SearchResult>* search_results;
    std::mutex* search_results_mutex;
    float* percent_done = nullptr;
    bool* is_searching = nullptr;
    std::optional<std::pair<int, int>> range;
    bool is_regex = false;
    std::optional<SearchScope> scope;
};

struct RenderResponse {
    RenderRequest request;
    unsigned int last_access_time;
    int thread;
    fz_pixmap* pixmap = nullptr;
    int width = -1;
    int height = -1;
    GLuint texture = 0;
    bool invalid = false;
    bool pending = true;
};

bool operator==(const RenderRequest& lhs, const RenderRequest& rhs);

class PdfRenderer : public QObject {
    Q_OBJECT
        // A pointer to the mupdf context to clone.
        // Since the context should only be used from the thread that initialized it,
        // we can not simply clone the context in the initializer because the initializer
        // is called from the main thread. Instead, we just save a pointer to the context
        // in the initializer and then clone the context when run() is called in the worker
        //thread.
        fz_context* context_to_clone;

    std::vector<std::vector<fz_pixmap*>> pixmaps_to_drop;
    struct OpenedDocument {
        fz_document* document;
        uint64_t generation;
    };
    std::map<std::pair<int, std::wstring>, OpenedDocument> opened_documents;

    std::vector<RenderRequest> pending_render_requests;
    std::optional<SearchRequest> pending_search_request;
    std::vector<RenderResponse> cached_responses;
    struct VisibleTextures {
        QPointer<QWidget> owner;
        std::set<GLuint> textures;
        std::set<GLuint> previous;
    };
    // Main-thread only; QPointer releases protection when a pane is destroyed.
    std::map<QWidget*,VisibleTextures> visible_textures;

    std::vector<std::thread> worker_threads;
    std::thread search_thread;
    std::vector<std::atomic<bool>> thread_busy_status;
    std::atomic<bool> search_is_busy{false};

    std::mutex opened_documents_mutex;
    std::mutex pending_requests_mutex;
    std::condition_variable render_requests_ready;
    bool render_stopping = false; // protected by pending_requests_mutex
    std::mutex search_request_mutex;
    std::condition_variable search_requests_ready;
    bool search_stopping = false; // protected by search_request_mutex
    bool search_interrupted();
    std::mutex cached_response_mutex;
    std::vector<std::mutex> pixmap_drop_mutex;
    std::vector<std::atomic<bool>> pixmap_cleanup_pending;
    void wake_for_pixmap_cleanup();
    std::vector<fz_context*> thread_contexts;
    int num_cached_pages = 5;

    std::mutex searching_mutex;
    std::vector<std::mutex> thread_rendering_mutex;

    QTimer garbage_collect_timer;
    // Timer-driven eviction has no widget GL context current. Keep a small
    // shared context for releasing textures without scheduling another frame.
    std::unique_ptr<QOffscreenSurface> cleanup_surface;
    std::unique_ptr<QOpenGLContext> cleanup_context;
    std::vector<GLuint> textures_to_delete;
    void delete_old_textures();

    bool* should_quit_pointer = nullptr;
    std::atomic<uint64_t> document_generation{0};

    int num_threads = 0;

    std::map<std::wstring, std::string> document_passwords;

    fz_context* init_context();
    fz_document* get_document_with_path(int thread_index, fz_context* mupdf_context, std::wstring path);
    GLuint try_closest_rendered_page(std::wstring doc_path, int page, bool should_render_annotations, int index, int num_h_slices, int num_v_slices, float zoom_level, float display_scale, int* page_width, int* page_height);
    void delete_old_pixmaps(int thread_index, fz_context* mupdf_context);
    void run(int thread_index);
    void run_search(int thread_index);
    int get_pending_response_index_with_thread_index(const RenderRequest& req, int thread_index);

public:
    bool no_rerender = false;

    PdfRenderer(int num_threads, bool* should_quit_pointer, fz_context* context_to_clone);
    ~PdfRenderer();
    void clear_cache();

    void start_threads();
    void join_threads();
    void free_all_resources_for_document(std::wstring doc_path);

    bool is_busy();
    bool is_search_busy();
    //should only be called from the main thread
    void add_request(std::wstring document_path, int page, bool should_render_annotations, float zoom_level, float display_scale, int index, int num_h_slices, int num_v_slices, bool prefetch = false);
    uint64_t generation() const { return document_generation.load(); }
    void add_request(std::wstring document_path,
        int page,
        std::wstring term,
        bool is_regex,
        std::vector<SearchResult>* out,
        float* percent_done,
        bool* is_searching,
        std::mutex* mut,
        std::optional<std::pair<int,
        int>> range = {},
        std::shared_ptr<std::atomic<bool>> cancelled = {},
        std::optional<SearchScope> scope = {});

    GLuint find_rendered_page(std::wstring path, int page, bool should_render_annotations, int index, int num_h_slices, int num_v_slices, float zoom_level, float display_scale, int* page_width, int* page_height, bool preview = false, QWidget* owner = nullptr);
    void begin_frame(QWidget* owner);
    void protect_texture(QWidget* owner, GLuint texture);
    void delete_old_pages(bool force_all = false, bool invalidate_all = false);
    void add_password(std::wstring path, std::string password);
    void debug();
    void set_num_cached_pages(int n_cached_pages);

signals:
    void render_advance();
    void search_advance();

};
