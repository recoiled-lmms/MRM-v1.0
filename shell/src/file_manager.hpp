#pragma once
#include <memory>
#include <string>
#include <vector>

#include "app_context.hpp"
#include "cmd_log.hpp"
#include "devices.hpp"

namespace mrm {

enum class NtfsDriver { Ntfs3, Ntfs3g };

std::string mount_root();  // "/mnt" (or /tmp/mrm-demo/mnt in demo mode)
// Builds a guarded mount plan. Read-write is silently downgraded to read-only (with a warning)
// for APFS, write-protected media, SMART-critical disks and hibernated/Fast-Startup NTFS volumes.
ActionPlan plan_mount(AppContext& ctx, const Device& d, bool want_rw, NtfsDriver drv);
ActionPlan plan_unmount(AppContext& ctx, const Device& d);

struct Entry {
    std::string name;
    bool dir = false, link = false, up = false;
    unsigned long long size = 0;
    long long mtime = 0;
};

struct Pane {
    std::string cwd = "/";
    std::vector<Entry> entries;
    int sel = 0;
    bool scroll = false;
    std::string err;
    void reload();
    void cd(const std::string& path);
};

struct Document;

class FileManager {
public:
    FileManager();
    ~FileManager();
    void draw(AppContext& ctx);
    std::string active_dir() const;
    bool has_unsaved() const;
    bool take_terminal_request() {
        bool r = want_terminal_;
        want_terminal_ = false;
        return r;
    }
    void on_unmounted(const std::string& mp);

private:
    void draw_volumes(AppContext& ctx, float w, float h);
    void draw_pane(int idx, float w, float h);
    void draw_viewer(AppContext& ctx, float w, float h);
    void handle_keys();
    void open_entry(Pane& p, const Entry& e);
    void open_document(const std::string& path);

    Pane panes_[2];
    int active_ = 0;
    bool viewer_ = false;
    bool want_terminal_ = false;
    std::string selected_dev_;
    bool want_rw_ = false;
    int ntfs_driver_ = 0;
    std::unique_ptr<Document> doc_;
    int doc_gen_ = 0;
    std::string status_;
};

}  // namespace mrm
