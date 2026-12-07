#pragma once

#include <memory>
#include <string>

#include "core/config.hpp"
#include "core/scheduler.hpp"
#include "driver/mumu_manager.hpp"
#include "vision/matcher.hpp"
#include "vision/ocr_engine.hpp"

namespace coca {

class WebServer {
public:
    WebServer(ConfigManager& config,
              Scheduler& scheduler,
              MuMuManager& mumu,
              Matcher& matcher,
              OcrEngine& ocr);
    ~WebServer();

    WebServer(const WebServer&) = delete;
    WebServer& operator=(const WebServer&) = delete;

    bool start(const std::string& host, int port);
    void stop();
    bool is_running() const;

    std::string host() const;
    int port() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace coca
