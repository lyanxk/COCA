#include "tasks/tasks.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <ctime>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include <opencv2/imgproc.hpp>

namespace coca {
namespace DonateTask {

namespace {

constexpr const char* kTaskTag = "捐兵";

struct WarDonateThrottle {
    std::chrono::steady_clock::time_point last_check{};
    int interval_sec = 0;
    bool last_is_cwl = false;
};

std::mutex g_war_donate_mutex;
std::map<int, WarDonateThrottle> g_war_throttles;

RectI scale_roi(const cv::Mat& frame, int x, int y, int w, int h) {
    if (frame.empty() || frame.cols <= 0 || frame.rows <= 0) {
        return {};
    }
    const double sx = static_cast<double>(frame.cols) / 1280.0;
    const double sy = static_cast<double>(frame.rows) / 720.0;
    RectI r;
    r.x = std::clamp(static_cast<int>(std::lround(x * sx)), 0, frame.cols - 1);
    r.y = std::clamp(static_cast<int>(std::lround(y * sy)), 0, frame.rows - 1);
    r.w = std::clamp(static_cast<int>(std::lround(w * sx)), 1, frame.cols - r.x);
    r.h = std::clamp(static_cast<int>(std::lround(h * sy)), 1, frame.rows - r.y);
    return r;
}

std::pair<int, int> scale_pt(const cv::Mat& frame, int x, int y) {
    if (frame.empty() || frame.cols <= 0 || frame.rows <= 0) {
        return {x, y};
    }
    return {
        std::clamp(static_cast<int>(std::lround(x * (frame.cols / 1280.0))), 0, frame.cols - 1),
        std::clamp(static_cast<int>(std::lround(y * (frame.rows / 720.0))), 0, frame.rows - 1),
    };
}

bool contains_any(const std::string& text, const std::vector<std::string>& keywords) {
    for (const auto& kw : keywords) {
        if (!kw.empty() && text.find(kw) != std::string::npos) {
            return true;
        }
    }
    return false;
}

// Parse "HH:MM" into minutes since midnight [0..1439]
std::optional<int> parse_hhmm(const std::string& s) {
    const size_t colon = s.find(':');
    if (colon == std::string::npos) {
        return std::nullopt;
    }
    try {
        const int hh = std::stoi(s.substr(0, colon));
        const int mm = std::stoi(s.substr(colon + 1));
        if (hh < 0 || hh > 23 || mm < 0 || mm > 59) {
            return std::nullopt;
        }
        return hh * 60 + mm;
    } catch (...) {
        return std::nullopt;
    }
}

bool is_in_schedule_window(int now_min, int start_min, int end_min) {
    if (start_min == end_min) {
        return false;
    }
    if (start_min < end_min) {
        return now_min >= start_min && now_min < end_min;
    }
    // Overnight wrap (e.g. 22:00 -> 08:00)
    return now_min >= start_min || now_min < end_min;
}

int current_minutes_of_day() {
    const auto now = std::chrono::system_clock::now();
    const auto tt = std::chrono::system_clock::to_time_t(now);
    std::tm tm_buf{};
    localtime_s(&tm_buf, &tt);
    return tm_buf.tm_hour * 60 + tm_buf.tm_min;
}

void dismiss_donate_popup(TaskContext& ctx);

bool is_chat_panel_open(TaskContext& ctx, const cv::Mat& frame) {
    return DonateTask::is_clan_chat_tab_active(ctx, frame);
}

bool open_chat_panel(TaskContext& ctx) {
    cv::Mat frame;
    for (int attempt = 0; attempt < 4 && !ctx.should_stop(); ++attempt) {
        if (!ctx.capture(frame) || frame.empty()) {
            return false;
        }
        if (DonateTask::is_donate_popup_visually_open(frame)) {
            dismiss_donate_popup(ctx);
            continue;
        }
        if (DonateTask::is_clan_chat_tab_active(ctx, frame)) {
            // Ensure we are on "部落" sub-tab rather than "钉选" pinned tab
            const cv::Scalar clan_m = cv::mean(Matcher::crop_roi(frame, scale_roi(frame, 75, 76, 150, 36)));
            const cv::Scalar pin_m = cv::mean(Matcher::crop_roi(frame, scale_roi(frame, 260, 76, 150, 36)));
            const double clan_b = (clan_m[0] + clan_m[1] + clan_m[2]) / 3.0;
            const double pin_b = (pin_m[0] + pin_m[1] + pin_m[2]) / 3.0;
            if (pin_b > clan_b + 12.0) {
                const auto clan_sub = scale_pt(frame, 148, 92);
                ctx.tap_random(clan_sub.first, clan_sub.second, 4);
                ctx.sleep_interruptible(350);
            }
            return true;
        }
        const auto drawer_handle = DonateTask::locate_chat_drawer_handle(ctx, frame);
        if (drawer_handle.has_value() || DonateTask::is_any_chat_drawer_open(frame)) {
            // Tab strip x depends on the active tab (聊天群组 drawer is ~138px wider); locate the clan tab
            // icon by template, falling back to the handle-relative / legacy fixed position.
            const bool wide = drawer_handle.has_value() &&
                              drawer_handle->first * 1280.0 / frame.cols > 582.0;
            ctx.log_info(kTaskTag, wide ? "聊天栏当前停留在聊天群组标签，切换至部落频道"
                                        : "聊天栏当前停留在公频/其他标签，切换至部落频道");
            const auto found_tab = DonateTask::locate_clan_chat_tab(ctx, frame);
            const auto clan_tab = found_tab.has_value() ? *found_tab : scale_pt(frame, 520, 248);
            ctx.tap_random(clan_tab.first, clan_tab.second, 4);
            ctx.sleep_interruptible(700);
            continue;
        }

        if (ctx.matcher().has_template("btn_clan_chat") &&
            ctx.tap_template(frame, "btn_clan_chat", 0.78, {}, 850)) {
            continue;
        }
        const auto chat_handle = scale_pt(frame, 62, 354);
        ctx.tap_random(chat_handle.first, chat_handle.second, 4);
        ctx.sleep_interruptible(850);
    }
    return ctx.capture(frame) && !frame.empty() && DonateTask::is_clan_chat_tab_active(ctx, frame);
}

void close_chat_panel(TaskContext& ctx) {
    for (int i = 0; i < 3; ++i) {
        cv::Mat frame;
        if (!ctx.capture(frame) || frame.empty()) {
            return;
        }
        if (DonateTask::is_donate_popup_visually_open(frame)) {
            dismiss_donate_popup(ctx);
            continue;
        }
        if (!DonateTask::is_any_chat_drawer_open(frame)) {
            return;
        }
        const auto found = DonateTask::locate_chat_drawer_handle(ctx, frame);
        const auto handle = found.has_value() ? *found : scale_pt(frame, 522, 360);
        ctx.tap_random(handle.first, handle.second, 4);
        ctx.sleep_interruptible(550);
    }
}

int scroll_chat_to_bottom(TaskContext& ctx, int max_swipes = 12) {
    cv::Mat prev;
    if (!ctx.capture(prev) || prev.empty()) {
        return 0;
    }

    // If CoC shows the bright green jump-to-bottom arrow button at bottom-left (42, 628), tap it first
    const RectI jump_btn_roi = scale_roi(prev, 18, 602, 52, 52);
    const double initial_green = Matcher::color_ratio_hsv(
        prev, jump_btn_roi, cv::Scalar(35, 110, 90), cv::Scalar(85, 255, 255));
    if (initial_green > 0.12) {
        const auto jpt = scale_pt(prev, 42, 628);
        ctx.tap_random(jpt.first, jpt.second, 3, 20);
        if (!ctx.sleep_interruptible(280)) {
            return 0;
        }
        if (ctx.capture(prev) && !prev.empty()) {
            const double after_green = Matcher::color_ratio_hsv(
                prev, jump_btn_roi, cv::Scalar(35, 110, 90), cv::Scalar(85, 255, 255));
            if (after_green < 0.08) {
                return 0;
            }
        }
    }

    // Crop inside message list area (above input box, clear of left jump button / right tab border)
    const RectI list_roi = scale_roi(prev, 20, 132, 445, 446);
    const auto p_bot = scale_pt(prev, 235, 555);
    const auto p_top = scale_pt(prev, 235, 175);

    const int swipe_limit = std::min(max_swipes, 2);
    int swipes = 0;
    for (int i = 0; i < swipe_limit && !ctx.should_stop(); ++i) {
        ctx.swipe(p_bot.first, p_bot.second, p_top.first, p_top.second, 180, 8);
        ++swipes;
        if (!ctx.sleep_interruptible(340)) {
            break;
        }
        cv::Mat curr;
        if (!ctx.capture(curr) || curr.empty()) {
            break;
        }
        const cv::Mat prev_crop = Matcher::crop_roi(prev, list_roi);
        const cv::Mat curr_crop = Matcher::crop_roi(curr, list_roi);
        const double diff = Matcher::frame_diff_ratio(prev_crop, curr_crop);
        prev = std::move(curr);
        if (diff < 0.015) {
            break;
        }
    }
    return swipes;
}

std::string trim_ascii_whitespace(std::string s) {
    auto is_space = [](unsigned char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    while (!s.empty() && is_space(static_cast<unsigned char>(s.front()))) {
        s.erase(s.begin());
    }
    while (!s.empty() && is_space(static_cast<unsigned char>(s.back()))) {
        s.pop_back();
    }
    return s;
}

RectI donate_popup_roi(const cv::Mat& frame) {
    return scale_roi(frame, 505, 68, 675, 635);
}

bool is_gem_donate_tab_active(const cv::Mat& frame, const OcrResult* hdr_ocr = nullptr) {
    if (frame.empty()) {
        return false;
    }
    if (hdr_ocr &&
        contains_any(hdr_ocr->full_text, {"宝石增援", "快速增援"}) &&
        hdr_ocr->full_text.find("增援资源") == std::string::npos) {
        return true;
    }
    // Compare top header Resource tab (845,76,145,48) vs Gem tab (1015,76,145,48): active tab is visibly darker.
    auto mean_v = [&](int x, int y, int w, int h) -> double {
        cv::Mat crop = Matcher::crop_roi(frame, scale_roi(frame, x, y, w, h));
        if (crop.empty()) return 0.0;
        cv::Mat hsv;
        cv::cvtColor(crop, hsv, cv::COLOR_BGR2HSV);
        return cv::mean(hsv)[2];
    };
    const double res_v = mean_v(845, 76, 145, 48);
    const double gem_v = mean_v(1015, 76, 145, 48);
    return gem_v > 10.0 && gem_v + 12.0 < res_v;
}

bool is_donate_popup_open(TaskContext& ctx, const cv::Mat& frame, OcrResult* out_ocr = nullptr) {
    if (frame.empty()) {
        return false;
    }
    const bool vis_open = DonateTask::is_donate_popup_visually_open(frame);
    if (vis_open && !out_ocr) {
        return true;
    }
    // Focused left-side header + section titles ROI avoids card portrait noise
    const RectI left_headers = vis_open
        ? scale_roi(frame, 508, 70, 340, 535)
        : scale_roi(frame, 508, 70, 340, 120);
    const OcrResult r = ctx.ocr(frame, left_headers);
    if (out_ocr) {
        *out_ocr = r;
    }
    if (vis_open) {
        return true;
    }
    return contains_any(r.full_text, {"增援资源", "增援部队", "增援法术", "增援攻城", "增援的部队和法术"});
}

// Checks whether the small bottom-right cost icon on a donation card looks like a green gem (never spend gems!).
bool has_green_gem_cost(const cv::Mat& frame, int cx, int cy) {
    if (frame.empty()) {
        return false;
    }
    const double sx = static_cast<double>(frame.cols) / 1280.0;
    const double sy = static_cast<double>(frame.rows) / 720.0;
    RectI cost_roi;
    cost_roi.x = std::clamp(cx + static_cast<int>(std::lround(18.0 * sx)), 0, frame.cols - 1);
    cost_roi.y = std::clamp(cy + static_cast<int>(std::lround(32.0 * sy)), 0, frame.rows - 1);
    cost_roi.w = std::clamp(static_cast<int>(std::lround(22.0 * sx)), 1, frame.cols - cost_roi.x);
    cost_roi.h = std::clamp(static_cast<int>(std::lround(18.0 * sy)), 1, frame.rows - cost_roi.y);
    const double gem_green = Matcher::color_ratio_hsv(
        frame, cost_roi, cv::Scalar(40, 110, 80), cv::Scalar(82, 255, 255));
    return gem_green > 0.25;
}

bool is_slot_colored_non_gem(const cv::Mat& frame, int cx, int cy) {
    if (frame.empty() || has_green_gem_cost(frame, cx, cy)) {
        return false;
    }
    const int hw = std::max(8, static_cast<int>(std::lround(26.0 * frame.cols / 1280.0)));
    const int hh = std::max(8, static_cast<int>(std::lround(22.0 * frame.rows / 720.0)));
    const RectI r{cx - hw, cy - hh, hw * 2, hh * 2};
    cv::Mat crop = Matcher::crop_roi(frame, r);
    if (crop.empty()) {
        return false;
    }
    cv::Mat hsv;
    cv::cvtColor(crop, hsv, cv::COLOR_BGR2HSV);
    const cv::Scalar mean_hsv = cv::mean(hsv);

    int hi_sat = 0;
    const int total = hsv.rows * hsv.cols;
    for (int y = 0; y < hsv.rows; ++y) {
        const cv::Vec3b* row = hsv.ptr<cv::Vec3b>(y);
        for (int x = 0; x < hsv.cols; ++x) {
            if (row[x][1] >= 45) {
                ++hi_sat;
            }
        }
    }
    const double hi_sat_ratio = (total > 0) ? (static_cast<double>(hi_sat) / static_cast<double>(total)) : 0.0;
    return mean_hsv[1] >= 20.0 && mean_hsv[2] >= 70.0 && hi_sat_ratio >= 0.12;
}

std::optional<std::pair<int, int>> parse_ratio_pair(const std::string& text) {
    const size_t slash = text.find('/');
    if (slash == std::string::npos) {
        return std::nullopt;
    }
    auto cur = OcrEngine::parse_integer(text.substr(0, slash));
    auto cap = OcrEngine::parse_integer(text.substr(slash + 1));
    if (!cur.has_value() || !cap.has_value() || *cap <= 0 || *cap > 200) {
        return std::nullopt;
    }
    return std::make_pair(static_cast<int>(*cur), static_cast<int>(*cap));
}

std::optional<int> parse_war_base_number(const std::string& text) {
    const std::string s = trim_ascii_whitespace(text);
    if (s.empty() || s.find('/') != std::string::npos) {
        return std::nullopt;
    }
    size_t i = 0;
    while (i < s.size() && s[i] >= '0' && s[i] <= '9') {
        ++i;
    }
    if (i == 0) {
        return std::nullopt;
    }
    const bool valid_sep =
        (i == s.size() && s.size() <= 2) ||
        s[i] == '.' || s[i] == ' ' ||
        (i + 3 <= s.size() && s.compare(i, 3, "、") == 0);
    if (!valid_sep) {
        return std::nullopt;
    }
    try {
        const int n = std::stoi(s.substr(0, i));
        return (n >= 1 && n <= 50) ? std::optional<int>(n) : std::nullopt;
    } catch (...) {
        return std::nullopt;
    }
}

bool is_war_donate_popup_open(TaskContext& ctx, const cv::Mat& frame, OcrResult* out_ocr = nullptr) {
    if (frame.empty()) {
        return false;
    }
    const RectI hdr_roi = scale_roi(frame, 250, 50, 780, 125);
    const OcrResult r = ctx.ocr(frame, hdr_roi);
    if (out_ocr) {
        *out_ocr = r;
    }
    return contains_any(r.full_text, {"增援资源", "增援部队", "增援法术", "增援攻城", "增援"});
}

std::vector<std::string> resolve_troop_template_candidates(const std::string& name) {
    static const std::map<std::string, std::vector<std::string>> kAliases{
        {"猎手", {"猎手", "英雄猎手"}},
        {"英雄猎手", {"猎手", "英雄猎手"}},
        {"冰人", {"戈仑冰人", "冰人"}},
        {"戈仑冰人", {"戈仑冰人", "冰人"}},
        {"龙宝", {"飞龙宝宝", "龙宝"}},
        {"飞龙宝宝", {"飞龙宝宝", "龙宝"}},
        {"超亡", {"超级亡灵", "超亡"}},
        {"超级亡灵", {"超级亡灵", "超亡"}},
        {"超弓", {"超级弓箭手", "超弓"}},
        {"超级弓箭手", {"超级弓箭手", "超弓"}},
        {"超法", {"超级法师", "超法"}},
        {"超级法师", {"超级法师", "超法"}},
        {"超龙", {"超级飞龙", "超龙"}},
        {"超级飞龙", {"超级飞龙", "超龙"}},
        {"超女巫", {"超级女巫", "超女巫"}},
        {"超级女巫", {"超级女巫", "超女巫"}},
    };
    const auto it = kAliases.find(name);
    if (it != kAliases.end()) {
        return it->second;
    }
    return {name};
}

// Tapping the map (old (160,220) "outside" point) deselects the war base and closes the bottom info bar.
// The bar panel's empty area right of "救命啊！我需要增援！" closes the donate popup but keeps the base selected.
std::pair<int, int> war_popup_close_pt(const cv::Mat& frame) {
    return scale_pt(frame, 830, 492);
}

std::vector<double> war_card_scales(const cv::Mat& frame, std::initializer_list<double> rel) {
    const double base = static_cast<double>(frame.cols) / 1280.0;
    std::vector<double> out;
    for (double r : rel) {
        out.push_back(base * r);
    }
    return out;
}

// Merge alias keys (e.g. "猎手" and "英雄猎手") into one canonical entry; keep the larger quantity.
std::map<std::string, int> canonical_war_targets(const std::map<std::string, int>& war_troops) {
    std::map<std::string, int> out;
    for (const auto& [name, qty] : war_troops) {
        if (qty <= 0) {
            continue;
        }
        const auto cands = resolve_troop_template_candidates(name);
        const std::string key = cands.empty() ? name : cands.front();
        out[key] = std::max(out[key], qty);
    }
    return out;
}

// Reads how many of each target unit already sit in the selected war base's castle: the bottom info bar
// shows up to 5 cards ("x4" label on top, level badge + red "−" button at the bottom; never tap them).
std::map<std::string, int> read_war_castle_contents(TaskContext& ctx,
                                                    const cv::Mat& frame,
                                                    const std::map<std::string, int>& targets) {
    std::map<std::string, int> out;
    if (frame.empty()) {
        return out;
    }
    const RectI slots_roi = scale_roi(frame, 395, 570, 500, 130);
    const double sx = static_cast<double>(frame.cols) / 1280.0;
    const double sy = static_cast<double>(frame.rows) / 720.0;
    for (const auto& [key, _] : targets) {
        for (const auto& cand : resolve_troop_template_candidates(key)) {
            const std::string tmpl = "troop_" + cand;
            if (!ctx.matcher().has_template(tmpl)) {
                continue;
            }
            const auto m = ctx.matcher().find_template_multiscale(
                frame, tmpl, 0.80, slots_roi, war_card_scales(frame, {0.95, 0.9, 1.0}));
            if (!m.found) {
                continue;
            }
            const RectI lbl{m.center_x() - static_cast<int>(std::lround(38.0 * sx)),
                            m.center_y() - static_cast<int>(std::lround(57.0 * sy)),
                            static_cast<int>(std::lround(76.0 * sx)),
                            static_cast<int>(std::lround(28.0 * sy))};
            int count = 1;
            if (auto n = OcrEngine::parse_integer(ctx.ocr(frame, lbl).full_text); n.has_value() && *n >= 1 && *n <= 60) {
                count = static_cast<int>(*n);
            }
            out[key] = count;
            break;
        }
    }
    return out;
}

int donate_in_war_popup(TaskContext& ctx,
                        const std::map<std::string, int>& targets,
                        const std::map<std::string, int>& already_in_castle) {
    cv::Mat pop;
    if (!ctx.capture(pop) || pop.empty()) {
        return 0;
    }
    OcrResult hdr_ocr;
    if (!is_war_donate_popup_open(ctx, pop, &hdr_ocr)) {
        return 0;
    }
    auto close_popup = [&]() {
        const auto pt = war_popup_close_pt(pop);
        ctx.tap_random(pt.first, pt.second, 4);
        ctx.sleep_interruptible(450);
    };
    if (contains_any(hdr_ocr.full_text, {"宝石增援", "快速增援"}) &&
        hdr_ocr.full_text.find("增援资源") == std::string::npos) {
        ctx.log_debug(kTaskTag, "战援界面当前处于宝石增援标签，跳过以避免消耗宝石");
        close_popup();
        return 0;
    }

    // Target semantics: top the castle up to the configured amount (do not re-donate on every run).
    std::map<std::string, int> remaining;
    for (const auto& [key, qty] : targets) {
        const auto it = already_in_castle.find(key);
        const int have = (it != already_in_castle.end()) ? it->second : 0;
        if (qty - have > 0) {
            remaining[key] = qty - have;
        }
    }

    // A single OCR miss during the troop-added animation must not be treated as "popup closed".
    // On false, `f` is replaced by the latest frame in which the popup was seen open.
    auto popup_really_closed = [&](cv::Mat& f) -> bool {
        if (is_war_donate_popup_open(ctx, f)) {
            return false;
        }
        for (int i = 0; i < 2 && !ctx.should_stop(); ++i) {
            if (!ctx.sleep_interruptible(150)) {
                break;
            }
            cv::Mat again;
            if (!ctx.capture(again) || again.empty()) {
                break;
            }
            if (is_war_donate_popup_open(ctx, again)) {
                f = std::move(again);
                return false;
            }
        }
        return true;
    };

    int donated = 0;
    bool popup_closed = false;
    int scroll_offset = 0;
    const RectI cap_roi = scale_roi(pop, 900, 136, 125, 40);
    const RectI grid_roi = scale_roi(pop, 260, 168, 760, 242);

    auto castle_is_full = [&](const cv::Mat& f) -> bool {
        const auto cap = parse_ratio_pair(ctx.ocr(f, cap_roi).full_text);
        return cap.has_value() && cap->first == cap->second;
    };
    auto any_left = [&]() {
        for (const auto& [_, rem] : remaining) {
            if (rem > 0) return true;
        }
        return false;
    };
    auto find_war_troop_pos = [&](const cv::Mat& frame, const std::string& name)
        -> std::optional<std::pair<int, int>> {
        for (const auto& cand : resolve_troop_template_candidates(name)) {
            const std::string tmpl = "troop_" + cand;
            if (ctx.matcher().has_template(tmpl)) {
                const auto m = ctx.matcher().find_template_multiscale(
                    frame, tmpl, 0.80, grid_roi, war_card_scales(frame, {1.0, 0.95, 1.05}));
                if (m.found) {
                    return std::make_pair(m.center_x(), m.center_y());
                }
            }
        }
        return std::nullopt;
    };
    auto swipe_war_grid = [&](bool scroll_left) -> bool {
        if (ctx.should_stop() || popup_closed || pop.empty()) {
            return false;
        }
        const cv::Mat before_grid = Matcher::crop_roi(pop, grid_roi).clone();
        const auto p_from = scroll_left ? scale_pt(pop, 900, 290) : scale_pt(pop, 420, 290);
        const auto p_to = scroll_left ? scale_pt(pop, 420, 290) : scale_pt(pop, 900, 290);
        ctx.swipe(p_from.first, p_from.second, p_to.first, p_to.second, 650, 12);
        if (!ctx.sleep_interruptible(450)) {
            return false;
        }
        if (!ctx.capture(pop) || pop.empty() || popup_really_closed(pop)) {
            popup_closed = true;
            return false;
        }
        if (Matcher::frame_diff_ratio(before_grid, Matcher::crop_roi(pop, grid_roi)) < 0.01) {
            return false;
        }
        if (scroll_left) {
            ++scroll_offset;
        } else {
            scroll_offset = std::max(0, scroll_offset - 1);
        }
        return true;
    };
    auto donate_unit_up_to = [&](std::pair<int, int> pos, int max_count) -> int {
        int got = 0;
        auto cap_before = parse_ratio_pair(ctx.ocr(pop, cap_roi).full_text);
        while (got < max_count && !ctx.should_stop() && !popup_closed) {
            if (!DonateTask::is_war_donate_slot_usable(pop, pos.first, pos.second)) {
                break;
            }
            ctx.tap_random(pos.first, pos.second, 3, 18);

            // Poll for the capacity counter / card to react (server round-trip can exceed 120 ms).
            bool effect = false;
            cv::Mat next_pop;
            std::optional<std::pair<int, int>> cap_after;
            for (int poll = 0; poll < 4 && !ctx.should_stop(); ++poll) {
                if (!ctx.sleep_interruptible(poll == 0 ? 160 : 140)) {
                    break;
                }
                if (!ctx.capture(next_pop) || next_pop.empty()) {
                    break;
                }
                if (popup_really_closed(next_pop)) {
                    popup_closed = true;
                    effect = true;
                    break;
                }
                const int hw = std::max(8, static_cast<int>(std::lround(34.0 * pop.cols / 1280.0)));
                const int hh = std::max(8, static_cast<int>(std::lround(38.0 * pop.rows / 720.0)));
                const RectI card_roi{pos.first - hw, pos.second - hh, hw * 2, hh * 2};
                const double diff = Matcher::frame_diff_ratio(
                    Matcher::crop_roi(pop, card_roi), Matcher::crop_roi(next_pop, card_roi));
                const double cap_diff = Matcher::frame_diff_ratio(
                    Matcher::crop_roi(pop, cap_roi), Matcher::crop_roi(next_pop, cap_roi));
                cap_after = parse_ratio_pair(ctx.ocr(next_pop, cap_roi).full_text);
                const bool cap_grew = cap_before.has_value() && cap_after.has_value() &&
                                      cap_after->first > cap_before->first;
                const bool became_disabled =
                    !DonateTask::is_war_donate_slot_usable(next_pop, pos.first, pos.second);
                if (cap_grew || cap_diff >= 0.008 || became_disabled || diff >= 0.014) {
                    effect = true;
                    break;
                }
            }
            if (!effect) {
                break;
            }
            ++got;
            if (popup_closed) {
                break;
            }
            pop = std::move(next_pop);
            cap_before = cap_after;
            if (cap_after.has_value() && cap_after->first == cap_after->second) {
                break;
            }
        }
        return got;
    };

    if (castle_is_full(pop)) {
        close_popup();
        return 0;
    }

    // Phase 1: Donate preset war troops across the horizontally scrolling card grid.
    for (int page = 0; page < 8 && !ctx.should_stop() && !popup_closed; ++page) {
        if (!any_left() || castle_is_full(pop)) {
            break;
        }
        if (page > 0 && !swipe_war_grid(true)) {
            break;
        }
        for (auto& [name, rem] : remaining) {
            if (rem <= 0 || ctx.should_stop() || popup_closed) {
                continue;
            }
            const auto pos = find_war_troop_pos(pop, name);
            if (!pos.has_value() || !DonateTask::is_war_donate_slot_usable(pop, pos->first, pos->second)) {
                continue;
            }
            const int got = donate_unit_up_to(*pos, rem);
            donated += got;
            rem -= got;
        }
    }

    if (any_left()) {
        std::string missing;
        for (const auto& [name, rem] : remaining) {
            if (rem > 0) {
                missing += (missing.empty() ? "" : "、") + name + "×" + std::to_string(rem);
            }
        }
        ctx.log_debug(kTaskTag, "战援预设未完全补齐（容量限制/未找到/不可用）：" + missing);
    }

    // Phase 2: If castle still has space after preset troops (either satisfied or remaining preset can't fit),
    // fill remaining space with 戈仑冰人 first, then 弓箭手.
    if (!popup_closed && !ctx.should_stop() && !castle_is_full(pop)) {
        ctx.log_debug(kTaskTag, "战援人口未满且预设兵种已捐完/不可继续捐赠，启动补全：优先戈仑冰人，其次弓箭手");
        auto locate_war_troop = [&](const std::string& unit_name, bool prefer_scroll_left)
            -> std::optional<std::pair<int, int>> {
            if (auto pos = find_war_troop_pos(pop, unit_name)) {
                return pos;
            }
            if (prefer_scroll_left) {
                if (scroll_offset == 0) {
                    for (int s = 0; s < 5 && !ctx.should_stop() && !popup_closed; ++s) {
                        if (!swipe_war_grid(true)) break;
                        if (auto pos = find_war_troop_pos(pop, unit_name)) return pos;
                    }
                } else {
                    const int max_back = scroll_offset + 2;
                    for (int s = 0; s < max_back && !ctx.should_stop() && !popup_closed; ++s) {
                        if (!swipe_war_grid(false)) break;
                        if (auto pos = find_war_troop_pos(pop, unit_name)) return pos;
                    }
                    for (int s = 0; s < 4 && !ctx.should_stop() && !popup_closed; ++s) {
                        if (!swipe_war_grid(true)) break;
                        if (auto pos = find_war_troop_pos(pop, unit_name)) return pos;
                    }
                }
            } else {
                for (int s = 0; s < 7 && !ctx.should_stop() && !popup_closed; ++s) {
                    if (!swipe_war_grid(false)) break;
                    if (auto pos = find_war_troop_pos(pop, unit_name)) return pos;
                }
            }
            return std::nullopt;
        };

        int ice_donated = 0;
        int archer_donated = 0;
        if (auto ice_pos = locate_war_troop("戈仑冰人", true)) {
            if (DonateTask::is_war_donate_slot_usable(pop, ice_pos->first, ice_pos->second)) {
                ice_donated = donate_unit_up_to(*ice_pos, 4);
                donated += ice_donated;
            }
        }
        if (!popup_closed && !ctx.should_stop() && !castle_is_full(pop)) {
            if (auto archer_pos = locate_war_troop("弓箭手", false)) {
                if (DonateTask::is_war_donate_slot_usable(pop, archer_pos->first, archer_pos->second)) {
                    archer_donated = donate_unit_up_to(*archer_pos, 20);
                    donated += archer_donated;
                }
            }
        }
        if (ice_donated > 0 || archer_donated > 0) {
            ctx.log_info(kTaskTag, "战援补全剩余人口：戈仑冰人×" + std::to_string(ice_donated) +
                                       "、弓箭手×" + std::to_string(archer_donated));
        }
    }

    if (!popup_closed && ctx.capture(pop) && !pop.empty() && is_war_donate_popup_open(ctx, pop)) {
        close_popup();
    }
    return donated;
}

// Performs 1 verified donation tap at (cx, cy). Returns:
//   1 = tap succeeded and donated 1 unit (sets out_popup_closed if request became full & popup closed)
//   0 = tap had no measurable effect
int try_verified_donate_tap(TaskContext& ctx,
                            const cv::Mat& before_frame,
                            int cx,
                            int cy,
                            const RectI& section_hdr_roi,
                            bool& out_popup_closed,
                            cv::Mat& out_after_frame) {
    out_popup_closed = false;
    if (has_green_gem_cost(before_frame, cx, cy)) {
        return 0;
    }
    ctx.tap_random(cx, cy, 3, 18);
    if (!ctx.sleep_interruptible(65)) {
        return 0;
    }

    const RectI modal_hdr = scale_roi(before_frame, 515, 76, 300, 34);
    const RectI modal_edge = scale_roi(before_frame, 515, 138, 14, 300);
    const RectI footer_roi = scale_roi(before_frame, 515, 612, 640, 82);
    const double sx = static_cast<double>(before_frame.cols) / 1280.0;
    const double sy = static_cast<double>(before_frame.rows) / 720.0;
    const int hw = std::max(8, static_cast<int>(std::lround(36.0 * sx)));
    const int hh = std::max(8, static_cast<int>(std::lround(46.0 * sy)));
    RectI card_roi;
    card_roi.x = std::clamp(cx - hw, 0, before_frame.cols - 1);
    card_roi.y = std::clamp(cy - hh, 0, before_frame.rows - 1);
    card_roi.w = std::clamp(hw * 2, 1, before_frame.cols - card_roi.x);
    card_roi.h = std::clamp(hh * 2 + static_cast<int>(std::lround(6.0 * sy)), 1, before_frame.rows - card_roi.y);

    constexpr int kPollWaitsMs[3] = {90, 90, 100};
    for (int attempt = 0; attempt < 3; ++attempt) {
        if (!ctx.sleep_interruptible(kPollWaitsMs[attempt])) {
            return 0;
        }
        if (!ctx.capture(out_after_frame) || out_after_frame.empty()) {
            return 0;
        }

        if (!DonateTask::is_donate_popup_visually_open(out_after_frame)) {
            const double modal_hdr_diff = Matcher::frame_diff_ratio(
                Matcher::crop_roi(before_frame, modal_hdr),
                Matcher::crop_roi(out_after_frame, modal_hdr));
            const double modal_edge_diff = Matcher::frame_diff_ratio(
                Matcher::crop_roi(before_frame, modal_edge),
                Matcher::crop_roi(out_after_frame, modal_edge));
            if ((modal_hdr_diff >= 0.06 || modal_edge_diff >= 0.06) &&
                !is_donate_popup_open(ctx, out_after_frame)) {
                out_popup_closed = true;
                return 1;
            }
        }

        const double card_diff = Matcher::frame_diff_ratio(
            Matcher::crop_roi(before_frame, card_roi),
            Matcher::crop_roi(out_after_frame, card_roi));
        double hdr_diff = 0.0;
        if (section_hdr_roi.valid()) {
            hdr_diff = Matcher::frame_diff_ratio(
                Matcher::crop_roi(before_frame, section_hdr_roi),
                Matcher::crop_roi(out_after_frame, section_hdr_roi));
        }
        const double footer_diff = Matcher::frame_diff_ratio(
            Matcher::crop_roi(before_frame, footer_roi),
            Matcher::crop_roi(out_after_frame, footer_roi));
        const bool became_disabled = !DonateTask::is_donate_slot_usable(out_after_frame, cx, cy);
        if (became_disabled || card_diff >= 0.014 || hdr_diff >= 0.008 || footer_diff >= 0.006) {
            return 1;
        }
    }
    return 0;
}

void dismiss_donate_popup(TaskContext& ctx) {
    for (int attempt = 0; attempt < 2 && !ctx.should_stop(); ++attempt) {
        cv::Mat after;
        if (!ctx.capture(after) || after.empty()) {
            return;
        }
        if (!DonateTask::is_donate_popup_visually_open(after) &&
            !is_donate_popup_open(ctx, after)) {
            return;
        }
        // Tap dark-dimmed safe background strictly above the modal (NEVER near x=1160..1262 Shop button!)
        const auto safe_outside = scale_pt(after, 700, 30);
        ctx.tap_random(safe_outside.first, safe_outside.second, 4);
        if (ctx.wait_until(800, 100, [](const cv::Mat& f) {
                return !DonateTask::is_donate_popup_visually_open(f);
            })) {
            ctx.sleep_interruptible(120);
            return;
        }
    }
}

struct DonateSectionRows {
    int y_limit = 572; // Start of "增援的部队和法术：" summary footer (1280x720 ref); never click >= y_limit
    int troop_hdr_y = -1;
    int spell_hdr_y = -1;
    int siege_hdr_y = -1;
    std::vector<int> troop_rows;
    std::vector<int> spell_rows;
    std::vector<int> siege_rows;
    std::vector<int> scroll_y_anchors;
};

DonateSectionRows infer_popup_rows(const cv::Mat& frame, const OcrResult& popup_ocr) {
    DonateSectionRows out;
    const double inv_sy = 720.0 / static_cast<double>(std::max(1, frame.rows));

    int troop_hdr_y = -1;
    int spell_hdr_y = -1;
    int siege_hdr_y = -1;
    int footer_y = 576;

    for (const auto& line : popup_ocr.lines) {
        const int y_ref = static_cast<int>(std::lround((line.y + line.h / 2) * inv_sy));
        if (line.text.find("增援的部队和法术") != std::string::npos ||
            line.text.find("已增援") != std::string::npos) {
            footer_y = std::min(footer_y, std::max(440, y_ref - 12));
        } else if (line.text.find("增援部队") != std::string::npos) {
            troop_hdr_y = y_ref;
        } else if (line.text.find("增援法术") != std::string::npos ||
                   (line.text.find("法术") != std::string::npos && y_ref < 540)) {
            spell_hdr_y = y_ref;
        } else if (line.text.find("增援攻城") != std::string::npos ||
                   line.text.find("攻城机器") != std::string::npos) {
            siege_hdr_y = y_ref;
        }
    }
    out.y_limit = footer_y;
    out.troop_hdr_y = troop_hdr_y;
    out.spell_hdr_y = spell_hdr_y;
    out.siege_hdr_y = siege_hdr_y;

    auto add_rows_between = [&](int hdr_y, int next_y, std::vector<int>& dst) {
        if (hdr_y < 120) return;
        const int max_center_y = std::min(next_y - 24, 545);
        const int r0 = hdr_y + 75;
        if (r0 + 18 < next_y && r0 <= 550) {
            dst.push_back(std::min(r0, max_center_y));
        }
        const int r1 = r0 + 114;
        if (r1 + 18 < next_y && r1 <= 550) {
            dst.push_back(std::min(r1, max_center_y));
        }
    };

    if (troop_hdr_y > 0) {
        int next_y = footer_y;
        if (spell_hdr_y > troop_hdr_y) next_y = std::min(next_y, spell_hdr_y);
        if (siege_hdr_y > troop_hdr_y) next_y = std::min(next_y, siege_hdr_y);
        add_rows_between(troop_hdr_y, next_y, out.troop_rows);
    } else if (spell_hdr_y < 0 && siege_hdr_y < 0) {
        out.troop_hdr_y = 163;
        out.troop_rows = {238, 352};
    }

    if (spell_hdr_y > 0) {
        int next_y = (siege_hdr_y > spell_hdr_y) ? std::min(footer_y, siege_hdr_y) : footer_y;
        add_rows_between(spell_hdr_y, next_y, out.spell_rows);
    } else if (508 + 18 < footer_y && troop_hdr_y <= 185) {
        out.spell_hdr_y = 433;
        out.spell_rows = {508};
    }

    if (siege_hdr_y > 0) {
        add_rows_between(siege_hdr_y, footer_y, out.siege_rows);
    }

    if (!out.troop_rows.empty()) out.scroll_y_anchors.push_back(out.troop_rows.front());
    if (!out.spell_rows.empty()) out.scroll_y_anchors.push_back(out.spell_rows.front());
    if (!out.siege_rows.empty()) out.scroll_y_anchors.push_back(out.siege_rows.front());
    return out;
}

// Donate matching units inside an open 2025/2026 CoC donation popup (Troops, Spells & Siege).
int donate_in_open_popup(TaskContext& ctx,
                         const std::vector<std::string>& troops_whitelist,
                         const std::vector<std::string>& spells_whitelist) {
    cv::Mat frame;
    if (!ctx.capture(frame) || frame.empty()) {
        return 0;
    }

    OcrResult popup_ocr;
    if (!is_donate_popup_open(ctx, frame, &popup_ocr)) {
        return 0;
    }

    // Never spend gems: ensure Resource tab is active (never Gem quick-donate tab).
    if (is_gem_donate_tab_active(frame, &popup_ocr)) {
        const auto res_tab = scale_pt(frame, 915, 100);
        ctx.tap_random(res_tab.first, res_tab.second, 4);
        ctx.sleep_interruptible(300);
        if (!ctx.capture(frame) || frame.empty() ||
            !is_donate_popup_open(ctx, frame, &popup_ocr) ||
            is_gem_donate_tab_active(frame, &popup_ocr)) {
            ctx.log_debug(kTaskTag, "当前处于宝石增援视图，跳过以避免消耗宝石");
            dismiss_donate_popup(ctx);
            return 0;
        }
    }

    int donated = 0;
    bool popup_closed = false;
    DonateSectionRows layout = infer_popup_rows(frame, popup_ocr);

    std::vector<std::string> targets;
    targets.insert(targets.end(), troops_whitelist.begin(), troops_whitelist.end());
    targets.insert(targets.end(), spells_whitelist.begin(), spells_whitelist.end());

    auto make_section_hdr_roi = [&](int hdr_y) -> RectI {
        if (hdr_y >= 120) {
            return scale_roi(frame, 515, std::max(120, hdr_y - 16), 260, 34);
        }
        return scale_roi(frame, 515, 148, 260, 34);
    };

    if (!targets.empty()) {
        auto scan_targets_visible = [&]() {
            const RectI body_roi = scale_roi(frame, 515, 138, 650, std::max(80, layout.y_limit - 138));
            for (const auto& unit : targets) {
                if (ctx.should_stop() || popup_closed) break;
                if (!ctx.capture(frame) || frame.empty() || !is_donate_popup_open(ctx, frame)) {
                    popup_closed = true;
                    break;
                }

                std::optional<std::pair<int, int>> slot_pt;
                for (const auto& cand : resolve_troop_template_candidates(unit)) {
                    const std::string tmpl = "troop_" + cand;
                    auto m = ctx.matcher().find_template_variants(frame, tmpl, 0.78, body_roi);
                    if (m.found) {
                        slot_pt = {m.center_x(), m.center_y()};
                        break;
                    }
                }
                if (!slot_pt.has_value()) {
                    const OcrResult r = ctx.ocr(frame, body_roi);
                    for (const auto& line : r.lines) {
                        if (line.text.find(unit) != std::string::npos) {
                            slot_pt = {line.x + line.w / 2, line.y + line.h / 2};
                            break;
                        }
                    }
                }
                if (!slot_pt.has_value() || !DonateTask::is_donate_slot_usable(frame, slot_pt->first, slot_pt->second)) {
                    continue;
                }

                for (int k = 0; k < 10 && !ctx.should_stop() && !popup_closed; ++k) {
                    if (!DonateTask::is_donate_slot_usable(frame, slot_pt->first, slot_pt->second)) {
                        break;
                    }
                    cv::Mat next_frame;
                    const int d = try_verified_donate_tap(
                        ctx, frame, slot_pt->first, slot_pt->second, RectI{}, popup_closed, next_frame);
                    if (d <= 0) {
                        break;
                    }
                    donated += d;
                    frame = std::move(next_frame);
                }
            }
        };

        for (int h = 0; h < 4 && !ctx.should_stop() && !popup_closed; ++h) {
            scan_targets_visible();
            if (popup_closed || h == 3 || layout.troop_rows.empty()) {
                break;
            }
            const int sy_ref = layout.troop_rows.front();
            const auto p_from = scale_pt(frame, 1090, sy_ref);
            const auto p_to = scale_pt(frame, 550, sy_ref);
            const RectI sec_roi = scale_roi(frame, 515, std::max(140, sy_ref - 48), 640, 210);
            const cv::Mat prev_crop = Matcher::crop_roi(frame, sec_roi).clone();
            ctx.swipe(p_from.first, p_from.second, p_to.first, p_to.second, 260, 12);
            if (!ctx.sleep_interruptible(220) || !ctx.capture(frame) || frame.empty()) {
                break;
            }
            if (!DonateTask::is_donate_popup_visually_open(frame)) {
                popup_closed = true;
                break;
            }
            if (Matcher::frame_diff_ratio(prev_crop, Matcher::crop_roi(frame, sec_roi)) < 0.012) {
                break;
            }
        }

        if (!popup_closed && !ctx.should_stop() && donated == 0 && !frame.empty()) {
            const auto v_from = scale_pt(frame, 840, 520);
            const auto v_to = scale_pt(frame, 840, 210);
            ctx.swipe(v_from.first, v_from.second, v_to.first, v_to.second, 320, 14);
            if (ctx.sleep_interruptible(280) && ctx.capture(frame) && !frame.empty() &&
                is_donate_popup_open(ctx, frame, &popup_ocr)) {
                layout = infer_popup_rows(frame, popup_ocr);
                scan_targets_visible();
            }
        }
    } else {
        // Empty whitelists: scan ALL usable colored card slots across horizontal pages and vertical scroll.
        auto scan_section_horizontally = [&](const std::vector<int>& rows,
                                             int hdr_ref_y,
                                             int max_taps_per_slot,
                                             int max_h_swipes) {
            if (rows.empty() || popup_closed || ctx.should_stop()) {
                return;
            }
            const RectI hdr_roi = make_section_hdr_roi(hdr_ref_y);
            const int swipe_ref_y = rows.front();
            const int sec_top_y = std::max(140, rows.front() - 52);
            const int sec_bot_y = std::min(layout.y_limit, rows.back() + 52);
            const RectI sec_roi = scale_roi(frame, 515, sec_top_y, 640, std::max(60, sec_bot_y - sec_top_y));

            for (int h_page = 0; h_page <= max_h_swipes && !ctx.should_stop() && !popup_closed; ++h_page) {
                for (int row_ref_y : rows) {
                    if (ctx.should_stop() || popup_closed) return;
                    const std::vector<int> cx_list = DonateTask::find_usable_slots_in_row(frame, row_ref_y);
                    const int cy = scale_pt(frame, 562, row_ref_y).second;
                    for (int cx : cx_list) {
                        if (ctx.should_stop() || popup_closed) return;
                        for (int tap_i = 0; tap_i < max_taps_per_slot && !ctx.should_stop() && !popup_closed; ++tap_i) {
                            if (!DonateTask::is_donate_slot_usable(frame, cx, cy)) {
                                break;
                            }
                            cv::Mat next_frame;
                            const int d = try_verified_donate_tap(
                                ctx, frame, cx, cy, hdr_roi, popup_closed, next_frame);
                            if (d <= 0) {
                                break;
                            }
                            donated += d;
                            frame = std::move(next_frame);
                        }
                    }
                }

                if (popup_closed || h_page >= max_h_swipes || ctx.should_stop()) {
                    break;
                }
                const cv::Mat prev_sec = Matcher::crop_roi(frame, sec_roi).clone();
                const auto p_from = scale_pt(frame, 1090, swipe_ref_y);
                const auto p_to = scale_pt(frame, 550, swipe_ref_y);
                ctx.swipe(p_from.first, p_from.second, p_to.first, p_to.second, 260, 12);
                if (!ctx.sleep_interruptible(220) || !ctx.capture(frame) || frame.empty()) {
                    break;
                }
                if (!DonateTask::is_donate_popup_visually_open(frame)) {
                    popup_closed = true;
                    break;
                }
                if (Matcher::frame_diff_ratio(prev_sec, Matcher::crop_roi(frame, sec_roi)) < 0.012) {
                    break; // Reached rightmost card of this section
                }
            }
        };

        const bool scanned_spells_before_scroll = !layout.spell_rows.empty();
        scan_section_horizontally(layout.troop_rows, layout.troop_hdr_y, 10, 4);
        if (!popup_closed) {
            scan_section_horizontally(layout.spell_rows, layout.spell_hdr_y, 4, 2);
        }
        if (!popup_closed) {
            if (!layout.siege_rows.empty()) {
                scan_section_horizontally(layout.siege_rows, layout.siege_hdr_y, 2, 2);
            } else if (!frame.empty()) {
                // Siege Machines (and clipped Spell row on smaller viewports) lie below the fold: scroll down vertically
                const RectI body_roi = scale_roi(frame, 515, 145, 640, 410);
                const cv::Mat before_v = Matcher::crop_roi(frame, body_roi).clone();
                const auto v_from = scale_pt(frame, 840, 520);
                const auto v_to = scale_pt(frame, 840, 210);
                ctx.swipe(v_from.first, v_from.second, v_to.first, v_to.second, 320, 14);
                if (ctx.sleep_interruptible(280) && ctx.capture(frame) && !frame.empty()) {
                    if (!DonateTask::is_donate_popup_visually_open(frame)) {
                        popup_closed = true;
                    } else if (Matcher::frame_diff_ratio(before_v, Matcher::crop_roi(frame, body_roi)) >= 0.02 &&
                               is_donate_popup_open(ctx, frame, &popup_ocr)) {
                        layout = infer_popup_rows(frame, popup_ocr);
                        if (!scanned_spells_before_scroll && !layout.spell_rows.empty()) {
                            scan_section_horizontally(layout.spell_rows, layout.spell_hdr_y, 4, 2);
                        }
                        if (!popup_closed && !layout.siege_rows.empty()) {
                            scan_section_horizontally(layout.siege_rows, layout.siege_hdr_y, 2, 2);
                        }
                    }
                }
            }
        }
    }

    if (!popup_closed) {
        dismiss_donate_popup(ctx);
    }
    return donated;
}

} // namespace

std::optional<std::pair<int, int>> find_chat_drawer_handle(const cv::Mat& frame) {
    if (frame.empty() || frame.cols < 64 || frame.rows < 36) {
        return std::nullopt;
    }
    const double sx = static_cast<double>(frame.cols) / 1280.0;
    const double sy = static_cast<double>(frame.rows) / 720.0;

    // Clan/Public chat drawer puts the handle at x~522; the wider "聊天群组" (group chat) drawer
    // pushes the whole right-edge tab strip to x~660. Search the whole span for the orange tab.
    const RectI search = scale_roi(frame, 470, 280, 280, 165);
    const cv::Mat crop = Matcher::crop_roi(frame, search);
    if (crop.empty()) {
        return std::nullopt;
    }
    cv::Mat hsv;
    cv::Mat mask;
    cv::cvtColor(crop, hsv, cv::COLOR_BGR2HSV);
    cv::inRange(hsv, cv::Scalar(8, 140, 150), cv::Scalar(26, 255, 255), mask);

    cv::Mat labels;
    cv::Mat stats;
    cv::Mat centroids;
    const int n = cv::connectedComponentsWithStats(mask, labels, stats, centroids, 8, CV_32S);

    std::optional<std::pair<int, int>> best;
    int best_area = 0;
    for (int i = 1; i < n; ++i) {
        const int w = stats.at<int>(i, cv::CC_STAT_WIDTH);
        const int h = stats.at<int>(i, cv::CC_STAT_HEIGHT);
        const int area = stats.at<int>(i, cv::CC_STAT_AREA);
        const double w_ref = w / sx;
        const double h_ref = h / sy;
        if (w_ref < 34.0 || w_ref > 90.0 || h_ref < 55.0 || h_ref > 125.0 || h_ref < w_ref) {
            continue;
        }
        if (area < 0.55 * static_cast<double>(w) * static_cast<double>(h)) {
            continue;
        }
        const int cx = search.x + stats.at<int>(i, cv::CC_STAT_LEFT) + w / 2;
        const int cy = search.y + stats.at<int>(i, cv::CC_STAT_TOP) + h / 2;

        // The tab strip is glued to the dark drawer body: the column just left of the tabs is a dark
        // grey gap for most of the screen height (never bright village grass/buildings).
        const int gap_x = cx - static_cast<int>(std::lround(56.0 * sx));
        const RectI gap{gap_x, static_cast<int>(std::lround(150.0 * sy)),
                        std::max(2, static_cast<int>(std::lround(10.0 * sx))),
                        static_cast<int>(std::lround(420.0 * sy))};
        const cv::Mat gap_crop = Matcher::crop_roi(frame, gap);
        if (gap_crop.empty()) {
            continue;
        }
        cv::Mat gap_hsv;
        cv::cvtColor(gap_crop, gap_hsv, cv::COLOR_BGR2HSV);
        int dark = 0;
        const int total = gap_hsv.rows * gap_hsv.cols;
        for (int y = 0; y < gap_hsv.rows; ++y) {
            const cv::Vec3b* row = gap_hsv.ptr<cv::Vec3b>(y);
            for (int x = 0; x < gap_hsv.cols; ++x) {
                if (row[x][2] < 115 && row[x][1] < 90) {
                    ++dark;
                }
            }
        }
        if (total <= 0 || dark < total / 2) {
            continue;
        }
        if (area > best_area) {
            best_area = area;
            best = std::make_pair(cx, cy);
        }
    }
    return best;
}

namespace {

std::vector<double> native_scales(const cv::Mat& frame) {
    // Templates are cut from 1280x720 frames; adapt to other capture sizes.
    const double base = static_cast<double>(frame.cols) / 1280.0;
    return {base, base * 0.95, base * 1.05};
}

} // namespace

std::map<std::string, int> read_war_castle_counts(TaskContext& ctx,
                                                  const cv::Mat& frame,
                                                  const std::map<std::string, int>& war_troops) {
    return read_war_castle_contents(ctx, frame, canonical_war_targets(war_troops));
}

std::optional<std::pair<int, int>> locate_chat_drawer_handle(TaskContext& ctx, const cv::Mat& frame) {
    if (frame.empty()) {
        return std::nullopt;
    }
    // Template "clan_chat_open" = orange '<' collapse tab; search the whole span the tab strip can occupy
    // (x~522 clan/public drawer, x~660 wider "聊天群组" drawer).
    if (ctx.matcher().has_template("clan_chat_open")) {
        const auto m = ctx.matcher().find_template_multiscale(
            frame, "clan_chat_open", 0.80, scale_roi(frame, 440, 280, 340, 170), native_scales(frame));
        if (m.found) {
            return std::make_pair(m.center_x(), m.center_y());
        }
    }
    return find_chat_drawer_handle(frame);
}

std::optional<std::pair<int, int>> locate_clan_chat_tab(TaskContext& ctx, const cv::Mat& frame) {
    if (frame.empty()) {
        return std::nullopt;
    }
    // Template "chat_tab_clan" = red shield + swords icon of the clan channel tab (active or not).
    if (ctx.matcher().has_template("chat_tab_clan")) {
        const auto m = ctx.matcher().find_template_multiscale(
            frame, "chat_tab_clan", 0.75, scale_roi(frame, 440, 150, 340, 170), native_scales(frame));
        if (m.found) {
            return std::make_pair(m.center_x(), m.center_y());
        }
    }
    // Fallback: clan tab sits ~112px (ref) above the collapse handle on the same column.
    if (const auto h = locate_chat_drawer_handle(ctx, frame)) {
        const int dy = static_cast<int>(std::lround(112.0 * frame.rows / 720.0));
        return std::make_pair(h->first, std::max(0, h->second - dy));
    }
    return std::nullopt;
}

int chat_drawer_x_offset(const cv::Mat& frame) {
    if (const auto h = find_chat_drawer_handle(frame)) {
        const int ref_x = static_cast<int>(std::lround(h->first * 1280.0 / frame.cols));
        return ref_x - 522;
    }
    return 0;
}

bool is_any_chat_drawer_open(const cv::Mat& frame) {
    if (frame.empty()) {
        return false;
    }
    if (find_chat_drawer_handle(frame).has_value()) {
        return true;
    }
    const RectI collapse_roi = scale_roi(frame, 495, 310, 65, 102);
    return Matcher::color_ratio_hsv(
        frame, collapse_roi, cv::Scalar(10, 140, 150), cv::Scalar(28, 255, 255)) > 0.22;
}

bool is_clan_chat_tab_active(TaskContext& ctx, const cv::Mat& frame) {
    if (frame.empty()) {
        return false;
    }
    const auto handle = locate_chat_drawer_handle(ctx, frame);
    if (!handle.has_value() && !is_any_chat_drawer_open(frame)) {
        return false;
    }
    // The wide "聊天群组" drawer (tab strip shifted right) is never the clan channel.
    const int dx = handle.has_value()
        ? static_cast<int>(std::lround(handle->first * 1280.0 / frame.cols)) - 522
        : chat_drawer_x_offset(frame);
    if (dx > 60) {
        return false;
    }

    auto mean_brightness = [&](int x, int y, int w, int h) -> double {
        const cv::Mat crop = Matcher::crop_roi(frame, scale_roi(frame, x, y, w, h));
        if (crop.empty()) return 0.0;
        const cv::Scalar m = cv::mean(crop);
        return (m[0] + m[1] + m[2]) / 3.0;
    };

    // Icon-free top strips of the 3 right-edge vertical tabs: Horn (公频), Sword (部落), People (好友)
    const double b_pub = mean_brightness(496, 92, 50, 22);
    const double b_clan = mean_brightness(496, 200, 50, 20);
    const double b_friends = mean_brightness(496, 424, 50, 20);

    // Hard reject when Tab 2 background is NOT clearly brighter than Public and Friends tabs
    if (b_clan <= b_pub + 10.0 || b_clan <= b_friends + 10.0) {
        return false;
    }
    if (b_clan > b_pub + 18.0 && b_clan > b_friends + 18.0) {
        return true;
    }

    const OcrResult top_ocr = ctx.ocr(frame, scale_roi(frame, 10, 4, 470, 130));
    const OcrResult bot_ocr = ctx.ocr(frame, scale_roi(frame, 8, 635, 320, 82));
    const bool has_top_clan = contains_any(top_ocr.full_text, {"钉选", "在线"});
    const bool has_bot_clan = contains_any(bot_ocr.full_text, {"部落消息", "发送消息", "请求增援"});
    return has_top_clan || has_bot_clan;
}

int detect_cwl_active_day(const cv::Mat& frame) {
    if (frame.empty()) {
        return 0;
    }
    int colored_tabs = 0;
    int best_day = 0;
    double best_green = 0.0;
    for (int i = 0; i < 7; ++i) {
        const RectI tab_roi = scale_roi(frame, 337 + i * 102 - 34, 610, 68, 86);
        const double orange = Matcher::color_ratio_hsv(
            frame, tab_roi, cv::Scalar(10, 140, 150), cv::Scalar(28, 255, 255));
        const double green = Matcher::color_ratio_hsv(
            frame, tab_roi, cv::Scalar(35, 110, 90), cv::Scalar(85, 255, 255));
        if (orange > 0.18 || green > 0.18) {
            ++colored_tabs;
        }
        if (green > 0.18 && green > best_green) {
            best_green = green;
            best_day = i + 1;
        }
    }
    return (colored_tabs >= 3) ? best_day : 0;
}

bool is_war_donate_button_grey(const cv::Mat& frame) {
    if (frame.empty()) {
        return false;
    }
    // Face of the "增援" button in the selected war base's bottom bar (1280x720 ref).
    const RectI btn_face = scale_roi(frame, 410, 535, 130, 30);
    const double face_grey = Matcher::color_ratio_hsv(
        frame, btn_face, cv::Scalar(0, 0, 150), cv::Scalar(180, 40, 255));
    const double face_green = Matcher::color_ratio_hsv(
        frame, btn_face, cv::Scalar(30, 85, 65), cv::Scalar(85, 255, 255));
    return face_grey > 0.45 && face_green < 0.10;
}

bool is_war_donate_slot_usable(const cv::Mat& frame, int cx, int cy) {
    if (frame.empty()) {
        return false;
    }
    const double ref_x = cx * (1280.0 / static_cast<double>(frame.cols));
    const double ref_y = cy * (720.0 / static_cast<double>(frame.rows));
    if (ref_x < 264.0 || ref_x > 1014.0 || ref_y < 170.0 || ref_y > 406.0) {
        return false;
    }
    return is_slot_colored_non_gem(frame, cx, cy);
}

bool is_donate_slot_usable(const cv::Mat& frame, int cx, int cy) {
    if (frame.empty()) {
        return false;
    }
    // Guard: reject points outside the 1280x720 card area (header gem tab y<170 or bottom summary y>=572)
    const double inv_sx = 1280.0 / static_cast<double>(frame.cols);
    const double inv_sy = 720.0 / static_cast<double>(frame.rows);
    const double ref_x = cx * inv_sx;
    const double ref_y = cy * inv_sy;
    if (ref_x < 520.0 || ref_x > 1140.0 || ref_y < 175.0 || ref_y >= 572.0) {
        return false;
    }
    return is_slot_colored_non_gem(frame, cx, cy);
}

bool is_donate_popup_visually_open(const cv::Mat& frame) {
    if (frame.empty()) {
        return false;
    }
    const double lb = Matcher::color_ratio_hsv(
        frame, scale_roi(frame, 503, 145, 11, 410),
        cv::Scalar(0, 0, 185), cv::Scalar(180, 35, 255));
    if (lb < 0.70) {
        return false;
    }
    const double rb = Matcher::color_ratio_hsv(
        frame, scale_roi(frame, 1165, 145, 11, 410),
        cv::Scalar(0, 0, 185), cv::Scalar(180, 35, 255));
    if (rb < 0.70) {
        return false;
    }
    const cv::Mat dim_crop = Matcher::crop_roi(frame, scale_roi(frame, 75, 76, 150, 36));
    if (dim_crop.empty()) {
        return false;
    }
    cv::Mat dim_hsv;
    cv::cvtColor(dim_crop, dim_hsv, cv::COLOR_BGR2HSV);
    return cv::mean(dim_hsv)[2] <= 92.0;
}

std::vector<int> find_usable_slots_in_row(const cv::Mat& frame, int row_ref_y) {
    std::vector<int> out;
    if (frame.empty() || frame.cols <= 0 || frame.rows <= 0) {
        return out;
    }
    const double sx = static_cast<double>(frame.cols) / 1280.0;
    const double sy = static_cast<double>(frame.rows) / 720.0;
    const int cy = std::clamp(static_cast<int>(std::lround(row_ref_y * sy)), 0, frame.rows - 1);
    const int hh = std::max(6, static_cast<int>(std::lround(22.0 * sy)));
    const int y0 = std::max(0, cy - hh);
    const int y1 = std::min(frame.rows, cy + hh + 1);
    const int x_min = std::clamp(static_cast<int>(std::lround(518.0 * sx)), 0, frame.cols - 1);
    const int x_max = std::clamp(static_cast<int>(std::lround(1158.0 * sx)), x_min + 1, frame.cols);

    cv::Mat strip_hsv;
    cv::cvtColor(frame(cv::Rect(x_min, y0, x_max - x_min, y1 - y0)), strip_hsv, cv::COLOR_BGR2HSV);
    const int rows_n = strip_hsv.rows;
    const int cols_n = strip_hsv.cols;
    if (rows_n <= 0 || cols_n <= 0) {
        return out;
    }

    std::vector<uint8_t> active(cols_n, 0);
    for (int x = 0; x < cols_n; ++x) {
        int hit = 0;
        for (int y = 0; y < rows_n; ++y) {
            const cv::Vec3b& p = strip_hsv.at<cv::Vec3b>(y, x);
            if (p[1] >= 45 && p[2] >= 70) {
                ++hit;
            }
        }
        if (static_cast<double>(hit) / static_cast<double>(rows_n) >= 0.15) {
            active[x] = 1;
        }
    }

    const int gap_bridge = std::max(2, static_cast<int>(std::lround(4.0 * sx)));
    const int min_run_w = std::max(12, static_cast<int>(std::lround(28.0 * sx)));
    const double card_step = std::max(20.0, 88.0 * sx);

    std::vector<std::pair<int, int>> runs;
    int run_start = -1;
    int last_on = -1;
    for (int x = 0; x < cols_n; ++x) {
        if (active[x]) {
            if (run_start < 0) {
                run_start = x;
            }
            last_on = x;
        } else if (run_start >= 0 && (x - last_on) > gap_bridge) {
            runs.emplace_back(x_min + run_start, x_min + last_on);
            run_start = -1;
        }
    }
    if (run_start >= 0) {
        runs.emplace_back(x_min + run_start, x_min + last_on);
    }

    for (const auto& [rx0, rx1] : runs) {
        const int run_w = rx1 - rx0 + 1;
        if (run_w < min_run_w) {
            continue;
        }
        const int n = std::max(1, static_cast<int>(std::lround(static_cast<double>(run_w) / card_step)));
        for (int i = 0; i < n; ++i) {
            const int cx = static_cast<int>(std::lround(
                static_cast<double>(rx0) + (static_cast<double>(i) + 0.5) * static_cast<double>(run_w) /
                                               static_cast<double>(n)));
            if (is_donate_slot_usable(frame, cx, cy)) {
                out.push_back(cx);
            }
        }
    }
    return out;
}

std::vector<std::pair<int, int>> find_chat_donate_buttons(const cv::Mat& frame, const OcrResult& chat_ocr) {
    std::vector<std::pair<int, int>> out;
    if (frame.empty()) {
        return out;
    }
    const double inv_sx = 1280.0 / static_cast<double>(frame.cols);
    const int pad_x = std::max(10, static_cast<int>(std::lround(24.0 * frame.cols / 1280.0)));
    const int pad_y = std::max(6, static_cast<int>(std::lround(10.0 * frame.rows / 720.0)));
    const int min_sep_y = std::max(16, static_cast<int>(std::lround(30.0 * frame.rows / 720.0)));

    for (const auto& line : chat_ocr.lines) {
        const std::string t = trim_ascii_whitespace(line.text);
        if (t != "增援" && t != "捐兵" && t != "捐献") {
            continue;
        }
        const int cx = line.x + line.w / 2;
        const int cy = line.y + line.h / 2;
        const double ref_cx = cx * inv_sx;
        // Real [增援] buttons live on the right side of each request card (1280px ref x ~ 322..441);
        // centered buttons like [复制] / [观看] sit at x ~ 189..309 and must NEVER be clicked.
        if (ref_cx < 305.0 || ref_cx > 475.0) {
            continue;
        }
        RectI btn_box;
        btn_box.x = std::max(0, line.x - pad_x);
        btn_box.y = std::max(0, line.y - pad_y);
        btn_box.w = std::min(frame.cols - btn_box.x, line.w + pad_x * 2);
        btn_box.h = std::min(frame.rows - btn_box.y, line.h + pad_y * 2);
        const double green_ratio = Matcher::color_ratio_hsv(
            frame, btn_box, cv::Scalar(30, 85, 65), cv::Scalar(85, 255, 255));
        if (green_ratio < 0.18) {
            continue;
        }

        bool duplicate = false;
        for (const auto& prev : out) {
            if (std::abs(prev.second - cy) < min_sep_y && std::abs(prev.first - cx) < pad_x * 3) {
                duplicate = true;
                break;
            }
        }
        if (!duplicate) {
            out.emplace_back(cx, cy);
        }
    }

    // Bottom-up order (largest y first)
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) {
        return a.second > b.second;
    });
    return out;
}

BotMode evaluate_mode(const VmProfile& profile,
                      const DonateModeState& prev_state,
                      const ResourceSnapshot& res,
                      DonateModeState& out_state) {
    out_state = prev_state;

    if (!profile.donate.mode_switch_enabled) {
        out_state.mode = BotMode::Normal;
        out_state.entered_by_schedule = false;
        out_state.entered_by_resource = false;
        out_state.reason = "未开启模式互切";
        return BotMode::Normal;
    }

    const std::string& trig = profile.donate.switch_trigger;
    const bool use_schedule = (trig == "schedule" || trig == "both");
    const bool use_resource = (trig == "resource" || trig == "both");

    // 1. Schedule window evaluation (supports overnight wrap)
    bool in_schedule = false;
    if (use_schedule) {
        auto start_opt = parse_hhmm(profile.donate.schedule_donate_start);
        auto end_opt = parse_hhmm(profile.donate.schedule_donate_end);
        if (start_opt.has_value() && end_opt.has_value()) {
            const int now_min = current_minutes_of_day();
            in_schedule = is_in_schedule_window(now_min, *start_opt, *end_opt);
        }
    }
    out_state.entered_by_schedule = in_schedule;

    // 2. Resource hysteresis evaluation (enter >= enter_pct, exit <= exit_pct)
    bool in_resource = prev_state.entered_by_resource;
    bool has_valid_pcts = false;
    bool all_high = false;
    bool any_low = false;
    const int enter_pct = std::clamp(profile.donate.resource_enter_donate_pct, 1, 100);
    const int exit_pct = std::clamp(profile.donate.resource_exit_donate_pct, 0, enter_pct - 1);

    if (!use_resource) {
        in_resource = false;
    } else if (res.valid) {
        std::vector<int> pcts;
        if (res.gold_pct >= 0) pcts.push_back(res.gold_pct);
        if (res.elixir_pct >= 0) pcts.push_back(res.elixir_pct);
        if (res.dark_pct >= 0) pcts.push_back(res.dark_pct);

        if (!pcts.empty()) {
            has_valid_pcts = true;
            all_high = std::all_of(pcts.begin(), pcts.end(), [enter_pct](int p) {
                return p >= enter_pct;
            });
            any_low = std::any_of(pcts.begin(), pcts.end(), [exit_pct](int p) {
                return p <= exit_pct;
            });

            if (all_high) {
                in_resource = true;
            } else if (any_low) {
                in_resource = false;
            }
            // Otherwise stay in previous hysteresis state
        }
    }
    out_state.entered_by_resource = in_resource;

    // 3. Combine triggers:
    // - "schedule": active during scheduled window
    // - "resource": forced by >= enter_pct until any resource <= exit_pct
    // - "both": >= enter_pct forces DonateOnly even outside schedule (until <= exit_pct),
    //           AND inside schedule immediately enters DonateOnly whenever all resources > exit_pct.
    bool enter_by_triggers = false;
    bool schedule_above_min = false;
    if (trig == "both") {
        schedule_above_min =
            in_schedule && (!has_valid_pcts ? (prev_state.mode == BotMode::DonateOnly) : !any_low);
        enter_by_triggers = in_resource || schedule_above_min;
    } else {
        enter_by_triggers = out_state.entered_by_schedule || out_state.entered_by_resource;
    }

    if (enter_by_triggers) {
        out_state.mode = BotMode::DonateOnly;
        if (trig == "both") {
            if (in_resource && !in_schedule) {
                out_state.reason = "金/水/黑资源均达到 " + std::to_string(enter_pct) + "%（强制进入纯捐兵）";
            } else if (in_resource && in_schedule) {
                out_state.reason = "定时时段内且资源达到高阈值";
            } else {
                out_state.reason = "定时时段内且资源高于最低阈值 " + std::to_string(exit_pct) + "%";
            }
        } else if (out_state.entered_by_schedule) {
            out_state.reason = "处于纯捐兵定时时段 " +
                               profile.donate.schedule_donate_start + "–" +
                               profile.donate.schedule_donate_end;
        } else {
            out_state.reason = "金/水/黑资源均达到 " +
                               std::to_string(enter_pct) + "%";
        }
    } else {
        out_state.mode = BotMode::Normal;
        if (trig == "both" && in_schedule && has_valid_pcts && any_low) {
            out_state.reason = "定时时段内但资源低于 " + std::to_string(exit_pct) + "%，切回正常打鱼";
        } else if (prev_state.mode == BotMode::DonateOnly) {
            out_state.reason = "退出条件满足，切回正常打鱼模式";
        } else {
            out_state.reason = "正常打鱼与捐兵时段";
        }
    }

    return out_state.mode;
}

int war_donate_interval_seconds(bool is_cwl) {
    // 联赛每 6 小时巡检一次，普通部落战每天（24 小时）巡检一次
    return is_cwl ? (6 * 3600) : (24 * 3600);
}

int run_daily_donations(TaskContext& ctx, int watch_seconds) {
    if (ctx.should_stop()) {
        return 0;
    }
    const auto profile = ctx.profile();
    if (!profile.donate.daily_donate_enabled) {
        return 0;
    }

    if (!GuardTask::ensure_home(ctx)) {
        return 0;
    }

    ctx.set_status("扫描部落捐兵");
    if (!open_chat_panel(ctx)) {
        ctx.log_debug(kTaskTag, "未能打开部落聊天栏");
        return 0;
    }

    // Scroll all the way to the newest messages at the very bottom first
    const int bottom_swipes = scroll_chat_to_bottom(ctx, 12);
    ctx.log_debug(kTaskTag, "已滑动至部落聊天最底部 (" + std::to_string(bottom_swipes) + " 次)");

    cv::Mat frame;
    int total_donated = 0;
    int unlogged_donated = 0;
    cv::Mat unfulfillable_chat_snapshot;
    std::chrono::steady_clock::time_point unfulfillable_until{};

    auto scan_visible_chat = [&]() -> int {
        if (!ctx.capture(frame) || frame.empty()) {
            return -1;
        }
        if (DonateTask::is_donate_popup_visually_open(frame)) {
            dismiss_donate_popup(ctx);
            if (!ctx.capture(frame) || frame.empty()) {
                return -1;
            }
        }
        const RectI chat_roi = scale_roi(frame, 10, 128, 468, 505);
        const auto now = std::chrono::steady_clock::now();
        if (!unfulfillable_chat_snapshot.empty() && now < unfulfillable_until) {
            const double diff = Matcher::frame_diff_ratio(
                unfulfillable_chat_snapshot, Matcher::crop_roi(frame, chat_roi));
            if (diff < 0.025) {
                return 0;
            }
            unfulfillable_chat_snapshot.release();
        }

        // ~2ms green [增援] button strip pre-check (tightened to x=310..465 so centered [复制] buttons never wake scanner)
        const RectI btn_strip_roi = scale_roi(frame, 310, 128, 155, 505);
        if (Matcher::color_ratio_hsv(
                frame, btn_strip_roi, cv::Scalar(30, 85, 65), cv::Scalar(85, 255, 255)) < 0.005) {
            return 0;
        }

        std::vector<std::pair<int, int>> donate_btns;
        const RectI donate_btn_roi = scale_roi(frame, 300, 128, 168, 505);
        const double inv_sx = 1280.0 / static_cast<double>(std::max(1, frame.cols));

        if (ctx.matcher().has_template("btn_donate")) {
            auto hits = ctx.matcher().find_all_templates(frame, "btn_donate", 0.84, donate_btn_roi, 8);
            for (const auto& h : hits) {
                const double ref_cx = static_cast<double>(h.center_x()) * inv_sx;
                if (ref_cx < 315.0 || ref_cx > 455.0) {
                    continue;
                }
                const RectI hb{h.x, h.y, h.w, h.h};
                if (Matcher::color_ratio_hsv(frame, hb, cv::Scalar(30, 85, 65), cv::Scalar(85, 255, 255)) < 0.18) {
                    continue;
                }
                const OcrResult label_ocr = ctx.ocr_engine().recognize_line(Matcher::crop_roi(frame, hb));
                const std::string lbl = trim_ascii_whitespace(label_ocr.full_text);
                if (contains_any(lbl, {"复制", "接受", "拒绝", "观看", "回放", "查看", "进攻", "侦察"})) {
                    continue;
                }
                if (lbl == "增援" || lbl == "捐兵" || lbl == "捐献" ||
                    contains_any(lbl, {"增援", "捐兵", "捐献"})) {
                    donate_btns.emplace_back(h.center_x(), h.center_y());
                }
            }
        }

        if (donate_btns.empty()) {
            const OcrResult r = ctx.ocr(frame, chat_roi);
            donate_btns = find_chat_donate_buttons(frame, r);
        } else {
            std::sort(donate_btns.begin(), donate_btns.end(), [](const auto& a, const auto& b) {
                return a.second > b.second;
            });
        }

        int round_donated = 0;
        for (const auto& btn : donate_btns) {
            if (ctx.should_stop()) break;
            ctx.tap_random(btn.first, btn.second, 4, 20);
            ctx.wait_until(1200, 90, [](const cv::Mat& f) {
                return DonateTask::is_donate_popup_visually_open(f);
            });
            if (!ctx.sleep_interruptible(160)) {
                break;
            }

            round_donated += donate_in_open_popup(
                ctx,
                profile.donate.donate_troops_whitelist,
                profile.donate.donate_spells_whitelist);
        }

        if (!donate_btns.empty() && round_donated == 0) {
            if (ctx.capture(frame) && !frame.empty()) {
                unfulfillable_chat_snapshot = Matcher::crop_roi(frame, chat_roi).clone();
            } else {
                unfulfillable_chat_snapshot.release();
            }
            unfulfillable_until = std::chrono::steady_clock::now() + std::chrono::seconds(20);
            ctx.log_debug(kTaskTag, "当前求援卡片无可捐兵种（含横向/纵向翻页），暂缓重复点击 20 秒");
        } else if (round_donated > 0) {
            unfulfillable_chat_snapshot.release();
        }
        return round_donated;
    };

    // Initial upward scan across chat history (at most 1 upward page in continuous watch mode)
    const int max_pages = (watch_seconds > 0) ? 2 : 3;
    bool did_swipe_up = false;
    for (int page = 0; page < max_pages && !ctx.should_stop(); ++page) {
        const int page_donated = scan_visible_chat();
        if (page_donated < 0) {
            break;
        }
        total_donated += page_donated;
        unlogged_donated += page_donated;

        // Scroll upward to scan older request cards (stop early if already at top)
        if (page + 1 < max_pages) {
            const RectI chat_roi = scale_roi(frame, 10, 128, 468, 505);
            const auto p1 = scale_pt(frame, 235, 195);
            const auto p2 = scale_pt(frame, 235, 560);
            ctx.swipe(p1.first, p1.second, p2.first, p2.second, 300, 12);
            did_swipe_up = true;
            if (!ctx.sleep_interruptible(260)) break;
            cv::Mat after_up;
            if (ctx.capture(after_up) && !after_up.empty()) {
                const double diff = Matcher::frame_diff_ratio(
                    Matcher::crop_roi(frame, chat_roi),
                    Matcher::crop_roi(after_up, chat_roi));
                if (diff < 0.008) {
                    break;
                }
            }
        }
    }

    if (watch_seconds > 0) {
        if (unlogged_donated > 0) {
            ctx.add_donate_count(unlogged_donated);
            ctx.log_info(kTaskTag, "日常捐兵：本轮捐出 " + std::to_string(unlogged_donated) + " 个单位");
            unlogged_donated = 0;
        }
        if (did_swipe_up) {
            scroll_chat_to_bottom(ctx, 2);
        }
        ctx.set_status("纯捐兵 · 守候部落频道");

        int last_poll_donated = 0;
        const auto watch_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(watch_seconds);
        while (!ctx.should_stop() && std::chrono::steady_clock::now() < watch_deadline) {
            const int wait_ms = (last_poll_donated > 0) ? 40 : 500;
            if (!ctx.sleep_interruptible(wait_ms)) {
                break;
            }
            if (!ctx.wait_if_paused()) {
                break;
            }
            if (ctx.should_stop() || std::chrono::steady_clock::now() >= watch_deadline) {
                break;
            }
            if (!ctx.capture(frame) || frame.empty()) {
                break;
            }
            if (!DonateTask::is_clan_chat_tab_active(ctx, frame)) {
                if (!open_chat_panel(ctx)) {
                    break;
                }
                if (!ctx.capture(frame) || frame.empty()) {
                    break;
                }
            }
            const RectI jump_btn_roi = scale_roi(frame, 18, 602, 52, 52);
            if (Matcher::color_ratio_hsv(
                    frame, jump_btn_roi, cv::Scalar(35, 110, 90), cv::Scalar(85, 255, 255)) > 0.12) {
                scroll_chat_to_bottom(ctx, 1);
            }

            const int poll_donated = scan_visible_chat();
            last_poll_donated = poll_donated;
            if (poll_donated < 0) {
                break;
            }
            if (poll_donated > 0) {
                total_donated += poll_donated;
                ctx.add_donate_count(poll_donated);
                ctx.log_info(kTaskTag, "日常捐兵：本轮捐出 " + std::to_string(poll_donated) + " 个单位");
                if (ctx.capture(frame) && !frame.empty() &&
                    Matcher::color_ratio_hsv(
                        frame, jump_btn_roi, cv::Scalar(35, 110, 90), cv::Scalar(85, 255, 255)) > 0.12) {
                    scroll_chat_to_bottom(ctx, 1);
                }
            }
        }
    } else {
        // Leave chat scrolled back down to the newest messages before closing
        scroll_chat_to_bottom(ctx, 2);
    }

    close_chat_panel(ctx);

    if (unlogged_donated > 0) {
        ctx.add_donate_count(unlogged_donated);
        ctx.log_info(kTaskTag, "日常捐兵完成，本次共捐出 " + std::to_string(unlogged_donated) + " 个单位");
    } else if (total_donated == 0) {
        ctx.log_debug(kTaskTag, "部落聊天暂无可捐赠的求援卡片");
    }

    return total_donated;
}

int run_war_donations(TaskContext& ctx) {
    if (ctx.should_stop()) {
        return 0;
    }
    const auto profile = ctx.profile();
    if (!profile.ranked_war.war_donate_enabled) {
        return 0;
    }

    const int vm_id = ctx.vm_id();
    // 部落战每天（24 小时）巡检一次；部落对战联赛每 6 小时巡检一次
    {
        std::lock_guard<std::mutex> lock(g_war_donate_mutex);
        const auto it = g_war_throttles.find(vm_id);
        if (it != g_war_throttles.end() && it->second.last_check.time_since_epoch().count() > 0) {
            const auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(
                std::chrono::steady_clock::now() - it->second.last_check).count();
            if (elapsed < it->second.interval_sec) {
                return 0;
            }
        }
        // Provisional 10-min cooldown if war map fails to load transiently
        g_war_throttles[vm_id] = WarDonateThrottle{std::chrono::steady_clock::now(), 600, false};
    }

    auto record_war_check = [&](bool is_cwl) {
        const int next_interval = war_donate_interval_seconds(is_cwl);
        std::lock_guard<std::mutex> lock(g_war_donate_mutex);
        g_war_throttles[vm_id] = WarDonateThrottle{std::chrono::steady_clock::now(), next_interval, is_cwl};
    };

    if (!GuardTask::ensure_home(ctx)) {
        return 0;
    }

    ctx.set_status("检查部落战捐兵");
    cv::Mat frame;
    if (!ctx.capture(frame) || frame.empty()) {
        return 0;
    }

    auto is_cloud_frame = [](const cv::Mat& img) -> bool {
        if (img.empty()) return false;
        const cv::Scalar m = cv::mean(img);
        return ((m[0] + m[1] + m[2]) / 3.0) > 215.0;
    };

    auto wait_for_war_map = [&](bool allow_preview) -> bool {
        const RectI preview_roi = scale_roi(frame, 440, 200, 500, 400);
        const RectI hdr_roi = scale_roi(frame, 340, 30, 600, 155);
        const RectI home_btn_roi = scale_roi(frame, 10, 560, 150, 150);
        for (int w = 0; w < 8 && !ctx.should_stop(); ++w) {
            if (!ctx.sleep_interruptible(750)) {
                return false;
            }
            if (!ctx.capture(frame) || frame.empty() || is_cloud_frame(frame)) {
                continue;
            }
            if (allow_preview) {
                const OcrResult prev_ocr = ctx.ocr(frame, preview_roi);
                if (contains_any(prev_ocr.full_text, {"去看看", "部落对战联赛"})) {
                    return true;
                }
            }
            if (DonateTask::detect_cwl_active_day(frame) > 0) {
                return true;
            }
            const OcrResult hdr_ocr = ctx.ocr(frame, hdr_roi);
            if (contains_any(hdr_ocr.full_text, {"准备日", "准备中", "战斗日"})) {
                return true;
            }
            const OcrResult home_ocr = ctx.ocr(frame, home_btn_roi);
            if (contains_any(home_ocr.full_text, {"回营"})) {
                return true;
            }
        }
        return !frame.empty();
    };

    if (ctx.matcher().has_template("btn_clan_war")) {
        ctx.tap_template(frame, "btn_clan_war", 0.78, {}, 400);
    } else {
        const auto war_btn = scale_pt(frame, 64, 468);
        ctx.tap_random(war_btn.first, war_btn.second, 5);
    }

    if (!wait_for_war_map(true)) {
        return 0;
    }

    // If CWL preview modal ("部落对战联赛" + "去看看!") opened instead of direct map, enter it
    bool is_cwl = false;
    const OcrResult entry_ocr = ctx.ocr(frame, scale_roi(frame, 440, 200, 500, 400));
    if (contains_any(entry_ocr.full_text, {"去看看", "部落对战联赛"})) {
        is_cwl = true;
        if (!ctx.tap_text(frame, "去看看", scale_roi(frame, 460, 420, 420, 140), 0.45f, 400)) {
            const auto go_btn = scale_pt(frame, 640, 492);
            ctx.tap_random(go_btn.first, go_btn.second, 4);
        }
        if (!wait_for_war_map(false)) {
            return 0;
        }
    }

    if (detect_cwl_active_day(frame) > 0) {
        is_cwl = true;
    }

    const RectI war_banner_roi = scale_roi(frame, 340, 30, 600, 155);
    bool is_prep_day = contains_any(ctx.ocr(frame, war_banner_roi).full_text, {"准备日", "准备中"});

    // In Clan War Leagues (联赛), active day shows "战斗日" at bottom-day green tab -> switch to cur_day + 1
    if (!is_prep_day) {
        const int cur_day = detect_cwl_active_day(frame);
        if (cur_day >= 1 && cur_day <= 6) {
            is_cwl = true;
            ctx.log_info(kTaskTag,
                         "检测到联赛第 " + std::to_string(cur_day) +
                             " 天战斗日，主动切换至第 " + std::to_string(cur_day + 1) + " 天准备日");
            const auto next_day_pt = scale_pt(frame, 337 + cur_day * 102, 655);
            ctx.tap_random(next_day_pt.first, next_day_pt.second, 5);
            for (int w = 0; w < 9 && !ctx.should_stop(); ++w) {
                if (!ctx.sleep_interruptible(900)) {
                    break;
                }
                if (!ctx.capture(frame) || frame.empty() || is_cloud_frame(frame)) {
                    continue;
                }
                const OcrResult banner_ocr = ctx.ocr(frame, war_banner_roi);
                if (contains_any(banner_ocr.full_text, {"准备日", "准备中"})) {
                    is_prep_day = true;
                    break;
                }
                if (contains_any(banner_ocr.full_text, {"战斗日"})) {
                    break;
                }
            }
        }
    }

    if (!is_prep_day) {
        record_war_check(is_cwl);
        ctx.log_info(kTaskTag,
                     std::string("当前非准备日，跳过战援捐赠；下次检查间隔：") +
                         (is_cwl ? "6 小时（联赛）" : "24 小时（普通部落战）"));
        const auto home_btn = scale_pt(frame, 80, 640);
        ctx.tap_random(home_btn.first, home_btn.second, 4);
        ctx.sleep_interruptible(1000);
        GuardTask::ensure_home(ctx);
        return 0;
    }

    int total_donated = 0;

    // 1. Scroll the war map all the way to the top so we start strictly from Base #1
    {
        const auto p_top = scale_pt(frame, 820, 220);
        const auto p_bot = scale_pt(frame, 820, 570);
        const RectI map_roi = scale_roi(frame, 120, 190, 960, 320);
        int low_diff_streak = 0;
        for (int s = 0; s < 8 && !ctx.should_stop(); ++s) {
            ctx.swipe(p_top.first, p_top.second, p_bot.first, p_bot.second, 280, 10);
            if (!ctx.sleep_interruptible(350)) {
                break;
            }
            cv::Mat after_scroll;
            if (!ctx.capture(after_scroll) || after_scroll.empty()) {
                break;
            }
            const double diff = Matcher::frame_diff_ratio(
                Matcher::crop_roi(frame, map_roi), Matcher::crop_roi(after_scroll, map_roi));
            frame = std::move(after_scroll);
            if (diff < 0.004) {
                break;
            }
            if (diff < 0.008) {
                ++low_diff_streak;
                if (low_diff_streak >= 2) {
                    break;
                }
            } else {
                low_diff_streak = 0;
            }
        }
        ctx.log_info(kTaskTag, "已滑动至部落战地图最顶部，准备从 1 号城堡开始捐兵");
    }

    // 2. Locate a friendly war castle near the top of the left half (prefer smallest base number first)
    const RectI ally_roi = scale_roi(frame, 100, 165, 510, 455);
    const RectI bottom_bar_roi = scale_roi(frame, 360, 430, 560, 180);
    const RectI next_member_roi = scale_roi(frame, 915, 525, 80, 100);
    const RectI member_hdr_roi = scale_roi(frame, 480, 438, 320, 48);
    const RectI member_cap_roi = scale_roi(frame, 535, 530, 105, 42);
    const RectI donate_btn_roi = scale_roi(frame, 395, 520, 165, 62);

    auto read_member_name = [&](const cv::Mat& f) -> std::string {
        std::string s = ctx.ocr(f, member_hdr_roi).full_text;
        std::replace(s.begin(), s.end(), '\n', ' ');
        std::replace(s.begin(), s.end(), '\r', ' ');
        return trim_ascii_whitespace(s);
    };

    // Bottom info bar of a selected war base ("<  N.名字  [增援 x/y] [侦察]  >")
    auto is_base_bar_visible = [&](const cv::Mat& f) -> bool {
        if (f.empty()) {
            return false;
        }
        if (contains_any(ctx.ocr(f, bottom_bar_roi).full_text, {"侦察", "增援"})) {
            return true;
        }
        const double orange_arrow = Matcher::color_ratio_hsv(
            f, next_member_roi, cv::Scalar(10, 140, 150), cv::Scalar(28, 255, 255));
        return orange_arrow > 0.14 && parse_war_base_number(read_member_name(f)).has_value();
    };

    // OCR the visible friendly bases and tap one to open the bottom info bar.
    auto open_base_from_map = [&]() -> bool {
        if (!ctx.capture(frame) || frame.empty()) {
            return false;
        }
        const OcrResult ally_ocr = ctx.ocr(frame, ally_roi);
        struct BaseCand {
            int base_num = 999;
            OcrLine line;
        };
        std::vector<BaseCand> numbered_cands;
        std::vector<BaseCand> fallback_cands;
        for (const auto& line : ally_ocr.lines) {
            if (auto n = parse_war_base_number(line.text)) {
                numbered_cands.push_back({*n, line});
            } else if (parse_ratio_pair(line.text).has_value()) {
                fallback_cands.push_back({999, line});
            }
        }
        std::sort(numbered_cands.begin(), numbered_cands.end(), [](const BaseCand& a, const BaseCand& b) {
            if (a.base_num != b.base_num) return a.base_num < b.base_num;
            return a.line.y < b.line.y;
        });
        std::sort(fallback_cands.begin(), fallback_cands.end(), [](const BaseCand& a, const BaseCand& b) {
            return a.line.y < b.line.y;
        });
        std::vector<BaseCand> candidates = std::move(numbered_cands);
        candidates.insert(candidates.end(), fallback_cands.begin(), fallback_cands.end());

        int base_tries = 0;
        for (const auto& cand : candidates) {
            if (ctx.should_stop() || base_tries >= 4) {
                break;
            }
            ++base_tries;
            const int tap_y = std::clamp(
                cand.line.y + cand.line.h + static_cast<int>(std::lround(28.0 * frame.rows / 720.0)),
                0, frame.rows - 1);
            ctx.tap_random(cand.line.x + cand.line.w / 2, tap_y, 5);
            if (!ctx.sleep_interruptible(700)) {
                break;
            }
            if (ctx.capture(frame) && !frame.empty() && is_base_bar_visible(frame)) {
                return true;
            }
        }
        return false;
    };

    // Use the '<' (325,575) / '>' (955,575) arrows of the info bar to reach base #target.
    auto step_to_base = [&](int target) -> bool {
        int last_seen = -1;
        int same_streak = 0;
        for (int step = 0; step < 50 && !ctx.should_stop(); ++step) {
            if (!ctx.capture(frame) || frame.empty()) {
                return false;
            }
            const auto cur = parse_war_base_number(read_member_name(frame));
            if (!cur.has_value()) {
                return false;
            }
            if (*cur == target) {
                return true;
            }
            same_streak = (*cur == last_seen) ? same_streak + 1 : 0;
            if (same_streak >= 2) {
                return false; // arrows have no effect
            }
            last_seen = *cur;
            const auto arrow = (*cur > target) ? scale_pt(frame, 325, 575) : scale_pt(frame, 955, 575);
            ctx.tap_random(arrow.first, arrow.second, 4);
            if (!ctx.sleep_interruptible(450)) {
                return false;
            }
        }
        return false;
    };

    // Make sure the war donation modal is really gone before touching the war-map arrows.
    auto ensure_war_popup_closed = [&]() -> bool {
        for (int attempt = 0; attempt < 3 && !ctx.should_stop(); ++attempt) {
            cv::Mat f;
            if (!ctx.capture(f) || f.empty()) {
                return false;
            }
            if (!is_war_donate_popup_open(ctx, f)) {
                return true;
            }
            const auto safe_out = (attempt < 2) ? war_popup_close_pt(f) : scale_pt(f, 160, 220);
            ctx.tap_random(safe_out.first, safe_out.second, 4);
            ctx.sleep_interruptible(500);
        }
        cv::Mat f;
        return ctx.capture(f) && !f.empty() && !is_war_donate_popup_open(ctx, f);
    };

    const bool opened_base = open_base_from_map();
    const auto war_targets = canonical_war_targets(profile.ranked_war.war_donate_troops);

    if (opened_base) {
        // 3. Step back via left '<' arrow if landed on Base #2..#N until reaching Base #1
        std::string cur_member = read_member_name(frame);
        if (auto n = parse_war_base_number(cur_member); n.has_value() && *n > 1) {
            step_to_base(1);
            cur_member = read_member_name(frame);
        }
        ctx.log_info(kTaskTag, "已定位到战援起点城堡：" + cur_member);

        std::string first_member;
        std::optional<int> first_num;
        std::vector<int> visited_nums;
        int recover_count = 0;

        for (int member = 0; member < 50 && !ctx.should_stop(); ++member) {
            if (!ctx.capture(frame) || frame.empty()) {
                break;
            }
            cur_member = read_member_name(frame);
            const auto cur_num = parse_war_base_number(cur_member);
            if (member == 0) {
                first_member = cur_member;
                first_num = cur_num;
            } else if ((first_num.has_value() && cur_num.has_value() && *cur_num == *first_num) ||
                       (!first_member.empty() && cur_member == first_member)) {
                break; // wrapped around to the first castle
            }

            const bool already_visited = cur_num.has_value() &&
                std::find(visited_nums.begin(), visited_nums.end(), *cur_num) != visited_nums.end();
            if (cur_num.has_value() && !already_visited) {
                visited_nums.push_back(*cur_num);
            }

            bool did_open_popup = false;

            // Grey "增援" button (castle full / not donatable): skip straight to the next castle without any
            // OCR or castle-content scan. Must use a tight ROI on the button face: the old wide donate_btn_roi
            // picks up ~19% teal map grass around a grey button and passed the "green > 0.14" check.
            bool grey_donate_btn = false;
            if (!already_visited) {
                grey_donate_btn = is_war_donate_button_grey(frame);
                if (grey_donate_btn) {
                    ctx.log_debug(kTaskTag, "战援城堡「" + cur_member + "」增援按钮为灰色，直接跳过");
                }
            }

            if (!already_visited && !grey_donate_btn) {
                const auto cur_cap = parse_ratio_pair(ctx.ocr(frame, member_cap_roi).full_text);
                // Only an exact "N/N" means full; OCR slips like "36/5" (for 36/55) must not skip a castle.
                // A full castle also greys out the 增援 button, which the green check below catches.
                const bool not_full = !cur_cap.has_value() || cur_cap->first != cur_cap->second;
                // Green ratio on the button face only (green ~0.90 vs grey 0.00; the wide ROI leaked map grass).
                const double green_btn = Matcher::color_ratio_hsv(
                    frame, scale_roi(frame, 410, 535, 130, 30), cv::Scalar(30, 85, 65), cv::Scalar(85, 255, 255));
                const std::string btn_txt = (not_full && green_btn > 0.45)
                                                ? ctx.ocr(frame, donate_btn_roi).full_text
                                                : std::string{};
                bool is_donate_btn = not_full && green_btn > 0.45 &&
                                     !contains_any(btn_txt, {"请求"}) &&
                                     (btn_txt.empty() || contains_any(btn_txt, {"增援", "捐"}));

                // Top up to the configured amount: count what the castle already holds (bottom bar cards).
                const auto have = read_war_castle_contents(ctx, frame, war_targets);
                bool already_satisfied = !war_targets.empty();
                std::string have_desc;
                for (const auto& [key, qty] : war_targets) {
                    const auto it = have.find(key);
                    const int n_have = (it != have.end()) ? it->second : 0;
                    if (n_have < qty) {
                        already_satisfied = false;
                    }
                    have_desc += (have_desc.empty() ? "" : "、") + key + " " + std::to_string(n_have) + "/" +
                                 std::to_string(qty);
                }
                if (is_donate_btn && already_satisfied) {
                    ctx.log_debug(kTaskTag,
                                  "战援城堡「" + cur_member + "」预设已满足（" + have_desc +
                                      "），但人口未满，继续用戈仑冰人/弓箭手补全");
                }

                if (is_donate_btn) {
                    did_open_popup = true;
                    const auto btn_pt = scale_pt(frame, 476, 550);
                    ctx.tap_random(btn_pt.first, btn_pt.second, 4);
                    if (!ctx.sleep_interruptible(700)) {
                        break;
                    }
                    cv::Mat pop_chk;
                    if (ctx.capture(pop_chk) && !pop_chk.empty() &&
                        contains_any(ctx.ocr(pop_chk, scale_roi(pop_chk, 340, 70, 600, 200)).full_text, {"请求增援"})) {
                        // Own castle's "请求增援" modal opened accidentally -> cancel immediately
                        if (!ctx.tap_text(pop_chk, "取消", scale_roi(pop_chk, 300, 240, 340, 180), 0.45f, 450)) {
                            const auto cancel_pt = scale_pt(pop_chk, 485, 340);
                            ctx.tap_random(cancel_pt.first, cancel_pt.second, 4);
                            ctx.sleep_interruptible(450);
                        }
                    } else {
                        const int n = donate_in_war_popup(ctx, war_targets, have);
                        total_donated += n;
                        ctx.log_debug(kTaskTag, "战援城堡「" + cur_member + "」已有（" + have_desc + "），本次捐出 " +
                                                    std::to_string(n) + " 个单位");
                    }
                } else if (!already_satisfied) {
                    ctx.log_debug(kTaskTag,
                                  "战援城堡「" + cur_member + "」无需增援（容量 " +
                                      (cur_cap.has_value() ? std::to_string(cur_cap->first) + "/" +
                                                                 std::to_string(cur_cap->second)
                                                           : std::string("未识别")) +
                                      "）");
                }
            }

            if (did_open_popup) {
                // After a donation the modal (or tapping outside it) can leave the war map without a
                // selected base. Advancing via '>' would then be a no-op and every following castle
                // was silently skipped -> only one member received troops per run.
                if (!ensure_war_popup_closed()) {
                    ctx.log_warn(kTaskTag, "战援弹窗未能关闭，中止本轮战援");
                    break;
                }
                ctx.sleep_interruptible(250);
                if (!ctx.capture(frame) || frame.empty()) {
                    break;
                }
                if (!is_base_bar_visible(frame)) {
                    if (++recover_count > 15) {
                        ctx.log_warn(kTaskTag, "战援城堡信息栏多次丢失，中止本轮战援");
                        break;
                    }
                    ctx.log_info(kTaskTag, "捐兵后底部城堡信息栏已关闭，重新定位城堡「" + cur_member + "」");
                    if (!open_base_from_map()) {
                        ctx.log_warn(kTaskTag, "重新定位战援城堡失败，中止本轮战援");
                        break;
                    }
                    if (cur_num.has_value() && !step_to_base(*cur_num)) {
                        ctx.log_warn(kTaskTag, "未能回到城堡「" + cur_member + "」，中止本轮战援");
                        break;
                    }
                }
            }

            // Advance to next friendly war castle via bottom-right orange '>' arrow at (955, 575)
            const auto next_arrow = scale_pt(frame, 955, 575);
            ctx.tap_random(next_arrow.first, next_arrow.second, 4);
            if (!ctx.sleep_interruptible(550)) {
                break;
            }
        }
    }

    if (ctx.capture(frame) && !frame.empty()) {
        const auto home_btn = scale_pt(frame, 80, 640);
        ctx.tap_random(home_btn.first, home_btn.second, 4);
        ctx.sleep_interruptible(1200);
    }
    GuardTask::ensure_home(ctx);
    record_war_check(is_cwl);

    if (total_donated > 0) {
        ctx.add_donate_count(total_donated);
        ctx.log_info(kTaskTag,
                     "部落战准备日捐兵完成，共捐出 " + std::to_string(total_donated) +
                         " 个单位；下次检查间隔：" + (is_cwl ? "6 小时（联赛）" : "24 小时（普通部落战）"));
    } else {
        ctx.log_info(kTaskTag,
                     std::string("部落战准备日暂无需补充的战援城堡；下次检查间隔：") +
                         (is_cwl ? "6 小时（联赛）" : "24 小时（普通部落战）"));
    }
    return total_donated;
}

} // namespace DonateTask
} // namespace coca
