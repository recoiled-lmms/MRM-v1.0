#include "terminal.hpp"

#include <fcntl.h>
#include <pty.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstring>

#include "cmd_log.hpp"
#include "theme.hpp"

namespace mrm {

static const ImU32 kDefFg = IM_COL32(204, 204, 204, 255);
static const ImU32 kDefBg = IM_COL32(12, 12, 12, 255);

static ImU32 xterm_color(int n) {
    static const int base[16][3] = {{0, 0, 0}, {205, 49, 49}, {13, 188, 121}, {229, 229, 16},
                                    {36, 114, 200}, {188, 63, 188}, {17, 168, 205}, {229, 229, 229},
                                    {102, 102, 102}, {241, 76, 76}, {35, 209, 139}, {245, 245, 67},
                                    {59, 142, 234}, {214, 112, 214}, {41, 184, 219}, {255, 255, 255}};
    if (n < 16) return IM_COL32(base[n][0], base[n][1], base[n][2], 255);
    if (n < 232) {
        n -= 16;
        auto lv = [](int v) { return v ? 55 + v * 40 : 0; };
        return IM_COL32(lv(n / 36), lv((n / 6) % 6), lv(n % 6), 255);
    }
    int g = 8 + (n - 232) * 10;
    return IM_COL32(g, g, g, 255);
}

static std::string utf8(char32_t c) {
    std::string s;
    if (c < 0x80) s += (char)c;
    else if (c < 0x800) { s += (char)(0xC0 | (c >> 6)); s += (char)(0x80 | (c & 0x3F)); }
    else if (c < 0x10000) { s += (char)(0xE0 | (c >> 12)); s += (char)(0x80 | ((c >> 6) & 0x3F)); s += (char)(0x80 | (c & 0x3F)); }
    else { s += (char)(0xF0 | (c >> 18)); s += (char)(0x80 | ((c >> 12) & 0x3F)); s += (char)(0x80 | ((c >> 6) & 0x3F)); s += (char)(0x80 | (c & 0x3F)); }
    return s;
}

Terminal::Terminal() { resize(80, 24); }
Terminal::~Terminal() { stop(); }

Terminal::Cell Terminal::blank() const {
    Cell c;
    c.bg = cur_bg_;
    return c;
}

void Terminal::resize(int cols, int rows) {
    cols = std::max(10, cols);
    rows = std::max(3, rows);
    std::vector<Line> ng((size_t)rows, Line((size_t)cols));
    for (int r = 0; r < std::min(rows, rows_) && r < (int)grid_.size(); ++r)
        for (int c = 0; c < std::min(cols, cols_) && c < (int)grid_[r].size(); ++c) ng[r][c] = grid_[r][c];
    grid_ = std::move(ng);
    cols_ = cols;
    rows_ = rows;
    top_ = 0;
    bot_ = rows - 1;
    cx_ = std::min(cx_, cols - 1);
    cy_ = std::min(cy_, rows - 1);
    wrap_ = false;
    if (fd_ >= 0) {
        struct winsize ws = {(unsigned short)rows, (unsigned short)cols, 0, 0};
        ioctl(fd_, TIOCSWINSZ, &ws);
    }
}

bool Terminal::start(const std::string& cwd) {
    stop();
    start_dir_ = cwd;
    clear_all();
    struct winsize ws = {(unsigned short)rows_, (unsigned short)cols_, 0, 0};
    int fd = -1;
    pid_t pid = forkpty(&fd, nullptr, nullptr, &ws);
    if (pid < 0) {
        log_internal("forkpty", errno, strerror(errno));
        return false;
    }
    if (pid == 0) {
        if (chdir(cwd.c_str()) != 0) (void)!chdir("/");
        setenv("TERM", "xterm-256color", 1);
        setenv("HOME", "/root", 0);
        setenv("LANG", "C.UTF-8", 0);
        const char* sh = access("/bin/bash", X_OK) == 0 ? "/bin/bash" : "/bin/sh";
        execl(sh, "sh", "-l", (char*)nullptr);
        _exit(127);
    }
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    fd_ = fd;
    pid_ = pid;
    log_internal("forkpty: /bin/sh -l (cwd=" + shell_quote(cwd) + ")", 0);
    return true;
}

void Terminal::stop() {
    if (pid_ > 0) {
        kill(pid_, SIGHUP);
        int st;
        usleep(20000);
        if (waitpid(pid_, &st, WNOHANG) == 0) {
            kill(pid_, SIGKILL);
            waitpid(pid_, &st, 0);
        }
    }
    if (fd_ >= 0) close(fd_);
    fd_ = -1;
    pid_ = -1;
}

void Terminal::clear_all() {
    cur_fg_ = cur_bg_ = 0;
    cur_bold_ = cur_rev_ = false;
    for (auto& l : grid_) std::fill(l.begin(), l.end(), Cell());
    scrollback_.clear();
    cx_ = cy_ = 0;
    top_ = 0;
    bot_ = rows_ - 1;
    wrap_ = false;
    alt_ = false;
    view_off_ = 0;
    st_ = St::Ground;
}

void Terminal::send(const std::string& s) {
    if (fd_ < 0) return;
    size_t off = 0;
    while (off < s.size()) {
        ssize_t n = write(fd_, s.data() + off, s.size() - off);
        if (n < 0) {
            if (errno == EINTR || errno == EAGAIN) continue;
            return;
        }
        off += (size_t)n;
    }
}

void Terminal::reap() {
    if (pid_ <= 0) return;
    int st = 0;
    if (waitpid(pid_, &st, WNOHANG) == pid_) {
        exit_status_ = WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
        pid_ = -1;
        if (fd_ >= 0) close(fd_);
        fd_ = -1;
    }
}

void Terminal::pump() {
    if (fd_ < 0) return;
    char buf[8192];
    for (int i = 0; i < 16; ++i) {
        ssize_t n = read(fd_, buf, sizeof buf);
        if (n > 0) feed(buf, (size_t)n);
        else if (n < 0 && errno == EINTR) continue;
        else break;
    }
    reap();
}

void Terminal::linefeed() {
    if (cy_ == bot_) scroll_up(1);
    else if (cy_ < rows_ - 1) ++cy_;
}

void Terminal::scroll_up(int n) {
    for (int k = 0; k < n; ++k) {
        if (top_ == 0 && !alt_) {
            scrollback_.push_back(grid_[0]);
            if (scrollback_.size() > 2000) scrollback_.pop_front();
        }
        for (int r = top_; r < bot_; ++r) grid_[r] = grid_[r + 1];
        grid_[bot_] = Line((size_t)cols_, blank());
    }
}

void Terminal::scroll_down(int n) {
    for (int k = 0; k < n; ++k) {
        for (int r = bot_; r > top_; --r) grid_[r] = grid_[r - 1];
        grid_[top_] = Line((size_t)cols_, blank());
    }
}

void Terminal::put(char32_t ch) {
    if (wrap_) {
        cx_ = 0;
        linefeed();
        wrap_ = false;
    }
    Cell c;
    c.ch = ch;
    c.fg = cur_rev_ ? (cur_bg_ ? cur_bg_ : kDefBg) : cur_fg_;
    c.bg = cur_rev_ ? (cur_fg_ ? cur_fg_ : kDefFg) : cur_bg_;
    c.bold = cur_bold_;
    grid_[cy_][cx_] = c;
    if (cx_ >= cols_ - 1) wrap_ = true;
    else ++cx_;
}

void Terminal::erase_line(int mode) {
    int a = 0, b = cols_;
    if (mode == 0) a = cx_;
    else if (mode == 1) b = cx_ + 1;
    for (int c = a; c < b; ++c) grid_[cy_][c] = blank();
}

void Terminal::erase_display(int mode) {
    if (mode == 0) {
        erase_line(0);
        for (int r = cy_ + 1; r < rows_; ++r) grid_[r] = Line((size_t)cols_, blank());
    } else if (mode == 1) {
        erase_line(1);
        for (int r = 0; r < cy_; ++r) grid_[r] = Line((size_t)cols_, blank());
    } else {
        for (int r = 0; r < rows_; ++r) grid_[r] = Line((size_t)cols_, blank());
        if (mode == 3) scrollback_.clear();
    }
}

void Terminal::sgr(const std::vector<int>& p) {
    for (size_t i = 0; i < p.size(); ++i) {
        int v = p[i];
        if (v == 0) { cur_fg_ = cur_bg_ = 0; cur_bold_ = cur_rev_ = false; }
        else if (v == 1) cur_bold_ = true;
        else if (v == 22) cur_bold_ = false;
        else if (v == 7) cur_rev_ = true;
        else if (v == 27) cur_rev_ = false;
        else if (v >= 30 && v <= 37) cur_fg_ = xterm_color(v - 30);
        else if (v >= 90 && v <= 97) cur_fg_ = xterm_color(v - 90 + 8);
        else if (v >= 40 && v <= 47) cur_bg_ = xterm_color(v - 40);
        else if (v >= 100 && v <= 107) cur_bg_ = xterm_color(v - 100 + 8);
        else if (v == 39) cur_fg_ = 0;
        else if (v == 49) cur_bg_ = 0;
        else if ((v == 38 || v == 48) && i + 1 < p.size()) {
            ImU32 col = 0;
            if (p[i + 1] == 5 && i + 2 < p.size()) { col = xterm_color(std::clamp(p[i + 2], 0, 255)); i += 2; }
            else if (p[i + 1] == 2 && i + 4 < p.size()) { col = IM_COL32(p[i + 2] & 255, p[i + 3] & 255, p[i + 4] & 255, 255); i += 4; }
            (v == 38 ? cur_fg_ : cur_bg_) = col;
        }
    }
}

void Terminal::csi(char fin) {
    std::string buf = csi_buf_;
    bool priv = !buf.empty() && buf[0] == '?';
    if (priv || (!buf.empty() && (buf[0] == '>' || buf[0] == '='))) buf.erase(0, 1);
    std::vector<int> p;
    {
        std::string num;
        bool any = false;
        for (char c : buf) {
            if (c >= '0' && c <= '9') { num += c; any = true; }
            else if (c == ';') { p.push_back(any ? atoi(num.c_str()) : 0); num.clear(); any = false; }
        }
        p.push_back(any ? atoi(num.c_str()) : 0);
    }
    auto arg = [&](size_t i, int def) { return (i < p.size() && p[i] > 0) ? p[i] : def; };
    wrap_ = (fin == 'm') ? wrap_ : false;
    switch (fin) {
        case 'A': cy_ = std::max(top_, cy_ - arg(0, 1)); break;
        case 'B': cy_ = std::min(bot_, cy_ + arg(0, 1)); break;
        case 'C': cx_ = std::min(cols_ - 1, cx_ + arg(0, 1)); break;
        case 'D': cx_ = std::max(0, cx_ - arg(0, 1)); break;
        case 'E': cx_ = 0; cy_ = std::min(bot_, cy_ + arg(0, 1)); break;
        case 'F': cx_ = 0; cy_ = std::max(top_, cy_ - arg(0, 1)); break;
        case 'G': cx_ = std::clamp(arg(0, 1) - 1, 0, cols_ - 1); break;
        case 'd': cy_ = std::clamp(arg(0, 1) - 1, 0, rows_ - 1); break;
        case 'H': case 'f':
            cy_ = std::clamp(arg(0, 1) - 1, 0, rows_ - 1);
            cx_ = std::clamp(arg(1, 1) - 1, 0, cols_ - 1);
            break;
        case 'J': erase_display(p[0]); break;
        case 'K': erase_line(p[0]); break;
        case 'L': { int n = arg(0, 1); int sb = bot_; if (cy_ >= top_ && cy_ <= bot_) { int st = top_; top_ = cy_; scroll_down(n); top_ = st; (void)sb; } break; }
        case 'M': { int n = arg(0, 1); if (cy_ >= top_ && cy_ <= bot_) { int st = top_; bool a = alt_; alt_ = true; top_ = cy_; scroll_up(n); top_ = st; alt_ = a; } break; }
        case 'P': { int n = std::min(arg(0, 1), cols_ - cx_); auto& l = grid_[cy_]; l.erase(l.begin() + cx_, l.begin() + cx_ + n); l.resize((size_t)cols_, blank()); break; }
        case '@': { int n = std::min(arg(0, 1), cols_ - cx_); auto& l = grid_[cy_]; l.insert(l.begin() + cx_, (size_t)n, blank()); l.resize((size_t)cols_); break; }
        case 'X': { int n = std::min(arg(0, 1), cols_ - cx_); for (int i = 0; i < n; ++i) grid_[cy_][cx_ + i] = blank(); break; }
        case 'S': scroll_up(arg(0, 1)); break;
        case 'T': scroll_down(arg(0, 1)); break;
        case 'm': sgr(p); break;
        case 'r':
            top_ = std::clamp(arg(0, 1) - 1, 0, rows_ - 1);
            bot_ = std::clamp(arg(1, rows_) - 1, top_, rows_ - 1);
            cx_ = 0;
            cy_ = top_;
            break;
        case 's': scx_ = cx_; scy_ = cy_; break;
        case 'u': cx_ = scx_; cy_ = scy_; break;
        case 'n':
            if (p[0] == 6) send("\x1b[" + std::to_string(cy_ + 1) + ";" + std::to_string(cx_ + 1) + "R");
            break;
        case 'c': send("\x1b[?1;2c"); break;
        case 'h': case 'l':
            if (priv)
                for (int v : p)
                    if (v == 1049 || v == 47 || v == 1047) {
                        bool on = fin == 'h';
                        if (on && !alt_) { alt_saved_ = grid_; alt_ = true; scx_ = cx_; scy_ = cy_; erase_display(2); cx_ = cy_ = 0; }
                        else if (!on && alt_) { grid_ = alt_saved_; alt_ = false; cx_ = scx_; cy_ = scy_; }
                    }
            break;
        default: break;
    }
}

void Terminal::feed(const char* d, size_t n) {
    view_off_ = 0;
    for (size_t i = 0; i < n; ++i) {
        unsigned char b = (unsigned char)d[i];
        switch (st_) {
            case St::Ground:
                if (u8_need_ > 0) {
                    if ((b & 0xC0) == 0x80) { u8_cp_ = (u8_cp_ << 6) | (b & 0x3F); if (--u8_need_ == 0) put(u8_cp_); continue; }
                    u8_need_ = 0;
                }
                if (b == 0x1B) st_ = St::Esc;
                else if (b == 0x08) { if (cx_ > 0) --cx_; wrap_ = false; }
                else if (b == 0x09) { cx_ = std::min(cols_ - 1, (cx_ / 8 + 1) * 8); wrap_ = false; }
                else if (b == 0x0A || b == 0x0B || b == 0x0C) { linefeed(); wrap_ = false; }
                else if (b == 0x0D) { cx_ = 0; wrap_ = false; }
                else if (b < 0x20 || b == 0x7F) {}
                else if (b < 0x80) put(b);
                else if ((b & 0xE0) == 0xC0) { u8_cp_ = b & 0x1F; u8_need_ = 1; }
                else if ((b & 0xF0) == 0xE0) { u8_cp_ = b & 0x0F; u8_need_ = 2; }
                else if ((b & 0xF8) == 0xF0) { u8_cp_ = b & 0x07; u8_need_ = 3; }
                break;
            case St::Esc:
                st_ = St::Ground;
                if (b == '[') { st_ = St::Csi; csi_buf_.clear(); }
                else if (b == ']') st_ = St::Osc;
                else if (b == '(' || b == ')' || b == '#') st_ = St::Skip1;
                else if (b == '7') { scx_ = cx_; scy_ = cy_; }
                else if (b == '8') { cx_ = scx_; cy_ = scy_; }
                else if (b == 'M') { if (cy_ == top_) scroll_down(1); else if (cy_ > 0) --cy_; }
                else if (b == 'D') linefeed();
                else if (b == 'E') { cx_ = 0; linefeed(); }
                else if (b == 'c') { clear_all(); }
                break;
            case St::Csi:
                if (b >= 0x40 && b <= 0x7E) { csi((char)b); st_ = St::Ground; }
                else if (csi_buf_.size() < 64) csi_buf_ += (char)b;
                break;
            case St::Osc:
                if (b == 0x07) st_ = St::Ground;
                else if (b == 0x1B) st_ = St::OscEsc;
                break;
            case St::OscEsc: st_ = St::Ground; break;
            case St::Skip1: st_ = St::Ground; break;
        }
    }
}

void Terminal::handle_input() {
    ImGuiIO& io = ImGui::GetIO();
    for (int i = 0; i < io.InputQueueCharacters.Size; ++i) {
        ImWchar c = io.InputQueueCharacters[i];
        if (c >= 32 && c != 127) send(utf8(c));
    }
    io.InputQueueCharacters.resize(0);
    if (io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_PageUp)) { view_off_ = std::min<int>((int)scrollback_.size(), view_off_ + rows_ / 2); return; }
    if (io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_PageDown)) { view_off_ = std::max(0, view_off_ - rows_ / 2); return; }
    struct K { ImGuiKey k; const char* s; };
    static const K keys[] = {
        {ImGuiKey_Enter, "\r"}, {ImGuiKey_KeypadEnter, "\r"}, {ImGuiKey_Backspace, "\x7f"}, {ImGuiKey_Tab, "\t"},
        {ImGuiKey_Escape, "\x1b"}, {ImGuiKey_UpArrow, "\x1b[A"}, {ImGuiKey_DownArrow, "\x1b[B"},
        {ImGuiKey_RightArrow, "\x1b[C"}, {ImGuiKey_LeftArrow, "\x1b[D"}, {ImGuiKey_Home, "\x1b[H"},
        {ImGuiKey_End, "\x1b[F"}, {ImGuiKey_Delete, "\x1b[3~"}, {ImGuiKey_Insert, "\x1b[2~"},
        {ImGuiKey_PageUp, "\x1b[5~"}, {ImGuiKey_PageDown, "\x1b[6~"}};
    for (const auto& k : keys)
        if (ImGui::IsKeyPressed(k.k, true)) send(k.s);
    if (io.KeyCtrl)
        for (int k = ImGuiKey_A; k <= ImGuiKey_Z; ++k)
            if (ImGui::IsKeyPressed((ImGuiKey)k, true)) send(std::string(1, (char)(1 + k - ImGuiKey_A)));
}

void Terminal::draw(ImVec2 size) {
    ImGui::PushFont(theme::fonts.mono);
    float cw = ImGui::CalcTextSize("M").x, ch = ImGui::GetTextLineHeight();
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImGui::ColorConvertU32ToFloat4(kDefBg));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(4, 4));
    ImGui::BeginChild("##term", size, false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_AlwaysUseWindowPadding);
    ImVec2 avail = ImGui::GetContentRegionAvail();
    int nc = std::max(20, (int)(avail.x / cw)), nr = std::max(5, (int)(avail.y / ch));
    if (nc != cols_ || nr != rows_) resize(nc, nr);
    ImVec2 p0 = ImGui::GetCursorScreenPos();
    if (ImGui::InvisibleButton("##tf", avail)) focus_ = true;
    if (ImGui::IsMouseClicked(0) && !ImGui::IsItemHovered()) focus_ = false;
    if (ImGui::IsItemHovered() && ImGui::GetIO().MouseWheel != 0)
        view_off_ = std::clamp(view_off_ + (int)(ImGui::GetIO().MouseWheel * 3), 0, (int)scrollback_.size());
    pump();
    if (focus_ && pid_ > 0) handle_input();
    else if (pid_ <= 0 && focus_ && ImGui::IsKeyPressed(ImGuiKey_Enter)) start(start_dir_);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImFont* f = ImGui::GetFont();
    float fs = ImGui::GetFontSize();
    for (int r = 0; r < rows_; ++r) {
        long idx = (long)scrollback_.size() - view_off_ + r;
        const Line* line = idx < (long)scrollback_.size() ? &scrollback_[(size_t)idx] : &grid_[(size_t)(idx - (long)scrollback_.size())];
        float y = p0.y + r * ch;
        int ncell = std::min<int>(cols_, (int)line->size());
        for (int c = 0; c < ncell;) {
            const Cell& a = (*line)[c];
            int e = c + 1;
            while (e < ncell && (*line)[e].fg == a.fg && (*line)[e].bg == a.bg && (*line)[e].bold == a.bold) ++e;
            if (a.bg) dl->AddRectFilled(ImVec2(p0.x + c * cw, y), ImVec2(p0.x + e * cw, y + ch), a.bg);
            std::string run;
            bool nonblank = false;
            for (int k = c; k < e; ++k) { run += utf8((*line)[k].ch); nonblank |= (*line)[k].ch != U' '; }
            if (nonblank) {
                ImU32 col = a.fg ? a.fg : kDefFg;
                if (a.bold && !a.fg) col = IM_COL32(255, 255, 255, 255);
                dl->AddText(f, fs, ImVec2(p0.x + c * cw, y), col, run.c_str());
            }
            c = e;
        }
    }
    if (view_off_ == 0 && pid_ > 0) {
        ImVec2 a(p0.x + cx_ * cw, p0.y + cy_ * ch), b(a.x + cw, a.y + ch);
        if (focus_) dl->AddRectFilled(a, b, IM_COL32(220, 220, 220, 200));
        else dl->AddRect(a, b, IM_COL32(220, 220, 220, 255));
    }
    if (pid_ <= 0) {
        std::string msg = "[shell exited with status " + std::to_string(exit_status_) + " - press Enter to restart]";
        dl->AddText(f, fs, ImVec2(p0.x, p0.y + std::min(cy_ + 1, rows_ - 1) * ch), IM_COL32(255, 200, 80, 255), msg.c_str());
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    ImGui::PopFont();
}

}  // namespace mrm
