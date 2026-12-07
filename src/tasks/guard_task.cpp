#include "tasks/tasks.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include <opencv2/imgproc.hpp>

namespace coca {
namespace GuardTask {

namespace {

constexpr const char* kTaskTag = "保活";

// Scale a 1280x720 reference rectangle to actual frame dimensions.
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

bool is_reward_opening_scene(TaskContext& ctx, const cv::Mat& frame, const OcrResult& full_ocr) {
    if (frame.empty() || full_ocr.lines.size() > 6) {
        return false;
    }
    const cv::Scalar mean_bgr = cv::mean(frame);
    const double brightness = (mean_bgr[0] + mean_bgr[1] + mean_bgr[2]) / 3.0;
    if (brightness < 25.0 || brightness > 210.0) {
        return false; // Black screen or cloud transition
    }
    // Reject HomeVillage HUD if green '+' gem button is present at top-right
    const RectI home_plus_roi = scale_roi(frame, 1055, 165, 55, 55);
    if (Matcher::color_ratio_hsv(frame, home_plus_roi,
                                 cv::Scalar(35, 110, 90), cv::Scalar(85, 255, 255)) > 0.15) {
        return false;
    }
    // Dedicated bottom-right "跳过" corner check
    const OcrResult skip_ocr = ctx.ocr(frame, scale_roi(frame, 1080, 595, 195, 115));
    if (contains_any(skip_ocr.full_text, {"跳过"})) {
        return true;
    }
    if (full_ocr.lines.size() > 4) {
        return false;
    }
    // Top-center "点击！" prompt check
    const OcrResult tap_ocr = ctx.ocr(frame, scale_roi(frame, 480, 110, 320, 120));
    if (contains_any(tap_ocr.full_text, {"点击"})) {
        return true;
    }
    if (is_season_piggy_bank_scene(frame) || is_normal_chest_scene(frame)) {
        return true;
    }
    // Bottom-center 4/5-slot rolling-pin/hammer progress pill on zero-text mid-animation frames
    const RectI pill_roi = scale_roi(frame, 480, 565, 320, 82);
    const double gold_ratio = Matcher::color_ratio_hsv(
        frame, pill_roi, cv::Scalar(14, 90, 110), cv::Scalar(38, 255, 255));
    if (gold_ratio < 0.02 || gold_ratio > 0.65) {
        return false;
    }
    const cv::Mat pill_crop = Matcher::crop_roi(frame, pill_roi);
    if (pill_crop.empty()) {
        return false;
    }
    cv::Mat pill_hsv;
    cv::cvtColor(pill_crop, pill_hsv, cv::COLOR_BGR2HSV);
    int dark_px = 0;
    const int total_px = pill_hsv.rows * pill_hsv.cols;
    for (int y = 0; y < pill_hsv.rows; ++y) {
        const cv::Vec3b* row = pill_hsv.ptr<cv::Vec3b>(y);
        for (int x = 0; x < pill_hsv.cols; ++x) {
            if (row[x][2] <= 95) {
                ++dark_px;
            }
        }
    }
    const double dark_ratio = total_px > 0 ? (static_cast<double>(dark_px) / static_cast<double>(total_px)) : 0.0;
    return dark_ratio >= 0.25;
}

std::optional<OcrLine> find_line_any(const OcrResult& res,
                                     const std::vector<std::string>& keywords,
                                     float min_conf = 0.45f,
                                     bool button_only = false) {
    // Pass 1: exact text match first (highest precision)
    for (const auto& kw : keywords) {
        for (const auto& line : res.lines) {
            if (line.confidence >= min_conf && line.text == kw) {
                return line;
            }
        }
    }
    // Pass 2: substring match (if button_only, reject titles/questions/sentences)
    for (const auto& kw : keywords) {
        for (const auto& line : res.lines) {
            if (line.confidence < min_conf || line.text.find(kw) == std::string::npos) {
                continue;
            }
            if (button_only) {
                if (line.text.find("？") != std::string::npos ||
                    line.text.find('?') != std::string::npos ||
                    line.text.find("吗") != std::string::npos ||
                    line.text.find("升级") != std::string::npos ||
                    line.text.size() > kw.size() + 6) {
                    continue;
                }
            }
            return line;
        }
    }
    return std::nullopt;
}

bool tap_ocr_line(TaskContext& ctx, const OcrLine& line, int wait_ms = 500) {
    const int cx = line.x + line.w / 2;
    const int cy = line.y + line.h / 2;
    if (!ctx.tap_random(cx, cy, 4)) {
        return false;
    }
    if (wait_ms > 0) {
        ctx.sleep_interruptible(wait_ms);
    }
    return true;
}

// Per-VM guard tracking state (black screen onset, launch grace timer & last gentle zoom timestamp)
struct VmGuardRuntime {
    bool in_black_screen = false;
    std::chrono::steady_clock::time_point black_start{};
    std::chrono::steady_clock::time_point last_zoom_out{};
    std::chrono::steady_clock::time_point last_launch_time{};
    int disconnect_retry_count = 0;
    std::chrono::steady_clock::time_point last_disconnect_time{};
};

std::mutex g_guard_mutex;
std::map<int, VmGuardRuntime> g_guard_runtime;

int record_disconnect_retry(int vm_id) {
    std::lock_guard<std::mutex> lock(g_guard_mutex);
    auto& rt = g_guard_runtime[vm_id];
    const auto now = std::chrono::steady_clock::now();
    if (rt.last_disconnect_time.time_since_epoch().count() == 0 ||
        std::chrono::duration_cast<std::chrono::seconds>(now - rt.last_disconnect_time).count() > 90) {
        rt.disconnect_retry_count = 1;
    } else {
        ++rt.disconnect_retry_count;
    }
    rt.last_disconnect_time = now;
    return rt.disconnect_retry_count;
}

void reset_disconnect_counter(int vm_id) {
    std::lock_guard<std::mutex> lock(g_guard_mutex);
    auto& rt = g_guard_runtime[vm_id];
    rt.disconnect_retry_count = 0;
    rt.last_disconnect_time = {};
}

bool should_zoom_out_now(int vm_id) {
    std::lock_guard<std::mutex> lock(g_guard_mutex);
    auto& rt = g_guard_runtime[vm_id];
    const auto now = std::chrono::steady_clock::now();
    if (rt.last_zoom_out.time_since_epoch().count() == 0 ||
        std::chrono::duration_cast<std::chrono::seconds>(now - rt.last_zoom_out).count() >= 120) {
        rt.last_zoom_out = now;
        return true;
    }
    return false;
}

void update_black_screen_tracker(int vm_id, bool is_black, int& out_black_seconds) {
    std::lock_guard<std::mutex> lock(g_guard_mutex);
    auto& rt = g_guard_runtime[vm_id];
    const auto now = std::chrono::steady_clock::now();
    if (!is_black) {
        rt.in_black_screen = false;
        out_black_seconds = 0;
        return;
    }
    if (!rt.in_black_screen) {
        rt.in_black_screen = true;
        rt.black_start = now;
        out_black_seconds = 0;
    } else {
        out_black_seconds = static_cast<int>(
            std::chrono::duration_cast<std::chrono::seconds>(now - rt.black_start).count());
    }
}

void reset_black_screen_tracker(int vm_id) {
    std::lock_guard<std::mutex> lock(g_guard_mutex);
    auto& rt = g_guard_runtime[vm_id];
    rt.in_black_screen = false;
}

void mark_game_launched(int vm_id) {
    std::lock_guard<std::mutex> lock(g_guard_mutex);
    g_guard_runtime[vm_id].last_launch_time = std::chrono::steady_clock::now();
}

bool in_launch_grace_period(int vm_id, int grace_seconds = 45) {
    std::lock_guard<std::mutex> lock(g_guard_mutex);
    const auto& rt = g_guard_runtime[vm_id];
    if (rt.last_launch_time.time_since_epoch().count() == 0) {
        return false;
    }
    const auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::steady_clock::now() - rt.last_launch_time).count();
    return elapsed < grace_seconds;
}

bool is_game_process_running(TaskContext& ctx) {
    const auto settings = ctx.app_settings();
    if (ctx.mumu().is_app_running(ctx.vm_id(), settings.package_name)) {
        return true;
    }
    if (ctx.adb().is_app_running(ctx.adb_host(), ctx.adb_port(), settings.package_name)) {
        return true;
    }
    return false;
}

// Estimates fill percentage (0..100) by scanning contiguously right-to-left along the clean
// digit-free bottom strip of a CoC resource bar. CoC bars fill right-to-left starting ~18px
// (at 1280px width) behind the right resource icon.
int estimate_bar_fill_pct(const cv::Mat& frame,
                          const RectI& bar_roi,
                          const cv::Scalar& lower_hsv,
                          const cv::Scalar& upper_hsv,
                          double hidden_right_1280 = 18.0) {
    cv::Mat crop = Matcher::crop_roi(frame, bar_roi);
    if (crop.empty() || crop.cols < 8 || crop.rows < 2) {
        return -1;
    }
    cv::Mat hsv;
    cv::cvtColor(crop, hsv, cv::COLOR_BGR2HSV);
    cv::Mat mask;
    cv::inRange(hsv, lower_hsv, upper_hsv, mask);

    const int min_col_hits = std::max(1, mask.rows / 2);
    const double sx = static_cast<double>(frame.cols) / 1280.0;
    const int max_gap = std::max(2, static_cast<int>(std::lround(3.0 * sx)));

    int gap = 0;
    int last_ok = mask.cols;
    bool seen_any = false;
    for (int col = mask.cols - 1; col >= 0; --col) {
        int hits = 0;
        for (int row = 0; row < mask.rows; ++row) {
            if (mask.at<unsigned char>(row, col) > 0) {
                ++hits;
            }
        }
        if (hits >= min_col_hits) {
            seen_any = true;
            last_ok = col;
            gap = 0;
        } else {
            ++gap;
            if (gap > max_gap) {
                break;
            }
        }
    }

    if (!seen_any) {
        return 0;
    }

    const double hidden_px = std::max(0.0, hidden_right_1280 * sx);
    const double filled = static_cast<double>(mask.cols - last_ok) + hidden_px;
    const double total = static_cast<double>(mask.cols) + hidden_px;
    const int pct = static_cast<int>(std::lround((filled / total) * 100.0));
    return std::clamp(pct, 0, 100);
}

std::optional<int64_t> parse_fraction_pair(const std::string& text, int& out_first, int& out_second) {
    // Parse "free/total" like "2/6" or "0 / 5"
    std::string digits;
    std::vector<int> nums;
    for (char c : text) {
        if (c >= '0' && c <= '9') {
            digits.push_back(c);
        } else {
            if (!digits.empty()) {
                try {
                    nums.push_back(std::stoi(digits));
                } catch (...) {
                }
                digits.clear();
            }
        }
    }
    if (!digits.empty()) {
        try {
            nums.push_back(std::stoi(digits));
        } catch (...) {
        }
    }
    if (nums.size() >= 2 && nums[1] > 0 && nums[1] <= 10 && nums[0] >= 0 && nums[0] <= nums[1]) {
        out_first = nums[0];
        out_second = nums[1];
        return nums[0];
    }
    return std::nullopt;
}

bool restart_game_app(TaskContext& ctx, const std::string& reason) {
    const auto settings = ctx.app_settings();
    ctx.set_status("正在重启游戏");
    ctx.log_warn(kTaskTag, reason + "，正在重启《部落冲突》");
    mark_game_launched(ctx.vm_id());

    bool ok = ctx.adb().restart_app(ctx.adb_host(), ctx.adb_port(), settings.package_name, 1800);
    if (!ok) {
        ctx.mumu().stop_app(ctx.vm_id(), settings.package_name);
        ctx.sleep_interruptible(1500);
        ok = ctx.mumu().launch_app(ctx.vm_id(), settings.package_name);
    }
    mark_game_launched(ctx.vm_id());
    ctx.reset_activity_timer();
    reset_black_screen_tracker(ctx.vm_id());
    ctx.sleep_interruptible(10000);
    return ok;
}

ScreenState detect_screen_impl(TaskContext& ctx, const cv::Mat& frame, OcrResult* out_full_ocr) {
    if (frame.empty() || Matcher::is_black_screen(frame, 8.0)) {
        return ScreenState::CrashOrBlack;
    }

    // 0. 0ms pixel fast-paths for Tencent Payment Sheet & Event Center
    if (is_tencent_payment_sheet(frame)) {
        return ScreenState::PopupOverlay;
    }
    if (is_tencent_event_center(frame)) {
        return ScreenState::PopupOverlay;
    }

    // 1. Optional template fast-paths (ROI-scoped, with _fb1/_fb2 variants)
    const RectI kick_roi = (frame.cols >= 1000) ? scale_roi(frame, 220, 200, 840, 260) : RectI{};
    if (ctx.matcher().find_template_variants(frame, "kick_dialog", 0.80, kick_roi).found) {
        return ScreenState::KickedByOtherDevice;
    }
    if (ctx.matcher().find_template_variants(frame, "reconnect_btn", 0.84).found) {
        return ScreenState::Disconnected;
    }
    if (ctx.matcher().find_template_variants(frame, "popup_close", 0.82).found) {
        return ScreenState::PopupOverlay;
    }
    if (ctx.matcher().find_template_variants(
            frame, "battle_end", 0.82, scale_roi(frame, 5, 490, 200, 100)).found) {
        return ScreenState::BattleScreen;
    }
    if (ctx.matcher().find_template_variants(
            frame, "clan_chat_open", 0.82, scale_roi(frame, 440, 280, 340, 170)).found) {
        return ScreenState::ClanChat;
    }
    if (ctx.matcher().find_template_variants(
            frame, "army_window", 0.84, scale_roi(frame, 140, 40, 240, 75)).found) {
        return ScreenState::PopupOverlay;
    }
    if (ctx.matcher().find_template_variants(
            frame, "btn_find_match", 0.84, scale_roi(frame, 40, 470, 320, 110)).found) {
        return ScreenState::PopupOverlay;
    }
    const bool has_home_attack = ctx.matcher().find_template_variants(
        frame, "home_attack", 0.78, scale_roi(frame, 10, 560, 160, 150)).found;
    if (!has_home_attack && (is_season_piggy_bank_scene(frame) || is_normal_chest_scene(frame))) {
        return ScreenState::PopupOverlay;
    }

    // 2. OCR-first classification (single full-frame pass, cached for downstream close_popups_impl)
    const OcrResult ocr_res = ctx.ocr(frame);
    if (out_full_ocr) {
        *out_full_ocr = ocr_res;
    }
    const std::string& full = ocr_res.full_text;

    if (contains_any(full, {"已在另一台设备登录", "另一台设备", "另一个设备", "正在连接这个村庄", "被顶号", "同时登录"})) {
        return ScreenState::KickedByOtherDevice;
    }

    if (contains_any(full, {"服务器维护", "维护中", "正在维护", "版本更新", "前往更新"})) {
        return ScreenState::Maintenance;
    }

    if (contains_any(full, {"连接已断开", "连接中断", "与服务器失去连接", "失去连接",
                            "请检查您的网络连接", "请检查网络连接",
                            "无法连接", "网络错误", "连接超时", "登录超时",
                            "重新载入游戏", "重新载入", "重新连接", "还在吗", "您已断开连接"})) {
        return ScreenState::Disconnected;
    }

    if (contains_any(full, {"选择支付方式", "微信支付", "QQ钱包支付", "腾讯充值"})) {
        return ScreenState::PopupOverlay;
    }
    if (is_tencent_event_center(frame, full)) {
        return ScreenState::PopupOverlay;
    }

    if (contains_any(full, {"正在加载", "加载中", "载入中", "正在连接", "正在下载",
                            "SUPERCELL", "Supercell", "健康游戏忠告", "抵制不良游戏",
                            "适度游戏益脑", "适龄提示", "腾讯游戏", "小贴士", "出版物号"})) {
        return ScreenState::Loading;
    }

    // Centered "请求增援" confirmation modal ("取消" / "发送") sits on top of War map / HomeVillage
    if (contains_any(full, {"请求增援"}) && contains_any(full, {"取消", "发送"}) &&
        !contains_any(full, {"部落聊天", "部落消息", "在线"})) {
        return ScreenState::PopupOverlay;
    }

    // Open chat drawer on any tab, incl. the wider "聊天群组" drawer whose text ("取消"/"活动"/...) would
    // otherwise be mistaken for a generic popup and "closed" with the Back key forever.
    if (DonateTask::find_chat_drawer_handle(frame).has_value()) {
        return ScreenState::ClanChat;
    }

    // Battle / Scout / Post-battle summary / War map "回营" (never match generic "剩余时间" used in menus)
    if (contains_any(full, {"结束战斗", "放弃", "下一个", "寻找下一个对手", "投降", "放弃战斗", "摧毁率", "离战斗结束还有", "回营"})) {
        return ScreenState::BattleScreen;
    }

    // Clan chat overlay keywords
    if (contains_any(full, {"部落聊天", "部落消息", "钉选", "请求增援", "发送消息"}) ||
        (!find_top_right_red_close_x(frame).has_value() &&
         contains_any(full, {"增援"}) &&
         !contains_any(full, {"进攻", "商店", "战斗", "令牌奖励", "月度挑战", "猪猪资源箱", "奖励之路", "特权", "宝石增援"}))) {
        return ScreenState::ClanChat;
    }

    // Army / War / Lab / Builder Drawer / League / Shop / Delegation / Attack Menu / Notice overlays
    if (contains_any(full, {"训练部队", "配制法术", "攻城机器", "快速训练", "超级部队",
                            "我的军队", "已保存的配置", "强化军队", "强化英雄", "选择英雄",
                            "联机模式", "单人模式", "练习模式", "常规战", "搜索对手", "编辑军队",
                            "排位战", "胜利之星", "胜利之星奖励", "已收到胜利之星", "运送到您的宝库", "运送到铁匠铺", "进攻已完成",
                            "村民的委托", "这就办",
                            "部落竞赛",
                            "魔法远征", "开始试炼", "魔法雕像", "本关挑战",
                            "泰坦冲突赛季", "令牌奖励", "月度挑战", "猪猪资源箱", "奖励之路", "特权",
                            "正在升级中", "立即完成升级", "建筑和英雄", "军队升级", "英雄装备", "英雄战宠",
                            "排队建造", "排队建造未激活", "推荐升级", "建议升级", "其他升级",
                            "精制阶段", "防御概况", "英雄猎台", "火焰喷射", "钩索", "蛋糕投掷", "火热蜡烛",
                            "工人空闲中", "需要17级实验室", "部落对战联赛", "去看看",
                            "联赛概况", "顶级玩家", "顶级部落", "联赛奖励", "每周上限", "战争日志",
                            "礼包", "皮肤礼包", "月度礼包", "双周礼包", "每日礼包", "热卖",
                            "点击！", "点击!", "跳过", "打开宝箱",
                            "普通宝箱", "稀有宝箱", "史诗宝箱", "传奇宝箱", "宝箱",
                            "魔法点心", "魔法零食", "部落城堡蛋糕", "建筑工人点心", "训练点心", "饼干",
                            "点击继续", "恭喜获得", "获得奖励", "全部领取", "放入临时仓库", "打开下一个", "下一个宝箱",
                            "公告", "活动", "每日精选", "每周精选", "更换外观", "突袭奖章", "月度令牌", "部落战", "部落都城",
                            "英雄征程", "英雄任务", "挑战进度",
                            "欢迎回来", "炼金术士", "可转换的资源数量上限", "加速研究", "铸币坊", "都城币", "仓库已满", "空闲中",
                            "删除模式关闭", "移除全部", "整体移动", "只显示城墙", "侦察模式", "截图模式", "稍后完成",
                            "我知道了", "知道了", "确认", "确定", "取消", "关闭", "同意", "继续"})) {
        return ScreenState::PopupOverlay;
    }

    // Scoped left-drawer delegation check ("报告首领" appears on grass at bottom-right in HomeVillage)
    const RectI delegation_roi = scale_roi(frame, 0, 80, 520, 560);
    if (contains_any(ctx.ocr(frame, delegation_roi).full_text, {"报告首领"})) {
        return ScreenState::PopupOverlay;
    }

    // Attack menu panel sits on left half (0..750) while right HUD still shows resources; check its header specifically
    const RectI atk_tabs_roi = scale_roi(frame, 20, 40, 620, 80);
    if (contains_any(ctx.ocr(frame, atk_tabs_roi).full_text, {"联机模式", "单人模式", "练习模式"})) {
        return ScreenState::PopupOverlay;
    }

    // Open chat drawer fallback (catches Public/Recruitment chat where Clan keywords are absent)
    const RectI chat_collapse_roi = scale_roi(frame, 495, 310, 65, 102);
    if (Matcher::color_ratio_hsv(frame, chat_collapse_roi,
                                 cv::Scalar(10, 140, 150), cv::Scalar(28, 255, 255)) > 0.22) {
        return ScreenState::ClanChat;
    }

    // Treasure Chest / 2-star Snack / 5-star Cookie Box opening & mid-animation frames
    if (is_reward_opening_scene(ctx, frame, ocr_res)) {
        return ScreenState::PopupOverlay;
    }

    // Home village detection (ROI-scoped templates or HUD keywords)
    if (ctx.matcher().find_template_variants(
            frame, "home_attack", 0.80, scale_roi(frame, 10, 560, 160, 150)).found) {
        return ScreenState::HomeVillage;
    }

    const RectI attack_roi = scale_roi(frame, 10, 540, 210, 175);
    const OcrResult attack_ocr = ctx.ocr(frame, attack_roi);
    if (contains_any(attack_ocr.full_text, {"战斗", "进攻", "攻击"}) ||
        (contains_any(full, {"进攻", "商店"}) && !contains_any(full, {"结束战斗", "下一个"}))) {
        return ScreenState::HomeVillage;
    }

    // Fallback: check if bottom-right shop / builder / free HUD labels exist
    const RectI shop_roi = scale_roi(frame, 1060, 420, 215, 295);
    const OcrResult shop_ocr = ctx.ocr(frame, shop_roi);
    if (contains_any(shop_ocr.full_text, {"商店", "建造", "免费"})) {
        return ScreenState::HomeVillage;
    }

    return ScreenState::Unknown;
}

bool close_popups_impl(TaskContext& ctx, const cv::Mat& frame, const OcrResult* precomputed_ocr) {
    if (frame.empty()) {
        return false;
    }

    // 0-pay. Highest priority: Tencent QQ/WeChat payment bottom sheet (NEVER click Shop red X behind it!)
    const bool pixel_payment = is_tencent_payment_sheet(frame);
    if (pixel_payment) {
        const auto close_pt = scale_pt(frame, 1236, 206);
        ctx.log_info(kTaskTag, "检测到腾讯充值支付弹窗，点击支付框右上角关闭按钮");
        ctx.tap_random(close_pt.first, close_pt.second, 3);
        ctx.sleep_interruptible(600);
        if (!ctx.wait_until(1200, 300, [](const cv::Mat& f) { return !is_tencent_payment_sheet(f); })) {
            ctx.log_debug(kTaskTag, "支付弹窗未消失，发送返回键关闭");
            ctx.press_back();
            ctx.sleep_interruptible(600);
        }
        return true;
    }

    // 0-evt. Tencent Event Center ("大事件 | 年度大版本 | 日常") BEFORE "魔法远征" & Shop X!
    // Its close button is the top-left gold '<' arrow at ~(78, 96).
    if (is_tencent_event_center(frame)) {
        const auto arrow = find_top_left_gold_back_arrow(frame).value_or(scale_pt(frame, 78, 96));
        ctx.log_info(kTaskTag, "检测到大事件活动中心界面，点击左上角金色返回箭头");
        ctx.tap_random(arrow.first, arrow.second, 3);
        ctx.sleep_interruptible(550);
        return true;
    }

    // 0-fast. <2ms template fast-paths for clean Army screen & Attack menu before running full-frame OCR
    if ((!precomputed_ocr || precomputed_ocr->lines.empty())) {
        if (ctx.matcher().find_template_variants(
                frame, "army_window", 0.84, scale_roi(frame, 140, 40, 240, 75)).found) {
            if (auto rx = find_top_right_red_close_x(frame)) {
                ctx.log_debug(kTaskTag, "模板快路径关闭我的军队界面");
                ctx.tap_random(rx->first, rx->second, 3);
                ctx.sleep_interruptible(500);
                return true;
            }
        }
        if (ctx.matcher().find_template_variants(
                frame, "btn_find_match", 0.84, scale_roi(frame, 40, 470, 320, 110)).found &&
            !find_top_right_red_close_x(frame).has_value()) {
            const auto safe_right = scale_pt(frame, 900, 320);
            ctx.log_debug(kTaskTag, "模板快路径关闭进攻模式选择菜单");
            ctx.tap_random(safe_right.first, safe_right.second, 4);
            ctx.wait_until(1000, 250, [&](const cv::Mat& chk) {
                return !ctx.matcher().find_template_variants(
                    chk, "btn_find_match", 0.82, scale_roi(chk, 40, 470, 320, 110)).found;
            });
            return true;
        }
    }

    // Reuse cached full-frame OCR if provided, otherwise run once
    OcrResult local_ocr;
    const OcrResult& ocr_res = (precomputed_ocr && !precomputed_ocr->lines.empty())
        ? *precomputed_ocr
        : (local_ocr = ctx.ocr(frame));
    const std::string& full = ocr_res.full_text;

    if (contains_any(full, {"选择支付方式", "微信支付", "QQ钱包支付", "腾讯充值"})) {
        const auto close_pt = scale_pt(frame, 1236, 206);
        ctx.log_info(kTaskTag, "检测到腾讯充值支付文字，点击支付框右上角关闭按钮");
        ctx.tap_random(close_pt.first, close_pt.second, 3);
        ctx.sleep_interruptible(600);
        if (!ctx.wait_until(1200, 300, [](const cv::Mat& f) { return !is_tencent_payment_sheet(f); })) {
            ctx.press_back();
            ctx.sleep_interruptible(600);
        }
        return true;
    }

    if (is_tencent_event_center(frame, full)) {
        const auto arrow = find_top_left_gold_back_arrow(frame).value_or(scale_pt(frame, 78, 96));
        ctx.log_info(kTaskTag, "检测到大事件活动中心界面，点击左上角金色返回箭头");
        ctx.tap_random(arrow.first, arrow.second, 3);
        ctx.sleep_interruptible(550);
        return true;
    }

    // Never click affirmative buttons on dangerous dialogs (gem spend / surrender / leave clan / quit game)
    const bool dangerous_dialog = contains_any(
        full, {"宝石", "花费", "充值", "购买", "退出部落", "退出游戏", "离开游戏", "确定要退出",
               "确定要放弃", "放弃战斗", "确认投降",
               "升至", "升级时间", "之锤", "建筑之锤", "英雄之锤", "法术之锤", "战斗之锤",
               "之书", "万能之书", "建筑之书", "英雄之书", "法术之书", "战斗之书", "立即完成"});

    // 0-quit. Guard against "退出游戏？" modal (never click 确定!)
    if (contains_any(full, {"退出游戏", "离开游戏", "确定要退出"})) {
        if (auto line = find_line_any(ocr_res, {"取消"}, 0.40f, true)) {
            ctx.log_info(kTaskTag, "拒绝退出游戏，点击取消按钮");
            return tap_ocr_line(ctx, *line, 550);
        }
        const auto cancel_pt = scale_pt(frame, 492, 500);
        ctx.log_info(kTaskTag, "拒绝退出游戏，点击取消位置");
        ctx.tap_random(cancel_pt.first, cancel_pt.second, 4);
        ctx.sleep_interruptible(550);
        return true;
    }

    // 0. Explicitly dismiss "取消升级？" confirmation modal via bottom-left "取消" button (never click "确定" or the title!)
    if (contains_any(full, {"取消升级", "确定取消"})) {
        const RectI btn_roi = scale_roi(frame, 300, 480, 340, 220);
        const OcrResult btn_ocr = ctx.ocr(frame, btn_roi);
        if (auto line = find_line_any(btn_ocr, {"取消"}, 0.40f, true)) {
            ctx.log_info(kTaskTag, "拒绝取消升级，点击底部取消按钮");
            return tap_ocr_line(ctx, *line, 550);
        }
        const auto cancel_pt = scale_pt(frame, 492, 624);
        ctx.log_info(kTaskTag, "拒绝取消升级，点击取消按钮");
        ctx.tap_random(cancel_pt.first, cancel_pt.second, 4);
        ctx.sleep_interruptible(550);
        return true;
    }

    // 0a. Handle centered upgrade/lab modal (check center header ROI + modal's own top-right red X;
    // avoid firing on a selected village building whose bottom bar says "建筑之锤获取" where (1131,75) hits the Elixir bar)
    const RectI modal_head_roi = scale_roi(frame, 300, 35, 680, 120);
    const OcrResult modal_head = ctx.ocr(frame, modal_head_roi);
    const RectI modal_x_roi = scale_roi(frame, 1095, 45, 75, 65);
    const double modal_x_red =
        Matcher::color_ratio_hsv(frame, modal_x_roi, cv::Scalar(0, 130, 130), cv::Scalar(10, 255, 255)) +
        Matcher::color_ratio_hsv(frame, modal_x_roi, cv::Scalar(170, 130, 130), cv::Scalar(180, 255, 255));
    const bool has_upgrade_confirm_modal =
        modal_x_red > 0.12 &&
        !contains_any(full, {"建筑之锤获取"}) &&
        (contains_any(modal_head.full_text, {"升至"}) ||
         contains_any(full, {"升级时间", "建筑之锤", "英雄之锤", "法术之锤", "战斗之锤",
                             "万能之书", "建筑之书", "英雄之书", "法术之书", "战斗之书"}));
    if (has_upgrade_confirm_modal) {
        const auto xpt = scale_pt(frame, 1131, 75);
        ctx.log_debug(kTaskTag, "点击升级确认弹窗右上角关闭按钮");
        ctx.tap_random(xpt.first, xpt.second, 3);
        ctx.sleep_interruptible(450);
        return true;
    }
    if (contains_any(modal_head.full_text, {"正在升级中", "立即完成升级", "研究", "战宠"})) {
        const auto xpt = scale_pt(frame, 1071, 61);
        ctx.log_debug(kTaskTag, "点击弹窗右上角关闭按钮");
        ctx.tap_random(xpt.first, xpt.second, 3);
        ctx.sleep_interruptible(450);
        return true;
    }

    // 0b. Handle League / Ranking / Trophy modal ("联赛概况" / "顶级玩家")
    if (contains_any(full, {"联赛概况", "顶级玩家", "顶级部落"})) {
        const auto xpt = scale_pt(frame, 1234, 96);
        ctx.log_debug(kTaskTag, "关闭联赛概览弹窗");
        ctx.tap_random(xpt.first, xpt.second, 3);
        ctx.sleep_interruptible(450);
        return true;
    }

    // 0b2. Handle Shop / Gift ("礼包") modal via top-right red X button at (1228, 72)
    if (contains_any(full, {"礼包", "皮肤礼包", "月度礼包", "双周礼包", "每日礼包", "月度尊享礼包"})) {
        const auto xpt = scale_pt(frame, 1228, 72);
        ctx.log_debug(kTaskTag, "关闭商店礼包弹窗");
        ctx.tap_random(xpt.first, xpt.second, 3);
        ctx.sleep_interruptible(450);
        return true;
    }

    // 0b2b. Handle Event challenge map ("魔法远征" / "开始试炼") via top-right red X at (1235, 72)
    if (contains_any(full, {"魔法远征", "开始试炼", "魔法雕像", "本关挑战"})) {
        const auto xpt = scale_pt(frame, 1235, 72);
        ctx.log_debug(kTaskTag, "关闭活动挑战弹窗");
        ctx.tap_random(xpt.first, xpt.second, 3);
        ctx.sleep_interruptible(450);
        return true;
    }
    // 0b2c. Handle Season Pass ("令牌奖励" / "月度挑战" / "猪猪资源箱") via top-right red X (fallback 1232, 65)
    if (contains_any(full, {"令牌奖励", "月度挑战", "猪猪资源箱", "奖励之路", "泰坦冲突赛季"})) {
        if (auto rx = find_top_right_red_close_x(frame)) {
            ctx.log_debug(kTaskTag, "点击赛季令牌右上角关闭按钮");
            ctx.tap_random(rx->first, rx->second, 3);
            ctx.sleep_interruptible(450);
            return true;
        }
        const auto xpt = scale_pt(frame, 1232, 65);
        ctx.log_debug(kTaskTag, "关闭赛季令牌弹窗");
        ctx.tap_random(xpt.first, xpt.second, 3);
        ctx.sleep_interruptible(450);
        return true;
    }

    // 0b2e. Handle Helper Alchemist / Forge / Research Boost confirmation modals strictly via top-right red X
    if (contains_any(full, {"炼金术士", "可转换的资源数量上限", "加速研究", "铸币坊"})) {
        if (auto rx = find_top_right_red_close_x(frame)) {
            ctx.log_debug(kTaskTag, "点击炼金/铸币坊/加速研究弹窗右上角关闭按钮");
            ctx.tap_random(rx->first, rx->second, 3);
            ctx.sleep_interruptible(450);
            return true;
        }
    }

    // 0b2f. Handle Welcome Back ("首领，欢迎回来") overlay safely via green "确定" button
    if (contains_any(full, {"欢迎回来", "您的村庄被袭击了"})) {
        if (auto ok = find_line_any(ocr_res, {"确定", "确认", "好"}, 0.45f, true)) {
            ctx.log_info(kTaskTag, "点击欢迎回来确认按钮");
            return tap_ocr_line(ctx, *ok, 600);
        }
        const auto ok_pt = scale_pt(frame, 640, 600);
        ctx.log_info(kTaskTag, "点击欢迎回来底部确定位置");
        ctx.tap_random(ok_pt.first, ok_pt.second, 4);
        ctx.sleep_interruptible(600);
        return true;
    }

    // 0b2g. Handle Star Bonus reward modal ("已收到胜利之星奖励！" / green [宝箱] 领取 button at (640, 566))
    if (contains_any(full, {"已收到胜利之星", "胜利之星奖励", "运送到您的宝库", "运送到铁匠铺"}) &&
        !contains_any(full, {"联机模式", "常规战", "排位战", "搜索对手"})) {
        if (auto claim = find_line_any(ocr_res, {"领取", "确定", "继续", "好"}, 0.45f, true)) {
            ctx.log_info(kTaskTag, "点击胜利之星奖励领取按钮");
            return tap_ocr_line(ctx, *claim, 650);
        }
        const auto claim_pt = scale_pt(frame, 640, 566);
        ctx.log_info(kTaskTag, "点击胜利之星奖励底部领取按钮");
        ctx.tap_random(claim_pt.first, claim_pt.second, 4);
        ctx.sleep_interruptible(650);
        return true;
    }

    // 0b2h. Handle Village Layout Editor ("移除全部" / "整体移动" / "只显示城墙" / "侦察模式" / "取消")
    if (contains_any(full, {"删除模式关闭", "移除全部", "整体移动", "只显示城墙", "侦察模式", "截图模式", "稍后完成"})) {
        const RectI cancel_roi = scale_roi(frame, 1020, 420, 245, 130);
        const OcrResult cancel_ocr = ctx.ocr(frame, cancel_roi);
        if (auto cancel_line = find_line_any(cancel_ocr, {"取消"}, 0.40f, true)) {
            ctx.log_info(kTaskTag, "退出阵型编辑界面（点击取消）");
            tap_ocr_line(ctx, *cancel_line, 550);
        } else {
            const auto cpt = scale_pt(frame, 1141, 475);
            ctx.log_info(kTaskTag, "退出阵型编辑界面（点击取消位置）");
            ctx.tap_random(cpt.first, cpt.second, 4);
            ctx.sleep_interruptible(550);
        }
        cv::Mat after;
        if (ctx.capture(after) && !after.empty()) {
            const OcrResult after_ocr = ctx.ocr(after, scale_roi(after, 320, 180, 640, 380));
            if (contains_any(after_ocr.full_text, {"放弃", "未保存", "确定"})) {
                if (auto ok_line = find_line_any(after_ocr, {"确定"}, 0.45f, true)) {
                    tap_ocr_line(ctx, *ok_line, 550);
                } else {
                    const auto ok_pt = scale_pt(after, 760, 460);
                    ctx.tap_random(ok_pt.first, ok_pt.second, 4);
                    ctx.sleep_interruptible(550);
                }
            }
        }
        return true;
    }

    // 0b4c. Handle Hero Hall ("英雄 / 征程" / "英雄任务") modal via its top-right red X (~1216, 98)
    // before Reward/Attack-menu handlers so quest text like "在联机模式中使用大守护者..." doesn't misroute to 0b5.
    if (contains_any(full, {"英雄任务"}) ||
        (contains_any(modal_head.full_text, {"征程"}) && find_top_right_red_close_x(frame).has_value())) {
        const auto xpt = find_top_right_red_close_x(frame).value_or(scale_pt(frame, 1216, 98));
        ctx.log_debug(kTaskTag, "关闭英雄征程窗口");
        ctx.tap_random(xpt.first, xpt.second, 3);
        ctx.sleep_interruptible(450);
        return true;
    }

    // 0b2d. Handle Treasure Chest / 2-Star Snack / 5-Star Cookie opening & reward reveal screens
    const std::vector<std::string> reward_keywords{
        "点击！", "点击!", "打开宝箱", "普通宝箱", "稀有宝箱", "史诗宝箱", "传奇宝箱",
        "魔法点心", "魔法零食", "部落城堡蛋糕", "建筑工人点心", "训练点心", "饼干",
        "英雄征程", "挑战进度",
        "点击继续", "恭喜获得", "获得奖励", "全部领取", "放入临时仓库", "打开下一个", "下一个宝箱"};
    const std::vector<std::string> safe_claim_labels{
        "继续", "点击继续", "领取", "全部领取", "收下", "放入临时仓库", "打开下一个", "下一个宝箱"};
    const RectI skip_roi = scale_roi(frame, 1080, 595, 195, 115);
    const OcrResult skip_roi_ocr = ctx.ocr(frame, skip_roi);
    const bool has_skip_corner = contains_any(skip_roi_ocr.full_text, {"跳过"});
    if (contains_any(full, reward_keywords) ||
        contains_any(full, {"剩余点数将转换", "将转换为宝石", "仓库已满"}) ||
        has_skip_corner ||
        find_line_any(ocr_res, {"跳过"}, 0.45f, true).has_value() ||
        is_reward_opening_scene(ctx, frame, ocr_res)) {
        auto try_claim_after = [&](const cv::Mat& img, const OcrResult& res) -> bool {
            if (auto claim = find_line_any(res, safe_claim_labels, 0.45f, true)) {
                if (claim->text.find("出售") == std::string::npos &&
                    claim->text.find("宝石") == std::string::npos) {
                    ctx.log_info(kTaskTag, "点击开箱奖励确认按钮: " + claim->text);
                    return tap_ocr_line(ctx, *claim, 700);
                }
            }
            return false;
        };

        if (auto skip = find_line_any(ocr_res, {"跳过"}, 0.45f, true)) {
            ctx.log_debug(kTaskTag, "点击跳过宝箱/点心开箱动画");
            tap_ocr_line(ctx, *skip, 900);
            cv::Mat after;
            if (ctx.capture(after) && !after.empty()) {
                try_claim_after(after, ctx.ocr(after));
            }
            return true;
        }
        if (has_skip_corner) {
            if (auto skip_sub = find_line_any(skip_roi_ocr, {"跳过"}, 0.40f, true)) {
                ctx.log_debug(kTaskTag, "点击右下角跳过开箱动画");
                tap_ocr_line(ctx, *skip_sub, 900);
            } else {
                const auto spt = scale_pt(frame, 1178, 650);
                ctx.log_debug(kTaskTag, "点击右下角跳过开箱区域");
                ctx.tap_random(spt.first, spt.second, 4);
                ctx.sleep_interruptible(900);
            }
            cv::Mat after;
            if (ctx.capture(after) && !after.empty()) {
                try_claim_after(after, ctx.ocr(after));
            }
            return true;
        }
        if (try_claim_after(frame, ocr_res)) {
            return true;
        }

        const auto chest_pt = scale_pt(frame, 640, 360);
        ctx.log_debug(kTaskTag, "连续点击完成宝箱/饼干开箱（最多 6 次）");
        for (int hit = 0; hit < 6 && !ctx.should_stop(); ++hit) {
            ctx.tap_random(chest_pt.first, chest_pt.second, 8);
            if (!ctx.sleep_interruptible(380)) {
                break;
            }
        }
        ctx.sleep_interruptible(650);
        cv::Mat after;
        if (ctx.capture(after) && !after.empty()) {
            const OcrResult after_skip = ctx.ocr(after, scale_roi(after, 1080, 595, 195, 115));
            if (auto skip_after = find_line_any(after_skip, {"跳过"}, 0.40f, true)) {
                ctx.log_debug(kTaskTag, "开箱后点击跳过动画");
                tap_ocr_line(ctx, *skip_after, 700);
                ctx.capture(after);
            }
            if (!after.empty()) {
                const OcrResult after_ocr = ctx.ocr(after);
                if (try_claim_after(after, after_ocr)) {
                    return true;
                }
                if (contains_any(after_ocr.full_text, {"恭喜获得", "获得奖励", "魔法点心", "魔法零食", "饼干", "宝箱"}) &&
                    !contains_any(after_ocr.full_text, {"出售", "换取宝石", "宝石"})) {
                    const auto lower_pt = scale_pt(after, 640, 620);
                    ctx.log_debug(kTaskTag, "点击开箱奖励展示界面下方退出");
                    ctx.tap_random(lower_pt.first, lower_pt.second, 6);
                    ctx.sleep_interruptible(600);
                }
            }
        }
        return true;
    }

    // 0b5. Handle Attack menu ("联机模式" / "常规战" / "排位战") strictly via its top-left tabs (no red X)
    const OcrResult atk_tabs_ocr = ctx.ocr(frame, scale_roi(frame, 20, 40, 620, 80));
    if (!find_top_right_red_close_x(frame).has_value() &&
        (contains_any(atk_tabs_ocr.full_text, {"联机模式", "单人模式", "练习模式"}) ||
         contains_any(full, {"常规战", "搜索对手"}))) {
        const auto safe_right = scale_pt(frame, 900, 320);
        ctx.log_debug(kTaskTag, "关闭进攻模式选择菜单");
        ctx.tap_random(safe_right.first, safe_right.second, 4);
        for (int p = 0; p < 4 && !ctx.should_stop(); ++p) {
            if (!ctx.sleep_interruptible(250)) {
                break;
            }
            cv::Mat chk;
            if (ctx.capture(chk) && !chk.empty()) {
                const OcrResult chk_tabs = ctx.ocr(chk, scale_roi(chk, 20, 40, 620, 80));
                if (!contains_any(chk_tabs.full_text, {"联机模式", "单人模式", "练习模式"})) {
                    break;
                }
            }
        }
        return true;
    }

    // 0b3. Handle Delegation ("报告首领！" in left drawer / "村民的委托") via collapse tab '>' at (522, 348)
    const RectI delegation_roi = scale_roi(frame, 0, 80, 520, 560);
    if (contains_any(full, {"村民的委托", "这就办"}) ||
        contains_any(ctx.ocr(frame, delegation_roi).full_text, {"报告首领"})) {
        const auto xpt = scale_pt(frame, 522, 348);
        ctx.log_debug(kTaskTag, "收起村民委托侧栏");
        ctx.tap_random(xpt.first, xpt.second, 3);
        ctx.sleep_interruptible(500);
        return true;
    }

    // 0b4. Handle Army screen ("我的军队" / "已保存的配置") via red X at (1229, 77)
    if (contains_any(full, {"我的军队", "已保存的配置", "强化军队", "选择英雄"})) {
        if (contains_any(full, {"选择英雄"})) {
            const auto outside_hero = scale_pt(frame, 900, 40);
            ctx.tap_random(outside_hero.first, outside_hero.second, 3);
            ctx.sleep_interruptible(400);
        } else {
            const auto xpt = scale_pt(frame, 1229, 77);
            ctx.log_debug(kTaskTag, "关闭我的军队界面");
            ctx.tap_random(xpt.first, xpt.second, 3);
            ctx.sleep_interruptible(500);
        }
        return true;
    }

    // 0b4b. Handle Crafting Station ("精制台") modal ("已开启精制阶段" / "防御概况")
    if (contains_any(full, {"精制阶段", "防御概况"})) {
        const auto xpt = scale_pt(frame, 1130, 56);
        ctx.log_debug(kTaskTag, "关闭精制台窗口");
        ctx.tap_random(xpt.first, xpt.second, 3);
        ctx.sleep_interruptible(450);
        return true;
    }

    // 0c. Handle right-side 4-tab drawer ("建筑和英雄" / "军队升级" / "英雄装备" / "英雄战宠")
    const RectI drawer_head_roi = scale_roi(frame, 920, 4, 358, 70);
    const OcrResult drawer_head = ctx.ocr(frame, drawer_head_roi);
    if (contains_any(drawer_head.full_text, {"建筑和英雄", "军队升级", "英雄装备", "英雄战宠", "建筑工人", "推荐升级"}) ||
        contains_any(full, {"排队建造", "工人空闲中", "建议升级"})) {
        const auto red_x = find_top_right_red_close_x(frame);
        const int min_red_x = scale_pt(frame, 1215, 0).first;
        const int max_red_y = scale_pt(frame, 0, 70).second;
        if (red_x.has_value() && red_x->first >= min_red_x && red_x->second <= max_red_y) {
            ctx.log_debug(kTaskTag, "点击右侧升级抽屉右上角关闭按钮");
            ctx.tap_random(red_x->first, red_x->second, 3);
        } else {
            const auto safe_pt = scale_pt(frame, 450, 18);
            ctx.log_debug(kTaskTag, "未检测到抽屉红色关闭按钮，点击空白处关闭抽屉");
            ctx.tap_random(safe_pt.first, safe_pt.second, 3);
        }
        for (int p = 0; p < 4 && !ctx.should_stop(); ++p) {
            if (!ctx.sleep_interruptible(250)) {
                break;
            }
            cv::Mat chk;
            if (ctx.capture(chk) && !chk.empty()) {
                const OcrResult chk_head = ctx.ocr(chk, scale_roi(chk, 920, 4, 358, 70));
                if (!contains_any(chk_head.full_text,
                                  {"建筑和英雄", "军队升级", "英雄装备", "英雄战宠", "建筑工人", "推荐升级"})) {
                    break;
                }
            }
        }
        return true;
    }

    // 0c2. Dismiss top-right resource storage tooltip ("最大储量 / 每小时产量 / 宝库中")
    const OcrResult tooltip_ocr = ctx.ocr(frame, scale_roi(frame, 850, 85, 380, 175));
    if (contains_any(tooltip_ocr.full_text, {"最大储量", "每小时产量", "宝库中"})) {
        const auto safe_pt = scale_pt(frame, 450, 18);
        ctx.log_debug(kTaskTag, "关闭资源储量提示浮窗");
        ctx.tap_random(safe_pt.first, safe_pt.second, 3);
        ctx.sleep_interruptible(450);
        return true;
    }

    // 0d. If a building is currently selected in the village, tap safe top-center grass to deselect (NEVER click "取消" on an active upgrade!)
    const OcrResult action_bar_ocr = ctx.ocr(frame, scale_roi(frame, 150, 500, 950, 210));
    const bool has_action_info = contains_any(action_bar_ocr.full_text, {"信息"});
    const bool building_selected =
        !find_top_right_red_close_x(frame).has_value() &&
        ((contains_any(full, {"信息", "提速", "指派学徒", "魔法物品", "立即完成", "提速/强化还剩"}) ||
          (has_action_info &&
           contains_any(action_bar_ocr.full_text, {"填满", "建筑之锤获取", "更换外观", "升级", "需等待", "研究"}))) &&
         !contains_any(full, {"正在升级中", "取消升级", "建筑和英雄", "请求增援", "取消", "回营", "赛季信息"}));
    if (building_selected) {
        const auto safe_pt = scale_pt(frame, 450, 18);
        ctx.log_debug(kTaskTag, "取消建筑选中状态");
        ctx.tap_random(safe_pt.first, safe_pt.second, 3);
        ctx.sleep_interruptible(450);
        return true;
    }

    // 1. Safe template close/cancel buttons first
    for (const char* tmpl : {"btn_cancel", "popup_close", "btn_close"}) {
        auto m = ctx.matcher().find_template_variants(frame, tmpl, 0.80);
        if (m.found) {
            ctx.tap_random(m.center_x(), m.center_y(), 4);
            ctx.sleep_interruptible(500);
            ctx.log_info(kTaskTag, std::string("通过模板关闭弹窗: ") + tmpl);
            return true;
        }
    }
    if (!dangerous_dialog) {
        for (const char* tmpl : {"btn_reload", "btn_confirm"}) {
            auto m = ctx.matcher().find_template_variants(frame, tmpl, 0.80);
            if (m.found) {
                ctx.tap_random(m.center_x(), m.center_y(), 4);
                ctx.sleep_interruptible(500);
                ctx.log_info(kTaskTag, std::string("通过模板确认弹窗: ") + tmpl);
                return true;
            }
        }
    }

    // 2. OCR safe button labels in priority order (button_only=true skips dialog titles/questions)
    if (auto line = find_line_any(ocr_res, {"取消", "关闭", "返回", "暂不", "以后再说", "跳过"}, 0.45f, true)) {
        ctx.log_info(kTaskTag, "关闭弹窗按钮: " + line->text);
        return tap_ocr_line(ctx, *line, 550);
    }

    if (!dangerous_dialog) {
        if (auto line = find_line_any(ocr_res, {"重新载入游戏", "重新载入", "重新连接", "重试"}, 0.45f, true)) {
            ctx.log_info(kTaskTag, "点击重连按钮: " + line->text);
            return tap_ocr_line(ctx, *line, 2500);
        }
        if (auto line = find_line_any(ocr_res, {"我知道了", "知道了", "继续", "同意", "确定", "确认", "好"}, 0.50f, true)) {
            ctx.log_info(kTaskTag, "点击提示确认按钮: " + line->text);
            return tap_ocr_line(ctx, *line, 600);
        }
    }

    // 3. Look for isolated exact 'X' / '×' close icon in upper-right region of dialogs
    const RectI upper_right = scale_roi(frame, 850, 30, 410, 220);
    const OcrResult xr = ctx.ocr(frame, upper_right);
    for (const auto& line : xr.lines) {
        if (line.confidence >= 0.45f &&
            (line.text == "X" || line.text == "x" || line.text == "×") &&
            line.w < 60 && line.h < 60) {
            ctx.log_info(kTaskTag, "点击右上角关闭按钮");
            return tap_ocr_line(ctx, line, 500);
        }
    }

    // 3b. Visual red-square close 'X' detector in top-right (catches stylized X icons missed by OCR)
    if (auto rx = find_top_right_red_close_x(frame)) {
        ctx.log_info(kTaskTag, "点击右上角红色关闭按钮");
        ctx.tap_random(rx->first, rx->second, 3);
        ctx.sleep_interruptible(500);
        return true;
    }

    // 4. Fallback: if we know it's an overlay/window, press Android Back
    ctx.log_debug(kTaskTag, "未识别到明确关闭按钮，尝试按返回键关闭浮窗");
    ctx.press_back();
    ctx.sleep_interruptible(600);
    return true;
}

} // namespace

bool stop_game_app(TaskContext& ctx, const std::string& reason) {
    const auto settings = ctx.app_settings();
    if (!reason.empty()) {
        ctx.log_info(kTaskTag, reason + "，正在关闭《部落冲突》");
    }

    bool ok = ctx.adb().force_stop_app(ctx.adb_host(), ctx.adb_port(), settings.package_name);
    if (!ok || is_game_process_running(ctx)) {
        const bool mumu_ok = ctx.mumu().stop_app(ctx.vm_id(), settings.package_name);
        ok = ok || mumu_ok;
    }
    ctx.sleep_interruptible(800);
    if (!ctx.should_stop() && is_game_process_running(ctx)) {
        ctx.mumu().stop_app(ctx.vm_id(), settings.package_name);
        ctx.adb().force_stop_app(ctx.adb_host(), ctx.adb_port(), settings.package_name);
        ctx.sleep_interruptible(800);
    }

    const bool stopped = !is_game_process_running(ctx);
    if (!stopped) {
        ctx.log_warn(kTaskTag, "尝试关闭《部落冲突》后仍检测到游戏进程在运行");
    }
    reset_black_screen_tracker(ctx.vm_id());
    return stopped || ok;
}

bool launch_game_app(TaskContext& ctx, const std::string& reason) {
    const auto settings = ctx.app_settings();
    ctx.set_status("正在启动游戏");
    if (!reason.empty()) {
        ctx.log_info(kTaskTag, reason + "，正在启动《部落冲突》");
    }
    mark_game_launched(ctx.vm_id());

    bool ok = ctx.adb().start_app(ctx.adb_host(), ctx.adb_port(), settings.package_name);
    if (!ok) {
        ok = ctx.mumu().launch_app(ctx.vm_id(), settings.package_name);
    }
    mark_game_launched(ctx.vm_id());
    ctx.reset_activity_timer();
    reset_black_screen_tracker(ctx.vm_id());
    ctx.sleep_interruptible(10000);
    return ok;
}

bool is_tencent_payment_sheet(const cv::Mat& frame) {
    if (frame.empty() || frame.cols < 320 || frame.rows < 180) {
        return false;
    }
    // Reject pure white cloud transition screens: top strip above sheet must retain game/status backdrop
    const double total_bright = Matcher::mean_brightness(frame);
    if (total_bright >= 225.0) {
        return false;
    }
    const double top_bright = Matcher::mean_brightness(frame, scale_roi(frame, 0, 0, 1280, 140));
    if (top_bright >= 180.0) {
        return false;
    }

    const RectI sheet_roi = scale_roi(frame, 50, 160, 1180, 540);
    const cv::Mat crop = Matcher::crop_roi(frame, sheet_roi);
    if (crop.empty() || crop.channels() < 3) {
        return false;
    }
    cv::Mat white_mask;
    cv::inRange(crop, cv::Scalar(230, 230, 230), cv::Scalar(255, 255, 255), white_mask);
    const double white_ratio = static_cast<double>(cv::countNonZero(white_mask)) /
                               static_cast<double>(std::max(1, crop.rows * crop.cols));
    return white_ratio >= 0.78;
}

std::optional<std::pair<int, int>> find_top_left_gold_back_arrow(const cv::Mat& frame) {
    if (frame.empty() || frame.cols < 320 || frame.rows < 180) {
        return std::nullopt;
    }
    // Real Tencent Event Center has no top-right red X (unlike Season Pass / Shop / Settings modals)
    if (find_top_right_red_close_x(frame).has_value()) {
        return std::nullopt;
    }
    // Event center top navigation bar, left margin, and top-right backdrop are dark; reject bright scenes & Season Pass
    const double left_margin_bright = Matcher::mean_brightness(frame, scale_roi(frame, 8, 74, 42, 44));
    if (left_margin_bright >= 45.0) {
        return std::nullopt;
    }
    const double header_bright = Matcher::mean_brightness(frame, scale_roi(frame, 130, 75, 320, 40));
    if (header_bright >= 75.0) {
        return std::nullopt;
    }
    const double top_right_bright = Matcher::mean_brightness(frame, scale_roi(frame, 980, 20, 270, 100));
    if (top_right_bright >= 80.0) {
        return std::nullopt;
    }

    const RectI arrow_roi = scale_roi(frame, 50, 74, 65, 44);
    cv::Mat crop = Matcher::crop_roi(frame, arrow_roi);
    if (crop.empty()) {
        return std::nullopt;
    }
    cv::Mat hsv, gold_mask;
    cv::cvtColor(crop, hsv, cv::COLOR_BGR2HSV);
    cv::inRange(hsv, cv::Scalar(15, 130, 140), cv::Scalar(35, 255, 255), gold_mask);
    const int nz = cv::countNonZero(gold_mask);
    const double ratio = static_cast<double>(nz) / static_cast<double>(std::max(1, crop.rows * crop.cols));
    if (ratio < 0.03 || ratio > 0.45) {
        return std::nullopt;
    }
    const cv::Moments m = cv::moments(gold_mask, true);
    if (m.m00 <= 1.0) {
        return std::nullopt;
    }
    const int cx = arrow_roi.x + static_cast<int>(std::lround(m.m10 / m.m00));
    const int cy = arrow_roi.y + static_cast<int>(std::lround(m.m01 / m.m00));
    return std::make_pair(cx, cy);
}

bool is_tencent_event_center(const cv::Mat& frame, const std::string& ocr_full_text) {
    if (frame.empty() || find_top_right_red_close_x(frame).has_value()) {
        return false;
    }
    if (find_top_left_gold_back_arrow(frame).has_value()) {
        if (ocr_full_text.empty() ||
            contains_any(ocr_full_text, {"大事件", "年度大版本", "日常", "首领请归队",
                                         "19本出击", "活动第三弹", "公共频道上线", "进行中", "上一页"})) {
            return true;
        }
    }
    if (!ocr_full_text.empty() &&
        contains_any(ocr_full_text, {"大事件"}) &&
        contains_any(ocr_full_text, {"年度大版本", "日常"})) {
        return true;
    }
    return false;
}

ScreenState detect_screen(TaskContext& ctx, const cv::Mat& frame) {
    return detect_screen_impl(ctx, frame, nullptr);
}

bool close_popups(TaskContext& ctx, const cv::Mat& frame) {
    return close_popups_impl(ctx, frame, nullptr);
}

bool ensure_home(TaskContext& ctx, int max_attempts) {
    const auto profile = ctx.profile();
    cv::Mat prev_frame;
    int unchanged_streak = 0;

    for (int attempt = 0; attempt < max_attempts; ++attempt) {
        if (ctx.should_stop()) {
            return false;
        }

        cv::Mat frame;
        if (!ctx.capture(frame) || frame.empty()) {
            ctx.sleep_interruptible(800);
            continue;
        }

        if (!prev_frame.empty() && prev_frame.size() == frame.size()) {
            const double diff = Matcher::frame_diff_ratio(prev_frame, frame);
            if (diff < 0.008) {
                ++unchanged_streak;
            } else {
                unchanged_streak = 0;
            }
        } else {
            unchanged_streak = 0;
        }
        prev_frame = frame.clone();

        OcrResult cached_ocr;
        const ScreenState state = detect_screen_impl(ctx, frame, &cached_ocr);

        if (state != ScreenState::HomeVillage &&
            state != ScreenState::Loading &&
            state != ScreenState::CrashOrBlack &&
            state != ScreenState::BattleScreen &&
            state != ScreenState::KickedByOtherDevice &&
            state != ScreenState::Maintenance &&
            unchanged_streak >= 1) {
            if (unchanged_streak >= 3) {
                ctx.log_warn(kTaskTag,
                             "回营尝试画面连续 " + std::to_string(unchanged_streak) +
                                 " 轮无变化（state=" + std::to_string(static_cast<int>(state)) +
                                 "），中止本轮回营交由卡死保护处理");
                return false;
            }
            if (unchanged_streak == 2) {
                ctx.log_debug(kTaskTag, "常规关闭未生效（第2次无变化），升级策略：返回键 + 安全空白点");
                ctx.press_back();
                ctx.sleep_interruptible(400);
                cv::Mat after_back;
                if (ctx.capture(after_back) && !after_back.empty()) {
                    const OcrResult q_ocr = ctx.ocr(after_back);
                    if (contains_any(q_ocr.full_text, {"退出游戏", "离开游戏", "确定要退出"})) {
                        close_popups_impl(ctx, after_back, &q_ocr);
                    } else {
                        const auto safe_pt = scale_pt(after_back, 450, 18);
                        ctx.tap_random(safe_pt.first, safe_pt.second, 3);
                        ctx.sleep_interruptible(450);
                    }
                }
                continue;
            }
            // unchanged_streak == 1: try alternative visual exit routes before repeating same tap
            if (state == ScreenState::ClanChat) {
                const auto right_grass = scale_pt(frame, 900, 360);
                ctx.log_debug(kTaskTag, "聊天栏收起未生效，改点右侧安全草地尝试收起");
                ctx.tap_random(right_grass.first, right_grass.second, 4);
                ctx.sleep_interruptible(550);
                continue;
            }
            if (is_tencent_payment_sheet(frame)) {
                const auto close_pt = scale_pt(frame, 1236, 206);
                ctx.tap_random(close_pt.first, close_pt.second, 3);
                ctx.sleep_interruptible(550);
                continue;
            }
            if (auto rx = find_top_right_red_close_x(frame)) {
                ctx.log_debug(kTaskTag, "画面无变化，尝试点击右上角红色关闭按钮");
                ctx.tap_random(rx->first, rx->second, 3);
                ctx.sleep_interruptible(550);
                continue;
            }
            if (auto arrow = find_top_left_gold_back_arrow(frame)) {
                ctx.log_debug(kTaskTag, "画面无变化，尝试点击左上角金色返回箭头");
                ctx.tap_random(arrow->first, arrow->second, 3);
                ctx.sleep_interruptible(550);
                continue;
            }
        }

        switch (state) {
            case ScreenState::HomeVillage: {
                reset_disconnect_counter(ctx.vm_id());
                if (should_zoom_out_now(ctx.vm_id())) {
                    const auto center = scale_pt(frame, 640, 360);
                    ctx.log_debug(kTaskTag, "在主村庄执行轻柔缩放到最大视野");
                    ctx.pinch_zoom_out(center.first, center.second);
                    ctx.sleep_interruptible(450);
                }
                return true;
            }
            case ScreenState::PopupOverlay: {
                if (profile.guard.popup_auto_close) {
                    close_popups_impl(ctx, frame, &cached_ocr);
                } else {
                    ctx.press_back();
                    ctx.sleep_interruptible(500);
                }
                break;
            }
            case ScreenState::ClanChat: {
                const RectI pop_hdr_roi = scale_roi(frame, 508, 70, 300, 120);
                const OcrResult pop_hdr = ctx.ocr(frame, pop_hdr_roi);
                if (contains_any(pop_hdr.full_text, {"增援资源", "增援部队", "增援法术"})) {
                    ctx.log_info(kTaskTag, "先关闭增援选兵浮窗");
                    const auto safe_top = scale_pt(frame, 700, 30);
                    ctx.tap_random(safe_top.first, safe_top.second, 4);
                    ctx.sleep_interruptible(450);
                    break;
                }
                ctx.log_info(kTaskTag, "收起聊天栏回到主村庄");
                const auto found_handle = DonateTask::locate_chat_drawer_handle(ctx, frame);
                const auto handle = found_handle.has_value() ? *found_handle : scale_pt(frame, 522, 360);
                ctx.tap_random(handle.first, handle.second, 4);
                ctx.sleep_interruptible(550);
                break;
            }
            case ScreenState::Disconnected: {
                const int tries = record_disconnect_retry(ctx.vm_id());
                ctx.log_warn(kTaskTag, "检测到断线弹窗（第 " + std::to_string(tries) + " 次），尝试重连");
                if (tries >= 3) {
                    restart_game_app(ctx, "断线重连连续重试仍未恢复");
                    reset_disconnect_counter(ctx.vm_id());
                    return false;
                }
                const OcrResult& d_ocr = !cached_ocr.lines.empty() ? cached_ocr : ctx.ocr(frame);
                if (auto line = find_line_any(d_ocr, {"重新载入游戏", "重新载入", "重试", "重新连接"}, 0.35f, true)) {
                    tap_ocr_line(ctx, *line, 3500);
                } else {
                    const auto center_btn = scale_pt(frame, 640, 460);
                    ctx.tap_random(center_btn.first, center_btn.second, 6);
                    ctx.sleep_interruptible(3500);
                }
                break;
            }
            case ScreenState::Loading: {
                ctx.set_status("游戏加载中");
                ctx.log_info(kTaskTag, "游戏加载中，等待进入主村庄...");
                ctx.sleep_interruptible(2500);
                break;
            }
            case ScreenState::BattleScreen: {
                const OcrResult& b_ocr = !cached_ocr.lines.empty() ? cached_ocr : ctx.ocr(frame);
                if (contains_any(b_ocr.full_text, {"回营"}) &&
                    ctx.tap_text(frame, "回营", {}, 0.45f, 1500)) {
                    ctx.log_info(kTaskTag, "点击回营返回主村庄");
                } else if ((contains_any(b_ocr.full_text, {"确定要放弃", "确定要结束", "放弃战斗"}) ||
                            (contains_any(b_ocr.full_text, {"取消"}) && contains_any(b_ocr.full_text, {"确定", "确认"}))) &&
                           contains_any(b_ocr.full_text, {"确定", "确认"})) {
                    ctx.log_info(kTaskTag, "检测到未确认的结束战斗弹窗，点击确定完成结算");
                    const RectI confirm_roi = scale_roi(frame, 480, 300, 520, 320);
                    if (!ctx.tap_text(frame, "确定", confirm_roi, 0.42f, 1200) &&
                        !ctx.tap_text(frame, "确认", confirm_roi, 0.42f, 1200)) {
                        const auto ok_pt = scale_pt(frame, 755, 480);
                        ctx.tap_random(ok_pt.first, ok_pt.second, 5);
                        ctx.sleep_interruptible(1200);
                    }
                } else if (ctx.find_text(frame, "下一个", {}, 0.45f).has_value() &&
                           ctx.tap_text(frame, "结束战斗", {}, 0.45f, 1200)) {
                    ctx.log_info(kTaskTag, "退出搜索/侦察界面回到主村庄");
                } else {
                    // Active battle still underway ("放弃" / "离战斗结束还有"): wait calmly instead of spamming Back
                    ctx.log_debug(kTaskTag, "当前处于战斗进行中，等待战斗结束结算");
                    ctx.sleep_interruptible(3000);
                }
                break;
            }
            case ScreenState::KickedByOtherDevice:
            case ScreenState::Maintenance: {
                ctx.log_warn(kTaskTag, "遇到顶号或维护界面，交由保活模块处理");
                return false;
            }
            case ScreenState::CrashOrBlack: {
                ctx.log_warn(kTaskTag, "检测到黑屏或异常画面，等待恢复");
                ctx.sleep_interruptible(1500);
                break;
            }
            case ScreenState::Unknown:
            default: {
                if (auto rx = find_top_right_red_close_x(frame)) {
                    ctx.log_info(kTaskTag, "未知界面检测到右上角关闭按钮，点击返回");
                    ctx.tap_random(rx->first, rx->second, 3);
                    ctx.sleep_interruptible(500);
                    break;
                }
                if (attempt % 2 == 0) {
                    close_popups_impl(ctx, frame, &cached_ocr);
                } else if (attempt % 4 == 1 &&
                           cached_ocr.lines.size() <= 2 &&
                           !Matcher::is_black_screen(frame, 18.0)) {
                    const auto center = scale_pt(frame, 640, 360);
                    ctx.log_debug(kTaskTag, "无文字动画界面尝试轻点屏幕推进");
                    ctx.tap_random(center.first, center.second, 8);
                    ctx.sleep_interruptible(600);
                } else {
                    ctx.log_debug(kTaskTag, "界面未知，发送返回键尝试复位");
                    ctx.press_back();
                    ctx.sleep_interruptible(700);
                }
                break;
            }
        }
    }

    return false;
}

bool check_and_recover(TaskContext& ctx) {
    if (ctx.should_stop()) {
        return false;
    }

    const auto profile = ctx.profile();
    const auto settings = ctx.app_settings();

    // 1. Capture frame; if capture fails or game process died, restart app (respecting launch grace period)
    cv::Mat frame;
    const bool captured = ctx.capture(frame);

    if (!captured || frame.empty()) {
        if (!ctx.mumu().is_vm_running(ctx.vm_id())) {
            ctx.set_status("等待模拟器启动");
            ctx.sleep_interruptible(3000);
            return false;
        }
        if (!in_launch_grace_period(ctx.vm_id(), 45) &&
            !is_game_process_running(ctx) &&
            profile.guard.auto_restart_on_crash) {
            restart_game_app(ctx, "检测到《部落冲突》进程未运行或已闪退");
            return false;
        }
        ctx.log_warn(kTaskTag, "暂未获取到模拟器画面，等待重试");
        return false;
    }

    // 2. Check black screen / frozen frame
    const bool is_black = Matcher::is_black_screen(frame, 8.0);
    int black_sec = 0;
    update_black_screen_tracker(ctx.vm_id(), is_black, black_sec);

    if (is_black) {
        const int black_limit = std::max(20, std::min(45, profile.guard.freeze_restart_seconds));
        if (black_sec >= black_limit &&
            !in_launch_grace_period(ctx.vm_id(), 45) &&
            profile.guard.auto_restart_on_crash) {
            ctx.log_error(kTaskTag, "黑屏持续时间过长，触发重启", &frame);
            restart_game_app(ctx, "检测到持续黑屏");
            return false;
        }
        ctx.set_status("等待黑屏恢复");
        ctx.sleep_interruptible(2000);
        return false;
    }

    const int idle_sec = ctx.seconds_since_last_change();
    if (profile.guard.freeze_restart_seconds > 0 &&
        idle_sec >= profile.guard.freeze_restart_seconds &&
        !in_launch_grace_period(ctx.vm_id(), 45) &&
        profile.guard.auto_restart_on_crash) {
        ctx.log_error(kTaskTag,
                      "画面已连续 " + std::to_string(idle_sec) + " 秒无任何变化，判定卡死",
                      &frame);
        restart_game_app(ctx, "游戏画面卡死超时");
        return false;
    }

    // 3. Verify app foreground when screen is Unknown (respect 45s launch grace period)
    OcrResult cached_ocr;
    const ScreenState state = detect_screen_impl(ctx, frame, &cached_ocr);
    if (state == ScreenState::Unknown) {
        if (in_launch_grace_period(ctx.vm_id(), 45)) {
            ctx.set_status("等待游戏加载");
            ctx.sleep_interruptible(2500);
            return false;
        }
        if (!is_game_process_running(ctx) && profile.guard.auto_restart_on_crash) {
            restart_game_app(ctx, "检测到当前处于桌面且游戏已退出");
            return false;
        }
    }

    // 4. Handle special dialogs: Kicked by another device, Maintenance, Disconnected, Popups
    switch (state) {
        case ScreenState::KickedByOtherDevice: {
            const int wait_min = std::max(1, profile.guard.kick_wait_minutes);
            ctx.set_status("被顶号等待 " + std::to_string(wait_min) + " 分钟");
            ctx.log_warn(kTaskTag,
                         "检测到「已在另一台设备登录」（被顶号），按设置等待 " +
                             std::to_string(wait_min) + " 分钟后再重连");
            if (!ctx.sleep_interruptible(wait_min * 60 * 1000)) {
                return false;
            }
            ctx.reset_activity_timer();

            cv::Mat after;
            if (ctx.capture(after) && !after.empty()) {
                if (!ctx.tap_text(after, "重新载入", {}, 0.45f, 4000) &&
                    !ctx.tap_text(after, "重试", {}, 0.45f, 4000) &&
                    !ctx.tap_text(after, "重新连接", {}, 0.45f, 4000)) {
                    restart_game_app(ctx, "顶号等待结束，重新拉起游戏");
                }
            }
            return true;
        }

        case ScreenState::Maintenance: {
            ctx.set_status("服务器维护中");
            ctx.log_warn(kTaskTag, "检测到服务器维护提示，等待 3 分钟后重试");
            if (!ctx.sleep_interruptible(180 * 1000)) {
                return false;
            }
            ctx.reset_activity_timer();
            cv::Mat after;
            if (ctx.capture(after) && !after.empty()) {
                ctx.tap_text(after, "重试", {}, 0.45f, 3000);
            }
            return false;
        }

        case ScreenState::Disconnected: {
            const int tries = record_disconnect_retry(ctx.vm_id());
            ctx.set_status("断线重连中");
            ctx.log_warn(kTaskTag, "检测到断线提示（第 " + std::to_string(tries) + " 次），尝试点击重连");
            if (tries >= 3) {
                restart_game_app(ctx, "断线重连连续多次失败");
                reset_disconnect_counter(ctx.vm_id());
                return false;
            }
            const OcrResult& d_ocr = !cached_ocr.lines.empty() ? cached_ocr : ctx.ocr(frame);
            if (auto line = find_line_any(d_ocr, {"重新载入游戏", "重新载入", "重试", "重新连接"}, 0.35f, true)) {
                tap_ocr_line(ctx, *line, 3500);
            } else {
                const auto p = scale_pt(frame, 640, 460);
                ctx.tap_random(p.first, p.second, 5);
                ctx.sleep_interruptible(3500);
            }
            ctx.reset_activity_timer();
            return true;
        }

        case ScreenState::HomeVillage: {
            reset_disconnect_counter(ctx.vm_id());
            return true;
        }

        case ScreenState::PopupOverlay: {
            if (profile.guard.popup_auto_close) {
                close_popups_impl(ctx, frame, &cached_ocr);
            }
            return true;
        }

        case ScreenState::Loading: {
            ctx.set_status("加载游戏中");
            ctx.sleep_interruptible(2000);
            return true;
        }

        default:
            return true;
    }
}

void estimate_resource_bar_pcts(const cv::Mat& frame,
                                int& out_gold_pct,
                                int& out_elixir_pct,
                                int& out_dark_pct,
                                bool include_dark) {
    out_gold_pct = -1;
    out_elixir_pct = -1;
    out_dark_pct = -1;
    if (frame.empty() || frame.cols < 320 || frame.rows < 180) {
        return;
    }
    // Clean bottom strip of each resource bar (strictly below white digits & above black border)
    const RectI gold_bar = scale_roi(frame, 998, 48, 229, 6);
    const RectI elixir_bar = scale_roi(frame, 998, 97, 229, 6);
    const RectI dark_bar = scale_roi(frame, 1064, 147, 163, 6);

    // Gold: bright yellow/amber fill (observed H=24..25, S=214..241, V=196..245)
    out_gold_pct = estimate_bar_fill_pct(
        frame, gold_bar, cv::Scalar(18, 150, 120), cv::Scalar(34, 255, 255));
    // Elixir: magenta/purple fill (observed H=149..151, S=182..203, V=170..193)
    out_elixir_pct = estimate_bar_fill_pct(
        frame, elixir_bar, cv::Scalar(140, 130, 100), cv::Scalar(165, 255, 255));
    // Dark Elixir: deep dark-purple fill (observed H=140..142, S=168..192, V=46..57)
    if (include_dark) {
        out_dark_pct = estimate_bar_fill_pct(
            frame, dark_bar, cv::Scalar(130, 100, 28), cv::Scalar(160, 240, 110));
    }
}

bool read_home_resources(TaskContext& ctx, ResourceSnapshot& out_res) {
    out_res = ResourceSnapshot{};

    cv::Mat frame;
    if (!ctx.capture(frame) || frame.empty()) {
        return false;
    }

    // Top-right resource panel (widened left to detect overlapping resource storage tooltip)
    const RectI panel_roi = scale_roi(frame, 890, 10, 329, 155);
    const RectI gold_roi = scale_roi(frame, 996, 18, 222, 42);
    const RectI elixir_roi = scale_roi(frame, 996, 69, 222, 42);
    const RectI dark_roi = scale_roi(frame, 1052, 120, 166, 42);
    const RectI builder_roi = scale_roi(frame, 1118, 505, 86, 82);
    const RectI builder_legacy_roi = scale_roi(frame, 480, 18, 175, 50);

    // Single DBNet+CRNN pass over the top-right resource panel, merging horizontal fragments per row
    OcrResult panel_ocr = ctx.ocr(frame, panel_roi);
    if (contains_any(panel_ocr.full_text, {"最大储量", "每小时产量", "宝库中"})) {
        ctx.log_debug(kTaskTag, "检测到资源储量浮窗遮挡，点击空白处关闭后重读");
        const auto safe_pt = scale_pt(frame, 450, 18);
        ctx.tap_random(safe_pt.first, safe_pt.second, 3);
        ctx.sleep_interruptible(450);
        cv::Mat refreshed;
        if (ctx.capture(refreshed) && !refreshed.empty()) {
            frame = std::move(refreshed);
            panel_ocr = ctx.ocr(frame, panel_roi);
        }
    }
    std::sort(panel_ocr.lines.begin(), panel_ocr.lines.end(), [](const OcrLine& a, const OcrLine& b) {
        return a.x < b.x;
    });
    const int y_split1 = scale_pt(frame, 0, 62).second;
    const int y_split2 = scale_pt(frame, 0, 113).second;
    const int bar_min_x = scale_pt(frame, 990, 0).first;
    const int dark_min_x = scale_pt(frame, 1048, 0).first;
    std::string gold_str, elixir_str, dark_str;
    for (const auto& line : panel_ocr.lines) {
        if (line.x < bar_min_x || contains_any(line.text, {"天", "小时", "分钟", "秒"})) {
            continue;
        }
        const int cy = line.y + line.h / 2;
        if (cy < y_split1) {
            gold_str += line.text;
        } else if (cy < y_split2) {
            elixir_str += line.text;
        } else if (line.x >= dark_min_x) {
            dark_str += line.text;
        }
    }
    if (auto val = OcrEngine::parse_integer(gold_str); val && *val <= 200000000) out_res.gold = *val;
    if (auto val = OcrEngine::parse_integer(elixir_str); val && *val <= 200000000) out_res.elixir = *val;
    if (auto val = OcrEngine::parse_integer(dark_str); val && *val <= 10000000) out_res.dark = *val;
    if (out_res.gold < 0) {
        if (auto g = ctx.ocr_number(frame, gold_roi); g && *g <= 200000000) out_res.gold = *g;
    }
    if (out_res.elixir < 0) {
        if (auto e = ctx.ocr_number(frame, elixir_roi); e && *e <= 200000000) out_res.elixir = *e;
    }
    if (out_res.dark < 0) {
        if (auto d = ctx.ocr_number(frame, dark_roi); d && *d <= 10000000) out_res.dark = *d;
    }

    // Estimate storage fill percentage from the digit-free bottom strip of each bar
    estimate_resource_bar_pcts(
        frame, out_res.gold_pct, out_res.elixir_pct, out_res.dark_pct, out_res.dark >= 0);

    // Check "满" from existing panel_ocr lines first; only run targeted single-row OCR if pct >= 92 and value missed
    for (const auto& line : panel_ocr.lines) {
        if (line.text.find("满") == std::string::npos) {
            continue;
        }
        const int cy = line.y + line.h / 2;
        if (cy < y_split1) {
            out_res.gold_pct = 100;
        } else if (cy < y_split2) {
            out_res.elixir_pct = 100;
        } else if (line.x >= dark_min_x) {
            out_res.dark_pct = 100;
        }
    }
    if (out_res.gold < 0 && out_res.gold_pct >= 92 &&
        ctx.find_text(frame, "满", gold_roi, 0.45f).has_value()) {
        out_res.gold_pct = 100;
    }
    if (out_res.elixir < 0 && out_res.elixir_pct >= 92 &&
        ctx.find_text(frame, "满", elixir_roi, 0.45f).has_value()) {
        out_res.elixir_pct = 100;
    }
    if (out_res.dark >= 0 && out_res.dark_pct >= 92 && out_res.dark_pct < 100 &&
        ctx.find_text(frame, "满", dark_roi, 0.45f).has_value()) {
        out_res.dark_pct = 100;
    }

    // Parse builder availability (e.g. "1/6") from bottom-right HUD, fallback to 2x white-text line rec & legacy HUD
    int free_b = -1;
    int total_b = -1;
    for (const RectI& b_roi : {builder_roi, builder_legacy_roi}) {
        const OcrResult builder_ocr = ctx.ocr(frame, b_roi);
        for (const auto& line : builder_ocr.lines) {
            if (parse_fraction_pair(line.text, free_b, total_b).has_value()) {
                out_res.free_builders = free_b;
                out_res.total_builders = total_b;
                break;
            }
        }
        if (out_res.total_builders > 0) {
            break;
        }
    }
    if (out_res.total_builders <= 0) {
        const RectI tight_builder_roi = scale_roi(frame, 1132, 546, 66, 36);
        cv::Mat b_crop = Matcher::crop_roi(frame, tight_builder_roi);
        if (!b_crop.empty()) {
            cv::Mat up;
            cv::resize(b_crop, up, cv::Size(), 2.0, 2.0, cv::INTER_CUBIC);
            const OcrResult direct_r = ctx.ocr_engine().recognize_line(up);
            if (parse_fraction_pair(direct_r.full_text, free_b, total_b).has_value()) {
                out_res.free_builders = free_b;
                out_res.total_builders = total_b;
            } else {
                cv::Mat hsv, mask;
                cv::cvtColor(up, hsv, cv::COLOR_BGR2HSV);
                cv::inRange(hsv, cv::Scalar(0, 0, 195), cv::Scalar(180, 85, 255), mask);
                cv::Mat canvas(up.size(), CV_8UC3, cv::Scalar(255, 255, 255));
                canvas.setTo(cv::Scalar(0, 0, 0), mask);
                cv::Mat padded;
                cv::copyMakeBorder(canvas, padded, 8, 8, 12, 12,
                                   cv::BORDER_CONSTANT, cv::Scalar(255, 255, 255));
                const OcrResult w_r = ctx.ocr_engine().recognize_line(padded);
                if (parse_fraction_pair(w_r.full_text, free_b, total_b).has_value()) {
                    out_res.free_builders = free_b;
                    out_res.total_builders = total_b;
                }
            }
        }
    }

    out_res.valid = (out_res.gold >= 0 || out_res.elixir >= 0);
    if (out_res.valid) {
        ctx.log_debug(kTaskTag,
                      "资源读数: 金=" + std::to_string(out_res.gold) +
                          "(" + std::to_string(out_res.gold_pct) + "%) 水=" +
                          std::to_string(out_res.elixir) +
                          "(" + std::to_string(out_res.elixir_pct) + "%) 黑=" +
                          std::to_string(out_res.dark) +
                          "(" + std::to_string(out_res.dark_pct) + "%) 工人=" +
                          std::to_string(out_res.free_builders) + "/" +
                          std::to_string(out_res.total_builders));
    }
    return out_res.valid;
}

std::optional<std::pair<int, int>> find_top_right_red_close_x(const cv::Mat& frame) {
    if (frame.empty() || frame.cols <= 0 || frame.rows <= 0) {
        return std::nullopt;
    }
    const RectI roi = scale_roi(frame, 980, 4, 298, 136);
    cv::Mat sub = Matcher::crop_roi(frame, roi);
    if (sub.empty()) {
        return std::nullopt;
    }

    cv::Mat hsv;
    cv::cvtColor(sub, hsv, cv::COLOR_BGR2HSV);
    cv::Mat red1, red2, m_red;
    cv::inRange(hsv, cv::Scalar(0, 130, 130), cv::Scalar(10, 255, 255), red1);
    cv::inRange(hsv, cv::Scalar(170, 130, 130), cv::Scalar(180, 255, 255), red2);
    cv::bitwise_or(red1, red2, m_red);

    cv::Mat kernel = cv::getStructuringElement(cv::MORPH_RECT, cv::Size(3, 3));
    cv::morphologyEx(m_red, m_red, cv::MORPH_CLOSE, kernel);

    std::vector<std::vector<cv::Point>> contours;
    cv::findContours(m_red, contours, cv::RETR_EXTERNAL, cv::CHAIN_APPROX_SIMPLE);

    const double min_sz = 24.0 * static_cast<double>(frame.cols) / 1280.0;
    std::optional<std::pair<int, int>> best;
    for (const auto& c : contours) {
        const cv::Rect br = cv::boundingRect(c);
        if (br.width < min_sz || br.height < min_sz) {
            continue;
        }
        const double asp = static_cast<double>(br.width) / std::max(1, br.height);
        if (asp < 0.72 || asp > 1.38) {
            continue;
        }
        const cv::Mat patch = hsv(br);
        int white_px = 0;
        const int total_px = patch.rows * patch.cols;
        for (int y = 0; y < patch.rows; ++y) {
            const cv::Vec3b* row = patch.ptr<cv::Vec3b>(y);
            for (int x = 0; x < patch.cols; ++x) {
                if (row[x][1] < 55 && row[x][2] > 195) {
                    ++white_px;
                }
            }
        }
        const double white_ratio = (total_px > 0) ? (static_cast<double>(white_px) / total_px) : 0.0;
        if (white_ratio >= 0.08 && white_ratio <= 0.55) {
            const int cx = roi.x + br.x + br.width / 2;
            const int cy = roi.y + br.y + br.height / 2;
            if (!best.has_value() || cx > best->first) {
                best = std::make_pair(cx, cy);
            }
        }
    }
    return best;
}

bool read_account_identity(TaskContext& ctx, const cv::Mat& frame, std::string& out_name, int& out_xp) {
    out_name.clear();
    out_xp = 0;
    if (frame.empty() || frame.cols <= 0 || frame.rows <= 0) {
        return false;
    }

    auto make_white_text_canvas = [&](const RectI& roi, int min_v, int max_s) -> cv::Mat {
        cv::Mat crop = Matcher::crop_roi(frame, roi);
        if (crop.empty()) return {};
        cv::Mat up;
        cv::resize(crop, up, cv::Size(), 2.0, 2.0, cv::INTER_CUBIC);
        cv::Mat hsv, mask;
        cv::cvtColor(up, hsv, cv::COLOR_BGR2HSV);
        cv::inRange(hsv, cv::Scalar(0, 0, min_v), cv::Scalar(180, max_s, 255), mask);
        cv::Mat canvas(up.size(), CV_8UC3, cv::Scalar(255, 255, 255));
        canvas.setTo(cv::Scalar(0, 0, 0), mask);
        cv::Mat padded;
        cv::copyMakeBorder(canvas, padded, 8, 8, 12, 12, cv::BORDER_CONSTANT, cv::Scalar(255, 255, 255));
        return padded;
    };

    // Calibrated on 1280x720 HomeVillage top-left XP star (white digits with dark outline on cyan star)
    auto try_parse_xp = [&](const RectI& roi) -> int {
        if (auto val = ctx.ocr_number(frame, roi)) {
            if (*val >= 1 && *val <= 999) {
                return static_cast<int>(*val);
            }
        }
        cv::Mat crop = Matcher::crop_roi(frame, roi);
        if (!crop.empty()) {
            cv::Mat up;
            cv::resize(crop, up, cv::Size(), 2.0, 2.0, cv::INTER_CUBIC);
            const OcrResult r = ctx.ocr_engine().recognize_line(up);
            if (auto val = OcrEngine::parse_integer(r.full_text)) {
                if (*val >= 1 && *val <= 999) {
                    return static_cast<int>(*val);
                }
            }
        }
        cv::Mat white_canvas = make_white_text_canvas(roi, 195, 85);
        if (!white_canvas.empty()) {
            const OcrResult r = ctx.ocr_engine().recognize_line(white_canvas);
            if (auto val = OcrEngine::parse_integer(r.full_text)) {
                if (*val >= 1 && *val <= 999) {
                    return static_cast<int>(*val);
                }
            }
        }
        return 0;
    };

    out_xp = try_parse_xp(scale_roi(frame, 10, 20, 58, 34));
    if (out_xp <= 0) {
        out_xp = try_parse_xp(scale_roi(frame, 6, 14, 72, 48));
    }

    auto sanitize_name = [](std::string t) -> std::string {
        auto is_ascii_trim = [](unsigned char c) {
            return c < 0x80 && (std::isspace(c) != 0 || std::ispunct(c) != 0);
        };
        while (!t.empty() && is_ascii_trim(static_cast<unsigned char>(t.front()))) {
            t.erase(t.begin());
        }
        while (!t.empty() && is_ascii_trim(static_cast<unsigned char>(t.back()))) {
            t.pop_back();
        }
        if (t.size() < 2) return "";
        const bool all_ascii_digit_or_punct = std::all_of(t.begin(), t.end(), [](unsigned char c) {
            return c < 0x80 && (std::isdigit(c) != 0 || std::ispunct(c) != 0 || std::isspace(c) != 0);
        });
        return all_ascii_digit_or_punct ? "" : t;
    };

    // Player name sits around (188..450, 38..90), below "第1关" and right of shield/level crest
    const RectI name_roi = scale_roi(frame, 188, 38, 260, 54);
    const int min_name_cy = scale_pt(frame, 0, 42).second;
    const OcrResult name_ocr = ctx.ocr(frame, name_roi);
    float best_conf = -1.0f;
    std::string candidate;
    for (const auto& ln : name_ocr.lines) {
        if (ln.y + ln.h / 2 < min_name_cy) continue;
        std::string t = sanitize_name(ln.text);
        if (t.empty()) continue;
        if (ln.confidence > best_conf) {
            best_conf = ln.confidence;
            candidate = std::move(t);
        }
    }

    // Fallback for short CJK names over bright grass where DBNet skips tiny white outline glyphs
    if (candidate.empty()) {
        const RectI tight_name_roi = scale_roi(frame, 198, 44, 190, 34);
        cv::Mat crop = Matcher::crop_roi(frame, tight_name_roi);
        if (!crop.empty()) {
            cv::Mat up;
            cv::resize(crop, up, cv::Size(), 2.0, 2.0, cv::INTER_CUBIC);
            const OcrResult r_up = ctx.ocr_engine().recognize_line(up);
            candidate = sanitize_name(r_up.full_text);
        }
        if (candidate.empty()) {
            cv::Mat white_name = make_white_text_canvas(tight_name_roi, 200, 80);
            if (!white_name.empty()) {
                const OcrResult r_w = ctx.ocr_engine().recognize_line(white_name);
                candidate = sanitize_name(r_w.full_text);
            }
        }
    }

    if (candidate.empty()) {
        return false;
    }
    out_name = std::move(candidate);
    return true;
}

namespace {

bool is_home_plus_gem_visible(const cv::Mat& frame) {
    const RectI home_plus_roi = scale_roi(frame, 1055, 165, 55, 55);
    return Matcher::color_ratio_hsv(frame, home_plus_roi,
                                    cv::Scalar(35, 110, 90), cv::Scalar(85, 255, 255)) > 0.15;
}

double mean_v_roi(const cv::Mat& frame, const RectI& roi) {
    cv::Mat crop = Matcher::crop_roi(frame, roi);
    if (crop.empty()) {
        return 0.0;
    }
    cv::Mat hsv;
    cv::cvtColor(crop, hsv, cv::COLOR_BGR2HSV);
    return cv::mean(hsv)[2];
}

} // namespace

bool is_season_piggy_bank_scene(const cv::Mat& frame) {
    if (frame.empty() || is_home_plus_gem_visible(frame)) {
        return false;
    }
    const cv::Scalar mean_bgr = cv::mean(frame);
    const double brightness = (mean_bgr[0] + mean_bgr[1] + mean_bgr[2]) / 3.0;
    if (brightness < 25.0 || brightness > 210.0) {
        return false;
    }
    if (mean_v_roi(frame, scale_roi(frame, 20, 20, 120, 80)) > 62.0 ||
        mean_v_roi(frame, scale_roi(frame, 1140, 20, 120, 80)) > 62.0) {
        return false;
    }
    const double c_gold = Matcher::color_ratio_hsv(
        frame, scale_roi(frame, 540, 290, 200, 180),
        cv::Scalar(14, 100, 140), cv::Scalar(32, 255, 255));
    const double c_pink = Matcher::color_ratio_hsv(
        frame, scale_roi(frame, 520, 290, 240, 200),
        cv::Scalar(145, 70, 120), cv::Scalar(178, 255, 255));
    return c_gold >= 0.35 && c_pink >= 0.012;
}

bool is_normal_chest_scene(const cv::Mat& frame) {
    if (frame.empty() || is_home_plus_gem_visible(frame)) {
        return false;
    }
    const cv::Scalar mean_bgr = cv::mean(frame);
    const double brightness = (mean_bgr[0] + mean_bgr[1] + mean_bgr[2]) / 3.0;
    if (brightness < 25.0 || brightness > 210.0) {
        return false;
    }
    if (mean_v_roi(frame, scale_roi(frame, 20, 20, 120, 80)) > 65.0 ||
        mean_v_roi(frame, scale_roi(frame, 1140, 20, 120, 80)) > 65.0) {
        return false;
    }
    if (mean_v_roi(frame, scale_roi(frame, 480, 40, 320, 100)) < 120.0) {
        return false;
    }
    const RectI hammer_roi = scale_roi(frame, 505, 575, 270, 50);
    const double dark_h = Matcher::color_ratio_hsv(
        frame, hammer_roi, cv::Scalar(0, 0, 0), cv::Scalar(180, 255, 95));
    const double silver_h = Matcher::color_ratio_hsv(
        frame, hammer_roi, cv::Scalar(90, 15, 110), cv::Scalar(130, 120, 255));
    const double wood_h = Matcher::color_ratio_hsv(
        frame, hammer_roi, cv::Scalar(8, 50, 80), cv::Scalar(28, 200, 240));
    return dark_h >= 0.50 && silver_h >= 0.030 && wood_h >= 0.025;
}

} // namespace GuardTask
} // namespace coca
