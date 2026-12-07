#pragma once

#include <string>

#include <opencv2/core.hpp>

namespace coca {

class AdbDriver {
public:
    explicit AdbDriver(std::string adb_path = R"(E:\game\mumu\MuMuPlayer\nx_main\adb.exe)");

    void set_adb_path(std::string adb_path);
    const std::string& adb_path() const { return adb_path_; }

    static std::string target(const std::string& host, int port);

    bool connect(const std::string& host, int port) const;
    bool is_device_online(const std::string& host, int port) const;

    // Fallback screenshot via `adb -s <target> exec-out screencap -p`
    bool capture_frame(const std::string& host, int port, cv::Mat& out_bgr) const;

    // Input fallbacks
    bool tap(const std::string& host, int port, int x, int y) const;
    bool swipe(const std::string& host, int port,
               int x1, int y1, int x2, int y2, int duration_ms = 300) const;
    bool key_event(const std::string& host, int port, int key_code) const;

    // App process control
    bool is_app_running(const std::string& host, int port, const std::string& package_name) const;
    std::string top_activity(const std::string& host, int port) const;
    bool start_app(const std::string& host, int port, const std::string& package_name) const;
    bool force_stop_app(const std::string& host, int port, const std::string& package_name) const;
    bool restart_app(const std::string& host, int port,
                     const std::string& package_name, int wait_ms = 1500) const;

    std::string shell(const std::string& host, int port,
                      const std::string& cmd, int timeout_ms = 10000) const;

private:
    std::string adb_path_;
};

} // namespace coca
