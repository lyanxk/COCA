#include "vision/matcher.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <vector>

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

namespace fs = std::filesystem;

namespace coca {

namespace {

std::string to_lower_ascii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

fs::path utf8_path(const std::string& s) {
    return fs::path(reinterpret_cast<const char8_t*>(s.c_str()));
}

std::string path_to_utf8(const fs::path& p) {
    const auto u8 = p.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

bool is_image_ext(const std::string& ext_lower) {
    return ext_lower == ".png" || ext_lower == ".jpg" ||
           ext_lower == ".jpeg" || ext_lower == ".bmp";
}

cv::Mat read_image_utf8(const fs::path& p) {
    std::ifstream ifs(p, std::ios::binary | std::ios::ate);
    if (!ifs) {
        return {};
    }
    const std::streamsize sz = ifs.tellg();
    if (sz <= 0) {
        return {};
    }
    ifs.seekg(0, std::ios::beg);
    std::vector<uint8_t> buf(static_cast<size_t>(sz));
    if (!ifs.read(reinterpret_cast<char*>(buf.data()), sz)) {
        return {};
    }
    return cv::imdecode(buf, cv::IMREAD_COLOR);
}

double compute_iou(const MatchResult& a, const MatchResult& b) {
    const int x1 = std::max(a.x, b.x);
    const int y1 = std::max(a.y, b.y);
    const int x2 = std::min(a.x + a.w, b.x + b.w);
    const int y2 = std::min(a.y + a.h, b.y + b.h);
    const int inter_w = std::max(0, x2 - x1);
    const int inter_h = std::max(0, y2 - y1);
    const double inter = static_cast<double>(inter_w) * static_cast<double>(inter_h);
    if (inter <= 0.0) {
        return 0.0;
    }
    const double area_a = static_cast<double>(a.w) * static_cast<double>(a.h);
    const double area_b = static_cast<double>(b.w) * static_cast<double>(b.h);
    const double uni = area_a + area_b - inter;
    return uni > 0.0 ? (inter / uni) : 0.0;
}

cv::Rect clamp_rect(const cv::Mat& frame, const RectI& roi) {
    if (frame.empty()) {
        return {};
    }
    if (!roi.valid()) {
        return cv::Rect(0, 0, frame.cols, frame.rows);
    }
    const int x1 = std::clamp(roi.x, 0, frame.cols);
    const int y1 = std::clamp(roi.y, 0, frame.rows);
    const int x2 = std::clamp(roi.x + roi.w, 0, frame.cols);
    const int y2 = std::clamp(roi.y + roi.h, 0, frame.rows);
    if (x2 <= x1 || y2 <= y1) {
        return {};
    }
    return cv::Rect(x1, y1, x2 - x1, y2 - y1);
}

} // namespace

Matcher::Matcher(std::string templates_dir)
    : templates_dir_(std::move(templates_dir)) {
    reload_templates();
}

void Matcher::set_templates_dir(std::string dir) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        templates_dir_ = std::move(dir);
    }
    reload_templates();
}

std::string Matcher::normalize_name(const std::string& name) {
    std::string out = name;
    std::replace(out.begin(), out.end(), '\\', '/');
    while (!out.empty() && out.front() == '/') {
        out.erase(out.begin());
    }
    const std::string lower = to_lower_ascii(out);
    for (const char* ext : {".png", ".jpg", ".jpeg", ".bmp"}) {
        const size_t ext_len = std::char_traits<char>::length(ext);
        if (lower.size() > ext_len &&
            lower.compare(lower.size() - ext_len, ext_len, ext) == 0) {
            out.erase(out.size() - ext_len);
            break;
        }
    }
    return out;
}

bool Matcher::reload_templates() {
    std::string dir_copy;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        dir_copy = templates_dir_;
    }

    std::map<std::string, cv::Mat> loaded;
    std::error_code ec;
    const fs::path root = utf8_path(dir_copy);
    if (!dir_copy.empty() && fs::exists(root, ec) && fs::is_directory(root, ec)) {
        for (fs::recursive_directory_iterator it(root, ec), end; it != end && !ec; it.increment(ec)) {
            if (!it->is_regular_file(ec)) {
                continue;
            }
            const std::string ext = to_lower_ascii(path_to_utf8(it->path().extension()));
            if (!is_image_ext(ext)) {
                continue;
            }
            const fs::path rel = fs::relative(it->path(), root, ec);
            if (ec) {
                continue;
            }
            const std::string key = normalize_name(path_to_utf8(rel));
            if (key.empty()) {
                continue;
            }
            cv::Mat img = read_image_utf8(it->path());
            if (!img.empty()) {
                loaded[key] = std::move(img);
            }
        }
    }

    std::lock_guard<std::mutex> lock(mutex_);
    templates_ = std::move(loaded);
    return true;
}

bool Matcher::has_template(const std::string& name) const {
    const std::string key = normalize_name(name);
    std::lock_guard<std::mutex> lock(mutex_);
    return templates_.find(key) != templates_.end();
}

std::optional<cv::Mat> Matcher::get_template(const std::string& name) const {
    const std::string key = normalize_name(name);
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = templates_.find(key);
    if (it == templates_.end()) {
        return std::nullopt;
    }
    return it->second.clone();
}

std::vector<TemplateInfo> Matcher::list_templates() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<TemplateInfo> list;
    list.reserve(templates_.size());
    for (const auto& [name, mat] : templates_) {
        list.push_back(TemplateInfo{name, mat.cols, mat.rows});
    }
    return list;
}

bool Matcher::save_template_crop(const std::string& name, const cv::Mat& frame_bgr, const RectI& roi) {
    if (frame_bgr.empty() || !roi.valid()) {
        return false;
    }
    const std::string key = normalize_name(name);
    if (key.empty()) {
        return false;
    }
    cv::Mat crop = crop_roi(frame_bgr, roi).clone();
    if (crop.empty()) {
        return false;
    }

    std::vector<unsigned char> png_bytes;
    if (!encode_png(crop, png_bytes)) {
        return false;
    }

    std::string dir_copy;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        dir_copy = templates_dir_;
    }

    const fs::path out_path = utf8_path(dir_copy) / utf8_path(key + ".png");
    std::error_code ec;
    fs::create_directories(out_path.parent_path(), ec);
    if (ec) {
        return false;
    }
    {
        std::ofstream ofs(out_path, std::ios::binary | std::ios::trunc);
        if (!ofs) {
            return false;
        }
        ofs.write(reinterpret_cast<const char*>(png_bytes.data()),
                  static_cast<std::streamsize>(png_bytes.size()));
        if (!ofs) {
            return false;
        }
    }

    std::lock_guard<std::mutex> lock(mutex_);
    templates_[key] = std::move(crop);
    return true;
}

bool Matcher::delete_template(const std::string& name) {
    const std::string key = normalize_name(name);
    if (key.empty()) {
        return false;
    }
    std::string dir_copy;
    bool removed_from_cache = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        dir_copy = templates_dir_;
        removed_from_cache = templates_.erase(key) > 0;
    }

    bool removed_from_disk = false;
    const fs::path root = utf8_path(dir_copy);
    std::error_code ec;
    for (const char* ext : {".png", ".jpg", ".jpeg", ".bmp"}) {
        const fs::path p = root / utf8_path(key + ext);
        if (fs::exists(p, ec)) {
            if (fs::remove(p, ec)) {
                removed_from_disk = true;
            }
        }
    }
    return removed_from_cache || removed_from_disk;
}

MatchResult Matcher::find_template(const cv::Mat& frame_bgr,
                                   const std::string& template_name,
                                   double threshold,
                                   const RectI& roi) const {
    auto tmpl = get_template(template_name);
    if (!tmpl.has_value()) {
        return {};
    }
    return match_mat(frame_bgr, *tmpl, threshold, roi);
}

std::vector<MatchResult> Matcher::find_all_templates(const cv::Mat& frame_bgr,
                                                       const std::string& template_name,
                                                       double threshold,
                                                       const RectI& roi,
                                                       int max_results,
                                                       double min_nms_iou) const {
    std::vector<MatchResult> final_results;
    if (frame_bgr.empty() || max_results <= 0) {
        return final_results;
    }
    auto tmpl_opt = get_template(template_name);
    if (!tmpl_opt.has_value() || tmpl_opt->empty()) {
        return final_results;
    }
    const cv::Mat& templ = *tmpl_opt;
    const cv::Rect rect = clamp_rect(frame_bgr, roi);
    if (rect.width < templ.cols || rect.height < templ.rows) {
        return final_results;
    }

    const cv::Mat search_area = frame_bgr(rect);
    if (search_area.type() != templ.type()) {
        return final_results;
    }

    cv::Mat result;
    cv::matchTemplate(search_area, templ, result, cv::TM_CCOEFF_NORMED);
    if (result.empty()) {
        return final_results;
    }

    std::vector<MatchResult> candidates;
    for (int r = 0; r < result.rows; ++r) {
        const float* row_ptr = result.ptr<float>(r);
        for (int c = 0; c < result.cols; ++c) {
            const double val = static_cast<double>(row_ptr[c]);
            if (std::isfinite(val) && val >= threshold) {
                MatchResult m;
                m.found = true;
                m.score = val;
                m.x = rect.x + c;
                m.y = rect.y + r;
                m.w = templ.cols;
                m.h = templ.rows;
                candidates.push_back(m);
            }
        }
    }

    std::sort(candidates.begin(), candidates.end(), [](const MatchResult& a, const MatchResult& b) {
        return a.score > b.score;
    });

    for (const auto& cand : candidates) {
        bool suppressed = false;
        for (const auto& kept : final_results) {
            if (compute_iou(cand, kept) > min_nms_iou) {
                suppressed = true;
                break;
            }
        }
        if (!suppressed) {
            final_results.push_back(cand);
            if (static_cast<int>(final_results.size()) >= max_results) {
                break;
            }
        }
    }

    return final_results;
}

MatchResult Matcher::match_mat(const cv::Mat& frame_bgr,
                               const cv::Mat& templ_bgr,
                               double threshold,
                               const RectI& roi) const {
    MatchResult out;
    if (frame_bgr.empty() || templ_bgr.empty()) {
        return out;
    }
    const cv::Rect rect = clamp_rect(frame_bgr, roi);
    if (rect.width < templ_bgr.cols || rect.height < templ_bgr.rows) {
        return out;
    }
    const cv::Mat search_area = frame_bgr(rect);
    if (search_area.type() != templ_bgr.type()) {
        return out;
    }

    cv::Mat result;
    cv::matchTemplate(search_area, templ_bgr, result, cv::TM_CCOEFF_NORMED);
    if (result.empty()) {
        return out;
    }

    double max_val = 0.0;
    cv::Point max_loc;
    cv::minMaxLoc(result, nullptr, &max_val, nullptr, &max_loc);
    if (!std::isfinite(max_val)) {
        max_val = 0.0;
    }

    out.score = max_val;
    out.x = rect.x + max_loc.x;
    out.y = rect.y + max_loc.y;
    out.w = templ_bgr.cols;
    out.h = templ_bgr.rows;
    out.found = (max_val >= threshold);
    return out;
}

MatchResult Matcher::find_template_variants(const cv::Mat& frame_bgr,
                                            const std::string& base_name,
                                            double threshold,
                                            const RectI& roi) const {
    MatchResult best;
    if (frame_bgr.empty() || base_name.empty()) {
        return best;
    }

    const std::string suffixes[] = {"", "_fb1", "_fb2", "_fb3", "2", "3"};
    for (const std::string& suffix : suffixes) {
        const std::string candidate = base_name + suffix;
        auto tmpl = get_template(candidate);
        if (!tmpl.has_value()) {
            continue;
        }
        const MatchResult res = match_mat(frame_bgr, *tmpl, threshold, roi);
        if (res.found) {
            return res;
        }
        if (res.score > best.score) {
            best = res;
        }
    }
    return best;
}

MatchResult Matcher::find_template_multiscale(const cv::Mat& frame_bgr,
                                              const std::string& template_name,
                                              double threshold,
                                              const RectI& roi,
                                              const std::vector<double>& scales) const {
    MatchResult best;
    if (frame_bgr.empty() || template_name.empty() || scales.empty()) {
        return best;
    }
    auto tmpl_opt = get_template(template_name);
    if (!tmpl_opt.has_value() || tmpl_opt->empty()) {
        return best;
    }
    const cv::Mat& templ = *tmpl_opt;
    const cv::Rect rect = clamp_rect(frame_bgr, roi);
    if (rect.empty()) {
        return best;
    }

    for (const double scale : scales) {
        if (!std::isfinite(scale) || scale <= 0.05) {
            continue;
        }
        MatchResult m;
        if (std::abs(scale - 1.0) < 1e-3) {
            m = match_mat(frame_bgr, templ, threshold, roi);
        } else {
            const int scaled_w = static_cast<int>(std::lround(static_cast<double>(templ.cols) * scale));
            const int scaled_h = static_cast<int>(std::lround(static_cast<double>(templ.rows) * scale));
            if (scaled_w < 4 || scaled_h < 4 || scaled_w > rect.width || scaled_h > rect.height) {
                continue;
            }
            cv::Mat scaled_templ;
            const int interp = (scale < 1.0) ? cv::INTER_AREA : cv::INTER_LINEAR;
            cv::resize(templ, scaled_templ, cv::Size(scaled_w, scaled_h), 0.0, 0.0, interp);
            m = match_mat(frame_bgr, scaled_templ, threshold, roi);
        }
        if (m.found) {
            return m;
        }
        if (m.score > best.score) {
            best = m;
        }
    }
    return best;
}

bool Matcher::match_multi_color(const cv::Mat& frame_bgr,
                                int anchor_x,
                                int anchor_y,
                                const std::vector<ColorPoint>& points,
                                double min_ratio) {
    if (frame_bgr.empty() || frame_bgr.channels() < 3 || points.empty()) {
        return false;
    }
    int hits = 0;
    for (const auto& pt : points) {
        const int x = anchor_x + pt.dx;
        const int y = anchor_y + pt.dy;
        if (x < 0 || x >= frame_bgr.cols || y < 0 || y >= frame_bgr.rows) {
            continue;
        }
        const cv::Vec3b bgr = frame_bgr.at<cv::Vec3b>(y, x);
        const int db = std::abs(static_cast<int>(bgr[0]) - static_cast<int>(pt.b));
        const int dg = std::abs(static_cast<int>(bgr[1]) - static_cast<int>(pt.g));
        const int dr = std::abs(static_cast<int>(bgr[2]) - static_cast<int>(pt.r));
        const int tol = static_cast<int>(pt.tol);
        if (db <= tol && dg <= tol && dr <= tol) {
            ++hits;
        }
    }
    const double ratio = static_cast<double>(hits) / static_cast<double>(points.size());
    const double clamped_min = std::clamp(min_ratio, 0.0, 1.0);
    return ratio >= clamped_min;
}

bool Matcher::match_multi_color_1280(const cv::Mat& frame_bgr,
                                     int ref_x,
                                     int ref_y,
                                     const std::vector<ColorPoint>& ref_points,
                                     double min_ratio) {
    if (frame_bgr.empty() || ref_points.empty()) {
        return false;
    }
    const double sx = static_cast<double>(frame_bgr.cols) / 1280.0;
    const double sy = static_cast<double>(frame_bgr.rows) / 720.0;
    const int ax = static_cast<int>(std::lround(static_cast<double>(ref_x) * sx));
    const int ay = static_cast<int>(std::lround(static_cast<double>(ref_y) * sy));
    std::vector<ColorPoint> scaled;
    scaled.reserve(ref_points.size());
    for (const auto& p : ref_points) {
        ColorPoint sp = p;
        sp.dx = static_cast<int>(std::lround(static_cast<double>(p.dx) * sx));
        sp.dy = static_cast<int>(std::lround(static_cast<double>(p.dy) * sy));
        scaled.push_back(sp);
    }
    return match_multi_color(frame_bgr, ax, ay, scaled, min_ratio);
}

cv::Mat Matcher::crop_roi(const cv::Mat& frame_bgr, const RectI& roi) {
    if (frame_bgr.empty()) {
        return {};
    }
    if (!roi.valid()) {
        return frame_bgr;
    }
    const cv::Rect rect = clamp_rect(frame_bgr, roi);
    if (rect.empty()) {
        return {};
    }
    return frame_bgr(rect);
}

double Matcher::color_ratio_hsv(const cv::Mat& frame_bgr,
                                const RectI& roi,
                                const cv::Scalar& lower_hsv,
                                const cv::Scalar& upper_hsv) {
    const cv::Mat crop = crop_roi(frame_bgr, roi);
    if (crop.empty()) {
        return 0.0;
    }
    cv::Mat hsv;
    cv::cvtColor(crop, hsv, cv::COLOR_BGR2HSV);
    cv::Mat mask;
    cv::inRange(hsv, lower_hsv, upper_hsv, mask);
    const double total = static_cast<double>(crop.rows) * static_cast<double>(crop.cols);
    if (total <= 0.0) {
        return 0.0;
    }
    return static_cast<double>(cv::countNonZero(mask)) / total;
}

double Matcher::mean_brightness(const cv::Mat& frame_bgr, const RectI& roi) {
    const cv::Mat crop = crop_roi(frame_bgr, roi);
    if (crop.empty()) {
        return 0.0;
    }
    cv::Mat gray;
    if (crop.channels() == 1) {
        gray = crop;
    } else {
        cv::cvtColor(crop, gray, cv::COLOR_BGR2GRAY);
    }
    return cv::mean(gray)[0];
}

bool Matcher::is_black_screen(const cv::Mat& frame_bgr, double max_brightness) {
    if (frame_bgr.empty()) {
        return true;
    }
    return mean_brightness(frame_bgr) <= max_brightness;
}

double Matcher::frame_diff_ratio(const cv::Mat& prev_bgr,
                                 const cv::Mat& curr_bgr,
                                 const RectI& roi,
                                 int diff_thresh) {
    if (prev_bgr.empty() || curr_bgr.empty() ||
        prev_bgr.size() != curr_bgr.size() || prev_bgr.type() != curr_bgr.type()) {
        return 1.0;
    }
    const cv::Mat prev_crop = crop_roi(prev_bgr, roi);
    const cv::Mat curr_crop = crop_roi(curr_bgr, roi);
    if (prev_crop.empty() || curr_crop.empty() || prev_crop.size() != curr_crop.size()) {
        return 1.0;
    }

    cv::Mat diff;
    cv::absdiff(prev_crop, curr_crop, diff);
    cv::Mat gray;
    if (diff.channels() == 1) {
        gray = diff;
    } else {
        cv::cvtColor(diff, gray, cv::COLOR_BGR2GRAY);
    }
    cv::Mat mask;
    cv::threshold(gray, mask, diff_thresh, 255, cv::THRESH_BINARY);
    const double total = static_cast<double>(mask.rows) * static_cast<double>(mask.cols);
    if (total <= 0.0) {
        return 0.0;
    }
    return static_cast<double>(cv::countNonZero(mask)) / total;
}

bool Matcher::encode_jpeg(const cv::Mat& frame_bgr,
                          std::vector<unsigned char>& out_bytes,
                          int quality,
                          int target_width) {
    out_bytes.clear();
    if (frame_bgr.empty()) {
        return false;
    }
    cv::Mat src = frame_bgr;
    if (target_width > 0 && frame_bgr.cols > target_width) {
        const int target_h = std::max(
            1, static_cast<int>(std::lround(static_cast<double>(frame_bgr.rows) *
                                            static_cast<double>(target_width) /
                                            static_cast<double>(frame_bgr.cols))));
        cv::resize(frame_bgr, src, cv::Size(target_width, target_h), 0, 0, cv::INTER_AREA);
    }
    const int q = std::clamp(quality, 1, 100);
    return cv::imencode(".jpg", src, out_bytes, {cv::IMWRITE_JPEG_QUALITY, q});
}

bool Matcher::encode_png(const cv::Mat& frame_bgr, std::vector<unsigned char>& out_bytes) {
    out_bytes.clear();
    if (frame_bgr.empty()) {
        return false;
    }
    return cv::imencode(".png", frame_bgr, out_bytes);
}

} // namespace coca
