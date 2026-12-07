#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <random>
#include <stop_token>
#include <string>

#include <opencv2/core.hpp>

#include "core/account_store.hpp"
#include "core/config.hpp"
#include "driver/adb_driver.hpp"
#include "driver/ipc_driver.hpp"
#include "driver/mumu_manager.hpp"
#include "vision/matcher.hpp"
#include "vision/ocr_engine.hpp"

namespace coca {

enum class LogLevel {
    Debug,
    Info,
    Warn,
    Error
};

inline std::string log_level_to_string(LogLevel lvl) {
    switch (lvl) {
        case LogLevel::Debug: return "DEBUG";
        case LogLevel::Info:  return "INFO";
        case LogLevel::Warn:  return "WARN";
        case LogLevel::Error: return "ERROR";
    }
    return "INFO";
}

enum class BotMode {
    Normal,
    DonateOnly
};

inline std::string bot_mode_to_text(BotMode mode) {
    return mode == BotMode::DonateOnly ? "纯捐兵模式" : "正常模式";
}

struct DailyStats {
    std::string date;
    int64_t gold = 0;
    int64_t elixir = 0;
    int64_t dark = 0;
    int donated = 0;
    int battles = 0;
    int wins = 0;
    int ranked_battles = 0;
    int war_battles = 0;
};

struct ResourceSnapshot {
    int64_t gold = -1;
    int64_t elixir = -1;
    int64_t dark = -1;
    int gold_pct = -1;    // 0..100 when known, -1 if unknown
    int elixir_pct = -1;
    int dark_pct = -1;
    int free_builders = -1;
    int total_builders = -1;
    bool valid = false;
};

struct DonateModeState {
    BotMode mode = BotMode::Normal;
    bool entered_by_schedule = false;
    bool entered_by_resource = false;
    std::string reason;
};

struct TaskHooks {
    std::function<VmProfile()> get_profile;
    std::function<AppSettings()> get_app_settings;
    std::function<BotMode()> get_mode;
    std::function<bool()> should_stop;
    std::function<bool()> is_paused;
    std::function<void(const cv::Mat&, double)> on_frame;
    std::function<void(const std::string&)> on_status;
    std::function<void(LogLevel, const std::string&, const std::string&, const cv::Mat*)> on_log;
    std::function<void(int64_t, int64_t, int64_t, bool)> on_loot;
    std::function<void(int)> on_donate;
    std::function<void(bool)> on_ranked_battle;
    std::function<void(bool)> on_war_battle;
    std::function<void(const ResourceSnapshot&)> on_resources;
    AccountStore* account_store = nullptr;
};

class TaskContext {
public:
    TaskContext(int vm_id,
                IpcDriver& ipc,
                AdbDriver& adb,
                MuMuManager& mumu,
                Matcher& matcher,
                OcrEngine& ocr,
                TaskHooks hooks = {});

    int vm_id() const { return vm_id_; }

    AppSettings app_settings() const;
    VmProfile profile() const;
    BotMode current_mode() const;
    AccountStore* account_store() const { return hooks_.account_store; }
    std::string active_account_key() const;

    void bind_stop_token(std::stop_token token);
    void set_stop_flag(bool stop);
    bool should_stop() const;
    bool is_paused() const;
    // Blocks while paused until resumed or stopped. Returns false if stopped.
    bool wait_if_paused() const;

    // Sleeps up to `ms`, waking early on stop request. Returns false if interrupted.
    bool sleep_interruptible(int ms) const;

    // Driver & frame operations
    void set_adb_endpoint(std::string host, int port);
    std::string adb_host() const;
    int adb_port() const;

    bool ensure_ipc_connected();
    bool capture(cv::Mat& out_bgr, bool allow_adb_fallback = true);
    cv::Mat latest_frame() const;

    bool tap(int x, int y, int hold_ms = 35);
    bool tap_random(int x, int y, int jitter = 5, int hold_ms = 35);
    bool swipe(int x1, int y1, int x2, int y2, int duration_ms = 280, int steps = 16);
    bool two_finger_swipe(int x1_s, int y1_s, int x1_e, int y1_e,
                          int x2_s, int y2_s, int x2_e, int y2_e,
                          int duration_ms = 320, int steps = 16);
    bool pinch_zoom_out(int cx = 640, int cy = 360);
    bool press_back();

    // Vision helpers
    MatchResult find_template(const cv::Mat& frame,
                              const std::string& name,
                              double threshold = 0.80,
                              const RectI& roi = {}) const;

    bool tap_template(const cv::Mat& frame,
                      const std::string& name,
                      double threshold = 0.80,
                      const RectI& roi = {},
                      int wait_after_ms = 300);

    bool capture_and_tap_template(const std::string& name,
                                  double threshold = 0.80,
                                  const RectI& roi = {},
                                  int wait_after_ms = 300);

    // Closed-loop polling & tap verification primitives
    bool wait_until(int timeout_ms,
                    int poll_ms,
                    const std::function<bool(const cv::Mat&)>& predicate,
                    cv::Mat* out_frame = nullptr);
    bool tap_and_verify(int x,
                        int y,
                        int jitter,
                        int timeout_ms,
                        int poll_ms,
                        const std::function<bool(const cv::Mat&)>& verified,
                        cv::Mat* out_frame = nullptr,
                        int max_retries = 2);

    OcrResult ocr(const cv::Mat& frame, const RectI& roi = {}) const;
    std::optional<OcrLine> find_text(const cv::Mat& frame,
                                     const std::string& keyword_utf8,
                                     const RectI& roi = {},
                                     float min_conf = 0.50f) const;
    bool tap_text(const cv::Mat& frame,
                  const std::string& keyword_utf8,
                  const RectI& roi = {},
                  float min_conf = 0.50f,
                  int wait_after_ms = 300);
    std::optional<int64_t> ocr_number(const cv::Mat& frame, const RectI& roi = {}) const;

    // Status, logs, stats, freeze detection
    void set_status(const std::string& status_text);
    void log(LogLevel level,
             const std::string& task_name,
             const std::string& message,
             const cv::Mat* screenshot = nullptr);
    void log_debug(const std::string& task_name, const std::string& message);
    void log_info(const std::string& task_name, const std::string& message);
    void log_warn(const std::string& task_name, const std::string& message);
    void log_error(const std::string& task_name,
                   const std::string& message,
                   const cv::Mat* screenshot = nullptr);

    void add_loot_stats(int64_t gold, int64_t elixir, int64_t dark, bool win);
    void add_donate_count(int count);
    void add_ranked_battle(bool win);
    void add_war_battle(bool win);

    ResourceSnapshot last_resources() const;
    void update_resources(const ResourceSnapshot& res);

    void reset_activity_timer();
    void update_activity_from_frame(const cv::Mat& frame);
    int seconds_since_last_change() const;

    // Direct subsystem access for recovery & advanced tasks
    IpcDriver& ipc() { return ipc_; }
    AdbDriver& adb() { return adb_; }
    MuMuManager& mumu() { return mumu_; }
    Matcher& matcher() { return matcher_; }
    OcrEngine& ocr_engine() { return ocr_; }

private:
    int vm_id_ = 0;
    IpcDriver& ipc_;
    AdbDriver& adb_;
    MuMuManager& mumu_;
    Matcher& matcher_;
    OcrEngine& ocr_;
    TaskHooks hooks_;

    std::stop_token stop_token_;
    std::atomic<bool> stop_flag_{false};

    mutable std::mutex data_mutex_;
    std::string adb_host_ = "127.0.0.1";
    int adb_port_ = 16384;
    cv::Mat latest_frame_;
    cv::Mat activity_ref_frame_;
    std::chrono::steady_clock::time_point last_change_time_;
    ResourceSnapshot last_resources_;
    std::mt19937 rng_;
};

} // namespace coca
