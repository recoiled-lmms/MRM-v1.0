#include "file_manager.hpp"

#include <fcntl.h>
#include <imgui.h>
#include <imgui_stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>

#include "health.hpp"
#include "theme.hpp"

namespace fs = std::filesystem;

namespace mrm {

std::string mount_root() { return g_demo ? DeviceStore::demo_root() + "/mnt" : "/mnt"; }

// ---------------------------------------------------------------- mount planning

enum class Fs { Unsupported, Ntfs, Vfat, Exfat, Ext, Btrfs, Xfs, HfsPlus, Apfs };

static Fs classify(const std::string& f) {
    if (f == "ntfs" || f == "ntfs3") return Fs::Ntfs;
    if (f == "vfat") return Fs::Vfat;
    if (f == "exfat") return Fs::Exfat;
    if (f == "ext2" || f == "ext3" || f == "ext4") return Fs::Ext;
    if (f == "btrfs") return Fs::Btrfs;
    if (f == "xfs") return Fs::Xfs;
    if (f == "hfsplus") return Fs::HfsPlus;
    if (f == "apfs") return Fs::Apfs;
    return Fs::Unsupported;
}

static bool ntfs_locked(const Device& d, std::string* why) {
    if (g_demo) {
        bool hib = d.label == "Windows";
        CmdLog::instance().add("ntfs-3g.probe --readwrite " + d.path, hib ? 14 : 0, true);
        if (hib && why) *why = "Windows is hibernated / Fast Startup is active (ntfs-3g.probe exit 14)";
        return hib;
    }
    std::string out;
    int rc = run_command({"ntfs-3g.probe", "--readwrite", d.path}, &out);
    if (rc == 0) return false;
    if (why) {
        std::string line = out.substr(0, out.find('\n'));
        if (rc == 127) *why = "ntfs-3g.probe is unavailable, so hibernation/Fast Startup cannot be ruled out";
        else *why = "NTFS volume is not safe for writing (ntfs-3g.probe exit " + std::to_string(rc) +
                    (line.empty() ? "" : ": " + line) + "); Windows hibernation or Fast Startup is likely active";
    }
    return true;
}

static std::string opts(bool rw, const std::string& extra_ro, const std::string& extra = "") {
    std::string o = rw ? "rw" : "ro";
    if (!rw && !extra_ro.empty()) o += "," + extra_ro;
    o += ",nodev,nosuid,noexec";
    if (!extra.empty()) o += "," + extra;
    return o;
}

ActionPlan plan_mount(AppContext& ctx, const Device& d, bool want_rw, NtfsDriver drv) {
    ActionPlan plan;
    plan.title = "Mount " + d.path + (d.label.empty() ? "" : " (" + d.label + ")");
    Fs fs_ = classify(d.fstype);
    if (fs_ == Fs::Unsupported) {
        plan.blocked_reason = "Unsupported or unrecognised filesystem '" + d.fstype + "'";
        return plan;
    }
    if (!d.mountpoint.empty()) {
        plan.blocked_reason = "Already mounted at " + d.mountpoint;
        return plan;
    }
    bool rw = want_rw;
    if (rw && d.ro) { rw = false; plan.warnings.push_back("Device is write-protected; mounting read-only."); }
    if (rw && fs_ == Fs::Apfs) {
        rw = false;
        plan.warnings.push_back("Read-write was requested but is blocked: APFS is strictly read-only (apfs-fuse). Mounting read-only.");
    }
    if (rw) {
        std::string why;
        if (ctx.health->is_critical(d.disk_path, &why)) {
            rw = false;
            plan.warnings.push_back("Read-write blocked: " + d.disk_path + " has critical SMART failures (" + why + "). Mounting read-only.");
        }
    }
    if (rw && fs_ == Fs::Ntfs) {
        std::string why;
        if (ntfs_locked(d, &why)) {
            rw = false;
            plan.warnings.push_back("Read-write blocked, volume locked to read-only: " + why + ".");
        }
    }
    if (rw) plan.warnings.push_back("Read-write mount: changes are written to the device immediately.");
    if (rw && fs_ == Fs::HfsPlus) plan.warnings.push_back("Journaled HFS+ volumes are forced read-only by the kernel.");

    std::string mp = mount_root() + "/" + d.name;
    std::vector<std::string> main_cmd, fallback;
    switch (fs_) {
        case Fs::Ntfs:
            if (drv == NtfsDriver::Ntfs3g || rw) {
                main_cmd = {"mount", "-t", "ntfs-3g", "-o", opts(rw, ""), d.path, mp};
                if (!rw) fallback = {"mount", "-t", "ntfs3", "-o", opts(false, "", "iocharset=utf8"), d.path, mp};
            } else {
                main_cmd = {"mount", "-t", "ntfs3", "-o", opts(false, "", "iocharset=utf8"), d.path, mp};
                fallback = {"mount", "-t", "ntfs-3g", "-o", opts(false, ""), d.path, mp};
            }
            break;
        case Fs::Vfat: main_cmd = {"mount", "-t", "vfat", "-o", opts(rw, "", "iocharset=utf8"), d.path, mp}; break;
        case Fs::Exfat: main_cmd = {"mount", "-t", "exfat", "-o", opts(rw, ""), d.path, mp}; break;
        case Fs::Ext: main_cmd = {"mount", "-t", "ext4", "-o", opts(rw, "noload"), d.path, mp}; break;
        case Fs::Btrfs: main_cmd = {"mount", "-t", "btrfs", "-o", opts(rw, ""), d.path, mp}; break;
        case Fs::Xfs: main_cmd = {"mount", "-t", "xfs", "-o", opts(rw, "norecovery,nouuid"), d.path, mp}; break;
        case Fs::HfsPlus: main_cmd = {"mount", "-t", "hfsplus", "-o", opts(rw, ""), d.path, mp}; break;
        case Fs::Apfs: main_cmd = {"apfs-fuse", "-o", "ro", d.path, mp}; break;
        default: break;
    }
    PlanStep mk;
    mk.title = "Create mount point";
    mk.preview = join_cmdline({"mkdir", "-p", mp});
    mk.run = [mp](StepCtx& c) { return run_command({"mkdir", "-p", mp}, &c.output); };
    plan.steps.push_back(mk);

    PlanStep m;
    m.title = std::string("Mount ") + (rw ? "read-write" : "read-only");
    m.preview = join_cmdline(main_cmd);
    if (!fallback.empty()) m.preview += "\n(if that fails, fall back to:)\n" + join_cmdline(fallback);
    Device dd = d;
    m.run = [main_cmd, fallback, mp, dd](StepCtx& c) {
        int rc = run_command(main_cmd, &c.output, true);
        if (rc != 0 && !fallback.empty()) rc = run_command(fallback, &c.output, true);
        if (rc == 0 && g_demo) demo_populate_volume(mp, dd);
        return rc;
    };
    plan.steps.push_back(m);

    AppContext* c = &ctx;
    std::string devp = d.path;
    plan.on_done = [c, devp, mp, rw](bool ok) {
        if (ok && g_demo) c->store->demo_set_mount(devp, mp, rw);
        c->store->refresh();
    };
    return plan;
}

ActionPlan plan_unmount(AppContext& ctx, const Device& d) {
    ActionPlan plan;
    plan.title = "Unmount " + d.path;
    std::string mp = d.mountpoint;
    PlanStep s;
    s.title = "Sync and unmount";
    s.preview = "sync\n" + join_cmdline({"umount", mp});
    s.run = [mp](StepCtx& c) {
        run_command({"sync"}, nullptr);
        return run_command({"umount", mp}, &c.output, true);
    };
    plan.steps.push_back(s);
    AppContext* c = &ctx;
    std::string devp = d.path;
    plan.on_done = [c, devp](bool ok) {
        if (ok && g_demo) c->store->demo_clear_mount(devp);
        c->store->refresh();
    };
    return plan;
}

// ---------------------------------------------------------------- panes

void Pane::cd(const std::string& path) {
    std::error_code ec;
    fs::path p = fs::path(path).lexically_normal();
    if (!fs::is_directory(p, ec)) {
        err = "Not a directory: " + path;
        return;
    }
    cwd = p.string();
    if (cwd.size() > 1 && cwd.back() == '/') cwd.pop_back();
    sel = 0;
    scroll = true;
    reload();
}

void Pane::reload() {
    entries.clear();
    err.clear();
    fs::path p(cwd);
    if (p.has_relative_path() && cwd != "/") {
        Entry up;
        up.name = "..";
        up.dir = up.up = true;
        entries.push_back(up);
    }
    std::error_code ec;
    fs::directory_iterator it(p, fs::directory_options::skip_permission_denied, ec);
    if (ec) {
        err = ec.message();
        return;
    }
    std::vector<Entry> list;
    for (; it != fs::directory_iterator(); it.increment(ec)) {
        if (ec) break;
        Entry e;
        e.name = it->path().filename().string();
        struct stat st;
        std::string full = it->path().string();
        struct stat lst;
        if (lstat(full.c_str(), &lst) == 0) e.link = S_ISLNK(lst.st_mode);
        if (stat(full.c_str(), &st) == 0) {
            e.dir = S_ISDIR(st.st_mode);
            e.size = (unsigned long long)st.st_size;
            e.mtime = st.st_mtime;
        } else {
            e.size = (unsigned long long)lst.st_size;
            e.mtime = lst.st_mtime;
        }
        list.push_back(e);
    }
    auto low = [](std::string s) {
        for (auto& c : s) c = (char)std::tolower((unsigned char)c);
        return s;
    };
    std::sort(list.begin(), list.end(), [&](const Entry& a, const Entry& b) {
        if (a.dir != b.dir) return a.dir > b.dir;
        return low(a.name) < low(b.name);
    });
    entries.insert(entries.end(), list.begin(), list.end());
    sel = std::min<int>(sel, std::max<int>(0, (int)entries.size() - 1));
}

static std::string human(unsigned long long n) {
    const char* u[] = {"B", "KB", "MB", "GB", "TB"};
    double v = (double)n;
    int i = 0;
    while (v >= 1024 && i < 4) v /= 1024, ++i;
    char b[32];
    if (i == 0) snprintf(b, sizeof b, "%llu B", n);
    else snprintf(b, sizeof b, "%.1f %s", v, u[i]);
    return b;
}

// ---------------------------------------------------------------- documents

struct Document {
    std::string path;
    unsigned long long size = 0;
    bool streaming = false, binary = false, crlf = false, mixed = false, bom = false, dirty = false, hex = false;
    std::string text;       // LF-normalised when crlf
    std::string hexbuf;     // serialised bytes for in-RAM hex view
    std::string error;
    int gen = 0;
    // streaming window
    std::string window;
    unsigned long long window_off = 0;

    std::string serialize() const {
        std::string out;
        if (bom) out = "\xEF\xBB\xBF";
        if (!crlf) return out + text;
        out.reserve(text.size() + text.size() / 20);
        for (char c : text) {
            if (c == '\n') out += '\r';
            out += c;
        }
        return out;
    }
};

static constexpr unsigned long long kMaxEdit = 16ull << 20;

FileManager::FileManager() {
    const char* home = getenv("HOME");
    std::string start = g_demo ? DeviceStore::demo_root() : "/";
    panes_[0].cd(start);
    panes_[1].cd(g_demo && home ? home : "/");
}
FileManager::~FileManager() = default;

std::string FileManager::active_dir() const { return panes_[active_].cwd; }
bool FileManager::has_unsaved() const { return doc_ && doc_->dirty; }

void FileManager::on_unmounted(const std::string& mp) {
    for (auto& p : panes_)
        if (p.cwd == mp || p.cwd.rfind(mp + "/", 0) == 0) p.cd("/");
}

void FileManager::open_document(const std::string& path) {
    auto d = std::make_unique<Document>();
    d->path = path;
    d->gen = ++doc_gen_;
    struct stat st;
    if (stat(path.c_str(), &st) != 0) {
        status_ = path + ": " + strerror(errno);
        return;
    }
    d->size = (unsigned long long)st.st_size;
    if (d->size > kMaxEdit) {
        d->streaming = true;
        d->hex = true;
    } else {
        std::ifstream f(path, std::ios::binary);
        if (!f) {
            status_ = path + ": cannot open (" + strerror(errno) + ")";
            return;
        }
        std::string raw((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        size_t probe = std::min<size_t>(raw.size(), 8000);
        d->binary = std::memchr(raw.data(), 0, probe) != nullptr;
        if (d->binary) {
            d->hex = true;
            d->hexbuf = std::move(raw);
        } else {
            if (raw.compare(0, 3, "\xEF\xBB\xBF") == 0) {
                d->bom = true;
                raw.erase(0, 3);
            }
            size_t crlf = 0, lf = 0;
            for (size_t i = 0; i < raw.size(); ++i)
                if (raw[i] == '\n') (i > 0 && raw[i - 1] == '\r') ? ++crlf : ++lf;
            d->crlf = crlf > 0 && crlf >= lf;
            d->mixed = crlf > 0 && lf > 0;
            if (d->crlf) {
                std::string t;
                t.reserve(raw.size());
                for (size_t i = 0; i < raw.size(); ++i) {
                    if (raw[i] == '\r' && i + 1 < raw.size() && raw[i + 1] == '\n') continue;
                    t += raw[i];
                }
                raw.swap(t);
            }
            d->text = std::move(raw);
        }
    }
    doc_ = std::move(d);
    viewer_ = true;
}

void FileManager::open_entry(Pane& p, const Entry& e) {
    if (e.up) {
        fs::path par = fs::path(p.cwd).parent_path();
        p.cd(par.empty() ? "/" : par.string());
    } else if (e.dir) {
        p.cd((fs::path(p.cwd) / e.name).string());
    } else {
        open_document((fs::path(p.cwd) / e.name).string());
    }
}

void FileManager::handle_keys() {
    ImGuiIO& io = ImGui::GetIO();
    if (io.WantTextInput || viewer_) return;
    Pane& p = panes_[active_];
    int n = (int)p.entries.size();
    auto move = [&](int d) {
        p.sel = std::clamp(p.sel + d, 0, std::max(0, n - 1));
        p.scroll = true;
    };
    if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) move(1);
    if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) move(-1);
    if (ImGui::IsKeyPressed(ImGuiKey_PageDown)) move(10);
    if (ImGui::IsKeyPressed(ImGuiKey_PageUp)) move(-10);
    if (ImGui::IsKeyPressed(ImGuiKey_Home)) move(-n);
    if (ImGui::IsKeyPressed(ImGuiKey_End)) move(n);
    if (ImGui::IsKeyPressed(ImGuiKey_Tab, false)) active_ = 1 - active_;
    if (ImGui::IsKeyPressed(ImGuiKey_Enter) && n > 0) open_entry(p, p.entries[p.sel]);
    if (ImGui::IsKeyPressed(ImGuiKey_Backspace) && p.cwd != "/") {
        std::string child = fs::path(p.cwd).filename().string();
        p.cd(fs::path(p.cwd).parent_path().string());
        for (int i = 0; i < (int)p.entries.size(); ++i)
            if (p.entries[i].name == child) p.sel = i;
    }
}

void FileManager::draw_pane(int idx, float w, float h) {
    Pane& p = panes_[idx];
    bool active = active_ == idx;
    ImGui::PushStyleColor(ImGuiCol_Border, theme::Col4(active ? 0x3C7FB1 : 0xABADB3));
    ImGui::BeginChild(("##pane" + std::to_string(idx)).c_str(), ImVec2(w, h), true);
    ImGui::PopStyleColor();
    if (ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) && ImGui::IsMouseClicked(0)) active_ = idx;
    ImGui::PushStyleColor(ImGuiCol_Text, theme::Col4(0x003399));
    ImGui::TextUnformatted(p.cwd.c_str());
    ImGui::PopStyleColor();
    if (!p.err.empty()) ImGui::TextColored(ImVec4(0.7f, 0.1f, 0.1f, 1), "%s", p.err.c_str());
    if (ImGui::BeginTable("##files", 3, ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable |
                                             ImGuiTableFlags_SizingFixedFit)) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Size", ImGuiTableColumnFlags_WidthFixed, 72);
        ImGui::TableSetupColumn("Modified", ImGuiTableColumnFlags_WidthFixed, 118);
        ImGui::TableHeadersRow();
        float rh = ImGui::GetTextLineHeight() + ImGui::GetStyle().CellPadding.y * 2;
        if (p.scroll) {
            float top = p.sel * rh, cur = ImGui::GetScrollY(), vis = ImGui::GetWindowHeight() - rh * 2;
            if (top < cur) ImGui::SetScrollY(top);
            else if (top + rh > cur + vis) ImGui::SetScrollY(top + rh - vis);
            p.scroll = false;
        }
        ImGuiListClipper clip;
        clip.Begin((int)p.entries.size(), rh);
        while (clip.Step())
            for (int i = clip.DisplayStart; i < clip.DisplayEnd; ++i) {
                const Entry& e = p.entries[i];
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                std::string label = e.name + (e.dir && !e.up ? "/" : "");
                if (e.dir) ImGui::PushStyleColor(ImGuiCol_Text, theme::Col4(0x003399));
                bool sel = active && i == p.sel;
                ImGui::PushID(i);
                if (ImGui::Selectable(label.c_str(), sel,
                                      ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowDoubleClick)) {
                    active_ = idx;
                    p.sel = i;
                    if (ImGui::IsMouseDoubleClicked(0)) {
                        Entry copy = e;
                        ImGui::PopID();
                        if (e.dir) ImGui::PopStyleColor();
                        open_entry(p, copy);
                        ImGui::EndTable();
                        ImGui::EndChild();
                        return;
                    }
                }
                ImGui::PopID();
                if (e.dir) ImGui::PopStyleColor();
                ImGui::TableSetColumnIndex(1);
                if (!e.dir) ImGui::TextUnformatted(human(e.size).c_str());
                ImGui::TableSetColumnIndex(2);
                if (!e.up && e.mtime) {
                    char b[32];
                    time_t t = (time_t)e.mtime;
                    struct tm tm;
                    localtime_r(&t, &tm);
                    strftime(b, sizeof b, "%Y-%m-%d %H:%M", &tm);
                    ImGui::TextUnformatted(b);
                }
            }
        ImGui::EndTable();
    }
    ImGui::EndChild();
}

void FileManager::draw_volumes(AppContext& ctx, float w, float h) {
    ImGui::BeginChild("##vols", ImVec2(w, h), true);
    theme::Heading("Volumes");
    ImGui::BeginChild("##vlist", ImVec2(0, h - 140), false);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    for (const auto& d : ctx.store->devices()) {
        if (d.fstype.empty() && !d.is_disk()) continue;
        if (d.is_disk()) {
            ImGui::TextDisabled("%s  %s  %s", d.path.c_str(), d.model.c_str(), d.size.c_str());
            continue;
        }
        ImVec2 p = ImGui::GetCursorScreenPos();
        bool sel = selected_dev_ == d.path;
        ImGui::PushID(d.path.c_str());
        if (ImGui::Selectable("##v", sel, 0, ImVec2(0, 36))) selected_dev_ = d.path;
        ImGui::PopID();
        std::string l1 = d.name + (d.label.empty() ? "" : "  -  " + d.label);
        std::string l2 = d.fstype + "  " + d.size + (d.mountpoint.empty() ? "" : "  mounted: " + d.mountpoint);
        dl->AddText(ImVec2(p.x + 10, p.y + 2), theme::Col(0x003399), l1.c_str());
        dl->AddText(ImVec2(p.x + 10, p.y + 18), theme::Col(d.mountpoint.empty() ? 0x666666 : 0x0A7A20), l2.c_str());
    }
    ImGui::EndChild();
    const Device* d = ctx.store->find(selected_dev_);
    bool busy = ctx.runner->busy() || ctx.dialog->active();
    if (d) {
        if (!d->mountpoint.empty()) {
            if (theme::Button("Open", ImVec2(70, 0))) {
                panes_[active_].cd(d->mountpoint);
            }
            ImGui::SameLine();
            if (theme::Button("Unmount...", ImVec2(90, 0), !busy)) {
                std::string mp = d->mountpoint;
                ActionPlan pl = plan_unmount(ctx, *d);
                auto inner = pl.on_done;
                pl.on_done = [this, inner, mp](bool ok) {
                    if (ok) on_unmounted(mp);
                    inner(ok);
                };
                ctx.dialog->request(std::move(pl));
            }
        } else {
            bool apfs = d->fstype == "apfs";
            if (apfs) want_rw_ = false;
            ImGui::BeginDisabled(apfs);
            ImGui::Checkbox("Read-write (explicit)", &want_rw_);
            ImGui::EndDisabled();
            if (apfs && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("APFS is strictly read-only");
            if (d->fstype == "ntfs") {
                ImGui::RadioButton("ntfs3", &ntfs_driver_, 0);
                ImGui::SameLine();
                ImGui::RadioButton("ntfs-3g", &ntfs_driver_, 1);
            }
            if (theme::Button(want_rw_ ? "Mount read-write..." : "Mount read-only...", ImVec2(-1, 0), !busy))
                ctx.dialog->request(plan_mount(ctx, *d, want_rw_, ntfs_driver_ ? NtfsDriver::Ntfs3g : NtfsDriver::Ntfs3));
        }
    } else {
        ImGui::TextDisabled("Select a volume.");
    }
    if (theme::Button("Rescan devices", ImVec2(-1, 0), !busy)) ctx.store->refresh();
    ImGui::EndChild();
}

static void hex_row(const unsigned char* b, size_t n, unsigned long long off, std::string& line) {
    char t[16];
    snprintf(t, sizeof t, "%08llX  ", off);
    line = t;
    for (size_t i = 0; i < 16; ++i) {
        if (i < n) {
            snprintf(t, sizeof t, "%02X ", b[i]);
            line += t;
        } else line += "   ";
        if (i == 7) line += ' ';
    }
    line += " ";
    for (size_t i = 0; i < n; ++i) line += (b[i] >= 32 && b[i] < 127) ? (char)b[i] : '.';
}

void FileManager::draw_viewer(AppContext& ctx, float w, float h) {
    Document& d = *doc_;
    bool busy = ctx.runner->busy() || ctx.dialog->active();
    bool can_edit = !d.binary && !d.streaming;
    ImGui::BeginChild("##viewer", ImVec2(w, h), false);
    if (theme::Button("< Back", ImVec2(70, 0), !busy)) {
        if (d.dirty) ImGui::OpenPopup("Discard changes?");
        else { viewer_ = false; doc_.reset(); ImGui::EndChild(); return; }
    }
    if (ImGui::BeginPopupModal("Discard changes?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("Unsaved edits to %s will be lost.", d.path.c_str());
        if (theme::Button("Discard", ImVec2(90, 0))) {
            ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
            viewer_ = false;
            doc_.reset();
            ImGui::EndChild();
            return;
        }
        ImGui::SameLine();
        if (theme::Button("Keep editing", ImVec2(110, 0))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::SameLine();
    if (theme::Button("Save...", ImVec2(70, 0), can_edit && d.dirty && !busy)) {
        std::string bytes = d.serialize();
        std::string path = d.path;
        int gen = d.gen;
        ActionPlan pl;
        pl.title = "Save " + fs::path(path).filename().string();
        if (d.mixed) pl.warnings.push_back("File had mixed line endings; they will be normalised to CRLF.");
        PlanStep s;
        s.title = "Write file (temp file, fsync, rename)";
        s.preview = "write " + std::to_string(bytes.size()) + " bytes (" + (d.crlf ? "CRLF" : "LF") + ") -> " + path +
                    "\n  via " + path + ".mrm-tmp ; fsync ; rename";
        s.run = [bytes, path](StepCtx& c) {
            std::string tmp = path + ".mrm-tmp";
            int rc = 0;
            struct stat st;
            bool have = stat(path.c_str(), &st) == 0;
            int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC, have ? (st.st_mode & 07777) : 0644);
            if (fd < 0) rc = errno;
            else {
                size_t off = 0;
                while (off < bytes.size() && rc == 0) {
                    ssize_t n = ::write(fd, bytes.data() + off, bytes.size() - off);
                    if (n < 0) { if (errno == EINTR) continue; rc = errno; }
                    else off += (size_t)n;
                    c.set_progress((float)off / (float)std::max<size_t>(1, bytes.size()));
                }
                if (rc == 0 && ::fsync(fd) != 0) rc = errno;
                ::close(fd);
                if (rc == 0 && ::rename(tmp.c_str(), path.c_str()) != 0) rc = errno;
                if (rc != 0) ::unlink(tmp.c_str());
            }
            if (rc) c.output = path + ": " + strerror(rc) + (rc == EROFS ? " (volume is mounted read-only)" : "");
            else c.output = "Saved " + std::to_string(bytes.size()) + " bytes";
            log_internal("write-file " + shell_quote(path) + " (" + std::to_string(bytes.size()) + " bytes)", rc, rc ? strerror(rc) : "");
            return rc;
        };
        pl.steps.push_back(s);
        pl.on_done = [this, gen](bool ok) {
            if (ok && doc_ && doc_->gen == gen) doc_->dirty = false;
        };
        ctx.dialog->request(std::move(pl));
    }
    ImGui::SameLine();
    if (theme::Button("Revert", ImVec2(70, 0), d.dirty && !busy)) {
        std::string path = d.path;
        doc_.reset();
        open_document(path);
        ImGui::EndChild();
        return;
    }
    ImGui::SameLine();
    bool hex = d.hex;
    ImGui::BeginDisabled(d.binary || d.streaming);
    if (ImGui::Checkbox("Hex view", &hex)) {
        d.hex = hex;
        if (hex) d.hexbuf = d.serialize();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::TextDisabled("%s  |  %s  |  %s%s", d.path.c_str(), human(d.size).c_str(),
                        d.binary || d.streaming ? "binary/large (read-only hex)" : (d.crlf ? "CRLF" : "LF"),
                        d.dirty ? "  |  MODIFIED (in RAM, not saved)" : "");
    ImGui::Spacing();
    ImGui::PushFont(theme::fonts.mono);
    ImVec2 avail = ImGui::GetContentRegionAvail();
    if (d.hex) {
        ImGui::BeginChild("##hex", avail, true);
        unsigned long long total = d.streaming ? d.size : d.hexbuf.size();
        int rows = (int)((total + 15) / 16);
        ImGuiListClipper clip;
        clip.Begin(rows);
        std::string line;
        while (clip.Step())
            for (int r = clip.DisplayStart; r < clip.DisplayEnd; ++r) {
                unsigned long long off = (unsigned long long)r * 16;
                const unsigned char* ptr = nullptr;
                size_t n = 0;
                if (d.streaming) {
                    if (off < d.window_off || off + 16 > d.window_off + d.window.size()) {
                        d.window_off = off & ~0xFFFFull;
                        std::ifstream f(d.path, std::ios::binary);
                        f.seekg((std::streamoff)d.window_off);
                        d.window.assign(1 << 18, '\0');
                        f.read(d.window.data(), (std::streamsize)d.window.size());
                        d.window.resize((size_t)f.gcount());
                    }
                    if (off >= d.window_off && off - d.window_off < d.window.size()) {
                        ptr = (const unsigned char*)d.window.data() + (off - d.window_off);
                        n = std::min<size_t>(16, d.window.size() - (size_t)(off - d.window_off));
                    }
                } else {
                    ptr = (const unsigned char*)d.hexbuf.data() + off;
                    n = std::min<size_t>(16, d.hexbuf.size() - (size_t)off);
                }
                if (ptr) {
                    hex_row(ptr, n, off, line);
                    ImGui::TextUnformatted(line.c_str());
                }
            }
        ImGui::EndChild();
    } else {
        if (ImGui::InputTextMultiline("##editor", &d.text, avail, ImGuiInputTextFlags_AllowTabInput)) d.dirty = true;
    }
    ImGui::PopFont();
    ImGui::EndChild();
}

void FileManager::draw(AppContext& ctx) {
    if (selected_dev_.empty())
        for (const auto& d : ctx.store->devices())
            if (!d.fstype.empty() && !d.is_disk()) { selected_dev_ = d.path; break; }
    handle_keys();
    ImVec2 avail = ImGui::GetContentRegionAvail();
    if (viewer_ && doc_) {
        draw_viewer(ctx, avail.x, avail.y);
        return;
    }
    if (theme::Button("Terminal here", ImVec2(110, 0))) want_terminal_ = true;
    ImGui::SameLine();
    if (theme::Button("Refresh panes", ImVec2(110, 0))) for (auto& p : panes_) p.reload();
    ImGui::SameLine();
    ImGui::TextDisabled("Tab: switch pane   Up/Down: select   Enter: open   Backspace: parent   mounts default to read-only");
    if (!status_.empty()) ImGui::TextColored(ImVec4(0.7f, 0.1f, 0.1f, 1), "%s", status_.c_str());
    avail = ImGui::GetContentRegionAvail();
    float sidebar = 280, gap = ImGui::GetStyle().ItemSpacing.x;
    float pw = (avail.x - sidebar - gap * 2) / 2;
    draw_volumes(ctx, sidebar, avail.y);
    ImGui::SameLine();
    draw_pane(0, pw, avail.y);
    ImGui::SameLine();
    draw_pane(1, pw, avail.y);
}

}  // namespace mrm
