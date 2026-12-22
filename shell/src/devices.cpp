#include "devices.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <sstream>

#include "cmd_log.hpp"

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace mrm {

static const char* kEspGuid = "c12a7328-f81f-11d2-ba4b-00a0c93ec93b";

static std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    return s;
}

bool Device::is_esp() const {
    if (type != "part" || fstype != "vfat") return false;
    return lower(parttype) == kEspGuid;
}

std::string Device::title() const { return label.empty() ? name : name + "  " + label; }

static std::string jstr(const json& j, const char* k) {
    auto it = j.find(k);
    if (it == j.end() || it->is_null()) return "";
    if (it->is_string()) return it->get<std::string>();
    if (it->is_boolean()) return it->get<bool>() ? "1" : "0";
    if (it->is_number_integer()) return std::to_string(it->get<long long>());
    return it->dump();
}

static void walk(const json& node, const std::string& disk_path, int depth, std::vector<Device>& out) {
    Device d;
    d.name = jstr(node, "name");
    d.path = jstr(node, "path");
    if (d.path.empty()) d.path = "/dev/" + d.name;
    d.fstype = jstr(node, "fstype");
    d.label = jstr(node, "label");
    d.uuid = jstr(node, "uuid");
    d.size = jstr(node, "size");
    d.mountpoint = jstr(node, "mountpoint");
    if (d.mountpoint == "[SWAP]") d.mountpoint.clear();
    d.type = jstr(node, "type");
    d.parttype = jstr(node, "parttype");
    d.pkname = jstr(node, "pkname");
    d.model = jstr(node, "model");
    std::string ro = jstr(node, "ro");
    d.ro = (ro == "1" || ro == "true");
    d.depth = depth;
    d.disk_path = (d.type == "disk") ? d.path : disk_path;
    bool skip = d.type == "loop" || d.type == "rom" || d.name.rfind("ram", 0) == 0 || d.name.rfind("zram", 0) == 0;
    if (!skip) out.push_back(d);
    auto ch = node.find("children");
    if (!skip && ch != node.end() && ch->is_array())
        for (const auto& c : *ch) walk(c, d.disk_path, depth + 1, out);
}

std::string DeviceStore::demo_root() { return "/tmp/mrm-demo"; }
std::string DeviceStore::demo_image_path() { return demo_root() + "/mrm-x64.efi"; }

static const char* kDemoJson = R"JSON({"blockdevices":[
{"name":"nvme0n1","path":"/dev/nvme0n1","fstype":null,"label":null,"uuid":null,"size":"476.9G","mountpoint":null,"ro":false,"type":"disk","parttype":null,"pkname":null,"model":"Demo NVMe 512GB","children":[
 {"name":"nvme0n1p1","path":"/dev/nvme0n1p1","fstype":"vfat","label":"SYSTEM","uuid":"ABCD-1234","size":"260M","mountpoint":null,"ro":false,"type":"part","parttype":"c12a7328-f81f-11d2-ba4b-00a0c93ec93b","pkname":"nvme0n1","model":null},
 {"name":"nvme0n1p2","path":"/dev/nvme0n1p2","fstype":null,"label":null,"uuid":null,"size":"16M","mountpoint":null,"ro":false,"type":"part","parttype":"e3c9e316-0b5c-4db8-817d-f92df00215ae","pkname":"nvme0n1","model":null},
 {"name":"nvme0n1p3","path":"/dev/nvme0n1p3","fstype":"ntfs","label":"Windows","uuid":"5A3C1F2E7B","size":"475.4G","mountpoint":null,"ro":false,"type":"part","parttype":"ebd0a0a2-b9e5-4433-87c0-68b6b72699c7","pkname":"nvme0n1","model":null},
 {"name":"nvme0n1p4","path":"/dev/nvme0n1p4","fstype":"ntfs","label":"Recovery","uuid":"6B4D2A3F8C","size":"1.2G","mountpoint":null,"ro":false,"type":"part","parttype":"de94bba4-06d1-4d40-a16a-bfd50179d6ac","pkname":"nvme0n1","model":null}]},
{"name":"sda","path":"/dev/sda","fstype":null,"label":null,"uuid":null,"size":"14.9G","mountpoint":null,"ro":false,"type":"disk","parttype":null,"pkname":null,"model":"Demo USB Stick","children":[
 {"name":"sda1","path":"/dev/sda1","fstype":"exfat","label":"EXPORT","uuid":"1111-2222","size":"14.9G","mountpoint":null,"ro":false,"type":"part","parttype":"ebd0a0a2-b9e5-4433-87c0-68b6b72699c7","pkname":"sda","model":null}]},
{"name":"sdb","path":"/dev/sdb","fstype":null,"label":null,"uuid":null,"size":"232.9G","mountpoint":null,"ro":false,"type":"disk","parttype":null,"pkname":null,"model":"Demo Mac SSD","children":[
 {"name":"sdb1","path":"/dev/sdb1","fstype":"vfat","label":"EFI","uuid":"EEEE-0001","size":"200M","mountpoint":null,"ro":false,"type":"part","parttype":"c12a7328-f81f-11d2-ba4b-00a0c93ec93b","pkname":"sdb","model":null},
 {"name":"sdb2","path":"/dev/sdb2","fstype":"apfs","label":"Macintosh HD","uuid":"7F0A-APFS","size":"232.4G","mountpoint":null,"ro":false,"type":"part","parttype":"7c3457ef-0000-11aa-aa11-00306543ecac","pkname":"sdb","model":null}]},
{"name":"sdc","path":"/dev/sdc","fstype":null,"label":null,"uuid":null,"size":"931.5G","mountpoint":null,"ro":false,"type":"disk","parttype":null,"pkname":null,"model":"Demo Linux HDD","children":[
 {"name":"sdc1","path":"/dev/sdc1","fstype":"ext4","label":"alpine-root","uuid":"aaaa-bbbb","size":"100G","mountpoint":null,"ro":false,"type":"part","parttype":"0fc63daf-8483-4772-8e79-3d69d8477de4","pkname":"sdc","model":null},
 {"name":"sdc2","path":"/dev/sdc2","fstype":"btrfs","label":"data","uuid":"cccc-dddd","size":"500G","mountpoint":null,"ro":false,"type":"part","parttype":"0fc63daf-8483-4772-8e79-3d69d8477de4","pkname":"sdc","model":null},
 {"name":"sdc3","path":"/dev/sdc3","fstype":"xfs","label":"archive","uuid":"eeee-ffff","size":"331.5G","mountpoint":null,"ro":false,"type":"part","parttype":"0fc63daf-8483-4772-8e79-3d69d8477de4","pkname":"sdc","model":null}]}
]})JSON";

static void write_file(const fs::path& p, const std::string& data) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    std::ofstream(p, std::ios::binary) << data;
}

void DeviceStore::demo_init() {
    if (demo_ready_) return;
    demo_ready_ = true;
    fs::path esp = fs::path(demo_root()) / "esp";
    write_file(esp / "EFI/BOOT/BOOTX64.EFI", "demo-fallback-loader");
    write_file(esp / "EFI/Microsoft/Boot/bootmgfw.efi", "demo-windows-boot-manager");
    write_file(esp / "EFI/applefi/applefi.toml",
               "[[entry]]\nname = \"Windows\"\npath = '\\EFI\\Microsoft\\Boot\\bootmgfw.efi'\nicon = \"windows\"\n");
    std::string img(4 << 20, 'M');
    write_file(demo_image_path(), img);
    demo_mounts_["/dev/nvme0n1p1"] = {esp.string(), true};
}

void DeviceStore::demo_set_mount(const std::string& dev, const std::string& mp, bool rw) {
    demo_mounts_[dev] = {mp, rw};
}
void DeviceStore::demo_clear_mount(const std::string& dev) { demo_mounts_.erase(dev); }

void DeviceStore::refresh() {
    devices_.clear();
    error_.clear();
    std::string out;
    if (g_demo) {
        demo_init();
        out = kDemoJson;
    } else {
        int rc = run_command({"lsblk", "--json", "-o",
                              "NAME,PATH,FSTYPE,LABEL,UUID,SIZE,MOUNTPOINT,RO,TYPE,PARTTYPE,PKNAME,MODEL"},
                             &out);
        if (rc != 0 && out.empty()) {
            error_ = "lsblk failed (exit " + std::to_string(rc) + ")";
            return;
        }
    }
    try {
        json j = json::parse(out);
        for (const auto& b : j.at("blockdevices")) walk(b, "", 0, devices_);
    } catch (const std::exception& e) {
        error_ = std::string("could not parse lsblk output: ") + e.what();
    }
    if (g_demo)
        for (auto& d : devices_) {
            auto it = demo_mounts_.find(d.path);
            if (it != demo_mounts_.end()) d.mountpoint = it->second.first;
        }
}

const Device* DeviceStore::find(const std::string& path) const {
    for (const auto& d : devices_)
        if (d.path == path) return &d;
    return nullptr;
}

std::vector<const Device*> DeviceStore::esp_candidates() const {
    std::vector<const Device*> r;
    for (const auto& d : devices_)
        if (d.is_esp()) r.push_back(&d);
    if (r.empty())
        for (const auto& d : devices_) {
            std::string l = lower(d.label);
            if (d.type == "part" && d.fstype == "vfat" && (l == "efi" || l == "esp" || l == "system")) r.push_back(&d);
        }
    return r;
}

bool mountpoint_is_rw(const std::string& mp) {
    std::ifstream f("/proc/self/mounts");
    std::string line;
    bool rw = false;
    while (std::getline(f, line)) {
        std::istringstream ss(line);
        std::string dev, m, type, opts;
        ss >> dev >> m >> type >> opts;
        if (m == mp) rw = (("," + opts + ",").find(",rw,") != std::string::npos);  // last match wins
    }
    return rw;
}

bool DeviceStore::is_rw_mounted(const Device& d) const {
    if (d.mountpoint.empty()) return false;
    if (g_demo) {
        auto it = demo_mounts_.find(d.path);
        return it != demo_mounts_.end() && it->second.second;
    }
    return mountpoint_is_rw(d.mountpoint);
}

static std::string read_text(const fs::path& p) {
    std::ifstream f(p);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

static std::string plist_value(const std::string& txt, const std::string& key) {
    size_t k = txt.find("<key>" + key + "</key>");
    if (k == std::string::npos) return "";
    size_t s = txt.find("<string>", k);
    size_t e = txt.find("</string>", s);
    if (s == std::string::npos || e == std::string::npos) return "";
    return txt.substr(s + 8, e - s - 8);
}

std::vector<OsInstall> DeviceStore::detect_os() const {
    std::vector<OsInstall> r;
    std::error_code ec;
    for (const auto& d : devices_) {
        if (d.fstype.empty() || d.type == "disk") continue;
        const std::string& fst = d.fstype;
        if (!d.mountpoint.empty() && fs::exists(d.mountpoint, ec)) {
            fs::path mp = d.mountpoint;
            if (fs::is_directory(mp / "Windows" / "System32", ec)) {
                r.push_back({"Windows", d.path, "Windows directory found on " + d.mountpoint, true});
                continue;
            }
            if (fs::exists(mp / "etc/os-release", ec)) {
                std::string name = "Linux";
                std::istringstream ss(read_text(mp / "etc/os-release"));
                std::string l;
                while (std::getline(ss, l))
                    if (l.rfind("PRETTY_NAME=", 0) == 0) {
                        name = l.substr(12);
                        name.erase(std::remove(name.begin(), name.end(), '"'), name.end());
                    }
                r.push_back({name, d.path, "os-release found on " + d.mountpoint, true});
                continue;
            }
            fs::path plist = mp / "System/Library/CoreServices/SystemVersion.plist";
            if (fs::exists(plist, ec)) {
                std::string t = read_text(plist);
                r.push_back({"macOS " + plist_value(t, "ProductVersion"), d.path,
                             "SystemVersion.plist found on " + d.mountpoint, true});
                continue;
            }
        }
        std::string l = lower(d.label);
        if ((fst == "ntfs" || fst == "ntfs3") && l != "recovery" && l.find("reserved") == std::string::npos)
            r.push_back({"Windows (probable)", d.path, "NTFS volume " + d.label + " - mount read-only to verify", false});
        else if (fst == "ext4" || fst == "btrfs" || fst == "xfs")
            r.push_back({"Linux (probable)", d.path, fst + " volume " + d.label + " - mount read-only to verify", false});
        else if (fst == "apfs" || fst == "hfsplus")
            r.push_back({"macOS (probable)", d.path, fst + " volume " + d.label + " - mount read-only to verify", false});
    }
    return r;
}

void demo_populate_volume(const std::string& mp, const Device& d) {
    fs::path p = mp;
    write_file(p / "README.txt", "Demo volume " + d.name + "\nThis file uses LF line endings.\nEdit it, then Save.\n");
    write_file(p / "notes-crlf.txt", "Windows style notes\r\nline two\r\nline three\r\n");
    std::string bin;
    for (int i = 0; i < 512; ++i) bin += static_cast<char>(i & 0xFF);
    write_file(p / "data.bin", bin);
    write_file(p / "docs/hello.txt", "hello from the demo volume\n");
    if (d.fstype == "ntfs") {
        std::error_code ec;
        fs::create_directories(p / "Windows/System32", ec);
        write_file(p / "Users/Demo/Documents/todo.txt", "buy milk\r\nfix boot\r\n");
    } else if (d.fstype == "apfs" || d.fstype == "hfsplus") {
        write_file(p / "System/Library/CoreServices/SystemVersion.plist",
                   "<plist><dict><key>ProductVersion</key><string>14.5</string></dict></plist>");
    } else if (d.fstype == "ext4" || d.fstype == "btrfs" || d.fstype == "xfs") {
        write_file(p / "etc/os-release", "PRETTY_NAME=\"Demo Linux 12\"\n");
    }
}

}  // namespace mrm
