#pragma once

#include <atomic>
#include <mutex>
#include <string>

#include <opencv2/core.hpp>

namespace coca {

class IpcDriver {
public:
    IpcDriver(std::string mumu_root = R"(E:\game\mumu\MuMuPlayer)",
              std::string primary_dll = R"(E:\game\mumu\MuMuPlayer\nx_main\sdk\external_renderer_ipc.dll)",
              std::string fallback_dll = R"(E:\game\mumu\MuMuPlayer\nx_device\12.0\shell\sdk\external_renderer_ipc.dll)");
    ~IpcDriver();

    IpcDriver(const IpcDriver&) = delete;
    IpcDriver& operator=(const IpcDriver&) = delete;

    void configure_paths(std::string mumu_root,
                         std::string primary_dll,
                         std::string fallback_dll);

    bool load_dll();
    bool is_dll_loaded() const;

    bool connect(int vm_id,
                 const std::string& package_name = "com.tencent.tmgp.supercell.clashofclans");
    void disconnect();
    bool is_connected() const;
    int vm_id() const { return vm_id_; }

    bool refresh_display_id(const std::string& package_name);

    // Captures current display frame, converts upside-down RGBA -> upright BGR cv::Mat.
    bool capture_frame(cv::Mat& out_bgr, double* elapsed_ms = nullptr);

    int frame_width() const { return width_; }
    int frame_height() const { return height_; }
    double last_capture_ms() const { return last_capture_ms_.load(); }

    // Single-pointer touch events
    bool touch_down(int x, int y);
    bool touch_up();
    bool tap(int x, int y, int hold_ms = 35);
    bool swipe(int x1, int y1, int x2, int y2, int duration_ms = 280, int steps = 16);

    // Multi-finger touch events (CRITICAL: finger_id is 1-based [1..10])
    bool finger_down(int finger_id, int x, int y);
    bool finger_up(int finger_id);
    bool two_finger_swipe(int x1_start, int y1_start, int x1_end, int y1_end,
                          int x2_start, int y2_start, int x2_end, int y2_end,
                          int duration_ms = 320, int steps = 16);
    bool pinch_zoom(int cx, int cy, int start_dist, int end_dist, int duration_ms = 360);

    // Keyboard input
    bool key_down(int key_code);
    bool key_up(int key_code);
    bool press_back();

private:
    struct ApiTable;

    bool ensure_dll_unlocked();
    void unload_dll_unlocked();

    mutable std::mutex mutex_;
    std::string mumu_root_;
    std::string primary_dll_;
    std::string fallback_dll_;

    void* dll_handle_ = nullptr; // HMODULE stored opaquely to keep <windows.h> out of headers
    ApiTable* api_ = nullptr;

    int vm_id_ = -1;
    int handle_ = 0;
    int display_id_ = 0;
    int width_ = 0;
    int height_ = 0;
    std::atomic<double> last_capture_ms_{0.0};
};

} // namespace coca
