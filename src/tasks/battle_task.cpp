#include "tasks/tasks.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <map>
#include <mutex>
#include <optional>
#include <random>
#include <string>
#include <vector>

#include <opencv2/imgproc.hpp>

namespace coca {
namespace BattleTask {

namespace {

constexpr const char* kTaskTag = "对战";

std::mutex g_ranked_mutex;
std::map<int, std::chrono::steady_clock::time_point> g_ranked_cooldown_until;

struct PointI {
    int x = 0;
    int y = 0;
};

struct EdgeLine {
    PointI a;
    PointI b;
    const char* name;
};

// 4 outer-grass diamond edges in 1280x720 reference coordinates (safely outside enemy no-deploy perimeters)
constexpr std::array<EdgeLine, 4> kPlayableEdges{{
    {{595, 58}, {112, 335}, "左上边"},
    {{685, 58}, {1168, 335}, "右上边"},
    {{112, 385}, {575, 592}, "左下边"},
    {{1168, 385}, {705, 592}, "右下边"},
}};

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

PointI scale_pt(const cv::Mat& frame, int x, int y) {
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

struct EnemyLoot {
    int64_t gold = -1;
    int64_t elixir = -1;
    int64_t dark = -1;
    bool valid = false;
};

EnemyLoot read_enemy_loot(TaskContext& ctx, const cv::Mat& frame) {
    EnemyLoot loot;
    if (frame.empty()) {
        return loot;
    }

    // Calibrated from live 1280x720 scout HUD:
    // "可获得的战利品：" at y~70..84; Gold y=90..112, Elixir y=130..152, Dark y=170..194 (x=62..215)
    // Single DBNet+CRNN pass over the loot values box (replaces 4 separate OCR passes)
    const RectI panel_roi = scale_roi(frame, 62, 86, 155, 115);
    OcrResult r = ctx.ocr(frame, panel_roi);
    std::sort(r.lines.begin(), r.lines.end(), [](const OcrLine& a, const OcrLine& b) {
        return a.x < b.x;
    });

    const int y_split1 = scale_pt(frame, 0, 122).y;
    const int y_split2 = scale_pt(frame, 0, 162).y;
    std::string gold_str, elixir_str, dark_str;
    for (const auto& line : r.lines) {
        const int cy = line.y + line.h / 2;
        if (cy < y_split1) {
            gold_str += line.text;
        } else if (cy < y_split2) {
            elixir_str += line.text;
        } else {
            dark_str += line.text;
        }
    }

    if (auto g = OcrEngine::parse_integer(gold_str)) {
        loot.gold = *g;
    } else {
        const cv::Mat g_crop = Matcher::crop_roi(frame, scale_roi(frame, 62, 86, 155, 32));
        if (!g_crop.empty()) {
            if (auto g2 = OcrEngine::parse_integer(ctx.ocr_engine().recognize_line(g_crop).full_text)) {
                loot.gold = *g2;
            }
        }
    }
    if (auto e = OcrEngine::parse_integer(elixir_str)) {
        loot.elixir = *e;
    } else {
        const cv::Mat e_crop = Matcher::crop_roi(frame, scale_roi(frame, 62, 126, 155, 32));
        if (!e_crop.empty()) {
            if (auto e2 = OcrEngine::parse_integer(ctx.ocr_engine().recognize_line(e_crop).full_text)) {
                loot.elixir = *e2;
            }
        }
    }
    if (auto d = OcrEngine::parse_integer(dark_str)) {
        loot.dark = *d;
    }

    if (loot.dark < 0) {
        loot.dark = 0;
    }
    loot.valid = (loot.gold >= 0 && loot.elixir >= 0);
    return loot;
}

int read_destruction_pct(TaskContext& ctx, const cv::Mat& frame) {
    if (frame.empty()) {
        return -1;
    }
    const RectI destr_roi = scale_roi(frame, 1070, 505, 200, 105);
    const OcrResult r = ctx.ocr(frame, destr_roi);
    for (const auto& line : r.lines) {
        if (line.text.find('%') != std::string::npos) {
            if (auto v = OcrEngine::parse_integer(line.text)) {
                if (*v >= 0 && *v <= 100) {
                    return static_cast<int>(*v);
                }
            }
        }
    }
    if (auto v = ctx.ocr_number(frame, destr_roi)) {
        if (*v >= 0 && *v <= 100) {
            return static_cast<int>(*v);
        }
    }
    return -1;
}

bool is_cloud_screen(TaskContext& ctx, const cv::Mat& frame) {
    if (frame.empty()) {
        return true;
    }
    // Cloud waiting screen is bright white/pale blue with high mean brightness (> 195)
    // and lacks battle buttons ("下一个" / "结束战斗").
    const double mean_b = Matcher::mean_brightness(frame);
    if (mean_b > 195.0) {
        return true;
    }
    const RectI center_roi = scale_roi(frame, 420, 260, 440, 200);
    const OcrResult r = ctx.ocr(frame, center_roi);
    return contains_any(r.full_text, {"正在搜索", "寻找对手", "搜索中"});
}

bool is_battle_view_loaded(TaskContext& ctx, const cv::Mat& frame) {
    if (frame.empty()) {
        return false;
    }
    if (ctx.matcher().find_template_variants(
            frame, "btn_next", 0.80, scale_roi(frame, 980, 440, 295, 145)).found ||
        ctx.matcher().find_template_variants(
            frame, "battle_end", 0.80, scale_roi(frame, 5, 490, 200, 100)).found) {
        return true;
    }
    const RectI hud_roi = scale_roi(frame, 10, 440, 1260, 180);
    const OcrResult r = ctx.ocr(frame, hud_roi);
    if (contains_any(r.full_text, {"下一个", "结束战斗", "投降", "摧毁率"})) {
        return true;
    }
    const RectI top_timer = scale_roi(frame, 420, 15, 440, 95);
    return contains_any(ctx.ocr(frame, top_timer).full_text, {"离战斗结束还有", "准备时间"});
}

// Dead base heuristic:
// 1. Optional templates ("dead_base", "collector_full_elixir", "collector_full_gold", "tombstone")
// 2. High magenta/purple collector saturation across outer/mid village + tombstones or substantial loot
bool detect_dead_base(TaskContext& ctx, const cv::Mat& frame, const EnemyLoot& loot) {
    if (frame.empty()) {
        return false;
    }
    for (const char* tmpl : {"dead_base", "collector_full_elixir", "collector_full_gold", "tombstone"}) {
        if (ctx.matcher().has_template(tmpl) && ctx.find_template(frame, tmpl, 0.78).found) {
            return true;
        }
    }

    // Measure full elixir collector magenta/purple glow across the village field
    const RectI village_roi = scale_roi(frame, 180, 100, 920, 470);
    const double elixir_glow = Matcher::color_ratio_hsv(
        frame, village_roi, cv::Scalar(138, 105, 115), cv::Scalar(168, 255, 255));
    const double gold_glow = Matcher::color_ratio_hsv(
        frame, village_roi, cv::Scalar(18, 120, 140), cv::Scalar(32, 255, 255));

    // Dead bases typically exhibit concentrated full-collector magenta/gold highlights (>= 0.45%)
    // paired with balanced Gold & Elixir loot.
    if ((elixir_glow >= 0.0045 || (elixir_glow + gold_glow) >= 0.012) &&
        loot.gold >= 100000 && loot.elixir >= 100000) {
        return true;
    }
    return false;
}

// Detect potential collector clusters in village field for zap_collectors
std::vector<PointI> detect_collector_targets(TaskContext& ctx, const cv::Mat& frame, int max_targets = 6) {
    std::vector<PointI> targets;
    if (frame.empty()) {
        return targets;
    }

    // Check templates first if user captured collector icons
    for (const char* tmpl : {"collector_full_elixir", "collector_full_gold"}) {
        if (ctx.matcher().has_template(tmpl)) {
            auto hits = ctx.matcher().find_all_templates(frame, tmpl, 0.75, {}, max_targets);
            for (const auto& h : hits) {
                targets.push_back({h.center_x(), h.center_y()});
            }
        }
    }
    if (!targets.empty()) {
        return targets;
    }

    // Color-cluster fallback: find bright elixir-purple / gold-amber patches inside village field
    const RectI field = scale_roi(frame, 200, 110, 880, 450);
    cv::Mat crop = Matcher::crop_roi(frame, field);
    if (crop.empty()) {
        return targets;
    }
    cv::Mat hsv, mask_e, mask_g, mask;
    cv::cvtColor(crop, hsv, cv::COLOR_BGR2HSV);
    cv::inRange(hsv, cv::Scalar(140, 115, 120), cv::Scalar(168, 255, 255), mask_e);
    cv::inRange(hsv, cv::Scalar(18, 135, 150), cv::Scalar(32, 255, 255), mask_g);
    cv::bitwise_or(mask_e, mask_g, mask);

    // Coarse grid scoring (8x5 cells) to pick richest collector clusters
    struct CellScore {
        int score = 0;
        PointI center;
    };
    std::vector<CellScore> cells;
    const int cols = 8;
    const int rows = 5;
    const int cw = std::max(1, mask.cols / cols);
    const int ch = std::max(1, mask.rows / rows);
    for (int r = 0; r < rows; ++r) {
        for (int c = 0; c < cols; ++c) {
            cv::Rect cr(c * cw, r * ch, std::min(cw, mask.cols - c * cw), std::min(ch, mask.rows - r * ch));
            int nz = cv::countNonZero(mask(cr));
            if (nz > 35) {
                cells.push_back({nz, {field.x + cr.x + cr.width / 2, field.y + cr.y + cr.height / 2}});
            }
        }
    }
    std::sort(cells.begin(), cells.end(), [](const CellScore& a, const CellScore& b) {
        return a.score > b.score;
    });
    for (size_t i = 0; i < cells.size() && static_cast<int>(targets.size()) < max_targets; ++i) {
        targets.push_back(cells[i].center);
    }
    return targets;
}

enum class SlotKind {
    TroopOrSiege,
    Hero,
    Spell
};

struct DeploySlot {
    SlotKind kind = SlotKind::TroopOrSiege;
    bool is_single_unit = false;
    PointI pos;
    std::string label;
    double init_sat = 0.0;
    double init_val = 0.0;
};

bool is_teal_siege_card(const cv::Mat& frame, int x0, int x1) {
    if (frame.empty()) return false;
    const int y_top = scale_pt(frame, 0, 635).y;
    const int y_bot = scale_pt(frame, 0, 695).y;
    const int w = std::max(4, std::min(scale_pt(frame, 10, 0).x, (x1 - x0) / 4));
    const RectI left_edge{x0, y_top, w, std::max(1, y_bot - y_top)};
    return Matcher::color_ratio_hsv(frame, left_edge, cv::Scalar(86, 90, 100), cv::Scalar(106, 255, 255)) > 0.18;
}

bool has_card_green_hp_bar(const cv::Mat& frame, const DeploySlot& slot) {
    if (frame.empty()) return false;
    const int ref_cx = static_cast<int>(std::lround(static_cast<double>(slot.pos.x) * 1280.0 / std::max(1, frame.cols)));
    const RectI hp_roi = scale_roi(frame, std::max(0, ref_cx - 32), 588, 64, 18);
    return Matcher::color_ratio_hsv(frame, hp_roi, cv::Scalar(38, 90, 90), cv::Scalar(85, 255, 255)) > 0.12;
}

bool has_card_alive_hp_bar(const cv::Mat& frame, const DeploySlot& slot) {
    if (frame.empty()) return false;
    const int ref_cx = static_cast<int>(std::lround(static_cast<double>(slot.pos.x) * 1280.0 / std::max(1, frame.cols)));
    const RectI hp_roi = scale_roi(frame, std::max(0, ref_cx - 32), 588, 64, 18);
    const double main_bar = Matcher::color_ratio_hsv(
        frame, hp_roi, cv::Scalar(0, 90, 90), cv::Scalar(85, 255, 255));
    const double wrap_red = Matcher::color_ratio_hsv(
        frame, hp_roi, cv::Scalar(170, 90, 90), cv::Scalar(180, 255, 255));
    return (main_bar + wrap_red) > 0.10;
}

// Scans the bottom deployment bar (y: 615..705 in 1280x720) dynamically using card gaps for Troops, Heroes, and Spells.
std::vector<DeploySlot> scan_deploy_bar(TaskContext& ctx, const cv::Mat& frame) {
    std::vector<DeploySlot> slots;
    if (frame.empty()) {
        return slots;
    }

    // Include y=586..626 so floating "x11"/"x3" quantity pills above cards are never clipped in half
    const RectI bar_roi = scale_roi(frame, 20, 586, 1240, 126);
    const OcrResult bar_ocr = ctx.ocr(frame, bar_roi);

    cv::Mat hsv_full;
    cv::cvtColor(frame, hsv_full, cv::COLOR_BGR2HSV);

    // Dynamically segment active cards along y=625..695 by dark vertical gaps
    // Count high-brightness monochrome portraits (e.g. B&W Hero skins with low saturation) as active pixels
    const int y0 = std::clamp(scale_pt(frame, 0, 625).y, 0, frame.rows - 1);
    const int y1 = std::clamp(scale_pt(frame, 0, 695).y, y0 + 1, frame.rows);
    const int min_card_w = std::max(10, static_cast<int>(std::lround(45.0 * frame.cols / 1280.0)));
    const int max_card_x = std::clamp(scale_pt(frame, 1260, 0).x, 1, frame.cols);

    std::vector<std::pair<int, int>> card_spans;
    const double std_card_w = std::max(12.0, 94.0 * frame.cols / 1280.0);
    const int merge_split_w = std::max(28, static_cast<int>(std::lround(145.0 * frame.cols / 1280.0)));
    auto push_span = [&](int s0, int s1) {
        const int w = s1 - s0 + 1;
        if (w < min_card_w) {
            return;
        }
        if (w > merge_split_w) {
            const int sub_n = std::clamp(static_cast<int>(std::lround(w / std_card_w)), 2, 14);
            for (int k = 0; k < sub_n; ++k) {
                const int a = s0 + (w * k) / sub_n;
                const int b = s0 + (w * (k + 1)) / sub_n - 1;
                if (b - a + 1 >= min_card_w / 2) {
                    card_spans.emplace_back(a, b);
                }
            }
        } else {
            card_spans.emplace_back(s0, s1);
        }
    };

    bool in_card = false;
    int span_start = 0;
    for (int x = scale_pt(frame, 18, 0).x; x < max_card_x; ++x) {
        int active_px = 0;
        const int h = y1 - y0;
        for (int y = y0; y < y1; ++y) {
            const cv::Vec3b p = hsv_full.at<cv::Vec3b>(y, x);
            if (p[2] > 145 || (p[2] > 68 && p[1] > 32)) {
                ++active_px;
            }
        }
        const bool is_active = (static_cast<double>(active_px) / std::max(1, h)) > 0.30;
        if (is_active && !in_card) {
            in_card = true;
            span_start = x;
        } else if (!is_active && in_card) {
            in_card = false;
            push_span(span_start, x - 1);
        }
    }
    if (in_card) {
        push_span(span_start, max_card_x - 1);
    }

    // Fallback evenly spaced grid if gap segmentation found nothing
    if (card_spans.empty()) {
        for (int i = 0; i < 12; ++i) {
            const int ref_cx = 88 + i * 96;
            const auto pt = scale_pt(frame, ref_cx, 626);
            const int half = std::max(20, static_cast<int>(std::lround(36.0 * frame.cols / 1280.0)));
            card_spans.emplace_back(pt.x - half, pt.x + half);
        }
    }

    struct RawCard {
        DeploySlot slot;
        int x0 = 0;
        int x1 = 0;
        double ref_cx = 0.0;
        bool has_qty_x = false;
        bool is_spell_hint = false;
        bool is_hero_hint = false;
        bool is_teal_siege = false;
    };
    std::vector<RawCard> cards;
    // Use upper portrait center y=626 so taps clear the green "更换部队" switch button (y=665..705) on Warden/Siege cards
    const int cy = scale_pt(frame, 0, 626).y;
    const int top_qty_y_limit = scale_pt(frame, 0, 660).y;

    for (size_t i = 0; i < card_spans.size(); ++i) {
        const int x0 = card_spans[i].first;
        const int x1 = card_spans[i].second;
        const int cx = (x0 + x1) / 2;
        const RectI cell_roi{x0, y0, std::max(1, x1 - x0), std::max(1, y1 - y0)};

        cv::Mat crop = Matcher::crop_roi(frame, cell_roi);
        if (crop.empty()) continue;

        cv::Mat hsv;
        cv::cvtColor(crop, hsv, cv::COLOR_BGR2HSV);
        const cv::Scalar mean_hsv = cv::mean(hsv);
        // Only skip dark-dimmed exhausted slots; preserve high-value B&W Hero skin portraits
        if (mean_hsv[2] < 72.0 && mean_hsv[1] < 24.0) {
            continue;
        }

        std::string cell_text;
        bool has_top_qty_x = false;
        for (const auto& line : bar_ocr.lines) {
            const int lx = line.x + line.w / 2;
            if (lx >= x0 - 8 && lx <= x1 + 8) {
                cell_text += line.text;
                if (line.y < top_qty_y_limit &&
                    (line.text.find('x') != std::string::npos || line.text.find('X') != std::string::npos)) {
                    has_top_qty_x = true;
                }
            }
        }
        if (!has_top_qty_x &&
            (cell_text.find('x') != std::string::npos || cell_text.find('X') != std::string::npos)) {
            has_top_qty_x = true;
        }

        const double blue_ratio = Matcher::color_ratio_hsv(
            frame, cell_roi, cv::Scalar(92, 95, 90), cv::Scalar(135, 255, 255));
        const double purple_ratio = Matcher::color_ratio_hsv(
            frame, cell_roi, cv::Scalar(130, 80, 90), cv::Scalar(170, 255, 255));
        const double ref_cx = static_cast<double>(cx) * 1280.0 / std::max(1, frame.cols);

        const bool is_spell_name = contains_any(
            cell_text, {"法术", "雷电", "狂暴", "冰冻", "治疗", "毒药", "地震", "隐形", "镜像", "急速", "复苏", "蝙蝠", "骷髅"});
        const bool is_hero_name = contains_any(cell_text, {"王", "女皇", "守护", "战神", "英雄", "王子"});

        // Filter out transparent empty dashed boxes on the far right over bright sceneries
        if (!has_top_qty_x && !is_spell_name && !is_hero_name && ref_cx > 900.0 && mean_hsv[2] < 122.0) {
            continue;
        }

        RawCard rc;
        rc.slot.pos = {cx, cy};
        rc.slot.label = cell_text;
        rc.slot.init_sat = mean_hsv[1];
        rc.slot.init_val = mean_hsv[2];
        rc.x0 = x0;
        rc.x1 = x1;
        rc.ref_cx = ref_cx;
        rc.has_qty_x = has_top_qty_x;
        rc.is_spell_hint = is_spell_name ||
                           (has_top_qty_x && ref_cx >= 860.0) ||
                           (ref_cx >= 940.0 && (blue_ratio > 0.14 || purple_ratio > 0.18));
        rc.is_hero_hint = is_hero_name;
        rc.is_teal_siege = is_teal_siege_card(frame, x0, x1);
        cards.push_back(std::move(rc));
    }

    // Find the contiguous group of non-xN cards (CC/Siege + Heroes; ref_cx in [120..1060])
    int best_start = -1;
    int best_len = 0;
    int cur_start = -1;
    int cur_len = 0;
    for (int i = 0; i < static_cast<int>(cards.size()); ++i) {
        const bool candidate = !cards[i].has_qty_x && !cards[i].is_spell_hint &&
                               cards[i].ref_cx >= 120.0 && cards[i].ref_cx <= 1060.0;
        if (candidate) {
            if (cur_start < 0) {
                cur_start = i;
                cur_len = 1;
            } else if ((cards[i].ref_cx - cards[i - 1].ref_cx) > 150.0) {
                cur_start = i;
                cur_len = 1;
            } else {
                ++cur_len;
            }
            if (cur_len > best_len) {
                best_len = cur_len;
                best_start = cur_start;
            }
        } else {
            cur_start = -1;
            cur_len = 0;
        }
    }

    int first_hero = -1;
    int last_hero = -1;
    if (best_start >= 0 && best_len >= 5) {
        // First card in a 5+ non-xN block is Clan Castle / Siege; remaining cards (up to 4) are Heroes
        cards[best_start].slot.kind = SlotKind::TroopOrSiege;
        cards[best_start].slot.is_single_unit = true;
        first_hero = best_start + 1;
        last_hero = std::min(static_cast<int>(cards.size()) - 1, best_start + best_len - 1);
    } else if (best_start >= 0 && best_len >= 2) {
        if (cards[best_start].is_teal_siege) {
            cards[best_start].slot.kind = SlotKind::TroopOrSiege;
            cards[best_start].slot.is_single_unit = true;
            first_hero = best_start + 1;
            last_hero = best_start + best_len - 1;
        } else {
            first_hero = best_start;
            last_hero = best_start + best_len - 1;
        }
    } else if (best_start >= 0 && best_len == 1) {
        if (cards[best_start].is_teal_siege) {
            cards[best_start].slot.kind = SlotKind::TroopOrSiege;
            cards[best_start].slot.is_single_unit = true;
        } else if (cards[best_start].ref_cx >= 450.0 || cards[best_start].is_hero_hint) {
            first_hero = best_start;
            last_hero = best_start;
        }
    }
    if (first_hero >= 0) {
        last_hero = std::min(last_hero, first_hero + 3);
    }

    for (int i = 0; i < static_cast<int>(cards.size()); ++i) {
        if (cards[i].is_spell_hint) {
            cards[i].slot.kind = SlotKind::Spell;
        } else if (first_hero >= 0 && i >= first_hero && i <= last_hero) {
            cards[i].slot.kind = SlotKind::Hero;
        } else if (cards[i].slot.is_single_unit) {
            cards[i].slot.kind = SlotKind::TroopOrSiege;
        } else if (last_hero >= 0 && i > last_hero) {
            cards[i].slot.kind = SlotKind::Spell;
        } else if (cards[i].is_hero_hint) {
            cards[i].slot.kind = SlotKind::Hero;
        } else {
            cards[i].slot.kind = SlotKind::TroopOrSiege;
        }
        slots.push_back(std::move(cards[i].slot));
    }

    return slots;
}

bool is_deploy_slot_still_active(const cv::Mat& frame, const DeploySlot& slot) {
    if (frame.empty()) {
        return false;
    }
    const int ref_cx = static_cast<int>(std::lround(static_cast<double>(slot.pos.x) * 1280.0 / std::max(1, frame.cols)));
    const RectI cell_roi = scale_roi(frame, std::max(0, ref_cx - 28), 630, 56, 56);
    cv::Mat crop = Matcher::crop_roi(frame, cell_roi);
    if (crop.empty()) {
        return false;
    }
    cv::Mat hsv;
    cv::cvtColor(crop, hsv, cv::COLOR_BGR2HSV);
    const cv::Scalar mean_hsv = cv::mean(hsv);
    const double cur_sat = mean_hsv[1];
    const double cur_val = mean_hsv[2];
    if (slot.init_sat >= 28.0) {
        return !(cur_sat < 20.0 && cur_val < 95.0);
    }
    // Monochrome / B&W cards darken noticeably when exhausted
    return cur_val >= slot.init_val * 0.72 && cur_val >= 72.0;
}

void tap_edge_points(TaskContext& ctx,
                     const cv::Mat& frame,
                     const EdgeLine& edge,
                     int count) {
    const PointI p_a = scale_pt(frame, edge.a.x, edge.a.y);
    const PointI p_b = scale_pt(frame, edge.b.x, edge.b.y);
    const int n = std::max(2, count);
    for (int k = 0; k < n && !ctx.should_stop(); ++k) {
        const double t = 0.08 + 0.84 * (static_cast<double>(k) / static_cast<double>(n - 1));
        const int x = static_cast<int>(std::lround(p_a.x + (p_b.x - p_a.x) * t));
        const int y = static_cast<int>(std::lround(p_a.y + (p_b.y - p_a.y) * t));
        ctx.tap_random(x, y, 6, 26);
        ctx.sleep_interruptible(32);
    }
}

void zoom_out_battlefield(TaskContext& ctx, const cv::Mat& frame) {
    const auto c = scale_pt(frame, 640, 340);
    ctx.pinch_zoom_out(c.x, c.y);
    ctx.sleep_interruptible(220);
    ctx.pinch_zoom_out(c.x, c.y);
    ctx.sleep_interruptible(240);
}

void deploy_single_card_unit(TaskContext& ctx,
                            const cv::Mat& frame,
                            const DeploySlot& slot,
                            const EdgeLine& edge) {
    ctx.tap_random(slot.pos.x, slot.pos.y, 4, 28);
    if (!ctx.sleep_interruptible(80)) return;

    const PointI p_a = scale_pt(frame, edge.a.x, edge.a.y);
    const PointI p_b = scale_pt(frame, edge.b.x, edge.b.y);
    const auto tap_t = [&](double t) {
        const int x = static_cast<int>(std::lround(p_a.x + (p_b.x - p_a.x) * t));
        const int y = static_cast<int>(std::lround(p_a.y + (p_b.y - p_a.y) * t));
        ctx.tap_random(x, y, 8, 28);
    };

    tap_t(0.50);
    if (!ctx.sleep_interruptible(180)) return;
    cv::Mat cur;
    if (ctx.capture(cur) && !has_card_green_hp_bar(cur, slot) && is_deploy_slot_still_active(cur, slot)) {
        const int safe_y = scale_pt(cur, 0, 622).y;
        ctx.tap_random(slot.pos.x, safe_y, 3, 28);
        if (!ctx.sleep_interruptible(80)) return;
        tap_t(0.30);
        ctx.sleep_interruptible(120);
    }
}

void deploy_four_side_two_finger(TaskContext& ctx,
                                 const cv::Mat& frame,
                                 const std::vector<DeploySlot>& slots) {
    ctx.log_info(kTaskTag, "执行下兵策略：四面环绕快速散点下兵");
    for (const auto& slot : slots) {
        if (ctx.should_stop()) return;
        if (slot.kind != SlotKind::TroopOrSiege) continue;

        if (slot.is_single_unit) {
            deploy_single_card_unit(ctx, frame, slot, kPlayableEdges[0]);
            continue;
        }

        ctx.tap_random(slot.pos.x, slot.pos.y, 4, 28);
        ctx.sleep_interruptible(65);

        for (int pass = 0; pass < 3 && !ctx.should_stop(); ++pass) {
            for (const auto& edge : kPlayableEdges) {
                if (ctx.should_stop()) return;
                tap_edge_points(ctx, frame, edge, 7);
            }
            cv::Mat cur;
            if (ctx.capture(cur) && !is_deploy_slot_still_active(cur, slot)) {
                break;
            }
        }
    }
}

int deploy_random_one_side(TaskContext& ctx,
                           const cv::Mat& frame,
                           const std::vector<DeploySlot>& slots) {
    static thread_local std::mt19937 rng{std::random_device{}()};
    std::uniform_int_distribution<int> dist(0, static_cast<int>(kPlayableEdges.size()) - 1);
    const int side_idx = dist(rng);
    const auto& edge = kPlayableEdges[side_idx];

    ctx.log_info(kTaskTag, std::string("执行下兵策略：随机单面多点下兵（") + edge.name + "）");

    for (const auto& slot : slots) {
        if (ctx.should_stop()) return side_idx;
        if (slot.kind != SlotKind::TroopOrSiege) continue;

        if (slot.is_single_unit) {
            deploy_single_card_unit(ctx, frame, slot, edge);
            continue;
        }

        ctx.tap_random(slot.pos.x, slot.pos.y, 4, 28);
        ctx.sleep_interruptible(65);

        for (int pass = 0; pass < 4 && !ctx.should_stop(); ++pass) {
            tap_edge_points(ctx, frame, edge, 10);
            cv::Mat cur;
            if (ctx.capture(cur) && !is_deploy_slot_still_active(cur, slot)) {
                break;
            }
        }
    }
    return side_idx;
}

void deploy_heroes_and_spells(TaskContext& ctx,
                              const cv::Mat& frame,
                              const std::vector<DeploySlot>& slots,
                              int preferred_side,
                              bool deploy_heroes,
                              bool deploy_spells,
                              bool zap_collectors) {
    const auto& edge = kPlayableEdges[std::clamp(preferred_side, 0, 3)];
    const PointI edge_a = scale_pt(frame, edge.a.x, edge.a.y);
    const PointI edge_b = scale_pt(frame, edge.b.x, edge.b.y);
    const PointI edge_mid = scale_pt(frame, (edge.a.x + edge.b.x) / 2, (edge.a.y + edge.b.y) / 2);
    const PointI core_pt = scale_pt(frame, 640, 340);

    // 1. Deploy each Hero cleanly with 1 tap (and at most 1 fallback tap if green HP bar didn't appear)
    std::vector<DeploySlot> heroes;
    for (const auto& s : slots) {
        if (s.kind == SlotKind::Hero) {
            heroes.push_back(s);
        }
    }
    std::chrono::steady_clock::time_point heroes_dropped_at = std::chrono::steady_clock::now();
    if (deploy_heroes && !heroes.empty()) {
        ctx.log_info(kTaskTag, "投放英雄单位（共 " + std::to_string(heroes.size()) + " 个槽位）");
        for (size_t idx = 0; idx < heroes.size(); ++idx) {
            if (ctx.should_stop()) return;
            const auto& h = heroes[idx];
            ctx.tap_random(h.pos.x, h.pos.y, 4, 28);
            if (!ctx.sleep_interruptible(80)) return;

            const double t = 0.25 + 0.16 * static_cast<double>(idx % 4);
            const int hx = static_cast<int>(std::lround(edge_a.x + (edge_b.x - edge_a.x) * t));
            const int hy = static_cast<int>(std::lround(edge_a.y + (edge_b.y - edge_a.y) * t));
            ctx.tap_random(hx, hy, 8, 28);
            if (!ctx.sleep_interruptible(180)) return;

            cv::Mat cur;
            if (ctx.capture(cur) && !has_card_green_hp_bar(cur, h)) {
                const int safe_y = scale_pt(cur, 0, 622).y;
                ctx.tap_random(h.pos.x, safe_y, 3, 28);
                if (!ctx.sleep_interruptible(80)) return;
                const double t_alt = 0.80 - 0.14 * static_cast<double>(idx % 4);
                const int ax = static_cast<int>(std::lround(edge_a.x + (edge_b.x - edge_a.x) * t_alt));
                const int ay = static_cast<int>(std::lround(edge_a.y + (edge_b.y - edge_a.y) * t_alt));
                ctx.tap_random(ax, ay, 8, 28);
                ctx.sleep_interruptible(120);
            }
        }
        heroes_dropped_at = std::chrono::steady_clock::now();
    }

    // 2. Deploy spells (Zap collectors if enabled, plus core/push spells, including off-screen right bar scroll)
    if (deploy_spells) {
        std::vector<DeploySlot> spells;
        for (const auto& s : slots) {
            if (s.kind == SlotKind::Spell) {
                spells.push_back(s);
            }
        }
        std::vector<PointI> zap_pts;
        if (zap_collectors) {
            zap_pts = detect_collector_targets(ctx, frame, 6);
        }
        const PointI mid_push{(edge_mid.x + core_pt.x) / 2, (edge_mid.y + core_pt.y) / 2};
        const PointI deep_push = scale_pt(frame, 640, 290);
        const std::array<PointI, 4> spell_pts{mid_push, core_pt, deep_push, edge_mid};

        auto cast_spell_slot = [&](const DeploySlot& sp) {
            ctx.tap_random(sp.pos.x, sp.pos.y, 4, 28);
            ctx.sleep_interruptible(65);
            if (zap_collectors && !zap_pts.empty() &&
                (sp.label.empty() || contains_any(sp.label, {"雷电"}))) {
                bool still_active = true;
                for (size_t k = 0; k < 12 && !ctx.should_stop(); ++k) {
                    const PointI& target = zap_pts[k % zap_pts.size()];
                    ctx.tap_random(target.x, target.y, 8, 28);
                    ctx.sleep_interruptible(95);
                    if (k % 2 == 1) {
                        cv::Mat cur;
                        if (ctx.capture(cur) && !is_deploy_slot_still_active(cur, sp)) {
                            still_active = false;
                            break;
                        }
                    }
                }
                if (still_active && !ctx.should_stop()) {
                    cv::Mat cur;
                    still_active = ctx.capture(cur) && is_deploy_slot_still_active(cur, sp);
                }
                for (int k = 0; still_active && k < 12 && !ctx.should_stop(); ++k) {
                    const PointI& target = spell_pts[static_cast<size_t>(k) % spell_pts.size()];
                    ctx.tap_random(target.x, target.y, 16, 30);
                    ctx.sleep_interruptible(95);
                    if (k % 2 == 1) {
                        cv::Mat cur;
                        if (ctx.capture(cur) && !is_deploy_slot_still_active(cur, sp)) {
                            break;
                        }
                    }
                }
            } else {
                for (int k = 0; k < 14 && !ctx.should_stop(); ++k) {
                    const PointI& target = spell_pts[static_cast<size_t>(k) % spell_pts.size()];
                    ctx.tap_random(target.x, target.y, 16, 30);
                    ctx.sleep_interruptible(100);
                    cv::Mat cur;
                    if (ctx.capture(cur) && !is_deploy_slot_still_active(cur, sp)) {
                        break;
                    }
                }
            }
        };

        if (!spells.empty()) {
            ctx.log_info(kTaskTag,
                         zap_collectors && !zap_pts.empty()
                             ? "投放法术（雷电劈外围采集器 + 推进支援）"
                             : "投放法术支援部队推进");
            for (const auto& sp : spells) {
                if (ctx.should_stop()) return;
                cast_spell_slot(sp);
            }
        }

        // Scroll bottom deploy bar left to deploy any off-screen Spells on the far right, then scroll back
        if (slots.size() >= 11 && !ctx.should_stop()) {
            const auto bar_right = scale_pt(frame, 1120, 626);
            const auto bar_left = scale_pt(frame, 260, 626);
            ctx.swipe(bar_right.x, bar_right.y, bar_left.x, bar_left.y, 320, 10);
            if (ctx.sleep_interruptible(280)) {
                cv::Mat scrolled;
                if (ctx.capture(scrolled) && !scrolled.empty()) {
                    const auto extra_slots = scan_deploy_bar(ctx, scrolled);
                    for (const auto& es : extra_slots) {
                        if (ctx.should_stop()) break;
                        const double ref_x = es.pos.x * 1280.0 / std::max(1, scrolled.cols);
                        if (es.kind == SlotKind::Spell || (es.kind == SlotKind::TroopOrSiege && ref_x >= 720.0)) {
                            cast_spell_slot(es);
                        }
                    }
                }
                ctx.swipe(bar_left.x, bar_left.y, bar_right.x, bar_right.y, 320, 10);
                ctx.sleep_interruptible(280);
            }
        }
    }

    // 3. Trigger each Hero Ability ONCE after delaying >= 6s since drop (never spam-click!)
    if (deploy_heroes && !heroes.empty()) {
        const auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - heroes_dropped_at).count();
        const int wait_ms = std::max(2000, 6000 - static_cast<int>(elapsed_ms));
        if (ctx.sleep_interruptible(wait_ms)) {
            cv::Mat cur;
            const bool have_cur = ctx.capture(cur) && !cur.empty();
            ctx.log_info(kTaskTag, "触发英雄技能（共 " + std::to_string(heroes.size()) + " 名英雄）");
            for (const auto& h : heroes) {
                if (ctx.should_stop()) return;
                if (have_cur && !has_card_alive_hp_bar(cur, h)) {
                    continue;
                }
                ctx.tap_random(h.pos.x, h.pos.y, 4, 28);
                ctx.sleep_interruptible(110);
            }
        }
    }
}

bool click_end_battle_and_confirm(TaskContext& ctx) {
    for (int attempt = 0; attempt < 5 && !ctx.should_stop(); ++attempt) {
        cv::Mat frame;
        if (!ctx.capture(frame) || frame.empty()) {
            ctx.sleep_interruptible(400);
            continue;
        }
        if (GuardTask::detect_screen(ctx, frame) == GuardTask::ScreenState::HomeVillage) {
            return true;
        }

        const OcrResult r = ctx.ocr(frame);
        if (contains_any(r.full_text, {"回营"})) {
            if (ctx.tap_text(frame, "回营", {}, 0.42f, 1200)) {
                continue;
            }
        }

        const bool confirm_modal_open =
            contains_any(r.full_text, {"确定要放弃", "确定要结束", "放弃战斗", "确定要投降"}) ||
            (contains_any(r.full_text, {"取消"}) && contains_any(r.full_text, {"确定", "确认"}));
        if (confirm_modal_open) {
            const RectI confirm_roi = scale_roi(frame, 480, 300, 520, 320);
            if (!ctx.tap_text(frame, "确定", confirm_roi, 0.42f, 1100) &&
                !ctx.tap_text(frame, "确认", confirm_roi, 0.42f, 1100)) {
                const auto ok_pt = scale_pt(frame, 755, 480);
                ctx.tap_random(ok_pt.x, ok_pt.y, 5);
                ctx.sleep_interruptible(1100);
            }
            continue;
        }

        if (contains_any(r.full_text, {"结束战斗", "放弃", "投降", "离战斗结束还有"})) {
            const RectI end_roi = scale_roi(frame, 10, 470, 220, 130);
            if (!ctx.tap_text(frame, "放弃", end_roi, 0.42f, 850) &&
                !ctx.tap_text(frame, "结束战斗", end_roi, 0.42f, 850) &&
                !ctx.tap_text(frame, "投降", end_roi, 0.42f, 850)) {
                if (ctx.matcher().has_template("battle_end")) {
                    ctx.tap_template(frame, "battle_end", 0.78, {}, 850);
                } else {
                    const auto fallback = scale_pt(frame, 92, 540);
                    ctx.tap_random(fallback.x, fallback.y, 4);
                    ctx.sleep_interruptible(850);
                }
            }

            if (ctx.capture(frame) && !frame.empty()) {
                const RectI confirm_roi = scale_roi(frame, 480, 300, 520, 320);
                if (!ctx.tap_text(frame, "确定", confirm_roi, 0.42f, 1000) &&
                    !ctx.tap_text(frame, "确认", confirm_roi, 0.42f, 1000)) {
                    const OcrResult cr = ctx.ocr(frame, scale_roi(frame, 280, 150, 720, 420));
                    if (contains_any(cr.full_text, {"确定要", "放弃", "结束战斗", "取消"})) {
                        const auto ok_pt = scale_pt(frame, 755, 480);
                        ctx.tap_random(ok_pt.x, ok_pt.y, 5);
                        ctx.sleep_interruptible(1000);
                    }
                }
            }
            continue;
        }

        if (contains_any(r.full_text, {"战斗结束", "胜利", "失败", "胜利之星"})) {
            const auto home_fb = scale_pt(frame, 640, 610);
            ctx.tap_random(home_fb.x, home_fb.y, 5);
            ctx.sleep_interruptible(1200);
            continue;
        }

        ctx.sleep_interruptible(600);
    }
    return false;
}

struct BattleSummary {
    int64_t looted_gold = 0;
    int64_t looted_elixir = 0;
    int64_t looted_dark = 0;
    int destr_pct = 0;
    bool win = false;
};

BattleSummary monitor_battle_until_return(TaskContext& ctx,
                                          const EnemyLoot& initial,
                                          int early_return_remain_pct,
                                          int stagnation_sec,
                                          bool stop_at_100_pct) {
    BattleSummary summary;
    const int64_t init_sum = std::max<int64_t>(0, initial.gold) +
                             std::max<int64_t>(0, initial.elixir) +
                             std::max<int64_t>(0, initial.dark);
    EnemyLoot last_rem = initial;
    int last_destr = 0;
    int64_t last_rem_sum = init_sum;
    auto last_progress = std::chrono::steady_clock::now();
    const auto battle_start = std::chrono::steady_clock::now();

    ctx.set_status("战斗监控中");

    while (!ctx.should_stop()) {
        if (!ctx.sleep_interruptible(1200)) {
            break;
        }

        cv::Mat frame;
        if (!ctx.capture(frame) || frame.empty()) {
            continue;
        }

        // Fast template + scoped-ROI check instead of full-frame OCR every 1.2s
        bool is_still_fighting = ctx.matcher().find_template_variants(
            frame, "battle_end", 0.78, scale_roi(frame, 5, 490, 200, 100)).found;
        if (!is_still_fighting) {
            const OcrResult end_btn_ocr = ctx.ocr(frame, scale_roi(frame, 10, 495, 200, 95));
            is_still_fighting = contains_any(end_btn_ocr.full_text, {"结束战斗", "放弃", "投降"});
        }
        if (!is_still_fighting) {
            const OcrResult top_timer_ocr = ctx.ocr(frame, scale_roi(frame, 480, 15, 320, 75));
            is_still_fighting = contains_any(top_timer_ocr.full_text, {"离战斗结束还有"});
        }
        if (!is_still_fighting) {
            const OcrResult ret_btn_ocr = ctx.ocr(frame, scale_roi(frame, 440, 520, 400, 175));
            const OcrResult title_ocr = ctx.ocr(frame, scale_roi(frame, 340, 100, 600, 220));
            const bool has_summary_ui =
                contains_any(ret_btn_ocr.full_text, {"回营"}) ||
                contains_any(title_ocr.full_text, {"战斗结束", "胜利之星奖励", "获得奖励"});
            if (has_summary_ui) {
                ctx.sleep_interruptible(400);
                cv::Mat sum_frame;
                if (!ctx.capture(sum_frame) || sum_frame.empty()) {
                    sum_frame = frame;
                }
                const OcrResult sr = ctx.ocr(sum_frame);
                summary.win = contains_any(sr.full_text, {"胜利"}) || summary.destr_pct >= 50;
                if (auto g = ctx.ocr_number(sum_frame, scale_roi(sum_frame, 420, 290, 220, 50))) {
                    summary.looted_gold = *g;
                }
                if (auto e = ctx.ocr_number(sum_frame, scale_roi(sum_frame, 420, 345, 220, 50))) {
                    summary.looted_elixir = *e;
                }
                if (auto d = ctx.ocr_number(sum_frame, scale_roi(sum_frame, 420, 400, 220, 50))) {
                    summary.looted_dark = *d;
                }
                ctx.tap_text(sum_frame, "回营", {}, 0.45f, 1500);
                break;
            }
        }

        const int destr = read_destruction_pct(ctx, frame);
        if (destr >= 0) {
            summary.destr_pct = std::max(summary.destr_pct, destr);
        }

        const EnemyLoot rem = read_enemy_loot(ctx, frame);
        if (rem.valid) {
            last_rem = rem;
        }

        const int64_t rem_sum = (rem.valid ? (std::max<int64_t>(0, rem.gold) +
                                              std::max<int64_t>(0, rem.elixir) +
                                              std::max<int64_t>(0, rem.dark))
                                           : last_rem_sum);

        if (stop_at_100_pct && summary.destr_pct >= 100) {
            ctx.log_info(kTaskTag, "摧毁率达到 100%，自动回营");
            summary.win = true;
            click_end_battle_and_confirm(ctx);
            break;
        }

        if (init_sum > 0 && early_return_remain_pct > 0) {
            const double remain_pct = (static_cast<double>(rem_sum) / static_cast<double>(init_sum)) * 100.0;
            if (remain_pct < static_cast<double>(early_return_remain_pct)) {
                ctx.log_info(kTaskTag,
                             "敌方剩余资源已低于 " + std::to_string(early_return_remain_pct) + "%，提前回营");
                click_end_battle_and_confirm(ctx);
                break;
            }
        }

        if (destr != last_destr || std::abs(rem_sum - last_rem_sum) > 150) {
            if (destr >= 0) last_destr = destr;
            last_rem_sum = rem_sum;
            last_progress = std::chrono::steady_clock::now();
        } else {
            const auto stuck_sec = std::chrono::duration_cast<std::chrono::seconds>(
                std::chrono::steady_clock::now() - last_progress).count();
            if (stagnation_sec > 0 && stuck_sec >= stagnation_sec) {
                ctx.log_info(kTaskTag,
                             "资源与摧毁率已连续 " + std::to_string(stagnation_sec) + " 秒无变化，提前回营");
                click_end_battle_and_confirm(ctx);
                break;
            }
        }

        const auto total_sec = std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::steady_clock::now() - battle_start).count();
        if (total_sec >= 195) {
            ctx.log_info(kTaskTag, "战斗时间接近上限，点击回营");
            click_end_battle_and_confirm(ctx);
            break;
        }
    }

    if (summary.looted_gold <= 0 && initial.gold >= 0 && last_rem.gold >= 0) {
        summary.looted_gold = std::max<int64_t>(0, initial.gold - last_rem.gold);
    }
    if (summary.looted_elixir <= 0 && initial.elixir >= 0 && last_rem.elixir >= 0) {
        summary.looted_elixir = std::max<int64_t>(0, initial.elixir - last_rem.elixir);
    }
    if (summary.looted_dark <= 0 && initial.dark >= 0 && last_rem.dark >= 0) {
        summary.looted_dark = std::max<int64_t>(0, initial.dark - last_rem.dark);
    }
    if (!summary.win) {
        summary.win = (summary.destr_pct >= 50);
    }

    // Ensure final post-battle "回营" button is dismissed (handle unconfirmed surrender dialog too)
    for (int i = 0; i < 6 && !ctx.should_stop(); ++i) {
        cv::Mat f;
        if (!ctx.capture(f) || f.empty()) break;
        if (GuardTask::detect_screen(ctx, f) == GuardTask::ScreenState::HomeVillage) {
            break;
        }
        const OcrResult post_ocr = ctx.ocr(f);
        if (contains_any(post_ocr.full_text, {"回营"}) &&
            ctx.tap_text(f, "回营", {}, 0.42f, 1200)) {
            continue;
        }
        if (contains_any(post_ocr.full_text, {"确定要放弃", "确定要结束", "放弃战斗", "结束战斗", "放弃"})) {
            click_end_battle_and_confirm(ctx);
            continue;
        }
        ctx.sleep_interruptible(600);
    }

    return summary;
}

bool is_attack_menu_open(TaskContext& ctx, const cv::Mat& frame) {
    if (frame.empty()) {
        return false;
    }
    const RectI atk_tabs_roi = scale_roi(frame, 20, 40, 620, 80);
    if (contains_any(ctx.ocr(frame, atk_tabs_roi).full_text, {"联机模式", "单人模式", "练习模式"})) {
        return true;
    }
    const RectI card_roi = scale_roi(frame, 20, 460, 345, 180);
    return contains_any(ctx.ocr(frame, card_roi).full_text, {"搜索对手", "常规战"});
}

bool try_confirm_army_attack(TaskContext& ctx, cv::Mat& frame, bool* out_empty_army = nullptr) {
    if (out_empty_army) {
        *out_empty_army = false;
    }
    if (frame.empty()) {
        return false;
    }
    if (auto cap = ArmyTask::parse_army_capacity_frame(ctx, frame);
        cap.has_value() && cap->first == 0) {
        ctx.log_warn(kTaskTag,
                     "当前兵营部队为空 (0/" + std::to_string(cap->second) +
                         ")，中止本次搜鱼并关闭军队界面");
        if (out_empty_army) {
            *out_empty_army = true;
        }
        GuardTask::ensure_home(ctx, 4);
        return false;
    }
    const RectI confirm_atk_roi = scale_roi(frame, 950, 610, 305, 95);
    const double atk_green = Matcher::color_ratio_hsv(
        frame, confirm_atk_roi, cv::Scalar(30, 80, 65), cv::Scalar(85, 255, 255));
    if (atk_green < 0.08) {
        ctx.log_warn(kTaskTag, "我的军队界面「进攻」按钮不可用（部队未就绪），中止搜鱼");
        GuardTask::ensure_home(ctx, 4);
        return false;
    }

    auto tap_green_attack = [&](const cv::Mat& f) {
        if (!ctx.tap_text(f, "进攻", confirm_atk_roi, 0.45f, 350)) {
            const auto atk_btn = scale_pt(f, 1100, 668);
            ctx.tap_random(atk_btn.x, atk_btn.y, 5);
            ctx.sleep_interruptible(350);
        }
    };

    tap_green_attack(frame);

    bool retried_tap = false;
    const auto wait_start = std::chrono::steady_clock::now();
    while (!ctx.should_stop()) {
        cv::Mat cur;
        if (ctx.capture(cur) && !cur.empty()) {
            if (is_cloud_screen(ctx, cur) ||
                is_battle_view_loaded(ctx, cur) ||
                !ArmyTask::is_army_window_open_frame(ctx, cur)) {
                frame = std::move(cur);
                return true;
            }
            const auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - wait_start).count();
            if (!retried_tap && elapsed_ms >= 1800) {
                const double still_green = Matcher::color_ratio_hsv(
                    cur, confirm_atk_roi, cv::Scalar(30, 80, 65), cv::Scalar(85, 255, 255));
                if (still_green >= 0.08) {
                    ctx.log_debug(kTaskTag, "我的军队界面未离开，补点一次绿色「进攻」按钮");
                    tap_green_attack(cur);
                    retried_tap = true;
                }
            }
            if (elapsed_ms >= 4500) {
                break;
            }
        }
        if (!ctx.sleep_interruptible(300)) {
            return false;
        }
    }

    ctx.log_warn(kTaskTag, "点击进攻后 4.5 秒仍停留在我的军队界面（可能部队未就绪），中止搜鱼");
    GuardTask::ensure_home(ctx, 4);
    return false;
}

bool enter_multiplayer_match(TaskContext& ctx, bool* out_empty_army = nullptr) {
    if (out_empty_army) {
        *out_empty_army = false;
    }
    cv::Mat frame;
    if (!ctx.capture(frame) || frame.empty()) {
        return false;
    }

    auto is_stage1_ready = [&](const cv::Mat& f) {
        return is_attack_menu_open(ctx, f) ||
               ArmyTask::is_army_window_open_frame(ctx, f) ||
               is_cloud_screen(ctx, f) ||
               is_battle_view_loaded(ctx, f);
    };

    // Stage 1: Open Attack menu from HomeVillage (with retry if first tap missed)
    if (!is_stage1_ready(frame)) {
        const RectI atk_roi = scale_roi(frame, 10, 540, 210, 175);
        for (int attempt = 0; attempt < 2 && !ctx.should_stop(); ++attempt) {
            if (ctx.matcher().find_template_variants(frame, "home_attack", 0.78).found) {
                ctx.tap_template(frame, "home_attack", 0.78, {}, 250);
            } else if (!ctx.tap_text(frame, "战斗", atk_roi, 0.45f, 250) &&
                       !ctx.tap_text(frame, "进攻", atk_roi, 0.45f, 250)) {
                const auto atk_pt = scale_pt(frame, 84, 642);
                ctx.tap_random(atk_pt.x, atk_pt.y, 5);
                ctx.sleep_interruptible(250);
            }
            if (ctx.wait_until(2200, 250, is_stage1_ready, &frame)) {
                break;
            }
            if (!ctx.capture(frame) || frame.empty()) {
                return false;
            }
        }
    }

    if (ctx.should_stop() || frame.empty()) {
        return false;
    }
    if (is_cloud_screen(ctx, frame) || is_battle_view_loaded(ctx, frame)) {
        return true;
    }

    // Stage 2: Click "搜索对手" in Attack menu and wait for "我的军队" or Cloud screen
    if (is_attack_menu_open(ctx, frame) && !ArmyTask::is_army_window_open_frame(ctx, frame)) {
        auto tap_find_match = [&](const cv::Mat& f) {
            auto tm = ctx.matcher().find_template_variants(f, "btn_find_match", 0.78);
            if (tm.found) {
                ctx.tap_random(tm.center_x(), tm.center_y(), 4);
                ctx.sleep_interruptible(250);
                return;
            }
            if (ctx.tap_text(f, "搜索对手", scale_roi(f, 20, 460, 345, 180), 0.45f, 250) ||
                ctx.tap_text(f, "寻找对手", scale_roi(f, 20, 460, 345, 180), 0.45f, 250) ||
                ctx.tap_text(f, "多人游戏", {}, 0.45f, 250)) {
                return;
            }
            const auto fm = scale_pt(f, 190, 535);
            ctx.tap_random(fm.x, fm.y, 5);
            ctx.sleep_interruptible(250);
        };

        auto is_stage2_ready = [&](const cv::Mat& f) {
            return ArmyTask::is_army_window_open_frame(ctx, f) ||
                   is_cloud_screen(ctx, f) ||
                   is_battle_view_loaded(ctx, f);
        };

        tap_find_match(frame);
        if (!ctx.wait_until(1600, 250, is_stage2_ready, &frame)) {
            if (ctx.capture(frame) && !frame.empty() && is_attack_menu_open(ctx, frame)) {
                tap_find_match(frame);
            }
            if (!ctx.wait_until(1600, 250, is_stage2_ready, &frame)) {
                GuardTask::ensure_home(ctx, 4);
                return false;
            }
        }
    }

    if (ctx.should_stop() || frame.empty()) {
        return false;
    }
    if (is_cloud_screen(ctx, frame) || is_battle_view_loaded(ctx, frame)) {
        return true;
    }

    // Stage 3: Confirm green "进攻！" in "我的军队" popup
    if (ArmyTask::is_army_window_open_frame(ctx, frame)) {
        return try_confirm_army_attack(ctx, frame, out_empty_army);
    }

    return false;
}

std::optional<OcrLine> find_ranked_attack_line(TaskContext& ctx, const cv::Mat& frame) {
    if (frame.empty()) {
        return std::nullopt;
    }
    const RectI ranked_card_roi = scale_roi(frame, 380, 440, 355, 200);
    const OcrResult ranked_card_ocr = ctx.ocr(frame, ranked_card_roi);
    if (contains_any(ranked_card_ocr.full_text,
                     {"立即报名", "离开始还有", "未报名", "暂未开放", "即将开始", "进攻已完成", "已完成", "已用完"})) {
        return std::nullopt;
    }
    const RectI ranked_btn_roi = scale_roi(frame, 410, 485, 295, 105);
    const OcrResult ranked_btn_ocr = ctx.ocr(frame, ranked_btn_roi);
    for (const char* kw : {"搜索对手", "开战", "进攻", "战斗"}) {
        for (const auto& line : ranked_btn_ocr.lines) {
            if (line.text.find(kw) != std::string::npos &&
                !contains_any(line.text, {"已完成", "已用完", "剩余"})) {
                return line;
            }
        }
    }
    return std::nullopt;
}

BattleOutcome run_farming_round_impl(TaskContext& ctx, bool* out_empty_army) {
    if (out_empty_army) {
        *out_empty_army = false;
    }
    if (ctx.should_stop()) {
        return BattleOutcome::Aborted;
    }

    const auto profile = ctx.profile();
    const auto& cfg = profile.battle;

    // 1. Check storage-full stop conditions before starting search (all checked storages must reach >= 98%)
    ResourceSnapshot res;
    if (GuardTask::read_home_resources(ctx, res)) {
        ctx.update_resources(res);
        const bool any_stop_rule = cfg.stop_on_gold_full || cfg.stop_on_elixir_full || cfg.stop_on_dark_full;
        if (any_stop_rule) {
            const bool gold_ok = !cfg.stop_on_gold_full || res.gold_pct >= 98;
            const bool elixir_ok = !cfg.stop_on_elixir_full || res.elixir_pct >= 98;
            const bool dark_ok = !cfg.stop_on_dark_full || res.dark_pct >= 98;
            if (gold_ok && elixir_ok && dark_ok) {
                ctx.log_info(kTaskTag, "已勾选的资源仓库均已满仓，按设置停止打鱼");
                return BattleOutcome::StorageFull;
            }
        }
    }

    if (!GuardTask::ensure_home(ctx)) {
        return BattleOutcome::Aborted;
    }

    ctx.set_status("进入搜鱼界面");
    bool empty_army = false;
    if (!enter_multiplayer_match(ctx, &empty_army)) {
        if (out_empty_army) {
            *out_empty_army = empty_army;
        }
        ctx.log_warn(kTaskTag, "未能打开搜索对手界面");
        return BattleOutcome::Aborted;
    }

    int search_count = 0;
    while (!ctx.should_stop()) {
        // 2. Wait through cloud transition with timeout guard
        auto cloud_start = std::chrono::steady_clock::now();
        bool loaded_base = false;
        int non_cloud_streak = 0;
        int stayed_home_or_army_streak = 0;
        bool retried_army_confirm = false;

        while (!ctx.should_stop()) {
            cv::Mat frame;
            if (!ctx.capture(frame) || frame.empty()) {
                ctx.sleep_interruptible(500);
                continue;
            }
            if (is_battle_view_loaded(ctx, frame)) {
                loaded_base = true;
                break;
            }
            if (!is_cloud_screen(ctx, frame)) {
                const bool in_army = ArmyTask::is_army_window_open_frame(ctx, frame);
                if (in_army && !retried_army_confirm) {
                    retried_army_confirm = true;
                    ctx.log_debug(kTaskTag, "搜鱼等待期间检测到仍停留在我的军队界面，自救补点一次「进攻」");
                    bool empty_now = false;
                    if (!try_confirm_army_attack(ctx, frame, &empty_now)) {
                        if (out_empty_army) {
                            *out_empty_army = empty_now;
                        }
                        return BattleOutcome::Aborted;
                    }
                    continue;
                }
                if (in_army ||
                    GuardTask::detect_screen(ctx, frame) == GuardTask::ScreenState::HomeVillage) {
                    ++stayed_home_or_army_streak;
                    if (stayed_home_or_army_streak >= 2) {
                        ctx.log_warn(kTaskTag, "搜鱼等待期间停留在主村庄或军队界面而非飘白云，退出本轮搜鱼");
                        GuardTask::ensure_home(ctx, 4);
                        return BattleOutcome::Aborted;
                    }
                } else {
                    stayed_home_or_army_streak = 0;
                }
                ++non_cloud_streak;
                if (non_cloud_streak >= 8) {
                    ctx.log_warn(kTaskTag, "连续未进入飘白云或侦察界面，安全退出本轮搜鱼");
                    GuardTask::ensure_home(ctx, 4);
                    return BattleOutcome::Aborted;
                }
            } else {
                non_cloud_streak = 0;
                stayed_home_or_army_streak = 0;
            }

            const auto cloud_sec = std::chrono::duration_cast<std::chrono::seconds>(
                std::chrono::steady_clock::now() - cloud_start).count();
            if (cfg.cloud_timeout_sec > 0 && cloud_sec >= cfg.cloud_timeout_sec) {
                ctx.log_warn(kTaskTag,
                             "飘白云已持续 " + std::to_string(cloud_sec) + " 秒，暂停打鱼 " +
                                 std::to_string(cfg.cloud_pause_min) + " 分钟");
                ctx.press_back();
                ctx.sleep_interruptible(1000);
                GuardTask::ensure_home(ctx);
                ctx.set_status("飘云保护暂停中");
                if (cfg.cloud_pause_min > 0) {
                    ctx.sleep_interruptible(cfg.cloud_pause_min * 60 * 1000);
                }
                ctx.reset_activity_timer();
                return BattleOutcome::CloudTimeout;
            }
            ctx.sleep_interruptible(800);
        }

        if (!loaded_base || ctx.should_stop()) {
            return BattleOutcome::Aborted;
        }

        // Wait briefly for HUD numbers to stabilize
        if (!ctx.sleep_interruptible(450)) {
            return BattleOutcome::Aborted;
        }

        cv::Mat frame;
        if (!ctx.capture(frame) || frame.empty()) {
            continue;
        }

        ++search_count;
        ctx.set_status("搜鱼第 " + std::to_string(search_count) + " 次");

        const EnemyLoot loot = read_enemy_loot(ctx, frame);
        const bool is_dead = cfg.dead_base_detect ? detect_dead_base(ctx, frame, loot) : false;

        const bool meets_normal = loot.valid &&
                                  loot.gold >= cfg.min_gold &&
                                  loot.elixir >= cfg.min_elixir &&
                                  loot.dark >= cfg.min_dark;

        const double mult = std::max(1.0, cfg.force_attack_multiplier);
        const bool has_nonzero_min = (cfg.min_gold > 0 || cfg.min_elixir > 0 || cfg.min_dark > 0);
        const bool meets_force = cfg.force_attack_enabled && has_nonzero_min && loot.valid &&
                                 loot.gold >= static_cast<int64_t>(cfg.min_gold * mult) &&
                                 loot.elixir >= static_cast<int64_t>(cfg.min_elixir * mult) &&
                                 loot.dark >= static_cast<int64_t>(cfg.min_dark * mult);

        bool should_attack = false;
        bool use_four_side = false;

        if (cfg.dead_base_detect && is_dead && meets_normal) {
            should_attack = true;
            use_four_side = (cfg.deploy_strategy == "four_side_two_finger");
            ctx.log_info(kTaskTag,
                         "搜鱼第 " + std::to_string(search_count) + " 次发现死鱼！金:" +
                             std::to_string(loot.gold) + " 水:" + std::to_string(loot.elixir) +
                             " 黑:" + std::to_string(loot.dark));
        } else if (meets_force) {
            should_attack = true;
            use_four_side = (cfg.force_deploy_strategy == "four_side_two_finger");
            ctx.log_info(kTaskTag,
                         "搜鱼第 " + std::to_string(search_count) + " 次满足强攻门槛（≥" +
                             std::to_string(mult).substr(0, 3) + "倍）！金:" +
                             std::to_string(loot.gold) + " 水:" + std::to_string(loot.elixir) +
                             " 黑:" + std::to_string(loot.dark));
        } else if (!cfg.dead_base_detect && meets_normal) {
            should_attack = true;
            use_four_side = (cfg.deploy_strategy == "four_side_two_finger");
            ctx.log_info(kTaskTag,
                         "搜鱼第 " + std::to_string(search_count) + " 次满足门槛！金:" +
                             std::to_string(loot.gold) + " 水:" + std::to_string(loot.elixir));
        }

        if (!should_attack) {
            ctx.log_debug(kTaskTag,
                          "搜鱼 #" + std::to_string(search_count) + " 跳过（金:" +
                              std::to_string(loot.gold) + " 水:" + std::to_string(loot.elixir) +
                              " 黑:" + std::to_string(loot.dark) +
                              (is_dead ? " 死鱼" : " 活鱼") + "）");

            if (search_count >= cfg.max_searches_per_round) {
                ctx.log_warn(kTaskTag,
                             "本轮已达最大搜鱼次数上限（" +
                                 std::to_string(cfg.max_searches_per_round) + " 次），结束搜鱼回营");
                click_end_battle_and_confirm(ctx);
                GuardTask::ensure_home(ctx);
                return BattleOutcome::Skipped;
            }

            if (cfg.search_interval_sec > 0) {
                if (!ctx.sleep_interruptible(cfg.search_interval_sec * 1000)) {
                    return BattleOutcome::Aborted;
                }
            }

            auto next_m = ctx.matcher().find_template_variants(
                frame, "btn_next", 0.80, scale_roi(frame, 980, 440, 295, 145));
            bool clicked_next = false;
            if (next_m.found) {
                ctx.tap_random(next_m.center_x(), next_m.center_y(), 4);
                ctx.sleep_interruptible(500);
                clicked_next = true;
            } else {
                clicked_next = ctx.tap_text(
                    frame, "下一个", scale_roi(frame, 980, 440, 290, 145), 0.45f, 500);
            }
            if (!clicked_next) {
                ctx.log_info(kTaskTag, "当前对战模式未显示「下一个」跳过按钮，安全结束侦察并回营");
                click_end_battle_and_confirm(ctx);
                GuardTask::ensure_home(ctx);
                return BattleOutcome::Skipped;
            }
            continue;
        }

        // 3. Execute troop deployment (zoom out first so full playable perimeter is visible)
        zoom_out_battlefield(ctx, frame);
        if (ctx.capture(frame) && !frame.empty()) {
            const auto slots = scan_deploy_bar(ctx, frame);
            int chosen_side = 0;
            if (use_four_side) {
                deploy_four_side_two_finger(ctx, frame, slots);
            } else {
                chosen_side = deploy_random_one_side(ctx, frame, slots);
            }

            deploy_heroes_and_spells(
                ctx, frame, slots, chosen_side,
                cfg.deploy_heroes, cfg.deploy_spells, cfg.zap_collectors);
        }

        // 4. Monitor battle progress until early return or completion
        const BattleSummary summary = monitor_battle_until_return(
            ctx, loot, cfg.early_return_remain_pct, cfg.stagnation_sec, cfg.stop_at_100_pct);

        ctx.add_loot_stats(summary.looted_gold, summary.looted_elixir, summary.looted_dark, summary.win);
        ctx.log_info(kTaskTag,
                     "打鱼战报：金 +" + std::to_string(summary.looted_gold) +
                         " / 水 +" + std::to_string(summary.looted_elixir) +
                         " / 黑 +" + std::to_string(summary.looted_dark) +
                         " · 摧毁率 " + std::to_string(summary.destr_pct) + "%" +
                         (summary.win ? "（胜利）" : "（未胜）"));

        GuardTask::ensure_home(ctx);
        return summary.win ? BattleOutcome::Victory : BattleOutcome::Defeat;
    }

    return BattleOutcome::Aborted;
}

} // namespace

BattleOutcome run_farming_round(TaskContext& ctx) {
    return run_farming_round_impl(ctx, nullptr);
}

bool run_farming_loop(TaskContext& ctx) {
    const auto profile = ctx.profile();
    if (!profile.battle.enabled) {
        return true;
    }

    const int rounds = std::max(1, profile.battle.rounds_per_loop);
    ctx.log_info(kTaskTag, "开始本轮打鱼循环（计划 " + std::to_string(rounds) + " 局）");

    bool refilled_on_empty = false;
    for (int i = 0; i < rounds; ++i) {
        if (ctx.should_stop()) {
            return false;
        }
        if (i > 0) {
            ArmyTask::ensure_army_ready(ctx, false);
        }
        bool empty_army = false;
        BattleOutcome outcome = run_farming_round_impl(ctx, &empty_army);
        if (outcome == BattleOutcome::Aborted && empty_army && !refilled_on_empty && !ctx.should_stop()) {
            refilled_on_empty = true;
            ctx.log_info(kTaskTag, "检测到兵营为空导致搜鱼中止，自动补兵后重试本局");
            ArmyTask::ensure_army_ready(ctx, false);
            outcome = run_farming_round_impl(ctx, nullptr);
        }
        if (outcome == BattleOutcome::StorageFull ||
            outcome == BattleOutcome::CloudTimeout ||
            outcome == BattleOutcome::Aborted) {
            break;
        }
        ctx.sleep_interruptible(1200);
    }

    return true;
}

bool is_ranked_available_frame(TaskContext& ctx, const cv::Mat& frame) {
    return find_ranked_attack_line(ctx, frame).has_value();
}

bool run_ranked_battles(TaskContext& ctx) {
    const auto profile = ctx.profile();
    if (!profile.ranked_war.ranked_enabled || profile.ranked_war.ranked_attacks_per_round <= 0) {
        return true;
    }

    {
        std::lock_guard<std::mutex> lock(g_ranked_mutex);
        const auto it = g_ranked_cooldown_until.find(ctx.vm_id());
        if (it != g_ranked_cooldown_until.end() &&
            std::chrono::steady_clock::now() < it->second) {
            ctx.log_debug(kTaskTag, "排位赛处于不可用冷却期内，跳过打开进攻菜单");
            return true;
        }
    }

    const int count = profile.ranked_war.ranked_attacks_per_round;
    ctx.set_status("排位战进攻中");
    ctx.log_info(kTaskTag, "开始执行排位战（计划 " + std::to_string(count) + " 场）");

    for (int i = 0; i < count; ++i) {
        if (ctx.should_stop()) {
            return false;
        }
        if (i > 0) {
            ArmyTask::ensure_army_ready(ctx, false);
        }
        if (!GuardTask::ensure_home(ctx)) {
            return false;
        }

        cv::Mat frame;
        if (!ctx.capture(frame) || frame.empty()) {
            return false;
        }

        const RectI atk_roi = scale_roi(frame, 10, 540, 210, 175);
        if (ctx.matcher().find_template_variants(
                frame, "home_attack", 0.80, scale_roi(frame, 10, 560, 160, 150)).found) {
            ctx.tap_template(frame, "home_attack", 0.80, scale_roi(frame, 10, 560, 160, 150), 700);
        } else if (!ctx.tap_text(frame, "战斗", atk_roi, 0.45f, 700) &&
                   !ctx.tap_text(frame, "进攻", atk_roi, 0.45f, 700)) {
            const auto atk = scale_pt(frame, 85, 635);
            ctx.tap_random(atk.x, atk.y, 5);
            ctx.sleep_interruptible(750);
        }

        if (!ctx.capture(frame) || frame.empty()) {
            return false;
        }

        auto ranked_btn = find_ranked_attack_line(ctx, frame);
        if (!ranked_btn.has_value()) {
            {
                std::lock_guard<std::mutex> lock(g_ranked_mutex);
                g_ranked_cooldown_until[ctx.vm_id()] =
                    std::chrono::steady_clock::now() + std::chrono::minutes(20);
            }
            ctx.log_info(kTaskTag, "当前未处于排位赛可用状态，跳过本轮排位战（20 分钟后再检查）");
            GuardTask::ensure_home(ctx);
            return true;
        }

        {
            std::lock_guard<std::mutex> lock(g_ranked_mutex);
            g_ranked_cooldown_until.erase(ctx.vm_id());
        }

        if (i == 0 && !ArmyTask::is_army_full(ctx)) {
            GuardTask::ensure_home(ctx);
            ArmyTask::ensure_army_ready(ctx, false);
            if (!GuardTask::ensure_home(ctx) || !ctx.capture(frame) || frame.empty()) {
                return false;
            }
            if (!ctx.tap_text(frame, "战斗", atk_roi, 0.45f, 700) &&
                !ctx.tap_text(frame, "进攻", atk_roi, 0.45f, 700)) {
                const auto atk = scale_pt(frame, 85, 635);
                ctx.tap_random(atk.x, atk.y, 5);
                ctx.sleep_interruptible(750);
            }
            if (!ctx.capture(frame) || frame.empty()) {
                return false;
            }
            ranked_btn = find_ranked_attack_line(ctx, frame);
            if (!ranked_btn.has_value()) {
                GuardTask::ensure_home(ctx);
                return false;
            }
        }

        ctx.tap_random(ranked_btn->x + ranked_btn->w / 2, ranked_btn->y + ranked_btn->h / 2, 4);
        ctx.sleep_interruptible(900);

        // Wait for ranked battle screen
        bool loaded = false;
        for (int w = 0; w < 25 && !ctx.should_stop(); ++w) {
            if (ctx.capture(frame) && is_battle_view_loaded(ctx, frame)) {
                loaded = true;
                break;
            }
            ctx.sleep_interruptible(1000);
        }
        if (!loaded) {
            GuardTask::ensure_home(ctx);
            continue;
        }

        zoom_out_battlefield(ctx, frame);
        ctx.capture(frame);
        const EnemyLoot loot = read_enemy_loot(ctx, frame);
        const auto slots = scan_deploy_bar(ctx, frame);
        const int side = deploy_random_one_side(ctx, frame, slots);
        deploy_heroes_and_spells(
            ctx, frame, slots, side,
            profile.battle.deploy_heroes, profile.battle.deploy_spells, false);

        const BattleSummary summary = monitor_battle_until_return(
            ctx, loot,
            profile.battle.early_return_remain_pct,
            profile.battle.stagnation_sec,
            profile.battle.stop_at_100_pct);

        ctx.add_ranked_battle(summary.win);
        ctx.log_info(kTaskTag,
                     "排位战第 " + std::to_string(i + 1) + " 场结束，摧毁率 " +
                         std::to_string(summary.destr_pct) + "%" +
                         (summary.win ? "（胜利）" : "（未胜）"));
        GuardTask::ensure_home(ctx);
    }

    return true;
}

bool run_clan_war_tasks(TaskContext& ctx) {
    const auto profile = ctx.profile();
    if (!profile.ranked_war.war_attack_enabled && !profile.ranked_war.war_auto_start) {
        return true;
    }

    if (!GuardTask::ensure_home(ctx)) {
        return false;
    }

    cv::Mat frame;
    if (!ctx.capture(frame) || frame.empty()) {
        return false;
    }

    ctx.set_status("检查部落战状态");
    if (ctx.matcher().has_template("btn_clan_war")) {
        ctx.tap_template(frame, "btn_clan_war", 0.78, {}, 900);
    } else {
        const auto war_btn = scale_pt(frame, 64, 468);
        ctx.tap_random(war_btn.x, war_btn.y, 5);
        ctx.sleep_interruptible(900);
    }

    if (!ctx.capture(frame) || frame.empty()) {
        return false;
    }

    const OcrResult war_ocr = ctx.ocr(frame);
    const std::string& full = war_ocr.full_text;

    // 1. Not in war -> auto-start war if enabled
    if (contains_any(full, {"开始部落战", "开启部落战", "部落对战搜索"})) {
        if (profile.ranked_war.war_auto_start) {
            ctx.log_info(kTaskTag, "检测到当前未在部落战，正在自动发起部落战");
            if (ctx.tap_text(frame, "开始部落战", {}, 0.45f, 800) ||
                ctx.tap_text(frame, "开启部落战", {}, 0.45f, 800)) {
                if (ctx.capture(frame) && !frame.empty()) {
                    ctx.tap_text(frame, "继续", {}, 0.45f, 700);
                }
                if (ctx.capture(frame) && !frame.empty()) {
                    ctx.tap_text(frame, "开始对战", {}, 0.45f, 800);
                    ctx.tap_text(frame, "开始搜索", {}, 0.45f, 800);
                }
            }
        }
        GuardTask::ensure_home(ctx);
        return true;
    }

    // 2. Preparation day -> nothing to attack yet
    if (contains_any(full, {"准备日", "准备中"})) {
        ctx.log_debug(kTaskTag, "当前为部落战准备日，暂不出战");
        GuardTask::ensure_home(ctx);
        return true;
    }

    // 3. Battle day -> check remaining attacks and execute
    if (profile.ranked_war.war_attack_enabled && contains_any(full, {"战斗日", "剩余", "进攻"})) {
        const bool is_second_attack = contains_any(full, {"1/2", "剩余1次", "剩余 1"});
        const bool no_attacks_left = contains_any(full, {"0/2", "剩余0次", "已用完"});
        if (no_attacks_left) {
            ctx.log_debug(kTaskTag, "本次部落战攻击次数已用完");
            GuardTask::ensure_home(ctx);
            return true;
        }

        ArmyTask::ensure_army_ready(ctx, false);

        // Re-open war map if army check closed it
        if (ctx.capture(frame) && !contains_any(ctx.ocr(frame).full_text, {"战斗日", "部落战"})) {
            const auto war_btn = scale_pt(frame, 64, 468);
            ctx.tap_random(war_btn.x, war_btn.y, 5);
            ctx.sleep_interruptible(900);
        }

        bool target_selected = false;
        if (is_second_attack && profile.ranked_war.war_second_attack_bottom_up) {
            ctx.log_info(kTaskTag, "部落战第二刀：按策略从最后一名往上查找未满星目标");
            // Scroll down to bottom ranks of war map
            for (int s = 0; s < 3 && !ctx.should_stop(); ++s) {
                const auto p1 = scale_pt(frame, 950, 560);
                const auto p2 = scale_pt(frame, 950, 180);
                ctx.swipe(p1.x, p1.y, p2.x, p2.y, 320, 14);
                ctx.sleep_interruptible(400);
            }
            // Scan upward from bottom rank to find an attackable base
            for (int step = 0; step < 5 && !ctx.should_stop(); ++step) {
                if (!ctx.capture(frame) || frame.empty()) break;
                const RectI enemy_half = scale_roi(frame, 640, 120, 620, 480);
                OcrResult er = ctx.ocr(frame, enemy_half);
                std::sort(er.lines.begin(), er.lines.end(), [](const OcrLine& a, const OcrLine& b) {
                    return a.y > b.y; // bottom-up
                });
                for (const auto& line : er.lines) {
                    if (OcrEngine::parse_integer(line.text).has_value() ||
                        contains_any(line.text, {"未攻击", "进攻"})) {
                        ctx.tap_random(line.x + line.w / 2, line.y + line.h / 2, 5);
                        ctx.sleep_interruptible(600);
                        cv::Mat pop;
                        if (ctx.capture(pop) && ctx.tap_text(pop, "进攻", {}, 0.45f, 800)) {
                            target_selected = true;
                            break;
                        }
                    }
                }
                if (target_selected) break;
                const auto p1 = scale_pt(frame, 950, 220);
                const auto p2 = scale_pt(frame, 950, 520);
                ctx.swipe(p1.x, p1.y, p2.x, p2.y, 320, 14);
                ctx.sleep_interruptible(400);
            }
        } else {
            // First attack: try recommended target or visible "进攻" button
            if (ctx.capture(frame) &&
                (ctx.tap_text(frame, "推荐目标", {}, 0.45f, 700) ||
                 ctx.tap_text(frame, "进攻", scale_roi(frame, 640, 120, 620, 500), 0.45f, 700))) {
                cv::Mat pop;
                if (ctx.capture(pop)) {
                    ctx.tap_text(pop, "进攻", {}, 0.45f, 800);
                }
                target_selected = true;
            }
        }

        if (target_selected) {
            if (ctx.capture(frame) && !frame.empty()) {
                ctx.tap_text(frame, "开始进攻", {}, 0.45f, 900);
            }
            bool loaded = false;
            for (int w = 0; w < 15 && !ctx.should_stop(); ++w) {
                if (ctx.capture(frame) && is_battle_view_loaded(ctx, frame)) {
                    loaded = true;
                    break;
                }
                ctx.sleep_interruptible(800);
            }
            if (loaded) {
                zoom_out_battlefield(ctx, frame);
                ctx.capture(frame);
                const EnemyLoot loot = read_enemy_loot(ctx, frame);
                const auto slots = scan_deploy_bar(ctx, frame);
                const int side = deploy_random_one_side(ctx, frame, slots);
                deploy_heroes_and_spells(
                    ctx, frame, slots, side,
                    profile.battle.deploy_heroes, profile.battle.deploy_spells, false);

                const BattleSummary summary = monitor_battle_until_return(
                    ctx, loot,
                    0, // Do not early-return on war attacks just for loot
                    profile.battle.stagnation_sec,
                    profile.battle.stop_at_100_pct);

                ctx.add_war_battle(summary.win);
                ctx.log_info(kTaskTag,
                             "部落战进攻结束，摧毁率 " + std::to_string(summary.destr_pct) + "%" +
                                 (summary.win ? "（胜利）" : "（未胜）"));
            }
        }
    }

    GuardTask::ensure_home(ctx);
    return true;
}

EnemyLootInfo parse_enemy_loot_frame(TaskContext& ctx, const cv::Mat& frame) {
    const EnemyLoot loot = read_enemy_loot(ctx, frame);
    return EnemyLootInfo{loot.gold, loot.elixir, loot.dark, loot.valid};
}

int count_deploy_slots_frame(TaskContext& ctx, const cv::Mat& frame) {
    return static_cast<int>(scan_deploy_bar(ctx, frame).size());
}

std::pair<int, int> count_deploy_roles_frame(TaskContext& ctx, const cv::Mat& frame) {
    const auto slots = scan_deploy_bar(ctx, frame);
    int heroes = 0;
    int spells = 0;
    for (const auto& s : slots) {
        if (s.kind == SlotKind::Hero) ++heroes;
        else if (s.kind == SlotKind::Spell) ++spells;
    }
    return {heroes, spells};
}

} // namespace BattleTask
} // namespace coca
