#include "driver/ipc_driver.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <thread>
#include <vector>

#include <opencv2/imgproc.hpp>

namespace coca {

namespace {

// Serializes all calls into MuMu's external_renderer_ipc.dll across concurrent VMs
// so multi-instance capture/touch RPC calls never corrupt shared DLL state.
std::mutex g_nemu_dll_mutex;

std::wstring utf8_to_wide(const std::string& utf8) {
    if (utf8.empty()) {
        return {};
    }
    const int needed = MultiByteToWideChar(
        CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (needed <= 0) {
        return {};
    }
    std::wstring wide(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(
        CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), wide.data(), needed);
    return wide;
}

HMODULE try_load_dll_path(const std::string& path_utf8) {
    if (path_utf8.empty()) {
        return nullptr;
    }
    const std::wstring wpath = utf8_to_wide(path_utf8);
    if (wpath.empty()) {
        return nullptr;
    }
    HMODULE mod = LoadLibraryExW(wpath.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!mod) {
        mod = LoadLibraryW(wpath.c_str());
    }
    return mod;
}

template <typename Fn>
bool resolve_proc(HMODULE mod, const char* name, Fn& out_fn) {
    FARPROC proc = GetProcAddress(mod, name);
    out_fn = reinterpret_cast<Fn>(proc);
    return out_fn != nullptr;
}

} // namespace

struct IpcDriver::ApiTable {
    using FnNemuConnect = int (*)(const wchar_t* path, int index);
    using FnNemuDisconnect = void (*)(int handle);
    using FnNemuGetDisplayId = int (*)(int handle, const char* pkg, int app_index);
    using FnNemuCaptureDisplay = int (*)(int handle,
                                         unsigned int display_id,
                                         int buffer_size,
                                         int* width,
                                         int* height,
                                         unsigned char* pixels);
    using FnNemuTouchDown = int (*)(int handle, int display_id, int x, int y);
    using FnNemuTouchUp = int (*)(int handle, int display_id);
    using FnNemuFingerTouchDown = int (*)(int handle, int display_id, int finger_id, int x, int y);
    using FnNemuFingerTouchUp = int (*)(int handle, int display_id, int finger_id);
    using FnNemuKeyDown = int (*)(int handle, int display_id, int key_code);
    using FnNemuKeyUp = int (*)(int handle, int display_id, int key_code);

    FnNemuConnect nemu_connect = nullptr;
    FnNemuDisconnect nemu_disconnect = nullptr;
    FnNemuGetDisplayId nemu_get_display_id = nullptr;
    FnNemuCaptureDisplay nemu_capture_display = nullptr;
    FnNemuTouchDown nemu_input_event_touch_down = nullptr;
    FnNemuTouchUp nemu_input_event_touch_up = nullptr;
    FnNemuFingerTouchDown nemu_input_event_finger_touch_down = nullptr;
    FnNemuFingerTouchUp nemu_input_event_finger_touch_up = nullptr;
    FnNemuKeyDown nemu_input_event_key_down = nullptr;
    FnNemuKeyUp nemu_input_event_key_up = nullptr;

    std::vector<uint8_t> pixel_buffer;
    cv::Mat bgr_scratch;
    std::string last_package_name;
};

IpcDriver::IpcDriver(std::string mumu_root,
                     std::string primary_dll,
                     std::string fallback_dll)
    : mumu_root_(std::move(mumu_root)),
      primary_dll_(std::move(primary_dll)),
      fallback_dll_(std::move(fallback_dll)) {}

IpcDriver::~IpcDriver() {
    std::scoped_lock lock(g_nemu_dll_mutex, mutex_);
    if (handle_ > 0 && api_ && api_->nemu_disconnect) {
        api_->nemu_disconnect(handle_);
    }
    handle_ = 0;
    vm_id_ = -1;
    display_id_ = 0;
    unload_dll_unlocked();
}

void IpcDriver::configure_paths(std::string mumu_root,
                                std::string primary_dll,
                                std::string fallback_dll) {
    std::lock_guard<std::mutex> lock(mutex_);
    mumu_root_ = std::move(mumu_root);
    primary_dll_ = std::move(primary_dll);
    fallback_dll_ = std::move(fallback_dll);
}

bool IpcDriver::ensure_dll_unlocked() {
    if (dll_handle_ && api_) {
        return true;
    }

    HMODULE mod = try_load_dll_path(primary_dll_);
    if (!mod) {
        mod = try_load_dll_path(fallback_dll_);
    }
    if (!mod) {
        return false;
    }

    auto* table = new ApiTable();
    const bool ok =
        resolve_proc(mod, "nemu_connect", table->nemu_connect) &&
        resolve_proc(mod, "nemu_disconnect", table->nemu_disconnect) &&
        resolve_proc(mod, "nemu_get_display_id", table->nemu_get_display_id) &&
        resolve_proc(mod, "nemu_capture_display", table->nemu_capture_display) &&
        resolve_proc(mod, "nemu_input_event_touch_down", table->nemu_input_event_touch_down) &&
        resolve_proc(mod, "nemu_input_event_touch_up", table->nemu_input_event_touch_up) &&
        resolve_proc(mod, "nemu_input_event_finger_touch_down", table->nemu_input_event_finger_touch_down) &&
        resolve_proc(mod, "nemu_input_event_finger_touch_up", table->nemu_input_event_finger_touch_up) &&
        resolve_proc(mod, "nemu_input_event_key_down", table->nemu_input_event_key_down) &&
        resolve_proc(mod, "nemu_input_event_key_up", table->nemu_input_event_key_up);

    if (!ok) {
        delete table;
        FreeLibrary(mod);
        return false;
    }

    dll_handle_ = static_cast<void*>(mod);
    api_ = table;
    return true;
}

void IpcDriver::unload_dll_unlocked() {
    delete api_;
    api_ = nullptr;
    if (dll_handle_) {
        FreeLibrary(static_cast<HMODULE>(dll_handle_));
        dll_handle_ = nullptr;
    }
}

bool IpcDriver::load_dll() {
    std::lock_guard<std::mutex> lock(mutex_);
    return ensure_dll_unlocked();
}

bool IpcDriver::is_dll_loaded() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return dll_handle_ != nullptr && api_ != nullptr;
}

bool IpcDriver::connect(int vm_id, const std::string& package_name) {
    std::scoped_lock lock(g_nemu_dll_mutex, mutex_);
    if (!ensure_dll_unlocked()) {
        return false;
    }
    if (handle_ > 0 && api_->nemu_disconnect) {
        api_->nemu_disconnect(handle_);
        handle_ = 0;
    }

    const std::wstring wroot = utf8_to_wide(mumu_root_);
    const int handle = api_->nemu_connect(wroot.c_str(), vm_id);
    if (handle <= 0) {
        vm_id_ = -1;
        handle_ = 0;
        display_id_ = 0;
        return false;
    }

    int did = api_->nemu_get_display_id(handle, package_name.c_str(), 0);
    if (did < 0) {
        did = api_->nemu_get_display_id(handle, "default", 0);
    }
    if (did < 0) {
        did = 0;
    }

    vm_id_ = vm_id;
    handle_ = handle;
    display_id_ = did;
    api_->last_package_name = package_name;
    return true;
}

void IpcDriver::disconnect() {
    std::scoped_lock lock(g_nemu_dll_mutex, mutex_);
    if (handle_ > 0 && api_ && api_->nemu_disconnect) {
        api_->nemu_disconnect(handle_);
    }
    handle_ = 0;
    vm_id_ = -1;
    display_id_ = 0;
    width_ = 0;
    height_ = 0;
}

bool IpcDriver::is_connected() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return handle_ > 0 && api_ != nullptr;
}

bool IpcDriver::refresh_display_id(const std::string& package_name) {
    std::scoped_lock lock(g_nemu_dll_mutex, mutex_);
    if (handle_ <= 0 || !api_) {
        return false;
    }
    int did = api_->nemu_get_display_id(handle_, package_name.c_str(), 0);
    if (did < 0) {
        did = api_->nemu_get_display_id(handle_, "default", 0);
    }
    if (did < 0) {
        return false;
    }
    display_id_ = did;
    api_->last_package_name = package_name;
    return true;
}

bool IpcDriver::capture_frame(cv::Mat& out_bgr, double* elapsed_ms) {
    std::scoped_lock lock(g_nemu_dll_mutex, mutex_);
    if (handle_ <= 0 || !api_) {
        return false;
    }

    const auto t0 = std::chrono::steady_clock::now();

    auto try_capture_once = [&]() -> bool {
        int w = 0;
        int h = 0;
        int ret = api_->nemu_capture_display(
            handle_, static_cast<unsigned int>(display_id_), 0, &w, &h, nullptr);
        if (ret != 0 || w <= 0 || h <= 0) {
            return false;
        }
        const size_t required = static_cast<size_t>(w) * static_cast<size_t>(h) * 4;
        if (api_->pixel_buffer.size() != required) {
            api_->pixel_buffer.resize(required);
        }
        ret = api_->nemu_capture_display(
            handle_,
            static_cast<unsigned int>(display_id_),
            static_cast<int>(required),
            &w,
            &h,
            api_->pixel_buffer.data());
        if (ret != 0 || w <= 0 || h <= 0) {
            return false;
        }

        cv::Mat rgba(h, w, CV_8UC4, api_->pixel_buffer.data());
        cv::cvtColor(rgba, api_->bgr_scratch, cv::COLOR_RGBA2BGR);
        cv::flip(api_->bgr_scratch, out_bgr, 0);
        width_ = w;
        height_ = h;
        return !out_bgr.empty();
    };

    bool ok = try_capture_once();
    if (!ok && vm_id_ >= 0) {
        // Auto-reconnect once if capture failed
        const int target_vm = vm_id_;
        const std::string pkg = api_->last_package_name;
        if (api_->nemu_disconnect && handle_ > 0) {
            api_->nemu_disconnect(handle_);
        }
        handle_ = 0;
        const std::wstring wroot = utf8_to_wide(mumu_root_);
        const int new_handle = api_->nemu_connect(wroot.c_str(), target_vm);
        if (new_handle > 0) {
            handle_ = new_handle;
            int did = api_->nemu_get_display_id(handle_, pkg.c_str(), 0);
            if (did < 0) {
                did = api_->nemu_get_display_id(handle_, "default", 0);
            }
            display_id_ = (did >= 0) ? did : 0;
            ok = try_capture_once();
        }
    }

    const auto t1 = std::chrono::steady_clock::now();
    const double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
    last_capture_ms_.store(ms);
    if (elapsed_ms) {
        *elapsed_ms = ms;
    }
    return ok;
}

bool IpcDriver::touch_down(int x, int y) {
    std::scoped_lock lock(g_nemu_dll_mutex, mutex_);
    if (handle_ <= 0 || !api_) {
        return false;
    }
    return api_->nemu_input_event_touch_down(handle_, display_id_, x, y) == 0;
}

bool IpcDriver::touch_up() {
    std::scoped_lock lock(g_nemu_dll_mutex, mutex_);
    if (handle_ <= 0 || !api_) {
        return false;
    }
    return api_->nemu_input_event_touch_up(handle_, display_id_) == 0;
}

bool IpcDriver::tap(int x, int y, int hold_ms) {
    if (!touch_down(x, y)) {
        return false;
    }
    if (hold_ms > 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(hold_ms));
    }
    return touch_up();
}

bool IpcDriver::swipe(int x1, int y1, int x2, int y2, int duration_ms, int steps) {
    const int n = std::max(1, steps);
    const int step_ms = std::max(1, duration_ms / n);

    if (!touch_down(x1, y1)) {
        return false;
    }
    for (int i = 1; i <= n; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(step_ms));
        const double t = static_cast<double>(i) / static_cast<double>(n);
        const int x = static_cast<int>(std::lround(x1 + (x2 - x1) * t));
        const int y = static_cast<int>(std::lround(y1 + (y2 - y1) * t));
        if (!touch_down(x, y)) {
            touch_up();
            return false;
        }
    }
    // Emit non-identical ±1px brake pulses across >200ms (covers 5-FPS background frame interval)
    // so Android InputDispatcher delivers real ACTION_MOVE events that zero CoC's scroll velocity.
    const int brake_dx = (x2 > x1) ? -1 : ((x2 < x1) ? 1 : 0);
    const int brake_dy = (y2 > y1) ? -1 : ((y2 < y1) ? 1 : 0);
    for (int h = 0; h < 4; ++h) {
        std::this_thread::sleep_for(std::chrono::milliseconds(70));
        const int bx = (h % 2 == 0) ? (x2 + brake_dx) : x2;
        const int by = (h % 2 == 0) ? (y2 + brake_dy) : y2;
        touch_down(bx, by);
    }
    return touch_up();
}

bool IpcDriver::finger_down(int finger_id, int x, int y) {
    if (finger_id < 1 || finger_id > 10) {
        return false;
    }
    std::scoped_lock lock(g_nemu_dll_mutex, mutex_);
    if (handle_ <= 0 || !api_) {
        return false;
    }
    return api_->nemu_input_event_finger_touch_down(handle_, display_id_, finger_id, x, y) == 0;
}

bool IpcDriver::finger_up(int finger_id) {
    if (finger_id < 1 || finger_id > 10) {
        return false;
    }
    std::scoped_lock lock(g_nemu_dll_mutex, mutex_);
    if (handle_ <= 0 || !api_) {
        return false;
    }
    return api_->nemu_input_event_finger_touch_up(handle_, display_id_, finger_id) == 0;
}

bool IpcDriver::two_finger_swipe(int x1_start, int y1_start, int x1_end, int y1_end,
                                 int x2_start, int y2_start, int x2_end, int y2_end,
                                 int duration_ms, int steps) {
    const int n = std::max(1, steps);
    const int step_ms = std::max(1, duration_ms / n);

    if (!finger_down(1, x1_start, y1_start) || !finger_down(2, x2_start, y2_start)) {
        finger_up(1);
        finger_up(2);
        return false;
    }

    for (int i = 1; i <= n; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(step_ms));
        const double t = static_cast<double>(i) / static_cast<double>(n);
        const int x1 = static_cast<int>(std::lround(x1_start + (x1_end - x1_start) * t));
        const int y1 = static_cast<int>(std::lround(y1_start + (y1_end - y1_start) * t));
        const int x2 = static_cast<int>(std::lround(x2_start + (x2_end - x2_start) * t));
        const int y2 = static_cast<int>(std::lround(y2_start + (y2_end - y2_start) * t));
        if (!finger_down(1, x1, y1) || !finger_down(2, x2, y2)) {
            finger_up(1);
            finger_up(2);
            return false;
        }
    }

    std::this_thread::sleep_for(std::chrono::milliseconds(15));
    const bool ok1 = finger_up(1);
    const bool ok2 = finger_up(2);
    return ok1 && ok2;
}

bool IpcDriver::pinch_zoom(int cx, int cy, int start_dist, int end_dist, int duration_ms) {
    const int half_start_x = std::max(1, start_dist / 2);
    const int half_start_y = std::max(0, start_dist / 6);
    const int half_end_x = std::max(1, end_dist / 2);
    const int half_end_y = std::max(0, end_dist / 6);

    const int x1_s = std::max(0, cx - half_start_x);
    const int y1_s = std::max(0, cy - half_start_y);
    const int x2_s = cx + half_start_x;
    const int y2_s = cy + half_start_y;

    const int x1_e = std::max(0, cx - half_end_x);
    const int y1_e = std::max(0, cy - half_end_y);
    const int x2_e = cx + half_end_x;
    const int y2_e = cy + half_end_y;

    return two_finger_swipe(x1_s, y1_s, x1_e, y1_e, x2_s, y2_s, x2_e, y2_e, duration_ms, 16);
}

bool IpcDriver::key_down(int key_code) {
    std::scoped_lock lock(g_nemu_dll_mutex, mutex_);
    if (handle_ <= 0 || !api_) {
        return false;
    }
    return api_->nemu_input_event_key_down(handle_, display_id_, key_code) == 0;
}

bool IpcDriver::key_up(int key_code) {
    std::scoped_lock lock(g_nemu_dll_mutex, mutex_);
    if (handle_ <= 0 || !api_) {
        return false;
    }
    return api_->nemu_input_event_key_up(handle_, display_id_, key_code) == 0;
}

bool IpcDriver::press_back() {
    constexpr int kAndroidKeycodeBack = 4;
    if (!key_down(kAndroidKeycodeBack)) {
        return false;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    return key_up(kAndroidKeycodeBack);
}

} // namespace coca
