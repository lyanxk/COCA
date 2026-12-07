#pragma once

#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include <opencv2/core.hpp>

#include "vision/matcher.hpp"

namespace coca {

struct OcrLine {
    std::string text;
    float confidence = 0.0f;
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
};

struct OcrResult {
    std::string full_text;
    std::vector<OcrLine> lines;
    double elapsed_ms = 0.0;
};

class OcrEngine {
public:
    OcrEngine();
    ~OcrEngine();

    OcrEngine(const OcrEngine&) = delete;
    OcrEngine& operator=(const OcrEngine&) = delete;

    // Loads ch_PP-OCRv4_det_infer.onnx, ch_PP-OCRv4_rec_infer.onnx, and ppocr_keys_v1.txt
    bool init(const std::string& models_dir = "assets/models", int intra_op_threads = 2);
    bool is_ready() const;
    std::string last_error() const;

    // Full detection + recognition (optionally restricted to ROI, coordinates returned in frame space)
    OcrResult recognize(const cv::Mat& frame_bgr, const RectI& roi = {}) const;

    // Direct single-line recognition on an already-cropped text box
    OcrResult recognize_line(const cv::Mat& crop_bgr) const;

    // Convenience helpers for game UI
    std::optional<int64_t> recognize_number(const cv::Mat& frame_bgr, const RectI& roi = {}) const;
    std::optional<OcrLine> find_text(const cv::Mat& frame_bgr,
                                     const std::string& keyword_utf8,
                                     const RectI& roi = {},
                                     float min_conf = 0.50f) const;

    static std::optional<int64_t> parse_integer(const std::string& text);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace coca
