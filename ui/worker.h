/* Batch scan/audit on a worker thread with progress and pause/cancel. The
 * UI never blocks: it reads GuiJob fields each frame. The worker enumerates
 * audio files first (for the total), then audits each through libprepper's
 * pp_audit_file, checking the cancel flag between files. Safe SQLite WAL
 * reads/writes happen inside libprepper. */
#ifndef PREPPER_GUI_WORKER_H
#define PREPPER_GUI_WORKER_H

#include <string>
#include <thread>
#include <mutex>
#include <atomic>
#include "state.h"

struct GuiWorker {
    std::vector<std::thread> ths;   /* scan pool */
    std::mutex mtx;                 /* guards job */
    std::atomic<bool> running{false};
    std::atomic<bool> cancel_requested{false};
    std::atomic<int> next{0};       /* next file index in the queue */
    GuiState *ui = nullptr;
    int jobs = 4;                   /* parallel auditors, cyanbox-style */

    /* Start a scan of `root`. Returns false if one is already running. */
    bool start(GuiState *ui, const std::string &root);
    /* Audit an explicit list of files (multi-select rescan). */
    bool start_paths(GuiState *ui, std::vector<std::string> files,
                     const std::string &root = "");
    /* Request cancellation; the workers stop after the current file. */
    void cancel();
    /* Join if finished. Call each frame; returns true when idle. */
    bool poll();
    void stop();
};

/* Process-wide worker + the actions the screens call. */
GuiWorker &gui_worker(void);
void gui_worker_scan(GuiState *ui);     /* scan the chosen root */
void gui_worker_rescan(GuiState *ui, const std::vector<std::string> &paths);
void gui_worker_cancel(GuiState *ui);
void gui_worker_poll(GuiState *ui);
/* Audit a single file into the cache (the "Add files" action). Returns a
 * status string for the status bar. */
std::string gui_add_file(GuiState *ui, const std::string &path);
/* Open the desktop's native file picker (zenity/kdialog); returns the chosen
 * path or "" if cancelled/unavailable. */
std::string gui_browse_file(const char *title);
/* Open the desktop's native folder picker; returns the chosen dir or "". */
std::string gui_browse_dir(const char *title);

#endif /* PREPPER_GUI_WORKER_H */