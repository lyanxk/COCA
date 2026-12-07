#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#include <winsock2.h>
#include <windows.h>
#include <shellapi.h>

#include <atomic>
#include <chrono>
#include <csignal>
#include <filesystem>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

#include "core/config.hpp"
#include "core/scheduler.hpp"
#include "driver/adb_driver.hpp"
#include "driver/mumu_manager.hpp"
#include "vision/matcher.hpp"
#include "vision/ocr_engine.hpp"
#include "web/web_server.hpp"

namespace {

std::atomic<bool> g_shutdown_requested{false};

BOOL WINAPI console_ctrl_handler(DWORD ctrl_type) {
    switch (ctrl_type) {
        case CTRL_C_EVENT:
        case CTRL_BREAK_EVENT:
        case CTRL_CLOSE_EVENT:
        case CTRL_SHUTDOWN_EVENT:
            g_shutdown_requested.store(true);
            return TRUE;
        default:
            return FALSE;
    }
}

void signal_handler(int) {
    g_shutdown_requested.store(true);
}

void print_usage() {
    std::cout << "Usage: coca.exe [options]\n"
              << "  --host <ip>       HTTP bind host (default: 127.0.0.1)\n"
              << "  --port <port>     HTTP bind port (default: 18080)\n"
              << "  --data-dir <dir>  Data directory (default: data)\n"
              << "  --no-browser      Do not automatically open the Web UI in browser\n"
              << "  --help            Show this help message\n";
}

bool has_project_markers(const std::filesystem::path& dir) {
    std::error_code ec;
    return std::filesystem::exists(dir / "web" / "static" / "index.html", ec) ||
           std::filesystem::exists(dir / "assets" / "models", ec);
}

void resolve_and_set_project_root() {
    std::error_code ec;
    const auto cwd = std::filesystem::current_path(ec);
    if (!ec && has_project_markers(cwd)) {
        return;
    }

    std::wstring buf(MAX_PATH, L'\0');
    DWORD len = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
    while (len == buf.size() && buf.size() < 32768) {
        buf.resize(buf.size() * 2, L'\0');
        len = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
    }
    if (len == 0 || len >= buf.size()) {
        return;
    }
    buf.resize(len);

    std::filesystem::path probe = std::filesystem::path(buf).parent_path();
    for (int depth = 0; depth <= 4 && !probe.empty(); ++depth) {
        if (has_project_markers(probe)) {
            std::filesystem::current_path(probe, ec);
            if (!ec) {
                std::cout << "[COCA] Working directory set to " << probe.string() << std::endl;
            }
            return;
        }
        const auto parent = probe.parent_path();
        if (parent == probe) {
            break;
        }
        probe = parent;
    }
}

} // namespace

int main(int argc, char* argv[]) {
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
    SetConsoleCtrlHandler(console_ctrl_handler, TRUE);
    std::signal(SIGINT, signal_handler);
    std::signal(SIGTERM, signal_handler);

    std::string arg_host;
    int arg_port = 0;
    std::string arg_data_dir = "data";
    bool explicit_data_dir = false;
    bool no_browser = false;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--help" || arg == "-h") {
            print_usage();
            return 0;
        } else if (arg == "--no-browser") {
            no_browser = true;
        } else if (arg == "--host" && i + 1 < argc) {
            arg_host = argv[++i];
        } else if (arg == "--port" && i + 1 < argc) {
            try {
                arg_port = std::stoi(argv[++i]);
            } catch (...) {
                std::cerr << "[COCA] Invalid --port argument\n";
                return 1;
            }
        } else if (arg == "--data-dir" && i + 1 < argc) {
            arg_data_dir = argv[++i];
            explicit_data_dir = true;
        } else {
            std::cerr << "[COCA] Unknown option: " << arg << "\n";
            print_usage();
            return 1;
        }
    }

    if (explicit_data_dir) {
        std::error_code ec;
        const auto abs_data = std::filesystem::absolute(std::filesystem::path(arg_data_dir), ec);
        if (!ec) {
            arg_data_dir = abs_data.string();
        }
    }
    resolve_and_set_project_root();

    coca::ConfigManager config(arg_data_dir);
    config.load_all();

    coca::AppSettings settings = config.app_settings();
    if (!arg_host.empty()) {
        settings.server_host = arg_host;
    }
    if (arg_port > 0) {
        settings.server_port = arg_port;
    }

    coca::MuMuManager mumu(settings.mumu_manager_path);
    coca::AdbDriver adb(settings.adb_path);
    coca::Matcher matcher(settings.templates_dir);
    coca::OcrEngine ocr;

    if (!ocr.init(settings.models_dir, 2)) {
        std::cerr << "[COCA] Warning: OCR engine initialization incomplete: "
                  << ocr.last_error() << std::endl;
    } else {
        std::cout << "[COCA] OCR engine initialized from " << settings.models_dir << std::endl;
    }

    coca::Scheduler scheduler(config, mumu, adb, matcher, ocr);
    scheduler.init();

    coca::WebServer web_server(config, scheduler, mumu, matcher, ocr);
    if (!web_server.start(settings.server_host, settings.server_port)) {
        std::cerr << "[COCA] Failed to start WebServer on "
                  << settings.server_host << ":" << settings.server_port << std::endl;
        scheduler.stop_all();
        return 1;
    }

    const std::string browser_host =
        (settings.server_host == "0.0.0.0" || settings.server_host == "::")
            ? "127.0.0.1"
            : settings.server_host;
    const std::string url = "http://" + browser_host + ":" + std::to_string(settings.server_port);
    std::cout << "[COCA] Web console listening at " << url << std::endl;

    if (!no_browser) {
        ShellExecuteA(nullptr, "open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }

    scheduler.start_auto_bots();

    while (!g_shutdown_requested.load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }

    std::cout << "\n[COCA] Shutting down...\n";
    scheduler.stop_all();
    web_server.stop();
    std::cout << "[COCA] Exited cleanly.\n";
    return 0;
}
