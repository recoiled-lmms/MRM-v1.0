// Master Recovery Manager shell: Windows 7 Basic / WinPE Aero-Lite look on SDL2 + Dear ImGui.
#include <SDL.h>
#include <imgui.h>
#include <imgui_impl_sdl2.h>
#include <imgui_impl_sdlrenderer2.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <unistd.h>

#include "app_context.hpp"
#include "cmd_log.hpp"
#include "cursor.h"
#include "devices.hpp"
#include "file_manager.hpp"
#include "health.hpp"
#include "installer.hpp"
#include "terminal.hpp"
#include "theme.hpp"

using namespace mrm;

namespace {

enum class View { Hub, Files, Terminal, Health, Installer, Log };

struct App {
    DeviceStore store;
    HealthStore health;
    PlanRunner runner;
    theme::PlanDialog dialog;
    AppContext ctx{&store, &health, &runner, &dialog};
    FileManager files;
    Terminal term;
    Installer installer;
    View view = View::Hub;
    bool maximized = false, minimized = false;
    bool export_open = false;
    std::string export_path;

    App() {
        store.refresh();
        installer.refresh(ctx);
        std::string def = g_demo ? DeviceStore::demo_root() + "/mnt/" : "/mnt/";
        export_path = def;
    }

    const char* title() const {
        switch (view) {
            case View::Hub: return "Master Recovery Manager - System Recovery Options";
            case View::Files: return "Master Recovery Manager - Master File Manager";
            case View::Terminal: return "Master Recovery Manager - Terminal";
            case View::Health: return "Master Recovery Manager - Disk Health & Diagnostics";
            case View::Installer: return "Master Recovery Manager - Internal Drive Installer";
            case View::Log: return "Master Recovery Manager - Command Log";
        }
        return "";
    }

    void open_terminal() {
        if (!term.running()) term.start(files.active_dir());
        view = View::Terminal;
    }

    void power_plan(bool reboot) {
        ActionPlan p;
        p.title = reboot ? "Restart" : "Shut Down";
        if (files.has_unsaved()) p.warnings.push_back("Unsaved edits in the file viewer will be lost.");
        p.warnings.push_back("Mounted volumes are synced and unmounted by the shutdown hook.");
        std::vector<std::string> cmd = {reboot ? "reboot" : "poweroff"};
        p.steps.push_back({"Flush disk caches", "sync", [](StepCtx& c) { return run_command({"sync"}, &c.output); }});
        p.steps.push_back({reboot ? "Restart the computer" : "Power off the computer", join_cmdline(cmd),
                           [cmd](StepCtx& c) { return run_command(cmd, &c.output, true); }});
        dialog.request(std::move(p));
    }

    void draw_hub() {
        float w = ImGui::GetContentRegionAvail().x;
        theme::Heading("Choose a recovery tool");
        ImGui::TextWrapped("Read-only by default. Every mount, write, install or uninstall action shows its exact command line first.");
        ImGui::Spacing();
        ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::Col4(0xF7FAFD));
        ImGui::BeginChild("##summary", ImVec2(w, 140), true);
        ImGui::TextColored(theme::Col4(0x003399), "Detected operating systems");
        auto os = store.detect_os();
        if (os.empty()) ImGui::TextDisabled("  none detected");
        int shown = 0;
        for (const auto& o : os) {
            if (shown++ >= 3) { ImGui::TextDisabled("  ... and %d more", (int)os.size() - 3); break; }
            ImGui::Text("  %s  on %s%s", o.os.c_str(), o.device.c_str(), o.verified ? "" : "  (unverified)");
        }
        ImGui::TextColored(theme::Col4(0x003399), "EFI System Partition");
        ImGui::Text("  %s", installer.summary_line(ctx).c_str());
        if (installer.secure_boot_enabled()) ImGui::TextColored(theme::Col4(0xB00020), "  Secure Boot is enabled (unsigned recovery image will not boot)");
        ImGui::EndChild();
        ImGui::PopStyleColor();
        if (!store.error().empty()) ImGui::TextColored(ImVec4(0.7f, 0.1f, 0.1f, 1), "%s", store.error().c_str());
        ImGui::Spacing();
        if (theme::CommandLink("##l1", theme::Icon::Files, "Master File Manager", "Browse, safely mount (read-only by default), view and edit files", w)) view = View::Files;
        if (theme::CommandLink("##l2", theme::Icon::Terminal, "Embedded Terminal", "Shell opened in the active pane's directory", w)) open_terminal();
        if (theme::CommandLink("##l3", theme::Icon::Health, "Disk Health & Diagnostics", "SMART status, temperature, wear and bad sectors", w)) {
            view = View::Health;
            std::vector<std::string> disks;
            for (const auto& d : store.devices()) if (d.is_disk()) disks.push_back(d.path);
            health.scan_async(disks);
        }
        if (theme::CommandLink("##l4", theme::Icon::Installer, "Internal Drive Installer", "Install this recovery image on the ESP and register it with UEFI and applEFI", w)) {
            installer.refresh(ctx);
            view = View::Installer;
        }
        if (theme::CommandLink("##l5", theme::Icon::Log, "Command Log", "Every command executed, with timestamps and exit codes", w)) view = View::Log;
    }

    void draw_log() {
        theme::Heading("Command Log");
        ImGui::PushFont(theme::fonts.mono);
        ImGui::BeginChild("##log", ImVec2(0, 0), true);
        for (const auto& e : CmdLog::instance().snapshot()) {
            ImGui::TextDisabled("[%s] exit=%d%s", e.timestamp.c_str(), e.exit_code, e.simulated ? " (simulated)" : "");
            ImGui::TextWrapped("  %s", e.cmdline.c_str());
            if (!e.detail.empty()) ImGui::TextColored(ImVec4(0.7f, 0.1f, 0.1f, 1), "  ! %s", e.detail.c_str());
        }
        ImGui::EndChild();
        ImGui::PopFont();
    }

    void draw_export() {
        if (export_open) { ImGui::OpenPopup("Export Logs"); export_open = false; }
        ImGuiIO& io = ImGui::GetIO();
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSize(ImVec2(560, 0));
        if (ImGui::BeginPopupModal("Export Logs", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextWrapped("Choose a folder or file on a mounted USB volume. Mount it read-write first in the File Manager.");
            ImGui::InputText("Path", &export_path);
            if (ImGui::BeginCombo("Mounted volumes", "Pick a mount point...")) {
                for (const auto& d : store.devices())
                    if (!d.mountpoint.empty() && d.mountpoint != "/" && ImGui::Selectable((d.path + "  " + d.mountpoint).c_str()))
                        export_path = d.mountpoint + "/";
                ImGui::EndCombo();
            }
            if (theme::Button("Continue...", ImVec2(100, 0), !runner.busy())) {
                std::string path = export_path;
                ActionPlan p;
                p.title = "Export Logs";
                p.steps.push_back({"Write the command log", "write command log -> " + path + "\n  (fsync after write)", [path](StepCtx& c) {
                                       std::string written, err;
                                       bool ok = CmdLog::instance().export_to(path, written, err);
                                       log_internal("export-logs -> " + shell_quote(ok ? written : path), ok ? 0 : 1, err);
                                       c.output = ok ? "Wrote " + written : err;
                                       return ok ? 0 : 1;
                                   }});
                dialog.request(std::move(p));
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (theme::Button("Cancel", ImVec2(90, 0))) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
    }

    void draw(ImVec2 screen) {
        ImDrawList* bg = ImGui::GetBackgroundDrawList();
        theme::draw_wallpaper(bg, screen);
        dialog.draw(runner);
        if (runner.poll_finished()) {}
        if (minimized) {
            ImGui::SetNextWindowPos(ImVec2(8, screen.y - 38));
            ImGui::SetNextWindowSize(ImVec2(260, 30));
            ImGui::Begin("##task", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
            if (theme::Button("Master Recovery Manager", ImVec2(-1, 0))) minimized = false;
            ImGui::End();
            return;
        }
        ImVec2 fp(0, 0), fs = screen;
        if (!maximized) {
            fp = ImVec2(std::floor(screen.x * 0.04f), std::floor(screen.y * 0.05f));
            fs = ImVec2(screen.x - fp.x * 2, screen.y - fp.y * 2);
        }
        bool modal = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
        theme::draw_window_frame(bg, fp, fs, title(), !modal);

        ImVec2 cp(fp.x + theme::kBorder, fp.y + theme::kTitleH);
        ImVec2 cs(fs.x - theme::kBorder * 2, fs.y - theme::kTitleH - theme::kBorder);
        ImGui::SetNextWindowPos(cp);
        ImGui::SetNextWindowSize(cs);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
        ImGui::Begin("##client", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNav);
        ImGui::PopStyleVar(2);
        float content_h = cs.y - theme::kFooterH;
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(16, 12));
        ImGui::BeginChild("##content", ImVec2(cs.x, content_h), false, ImGuiWindowFlags_AlwaysUseWindowPadding | (view == View::Hub ? 0 : ImGuiWindowFlags_NoScrollbar));
        ImGui::PopStyleVar();
        if (view != View::Hub) {
            if (theme::Button("< Back", ImVec2(70, 0), !files.has_unsaved() || view != View::Files)) view = View::Hub;
            ImGui::SameLine();
            ImGui::TextDisabled(files.has_unsaved() ? "(unsaved edits in File Manager)" : "");
            ImGui::Spacing();
        }
        switch (view) {
            case View::Hub: draw_hub(); break;
            case View::Files:
                files.draw(ctx);
                if (files.take_terminal_request()) {
                    term.start(files.active_dir());
                    view = View::Terminal;
                }
                break;
            case View::Terminal: {
                if (theme::Button("New shell here", ImVec2(110, 0))) term.start(files.active_dir());
                ImGui::SameLine();
                if (theme::Button("cd to file pane", ImVec2(110, 0), term.running()))
                    term.send(" cd " + shell_quote(files.active_dir()) + "\r");
                ImGui::SameLine();
                ImGui::TextDisabled("started in: %s", term.start_dir().c_str());
                term.draw(ImGui::GetContentRegionAvail());
                break;
            }
            case View::Health: health.draw(ctx); break;
            case View::Installer: installer.draw(ctx); break;
            case View::Log: draw_log(); break;
        }
        ImGui::EndChild();
        // footer
        ImVec2 f0(cp.x, cp.y + content_h), f1(cp.x + cs.x, cp.y + cs.y);
        theme::draw_footer_bar(ImGui::GetWindowDrawList(), f0, f1);
        float bw = 100, bh = 26, y = f0.y + (theme::kFooterH - bh) * 0.5f;
        ImGui::SetCursorScreenPos(ImVec2(f0.x + 12, y + 5));
        ImGui::TextDisabled("%s%s", g_demo ? "DEMO MODE - system commands are simulated   " : "", runner.busy() ? "working..." : "");
        ImGui::SetCursorScreenPos(ImVec2(f1.x - 12 - bw * 3 - 16, y));
        if (theme::Button("Export Logs", ImVec2(bw, bh))) export_open = true;
        ImGui::SameLine();
        if (theme::Button("Restart", ImVec2(bw, bh), !runner.busy() && !dialog.active())) power_plan(true);
        ImGui::SameLine();
        if (theme::Button("Shut Down", ImVec2(bw, bh), !runner.busy() && !dialog.active())) power_plan(false);
        ImGui::End();
        draw_export();
        switch (theme::caption_buttons(fp, fs, !modal, maximized)) {
            case theme::Caption::Minimize: minimized = true; break;
            case theme::Caption::Maximize: maximized = !maximized; break;
            case theme::Caption::Close: power_plan(false); break;
            default: break;
        }
    }
};

SDL_Renderer* make_renderer(SDL_Window* win, bool force_software, bool* software) {
    SDL_Renderer* r = nullptr;
    if (!force_software) {
        r = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
        if (!r) r = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED);
    }
    *software = false;
    if (!r) {
        std::fprintf(stderr, "mrm-shell: accelerated renderer unavailable (%s); using software renderer\n", SDL_GetError());
        r = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
        *software = true;
    }
    return r;
}

}  // namespace

int main(int argc, char** argv) {
    std::string start_view, shot;
    bool windowed = false, force_sw = getenv("MRM_FORCE_SOFTWARE") != nullptr;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--demo") { g_demo = true; windowed = true; }
        else if (a == "--windowed") windowed = true;
        else if (a == "--fullscreen") windowed = false;
        else if (a == "--software") force_sw = true;
        else if (a == "--view" && i + 1 < argc) start_view = argv[++i];
        else if (a == "--screenshot" && i + 1 < argc) shot = argv[++i];
        else if (a == "--version") { std::printf("Master Recovery Manager shell %s\n", MRM_VERSION); return 0; }
        else if (a == "--help") {
            std::printf("usage: mrm-shell [--demo] [--windowed|--fullscreen] [--software] [--view hub|files|terminal|health|installer|log] [--screenshot out.bmp] [--version]\n"
                        "  --demo   mock devices, system commands simulated (runs on any desktop)\n");
            return 0;
        }
    }
    if (!g_demo) setenv("SDL_VIDEODRIVER", "kmsdrm", 0);
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS) != 0) {
        std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        if (!g_demo && !getenv("MRM_KEEP_DRIVER")) {
            unsetenv("SDL_VIDEODRIVER");  // last resort: let SDL pick any driver
            if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS) != 0) return 1;
        } else return 1;
    }
    SDL_SetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, "1");
    Uint32 flags = windowed ? (SDL_WINDOW_RESIZABLE | SDL_WINDOW_SHOWN) : (SDL_WINDOW_FULLSCREEN_DESKTOP | SDL_WINDOW_SHOWN);
    SDL_Window* win = SDL_CreateWindow("Master Recovery Manager", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                       windowed ? 1280 : 0, windowed ? 800 : 0, flags);
    if (!win) { std::fprintf(stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError()); return 1; }
    bool software = false;
    SDL_Renderer* ren = make_renderer(win, force_sw, &software);
    if (!ren) { std::fprintf(stderr, "no renderer: %s\n", SDL_GetError()); return 1; }
        {
        SDL_RendererInfo ri;
        int ow = 0, oh = 0;
        SDL_GetRendererInfo(ren, &ri);
        SDL_GetRendererOutputSize(ren, &ow, &oh);
        std::fprintf(stderr, "mrm-shell: video=%s renderer=%s output=%dx%d\n", SDL_GetCurrentVideoDriver(), ri.name, ow, oh);
    }
    SDL_ShowCursor(SDL_DISABLE);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
    io.MouseDrawCursor = false;
    theme::load_fonts();
    theme::apply_style();
    ImGui_ImplSDL2_InitForSDLRenderer(win, ren);
    ImGui_ImplSDLRenderer2_Init(ren);

    // custom cursor: nearest-neighbour, integer scale
    uint8_t rgba[MRM_CURSOR_W * MRM_CURSOR_H * 4];
    mrm_build_cursor_rgba(rgba);
    SDL_Texture* cur = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, MRM_CURSOR_W, MRM_CURSOR_H);
    if (cur) {
        SDL_UpdateTexture(cur, nullptr, rgba, MRM_CURSOR_W * 4);
        SDL_SetTextureBlendMode(cur, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(cur, SDL_ScaleModeNearest);
    }

    CmdLog::instance().add(std::string("mrm-shell ") + MRM_VERSION + (g_demo ? " --demo" : "") + (software ? " (software renderer)" : ""), 0, g_demo);
    App* app = new App();
    if (start_view == "files") app->view = View::Files;
    else if (start_view == "terminal") app->open_terminal();
    else if (start_view == "health") { app->view = View::Health; std::vector<std::string> d; for (auto& x : app->store.devices()) if (x.is_disk()) d.push_back(x.path); app->health.scan_async(d); }
    else if (start_view == "installer") app->view = View::Installer;
    else if (start_view == "log") app->view = View::Log;
    int frame = 0, frames = 0;
    bool running = true;
    while (running) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            ImGui_ImplSDL2_ProcessEvent(&e);
            if (e.type == SDL_QUIT) running = false;
        }
        ImGui_ImplSDLRenderer2_NewFrame();
        ImGui_ImplSDL2_NewFrame();
        ImGui::NewFrame();
        app->draw(io.DisplaySize);
        ImGui::Render();
        SDL_SetRenderDrawColor(ren, 11, 67, 117, 255);
        SDL_RenderClear(ren);
        ImGui_ImplSDLRenderer2_RenderDrawData(ImGui::GetDrawData(), ren);
        if (cur) {
            int mx, my, ow, oh, ww, wh;
            SDL_GetMouseState(&mx, &my);
            SDL_GetRendererOutputSize(ren, &ow, &oh);
            SDL_GetWindowSize(win, &ww, &wh);
            if (ww > 0 && wh > 0) { mx = mx * ow / ww; my = my * oh / wh; }
            int s = mrm_cursor_scale(oh);
            SDL_Rect dst = {mx - MRM_CURSOR_HOTSPOT_X * s, my - MRM_CURSOR_HOTSPOT_Y * s, MRM_CURSOR_W * s, MRM_CURSOR_H * s};
            SDL_RenderCopy(ren, cur, nullptr, &dst);
        }
                if (++frames == 10 && shot.empty() && app->view == View::Hub) {
            // Self-check: the window centre must not still be the clear colour.
            int ow = 0, oh = 0;
            SDL_GetRendererOutputSize(ren, &ow, &oh);
            SDL_Rect r = {ow / 2, oh / 2, 1, 1};
            Uint32 px = 0;
            if (SDL_RenderReadPixels(ren, &r, SDL_PIXELFORMAT_ARGB8888, &px, 4) == 0) {
                int pr = (px >> 16) & 255, pg = (px >> 8) & 255, pb = px & 255;
                if (std::abs(pr - 11) < 4 && std::abs(pg - 67) < 4 && std::abs(pb - 117) < 4) {
                    std::fprintf(stderr, "mrm-shell: renderer draws nothing (centre pixel is the clear colour); exiting\n");
                    _exit(3);
                }
            }
            if (FILE* f = std::fopen("/run/mrm/ready", "w")) std::fclose(f);
            std::fprintf(stderr, "mrm-shell: first frames OK\n");
        }
        if (!shot.empty() && ++frame == 40) {
            SDL_Surface* sf = SDL_CreateRGBSurfaceWithFormat(0, io.DisplaySize.x, io.DisplaySize.y, 32, SDL_PIXELFORMAT_ARGB8888);
            SDL_RenderReadPixels(ren, nullptr, SDL_PIXELFORMAT_ARGB8888, sf->pixels, sf->pitch);
            SDL_SaveBMP(sf, shot.c_str());
            SDL_FreeSurface(sf);
            running = false;
        }
        SDL_RenderPresent(ren);
        if (software) SDL_Delay(10);
    }
    delete app;
    if (cur) SDL_DestroyTexture(cur);
    ImGui_ImplSDLRenderer2_Shutdown();
    ImGui_ImplSDL2_Shutdown();
    ImGui::DestroyContext();
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
