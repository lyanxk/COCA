#include "tasks/tasks.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include <opencv2/imgproc.hpp>

namespace coca {
namespace ArmyTask {

namespace {

constexpr const char* kTaskTag = "造兵";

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
    const int px = std::clamp(static_cast<int>(std::lround(x * (frame.cols / 1280.0))), 0, frame.cols - 1);
    const int py = std::clamp(static_cast<int>(std::lround(y * (frame.rows / 720.0))), 0, frame.rows - 1);
    return {px, py};
}

bool contains_any(const std::string& text, const std::vector<std::string>& keywords) {
    for (const auto& kw : keywords) {
        if (!kw.empty() && text.find(kw) != std::string::npos) {
            return true;
        }
    }
    return false;
}

bool parse_capacity_pair(const std::string& text, int& out_cur, int& out_max) {
    // Matches patterns like "300/300", "240 / 300", "11/11"
    const size_t slash = text.find('/');
    if (slash == std::string::npos) {
        return false;
    }
    auto cur_opt = OcrEngine::parse_integer(text.substr(0, slash));
    auto max_opt = OcrEngine::parse_integer(text.substr(slash + 1));
    if (!cur_opt.has_value() || !max_opt.has_value()) {
        return false;
    }
    if (*max_opt <= 0 || *max_opt > 500 || *cur_opt < 0 || *cur_opt > *max_opt * 2) {
        return false;
    }
    out_cur = static_cast<int>(*cur_opt);
    out_max = static_cast<int>(*max_opt);
    return true;
}

bool is_army_window_open(TaskContext& ctx, const cv::Mat& frame) {
    return is_army_window_open_frame(ctx, frame);
}

bool open_army_window(TaskContext& ctx) {
    for (int attempt = 0; attempt < 2 && !ctx.should_stop(); ++attempt) {
        cv::Mat frame;
        if (!ctx.capture(frame) || frame.empty()) {
            return false;
        }
        if (is_army_window_open(ctx, frame)) {
            return true;
        }

        if (GuardTask::detect_screen(ctx, frame) != GuardTask::ScreenState::HomeVillage) {
            if (!GuardTask::ensure_home(ctx, 10) || !ctx.capture(frame) || frame.empty()) {
                continue;
            }
            if (is_army_window_open(ctx, frame)) {
                return true;
            }
        }

        if (ctx.matcher().has_template("army_btn") &&
            ctx.tap_template(frame, "army_btn", 0.78, {}, 700)) {
            if (ctx.capture(frame) && is_army_window_open(ctx, frame)) {
                return true;
            }
        }

        // Modern 2025/2026 CoC path: tap 战斗 (84, 642) -> poll for 编辑军队 -> tap 编辑军队 (95, 678)
        const RectI atk_roi = scale_roi(frame, 10, 540, 210, 175);
        if (!ctx.tap_text(frame, "战斗", atk_roi, 0.45f, 400) &&
            !ctx.tap_text(frame, "进攻", atk_roi, 0.45f, 400)) {
            const auto atk_pt = scale_pt(frame, 84, 642);
            ctx.tap_random(atk_pt.first, atk_pt.second, 4);
            ctx.sleep_interruptible(400);
        }

        bool saw_edit = false;
        for (int p = 0; p < 4 && !ctx.should_stop(); ++p) {
            if (!ctx.capture(frame) || frame.empty()) {
                break;
            }
            if (is_army_window_open(ctx, frame)) {
                return true;
            }
            const RectI edit_roi = scale_roi(frame, 10, 635, 220, 80);
            if (ctx.find_text(frame, "编辑军队", edit_roi, 0.45f).has_value()) {
                saw_edit = true;
                break;
            }
            if (!ctx.sleep_interruptible(250)) {
                return false;
            }
        }

        if (!frame.empty()) {
            const RectI edit_roi = scale_roi(frame, 10, 635, 220, 80);
            if (!saw_edit || !ctx.tap_text(frame, "编辑军队", edit_roi, 0.45f, 450)) {
                const auto edit_pt = scale_pt(frame, 95, 678);
                ctx.tap_random(edit_pt.first, edit_pt.second, 4);
                ctx.sleep_interruptible(450);
            }
            for (int p = 0; p < 6 && !ctx.should_stop(); ++p) {
                if (ctx.capture(frame) && !frame.empty() && is_army_window_open(ctx, frame)) {
                    return true;
                }
                if (!ctx.sleep_interruptible(250)) {
                    return false;
                }
            }
        }

        // Legacy fallback: check bottom-left menu directly
        if (!frame.empty()) {
            const RectI left_menu = scale_roi(frame, 10, 420, 180, 160);
            if (ctx.tap_text(frame, "军队", left_menu, 0.45f, 700) ||
                ctx.tap_text(frame, "训练", left_menu, 0.45f, 700)) {
                if (ctx.capture(frame) && is_army_window_open(ctx, frame)) {
                    return true;
                }
            }
        }
    }
    return false;
}

void close_army_window(TaskContext& ctx) {
    for (int i = 0; i < 4 && !ctx.should_stop(); ++i) {
        cv::Mat frame;
        if (!ctx.capture(frame) || frame.empty()) {
            return;
        }
        const auto scr = GuardTask::detect_screen(ctx, frame);
        if (scr == GuardTask::ScreenState::HomeVillage) {
            return;
        }
        if (is_army_window_open(ctx, frame)) {
            const auto xpt = scale_pt(frame, 1229, 77);
            ctx.tap_random(xpt.first, xpt.second, 3);
            for (int p = 0; p < 4 && !ctx.should_stop(); ++p) {
                if (!ctx.sleep_interruptible(250)) {
                    return;
                }
                cv::Mat chk;
                if (ctx.capture(chk) && !chk.empty() && !is_army_window_open(ctx, chk)) {
                    break;
                }
            }
            continue;
        }
        if (!GuardTask::close_popups(ctx, frame)) {
            ctx.press_back();
            ctx.sleep_interruptible(450);
        }
    }
}

bool switch_army_tab(TaskContext& ctx, const std::vector<std::string>& tab_keywords) {
    cv::Mat frame;
    if (!ctx.capture(frame) || frame.empty()) {
        return false;
    }
    const RectI tabs_roi = scale_roi(frame, 60, 20, 1160, 130);
    const OcrResult r = ctx.ocr(frame, tabs_roi);
    for (const auto& kw : tab_keywords) {
        for (const auto& line : r.lines) {
            if (line.text.find(kw) != std::string::npos) {
                ctx.tap_random(line.x + line.w / 2, line.y + line.h / 2, 4);
                ctx.sleep_interruptible(450);
                return true;
            }
        }
    }
    return false;
}

std::vector<std::string> aliases_for_unit(const std::string& name) {
    std::vector<std::string> aliases{name};
    if (name == "雷龙") {
        aliases.push_back("雷电龙");
    } else if (name == "飞龙宝宝") {
        aliases.push_back("龙宝");
    } else if (name == "龙宝") {
        aliases.push_back("飞龙宝宝");
    } else if (name == "超级飞龙") {
        aliases.push_back("超龙");
    } else if (name == "超龙") {
        aliases.push_back("超级飞龙");
    } else if (name == "戈仑冰人") {
        aliases.push_back("冰人");
    } else if (name == "冰人") {
        aliases.push_back("戈仑冰人");
    } else if (name == "猎手") {
        aliases.push_back("英雄猎手");
    } else if (name == "英雄猎手") {
        aliases.push_back("猎手");
    } else if (name == "超级亡灵") {
        aliases.push_back("超亡");
    } else if (name == "超级弓箭手") {
        aliases.push_back("超弓");
    } else if (name == "超级女巫") {
        aliases.push_back("超女巫");
    } else if (name == "攻城战车") {
        aliases.push_back("战车");
    } else if (name == "雷电法术") {
        aliases.push_back("雷电");
    } else if (name == "狂暴法术") {
        aliases.push_back("狂暴");
    } else if (name == "冰冻法术") {
        aliases.push_back("冰冻");
    }
    return aliases;
}

// Template search inside a modern bottom picker drawer: prefer exact army_troop_* crops (+ variants/micro-scale),
// then troop_* fallback; optionally outputs highest observed template score for diagnostics.
std::optional<std::pair<int, int>> find_troop_in_picker(TaskContext& ctx,
                                                        const cv::Mat& frame,
                                                        const std::string& unit_name,
                                                        const RectI& picker_roi,
                                                        double* out_best_score = nullptr) {
    if (out_best_score) {
        *out_best_score = 0.0;
    }
    const cv::Mat crop = Matcher::crop_roi(frame, picker_roi);
    if (crop.empty()) {
        return std::nullopt;
    }

    const auto aliases = aliases_for_unit(unit_name);
    const double norm_scale = 1280.0 / std::max(1, frame.cols);
    double best_score = 0.0;

    // 1. Exact 1280x720-calibrated inner portrait match (army_troop_<name> + variants + micro-scale fallback)
    bool has_exact_army_template = false;
    {
        cv::Mat norm_crop;
        if (std::abs(norm_scale - 1.0) < 0.02) {
            norm_crop = crop;
        } else {
            cv::resize(crop, norm_crop, cv::Size(), norm_scale, norm_scale, cv::INTER_AREA);
        }
        if (!norm_crop.empty()) {
            for (const auto& alias : aliases) {
                const std::string tmpl = "army_troop_" + alias;
                if (!ctx.matcher().has_template(tmpl)) {
                    continue;
                }
                has_exact_army_template = true;
                MatchResult m = ctx.matcher().find_template_variants(norm_crop, tmpl, 0.82);
                best_score = std::max(best_score, m.score);
                if (!m.found) {
                    const MatchResult ms = ctx.matcher().find_template_multiscale(
                        norm_crop, tmpl, 0.79, {}, {0.96, 1.04});
                    best_score = std::max(best_score, ms.score);
                    if (ms.found) {
                        m = ms;
                    }
                }
                if (m.found) {
                    if (out_best_score) {
                        *out_best_score = m.score;
                    }
                    const int px = picker_roi.x + static_cast<int>(std::lround(m.center_x() / norm_scale));
                    const int py = picker_roi.y + static_cast<int>(std::lround(m.center_y() / norm_scale));
                    return std::make_pair(
                        std::clamp(px, picker_roi.x, picker_roi.x + picker_roi.w - 1),
                        std::clamp(py, picker_roi.y, picker_roi.y + picker_roi.h - 1));
                }
            }
        }
    }

    // Never fall back to loose multi-scale war-donate portraits when an exact army_troop_* template exists
    if (has_exact_army_template) {
        if (out_best_score) {
            *out_best_score = best_score;
        }
        return std::nullopt;
    }

    // 2. Fallback multi-scale search with generic troop_* templates (only when no army_troop_* template exists)
    for (const double inv_scale : {1.0, 0.80, 0.70, 0.62}) {
        cv::Mat scaled;
        if (std::abs(inv_scale - 1.0) < 0.01) {
            scaled = crop;
        } else {
            cv::resize(crop, scaled, cv::Size(), inv_scale, inv_scale, cv::INTER_AREA);
        }
        if (scaled.empty()) {
            continue;
        }
        for (const auto& alias : aliases) {
            const std::string tmpl = "troop_" + alias;
            if (!ctx.matcher().has_template(tmpl)) {
                continue;
            }
            const auto m = ctx.matcher().find_template_variants(scaled, tmpl, 0.78);
            best_score = std::max(best_score, m.score);
            if (m.found) {
                if (out_best_score) {
                    *out_best_score = m.score;
                }
                const int px = picker_roi.x + static_cast<int>(std::lround(m.center_x() / inv_scale));
                const int py = picker_roi.y + static_cast<int>(std::lround(m.center_y() / inv_scale));
                return std::make_pair(
                    std::clamp(px, picker_roi.x, picker_roi.x + picker_roi.w - 1),
                    std::clamp(py, picker_roi.y, picker_roi.y + picker_roi.h - 1));
            }
        }
    }
    if (out_best_score) {
        *out_best_score = best_score;
    }
    return std::nullopt;
}

// Wait until bottom picker drawer stops sliding/animating between consecutive frames
bool wait_picker_settled(TaskContext& ctx,
                         cv::Mat& out_frame,
                         const RectI& picker_roi,
                         int max_checks = 10) {
    if (!ctx.sleep_interruptible(420)) {
        return false;
    }
    cv::Mat prev;
    if (!ctx.capture(prev) || prev.empty()) {
        return false;
    }
    cv::Mat prev_crop = Matcher::crop_roi(prev, picker_roi);
    int stable_streak = 0;
    for (int i = 0; i < max_checks && !ctx.should_stop(); ++i) {
        if (!ctx.sleep_interruptible(280)) {
            out_frame = prev;
            return false;
        }
        cv::Mat cur;
        if (!ctx.capture(cur) || cur.empty()) {
            out_frame = prev;
            return true;
        }
        cv::Mat cur_crop = Matcher::crop_roi(cur, picker_roi);
        if (!prev_crop.empty() && cur_crop.size() == prev_crop.size()) {
            cv::Mat diff;
            cv::absdiff(prev_crop, cur_crop, diff);
            const cv::Scalar m = cv::mean(diff);
            const double avg = (m[0] + m[1] + m[2]) / 3.0;
            if (avg < 1.5) {
                ++stable_streak;
                if (stable_streak >= 2) {
                    out_frame = std::move(cur);
                    return true;
                }
            } else {
                stable_streak = 0;
            }
        } else {
            stable_streak = 0;
        }
        prev = std::move(cur);
        prev_crop = std::move(cur_crop);
    }
    out_frame = std::move(prev);
    return !out_frame.empty();
}

bool is_bottom_picker_open_frame(const cv::Mat& frame) {
    if (frame.empty()) {
        return false;
    }
    const RectI bar_roi = scale_roi(frame, 100, 378, 1080, 14);
    return Matcher::color_ratio_hsv(
               frame, bar_roi, cv::Scalar(0, 0, 95), cv::Scalar(180, 45, 185)) >= 0.65;
}

bool is_troop_picker_open(TaskContext& ctx, const cv::Mat& frame) {
    if (frame.empty()) return false;
    if (is_bottom_picker_open_frame(frame)) {
        return true;
    }
    const OcrResult r = ctx.ocr(frame, scale_roi(frame, 20, 392, 1240, 56));
    return contains_any(r.full_text, {"小队", "圣水兵种", "暗黑重油兵种", "超级兵种"});
}

void close_bottom_picker(TaskContext& ctx, bool scrolled_up);

bool open_bottom_picker(TaskContext& ctx,
                        int open_x,
                        int open_y,
                        int retry_x,
                        int retry_y,
                        cv::Mat& out_frame,
                        const std::vector<std::string>& expected_keywords = {}) {
    if (!ctx.capture(out_frame) || out_frame.empty()) {
        return false;
    }
    auto matches_expected = [&](const cv::Mat& f) {
        if (expected_keywords.empty()) {
            return true;
        }
        const OcrResult r = ctx.ocr(f, scale_roi(f, 20, 392, 1240, 56));
        return contains_any(r.full_text, expected_keywords);
    };

    if (is_bottom_picker_open_frame(out_frame) && !matches_expected(out_frame)) {
        close_bottom_picker(ctx, true);
        if (!ctx.capture(out_frame) || out_frame.empty()) {
            return false;
        }
    }
    auto poll_open = [&]() -> bool {
        for (int p = 0; p < 6 && !ctx.should_stop(); ++p) {
            if (!ctx.sleep_interruptible(250)) {
                return false;
            }
            if (ctx.capture(out_frame) && !out_frame.empty() &&
                is_bottom_picker_open_frame(out_frame)) {
                return true;
            }
        }
        return !out_frame.empty() && is_bottom_picker_open_frame(out_frame);
    };

    for (int try_idx = 0; try_idx < 2 && !ctx.should_stop(); ++try_idx) {
        if (!is_bottom_picker_open_frame(out_frame)) {
            const int tx = (try_idx == 0 || retry_x <= 0) ? open_x : retry_x;
            const int ty = (try_idx == 0 || retry_y <= 0) ? open_y : retry_y;
            const auto pt = scale_pt(out_frame, tx, ty);
            ctx.tap_random(pt.first, pt.second, 5);
            if (!poll_open() && try_idx == 0 && retry_x > 0 && !ctx.should_stop() && !out_frame.empty()) {
                const auto rpt = scale_pt(out_frame, retry_x, retry_y);
                ctx.tap_random(rpt.first, rpt.second, 5);
                poll_open();
            }
        }
        if (ctx.should_stop() || out_frame.empty()) {
            return false;
        }
        wait_picker_settled(ctx, out_frame, scale_roi(out_frame, 20, 405, 1240, 305));
        if (!is_bottom_picker_open_frame(out_frame)) {
            continue;
        }
        if (matches_expected(out_frame)) {
            return true;
        }
        ctx.log_debug(kTaskTag, "打开的底部选择器标题与预期不符，关闭后重试");
        close_bottom_picker(ctx, true);
        if (!ctx.capture(out_frame) || out_frame.empty()) {
            return false;
        }
    }
    return !out_frame.empty() && is_bottom_picker_open_frame(out_frame) && matches_expected(out_frame);
}

bool is_trash_icon_active(const cv::Mat& frame, int ref_x, int ref_y) {
    if (frame.empty()) {
        return false;
    }
    const auto pt = scale_pt(frame, ref_x, ref_y);
    const int half = std::max(10, static_cast<int>(std::lround(25.0 * frame.cols / 1280.0)));
    const int rx = std::clamp(pt.first - half, 0, frame.cols - 1);
    const int ry = std::clamp(pt.second - half, 0, frame.rows - 1);
    const int rw = std::clamp(half * 2, 1, frame.cols - rx);
    const int rh = std::clamp(half * 2, 1, frame.rows - ry);
    const cv::Mat patch = frame(cv::Rect(rx, ry, rw, rh));
    cv::Mat white_mask;
    cv::inRange(patch, cv::Scalar(195, 195, 195), cv::Scalar(255, 255, 255), white_mask);
    const double ratio = static_cast<double>(cv::countNonZero(white_mask)) /
                         static_cast<double>(std::max(1, patch.rows * patch.cols));
    return ratio >= 0.025;
}

void close_bottom_picker(TaskContext& ctx, bool scrolled_up) {
    cv::Mat frame;
    if (!ctx.capture(frame) || frame.empty() || !is_bottom_picker_open_frame(frame)) {
        return;
    }
    const auto close_pt = scrolled_up ? scale_pt(frame, 640, 22) : scale_pt(frame, 640, 140);
    ctx.tap_random(close_pt.first, close_pt.second, 5);
    for (int p = 0; p < 4 && !ctx.should_stop(); ++p) {
        if (!ctx.sleep_interruptible(250)) {
            return;
        }
        if (!ctx.capture(frame) || frame.empty()) {
            return;
        }
        if (!is_bottom_picker_open_frame(frame)) {
            ctx.sleep_interruptible(350);
            return;
        }
    }
    if (!frame.empty() && is_bottom_picker_open_frame(frame) && !ctx.should_stop()) {
        const auto fallback_pt = scrolled_up ? scale_pt(frame, 485, 22) : scale_pt(frame, 485, 140);
        ctx.tap_random(fallback_pt.first, fallback_pt.second, 5);
        for (int p = 0; p < 5 && !ctx.should_stop(); ++p) {
            if (!ctx.sleep_interruptible(250)) {
                return;
            }
            if (!ctx.capture(frame) || frame.empty()) {
                return;
            }
            if (!is_bottom_picker_open_frame(frame)) {
                ctx.sleep_interruptible(350);
                return;
            }
        }
    }
}

bool train_troops_modern(TaskContext& ctx, const ArmySettings& army) {
    std::map<std::string, int> remaining;
    for (const auto& [name, count] : army.troops) {
        if (count > 0) {
            remaining[name] = count;
        }
    }
    for (const auto& st : army.super_troops) {
        if (!st.empty() && !remaining.contains(st)) {
            remaining[st] = 1;
        }
    }
    if (remaining.empty()) {
        return true;
    }

    cv::Mat frame;
    // Open bottom Troops picker drawer centered on the Troops box ("点击以编辑" when empty)
    if (!open_bottom_picker(ctx, 780, 240, 700, 240, frame,
                            {"小队", "圣水兵种", "暗黑重油兵种", "超级兵种", "兵种"})) {
        return false;
    }

    const RectI full_picker_roi = scale_roi(frame, 20, 405, 1240, 305);

    auto is_at_left_wall = [&](const cv::Mat& f) {
        if (f.empty()) {
            return false;
        }
        return contains_any(ctx.ocr(f, scale_roi(f, 20, 392, 740, 56)).full_text, {"小队"}) ||
               find_troop_in_picker(ctx, f, "弓箭手", scale_roi(f, 760, 405, 500, 305)).has_value();
    };

    // Only swipe toward left wall if we are not already at "小队" / leftmost wall
    if (!is_at_left_wall(frame)) {
        cv::Mat prev_reset_crop = Matcher::crop_roi(frame, full_picker_roi);
        for (int r_i = 0; r_i < 4 && !ctx.should_stop(); ++r_i) {
            const auto p_left = scale_pt(frame, 420, 560);
            const auto p_right = scale_pt(frame, 900, 560);
            ctx.swipe(p_left.first, p_left.second, p_right.first, p_right.second, 600, 20);
            wait_picker_settled(ctx, frame, full_picker_roi);
            if (is_at_left_wall(frame)) {
                break;
            }
            const cv::Mat cur_reset_crop = Matcher::crop_roi(frame, full_picker_roi);
            if (!prev_reset_crop.empty() && !cur_reset_crop.empty() &&
                Matcher::frame_diff_ratio(prev_reset_crop, cur_reset_crop) < 0.015) {
                break;
            }
            prev_reset_crop = cur_reset_crop.clone();
        }
    }

    bool trained_any = false;
    std::map<std::string, double> best_scores;
    auto any_remaining = [&]() {
        for (const auto& [_, rem] : remaining) {
            if (rem > 0) return true;
        }
        return false;
    };
    auto ensure_troop_picker_open = [&]() -> bool {
        if (!frame.empty() && is_bottom_picker_open_frame(frame)) {
            return true;
        }
        ctx.log_debug(kTaskTag, "造兵期间部队选择器意外收起，重新打开");
        return open_bottom_picker(ctx, 780, 240, 700, 240, frame,
                                  {"小队", "圣水兵种", "暗黑重油兵种", "超级兵种", "兵种"});
    };
    auto scan_and_train_page = [&](const RectI& picker_roi) {
        for (auto& [name, rem] : remaining) {
            if (rem <= 0 || ctx.should_stop()) {
                continue;
            }
            if (!ctx.capture(frame) || frame.empty()) {
                break;
            }
            if (!ensure_troop_picker_open()) {
                break;
            }
            double score = 0.0;
            auto pos = find_troop_in_picker(ctx, frame, name, picker_roi, &score);
            best_scores[name] = std::max(best_scores[name], score);
            if (!pos.has_value()) {
                continue;
            }
            if (!ctx.sleep_interruptible(200)) {
                break;
            }
            cv::Mat confirm_frame;
            if (!ctx.capture(confirm_frame) || confirm_frame.empty()) {
                break;
            }
            double score2 = 0.0;
            auto pos2 = find_troop_in_picker(ctx, confirm_frame, name, picker_roi, &score2);
            best_scores[name] = std::max(best_scores[name], score2);
            if (!pos2.has_value() ||
                std::abs(pos2->first - pos->first) > 8 ||
                std::abs(pos2->second - pos->second) > 8) {
                if (!wait_picker_settled(ctx, frame, full_picker_roi) || frame.empty()) {
                    break;
                }
                pos = find_troop_in_picker(ctx, frame, name, picker_roi, &score);
                best_scores[name] = std::max(best_scores[name], score);
                if (!pos.has_value() || !ctx.sleep_interruptible(200) ||
                    !ctx.capture(confirm_frame) || confirm_frame.empty()) {
                    continue;
                }
                pos2 = find_troop_in_picker(ctx, confirm_frame, name, picker_roi, &score2);
                best_scores[name] = std::max(best_scores[name], score2);
                if (!pos2.has_value() ||
                    std::abs(pos2->first - pos->first) > 8 ||
                    std::abs(pos2->second - pos->second) > 8) {
                    continue;
                }
            }
            ctx.log_info(kTaskTag, "已配置部队：" + name + " × " + std::to_string(rem));
            for (int k = 0; k < rem && !ctx.should_stop(); ++k) {
                ctx.tap_random(pos2->first, pos2->second, 5, 30);
                ctx.sleep_interruptible(140);
            }
            rem = 0;
            trained_any = true;
            ctx.sleep_interruptible(220);
            if (ctx.capture(frame) && !frame.empty() && !is_bottom_picker_open_frame(frame)) {
                ensure_troop_picker_open();
            }
        }
    };

    cv::Mat prev_page_crop;
    int forward_stall_count = 0;
    for (int page = 0; page < 12 && !ctx.should_stop() && any_remaining(); ++page) {
        if (!ensure_troop_picker_open()) {
            break;
        }
        if (!wait_picker_settled(ctx, frame, full_picker_roi) || frame.empty()) {
            break;
        }
        const cv::Mat cur_page_crop = Matcher::crop_roi(frame, full_picker_roi);
        if (page > 0 && !prev_page_crop.empty() && !cur_page_crop.empty() &&
            Matcher::frame_diff_ratio(prev_page_crop, cur_page_crop) < 0.012) {
            ++forward_stall_count;
            if (forward_stall_count >= 2) {
                break; // Confirmed rightmost end of picker
            }
            const auto p_from = scale_pt(frame, 860, 560);
            const auto p_to = scale_pt(frame, 440, 560);
            ctx.swipe(p_from.first, p_from.second, p_to.first, p_to.second, 820, 26);
            wait_picker_settled(ctx, frame, full_picker_roi);
            continue;
        }
        forward_stall_count = 0;
        prev_page_crop = cur_page_crop.clone();

        // On page 0, skip the left "小队" preset squad section (x < 780) only if "小队" is visible;
        // on non-final pages, exclude clipped far-right edge (x > 1185) so cards wait for next page center.
        RectI picker_roi = (page < 11)
            ? scale_roi(frame, 40, 405, 1145, 305)
            : full_picker_roi;
        if (page == 0 && contains_any(ctx.ocr(frame, scale_roi(frame, 20, 392, 740, 56)).full_text, {"小队"})) {
            picker_roi = scale_roi(frame, 780, 405, 405, 305);
        }
        scan_and_train_page(picker_roi);

        if (any_remaining() && page < 11) {
            // Short, slow anti-fling swipe (300px) so overlap guarantees every middle troop sits near center
            const auto p_from = scale_pt(frame, 800, 560);
            const auto p_to = scale_pt(frame, 500, 560);
            ctx.swipe(p_from.first, p_from.second, p_to.first, p_to.second, 750, 25);
            wait_picker_settled(ctx, frame, full_picker_roi);
        }
    }

    // Return-sweep fallback in case any troop was scrolled past during forward scan
    cv::Mat prev_ret_crop = prev_page_crop.clone();
    int return_stall_count = 0;
    for (int rpage = 0; rpage < 10 && !ctx.should_stop() && any_remaining(); ++rpage) {
        if (!ensure_troop_picker_open()) {
            break;
        }
        const auto p_from = scale_pt(frame, 500, 560);
        const auto p_to = scale_pt(frame, 800, 560);
        ctx.swipe(p_from.first, p_from.second, p_to.first, p_to.second, 750, 25);
        if (!wait_picker_settled(ctx, frame, full_picker_roi) || frame.empty()) {
            break;
        }
        const cv::Mat cur_ret_crop = Matcher::crop_roi(frame, full_picker_roi);
        if (!prev_ret_crop.empty() && !cur_ret_crop.empty() &&
            Matcher::frame_diff_ratio(prev_ret_crop, cur_ret_crop) < 0.012) {
            ++return_stall_count;
            if (return_stall_count >= 2) {
                break;
            }
            const auto p_from2 = scale_pt(frame, 440, 560);
            const auto p_to2 = scale_pt(frame, 860, 560);
            ctx.swipe(p_from2.first, p_from2.second, p_to2.first, p_to2.second, 820, 26);
            wait_picker_settled(ctx, frame, full_picker_roi);
            continue;
        }
        return_stall_count = 0;
        prev_ret_crop = cur_ret_crop.clone();

        const bool at_left = is_at_left_wall(frame);
        const RectI picker_roi = (at_left &&
                                  contains_any(ctx.ocr(frame, scale_roi(frame, 20, 392, 740, 56)).full_text, {"小队"}))
            ? scale_roi(frame, 780, 405, 405, 305)
            : scale_roi(frame, 40, 405, 1145, 305);
        scan_and_train_page(picker_roi);
        if (at_left || !any_remaining()) {
            break;
        }
    }

    for (const auto& [name, rem] : remaining) {
        if (rem > 0) {
            const double best = best_scores.contains(name) ? best_scores[name] : 0.0;
            char score_buf[32]{};
            std::snprintf(score_buf, sizeof(score_buf), "%.2f", best);
            ctx.log_warn(kTaskTag,
                         "在部队列表中未定位到「" + name + "」（最高模板匹配分=" +
                             score_buf + "），跳过该项");
        }
    }

    // Close Troops picker drawer back to "我的军队"
    close_bottom_picker(ctx, false);
    return trained_any;
}

std::optional<std::pair<int, int>> find_fixed_spell_pt(const cv::Mat& frame, const std::string& name) {
    struct Entry { const char* key; int x; int y; };
    static constexpr Entry kSpells[] = {
        {"雷电", 95, 500}, {"狂暴", 220, 500}, {"伤害药水", 220, 500}, {"冰冻", 345, 500}, {"隐形", 470, 500}, {"复苏", 595, 500},
        {"疗伤", 95, 625}, {"治疗", 95, 625}, {"弹跳", 220, 625}, {"镜像", 345, 625}, {"回溯", 470, 625}, {"冰障", 595, 625},
        {"毒药", 870, 500}, {"急速", 995, 500}, {"蝙蝠", 1120, 500},
        {"地震", 870, 625}, {"骷髅", 995, 625}, {"蔓生", 1120, 625},
    };
    for (const auto& e : kSpells) {
        if (name.find(e.key) != std::string::npos) {
            return scale_pt(frame, e.x, e.y);
        }
    }
    return std::nullopt;
}

bool train_spells_modern(TaskContext& ctx, const std::map<std::string, int>& spells) {
    bool has_positive = false;
    for (const auto& [_, c] : spells) {
        if (c > 0) { has_positive = true; break; }
    }
    if (!has_positive) {
        return true;
    }

    cv::Mat frame;
    if (!open_bottom_picker(ctx, 860, 415, 700, 415, frame,
                            {"圣水法术", "暗黑重油法术", "法术"})) {
        return false;
    }

    bool trained_any = false;
    if (!frame.empty()) {
        for (const auto& [name, count] : spells) {
            if (count <= 0 || ctx.should_stop()) {
                continue;
            }
            auto pos = find_fixed_spell_pt(frame, name);
            if (!pos.has_value()) {
                const RectI picker_roi = scale_roi(frame, 20, 405, 1240, 305);
                const OcrResult r = ctx.ocr(frame, picker_roi);
                for (const auto& line : r.lines) {
                    if (line.text.find(name) != std::string::npos) {
                        pos = {line.x + line.w / 2, line.y + line.h / 2};
                        break;
                    }
                }
            }
            if (!pos.has_value()) {
                ctx.log_warn(kTaskTag, "在法术列表中未定位到「" + name + "」，跳过该项");
                continue;
            }
            ctx.log_info(kTaskTag, "已配置法术：" + name + " × " + std::to_string(count));
            for (int k = 0; k < count && !ctx.should_stop(); ++k) {
                ctx.tap_random(pos->first, pos->second, 5, 30);
                ctx.sleep_interruptible(145);
            }
            trained_any = true;
            ctx.sleep_interruptible(220);
        }
        close_bottom_picker(ctx, true);
    }
    return trained_any;
}

std::optional<std::pair<int, int>> find_fixed_siege_pt(const cv::Mat& frame, const std::string& name) {
    struct Entry { const char* key; int x; int y; };
    static constexpr Entry kSieges[] = {
        {"攻城战车", 140, 560}, {"战车", 140, 560},
        {"攻城飞艇", 355, 560}, {"飞艇", 355, 560},
        {"攻城气球", 570, 560}, {"气球", 570, 560},
        {"攻城训练营", 785, 560}, {"训练营", 785, 560},
        {"攻城滚木车", 1000, 560}, {"滚木", 1000, 560},
        {"攻城烈焰车", 1210, 560}, {"烈焰", 1210, 560},
    };
    for (const auto& e : kSieges) {
        if (name.find(e.key) != std::string::npos) {
            return scale_pt(frame, e.x, e.y);
        }
    }
    return std::nullopt;
}

std::optional<std::pair<int, int>> find_fixed_squad_pt(const cv::Mat& frame, const std::string& name) {
    struct Entry { const char* name; int x; int y; };
    static constexpr Entry kSquads[] = {
        {"野蛮人弓箭手小队", 100, 495}, {"巨人法师小队", 100, 623},
        {"炸弹人小队", 225, 495},     {"亡灵小队", 225, 623},
        {"气球兵小队", 350, 495},     {"女巫戈仑小队", 350, 623},
        {"野猪骑士小队", 475, 495},   {"掘地矿工小队", 475, 623},
        {"天使小队", 600, 495},       {"皮卡泰坦小队", 600, 623},
        {"飞龙小队", 725, 495},       {"飞龙宝宝小队", 725, 623},
    };
    for (const auto& e : kSquads) {
        if (name == e.name || name.find(e.name) != std::string::npos) {
            return scale_pt(frame, e.x, e.y);
        }
    }
    return std::nullopt;
}

bool is_card_colored_unlocked(const cv::Mat& frame, int cx, int cy) {
    if (frame.empty()) return false;
    const int half = std::max(14, static_cast<int>(std::lround(26.0 * frame.cols / 1280.0)));
    const int rx = std::clamp(cx - half, 0, frame.cols - 1);
    const int ry = std::clamp(cy - half, 0, frame.rows - 1);
    const int rw = std::clamp(half * 2, 1, frame.cols - rx);
    const int rh = std::clamp(half * 2, 1, frame.rows - ry);
    cv::Mat patch = frame(cv::Rect(rx, ry, rw, rh));
    cv::Mat hsv;
    cv::cvtColor(patch, hsv, cv::COLOR_BGR2HSV);
    const double mean_sat = cv::mean(hsv)[1];
    return mean_sat >= 26.0;
}

bool train_squads_modern(TaskContext& ctx, const std::map<std::string, int>& squads) {
    bool has_positive = false;
    for (const auto& [_, c] : squads) {
        if (c > 0) { has_positive = true; break; }
    }
    if (!has_positive) {
        return true;
    }

    cv::Mat frame;
    if (!open_bottom_picker(ctx, 780, 240, 700, 240, frame,
                            {"小队", "圣水兵种", "兵种"})) {
        return false;
    }

    const RectI full_picker_roi = scale_roi(frame, 20, 405, 1240, 305);
    {
        const auto p_left = scale_pt(frame, 260, 560);
        const auto p_right = scale_pt(frame, 960, 560);
        ctx.swipe(p_left.first, p_left.second, p_right.first, p_right.second, 420, 14);
        wait_picker_settled(ctx, frame, full_picker_roi);
    }

    bool trained_any = false;
    if (!frame.empty()) {
        const RectI squad_roi = scale_roi(frame, 20, 405, 780, 305);
        for (const auto& [name, count] : squads) {
            if (count <= 0 || ctx.should_stop()) {
                continue;
            }
            auto pos = find_fixed_squad_pt(frame, name);
            if (!pos.has_value()) {
                const OcrResult r = ctx.ocr(frame, squad_roi);
                for (const auto& line : r.lines) {
                    if (line.text.find(name) != std::string::npos) {
                        pos = {line.x + line.w / 2, line.y + line.h / 2};
                        break;
                    }
                }
            }
            if (!pos.has_value()) {
                ctx.log_warn(kTaskTag, "在小队列表中未定位到「" + name + "」，跳过该项");
                continue;
            }
            if (!is_card_colored_unlocked(frame, pos->first, pos->second)) {
                ctx.log_warn(kTaskTag, "小队「" + name + "」当前未解锁（图标置灰），跳过该项");
                continue;
            }
            ctx.log_info(kTaskTag, "已配置小队：" + name + " × " + std::to_string(count));
            for (int k = 0; k < count && !ctx.should_stop(); ++k) {
                ctx.tap_random(pos->first, pos->second, 5, 30);
                ctx.sleep_interruptible(145);
            }
            trained_any = true;
            ctx.sleep_interruptible(220);
        }
        close_bottom_picker(ctx, false);
    }
    return trained_any;
}

bool train_sieges_modern(TaskContext& ctx, const std::map<std::string, int>& sieges) {
    bool has_positive = false;
    for (const auto& [_, c] : sieges) {
        if (c > 0) { has_positive = true; break; }
    }
    if (!has_positive) {
        return true;
    }

    cv::Mat frame;
    if (!open_bottom_picker(ctx, 1115, 418, 1080, 418, frame,
                            {"攻城机器", "攻城"})) {
        return false;
    }
    const RectI full_picker_roi = scale_roi(frame, 20, 405, 1240, 305);

    bool trained_any = false;
    bool swiped_siege_page = false;
    if (!frame.empty()) {
        for (const auto& [name, count] : sieges) {
            if (count <= 0 || ctx.should_stop()) {
                continue;
            }
            auto pos = find_fixed_siege_pt(frame, name);
            auto ocr_find_siege = [&](const cv::Mat& f) -> std::optional<std::pair<int, int>> {
                const RectI picker_roi = scale_roi(f, 20, 405, 1240, 305);
                const OcrResult r = ctx.ocr(f, picker_roi);
                const bool is_launcher = (name.find("部队发射器") != std::string::npos ||
                                          name.find("空中战车") != std::string::npos);
                for (const auto& line : r.lines) {
                    if (line.text.find(name) != std::string::npos ||
                        (is_launcher && (line.text.find("发射器") != std::string::npos ||
                                         line.text.find("空中战车") != std::string::npos))) {
                        return std::make_pair(line.x + line.w / 2, line.y + line.h / 2);
                    }
                }
                return std::nullopt;
            };
            if (!pos.has_value()) {
                pos = ocr_find_siege(frame);
            }
            if (!pos.has_value() && !swiped_siege_page) {
                const auto p_from = scale_pt(frame, 1020, 560);
                const auto p_to = scale_pt(frame, 440, 560);
                ctx.swipe(p_from.first, p_from.second, p_to.first, p_to.second, 360, 14);
                wait_picker_settled(ctx, frame, full_picker_roi);
                swiped_siege_page = true;
                pos = ocr_find_siege(frame);
            }
            if (!pos.has_value()) {
                ctx.log_warn(kTaskTag, "在攻城机器列表中未定位到「" + name + "」，跳过该项");
                continue;
            }
            ctx.log_info(kTaskTag, "已配置攻城机器：" + name + " × " + std::to_string(count));
            for (int k = 0; k < count && !ctx.should_stop(); ++k) {
                ctx.tap_random(pos->first, pos->second, 6, 30);
                ctx.sleep_interruptible(145);
            }
            trained_any = true;
            ctx.sleep_interruptible(220);
        }
        close_bottom_picker(ctx, true);
    }
    return trained_any;
}

// Find unit card in the training grid (by template or OCR text, with optional horizontal scroll)
std::optional<std::pair<int, int>> locate_unit_card(TaskContext& ctx, const std::string& unit_name) {
    const auto aliases = aliases_for_unit(unit_name);
    const std::string tmpl_name = "troop_" + unit_name;

    for (int swipe_idx = 0; swipe_idx < 3; ++swipe_idx) {
        if (ctx.should_stop()) {
            return std::nullopt;
        }
        cv::Mat frame;
        if (!ctx.capture(frame) || frame.empty()) {
            return std::nullopt;
        }

        const RectI grid_roi = scale_roi(frame, 60, 220, 1160, 450);

        if (ctx.matcher().has_template(tmpl_name)) {
            auto m = ctx.find_template(frame, tmpl_name, 0.78, grid_roi);
            if (m.found) {
                return std::make_pair(m.center_x(), m.center_y());
            }
        }

        const OcrResult r = ctx.ocr(frame, grid_roi);
        for (const auto& alias : aliases) {
            for (const auto& line : r.lines) {
                if (line.text.find(alias) != std::string::npos) {
                    return std::make_pair(line.x + line.w / 2, line.y + line.h / 2);
                }
            }
        }

        // Scroll horizontally to reveal more cards if not found
        if (swipe_idx < 2) {
            const auto p1 = scale_pt(frame, 1020, 440);
            const auto p2 = scale_pt(frame, 300, 440);
            ctx.swipe(p1.first, p1.second, p2.first, p2.second, 320, 14);
            ctx.sleep_interruptible(400);
        }
    }
    return std::nullopt;
}

bool train_unit_map(TaskContext& ctx,
                    const std::map<std::string, int>& units,
                    const std::string& category_label) {
    if (units.empty()) {
        return true;
    }
    bool all_ok = true;
    for (const auto& [name, count] : units) {
        if (ctx.should_stop()) {
            return false;
        }
        if (count <= 0) {
            continue;
        }
        auto pos = locate_unit_card(ctx, name);
        if (!pos.has_value()) {
            ctx.log_warn(kTaskTag, "在" + category_label + "列表中未定位到「" + name + "」，跳过该项");
            all_ok = false;
            continue;
        }
        ctx.log_info(kTaskTag, "正在配置" + category_label + "：" + name + " × " + std::to_string(count));
        for (int i = 0; i < count; ++i) {
            if (ctx.should_stop()) {
                return false;
            }
            ctx.tap_random(pos->first, pos->second, 5, 30);
            ctx.sleep_interruptible(95);
        }
        ctx.sleep_interruptible(200);
    }
    return all_ok;
}

void ensure_super_troops_active(TaskContext& ctx, const std::vector<std::string>& super_troops) {
    if (super_troops.empty()) {
        return;
    }
    if (!switch_army_tab(ctx, {"超级部队", "超级"})) {
        return;
    }
    cv::Mat frame;
    if (!ctx.capture(frame) || frame.empty()) {
        return;
    }
    for (const auto& name : super_troops) {
        if (ctx.should_stop()) {
            return;
        }
        if (auto hit = ctx.find_text(frame, name, {}, 0.45f)) {
            ctx.tap_random(hit->x + hit->w / 2, hit->y + hit->h / 2, 4);
            ctx.sleep_interruptible(500);
            cv::Mat sub;
            if (ctx.capture(sub) && !sub.empty()) {
                // Only activate via dark elixir / super potion; never spend gems
                const OcrResult r = ctx.ocr(sub);
                if (!contains_any(r.full_text, {"宝石", "花费宝石"}) &&
                    contains_any(r.full_text, {"强化", "激活", "使用"})) {
                    if (ctx.tap_text(sub, "强化", {}, 0.45f, 500) ||
                        ctx.tap_text(sub, "激活", {}, 0.45f, 500)) {
                        ctx.log_info(kTaskTag, "已尝试激活超级部队: " + name);
                    }
                }
            }
        }
    }
}

std::string format_army_summary(const ArmySettings& army) {
    std::string s;
    auto append_map = [&](const std::map<std::string, int>& m) {
        for (const auto& [k, v] : m) {
            if (v <= 0) continue;
            if (!s.empty()) s += "、";
            s += k + "×" + std::to_string(v);
        }
    };
    append_map(army.squads);
    append_map(army.troops);
    append_map(army.spells);
    append_map(army.siege_machines);
    return s.empty() ? army.preset_label : s;
}

int troop_housing_space(const std::string& name) {
    struct Entry { const char* name; int space; };
    static constexpr Entry kSpaces[] = {
        {"野蛮人", 1}, {"弓箭手", 1}, {"哥布林", 1},
        {"炸弹人", 2}, {"亡灵", 2},
        {"隐秘哥布林", 3},
        {"法师", 4},
        {"巨人", 5}, {"气球兵", 5}, {"野猪骑士", 5}, {"超级野蛮人", 5},
        {"掘地矿工", 6}, {"巨石投手", 6}, {"英雄猎手", 6}, {"猎手", 6},
        {"瓦基丽武神", 8}, {"超级炸弹人", 8}, {"火箭气球兵", 8}, {"炸弹人小队", 8},
        {"飞龙宝宝", 10}, {"龙宝", 10}, {"超级巨人", 10}, {"超级法师", 10},
        {"女巫", 12}, {"超级弓箭手", 12},
        {"超级亡灵", 12}, {"超级野猪骑士", 12}, {"亡灵小队", 12},
        {"天使", 14},
        {"戈仑冰人", 15}, {"冰人", 15}, {"地狱飞龙", 15}, {"野蛮人弓箭手小队", 15},
        {"德鲁伊", 16}, {"巨矛投手", 16}, {"投矛手", 16}, {"气球兵小队", 16},
        {"大雪怪", 18}, {"熔炉", 18}, {"烈焰熔炉", 18},
        {"飞龙", 20}, {"根蔓骑士", 20}, {"学徒守卫", 20}, {"超级瓦基丽武神", 20}, {"飞龙宝宝小队", 20},
        {"超级矿工", 24},
        {"皮卡超人", 25}, {"飞龙骑士", 25}, {"龙骑士", 25}, {"巨人法师小队", 25},
        {"废墟女巫", 26},
        {"雷龙", 30}, {"雷电龙", 30}, {"戈仑石人", 30}, {"熔岩猎犬", 30}, {"超级巨石投手", 30},
        {"雷电泰坦", 32}, {"雷霆泰坦", 32},
        {"掘地矿工小队", 36},
        {"超级飞龙", 40}, {"超龙", 40}, {"超级大雪怪", 40}, {"超级女巫", 40}, {"寒冰猎犬", 40}, {"陨石戈仑", 40}, {"飞龙小队", 40},
        {"天使小队", 42},
        {"野猪骑士小队", 45},
        {"女巫戈仑小队", 55},
        {"皮卡泰坦小队", 57},
    };
    for (const auto& e : kSpaces) {
        if (name == e.name) {
            return e.space;
        }
    }
    return 0;
}

} // namespace

bool is_capacity_full_for_army(int cur, int max_cap, const ArmySettings& army) {
    if (max_cap <= 0 || cur < 0) {
        return false;
    }
    if (cur >= max_cap) {
        return true;
    }
    int configured_total = 0;
    int min_unit_space = 999;
    bool all_known = true;
    auto accumulate = [&](const std::string& unit_name, int count) {
        if (count <= 0) return;
        const int sp = troop_housing_space(unit_name);
        if (sp <= 0) {
            all_known = false;
            return;
        }
        configured_total += sp * count;
        min_unit_space = std::min(min_unit_space, sp);
    };
    for (const auto& [name, count] : army.squads) {
        accumulate(name, count);
    }
    for (const auto& [name, count] : army.troops) {
        accumulate(name, count);
    }
    for (const auto& st : army.super_troops) {
        if (!st.empty() && !army.troops.contains(st)) {
            accumulate(st, 1);
        }
    }
    if (all_known && configured_total > 0) {
        const int target = std::min(max_cap, configured_total);
        return cur >= target;
    }
    if (min_unit_space < 999 && min_unit_space > 0 && (max_cap - cur) < min_unit_space) {
        return true;
    }
    return (max_cap >= 100 && (max_cap - cur) <= 4);
}

bool is_army_window_open_frame(TaskContext& ctx, const cv::Mat& frame) {
    if (frame.empty()) {
        return false;
    }
    if (ctx.matcher().has_template("army_window") &&
        ctx.find_template(frame, "army_window", 0.78).found) {
        return true;
    }
    const RectI top_tabs = scale_roi(frame, 60, 40, 1180, 115);
    const OcrResult r = ctx.ocr(frame, top_tabs);
    return contains_any(r.full_text, {"我的军队", "已保存的配置", "强化军队", "强化英雄",
                                      "训练部队", "配制法术", "攻城机器", "快速训练"});
}

std::optional<std::pair<int, int>> find_trash_confirm_button_frame(TaskContext& ctx, const cv::Mat& frame) {
    if (frame.empty()) {
        return std::nullopt;
    }
    const RectI modal_roi = scale_roi(frame, 240, 140, 800, 460);
    const OcrResult r = ctx.ocr(frame, modal_roi);
    const bool has_modal_text = contains_any(r.full_text, {"移除", "清空", "确定", "确认", "取消"});

    const RectI light_body_roi = scale_roi(frame, 420, 260, 440, 130);
    const RectI confirm_box_roi = scale_roi(frame, 650, 405, 260, 120);
    const RectI cancel_box_roi = scale_roi(frame, 370, 405, 255, 120);
    const double light_ratio = Matcher::color_ratio_hsv(
        frame, light_body_roi, cv::Scalar(0, 0, 185), cv::Scalar(180, 45, 255));
    const double green_ratio = Matcher::color_ratio_hsv(
        frame, confirm_box_roi, cv::Scalar(30, 80, 70), cv::Scalar(85, 255, 255));
    const double orange_ratio = Matcher::color_ratio_hsv(
        frame, cancel_box_roi, cv::Scalar(0, 120, 120), cv::Scalar(25, 255, 255));
    const bool has_visual_modal = (light_ratio > 0.55 && green_ratio > 0.15 && orange_ratio > 0.15);

    if (!has_modal_text && !has_visual_modal) {
        return std::nullopt;
    }

    const RectI btn_roi = scale_roi(frame, 640, 400, 280, 130);
    for (const char* label : {"确定", "确认", "移除", "清空", "是", "好"}) {
        if (auto hit = ctx.find_text(frame, label, btn_roi, 0.42f)) {
            return std::make_pair(hit->x + hit->w / 2, hit->y + hit->h / 2);
        }
    }

    if (Matcher::color_ratio_hsv(
            frame, btn_roi, cv::Scalar(30, 80, 70), cv::Scalar(85, 255, 255)) > 0.10) {
        const cv::Mat crop = Matcher::crop_roi(frame, btn_roi);
        cv::Mat hsv, mask;
        cv::cvtColor(crop, hsv, cv::COLOR_BGR2HSV);
        cv::inRange(hsv, cv::Scalar(30, 80, 70), cv::Scalar(85, 255, 255), mask);
        const cv::Moments m = cv::moments(mask, true);
        if (m.m00 > 50.0) {
            const int gx = btn_roi.x + static_cast<int>(m.m10 / m.m00);
            const int gy = btn_roi.y + static_cast<int>(m.m01 / m.m00);
            return std::make_pair(gx, gy);
        }
    }

    if (has_visual_modal) {
        return scale_pt(frame, 779, 465);
    }
    return std::nullopt;
}

std::optional<std::pair<int, int>> parse_army_capacity_frame(TaskContext& ctx, const cv::Mat& frame) {
    if (frame.empty()) {
        return std::nullopt;
    }
    // Primary 2025/2026 "我的军队" main troop housing header sits around (550..705, 148..192)
    for (const RectI& hdr_roi : {scale_roi(frame, 550, 148, 155, 44),
                                 scale_roi(frame, 480, 145, 240, 95),
                                 scale_roi(frame, 50, 80, 1180, 260)}) {
        const OcrResult r = ctx.ocr(frame, hdr_roi);
        int cur = 0;
        int max_cap = 0;
        for (const auto& line : r.lines) {
            if (parse_capacity_pair(line.text, cur, max_cap) && max_cap >= 40) {
                return std::make_pair(cur, max_cap);
            }
        }
        if (parse_capacity_pair(r.full_text, cur, max_cap) && max_cap >= 40) {
            return std::make_pair(cur, max_cap);
        }
    }
    const cv::Mat tight_crop = Matcher::crop_roi(frame, scale_roi(frame, 565, 150, 120, 38));
    if (!tight_crop.empty()) {
        const OcrResult lr = ctx.ocr_engine().recognize_line(tight_crop);
        int cur = 0;
        int max_cap = 0;
        if (parse_capacity_pair(lr.full_text, cur, max_cap) && max_cap >= 40) {
            return std::make_pair(cur, max_cap);
        }
    }
    return std::nullopt;
}

std::optional<std::pair<int, int>> parse_spell_capacity_frame(TaskContext& ctx, const cv::Mat& frame) {
    if (frame.empty()) {
        return std::nullopt;
    }
    const RectI spell_hdr = scale_roi(frame, 535, 320, 175, 55);
    const OcrResult r = ctx.ocr(frame, spell_hdr);
    int cur = 0;
    int max_cap = 0;
    for (const auto& line : r.lines) {
        if (parse_capacity_pair(line.text, cur, max_cap) && max_cap >= 1 && max_cap <= 20) {
            return std::make_pair(cur, max_cap);
        }
    }
    if (parse_capacity_pair(r.full_text, cur, max_cap) && max_cap >= 1 && max_cap <= 20) {
        return std::make_pair(cur, max_cap);
    }
    return std::nullopt;
}

bool is_army_full(TaskContext& ctx) {
    cv::Mat frame;
    if (!ctx.capture(frame) || frame.empty()) {
        return false;
    }

    // Fast home-screen check if badge template exists
    if (ctx.matcher().has_template("army_full") &&
        ctx.find_template(frame, "army_full", 0.82).found) {
        return true;
    }

    const bool already_in_army = is_army_window_open(ctx, frame);
    if (!already_in_army && !open_army_window(ctx)) {
        return false;
    }

    bool full = false;
    const ArmySettings army = ctx.profile().army;
    if (ctx.capture(frame) && !frame.empty()) {
        if (auto cap = parse_army_capacity_frame(ctx, frame)) {
            full = army.use_player_army
                ? is_capacity_full_for_army(cap->first, cap->second, army)
                : (cap->first >= cap->second);
            if (full && !army.use_player_army) {
                if (auto scap = parse_spell_capacity_frame(ctx, frame)) {
                    if (scap->first < scap->second) {
                        full = false;
                    }
                }
            }
            ctx.log_debug(kTaskTag,
                          "当前兵营容量: " + std::to_string(cap->first) + "/" + std::to_string(cap->second));
        } else {
            const RectI army_header = scale_roi(frame, 50, 80, 1180, 260);
            const OcrResult r = ctx.ocr(frame, army_header);
            if (contains_any(r.full_text, {"军队已满", "部队已满", "已满"})) {
                full = true;
            }
        }
    }

    if (!already_in_army) {
        close_army_window(ctx);
    }
    return full;
}

bool claim_event_troops(TaskContext& ctx) {
    if (ctx.should_stop()) {
        return false;
    }
    cv::Mat frame;
    if (!ctx.capture(frame) || frame.empty()) {
        return false;
    }

    bool claimed = false;
    if (ctx.matcher().has_template("event_troops_btn") &&
        ctx.tap_template(frame, "event_troops_btn", 0.80, {}, 600)) {
        cv::Mat sub;
        if (ctx.capture(sub) && !sub.empty()) {
            if (ctx.tap_text(sub, "领取", {}, 0.45f, 500)) {
                claimed = true;
                ctx.log_info(kTaskTag, "已领取限时活动部队奖励");
            }
            GuardTask::close_popups(ctx, sub);
        }
    }

    // Check inside Army window / Events strip if visible
    if (!claimed && open_army_window(ctx)) {
        if (ctx.capture(frame) && !frame.empty()) {
            const OcrResult r = ctx.ocr(frame);
            if (contains_any(r.full_text, {"活动部队", "限时兵种", "活动奖励"})) {
                if (ctx.tap_text(frame, "领取", {}, 0.45f, 500)) {
                    claimed = true;
                    ctx.log_info(kTaskTag, "已在军队界面领取活动部队奖励");
                }
            }
        }
        close_army_window(ctx);
    }
    return claimed;
}

bool clear_existing_army(TaskContext& ctx) {
    if (ctx.should_stop()) {
        return false;
    }
    if (ctx.profile().army.use_player_army) {
        return true;
    }
    ctx.set_status("清空旧军队");
    if (!open_army_window(ctx)) {
        ctx.log_warn(kTaskTag, "未能打开军队界面，无法清空旧军队");
        return false;
    }

    auto dismiss_stale_modal = [&]() {
        for (int i = 0; i < 6 && !ctx.should_stop(); ++i) {
            cv::Mat f;
            if (!ctx.capture(f) || f.empty()) {
                return;
            }
            auto confirm_pt = find_trash_confirm_button_frame(ctx, f);
            if (!confirm_pt.has_value()) {
                return;
            }
            ctx.tap_random(confirm_pt->first, confirm_pt->second, 4);
            ctx.sleep_interruptible(250);
        }
    };
    dismiss_stale_modal();

    auto clear_section = [&](int trash_x, int trash_y, int section_kind) -> bool {
        for (int attempt = 0; attempt < 2 && !ctx.should_stop(); ++attempt) {
            cv::Mat f;
            if (!ctx.capture(f) || f.empty()) {
                return false;
            }
            if (!is_trash_icon_active(f, trash_x, trash_y)) {
                return true;
            }

            const auto pt = scale_pt(f, trash_x, trash_y);
            ctx.tap_random(pt.first, pt.second, 2);
            if (!ctx.sleep_interruptible(300)) {
                return false;
            }

            // Poll for confirmation modal appearance (MuMu IPC frames may lag past 550ms)
            for (int poll = 0; poll < 8 && !ctx.should_stop(); ++poll) {
                cv::Mat chk;
                if (!ctx.capture(chk) || chk.empty()) {
                    break;
                }
                if (auto confirm_pt = find_trash_confirm_button_frame(ctx, chk)) {
                    ctx.tap_random(confirm_pt->first, confirm_pt->second, 4);
                    for (int d = 0; d < 8 && !ctx.should_stop(); ++d) {
                        if (!ctx.sleep_interruptible(250)) {
                            return false;
                        }
                        cv::Mat post;
                        if (!ctx.capture(post) || post.empty()) {
                            break;
                        }
                        if (!find_trash_confirm_button_frame(ctx, post).has_value()) {
                            break;
                        }
                        if (d == 2) {
                            ctx.tap_random(confirm_pt->first, confirm_pt->second, 4);
                        }
                    }
                    break;
                }
                if (!is_trash_icon_active(chk, trash_x, trash_y)) {
                    break;
                }
                if (!ctx.sleep_interruptible(250)) {
                    return false;
                }
            }

            if (!ctx.sleep_interruptible(250)) {
                return false;
            }
            cv::Mat verify;
            if (ctx.capture(verify) && !verify.empty()) {
                if (find_trash_confirm_button_frame(ctx, verify).has_value()) {
                    dismiss_stale_modal();
                    continue;
                }
                bool cleared = !is_trash_icon_active(verify, trash_x, trash_y);
                if (section_kind == 0) {
                    if (auto cap = parse_army_capacity_frame(ctx, verify)) {
                        cleared = (cap->first == 0);
                    }
                } else if (section_kind == 1) {
                    if (auto scap = parse_spell_capacity_frame(ctx, verify)) {
                        cleared = (scap->first == 0);
                    }
                }
                if (cleared) {
                    return true;
                }
            }
        }
        return false;
    };

    // 3 exact Trash Can icons on 1280x720 "我的军队" (NEVER touch Clan Castle trash at 978, 535!)
    clear_section(1235, 168, 0); // Troops
    clear_section(978, 344, 1);  // Spells
    clear_section(1235, 344, 2); // Siege Machines
    dismiss_stale_modal();

    std::string cap_msg = "已完成清空点击";
    for (int i = 0; i < 7 && !ctx.should_stop(); ++i) {
        if (!ctx.sleep_interruptible(250)) {
            break;
        }
        cv::Mat after;
        if (ctx.capture(after) && !after.empty()) {
            if (find_trash_confirm_button_frame(ctx, after).has_value()) {
                dismiss_stale_modal();
                continue;
            }
            if (auto cap = parse_army_capacity_frame(ctx, after)) {
                cap_msg = "当前容量 " + std::to_string(cap->first) + "/" + std::to_string(cap->second);
                break;
            }
        }
    }
    ctx.log_info(kTaskTag, "首次运行：已清空旧部队、法术与攻城机器（" + cap_msg + "）");
    return true;
}

bool train_configured_army(TaskContext& ctx) {
    if (ctx.should_stop()) {
        return false;
    }

    const auto profile = ctx.profile();
    const auto& army = profile.army;
    if (army.use_player_army) {
        return true;
    }

    ctx.set_status("按方案造兵");
    if (!open_army_window(ctx)) {
        ctx.log_warn(kTaskTag, "未能打开军队训练界面");
        return false;
    }

    bool trained_any = false;
    cv::Mat frame;

    const bool has_configured_troops = std::any_of(
        army.troops.begin(), army.troops.end(), [](const auto& kv) { return kv.second > 0; });

    // 1. Train configured main troops unless already at/above preset target (so leftover space only needs Archers)
    bool main_troops_already_ok = false;
    if (ctx.capture(frame) && !frame.empty()) {
        if (auto cap = parse_army_capacity_frame(ctx, frame)) {
            if (is_capacity_full_for_army(cap->first, cap->second, army)) {
                main_troops_already_ok = true;
            }
        }
    }
    bool main_troops_trained = false;
    if (!main_troops_already_ok) {
        trained_any |= train_squads_modern(ctx, army.squads);
        if (!ctx.should_stop()) {
            main_troops_trained = train_troops_modern(ctx, army);
            trained_any |= main_troops_trained;
        }
    }

    // Retry train_troops_modern once if configured main troops failed completely (0/N capacity)
    if (!ctx.should_stop() && !main_troops_already_ok && has_configured_troops && !main_troops_trained &&
        ctx.capture(frame) && !frame.empty()) {
        if (auto cap = parse_army_capacity_frame(ctx, frame); cap.has_value() && cap->first == 0) {
            main_troops_trained = train_troops_modern(ctx, army);
            trained_any |= main_troops_trained;
        }
    }

    // 1b. Auto-fill any remaining troop housing space with 弓箭手 (1 space each)
    if (!ctx.should_stop() && ctx.capture(frame) && !frame.empty()) {
        if (auto cap = parse_army_capacity_frame(ctx, frame); cap.has_value() && cap->first < cap->second) {
            if (has_configured_troops && cap->first == 0) {
                ctx.log_warn(kTaskTag, "主力部队均未成功配置，跳过弓箭手兜底以免纯弓箭手出战");
            } else {
                const int missing = std::min(cap->second - cap->first, 60);
                ctx.log_info(kTaskTag,
                             "兵营剩余 " + std::to_string(cap->second - cap->first) +
                                 " 人口，自动补齐「弓箭手」× " + std::to_string(missing));
                if (open_bottom_picker(ctx, 780, 240, 700, 240, frame,
                                       {"小队", "圣水兵种", "兵种"})) {
                    const RectI full_picker_roi = scale_roi(frame, 20, 405, 1240, 305);
                    const RectI page0_roi = scale_roi(frame, 795, 405, 465, 305);
                    auto pos = find_troop_in_picker(ctx, frame, "弓箭手", page0_roi);
                    if (!pos.has_value()) {
                        const auto p_left = scale_pt(frame, 260, 560);
                        const auto p_right = scale_pt(frame, 960, 560);
                        ctx.swipe(p_left.first, p_left.second, p_right.first, p_right.second, 420, 14);
                        wait_picker_settled(ctx, frame, full_picker_roi);
                        pos = find_troop_in_picker(ctx, frame, "弓箭手", page0_roi);
                    }
                    if (!pos.has_value()) {
                        pos = scale_pt(frame, 872, 623);
                    }
                    for (int k = 0; k < missing && !ctx.should_stop(); ++k) {
                        ctx.tap_random(pos->first, pos->second, 5, 30);
                        ctx.sleep_interruptible(140);
                    }
                    trained_any = true;
                    ctx.sleep_interruptible(200);
                    close_bottom_picker(ctx, false);
                }
            }
        }
    }

    // 2. Train configured spells unless already full, then auto-fill any remaining spell space with 雷电法术
    bool spells_already_full = false;
    if (!ctx.should_stop() && ctx.capture(frame) && !frame.empty()) {
        if (auto scap = parse_spell_capacity_frame(ctx, frame); scap.has_value() && scap->first >= scap->second) {
            spells_already_full = true;
        }
    }
    if (!ctx.should_stop() && !spells_already_full) {
        trained_any |= train_spells_modern(ctx, army.spells);
    }
    if (!ctx.should_stop() && ctx.capture(frame) && !frame.empty()) {
        if (auto scap = parse_spell_capacity_frame(ctx, frame); scap.has_value() && scap->first < scap->second) {
            const int missing = std::min(scap->second - scap->first, 20);
            ctx.log_info(kTaskTag,
                         "法术空间剩余 " + std::to_string(scap->second - scap->first) +
                             "，自动补齐「雷电法术」× " + std::to_string(missing));
            if (open_bottom_picker(ctx, 860, 415, 700, 415, frame,
                                   {"圣水法术", "暗黑重油法术", "法术"})) {
                const auto pos = find_fixed_spell_pt(frame, "雷电法术").value_or(scale_pt(frame, 95, 500));
                for (int k = 0; k < missing && !ctx.should_stop(); ++k) {
                    ctx.tap_random(pos.first, pos.second, 5, 30);
                    ctx.sleep_interruptible(145);
                }
                trained_any = true;
                ctx.sleep_interruptible(200);
                close_bottom_picker(ctx, true);
            }
        }
    }

    if (!ctx.should_stop()) {
        trained_any |= train_sieges_modern(ctx, army.siege_machines);
    }

    std::string cap_suffix;
    for (int p = 0; p < 3 && !ctx.should_stop(); ++p) {
        cv::Mat after;
        if (ctx.capture(after) && !after.empty()) {
            if (auto cap = parse_army_capacity_frame(ctx, after)) {
                cap_suffix = "（当前兵营容量: " + std::to_string(cap->first) + "/" +
                             std::to_string(cap->second) + "）";
                break;
            }
        }
        if (p < 2 && !ctx.sleep_interruptible(200)) {
            break;
        }
    }
    ctx.log_info(kTaskTag, "配兵方案执行完毕：" + format_army_summary(army) + cap_suffix);
    close_army_window(ctx);
    return trained_any;
}

bool ensure_army_ready(TaskContext& ctx, bool is_first_run) {
    if (ctx.should_stop()) {
        return false;
    }

    const auto profile = ctx.profile();
    if (profile.army.auto_claim_event_troops) {
        claim_event_troops(ctx);
    }

    if (profile.army.use_player_army) {
        ctx.log_info(kTaskTag, "已开启「使用玩家当前配兵」，跳过清空与自动造兵");
        return true;
    }

    // On first run with clear_old_army_on_first_run enabled, always replace even an already-full army!
    if (is_first_run && profile.army.clear_old_army_on_first_run) {
        clear_existing_army(ctx);
        if (ctx.should_stop()) {
            return false;
        }
        return train_configured_army(ctx);
    }

    // Subsequent cycles: if army is already full, skip re-training
    if (is_army_full(ctx)) {
        ctx.log_info(kTaskTag, "当前军队已满员就绪（" + profile.army.preset_label + "）");
        return true;
    }

    return train_configured_army(ctx);
}

} // namespace ArmyTask
} // namespace coca
