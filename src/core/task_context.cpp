#include "core/task_context.hpp"

#include <algorithm>
#include <thread>

namespace coca {

TaskContext::TaskContext(int vm_id,
                         IpcDriver& ipc,
                         AdbDriver& adb,
                         MuMuManager& mumu,
                         Matcher& matcher,
                         OcrEngine& ocr,
                         TaskHooks hooks)
    : vm_id_(vm_id),
      ipc_(ipc),
      adb_(adb),
      mumu_(mumu),
      matcher_(matcher),
      ocr_(ocr),
      hooks_(std::move(hooks)),
      adb_port_(16384 + vm_id * 32),
      last_change_time_(std::chrono::steady_clock::now()),
      rng_(std::random_device{}()) {}

AppSettings TaskContext::app_settings() const {
    if (hooks_.get_app_settings) {
        return hooks_.get_app_settings();
    }
    return AppSettings{};
}

VmProfile TaskContext::profile() const {
    if (hooks_.get_profile) {
        return hooks_.get_profile();
    }
    return VmProfile::make_default(vm_id_);
}

BotMode TaskContext::current_mode() const {
    if (hooks_.get_mode) {
        return hooks_.get_mode();
    }
    return BotMode::Normal;
}

std::string TaskContext::active_account_key() const {
    if (hooks_.account_store) {
        return hooks_.account_store->get_vm_account_key(vm_id_);
    }
    return "vm_" + std::to_string(vm_id_);
}

void TaskContext::bind_stop_token(std::stop_token token) {
    stop_token_ = std::move(token);
}

void TaskContext::set_stop_flag(bool stop) {
    stop_flag_.store(stop);
}

bool TaskContext::should_stop() const {
    if (stop_flag_.load() || stop_token_.stop_requested()) {
        return true;
    }
    if (hooks_.should_stop && hooks_.should_stop()) {
        return true;
    }
    return false;
}

bool TaskContext::is_paused() const {
    return hooks_.is_paused && hooks_.is_paused();
}

bool TaskContext::wait_if_paused() const {
    while (!should_stop()) {
        if (!is_paused()) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(60));
    }
    return false;
}

bool TaskContext::sleep_interruptible(int ms) const {
    if (!wait_if_paused()) {
        return false;
    }
    if (ms <= 0) {
        return !should_stop();
    }
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (!should_stop()) {
        if (is_paused()) {
            const auto pause_start = std::chrono::steady_clock::now();
            if (!wait_if_paused()) {
                return false;
            }
            deadline += (std::chrono::steady_clock::now() - pause_start);
            continue;
        }
        auto now = std::chrono::steady_clock::now();
        if (now >= deadline) {
            return true;
        }
        auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now);
        auto slice = std::min(remaining, std::chrono::milliseconds(50));
        std::this_thread::sleep_for(slice);
    }
    return false;
}

void TaskContext::set_adb_endpoint(std::string host, int port) {
    std::lock_guard<std::mutex> lock(data_mutex_);
    adb_host_ = std::move(host);
    adb_port_ = port;
}

std::string TaskContext::adb_host() const {
    std::lock_guard<std::mutex> lock(data_mutex_);
    return adb_host_;
}

int TaskContext::adb_port() const {
    std::lock_guard<std::mutex> lock(data_mutex_);
    return adb_port_;
}

bool TaskContext::ensure_ipc_connected() {
    if (ipc_.is_connected()) {
        return true;
    }
    const auto settings = app_settings();
    ipc_.configure_paths(settings.mumu_root, settings.ipc_dll_primary, settings.ipc_dll_fallback);
    return ipc_.connect(vm_id_, settings.package_name);
}

bool TaskContext::capture(cv::Mat& out_bgr, bool allow_adb_fallback) {
    if (!wait_if_paused()) return false;
    double elapsed_ms = 0.0;
    bool ok = false;

    if (ensure_ipc_connected()) {
        ok = ipc_.capture_frame(out_bgr, &elapsed_ms);
        if (!ok) {
            // Display ID may have rotated/changed; refresh once and retry
            const auto settings = app_settings();
            if (ipc_.refresh_display_id(settings.package_name)) {
                ok = ipc_.capture_frame(out_bgr, &elapsed_ms);
            }
        }
    }

    if (!ok && allow_adb_fallback) {
        const auto host = adb_host();
        const int port = adb_port();
        auto t0 = std::chrono::steady_clock::now();
        if (adb_.capture_frame(host, port, out_bgr)) {
            auto t1 = std::chrono::steady_clock::now();
            elapsed_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
            ok = !out_bgr.empty();
        }
    }

    if (ok && !out_bgr.empty()) {
        {
            std::lock_guard<std::mutex> lock(data_mutex_);
            latest_frame_ = out_bgr.clone();
        }
        update_activity_from_frame(out_bgr);
        if (hooks_.on_frame) {
            hooks_.on_frame(out_bgr, elapsed_ms);
        }
    }
    return ok;
}

cv::Mat TaskContext::latest_frame() const {
    std::lock_guard<std::mutex> lock(data_mutex_);
    return latest_frame_.clone();
}

bool TaskContext::tap(int x, int y, int hold_ms) {
    if (!wait_if_paused()) return false;
    if (ensure_ipc_connected() && ipc_.tap(x, y, hold_ms)) {
        return true;
    }
    return adb_.tap(adb_host(), adb_port(), x, y);
}

bool TaskContext::tap_random(int x, int y, int jitter, int hold_ms) {
    int dx = 0;
    int dy = 0;
    if (jitter > 0) {
        std::lock_guard<std::mutex> lock(data_mutex_);
        std::uniform_int_distribution<int> dist(-jitter, jitter);
        dx = dist(rng_);
        dy = dist(rng_);
    }
    return tap(std::max(0, x + dx), std::max(0, y + dy), hold_ms);
}

bool TaskContext::swipe(int x1, int y1, int x2, int y2, int duration_ms, int steps) {
    if (!wait_if_paused()) return false;
    if (ensure_ipc_connected() && ipc_.swipe(x1, y1, x2, y2, duration_ms, steps)) {
        return true;
    }
    return adb_.swipe(adb_host(), adb_port(), x1, y1, x2, y2, duration_ms);
}

bool TaskContext::two_finger_swipe(int x1_s, int y1_s, int x1_e, int y1_e,
                                   int x2_s, int y2_s, int x2_e, int y2_e,
                                   int duration_ms, int steps) {
    if (!wait_if_paused()) return false;
    if (ensure_ipc_connected()) {
        return ipc_.two_finger_swipe(x1_s, y1_s, x1_e, y1_e,
                                      x2_s, y2_s, x2_e, y2_e,
                                      duration_ms, steps);
    }
    return false;
}

bool TaskContext::pinch_zoom_out(int cx, int cy) {
    if (!wait_if_paused()) return false;
    if (ensure_ipc_connected()) {
        return ipc_.pinch_zoom(cx, cy, 420, 120, 360);
    }
    return false;
}

bool TaskContext::press_back() {
    if (!wait_if_paused()) return false;
    if (ensure_ipc_connected() && ipc_.press_back()) {
        return true;
    }
    return adb_.key_event(adb_host(), adb_port(), 4);
}

MatchResult TaskContext::find_template(const cv::Mat& frame,
                                       const std::string& name,
                                       double threshold,
                                       const RectI& roi) const {
    return matcher_.find_template(frame, name, threshold, roi);
}

bool TaskContext::tap_template(const cv::Mat& frame,
                               const std::string& name,
                               double threshold,
                               const RectI& roi,
                               int wait_after_ms) {
    auto m = matcher_.find_template(frame, name, threshold, roi);
    if (!m.found) {
        return false;
    }
    if (!tap_random(m.center_x(), m.center_y(), 4)) {
        return false;
    }
    if (wait_after_ms > 0) {
        sleep_interruptible(wait_after_ms);
    }
    return true;
}

bool TaskContext::capture_and_tap_template(const std::string& name,
                                           double threshold,
                                           const RectI& roi,
                                           int wait_after_ms) {
    cv::Mat frame;
    if (!capture(frame)) {
        return false;
    }
    return tap_template(frame, name, threshold, roi, wait_after_ms);
}

bool TaskContext::wait_until(int timeout_ms,
                             int poll_ms,
                             const std::function<bool(const cv::Mat&)>& predicate,
                             cv::Mat* out_frame) {
    if (!predicate) {
        return false;
    }
    const auto deadline = std::chrono::steady_clock::now() +
                          std::chrono::milliseconds(std::max(0, timeout_ms));
    const int step_ms = std::max(50, poll_ms);

    while (!should_stop()) {
        if (!wait_if_paused()) {
            return false;
        }
        cv::Mat frame;
        if (capture(frame) && !frame.empty() && predicate(frame)) {
            if (out_frame) {
                *out_frame = std::move(frame);
            }
            return true;
        }
        if (std::chrono::steady_clock::now() >= deadline) {
            break;
        }
        if (!sleep_interruptible(step_ms)) {
            return false;
        }
    }
    return false;
}

bool TaskContext::tap_and_verify(int x,
                                 int y,
                                 int jitter,
                                 int timeout_ms,
                                 int poll_ms,
                                 const std::function<bool(const cv::Mat&)>& verified,
                                 cv::Mat* out_frame,
                                 int max_retries) {
    if (!verified) {
        return false;
    }
    const int attempts = std::max(1, max_retries);
    for (int i = 0; i < attempts && !should_stop(); ++i) {
        if (!tap_random(x, y, jitter)) {
            return false;
        }
        if (wait_until(timeout_ms, poll_ms, verified, out_frame)) {
            return true;
        }
    }
    return false;
}

OcrResult TaskContext::ocr(const cv::Mat& frame, const RectI& roi) const {
    return ocr_.recognize(frame, roi);
}

std::optional<OcrLine> TaskContext::find_text(const cv::Mat& frame,
                                              const std::string& keyword_utf8,
                                              const RectI& roi,
                                              float min_conf) const {
    return ocr_.find_text(frame, keyword_utf8, roi, min_conf);
}

bool TaskContext::tap_text(const cv::Mat& frame,
                           const std::string& keyword_utf8,
                           const RectI& roi,
                           float min_conf,
                           int wait_after_ms) {
    auto hit = ocr_.find_text(frame, keyword_utf8, roi, min_conf);
    if (!hit.has_value()) {
        return false;
    }
    const int cx = hit->x + hit->w / 2;
    const int cy = hit->y + hit->h / 2;
    if (!tap_random(cx, cy, 4)) {
        return false;
    }
    if (wait_after_ms > 0) {
        sleep_interruptible(wait_after_ms);
    }
    return true;
}

std::optional<int64_t> TaskContext::ocr_number(const cv::Mat& frame, const RectI& roi) const {
    return ocr_.recognize_number(frame, roi);
}

void TaskContext::set_status(const std::string& status_text) {
    if (hooks_.on_status) {
        hooks_.on_status(status_text);
    }
}

void TaskContext::log(LogLevel level,
                      const std::string& task_name,
                      const std::string& message,
                      const cv::Mat* screenshot) {
    if (hooks_.on_log) {
        hooks_.on_log(level, task_name, message, screenshot);
    }
}

void TaskContext::log_debug(const std::string& task_name, const std::string& message) {
    log(LogLevel::Debug, task_name, message, nullptr);
}

void TaskContext::log_info(const std::string& task_name, const std::string& message) {
    log(LogLevel::Info, task_name, message, nullptr);
}

void TaskContext::log_warn(const std::string& task_name, const std::string& message) {
    log(LogLevel::Warn, task_name, message, nullptr);
}

void TaskContext::log_error(const std::string& task_name,
                            const std::string& message,
                            const cv::Mat* screenshot) {
    log(LogLevel::Error, task_name, message, screenshot);
}

void TaskContext::add_loot_stats(int64_t gold, int64_t elixir, int64_t dark, bool win) {
    if (hooks_.on_loot) {
        hooks_.on_loot(gold, elixir, dark, win);
    }
}

void TaskContext::add_donate_count(int count) {
    if (hooks_.on_donate && count > 0) {
        hooks_.on_donate(count);
    }
}

void TaskContext::add_ranked_battle(bool win) {
    if (hooks_.on_ranked_battle) {
        hooks_.on_ranked_battle(win);
    }
}

void TaskContext::add_war_battle(bool win) {
    if (hooks_.on_war_battle) {
        hooks_.on_war_battle(win);
    }
}

ResourceSnapshot TaskContext::last_resources() const {
    std::lock_guard<std::mutex> lock(data_mutex_);
    return last_resources_;
}

void TaskContext::update_resources(const ResourceSnapshot& res) {
    {
        std::lock_guard<std::mutex> lock(data_mutex_);
        last_resources_ = res;
    }
    if (hooks_.on_resources) {
        hooks_.on_resources(res);
    }
}

void TaskContext::reset_activity_timer() {
    std::lock_guard<std::mutex> lock(data_mutex_);
    activity_ref_frame_.release();
    last_change_time_ = std::chrono::steady_clock::now();
}

void TaskContext::update_activity_from_frame(const cv::Mat& frame) {
    if (frame.empty()) {
        return;
    }
    std::lock_guard<std::mutex> lock(data_mutex_);
    if (activity_ref_frame_.empty() ||
        activity_ref_frame_.size() != frame.size() ||
        activity_ref_frame_.type() != frame.type()) {
        activity_ref_frame_ = frame.clone();
        last_change_time_ = std::chrono::steady_clock::now();
        return;
    }
    const double diff = Matcher::frame_diff_ratio(activity_ref_frame_, frame);
    if (diff > 0.005) {
        activity_ref_frame_ = frame.clone();
        last_change_time_ = std::chrono::steady_clock::now();
    }
}

int TaskContext::seconds_since_last_change() const {
    std::lock_guard<std::mutex> lock(data_mutex_);
    auto elapsed = std::chrono::steady_clock::now() - last_change_time_;
    return static_cast<int>(std::chrono::duration_cast<std::chrono::seconds>(elapsed).count());
}

} // namespace coca
