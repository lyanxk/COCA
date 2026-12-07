#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <opencv2/core.hpp>

#include "core/account_store.hpp"
#include "core/config.hpp"
#include "core/task_context.hpp"
#include "driver/adb_driver.hpp"
#include "driver/ipc_driver.hpp"
#include "driver/mumu_manager.hpp"
#include "vision/matcher.hpp"
#include "vision/ocr_engine.hpp"

namespace coca {

struct LogEntry {
    uint64_t id = 0;
    std::string ts;
    int vm = -1;
    std::string level;
    std::string task;
    std::string message;
    std::string screenshot;
};

struct VmOverview {
    int id = 0;
    std::string name;
    bool vm_running = false;
    bool bot_running = false;
    bool bot_paused = false;
    std::string account_name;
    int account_xp = 0;
    std::string status_text = "未启动";
    std::string mode_text = "正常模式";
    double capture_ms = 0.0;
    double fps = 0.0;
    DailyStats stats;
    std::string profile_summary;
};

struct HostMetrics {
    double cpu_pct = 0.0;
    double rss_mb = 0.0;
};

class Scheduler {
public:
    static constexpr int kVmCount = ConfigManager::kVmCount;
    static constexpr size_t kMaxLogRingSize = 1000;

    using EventCallback = std::function<void(const std::string& event_name, const std::string& json_payload)>;

    Scheduler(ConfigManager& config,
              MuMuManager& mumu,
              AdbDriver& adb,
              Matcher& matcher,
              OcrEngine& ocr);
    ~Scheduler();

    Scheduler(const Scheduler&) = delete;
    Scheduler& operator=(const Scheduler&) = delete;

    // Lifecycle
    void init();
    void start_auto_bots();
    bool start_vm_bot(int vm_id);
    bool pause_vm_bot(int vm_id);
    bool resume_vm_bot(int vm_id);
    bool stop_vm_bot(int vm_id);
    void stop_all();
    bool is_bot_running(int vm_id) const;
    bool is_bot_paused(int vm_id) const;

    // Live frame preview & on-demand capture (works even when bot is stopped)
    bool get_frame(int vm_id,
                   cv::Mat& out_bgr,
                   bool force_fresh = false,
                   double* out_capture_ms = nullptr);

    // Overview & metrics
    VmOverview get_vm_overview(int vm_id) const;
    std::vector<VmOverview> get_all_overviews() const;
    HostMetrics get_host_metrics();

    // Logs & exception screenshots
    void append_log(int vm_id,
                    LogLevel level,
                    const std::string& task_name,
                    const std::string& message,
                    const cv::Mat* screenshot = nullptr);

    std::vector<LogEntry> query_logs(int vm_filter = -1,
                                     const std::string& level_filter = "",
                                     size_t limit = 200) const;

    std::string save_screenshot(int vm_id, const std::string& tag, const cv::Mat& frame_bgr);
    std::filesystem::path screenshot_path(const std::string& filename) const;

    // SSE event subscriptions
    uint64_t subscribe_events(EventCallback cb);
    void unsubscribe_events(uint64_t sub_id);
    void broadcast_overview();

    AccountStore& account_store() { return account_store_; }
    const AccountStore& account_store() const { return account_store_; }

private:
    struct VmSlot {
        int id = 0;
        std::unique_ptr<IpcDriver> ipc;
        std::unique_ptr<TaskContext> ctx;
        std::jthread worker;
        std::atomic<bool> running{false};
        std::atomic<bool> paused{false};
        std::atomic<bool> stop_requested{false};

        mutable std::mutex state_mutex;
        std::string status_text = "未启动";
        std::string status_before_pause;
        DonateModeState mode_state;
        ResourceSnapshot resources;
        DailyStats stats;
        int online_elapsed_sec = 0;
        bool first_run_pending = true;

        mutable std::mutex frame_mutex;
        cv::Mat cached_frame;
        std::chrono::steady_clock::time_point cached_frame_time{};
        std::chrono::steady_clock::time_point last_ipc_fail_time{};
        double last_capture_ms = 0.0;
        double fps = 0.0;
    };

    void run_vm_loop(std::stop_token st, int vm_id);
    void update_frame_cache(int vm_id, const cv::Mat& frame, double capture_ms);
    void load_daily_stats();
    void save_daily_stats_locked() const;
    void rollover_stats_if_needed_locked();
    void emit_event(const std::string& event_name, const std::string& json_payload);
    void refresh_vm_running_cache_if_needed() const;

    ConfigManager& config_;
    MuMuManager& mumu_;
    AdbDriver& adb_;
    Matcher& matcher_;
    OcrEngine& ocr_;
    AccountStore account_store_;

    std::array<std::unique_ptr<VmSlot>, kVmCount> slots_;

    mutable std::mutex log_mutex_;
    std::deque<LogEntry> log_ring_;
    uint64_t next_log_id_ = 1;

    mutable std::mutex stats_mutex_;
    std::string stats_date_;

    mutable std::mutex sub_mutex_;
    std::vector<std::pair<uint64_t, EventCallback>> subscribers_;
    uint64_t next_sub_id_ = 1;

    // Cached VM running flags so /api/overview doesn't spawn MuMuManager on every poll
    mutable std::mutex vm_cache_mutex_;
    mutable std::array<bool, kVmCount> vm_running_cache_{false, false, false};
    mutable std::array<int, kVmCount> vm_port_cache_{16384, 16416, 16448};
    mutable std::chrono::steady_clock::time_point last_vm_poll_time_{};

    // Host CPU measurement state
    std::mutex cpu_mutex_;
    uint64_t prev_sys_idle_ = 0;
    uint64_t prev_sys_kernel_ = 0;
    uint64_t prev_sys_user_ = 0;
    uint64_t prev_proc_kernel_ = 0;
    uint64_t prev_proc_user_ = 0;
    double cached_cpu_pct_ = 0.0;
};

} // namespace coca
