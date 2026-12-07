#include "driver/adb_driver.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include <opencv2/imgcodecs.hpp>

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

void read_pipe_bytes(HANDLE pipe, std::vector<uint8_t>& out) {
    uint8_t buf[8192];
    DWORD bytes_read = 0;
    while (ReadFile(pipe, buf, sizeof(buf), &bytes_read, nullptr) && bytes_read > 0) {
        out.insert(out.end(), buf, buf + bytes_read);
    }
}

bool exec_adb_binary(const std::string& adb_path,
                     const std::vector<std::string>& args,
                     int timeout_ms,
                     std::vector<uint8_t>& out_stdout,
                     int* out_exit_code = nullptr) {
    out_stdout.clear();
    if (out_exit_code) {
        *out_exit_code = -1;
    }
    if (adb_path.empty()) {
        return false;
    }

    std::wstring cmdline = quote_win_arg(utf8_to_wide(adb_path));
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
        return false;
    }
    SetHandleInformation(stdout_read, HANDLE_FLAG_INHERIT, 0);

    HANDLE stderr_read = nullptr;
    HANDLE stderr_write = nullptr;
    if (!CreatePipe(&stderr_read, &stderr_write, &sa, 0)) {
        CloseHandle(stdout_read);
        CloseHandle(stdout_write);
        return false;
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

    const BOOL created = CreateProcessW(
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

    CloseHandle(stdout_write);
    CloseHandle(stderr_write);
    if (nul_in != INVALID_HANDLE_VALUE) {
        CloseHandle(nul_in);
    }

    if (!created) {
        CloseHandle(stdout_read);
        CloseHandle(stderr_read);
        return false;
    }

    std::vector<uint8_t> stderr_buf;
    std::thread t_out([&]() { read_pipe_bytes(stdout_read, out_stdout); });
    std::thread t_err([&]() { read_pipe_bytes(stderr_read, stderr_buf); });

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

    t_out.join();
    t_err.join();

    CloseHandle(stdout_read);
    CloseHandle(stderr_read);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    if (out_exit_code) {
        *out_exit_code = static_cast<int>(proc_exit);
    }
    return wait_res != WAIT_TIMEOUT && proc_exit == 0;
}

std::string exec_adb_text(const std::string& adb_path,
                          const std::vector<std::string>& args,
                          int timeout_ms,
                          int* out_exit_code = nullptr) {
    std::vector<uint8_t> bytes;
    exec_adb_binary(adb_path, args, timeout_ms, bytes, out_exit_code);
    return std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size());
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

std::string to_lower_copy(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

} // namespace

AdbDriver::AdbDriver(std::string adb_path)
    : adb_path_(std::move(adb_path)) {}

void AdbDriver::set_adb_path(std::string adb_path) {
    adb_path_ = std::move(adb_path);
}

std::string AdbDriver::target(const std::string& host, int port) {
    return (host.empty() ? std::string("127.0.0.1") : host) + ":" + std::to_string(port);
}

bool AdbDriver::connect(const std::string& host, int port) const {
    int code = -1;
    const std::string out = to_lower_copy(
        exec_adb_text(adb_path_, {"connect", target(host, port)}, 8000, &code));
    if (code != 0) {
        return false;
    }
    return out.find("connected") != std::string::npos;
}

bool AdbDriver::is_device_online(const std::string& host, int port) const {
    int code = -1;
    const std::string out = trim_copy(
        exec_adb_text(adb_path_, {"-s", target(host, port), "get-state"}, 5000, &code));
    return code == 0 && out == "device";
}

bool AdbDriver::capture_frame(const std::string& host, int port, cv::Mat& out_bgr) const {
    std::vector<uint8_t> png_bytes;
    int code = -1;
    if (!exec_adb_binary(adb_path_,
                         {"-s", target(host, port), "exec-out", "screencap", "-p"},
                         10000,
                         png_bytes,
                         &code) ||
        png_bytes.empty()) {
        if (connect(host, port)) {
            png_bytes.clear();
            if (!exec_adb_binary(adb_path_,
                                 {"-s", target(host, port), "exec-out", "screencap", "-p"},
                                 10000,
                                 png_bytes,
                                 &code)) {
                return false;
            }
        } else {
            return false;
        }
    }
    if (png_bytes.empty()) {
        return false;
    }
    out_bgr = cv::imdecode(png_bytes, cv::IMREAD_COLOR);
    return !out_bgr.empty();
}

bool AdbDriver::tap(const std::string& host, int port, int x, int y) const {
    int code = -1;
    exec_adb_text(adb_path_,
                  {"-s", target(host, port), "shell", "input", "tap",
                   std::to_string(x), std::to_string(y)},
                  6000,
                  &code);
    return code == 0;
}

bool AdbDriver::swipe(const std::string& host, int port,
                      int x1, int y1, int x2, int y2, int duration_ms) const {
    int code = -1;
    exec_adb_text(adb_path_,
                  {"-s", target(host, port), "shell", "input", "swipe",
                   std::to_string(x1), std::to_string(y1),
                   std::to_string(x2), std::to_string(y2),
                   std::to_string(std::max(1, duration_ms))},
                  std::max(6000, duration_ms + 4000),
                  &code);
    return code == 0;
}

bool AdbDriver::key_event(const std::string& host, int port, int key_code) const {
    int code = -1;
    exec_adb_text(adb_path_,
                  {"-s", target(host, port), "shell", "input", "keyevent", std::to_string(key_code)},
                  6000,
                  &code);
    return code == 0;
}

bool AdbDriver::is_app_running(const std::string& host, int port, const std::string& package_name) const {
    if (!is_device_online(host, port)) {
        connect(host, port);
    }
    const std::string out = trim_copy(shell(host, port, "pidof " + package_name, 5000));
    if (!out.empty()) {
        for (unsigned char c : out) {
            if (std::isdigit(c)) {
                return true;
            }
        }
    }
    const std::string ps_out = shell(host, port, "ps -A | grep " + package_name, 5000);
    return ps_out.find(package_name) != std::string::npos;
}

std::string AdbDriver::top_activity(const std::string& host, int port) const {
    const std::string out = shell(host, port, "dumpsys window", 8000);
    std::istringstream iss(out);
    std::string line;
    while (std::getline(iss, line)) {
        if (line.find("mCurrentFocus") != std::string::npos ||
            line.find("mFocusedApp") != std::string::npos) {
            const size_t slash = line.find('/');
            if (slash != std::string::npos) {
                size_t start = slash;
                while (start > 0 && !std::isspace(static_cast<unsigned char>(line[start - 1])) &&
                       line[start - 1] != '{') {
                    --start;
                }
                size_t end = slash + 1;
                while (end < line.size() && !std::isspace(static_cast<unsigned char>(line[end])) &&
                       line[end] != '}') {
                    ++end;
                }
                return line.substr(start, end - start);
            }
        }
    }
    return {};
}

bool AdbDriver::start_app(const std::string& host, int port, const std::string& package_name) const {
    const std::string resolved = trim_copy(
        shell(host, port, "cmd package resolve-activity --brief " + package_name, 8000));
    std::string component;
    {
        std::istringstream iss(resolved);
        std::string line;
        while (std::getline(iss, line)) {
            line = trim_copy(line);
            if (line.find('/') != std::string::npos) {
                component = line;
            }
        }
    }

    int code = -1;
    if (!component.empty()) {
        exec_adb_text(adb_path_,
                      {"-s", target(host, port), "shell", "am", "start", "-n", component},
                      10000,
                      &code);
        if (code == 0) {
            return true;
        }
    }

    exec_adb_text(adb_path_,
                  {"-s", target(host, port), "shell", "monkey", "-p", package_name,
                   "-c", "android.intent.category.LAUNCHER", "1"},
                  10000,
                  &code);
    return code == 0;
}

bool AdbDriver::force_stop_app(const std::string& host, int port, const std::string& package_name) const {
    int code = -1;
    exec_adb_text(adb_path_,
                  {"-s", target(host, port), "shell", "am", "force-stop", package_name},
                  8000,
                  &code);
    if (code != 0 && !is_device_online(host, port) && connect(host, port)) {
        exec_adb_text(adb_path_,
                      {"-s", target(host, port), "shell", "am", "force-stop", package_name},
                      8000,
                      &code);
    }
    return code == 0;
}

bool AdbDriver::restart_app(const std::string& host, int port,
                            const std::string& package_name, int wait_ms) const {
    force_stop_app(host, port, package_name);
    if (wait_ms > 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(wait_ms));
    }
    return start_app(host, port, package_name);
}

std::string AdbDriver::shell(const std::string& host, int port,
                             const std::string& cmd, int timeout_ms) const {
    int code = -1;
    std::string out = exec_adb_text(adb_path_, {"-s", target(host, port), "shell", cmd}, timeout_ms, &code);
    if (code != 0 && !is_device_online(host, port) && connect(host, port)) {
        out = exec_adb_text(adb_path_, {"-s", target(host, port), "shell", cmd}, timeout_ms, &code);
    }
    return out;
}

} // namespace coca
