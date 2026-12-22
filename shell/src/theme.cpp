#include "theme.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <initializer_list>

namespace mrm::theme {

Fonts fonts;

static const char* find_font(std::initializer_list<const char*> l) {
    for (const char* p : l)
        if (std::filesystem::exists(p)) return p;
    return nullptr;
}

void load_fonts() {
    ImGuiIO& io = ImGui::GetIO();
    static ImVector<ImWchar> ui_ranges, mono_ranges;
    {
        ImFontGlyphRangesBuilder b;
        b.AddRanges(io.Fonts->GetGlyphRangesDefault());
        b.AddText("\xE2\x80\x93\xE2\x80\x94\xE2\x80\x98\xE2\x80\x99\xE2\x80\x9C\xE2\x80\x9D\xE2\x80\xA6\xE2\x80\xA2\xE2\x80\xB9\xE2\x80\xBA\xE2\x86\x90\xE2\x86\x92\xC3\x97");
        b.BuildRanges(&ui_ranges);
        ImFontGlyphRangesBuilder m;
        m.AddRanges(io.Fonts->GetGlyphRangesDefault());
        for (ImWchar c = 0x2500; c <= 0x259F; ++c) m.AddChar(c);
        m.AddText("\xE2\x80\xA2\xE2\x80\x98\xE2\x80\x99\xE2\x80\x9C\xE2\x80\x9D\xE2\x80\xA6");
        m.BuildRanges(&mono_ranges);
    }
    const char* sans = find_font({"/usr/share/fonts/liberation/LiberationSans-Regular.ttf",
                                  "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
                                  "/usr/share/fonts/liberation-sans/LiberationSans-Regular.ttf",
                                  "/usr/share/fonts/TTF/LiberationSans-Regular.ttf",
                                  "/usr/share/fonts/dejavu/DejaVuSans.ttf",
                                  "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"});
    const char* mono = find_font({"/usr/share/fonts/liberation/LiberationMono-Regular.ttf",
                                  "/usr/share/fonts/truetype/liberation/LiberationMono-Regular.ttf",
                                  "/usr/share/fonts/liberation-mono/LiberationMono-Regular.ttf",
                                  "/usr/share/fonts/TTF/LiberationMono-Regular.ttf",
                                  "/usr/share/fonts/dejavu/DejaVuSansMono.ttf",
                                  "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf"});
    ImFontConfig cfg;
    cfg.OversampleH = cfg.OversampleV = 1;
    if (sans) {
        fonts.ui = io.Fonts->AddFontFromFileTTF(sans, 12.f, &cfg, ui_ranges.Data);
        fonts.heading = io.Fonts->AddFontFromFileTTF(sans, 15.f, &cfg, ui_ranges.Data);
    }
    if (mono) fonts.mono = io.Fonts->AddFontFromFileTTF(mono, 13.f, &cfg, mono_ranges.Data);
    if (!fonts.ui) fonts.ui = io.Fonts->AddFontDefault();
    if (!fonts.heading) fonts.heading = fonts.ui;
    if (!fonts.mono) fonts.mono = fonts.ui;
    io.FontDefault = fonts.ui;
}

void apply_style() {
    ImGuiStyle& s = ImGui::GetStyle();
    s.WindowRounding = 0;
    s.ChildRounding = 0;
    s.FrameRounding = 2;
    s.PopupRounding = 0;
    s.ScrollbarRounding = 0;
    s.GrabRounding = 2;
    s.FrameBorderSize = 1;
    s.ChildBorderSize = 1;
    s.WindowBorderSize = 1;
    s.ItemSpacing = ImVec2(8, 6);
    s.FramePadding = ImVec2(6, 3);
    s.ScrollbarSize = 15;
    s.CellPadding = ImVec2(6, 3);
    ImVec4* c = s.Colors;
    c[ImGuiCol_Text] = Col4(0x000000);
    c[ImGuiCol_TextDisabled] = Col4(0x6D6D6D);
    c[ImGuiCol_WindowBg] = Col4(0xFFFFFF);
    c[ImGuiCol_ChildBg] = Col4(0xFFFFFF);
    c[ImGuiCol_PopupBg] = Col4(0xFFFFFF);
    c[ImGuiCol_Border] = Col4(0xABADB3);
    c[ImGuiCol_FrameBg] = Col4(0xFFFFFF);
    c[ImGuiCol_FrameBgHovered] = Col4(0xE5F3FB);
    c[ImGuiCol_FrameBgActive] = Col4(0xCBE8F6);
    c[ImGuiCol_TitleBg] = Col4(0x99B4D1);
    c[ImGuiCol_TitleBgActive] = Col4(0xB9D1EA);
    c[ImGuiCol_TitleBgCollapsed] = Col4(0x99B4D1);
    c[ImGuiCol_ScrollbarBg] = Col4(0xF0F0F0);
    c[ImGuiCol_ScrollbarGrab] = Col4(0xCDCDCD);
    c[ImGuiCol_ScrollbarGrabHovered] = Col4(0xA6A6A6);
    c[ImGuiCol_ScrollbarGrabActive] = Col4(0x858585);
    c[ImGuiCol_CheckMark] = Col4(0x1D6FB5);
    c[ImGuiCol_Header] = Col4(0xCBE8F6);
    c[ImGuiCol_HeaderHovered] = Col4(0xE5F3FB);
    c[ImGuiCol_HeaderActive] = Col4(0xB5DCF0);
    c[ImGuiCol_TableHeaderBg] = Col4(0xF4F4F4);
    c[ImGuiCol_TableBorderStrong] = Col4(0xD5D5D5);
    c[ImGuiCol_TableBorderLight] = Col4(0xE8E8E8);
    c[ImGuiCol_TableRowBgAlt] = Col4(0xF9FBFD);
    c[ImGuiCol_Separator] = Col4(0xDFDFDF);
    c[ImGuiCol_ModalWindowDimBg] = ImVec4(0.1f, 0.2f, 0.35f, 0.35f);
    c[ImGuiCol_Button] = Col4(0xE1E1E1);
    c[ImGuiCol_ButtonHovered] = Col4(0xE5F1FB);
    c[ImGuiCol_ButtonActive] = Col4(0xCCE4F7);
}

void vgradient(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 top, ImU32 bottom) {
    dl->AddRectFilledMultiColor(a, b, top, top, bottom, bottom);
}

static ImU32 lerp_col(uint32_t a, uint32_t b, float t) {
    auto ch = [&](int sh) { return (int)(((a >> sh) & 255) * (1 - t) + ((b >> sh) & 255) * t); };
    return IM_COL32(ch(16), ch(8), ch(0), 255);
}

void draw_wallpaper(ImDrawList* dl, ImVec2 size) {
    const int cols = 40, rows = 24;
    float cx = size.x * 0.5f, cy = size.y * 0.22f;
    auto color_at = [&](float x, float y) {
        float dx = (x - cx) / (size.x * 0.75f), dy = (y - cy) / (size.y * 0.95f);
        return lerp_col(0x1B77B8, 0x0B4375, std::min(1.f, std::sqrt(dx * dx + dy * dy)));
    };
    for (int j = 0; j < rows; ++j)
        for (int i = 0; i < cols; ++i) {
            float x0 = size.x * i / cols, x1 = size.x * (i + 1) / cols;
            float y0 = size.y * j / rows, y1 = size.y * (j + 1) / rows;
            dl->AddRectFilledMultiColor(ImVec2(x0, y0), ImVec2(x1 + 1, y1 + 1), color_at(x0, y0), color_at(x1, y0),
                                        color_at(x1, y1), color_at(x0, y1));
        }
}

void draw_window_frame(ImDrawList* dl, ImVec2 p, ImVec2 s, const char* title, bool active) {
    ImVec2 q(p.x + s.x, p.y + s.y);
    dl->AddRectFilled(p, q, Col(0x3A5877));
    vgradient(dl, ImVec2(p.x + 1, p.y + 1), ImVec2(q.x - 1, q.y - 1), active ? Col(0xB9D1EA) : Col(0xD7E4F2),
              active ? Col(0x99B4D1) : Col(0xBFCDDB));
    dl->AddRect(ImVec2(p.x + 1.5f, p.y + 1.5f), ImVec2(q.x - 1.5f, q.y - 1.5f), Col(0xEBF3FA));
    // client border
    ImVec2 cmin(p.x + kBorder, p.y + kTitleH), cmax(q.x - kBorder, q.y - kBorder);
    dl->AddRect(ImVec2(cmin.x - 0.5f, cmin.y - 0.5f), ImVec2(cmax.x + 0.5f, cmax.y + 0.5f), Col(0x6E87A3));
    // small app icon
    dl->AddRectFilled(ImVec2(p.x + 10, p.y + 8), ImVec2(p.x + 26, p.y + 24), Col(0x1B77B8), 2.f);
    dl->AddRect(ImVec2(p.x + 10.5f, p.y + 8.5f), ImVec2(p.x + 25.5f, p.y + 23.5f), Col(0xFFFFFF), 2.f);
    dl->AddRectFilled(ImVec2(p.x + 17, p.y + 11), ImVec2(p.x + 19, p.y + 21), Col(0xFFFFFF));
    dl->AddRectFilled(ImVec2(p.x + 13, p.y + 15), ImVec2(p.x + 23, p.y + 17), Col(0xFFFFFF));
    dl->AddText(fonts.ui, 12.f, ImVec2(p.x + 32, p.y + 8), Col(0x000000), title);
}

Caption caption_buttons(ImVec2 fp, ImVec2 fs, bool active, bool maximized) {
    const float h = 19, wmin = 28, wmax = 26, wcl = 47, total = wmin + wmax + wcl;
    ImVec2 pos(fp.x + fs.x - total - 6, fp.y + 1);
    ImGui::SetNextWindowPos(pos);
    ImGui::SetNextWindowSize(ImVec2(total, h));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
    ImGui::Begin("##caption", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    Caption result = Caption::None;
    float xs[3] = {0, wmin, wmin + wmax};
    float ws[3] = {wmin, wmax, wcl};
    for (int i = 0; i < 3; ++i) {
        ImVec2 a(pos.x + xs[i], pos.y), b(a.x + ws[i], a.y + h);
        ImGui::SetCursorScreenPos(a);
        ImGui::PushID(i);
        bool clicked = ImGui::InvisibleButton("##cb", ImVec2(ws[i], h));
        bool hov = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
        ImGui::PopID();
        ImU32 t, bt;
        if (i == 2) {
            t = held ? Col(0x992F2F) : hov ? Col(0xE04343) : Col(0xC75050);
            bt = held ? Col(0xA83030) : hov ? Col(0xCF3A3A) : Col(0xB83B3B);
        } else {
            t = held ? Col(0x9DB7D6) : hov ? Col(0xE6F0FB) : active ? Col(0xD3E2F3) : Col(0xE3ECF6);
            bt = held ? Col(0x86A3C6) : hov ? Col(0xBBD3EE) : active ? Col(0xA9C2DE) : Col(0xC7D6E6);
        }
        vgradient(dl, ImVec2(a.x + 1, a.y + 1), ImVec2(b.x - 1, b.y - 1), t, bt);
        dl->AddRect(ImVec2(a.x + 0.5f, a.y + 0.5f), ImVec2(b.x - 0.5f, b.y - 0.5f), Col(0x3A5877));
        dl->AddRect(ImVec2(a.x + 1.5f, a.y + 1.5f), ImVec2(b.x - 1.5f, b.y - 1.5f), IM_COL32(255, 255, 255, 140));
        float cx = (a.x + b.x) * 0.5f, cy = (a.y + b.y) * 0.5f;
        ImU32 dark = Col(0x1F2F42), white = Col(0xFFFFFF);
        if (i == 0) {
            dl->AddRectFilled(ImVec2(cx - 5, cy + 2), ImVec2(cx + 5, cy + 6), dark);
            dl->AddRectFilled(ImVec2(cx - 4, cy + 3), ImVec2(cx + 4, cy + 5), white);
        } else if (i == 1) {
            float o = maximized ? 1.f : 0.f;
            dl->AddRectFilled(ImVec2(cx - 5 + o, cy - 4 - o), ImVec2(cx + 5 + o, cy + 4 - o), dark);
            dl->AddRectFilled(ImVec2(cx - 4 + o, cy - 3 - o), ImVec2(cx + 4 + o, cy + 3 - o), white);
            dl->AddRectFilled(ImVec2(cx - 3 + o, cy - 1 - o), ImVec2(cx + 3 + o, cy + 2 - o),
                              maximized ? Col(0xC9D8EA) : Col(0xA9C2DE));
        } else {
            dl->AddLine(ImVec2(cx - 4, cy - 4), ImVec2(cx + 4, cy + 4), dark, 4.f);
            dl->AddLine(ImVec2(cx + 4, cy - 4), ImVec2(cx - 4, cy + 4), dark, 4.f);
            dl->AddLine(ImVec2(cx - 4, cy - 4), ImVec2(cx + 4, cy + 4), white, 2.f);
            dl->AddLine(ImVec2(cx + 4, cy - 4), ImVec2(cx - 4, cy + 4), white, 2.f);
        }
        if (clicked) result = i == 0 ? Caption::Minimize : i == 1 ? Caption::Maximize : Caption::Close;
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
    return result;
}

void draw_footer_bar(ImDrawList* dl, ImVec2 a, ImVec2 b) {
    dl->AddRectFilled(a, b, Col(0xF0F0F0));
    dl->AddLine(ImVec2(a.x, a.y + 0.5f), ImVec2(b.x, a.y + 0.5f), Col(0xDFDFDF));
}

bool Button(const char* label, ImVec2 size, bool enabled) {
    const char* end = std::strstr(label, "##");
    if (!end) end = label + std::strlen(label);
    ImVec2 ts = ImGui::CalcTextSize(label, end);
    ImVec2 sz(size.x > 0 ? size.x : ts.x + 28, size.y > 0 ? size.y : ts.y + 10);
    ImVec2 p = ImGui::GetCursorScreenPos();
    bool pressed = ImGui::InvisibleButton(label, sz);
    bool hov = ImGui::IsItemHovered() && enabled, held = ImGui::IsItemActive() && enabled;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 q(p.x + sz.x, p.y + sz.y);
    float split = std::floor(sz.y * 0.45f);
    ImU32 t1, t2, b1, b2, border;
    if (!enabled) {
        t1 = t2 = b1 = b2 = Col(0xF4F4F4);
        border = Col(0xADB2B5);
    } else if (held) {
        t1 = Col(0xE5F4FC); t2 = Col(0xC4E5F6); b1 = Col(0x98D1EF); b2 = Col(0x68B3DB);
        border = Col(0x2C628B);
    } else if (hov) {
        t1 = Col(0xEAF6FD); t2 = Col(0xD9F0FC); b1 = Col(0xBEE6FD); b2 = Col(0xA7D9F5);
        border = Col(0x3C7FB1);
    } else {
        t1 = Col(0xF2F2F2); t2 = Col(0xEBEBEB); b1 = Col(0xDDDDDD); b2 = Col(0xCFCFCF);
        border = Col(0x707070);
    }
    vgradient(dl, ImVec2(p.x + 1, p.y + 1), ImVec2(q.x - 1, p.y + split), t1, t2);
    vgradient(dl, ImVec2(p.x + 1, p.y + split), ImVec2(q.x - 1, q.y - 1), b1, b2);
    dl->AddRect(ImVec2(p.x + 0.5f, p.y + 0.5f), ImVec2(q.x - 0.5f, q.y - 0.5f), border, 3.f);
    if (enabled) dl->AddRect(ImVec2(p.x + 1.5f, p.y + 1.5f), ImVec2(q.x - 1.5f, q.y - 1.5f), IM_COL32(255, 255, 255, 190), 2.f);
    ImVec2 tp(p.x + (sz.x - ts.x) * 0.5f, p.y + (sz.y - ts.y) * 0.5f);
    dl->AddText(tp, enabled ? Col(0x000000) : Col(0x838383), label, end);
    return pressed && enabled;
}

void DrawIcon(ImDrawList* dl, Icon icon, ImVec2 p) {
    ImVec2 q(p.x + 32, p.y + 32);
    vgradient(dl, p, q, Col(0x5AA6DD), Col(0x1F5C94));
    dl->AddRect(ImVec2(p.x + 0.5f, p.y + 0.5f), ImVec2(q.x - 0.5f, q.y - 0.5f), Col(0x1B4B78), 3.f);
    ImU32 w = Col(0xFFFFFF);
    auto P = [&](float x, float y) { return ImVec2(p.x + x, p.y + y); };
    switch (icon) {
        case Icon::Files:
            dl->AddRectFilled(P(5, 9), P(14, 13), Col(0xF3C94B));
            dl->AddRectFilled(P(5, 12), P(27, 25), Col(0xF7D866));
            dl->AddRect(P(5.5f, 12.5f), P(26.5f, 24.5f), Col(0xB88A12));
            break;
        case Icon::Terminal:
            dl->AddRectFilled(P(4, 6), P(28, 26), Col(0x101820));
            dl->AddLine(P(8, 11), P(13, 15), w, 2.f);
            dl->AddLine(P(13, 15), P(8, 19), w, 2.f);
            dl->AddLine(P(15, 21), P(22, 21), w, 2.f);
            break;
        case Icon::Health: {
            ImVec2 pts[7] = {P(4, 17), P(10, 17), P(13, 8), P(17, 25), P(20, 14), P(22, 17), P(28, 17)};
            dl->AddPolyline(pts, 7, Col(0x8CF08C), 0, 2.f);
            break;
        }
        case Icon::Installer:
            dl->AddRectFilled(P(13, 5), P(19, 16), w);
            dl->AddTriangleFilled(P(8, 15), P(24, 15), P(16, 24), w);
            dl->AddRectFilled(P(6, 26), P(26, 28), w);
            break;
        case Icon::Log:
            dl->AddRectFilled(P(8, 5), P(24, 27), w);
            for (int i = 0; i < 4; ++i) dl->AddLine(P(11, 10 + i * 4.f), P(21, 10 + i * 4.f), Col(0x4A7FB0), 1.f);
            break;
        case Icon::Recovery:
            dl->AddCircle(P(16, 16), 9, w, 0, 2.5f);
            dl->AddTriangleFilled(P(21, 6), P(28, 12), P(20, 13), w);
            break;
    }
}

bool CommandLink(const char* id, Icon icon, const char* title, const char* subtitle, float width) {
    const float h = 56;
    ImVec2 p = ImGui::GetCursorScreenPos();
    bool pressed = ImGui::InvisibleButton(id, ImVec2(width, h));
    bool hov = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 q(p.x + width, p.y + h);
    if (hov || held) {
        vgradient(dl, p, q, held ? Col(0xD3E8F8) : Col(0xEAF6FD), held ? Col(0xB5D6F0) : Col(0xD3EAFA));
        dl->AddRect(ImVec2(p.x + 0.5f, p.y + 0.5f), ImVec2(q.x - 0.5f, q.y - 0.5f), Col(0x7DA2CE), 4.f);
    }
    DrawIcon(dl, icon, ImVec2(p.x + 12, p.y + (h - 32) * 0.5f));
    dl->AddText(fonts.heading, 15.f, ImVec2(p.x + 60, p.y + 9), Col(0x003399), title);
    dl->AddText(fonts.ui, 12.f, ImVec2(p.x + 60, p.y + 31), Col(0x444444), subtitle);
    return pressed;
}

void ProgressBar(float f, ImVec2 size) {
    if (size.x <= 0) size.x = ImGui::GetContentRegionAvail().x;
    if (size.y <= 0) size.y = 16;
    ImVec2 p = ImGui::GetCursorScreenPos(), q(p.x + size.x, p.y + size.y);
    ImGui::Dummy(size);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    f = std::clamp(f, 0.f, 1.f);
    dl->AddRectFilled(p, q, Col(0xE6E6E6));
    if (f > 0) {
        ImVec2 fq(p.x + 1 + (size.x - 2) * f, q.y - 1);
        dl->AddRectFilled(ImVec2(p.x + 1, p.y + 1), fq, Col(0x06B025));
        vgradient(dl, ImVec2(p.x + 1, p.y + 1), ImVec2(fq.x, p.y + size.y * 0.5f), IM_COL32(255, 255, 255, 90), IM_COL32(255, 255, 255, 10));
    }
    dl->AddRect(ImVec2(p.x + 0.5f, p.y + 0.5f), ImVec2(q.x - 0.5f, q.y - 0.5f), Col(0xBCBCBC));
}

void Heading(const char* text) {
    ImGui::PushFont(fonts.heading);
    ImGui::PushStyleColor(ImGuiCol_Text, Col4(0x003399));
    ImGui::TextUnformatted(text);
    ImGui::PopStyleColor();
    ImGui::PopFont();
}

void PlanDialog::request(ActionPlan plan) {
    plan_ = std::move(plan);
    state_ = State::Preview;
    open_requested_ = true;
}

void PlanDialog::draw(PlanRunner& runner) {
    if (state_ == State::Closed) return;
    if (open_requested_) {
        ImGui::OpenPopup("Confirm action##plan");
        open_requested_ = false;
    }
    ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSizeConstraints(ImVec2(720, 0), ImVec2(720, io.DisplaySize.y * 0.9f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14, 12));
    bool open = ImGui::BeginPopupModal("Confirm action##plan", nullptr,
                                       ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings);
    ImGui::PopStyleVar();
    if (!open) return;
    Heading(plan_.title.c_str());
    ImGui::Separator();
    if (state_ == State::Preview) {
        for (const auto& w : plan_.warnings) {
            ImGui::PushStyleColor(ImGuiCol_Text, Col4(0x8A5A00));
            ImGui::TextWrapped("! %s", w.c_str());
            ImGui::PopStyleColor();
        }
        if (!plan_.blocked_reason.empty()) {
            ImGui::PushStyleColor(ImGuiCol_Text, Col4(0xB00020));
            ImGui::TextWrapped("Blocked: %s", plan_.blocked_reason.c_str());
            ImGui::PopStyleColor();
        } else {
            ImGui::TextUnformatted("The following will be executed, in order:");
            ImGui::Spacing();
            int n = 1;
            for (const auto& s : plan_.steps) {
                ImGui::Text("%d. %s", n++, s.title.c_str());
                ImGui::PushFont(fonts.mono);
                ImGui::PushStyleColor(ImGuiCol_Text, Col4(0x222222));
                ImGui::PushStyleColor(ImGuiCol_ChildBg, Col4(0xF3F3F3));
                float lines = 1;
                for (char c : s.preview) if (c == '\n') lines++;
                float wrap_lines = std::max(lines, std::ceil(s.preview.size() / 78.f));
                ImGui::BeginChild(("##pv" + std::to_string(n)).c_str(), ImVec2(0, std::min(wrap_lines, 8.f) * ImGui::GetTextLineHeight() + 10), true);
                ImGui::TextWrapped("%s", s.preview.c_str());
                ImGui::EndChild();
                ImGui::PopStyleColor(2);
                ImGui::PopFont();
            }
        }
        ImGui::Spacing();
        if (Button("Run", ImVec2(90, 0), plan_.blocked_reason.empty() && !runner.busy())) {
            runner.start(plan_);
            state_ = State::Running;
        }
        ImGui::SameLine();
        if (Button("Cancel", ImVec2(90, 0))) {
            state_ = State::Closed;
            ImGui::CloseCurrentPopup();
        }
    } else {
        if (state_ == State::Running && runner.poll_finished()) state_ = State::Done;
        ProgressBar(state_ == State::Done ? 1.f : runner.progress(), ImVec2(0, 16));
        ImGui::PushFont(fonts.mono);
        ImGui::BeginChild("##planlog", ImVec2(0, 220), true);
        for (const auto& l : runner.lines()) ImGui::TextWrapped("%s", l.c_str());
        if (state_ == State::Running) ImGui::SetScrollHereY(1.f);
        ImGui::EndChild();
        ImGui::PopFont();
        if (Button("Close", ImVec2(90, 0), state_ == State::Done)) {
            state_ = State::Closed;
            ImGui::CloseCurrentPopup();
        }
    }
    ImGui::EndPopup();
}

}  // namespace mrm::theme
