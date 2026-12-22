#include "installer.hpp"

#include <fcntl.h>
#include <imgui.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <regex>
#include <sstream>

#include <imgui_stdlib.h>
#include "file_manager.hpp"
#include "health.hpp"
#include "theme.hpp"

namespace fs = std::filesystem;

namespace mrm {

static const char* kLabel = "Master Recovery Manager";
static const char* kRelDir = "EFI/MasterRecovery";
static const char* kRelImage = "EFI/MasterRecovery/mrm-x64.efi";
static const char* kLoader = "\\EFI\\MasterRecovery\\mrm-x64.efi";
static const char* kTomlRel = "EFI/applefi/applefi.toml";

static std::string lower(std::string s) {
    for (auto& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

SecureBootInfo detect_secure_boot() {
    SecureBootInfo sb;
    if (g_demo) {
        sb.efi = sb.known = sb.enabled = true;  // demo shows the warning path
        return sb;
    }
    std::error_code ec;
    fs::path dir = "/sys/firmware/efi/efivars";
    sb.efi = fs::is_directory("/sys/firmware/efi", ec);
    if (!fs::is_directory(dir, ec)) return sb;
    for (const auto& e : fs::directory_iterator(dir, ec)) {
        if (e.path().filename().string().rfind("SecureBoot-", 0) != 0) continue;
        std::ifstream f(e.path(), std::ios::binary);
        char b[8] = {0};
        f.read(b, 5);
        if (f.gcount() >= 5) {
            sb.known = true;
            sb.enabled = b[4] == 1;
        }
    }
    return sb;
}

// ------------------------------------------------------------ boot entries

struct DemoEfi {
    std::vector<BootEntry> entries = {
        {"0001", "Windows Boot Manager", "\\EFI\\Microsoft\\Boot\\bootmgfw.efi", true, false},
        {"0000", "UEFI: Demo NVMe", "", true, false}};
    std::string next;
};
static DemoEfi g_demo_efi;

static std::string norm_path(std::string p) {
    std::replace(p.begin(), p.end(), '/', '\\');
    return lower(p);
}

static void list_entries(std::vector<BootEntry>& out, std::string& next) {
    out.clear();
    next.clear();
    if (g_demo) {
        out = g_demo_efi.entries;
        next = g_demo_efi.next;
        return;
    }
    std::string txt;
    if (run_command({"efibootmgr", "-v"}, &txt) != 0) return;
    std::istringstream ss(txt);
    std::string line;
    static const std::regex re("^Boot([0-9A-Fa-f]{4})(\\*?)\\s+(.*)$");
    while (std::getline(ss, line)) {
        std::smatch m;
        if (line.rfind("BootNext:", 0) == 0) next = line.substr(line.find(':') + 2);
        else if (std::regex_match(line, m, re)) {
            BootEntry e;
            e.num = m[1];
            e.active = m[2].length() > 0;
            std::string rest = m[3];
            size_t tab = rest.find('\t');
            e.label = rest.substr(0, tab);
            e.path = tab == std::string::npos ? "" : rest.substr(tab + 1);
            e.ours = e.label == kLabel || norm_path(e.path).find("\\efi\\masterrecovery\\mrm-x64.efi") != std::string::npos;
            out.push_back(e);
        }
    }
}

static int sysfs_partnum(const std::string& name) {
    std::ifstream f("/sys/class/block/" + name + "/partition");
    int n = 0;
    if (f >> n) return n;
    size_t i = name.size();
    while (i > 0 && std::isdigit((unsigned char)name[i - 1])) --i;
    return i < name.size() ? atoi(name.c_str() + i) : 1;
}

// ------------------------------------------------------------ guarded file ops

static bool path_allowed(const fs::path& esp, const fs::path& p) {
    std::string e = lower(esp.lexically_normal().string());
    if (!e.empty() && e.back() == '/') e.pop_back();
    std::string q = lower(p.lexically_normal().string());
    std::string dir = e + "/efi/masterrecovery/";
    std::string toml = e + "/efi/applefi/applefi.toml";
    return q.rfind(dir, 0) == 0 || q == toml || q == toml + ".mrm-tmp";
}

static void fsync_dir(const fs::path& d) {
    int fd = ::open(d.c_str(), O_RDONLY | O_DIRECTORY);
    if (fd >= 0) {
        ::fsync(fd);
        ::close(fd);
    }
}

static int write_atomic(const fs::path& esp, const fs::path& dst, const std::string& data, std::string& err) {
    if (!path_allowed(esp, dst)) { err = "refusing to write outside the MRM-owned paths: " + dst.string(); return 1; }
    std::error_code ec;
    fs::create_directories(dst.parent_path(), ec);
    fs::path tmp = dst.string() + ".mrm-tmp";
    int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) { err = tmp.string() + ": " + strerror(errno); return errno; }
    size_t off = 0;
    int rc = 0;
    while (off < data.size()) {
        ssize_t n = ::write(fd, data.data() + off, data.size() - off);
        if (n < 0) { if (errno == EINTR) continue; rc = errno; break; }
        off += (size_t)n;
    }
    if (rc == 0 && ::fsync(fd) != 0) rc = errno;
    ::close(fd);
    if (rc == 0 && ::rename(tmp.c_str(), dst.c_str()) != 0) rc = errno;
    if (rc) { ::unlink(tmp.c_str()); err = std::string(strerror(rc)); return rc; }
    fsync_dir(dst.parent_path());
    return 0;
}

static int atomic_copy(const fs::path& esp, const std::string& src, const fs::path& dst, StepCtx& c) {
    if (!path_allowed(esp, dst)) { c.output = "refusing to write outside the MRM-owned paths"; return 1; }
    struct stat st;
    if (stat(src.c_str(), &st) != 0) { c.output = src + ": " + strerror(errno); return errno; }
    std::error_code ec;
    fs::create_directories(dst.parent_path(), ec);
    auto sp = fs::space(dst.parent_path(), ec);
    unsigned long long existing = fs::exists(dst, ec) ? (unsigned long long)fs::file_size(dst, ec) : 0;
    if (!ec && sp.available + existing < (unsigned long long)st.st_size + 65536ull) {
        c.output = "Not enough free space on the ESP: need " + std::to_string(st.st_size / 1048576 + 1) + " MiB, free " +
                   std::to_string(sp.available / 1048576) + " MiB";
        return 28;
    }
    int in = ::open(src.c_str(), O_RDONLY);
    if (in < 0) { c.output = src + ": " + strerror(errno); return errno; }
    fs::path tmp = dst.string() + ".tmp";  // mrm-x64.efi.tmp
    int out = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (out < 0) { int e = errno; c.output = tmp.string() + ": " + strerror(e); ::close(in); return e; }
    std::vector<char> buf(1 << 20);
    unsigned long long done = 0;
    int rc = 0;
    for (;;) {
        ssize_t n = ::read(in, buf.data(), buf.size());
        if (n < 0) { if (errno == EINTR) continue; rc = errno; break; }
        if (n == 0) break;
        ssize_t off = 0;
        while (off < n) {
            ssize_t w = ::write(out, buf.data() + off, (size_t)(n - off));
            if (w < 0) { if (errno == EINTR) continue; rc = errno; break; }
            off += w;
        }
        if (rc) break;
        done += (unsigned long long)n;
        c.set_progress((float)done / (float)std::max<long long>(1, st.st_size));
    }
    if (rc == 0 && ::fsync(out) != 0) rc = errno;
    ::close(in);
    ::close(out);
    if (rc == 0 && ::rename(tmp.c_str(), dst.c_str()) != 0) rc = errno;
    if (rc) { ::unlink(tmp.c_str()); c.output = std::string("copy failed: ") + strerror(rc); }
    else { fsync_dir(dst.parent_path()); c.output = "Installed " + std::to_string(done) + " bytes"; }
    log_internal("atomic-install " + shell_quote(src) + " -> " + shell_quote(dst.string()) + " (tmp, fsync, rename)", rc, rc ? strerror(rc) : "");
    return rc;
}

// ------------------------------------------------------------ applefi.toml

struct TomlBlock { size_t begin, end; };

static std::string toml_path_of(const std::string& block) {
    static const std::regex re("^\\s*path\\s*=\\s*(?:'([^']*)'|\"([^\"]*)\")", std::regex::icase);
    std::istringstream ss(block);
    std::string l;
    while (std::getline(ss, l)) {
        if (!l.empty() && l.back() == '\r') l.pop_back();
        std::smatch m;
        if (std::regex_search(l, m, re)) return m[1].matched ? m[1].str() : m[2].str();
    }
    return "";
}

static std::vector<TomlBlock> toml_entry_blocks(const std::string& t) {
    std::vector<TomlBlock> v;
    size_t pos = 0;
    std::vector<size_t> heads;
    while (pos < t.size()) {
        size_t eol = t.find('\n', pos);
        std::string line = t.substr(pos, (eol == std::string::npos ? t.size() : eol) - pos);
        size_t a = line.find_first_not_of(" \t");
        if (a != std::string::npos && line[a] == '[') heads.push_back(pos);
        pos = eol == std::string::npos ? t.size() : eol + 1;
    }
    for (size_t i = 0; i < heads.size(); ++i) {
        size_t end = i + 1 < heads.size() ? heads[i + 1] : t.size();
        std::string head = t.substr(heads[i], t.find('\n', heads[i]) - heads[i]);
        if (head.find("[[entry]]") != std::string::npos) v.push_back({heads[i], end});
    }
    return v;
}

static bool toml_has_ours(const std::string& t) {
    for (auto b : toml_entry_blocks(t))
        if (norm_path(toml_path_of(t.substr(b.begin, b.end - b.begin))) == norm_path(kLoader)) return true;
    return false;
}

static std::string read_all(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

static int toml_install(const fs::path& esp, StepCtx& c) {
    fs::path p = esp / kTomlRel;
    std::error_code ec;
    std::string t = fs::exists(p, ec) ? read_all(p) : "";
    if (toml_has_ours(t)) { c.output = "applefi.toml already contains the Recovery entry - no change"; log_internal("applefi.toml: entry already present", 0); return 0; }
    bool crlf = t.find("\r\n") != std::string::npos;
    std::string nl = crlf ? "\r\n" : "\n";
    std::string add;
    if (!t.empty() && t.back() != '\n') add += nl;
    if (!t.empty()) add += nl;
    add += "[[entry]]" + nl + "name = \"Recovery\"" + nl + "path = '" + kLoader + "'" + nl + "icon = \"generic\"" + nl;
    std::string err;
    int rc = write_atomic(esp, p, t + add, err);
    c.output = rc ? err : "Appended Recovery entry to " + p.string();
    log_internal("append [[entry]] Recovery to " + shell_quote(p.string()), rc, err);
    return rc;
}

static int toml_uninstall(const fs::path& esp, StepCtx& c) {
    fs::path p = esp / kTomlRel;
    std::error_code ec;
    if (!fs::exists(p, ec)) { c.output = "applefi.toml not present - nothing to remove"; return 0; }
    std::string t = read_all(p);
    auto blocks = toml_entry_blocks(t);
    bool changed = false;
    for (auto it = blocks.rbegin(); it != blocks.rend(); ++it) {
        if (norm_path(toml_path_of(t.substr(it->begin, it->end - it->begin))) != norm_path(kLoader)) continue;
        size_t b = it->begin;
        if (b >= 2 && t[b - 1] == '\n') {  // swallow the single blank line that separated the block
            size_t nb = b - 1;
            if (nb > 0 && t[nb - 1] == '\r') --nb;
            if (nb > 0 && t[nb - 1] == '\n') b = nb;
        }
        t.erase(b, it->end - b);
        changed = true;
    }
    if (!changed) { c.output = "no matching entry in applefi.toml"; return 0; }
    std::string err;
    int rc = write_atomic(esp, p, t, err);
    c.output = rc ? err : "Removed the Recovery entry from applefi.toml";
    log_internal("remove [[entry]] " + std::string(kLoader) + " from " + shell_quote(p.string()), rc, err);
    return rc;
}

// ------------------------------------------------------------ installer

const Device* Installer::esp(AppContext& ctx) const {
    auto c = ctx.store->esp_candidates();
    for (auto* d : c)
        if (d->path == esp_dev_) return d;
    return c.empty() ? nullptr : c[0];
}

bool Installer::installed(const Device& e) const {
    if (e.mountpoint.empty()) return false;
    std::error_code ec;
    return fs::exists(fs::path(e.mountpoint) / kRelImage, ec);
}

void Installer::refresh(AppContext& ctx) {
    sb_ = detect_secure_boot();
    if (sb_.efi || g_demo) list_entries(entries_, boot_next_);
    if (image_path_.empty()) image_path_ = g_demo ? DeviceStore::demo_image_path() : "/run/mrm/mrm-x64.efi";
    auto c = ctx.store->esp_candidates();
    if (esp_dev_.empty() && !c.empty()) esp_dev_ = c[0]->path;
    inited_ = true;
}

std::string Installer::summary_line(AppContext& ctx) const {
    const Device* e = esp(ctx);
    if (!e) return "No EFI System Partition detected";
    std::string s = "ESP: " + e->path + " (" + e->size + ", " + (e->mountpoint.empty() ? "not mounted" : "mounted at " + e->mountpoint) + ")";
    if (!e->mountpoint.empty()) s += installed(*e) ? " - MRM installed" : " - MRM not installed";
    return s;
}

ActionPlan Installer::plan_boot_next(const std::string& num) {
    ActionPlan p;
    p.title = "Boot into Master Recovery Manager once (BootNext)";
    std::vector<std::string> argv = {"efibootmgr", "-n", num};
    PlanStep s{"Set BootNext (BootOrder is not changed)", join_cmdline(argv), [argv](StepCtx& c) {
                   if (g_demo) g_demo_efi.next = argv[2];
                   return run_command(argv, &c.output, true);
               }};
    p.steps.push_back(s);
    return p;
}

static PlanStep mount_esp_step(AppContext& ctx, const Device& esp, fs::path& esp_mp, bool& we_mounted) {
    PlanStep s;
    std::string mp;
    std::vector<std::string> argv;
    if (esp.mountpoint.empty()) {
        mp = mount_root() + "/mrm-esp";
        argv = {"mount", "-t", "vfat", "-o", "rw,nodev,nosuid,noexec,iocharset=utf8,flush", esp.path, mp};
        we_mounted = true;
        s.title = "Mount the ESP read-write (explicit, for this operation only)";
        s.preview = join_cmdline({"mkdir", "-p", mp}) + "\n" + join_cmdline(argv);
        s.run = [argv, mp](StepCtx& c) {
            int rc = run_command({"mkdir", "-p", mp}, &c.output);
            return rc ? rc : run_command(argv, &c.output, true);
        };
    } else {
        mp = esp.mountpoint;
        if (ctx.store->is_rw_mounted(esp)) {
            s.title = "ESP already mounted read-write";
            s.preview = "(no command) " + mp + " is already read-write";
            s.run = [](StepCtx&) { return 0; };
        } else {
            argv = {"mount", "-o", "remount,rw", mp};
            s.title = "Remount the ESP read-write (explicit, for this operation only)";
            s.preview = join_cmdline(argv);
            s.run = [argv](StepCtx& c) { return run_command(argv, &c.output, true); };
        }
    }
    esp_mp = mp;
    return s;
}

ActionPlan Installer::plan_install(AppContext& ctx, const Device& e) {
    ActionPlan plan;
    plan.title = "Install Master Recovery Manager to the ESP";
    if (!sb_.efi && !g_demo) { plan.blocked_reason = "This system was not booted via UEFI (no /sys/firmware/efi); efibootmgr cannot register a boot entry."; return plan; }
    std::string why;
    if (ctx.health->is_critical(e.disk_path, &why)) { plan.blocked_reason = "Disk " + e.disk_path + " has critical SMART failures (" + why + "); read-write access is blocked."; return plan; }
    struct stat st;
    if (stat(image_path_.c_str(), &st) != 0) { plan.blocked_reason = "Image source not found: " + image_path_; return plan; }
    if (sb_.enabled) plan.warnings.push_back("Secure Boot is ENABLED. mrm-x64.efi is unsigned, so the firmware will refuse to launch it until Secure Boot is disabled or the image is signed with an enrolled key.");
    plan.warnings.push_back("Never touched: \\EFI\\BOOT\\BOOTX64.EFI, \\EFI\\Microsoft, other distro folders. BootOrder is not changed.");

    fs::path mp;
    bool we_mounted = false;
    plan.steps.push_back(mount_esp_step(ctx, e, mp, we_mounted));
    fs::path dst = mp / kRelImage;
    std::string src = image_path_;
    plan.steps.push_back({"Copy image atomically", "copy " + src + " -> " + dst.string() + ".tmp\nfsync()\nrename -> " + dst.string(),
                          [mp, src, dst](StepCtx& c) { return atomic_copy(mp, src, dst, c); }});

    std::string disk = e.disk_path;
    int partnum = sysfs_partnum(e.name);
    if (g_demo) partnum = 1;
    std::vector<std::string> create = {"efibootmgr", "--create-only", "--disk", disk, "--part", std::to_string(partnum),
                                       "--label", kLabel, "--loader", kLoader};
    bool have = std::any_of(entries_.begin(), entries_.end(), [](const BootEntry& b) { return b.ours; });
    plan.steps.push_back({"Register UEFI boot entry (BootOrder untouched)",
                          have ? "(entry already registered - skipped)\n" + join_cmdline(create) : join_cmdline(create),
                          [create](StepCtx& c) {
                              std::vector<BootEntry> now;
                              std::string next;
                              list_entries(now, next);
                              if (std::any_of(now.begin(), now.end(), [](const BootEntry& b) { return b.ours; })) {
                                  c.output = "Boot entry already present - not creating a duplicate";
                                  return 0;
                              }
                              if (g_demo) g_demo_efi.entries.push_back({"0003", kLabel, kLoader, true, true});
                              return run_command(create, &c.output, true);
                          }});
    plan.steps.push_back({"Add \\EFI\\applefi\\applefi.toml entry (idempotent)",
                          "append to " + (mp / kTomlRel).string() + " unless a path = '" + kLoader + "' entry exists (case-insensitive):\n[[entry]]\nname = \"Recovery\"\npath = '" + kLoader + "'\nicon = \"generic\"",
                          [mp](StepCtx& c) { return toml_install(mp, c); }});
    plan.steps.push_back({"Flush to disk", "sync", [](StepCtx& c) { return run_command({"sync"}, &c.output); }});
    if (we_mounted)
        plan.steps.push_back({"Unmount the ESP", join_cmdline({"umount", mp.string()}),
                              [mp](StepCtx& c) { return run_command({"umount", mp.string()}, &c.output, true); }});
    AppContext* cx = &ctx;
    plan.on_done = [this, cx](bool) { cx->store->refresh(); refresh(*cx); };
    return plan;
}

ActionPlan Installer::plan_uninstall(AppContext& ctx, const Device& e) {
    ActionPlan plan;
    plan.title = "Uninstall Master Recovery Manager from the ESP";
    std::string why;
    if (ctx.health->is_critical(e.disk_path, &why)) { plan.blocked_reason = "Disk " + e.disk_path + " has critical SMART failures; read-write access is blocked."; return plan; }
    fs::path mp;
    bool we_mounted = false;
    plan.steps.push_back(mount_esp_step(ctx, e, mp, we_mounted));
    for (const auto& b : entries_)
        if (b.ours) {
            std::vector<std::string> argv = {"efibootmgr", "-B", "-b", b.num};
            std::string num = b.num;
            plan.steps.push_back({"Remove UEFI boot entry Boot" + b.num, join_cmdline(argv), [argv, num](StepCtx& c) {
                                      if (g_demo) {
                                          auto& v = g_demo_efi.entries;
                                          v.erase(std::remove_if(v.begin(), v.end(), [&](const BootEntry& x) { return x.num == num; }), v.end());
                                          if (g_demo_efi.next == num) g_demo_efi.next.clear();
                                      }
                                      return run_command(argv, &c.output, true);
                                  }});
        }
    plan.steps.push_back({"Remove the Recovery block from applefi.toml", "remove the [[entry]] block whose path = '" + std::string(kLoader) + "' from " + (mp / kTomlRel).string(),
                          [mp](StepCtx& c) { return toml_uninstall(mp, c); }});
    fs::path dir = mp / kRelDir;
    plan.steps.push_back({"Delete \\EFI\\MasterRecovery", "rm -rf " + shell_quote(dir.string()), [mp, dir](StepCtx& c) {
                              if (lower(dir.lexically_normal().string()) != lower((mp / "EFI/MasterRecovery").lexically_normal().string())) { c.output = "path guard failed"; return 1; }
                              std::error_code ec;
                              fs::remove_all(dir, ec);
                              log_internal("rm -rf " + shell_quote(dir.string()), ec ? ec.value() : 0, ec.message());
                              if (ec) { c.output = ec.message(); return ec.value(); }
                              c.output = "Removed " + dir.string();
                              return 0;
                          }});
    plan.steps.push_back({"Flush to disk", "sync", [](StepCtx& c) { return run_command({"sync"}, &c.output); }});
    if (we_mounted)
        plan.steps.push_back({"Unmount the ESP", join_cmdline({"umount", mp.string()}),
                              [mp](StepCtx& c) { return run_command({"umount", mp.string()}, &c.output, true); }});
    AppContext* cx = &ctx;
    plan.on_done = [this, cx](bool) { cx->store->refresh(); refresh(*cx); };
    return plan;
}

void Installer::draw(AppContext& ctx) {
    if (!inited_) refresh(ctx);
    theme::Heading("Internal Drive Installer");
    ImGui::TextWrapped("Installs this recovery image on the internal EFI System Partition as \\EFI\\MasterRecovery\\mrm-x64.efi, registers a UEFI boot entry without changing BootOrder, and adds a Recovery entry to applEFI.");
    ImGui::Spacing();
    if (!sb_.efi && !g_demo) {
        ImGui::PushStyleColor(ImGuiCol_Text, theme::Col4(0xB00020));
        ImGui::TextWrapped("Not booted via UEFI: boot entries cannot be registered.");
        ImGui::PopStyleColor();
    } else if (sb_.enabled) {
        ImGui::PushStyleColor(ImGuiCol_Text, theme::Col4(0xB00020));
        ImGui::TextWrapped("WARNING: Secure Boot is ENABLED. The recovery image is not signed with a key your firmware trusts; it will not boot until Secure Boot is disabled or the image is signed.");
        ImGui::PopStyleColor();
    } else if (sb_.known) {
        ImGui::TextColored(theme::Col4(0x0A7A20), "Secure Boot: disabled");
    } else {
        ImGui::TextDisabled("Secure Boot state could not be read.");
    }
    ImGui::Spacing();
    auto cands = ctx.store->esp_candidates();
    const Device* e = esp(ctx);
    if (!e) {
        ImGui::TextWrapped("No FAT32 EFI System Partition was found.");
        return;
    }
    if (ImGui::BeginCombo("EFI System Partition", (e->path + "  " + e->label + "  " + e->size).c_str())) {
        for (auto* c : cands)
            if (ImGui::Selectable((c->path + "  " + c->label + "  " + c->size + "  on " + c->disk_path).c_str(), c->path == e->path)) esp_dev_ = c->path;
        ImGui::EndCombo();
    }
    ImGui::Text("Status: %s", summary_line(ctx).c_str());
    if (!e->mountpoint.empty()) {
        std::error_code ec;
        auto sp = fs::space(e->mountpoint, ec);
        if (!ec) ImGui::Text("Free space: %llu MiB", (unsigned long long)(sp.available / 1048576));
    } else {
        ImGui::TextDisabled("Mount the ESP (File Manager, read-only) to inspect free space and any existing installation. Install mounts it read-write for the operation only.");
    }
    ImGui::InputText("Image source", &image_path_);
    struct stat st;
    if (stat(image_path_.c_str(), &st) == 0) ImGui::TextDisabled("Source size: %.1f MiB", st.st_size / 1048576.0);
    else ImGui::TextColored(ImVec4(0.7f, 0.1f, 0.1f, 1), "Source file not found");
    ImGui::Spacing();
    theme::Heading("Firmware boot entries");
    if (entries_.empty()) ImGui::TextDisabled("(none listed)");
    bool busy = ctx.runner->busy() || ctx.dialog->active();
    for (const auto& b : entries_) {
        ImGui::PushID(b.num.c_str());
        ImGui::Text("Boot%s%s  %s", b.num.c_str(), b.active ? "*" : " ", b.label.c_str());
        if (b.ours) {
            ImGui::SameLine();
            if (theme::Button("Boot once (BootNext)...", ImVec2(0, 0), !busy)) ctx.dialog->request(plan_boot_next(b.num));
        }
        ImGui::PopID();
    }
    if (!boot_next_.empty()) ImGui::TextDisabled("BootNext is set to %s", boot_next_.c_str());
    ImGui::Spacing();
    bool have = std::any_of(entries_.begin(), entries_.end(), [](const BootEntry& b) { return b.ours; });
    if (theme::Button("Install / Update...", ImVec2(150, 0), !busy)) ctx.dialog->request(plan_install(ctx, *e));
    ImGui::SameLine();
    if (theme::Button("Uninstall...", ImVec2(120, 0), !busy && (have || installed(*e) || e->mountpoint.empty())))
        ctx.dialog->request(plan_uninstall(ctx, *e));
    ImGui::SameLine();
    if (theme::Button("Refresh", ImVec2(90, 0), !busy)) { ctx.store->refresh(); refresh(ctx); }
}

}  // namespace mrm
