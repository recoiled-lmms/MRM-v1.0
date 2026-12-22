#pragma once
#include <atomic>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "app_context.hpp"

namespace mrm {

struct DiskHealth {
    std::string path, model, serial, protocol;
    bool available = false;
    std::string error;
    int temp_c = -1;
    long long power_on_hours = -1;
    int wear_used_pct = -1;
    long long realloc = -1, pending = -1, uncorrectable = -1, media_errors = -1;
    int passed = -1;  // -1 unknown, 0 failed, 1 passed
    bool critical = false;
    bool warning = false;
    std::vector<std::string> reasons;
};

class HealthStore {
public:
    ~HealthStore();
    static bool parse_smartctl_json(const std::string& text, DiskHealth& out);
    DiskHealth scan_blocking(const std::string& disk);  // smartctl --json -a <disk>
    void scan_async(std::vector<std::string> disks);
    bool busy() const { return busy_.load(); }
    std::optional<DiskHealth> get(const std::string& disk) const;
    // Scans on demand if the disk was never scanned. True when SMART is critical.
    bool is_critical(const std::string& disk, std::string* why = nullptr);
    void draw(AppContext& ctx);

private:
    mutable std::mutex mu_;
    std::map<std::string, DiskHealth> cache_;
    std::thread th_;
    std::atomic<bool> busy_{false};
    std::string selected_;
};

}  // namespace mrm
