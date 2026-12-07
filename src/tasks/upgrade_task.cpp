#include "tasks/tasks.hpp"
#include "core/account_store.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include <opencv2/imgproc.hpp>

namespace coca {
namespace UpgradeTask {

namespace {

constexpr int kRefWidth = 1280;
constexpr int kRefHeight = 720;

// Scale reference 1280x720 coordinates to actual frame resolution
inline int sx(const cv::Mat& frame, int x) {
    if (frame.empty() || frame.cols == kRefWidth) return x;
    return static_cast<int>(std::lround(static_cast<double>(x) * frame.cols / kRefWidth));
}

inline int sy(const cv::Mat& frame, int y) {
    if (frame.empty() || frame.rows == kRefHeight) return y;
    return static_cast<int>(std::lround(static_cast<double>(y) * frame.rows / kRefHeight));
}

inline RectI srect(const cv::Mat& frame, int x, int y, int w, int h) {
    const int rx = sx(frame, x);
    const int ry = sy(frame, y);
    const int rw = std::max(1, sx(frame, x + w) - rx);
    const int rh = std::max(1, sy(frame, y + h) - ry);
    return RectI{rx, ry, rw, rh};
}

// Per-VM throttle state so DonateOnly 5s loop or normal loop doesn't spam UI menus
struct VmUpgradeThrottle {
    std::chrono::steady_clock::time_point last_buildings{};
    std::chrono::steady_clock::time_point last_lab{};
    std::chrono::steady_clock::time_point last_pets{};
    std::chrono::steady_clock::time_point last_walls{};
    std::chrono::steady_clock::time_point last_builder_potion{};
    std::chrono::steady_clock::time_point last_research_potion{};
    std::chrono::steady_clock::time_point last_pet_potion{};
};

std::mutex g_throttle_mutex;
std::map<int, VmUpgradeThrottle> g_throttles;

bool elapsed_since(std::chrono::steady_clock::time_point tp, int seconds) {
    if (tp.time_since_epoch().count() == 0) return true;
    auto diff = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::steady_clock::now() - tp).count();
    return diff >= seconds;
}

bool contains_any(const std::string& haystack, const std::vector<std::string>& needles) {
    for (const auto& n : needles) {
        if (!n.empty() && haystack.find(n) != std::string::npos) {
            return true;
        }
    }
    return false;
}

bool matches_name(const std::string& text, const std::string& pattern) {
    if (pattern.empty() || text.empty()) return false;
    return text.find(pattern) != std::string::npos || pattern.find(text) != std::string::npos;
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

// Parse "X/Y" builder string from OCR text
bool parse_builder_fraction(const std::string& text, int& out_free, int& out_total) {
    const size_t slash = text.find('/');
    if (slash == std::string::npos || slash == 0 || slash + 1 >= text.size()) {
        return false;
    }
    auto extract_digits = [](const std::string& part, bool from_end) -> std::optional<int> {
        std::string digits;
        if (from_end) {
            for (size_t i = part.size(); i > 0; --i) {
                char c = part[i - 1];
                if (std::isdigit(static_cast<unsigned char>(c))) {
                    digits.push_back(c);
                } else if (!digits.empty()) {
                    break;
                }
            }
            std::reverse(digits.begin(), digits.end());
        } else {
            for (char c : part) {
                if (std::isdigit(static_cast<unsigned char>(c))) {
                    digits.push_back(c);
                } else if (!digits.empty()) {
                    break;
                }
            }
        }
        if (digits.empty()) return std::nullopt;
        try {
            return std::stoi(digits);
        } catch (...) {
            return std::nullopt;
        }
    };

    auto f = extract_digits(text.substr(0, slash), true);
    auto t = extract_digits(text.substr(slash + 1), false);
    if (!f.has_value() || !t.has_value() || *t <= 0 || *t > 10 || *f < 0 || *f > *t) {
        return false;
    }
    out_free = *f;
    out_total = *t;
    return true;
}

// Check if a small cost box contains mostly red digits (insufficient resources in COC UI)
bool is_cost_red_unaffordable(const cv::Mat& frame, const RectI& roi) {
    if (frame.empty() || !roi.valid()) return false;
    // True crimson red only (exclude pink/magenta Elixir icon & text hues around H=150..168)
    const double red_low = Matcher::color_ratio_hsv(
        frame, roi, cv::Scalar(0, 125, 115), cv::Scalar(10, 255, 255));
    const double red_high = Matcher::color_ratio_hsv(
        frame, roi, cv::Scalar(172, 125, 115), cv::Scalar(180, 255, 255));
    return (red_low + red_high) > 0.05;
}

// Tap generic close button (template, OCR "×", known modal/dropdown X, or press back) until HomeVillage
bool close_active_panel(TaskContext& ctx) {
    for (int attempt = 0; attempt < 4; ++attempt) {
        cv::Mat frame;
        if (!ctx.capture(frame) || frame.empty()) {
            break;
        }
        if (GuardTask::detect_screen(ctx, frame) == GuardTask::ScreenState::HomeVillage) {
            return true;
        }
        if (ctx.matcher().has_template("btn_close") &&
            ctx.tap_template(frame, "btn_close", 0.78, {}, 350)) {
            continue;
        }
        if (ctx.matcher().has_template("close_x") &&
            ctx.tap_template(frame, "close_x", 0.78, {}, 350)) {
            continue;
        }
        const OcrResult modal_head = ctx.ocr(frame, srect(frame, 260, 35, 760, 120));
        if (contains_any(modal_head.full_text, {"精制阶段", "防御概况", "英雄猎台", "火焰喷射", "钩索"}) ||
            contains_any(ctx.ocr(frame, srect(frame, 550, 560, 450, 130)).full_text, {"精制阶段", "防御概况"})) {
            ctx.tap_random(sx(frame, 1130), sy(frame, 56), 3);
            ctx.sleep_interruptible(380);
            continue;
        }
        if (contains_any(modal_head.full_text, {"正在升级中", "立即完成升级", "研究", "战宠"})) {
            ctx.tap_random(sx(frame, 1071), sy(frame, 61), 3);
            ctx.sleep_interruptible(380);
            continue;
        }
        const OcrResult drawer_head = ctx.ocr(frame, srect(frame, 920, 4, 358, 70));
        if (contains_any(drawer_head.full_text, {"建筑和英雄", "军队升级", "英雄装备", "英雄战宠", "建筑工人", "推荐升级"})) {
            const auto red_x = GuardTask::find_top_right_red_close_x(frame);
            if (red_x.has_value() && red_x->first >= sx(frame, 1215) && red_x->second <= sy(frame, 70)) {
                ctx.tap_random(red_x->first, red_x->second, 3);
            } else {
                ctx.tap_random(sx(frame, 450), sy(frame, 18), 3);
            }
            for (int p = 0; p < 4 && !ctx.should_stop(); ++p) {
                if (!ctx.sleep_interruptible(250)) {
                    break;
                }
                cv::Mat chk;
                if (ctx.capture(chk) && !chk.empty()) {
                    const OcrResult chk_head = ctx.ocr(chk, srect(chk, 920, 4, 358, 70));
                    if (!contains_any(chk_head.full_text,
                                      {"建筑和英雄", "军队升级", "英雄装备", "英雄战宠", "建筑工人", "推荐升级"})) {
                        break;
                    }
                }
            }
            continue;
        }
        const OcrResult bottom_ocr = ctx.ocr(frame, srect(frame, 160, 520, 940, 195));
        if (contains_any(bottom_ocr.full_text, {"信息", "提速", "指派学徒", "立即完成"})) {
            ctx.tap_random(sx(frame, 450), sy(frame, 18), 3);
            ctx.sleep_interruptible(380);
            continue;
        }
        if (ctx.tap_text(frame, "×", srect(frame, 880, 30, 390, 220), 0.45f, 350)) {
            continue;
        }
        ctx.press_back();
        ctx.sleep_interruptible(380);
    }
    return GuardTask::ensure_home(ctx, 2);
}

bool read_builder_counts(TaskContext& ctx, const cv::Mat& frame, int& out_free, int& out_total) {
    // Bottom-right builder badge in 1280x720 (and legacy top-center badge fallback)
    for (const RectI& roi : {srect(frame, 1118, 505, 86, 82), srect(frame, 470, 10, 210, 60)}) {
        OcrResult res = ctx.ocr(frame, roi);
        for (const auto& line : res.lines) {
            if (parse_builder_fraction(line.text, out_free, out_total)) {
                return true;
            }
        }
        if (parse_builder_fraction(res.full_text, out_free, out_total)) {
            return true;
        }
    }

    ResourceSnapshot snap = ctx.last_resources();
    if (snap.valid && snap.free_builders >= 0 && snap.total_builders > 0) {
        out_free = snap.free_builders;
        out_total = snap.total_builders;
        return true;
    }
    return false;
}

// Group OCR lines inside the right-side drawer (x=932..1276, y=68..650) into candidate rows
std::vector<BuilderRowInfo> parse_builder_dropdown_rows(const cv::Mat& frame,
                                                        const OcrResult& ocr_res) {
    return parse_builder_drawer_rows(frame, ocr_res);
}

bool is_right_drawer_open(TaskContext& ctx, const cv::Mat& frame) {
    if (frame.empty()) return false;
    const RectI tabs_roi = srect(frame, 920, 625, 360, 95);
    if (ctx.matcher().find_template_variants(frame, "lab_tab_icon", 0.82, tabs_roi).found ||
        ctx.matcher().find_template_variants(frame, "pet_tab_icon", 0.82, tabs_roi).found) {
        return true;
    }
    const RectI panel_roi = srect(frame, 920, 4, 358, 220);
    const OcrResult check = ctx.ocr(frame, panel_roi);
    return contains_any(check.full_text,
                        {"建筑和英雄", "军队升级", "英雄装备", "英雄战宠",
                         "建议升级", "其他升级", "工人空闲中", "排队建造",
                         "临时工人", "未指派", "正在升级"});
}

bool open_builder_dropdown(TaskContext& ctx, cv::Mat& out_frame) {
    cv::Mat frame;
    if (!ctx.capture(frame) || frame.empty()) return false;

    if (is_right_drawer_open(ctx, frame)) {
        out_frame = std::move(frame);
        return true;
    }

    for (int attempt = 0; attempt < 2 && !ctx.should_stop(); ++attempt) {
        if (!ctx.capture(frame) || frame.empty()) return false;

        if (is_right_drawer_open(ctx, frame)) {
            out_frame = std::move(frame);
            return true;
        }
        // Guard against 5-FPS delayed modal accidentally opened by a prior tap before tapping (1164, 552)
        const OcrResult accidental_modal = ctx.ocr(frame, srect(frame, 350, 40, 820, 650));
        if (contains_any(accidental_modal.full_text, {"升至", "之锤", "之书", "升级时间"})) {
            ctx.tap_random(sx(frame, 1131), sy(frame, 75), 3);
            ctx.sleep_interruptible(450);
            continue;
        }

        int tap_x = sx(frame, 1164);
        int tap_y = sy(frame, 552);
        if (attempt == 0) {
            const auto m = ctx.matcher().find_template_variants(
                frame, "builder_icon", 0.78, srect(frame, 1080, 480, 180, 140));
            if (m.found) {
                tap_x = m.center_x();
                tap_y = m.center_y();
            }
        }
        // Exact center of 2025/2026 bottom-right builder badge above 建造 button (no wall misclick fallback!)
        ctx.tap_random(tap_x, tap_y, 3);
        if (ctx.wait_until(2200, 250,
                           [&](const cv::Mat& f) { return is_right_drawer_open(ctx, f); },
                           &out_frame)) {
            ctx.sleep_interruptible(220);
            return true;
        }
    }
    return false;
}

// Confirm upgrade dialog safely (never spend gems!)
bool confirm_upgrade_modal(TaskContext& ctx, const std::string& label, bool allow_supercharge) {
    cv::Mat frame;
    if (!ctx.capture(frame)) return false;

    // Step 0: Detect direct Crafting Station ("精制台") modal opened directly from Builder Drawer
    const OcrResult craft_check = ctx.ocr(frame, srect(frame, 560, 540, 580, 145));
    if (contains_any(craft_check.full_text, {"已开启精制阶段", "防御概况", "精制阶段"})) {
        const RectI full_craft_roi = srect(frame, 140, 40, 1000, 620);
        const OcrResult full_craft_ocr = ctx.ocr(frame, full_craft_roi);
        const RectI cost_btn_roi = srect(frame, 985, 155, 155, 70);
        if (contains_any(full_craft_ocr.full_text, {"宝石", "资源不足", "购买缺失"}) ||
            is_cost_red_unaffordable(frame, cost_btn_roi) ||
            Matcher::color_ratio_hsv(frame, cost_btn_roi, cv::Scalar(35, 75, 75), cv::Scalar(88, 255, 255)) < 0.12) {
            ctx.log_warn("升建筑", "「" + label + "」精制台当前模块资源不足或需宝石，取消本次升级");
            close_active_panel(ctx);
            return false;
        }
        ctx.tap_random(sx(frame, 1062), sy(frame, 188), 4);
        if (!ctx.sleep_interruptible(600)) return false;
        if (ctx.capture(frame) && !frame.empty()) {
            const OcrResult after_ocr = ctx.ocr(frame, srect(frame, 220, 100, 840, 540));
            if (contains_any(after_ocr.full_text, {"宝石", "资源不足", "购买缺失"})) {
                ctx.log_warn("升建筑", "「" + label + "」精制台弹出宝石/资源不足确认，已安全取消");
                close_active_panel(ctx);
                return false;
            }
            if (contains_any(after_ocr.full_text, {"确定", "确认"})) {
                const RectI c_roi = srect(frame, 360, 400, 560, 230);
                if (!ctx.tap_text(frame, "确定", c_roi, 0.45f, 450) &&
                    !ctx.tap_text(frame, "确认", c_roi, 0.45f, 450)) {
                    close_active_panel(ctx);
                    return false;
                }
            }
        }
        close_active_panel(ctx);
        return true;
    }

    // Step 1: tap bottom action bar "升级" or "充能" unless drawer row already opened the upgrade modal directly
    const OcrResult pre_modal_title = ctx.ocr(frame, srect(frame, 340, 28, 600, 68));
    const OcrResult pre_modal_btns = ctx.ocr(frame, srect(frame, 550, 570, 600, 112));
    const bool already_in_upgrade_modal =
        contains_any(pre_modal_title.full_text, {"升至", "升级至"}) ||
        contains_any(pre_modal_btns.full_text, {"之锤", "之书", "升级时间"});
    if (!already_in_upgrade_modal) {
        const RectI bottom_bar = srect(frame, 180, 540, 920, 175);
        bool tapped_action = false;
        if (allow_supercharge && ctx.matcher().has_template("btn_supercharge")) {
            tapped_action = ctx.tap_template(frame, "btn_supercharge", 0.78, bottom_bar, 550);
        }
        if (!tapped_action && ctx.matcher().has_template("btn_upgrade")) {
            tapped_action = ctx.tap_template(frame, "btn_upgrade", 0.78, bottom_bar, 550);
        }
        if (!tapped_action) {
            if (allow_supercharge) {
                tapped_action = ctx.tap_text(frame, "充能", bottom_bar, 0.42f, 550);
            }
            if (!tapped_action) {
                tapped_action = ctx.tap_text(frame, "升级", bottom_bar, 0.42f, 550);
            }
        }
        if (!tapped_action) {
            ctx.log_debug("升建筑", "未检测到底部「" + label + "」操作按钮");
            return false;
        }

        if (!ctx.capture(frame)) return false;
    }
    const RectI modal_roi = srect(frame, 350, 40, 820, 650);
    OcrResult modal_ocr = ctx.ocr(frame, modal_roi);

    // Safety guard: never auto-spend gems or buy missing resources with gems
    if (contains_any(modal_ocr.full_text, {"宝石", "资源不足", "购买缺失"})) {
        ctx.log_warn("升建筑", "检测到需要宝石或资源不足，已取消「" + label + "」确认");
        close_active_panel(ctx);
        return false;
    }

    auto verify_started = [&]() -> bool {
        ctx.sleep_interruptible(550);
        cv::Mat after;
        if (ctx.capture(after) && !after.empty()) {
            const OcrResult r = ctx.ocr(after, srect(after, 260, 140, 760, 460));
            if (contains_any(r.full_text, {"宝石", "资源不足", "购买缺失"})) {
                ctx.log_warn("升建筑", "确认后出现宝石/资源不足弹窗，已安全取消「" + label + "」");
                close_active_panel(ctx);
                return false;
            }
        }
        return true;
    };

    // Strict dual-button Hammer/Book upgrade confirmation guard: NEVER click left Hammer/Book slot (x < 795)!
    const bool is_dual_upgrade_modal =
        contains_any(modal_ocr.full_text, {"之锤", "之书", "升级时间", "升至"});
    if (is_dual_upgrade_modal) {
        const RectI resource_btn_roi = srect(frame, 795, 578, 210, 102);
        const RectI resource_cost_roi = srect(frame, 805, 626, 150, 32);
        const OcrResult rbtn_ocr = ctx.ocr(frame, resource_btn_roi);
        if (contains_any(rbtn_ocr.full_text, {"之锤", "之书", "宝石", "资源不足", "购买缺失"})) {
            ctx.log_warn("升建筑", "确认弹窗右侧按钮含魔法物品/宝石，安全关闭「" + label + "」");
            ctx.tap_random(sx(frame, 1131), sy(frame, 75), 3);
            ctx.sleep_interruptible(450);
            return false;
        }
        if (is_cost_red_unaffordable(frame, resource_cost_roi) ||
            is_cost_red_unaffordable(frame, resource_btn_roi)) {
            ctx.log_warn("升建筑", "确认弹窗资源费用显示红色（资源不足），取消「" + label + "」并严禁触发锤子");
            ctx.tap_random(sx(frame, 1131), sy(frame, 75), 3);
            ctx.sleep_interruptible(450);
            return false;
        }
        const double right_green = Matcher::color_ratio_hsv(
            frame, resource_btn_roi, cv::Scalar(35, 90, 90), cv::Scalar(85, 255, 255));
        if (right_green >= 0.15) {
            cv::Mat crop = Matcher::crop_roi(frame, resource_btn_roi);
            cv::Mat hsv, mask;
            cv::cvtColor(crop, hsv, cv::COLOR_BGR2HSV);
            cv::inRange(hsv, cv::Scalar(35, 90, 90), cv::Scalar(85, 255, 255), mask);
            cv::Moments m = cv::moments(mask, true);
            if (m.m00 > 50.0) {
                const int gx = resource_btn_roi.x + static_cast<int>(m.m10 / m.m00);
                const int gy = resource_btn_roi.y + static_cast<int>(m.m01 / m.m00);
                ctx.tap_random(gx, gy, 4);
                return verify_started();
            }
        }
        ctx.log_warn("升建筑", "升级确认弹窗右侧资源按钮未呈绿色可升级状态，安全取消「" + label + "」");
        ctx.tap_random(sx(frame, 1131), sy(frame, 75), 3);
        ctx.sleep_interruptible(450);
        return false;
    }

    const RectI confirm_roi = srect(frame, 360, 420, 560, 220);
    const RectI tight_cost_roi = srect(frame, 480, 500, 320, 130);
    const double green_ratio = Matcher::color_ratio_hsv(
        frame, confirm_roi, cv::Scalar(35, 90, 90), cv::Scalar(85, 255, 255));
    if (green_ratio <= 0.04 && is_cost_red_unaffordable(frame, tight_cost_roi)) {
        ctx.log_warn("升建筑", "确认弹窗费用显示红色（资源不足），取消「" + label + "」");
        close_active_panel(ctx);
        return false;
    }

    if (ctx.matcher().has_template("btn_confirm_upgrade") &&
        ctx.tap_template(frame, "btn_confirm_upgrade", 0.78, confirm_roi, 300)) {
        return verify_started();
    }
    if (allow_supercharge && ctx.tap_text(frame, "充能", confirm_roi, 0.42f, 300)) {
        return verify_started();
    }
    auto is_line_hammer_or_magic = [&](const OcrLine& ln) {
        const RectI near_roi{
            std::clamp(ln.x - sx(frame, 90), 0, frame.cols - 1),
            std::clamp(ln.y - sy(frame, 20), 0, frame.rows - 1),
            std::clamp(ln.w + sx(frame, 180), 1, frame.cols - std::clamp(ln.x - sx(frame, 90), 0, frame.cols - 1)),
            std::clamp(ln.h + sy(frame, 95), 1, frame.rows - std::clamp(ln.y - sy(frame, 20), 0, frame.rows - 1))};
        return contains_any(ctx.ocr(frame, near_roi).full_text,
                            {"之锤", "之书", "锤", "宝石", "魔法物品"});
    };
    for (const char* kw : {"升级", "确认"}) {
        const OcrResult r_c = ctx.ocr(frame, confirm_roi);
        for (const auto& ln : r_c.lines) {
            if (ln.confidence >= 0.42f && ln.text.find(kw) != std::string::npos &&
                !is_line_hammer_or_magic(ln)) {
                ctx.tap_random(ln.x + ln.w / 2, ln.y + ln.h / 2, 3);
                ctx.sleep_interruptible(300);
                return verify_started();
            }
        }
    }

    if (green_ratio > 0.04) {
        cv::Mat crop = Matcher::crop_roi(frame, confirm_roi);
        cv::Mat hsv, mask;
        cv::cvtColor(crop, hsv, cv::COLOR_BGR2HSV);
        cv::inRange(hsv, cv::Scalar(35, 90, 90), cv::Scalar(85, 255, 255), mask);
        cv::Moments m = cv::moments(mask, true);
        if (m.m00 > 50.0) {
            int gx = confirm_roi.x + static_cast<int>(m.m10 / m.m00);
            int gy = confirm_roi.y + static_cast<int>(m.m01 / m.m00);
            ctx.tap_random(gx, gy, 4);
            return verify_started();
        }
    }

    close_active_panel(ctx);
    return false;
}

std::vector<std::string> build_effective_building_priority(const UpgradeSettings& cfg) {
    if (!cfg.building_priority_list.empty()) {
        return cfg.building_priority_list;
    }
    std::vector<std::string> out;
    auto append = [&](const std::vector<std::string>& src) {
        out.insert(out.end(), src.begin(), src.end());
    };
    append(cfg.whitelist_heroes);
    append(cfg.whitelist_resource_military);
    append(cfg.whitelist_defense_gearup);
    append(cfg.whitelist_traps_collectors);
    return out;
}

std::vector<std::string> build_effective_lab_priority(const UpgradeSettings& cfg) {
    if (!cfg.lab_priority_list.empty()) {
        return cfg.lab_priority_list;
    }
    std::vector<std::string> out;
    auto append = [&](const std::vector<std::string>& src) {
        out.insert(out.end(), src.begin(), src.end());
    };
    append(cfg.lab_whitelist_troops);
    append(cfg.lab_whitelist_spells);
    append(cfg.lab_whitelist_siege);
    append(cfg.lab_whitelist_raid_squad);
    return out;
}

bool set_contains_match(const std::set<std::string>& items, const std::string& target) {
    if (target.empty() || items.empty()) return false;
    const std::string norm_target = AccountStore::normalize_unit_name(target);
    for (const auto& item : items) {
        if (matches_name(item, target)) return true;
        if (!norm_target.empty() && AccountStore::normalize_unit_name(item) == norm_target) {
            return true;
        }
    }
    return false;
}

bool all_prior_accounted(const std::vector<std::string>& priority_list,
                         int up_to_idx,
                         const std::set<std::string>& active_names,
                         const std::set<std::string>& cached_maxed) {
    for (int i = 0; i < up_to_idx && i < static_cast<int>(priority_list.size()); ++i) {
        const std::string& prior = priority_list[static_cast<size_t>(i)];
        if (!set_contains_match(active_names, prior) &&
            !set_contains_match(cached_maxed, prior)) {
            return false;
        }
    }
    return true;
}

void merge_scanned_rows(std::vector<BuilderRowInfo>& dest,
                        const std::vector<BuilderRowInfo>& page_rows,
                        int page) {
    for (auto row : page_rows) {
        row.page = page;
        const std::string norm = AccountStore::normalize_unit_name(row.name);
        bool dup = false;
        for (const auto& existing : dest) {
            if (existing.page < page &&
                AccountStore::normalize_unit_name(existing.name) == norm &&
                existing.level == row.level &&
                existing.affordable == row.affordable &&
                existing.is_supercharge == row.is_supercharge) {
                dup = true;
                break;
            }
        }
        if (!dup) {
            dest.push_back(std::move(row));
        }
    }
}

void invalidate_building_dependencies(AccountStore* store,
                                      const std::string& acc_key,
                                      const std::string& upgraded_name) {
    if (!store || acc_key.empty()) return;
    if (upgraded_name.find("大本营") != std::string::npos) {
        store->invalidate_maxed(acc_key, "all");
    } else if (upgraded_name.find("实验室") != std::string::npos) {
        store->invalidate_maxed(acc_key, "lab");
    } else if (upgraded_name.find("战宠小屋") != std::string::npos) {
        store->invalidate_maxed(acc_key, "pets");
    }
}

// Compute priority score for a building row; lower = higher priority, -1 = not allowed
int evaluate_building_priority(const BuilderRowInfo& row, const UpgradeSettings& cfg) {
    if (row.is_wall) return -1;
    if (row.is_supercharge && !cfg.building_supercharge) return -1;

    // 1. Explicit unified priority list has highest precedence (0 .. N-1)
    for (size_t i = 0; i < cfg.building_priority_list.size(); ++i) {
        if (matches_name(row.name, cfg.building_priority_list[i]) ||
            matches_name(row.raw_text, cfg.building_priority_list[i])) {
            return static_cast<int>(i);
        }
    }

    // 2. Category whitelists (1000+ offset)
    auto check_list = [&](const std::vector<std::string>& list, int base_prio) -> int {
        for (size_t i = 0; i < list.size(); ++i) {
            if (matches_name(row.name, list[i]) || matches_name(row.raw_text, list[i])) {
                return base_prio + static_cast<int>(i);
            }
        }
        return -1;
    };

    if (int p = check_list(cfg.whitelist_heroes, 1000); p >= 0) return p;
    if (int p = check_list(cfg.whitelist_resource_military, 2000); p >= 0) return p;
    if (int p = check_list(cfg.whitelist_defense_gearup, 3000); p >= 0) return p;
    if (int p = check_list(cfg.whitelist_traps_collectors, 4000); p >= 0) return p;

    // 3. If all whitelists & priority list are completely empty, fall back to game suggestions
    const bool all_empty = cfg.building_priority_list.empty() &&
                           cfg.whitelist_heroes.empty() &&
                           cfg.whitelist_resource_military.empty() &&
                           cfg.whitelist_defense_gearup.empty() &&
                           cfg.whitelist_traps_collectors.empty();
    if (all_empty) {
        if (contains_any(row.name, {"精制台", "英雄猎台", "火焰喷射", "钩索", "蛋糕投掷", "火热蜡烛",
                                    "生命值", "每秒伤害", "药水法术等级"}) ||
            contains_any(row.raw_text, {"精制台", "英雄猎台", "火焰喷射", "钩索", "蛋糕投掷", "火热蜡烛",
                                        "生命值", "每秒伤害", "药水法术等级"})) {
            return 6000;
        }
        return 5000;
    }

    // Supercharge entries when building_supercharge is enabled and no supercharge keyword in whitelist
    if (row.is_supercharge && cfg.building_supercharge) {
        return 4500;
    }

    return -1;
}

// Generic potion helper: opens Town Hall / Magic Items or checks direct template to use a potion
bool try_use_potion(TaskContext& ctx,
                    const std::string& potion_name_zh,
                    const std::string& template_name) {
    if (ctx.should_stop()) return false;

    const int vm = ctx.vm_id();
    {
        std::lock_guard<std::mutex> lock(g_throttle_mutex);
        auto& th = g_throttles[vm];
        auto* tp = &th.last_builder_potion;
        if (template_name == "research_potion") tp = &th.last_research_potion;
        else if (template_name == "pet_potion") tp = &th.last_pet_potion;

        if (!elapsed_since(*tp, 1800)) {
            return false; // Wait at least 30 minutes between potion attempts per VM
        }
        *tp = std::chrono::steady_clock::now();
    }

    cv::Mat frame;
    if (!ctx.capture(frame)) return false;

    const RectI active_bar_roi = srect(frame, 200, 500, 880, 200);
    const OcrResult active_bar_ocr = ctx.ocr(frame, active_bar_roi);
    if (contains_any(active_bar_ocr.full_text, {"提速/强化还剩", "强化还剩"})) {
        ctx.log_debug("魔法药水", "检测到「提速/强化还剩」，当前加速已生效，跳过「" + potion_name_zh + "」");
        return false;
    }

    auto confirm_research_boost_modal = [&]() -> bool {
        cv::Mat modal;
        if (!ctx.capture(modal) || modal.empty()) {
            return false;
        }
        const OcrResult m_ocr = ctx.ocr(modal, srect(modal, 300, 160, 680, 380));
        if (contains_any(m_ocr.full_text, {"加速研究", "研究速度", "加速战宠", "战宠小屋", "战宠速度"}) &&
            !contains_any(m_ocr.full_text, {"宝石"})) {
            ctx.tap_random(sx(modal, 640), sy(modal, 456), 4);
            ctx.sleep_interruptible(450);
            ctx.log_info("魔法药水", "已确认加速研究弹窗，使用「" + potion_name_zh + "」");
            close_active_panel(ctx);
            return true;
        }
        return false;
    };

    // Direct template shortcut if user cropped potion icon
    if (ctx.matcher().has_template(template_name) &&
        ctx.tap_template(frame, template_name, 0.78, {}, 400)) {
        if (confirm_research_boost_modal()) {
            return true;
        }
        if (ctx.capture(frame) &&
            (ctx.tap_text(frame, "使用", {}, 0.45f, 400) ||
             ctx.tap_text(frame, "提速", {}, 0.45f, 400))) {
            if (confirm_research_boost_modal()) {
                return true;
            }
            ctx.log_info("魔法药水", "已自动使用「" + potion_name_zh + "」");
            close_active_panel(ctx);
            return true;
        }
    }

    // Try opening Town Hall -> 魔法物品
    if (!GuardTask::ensure_home(ctx, 3)) return false;
    if (!ctx.capture(frame)) return false;

    bool opened_th = false;
    if (ctx.matcher().has_template("town_hall")) {
        opened_th = ctx.tap_template(frame, "town_hall", 0.76, {}, 450);
    } else if (ctx.tap_text(frame, "大本营", srect(frame, 180, 100, 920, 480), 0.50f, 450)) {
        opened_th = true;
    }

    if (!opened_th) {
        return false;
    }

    if (!ctx.capture(frame)) return false;
    if (!ctx.tap_text(frame, "魔法物品", srect(frame, 180, 530, 920, 170), 0.50f, 450)) {
        close_active_panel(ctx);
        return false;
    }

    // Scan Magic Items list for potion_name_zh (with horizontal swipe)
    for (int page = 0; page < 3; ++page) {
        if (ctx.should_stop()) break;
        if (!ctx.capture(frame)) break;

        if (ctx.tap_text(frame, potion_name_zh, srect(frame, 140, 180, 1000, 380), 0.50f, 350)) {
            if (confirm_research_boost_modal()) {
                return true;
            }
            if (ctx.capture(frame) &&
                ctx.tap_text(frame, "使用", srect(frame, 200, 380, 880, 260), 0.45f, 400)) {
                if (confirm_research_boost_modal()) {
                    return true;
                }
                ctx.log_info("魔法药水", "已自动使用「" + potion_name_zh + "」");
                close_active_panel(ctx);
                return true;
            }
        }
        ctx.swipe(sx(frame, 950), sy(frame, 360), sx(frame, 330), sy(frame, 360), 320, 14);
        if (!ctx.sleep_interruptible(350)) break;
    }

    close_active_panel(ctx);
    return false;
}

bool switch_right_drawer_tab(TaskContext& ctx,
                             const std::string& tab_template,
                             int fallback_x,
                             int fallback_y,
                             const std::vector<std::string>& expected_keywords,
                             const std::vector<std::string>& reject_keywords) {
    cv::Mat frame;
    if (!open_builder_dropdown(ctx, frame) || frame.empty()) {
        return false;
    }

    auto verify_header = [&](const cv::Mat& f) {
        const RectI hdr = srect(f, 932, 4, 344, 220);
        const std::string txt = ctx.ocr(f, hdr).full_text;
        if (!reject_keywords.empty() && contains_any(txt, reject_keywords)) {
            return false;
        }
        return contains_any(txt, expected_keywords);
    };

    if (verify_header(frame)) {
        return true;
    }

    int tx = sx(frame, fallback_x);
    int ty = sy(frame, fallback_y);
    if (!tab_template.empty()) {
        const auto m = ctx.matcher().find_template_variants(
            frame, tab_template, 0.80, srect(frame, 920, 625, 360, 95));
        if (m.found) {
            tx = m.center_x();
            ty = m.center_y();
        }
    }

    if (ctx.tap_and_verify(tx, ty, 4, 2000, 250, verify_header, nullptr, 2)) {
        return true;
    }
    close_active_panel(ctx);
    return false;
}

bool open_laboratory(TaskContext& ctx) {
    cv::Mat frame;
    if (!ctx.capture(frame)) return false;

    // 1. User template for Lab building or research badge
    if (ctx.matcher().has_template("lab_icon") &&
        ctx.tap_template(frame, "lab_icon", 0.76, {}, 500)) {
        if (ctx.capture(frame) &&
            contains_any(ctx.ocr(frame, srect(frame, 250, 40, 780, 160)).full_text, {"实验室", "研究", "升级"})) {
            return true;
        }
    }

    // 2. Modern 2025/2026 CoC: Open right-side drawer -> Tab 2 "军队升级" (closed-loop verify)
    if (switch_right_drawer_tab(
            ctx,
            "lab_tab_icon",
            1062,
            682,
            {"军队升级", "建议升级", "其他升级"},
            {"建筑和英雄"})) {
        return true;
    }

    // 3. Direct OCR on Home Village for "实验室" label
    if (!GuardTask::ensure_home(ctx, 3)) return false;
    if (!ctx.capture(frame)) return false;
    if (ctx.tap_text(frame, "实验室", srect(frame, 120, 80, 1040, 520), 0.50f, 450)) {
        if (ctx.capture(frame)) {
            if (ctx.tap_text(frame, "研究", srect(frame, 180, 530, 920, 175), 0.45f, 500)) {
                return true;
            }
        }
    }

    return false;
}

bool open_pet_house(TaskContext& ctx) {
    cv::Mat frame;
    if (!ctx.capture(frame)) return false;

    // 1. Modern 2025/2026 CoC: Open right-side drawer -> Tab 4 "英雄战宠" (closed-loop verify)
    if (switch_right_drawer_tab(
            ctx,
            "pet_tab_icon",
            1230,
            682,
            {"英雄战宠", "未指派", "莱希", "独角", "闪枭", "愤怒水母",
             "灵狐", "凤凰", "冰牙", "地兽", "大牦", "猛蜥", "阿啾", "贪婪渡鸦"},
            {"建筑和英雄"})) {
        return true;
    }

    if (ctx.matcher().has_template("pet_house") &&
        ctx.tap_template(frame, "pet_house", 0.76, {}, 450)) {
        if (ctx.capture(frame)) {
            ctx.tap_text(frame, "战宠", srect(frame, 180, 530, 920, 175), 0.45f, 500);
            if (ctx.capture(frame) &&
                contains_any(ctx.ocr(frame, srect(frame, 220, 40, 840, 180)).full_text, {"战宠", "独角", "冰牙", "凤凰"})) {
                return true;
            }
        }
    }

    if (ctx.tap_text(frame, "战宠小屋", srect(frame, 120, 80, 1040, 520), 0.50f, 450)) {
        if (ctx.capture(frame)) {
            ctx.tap_text(frame, "战宠", srect(frame, 180, 530, 920, 175), 0.45f, 500);
            if (ctx.capture(frame) &&
                contains_any(ctx.ocr(frame, srect(frame, 220, 40, 840, 180)).full_text, {"战宠", "独角", "冰牙", "凤凰"})) {
                return true;
            }
        }
    }

    return false;
}

const std::array<const char*, 12>& canonical_pet_names() {
    static constexpr std::array<const char*, 12> kPets = {
        "莱希", "闪枭", "大牦", "独角", "冰牙", "地兽",
        "猛蜥", "凤凰", "灵狐", "愤怒水母", "阿啾", "贪婪渡鸦"
    };
    return kPets;
}

MatchResult find_scaled_template(TaskContext& ctx,
                                 const cv::Mat& frame,
                                 const std::string& tpl_name,
                                 double threshold,
                                 const RectI& roi) {
    if (frame.empty() || !ctx.matcher().has_template(tpl_name)) {
        return {};
    }
    if (frame.cols == kRefWidth && frame.rows == kRefHeight) {
        return ctx.matcher().find_template(frame, tpl_name, threshold, roi);
    }
    const double scale = static_cast<double>(frame.cols) / static_cast<double>(kRefWidth);
    return ctx.matcher().find_template_multiscale(frame, tpl_name, threshold, roi, {scale});
}

// Reads a single-slot drawer tab badge ("1/1" idle vs "0/1" busy) at bottom-right tab strip.
// Returns +1 when idle (1/1), 0 when busy (0/1), or -1 when uncertain.
int read_single_slot_tab_badge(TaskContext& ctx, const cv::Mat& frame, int badge_ref_x) {
    if (frame.empty()) return -1;
    const RectI badge_roi = srect(frame, badge_ref_x, 675, 56, 36);

    if (ctx.matcher().has_template("drawer_digit_slash") &&
        ctx.matcher().has_template("drawer_digit_0") &&
        ctx.matcher().has_template("drawer_digit_1")) {
        const MatchResult slash = find_scaled_template(ctx, frame, "drawer_digit_slash", 0.78, badge_roi);
        if (slash.found) {
            const int left_w = std::max(sx(frame, 14), slash.x - badge_roi.x + sx(frame, 3));
            const RectI left_roi{badge_roi.x, badge_roi.y, std::min(left_w, badge_roi.w), badge_roi.h};
            const MatchResult m0 = find_scaled_template(ctx, frame, "drawer_digit_0", 0.0, left_roi);
            const MatchResult m1 = find_scaled_template(ctx, frame, "drawer_digit_1", 0.0, left_roi);
            if (m1.score >= 0.82 && m1.score > m0.score + 0.06) {
                return 1;
            }
            if (m0.score >= 0.80 && m0.score > m1.score + 0.06) {
                return 0;
            }
        }
    }

    const OcrResult ocr_res = ctx.ocr(frame, badge_roi);
    int free_cnt = -1;
    int total_cnt = -1;
    for (const auto& ln : ocr_res.lines) {
        if (parse_builder_fraction(ln.text, free_cnt, total_cnt) && total_cnt == 1) {
            return free_cnt > 0 ? 1 : 0;
        }
    }
    if (parse_builder_fraction(ocr_res.full_text, free_cnt, total_cnt) && total_cnt == 1) {
        return free_cnt > 0 ? 1 : 0;
    }
    return -1;
}

bool has_cost_digits_in_roi(const cv::Mat& frame, const RectI& roi) {
    if (frame.empty() || !roi.valid()) return false;
    const double white_ratio = Matcher::color_ratio_hsv(
        frame, roi, cv::Scalar(0, 0, 195), cv::Scalar(180, 50, 255));
    const double red_low = Matcher::color_ratio_hsv(
        frame, roi, cv::Scalar(0, 125, 115), cv::Scalar(10, 255, 255));
    const double red_high = Matcher::color_ratio_hsv(
        frame, roi, cv::Scalar(172, 125, 115), cv::Scalar(180, 255, 255));
    return (white_ratio + red_low + red_high) >= 0.035;
}

bool detect_single_slot_drawer_busy(TaskContext& ctx,
                                    const cv::Mat& frame,
                                    bool is_pet_tab,
                                    std::set<std::string>* out_active_names) {
    if (out_active_names) {
        out_active_names->clear();
    }
    if (frame.empty()) return false;

    const OcrResult tab_title_ocr = ctx.ocr(frame, srect(frame, 932, 4, 344, 48));
    const bool in_drawer =
        is_right_drawer_open(ctx, frame) ||
        (is_pet_tab
             ? contains_any(tab_title_ocr.full_text, {"英雄战宠", "战宠"})
             : contains_any(tab_title_ocr.full_text, {"军队升级", "建议升级", "其他升级"}));

    if (!in_drawer) {
        const RectI legacy_roi = srect(frame, 220, 70, 840, 160);
        const OcrResult leg_ocr = ctx.ocr(frame, legacy_roi);
        return contains_any(leg_ocr.full_text, {"正在升级", "剩余时间", "立即完成", "研究倒计时"});
    }

    // Strict row-1 status box (y=52..94 in 1280x720); NEVER extend to y>=118 where card #1's timer sits!
    const RectI top_bar_roi = srect(frame, 932, 52, 344, 42);
    const double green_ratio = Matcher::color_ratio_hsv(
        frame, top_bar_roi, cv::Scalar(35, 85, 70), cv::Scalar(85, 255, 255));
    const int badge_state = read_single_slot_tab_badge(ctx, frame, is_pet_tab ? 1205 : 1035);

    const bool idle_tpl = find_scaled_template(
        ctx, frame, "drawer_worker_idle", 0.82, srect(frame, 932, 50, 200, 46)).found;
    const OcrResult top_ocr = ctx.ocr(frame, top_bar_roi);
    const bool idle_text = contains_any(top_ocr.full_text, {"空闲", "工人空闲"});

    // Explicit idle guard: "工人空闲中" row or "1/1" tab badge without green progress bar -> definitely NOT upgrading
    if ((idle_tpl || idle_text) && green_ratio < 0.12) {
        return false;
    }
    if (badge_state == 1 && green_ratio < 0.12) {
        return false;
    }

    bool busy = false;
    if (green_ratio >= 0.12 || badge_state == 0) {
        busy = true;
    } else if (badge_state == -1 && !idle_tpl && !idle_text &&
               contains_any(top_ocr.full_text, {"天", "小时", "分钟", "秒", "正在升级"})) {
        // Ensure this is not a scrolled upgradable card whose resource cost sits right below at y=72..100
        const bool looks_like_scrolled_card =
            has_cost_digits_in_roi(frame, srect(frame, 1145, 72, 97, 28));
        if (!looks_like_scrolled_card) {
            busy = true;
        }
    }

    if (!busy) {
        return false;
    }

    if (out_active_names) {
        *out_active_names = parse_active_drawer_names(frame, top_ocr);
        if (is_pet_tab) {
            const RectI active_name_roi = srect(frame, 932, 50, 215, 44);
            double best_score = 0.84;
            std::string best_pet;
            for (const char* pet : canonical_pet_names()) {
                const MatchResult m = find_scaled_template(
                    ctx, frame, std::string("pet_name_") + pet, 0.84, active_name_roi);
                if (m.found && m.score > best_score) {
                    best_score = m.score;
                    best_pet = pet;
                }
            }
            if (!best_pet.empty()) {
                out_active_names->insert(best_pet);
            }
        }
        if (out_active_names->empty()) {
            cv::Mat bar_crop = Matcher::crop_roi(frame, srect(frame, 938, 56, 200, 34));
            if (!bar_crop.empty()) {
                const OcrResult line_ocr = ctx.ocr_engine().recognize_line(bar_crop);
                const std::string norm = AccountStore::normalize_unit_name(trim_copy(line_ocr.full_text));
                if (norm.size() >= 4 &&
                    !contains_any(norm, {"英雄战宠", "军队升级", "正在升级", "工人空闲", "空闲", "天", "小时"})) {
                    out_active_names->insert(norm);
                }
            }
        }
    }
    return true;
}

} // namespace

void run_upgrade_cycle(TaskContext& ctx,
                       bool allow_buildings,
                       bool allow_lab,
                       bool allow_pets,
                       bool allow_walls) {
    if (ctx.should_stop()) return;

    const VmProfile cfg = ctx.profile();
    const bool donate_only = (ctx.current_mode() == BotMode::DonateOnly);

    const bool do_buildings = allow_buildings && cfg.upgrade.upgrade_buildings_enabled &&
                              (!donate_only || cfg.donate.donate_keep_upgrade_buildings);
    const bool do_lab = allow_lab && cfg.upgrade.lab_enabled &&
                        (!donate_only || cfg.donate.donate_keep_upgrade_lab);
    const bool do_pets = allow_pets && cfg.upgrade.pet_enabled;
    const bool do_walls = allow_walls && cfg.upgrade.wall_enabled && !donate_only;

    if (!do_buildings && !do_lab && !do_pets && !do_walls) {
        return;
    }

    const int vm = ctx.vm_id();
    // In DonateOnly mode, loop runs every ~5s, so throttle checks cleanly
    const int building_interval = donate_only ? 180 : 45;
    const int lab_interval = donate_only ? 300 : 120;
    const int pet_interval = 300;
    const int wall_interval = 60;

    bool run_b = false, run_l = false, run_p = false, run_w = false;
    {
        std::lock_guard<std::mutex> lock(g_throttle_mutex);
        auto& th = g_throttles[vm];
        run_b = do_buildings && elapsed_since(th.last_buildings, building_interval);
        run_l = do_lab && elapsed_since(th.last_lab, lab_interval);
        run_p = do_pets && elapsed_since(th.last_pets, pet_interval);
        run_w = do_walls && elapsed_since(th.last_walls, wall_interval);
    }

    // Walls first if storage is >= threshold so excess gold/elixir is spent before locking builders
    if (run_w && !ctx.should_stop()) {
        upgrade_walls(ctx);
        std::lock_guard<std::mutex> lock(g_throttle_mutex);
        g_throttles[vm].last_walls = std::chrono::steady_clock::now();
    }

    if (run_b && !ctx.should_stop()) {
        upgrade_buildings(ctx);
        std::lock_guard<std::mutex> lock(g_throttle_mutex);
        g_throttles[vm].last_buildings = std::chrono::steady_clock::now();
    }

    if (run_l && !ctx.should_stop()) {
        upgrade_lab(ctx);
        std::lock_guard<std::mutex> lock(g_throttle_mutex);
        g_throttles[vm].last_lab = std::chrono::steady_clock::now();
    }

    if (run_p && !ctx.should_stop()) {
        upgrade_pets(ctx);
        std::lock_guard<std::mutex> lock(g_throttle_mutex);
        g_throttles[vm].last_pets = std::chrono::steady_clock::now();
    }
}

bool upgrade_buildings(TaskContext& ctx) {
    if (ctx.should_stop()) return false;

    const VmProfile cfg = ctx.profile();
    if (!cfg.upgrade.upgrade_buildings_enabled) {
        return false;
    }

    ctx.set_status("检查建筑升级");
    if (!GuardTask::ensure_home(ctx, 4)) {
        return false;
    }

    cv::Mat frame;
    if (!ctx.capture(frame)) return false;

    int free_builders = 0;
    int total_builders = 0;
    if (!read_builder_counts(ctx, frame, free_builders, total_builders)) {
        ctx.log_warn("升建筑", "未能识别顶部建筑工人数量，尝试直接打开工人列表");
        free_builders = 1; // Optimistic check via dropdown
        total_builders = 6;
    } else {
        ctx.log_debug("升建筑", "当前空闲建筑工人: " + std::to_string(free_builders) + "/" +
                                    std::to_string(total_builders));
    }

    if (free_builders <= 0) {
        ctx.log_info("升建筑", "暂无空闲建筑工人");
        if (cfg.upgrade.use_builder_potion) {
            try_use_potion(ctx, "建筑工人药水", "builder_potion");
        }
        return false;
    }

    int allowed_builders = free_builders;
    if (cfg.upgrade.wall_enabled && cfg.upgrade.wall_reserve_one_builder) {
        if (free_builders <= 1) {
            ResourceSnapshot res;
            if (!GuardTask::read_home_resources(ctx, res)) {
                res = ctx.last_resources();
            }
            const int threshold = cfg.upgrade.wall_resource_threshold_pct;
            const int near_threshold = std::max(50, threshold - 15);
            const bool near_full = (res.gold_pct >= near_threshold || res.elixir_pct >= near_threshold);
            ctx.log_info("升建筑",
                         near_full ? "资源接近满仓，预留 1 名建筑工人用于刷墙，跳过普通建筑升级"
                                   : "已开启「刷墙预留 1 名工人」，保留最后 1 名空闲工人");
            return false;
        }
        allowed_builders = free_builders - 1;
    }

    const std::vector<std::string> effective_prio = build_effective_building_priority(cfg.upgrade);
    AccountStore* store = ctx.account_store();
    const std::string acc_key = ctx.active_account_key();
    if (store && !acc_key.empty() && !effective_prio.empty() &&
        store->are_all_targets_maxed(acc_key, "buildings", effective_prio)) {
        ctx.log_info("升建筑", "当前账号队列内建筑均已缓存满级，跳过本轮抽屉扫描");
        return false;
    }

    const int max_starts = std::min(allowed_builders, 2);
    int started_count = 0;
    std::set<std::string> attempted_names;
    bool strict_blocked = false;

    for (int outer = 0; outer < 4 && started_count < max_starts && !strict_blocked && !ctx.should_stop(); ++outer) {
        if (!open_builder_dropdown(ctx, frame)) {
            ctx.log_warn("升建筑", "未能打开右侧建筑工人列表");
            GuardTask::ensure_home(ctx, 2);
            break;
        }
        {
            const std::string tab_hdr = ctx.ocr(frame, srect(frame, 932, 4, 344, 70)).full_text;
            if (contains_any(tab_hdr, {"军队升级", "英雄装备", "英雄战宠"}) &&
                tab_hdr.find("建筑和英雄") == std::string::npos) {
                ctx.tap_random(sx(frame, 975), sy(frame, 682), 4);
                if (!ctx.sleep_interruptible(550) || !ctx.capture(frame)) {
                    break;
                }
            }
        }

        const std::set<std::string> cached_maxed =
            (store && !acc_key.empty()) ? store->get_fresh_maxed_set(acc_key, "buildings") : std::set<std::string>{};

        std::vector<BuilderRowInfo> scanned_rows;
        std::set<std::string> active_names;
        std::optional<BuilderRowInfo> chosen;
        int best_prio = 999999;
        int chosen_page = -1;
        int last_page = 0;
        int total_rows_seen = 0;
        int total_affordable_seen = 0;
        bool reached_bottom = false;
        const RectI list_roi = srect(frame, 932, 62, 344, 586);
        cv::Mat prev_list_crop;

        // Deep-scan the entire right-side "建筑和英雄" drawer (up to 12 pages)
        for (int page = 0; page < 12 && !ctx.should_stop(); ++page) {
            if (!ctx.capture(frame)) break;

            cv::Mat cur_list_crop = Matcher::crop_roi(frame, list_roi);
            if (page > 0 && !prev_list_crop.empty() && !cur_list_crop.empty() &&
                Matcher::frame_diff_ratio(prev_list_crop, cur_list_crop) < 0.008) {
                reached_bottom = true;
                break; // Reached bottom of scrollable drawer
            }
            last_page = page;
            prev_list_crop = cur_list_crop.clone();

            OcrResult list_ocr = ctx.ocr(frame, list_roi);
            auto rows = parse_builder_drawer_rows(frame, list_ocr);
            auto page_active = parse_active_drawer_names(frame, list_ocr);
            active_names.insert(page_active.begin(), page_active.end());

            total_rows_seen += static_cast<int>(rows.size());
            for (const auto& r : rows) {
                if (r.affordable) ++total_affordable_seen;
            }
            merge_scanned_rows(scanned_rows, rows, page);

            if (!effective_prio.empty()) {
                const auto partial = select_strict_upgrade_target(
                    effective_prio, scanned_rows, active_names, cached_maxed, attempted_names,
                    cfg.upgrade.building_supercharge);
                if (partial.action == StrictUpgradeDecision::Action::Upgrade &&
                    all_prior_accounted(effective_prio, partial.target_priority_index,
                                        active_names, cached_maxed)) {
                    chosen = partial.target_row;
                    chosen_page = partial.target_row.page;
                    break;
                }
            } else {
                for (auto& r : rows) {
                    if (!r.affordable) continue;
                    if (attempted_names.contains(r.name)) continue;
                    const int prio = evaluate_building_priority(r, cfg.upgrade);
                    if (prio >= 0 && prio < best_prio) {
                        best_prio = prio;
                        r.page = page;
                        chosen = r;
                        chosen_page = page;
                    }
                }
                if (best_prio == 0) {
                    break;
                }
            }

            if (page < 11) {
                // Scroll down strictly inside the right-side drawer (x=1105)
                ctx.swipe(sx(frame, 1105), sy(frame, 550), sx(frame, 1105), sy(frame, 210), 360, 14);
                if (!ctx.sleep_interruptible(520)) break;
            }
        }

        StrictUpgradeDecision final_decision;
        if (!effective_prio.empty()) {
            final_decision = select_strict_upgrade_target(
                effective_prio, scanned_rows, active_names, cached_maxed, attempted_names,
                cfg.upgrade.building_supercharge);
            if (final_decision.action == StrictUpgradeDecision::Action::Upgrade) {
                chosen = final_decision.target_row;
                chosen_page = final_decision.target_row.page;
            } else {
                chosen.reset();
            }
        }

        if (store && !acc_key.empty() && (!scanned_rows.empty() || !active_names.empty() || reached_bottom)) {
            std::vector<std::pair<std::string, int>> seen_pairs;
            seen_pairs.reserve(scanned_rows.size());
            for (const auto& r : scanned_rows) {
                seen_pairs.emplace_back(r.name, r.level);
            }
            store->record_scan_result(
                acc_key, "buildings", seen_pairs, active_names, effective_prio, reached_bottom);
        }

        if (!effective_prio.empty() &&
            final_decision.action == StrictUpgradeDecision::Action::WaitForResources) {
            ctx.log_info("升建筑",
                         "严格顺序阻塞：队列 #" + std::to_string(final_decision.target_priority_index + 1) +
                             "「" + final_decision.target_queue_name + "」资源不足，等待资源不顺延后续项目");
            strict_blocked = true;
            break;
        }

        if (!chosen.has_value()) {
            ctx.log_info("升建筑",
                         "扫描 " + std::to_string(last_page + 1) + " 页抽屉（识别 " +
                             std::to_string(total_rows_seen) + " 项，资源足够 " +
                             std::to_string(total_affordable_seen) + " 项），暂无可升级的队列建筑");
            break;
        }

        if (chosen_page >= 0 && chosen_page != last_page) {
            // Re-open drawer from Page 0 and scroll back cleanly to chosen_page to get exact live row coords
            close_active_panel(ctx);
            GuardTask::ensure_home(ctx, 2);
            if (!open_builder_dropdown(ctx, frame)) {
                break;
            }
            for (int p = 0; p < chosen_page && !ctx.should_stop(); ++p) {
                ctx.swipe(sx(frame, 1105), sy(frame, 550), sx(frame, 1105), sy(frame, 210), 360, 14);
                if (!ctx.sleep_interruptible(500)) break;
            }
            if (ctx.capture(frame) && !frame.empty()) {
                auto re_rows = parse_builder_drawer_rows(frame, ctx.ocr(frame, list_roi));
                bool relocated = false;
                for (const auto& r : re_rows) {
                    if (r.affordable &&
                        AccountStore::normalize_unit_name(r.name) ==
                            AccountStore::normalize_unit_name(chosen->name)) {
                        chosen = r;
                        relocated = true;
                        break;
                    }
                }
                if (!relocated && effective_prio.empty()) {
                    for (const auto& r : re_rows) {
                        if (r.affordable && !attempted_names.contains(r.name) &&
                            evaluate_building_priority(r, cfg.upgrade) >= 0) {
                            chosen = r;
                            relocated = true;
                            break;
                        }
                    }
                }
                if (!relocated) {
                    attempted_names.insert(chosen->name);
                    continue;
                }
            }
        }

        attempted_names.insert(chosen->name);
        ctx.set_status("升级建筑: " + chosen->name);
        ctx.log_info("升建筑", "匹配到可升级建筑「" + chosen->name + "」，准备定位升级");
        ctx.tap_random(chosen->center_x, chosen->center_y, 3);
        if (!ctx.sleep_interruptible(700)) break;

        if (confirm_upgrade_modal(ctx, chosen->name, chosen->is_supercharge)) {
            GuardTask::ensure_home(ctx, 3);
            if (!ctx.sleep_interruptible(450)) break;

            int new_free = free_builders;
            int new_total = total_builders;
            cv::Mat chk;
            const bool counted = ctx.capture(chk) && !chk.empty() &&
                                 read_builder_counts(ctx, chk, new_free, new_total);
            if (counted && new_free >= free_builders) {
                ctx.log_warn("升建筑",
                             "点击「" + chosen->name + "」后空闲工人数未减少（仍为 " +
                                 std::to_string(new_free) + "/" + std::to_string(new_total) +
                                 "）" + (effective_prio.empty() ? "，继续尝试下一项" : "，停止本轮严格排队升级"));
                if (!effective_prio.empty()) {
                    strict_blocked = true;
                    break;
                }
            } else {
                free_builders = new_free;
                ++started_count;
                invalidate_building_dependencies(store, acc_key, chosen->name);
                ctx.log_info("升建筑",
                             "已成功开始升级「" + chosen->name + "」（当前空闲工人 " +
                                 std::to_string(new_free) + "/" + std::to_string(new_total) + "）");
            }
        } else {
            ctx.log_warn("升建筑",
                         "点击「" + chosen->name + "」后未能完成升级确认" +
                             (effective_prio.empty() ? "，尝试下一项可升级建筑" : "，停止本轮严格排队升级"));
            close_active_panel(ctx);
            GuardTask::ensure_home(ctx, 3);
            if (!effective_prio.empty()) {
                strict_blocked = true;
                break;
            }
        }
    }

    if (started_count == 0) {
        if (!strict_blocked) {
            ctx.log_info("升建筑", "当前没有符合白名单且资源足够的可升级建筑");
        }
        GuardTask::ensure_home(ctx, 2);
        return false;
    }

    GuardTask::ensure_home(ctx, 2);
    if (cfg.upgrade.use_builder_potion) {
        try_use_potion(ctx, "建筑工人药水", "builder_potion");
    }
    return true;
}

bool upgrade_lab(TaskContext& ctx) {
    if (ctx.should_stop()) return false;

    const VmProfile cfg = ctx.profile();
    if (!cfg.upgrade.lab_enabled) {
        return false;
    }

    const std::vector<std::string> targets = build_effective_lab_priority(cfg.upgrade);
    AccountStore* store = ctx.account_store();
    const std::string acc_key = ctx.active_account_key();
    if (store && !acc_key.empty() && !targets.empty() &&
        store->are_all_targets_maxed(acc_key, "lab", targets)) {
        ctx.log_info("实验室", "当前账号队列内科技均已缓存满级，跳过本轮实验室扫描");
        return false;
    }

    ctx.set_status("检查实验室研究");
    if (!GuardTask::ensure_home(ctx, 4)) {
        return false;
    }

    if (!open_laboratory(ctx)) {
        ctx.log_debug("实验室", "本轮未能定位打开实验室窗口");
        GuardTask::ensure_home(ctx, 2);
        return false;
    }

    cv::Mat frame;
    if (!ctx.capture(frame)) {
        close_active_panel(ctx);
        return false;
    }

    // 1. Lab Assistant boost if enabled
    if (cfg.upgrade.lab_assistant) {
        const RectI top_lab_roi = srect(frame, 140, 70, 1000, 190);
        if (ctx.tap_text(frame, "助手", top_lab_roi, 0.45f, 400) ||
            (ctx.matcher().has_template("lab_assistant") &&
             ctx.tap_template(frame, "lab_assistant", 0.78, {}, 400))) {
            if (ctx.capture(frame)) {
                if (ctx.tap_text(frame, "指派", srect(frame, 260, 260, 760, 340), 0.45f, 350) ||
                    ctx.tap_text(frame, "加速", srect(frame, 260, 260, 760, 340), 0.45f, 350)) {
                    ctx.log_info("实验室", "已指派实验室助手加速当前科技研究");
                }
                close_active_panel(ctx);
                if (!ctx.capture(frame)) return false;
            }
        }
    }

    // 2. Check if research is already running (strict top row + 0/1 vs 1/1 tab badge, or legacy modal header)
    std::set<std::string> active_names;
    if (is_lab_upgrading_frame(ctx, frame, &active_names)) {
        if (store && !acc_key.empty() && !active_names.empty()) {
            store->record_scan_result(acc_key, "lab", {}, active_names, targets, false);
        }
        ctx.log_info("实验室", "实验室当前正在研究中");
        if (cfg.upgrade.use_research_potion) {
            close_active_panel(ctx);
            try_use_potion(ctx, "研究药水", "research_potion");
        } else {
            close_active_panel(ctx);
        }
        return false;
    }

    bool started = false;
    const bool in_drawer = is_right_drawer_open(ctx, frame) ||
        contains_any(ctx.ocr(frame, srect(frame, 932, 4, 344, 70)).full_text, {"军队升级", "建议升级", "其他升级"});
    const RectI items_roi = in_drawer ? srect(frame, 932, 62, 344, 582) : srect(frame, 130, 220, 1020, 410);
    const std::set<std::string> cached_maxed =
        (store && !acc_key.empty()) ? store->get_fresh_maxed_set(acc_key, "lab") : std::set<std::string>{};

    if (in_drawer) {
        std::vector<BuilderRowInfo> scanned_rows;
        std::optional<BuilderRowInfo> chosen;
        int last_page = 0;
        bool reached_bottom = false;
        cv::Mat prev_lab_crop;

        for (int page = 0; page < 10 && !ctx.should_stop(); ++page) {
            if (!ctx.capture(frame)) break;
            cv::Mat cur_lab_crop = Matcher::crop_roi(frame, items_roi);
            if (page > 0 && !prev_lab_crop.empty() && !cur_lab_crop.empty() &&
                Matcher::frame_diff_ratio(prev_lab_crop, cur_lab_crop) < 0.008) {
                reached_bottom = true;
                break;
            }
            last_page = page;
            prev_lab_crop = cur_lab_crop.clone();

            OcrResult items_ocr = ctx.ocr(frame, items_roi);
            auto rows = parse_builder_drawer_rows(frame, items_ocr);
            merge_scanned_rows(scanned_rows, rows, page);

            if (!targets.empty()) {
                const auto partial = select_strict_upgrade_target(
                    targets, scanned_rows, active_names, cached_maxed, {}, false);
                if (partial.action == StrictUpgradeDecision::Action::Upgrade &&
                    all_prior_accounted(targets, partial.target_priority_index,
                                        active_names, cached_maxed)) {
                    chosen = partial.target_row;
                    break;
                }
            } else {
                for (auto& r : rows) {
                    if (r.affordable) {
                        r.page = page;
                        chosen = r;
                        break;
                    }
                }
                if (chosen.has_value()) break;
            }

            if (page < 9) {
                ctx.swipe(sx(frame, 1105), sy(frame, 550), sx(frame, 1105), sy(frame, 210), 300, 14);
                if (!ctx.sleep_interruptible(420)) break;
            }
        }

        StrictUpgradeDecision final_decision;
        if (!targets.empty()) {
            final_decision = select_strict_upgrade_target(
                targets, scanned_rows, active_names, cached_maxed, {}, false);
            if (final_decision.action == StrictUpgradeDecision::Action::Upgrade) {
                chosen = final_decision.target_row;
            } else {
                chosen.reset();
            }
        }

        if (store && !acc_key.empty() && (!scanned_rows.empty() || !active_names.empty() || reached_bottom)) {
            std::vector<std::pair<std::string, int>> seen_pairs;
            seen_pairs.reserve(scanned_rows.size());
            for (const auto& r : scanned_rows) {
                seen_pairs.emplace_back(r.name, r.level);
            }
            store->record_scan_result(
                acc_key, "lab", seen_pairs, active_names, targets, reached_bottom);
        }

        if (!targets.empty() &&
            final_decision.action == StrictUpgradeDecision::Action::WaitForResources) {
            ctx.log_info("实验室",
                         "严格顺序阻塞：队列 #" + std::to_string(final_decision.target_priority_index + 1) +
                             "「" + final_decision.target_queue_name + "」资源不足，等待资源不顺延后续项目");
        } else if (chosen.has_value()) {
            if (chosen->page != last_page) {
                close_active_panel(ctx);
                GuardTask::ensure_home(ctx, 2);
                if (open_laboratory(ctx)) {
                    for (int p = 0; p < chosen->page && !ctx.should_stop(); ++p) {
                        ctx.swipe(sx(frame, 1105), sy(frame, 550), sx(frame, 1105), sy(frame, 210), 300, 14);
                        if (!ctx.sleep_interruptible(420)) break;
                    }
                    if (ctx.capture(frame)) {
                        auto re_rows = parse_builder_drawer_rows(frame, ctx.ocr(frame, items_roi));
                        for (const auto& r : re_rows) {
                            if (r.affordable &&
                                AccountStore::normalize_unit_name(r.name) ==
                                    AccountStore::normalize_unit_name(chosen->name)) {
                                chosen = r;
                                break;
                            }
                        }
                    }
                }
            }
            ctx.tap_random(chosen->center_x, chosen->center_y, 3);
            if (ctx.sleep_interruptible(450) && confirm_upgrade_modal(ctx, chosen->name, false)) {
                ctx.log_info("实验室", "已开始研究「" + chosen->name + "」");
                started = true;
            }
        }
    } else {
        cv::Mat prev_lab_crop;
        for (int page = 0; page < 10 && !ctx.should_stop() && !started; ++page) {
            if (!ctx.capture(frame)) break;
            cv::Mat cur_lab_crop = Matcher::crop_roi(frame, items_roi);
            if (page > 0 && !prev_lab_crop.empty() && !cur_lab_crop.empty() &&
                Matcher::frame_diff_ratio(prev_lab_crop, cur_lab_crop) < 0.008) {
                break;
            }
            prev_lab_crop = cur_lab_crop.clone();

            OcrResult items_ocr = ctx.ocr(frame, items_roi);
            std::optional<OcrLine> chosen_line;
            std::string chosen_name;

            if (!targets.empty()) {
                for (const auto& t : targets) {
                    for (const auto& ln : items_ocr.lines) {
                        if (matches_name(ln.text, t)) {
                            chosen_line = ln;
                            chosen_name = t;
                            break;
                        }
                    }
                    if (chosen_line.has_value()) break;
                }
            } else if (!items_ocr.lines.empty()) {
                for (const auto& ln : items_ocr.lines) {
                    const std::string txt = trim_copy(ln.text);
                    if (txt.size() >= 4 && !contains_any(txt, {"升级", "满级", "大本营"})) {
                        chosen_line = ln;
                        chosen_name = txt;
                        break;
                    }
                }
            }

            if (chosen_line.has_value()) {
                ctx.tap_random(chosen_line->x + chosen_line->w / 2,
                               chosen_line->y + chosen_line->h / 2, 3);
                if (!ctx.sleep_interruptible(450)) break;

                if (ctx.capture(frame)) {
                    const RectI detail_roi = srect(frame, 260, 140, 760, 500);
                    OcrResult detail_ocr = ctx.ocr(frame, detail_roi);
                    if (contains_any(detail_ocr.full_text, {"宝石", "资源不足", "需要大本营"})) {
                        ctx.log_debug("实验室", "科技「" + chosen_name + "」暂不满足升级条件");
                        close_active_panel(ctx);
                    } else {
                        const RectI btn_roi = srect(frame, 420, 430, 440, 200);
                        if (!is_cost_red_unaffordable(frame, btn_roi) &&
                            (ctx.tap_text(frame, "升级", btn_roi, 0.45f, 450) ||
                             ctx.tap_text(frame, "研究", btn_roi, 0.45f, 450))) {
                            ctx.log_info("实验室", "已开始研究「" + chosen_name + "」");
                            started = true;
                            break;
                        } else {
                            close_active_panel(ctx);
                        }
                    }
                }
            }

            if (page < 9 && !started) {
                ctx.swipe(sx(frame, 1020), sy(frame, 420), sx(frame, 260), sy(frame, 420), 320, 14);
                if (!ctx.sleep_interruptible(380)) break;
            }
        }
    }

    close_active_panel(ctx);
    GuardTask::ensure_home(ctx, 2);

    if (started && cfg.upgrade.use_research_potion) {
        try_use_potion(ctx, "研究药水", "research_potion");
    }
    return started;
}

bool upgrade_pets(TaskContext& ctx) {
    if (ctx.should_stop()) return false;

    const VmProfile cfg = ctx.profile();
    if (!cfg.upgrade.pet_enabled) {
        return false;
    }

    // Default 12 pets if list happens to be empty
    std::vector<std::string> pet_list = cfg.upgrade.pet_whitelist;
    if (pet_list.empty()) {
        pet_list = {"莱希", "闪枭", "大牦", "独角", "冰牙", "地兽", "猛蜥", "凤凰", "灵狐", "愤怒水母", "阿啾", "贪婪渡鸦"};
    }

    AccountStore* store = ctx.account_store();
    const std::string acc_key = ctx.active_account_key();
    if (store && !acc_key.empty() &&
        store->are_all_targets_maxed(acc_key, "pets", pet_list)) {
        ctx.log_info("战宠", "当前账号队列内战宠均已缓存满级，跳过本轮战宠扫描");
        return false;
    }

    ctx.set_status("检查战宠升级");
    if (!GuardTask::ensure_home(ctx, 4)) {
        return false;
    }

    if (!open_pet_house(ctx)) {
        ctx.log_debug("战宠", "本轮未能定位打开战宠小屋");
        GuardTask::ensure_home(ctx, 2);
        return false;
    }

    cv::Mat frame;
    if (!ctx.capture(frame)) {
        close_active_panel(ctx);
        return false;
    }

    std::set<std::string> active_names;
    if (is_pet_house_upgrading_frame(ctx, frame, &active_names)) {
        if (store && !acc_key.empty() && !active_names.empty()) {
            store->record_scan_result(acc_key, "pets", {}, active_names, pet_list, false);
        }
        ctx.log_info("战宠", "战宠小屋当前已有战宠正在升级");
        if (cfg.upgrade.use_pet_potion) {
            close_active_panel(ctx);
            try_use_potion(ctx, "战宠药水", "pet_potion");
        } else {
            close_active_panel(ctx);
        }
        return false;
    }

    bool started = false;
    const bool in_pet_drawer = is_right_drawer_open(ctx, frame) ||
        contains_any(ctx.ocr(frame, srect(frame, 932, 4, 344, 70)).full_text, {"英雄战宠", "战宠"});
    const RectI cards_roi = in_pet_drawer ? srect(frame, 932, 62, 344, 582) : srect(frame, 120, 200, 1040, 440);
    const std::set<std::string> cached_maxed =
        (store && !acc_key.empty()) ? store->get_fresh_maxed_set(acc_key, "pets") : std::set<std::string>{};

    if (in_pet_drawer) {
        std::vector<BuilderRowInfo> scanned_rows;
        std::optional<BuilderRowInfo> chosen;
        int last_page = 0;
        bool reached_bottom = false;
        cv::Mat prev_pet_crop;

        for (int page = 0; page < 4 && !ctx.should_stop(); ++page) {
            if (!ctx.capture(frame)) break;
            cv::Mat cur_pet_crop = Matcher::crop_roi(frame, cards_roi);
            if (page > 0 && !prev_pet_crop.empty() && !cur_pet_crop.empty() &&
                Matcher::frame_diff_ratio(prev_pet_crop, cur_pet_crop) < 0.008) {
                reached_bottom = true;
                break;
            }
            last_page = page;
            prev_pet_crop = cur_pet_crop.clone();

            auto rows = scan_pet_drawer_rows(ctx, frame, cards_roi);
            merge_scanned_rows(scanned_rows, rows, page);

            const auto partial = select_strict_upgrade_target(
                pet_list, scanned_rows, active_names, cached_maxed, {}, false);
            if (partial.action == StrictUpgradeDecision::Action::Upgrade &&
                all_prior_accounted(pet_list, partial.target_priority_index,
                                    active_names, cached_maxed)) {
                chosen = partial.target_row;
                break;
            }

            if (page < 3) {
                ctx.swipe(sx(frame, 1105), sy(frame, 550), sx(frame, 1105), sy(frame, 210), 300, 14);
                if (!ctx.sleep_interruptible(400)) break;
            }
        }

        const auto final_decision = select_strict_upgrade_target(
            pet_list, scanned_rows, active_names, cached_maxed, {}, false);
        if (final_decision.action == StrictUpgradeDecision::Action::Upgrade) {
            chosen = final_decision.target_row;
        } else {
            chosen.reset();
        }

        if (store && !acc_key.empty() && (!scanned_rows.empty() || !active_names.empty() || reached_bottom)) {
            std::vector<std::pair<std::string, int>> seen_pairs;
            seen_pairs.reserve(scanned_rows.size());
            for (const auto& r : scanned_rows) {
                seen_pairs.emplace_back(r.name, r.level);
            }
            store->record_scan_result(
                acc_key, "pets", seen_pairs, active_names, pet_list, reached_bottom);
        }

        if (final_decision.action == StrictUpgradeDecision::Action::WaitForResources) {
            ctx.log_info("战宠",
                         "严格顺序阻塞：战宠队列 #" + std::to_string(final_decision.target_priority_index + 1) +
                             "「" + final_decision.target_queue_name + "」资源不足，等待资源不顺延后续战宠");
        } else if (chosen.has_value()) {
            if (chosen->page != last_page) {
                close_active_panel(ctx);
                GuardTask::ensure_home(ctx, 2);
                if (open_pet_house(ctx)) {
                    for (int p = 0; p < chosen->page && !ctx.should_stop(); ++p) {
                        ctx.swipe(sx(frame, 1105), sy(frame, 550), sx(frame, 1105), sy(frame, 210), 300, 14);
                        if (!ctx.sleep_interruptible(400)) break;
                    }
                    if (ctx.capture(frame)) {
                        auto re_rows = scan_pet_drawer_rows(ctx, frame, cards_roi);
                        for (const auto& r : re_rows) {
                            if (r.affordable &&
                                AccountStore::normalize_unit_name(r.name) ==
                                    AccountStore::normalize_unit_name(chosen->name)) {
                                chosen = r;
                                break;
                            }
                        }
                    }
                }
            }
            ctx.tap_random(chosen->center_x, chosen->center_y, 3);
            if (ctx.sleep_interruptible(450) && confirm_upgrade_modal(ctx, chosen->name, false)) {
                ctx.log_info("战宠", "已开始升级战宠「" + chosen->name + "」");
                started = true;
            }
        }
    } else {
        cv::Mat prev_pet_crop;
        for (int page = 0; page < 4 && !ctx.should_stop() && !started; ++page) {
            if (!ctx.capture(frame)) break;
            cv::Mat cur_pet_crop = Matcher::crop_roi(frame, cards_roi);
            if (page > 0 && !prev_pet_crop.empty() && !cur_pet_crop.empty() &&
                Matcher::frame_diff_ratio(prev_pet_crop, cur_pet_crop) < 0.008) {
                break;
            }
            prev_pet_crop = cur_pet_crop.clone();

            OcrResult cards_ocr = ctx.ocr(frame, cards_roi);
            for (const auto& pet : pet_list) {
                for (const auto& ln : cards_ocr.lines) {
                    if (!matches_name(ln.text, pet)) continue;

                    ctx.tap_random(ln.x + ln.w / 2, ln.y + ln.h / 2, 3);
                    if (!ctx.sleep_interruptible(450)) break;

                    if (!ctx.capture(frame)) break;
                    const RectI detail_roi = srect(frame, 260, 140, 760, 500);
                    OcrResult detail_ocr = ctx.ocr(frame, detail_roi);
                    if (contains_any(detail_ocr.full_text, {"宝石", "资源不足", "已满级", "解锁"})) {
                        close_active_panel(ctx);
                        continue;
                    }

                    const RectI btn_roi = srect(frame, 420, 440, 440, 200);
                    if (!is_cost_red_unaffordable(frame, btn_roi) &&
                        ctx.tap_text(frame, "升级", btn_roi, 0.45f, 450)) {
                        ctx.log_info("战宠", "已开始升级战宠「" + pet + "」");
                        started = true;
                        break;
                    }
                    close_active_panel(ctx);
                }
                if (started) break;
            }

            if (!started && page < 2) {
                ctx.swipe(sx(frame, 1000), sy(frame, 410), sx(frame, 280), sy(frame, 410), 320, 14);
                if (!ctx.sleep_interruptible(380)) break;
            }
        }
    }

    close_active_panel(ctx);
    GuardTask::ensure_home(ctx, 2);

    if (started && cfg.upgrade.use_pet_potion) {
        try_use_potion(ctx, "战宠药水", "pet_potion");
    }
    return started;
}

bool upgrade_walls(TaskContext& ctx) {
    if (ctx.should_stop()) return false;

    const VmProfile cfg = ctx.profile();
    if (!cfg.upgrade.wall_enabled) {
        return false;
    }

    if (!GuardTask::ensure_home(ctx, 4)) {
        return false;
    }

    ResourceSnapshot res;
    if (!GuardTask::read_home_resources(ctx, res)) {
        res = ctx.last_resources();
    }

    const int threshold = std::clamp(cfg.upgrade.wall_resource_threshold_pct, 10, 100);
    const bool gold_ready = (res.gold_pct >= threshold);
    const bool elixir_ready = (res.elixir_pct >= threshold);

    if (!gold_ready && !elixir_ready) {
        ctx.log_debug("刷墙", "金/水比例未达到刷墙阈值 (" + std::to_string(threshold) + "%)，暂不刷墙");
        return false;
    }

    cv::Mat frame;
    if (!ctx.capture(frame)) return false;

    int free_builders = 0;
    int total_builders = 0;
    if (read_builder_counts(ctx, frame, free_builders, total_builders) && free_builders <= 0) {
        ctx.log_debug("刷墙", "无空闲建筑工人，无法刷墙");
        return false;
    }

    ctx.set_status("主村庄刷墙中");
    int upgraded_count = 0;
    constexpr int kMaxWallsPerCycle = 5;

    for (int iter = 0; iter < kMaxWallsPerCycle && !ctx.should_stop(); ++iter) {
        if (!open_builder_dropdown(ctx, frame)) {
            break;
        }

        bool found_wall = false;
        for (int page = 0; page < 3 && !ctx.should_stop(); ++page) {
            if (!ctx.capture(frame)) break;
            const RectI list_roi = srect(frame, 932, 72, 344, 576);
            OcrResult list_ocr = ctx.ocr(frame, list_roi);
            auto rows = parse_builder_dropdown_rows(frame, list_ocr);

            for (const auto& row : rows) {
                if (row.is_wall && row.affordable) {
                    ctx.tap_random(row.center_x, row.center_y, 3);
                    if (!ctx.sleep_interruptible(600)) break;
                    found_wall = true;
                    break;
                }
            }
            if (found_wall) break;

            if (page < 2) {
                ctx.swipe(sx(frame, 1105), sy(frame, 550), sx(frame, 1105), sy(frame, 210), 280, 12);
                if (!ctx.sleep_interruptible(350)) break;
            }
        }

        if (!found_wall) {
            GuardTask::ensure_home(ctx, 2);
            break;
        }

        if (!ctx.capture(frame)) break;
        const RectI bottom_bar = srect(frame, 180, 540, 920, 175);
        OcrResult bar_ocr = ctx.ocr(frame, bottom_bar);

        // Prefer upgrading with whichever resource is >= threshold (gold or elixir)
        bool tapped_wall_btn = false;
        if (elixir_ready) {
            for (const auto& ln : bar_ocr.lines) {
                if (contains_any(ln.text, {"圣水", "升级"})) {
                    ctx.tap_random(ln.x + ln.w / 2, ln.y + ln.h / 2, 3);
                    tapped_wall_btn = true;
                    break;
                }
            }
        }
        if (!tapped_wall_btn && gold_ready) {
            for (const auto& ln : bar_ocr.lines) {
                if (contains_any(ln.text, {"金币", "升级"})) {
                    ctx.tap_random(ln.x + ln.w / 2, ln.y + ln.h / 2, 3);
                    tapped_wall_btn = true;
                    break;
                }
            }
        }
        if (!tapped_wall_btn) {
            tapped_wall_btn = ctx.tap_text(frame, "升级", bottom_bar, 0.45f, 450);
        } else {
            ctx.sleep_interruptible(450);
        }

        if (!tapped_wall_btn) {
            GuardTask::ensure_home(ctx, 2);
            break;
        }

        // Confirm modal if shown (single wall upgrade usually asks confirm or executes directly)
        if (ctx.capture(frame)) {
            const OcrResult full_mod = ctx.ocr(frame, srect(frame, 340, 40, 820, 640));
            const bool has_magic_opt = contains_any(full_mod.full_text, {"之锤", "之书", "建筑之锤", "魔法物品"});
            const RectI confirm_roi = has_magic_opt
                ? srect(frame, 795, 520, 220, 160)
                : srect(frame, 340, 380, 600, 240);
            OcrResult mod_ocr = ctx.ocr(frame, confirm_roi);
            if (!contains_any(mod_ocr.full_text, {"宝石", "资源不足", "之锤", "之书", "建筑之锤"}) &&
                !is_cost_red_unaffordable(frame, confirm_roi)) {
                ctx.tap_text(frame, "升级", confirm_roi, 0.45f, 350) ||
                    ctx.tap_text(frame, "确认", confirm_roi, 0.45f, 350);
            }
        }

        ++upgraded_count;
        ctx.log_info("刷墙", "已升级第 " + std::to_string(upgraded_count) + " 块城墙");

        // Re-check resources before continuing
        ResourceSnapshot updated;
        if (GuardTask::read_home_resources(ctx, updated)) {
            ctx.update_resources(updated);
            if (updated.gold_pct < threshold && updated.elixir_pct < threshold) {
                break;
            }
        }
    }

    GuardTask::ensure_home(ctx, 2);
    if (upgraded_count > 0) {
        ctx.log_info("刷墙", "本轮刷墙结束，共升级 " + std::to_string(upgraded_count) + " 块城墙");
        return true;
    }
    return false;
}

std::vector<BuilderRowInfo> parse_builder_drawer_rows(const cv::Mat& frame, const OcrResult& drawer_ocr) {
    const int min_row_y = sy(frame, 68);
    const int max_row_y = sy(frame, 650);
    const int name_max_x = sx(frame, 1140);
    const int cost_min_x = sx(frame, 1140);
    const int max_dy_cost = sy(frame, 44);
    const int min_dy_cost = -sy(frame, 12);

    auto contains_digit = [](const std::string& s) {
        for (char c : s) {
            if (c >= '0' && c <= '9') return true;
        }
        return false;
    };
    auto parse_badge_level = [](const std::string& s) -> int {
        if (s.empty() || s.size() > 3) return 0;
        for (unsigned char c : s) {
            if (c < '0' || c > '9') return 0;
        }
        try {
            const int v = std::stoi(s);
            return (v >= 1 && v <= 120) ? v : 0;
        } catch (...) {
            return 0;
        }
    };

    struct LevelBadge {
        int cy = 0;
        int level = 0;
    };

    // Identify cost lines on the right side, level badges on bottom-left of icons, and item names
    std::vector<OcrLine> cost_lines;
    std::vector<OcrLine> name_lines;
    std::vector<LevelBadge> level_badges;
    for (const auto& ln : drawer_ocr.lines) {
        const std::string t = trim_copy(ln.text);
        if (t.empty()) continue;
        const int cy = ln.y + ln.h / 2;
        if (cy < min_row_y || cy > max_row_y) continue;

        if (ln.x >= sx(frame, 920) && ln.x + ln.w <= sx(frame, 1020)) {
            const int lvl = parse_badge_level(t);
            if (lvl > 0) {
                level_badges.push_back(LevelBadge{cy, lvl});
                continue;
            }
        }

        if (t.size() < 2) continue;

        const bool is_timer_only = contains_digit(t) && contains_any(t, {"天", "小时", "分钟", "秒"});
        if (ln.x + ln.w >= sx(frame, 1150) &&
            !is_timer_only &&
            (contains_digit(t) || t.find("免费") != std::string::npos)) {
            cost_lines.push_back(ln);
        } else if (ln.x >= sx(frame, 935) && ln.x < name_max_x && !is_timer_only) {
            // Skip drawer headers, active/banner text, and descriptive flavor sentences
            if (t == "新" || t.size() < 4 ||
                contains_any(t, {"建筑和英雄", "军队升级", "英雄装备", "英雄战宠",
                                 "建议升级", "其他升级", "推荐升级", "升级建议",
                                 "建筑工人", "工人空闲", "临时工人", "排队建造",
                                 "正在升级", "未指派", "未装备", "暂无"})) {
                continue;
            }
            if (t.find("，") != std::string::npos || t.find("。") != std::string::npos || t.size() > 26) {
                continue;
            }
            name_lines.push_back(ln);
        }
    }

    std::sort(name_lines.begin(), name_lines.end(), [](const OcrLine& a, const OcrLine& b) {
        return a.y < b.y;
    });

    std::vector<BuilderRowInfo> rows;
    for (const auto& nln : name_lines) {
        const int ny = nln.y + nln.h / 2;
        // Find the closest cost line belonging to this item card (same row or just below name)
        const OcrLine* best_cost = nullptr;
        int best_dist = 999999;
        for (const auto& cln : cost_lines) {
            const int cy = cln.y + cln.h / 2;
            const int dy = cy - ny;
            if (dy >= min_dy_cost && dy <= max_dy_cost) {
                const int d = std::abs(dy);
                if (d < best_dist) {
                    best_dist = d;
                    best_cost = &cln;
                }
            }
        }
        if (!best_cost) {
            continue;
        }

        const std::string clean_name = AccountStore::normalize_unit_name(trim_copy(nln.text));
        BuilderRowInfo row;
        row.name = clean_name.empty() ? trim_copy(nln.text) : clean_name;
        row.raw_text = trim_copy(nln.text) + " " + trim_copy(best_cost->text);
        row.center_x = sx(frame, 1085);
        row.center_y = ny;
        row.is_supercharge = (row.raw_text.find("充能") != std::string::npos);
        row.is_wall = (row.raw_text.find("城墙") != std::string::npos);

        int best_lvl = 0;
        int best_lvl_dist = 999999;
        for (const auto& lb : level_badges) {
            const int dy = lb.cy - ny;
            if (dy >= -sy(frame, 10) && dy <= sy(frame, 50)) {
                const int d = std::abs(dy);
                if (d < best_lvl_dist) {
                    best_lvl_dist = d;
                    best_lvl = lb.level;
                }
            }
        }
        row.level = best_lvl;

        const int rx1 = std::clamp(std::max(cost_min_x, best_cost->x), 0, frame.cols - 1);
        const int rx2 = std::clamp(std::min(best_cost->x + best_cost->w + sx(frame, 2), sx(frame, 1240)),
                                   rx1 + 1, frame.cols);
        RectI cost_roi{
            rx1,
            std::max(0, best_cost->y - 2),
            std::max(12, rx2 - rx1),
            std::max(12, best_cost->h + 4)
        };
        row.affordable = !is_cost_red_unaffordable(frame, cost_roi);
        rows.push_back(std::move(row));
    }
    return rows;
}

std::set<std::string> parse_active_drawer_names(const cv::Mat& frame, const OcrResult& drawer_ocr) {
    std::set<std::string> active;
    if (frame.empty()) return active;

    const int min_row_y = sy(frame, 50);
    const int max_row_y = sy(frame, 650);
    const int name_max_x = sx(frame, 1150);

    auto contains_digit = [](const std::string& s) {
        for (char c : s) {
            if (c >= '0' && c <= '9') return true;
        }
        return false;
    };

    std::vector<OcrLine> cost_lines;
    std::vector<OcrLine> timer_lines;
    std::vector<OcrLine> candidates;

    auto is_ignored_active_label = [](const std::string& t) {
        if (t == "新" || t.size() < 4 ||
            contains_any(t, {"建筑和英雄", "军队升级", "英雄装备", "英雄战宠",
                             "建议升级", "其他升级", "推荐升级", "升级建议",
                             "建筑工人", "工人空闲", "临时工人", "排队建造",
                             "正在升级", "未指派", "未装备", "暂无", "全部完成"})) {
            return true;
        }
        if (t.find("，") != std::string::npos || t.find("。") != std::string::npos || t.size() > 26) {
            return true;
        }
        for (unsigned char c : t) {
            if (c < '0' || c > '9') return false;
        }
        return true;
    };

    for (const auto& ln : drawer_ocr.lines) {
        const std::string t = trim_copy(ln.text);
        if (t.size() < 2) continue;
        const int cy = ln.y + ln.h / 2;
        if (cy < min_row_y || cy > max_row_y) continue;

        const bool is_timer = contains_digit(t) && contains_any(t, {"天", "小时", "分钟", "秒"});
        if (is_timer) {
            timer_lines.push_back(ln);
            const size_t first_digit = t.find_first_of("0123456789");
            if (first_digit != std::string::npos && first_digit >= 4) {
                const std::string prefix = trim_copy(t.substr(0, first_digit));
                if (!is_ignored_active_label(prefix)) {
                    const std::string norm = AccountStore::normalize_unit_name(prefix);
                    if (!norm.empty()) active.insert(norm);
                }
            }
            continue;
        }
        if (ln.x + ln.w >= sx(frame, 1150) &&
            (contains_digit(t) || t.find("免费") != std::string::npos)) {
            cost_lines.push_back(ln);
            continue;
        }
        if (ln.x >= sx(frame, 925) && ln.x < name_max_x && !is_ignored_active_label(t)) {
            candidates.push_back(ln);
        }
    }

    for (const auto& cand : candidates) {
        const int ny = cand.y + cand.h / 2;

        bool has_cost = false;
        for (const auto& cln : cost_lines) {
            const int dy = (cln.y + cln.h / 2) - ny;
            if (dy >= -sy(frame, 12) && dy <= sy(frame, 44)) {
                has_cost = true;
                break;
            }
        }
        if (has_cost) continue;

        bool has_timer = false;
        for (const auto& tln : timer_lines) {
            const int dy = (tln.y + tln.h / 2) - ny;
            if (dy >= -sy(frame, 14) && dy <= sy(frame, 44)) {
                has_timer = true;
                break;
            }
        }

        const int rx = std::clamp(sx(frame, 932), 0, std::max(0, frame.cols - 2));
        const int ry = std::clamp(ny - sy(frame, 12), 0, std::max(0, frame.rows - 2));
        const int rw = std::clamp(sx(frame, 344), 1, frame.cols - rx);
        const int rh = std::clamp(sy(frame, 52), 1, frame.rows - ry);
        const double green_ratio = Matcher::color_ratio_hsv(
            frame, RectI{rx, ry, rw, rh}, cv::Scalar(35, 75, 65), cv::Scalar(85, 255, 255));

        if (has_timer || green_ratio > 0.03) {
            const std::string norm = AccountStore::normalize_unit_name(trim_copy(cand.text));
            if (!norm.empty()) {
                active.insert(norm);
            }
        }
    }

    return active;
}

StrictUpgradeDecision select_strict_upgrade_target(
    const std::vector<std::string>& priority_list,
    const std::vector<BuilderRowInfo>& scanned_rows,
    const std::set<std::string>& active_upgrading_names,
    const std::set<std::string>& cached_maxed_names,
    const std::set<std::string>& attempted_names,
    bool allow_supercharge) {
    StrictUpgradeDecision out;
    for (size_t i = 0; i < priority_list.size(); ++i) {
        const std::string& target = priority_list[i];
        if (target.empty()) continue;

        bool saw_matching_row = false;
        const BuilderRowInfo* first_affordable = nullptr;
        const BuilderRowInfo* first_unaffordable = nullptr;

        for (const auto& row : scanned_rows) {
            if (row.is_wall) continue;
            if (row.is_supercharge && !allow_supercharge) continue;
            if (attempted_names.contains(row.name)) continue;

            if (matches_name(row.name, target) || matches_name(row.raw_text, target)) {
                saw_matching_row = true;
                if (row.affordable) {
                    if (!first_affordable) first_affordable = &row;
                } else {
                    if (!first_unaffordable) first_unaffordable = &row;
                }
            }
        }

        if (saw_matching_row) {
            if (first_affordable) {
                out.action = StrictUpgradeDecision::Action::Upgrade;
                out.target_row = *first_affordable;
                out.target_priority_index = static_cast<int>(i);
                out.target_queue_name = target;
                return out;
            }
            // Target is upgradable in drawer, but cost is red -> block strictly!
            out.action = StrictUpgradeDecision::Action::WaitForResources;
            if (first_unaffordable) out.target_row = *first_unaffordable;
            out.target_priority_index = static_cast<int>(i);
            out.target_queue_name = target;
            return out;
        }

        // Absent from upgradable list (either currently upgrading, cached maxed, or not present)
        (void)active_upgrading_names;
        (void)cached_maxed_names;
    }

    return out;
}

bool is_pet_house_upgrading_frame(TaskContext& ctx,
                                  const cv::Mat& frame,
                                  std::set<std::string>* out_active_names) {
    return detect_single_slot_drawer_busy(ctx, frame, true, out_active_names);
}

bool is_lab_upgrading_frame(TaskContext& ctx,
                            const cv::Mat& frame,
                            std::set<std::string>* out_active_names) {
    return detect_single_slot_drawer_busy(ctx, frame, false, out_active_names);
}

std::vector<BuilderRowInfo> scan_pet_drawer_rows(TaskContext& ctx,
                                                 const cv::Mat& frame,
                                                 const RectI& cards_roi) {
    const OcrResult cards_ocr = ctx.ocr(frame, cards_roi);
    std::vector<BuilderRowInfo> rows = parse_builder_drawer_rows(frame, cards_ocr);
    if (frame.empty()) {
        return rows;
    }

    const double top_green = Matcher::color_ratio_hsv(
        frame, srect(frame, 932, 52, 344, 42), cv::Scalar(35, 85, 70), cv::Scalar(85, 255, 255));

    // Enhance & backfill pet rows using exact pet-name templates from reference helper
    const RectI name_search_roi{
        sx(frame, 1010),
        cards_roi.y,
        std::max(1, sx(frame, 118)),
        cards_roi.h
    };
    for (const char* pet : canonical_pet_names()) {
        const MatchResult m = find_scaled_template(
            ctx, frame, std::string("pet_name_") + pet, 0.88, name_search_roi);
        if (!m.found) {
            continue;
        }
        if (m.y < sy(frame, 92) && top_green >= 0.12) {
            continue; // Active green upgrade bar at top, not an upgradable card
        }

        // Skip locked pets ("未解锁" icon or "需要X级战宠小屋")
        const RectI icon_roi{
            sx(frame, 936),
            std::max(0, m.y - sy(frame, 12)),
            std::max(1, sx(frame, 96)),
            std::max(1, sy(frame, 56))
        };
        if (find_scaled_template(ctx, frame, "pet_locked_icon", 0.82, icon_roi).found) {
            continue;
        }
        bool locked_by_text = false;
        for (const auto& ln : cards_ocr.lines) {
            const int lcy = ln.y + ln.h / 2;
            if (std::abs(lcy - (m.y + sy(frame, 18))) <= sy(frame, 26) &&
                contains_any(ln.text, {"解锁", "战宠小屋", "需要"})) {
                locked_by_text = true;
                break;
            }
        }
        if (locked_by_text) {
            continue;
        }

        const RectI cost_roi{
            sx(frame, 1145),
            m.y + sy(frame, 16),
            std::max(12, sx(frame, 97)),
            std::max(12, sy(frame, 26))
        };
        if (!has_cost_digits_in_roi(frame, cost_roi)) {
            continue;
        }

        const bool affordable = !is_cost_red_unaffordable(frame, cost_roi);
        const int card_cy = m.y + sy(frame, 18);

        bool matched_existing = false;
        for (auto& r : rows) {
            if (std::abs(r.center_y - card_cy) <= sy(frame, 26)) {
                r.name = pet;
                r.center_x = sx(frame, 1085);
                r.center_y = card_cy;
                r.affordable = affordable;
                matched_existing = true;
                break;
            }
        }
        if (!matched_existing) {
            BuilderRowInfo row;
            row.name = pet;
            row.raw_text = pet;
            row.center_x = sx(frame, 1085);
            row.center_y = card_cy;
            row.affordable = affordable;
            for (const auto& ln : cards_ocr.lines) {
                if (ln.x >= sx(frame, 920) && ln.x + ln.w <= sx(frame, 1020)) {
                    const std::string t = trim_copy(ln.text);
                    if (!t.empty() && t.size() <= 3 &&
                        std::all_of(t.begin(), t.end(), [](unsigned char c) { return std::isdigit(c) != 0; })) {
                        const int dy = (ln.y + ln.h / 2) - m.y;
                        if (dy >= -sy(frame, 6) && dy <= sy(frame, 48)) {
                            try {
                                const int v = std::stoi(t);
                                if (v >= 1 && v <= 120) row.level = v;
                            } catch (...) {}
                        }
                    }
                }
            }
            rows.push_back(std::move(row));
        }
    }

    std::sort(rows.begin(), rows.end(), [](const BuilderRowInfo& a, const BuilderRowInfo& b) {
        return a.center_y < b.center_y;
    });
    return rows;
}

bool matches_upgrade_name(const std::string& ocr_text, const std::string& pattern) {
    return matches_name(ocr_text, pattern);
}

void reset_vm_upgrade_throttle(int vm_id) {
    std::lock_guard<std::mutex> lock(g_throttle_mutex);
    g_throttles.erase(vm_id);
}

} // namespace UpgradeTask
} // namespace coca
