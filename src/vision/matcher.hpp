#pragma once

#include <cstdint>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include <opencv2/core.hpp>

namespace coca {

struct ColorPoint {
    int dx = 0;
    int dy = 0;
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;
    uint8_t tol = 20;
};

struct RectI {
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;

    bool valid() const { return w > 0 && h > 0; }
};

struct MatchResult {
    bool found = false;
    double score = 0.0;
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;

    int center_x() const { return x + w / 2; }
    int center_y() const { return y + h / 2; }
};

struct TemplateInfo {
    std::string name;
    int width = 0;
    int height = 0;
};

class Matcher {
public:
    explicit Matcher(std::string templates_dir = "assets/templates");

    void set_templates_dir(std::string dir);
    const std::string& templates_dir() const { return templates_dir_; }

    bool reload_templates();
    bool has_template(const std::string& name) const;
    std::optional<cv::Mat> get_template(const std::string& name) const;
    std::vector<TemplateInfo> list_templates() const;

    // Saves cropped region from frame_bgr as PNG into templates_dir/<name>.png and caches it.
    bool save_template_crop(const std::string& name, const cv::Mat& frame_bgr, const RectI& roi);
    bool delete_template(const std::string& name);

    // Template matching (TM_CCOEFF_NORMED)
    MatchResult find_template(const cv::Mat& frame_bgr,
                              const std::string& template_name,
                              double threshold = 0.80,
                              const RectI& roi = {}) const;

    std::vector<MatchResult> find_all_templates(const cv::Mat& frame_bgr,
                                                const std::string& template_name,
                                                double threshold = 0.80,
                                                const RectI& roi = {},
                                                int max_results = 20,
                                                double min_nms_iou = 0.35) const;

    MatchResult match_mat(const cv::Mat& frame_bgr,
                          const cv::Mat& templ_bgr,
                          double threshold = 0.80,
                          const RectI& roi = {}) const;

    // Try base_name and fallback variants (_fb1, _fb2, 2, 3); if none meet threshold,
    // returns the highest-scoring candidate with found=false for diagnostics.
    MatchResult find_template_variants(const cv::Mat& frame_bgr,
                                       const std::string& base_name,
                                       double threshold = 0.80,
                                       const RectI& roi = {}) const;

    // Multi-scale template matching (preferring 1.0 first); returns highest-scoring
    // candidate with found=false when none meet threshold.
    MatchResult find_template_multiscale(const cv::Mat& frame_bgr,
                                         const std::string& template_name,
                                         double threshold = 0.80,
                                         const RectI& roi = {},
                                         const std::vector<double>& scales = {1.0, 0.96, 1.04}) const;

    // Multi-point color matching at anchor_x, anchor_y (and 1280x720 scaled variant)
    static bool match_multi_color(const cv::Mat& frame_bgr,
                                  int anchor_x,
                                  int anchor_y,
                                  const std::vector<ColorPoint>& points,
                                  double min_ratio = 1.0);
    static bool match_multi_color_1280(const cv::Mat& frame_bgr,
                                       int ref_x,
                                       int ref_y,
                                       const std::vector<ColorPoint>& ref_points,
                                       double min_ratio = 1.0);

    // Region & color utilities
    static cv::Mat crop_roi(const cv::Mat& frame_bgr, const RectI& roi);
    static double color_ratio_hsv(const cv::Mat& frame_bgr,
                                  const RectI& roi,
                                  const cv::Scalar& lower_hsv,
                                  const cv::Scalar& upper_hsv);
    static double mean_brightness(const cv::Mat& frame_bgr, const RectI& roi = {});
    static bool is_black_screen(const cv::Mat& frame_bgr, double max_brightness = 8.0);
    static double frame_diff_ratio(const cv::Mat& prev_bgr,
                                   const cv::Mat& curr_bgr,
                                   const RectI& roi = {},
                                   int diff_thresh = 18);

    // Encoding helpers for Web UI streaming & screenshot saving
    static bool encode_jpeg(const cv::Mat& frame_bgr,
                            std::vector<unsigned char>& out_bytes,
                            int quality = 75,
                            int target_width = 0);
    static bool encode_png(const cv::Mat& frame_bgr,
                           std::vector<unsigned char>& out_bytes);

private:
    static std::string normalize_name(const std::string& name);

    mutable std::mutex mutex_;
    std::string templates_dir_;
    std::map<std::string, cv::Mat> templates_;
};

} // namespace coca
