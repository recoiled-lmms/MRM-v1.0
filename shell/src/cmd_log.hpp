// Command log + guarded action plans (preview -> confirm -> run -> log).
#pragma once
#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace mrm {

extern bool g_demo;  // --demo: system-mutating commands are simulated, never executed

struct CmdEntry {
    std::string timestamp;
    std::string cmdline;
    int exit_code = 0;
    bool simulated = false;
    std::string detail;  // first line of output when the command failed
};

class CmdLog {
public:
    static CmdLog& instance();
    void add(const std::string& cmdline, int exit_code, bool simulated = false,
             const std::string& detail = "");
    std::vector<CmdEntry> snapshot() const;
    std::string format() const;
    // path may be a directory (a timestamped file name is appended). fsync()s the result.
    bool export_to(const std::string& path, std::string& written_path, std::string& err) const;

private:
    mutable std::mutex mu_;
    std::vector<CmdEntry> entries_;
};

std::string now_string();
std::string shell_quote(const std::string& s);
std::string join_cmdline(const std::vector<std::string>& argv);

// fork/exec (no shell), stdout+stderr captured, logged with exit code.
// mutating=true commands are simulated (logged, not run) in demo mode.
int run_command(const std::vector<std::string>& argv, std::string* output = nullptr,
                bool mutating = false);
// For in-process actions (file writes, renames): logs a pseudo command line.
void log_internal(const std::string& what, int rc, const std::string& detail = "");

struct StepCtx {
    std::string output;
    std::atomic<float>* progress = nullptr;
    void set_progress(float f) const {
        if (progress) progress->store(f);
    }
};

struct PlanStep {
    std::string title;
    std::string preview;  // exact command line / action, shown before anything runs
    std::function<int(StepCtx&)> run;
};

struct ActionPlan {
    std::string title;
    std::vector<std::string> warnings;
    std::vector<PlanStep> steps;
    std::string blocked_reason;           // non-empty => cannot be run
    std::function<void(bool)> on_done;    // invoked on the UI thread via poll_finished()
};

class PlanRunner {
public:
    ~PlanRunner();
    bool start(ActionPlan plan);
    bool busy() const { return busy_.load(); }
    float progress() const { return progress_.load(); }
    std::vector<std::string> lines() const;
    bool poll_finished();  // true once after completion (runs on_done on the calling thread)
    bool last_ok() const { return ok_; }

private:
    void run();
    std::thread th_;
    mutable std::mutex mu_;
    std::vector<std::string> lines_;
    std::atomic<bool> busy_{false};
    std::atomic<bool> finished_{false};
    std::atomic<float> progress_{0.f};
    bool ok_ = false;
    ActionPlan plan_;
};

}  // namespace mrm
