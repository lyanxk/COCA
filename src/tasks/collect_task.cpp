#include "tasks/tasks.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include <opencv2/imgproc.hpp>

namespace coca {
namespace CollectTask {

namespace {

constexpr int kRefWidth = 1280;
constexpr int kRefHeight = 720;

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

struct VmDailyThrottle {
    std::chrono::steady_clock::time_point last_resources{};
    std::chrono::steady_clock::time_point last_treasury{};
    std::chrono::steady_clock::time_point last_alchemist{};
    std::chrono::steady_clock::time_point last_capital{};
    std::chrono::steady_clock::time_point last_periodic{};
    std::chrono::steady_clock::time_point last_clan_games{};
};

std::mutex g_daily_mutex;
std::map<int, VmDailyThrottle> g_daily_throttles;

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

bool close_active_panel(TaskContext& ctx) {
    for (int i = 0; i < 3; ++i) {
        cv::Mat frame;
        if (!ctx.capture(frame) || frame.empty()) {
            break;
        }
        if (GuardTask::detect_screen(ctx, frame) == GuardTask::ScreenState::HomeVillage) {
            return true;
        }
        if (auto rx = GuardTask::find_top_right_red_close_x(frame)) {
            ctx.tap_random(rx->first, rx->second, 3);
            ctx.sleep_interruptible(450);
            continue;
        }
        if (GuardTask::close_popups(ctx, frame)) {
            continue;
        }
        ctx.press_back();
        ctx.sleep_interruptible(350);
    }
    return GuardTask::ensure_home(ctx, 2);
}

// Detect collector bubble centers via HSV color clustering inside the central village ROI
std::vector<cv::Point> detect_resource_bubble_points(const cv::Mat& frame,
                                                     const RectI& search_roi,
                                                     int max_points = 12) {
    std::vector<cv::Point> pts;
    cv::Mat crop = Matcher::crop_roi(frame, search_roi);
    if (crop.empty()) return pts;

    cv::Mat hsv;
    cv::cvtColor(crop, hsv, cv::COLOR_BGR2HSV);

    // 1. Gold coin bubble (bright saturated yellow-gold)
    cv::Mat mask_gold;
    cv::inRange(hsv, cv::Scalar(18, 150, 175), cv::Scalar(34, 255, 255), mask_gold);

    // 2. Elixir drop bubble (bright magenta/pink)
    cv::Mat mask_elixir;
    cv::inRange(hsv, cv::Scalar(142, 120, 150), cv::Scalar(168, 255, 255), mask_elixir);

    // Filter contours of each type so only bubbles surrounded by a white/cream teardrop rim pass
    cv::Mat mask_cream_rim;
    cv::inRange(hsv, cv::Scalar(0, 0, 185), cv::Scalar(180, 65, 255), mask_cream_rim);

    auto filter_cream_rim = [&](const cv::Mat& src_mask, double min_area, double max_area, double min_rim) {
        std::vector<std::vector<cv::Point>> cs;
        cv::findContours(src_mask, cs, cv::RETR_EXTERNAL, cv::CHAIN_APPROX_SIMPLE);
        cv::Mat out = cv::Mat::zeros(crop.size(), CV_8UC1);
        for (const auto& c : cs) {
            const double area = cv::contourArea(c);
            if (area < min_area || area > max_area) continue;
            cv::Rect br = cv::boundingRect(c);
            const double asp = static_cast<double>(br.width) / std::max(1, br.height);
            if (asp < 0.45 || asp > 2.2) continue;
            cv::Rect rim = (br + cv::Point(-6, -6) + cv::Size(12, 12)) & cv::Rect(0, 0, crop.cols, crop.rows);
            if (rim.area() <= 0) continue;
            const double rim_ratio = static_cast<double>(cv::countNonZero(mask_cream_rim(rim))) /
                                     static_cast<double>(rim.area());
            if (rim_ratio >= min_rim) {
                cv::drawContours(out, std::vector<std::vector<cv::Point>>{c}, -1, cv::Scalar(255), -1);
            }
        }
        return out;
    };

    // 3. Dark Elixir bubble (dark charcoal droplet S<80,V<65 inside a bright cream/white border)
    cv::Mat mask_dark_core;
    cv::inRange(hsv, cv::Scalar(0, 0, 0), cv::Scalar(180, 80, 65), mask_dark_core);

    cv::Mat combined = filter_cream_rim(mask_gold, 45.0, 1200.0, 0.14) |
                       filter_cream_rim(mask_elixir, 45.0, 1200.0, 0.14) |
                       filter_cream_rim(mask_dark_core, 35.0, 260.0, 0.14);
    cv::Mat kernel = cv::getStructuringElement(cv::MORPH_ELLIPSE, cv::Size(5, 5));
    cv::morphologyEx(combined, combined, cv::MORPH_CLOSE, kernel);

    std::vector<std::vector<cv::Point>> contours;
    cv::findContours(combined, contours, cv::RETR_EXTERNAL, cv::CHAIN_APPROX_SIMPLE);

    // Exclude top-right resource bar & bottom-right shop/builder HUD overlap
    const int hud_top_right_x = sx(frame, 955);
    const int hud_top_right_y = sy(frame, 175);
    const int hud_bot_right_x = sx(frame, 1080);
    const int hud_bot_right_y = sy(frame, 420);

    // Sort larger candidate icons first while filtering tiny noise and huge UI bars
    struct Cand {
        double area;
        cv::Point pt;
    };
    std::vector<Cand> cands;
    const double min_area = 65.0;
    const double max_area = 2400.0;
    for (const auto& c : contours) {
        const double area = cv::contourArea(c);
        if (area < min_area || area > max_area) continue;
        cv::Rect br = cv::boundingRect(c);
        // Collector bubbles are roughly square/round
        const double aspect = static_cast<double>(br.width) / std::max(1, br.height);
        if (aspect < 0.45 || aspect > 2.2) continue;

        cv::Point center(search_roi.x + br.x + br.width / 2,
                         search_roi.y + br.y + br.height / 2);
        if (center.x >= hud_top_right_x && center.y <= hud_top_right_y) continue;
        if (center.x >= hud_bot_right_x && center.y >= hud_bot_right_y) continue;

        // Deduplicate nearby detections
        bool near_existing = false;
        for (const auto& existing : cands) {
            if (std::hypot(existing.pt.x - center.x, existing.pt.y - center.y) < 38.0) {
                near_existing = true;
                break;
            }
        }
        if (!near_existing) {
            cands.push_back({area, center});
        }
    }

    std::sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) {
        return a.area > b.area;
    });
    for (size_t i = 0; i < cands.size() && static_cast<int>(i) < max_points; ++i) {
        pts.push_back(cands[i].pt);
    }
    return pts;
}

bool open_helper_hut(TaskContext& ctx) {
    cv::Mat frame;
    if (!ctx.capture(frame)) return false;

    auto hut_match = ctx.matcher().find_template_variants(
        frame, "helper_hut", 0.78, srect(frame, 180, 100, 920, 440));
    if (hut_match.found) {
        ctx.tap_random(hut_match.center_x(), hut_match.center_y(), 4);
        if (!ctx.sleep_interruptible(450)) return false;
        if (ctx.capture(frame)) {
            const RectI bar_roi = srect(frame, 180, 500, 920, 200);
            if (ctx.tap_text(frame, "管理", bar_roi, 0.45f, 450) ||
                ctx.tap_text(frame, "帮手", bar_roi, 0.45f, 450)) {
                return true;
            }
            const OcrResult bar_ocr = ctx.ocr(frame, bar_roi);
            if (contains_any(bar_ocr.full_text, {"帮手小屋", "炼金术士", "建筑工人学徒", "需等待"})) {
                // 4-card Helper Hut bar (3rd card is Alchemist at ~(776, 560))
                if (!ctx.tap_text(frame, "炼金术士", bar_roi, 0.45f, 450)) {
                    ctx.tap_random(sx(frame, 776), sy(frame, 560), 4);
                    ctx.sleep_interruptible(450);
                }
                return true;
            }
            if (contains_any(ctx.ocr(frame, srect(frame, 200, 50, 880, 200)).full_text,
                             {"帮手小屋", "炼金术士", "建筑工人学徒", "可转换的资源数量上限"})) {
                return true;
            }
        }
    }

    if (ctx.tap_text(frame, "帮手小屋", srect(frame, 120, 80, 1040, 520), 0.45f, 450) ||
        ctx.tap_text(frame, "炼金术士", srect(frame, 120, 80, 1040, 520), 0.45f, 450)) {
        if (ctx.capture(frame)) {
            const RectI bar_roi = srect(frame, 180, 500, 920, 200);
            ctx.tap_text(frame, "管理", bar_roi, 0.45f, 450);
            if (ctx.capture(frame)) {
                const OcrResult bar_ocr = ctx.ocr(frame, bar_roi);
                if (contains_any(bar_ocr.full_text, {"帮手小屋", "需等待", "炼金术士"})) {
                    if (!ctx.tap_text(frame, "炼金术士", bar_roi, 0.45f, 450)) {
                        ctx.tap_random(sx(frame, 776), sy(frame, 560), 4);
                        ctx.sleep_interruptible(450);
                    }
                    return true;
                }
                if (contains_any(ctx.ocr(frame, srect(frame, 180, 40, 920, 220)).full_text,
                                 {"帮手", "炼金", "学徒", "助手", "可转换的资源数量上限"})) {
                    return true;
                }
            }
        }
    }
    return false;
}

// Parse current/target Clan Games points like "4000/10000" or "4,000"
std::optional<int> parse_clan_games_points(const std::string& text) {
    const size_t slash = text.find('/');
    if (slash != std::string::npos && slash > 0) {
        if (auto v = OcrEngine::parse_integer(text.substr(0, slash))) {
            return static_cast<int>(*v);
        }
    }
    if (auto v = OcrEngine::parse_integer(text)) {
        if (*v >= 0 && *v <= 50000) {
            return static_cast<int>(*v);
        }
    }
    return std::nullopt;
}

bool is_builder_base_clan_game_task(const std::string& text) {
    static const std::vector<std::string> kBuilderKeywords = {
        "建筑大师", "夜世界", "对抗赛", "建筑大师大本营",
        "隐秘弓箭手", "狂暴野蛮人", "巨人拳击手", "异变亡灵",
        "加农炮战车", "暗夜女巫", "雷霆皮卡", "超级皮卡",
        "多管迫击炮", "战争机器", "战斗直升机", "熔岩发射器",
        "撼地巨石", "奥仔", "星空实验室", "时光钟楼"
    };
    return contains_any(text, kBuilderKeywords);
}

bool is_home_village_clan_game_task(const std::string& text) {
    if (is_builder_base_clan_game_task(text)) return false;
    static const std::vector<std::string> kHomeKeywords = {
        "联机模式", "家乡", "主世界", "大本营", "黄金", "圣水", "暗黑重油",
        "法术", "部落战", "野蛮人", "弓箭手", "巨人", "飞龙", "雷龙",
        "气球兵", "皮卡", "矿工", "野猪骑士", "瓦基丽", "戈仑",
        "摧毁", "胜利", "星星", "防御建筑", "城墙", "资源收集器"
    };
    return contains_any(text, kHomeKeywords);
}

} // namespace

void run_daily_cycle(TaskContext& ctx) {
    if (ctx.should_stop()) return;

    const DailySettings cfg = ctx.profile().daily;
    const int vm = ctx.vm_id();

    bool do_resources = false;
    bool do_treasury = false;
    bool do_alchemist = false;
    bool do_capital = false;
    bool do_periodic = false;
    bool do_clan_games = false;

    {
        std::lock_guard<std::mutex> lock(g_daily_mutex);
        const auto& th = g_daily_throttles[vm];
        do_resources = cfg.collect_resources && elapsed_since(th.last_resources, 900);       // 15 min
        do_treasury = cfg.collect_treasury && elapsed_since(th.last_treasury, 3600);         // 60 min
        do_alchemist = cfg.alchemist_auto_convert && elapsed_since(th.last_alchemist, 7200); // 120 min
        do_capital = (cfg.capital_auto_raid || cfg.capital_claim_forge_donate) &&
                     elapsed_since(th.last_capital, 10800);                                  // 180 min
        do_periodic = (cfg.claim_weekly_free || cfg.claim_season_pass ||
                       cfg.claim_delegation || cfg.clan_contribution) &&
                      elapsed_since(th.last_periodic, 10800);                                // 180 min
        do_clan_games = cfg.clan_games_enabled && elapsed_since(th.last_clan_games, 1200);   // 20 min
    }

    if (do_resources && !ctx.should_stop()) {
        collect_village_resources(ctx);
    }
    if (do_treasury && !ctx.should_stop()) {
        collect_treasury(ctx);
    }
    if (do_alchemist && !ctx.should_stop()) {
        run_alchemist_convert(ctx);
    }
    if (do_capital && !ctx.should_stop()) {
        run_capital_tasks(ctx);
    }
    if (do_periodic && !ctx.should_stop()) {
        claim_periodic_rewards(ctx);
    }
    if (do_clan_games && !ctx.should_stop()) {
        run_clan_games(ctx);
    }
}

bool collect_village_resources(TaskContext& ctx) {
    if (ctx.should_stop()) return false;

    {
        std::lock_guard<std::mutex> lock(g_daily_mutex);
        g_daily_throttles[ctx.vm_id()].last_resources = std::chrono::steady_clock::now();
    }

    ctx.set_status("采集中");
    if (!GuardTask::ensure_home(ctx, 4)) {
        return false;
    }

    // Zoom out gently so collectors across the village are visible
    ctx.pinch_zoom_out(640, 360);
    if (!ctx.sleep_interruptible(350)) return false;

    cv::Mat frame;
    if (!ctx.capture(frame)) return false;

    int clicked = 0;

    // 1. Template-based collector bubble matching if templates exist
    static const std::array<const char*, 3> kBubbleTemplates = {
        "collect_gold", "collect_elixir", "collect_dark"
    };
    const RectI village_roi = srect(frame, 180, 120, 920, 440);

    for (const char* tmpl : kBubbleTemplates) {
        if (ctx.should_stop()) break;
        if (!ctx.matcher().has_template(tmpl)) continue;

        auto matches = ctx.matcher().find_all_templates(frame, tmpl, 0.78, village_roi, 10, 0.35);
        for (const auto& m : matches) {
            if (ctx.should_stop()) break;
            ctx.tap_random(m.center_x(), m.center_y(), 3);
            ++clicked;
            if (!ctx.sleep_interruptible(150)) break;
        }
    }

    // 2. Color-based bubble detection fallback (catches bubbles without pre-cropped templates)
    if (clicked == 0 && !ctx.should_stop()) {
        auto pts = detect_collector_points(frame, 12);
        for (const auto& pt : pts) {
            if (ctx.should_stop()) break;
            ctx.tap_random(pt.x, pt.y, 3);
            ++clicked;
            if (!ctx.sleep_interruptible(160)) break;
        }
    }

    // Ensure clicking didn't leave a building action bar or event screen open
    if (clicked > 0 && !ctx.should_stop()) {
        ctx.sleep_interruptible(250);
        GuardTask::ensure_home(ctx, 4);
        ctx.log_info("日常采集", "已尝试收集主村庄金矿/圣水/暗黑重油气泡（点击 " +
                                     std::to_string(clicked) + " 处）");
        return true;
    }

    ctx.log_debug("日常采集", "本轮未检测到待收集的资源气泡");
    return false;
}

bool collect_treasury(TaskContext& ctx) {
    if (ctx.should_stop()) return false;

    {
        std::lock_guard<std::mutex> lock(g_daily_mutex);
        g_daily_throttles[ctx.vm_id()].last_treasury = std::chrono::steady_clock::now();
    }

    ctx.set_status("领取部落宝库");
    if (!GuardTask::ensure_home(ctx, 4)) {
        return false;
    }

    cv::Mat frame;
    if (!ctx.capture(frame)) return false;

    bool opened_castle = false;
    if (ctx.matcher().has_template("clan_castle")) {
        opened_castle = ctx.tap_template(frame, "clan_castle", 0.76, {}, 450);
    }
    if (!opened_castle) {
        opened_castle = ctx.tap_text(frame, "部落城堡", srect(frame, 140, 90, 1000, 500), 0.45f, 450);
    }
    if (!opened_castle) {
        // Fallback: gently pan slightly toward center where Clan Castle commonly sits
        ctx.tap_text(frame, "宝库", srect(frame, 140, 90, 1000, 500), 0.45f, 450);
    }

    if (!ctx.capture(frame)) return false;

    // Look for "宝库" button in bottom building action bar
    const RectI bottom_bar = srect(frame, 180, 535, 920, 180);
    bool opened_treasury = false;
    if (ctx.matcher().has_template("btn_treasury")) {
        opened_treasury = ctx.tap_template(frame, "btn_treasury", 0.76, bottom_bar, 450);
    }
    if (!opened_treasury) {
        opened_treasury = ctx.tap_text(frame, "宝库", bottom_bar, 0.45f, 450);
    }

    if (!opened_treasury) {
        ctx.log_debug("宝库", "未打开部落城堡宝库窗口");
        GuardTask::ensure_home(ctx, 2);
        return false;
    }

    if (!ctx.capture(frame)) {
        close_active_panel(ctx);
        return false;
    }

    const RectI claim_roi = srect(frame, 260, 220, 760, 420);
    bool claimed = false;
    if (ctx.matcher().has_template("btn_claim_treasury")) {
        claimed = ctx.tap_template(frame, "btn_claim_treasury", 0.76, claim_roi, 450);
    }
    if (!claimed) {
        claimed = ctx.tap_text(frame, "收集", claim_roi, 0.45f, 450) ||
                  ctx.tap_text(frame, "领取", claim_roi, 0.45f, 450);
    }

    if (claimed) {
        // Confirm if storage-overflow prompt appears? If overflow prompt, confirm only if safe
        if (ctx.capture(frame)) {
            const RectI confirm_roi = srect(frame, 340, 320, 600, 260);
            if (contains_any(ctx.ocr(frame, confirm_roi).full_text, {"确认", "确定"})) {
                ctx.tap_text(frame, "确定", confirm_roi, 0.45f, 350) ||
                    ctx.tap_text(frame, "确认", confirm_roi, 0.45f, 350);
            }
        }
        ctx.log_info("宝库", "已领取部落城堡宝库资源");
    } else {
        ctx.log_debug("宝库", "宝库当前无可领取资源");
    }

    close_active_panel(ctx);
    GuardTask::ensure_home(ctx, 2);
    return claimed;
}

bool run_alchemist_convert(TaskContext& ctx) {
    if (ctx.should_stop()) return false;

    {
        std::lock_guard<std::mutex> lock(g_daily_mutex);
        g_daily_throttles[ctx.vm_id()].last_alchemist = std::chrono::steady_clock::now();
    }

    const DailySettings cfg = ctx.profile().daily;
    if (!cfg.alchemist_auto_convert) {
        return false;
    }

    ctx.set_status("炼金术士资源转换");
    if (!GuardTask::ensure_home(ctx, 4)) {
        return false;
    }

    ResourceSnapshot res;
    if (!GuardTask::read_home_resources(ctx, res)) {
        res = ctx.last_resources();
    }

    // Determine highest and lowest resource ("自动最多转最少")
    struct ResItem {
        std::string name;
        double score;
    };
    std::array<ResItem, 3> items;
    if (res.gold_pct >= 0 && res.elixir_pct >= 0 && res.dark_pct >= 0) {
        items = {{
            {"金币", static_cast<double>(res.gold_pct)},
            {"圣水", static_cast<double>(res.elixir_pct)},
            {"暗黑重油", static_cast<double>(res.dark_pct)},
        }};
    } else if (res.gold >= 0 && res.elixir >= 0) {
        // Fallback scale when storage cap percentages are unknown (1 dark ≈ 100 gold/elixir)
        items = {{
            {"金币", static_cast<double>(res.gold)},
            {"圣水", static_cast<double>(res.elixir)},
            {"暗黑重油", res.dark >= 0 ? static_cast<double>(res.dark) * 100.0 : -1.0},
        }};
    } else {
        ctx.log_debug("炼金术士", "当前资源数值未知，暂不执行转换");
        return false;
    }

    // Exclude unknown dark elixir if negative
    std::vector<ResItem> valid_items;
    for (const auto& it : items) {
        if (it.score >= 0.0) valid_items.push_back(it);
    }
    if (valid_items.size() < 2) return false;

    auto max_it = std::max_element(valid_items.begin(), valid_items.end(),
                                   [](const ResItem& a, const ResItem& b) { return a.score < b.score; });
    auto min_it = std::min_element(valid_items.begin(), valid_items.end(),
                                   [](const ResItem& a, const ResItem& b) { return a.score < b.score; });

    if (max_it->name == min_it->name) return false;
    if (res.gold_pct >= 0 && (max_it->score - min_it->score) < 15.0) {
        ctx.log_debug("炼金术士", "金/水/黑资源比例较为均衡，无需转换");
        return false;
    }

    if (!open_helper_hut(ctx)) {
        ctx.log_debug("炼金术士", "未能打开帮手小屋/炼金术士界面");
        GuardTask::ensure_home(ctx, 2);
        return false;
    }

    cv::Mat frame;
    if (!ctx.capture(frame)) {
        close_active_panel(ctx);
        return false;
    }

    // If still on Helper Hut 4-card bar, open Alchemist modal (3rd card) before inspecting modal UI
    const OcrResult init_head = ctx.ocr(frame, srect(frame, 360, 40, 560, 110));
    if (!contains_any(init_head.full_text, {"炼金术士"})) {
        if (!ctx.tap_text(frame, "炼金术士", srect(frame, 140, 100, 1000, 560), 0.45f, 450)) {
            ctx.tap_random(sx(frame, 776), sy(frame, 560), 4);
            ctx.sleep_interruptible(450);
        }
        if (!ctx.capture(frame)) {
            close_active_panel(ctx);
            return false;
        }
    } else {
        // Already inside Helper modal; select Alchemist card at bottom-left portrait bar if switched away
        const OcrResult head2 = ctx.ocr(frame, srect(frame, 450, 40, 380, 90));
        if (!contains_any(head2.full_text, {"炼金术士"})) {
            ctx.tap_random(sx(frame, 415), sy(frame, 610), 4);
            ctx.sleep_interruptible(450);
            if (!ctx.capture(frame)) {
                close_active_panel(ctx);
                return false;
            }
        }
    }

    const RectI panel_roi = srect(frame, 580, 100, 620, 570);
    const OcrResult panel_ocr = ctx.ocr(frame, panel_roi);
    const OcrResult cooldown_ocr = ctx.ocr(frame, srect(frame, 980, 575, 220, 105));
    if (contains_any(cooldown_ocr.full_text, {"需等待", "冷却"}) ||
        contains_any(panel_ocr.full_text, {"需等待", "冷却中", "下次可用", "宝石转换"})) {
        ctx.log_info("炼金术士", "炼金术士当前处于冷却状态，跳过本次转换");
        close_active_panel(ctx);
        GuardTask::ensure_home(ctx, 2);
        return false;
    }

    auto detect_drum_resource = [&](const cv::Mat& img, int patch_x) -> std::string {
        const RectI r = srect(img, patch_x, 305, 80, 60);
        if (Matcher::color_ratio_hsv(img, r, cv::Scalar(15, 130, 140), cv::Scalar(32, 255, 255)) > 0.12) {
            return "金币";
        }
        if (Matcher::color_ratio_hsv(img, r, cv::Scalar(135, 110, 100), cv::Scalar(168, 255, 255)) > 0.06) {
            return "圣水";
        }
        if (Matcher::color_ratio_hsv(img, r, cv::Scalar(0, 0, 20), cv::Scalar(180, 55, 95)) > 0.08) {
            return "暗黑重油";
        }
        return "";
    };

    for (int step = 0; step < 3 && !ctx.should_stop(); ++step) {
        if (detect_drum_resource(frame, 685) == max_it->name) {
            break;
        }
        ctx.swipe(sx(frame, 726), sy(frame, 385), sx(frame, 726), sy(frame, 285), 240, 10);
        if (!ctx.sleep_interruptible(300) || !ctx.capture(frame)) {
            break;
        }
    }
    for (int step = 0; step < 3 && !ctx.should_stop(); ++step) {
        if (detect_drum_resource(frame, 975) == min_it->name) {
            break;
        }
        ctx.swipe(sx(frame, 1015), sy(frame, 385), sx(frame, 1015), sy(frame, 285), 240, 10);
        if (!ctx.sleep_interruptible(300) || !ctx.capture(frame)) {
            break;
        }
    }

    bool converted = false;
    if (ctx.capture(frame)) {
        // Guard strictly against clicking the "升级 1000 宝石" button below y=570!
        const RectI convert_btn_roi = srect(frame, 985, 500, 155, 52);
        const double green_convert = Matcher::color_ratio_hsv(
            frame, convert_btn_roi, cv::Scalar(32, 80, 90), cv::Scalar(85, 255, 255));
        const OcrResult warn_ocr = ctx.ocr(frame, srect(frame, 760, 460, 220, 45));
        if (green_convert > 0.15 && !contains_any(warn_ocr.full_text, {"仓库已满"})) {
            if (!ctx.tap_text(frame, "转换", convert_btn_roi, 0.45f, 450)) {
                ctx.tap_random(sx(frame, 1062), sy(frame, 526), 4);
                ctx.sleep_interruptible(450);
            }
            ctx.log_info("炼金术士",
                         "已执行「自动最多转最少」资源转换：" + max_it->name + " -> " + min_it->name);
            converted = true;
        } else {
            ctx.log_debug("炼金术士", "转换按钮不可用或目标仓库已满，安全退出不触碰宝石升级");
        }
    }

    close_active_panel(ctx);
    GuardTask::ensure_home(ctx, 2);
    return converted;
}

bool run_capital_tasks(TaskContext& ctx) {
    if (ctx.should_stop()) return false;

    {
        std::lock_guard<std::mutex> lock(g_daily_mutex);
        g_daily_throttles[ctx.vm_id()].last_capital = std::chrono::steady_clock::now();
    }

    const DailySettings cfg = ctx.profile().daily;
    if (!cfg.capital_auto_raid && !cfg.capital_claim_forge_donate) {
        return false;
    }

    ctx.set_status("处理部落都城日常");
    if (!GuardTask::ensure_home(ctx, 4)) {
        return false;
    }

    bool did_any = false;
    cv::Mat frame;

    // Part 1: Forge (铸币坊) — 收集/领都城币 / 造都城币
    if (cfg.capital_claim_forge_donate && ctx.capture(frame)) {
        bool opened_forge = false;
        auto forge_match = ctx.matcher().find_template_variants(frame, "forge_icon", 0.76);
        if (forge_match.found) {
            ctx.tap_random(forge_match.center_x(), forge_match.center_y(), 4);
            ctx.sleep_interruptible(450);
            opened_forge = true;
        } else if (ctx.tap_text(frame, "铸币坊", srect(frame, 80, 140, 460, 440), 0.45f, 450)) {
            opened_forge = true;
        }

        if (opened_forge && ctx.capture(frame)) {
            ctx.tap_text(frame, "铸造", srect(frame, 180, 530, 920, 175), 0.45f, 450);
            if (ctx.capture(frame)) {
                const RectI forge_roi = srect(frame, 160, 120, 960, 500);
                if (ctx.tap_text(frame, "收集", forge_roi, 0.45f, 400) ||
                    ctx.tap_text(frame, "领取", forge_roi, 0.45f, 400)) {
                    ctx.log_info("都城日常", "已收集/领取铸币坊产出的都城币");
                    did_any = true;
                }
                if (ctx.capture(frame)) {
                    // Craft free daily Capital Gold (only free slot or resource craft without gems)
                    OcrResult forge_ocr = ctx.ocr(frame, forge_roi);
                    if (contains_any(forge_ocr.full_text, {"免费", "铸造"}) &&
                        !contains_any(forge_ocr.full_text, {"宝石"})) {
                        if (ctx.tap_text(frame, "免费", forge_roi, 0.45f, 400) ||
                            ctx.tap_text(frame, "铸造", forge_roi, 0.45f, 400)) {
                            ctx.log_info("都城日常", "已开启铸币坊每日都城币铸造");
                            did_any = true;
                        }
                    }
                }
            }
            close_active_panel(ctx);
            GuardTask::ensure_home(ctx, 2);
        }
    }

    // Part 2: Enter Clan Capital via airship (left/bottom-left edge of Home Village)
    if (!ctx.should_stop() && ctx.capture(frame)) {
        bool entered_capital = false;
        auto airship_match = ctx.matcher().find_template_variants(frame, "capital_airship", 0.75);
        if (airship_match.found) {
            ctx.tap_random(airship_match.center_x(), airship_match.center_y(), 4);
            ctx.sleep_interruptible(900);
            entered_capital = true;
        } else if (ctx.tap_text(frame, "部落都城", srect(frame, 40, 280, 380, 340), 0.45f, 900)) {
            entered_capital = true;
        }

        if (entered_capital && ctx.capture(frame)) {
            // Confirm we're in Clan Capital view
            OcrResult cap_ocr = ctx.ocr(frame, srect(frame, 60, 30, 1160, 640));
            if (contains_any(cap_ocr.full_text, {"都城", "突袭", "贡献", "返回村庄"})) {
                // Initiate Raid if raid_weekend active & enabled
                if (cfg.capital_auto_raid) {
                    if (ctx.tap_text(frame, "突袭", srect(frame, 30, 480, 260, 200), 0.45f, 600) ||
                        ctx.tap_text(frame, "发起突袭", srect(frame, 200, 200, 880, 440), 0.45f, 600)) {
                        if (ctx.capture(frame) &&
                            ctx.tap_text(frame, "发起突袭", srect(frame, 200, 200, 880, 440), 0.45f, 600)) {
                            ctx.log_info("都城日常", "已自动发起都城突袭");
                            did_any = true;
                        }
                        close_active_panel(ctx);
                    }
                }

                // Donate Capital Gold to recommended building
                if (cfg.capital_claim_forge_donate && !ctx.should_stop() && ctx.capture(frame)) {
                    if (ctx.tap_text(frame, "贡献", srect(frame, 180, 460, 920, 240), 0.45f, 500) ||
                        ctx.tap_text(frame, "前往贡献", srect(frame, 180, 160, 920, 500), 0.45f, 500)) {
                        if (ctx.capture(frame)) {
                            const RectI donate_roi = srect(frame, 200, 200, 880, 460);
                            if (ctx.tap_text(frame, "全部贡献", donate_roi, 0.45f, 450) ||
                                ctx.tap_text(frame, "贡献", donate_roi, 0.45f, 450)) {
                                ctx.log_info("都城日常", "已完成都城币自动捐献升级");
                                did_any = true;
                            }
                        }
                        close_active_panel(ctx);
                    }
                }

                // Return to Home Village
                if (ctx.capture(frame)) {
                    ctx.tap_text(frame, "返回村庄", srect(frame, 20, 520, 260, 180), 0.45f, 800);
                }
            }
        }
    }

    GuardTask::ensure_home(ctx, 3);
    return did_any;
}

bool claim_periodic_rewards(TaskContext& ctx) {
    if (ctx.should_stop()) return false;

    {
        std::lock_guard<std::mutex> lock(g_daily_mutex);
        g_daily_throttles[ctx.vm_id()].last_periodic = std::chrono::steady_clock::now();
    }

    const DailySettings cfg = ctx.profile().daily;
    if (!cfg.claim_weekly_free && !cfg.claim_season_pass &&
        !cfg.claim_delegation && !cfg.clan_contribution) {
        return false;
    }

    ctx.set_status("领取周期奖励");
    if (!GuardTask::ensure_home(ctx, 4)) {
        return false;
    }

    int claimed_sections = 0;
    cv::Mat frame;

    // 1. 每周精选免费物品 (Trader / Shop weekly free item)
    if (cfg.claim_weekly_free && !ctx.should_stop() && ctx.capture(frame)) {
        bool opened_trader = false;
        if (ctx.matcher().has_template("trader_tent")) {
            opened_trader = ctx.tap_template(frame, "trader_tent", 0.76, {}, 500);
        } else if (ctx.tap_text(frame, "每周精选", srect(frame, 80, 100, 1000, 500), 0.45f, 500) ||
                   ctx.tap_text(frame, "黑商", srect(frame, 80, 100, 1000, 500), 0.45f, 500)) {
            opened_trader = true;
        }
        if (opened_trader && ctx.capture(frame)) {
            const RectI shop_roi = srect(frame, 140, 140, 1000, 480);
            if (ctx.tap_text(frame, "免费", shop_roi, 0.45f, 450)) {
                ctx.log_info("周期奖励", "已领取每周精选免费物品");
                ++claimed_sections;
            }
            close_active_panel(ctx);
            GuardTask::ensure_home(ctx, 2);
        }
    }

    // 2. 月度令牌奖励 (Season Pass / Silver Challenges)
    if (cfg.claim_season_pass && !ctx.should_stop() && ctx.capture(frame)) {
        bool opened_pass = false;
        if (ctx.matcher().has_template("btn_season_pass")) {
            opened_pass = ctx.tap_template(frame, "btn_season_pass", 0.76, srect(frame, 100, 540, 240, 175), 500);
        } else {
            // Season challenges shield sits right of 战斗 at (172, 668)
            ctx.tap_random(sx(frame, 172), sy(frame, 668), 4);
            if (ctx.sleep_interruptible(550) && ctx.capture(frame)) {
                opened_pass = contains_any(ctx.ocr(frame, srect(frame, 120, 20, 1040, 180)).full_text,
                                           {"挑战", "令牌", "令牌奖励", "奖励之路", "猪猪资源箱", "赛季"});
            }
        }
        if (opened_pass && ctx.capture(frame)) {
            const RectI pass_top = srect(frame, 120, 20, 1040, 140);
            if (!contains_any(ctx.ocr(frame, pass_top).full_text, {"令牌奖励", "奖励之路"})) {
                ctx.tap_text(frame, "令牌奖励", pass_top, 0.45f, 400) ||
                    ctx.tap_text(frame, "奖励", pass_top, 0.45f, 400);
            }
            if (ctx.capture(frame)) {
                const RectI pass_roi = srect(frame, 30, 140, 1210, 440);
                if (ctx.tap_text(frame, "全部领取", pass_roi, 0.45f, 450) ||
                    ctx.tap_text(frame, "领取", pass_roi, 0.45f, 450)) {
                    // Never convert overflowing magic items into gems; cancel if prompt appears
                    cv::Mat sub;
                    if (ctx.capture(sub) && !sub.empty()) {
                        const OcrResult sr = ctx.ocr(sub);
                        if (contains_any(sr.full_text, {"宝石", "换成", "已满", "上限"})) {
                            ctx.tap_text(sub, "取消", {}, 0.45f, 400);
                        }
                    }
                    ctx.log_info("周期奖励", "已尝试领取月度令牌免费奖励");
                    ++claimed_sections;
                }
            }
            close_active_panel(ctx);
            GuardTask::ensure_home(ctx, 3);
        }
    }

    // 3. 委托奖励 (Delegation / Event rewards)
    if (cfg.claim_delegation && !ctx.should_stop() && ctx.capture(frame)) {
        bool opened_delegation = false;
        if (ctx.matcher().has_template("btn_delegation")) {
            opened_delegation = ctx.tap_template(frame, "btn_delegation", 0.76, {}, 500);
        } else {
            opened_delegation = ctx.tap_text(frame, "委托", srect(frame, 15, 110, 280, 420), 0.45f, 500);
        }
        if (opened_delegation && ctx.capture(frame)) {
            const RectI del_roi = srect(frame, 140, 120, 1000, 500);
            if (ctx.tap_text(frame, "领取", del_roi, 0.45f, 450) ||
                ctx.tap_text(frame, "全部领取", del_roi, 0.45f, 450)) {
                ctx.log_info("周期奖励", "已领取委托奖励");
                ++claimed_sections;
            }
            close_active_panel(ctx);
            GuardTask::ensure_home(ctx, 2);
        }
    }

    // 4. 部落贡献活动 (Clan Contribution: 贡献 + 领奖)
    if (cfg.clan_contribution && !ctx.should_stop() && ctx.capture(frame)) {
        bool opened_contrib = false;
        if (ctx.matcher().has_template("btn_clan_contribution")) {
            opened_contrib = ctx.tap_template(frame, "btn_clan_contribution", 0.76, {}, 500);
        } else {
            opened_contrib = ctx.tap_text(frame, "部落贡献", srect(frame, 15, 110, 320, 420), 0.45f, 500);
        }
        if (opened_contrib && ctx.capture(frame)) {
            const RectI contrib_roi = srect(frame, 140, 120, 1000, 500);
            bool did_contrib = false;
            if (ctx.tap_text(frame, "贡献", contrib_roi, 0.45f, 450)) {
                did_contrib = true;
            }
            if (ctx.capture(frame) && ctx.tap_text(frame, "领取", contrib_roi, 0.45f, 450)) {
                did_contrib = true;
            }
            if (did_contrib) {
                ctx.log_info("周期奖励", "已完成部落贡献活动并尝试领奖");
                ++claimed_sections;
            }
            close_active_panel(ctx);
            GuardTask::ensure_home(ctx, 2);
        }
    }

    return claimed_sections > 0;
}

bool run_clan_games(TaskContext& ctx) {
    if (ctx.should_stop()) return false;

    {
        std::lock_guard<std::mutex> lock(g_daily_mutex);
        g_daily_throttles[ctx.vm_id()].last_clan_games = std::chrono::steady_clock::now();
    }

    const DailySettings cfg = ctx.profile().daily;
    if (!cfg.clan_games_enabled) {
        return false;
    }

    ctx.set_status("检查部落竞赛");
    if (!GuardTask::ensure_home(ctx, 4)) {
        return false;
    }

    cv::Mat frame;
    if (!ctx.capture(frame)) return false;

    bool opened_games = false;
    auto cg_match = ctx.matcher().find_template_variants(frame, "clan_games_cart", 0.75);
    if (cg_match.found) {
        ctx.tap_random(cg_match.center_x(), cg_match.center_y(), 4);
        ctx.sleep_interruptible(600);
        opened_games = true;
    }
    if (!opened_games) {
        opened_games = ctx.tap_text(frame, "部落竞赛", srect(frame, 80, 90, 460, 360), 0.45f, 600);
    }
    if (!opened_games) {
        ctx.log_debug("部落竞赛", "未检测到部落竞赛马车入口");
        return false;
    }

    if (!ctx.capture(frame)) {
        close_active_panel(ctx);
        return false;
    }

    const RectI window_roi = srect(frame, 100, 40, 1080, 630);
    OcrResult games_ocr = ctx.ocr(frame, window_roi);
    if (!contains_any(games_ocr.full_text, {"部落竞赛", "积分", "挑战", "奖励"})) {
        close_active_panel(ctx);
        GuardTask::ensure_home(ctx, 2);
        return false;
    }

    // 1. If event ended and claim rewards is enabled
    if (cfg.clan_games_claim_rewards &&
        contains_any(games_ocr.full_text, {"领取奖励", "选择奖励"})) {
        if (ctx.tap_text(frame, "领取奖励", window_roi, 0.45f, 500) ||
            ctx.tap_text(frame, "领取", window_roi, 0.45f, 500)) {
            ctx.log_info("部落竞赛", "已自动领取部落竞赛奖励");
            close_active_panel(ctx);
            GuardTask::ensure_home(ctx, 2);
            return true;
        }
    }

    // 2. Check current score against target_points
    const int target_pts = std::max(500, cfg.clan_games_target_points);
    const RectI score_roi = srect(frame, 140, 60, 420, 140);
    OcrResult score_ocr = ctx.ocr(frame, score_roi);
    if (auto current_pts = parse_clan_games_points(score_ocr.full_text)) {
        if (*current_pts >= target_pts) {
            ctx.log_info("部落竞赛", "个人竞赛积分已达目标 (" +
                                         std::to_string(*current_pts) + "/" +
                                         std::to_string(target_pts) + ")");
            close_active_panel(ctx);
            GuardTask::ensure_home(ctx, 2);
            return true;
        }
    }

    // 3. Do not interrupt an already active Home Village challenge
    if (contains_any(games_ocr.full_text, {"放弃", "当前挑战", "剩余时间"})) {
        ctx.log_debug("部落竞赛", "当前已有正在进行的竞赛任务，保持继续");
        close_active_panel(ctx);
        GuardTask::ensure_home(ctx, 2);
        return false;
    }

    // 4. Scan available tasks, strictly accepting ONLY Home Village tasks (NEVER Builder Base!)
    const RectI tasks_roi = srect(frame, 360, 140, 780, 490);
    bool accepted = false;
    for (int page = 0; page < 3 && !ctx.should_stop() && !accepted; ++page) {
        if (!ctx.capture(frame)) break;
        OcrResult tasks_ocr = ctx.ocr(frame, tasks_roi);

        for (const auto& ln : tasks_ocr.lines) {
            if (is_builder_base_clan_game_task(ln.text)) {
                continue; // Explicitly skip all Builder Base tasks
            }
            if (!is_home_village_clan_game_task(ln.text)) {
                continue;
            }

            ctx.tap_random(ln.x + ln.w / 2, ln.y + ln.h / 2, 3);
            if (!ctx.sleep_interruptible(450)) break;

            if (!ctx.capture(frame)) break;
            const RectI detail_roi = srect(frame, 200, 140, 880, 500);
            OcrResult detail_ocr = ctx.ocr(frame, detail_roi);

            // Double-check full task description in detail popup against Builder Base keywords
            if (is_builder_base_clan_game_task(detail_ocr.full_text)) {
                ctx.log_debug("部落竞赛", "详情包含夜世界关键字，跳过任务「" + ln.text + "」");
                close_active_panel(ctx);
                continue;
            }

            if (ctx.tap_text(frame, "开始挑战", detail_roi, 0.45f, 450) ||
                ctx.tap_text(frame, "开始", detail_roi, 0.45f, 450) ||
                ctx.tap_text(frame, "接受", detail_roi, 0.45f, 450)) {
                ctx.log_info("部落竞赛", "已接取主世界部落竞赛任务：「" + ln.text + "」");
                accepted = true;
                break;
            }
        }

        if (!accepted && page < 2) {
            ctx.swipe(sx(frame, 750), sy(frame, 520), sx(frame, 750), sy(frame, 220), 300, 14);
            if (!ctx.sleep_interruptible(380)) break;
        }
    }

    if (!accepted) {
        ctx.log_debug("部落竞赛", "本轮未发现可接取的主世界部落竞赛任务");
    }

    close_active_panel(ctx);
    GuardTask::ensure_home(ctx, 2);
    return accepted;
}

std::vector<cv::Point> detect_collector_points(const cv::Mat& frame, int max_points) {
    if (frame.empty()) {
        return {};
    }
    return detect_resource_bubble_points(frame, srect(frame, 180, 120, 920, 440), max_points);
}

} // namespace CollectTask
} // namespace coca
