#include "driver/mumu_manager.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

#include <json.hpp>

namespace coca {

namespace {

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

std::wstring quote_win_arg(const std::wstring& arg) {
    if (arg.empty()) {
        return L"\"\"";
    }
    const bool needs_quotes =
        arg.find_first_of(L" \t\n\v\"") != std::wstring::npos;
    if (!needs_quotes) {
        return arg;
    }

    std::wstring out;
    out.push_back(L'"');
    size_t backslashes = 0;
    for (wchar_t ch : arg) {
        if (ch == L'\\') {
            ++backslashes;
        } else if (ch == L'"') {
            out.append(backslashes * 2 + 1, L'\\');
            out.push_back(L'"');
            backslashes = 0;
        } else {
            out.append(backslashes, L'\\');
            out.push_back(ch);
            backslashes = 0;
        }
    }
    out.append(backslashes * 2, L'\\');
    out.push_back(L'"');
    return out;
}

std::string trim_copy(const std::string& s) {
    size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) {
        ++start;
    }
    size_t end = s.size();
    while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) {
        --end;
    }
    return s.substr(start, end - start);
}

int json_int(const nlohmann::json& j, const char* key, int default_val) {
    if (!j.is_object() || !j.contains(key)) {
        return default_val;
    }
    const auto& v = j.at(key);
    if (v.is_number_integer()) {
        return v.get<int>();
    }
    if (v.is_number_float()) {
        return static_cast<int>(v.get<double>());
    }
    if (v.is_string()) {
        const auto s = trim_copy(v.get<std::string>());
        if (!s.empty()) {
            char* end_ptr = nullptr;
            long parsed = std::strtol(s.c_str(), &end_ptr, 10);
            if (end_ptr != s.c_str() && *end_ptr == '\0') {
                return static_cast<int>(parsed);
            }
        }
    }
    return default_val;
}

bool json_bool(const nlohmann::json& j, const char* key, bool default_val) {
    if (!j.is_object() || !j.contains(key)) {
        return default_val;
    }
    const auto& v = j.at(key);
    if (v.is_boolean()) {
        return v.get<bool>();
    }
    if (v.is_number_integer()) {
        return v.get<int>() != 0;
    }
    if (v.is_string()) {
        std::string s = trim_copy(v.get<std::string>());
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        if (s == "true" || s == "1" || s == "yes") {
            return true;
        }
        if (s == "false" || s == "0" || s == "no") {
            return false;
        }
    }
    return default_val;
}

std::string json_str(const nlohmann::json& j, const char* key, const std::string& default_val) {
    if (!j.is_object() || !j.contains(key)) {
        return default_val;
    }
    const auto& v = j.at(key);
    if (v.is_string()) {
        return v.get<std::string>();
    }
    if (v.is_number_integer()) {
        return std::to_string(v.get<int64_t>());
    }
    if (v.is_boolean()) {
        return v.get<bool>() ? "true" : "false";
    }
    return default_val;
}

void read_pipe_all(HANDLE pipe, std::string& out) {
    char buf[4096];
    DWORD bytes_read = 0;
    while (ReadFile(pipe, buf, sizeof(buf), &bytes_read, nullptr) && bytes_read > 0) {
        out.append(buf, bytes_read);
    }
}

VmInfo parse_vm_object(const nlohmann::json& obj, int fallback_index) {
    VmInfo vm;
    vm.index = json_int(obj, "index", fallback_index);
    vm.name = json_str(obj, "name", "MuMu-" + std::to_string(vm.index));
    vm.adb_host = json_str(obj, "adb_host_ip", "127.0.0.1");
    if (vm.adb_host.empty()) {
        vm.adb_host = "127.0.0.1";
    }
    vm.adb_port = json_int(obj, "adb_port", 16384 + vm.index * 32);
    vm.pid = json_int(obj, "pid", 0);
    vm.headless_pid = json_int(obj, "headless_pid", 0);

    const bool android_started = json_bool(obj, "is_android_started", false);
    const bool process_started = json_bool(obj, "is_process_started", false);
    const std::string player_state = json_str(obj, "player_state", "");
    if (obj.contains("is_android_started")) {
        vm.running = android_started;
    } else if (obj.contains("is_process_started")) {
        vm.running = process_started && (player_state.empty() || player_state == "start_finished");
    } else {
        vm.running = vm.pid > 0;
    }

    vm.width = json_int(obj, "width", vm.width);
    vm.height = json_int(obj, "height", vm.height);
    vm.dpi = json_int(obj, "dpi", vm.dpi);
    return vm;
}

void apply_settings_json(VmInfo& vm, const nlohmann::json& s) {
    if (!s.is_object()) {
        return;
    }
    vm.max_fps = json_int(s, "max_frame_rate", vm.max_fps);
    vm.dynamic_fps = json_bool(s, "dynamic_adjust_frame_rate", vm.dynamic_fps);
    vm.dynamic_low_fps_limit = json_int(s, "dynamic_low_frame_rate_limit", vm.dynamic_low_fps_limit);
    vm.muted = json_bool(s, "system_volume_close", vm.muted);
    vm.gpu_mode = json_str(s, "gpu_mode", vm.gpu_mode);
    vm.performance_mode = json_str(s, "performance_mode", vm.performance_mode);
}

} // namespace

MuMuManager::MuMuManager(std::string exe_path)
    : exe_path_(std::move(exe_path)) {}

void MuMuManager::set_exe_path(std::string exe_path) {
    exe_path_ = std::move(exe_path);
}

std::string MuMuManager::run_cli(const std::vector<std::string>& args,
                                 int timeout_ms,
                                 int* exit_code) const {
    if (exit_code) {
        *exit_code = -1;
    }
    if (exe_path_.empty()) {
        return {};
    }

    std::wstring cmdline = quote_win_arg(utf8_to_wide(exe_path_));
    for (const auto& arg : args) {
        cmdline.push_back(L' ');
        cmdline.append(quote_win_arg(utf8_to_wide(arg)));
    }

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    sa.lpSecurityDescriptor = nullptr;

    HANDLE stdout_read = nullptr;
    HANDLE stdout_write = nullptr;
    if (!CreatePipe(&stdout_read, &stdout_write, &sa, 0)) {
        return {};
    }
    SetHandleInformation(stdout_read, HANDLE_FLAG_INHERIT, 0);

    HANDLE stderr_read = nullptr;
    HANDLE stderr_write = nullptr;
    if (!CreatePipe(&stderr_read, &stderr_write, &sa, 0)) {
        CloseHandle(stdout_read);
        CloseHandle(stdout_write);
        return {};
    }
    SetHandleInformation(stderr_read, HANDLE_FLAG_INHERIT, 0);

    HANDLE nul_in = CreateFileW(
        L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
        &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = (nul_in != INVALID_HANDLE_VALUE) ? nul_in : nullptr;
    si.hStdOutput = stdout_write;
    si.hStdError = stderr_write;

    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> mutable_cmd(cmdline.begin(), cmdline.end());
    mutable_cmd.push_back(L'\0');

    const BOOL ok = CreateProcessW(
        nullptr,
        mutable_cmd.data(),
        nullptr,
        nullptr,
        TRUE,
        CREATE_NO_WINDOW,
        nullptr,
        nullptr,
        &si,
        &pi);

    // Close child-side handles in parent immediately so pipes reach EOF on child exit
    CloseHandle(stdout_write);
    CloseHandle(stderr_write);
    if (nul_in != INVALID_HANDLE_VALUE) {
        CloseHandle(nul_in);
    }

    if (!ok) {
        CloseHandle(stdout_read);
        CloseHandle(stderr_read);
        return {};
    }

    std::string stdout_data;
    std::string stderr_data;
    std::thread stdout_reader([&]() { read_pipe_all(stdout_read, stdout_data); });
    std::thread stderr_reader([&]() { read_pipe_all(stderr_read, stderr_data); });

    const DWORD wait_ms = timeout_ms > 0 ? static_cast<DWORD>(timeout_ms) : INFINITE;
    const DWORD wait_res = WaitForSingleObject(pi.hProcess, wait_ms);
    if (wait_res == WAIT_TIMEOUT) {
        TerminateProcess(pi.hProcess, 1);
        WaitForSingleObject(pi.hProcess, 2000);
    }

    DWORD proc_exit = 1;
    if (wait_res != WAIT_TIMEOUT) {
        GetExitCodeProcess(pi.hProcess, &proc_exit);
    }

    stdout_reader.join();
    stderr_reader.join();

    CloseHandle(stdout_read);
    CloseHandle(stderr_read);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    if (exit_code) {
        *exit_code = static_cast<int>(proc_exit);
    }

    if (stdout_data.empty() && proc_exit != 0 && !stderr_data.empty()) {
        return stderr_data;
    }
    return stdout_data;
}

std::vector<VmInfo> MuMuManager::list_vms() const {
    std::vector<VmInfo> result;
    int code = -1;
    const std::string out = run_cli({"info", "-v", "all"}, 15000, &code);
    if (out.empty()) {
        return result;
    }

    const auto root = nlohmann::json::parse(out, nullptr, false);
    if (root.is_discarded() || !root.is_object()) {
        return result;
    }

    if (root.contains("index") && !root.contains("0")) {
        result.push_back(parse_vm_object(root, 0));
    } else {
        for (auto it = root.begin(); it != root.end(); ++it) {
            if (!it.value().is_object()) {
                continue;
            }
            int fallback_idx = 0;
            try {
                fallback_idx = std::stoi(it.key());
            } catch (...) {
                fallback_idx = static_cast<int>(result.size());
            }
            result.push_back(parse_vm_object(it.value(), fallback_idx));
        }
    }

    for (auto& vm : result) {
        int s_code = -1;
        const std::string s_out = run_cli({"setting", "-v", std::to_string(vm.index), "-a"}, 10000, &s_code);
        if (!s_out.empty()) {
            const auto s_json = nlohmann::json::parse(s_out, nullptr, false);
            if (!s_json.is_discarded() && s_json.is_object()) {
                apply_settings_json(vm, s_json);
            }
        }
    }

    std::sort(result.begin(), result.end(), [](const VmInfo& a, const VmInfo& b) {
        return a.index < b.index;
    });
    return result;
}

std::optional<VmInfo> MuMuManager::get_vm_info(int vm_id) const {
    int code = -1;
    const std::string id_str = std::to_string(vm_id);
    const std::string out = run_cli({"info", "-v", id_str}, 15000, &code);
    if (!out.empty()) {
        const auto root = nlohmann::json::parse(out, nullptr, false);
        if (!root.is_discarded() && root.is_object()) {
            std::optional<VmInfo> vm;
            if (root.contains("index")) {
                vm = parse_vm_object(root, vm_id);
            } else if (root.contains(id_str) && root.at(id_str).is_object()) {
                vm = parse_vm_object(root.at(id_str), vm_id);
            }
            if (vm.has_value()) {
                int s_code = -1;
                const std::string s_out = run_cli({"setting", "-v", id_str, "-a"}, 10000, &s_code);
                if (!s_out.empty()) {
                    const auto s_json = nlohmann::json::parse(s_out, nullptr, false);
                    if (!s_json.is_discarded() && s_json.is_object()) {
                        apply_settings_json(*vm, s_json);
                    }
                }
                return vm;
            }
        }
    }

    const auto all = list_vms();
    for (const auto& vm : all) {
        if (vm.index == vm_id) {
            return vm;
        }
    }
    return std::nullopt;
}

bool MuMuManager::is_vm_running(int vm_id) const {
    const auto info = get_vm_info(vm_id);
    return info.has_value() && info->running;
}

bool MuMuManager::launch_vm(int vm_id) const {
    int code = -1;
    run_cli({"control", "-v", std::to_string(vm_id), "launch"}, 30000, &code);
    return code == 0;
}

bool MuMuManager::shutdown_vm(int vm_id) const {
    int code = -1;
    run_cli({"control", "-v", std::to_string(vm_id), "shutdown"}, 30000, &code);
    return code == 0;
}

bool MuMuManager::restart_vm(int vm_id) const {
    int code = -1;
    run_cli({"control", "-v", std::to_string(vm_id), "restart"}, 30000, &code);
    return code == 0;
}

bool MuMuManager::apply_low_load_preset(int vm_id) const {
    int code = -1;
    run_cli({
        "setting", "-v", std::to_string(vm_id),
        "--key", "max_frame_rate", "--value", "30",
        "--key", "dynamic_adjust_frame_rate", "--value", "false",
        "--key", "dynamic_low_frame_rate_limit", "--value", "30",
        "--key", "system_volume_close", "--value", "true",
        "--key", "gpu_mode", "--value", "low",
        "--key", "performance_mode", "--value", "low"
    }, 15000, &code);
    return code == 0;
}

bool MuMuManager::launch_app(int vm_id, const std::string& package_name) const {
    int code = -1;
    run_cli({"control", "-v", std::to_string(vm_id), "app", "launch", "-pkg", package_name}, 15000, &code);
    return code == 0;
}

bool MuMuManager::stop_app(int vm_id, const std::string& package_name) const {
    int code = -1;
    run_cli({"control", "-v", std::to_string(vm_id), "app", "close", "-pkg", package_name}, 15000, &code);
    return code == 0;
}

bool MuMuManager::is_app_running(int vm_id, const std::string& package_name) const {
    int code = -1;
    const std::string out = run_cli(
        {"control", "-v", std::to_string(vm_id), "app", "info", "-pkg", package_name},
        10000,
        &code);
    if (out.empty()) {
        return false;
    }
    const auto j = nlohmann::json::parse(out, nullptr, false);
    if (j.is_discarded() || !j.is_object()) {
        return false;
    }
    if (j.contains("state") && j.at("state").is_string()) {
        std::string st = j.at("state").get<std::string>();
        std::transform(st.begin(), st.end(), st.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        return st == "running";
    }
    return false;
}

} // namespace coca
