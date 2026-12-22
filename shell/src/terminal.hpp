#pragma once
#include <imgui.h>
#include <sys/types.h>

#include <deque>
#include <string>
#include <vector>

namespace mrm {

// Minimal VT100/xterm emulator on top of a forkpty() shell.
class Terminal {
public:
    Terminal();
    ~Terminal();
    bool start(const std::string& cwd);
    void stop();
    bool running() const { return pid_ > 0; }
    void send(const std::string& s);
    void draw(ImVec2 size);
    const std::string& start_dir() const { return start_dir_; }

private:
    struct Cell {
        char32_t ch = U' ';
        ImU32 fg = 0, bg = 0;  // 0 = default
        bool bold = false;
    };
    using Line = std::vector<Cell>;

    void pump();
    void reap();
    void feed(const char* p, size_t n);
    void put(char32_t c);
    void linefeed();
    void scroll_up(int n);
    void scroll_down(int n);
    void csi(char final);
    void sgr(const std::vector<int>& p);
    void erase_line(int mode);
    void erase_display(int mode);
    void resize(int cols, int rows);
    void clear_all();
    void handle_input();
    Cell blank() const;

    int fd_ = -1;
    pid_t pid_ = -1;
    int exit_status_ = 0;
    std::string start_dir_;
    int cols_ = 80, rows_ = 24;
    std::vector<Line> grid_;
    std::deque<Line> scrollback_;
    std::vector<Line> alt_saved_;
    bool alt_ = false;
    int cx_ = 0, cy_ = 0, top_ = 0, bot_ = 23, scx_ = 0, scy_ = 0;
    bool wrap_ = false;
    ImU32 cur_fg_ = 0, cur_bg_ = 0;
    bool cur_bold_ = false, cur_rev_ = false;
    int view_off_ = 0;
    bool focus_ = true;
    // parser
    enum class St { Ground, Esc, Csi, Osc, OscEsc, Skip1 } st_ = St::Ground;
    std::string csi_buf_;
    char32_t u8_cp_ = 0;
    int u8_need_ = 0;
};

}  // namespace mrm
