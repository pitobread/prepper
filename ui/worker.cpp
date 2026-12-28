#include "worker.h"

#include <cstring>
#include <cstdlib>
#include <chrono>
#include <memory>
#include <dirent.h>
#include <sys/stat.h>
#include <vector>

#include "prepper/audit.h"
#include "prepper/cache.h"

static const char *k_ext[] = {
    ".mp3", ".flac", ".wav", ".aiff", ".aif", ".ogg", ".oga", ".opus",
    ".m4a", ".aac", ".mp4", ".wma", nullptr
};

/* Expand a leading "~" so libprepper gets a real path. */
static std::string expand_tilde(const std::string &p)
{
    if (p.size() > 1 && p[0] == '~') {
        const char *home = getenv("HOME");
        if (home) return std::string(home) + p.substr(1);
    }
    return p;
}

static bool is_audio(const std::string &p)
{
    size_t dot = p.rfind('.');
    if (dot == std::string::npos) return false;
    std::string ext = p.substr(dot);
    for (const char **e = k_ext; *e; ++e)
        if (!strcasecmp(ext.c_str(), *e)) return true;
    return false;
}

static void enumerate(const std::string &dir, std::vector<std::string> *out)
{
    DIR *d = opendir(dir.c_str());
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        std::string p = dir + "/" + e->d_name;
        struct stat st;
        if (stat(p.c_str(), &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) enumerate(p, out);
        else if (S_ISREG(st.st_mode) && is_audio(p)) out->push_back(p);
    }
    closedir(d);
}

bool GuiWorker::start(GuiState *ui, const std::string &root)
{
    auto files = std::make_shared<std::vector<std::string>>();
    enumerate(root, files.get());
    return start_paths(ui, *files, root);
}

bool GuiWorker::start_paths(GuiState *ui, std::vector<std::string> files_,
                            const std::string &root)
{
    if (running.exchange(true)) return false;   /* already running */
    this->ui = ui;
    cancel_requested = false;
    next = 0;

    auto files = std::make_shared<std::vector<std::string>>(std::move(files_));

    const char *env = getenv("PREPPER_SCAN_JOBS");
    jobs = env && atoi(env) > 0 ? atoi(env) : 4;

    {
        std::lock_guard<std::mutex> g(mtx);
        ui->job.active = true;
        ui->job.cancel = false;
        ui->job.root = root.empty() ? "selection" : root;
        ui->job.total = (int)files->size();
        ui->job.done = 0;
        ui->job.progress = 0.0;
        ui->job.current.clear();
    }

    /* Each worker pulls the next index and audits it; one cache per thread. */
    for (int t = 0; t < jobs; ++t) {
        ths.emplace_back([this, ui, files]() {
            PPCache *cache = nullptr;
            std::string dbp = expand_tilde(ui->db_path);
            pp_cache_open(&cache, dbp.c_str());
            PPAuditOptions o;
            pp_audit_options_default(&o);
            o.use_cache = true;
            for (;;) {
                if (cancel_requested) break;
                int i = next.fetch_add(1);
                if (i >= (int)files->size()) break;
                PPAuditReport rep;
                pp_audit_file((*files)[i].c_str(), &o, cache, &rep);
                std::lock_guard<std::mutex> g(mtx);
                ui->job.done++;
                ui->job.current = (*files)[i];
                ui->job.progress = files->empty() ? 1.0
                                 : (double)ui->job.done / files->size();
            }
            if (cache) pp_cache_close(&cache);
        });
    }

    /* Reap the pool once every worker has finished (reaper is not in ths). */
    auto workers = std::make_shared<std::vector<std::thread>>(std::move(ths));
    std::thread([this, ui, workers]() {
        for (auto &t : *workers) if (t.joinable()) t.join();
        std::lock_guard<std::mutex> g(mtx);
        ui->job.active = false;
        ui->job.progress = 1.0;
        ui->status = cancel_requested ? "scan cancelled" : "scan complete";
        running = false;
    }).detach();
    return true;
}

void GuiWorker::cancel() { cancel_requested = true; }

bool GuiWorker::poll()
{
    if (!running) { ths.clear(); return true; }
    return false;
}

void GuiWorker::stop()
{
    cancel();
    while (running) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    ths.clear();
}

static GuiWorker g_worker;
GuiWorker &gui_worker(void) { return g_worker; }

void gui_worker_rescan(GuiState *ui, const std::vector<std::string> &paths)
{
    if (paths.empty()) { ui->status = "rescan: nothing selected"; return; }
    if (!g_worker.start_paths(ui, paths))
        ui->status = "scan already running";
    else
        ui->status = "rescanning " + std::to_string(paths.size()) + " track(s)";
}

void gui_worker_scan(GuiState *ui)
{
    std::string root = expand_tilde(ui->scan_root);
    if (root.empty()) {
        const char *home = getenv("HOME");
        root = home ? std::string(home) : ".";
    }
    if (!g_worker.start(ui, root))
        ui->status = "scan already running";
}

std::string gui_browse_file(const char *title)
{
    /* Try the common native pickers in order; first non-empty line wins. */
    const char *cmds[] = {
        "zenity --file-selection --title='\"%s\"' 2>/dev/null",
        "kdialog --getopenfilename '' --title '%s' 2>/dev/null",
        nullptr
    };
    char cmd[512];
    for (const char **c = cmds; *c; ++c) {
        snprintf(cmd, sizeof(cmd), *c, title ? title : "Select file");
        FILE *f = popen(cmd, "r");
        if (!f) continue;
        char line[4096];
        std::string out;
        if (fgets(line, sizeof(line), f)) {
            size_t n = strlen(line);
            while (n && (line[n-1] == '\n' || line[n-1] == '\r')) line[--n] = 0;
            out = line;
        }
        pclose(f);
        if (!out.empty()) return out;
    }
    return "";
}

std::string gui_browse_dir(const char *title)
{
    const char *cmds[] = {
        "zenity --file-selection --directory --title='\"%s\"' 2>/dev/null",
        "kdialog --getfoldername '' --title '%s' 2>/dev/null",
        nullptr
    };
    char cmd[512];
    for (const char **c = cmds; *c; ++c) {
        snprintf(cmd, sizeof(cmd), *c, title ? title : "Select folder");
        FILE *f = popen(cmd, "r");
        if (!f) continue;
        char line[4096];
        std::string out;
        if (fgets(line, sizeof(line), f)) {
            size_t n = strlen(line);
            while (n && (line[n-1] == '\n' || line[n-1] == '\r')) line[--n] = 0;
            out = line;
        }
        pclose(f);
        if (!out.empty()) return out;
    }
    return "";
}

std::string gui_add_file(GuiState *ui, const std::string &path)
{
    std::string p = expand_tilde(path);
    if (p.empty()) return "add: empty path";
    struct stat st;
    if (stat(p.c_str(), &st) != 0 || !S_ISREG(st.st_mode))
        return "add: not a file: " + p;
    PPCache *cache = nullptr;
    std::string dbp = expand_tilde(ui->db_path);
    if (pp_cache_open(&cache, dbp.c_str()) != 0) {
        ui->status = "add: cache open failed";
        return ui->status;
    }
    PPAuditOptions o;
    pp_audit_options_default(&o);
    o.use_cache = true;
    PPAuditReport rep;
    int rc = pp_audit_file(p.c_str(), &o, cache, &rep);
    if (cache) pp_cache_close(&cache);
    ui->status = (rc == 0) ? ("added " + p) : ("add failed (" + std::to_string(rc) + "): " + p);
    return ui->status;
}

void gui_worker_cancel(GuiState *ui) { (void)ui; g_worker.cancel(); }
void gui_worker_poll(GuiState *ui) { (void)ui; g_worker.poll(); }