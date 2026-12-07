#include "vision/ocr_engine.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <numeric>
#include <string>
#include <vector>

#include <onnxruntime_cxx_api.h>
#include <opencv2/imgproc.hpp>

namespace fs = std::filesystem;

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

fs::path utf8_path(const std::string& s) {
    return fs::path(reinterpret_cast<const char8_t*>(s.c_str()));
}

std::string to_lower_ascii_preserving_utf8(std::string s) {
    for (char& ch : s) {
        const unsigned char uc = static_cast<unsigned char>(ch);
        if (uc < 0x80) {
            ch = static_cast<char>(std::tolower(uc));
        }
    }
    return s;
}

struct TextBox {
    cv::Rect rect;
    cv::RotatedRect rrect;
    float score = 0.0f;
};

cv::Mat extract_rotated_or_axis_crop(const cv::Mat& img, const TextBox& box) {
    // For near-horizontal boxes, clean axis-aligned crop avoids unnecessary resampling blur.
    float angle = box.rrect.angle;
    while (angle > 45.0f) angle -= 90.0f;
    while (angle < -45.0f) angle += 90.0f;

    if (std::abs(angle) <= 8.0f) {
        cv::Rect r = box.rect & cv::Rect(0, 0, img.cols, img.rows);
        if (r.width <= 0 || r.height <= 0) {
            return {};
        }
        return img(r);
    }

    // Perspective-warp tilted text boxes to upright horizontal strip
    cv::Point2f pts[4];
    box.rrect.points(pts);

    // Order points: top-left, top-right, bottom-right, bottom-left
    std::array<cv::Point2f, 4> ordered;
    std::vector<cv::Point2f> vec(pts, pts + 4);
    std::sort(vec.begin(), vec.end(), [](const cv::Point2f& a, const cv::Point2f& b) {
        return a.x < b.x;
    });
    cv::Point2f tl, bl, tr, br;
    if (vec[0].y < vec[1].y) {
        tl = vec[0];
        bl = vec[1];
    } else {
        tl = vec[1];
        bl = vec[0];
    }
    if (vec[2].y < vec[3].y) {
        tr = vec[2];
        br = vec[3];
    } else {
        tr = vec[3];
        br = vec[2];
    }
    ordered = {tl, tr, br, bl};

    const int dst_w = std::max(8, static_cast<int>(std::round(cv::norm(tr - tl))));
    const int dst_h = std::max(8, static_cast<int>(std::round(cv::norm(bl - tl))));
    std::array<cv::Point2f, 4> dst_pts = {
        cv::Point2f(0.0f, 0.0f),
        cv::Point2f(static_cast<float>(dst_w), 0.0f),
        cv::Point2f(static_cast<float>(dst_w), static_cast<float>(dst_h)),
        cv::Point2f(0.0f, static_cast<float>(dst_h))
    };

    cv::Mat M = cv::getPerspectiveTransform(ordered.data(), dst_pts.data());
    cv::Mat warped;
    cv::warpPerspective(img, warped, M, cv::Size(dst_w, dst_h),
                        cv::INTER_CUBIC, cv::BORDER_REPLICATE);
    return warped;
}

void sort_boxes_reading_order(std::vector<TextBox>& boxes) {
    if (boxes.size() <= 1) {
        return;
    }
    std::sort(boxes.begin(), boxes.end(), [](const TextBox& a, const TextBox& b) {
        const int cy_a = a.rect.y + a.rect.height / 2;
        const int cy_b = b.rect.y + b.rect.height / 2;
        if (cy_a != cy_b) {
            return cy_a < cy_b;
        }
        return a.rect.x < b.rect.x;
    });

    // Group into visual rows and sort each row left-to-right (strictly transitive).
    std::vector<TextBox> sorted;
    sorted.reserve(boxes.size());
    size_t row_start = 0;
    while (row_start < boxes.size()) {
        int row_cy = boxes[row_start].rect.y + boxes[row_start].rect.height / 2;
        int row_tol = std::max(8, boxes[row_start].rect.height / 2);
        size_t row_end = row_start + 1;
        while (row_end < boxes.size()) {
            const int cy = boxes[row_end].rect.y + boxes[row_end].rect.height / 2;
            if (std::abs(cy - row_cy) <= row_tol) {
                ++row_end;
            } else {
                break;
            }
        }
        std::sort(boxes.begin() + static_cast<ptrdiff_t>(row_start),
                  boxes.begin() + static_cast<ptrdiff_t>(row_end),
                  [](const TextBox& a, const TextBox& b) {
                      return a.rect.x < b.rect.x;
                  });
        for (size_t i = row_start; i < row_end; ++i) {
            sorted.push_back(boxes[i]);
        }
        row_start = row_end;
    }
    boxes = std::move(sorted);
}

} // namespace

struct OcrEngine::Impl {
    // Keep env before sessions so sessions are destroyed first.
    Ort::Env env{ORT_LOGGING_LEVEL_WARNING, "coca_ocr"};
    std::unique_ptr<Ort::Session> det_session;
    std::unique_ptr<Ort::Session> rec_session;
    std::string det_input_name;
    std::string det_output_name;
    std::string rec_input_name;
    std::string rec_output_name;
    std::vector<std::string> keys;
    mutable std::mutex mutex;
    bool ready = false;
    std::string last_error;

    std::vector<TextBox> run_det_unlocked(const cv::Mat& img_bgr) const {
        std::vector<TextBox> boxes;
        if (!det_session || img_bgr.empty()) {
            return boxes;
        }

        const int orig_w = img_bgr.cols;
        const int orig_h = img_bgr.rows;
        const int max_side = std::max(orig_w, orig_h);
        const float ratio = (max_side > 960) ? (960.0f / static_cast<float>(max_side)) : 1.0f;

        auto round32 = [](float v) -> int {
            int r = static_cast<int>(std::lround(v / 32.0f)) * 32;
            return std::max(32, r);
        };
        const int resize_w = round32(static_cast<float>(orig_w) * ratio);
        const int resize_h = round32(static_cast<float>(orig_h) * ratio);
        const float ratio_w = static_cast<float>(resize_w) / static_cast<float>(orig_w);
        const float ratio_h = static_cast<float>(resize_h) / static_cast<float>(orig_h);

        cv::Mat resized;
        cv::resize(img_bgr, resized, cv::Size(resize_w, resize_h), 0, 0, cv::INTER_LINEAR);
        cv::Mat rgb;
        cv::cvtColor(resized, rgb, cv::COLOR_BGR2RGB);

        constexpr float kMean[3] = {0.485f, 0.456f, 0.406f};
        constexpr float kStd[3] = {0.229f, 0.224f, 0.225f};
        const size_t plane_size = static_cast<size_t>(resize_h) * static_cast<size_t>(resize_w);
        std::vector<float> input_tensor(3 * plane_size);
        for (int y = 0; y < resize_h; ++y) {
            const uint8_t* row = rgb.ptr<uint8_t>(y);
            const size_t row_off = static_cast<size_t>(y) * static_cast<size_t>(resize_w);
            for (int x = 0; x < resize_w; ++x) {
                const uint8_t* px = row + x * 3;
                const size_t idx = row_off + static_cast<size_t>(x);
                input_tensor[0 * plane_size + idx] = (static_cast<float>(px[0]) / 255.0f - kMean[0]) / kStd[0];
                input_tensor[1 * plane_size + idx] = (static_cast<float>(px[1]) / 255.0f - kMean[1]) / kStd[1];
                input_tensor[2 * plane_size + idx] = (static_cast<float>(px[2]) / 255.0f - kMean[2]) / kStd[2];
            }
        }

        const std::array<int64_t, 4> input_shape{1, 3, resize_h, resize_w};
        Ort::MemoryInfo mem_info = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
        Ort::Value in_val = Ort::Value::CreateTensor<float>(
            mem_info, input_tensor.data(), input_tensor.size(), input_shape.data(), input_shape.size());

        const char* in_names[] = {det_input_name.c_str()};
        const char* out_names[] = {det_output_name.c_str()};
        auto outputs = det_session->Run(
            Ort::RunOptions{nullptr}, in_names, &in_val, 1, out_names, 1);

        if (outputs.empty() || !outputs[0].IsTensor()) {
            return boxes;
        }
        const auto type_info = outputs[0].GetTensorTypeAndShapeInfo();
        const auto shape = type_info.GetShape();
        if (shape.size() != 4 || shape[2] <= 0 || shape[3] <= 0) {
            return boxes;
        }
        const int map_h = static_cast<int>(shape[2]);
        const int map_w = static_cast<int>(shape[3]);
        const float* prob_ptr = outputs[0].GetTensorData<float>();

        cv::Mat prob_map(map_h, map_w, CV_32FC1, const_cast<float*>(prob_ptr));
        cv::Mat binary_mask;
        cv::threshold(prob_map, binary_mask, 0.30, 255.0, cv::THRESH_BINARY);
        binary_mask.convertTo(binary_mask, CV_8UC1);

        std::vector<std::vector<cv::Point>> contours;
        cv::findContours(binary_mask, contours, cv::RETR_LIST, cv::CHAIN_APPROX_SIMPLE);

        constexpr float kBoxThresh = 0.45f;
        constexpr float kUnclipRatio = 1.50f;

        for (const auto& contour : contours) {
            if (contour.size() < 3) {
                continue;
            }
            const cv::RotatedRect rr = cv::minAreaRect(contour);
            const float min_side = std::min(rr.size.width, rr.size.height);
            if (min_side < 3.0f) {
                continue;
            }

            cv::Rect b = rr.boundingRect() & cv::Rect(0, 0, map_w, map_h);
            if (b.width <= 0 || b.height <= 0) {
                continue;
            }

            // Mean probability inside contour mask
            cv::Mat mask_roi = cv::Mat::zeros(b.height, b.width, CV_8UC1);
            std::vector<cv::Point> shifted;
            shifted.reserve(contour.size());
            for (const auto& pt : contour) {
                shifted.emplace_back(pt.x - b.x, pt.y - b.y);
            }
            std::vector<std::vector<cv::Point>> poly{shifted};
            cv::fillPoly(mask_roi, poly, cv::Scalar(1));
            const float box_score = static_cast<float>(cv::mean(prob_map(b), mask_roi)[0]);
            if (box_score < kBoxThresh) {
                continue;
            }

            // Unclip rotated rectangle in probability map space
            const float area = rr.size.width * rr.size.height;
            const float perimeter = 2.0f * (rr.size.width + rr.size.height);
            const float unclip_dist = (perimeter > 1e-3f) ? (area * kUnclipRatio / perimeter) : 0.0f;

            cv::RotatedRect unclipped = rr;
            unclipped.size.width += 2.0f * unclip_dist;
            unclipped.size.height += 2.0f * unclip_dist;

            // Map back to original image coordinates
            cv::RotatedRect orig_rr = unclipped;
            orig_rr.center.x /= ratio_w;
            orig_rr.center.y /= ratio_h;
            // Scale width/height accounting for angle
            const float rad = orig_rr.angle * 3.14159265f / 180.0f;
            const float c = std::abs(std::cos(rad));
            const float s = std::abs(std::sin(rad));
            const float scale_w = std::sqrt((c / ratio_w) * (c / ratio_w) + (s / ratio_h) * (s / ratio_h));
            const float scale_h = std::sqrt((s / ratio_w) * (s / ratio_w) + (c / ratio_h) * (c / ratio_h));
            orig_rr.size.width *= scale_w;
            orig_rr.size.height *= scale_h;

            cv::Rect orig_rect = orig_rr.boundingRect() & cv::Rect(0, 0, orig_w, orig_h);
            if (orig_rect.width < 4 || orig_rect.height < 4) {
                continue;
            }

            boxes.push_back(TextBox{orig_rect, orig_rr, box_score});
        }

        sort_boxes_reading_order(boxes);
        return boxes;
    }

    bool run_rec_unlocked(const cv::Mat& crop_bgr, std::string& out_text, float& out_conf) const {
        out_text.clear();
        out_conf = 0.0f;
        if (!rec_session || crop_bgr.empty() || crop_bgr.rows <= 0 || crop_bgr.cols <= 0) {
            return false;
        }

        constexpr int kTargetH = 48;
        int target_w = static_cast<int>(std::ceil(
            static_cast<double>(crop_bgr.cols) * static_cast<double>(kTargetH) /
            static_cast<double>(crop_bgr.rows)));
        target_w = std::clamp(target_w, 16, 1280);

        cv::Mat resized;
        cv::resize(crop_bgr, resized, cv::Size(target_w, kTargetH), 0, 0, cv::INTER_LINEAR);

        // PP-OCRv4 rec input: BGR normalized symmetrically (pixel / 255.0 - 0.5) / 0.5
        const size_t plane_size = static_cast<size_t>(kTargetH) * static_cast<size_t>(target_w);
        std::vector<float> input_tensor(3 * plane_size);
        for (int y = 0; y < kTargetH; ++y) {
            const uint8_t* row = resized.ptr<uint8_t>(y);
            const size_t row_off = static_cast<size_t>(y) * static_cast<size_t>(target_w);
            for (int x = 0; x < target_w; ++x) {
                const uint8_t* px = row + x * 3;
                const size_t idx = row_off + static_cast<size_t>(x);
                input_tensor[0 * plane_size + idx] = static_cast<float>(px[0]) / 127.5f - 1.0f;
                input_tensor[1 * plane_size + idx] = static_cast<float>(px[1]) / 127.5f - 1.0f;
                input_tensor[2 * plane_size + idx] = static_cast<float>(px[2]) / 127.5f - 1.0f;
            }
        }

        const std::array<int64_t, 4> input_shape{1, 3, kTargetH, target_w};
        Ort::MemoryInfo mem_info = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
        Ort::Value in_val = Ort::Value::CreateTensor<float>(
            mem_info, input_tensor.data(), input_tensor.size(), input_shape.data(), input_shape.size());

        const char* in_names[] = {rec_input_name.c_str()};
        const char* out_names[] = {rec_output_name.c_str()};
        auto outputs = rec_session->Run(
            Ort::RunOptions{nullptr}, in_names, &in_val, 1, out_names, 1);

        if (outputs.empty() || !outputs[0].IsTensor()) {
            return false;
        }
        const auto type_info = outputs[0].GetTensorTypeAndShapeInfo();
        const auto shape = type_info.GetShape();
        if (shape.size() != 3 || shape[1] <= 0 || shape[2] <= 0) {
            return false;
        }

        const int steps = static_cast<int>(shape[1]);
        const int num_classes = static_cast<int>(shape[2]);
        const float* data = outputs[0].GetTensorData<float>();

        // Detect whether output is already probabilities [0,1] or raw logits
        bool needs_softmax = false;
        for (int c = 0; c < num_classes; ++c) {
            const float v = data[c];
            if (v < -1e-3f || v > 1.001f) {
                needs_softmax = true;
                break;
            }
        }

        int prev_idx = 0;
        double conf_sum = 0.0;
        int conf_count = 0;

        for (int t = 0; t < steps; ++t) {
            const float* row = data + static_cast<size_t>(t) * static_cast<size_t>(num_classes);
            int best_idx = 0;
            float best_val = row[0];
            for (int c = 1; c < num_classes; ++c) {
                if (row[c] > best_val) {
                    best_val = row[c];
                    best_idx = c;
                }
            }

            float prob = best_val;
            if (needs_softmax) {
                double sum_exp = 0.0;
                for (int c = 0; c < num_classes; ++c) {
                    sum_exp += std::exp(static_cast<double>(row[c] - best_val));
                }
                prob = sum_exp > 0.0 ? static_cast<float>(1.0 / sum_exp) : 0.0f;
            }

            if (best_idx != 0 && best_idx != prev_idx) {
                const size_t key_idx = static_cast<size_t>(best_idx - 1);
                if (key_idx < keys.size()) {
                    out_text.append(keys[key_idx]);
                    conf_sum += static_cast<double>(prob);
                    ++conf_count;
                } else if (static_cast<size_t>(best_idx) == keys.size() + 1) {
                    out_text.push_back(' ');
                    conf_sum += static_cast<double>(prob);
                    ++conf_count;
                }
            }
            prev_idx = best_idx;
        }

        out_conf = (conf_count > 0) ? static_cast<float>(conf_sum / conf_count) : 0.0f;
        return !out_text.empty();
    }
};

OcrEngine::OcrEngine()
    : impl_(std::make_unique<Impl>()) {}

OcrEngine::~OcrEngine() = default;

bool OcrEngine::init(const std::string& models_dir, int intra_op_threads) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->ready = false;
    impl_->last_error.clear();
    impl_->det_session.reset();
    impl_->rec_session.reset();
    impl_->keys.clear();

    const fs::path base = utf8_path(models_dir);
    const fs::path det_path = base / L"ch_PP-OCRv4_det_infer.onnx";
    const fs::path rec_path = base / L"ch_PP-OCRv4_rec_infer.onnx";
    const fs::path keys_path = base / L"ppocr_keys_v1.txt";

    std::error_code ec;
    if (!fs::exists(det_path, ec)) {
        impl_->last_error = "Missing det model: " + models_dir + "/ch_PP-OCRv4_det_infer.onnx";
        return false;
    }
    if (!fs::exists(rec_path, ec)) {
        impl_->last_error = "Missing rec model: " + models_dir + "/ch_PP-OCRv4_rec_infer.onnx";
        return false;
    }
    if (!fs::exists(keys_path, ec)) {
        impl_->last_error = "Missing keys file: " + models_dir + "/ppocr_keys_v1.txt";
        return false;
    }

    {
        std::ifstream ifs(keys_path, std::ios::binary);
        if (!ifs) {
            impl_->last_error = "Failed to open ppocr_keys_v1.txt";
            return false;
        }
        std::string line;
        while (std::getline(ifs, line)) {
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            // Strip UTF-8 BOM on first line if present
            if (impl_->keys.empty() && line.size() >= 3 &&
                static_cast<unsigned char>(line[0]) == 0xEF &&
                static_cast<unsigned char>(line[1]) == 0xBB &&
                static_cast<unsigned char>(line[2]) == 0xBF) {
                line.erase(0, 3);
            }
            impl_->keys.push_back(std::move(line));
        }
    }

    if (impl_->keys.empty()) {
        impl_->last_error = "ppocr_keys_v1.txt is empty";
        return false;
    }

    try {
        Ort::SessionOptions opts;
        opts.SetIntraOpNumThreads(std::max(1, intra_op_threads));
        opts.SetInterOpNumThreads(1);
        opts.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
        opts.DisableCpuMemArena();
        opts.DisableMemPattern();

        const std::wstring wdet = det_path.wstring();
        const std::wstring wrec = rec_path.wstring();
        impl_->det_session = std::make_unique<Ort::Session>(impl_->env, wdet.c_str(), opts);
        impl_->rec_session = std::make_unique<Ort::Session>(impl_->env, wrec.c_str(), opts);

        Ort::AllocatorWithDefaultOptions allocator;
        impl_->det_input_name = impl_->det_session->GetInputNameAllocated(0, allocator).get();
        impl_->det_output_name = impl_->det_session->GetOutputNameAllocated(0, allocator).get();
        impl_->rec_input_name = impl_->rec_session->GetInputNameAllocated(0, allocator).get();
        impl_->rec_output_name = impl_->rec_session->GetOutputNameAllocated(0, allocator).get();

        impl_->ready = true;
        return true;
    } catch (const std::exception& ex) {
        impl_->last_error = ex.what();
        impl_->det_session.reset();
        impl_->rec_session.reset();
        impl_->ready = false;
        return false;
    }
}

bool OcrEngine::is_ready() const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->ready;
}

std::string OcrEngine::last_error() const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->last_error;
}

OcrResult OcrEngine::recognize(const cv::Mat& frame_bgr, const RectI& roi) const {
    OcrResult res;
    if (frame_bgr.empty()) {
        return res;
    }

    int offset_x = 0;
    int offset_y = 0;
    cv::Mat crop = frame_bgr;
    if (roi.valid()) {
        const int x1 = std::clamp(roi.x, 0, frame_bgr.cols);
        const int y1 = std::clamp(roi.y, 0, frame_bgr.rows);
        const int x2 = std::clamp(roi.x + roi.w, 0, frame_bgr.cols);
        const int y2 = std::clamp(roi.y + roi.h, 0, frame_bgr.rows);
        if (x2 <= x1 || y2 <= y1) {
            return res;
        }
        offset_x = x1;
        offset_y = y1;
        crop = frame_bgr(cv::Rect(x1, y1, x2 - x1, y2 - y1));
    }

    const auto t0 = std::chrono::steady_clock::now();
    std::lock_guard<std::mutex> lock(impl_->mutex);
    if (!impl_->ready) {
        return res;
    }

    try {
        const auto boxes = impl_->run_det_unlocked(crop);
        for (const auto& box : boxes) {
            cv::Mat line_img = extract_rotated_or_axis_crop(crop, box);
            if (line_img.empty()) {
                continue;
            }
            std::string text;
            float conf = 0.0f;
            if (impl_->run_rec_unlocked(line_img, text, conf) && !text.empty()) {
                OcrLine line;
                line.text = std::move(text);
                line.confidence = conf;
                line.x = offset_x + box.rect.x;
                line.y = offset_y + box.rect.y;
                line.w = box.rect.width;
                line.h = box.rect.height;
                if (!res.full_text.empty()) {
                    res.full_text.push_back('\n');
                }
                res.full_text.append(line.text);
                res.lines.push_back(std::move(line));
            }
        }
    } catch (const std::exception& ex) {
        impl_->last_error = ex.what();
    }

    const auto t1 = std::chrono::steady_clock::now();
    res.elapsed_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
    return res;
}

OcrResult OcrEngine::recognize_line(const cv::Mat& crop_bgr) const {
    OcrResult res;
    if (crop_bgr.empty()) {
        return res;
    }

    const auto t0 = std::chrono::steady_clock::now();
    std::lock_guard<std::mutex> lock(impl_->mutex);
    if (!impl_->ready) {
        return res;
    }

    try {
        std::string text;
        float conf = 0.0f;
        if (impl_->run_rec_unlocked(crop_bgr, text, conf) && !text.empty()) {
            OcrLine line;
            line.text = text;
            line.confidence = conf;
            line.x = 0;
            line.y = 0;
            line.w = crop_bgr.cols;
            line.h = crop_bgr.rows;
            res.full_text = std::move(text);
            res.lines.push_back(std::move(line));
        }
    } catch (const std::exception& ex) {
        impl_->last_error = ex.what();
    }

    const auto t1 = std::chrono::steady_clock::now();
    res.elapsed_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
    return res;
}

std::optional<int64_t> OcrEngine::recognize_number(const cv::Mat& frame_bgr, const RectI& roi) const {
    if (frame_bgr.empty()) {
        return std::nullopt;
    }

    const OcrResult det_res = recognize(frame_bgr, roi);
    for (const auto& line : det_res.lines) {
        if (auto n = parse_integer(line.text)) {
            return n;
        }
    }
    if (auto n = parse_integer(det_res.full_text)) {
        return n;
    }

    // Fallback: for tight single-line numeric ROIs, direct rec often catches what DBNet skips.
    if (roi.valid()) {
        const cv::Mat crop = Matcher::crop_roi(frame_bgr, roi);
        if (!crop.empty()) {
            const OcrResult line_res = recognize_line(crop);
            if (auto n = parse_integer(line_res.full_text)) {
                return n;
            }
        }
    }
    return std::nullopt;
}

std::optional<OcrLine> OcrEngine::find_text(const cv::Mat& frame_bgr,
                                            const std::string& keyword_utf8,
                                            const RectI& roi,
                                            float min_conf) const {
    if (frame_bgr.empty() || keyword_utf8.empty()) {
        return std::nullopt;
    }

    const OcrResult res = recognize(frame_bgr, roi);
    const std::string needle = to_lower_ascii_preserving_utf8(keyword_utf8);

    std::optional<OcrLine> best;
    for (const auto& line : res.lines) {
        if (line.confidence < min_conf) {
            continue;
        }
        const std::string hay = to_lower_ascii_preserving_utf8(line.text);
        if (hay.find(needle) != std::string::npos) {
            if (!best.has_value() || line.confidence > best->confidence) {
                best = line;
            }
        }
    }
    return best;
}

std::optional<int64_t> OcrEngine::parse_integer(const std::string& text) {
    if (text.empty()) {
        return std::nullopt;
    }

    // Extract the first numeric group, normalizing thousands separators (',' '.' ' ')
    // and common digit OCR confusions ('O'/'o' -> '0') when attached to digits.
    std::string digits;
    bool in_number = false;
    bool has_real_digit = false;

    for (size_t i = 0; i < text.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        if (std::isdigit(c)) {
            in_number = true;
            has_real_digit = true;
            digits.push_back(static_cast<char>(c));
        } else if ((c == 'O' || c == 'o') && in_number) {
            digits.push_back('0');
        } else if ((c == ',' || c == '.' || c == ' ' || c == '\t' || c == '_') && in_number) {
            // Look ahead: keep inside number only if followed by a digit or 'O'/'o'
            size_t j = i + 1;
            while (j < text.size() && (text[j] == ',' || text[j] == '.' || text[j] == ' ')) {
                ++j;
            }
            if (j < text.size() &&
                (std::isdigit(static_cast<unsigned char>(text[j])) ||
                 text[j] == 'O' || text[j] == 'o')) {
                continue;
            }
            break;
        } else if (in_number) {
            break;
        } else if (c == 'O' || c == 'o') {
            // Check if immediately followed by digits or separator + digits
            size_t j = i + 1;
            while (j < text.size() && (text[j] == ',' || text[j] == '.' || text[j] == ' ' ||
                                       text[j] == 'O' || text[j] == 'o')) {
                ++j;
            }
            if (j < text.size() && std::isdigit(static_cast<unsigned char>(text[j]))) {
                in_number = true;
                digits.push_back('0');
            }
        }
    }

    if (!has_real_digit || digits.empty()) {
        return std::nullopt;
    }

    try {
        return static_cast<int64_t>(std::stoll(digits));
    } catch (...) {
        return std::nullopt;
    }
}

} // namespace coca
