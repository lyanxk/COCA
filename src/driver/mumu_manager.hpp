#pragma once

#include <optional>
#include <string>
#include <vector>

namespace coca {

struct VmInfo {
    int index = 0;
    std::string name;
    bool running = false;
    int adb_port = 0;
    std::string adb_host = "127.0.0.1";
    int pid = 0;
    int headless_pid = 0;
    int width = 1280;
    int height = 720;
    int dpi = 320;
    int max_fps = 30;
    bool dynamic_fps = false;
    int dynamic_low_fps_limit = 30;
    bool muted = true;
    std::string gpu_mode = "low";
    std::string performance_mode = "low";
};

class MuMuManager {
public:
    explicit MuMuManager(std::string exe_path = R"(E:\game\mumu\MuMuPlayer\nx_main\MuMuManager.exe)");

    void set_exe_path(std::string exe_path);
    const std::string& exe_path() const { return exe_path_; }

    // Query all configured VMs via `MuMuManager.exe info -v all`
    std::vector<VmInfo> list_vms() const;
    std::optional<VmInfo> get_vm_info(int vm_id) const;
    bool is_vm_running(int vm_id) const;

    // Lifecycle control
    bool launch_vm(int vm_id) const;
    bool shutdown_vm(int vm_id) const;
    bool restart_vm(int vm_id) const;

    // Low-load preset:
    // max_frame_rate=30, dynamic_adjust_frame_rate=false,
    // dynamic_low_frame_rate_limit=30, system_volume_close=true,
    // gpu_mode=low, performance_mode=low
    bool apply_low_load_preset(int vm_id) const;

    // App control via MuMuManager CLI
    bool launch_app(int vm_id, const std::string& package_name) const;
    bool stop_app(int vm_id, const std::string& package_name) const;
    bool is_app_running(int vm_id, const std::string& package_name) const;

    // Low-level CLI execution (UTF-8 args & stdout)
    std::string run_cli(const std::vector<std::string>& args,
                        int timeout_ms = 15000,
                        int* exit_code = nullptr) const;

private:
    std::string exe_path_;
};

} // namespace coca
