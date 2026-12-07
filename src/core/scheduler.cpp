#include "core/scheduler.hpp"

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#include <winsock2.h>
#include <windows.h>
#include <psapi.h>

#include <algorithm>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>

#include <json.hpp>

#include "tasks/tasks.hpp"

namespace fs = std::filesystem;

namespace coca {

namespace {

std::string today_date_str() {
    auto now = std::chrono::system_clock::now();
    auto tt = std::chrono::system_clock::to_time_t(now);
    std::tm tm_buf{};
    localtime_s(&tm_buf, &tt);
    std::ostringstream oss;
    oss << std::put_time(&tm_buf, "%Y-%m-%d");
    return oss.str();
}

std::string now_datetime_str() {
    auto now = std::chrono::system_clock::now();
    auto tt = std::chrono::system_clock::to_time_t(now);
    std::tm tm_buf{};
    localtime_s(&tm_buf, &tt);
    std::ostringstream oss;
    oss << std::put_time(&tm_buf, "%Y-%m-%d %H:%M:%S");
    return oss.str();
}

std::string now_filename_stamp() {
    auto now = std::chrono::system_clock::now();
    auto tt = std::chrono::system_clock::to_time_t(now);
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        now.time_since_epoch()).count() % 1000;
    std::tm tm_buf{};
    localtime_s(&tm_buf, &tt);
    std::ostringstream oss;
    oss << std::put_time(&tm_buf, "%Y%m%d_%H%M%S")
        << "_" << std::setw(3) << std::setfill('0') << ms;
    return oss.str();
}

uint64_t filetime_to_u64(const FILETIME& ft) {
    return (static_cast<uint64_t>(ft.dwHighDateTime) << 32) |
           static_cast<uint64_t>(ft.dwLowDateTime);
}

std::string sanitize_tag(const std::string& tag) {
    std::string out;
    out.reserve(tag.size());
    for (unsigned char c : tag) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '_' || c == '-') {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('_');
        }
    }
    return out.empty() ? "shot" : out;
}

nlohmann::json overview_to_json(const VmOverview& o) {
    return nlohmann::json{
        {"id", o.id},
        {"name", o.name},
        {"vm_running", o.vm_running},
        {"bot_running", o.bot_running},
        {"bot_paused", o.bot_paused},
        {"account_name", o.account_name},
        {"account_xp", o.account_xp},
        {"status_text", o.status_text},
        {"mode_text", o.mode_text},
        {"capture_ms", o.capture_ms},
        {"fps", o.fps},
        {"stats", {
            {"gold", o.stats.gold},
            {"elixir", o.stats.elixir},
            {"dark", o.stats.dark},
            {"donated", o.stats.donated},
            {"battles", o.stats.battles},
            {"wins", o.stats.wins},
            {"ranked_battles", o.stats.ranked_battles},
            {"war_battles", o.stats.war_battles},
        }},
        {"profile_summary", o.profile_summary},
    };
}

} // namespace

Scheduler::Scheduler(ConfigManager& config,
                     MuMuManager& mumu,
                     AdbDriver& adb,
                     Matcher& matcher,
                     OcrEngine& ocr)
    : config_(config),
      mumu_(mumu),
      adb_(adb),
      matcher_(matcher),
      ocr_(ocr),
      account_store_(config.app_settings().data_dir) {
    const auto settings = config_.app_settings();
    for (int i = 0; i < kVmCount; ++i) {
        auto slot = std::make_unique<VmSlot>();
        slot->id = i;
        slot->ipc = std::make_unique<IpcDriver>(
            settings.mumu_root, settings.ipc_dll_primary, settings.ipc_dll_fallback);

        TaskHooks hooks;
        hooks.get_profile = [this, i]() { return config_.get_profile(i); };
        hooks.get_app_settings = [this]() { return config_.app_settings(); };
        hooks.get_mode = [this, i]() {
            std::lock_guard<std::mutex> lock(slots_[i]->state_mutex);
            return slots_[i]->mode_state.mode;
        };
        hooks.should_stop = [this, i]() {
            return slots_[i]->stop_requested.load();
        };
        hooks.is_paused = [this, i]() {
            return slots_[i]->paused.load();
        };
        hooks.on_frame = [this, i](const cv::Mat& frame, double ms) {
            update_frame_cache(i, frame, ms);
        };
        hooks.on_status = [this, i](const std::string& status) {
            {
                std::lock_guard<std::mutex> lock(slots_[i]->state_mutex);
                if (slots_[i]->paused.load()) {
                    slots_[i]->status_before_pause = status;
                    slots_[i]->status_text = "已暂停";
                } else {
                    slots_[i]->status_text = status;
                }
            }
            broadcast_overview();
        };
        hooks.on_log = [this, i](LogLevel level,
                                 const std::string& task,
                                 const std::string& msg,
                                 const cv::Mat* shot) {
            append_log(i, level, task, msg, shot);
        };
        hooks.on_loot = [this, i](int64_t g, int64_t e, int64_t d, bool win) {
            {
                std::lock_guard<std::mutex> lock(stats_mutex_);
                rollover_stats_if_needed_locked();
                auto& s = slots_[i]->stats;
                s.gold += std::max<int64_t>(0, g);
                s.elixir += std::max<int64_t>(0, e);
                s.dark += std::max<int64_t>(0, d);
                s.battles += 1;
                if (win) s.wins += 1;
                save_daily_stats_locked();
            }
            broadcast_overview();
        };
        hooks.on_donate = [this, i](int count) {
            {
                std::lock_guard<std::mutex> lock(stats_mutex_);
                rollover_stats_if_needed_locked();
                slots_[i]->stats.donated += std::max(0, count);
                save_daily_stats_locked();
            }
            broadcast_overview();
        };
        hooks.on_ranked_battle = [this, i](bool win) {
            {
                std::lock_guard<std::mutex> lock(stats_mutex_);
                rollover_stats_if_needed_locked();
                slots_[i]->stats.ranked_battles += 1;
                slots_[i]->stats.battles += 1;
                if (win) slots_[i]->stats.wins += 1;
                save_daily_stats_locked();
            }
            broadcast_overview();
        };
        hooks.on_war_battle = [this, i](bool win) {
            {
                std::lock_guard<std::mutex> lock(stats_mutex_);
                rollover_stats_if_needed_locked();
                slots_[i]->stats.war_battles += 1;
                slots_[i]->stats.battles += 1;
                if (win) slots_[i]->stats.wins += 1;
                save_daily_stats_locked();
            }
            broadcast_overview();
        };
        hooks.on_resources = [this, i](const ResourceSnapshot& res) {
            std::lock_guard<std::mutex> lock(slots_[i]->state_mutex);
            slots_[i]->resources = res;
        };
        hooks.account_store = &account_store_;

        slot->ctx = std::make_unique<TaskContext>(
            i, *slot->ipc, adb_, mumu_, matcher_, ocr_, std::move(hooks));
        slots_[i] = std::move(slot);
    }

    // Seed CPU measurement baseline
    FILETIME idle{}, kernel{}, user{}, c{}, e{}, pk{}, pu{};
    if (GetSystemTimes(&idle, &kernel, &user) &&
        GetProcessTimes(GetCurrentProcess(), &c, &e, &pk, &pu)) {
        prev_sys_idle_ = filetime_to_u64(idle);
        prev_sys_kernel_ = filetime_to_u64(kernel);
        prev_sys_user_ = filetime_to_u64(user);
        prev_proc_kernel_ = filetime_to_u64(pk);
        prev_proc_user_ = filetime_to_u64(pu);
    }
}

Scheduler::~Scheduler() {
    stop_all();
}

void Scheduler::init() {
    const auto settings = config_.app_settings();
    account_store_.set_data_dir(settings.data_dir);
    account_store_.load();
    std::error_code ec;
    fs::create_directories(fs::path(settings.data_dir) / "stats", ec);
    fs::create_directories(fs::path(settings.data_dir) / "logs" / "screenshots", ec);

    load_daily_stats();
    refresh_vm_running_cache_if_needed();

    append_log(-1, LogLevel::Info, "系统", "COCA 多开调度器已初始化");
}

void Scheduler::start_auto_bots() {
    for (int i = 0; i < kVmCount; ++i) {
        if (config_.get_profile(i).auto_start_bot) {
            start_vm_bot(i);
        }
    }
}

bool Scheduler::start_vm_bot(int vm_id) {
    if (vm_id < 0 || vm_id >= kVmCount) {
        return false;
    }
    auto& slot = *slots_[vm_id];
    if (slot.running.load()) {
        return true;
    }

    // Ensure previous jthread finished cleanly before spawning new one
    if (slot.worker.joinable()) {
        slot.worker.request_stop();
        slot.worker.join();
    }

    slot.stop_requested.store(false);
    slot.paused.store(false);
    slot.ctx->set_stop_flag(false);
    {
        std::lock_guard<std::mutex> lock(slot.state_mutex);
        slot.status_text = "启动中";
        slot.status_before_pause.clear();
        slot.online_elapsed_sec = 0;
        slot.first_run_pending = true;
    }
    slot.running.store(true);
    slot.worker = std::jthread([this, vm_id](std::stop_token st) {
        run_vm_loop(std::move(st), vm_id);
    });

    append_log(vm_id, LogLevel::Info, "调度器", "挂机线程已启动");
    broadcast_overview();
    return true;
}

bool Scheduler::pause_vm_bot(int vm_id) {
    if (vm_id < 0 || vm_id >= kVmCount) {
        return false;
    }
    auto& slot = *slots_[vm_id];
    if (!slot.running.load()) {
        return false;
    }
    if (!slot.paused.exchange(true)) {
        {
            std::lock_guard<std::mutex> lock(slot.state_mutex);
            if (slot.status_text != "已暂停") {
                slot.status_before_pause = slot.status_text;
            }
            slot.status_text = "已暂停";
        }
        append_log(vm_id, LogLevel::Info, "调度器", "已暂停自动化任务");
        broadcast_overview();
    }
    return true;
}

bool Scheduler::resume_vm_bot(int vm_id) {
    if (vm_id < 0 || vm_id >= kVmCount) {
        return false;
    }
    auto& slot = *slots_[vm_id];
    if (!slot.running.load()) {
        return false;
    }
    if (slot.paused.exchange(false)) {
        {
            std::lock_guard<std::mutex> lock(slot.state_mutex);
            slot.status_text = slot.status_before_pause.empty() ? "运行中" : slot.status_before_pause;
            slot.status_before_pause.clear();
        }
        if (slot.ctx) {
            slot.ctx->reset_activity_timer();
        }
        append_log(vm_id, LogLevel::Info, "调度器", "已继续自动化任务");
        broadcast_overview();
    }
    return true;
}

bool Scheduler::stop_vm_bot(int vm_id) {
    if (vm_id < 0 || vm_id >= kVmCount) {
        return false;
    }
    auto& slot = *slots_[vm_id];
    slot.stop_requested.store(true);
    slot.paused.store(false);
    slot.ctx->set_stop_flag(true);
    if (slot.worker.joinable()) {
        slot.worker.request_stop();
        slot.worker.join();
    }
    slot.running.store(false);
    {
        std::lock_guard<std::mutex> lock(slot.state_mutex);
        slot.status_text = "已停止";
        slot.status_before_pause.clear();
    }
    append_log(vm_id, LogLevel::Info, "调度器", "挂机线程已停止");
    broadcast_overview();
    return true;
}

void Scheduler::stop_all() {
    for (int i = 0; i < kVmCount; ++i) {
        if (slots_[i]) {
            slots_[i]->stop_requested.store(true);
            slots_[i]->paused.store(false);
            if (slots_[i]->ctx) {
                slots_[i]->ctx->set_stop_flag(true);
            }
            if (slots_[i]->worker.joinable()) {
                slots_[i]->worker.request_stop();
            }
        }
    }
    for (int i = 0; i < kVmCount; ++i) {
        if (slots_[i] && slots_[i]->worker.joinable()) {
            slots_[i]->worker.join();
            slots_[i]->running.store(false);
            slots_[i]->paused.store(false);
            slots_[i]->ipc->disconnect();
        }
    }
}

bool Scheduler::is_bot_running(int vm_id) const {
    if (vm_id < 0 || vm_id >= kVmCount) {
        return false;
    }
    return slots_[vm_id]->running.load();
}

bool Scheduler::is_bot_paused(int vm_id) const {
    if (vm_id < 0 || vm_id >= kVmCount) {
        return false;
    }
    return slots_[vm_id]->running.load() && slots_[vm_id]->paused.load();
}

void Scheduler::update_frame_cache(int vm_id, const cv::Mat& frame, double capture_ms) {
    if (vm_id < 0 || vm_id >= kVmCount || frame.empty()) {
        return;
    }
    auto& slot = *slots_[vm_id];
    const auto now = std::chrono::steady_clock::now();
    std::lock_guard<std::mutex> lock(slot.frame_mutex);
    if (slot.cached_frame_time.time_since_epoch().count() > 0) {
        double dt_sec = std::chrono::duration<double>(now - slot.cached_frame_time).count();
        if (dt_sec > 0.01 && dt_sec < 10.0) {
            const double inst_fps = 1.0 / dt_sec;
            slot.fps = (slot.fps <= 0.0) ? inst_fps : (slot.fps * 0.7 + inst_fps * 0.3);
        }
    }
    slot.cached_frame = frame.clone();
    slot.cached_frame_time = now;
    slot.last_capture_ms = capture_ms;
}

bool Scheduler::get_frame(int vm_id,
                          cv::Mat& out_bgr,
                          bool force_fresh,
                          double* out_capture_ms) {
    if (vm_id < 0 || vm_id >= kVmCount) {
        return false;
    }
    auto& slot = *slots_[vm_id];
    const auto now = std::chrono::steady_clock::now();

    // Skip IPC/ADB and discard any stale cached frame when the VM is not running
    refresh_vm_running_cache_if_needed();
    bool vm_up = false;
    int port = 16384 + vm_id * 32;
    {
        std::lock_guard<std::mutex> lock(vm_cache_mutex_);
        vm_up = vm_running_cache_[vm_id];
        port = vm_port_cache_[vm_id];
    }
    if (!vm_up) {
        if (slot.ipc->is_connected()) {
            slot.ipc->disconnect();
        }
        std::lock_guard<std::mutex> lock(slot.frame_mutex);
        slot.cached_frame.release();
        return false;
    }

    if (!force_fresh) {
        std::lock_guard<std::mutex> lock(slot.frame_mutex);
        if (!slot.cached_frame.empty()) {
            auto age_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                now - slot.cached_frame_time).count();
            if (age_ms < 400) {
                out_bgr = slot.cached_frame.clone();
                if (out_capture_ms) {
                    *out_capture_ms = slot.last_capture_ms;
                }
                return true;
            }
        }
    }

    // Attempt live IPC capture (even when bot is stopped, so Live Overview & Cropper work)
    const auto settings = config_.app_settings();
    cv::Mat fresh;
    double cap_ms = 0.0;
    bool ok = false;

    if (!slot.ipc->is_connected()) {
        bool in_cooldown = false;
        {
            std::lock_guard<std::mutex> lock(slot.frame_mutex);
            if (slot.last_ipc_fail_time.time_since_epoch().count() > 0 &&
                std::chrono::duration_cast<std::chrono::seconds>(now - slot.last_ipc_fail_time).count() < 5) {
                in_cooldown = true;
            }
        }
        if (!in_cooldown) {
            slot.ipc->configure_paths(
                settings.mumu_root, settings.ipc_dll_primary, settings.ipc_dll_fallback);
            if (!slot.ipc->connect(vm_id, settings.package_name)) {
                std::lock_guard<std::mutex> lock(slot.frame_mutex);
                slot.last_ipc_fail_time = std::chrono::steady_clock::now();
            }
        }
    }

    if (slot.ipc->is_connected()) {
        ok = slot.ipc->capture_frame(fresh, &cap_ms);
        if (!ok) {
            if (slot.ipc->refresh_display_id(settings.package_name)) {
                ok = slot.ipc->capture_frame(fresh, &cap_ms);
            }
            if (!ok) {
                slot.ipc->disconnect();
                std::lock_guard<std::mutex> lock(slot.frame_mutex);
                slot.last_ipc_fail_time = std::chrono::steady_clock::now();
            }
        }
    }

    if (!ok) {
        auto t0 = std::chrono::steady_clock::now();
        if (adb_.capture_frame("127.0.0.1", port, fresh) && !fresh.empty()) {
            auto t1 = std::chrono::steady_clock::now();
            cap_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
            ok = true;
        }
    }

    if (ok && !fresh.empty()) {
        update_frame_cache(vm_id, fresh, cap_ms);
        out_bgr = std::move(fresh);
        if (out_capture_ms) {
            *out_capture_ms = cap_ms;
        }
        return true;
    }

    // Fall back to last known frame if available
    std::lock_guard<std::mutex> lock(slot.frame_mutex);
    if (!slot.cached_frame.empty()) {
        out_bgr = slot.cached_frame.clone();
        if (out_capture_ms) {
            *out_capture_ms = slot.last_capture_ms;
        }
        return true;
    }
    return false;
}

void Scheduler::refresh_vm_running_cache_if_needed() const {
    const auto now = std::chrono::steady_clock::now();
    {
        std::lock_guard<std::mutex> lock(vm_cache_mutex_);
        if (last_vm_poll_time_.time_since_epoch().count() > 0) {
            auto age = std::chrono::duration_cast<std::chrono::seconds>(
                now - last_vm_poll_time_).count();
            if (age < 3) {
                return;
            }
        }
    }

    auto vms = mumu_.list_vms();
    std::lock_guard<std::mutex> lock(vm_cache_mutex_);
    last_vm_poll_time_ = std::chrono::steady_clock::now();
    for (int i = 0; i < kVmCount; ++i) {
        vm_running_cache_[i] = false;
    }
    for (const auto& v : vms) {
        if (v.index >= 0 && v.index < kVmCount) {
            vm_running_cache_[v.index] = v.running;
            if (v.adb_port > 0) {
                vm_port_cache_[v.index] = v.adb_port;
            }
        }
    }
}

VmOverview Scheduler::get_vm_overview(int vm_id) const {
    VmOverview ov;
    if (vm_id < 0 || vm_id >= kVmCount) {
        return ov;
    }
    refresh_vm_running_cache_if_needed();

    const auto& slot = *slots_[vm_id];
    const auto profile = config_.get_profile(vm_id);
    ov.id = vm_id;
    ov.name = profile.name;
    ov.bot_running = slot.running.load();
    ov.bot_paused = ov.bot_running && slot.paused.load();
    if (auto acc = account_store_.get_vm_account(vm_id)) {
        ov.account_name = acc->display_name;
        ov.account_xp = acc->xp_level;
    }
    ov.profile_summary = config_.profile_summary(vm_id);

    {
        std::lock_guard<std::mutex> lock(vm_cache_mutex_);
        ov.vm_running = vm_running_cache_[vm_id];
    }
    {
        std::lock_guard<std::mutex> lock(slot.state_mutex);
        ov.status_text = slot.status_text;
        ov.mode_text = bot_mode_to_text(slot.mode_state.mode);
    }
    {
        std::lock_guard<std::mutex> lock(slot.frame_mutex);
        ov.capture_ms = slot.last_capture_ms;
        ov.fps = slot.fps;
    }
    {
        std::lock_guard<std::mutex> lock(stats_mutex_);
        ov.stats = slot.stats;
    }
    return ov;
}

std::vector<VmOverview> Scheduler::get_all_overviews() const {
    std::vector<VmOverview> out;
    out.reserve(kVmCount);
    for (int i = 0; i < kVmCount; ++i) {
        out.push_back(get_vm_overview(i));
    }
    return out;
}

HostMetrics Scheduler::get_host_metrics() {
    HostMetrics metrics;

    PROCESS_MEMORY_COUNTERS_EX pmc{};
    if (GetProcessMemoryInfo(GetCurrentProcess(),
                             reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc),
                             sizeof(pmc))) {
        metrics.rss_mb = static_cast<double>(pmc.WorkingSetSize) / (1024.0 * 1024.0);
    }

    FILETIME idle{}, kernel{}, user{}, c{}, e{}, pk{}, pu{};
    if (GetSystemTimes(&idle, &kernel, &user) &&
        GetProcessTimes(GetCurrentProcess(), &c, &e, &pk, &pu)) {
        const uint64_t sys_k = filetime_to_u64(kernel);
        const uint64_t sys_u = filetime_to_u64(user);
        const uint64_t proc_k = filetime_to_u64(pk);
        const uint64_t proc_u = filetime_to_u64(pu);

        std::lock_guard<std::mutex> lock(cpu_mutex_);
        const uint64_t sys_delta = (sys_k - prev_sys_kernel_) + (sys_u - prev_sys_user_);
        const uint64_t proc_delta = (proc_k - prev_proc_kernel_) + (proc_u - prev_proc_user_);
        if (sys_delta > 0) {
            double pct = (static_cast<double>(proc_delta) * 100.0) / static_cast<double>(sys_delta);
            cached_cpu_pct_ = std::clamp(pct, 0.0, 100.0);
        }
        prev_sys_idle_ = filetime_to_u64(idle);
        prev_sys_kernel_ = sys_k;
        prev_sys_user_ = sys_u;
        prev_proc_kernel_ = proc_k;
        prev_proc_user_ = proc_u;
        metrics.cpu_pct = cached_cpu_pct_;
    }

    return metrics;
}

std::string Scheduler::save_screenshot(int vm_id, const std::string& tag, const cv::Mat& frame_bgr) {
    if (frame_bgr.empty()) {
        return "";
    }
    const auto settings = config_.app_settings();
    const fs::path dir = fs::path(settings.data_dir) / "logs" / "screenshots";
    std::error_code ec;
    fs::create_directories(dir, ec);

    const std::string filename = "vm" + std::to_string(vm_id) + "_" +
                                 sanitize_tag(tag) + "_" + now_filename_stamp() + ".png";
    const fs::path full_path = dir / filename;

    std::vector<unsigned char> png_bytes;
    if (!Matcher::encode_png(frame_bgr, png_bytes)) {
        return "";
    }
    std::ofstream ofs(full_path, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        return "";
    }
    ofs.write(reinterpret_cast<const char*>(png_bytes.data()),
              static_cast<std::streamsize>(png_bytes.size()));
    return ofs.good() ? filename : "";
}

std::filesystem::path Scheduler::screenshot_path(const std::string& filename) const {
    if (filename.empty() ||
        filename.find("..") != std::string::npos ||
        filename.find('/') != std::string::npos ||
        filename.find('\\') != std::string::npos) {
        return {};
    }
    const auto settings = config_.app_settings();
    return fs::path(settings.data_dir) / "logs" / "screenshots" / filename;
}

void Scheduler::append_log(int vm_id,
                           LogLevel level,
                           const std::string& task_name,
                           const std::string& message,
                           const cv::Mat* screenshot) {
    LogEntry entry;
    entry.ts = now_datetime_str();
    entry.vm = vm_id;
    entry.level = log_level_to_string(level);
    entry.task = task_name;
    entry.message = message;

    if (screenshot && !screenshot->empty()) {
        entry.screenshot = save_screenshot(vm_id, task_name, *screenshot);
    }

    nlohmann::json sse_json;
    {
        std::lock_guard<std::mutex> lock(log_mutex_);
        entry.id = next_log_id_++;
        log_ring_.push_back(entry);
        while (log_ring_.size() > kMaxLogRingSize) {
            log_ring_.pop_front();
        }

        // Persist to daily log file
        const auto settings = config_.app_settings();
        const fs::path log_dir = fs::path(settings.data_dir) / "logs";
        std::error_code ec;
        fs::create_directories(log_dir, ec);
        const fs::path log_file = log_dir / ("coca_" + today_date_str() + ".log");
        std::ofstream ofs(log_file, std::ios::app | std::ios::binary);
        if (ofs) {
            ofs << "[" << entry.ts << "] [VM" << entry.vm << "] [" << entry.level << "] ["
                << entry.task << "] " << entry.message;
            if (!entry.screenshot.empty()) {
                ofs << " (screenshot: " << entry.screenshot << ")";
            }
            ofs << "\n";
        }
    }

    sse_json = nlohmann::json{
        {"id", entry.id},
        {"ts", entry.ts},
        {"vm", entry.vm},
        {"level", entry.level},
        {"task", entry.task},
        {"message", entry.message},
        {"screenshot", entry.screenshot},
    };
    emit_event("log", sse_json.dump());
}

std::vector<LogEntry> Scheduler::query_logs(int vm_filter,
                                            const std::string& level_filter,
                                            size_t limit) const {
    std::lock_guard<std::mutex> lock(log_mutex_);
    std::vector<LogEntry> out;
    out.reserve(std::min(limit, log_ring_.size()));
    for (auto it = log_ring_.rbegin(); it != log_ring_.rend(); ++it) {
        if (vm_filter >= 0 && it->vm != vm_filter) {
            continue;
        }
        if (!level_filter.empty() && it->level != level_filter) {
            continue;
        }
        out.push_back(*it);
        if (out.size() >= limit) {
            break;
        }
    }
    std::reverse(out.begin(), out.end());
    return out;
}

uint64_t Scheduler::subscribe_events(EventCallback cb) {
    std::lock_guard<std::mutex> lock(sub_mutex_);
    uint64_t id = next_sub_id_++;
    subscribers_.emplace_back(id, std::move(cb));
    return id;
}

void Scheduler::unsubscribe_events(uint64_t sub_id) {
    std::lock_guard<std::mutex> lock(sub_mutex_);
    subscribers_.erase(
        std::remove_if(subscribers_.begin(), subscribers_.end(),
                       [sub_id](const auto& pair) { return pair.first == sub_id; }),
        subscribers_.end());
}

void Scheduler::emit_event(const std::string& event_name, const std::string& json_payload) {
    std::vector<EventCallback> copy;
    {
        std::lock_guard<std::mutex> lock(sub_mutex_);
        copy.reserve(subscribers_.size());
        for (const auto& [id, cb] : subscribers_) {
            if (cb) copy.push_back(cb);
        }
    }
    for (const auto& cb : copy) {
        try {
            cb(event_name, json_payload);
        } catch (...) {
        }
    }
}

void Scheduler::broadcast_overview() {
    auto all = get_all_overviews();
    auto host = get_host_metrics();
    nlohmann::json vms_json = nlohmann::json::array();
    for (const auto& o : all) {
        vms_json.push_back(overview_to_json(o));
    }
    nlohmann::json payload{
        {"host", {{"cpu_pct", host.cpu_pct}, {"rss_mb", host.rss_mb}}},
        {"vms", std::move(vms_json)},
    };
    emit_event("overview", payload.dump());
}

void Scheduler::load_daily_stats() {
    std::lock_guard<std::mutex> lock(stats_mutex_);
    stats_date_ = today_date_str();
    for (int i = 0; i < kVmCount; ++i) {
        slots_[i]->stats = DailyStats{};
        slots_[i]->stats.date = stats_date_;
    }

    const auto settings = config_.app_settings();
    const fs::path path = fs::path(settings.data_dir) / "stats" / (stats_date_ + ".json");
    if (!fs::exists(path)) {
        return;
    }
    try {
        std::ifstream ifs(path, std::ios::binary);
        nlohmann::json j;
        ifs >> j;
        if (j.contains("vms") && j["vms"].is_array()) {
            for (const auto& item : j["vms"]) {
                int id = item.value("vm_id", -1);
                if (id >= 0 && id < kVmCount) {
                    auto& s = slots_[id]->stats;
                    s.date = stats_date_;
                    s.gold = item.value("gold", int64_t{0});
                    s.elixir = item.value("elixir", int64_t{0});
                    s.dark = item.value("dark", int64_t{0});
                    s.donated = item.value("donated", 0);
                    s.battles = item.value("battles", 0);
                    s.wins = item.value("wins", 0);
                    s.ranked_battles = item.value("ranked_battles", 0);
                    s.war_battles = item.value("war_battles", 0);
                }
            }
        }
    } catch (...) {
    }
}

void Scheduler::rollover_stats_if_needed_locked() {
    const std::string today = today_date_str();
    if (stats_date_ == today) {
        return;
    }
    stats_date_ = today;
    for (int i = 0; i < kVmCount; ++i) {
        slots_[i]->stats = DailyStats{};
        slots_[i]->stats.date = today;
    }
}

void Scheduler::save_daily_stats_locked() const {
    const auto settings = config_.app_settings();
    const fs::path dir = fs::path(settings.data_dir) / "stats";
    std::error_code ec;
    fs::create_directories(dir, ec);

    nlohmann::json vms = nlohmann::json::array();
    for (int i = 0; i < kVmCount; ++i) {
        const auto& s = slots_[i]->stats;
        vms.push_back({
            {"vm_id", i},
            {"gold", s.gold},
            {"elixir", s.elixir},
            {"dark", s.dark},
            {"donated", s.donated},
            {"battles", s.battles},
            {"wins", s.wins},
            {"ranked_battles", s.ranked_battles},
            {"war_battles", s.war_battles},
        });
    }
    nlohmann::json j{
        {"date", stats_date_},
        {"vms", std::move(vms)},
    };
    const fs::path path = dir / (stats_date_ + ".json");
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (ofs) {
        ofs << j.dump(2) << "\n";
    }
}

void Scheduler::run_vm_loop(std::stop_token st, int vm_id) {
    auto& slot = *slots_[vm_id];
    auto& ctx = *slot.ctx;
    ctx.bind_stop_token(st);
    ctx.reset_activity_timer();

    auto loop_start_time = std::chrono::steady_clock::now();
    std::chrono::steady_clock::time_point last_identity_check{};
    std::chrono::steady_clock::time_point last_donate_upgrade_check{};
    std::string last_logged_account;

    while (!st.stop_requested() && !slot.stop_requested.load()) {
        if (!ctx.wait_if_paused()) {
            break;
        }
        const VmProfile profile = config_.get_profile(vm_id);
        const AppSettings settings = config_.app_settings();

        // Refresh ADB port info from MuMuManager if available
        if (auto info = mumu_.get_vm_info(vm_id)) {
            if (info->adb_port > 0) {
                ctx.set_adb_endpoint(info->adb_host.empty() ? "127.0.0.1" : info->adb_host,
                                     info->adb_port);
            }
            if (!info->running) {
                ctx.set_status("正在启动模拟器");
                ctx.log_info("保活", "检测到模拟器未运行，正在启动");
                mumu_.launch_vm(vm_id);
                if (!ctx.sleep_interruptible(15000)) {
                    break;
                }
                continue;
            }
        }

        // 1. Guard / recovery / home reset
        if (profile.guard.enabled) {
            if (!GuardTask::check_and_recover(ctx)) {
                if (!ctx.sleep_interruptible(3000)) break;
                continue;
            }
        }
        if (ctx.should_stop()) break;

        if (!GuardTask::ensure_home(ctx)) {
            ctx.log_warn("保活", "未能稳定回到主村庄界面，稍后重试");
            if (!ctx.sleep_interruptible(3000)) break;
            continue;
        }
        if (ctx.should_stop()) break;

        // 1b. Identify player account & XP level in HomeVillage (on first run & every 60s)
        {
            const auto now = std::chrono::steady_clock::now();
            const bool due = (last_identity_check.time_since_epoch().count() == 0) ||
                             (std::chrono::duration_cast<std::chrono::seconds>(now - last_identity_check).count() >= 60);
            if (due) {
                last_identity_check = now;
                cv::Mat home_frame = ctx.latest_frame();
                if (home_frame.empty()) {
                    ctx.capture(home_frame);
                }
                std::string acc_name;
                int acc_xp = 0;
                if (!home_frame.empty() && GuardTask::read_account_identity(ctx, home_frame, acc_name, acc_xp)) {
                    const std::string key = account_store_.bind_vm_account(vm_id, acc_name, acc_xp);
                    if (key != last_logged_account) {
                        last_logged_account = key;
                        ctx.log_info("账号识别",
                                     "已识别当前账号：「" + acc_name + "」" +
                                         (acc_xp > 0 ? "（Lv." + std::to_string(acc_xp) + "）" : "") +
                                         "，已切换至独立等级与满级缓存");
                        broadcast_overview();
                    }
                }
            }
        }

        // 2. Read home resources & evaluate Donate <-> Normal mode hysteresis
        ResourceSnapshot res;
        if (GuardTask::read_home_resources(ctx, res)) {
            ctx.update_resources(res);
        } else {
            res = ctx.last_resources();
        }

        DonateModeState prev_mode;
        {
            std::lock_guard<std::mutex> lock(slot.state_mutex);
            prev_mode = slot.mode_state;
        }
        DonateModeState next_mode = prev_mode;
        const BotMode evaluated = DonateTask::evaluate_mode(profile, prev_mode, res, next_mode);
        if (evaluated != prev_mode.mode) {
            {
                std::lock_guard<std::mutex> lock(slot.state_mutex);
                slot.mode_state = next_mode;
            }
            ctx.log_info("模式切换",
                         std::string("切换为 ") + bot_mode_to_text(evaluated) +
                             (next_mode.reason.empty() ? "" : " (" + next_mode.reason + ")"));
            broadcast_overview();
        } else {
            std::lock_guard<std::mutex> lock(slot.state_mutex);
            slot.mode_state = next_mode;
        }

        // 3. Online / Rest keepalive schedule
        if (profile.guard.enabled && profile.guard.online_minutes > 0 && profile.guard.rest_minutes > 0) {
            auto elapsed_min = std::chrono::duration_cast<std::chrono::minutes>(
                std::chrono::steady_clock::now() - loop_start_time).count();
            if (elapsed_min >= profile.guard.online_minutes) {
                ctx.set_status("定时休息中");
                ctx.log_info("保活", "达到单次连续在线时长，关闭游戏并休息 " +
                                     std::to_string(profile.guard.rest_minutes) + " 分钟");
                GuardTask::stop_game_app(ctx, "进入定时休息");
                if (!ctx.sleep_interruptible(profile.guard.rest_minutes * 60 * 1000)) {
                    break;
                }
                GuardTask::launch_game_app(ctx, "定时休息结束");
                loop_start_time = std::chrono::steady_clock::now();
                ctx.reset_activity_timer();
                continue;
            }
        }

        // 4. Execute tasks according to active mode
        if (evaluated == BotMode::DonateOnly) {
            ctx.set_status("纯捐兵模式");
            const int watch_sec = (profile.guard.freeze_restart_seconds > 0)
                                      ? std::clamp(profile.guard.freeze_restart_seconds / 2, 30, 60)
                                      : 60;
            if (profile.donate.daily_donate_enabled) {
                DonateTask::run_daily_donations(ctx, watch_sec);
            }
            if (ctx.should_stop()) break;

            if (profile.donate.donate_keep_war_donate && profile.ranked_war.war_donate_enabled) {
                DonateTask::run_war_donations(ctx);
            }
            if (ctx.should_stop()) break;

            if (profile.donate.donate_keep_upgrade_buildings ||
                profile.donate.donate_keep_upgrade_lab ||
                profile.upgrade.pet_enabled) {
                const auto now = std::chrono::steady_clock::now();
                const bool upgrade_due =
                    (last_donate_upgrade_check.time_since_epoch().count() == 0) ||
                    (std::chrono::duration_cast<std::chrono::seconds>(now - last_donate_upgrade_check).count() >= 180);
                if (upgrade_due) {
                    last_donate_upgrade_check = now;
                    UpgradeTask::run_upgrade_cycle(
                        ctx,
                        profile.donate.donate_keep_upgrade_buildings,
                        profile.donate.donate_keep_upgrade_lab,
                        profile.upgrade.pet_enabled,
                        false);
                }
            }
            const int idle_ms = profile.donate.daily_donate_enabled ? 150 : 5000;
            if (!ctx.sleep_interruptible(idle_ms)) break;
            continue;
        }

        // Normal mode
        // A. Daily collection & rewards
        CollectTask::run_daily_cycle(ctx);
        if (ctx.should_stop()) break;

        // B. Clan & war donations
        if (profile.donate.daily_donate_enabled) {
            DonateTask::run_daily_donations(ctx);
        }
        if (ctx.should_stop()) break;

        if (profile.ranked_war.war_donate_enabled) {
            DonateTask::run_war_donations(ctx);
        }
        if (ctx.should_stop()) break;

        // C. Army preparation
        {
            bool first_run = false;
            {
                std::lock_guard<std::mutex> lock(slot.state_mutex);
                first_run = slot.first_run_pending;
                slot.first_run_pending = false;
            }
            ArmyTask::ensure_army_ready(ctx, first_run);
        }
        if (ctx.should_stop()) break;

        // D. Farming battles
        if (profile.battle.enabled) {
            BattleTask::run_farming_loop(ctx);
        }
        if (ctx.should_stop()) break;

        // E. Ranked & Clan War
        if (profile.ranked_war.ranked_enabled) {
            BattleTask::run_ranked_battles(ctx);
        }
        if (ctx.should_stop()) break;

        if (profile.ranked_war.war_attack_enabled || profile.ranked_war.war_auto_start) {
            BattleTask::run_clan_war_tasks(ctx);
        }
        if (ctx.should_stop()) break;

        // F. Upgrades (Buildings, Lab, Pets, Walls)
        UpgradeTask::run_upgrade_cycle(
            ctx,
            profile.upgrade.upgrade_buildings_enabled,
            profile.upgrade.lab_enabled,
            profile.upgrade.pet_enabled,
            profile.upgrade.wall_enabled);

        ctx.set_status("待机轮询中");
        if (!ctx.sleep_interruptible(3000)) {
            break;
        }
    }

    slot.ipc->disconnect();
    slot.paused.store(false);
    slot.running.store(false);
    {
        std::lock_guard<std::mutex> lock(slot.state_mutex);
        slot.status_text = "已停止";
        slot.status_before_pause.clear();
    }
    broadcast_overview();
}

} // namespace coca
