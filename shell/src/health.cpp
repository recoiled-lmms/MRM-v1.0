#include "health.hpp"

#include <imgui.h>

#include <nlohmann/json.hpp>

#include "cmd_log.hpp"
#include "devices.hpp"
#include "theme.hpp"

using json = nlohmann::json;

namespace mrm {

static long long jint(const json& j, long long def = -1) {
    return j.is_number_integer() ? j.get<long long>() : (j.is_number() ? (long long)j.get<double>() : def);
}

bool HealthStore::parse_smartctl_json(const std::string& text, DiskHealth& h) {
    json j;
    try {
        j = json::parse(text);
    } catch (...) {
        h.error = "smartctl returned no JSON";
        return false;
    }
    h.model = j.value("model_name", j.value("device_model", std::string()));
    h.serial = j.value("serial_number", std::string());
    if (j.contains("device") && j["device"].is_object()) h.protocol = j["device"].value("protocol", std::string());
    if (h.model.empty() && h.serial.empty()) {
        std::string msg = "SMART data not available for this device";
        if (j.contains("smartctl") && j["smartctl"].contains("messages") && j["smartctl"]["messages"].is_array() &&
            !j["smartctl"]["messages"].empty())
            msg = j["smartctl"]["messages"][0].value("string", msg);
        h.error = msg;
        return false;
    }
    h.available = true;
    if (j.contains("smart_status") && j["smart_status"].contains("passed"))
        h.passed = j["smart_status"]["passed"].get<bool>() ? 1 : 0;
    if (j.contains("temperature") && j["temperature"].contains("current")) h.temp_c = (int)jint(j["temperature"]["current"]);
    if (j.contains("power_on_time") && j["power_on_time"].contains("hours")) h.power_on_hours = jint(j["power_on_time"]["hours"]);

    if (j.contains("nvme_smart_health_information_log")) {
        const auto& n = j["nvme_smart_health_information_log"];
        if (n.contains("percentage_used")) h.wear_used_pct = (int)jint(n["percentage_used"]);
        if (n.contains("media_errors")) h.media_errors = jint(n["media_errors"]);
        if (n.contains("temperature") && h.temp_c < 0) h.temp_c = (int)jint(n["temperature"]);
        if (n.contains("power_on_hours") && h.power_on_hours < 0) h.power_on_hours = jint(n["power_on_hours"]);
        long long cw = n.contains("critical_warning") ? jint(n["critical_warning"], 0) : 0;
        if (cw != 0) {
            h.critical = true;
            h.reasons.push_back("NVMe critical warning flags set (0x" + std::to_string(cw) + ")");
        }
        if (h.media_errors > 0) {
            h.critical = true;
            h.reasons.push_back(std::to_string(h.media_errors) + " media/data integrity errors");
        }
    }
    if (j.contains("ata_smart_attributes") && j["ata_smart_attributes"].contains("table")) {
        for (const auto& a : j["ata_smart_attributes"]["table"]) {
            long long id = jint(a.value("id", 0));
            long long raw = a.contains("raw") ? jint(a["raw"].value("value", 0)) : 0;
            long long norm = jint(a.value("value", 0));
            if (id == 5) h.realloc = raw;
            else if (id == 197) h.pending = raw;
            else if (id == 198) h.uncorrectable = raw;
            else if ((id == 177 || id == 231 || id == 233) && h.wear_used_pct < 0 && norm > 0 && norm <= 100)
                h.wear_used_pct = (int)(100 - norm);
        }
        if (h.pending > 0) {
            h.critical = true;
            h.reasons.push_back(std::to_string(h.pending) + " pending (unstable) sectors");
        }
        if (h.uncorrectable > 0) {
            h.critical = true;
            h.reasons.push_back(std::to_string(h.uncorrectable) + " offline-uncorrectable sectors");
        }
        if (h.realloc >= 50) {
            h.critical = true;
            h.reasons.push_back(std::to_string(h.realloc) + " reallocated sectors");
        } else if (h.realloc > 0) {
            h.warning = true;
            h.reasons.push_back(std::to_string(h.realloc) + " reallocated sectors (watch this drive)");
        }
    }
    if (h.passed == 0) {
        h.critical = true;
        h.reasons.push_back("SMART overall-health self-assessment: FAILED");
    }
    if (h.wear_used_pct >= 100) {
        h.critical = true;
        h.reasons.push_back("Rated endurance exhausted");
    } else if (h.wear_used_pct >= 90) {
        h.warning = true;
        h.reasons.push_back("Wear indicator at " + std::to_string(h.wear_used_pct) + "%");
    }
    if (h.temp_c >= 70) {
        h.warning = true;
        h.reasons.push_back("High temperature");
    }
    return true;
}

static std::string demo_json(const std::string& disk) {
    if (disk == "/dev/nvme0n1")
        return R"({"model_name":"Demo NVMe 512GB","serial_number":"DEMO0001","device":{"protocol":"NVMe"},"smart_status":{"passed":true},"temperature":{"current":41},"power_on_time":{"hours":3120},"nvme_smart_health_information_log":{"critical_warning":0,"temperature":41,"percentage_used":3,"power_on_hours":3120,"media_errors":0}})";
    if (disk == "/dev/sdb")
        return R"({"model_name":"Demo Mac SSD","serial_number":"DEMOS-0002","device":{"protocol":"ATA"},"smart_status":{"passed":false},"temperature":{"current":52},"power_on_time":{"hours":41872},"ata_smart_attributes":{"table":[{"id":5,"value":88,"raw":{"value":24}},{"id":197,"value":100,"raw":{"value":8}},{"id":198,"value":100,"raw":{"value":2}},{"id":177,"value":74,"raw":{"value":900}}]}})";
    if (disk == "/dev/sdc")
        return R"({"model_name":"Demo Linux HDD","serial_number":"DEMOH-0003","device":{"protocol":"ATA"},"smart_status":{"passed":true},"temperature":{"current":34},"power_on_time":{"hours":12044},"ata_smart_attributes":{"table":[{"id":5,"value":100,"raw":{"value":0}},{"id":197,"value":100,"raw":{"value":0}},{"id":198,"value":100,"raw":{"value":0}}]}})";
    return R"({"smartctl":{"messages":[{"string":"Unknown USB bridge: SMART passthrough not supported"}]}})";
}

DiskHealth HealthStore::scan_blocking(const std::string& disk) {
    DiskHealth h;
    h.path = disk;
    std::string out;
    if (g_demo) {
        out = demo_json(disk);
        CmdLog::instance().add("smartctl --json -a " + disk, 0, true);
    } else {
        run_command({"smartctl", "--json", "-a", disk}, &out);  // non-zero exit bits are normal
    }
    parse_smartctl_json(out, h);
    std::lock_guard<std::mutex> lk(mu_);
    cache_[disk] = h;
    return h;
}

void HealthStore::scan_async(std::vector<std::string> disks) {
    if (busy_.load()) return;
    if (th_.joinable()) th_.join();
    busy_ = true;
    th_ = std::thread([this, disks] {
        for (const auto& d : disks) scan_blocking(d);
        busy_ = false;
    });
}

HealthStore::~HealthStore() {
    if (th_.joinable()) th_.join();
}

std::optional<DiskHealth> HealthStore::get(const std::string& disk) const {
    std::lock_guard<std::mutex> lk(mu_);
    auto it = cache_.find(disk);
    if (it == cache_.end()) return std::nullopt;
    return it->second;
}

bool HealthStore::is_critical(const std::string& disk, std::string* why) {
    auto h = get(disk);
    if (!h) h = scan_blocking(disk);
    if (h->critical && why) {
        why->clear();
    }
    if (h->critical && why)
        for (const auto& r : h->reasons) *why += (why->empty() ? "" : "; ") + r;
    return h->critical;
}

void HealthStore::draw(AppContext& ctx) {
    theme::Heading("Disk Health & Diagnostics");
    ImGui::TextWrapped(
        "SMART data is read with smartctl. Drives with critical failures are flagged, and read-write mounts on them are blocked.");
    ImGui::Spacing();
    std::vector<std::string> disks;
    for (const auto& d : ctx.store->devices())
        if (d.is_disk()) disks.push_back(d.path);
    if (theme::Button("Scan all disks", ImVec2(0, 0), !busy_.load())) scan_async(disks);
    ImGui::SameLine();
    if (busy_.load()) ImGui::TextDisabled("Scanning...");
    ImGui::Spacing();
    if (ImGui::BeginTable("##health", 6, ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders | ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("Disk");
        ImGui::TableSetupColumn("Model");
        ImGui::TableSetupColumn("Status");
        ImGui::TableSetupColumn("Temp");
        ImGui::TableSetupColumn("Power-on");
        ImGui::TableSetupColumn("Wear");
        ImGui::TableHeadersRow();
        for (const auto& d : ctx.store->devices()) {
            if (!d.is_disk()) continue;
            auto h = get(d.path);
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            if (ImGui::Selectable((d.path + "##hd").c_str(), selected_ == d.path, ImGuiSelectableFlags_SpanAllColumns))
                selected_ = d.path;
            ImGui::TableSetColumnIndex(1);
            ImGui::TextUnformatted((h && h->available ? h->model : d.model).c_str());
            ImGui::TableSetColumnIndex(2);
            if (!h) ImGui::TextDisabled("not scanned");
            else if (!h->available) ImGui::TextDisabled("unavailable");
            else if (h->critical) ImGui::TextColored(ImVec4(0.75f, 0.1f, 0.1f, 1), "CRITICAL");
            else if (h->warning) ImGui::TextColored(ImVec4(0.7f, 0.45f, 0.0f, 1), "Warning");
            else ImGui::TextColored(ImVec4(0.0f, 0.5f, 0.1f, 1), "Good");
            ImGui::TableSetColumnIndex(3);
            if (h && h->temp_c >= 0) ImGui::Text("%d C", h->temp_c);
            ImGui::TableSetColumnIndex(4);
            if (h && h->power_on_hours >= 0) ImGui::Text("%lld h", h->power_on_hours);
            ImGui::TableSetColumnIndex(5);
            if (h && h->wear_used_pct >= 0) ImGui::Text("%d%%", h->wear_used_pct);
        }
        ImGui::EndTable();
    }
    ImGui::Spacing();
    auto h = selected_.empty() ? std::nullopt : get(selected_);
    if (h) {
        theme::Heading(selected_.c_str());
        if (!h->available) {
            ImGui::TextWrapped("%s", h->error.c_str());
        } else {
            ImGui::Text("Model: %s    Serial: %s    Interface: %s", h->model.c_str(), h->serial.c_str(), h->protocol.c_str());
            auto num = [](const char* l, long long v) {
                if (v >= 0) ImGui::Text("%s: %lld", l, v);
                else ImGui::TextDisabled("%s: n/a", l);
            };
            num("Reallocated sectors", h->realloc);
            num("Pending sectors", h->pending);
            num("Offline uncorrectable", h->uncorrectable);
            num("Media errors (NVMe)", h->media_errors);
            ImGui::Text("Overall self-assessment: %s", h->passed < 0 ? "unknown" : (h->passed ? "PASSED" : "FAILED"));
            for (const auto& r : h->reasons)
                ImGui::TextColored(h->critical ? ImVec4(0.75f, 0.1f, 0.1f, 1) : ImVec4(0.7f, 0.45f, 0.0f, 1), "- %s", r.c_str());
            if (h->critical)
                ImGui::TextWrapped("Read-write mounts on this disk are blocked. Back up data read-only first.");
        }
    } else {
        ImGui::TextDisabled("Select a scanned disk for details.");
    }
}

}  // namespace mrm
