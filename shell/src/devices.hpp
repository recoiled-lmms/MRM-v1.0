#pragma once
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace mrm {

struct Device {
    std::string name, path, fstype, label, uuid, size, mountpoint, type, parttype, pkname, model;
    std::string disk_path;  // parent whole-disk path (itself for disks)
    bool ro = false;
    int depth = 0;
    bool is_disk() const { return type == "disk"; }
    bool is_esp() const;
    std::string title() const;  // "name  label"
};

struct OsInstall {
    std::string os, device, detail;
    bool verified = false;
};

bool mountpoint_is_rw(const std::string& mp);  // parses /proc/self/mounts

class DeviceStore {
public:
    void refresh();  // lsblk --json (or the mock data in --demo)
    const std::vector<Device>& devices() const { return devices_; }
    const Device* find(const std::string& path) const;
    std::vector<const Device*> esp_candidates() const;
    std::vector<OsInstall> detect_os() const;
    const std::string& error() const { return error_; }

    bool is_rw_mounted(const Device& d) const;

    // demo bookkeeping (mount state lives here since nothing really mounts)
    void demo_set_mount(const std::string& dev, const std::string& mp, bool rw);
    void demo_clear_mount(const std::string& dev);
    static std::string demo_root();        // /tmp/mrm-demo
    static std::string demo_image_path();  // fake mrm-x64.efi used as installer source

private:
    void demo_init();
    std::vector<Device> devices_;
    std::string error_;
    std::map<std::string, std::pair<std::string, bool>> demo_mounts_;
    bool demo_ready_ = false;
};

// Fills a demo mountpoint with sample files (LF/CRLF text, binary, OS markers).
void demo_populate_volume(const std::string& mp, const Device& d);

}  // namespace mrm
