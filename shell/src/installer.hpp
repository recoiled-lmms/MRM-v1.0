#pragma once
#include <string>
#include <vector>

#include "app_context.hpp"
#include "cmd_log.hpp"
#include "devices.hpp"

namespace mrm {

struct SecureBootInfo {
    bool efi = false;      // booted via UEFI (efivars present)
    bool known = false;    // SecureBoot variable could be read
    bool enabled = false;
};
SecureBootInfo detect_secure_boot();

struct BootEntry {
    std::string num, label, path;
    bool active = false, ours = false;
};

class Installer {
public:
    void refresh(AppContext& ctx);  // EFI entries, secure boot, ESP state
    void draw(AppContext& ctx);
    std::string summary_line(AppContext& ctx) const;  // for the Hub
    bool secure_boot_enabled() const { return sb_.enabled; }

private:
    const Device* esp(AppContext& ctx) const;
    ActionPlan plan_install(AppContext& ctx, const Device& esp);
    ActionPlan plan_uninstall(AppContext& ctx, const Device& esp);
    ActionPlan plan_boot_next(const std::string& num);
    bool installed(const Device& esp) const;

    SecureBootInfo sb_;
    std::vector<BootEntry> entries_;
    std::string boot_next_;
    std::string esp_dev_;
    std::string image_path_;
    bool inited_ = false;
};

}  // namespace mrm
