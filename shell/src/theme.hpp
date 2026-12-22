#pragma once
#include <imgui.h>

#include <cstdint>
#include <string>

#include "cmd_log.hpp"

namespace mrm::theme {

constexpr ImU32 Col(uint32_t rgb, uint8_t a = 255) {
    return IM_COL32((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF, a);
}
inline ImVec4 Col4(uint32_t rgb, float a = 1.f) {
    return ImVec4(((rgb >> 16) & 0xFF) / 255.f, ((rgb >> 8) & 0xFF) / 255.f, (rgb & 0xFF) / 255.f, a);
}

constexpr float kTitleH = 30.f;
constexpr float kBorder = 8.f;
constexpr float kFooterH = 46.f;

struct Fonts {
    ImFont* ui = nullptr;
    ImFont* heading = nullptr;
    ImFont* mono = nullptr;
};
extern Fonts fonts;

enum class Icon { Recovery, Files, Terminal, Health, Installer, Log };
enum class Caption { None, Minimize, Maximize, Close };

void load_fonts();
void apply_style();
void vgradient(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 top, ImU32 bottom);
void draw_wallpaper(ImDrawList* dl, ImVec2 size);
void draw_window_frame(ImDrawList* dl, ImVec2 pos, ImVec2 size, const char* title, bool active);
Caption caption_buttons(ImVec2 frame_pos, ImVec2 frame_size, bool active, bool maximized);
void draw_footer_bar(ImDrawList* dl, ImVec2 min, ImVec2 max);

bool Button(const char* label, ImVec2 size = ImVec2(0, 0), bool enabled = true);
bool CommandLink(const char* id, Icon icon, const char* title, const char* subtitle, float width);
void ProgressBar(float frac, ImVec2 size);
void Heading(const char* text);
void DrawIcon(ImDrawList* dl, Icon icon, ImVec2 pos);

// Preview -> confirm -> run -> result, for every mount/write/install/uninstall action.
class PlanDialog {
public:
    void request(ActionPlan plan);
    bool active() const { return state_ != State::Closed; }
    void draw(PlanRunner& runner);

private:
    enum class State { Closed, Preview, Running, Done };
    State state_ = State::Closed;
    bool open_requested_ = false;
    ActionPlan plan_;
};

}  // namespace mrm::theme
