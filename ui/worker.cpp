#include "worker.h"

#include <cstring>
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
    if (running.exchange(true)) return false;   /* already running */
    this->ui = ui;
    cancel_requested = false;
    th = std::thread([this, ui, root]() {
        std::vector<std::string> files;
        enumerate(root, &files);

        PPCache *cache = nullptr;
        std::string dbp = expand_tilde(ui->db_path);
        pp_cache_open(&cache, dbp.c_str());

        PPAuditOptions o;
        pp_audit_options_default(&o);
        o.use_cache = true;

        {
            std::lock_guard<std::mutex> g(mtx);
            ui->job.active = true;
            ui->job.cancel = false;
            ui->job.root = root;
            ui->job.total = (int)files.size();
            ui->job.done = 0;
            ui->job.progress = 0.0;
            ui->job.current.clear();
        }

        for (size_t i = 0; i < files.size(); ++i) {
            if (cancel_requested) break;
            {
                std::lock_guard<std::mutex> g(mtx);
                ui->job.current = files[i];
                ui->job.progress = files.empty() ? 1.0 : (double)i / files.size();
            }
            PPAuditReport rep;
            pp_audit_file(files[i].c_str(), &o, cache, &rep);
            {
                std::lock_guard<std::mutex> g(mtx);
                ui->job.done = (int)i + 1;
                ui->job.progress = (double)(i + 1) / files.size();
            }
        }

        if (cache) pp_cache_close(&cache);
        {
            std::lock_guard<std::mutex> g(mtx);
            ui->job.active = false;
            ui->job.progress = 1.0;
            ui->status = cancel_requested ? "scan cancelled" : "scan complete";
        }
        running = false;
    });
    return true;
}

void GuiWorker::cancel() { cancel_requested = true; }

bool GuiWorker::poll()
{
    if (th.joinable() && !running) { th.join(); return true; }
    return !running;
}

void GuiWorker::stop()
{
    cancel();
    if (th.joinable()) th.join();
    running = false;
}

static GuiWorker g_worker;
GuiWorker &gui_worker(void) { return g_worker; }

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