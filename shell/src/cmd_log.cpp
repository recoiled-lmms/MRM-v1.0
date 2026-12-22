#include "cmd_log.hpp"

#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <ctime>
#include <filesystem>

namespace mrm {

bool g_demo = false;

CmdLog& CmdLog::instance() {
    static CmdLog log;
    return log;
}

std::string now_string() {
    time_t t = time(nullptr);
    struct tm tm;
    localtime_r(&t, &tm);
    char b[32];
    strftime(b, sizeof b, "%Y-%m-%d %H:%M:%S", &tm);
    return b;
}

std::string shell_quote(const std::string& s) {
    if (!s.empty() &&
        s.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_@%+=:,./-") ==
            std::string::npos)
        return s;
    std::string o = "'";
    for (char c : s) {
        if (c == '\'')
            o += "'\\''";
        else
            o += c;
    }
    return o + "'";
}

std::string join_cmdline(const std::vector<std::string>& argv) {
    std::string o;
    for (size_t i = 0; i < argv.size(); ++i) {
        if (i) o += ' ';
        o += shell_quote(argv[i]);
    }
    return o;
}

void CmdLog::add(const std::string& cmdline, int exit_code, bool simulated, const std::string& detail) {
    std::lock_guard<std::mutex> lk(mu_);
    CmdEntry e;
    e.timestamp = now_string();
    e.cmdline = cmdline;
    e.exit_code = exit_code;
    e.simulated = simulated;
    e.detail = detail;
    entries_.push_back(std::move(e));
}

std::vector<CmdEntry> CmdLog::snapshot() const {
    std::lock_guard<std::mutex> lk(mu_);
    return entries_;
}

std::string CmdLog::format() const {
    std::string o = "Master Recovery Manager command log\nExported: " + now_string() + "\n\n";
    for (const auto& e : snapshot()) {
        o += "[" + e.timestamp + "] exit=" + std::to_string(e.exit_code);
        if (e.simulated) o += " (SIMULATED, demo mode)";
        o += "\n    " + e.cmdline + "\n";
        if (!e.detail.empty()) o += "    ! " + e.detail + "\n";
    }
    return o;
}

bool CmdLog::export_to(const std::string& path_in, std::string& written, std::string& err) const {
    namespace fs = std::filesystem;
    if (path_in.empty()) {
        err = "No destination path given";
        return false;
    }
    std::string path = path_in;
    std::error_code ec;
    if (path.back() == '/' || fs::is_directory(path, ec)) {
        if (path.back() != '/') path += '/';
        time_t t = time(nullptr);
        struct tm tm;
        localtime_r(&t, &tm);
        char ts[32];
        strftime(ts, sizeof ts, "%Y%m%d-%H%M%S", &tm);
        path += std::string("mrm-log-") + ts + ".txt";
    }
    std::string data = format();
    int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) {
        err = path + ": " + strerror(errno);
        return false;
    }
    size_t off = 0;
    while (off < data.size()) {
        ssize_t n = ::write(fd, data.data() + off, data.size() - off);
        if (n < 0) {
            if (errno == EINTR) continue;
            err = path + ": " + strerror(errno);
            ::close(fd);
            return false;
        }
        off += static_cast<size_t>(n);
    }
    if (::fsync(fd) != 0) {
        err = path + ": fsync: " + strerror(errno);
        ::close(fd);
        return false;
    }
    ::close(fd);
    written = path;
    return true;
}

int run_command(const std::vector<std::string>& argv, std::string* output, bool mutating) {
    std::string line = join_cmdline(argv);
    if (output) output->clear();
    if (argv.empty()) return 127;
    if (g_demo && mutating) {
        CmdLog::instance().add(line, 0, true);
        if (output) *output = "(demo mode: command not executed)";
        return 0;
    }
    int pfd[2];
    if (pipe(pfd) != 0) {
        CmdLog::instance().add(line, 127, false, std::string("pipe: ") + strerror(errno));
        return 127;
    }
    pid_t pid = fork();
    if (pid < 0) {
        close(pfd[0]);
        close(pfd[1]);
        CmdLog::instance().add(line, 127, false, std::string("fork: ") + strerror(errno));
        return 127;
    }
    if (pid == 0) {
        dup2(pfd[1], 1);
        dup2(pfd[1], 2);
        close(pfd[0]);
        close(pfd[1]);
        int nul = open("/dev/null", O_RDONLY);
        if (nul >= 0) dup2(nul, 0);
        setenv("LC_ALL", "C", 1);
        std::vector<char*> av;
        for (const auto& a : argv) av.push_back(const_cast<char*>(a.c_str()));
        av.push_back(nullptr);
        execvp(av[0], av.data());
        _exit(127);
    }
    close(pfd[1]);
    std::string out;
    char buf[4096];
    for (;;) {
        ssize_t n = read(pfd[0], buf, sizeof buf);
        if (n > 0) {
            if (out.size() < (4u << 20)) out.append(buf, static_cast<size_t>(n));
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else {
            break;
        }
    }
    close(pfd[0]);
    int st = 0;
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {
    }
    int rc = WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
    std::string detail;
    if (rc != 0) {
        size_t e = out.find('\n');
        detail = out.substr(0, e == std::string::npos ? out.size() : e);
        if (rc == 127 && detail.empty()) detail = "command not found: " + argv[0];
    }
    CmdLog::instance().add(line, rc, false, detail);
    if (output) *output = std::move(out);
    return rc;
}

void log_internal(const std::string& what, int rc, const std::string& detail) {
    CmdLog::instance().add(what, rc, false, detail);
}

PlanRunner::~PlanRunner() {
    if (th_.joinable()) th_.join();
}

bool PlanRunner::start(ActionPlan plan) {
    if (busy_.load()) return false;
    if (th_.joinable()) th_.join();
    plan_ = std::move(plan);
    {
        std::lock_guard<std::mutex> lk(mu_);
        lines_.clear();
    }
    ok_ = false;
    progress_ = 0.f;
    finished_ = false;
    busy_ = true;
    th_ = std::thread([this] { run(); });
    return true;
}

std::vector<std::string> PlanRunner::lines() const {
    std::lock_guard<std::mutex> lk(mu_);
    return lines_;
}

void PlanRunner::run() {
    auto push = [this](const std::string& s) {
        std::lock_guard<std::mutex> lk(mu_);
        lines_.push_back(s);
    };
    bool ok = true;
    for (const auto& step : plan_.steps) {
        push("> " + step.title);
        progress_ = 0.f;
        StepCtx ctx;
        ctx.progress = &progress_;
        int rc = 0;
        try {
            if (step.run) rc = step.run(ctx);
        } catch (const std::exception& e) {
            rc = 1;
            ctx.output += std::string("exception: ") + e.what();
        }
        if (!ctx.output.empty()) {
            std::string o = ctx.output;
            while (!o.empty() && (o.back() == '\n' || o.back() == '\r')) o.pop_back();
            if (o.size() > 600) o = o.substr(0, 600) + " ...";
            push("    " + o);
        }
        if (rc != 0) {
            push("[FAILED] exit code " + std::to_string(rc) + " - remaining steps skipped");
            ok = false;
            break;
        }
        progress_ = 1.f;
    }
    if (ok) push("[OK] " + plan_.title + " completed");
    ok_ = ok;
    finished_ = true;
    busy_ = false;
}

bool PlanRunner::poll_finished() {
    if (!finished_.exchange(false)) return false;
    if (th_.joinable()) th_.join();
    if (plan_.on_done) plan_.on_done(ok_);
    return true;
}

}  // namespace mrm
