#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include <windows.h>

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include "core/account_store.hpp"
#include "core/config.hpp"
#include "core/scheduler.hpp"
#include "core/task_context.hpp"
#include "driver/adb_driver.hpp"
#include "driver/ipc_driver.hpp"
#include "driver/mumu_manager.hpp"
#include "tasks/tasks.hpp"
#include "vision/matcher.hpp"
#include "vision/ocr_engine.hpp"

namespace fs = std::filesystem;

namespace {

int g_total_tests = 0;
int g_passed_tests = 0;
int g_failed_tests = 0;

#define CHECK(cond, msg)                                                                        \
    do {                                                                                        \
        ++g_total_tests;                                                                        \
        if (cond) {                                                                             \
            ++g_passed_tests;                                                                   \
        } else {                                                                                \
            ++g_failed_tests;                                                                   \
            std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << " (" << (msg) << ")\n";    \
        }                                                                                       \
    } while (false)

std::string fmt_hhmm(int total_minutes) {
    const int m = ((total_minutes % 1440) + 1440) % 1440;
    const int hh = m / 60;
    const int mm = m % 60;
    std::ostringstream oss;
    oss << std::setw(2) << std::setfill('0') << hh << ":"
        << std::setw(2) << std::setfill('0') << mm;
    return oss.str();
}

int local_minutes_now() {
    const auto now = std::chrono::system_clock::now();
    const auto tt = std::chrono::system_clock::to_time_t(now);
    std::tm tm_buf{};
    localtime_s(&tm_buf, &tt);
    return tm_buf.tm_hour * 60 + tm_buf.tm_min;
}

cv::Mat render_synthetic_text_bgr(const std::wstring& text1, const std::wstring& text2) {
    const int w = 640;
    const int h = 200;

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h; // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HDC hdc = CreateCompatibleDC(nullptr);
    HBITMAP hbmp = CreateDIBSection(hdc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    HGDIOBJ old_bmp = SelectObject(hdc, hbmp);

    RECT rc{0, 0, w, h};
    HBRUSH white_brush = static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH));
    FillRect(hdc, &rc, white_brush);

    HFONT font = CreateFontW(
        40, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei");
    HGDIOBJ old_font = SelectObject(hdc, font);
    SetTextColor(hdc, RGB(15, 15, 15));
    SetBkMode(hdc, TRANSPARENT);

    RECT r1{24, 24, w - 24, 96};
    DrawTextW(hdc, text1.c_str(), static_cast<int>(text1.size()), &r1, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    RECT r2{24, 104, w - 24, 176};
    DrawTextW(hdc, text2.c_str(), static_cast<int>(text2.size()), &r2, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    cv::Mat bgra(h, w, CV_8UC4, bits);
    cv::Mat bgr;
    cv::cvtColor(bgra, bgr, cv::COLOR_BGRA2BGR);

    SelectObject(hdc, old_font);
    DeleteObject(font);
    SelectObject(hdc, old_bmp);
    DeleteObject(hbmp);
    DeleteDC(hdc);
    return bgr;
}

void test_config_and_profiles() {
    std::cout << "\n--- [1] Config Defaults, JSON Round-Trip, Backup & Copy ---\n";

    const coca::VmProfile p0 = coca::VmProfile::make_default(0);
    const coca::VmProfile p1 = coca::VmProfile::make_default(1);
    const coca::VmProfile p2 = coca::VmProfile::make_default(2);

    // VM 0 defaults
    CHECK(p0.guard.kick_wait_minutes == 3, "VM0 kick_wait_minutes == 3");
    CHECK(p0.army.preset_label.find("2 龙宝 + 11 雷龙") != std::string::npos, "VM0 preset_label");
    CHECK(p0.army.troops.count("飞龙宝宝") && p0.army.troops.at("飞龙宝宝") == 2, "VM0 2 龙宝");
    CHECK(p0.army.troops.count("雷龙") && p0.army.troops.at("雷龙") == 11, "VM0 11 雷龙");
    CHECK(p0.ranked_war.war_donate_enabled == true, "VM0 war_donate_enabled == true");
    CHECK(p0.ranked_war.war_auto_start == false, "VM0 war_auto_start == false");
    CHECK(p0.ranked_war.war_donate_troops.at("熔炉") == 1, "VM0 war donate 熔炉 x1");
    CHECK(p0.ranked_war.war_donate_troops.at("女巫") == 2, "VM0 war donate 女巫 x2");
    CHECK(p0.ranked_war.war_donate_troops.at("英雄猎手") == 2, "VM0 war donate 英雄猎手 x2");
    CHECK(p0.donate.mode_switch_enabled == true, "VM0 mode_switch_enabled == true");
    CHECK(p0.upgrade.wall_enabled == true, "VM0 wall_enabled == true");
    CHECK(p0.upgrade.use_builder_potion == false, "VM0 use_builder_potion == false");
    CHECK(p0.upgrade.use_research_potion == false, "VM0 use_research_potion == false");

    // VM 1 defaults
    CHECK(p1.guard.kick_wait_minutes == 6, "VM1 kick_wait_minutes == 6");
    CHECK(p1.army.preset_label.find("超级飞龙") != std::string::npos, "VM1 超级飞龙 preset");
    CHECK(!p1.army.super_troops.empty() && p1.army.super_troops[0] == "超级飞龙", "VM1 super_troops 超级飞龙");
    CHECK(p1.ranked_war.war_auto_start == true, "VM1 war_auto_start == true");
    CHECK(p1.ranked_war.war_donate_enabled == false, "VM1 war_donate_enabled == false");
    CHECK(p1.donate.mode_switch_enabled == false, "VM1 mode_switch_enabled == false");
    CHECK(p1.upgrade.use_builder_potion == true, "VM1 use_builder_potion == true");
    CHECK(p1.upgrade.use_research_potion == true, "VM1 use_research_potion == true");
    CHECK(p1.upgrade.wall_enabled == false, "VM1 wall_enabled == false");

    // VM 2 defaults
    CHECK(p2.guard.kick_wait_minutes == 3, "VM2 kick_wait_minutes == 3");
    CHECK(p2.ranked_war.war_auto_start == false, "VM2 war_auto_start == false");
    CHECK(p2.ranked_war.war_donate_enabled == false, "VM2 war_donate_enabled == false");
    CHECK(p2.donate.mode_switch_enabled == false, "VM2 mode_switch_enabled == false");

    // Shared defaults: 12 pets, 10000 clan games target, zero prohibited terms
    for (const auto& p : {p0, p1, p2}) {
        CHECK(p.upgrade.pet_whitelist.size() == 12, "12 pets in default pet_whitelist");
        CHECK(p.daily.clan_games_target_points == 10000, "clan_games_target_points == 10000");

        nlohmann::json j = p;
        const std::string dumped = j.dump();
        CHECK(dumped.find("雷电飞龙") == std::string::npos, "no 雷电飞龙 in profile JSON");
        CHECK(dumped.find("雷电中枢") == std::string::npos, "no 雷电中枢 in profile JSON");
    }

    // JSON round-trip + tolerant partial JSON
    {
        nlohmann::json j0 = p0;
        coca::VmProfile rt;
        coca::from_json(j0, rt);
        CHECK(rt.vm_id == p0.vm_id, "round-trip vm_id");
        CHECK(rt.name == p0.name, "round-trip name");
        CHECK(rt.army.troops == p0.army.troops, "round-trip troops");
        CHECK(rt.ranked_war.war_donate_troops == p0.ranked_war.war_donate_troops, "round-trip war_donate_troops");

        // Alias deduplication & zero dropping on JSON load
        nlohmann::json j_alias = j0;
        j_alias["ranked_war"]["war_donate_troops"] = nlohmann::json{
            {"熔炉", 1}, {"烈焰熔炉", 1}, {"女巫", 2}, {"猎手", 2}, {"英雄猎手", 2}, {"飞龙", 0}
        };
        coca::VmProfile rt_alias;
        coca::from_json(j_alias, rt_alias);
        CHECK(rt_alias.ranked_war.war_donate_troops.size() == 3,
              "from_json deduplicates unit aliases & drops 0 entries");
        CHECK(rt_alias.ranked_war.war_donate_troops.count("猎手") == 0 &&
                  rt_alias.ranked_war.war_donate_troops.at("英雄猎手") == 2 &&
                  rt_alias.ranked_war.war_donate_troops.count("烈焰熔炉") == 0 &&
                  rt_alias.ranked_war.war_donate_troops.at("熔炉") == 1,
              "from_json canonicalizes aliases without double-counting");
        CHECK(rt.upgrade.pet_whitelist == p0.upgrade.pet_whitelist, "round-trip pet_whitelist");
        CHECK(rt.daily.clan_games_target_points == 10000, "round-trip clan_games_target_points");
        CHECK(!rt.army.use_player_army, "default use_player_army is false");

        // use_player_army == true JSON round-trip
        auto p_player = p0;
        p_player.army.use_player_army = true;
        nlohmann::json j_player = p_player;
        coca::VmProfile rt_player;
        coca::from_json(j_player, rt_player);
        CHECK(rt_player.army.use_player_army, "round-trip use_player_army == true");

        // Partial JSON preserves defaults for omitted fields
        nlohmann::json partial = {{"vm_id", 1}, {"battle", {{"min_gold", 222000}}}};
        coca::VmProfile partial_p = coca::VmProfile::make_default(1);
        coca::from_json(partial, partial_p);
        CHECK(partial_p.battle.min_gold == 222000, "partial JSON overrides min_gold");
        CHECK(partial_p.battle.min_elixir == 150000, "partial JSON preserves min_elixir default");
        CHECK(partial_p.ranked_war.war_auto_start == true, "partial JSON preserves war_auto_start");
    }

    // ConfigManager backup, restore, and copy_profile in isolated temp directory
    const fs::path tmp_data = fs::path("data/logs/test_cfg_tmp");
    std::error_code ec;
    fs::remove_all(tmp_data, ec);
    {
        coca::ConfigManager cfg(tmp_data.string());
        CHECK(cfg.load_all(), "ConfigManager::load_all() succeeds");

        auto prof2 = cfg.get_profile(2);
        prof2.battle.min_gold = 333333;
        CHECK(cfg.save_profile(2, prof2, true), "save_profile VM2 creates initial file");

        prof2.battle.min_gold = 444444;
        CHECK(cfg.save_profile(2, prof2, true), "save_profile VM2 creates backup");

        auto backups = cfg.list_backups(2);
        CHECK(!backups.empty(), "list_backups(2) returns at least 1 backup");
        if (!backups.empty()) {
            const std::string bak_name = backups.front().filename;
            CHECK(cfg.restore_backup(2, bak_name), "restore_backup(2) succeeds");
            CHECK(cfg.get_profile(2).battle.min_gold == 333333, "restored profile has previous min_gold");
        }

        CHECK(cfg.copy_profile(2, 0), "copy_profile(2, 0) succeeds");
        const auto copied = cfg.get_profile(2);
        CHECK(copied.vm_id == 2, "copied profile retains dst vm_id=2");
        CHECK(copied.army.troops == cfg.get_profile(0).army.troops, "copied profile has VM0 troops");
        CHECK(copied.ranked_war.war_donate_enabled == true, "copied profile has VM0 war_donate_enabled");

        auto p_player_sum = cfg.get_profile(2);
        p_player_sum.army.use_player_army = true;
        CHECK(cfg.save_profile(2, p_player_sum, false), "save_profile VM2 with use_player_army");
        CHECK(cfg.profile_summary(2).find("使用玩家当前配兵") != std::string::npos,
              "profile_summary shows 使用玩家当前配兵 when enabled");

        nlohmann::json alias_j = {
            {"pet_whitelist", {"啊啾", "凤凰", "水母", "渡鸦", "愤怒水母"}}
        };
        coca::UpgradeSettings parsed_u = alias_j.get<coca::UpgradeSettings>();
        const std::vector<std::string> expected_pets{"阿啾", "凤凰", "愤怒水母", "贪婪渡鸦"};
        CHECK(parsed_u.pet_whitelist == expected_pets,
              "UpgradeSettings normalizes legacy pet aliases without duplicates");
    }
    fs::remove_all(tmp_data, ec);
}

void test_donate_evaluate_mode() {
    std::cout << "\n--- [2] DonateTask::evaluate_mode Schedule & Hysteresis ---\n";

    coca::VmProfile prof = coca::VmProfile::make_default(0);
    prof.donate.mode_switch_enabled = true;

    // 2a. Schedule switch: verify 08:00-22:00 daytime vs overnight relative to local clock
    {
        prof.donate.switch_trigger = "schedule";
        const int now_min = local_minutes_now();

        // Standard 08:00-22:00 window check matching current local time
        prof.donate.schedule_donate_start = "08:00";
        prof.donate.schedule_donate_end = "22:00";
        coca::DonateModeState prev{}, out{};
        coca::ResourceSnapshot res{};
        const auto m_std = coca::DonateTask::evaluate_mode(prof, prev, res, out);
        const bool expected_std = (now_min >= 8 * 60 && now_min < 22 * 60);
        CHECK(m_std == (expected_std ? coca::BotMode::DonateOnly : coca::BotMode::Normal),
              "08:00-22:00 window matches current local time");

        // Dynamic daytime/inside window containing now_min
        prof.donate.schedule_donate_start = fmt_hhmm(now_min - 30);
        prof.donate.schedule_donate_end = fmt_hhmm(now_min + 30);
        if (now_min >= 30 && now_min < 1410) {
            CHECK(coca::DonateTask::evaluate_mode(prof, prev, res, out) == coca::BotMode::DonateOnly,
                  "inside [now-30, now+30] enters DonateOnly");
        }

        // Dynamic outside window (Normal)
        prof.donate.schedule_donate_start = fmt_hhmm(now_min + 60);
        prof.donate.schedule_donate_end = fmt_hhmm(now_min + 120);
        if (now_min < 1320) {
            CHECK(coca::DonateTask::evaluate_mode(prof, prev, res, out) == coca::BotMode::Normal,
                  "outside [now+60, now+120] stays Normal");
        }

        // Explicit overnight wrap (start > end) that INCLUDES now_min
        if (now_min >= 60) {
            prof.donate.schedule_donate_start = fmt_hhmm(now_min - 30);
            prof.donate.schedule_donate_end = "00:15";
            if (now_min >= 15) { // start > end guaranteed because now_min >= 60 -> start >= 00:30 > 00:15
                CHECK(coca::DonateTask::evaluate_mode(prof, prev, res, out) == coca::BotMode::DonateOnly,
                      "overnight wrap (start > end) containing now enters DonateOnly");
            }
        }

        // Explicit overnight wrap (start > end) that EXCLUDES now_min (when daytime 01:00..23:00)
        if (now_min >= 60 && now_min < 23 * 60) {
            prof.donate.schedule_donate_start = "23:30";
            prof.donate.schedule_donate_end = "00:30";
            CHECK(coca::DonateTask::evaluate_mode(prof, prev, res, out) == coca::BotMode::Normal,
                  "overnight wrap 23:30-00:30 outside daytime returns Normal");
        }
    }

    // 2b. Resource hysteresis (>=90% enter, 60% stays DonateOnly, <=30% exits to Normal)
    {
        prof.donate.switch_trigger = "resource";
        prof.donate.resource_enter_donate_pct = 90;
        prof.donate.resource_exit_donate_pct = 30;

        coca::DonateModeState s0{};
        coca::DonateModeState s1{};
        coca::DonateModeState s2{};
        coca::DonateModeState s3{};
        coca::DonateModeState s4{};

        // 60% starting from Normal -> stays Normal
        coca::ResourceSnapshot r60;
        r60.valid = true;
        r60.gold_pct = 60;
        r60.elixir_pct = 60;
        r60.dark_pct = 60;
        CHECK(coca::DonateTask::evaluate_mode(prof, s0, r60, s1) == coca::BotMode::Normal,
              "60% from Normal stays Normal");

        // >= 90% -> enters DonateOnly
        coca::ResourceSnapshot r92;
        r92.valid = true;
        r92.gold_pct = 92;
        r92.elixir_pct = 95;
        r92.dark_pct = 90;
        CHECK(coca::DonateTask::evaluate_mode(prof, s1, r92, s2) == coca::BotMode::DonateOnly,
              ">=90% enters DonateOnly");
        CHECK(s2.entered_by_resource == true, "entered_by_resource == true");

        // 60% from DonateOnly -> stays DonateOnly (hysteresis band)
        CHECK(coca::DonateTask::evaluate_mode(prof, s2, r60, s3) == coca::BotMode::DonateOnly,
              "60% from DonateOnly stays DonateOnly");

        // <= 30% -> exits to Normal
        coca::ResourceSnapshot r30;
        r30.valid = true;
        r30.gold_pct = 30;
        r30.elixir_pct = 65;
        r30.dark_pct = 65;
        CHECK(coca::DonateTask::evaluate_mode(prof, s3, r30, s4) == coca::BotMode::Normal,
              "<=30% exits DonateOnly to Normal");
        CHECK(s4.entered_by_resource == false, "entered_by_resource == false after exit");
    }

    // 2b2. Combined trigger ("both"): inside schedule enters when all resources > exit_pct;
    //      >= enter_pct forces DonateOnly even outside schedule (hysteresis until <= exit_pct).
    {
        const int now_min = local_minutes_now();
        if (now_min >= 30 && now_min < 1410) {
            prof.donate.switch_trigger = "both";
            prof.donate.schedule_donate_start = fmt_hhmm(now_min - 30);
            prof.donate.schedule_donate_end = fmt_hhmm(now_min + 30);
            prof.donate.resource_enter_donate_pct = 90;
            prof.donate.resource_exit_donate_pct = 60;

            auto make_res = [](int g, int e, int d) {
                coca::ResourceSnapshot r{};
                r.valid = true;
                r.gold_pct = g;
                r.elixir_pct = e;
                r.dark_pct = d;
                return r;
            };

            // Inside schedule + above exit_pct (65% > 60%) -> immediately DonateOnly
            coca::DonateModeState s_sched_65{};
            CHECK(coca::DonateTask::evaluate_mode(
                      prof, coca::DonateModeState{}, make_res(65, 65, 65), s_sched_65) ==
                      coca::BotMode::DonateOnly,
                  "both: inside schedule + 65% (>60%) enters DonateOnly");

            // Inside schedule + 100%/100%/86% (VM #0 case) -> immediately DonateOnly
            coca::DonateModeState s_sched_vm0{};
            CHECK(coca::DonateTask::evaluate_mode(
                      prof, coca::DonateModeState{}, make_res(100, 100, 86), s_sched_vm0) ==
                      coca::BotMode::DonateOnly,
                  "both: inside schedule + 100%/100%/86% (>60%) enters DonateOnly");

            // Inside schedule + <= exit_pct (55% <= 60%) -> stays/exits to Normal
            coca::DonateModeState s_sched_low{};
            CHECK(coca::DonateTask::evaluate_mode(
                      prof, s_sched_65, make_res(55, 95, 95), s_sched_low) ==
                      coca::BotMode::Normal,
                  "both: inside schedule + 55% (<=60%) returns Normal");

            // Inside schedule + >= enter_pct (95%) -> DonateOnly & entered_by_resource=true
            coca::DonateModeState s_in_high{};
            CHECK(coca::DonateTask::evaluate_mode(
                      prof, coca::DonateModeState{}, make_res(95, 95, 95), s_in_high) ==
                      coca::BotMode::DonateOnly,
                  "both: inside schedule + >=90% enters DonateOnly");
            CHECK(s_in_high.entered_by_resource == true,
                  "both: >=90% sets entered_by_resource=true");

            if (now_min < 1320) {
                prof.donate.schedule_donate_start = fmt_hhmm(now_min + 60);
                prof.donate.schedule_donate_end = fmt_hhmm(now_min + 120);

                // Outside schedule + >= enter_pct (95%) -> forced DonateOnly
                coca::DonateModeState s_out_high{};
                CHECK(coca::DonateTask::evaluate_mode(
                          prof, coca::DonateModeState{}, make_res(95, 95, 95), s_out_high) ==
                          coca::BotMode::DonateOnly,
                      "both: outside schedule + >=90% forces DonateOnly");
                CHECK(s_out_high.entered_by_resource == true,
                      "both: forced >=90% outside schedule sets entered_by_resource=true");

                // Outside schedule + 70% from forced DonateOnly -> stays DonateOnly (hysteresis)
                coca::DonateModeState s_out_hold{};
                CHECK(coca::DonateTask::evaluate_mode(
                          prof, s_out_high, make_res(70, 70, 70), s_out_hold) ==
                          coca::BotMode::DonateOnly,
                      "both: outside schedule + 70% from forced DonateOnly stays DonateOnly");

                // Outside schedule + 70% from Normal -> stays Normal
                coca::DonateModeState s_out_norm{};
                CHECK(coca::DonateTask::evaluate_mode(
                          prof, coca::DonateModeState{}, make_res(70, 70, 70), s_out_norm) ==
                          coca::BotMode::Normal,
                      "both: outside schedule + 70% from Normal stays Normal");

                // Outside schedule + 55% (<=60%) from DonateOnly -> exits to Normal
                coca::DonateModeState s_out_exit{};
                CHECK(coca::DonateTask::evaluate_mode(
                          prof, s_out_hold, make_res(55, 70, 70), s_out_exit) ==
                          coca::BotMode::Normal,
                      "both: outside schedule + 55% (<=60%) exits DonateOnly to Normal");
            }
        }
    }

    // 2c. Disabled mode_switch_enabled always returns Normal
    {
        prof.donate.mode_switch_enabled = false;
        coca::DonateModeState prev{};
        prev.mode = coca::BotMode::DonateOnly;
        prev.entered_by_resource = true;
        coca::DonateModeState out{};
        coca::ResourceSnapshot r99;
        r99.valid = true;
        r99.gold_pct = 99;
        r99.elixir_pct = 99;
        r99.dark_pct = 99;
        CHECK(coca::DonateTask::evaluate_mode(prof, prev, r99, out) == coca::BotMode::Normal,
              "mode_switch_enabled=false forces Normal");
    }
}

void test_resource_bar_fill_estimation() {
    std::cout << "\n--- [2b] GuardTask::estimate_resource_bar_pcts Regression ---\n";

    // 1. Synthetic 1280x720 full bars with white digit overlays in upper rows
    {
        cv::Mat synth(720, 1280, CV_8UC3, cv::Scalar(40, 40, 40));
        cv::rectangle(synth, cv::Rect(996, 24, 232, 31), cv::Scalar(13, 192, 231), cv::FILLED);
        cv::rectangle(synth, cv::Rect(996, 73, 232, 31), cv::Scalar(193, 40, 193), cv::FILLED);
        cv::rectangle(synth, cv::Rect(1062, 123, 166, 31), cv::Scalar(51, 13, 41), cv::FILLED);

        // Simulate white digits in upper bar area (must NOT affect bottom clean strip)
        cv::rectangle(synth, cv::Rect(1030, 26, 190, 22), cv::Scalar(255, 255, 255), cv::FILLED);
        cv::rectangle(synth, cv::Rect(1030, 76, 190, 21), cv::Scalar(255, 255, 255), cv::FILLED);
        cv::rectangle(synth, cv::Rect(1080, 126, 140, 20), cv::Scalar(255, 255, 255), cv::FILLED);

        int g_pct = -1, e_pct = -1, d_pct = -1;
        coca::GuardTask::estimate_resource_bar_pcts(synth, g_pct, e_pct, d_pct, true);
        CHECK(g_pct == 100, "synthetic full gold bar (with white digits) == 100%");
        CHECK(e_pct == 100, "synthetic full elixir bar (with white digits) == 100%");
        CHECK(d_pct == 100, "synthetic full dark bar (with white digits) == 100%");

        // Feed into vm_0-like "both" mode evaluation during active schedule
        coca::VmProfile prof = coca::VmProfile::make_default(0);
        const int now_min = local_minutes_now();
        prof.donate.mode_switch_enabled = true;
        prof.donate.switch_trigger = "both";
        prof.donate.schedule_donate_start = fmt_hhmm(now_min - 30);
        prof.donate.schedule_donate_end = fmt_hhmm(now_min + 30);
        prof.donate.resource_enter_donate_pct = 90;
        prof.donate.resource_exit_donate_pct = 60;

        coca::ResourceSnapshot res;
        res.valid = true;
        res.gold = 31000000;
        res.elixir = 31000000;
        res.dark = 520000;
        res.gold_pct = g_pct;
        res.elixir_pct = e_pct;
        res.dark_pct = d_pct;
        coca::DonateModeState out_state{};
        if (now_min >= 30 && now_min < 1410) {
            CHECK(coca::DonateTask::evaluate_mode(prof, coca::DonateModeState{}, res, out_state) ==
                      coca::BotMode::DonateOnly,
                  "full bar estimate triggers DonateOnly in 'both' mode");
        }
    }

    // 2. Empty bars with distracting matching colors only on the left half
    {
        cv::Mat empty_bars(720, 1280, CV_8UC3, cv::Scalar(70, 70, 70));
        cv::rectangle(empty_bars, cv::Rect(998, 48, 80, 6), cv::Scalar(13, 192, 231), cv::FILLED);
        cv::rectangle(empty_bars, cv::Rect(998, 97, 80, 6), cv::Scalar(193, 40, 193), cv::FILLED);
        cv::rectangle(empty_bars, cv::Rect(1064, 147, 50, 6), cv::Scalar(51, 13, 41), cv::FILLED);

        int g_pct = -1, e_pct = -1, d_pct = -1;
        coca::GuardTask::estimate_resource_bar_pcts(empty_bars, g_pct, e_pct, d_pct, true);
        CHECK(g_pct == 0 && e_pct == 0 && d_pct == 0,
              "empty right-edge bars ignore left-side scenery noise");
    }

    // 3. Real saved CoC screenshots (skip gracefully if absent)
    const std::string scratch =
        R"(C:\Users\elysia\.gemini\antigravity\brain\0bbdcbf8-c496-4252-8e76-ebf78ac7716a\scratch)";
    const std::string uploaded =
        R"(C:\Users\elysia\.gemini\antigravity\brain\0bbdcbf8-c496-4252-8e76-ebf78ac7716a\.user_uploaded)";

    if (cv::Mat f = cv::imread(scratch + "\\final_vm0_home.png"); !f.empty()) {
        int g = -1, e = -1, d = -1;
        coca::GuardTask::estimate_resource_bar_pcts(f, g, e, d, true);
        std::cout << "  [real final_vm0_home] G=" << g << "% E=" << e << "% D=" << d << "%\n";
        CHECK(g >= 58 && g <= 67, "final_vm0_home gold_pct in [58, 67]");
        CHECK(e >= 0 && e <= 8, "final_vm0_home elixir_pct <= 8");
        CHECK(d >= 5 && d <= 16, "final_vm0_home dark_pct in [5, 16]");
    }
    if (cv::Mat f = cv::imread(scratch + "\\vm2_clean_home.png"); !f.empty()) {
        int g = -1, e = -1, d = -1;
        coca::GuardTask::estimate_resource_bar_pcts(f, g, e, d, true);
        std::cout << "  [real vm2_clean_home] G=" << g << "% E=" << e << "% D=" << d << "%\n";
        CHECK(g >= 10 && g <= 18, "vm2_clean_home gold_pct in [10, 18]");
        CHECK(e >= 14 && e <= 22, "vm2_clean_home elixir_pct in [14, 22]");
        CHECK(d >= 14 && d <= 24, "vm2_clean_home dark_pct in [14, 24]");
    }
    if (cv::Mat f = cv::imread(uploaded + "\\media_1796443941824_31c1e17d.jpg"); !f.empty()) {
        int g = -1, e = -1, d = -1;
        coca::GuardTask::estimate_resource_bar_pcts(f, g, e, d, true);
        std::cout << "  [real user_100pct_gold] G=" << g << "% E=" << e << "% D=" << d << "%\n";
        CHECK(g >= 98, "user_100pct_gold gold_pct >= 98");
        CHECK(e >= 54 && e <= 62, "user_100pct_gold elixir_pct in [54, 62]");
    }
    if (cv::Mat f = cv::imread(scratch + "\\vm0_res_live.png"); !f.empty()) {
        cv::Mat bright;
        f.convertTo(bright, CV_8U, 2.5, 0.0);
        int g = -1, e = -1, d = -1;
        coca::GuardTask::estimate_resource_bar_pcts(bright, g, e, d, true);
        std::cout << "  [real vm0_res_live*2.5] G=" << g << "% E=" << e << "% D=" << d << "%\n";
        CHECK(g >= 98, "vm0_res_live*2.5 gold_pct >= 98");
        CHECK(e >= 98, "vm0_res_live*2.5 elixir_pct >= 98");
        CHECK(d >= 82 && d <= 90, "vm0_res_live*2.5 dark_pct in [82, 90]");
    }
}

void test_mumu_and_ipc_and_ocr() {
    std::cout << "\n--- [3] Live MuMuManager, IpcDriver & OcrEngine ---\n";

    coca::MuMuManager mumu;
    auto vms = mumu.list_vms();
    CHECK(vms.size() >= 3, "MuMuManager::list_vms() discovers >= 3 VMs");

    bool found0 = false, found1 = false, found2 = false;
    bool vm0_running = false, vm2_running = false;
    for (const auto& vm : vms) {
        std::cout << "  VM #" << vm.index << " name=\"" << vm.name
                  << "\" running=" << (vm.running ? "true" : "false")
                  << " adb_port=" << vm.adb_port << "\n";
        if (vm.index == 0) { found0 = true; vm0_running = vm.running; }
        if (vm.index == 1) { found1 = true; }
        if (vm.index == 2) { found2 = true; vm2_running = vm.running; }
    }
    CHECK(found0 && found1 && found2, "VMs #0, #1, #2 discovered");

    // Live IPC capture on VM #0 (and #2 if running)
    cv::Mat vm0_frame;
    if (vm0_running) {
        coca::IpcDriver ipc;
        CHECK(ipc.load_dll(), "IpcDriver::load_dll() succeeds");
        CHECK(ipc.connect(0), "IpcDriver::connect(0) succeeds");

        double warm_ms = 0.0;
        cv::Mat warm;
        CHECK(ipc.capture_frame(warm, &warm_ms), "VM0 warmup capture_frame succeeds");

        double best_ms = 9999.0;
        double sum_ms = 0.0;
        for (int i = 0; i < 3; ++i) {
            double ms = 0.0;
            CHECK(ipc.capture_frame(vm0_frame, &ms), "VM0 steady capture_frame succeeds");
            best_ms = std::min(best_ms, ms);
            sum_ms += ms;
        }
        const double avg_ms = sum_ms / 3.0;
        std::cout << std::fixed << std::setprecision(2)
                  << "  VM #0 frame: " << vm0_frame.cols << "x" << vm0_frame.rows
                  << " warmup=" << warm_ms << "ms avg=" << avg_ms << "ms min=" << best_ms << "ms\n";

        CHECK(!vm0_frame.empty() && vm0_frame.type() == CV_8UC3, "VM0 frame non-empty CV_8UC3");
        CHECK(vm0_frame.cols > vm0_frame.rows, "VM0 frame is landscape (upright game resolution)");
        CHECK(avg_ms <= 15.0, "VM0 IPC capture latency <= 15 ms");

        const double mean_b = coca::Matcher::mean_brightness(vm0_frame);
        std::cout << "  VM #0 mean brightness: " << mean_b << "\n";
        CHECK(mean_b > 8.0, "VM0 frame is not black screen");

        fs::create_directories("data/logs");
        CHECK(cv::imwrite("data/logs/verify_vm0.png", vm0_frame), "saved data/logs/verify_vm0.png");
        ipc.disconnect();
    } else {
        std::cout << "  [WARN] VM #0 is not running; skipping live VM0 IPC test\n";
    }

    if (vm2_running) {
        coca::IpcDriver ipc2;
        CHECK(ipc2.connect(2), "IpcDriver::connect(2) succeeds");
        cv::Mat vm2_frame;
        double ms2 = 0.0;
        CHECK(ipc2.capture_frame(vm2_frame, &ms2), "VM2 capture_frame succeeds");
        std::cout << std::fixed << std::setprecision(2)
                  << "  VM #2 frame: " << vm2_frame.cols << "x" << vm2_frame.rows
                  << " capture=" << ms2 << "ms\n";
        CHECK(!vm2_frame.empty() && vm2_frame.type() == CV_8UC3, "VM2 frame non-empty CV_8UC3");
        CHECK(ms2 <= 15.0, "VM2 IPC capture latency <= 15 ms");
        ipc2.disconnect();
    }

    // PP-OCRv4 OcrEngine test
    coca::OcrEngine ocr;
    CHECK(ocr.init("assets/models", 2), "OcrEngine::init succeeds");
    CHECK(ocr.is_ready(), "OcrEngine::is_ready() == true");

    // parse_integer tests
    CHECK(coca::OcrEngine::parse_integer("1,234,567") == 1234567, "parse_integer 1,234,567");
    CHECK(coca::OcrEngine::parse_integer("85%") == 85, "parse_integer 85%");
    CHECK(coca::OcrEngine::parse_integer("金币 450 000") == 450000, "parse_integer 金币 450 000");
    CHECK(!coca::OcrEngine::parse_integer("无数字").has_value(), "parse_integer non-numeric returns nullopt");

    // Synthetic image with Chinese + numbers
    cv::Mat synth = render_synthetic_text_bgr(L"1,234,567", L"\u90e8\u843d\u6218 \u641c\u7d22\u5bf9\u624b 85%");
    coca::OcrResult syn_res = ocr.recognize(synth);
    std::cout << "  Synthetic OCR (" << syn_res.elapsed_ms << " ms): \"" << syn_res.full_text << "\"\n";
    CHECK(!syn_res.lines.empty(), "Synthetic OCR detected lines");
    CHECK(syn_res.full_text.find("1234567") != std::string::npos ||
          syn_res.full_text.find("1,234,567") != std::string::npos,
          "Synthetic OCR recognized 1,234,567");
    CHECK(syn_res.full_text.find("85") != std::string::npos, "Synthetic OCR recognized 85%");
    CHECK(syn_res.full_text.find("部落战") != std::string::npos, "Synthetic OCR recognized 部落战");

    // Single-line recognition test
    cv::Mat line_crop = synth(cv::Rect(16, 20, 400, 76)).clone();
    coca::OcrResult line_res = ocr.recognize_line(line_crop);
    std::cout << "  Synthetic recognize_line (" << line_res.elapsed_ms << " ms): \"" << line_res.full_text << "\"\n";
    CHECK(coca::OcrEngine::parse_integer(line_res.full_text) == 1234567,
          "recognize_line + parse_integer == 1234567");

    // Live VM #0 OCR test
    if (!vm0_frame.empty()) {
        coca::OcrResult live_res = ocr.recognize(vm0_frame);
        std::cout << "  Live VM0 OCR (" << live_res.elapsed_ms << " ms, lines="
                  << live_res.lines.size() << "): \"" << live_res.full_text << "\"\n";
        CHECK(!live_res.lines.empty(), "Live VM0 OCR produced non-empty lines");

        const coca::OcrLine* best_line = &live_res.lines.front();
        for (const auto& ln : live_res.lines) {
            if (ln.w >= 24 && ln.h >= 12 && ln.text.size() >= 2 &&
                (best_line->w < 24 || ln.confidence > best_line->confidence)) {
                best_line = &ln;
            }
        }
        cv::Rect r(std::max(0, best_line->x - 4),
                   std::max(0, best_line->y - 4),
                   std::min(vm0_frame.cols - std::max(0, best_line->x - 4), best_line->w + 8),
                   std::min(vm0_frame.rows - std::max(0, best_line->y - 4), best_line->h + 8));
        if (r.width >= 8 && r.height >= 8) {
            auto lr = ocr.recognize_line(vm0_frame(r));
            CHECK(!lr.full_text.empty(), "Live VM0 recognize_line non-empty");
        }
    }
}

void test_matcher() {
    std::cout << "\n--- [4] Matcher Template, Multi-Match, Color & Diff Tests ---\n";

    // Build synthetic 320x240 BGR canvas with two identical distinctive 32x32 patches
    cv::Mat canvas(240, 320, CV_8UC3, cv::Scalar(40, 40, 40));
    cv::Mat patch(32, 32, CV_8UC3, cv::Scalar(20, 60, 200));
    cv::circle(patch, cv::Point(16, 16), 10, cv::Scalar(30, 230, 240), -1);
    cv::rectangle(patch, cv::Rect(3, 3, 26, 26), cv::Scalar(255, 255, 255), 2);

    patch.copyTo(canvas(cv::Rect(40, 50, 32, 32)));
    patch.copyTo(canvas(cv::Rect(210, 140, 32, 32)));

    coca::Matcher matcher("assets/templates");
    const std::string tmp_name = "__verify_unit_tmp";

    CHECK(matcher.save_template_crop(tmp_name, canvas, coca::RectI{40, 50, 32, 32}),
          "Matcher::save_template_crop succeeds");
    CHECK(matcher.has_template(tmp_name), "Matcher::has_template true after save");
    CHECK(matcher.reload_templates(), "Matcher::reload_templates succeeds");
    CHECK(matcher.has_template(tmp_name), "Matcher::has_template true after reload");

    auto single = matcher.find_template(canvas, tmp_name, 0.90);
    CHECK(single.found && single.score >= 0.98, "find_template locates exact match");

    auto multi = matcher.find_all_templates(canvas, tmp_name, 0.90, {}, 10, 0.35);
    CHECK(multi.size() == 2, "find_all_templates finds both 2 occurrences with NMS");

    // Color ratio HSV: green rectangle vs background
    cv::Mat color_img(100, 100, CV_8UC3, cv::Scalar(10, 10, 10));
    cv::rectangle(color_img, cv::Rect(20, 20, 60, 60), cv::Scalar(20, 220, 20), -1);
    const double green_ratio = coca::Matcher::color_ratio_hsv(
        color_img, coca::RectI{20, 20, 60, 60}, cv::Scalar(40, 100, 100), cv::Scalar(80, 255, 255));
    CHECK(green_ratio > 0.95, "color_ratio_hsv detects pure green ROI");

    // Frame diff & black screen
    cv::Mat canvas2 = canvas.clone();
    CHECK(coca::Matcher::frame_diff_ratio(canvas, canvas2) == 0.0, "identical frames diff == 0.0");
    cv::rectangle(canvas2, cv::Rect(0, 0, 160, 120), cv::Scalar(255, 255, 255), -1);
    CHECK(coca::Matcher::frame_diff_ratio(canvas, canvas2) > 0.20, "modified frame diff > 0.20");

    cv::Mat black(64, 64, CV_8UC3, cv::Scalar(0, 0, 0));
    CHECK(coca::Matcher::is_black_screen(black), "is_black_screen true on black image");
    CHECK(!coca::Matcher::is_black_screen(canvas), "is_black_screen false on non-black image");

    // Cleanup temporary template
    CHECK(matcher.delete_template(tmp_name), "Matcher::delete_template cleans up temp template");
    CHECK(!matcher.has_template(tmp_name), "temp template removed from cache");
}

void test_live_guard_and_scheduler() {
    std::cout << "\n--- [5] Live GuardTask (detect_screen / read_home_resources) & Scheduler ---\n";

    coca::ConfigManager cfg("data");
    cfg.load_all();
    const auto settings = cfg.app_settings();

    coca::MuMuManager mumu(settings.mumu_manager_path);
    coca::AdbDriver adb(settings.adb_path);
    coca::Matcher matcher(settings.templates_dir);
    coca::OcrEngine ocr;
    CHECK(ocr.init(settings.models_dir, 2), "OcrEngine::init for GuardTask test succeeds");

    coca::Scheduler sched(cfg, mumu, adb, matcher, ocr);
    sched.init();

    // Offline VM #1 get_frame must return false cleanly without connecting IPC
    cv::Mat offline_frame;
    CHECK(!sched.get_frame(1, offline_frame, true), "Scheduler::get_frame(1) returns false for offline VM #1");

    const auto vms = mumu.list_vms();
    for (const auto& vm : vms) {
        if (!vm.running) continue;
        if (vm.index != 0 && vm.index != 2) continue;

        const bool app_running = mumu.is_app_running(vm.index, settings.package_name);
        std::cout << "  VM #" << vm.index << " app_running=" << (app_running ? "true" : "false") << "\n";
        CHECK(app_running, "MuMuManager::is_app_running true on running CoC VM");

        coca::IpcDriver ipc;
        ipc.configure_paths(settings.mumu_root, settings.ipc_dll_primary, settings.ipc_dll_fallback);
        coca::TaskHooks hooks;
        hooks.get_profile = [&cfg, idx = vm.index]() { return cfg.get_profile(idx); };
        hooks.get_app_settings = [&cfg]() { return cfg.app_settings(); };
        coca::TaskContext ctx(vm.index, ipc, adb, mumu, matcher, ocr, hooks);

        cv::Mat frame;
        CHECK(sched.get_frame(vm.index, frame, true) && !frame.empty(),
              "Scheduler::get_frame succeeds on live VM");

        const auto scr = coca::GuardTask::detect_screen(ctx, frame);
        std::cout << "  VM #" << vm.index << " detect_screen=" << static_cast<int>(scr) << "\n";
        CHECK(scr != coca::GuardTask::ScreenState::Unknown &&
              scr != coca::GuardTask::ScreenState::CrashOrBlack,
              "detect_screen recognizes live CoC screen (not Unknown/Black)");

        if (scr == coca::GuardTask::ScreenState::HomeVillage) {
            coca::ResourceSnapshot res;
            CHECK(coca::GuardTask::read_home_resources(ctx, res),
                  "read_home_resources succeeds on live HomeVillage");
            std::cout << "  VM #" << vm.index << " gold=" << res.gold << " (" << res.gold_pct << "%)"
                      << " elixir=" << res.elixir << " (" << res.elixir_pct << "%)"
                      << " dark=" << res.dark << " (" << res.dark_pct << "%)"
                      << " builders=" << res.free_builders << "/" << res.total_builders << "\n";
            CHECK(res.gold >= 0 && res.elixir >= 0 && res.dark >= 0 &&
                      (res.gold + res.elixir + res.dark) > 0,
                  "OCR read valid gold/elixir/dark");
            CHECK(res.total_builders >= 5 && res.free_builders >= 0, "OCR read valid builders count");
        }
    }
}

void test_donate_button_and_slot_filtering() {
    std::cout << "\n--- [6] DonateTask Chat Button Filter & Slot Usability ---\n";

    // Synthetic 1280x720 Clan Chat frame with a green [增援] button on the right and plain text on the left
    cv::Mat chat(720, 1280, CV_8UC3, cv::Scalar(48, 44, 42));
    cv::rectangle(chat, cv::Rect(322, 556, 120, 44), cv::Scalar(45, 195, 75), -1);

    coca::OcrResult fake_ocr;
    fake_ocr.lines.push_back({"救命啊！我需要增援！", 0.98f, 26, 330, 220, 28});
    fake_ocr.lines.push_back({"增援", 0.92f, 80, 390, 60, 24});      // wrong x & not green
    fake_ocr.lines.push_back({"增援", 0.96f, 330, 440, 80, 24});     // right x, but background is dark grey (not green)
    fake_ocr.lines.push_back({"增援", 0.97f, 342, 566, 80, 24});     // real green [增援] button

    const auto btns = coca::DonateTask::find_chat_donate_buttons(chat, fake_ocr);
    CHECK(btns.size() == 1, "find_chat_donate_buttons selects only real green [增援] button");
    if (!btns.empty()) {
        CHECK(std::abs(btns[0].first - 382) <= 5 && std::abs(btns[0].second - 578) <= 5,
              "find_chat_donate_buttons returns center of real green button");
    }

    // Synthetic 1280x720 open donation popup frame
    cv::Mat popup(720, 1280, CV_8UC3, cv::Scalar(210, 210, 210));
    // Grayscale unavailable troop card at (562, 238)
    cv::rectangle(popup, cv::Rect(524, 190, 76, 96), cv::Scalar(140, 140, 140), -1);
    // Vibrant colored single spell card at (562, 508)
    cv::rectangle(popup, cv::Rect(524, 460, 76, 96), cv::Scalar(210, 80, 180), -1);
    // Colored card at (650, 508) WITH green gem cost icon (must be rejected to protect gems)
    cv::rectangle(popup, cv::Rect(612, 460, 76, 96), cv::Scalar(200, 130, 60), -1);
    cv::rectangle(popup, cv::Rect(660, 532, 30, 26), cv::Scalar(50, 210, 60), -1);
    // Colorful already-received summary icon in footer y >= 572 (must be rejected)
    cv::rectangle(popup, cv::Rect(524, 600, 76, 76), cv::Scalar(50, 140, 230), -1);

    CHECK(!coca::DonateTask::is_donate_slot_usable(popup, 562, 238), "greyscale unavailable troop slot rejected");
    CHECK(coca::DonateTask::is_donate_slot_usable(popup, 562, 508), "colored spell slot accepted");
    CHECK(!coca::DonateTask::is_donate_slot_usable(popup, 650, 508), "green gem cost slot rejected");
    CHECK(!coca::DonateTask::is_donate_slot_usable(popup, 700, 635), "summary footer slot (y>=572) rejected");
    CHECK(!coca::DonateTask::is_donate_slot_usable(popup, 1180, 360), "shop overlap coord (1180, 360) rejected");

    // Real-screenshot regression tests (uses live CoC 1280x720 captures if available)
    const std::string scratch_dir =
        R"(C:\Users\elysia\.gemini\antigravity\brain\0bbdcbf8-c496-4252-8e76-ebf78ac7716a\scratch)";
    const cv::Mat real_chat = cv::imread(scratch_dir + R"(\step1_vm0_chat1.png)");
    if (!real_chat.empty()) {
        coca::Matcher btn_matcher("assets/templates");
        CHECK(btn_matcher.has_template("btn_donate"), "Matcher loads btn_donate template");
        const auto m_btn = btn_matcher.find_template(real_chat, "btn_donate", 0.95, {10, 128, 468, 505});
        CHECK(m_btn.found, "btn_donate matches step1_vm0_chat1 >= 0.95");
        CHECK(!coca::DonateTask::is_donate_popup_visually_open(real_chat),
              "is_donate_popup_visually_open false on step1_vm0_chat1");

        coca::OcrEngine ocr;
        CHECK(ocr.init("assets/models", 2), "OcrEngine::init for real chat regression test");
        const coca::RectI chat_roi{10, 128, 468, 505};
        const coca::OcrResult r = ocr.recognize(real_chat, chat_roi);
        const auto live_btns = coca::DonateTask::find_chat_donate_buttons(real_chat, r);
        CHECK(live_btns.size() == 1, "real chat screenshot finds exactly 1 green [增援] button (rejects request text)");
        if (!live_btns.empty()) {
            CHECK(std::abs(live_btns[0].first - 383) <= 25 && std::abs(live_btns[0].second - 578) <= 25,
                  "real chat green [增援] button center matches (383, 578)");
        }
    }

    if (const cv::Mat f_home_d = cv::imread(scratch_dir + R"(\final_vm0_home.png)"); !f_home_d.empty()) {
        coca::Matcher btn_matcher("assets/templates");
        CHECK(!btn_matcher.find_template(f_home_d, "btn_donate", 0.78).found,
              "btn_donate does not false-match final_vm0_home");
        CHECK(!coca::DonateTask::is_donate_popup_visually_open(f_home_d),
              "is_donate_popup_visually_open false on final_vm0_home");
    }
    if (const cv::Mat f_daily_d = cv::imread(scratch_dir + R"(\vm0_live_daily_chat.jpg)"); !f_daily_d.empty()) {
        CHECK(!coca::DonateTask::is_donate_popup_visually_open(f_daily_d),
              "is_donate_popup_visually_open false on vm0_live_daily_chat");
        const auto h = coca::DonateTask::find_chat_drawer_handle(f_daily_d);
        CHECK(h.has_value(), "find_chat_drawer_handle finds clan-chat drawer handle on vm0_live_daily_chat");
        CHECK(std::abs(coca::DonateTask::chat_drawer_x_offset(f_daily_d)) <= 25,
              "clan-chat drawer x offset ~0 on vm0_live_daily_chat");
    }

    // "聊天群组" (group chat) drawer: tab strip shifted ~138px right; daily donation used to get stuck here.
    const std::string group_chat_path =
        R"(C:\Users\elysia\.gemini\antigravity\brain\eb3f99ce-ec3b-4629-bc15-1a71739e313c\.user_uploaded\media_1796569617422_f4e539d1.jpg)";
    if (const cv::Mat g = cv::imread(group_chat_path); !g.empty()) {
        const auto h = coca::DonateTask::find_chat_drawer_handle(g);
        CHECK(h.has_value(), "find_chat_drawer_handle finds handle on 聊天群组 drawer");
        if (h.has_value()) {
            std::cout << "  group chat handle at (" << h->first << ", " << h->second << ") in "
                      << g.cols << "x" << g.rows << "\n";
            const double rx = h->first * 1280.0 / g.cols;
            const double ry = h->second * 720.0 / g.rows;
            CHECK(std::abs(rx - 660.0) <= 20.0 && std::abs(ry - 359.0) <= 25.0,
                  "group chat handle near ref (660, 359)");
        }
        CHECK(coca::DonateTask::is_any_chat_drawer_open(g), "is_any_chat_drawer_open true on 聊天群组 drawer");
        CHECK(coca::DonateTask::chat_drawer_x_offset(g) > 100, "group chat drawer x offset > 100");
    }

    // after_e2e_vm0_home.jpg actually shows the clan chat drawer (+ CWL preview) -> must be detected.
    if (const cv::Mat f = cv::imread(scratch_dir + R"(\after_e2e_vm0_home.jpg)"); !f.empty()) {
        CHECK(coca::DonateTask::find_chat_drawer_handle(f).has_value(),
              "find_chat_drawer_handle finds clan drawer on after_e2e_vm0_home");
        CHECK(std::abs(coca::DonateTask::chat_drawer_x_offset(f)) <= 25, "clan drawer x offset ~0 on after_e2e_vm0_home");
    }

    // No false positives on village / overlay frames without a chat drawer.
    for (const char* name : {"final_vm0_home.png", "vm2_clean_home.png", "recon_drawer_tab4.png",
                             "recon_army.png", "recon_attack_menu.png", "vm0_res_live.png",
                             "vm0_recovered_home.jpg", "vm2_recovered_home.jpg", "vm0_live_cwl_war.jpg",
                             "vm0_cwl_active_live.jpg", "live_donate_popup.png"}) {
        if (const cv::Mat f = cv::imread(scratch_dir + "\\" + name); !f.empty()) {
            const auto h = coca::DonateTask::find_chat_drawer_handle(f);
            if (h.has_value()) {
                std::cout << "  [DBG] chat handle false-positive on " << name << " at (" << h->first << ", "
                          << h->second << ")\n";
            }
            if (std::string(name) != "live_donate_popup.png") {
                CHECK(!h.has_value(), std::string("find_chat_drawer_handle rejects ") + name);
            }
        }
    }

    const cv::Mat real_popup = cv::imread(scratch_dir + R"(\live_donate_popup.png)");
    if (!real_popup.empty()) {
        CHECK(coca::DonateTask::is_donate_popup_visually_open(real_popup),
              "is_donate_popup_visually_open true on live_donate_popup");
        CHECK(coca::DonateTask::find_usable_slots_in_row(real_popup, 238).empty(),
              "find_usable_slots_in_row returns empty on greyed troop row 0");
        CHECK(coca::DonateTask::find_usable_slots_in_row(real_popup, 352).empty(),
              "find_usable_slots_in_row returns empty on greyed troop row 1");
        const auto spell_slots = coca::DonateTask::find_usable_slots_in_row(real_popup, 508);
        CHECK(spell_slots.size() == 1 && spell_slots[0] >= 545 && spell_slots[0] <= 580,
              "find_usable_slots_in_row finds 1 active spell slot near x=561 on row 508");

        constexpr int kCols[7] = {562, 650, 738, 826, 914, 1002, 1090};
        for (int row_y : {238, 352}) {
            for (int col_x : kCols) {
                CHECK(!coca::DonateTask::is_donate_slot_usable(real_popup, col_x, row_y),
                      "real popup greyed troop slot rejected");
            }
        }
        CHECK(coca::DonateTask::is_donate_slot_usable(real_popup, 562, 508),
              "real popup single active spell slot (562, 508) accepted");
        for (int i = 1; i < 7; ++i) {
            CHECK(!coca::DonateTask::is_donate_slot_usable(real_popup, kCols[i], 508),
                  "real popup greyed spell col rejected");
        }
        CHECK(!coca::DonateTask::is_donate_slot_usable(real_popup, 562, 638),
              "real popup footer summary troop icon rejected");
        CHECK(!coca::DonateTask::is_donate_slot_usable(real_popup, 1180, 360),
              "real popup outside shop coordinate rejected");
    }
}

void test_all_modules_on_real_frames() {
    std::cout << "\n--- [7] All Modules Regression on Real 1280x720 CoC Frames ---\n";

    const std::string scratch =
        R"(C:\Users\elysia\.gemini\antigravity\brain\0bbdcbf8-c496-4252-8e76-ebf78ac7716a\scratch)";
    coca::ConfigManager cfg("data");
    cfg.load_all();
    const auto settings = cfg.app_settings();
    coca::MuMuManager mumu(settings.mumu_manager_path);
    coca::AdbDriver adb(settings.adb_path);
    coca::IpcDriver ipc;
    coca::Matcher matcher(settings.templates_dir);
    coca::OcrEngine ocr;
    CHECK(ocr.init(settings.models_dir, 2), "OcrEngine::init for real-frame regression");

    coca::TaskHooks hooks;
    hooks.get_profile = [&cfg]() { return cfg.get_profile(0); };
    hooks.get_app_settings = [&cfg]() { return cfg.app_settings(); };
    coca::TaskContext ctx(0, ipc, adb, mumu, matcher, ocr, hooks);

    auto load = [&](const char* name) { return cv::imread(scratch + "\\" + name); };

    // A. GuardTask::detect_screen & read_home_resources across all 2025/2026 CoC screens
    if (cv::Mat f = load("final_vm0_home.png"); !f.empty()) {
        CHECK(coca::GuardTask::detect_screen(ctx, f) == coca::GuardTask::ScreenState::HomeVillage,
              "detect_screen: final_vm0_home -> HomeVillage");
        auto pts = coca::CollectTask::detect_collector_points(f, 12);
        std::cout << "  CollectTask detected bubbles on HomeVillage: " << pts.size() << "\n";
        CHECK(pts.size() >= 8, "CollectTask::detect_collector_points finds >= 8 bubbles");
        for (const auto& pt : pts) {
            CHECK(!(pt.x >= 955 && pt.y <= 175), "collector bubble outside top-right HUD");
            CHECK(!(pt.x >= 1080 && pt.y >= 420), "collector bubble outside bottom-right HUD");
        }
    }

    for (const char* overlay_name : {
             "final_vm0.png", "recon_drawer_tab2.png", "recon_drawer_tab4.png",
             "recon_btn_1055.png", "recon_attack_menu.png", "recon_army.png",
             "step1_vm0.png", "after_750_vm0.png"}) {
        if (cv::Mat f = load(overlay_name); !f.empty()) {
            const auto st = coca::GuardTask::detect_screen(ctx, f);
            if (st != coca::GuardTask::ScreenState::PopupOverlay) {
                std::cout << "  [DBG] detect_screen(" << overlay_name << ")=" << static_cast<int>(st)
                          << " full_text=\"" << ocr.recognize(f).full_text << "\"\n";
            }
            CHECK(st == coca::GuardTask::ScreenState::PopupOverlay,
                  std::string("detect_screen: ") + overlay_name + " -> PopupOverlay");
            if (std::string(overlay_name) == "recon_attack_menu.png") {
                CHECK(!coca::BattleTask::is_ranked_available_frame(ctx, f),
                      "recon_attack_menu (进攻已完成 14/14) is NOT ranked-available");
            }
        }
    }

    // Chat drawer templates (clan_chat_open handle + chat_tab_clan icon), incl. the wide 聊天群组 drawer.
    {
        CHECK(matcher.has_template("chat_tab_clan"), "Matcher loads chat_tab_clan template");
        const std::string group_path =
            R"(C:\Users\elysia\.gemini\antigravity\brain\eb3f99ce-ec3b-4629-bc15-1a71739e313c\.user_uploaded\media_1796569617422_f4e539d1.jpg)";
        if (cv::Mat g = cv::imread(group_path); !g.empty()) {
            cv::resize(g, g, cv::Size(1280, 720));
            const auto h = coca::DonateTask::locate_chat_drawer_handle(ctx, g);
            CHECK(h.has_value() && std::abs(h->first - 660) <= 20 && std::abs(h->second - 357) <= 25,
                  "locate_chat_drawer_handle (template) finds 聊天群组 handle near (660, 357)");
            const auto t = coca::DonateTask::locate_clan_chat_tab(ctx, g);
            CHECK(t.has_value() && std::abs(t->first - 660) <= 20 && std::abs(t->second - 235) <= 25,
                  "locate_clan_chat_tab (template) finds clan tab near (660, 235) on 聊天群组 drawer");
            CHECK(!coca::DonateTask::is_clan_chat_tab_active(ctx, g), "聊天群组 drawer is not the clan tab");
            CHECK(coca::GuardTask::detect_screen(ctx, g) == coca::GuardTask::ScreenState::ClanChat,
                  "detect_screen: 聊天群组 drawer -> ClanChat");
        }
        for (const char* name : {"after_e2e_vm0_home.jpg", "live_chat_1.jpg", "step1_vm0_chat1.png"}) {
            if (cv::Mat f = load(name); !f.empty()) {
                const auto t = coca::DonateTask::locate_clan_chat_tab(ctx, f);
                CHECK(t.has_value() && std::abs(t->first - 525) <= 20 && std::abs(t->second - 233) <= 25,
                      std::string("locate_clan_chat_tab finds clan tab near (525, 233) on ") + name);
            }
        }
        for (const char* name : {"final_vm0_home.png", "vm2_clean_home.png", "recon_drawer_tab4.png",
                                 "recon_army.png", "vm0_recovered_home.jpg", "vm0_live_cwl_war.jpg"}) {
            if (cv::Mat f = load(name); !f.empty()) {
                CHECK(!coca::DonateTask::locate_chat_drawer_handle(ctx, f).has_value(),
                      std::string("locate_chat_drawer_handle rejects ") + name);
                CHECK(!coca::DonateTask::locate_clan_chat_tab(ctx, f).has_value(),
                      std::string("locate_clan_chat_tab rejects ") + name);
            }
        }
    }

    // War base bottom bar: castle already holds 英雄猎手 x4 + 女巫 x3 (60/60) -> must be counted, not re-donated.
    {
        const std::string war_bar_path =
            R"(C:\Users\elysia\.gemini\antigravity\brain\eb3f99ce-ec3b-4629-bc15-1a71739e313c\.user_uploaded\media_1796604169396_683c8b17.jpg)";
        if (cv::Mat wb = cv::imread(war_bar_path); !wb.empty()) {
            cv::resize(wb, wb, cv::Size(1280, 720));
            const std::map<std::string, int> cfg{{"女巫", 2}, {"熔炉", 1}, {"猎手", 2}, {"英雄猎手", 2}};
            const auto have = coca::DonateTask::read_war_castle_counts(ctx, wb, cfg);
            for (const auto& [k, v] : have) {
                std::cout << "  war castle has " << k << " x" << v << "\n";
            }
            CHECK(have.count("女巫") && have.at("女巫") == 3, "read_war_castle_counts: 女巫 x3");
            CHECK(have.count("猎手") && have.at("猎手") == 4, "read_war_castle_counts: 猎手/英雄猎手 x4 (aliases merged)");
            CHECK(!have.count("熔炉"), "read_war_castle_counts: no 熔炉 in castle");
            CHECK(coca::DonateTask::is_war_donate_button_grey(wb), "is_war_donate_button_grey: full castle (60/60) grey 增援");
        }
        if (cv::Mat green_bar = load("cwl_step3.png"); !green_bar.empty()) {
            CHECK(!coca::DonateTask::is_war_donate_button_grey(green_bar), "is_war_donate_button_grey: green 增援 (0/55) not grey");
        }
        if (cv::Mat empty_bar = load("cwl_step3.png"); !empty_bar.empty()) {
            const auto have = coca::DonateTask::read_war_castle_counts(ctx, empty_bar, {{"女巫", 2}, {"熔炉", 1}, {"英雄猎手", 2}});
            CHECK(have.empty(), "read_war_castle_counts: empty castle (0/55) -> no units");
        }
    }

    // Season Pass screenshot uploaded by user + visual red-X detector verification
    const std::string season_pass_path =
        R"(C:\Users\elysia\.gemini\antigravity\brain\0bbdcbf8-c496-4252-8e76-ebf78ac7716a\.user_uploaded\media_1796367311452_3c7ca692.jpg)";
    if (cv::Mat sp = cv::imread(season_pass_path); !sp.empty()) {
        CHECK(coca::GuardTask::detect_screen(ctx, sp) == coca::GuardTask::ScreenState::PopupOverlay,
              "detect_screen: Season Pass screenshot -> PopupOverlay");
        auto rx = coca::GuardTask::find_top_right_red_close_x(sp);
        CHECK(rx.has_value(), "find_top_right_red_close_x detects red X on Season Pass");
        if (rx.has_value()) {
            CHECK(rx->first > sp.cols * 9 / 10 && rx->second < sp.rows / 6,
                  "Season Pass red X positioned at top-right corner");
        }
    }
    for (const char* red_x_img : {"step1_vm0.png", "after_750_vm0.png", "recon_army.png", "final_vm0.png"}) {
        if (cv::Mat f = load(red_x_img); !f.empty()) {
            CHECK(coca::GuardTask::find_top_right_red_close_x(f).has_value(),
                  std::string("find_top_right_red_close_x finds red X on ") + red_x_img);
        }
    }
    if (cv::Mat f = load("final_vm0_home.png"); !f.empty()) {
        CHECK(!coca::GuardTask::find_top_right_red_close_x(f).has_value(),
              "find_top_right_red_close_x returns nullopt on HomeVillage");
    }

    if (cv::Mat f = load("step1_vm0_chat1.png"); !f.empty()) {
        CHECK(coca::GuardTask::detect_screen(ctx, f) == coca::GuardTask::ScreenState::ClanChat,
              "detect_screen: step1_vm0_chat1 -> ClanChat");
    }

    // Upgrade confirmation modal with Hammer of Building ("将多人箭塔升至5级？" + "确认/建筑之锤" + unaffordable red "29 000 000")
    for (const std::string& hammer_path : {
             scratch + R"(\vm0_now2.png)",
             std::string(R"(C:\Users\elysia\.gemini\antigravity\brain\0bbdcbf8-c496-4252-8e76-ebf78ac7716a\.user_uploaded\media_1796440611490_f751a89a.jpg)")}) {
        if (cv::Mat hm = cv::imread(hammer_path); !hm.empty()) {
            CHECK(coca::GuardTask::detect_screen(ctx, hm) == coca::GuardTask::ScreenState::PopupOverlay,
                  "detect_screen: Hammer upgrade confirmation modal -> PopupOverlay");
            const coca::RectI right_cost_roi{
                static_cast<int>(std::lround(805.0 * hm.cols / 1280.0)),
                static_cast<int>(std::lround(626.0 * hm.rows / 720.0)),
                static_cast<int>(std::lround(150.0 * hm.cols / 1280.0)),
                static_cast<int>(std::lround(32.0 * hm.rows / 720.0))};
            const double red_low = coca::Matcher::color_ratio_hsv(
                hm, right_cost_roi, cv::Scalar(0, 125, 115), cv::Scalar(10, 255, 255));
            const double red_high = coca::Matcher::color_ratio_hsv(
                hm, right_cost_roi, cv::Scalar(172, 125, 115), cv::Scalar(180, 255, 255));
            CHECK((red_low + red_high) > 0.05,
                  "Hammer modal right resource button shows unaffordable red cost (> 5% crimson)");
            const coca::OcrResult hammer_ocr = ocr.recognize(hm);
            CHECK(hammer_ocr.full_text.find("建筑之锤") != std::string::npos ||
                      hammer_ocr.full_text.find("升至") != std::string::npos,
                  "Hammer modal OCR detects Hammer / Upgrade keywords");
        }
    }

    // Hero Hall ("英雄 / 征程") modal with "在联机模式中使用大守护者..." quest tooltip
    if (cv::Mat hj = cv::imread(
            R"(C:\Users\elysia\.gemini\antigravity\brain\0bbdcbf8-c496-4252-8e76-ebf78ac7716a\.user_uploaded\media_1796443929462_0677a604.jpg)");
        !hj.empty()) {
        CHECK(coca::GuardTask::detect_screen(ctx, hj) == coca::GuardTask::ScreenState::PopupOverlay,
              "detect_screen: Hero Journey modal -> PopupOverlay");
        auto rx = coca::GuardTask::find_top_right_red_close_x(hj);
        CHECK(rx.has_value() && rx->first > hj.cols * 9 / 10,
              "Hero Journey modal red X detected near top-right corner");
        const coca::RectI atk_tabs_roi{
            static_cast<int>(std::lround(20.0 * hj.cols / 1280.0)),
            static_cast<int>(std::lround(40.0 * hj.rows / 720.0)),
            static_cast<int>(std::lround(620.0 * hj.cols / 1280.0)),
            static_cast<int>(std::lround(80.0 * hj.rows / 720.0))};
        const coca::OcrResult atk_tabs = ocr.recognize(hj, atk_tabs_roi);
        CHECK(atk_tabs.full_text.find("联机模式") == std::string::npos,
              "Hero Journey top-left ROI does not contain 联机模式 Attack Menu tab");
    }

    // Selected building ("圣水瓶 19级") with "建筑之锤获取" + "更换外观" action bar and Elixir tooltip
    if (cv::Mat sb = cv::imread(
            R"(C:\Users\elysia\.gemini\antigravity\brain\0bbdcbf8-c496-4252-8e76-ebf78ac7716a\.user_uploaded\media_1796443941824_31c1e17d.jpg)");
        !sb.empty()) {
        CHECK(!coca::GuardTask::find_top_right_red_close_x(sb).has_value(),
              "Selected building screen has no top-right modal red X");
        const coca::RectI modal_x_roi{
            static_cast<int>(std::lround(1095.0 * sb.cols / 1280.0)),
            static_cast<int>(std::lround(45.0 * sb.rows / 720.0)),
            static_cast<int>(std::lround(75.0 * sb.cols / 1280.0)),
            static_cast<int>(std::lround(65.0 * sb.rows / 720.0))};
        const double modal_x_red =
            coca::Matcher::color_ratio_hsv(sb, modal_x_roi, cv::Scalar(0, 130, 130), cv::Scalar(10, 255, 255)) +
            coca::Matcher::color_ratio_hsv(sb, modal_x_roi, cv::Scalar(170, 130, 130), cv::Scalar(180, 255, 255));
        CHECK(modal_x_red <= 0.12,
              "Selected building screen does not falsely match upgrade-modal red X on Elixir bar");
        const coca::RectI action_bar_roi{
            static_cast<int>(std::lround(150.0 * sb.cols / 1280.0)),
            static_cast<int>(std::lround(500.0 * sb.rows / 720.0)),
            static_cast<int>(std::lround(950.0 * sb.cols / 1280.0)),
            static_cast<int>(std::lround(210.0 * sb.rows / 720.0))};
        const coca::OcrResult bar_ocr = ocr.recognize(sb, action_bar_roi);
        CHECK(bar_ocr.full_text.find("信息") != std::string::npos,
              "Selected building bottom action bar OCR contains 信息");
    }

    // E. UpgradeTask::parse_builder_drawer_rows on real right-side 建筑和英雄 drawer
    if (cv::Mat f = load("final_vm0.png"); !f.empty()) {
        const coca::OcrResult dr_ocr = ocr.recognize(f, coca::RectI{932, 72, 344, 576});
        const auto rows = coca::UpgradeTask::parse_builder_drawer_rows(f, dr_ocr);
        std::cout << "  UpgradeTask parsed drawer rows: " << rows.size() << "\n";
        for (const auto& r : rows) {
            std::cout << "    row=\"" << r.name << "\" affordable=" << (r.affordable ? "true" : "false") << "\n";
        }
        CHECK(rows.size() >= 3, "UpgradeTask::parse_builder_drawer_rows parses >= 3 building rows");
        for (const auto& r : rows) {
            CHECK(!r.affordable, "final_vm0 drawer unaffordable red-cost rows detected as affordable=false");
            CHECK(r.name.find("储金罐") == std::string::npos &&
                      r.name.find("野蛮人之王") == std::string::npos &&
                      r.name.find("实验室") == std::string::npos,
                  "active upgrades skipped from upgradable rows");
        }
    }

    // C1. ArmyTask on real 我的军队 screenshot
    if (cv::Mat f = load("recon_army.png"); !f.empty()) {
        CHECK(coca::ArmyTask::is_army_window_open_frame(ctx, f), "ArmyTask recognizes 我的军队 screen");
        auto cap = coca::ArmyTask::parse_army_capacity_frame(ctx, f);
        CHECK(cap.has_value(), "ArmyTask parses main housing capacity from 我的军队");
        if (cap.has_value()) {
            std::cout << "  ArmyTask capacity: " << cap->first << "/" << cap->second << "\n";
            CHECK(cap->first == 352 && cap->second == 352, "ArmyTask exact capacity == 352/352");
        }
    }
    if (cv::Mat f = load("vm2_army_empty0.png"); !f.empty()) {
        auto cap = coca::ArmyTask::parse_army_capacity_frame(ctx, f);
        CHECK(cap.has_value() && cap->first == 0 && cap->second == 352,
              "ArmyTask parses exact 0/352 capacity on vm2_army_empty0.png");
        const double atk_green = coca::Matcher::color_ratio_hsv(
            f, coca::RectI{f.cols * 950 / 1280, f.rows * 610 / 720, f.cols * 305 / 1280, f.rows * 95 / 720},
            cv::Scalar(30, 80, 65), cv::Scalar(85, 255, 255));
        CHECK(atk_green < 0.08, "Empty army disables green 进攻 button (<8% green)");
    }
    if (cv::Mat f = load("vm2_army_main.png"); !f.empty()) {
        auto cap = coca::ArmyTask::parse_army_capacity_frame(ctx, f);
        CHECK(cap.has_value() && cap->first == 352 && cap->second == 352,
              "ArmyTask parses exact 352/352 capacity on vm2_army_main.png");
    }
    if (cv::Mat p0 = load("vm2_picker_elixir0.png"); !p0.empty()) {
        const cv::Mat page0_crop = coca::Matcher::crop_roi(p0, coca::RectI{780, 405, 480, 305});
        const auto m_ed = matcher.find_template(page0_crop, "army_troop_雷龙", 0.82);
        const auto m_bd = matcher.find_template(page0_crop, "army_troop_飞龙宝宝", 0.82);
        CHECK(!m_ed.found, "vm2_picker_elixir0.png (page 0) rejects absent army_troop_雷龙 at 0.82");
        CHECK(!m_bd.found, "vm2_picker_elixir0.png (page 0) rejects absent army_troop_飞龙宝宝 at 0.82");
    }
    if (cv::Mat p1 = load("vm2_picker_elixir1.png"); !p1.empty()) {
        const cv::Mat page1_crop = coca::Matcher::crop_roi(p1, coca::RectI{20, 405, 1240, 305});
        const auto m_ed = matcher.find_template(page1_crop, "army_troop_雷龙", 0.82);
        const auto m_bd = matcher.find_template(page1_crop, "army_troop_飞龙宝宝", 0.82);
        CHECK(m_ed.found && m_ed.score >= 0.82,
              "vm2_picker_elixir1.png (page 1) matches army_troop_雷龙 >= 0.82");
        CHECK(m_bd.found && m_bd.score >= 0.82,
              "vm2_picker_elixir1.png (page 1) matches army_troop_飞龙宝宝 >= 0.82");
    }
    if (cv::Mat f = load("debug_vm0_now.jpg"); !f.empty()) {
        CHECK(coca::GuardTask::detect_screen(ctx, f) == coca::GuardTask::ScreenState::PopupOverlay,
              "GuardTask detects 英雄征程 / 挑战进度 reward overlay on debug_vm0_now.jpg");
    }
    for (const char* modal_img : {"vm0_trash_popup.png", "vm2_ipc_after.png"}) {
        if (cv::Mat f = load(modal_img); !f.empty()) {
            const auto btn = coca::ArmyTask::find_trash_confirm_button_frame(ctx, f);
            CHECK(btn.has_value(), std::string("find_trash_confirm_button_frame detects Confirm on ") + modal_img);
            if (btn.has_value()) {
                CHECK(btn->first >= 660 && btn->first <= 900 &&
                          btn->second >= 416 && btn->second <= 515,
                      std::string(modal_img) + " Confirm point strictly inside green 确定 button");
            }
        }
    }
    if (cv::Mat f = load("vm0_before_trash.png"); !f.empty()) {
        CHECK(!coca::ArmyTask::find_trash_confirm_button_frame(ctx, f).has_value(),
              "find_trash_confirm_button_frame returns nullopt on clean vm0_before_trash.png");
        auto cap = coca::ArmyTask::parse_army_capacity_frame(ctx, f);
        CHECK(cap.has_value() && cap->first == 352 && cap->second == 352,
              "parse_army_capacity_frame returns 352/352 on vm0_before_trash.png");
    }
    if (cv::Mat f = load("vm2_ipc_before.png"); !f.empty()) {
        CHECK(!coca::ArmyTask::find_trash_confirm_button_frame(ctx, f).has_value(),
              "find_trash_confirm_button_frame returns nullopt on clean vm2_ipc_before.png");
        auto cap = coca::ArmyTask::parse_army_capacity_frame(ctx, f);
        CHECK(cap.has_value() && cap->first == 330 && cap->second == 352,
              "parse_army_capacity_frame returns 330/352 on vm2_ipc_before.png");
    }
    {
        coca::ArmySettings edrag_preset;
        edrag_preset.troops["雷龙"] = 11;
        edrag_preset.troops["飞龙宝宝"] = 2;
        CHECK(coca::ArmyTask::is_capacity_full_for_army(350, 352, edrag_preset),
              "ArmyTask::is_capacity_full_for_army: 350/352 (11*30 + 2*10) == full");
        CHECK(!coca::ArmyTask::is_capacity_full_for_army(320, 352, edrag_preset),
              "ArmyTask::is_capacity_full_for_army: 320/352 == not full");
    }
    if (cv::Mat f = load("vm2_now_debug.png"); !f.empty()) {
        CHECK(coca::GuardTask::detect_screen(ctx, f) == coca::GuardTask::ScreenState::PopupOverlay,
              "detect_screen: vm2_now_debug Crafting Station modal -> PopupOverlay");
        const coca::OcrResult craft = ocr.recognize(f, coca::RectI{560, 540, 580, 145});
        CHECK(craft.full_text.find("精制阶段") != std::string::npos ||
                  craft.full_text.find("防御概况") != std::string::npos,
              "UpgradeTask Crafting Station modal ROI detects 精制阶段/防御概况");
        const double green_ratio = coca::Matcher::color_ratio_hsv(
            f, coca::RectI{985, 155, 155, 70}, cv::Scalar(35, 75, 75), cv::Scalar(88, 255, 255));
        CHECK(green_ratio >= 0.12,
              "UpgradeTask Crafting Station affordable module button shows >= 12% green");
    }
    if (cv::Mat f = load("vm2_upgrade_verified.png"); !f.empty()) {
        CHECK(coca::GuardTask::detect_screen(ctx, f) == coca::GuardTask::ScreenState::PopupOverlay,
              "detect_screen: vm2_upgrade_verified active Crafting modal -> PopupOverlay (not HomeVillage)");
    }
    if (cv::Mat f = load("vm2_after_tapx.png"); !f.empty()) {
        CHECK(coca::GuardTask::detect_screen(ctx, f) == coca::GuardTask::ScreenState::PopupOverlay,
              "detect_screen: vm2_after_tapx Builder Drawer -> PopupOverlay");
    }

    if (cv::Mat f = load("vm2_full_army_verified.png"); !f.empty()) {
        auto scap = coca::ArmyTask::parse_spell_capacity_frame(ctx, f);
        CHECK(scap.has_value() && scap->first == 11 && scap->second == 11,
              "ArmyTask::parse_spell_capacity_frame reads 11/11 on vm2_full_army_verified");
    }

    // C2. BattleTask on real scout + active-battle screenshots
    if (cv::Mat f = load("recon_scout.png"); !f.empty()) {
        CHECK(coca::GuardTask::detect_screen(ctx, f) == coca::GuardTask::ScreenState::BattleScreen,
              "detect_screen: recon_scout -> BattleScreen");
        const auto loot = coca::BattleTask::parse_enemy_loot_frame(ctx, f);
        std::cout << "  BattleTask scout loot: gold=" << loot.gold
                  << " elixir=" << loot.elixir << " dark=" << loot.dark << "\n";
        CHECK(loot.valid, "BattleTask::parse_enemy_loot_frame valid");
        CHECK(loot.gold == 935541 && loot.elixir == 962359 && loot.dark == 11628,
              "BattleTask reads exact enemy Gold=935541 Elixir=962359 Dark=11628");
        const int slots = coca::BattleTask::count_deploy_slots_frame(ctx, f);
        const auto roles = coca::BattleTask::count_deploy_roles_frame(ctx, f);
        std::cout << "  BattleTask deploy bar slots detected: " << slots
                  << " (heroes=" << roles.first << ", spells=" << roles.second << ")\n";
        CHECK(slots >= 10, "BattleTask::count_deploy_slots_frame detects >= 10 active cards");
        CHECK(roles.first == 4 && roles.second == 4,
              "BattleTask::count_deploy_roles_frame detects 4 Heroes and 4 Spells on recon_scout");
    }
    if (cv::Mat f = load("vm2_battle_mid_deploy.png"); !f.empty()) {
        const auto roles = coca::BattleTask::count_deploy_roles_frame(ctx, f);
        std::cout << "  BattleTask vm2_battle_mid_deploy roles: heroes=" << roles.first
                  << " spells=" << roles.second << "\n";
        CHECK(roles.first == 4,
              "BattleTask::count_deploy_roles_frame detects all 4 Heroes on vm2_battle_mid_deploy (incl. B&W skin & low-x Duke)");
    }
    if (cv::Mat f = load("vm2_fix_battle_running.png"); !f.empty()) {
        const auto roles = coca::BattleTask::count_deploy_roles_frame(ctx, f);
        std::cout << "  BattleTask vm2_fix_battle_running roles: heroes=" << roles.first
                  << " spells=" << roles.second << "\n";
        CHECK(roles.second == 1 && roles.first >= 2 && roles.first <= 4,
              "BattleTask::count_deploy_roles_frame detects remaining spell slot and unspent heroes");
    }
    if (cv::Mat f = load("vm2_live_now1.png"); !f.empty()) {
        CHECK(coca::GuardTask::detect_screen(ctx, f) == coca::GuardTask::ScreenState::BattleScreen,
              "detect_screen: vm2_live_now1 active battle -> BattleScreen");
        const auto loot = coca::BattleTask::parse_enemy_loot_frame(ctx, f);
        CHECK(loot.valid && loot.gold == 318118 && loot.elixir == 351985 && loot.dark == 569,
              "BattleTask reads active battle loot 318118/351985/569");
        CHECK(coca::BattleTask::count_deploy_slots_frame(ctx, f) >= 8,
              "BattleTask detects >= 8 active deploy slots on vm2_live_now1");
    }
    if (cv::Mat f = load("vm2_fixed_deploy.jpg"); !f.empty()) {
        const int fixed_slots = coca::BattleTask::count_deploy_slots_frame(ctx, f);
        std::cout << "  BattleTask vm2_fixed_deploy slots detected (incl B&W hero skin): " << fixed_slots << "\n";
        CHECK(fixed_slots >= 12,
              "BattleTask detects >= 12 deploy slots (all troops, CC, all 4 heroes incl B&W skin, spells)");
    }
    if (cv::Mat f = load("vm2_right_now.png"); !f.empty()) {
        CHECK(coca::GuardTask::detect_screen(ctx, f) == coca::GuardTask::ScreenState::PopupOverlay,
              "detect_screen: vm2_right_now Treasure Chest -> PopupOverlay");
    }
    if (cv::Mat f = load("live_verify_vm2_end.jpg"); !f.empty()) {
        CHECK(coca::GuardTask::detect_screen(ctx, f) == coca::GuardTask::ScreenState::PopupOverlay,
              "detect_screen: live_verify_vm2_end Clan Games -> PopupOverlay");
    }
    if (cv::Mat f = load("vm2_cycle_end.jpg"); !f.empty()) {
        CHECK(coca::GuardTask::detect_screen(ctx, f) == coca::GuardTask::ScreenState::PopupOverlay,
              "detect_screen: vm2_cycle_end Attack Menu -> PopupOverlay");
        const auto left_ocr = ocr.recognize(f, coca::RectI{0, 80, f.cols * 520 / 1280, f.rows * 560 / 720});
        CHECK(left_ocr.full_text.find("报告首领") == std::string::npos,
              "vm2_cycle_end left delegation ROI does NOT false-match right-grass 报告首领");
        const auto ranked_ocr = ocr.recognize(
            f, coca::RectI{f.cols * 380 / 1280, f.rows * 440 / 720,
                           f.cols * 355 / 1280, f.rows * 200 / 720});
        CHECK(ranked_ocr.full_text.find("立即报名") != std::string::npos ||
                  ranked_ocr.full_text.find("离开始还有") != std::string::npos,
              "vm2_cycle_end ranked card ROI detects disabled countdown/registration state");
    }

    // D. Public-chat vs Clan-chat detection & CWL day / war-donate template checks
    const std::string pub_chat_path =
        R"(C:\Users\elysia\.gemini\antigravity\brain\0bbdcbf8-c496-4252-8e76-ebf78ac7716a\.user_uploaded\media_1796368622663_f0d67949.jpg)";
    if (cv::Mat f = cv::imread(pub_chat_path); !f.empty()) {
        CHECK(coca::GuardTask::detect_screen(ctx, f) == coca::GuardTask::ScreenState::ClanChat,
              "detect_screen: open Public Chat drawer -> ClanChat (not HomeVillage)");
        CHECK(coca::DonateTask::is_any_chat_drawer_open(f),
              "is_any_chat_drawer_open: Public Chat screenshot -> true");
        CHECK(!coca::DonateTask::is_clan_chat_tab_active(ctx, f),
              "is_clan_chat_tab_active: Public Chat screenshot -> false");
    }
    if (cv::Mat f = load("step1_vm0_chat1.png"); !f.empty()) {
        CHECK(coca::DonateTask::is_any_chat_drawer_open(f),
              "is_any_chat_drawer_open: step1_vm0_chat1 Clan Chat -> true");
        CHECK(coca::DonateTask::is_clan_chat_tab_active(ctx, f),
              "is_clan_chat_tab_active: step1_vm0_chat1 Clan Chat -> true");
    }
    for (const char* live_pub : {"live_chat_1.jpg", "live_chat_2.jpg"}) {
        if (cv::Mat f = load(live_pub); !f.empty()) {
            CHECK(coca::DonateTask::is_any_chat_drawer_open(f),
                  std::string("is_any_chat_drawer_open: ") + live_pub + " -> true");
            CHECK(!coca::DonateTask::is_clan_chat_tab_active(ctx, f),
                  std::string("is_clan_chat_tab_active: ") + live_pub + " Public Chat spam -> false");
        }
    }
    if (cv::Mat f = load("cwl_step1.png"); !f.empty()) {
        CHECK(coca::DonateTask::detect_cwl_active_day(f) == 1,
              "detect_cwl_active_day: cwl_step1 Battle Day -> day 1");
    }
    CHECK(coca::DonateTask::war_donate_interval_seconds(false) == 86400,
          "war_donate_interval_seconds(false) == 24h for regular war");
    CHECK(coca::DonateTask::war_donate_interval_seconds(true) == 21600,
          "war_donate_interval_seconds(true) == 6h for CWL");
    CHECK(coca::AccountStore::normalize_unit_name("野瘤人之王") == "野蛮人之王",
          "normalize_unit_name fixes 野瘤人之王 -> 野蛮人之王");
    CHECK(coca::AccountStore::normalize_unit_name("写箭女皇") == "弓箭女皇",
          "normalize_unit_name fixes 写箭女皇 -> 弓箭女皇");
    CHECK(coca::AccountStore::normalize_unit_name("诈弹塔") == "炸弹塔",
          "normalize_unit_name fixes 诈弹塔 -> 炸弹塔");
    if (cv::Mat f = load("cwl_step2b.png"); !f.empty()) {
        CHECK(coca::DonateTask::detect_cwl_active_day(f) == 2,
              "detect_cwl_active_day: cwl_step2b Prep Day -> day 2");
    }
    if (cv::Mat f = load("cwl_step4.png"); !f.empty()) {
        const coca::RectI grid_roi{260, 168, 760, 242};
        CHECK(matcher.has_template("troop_弓箭手"), "Matcher loads troop_弓箭手");
        const auto m_archer = matcher.find_template(f, "troop_弓箭手", 0.80, grid_roi);
        CHECK(m_archer.found && std::abs(m_archer.center_x() - 491) <= 10 &&
                  std::abs(m_archer.center_y() - 205) <= 10,
              "Matcher::find_template matches troop_弓箭手 near (491, 205) on cwl_step4");
        if (m_archer.found) {
            CHECK(coca::DonateTask::is_war_donate_slot_usable(f, m_archer.center_x(), m_archer.center_y()),
                  "is_war_donate_slot_usable accepts troop_弓箭手 on cwl_step4");
        }
    }
    if (cv::Mat f = load("cwl_step4_scroll1.png"); !f.empty()) {
        const coca::RectI grid_roi{260, 168, 760, 242};
        const auto m_witch = matcher.find_template(f, "troop_女巫", 0.80, grid_roi);
        std::cout << "  troop_女巫 war score=" << m_witch.score << " pos=("
                  << m_witch.center_x() << "," << m_witch.center_y() << ")\n";
        CHECK(m_witch.found, "Matcher::find_template matches troop_女巫 >= 0.80 on cwl_step4_scroll1");
        CHECK(coca::DonateTask::is_war_donate_slot_usable(f, m_witch.center_x(), m_witch.center_y()),
              "is_war_donate_slot_usable accepts troop_女巫 on cwl_step4_scroll1");
    }
    if (cv::Mat f = load("cwl_step4_scroll2.png"); !f.empty()) {
        const coca::RectI grid_roi{260, 168, 760, 242};
        const auto m_hh = matcher.find_template(f, "troop_猎手", 0.80, grid_roi);
        const auto m_furn = matcher.find_template(f, "troop_熔炉", 0.80, grid_roi);
        const auto m_ice = matcher.find_template(f, "troop_戈仑冰人", 0.80, grid_roi);
        std::cout << "  troop_猎手 score=" << m_hh.score << " troop_熔炉 score=" << m_furn.score
                  << " troop_戈仑冰人 score=" << m_ice.score << "\n";
        CHECK(m_hh.found, "Matcher::find_template matches troop_猎手 >= 0.80 on cwl_step4_scroll2");
        CHECK(coca::DonateTask::is_war_donate_slot_usable(f, m_hh.center_x(), m_hh.center_y()),
              "is_war_donate_slot_usable accepts troop_猎手 on cwl_step4_scroll2");
        CHECK(m_furn.found, "Matcher::find_template matches troop_熔炉 >= 0.80 on cwl_step4_scroll2");
        CHECK(coca::DonateTask::is_war_donate_slot_usable(f, m_furn.center_x(), m_furn.center_y()),
              "is_war_donate_slot_usable accepts troop_熔炉 on cwl_step4_scroll2");
        CHECK(m_ice.found, "Matcher::find_template matches troop_戈仑冰人 >= 0.80 on cwl_step4_scroll2");
        CHECK(coca::DonateTask::is_war_donate_slot_usable(f, m_ice.center_x(), m_ice.center_y()),
              "is_war_donate_slot_usable accepts troop_戈仑冰人 on cwl_step4_scroll2");
        CHECK(!matcher.find_template(f, "troop_弓箭手", 0.80, grid_roi).found,
              "troop_弓箭手 does not false-match on cwl_step4_scroll2");
    }

    // E2. Modern Army Picker army_troop_* template loading and matching checks
    CHECK(matcher.has_template("army_troop_雷龙"), "Matcher loads army_troop_雷龙");
    CHECK(matcher.has_template("army_troop_飞龙宝宝"), "Matcher loads army_troop_飞龙宝宝");
    CHECK(matcher.has_template("army_troop_气球兵"), "Matcher loads army_troop_气球兵");
    CHECK(matcher.has_template("army_troop_野蛮人"), "Matcher loads army_troop_野蛮人");
    if (cv::Mat f = load("vm2_picker_elixir1.png"); !f.empty()) {
        const coca::RectI picker_roi{20, 405, 1240, 305};
        const auto m_ed = matcher.find_template(f, "army_troop_雷龙", 0.85, picker_roi);
        const auto m_bd = matcher.find_template(f, "army_troop_飞龙宝宝", 0.85, picker_roi);
        std::cout << "  army_troop_雷龙 score=" << m_ed.score
                  << " pos=(" << m_ed.center_x() << "," << m_ed.center_y() << ")"
                  << " | army_troop_飞龙宝宝 score=" << m_bd.score
                  << " pos=(" << m_bd.center_x() << "," << m_bd.center_y() << ")\n";
        CHECK(m_ed.found, "Matcher matches army_troop_雷龙 >= 0.85 on vm2_picker_elixir1");
        CHECK(m_bd.found, "Matcher matches army_troop_飞龙宝宝 >= 0.85 on vm2_picker_elixir1");
    }
    if (cv::Mat f = load("vm2_picker_elixir0.png"); !f.empty()) {
        const coca::RectI full_picker_roi{20, 405, 1240, 305};
        const coca::RectI elixir_roi{795, 405, 465, 305};
        const auto no_ed = matcher.find_template(f, "army_troop_雷龙", 0.78, full_picker_roi);
        const auto m_loon = matcher.find_template(f, "army_troop_气球兵", 0.85, elixir_roi);
        CHECK(!no_ed.found, "army_troop_雷龙 does not false-match vm2_picker_elixir0 (incl. 小队)");
        CHECK(m_loon.found, "Matcher matches army_troop_气球兵 >= 0.85 on vm2_picker_elixir0");
    }

    // E. Snack box / 5-star cookie / Treasure Chest opening & mid-animation regression checks
    const std::string snack_box_path =
        R"(C:\Users\elysia\.gemini\antigravity\brain\0bbdcbf8-c496-4252-8e76-ebf78ac7716a\.user_uploaded\media_1796369330863_575b9377.jpg)";
    if (cv::Mat f = cv::imread(snack_box_path); !f.empty()) {
        CHECK(coca::GuardTask::detect_screen(ctx, f) == coca::GuardTask::ScreenState::PopupOverlay,
              "detect_screen: snack box opening screenshot -> PopupOverlay");
        const coca::OcrResult corner = ocr.recognize(
            f, coca::RectI{f.cols * 1080 / 1280, f.rows * 595 / 720,
                           f.cols * 195 / 1280, f.rows * 115 / 720});
        CHECK(corner.full_text.find("跳过") != std::string::npos,
              "snack box bottom-right ROI detects 跳过");
    }
    if (cv::Mat f = load("live_verify_vm2_mid.jpg"); !f.empty()) {
        CHECK(coca::GuardTask::detect_screen(ctx, f) == coca::GuardTask::ScreenState::PopupOverlay,
              "detect_screen: zero-text mid-animation snack/chest frame -> PopupOverlay");
    }
    {
        cv::Mat reveal(720, 1280, CV_8UC3, cv::Scalar(24, 24, 28));
        cv::Mat banner = render_synthetic_text_bgr(L"恭喜获得 传奇宝箱", L"点击继续");
        banner.copyTo(reveal(cv::Rect(320, 260, banner.cols, banner.rows)));
        CHECK(coca::GuardTask::detect_screen(ctx, reveal) == coca::GuardTask::ScreenState::PopupOverlay,
              "detect_screen: synthetic reward reveal frame -> PopupOverlay");
    }

    // F. ArmyTask::ensure_army_ready fast bypass when use_player_army == true
    {
        coca::VmProfile player_prof = cfg.get_profile(0);
        player_prof.army.use_player_army = true;
        player_prof.army.auto_claim_event_troops = false;
        coca::TaskHooks ph;
        ph.get_profile = [&player_prof]() { return player_prof; };
        ph.get_app_settings = [&cfg]() { return cfg.app_settings(); };
        coca::TaskContext pctx(0, ipc, adb, mumu, matcher, ocr, ph);
        CHECK(coca::ArmyTask::ensure_army_ready(pctx, true),
              "ArmyTask::ensure_army_ready returns true immediately when use_player_army == true");
    }
}

void test_live_all_modules_vm0() {
    std::cout << "\n--- [8] Safe Live End-to-End Test of ALL 6 Modules on VM #0 ---\n";

    coca::ConfigManager cfg("data");
    cfg.load_all();
    const auto settings = cfg.app_settings();
    coca::MuMuManager mumu(settings.mumu_manager_path);
    coca::AdbDriver adb(settings.adb_path);
    coca::IpcDriver ipc;
    ipc.configure_paths(settings.mumu_root, settings.ipc_dll_primary, settings.ipc_dll_fallback);
    const auto vms = mumu.list_vms();
    int vm0_port = 16384;
    for (const auto& v : vms) {
        if (v.index == 0) {
            CHECK(v.running, "VM #0 must be running for --live-modules test");
            if (v.adb_port > 0) vm0_port = v.adb_port;
        }
    }
    ipc.connect(0, settings.package_name);

    coca::Matcher matcher(settings.templates_dir);
    coca::OcrEngine ocr;
    CHECK(ocr.init(settings.models_dir, 2), "OcrEngine::init for live test");

    // Local safe profile copy (NEVER modifies saved user config or spends gems/cancels upgrades!)
    coca::VmProfile safe_prof = cfg.get_profile(0);
    safe_prof.guard.popup_auto_close = true;
    safe_prof.daily.collect_resources = true;
    safe_prof.army.auto_claim_event_troops = false;
    safe_prof.army.clear_old_army_on_first_run = false;
    safe_prof.upgrade.upgrade_buildings_enabled = true;
    safe_prof.upgrade.building_priority_list = {"不存在的测试建筑_不消耗资源"};
    safe_prof.upgrade.whitelist_heroes.clear();
    safe_prof.upgrade.whitelist_resource_military.clear();
    safe_prof.upgrade.whitelist_defense_gearup.clear();
    safe_prof.upgrade.whitelist_traps_collectors.clear();
    safe_prof.upgrade.building_supercharge = false;
    safe_prof.upgrade.lab_enabled = true;
    safe_prof.upgrade.lab_assistant = false;
    safe_prof.upgrade.pet_enabled = true;
    safe_prof.upgrade.wall_enabled = false;
    safe_prof.upgrade.use_builder_potion = false;
    safe_prof.upgrade.use_research_potion = false;
    safe_prof.upgrade.use_pet_potion = false;
    safe_prof.donate.daily_donate_enabled = true;
    safe_prof.ranked_war.war_donate_enabled = false;
    safe_prof.battle.enabled = true;
    safe_prof.battle.min_gold = 99999999; // Never deploy troops; scout 1 base & return cleanly!
    safe_prof.battle.min_elixir = 99999999;
    safe_prof.battle.min_dark = 99999999;
    safe_prof.battle.max_searches_per_round = 1;
    safe_prof.battle.force_attack_enabled = false;
    safe_prof.battle.search_interval_sec = 0;

    coca::TaskHooks hooks;
    hooks.get_profile = [&safe_prof]() { return safe_prof; };
    hooks.get_app_settings = [&cfg]() { return cfg.app_settings(); };
    hooks.on_log = [](coca::LogLevel lvl, const std::string& tag, const std::string& msg, const cv::Mat*) {
        const char* lv = (lvl == coca::LogLevel::Error) ? "ERR" :
                         (lvl == coca::LogLevel::Warn) ? "WRN" :
                         (lvl == coca::LogLevel::Info) ? "INF" : "DBG";
        std::cout << "    [" << lv << "][" << tag << "] " << msg << "\n";
    };

    coca::TaskContext ctx(0, ipc, adb, mumu, matcher, ocr, hooks);
    ctx.set_adb_endpoint("127.0.0.1", vm0_port);

    // 1. GuardTask live (allow extra attempts if game is reloading from idle screen)
    CHECK(coca::GuardTask::ensure_home(ctx, 12), "Live GuardTask::ensure_home succeeds on VM #0");
    coca::ResourceSnapshot res_before;
    CHECK(coca::GuardTask::read_home_resources(ctx, res_before), "Live GuardTask::read_home_resources before");
    std::cout << "  [Before] Gold=" << res_before.gold << " Elixir=" << res_before.elixir
              << " Dark=" << res_before.dark << " Builders=" << res_before.free_builders
              << "/" << res_before.total_builders << "\n";

    // 2. CollectTask live (free collector bubbles — only require increase if collectors weren't just emptied)
    const bool collected = coca::CollectTask::collect_village_resources(ctx);
    std::cout << "  [CollectTask] collect_village_resources returned " << (collected ? "true" : "false") << "\n";
    CHECK(coca::GuardTask::ensure_home(ctx, 4), "HomeVillage clean right after CollectTask");
    coca::ResourceSnapshot res_after_collect;
    CHECK(coca::GuardTask::read_home_resources(ctx, res_after_collect), "Live read_home_resources after collect");
    std::cout << "  [After Collect] Gold=" << res_after_collect.gold
              << " Elixir=" << res_after_collect.elixir
              << " Dark=" << res_after_collect.dark << "\n";
    CHECK(res_after_collect.gold >= res_before.gold &&
              res_after_collect.elixir >= res_before.elixir &&
              res_after_collect.dark >= res_before.dark,
          "Live collector collection increased or preserved Gold/Elixir/Dark");

    // 3. ArmyTask live
    const bool army_full = coca::ArmyTask::is_army_full(ctx);
    std::cout << "  [ArmyTask] is_army_full returned " << (army_full ? "true" : "false") << "\n";
    CHECK(army_full, "Live ArmyTask::is_army_full detects 352/352 full army cleanly");
    CHECK(coca::GuardTask::ensure_home(ctx, 4), "Back to HomeVillage after ArmyTask");

    // 4. UpgradeTask live (Lab, Pets, Buildings read-only check — never upgrades or cancels!)
    CHECK(!coca::UpgradeTask::upgrade_lab(ctx), "Live UpgradeTask::upgrade_lab sees running lab & exits cleanly");
    CHECK(!coca::UpgradeTask::upgrade_pets(ctx), "Live UpgradeTask::upgrade_pets sees upgrading pet & exits cleanly");
    CHECK(!coca::UpgradeTask::upgrade_buildings(ctx), "Live UpgradeTask::upgrade_buildings scans drawer & exits cleanly");
    CHECK(coca::GuardTask::ensure_home(ctx, 4), "Back to HomeVillage after UpgradeTask");

    // 5. DonateTask live
    const int donated = coca::DonateTask::run_daily_donations(ctx);
    std::cout << "  [DonateTask] donated=" << donated << "\n";
    CHECK(donated >= 0, "Live DonateTask::run_daily_donations completes cleanly");
    CHECK(coca::GuardTask::ensure_home(ctx, 4), "Back to HomeVillage after DonateTask");

    // 6. BattleTask live safe scout (0 troops dropped, 0 trophies lost)
    const auto outcome = coca::BattleTask::run_farming_round(ctx);
    std::cout << "  [BattleTask] run_farming_round outcome=" << static_cast<int>(outcome) << "\n";
    CHECK(outcome == coca::BattleTask::BattleOutcome::Skipped,
          "Live BattleTask::run_farming_round scouts 1 base & exits cleanly as Skipped");
    CHECK(coca::GuardTask::ensure_home(ctx, 5), "Back cleanly on HomeVillage after BattleTask scout");
}

void test_pause_squads_and_upgrade_aliases() {
    std::cout << "\n--- [8] Pause/Resume, Army Squads & Upgrade Alias Matching ---\n";

    // 1. ArmySettings::squads JSON round-trip & backward compatibility
    coca::ArmySettings army_with_squads;
    army_with_squads.troops = {{"雷龙", 6}};
    army_with_squads.squads = {{"野蛮人弓箭手小队", 2}, {"女巫戈仑小队", 1}};
    nlohmann::json aj = army_with_squads;
    coca::ArmySettings parsed_army = aj.get<coca::ArmySettings>();
    CHECK(parsed_army.squads.at("野蛮人弓箭手小队") == 2, "ArmySettings::squads round-trip count 2");
    CHECK(parsed_army.squads.at("女巫戈仑小队") == 1, "ArmySettings::squads round-trip count 1");

    nlohmann::json legacy_army_json = nlohmann::json{
        {"troops", {{"飞龙宝宝", 2}, {"雷龙", 11}}},
        {"spells", {{"雷电法术", 11}}}
    };
    coca::ArmySettings legacy_parsed = legacy_army_json.get<coca::ArmySettings>();
    CHECK(legacy_parsed.squads.empty(), "Legacy JSON without squads loads cleanly as empty map");

    // 2. Squads housing space accounting (6*30 + 2*15 + 1*55 = 265)
    CHECK(!coca::ArmyTask::is_capacity_full_for_army(240, 320, parsed_army),
          "240/320 not full when troops+squads require 265");
    CHECK(coca::ArmyTask::is_capacity_full_for_army(265, 320, parsed_army),
          "265/320 full when troops+squads sum to 265");

    // 3. Upgrade exact official-name matching (keep 反击木 and 复仇之塔 strictly separate!)
    CHECK(coca::UpgradeTask::matches_upgrade_name("反击木 Lv2", "反击木"), "反击木 matches 反击木 Lv2");
    CHECK(!coca::UpgradeTask::matches_upgrade_name("复仇之塔 Lv2", "反击木"), "反击木 does NOT match 复仇之塔 Lv2");
    CHECK(coca::UpgradeTask::matches_upgrade_name("复仇之塔 Lv2", "复仇之塔"), "复仇之塔 matches 复仇之塔 Lv2");
    CHECK(!coca::UpgradeTask::matches_upgrade_name("反击木 Lv2", "复仇之塔"), "复仇之塔 does NOT match 反击木 Lv2");
    CHECK(coca::UpgradeTask::matches_upgrade_name("烟花炮手塔x2", "烟花炮手塔"), "烟花炮手塔 matches 烟花炮手塔x2");
    CHECK(coca::UpgradeTask::matches_upgrade_name("火焰喷射器 Lv3", "火焰喷射器"), "火焰喷射器 matches");
    CHECK(coca::UpgradeTask::matches_upgrade_name("多人箭塔 Lv4", "多人箭塔"), "多人箭塔 matches");
    CHECK(coca::UpgradeTask::matches_upgrade_name("跳弹加农炮 Lv4", "跳弹加农炮"), "跳弹加农炮 matches");
    CHECK(coca::UpgradeTask::matches_upgrade_name("巨石碑 Lv4", "巨石碑"), "巨石碑 matches");
    CHECK(coca::UpgradeTask::matches_upgrade_name("终极炸弹 Lv2", "终极炸弹"), "终极炸弹 matches");
    CHECK(coca::UpgradeTask::matches_upgrade_name("野蛮人弓箭手小队 Lv4", "野蛮人弓箭手小队"),
          "Lab Squad name matches 野蛮人弓箭手小队");

    // 3b. UpgradeSettings::lab_priority_list JSON round-trip
    {
        coca::UpgradeSettings us;
        us.lab_priority_list = {"雷龙", "狂暴法术", "攻城战车", "飞龙小队"};
        nlohmann::json uj = us;
        coca::UpgradeSettings parsed_us;
        coca::from_json(uj, parsed_us);
        CHECK(parsed_us.lab_priority_list == us.lab_priority_list,
              "UpgradeSettings::lab_priority_list round-trip preserves exact order");
    }

    // 3c. Disconnect detection on uploaded screenshot + synthetic "连接中断 / 重试" dialog
    {
        coca::IpcDriver d_ipc("E:\\game\\mumu\\MuMuPlayer", "", "");
        coca::AdbDriver d_adb("adb");
        coca::MuMuManager d_mumu("MuMuManager.exe");
        coca::Matcher d_matcher;
        coca::OcrEngine d_ocr;
        d_ocr.init("assets/models");
        coca::TaskContext d_ctx(0, d_ipc, d_adb, d_mumu, d_matcher, d_ocr);

        cv::Mat synth_disc(720, 1280, CV_8UC3, cv::Scalar(22, 22, 22));
        cv::Mat text_blk = render_synthetic_text_bgr(L"连接中断", L"与服务器失去连接");
        cv::bitwise_not(text_blk, text_blk);
        text_blk.copyTo(synth_disc(cv::Rect(320, 220, text_blk.cols, text_blk.rows)));
        cv::Mat retry_blk = render_synthetic_text_bgr(L"重试", L"请检查网络连接");
        cv::bitwise_not(retry_blk, retry_blk);
        retry_blk.copyTo(synth_disc(cv::Rect(320, 440, retry_blk.cols, retry_blk.rows)));
        CHECK(coca::GuardTask::detect_screen(d_ctx, synth_disc) == coca::GuardTask::ScreenState::Disconnected,
              "Synthetic 连接中断 / 与服务器失去连接 detects ScreenState::Disconnected");
        CHECK(d_ctx.find_text(synth_disc, "重试", {}, 0.35f).has_value(),
              "Synthetic Disconnect dialog locates 重试 button at >= 0.35 conf");

        const std::string disc_img_path =
            "C:/Users/elysia/.gemini/antigravity/brain/0bbdcbf8-c496-4252-8e76-ebf78ac7716a/.user_uploaded/media_1796390564764_86e42e67.png";
        if (std::filesystem::exists(disc_img_path)) {
            cv::Mat real_disc = cv::imread(disc_img_path);
            if (!real_disc.empty()) {
                CHECK(coca::GuardTask::detect_screen(d_ctx, real_disc) == coca::GuardTask::ScreenState::Disconnected,
                      "Real uploaded 连接中断 screenshot detects ScreenState::Disconnected");
                CHECK(d_ctx.find_text(real_disc, "重试", {}, 0.35f).has_value(),
                      "Real uploaded 连接中断 screenshot locates 重试");
            }
        }

        // Synthetic Elixir-affordable drawer row: white digits + bright magenta droplet at x=1255 must be affordable=true
        cv::Mat synth_drawer(720, 1280, CV_8UC3, cv::Scalar(48, 38, 28));
        cv::circle(synth_drawer, cv::Point(1255, 195), 11, cv::Scalar(220, 30, 215), -1);
        coca::OcrResult fake_ocr;
        fake_ocr.lines.push_back(coca::OcrLine{"部落城堡", 0.99f, 995, 180, 90, 28});
        fake_ocr.lines.push_back(coca::OcrLine{"24 000 000", 0.99f, 1148, 184, 92, 22});
        const auto rows = coca::UpgradeTask::parse_builder_drawer_rows(synth_drawer, fake_ocr);
        CHECK(rows.size() == 1 && rows[0].affordable,
              "Elixir droplet icon at x=1255 does NOT mark white-cost row as unaffordable");
    }

    // 4. TaskContext pause/resume & Scheduler stopped pause guard
    coca::IpcDriver ipc("E:\\game\\mumu\\MuMuPlayer", "", "");
    coca::AdbDriver adb("adb");
    coca::MuMuManager mumu("MuMuManager.exe");
    coca::Matcher matcher;
    coca::OcrEngine ocr;
    std::atomic<bool> paused_flag{true};
    coca::TaskHooks hooks;
    hooks.is_paused = [&paused_flag]() { return paused_flag.load(); };
    coca::TaskContext ctx(0, ipc, adb, mumu, matcher, ocr, hooks);
    CHECK(ctx.is_paused(), "TaskContext::is_paused reflects hook=true");
    ctx.set_stop_flag(true);
    CHECK(!ctx.wait_if_paused(), "TaskContext::wait_if_paused exits cleanly with false when stopped");

    const auto tmp_dir = std::filesystem::temp_directory_path() / "coca_test_pause_sched";
    std::error_code ec;
    std::filesystem::remove_all(tmp_dir, ec);
    coca::ConfigManager cfg(tmp_dir.string());
    cfg.load_all();
    coca::Scheduler sched(cfg, mumu, adb, matcher, ocr);
    CHECK(!sched.is_bot_paused(2), "Stopped VM2 reports not paused");
    CHECK(!sched.pause_vm_bot(2), "pause_vm_bot returns false when VM2 is not running");
    CHECK(!sched.resume_vm_bot(2), "resume_vm_bot returns false when VM2 is not running");
    CHECK(!sched.get_vm_overview(2).bot_paused, "VmOverview::bot_paused defaults false");
    std::filesystem::remove_all(tmp_dir, ec);
}

void test_account_store_and_strict_upgrade() {
    std::cout << "\n--- [9] Account Identity, Scan Caching & Strict Blocking Queue ---\n";

    const std::string scratch =
        R"(C:\Users\elysia\.gemini\antigravity\brain\0bbdcbf8-c496-4252-8e76-ebf78ac7716a\scratch)";

    coca::IpcDriver ipc("E:\\game\\mumu\\MuMuPlayer", "", "");
    coca::AdbDriver adb("adb");
    coca::MuMuManager mumu("MuMuManager.exe");
    coca::Matcher matcher;
    coca::OcrEngine ocr;
    CHECK(ocr.init("assets/models", 2), "OcrEngine::init for account identity & drawer tests");
    coca::TaskContext ctx(0, ipc, adb, mumu, matcher, ocr);

    // 1. Account Identity on real HomeVillage captures
    {
        const auto p_vm0 = fs::path(scratch) / "final_vm0_home.png";
        if (fs::exists(p_vm0)) {
            cv::Mat f0 = cv::imread(p_vm0.string());
            std::string name;
            int xp = 0;
            CHECK(coca::GuardTask::read_account_identity(ctx, f0, name, xp),
                  "read_account_identity succeeds on final_vm0_home.png");
            std::cout << "  VM0 identity: name=\"" << name << "\" xp=" << xp << "\n";
            CHECK(name.find("梦海") != std::string::npos, "VM0 player name contains 梦海");
            CHECK(xp == 294, "VM0 XP level == 294");
        }

        const auto p_vm2 = fs::path(scratch) / "vm2_clean_home.png";
        if (fs::exists(p_vm2)) {
            cv::Mat f2 = cv::imread(p_vm2.string());
            std::string name;
            int xp = 0;
            CHECK(coca::GuardTask::read_account_identity(ctx, f2, name, xp),
                  "read_account_identity succeeds on vm2_clean_home.png");
            std::string lower_name = name;
            for (char& ch : lower_name) {
                ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            }
            std::cout << "  VM2 identity: name=\"" << name << "\" xp=" << xp << "\n";
            CHECK(lower_name.find("kianakaslana") != std::string::npos,
                  "VM2 player name matches kianakaslana");
            CHECK(xp == 206, "VM2 XP level == 206");
        }
    }

    // 2. Drawer level badges & active progress items
    {
        cv::Mat synth(720, 1280, CV_8UC3, cv::Scalar(48, 38, 28));
        cv::rectangle(synth, cv::Rect(938, 60, 320, 48), cv::Scalar(40, 175, 45), -1);
        coca::OcrResult fake_ocr;
        fake_ocr.lines.push_back(coca::OcrLine{"愤怒水母", 0.99f, 995, 64, 90, 22});
        fake_ocr.lines.push_back(coca::OcrLine{"3天14小时", 0.99f, 995, 88, 92, 18});
        fake_ocr.lines.push_back(coca::OcrLine{"13", 0.99f, 955, 290, 26, 20});
        fake_ocr.lines.push_back(coca::OcrLine{"独角 x 1", 0.99f, 995, 260, 88, 24});
        fake_ocr.lines.push_back(coca::OcrLine{"250 000", 0.99f, 1155, 264, 82, 22});

        const auto rows = coca::UpgradeTask::parse_builder_drawer_rows(synth, fake_ocr);
        const auto active = coca::UpgradeTask::parse_active_drawer_names(synth, fake_ocr);
        CHECK(rows.size() == 1 && rows[0].name == "独角" && rows[0].level == 13,
              "parse_builder_drawer_rows strips suffix and reads icon level=13");
        CHECK(active.contains("愤怒水母"),
              "parse_active_drawer_names captures active bar unit 愤怒水母");
    }

    {
        const auto p_tab4 = fs::path(scratch) / "recon_drawer_tab4.png";
        if (fs::exists(p_tab4)) {
            cv::Mat f4 = cv::imread(p_tab4.string());
            const coca::OcrResult dr4 = ocr.recognize(f4, coca::RectI{932, 55, 344, 595});
            const auto rows4 = coca::UpgradeTask::parse_builder_drawer_rows(f4, dr4);
            auto act4 = coca::UpgradeTask::parse_active_drawer_names(f4, dr4);
            if (!act4.contains("愤怒水母")) {
                std::cout << "  recon_drawer_tab4 top OCR lines:\n";
                for (const auto& ln : dr4.lines) {
                    std::cout << "    [" << ln.x << "," << ln.y << " " << ln.w << "x" << ln.h << "] \""
                              << ln.text << "\"\n";
                }
            }
            CHECK(act4.contains("愤怒水母"),
                  "recon_drawer_tab4.png extracts active pet 愤怒水母");
            bool has_lvl = false;
            for (const auto& r : rows4) {
                if (r.level > 0) {
                    has_lvl = true;
                    break;
                }
            }
            CHECK(has_lvl, "recon_drawer_tab4.png extracts >= 1 pet level badge > 0");
        }

        const auto p_vm0_dr = fs::path(scratch) / "final_vm0.png";
        if (fs::exists(p_vm0_dr)) {
            cv::Mat f_dr = cv::imread(p_vm0_dr.string());
            const coca::OcrResult dr0 = ocr.recognize(f_dr, coca::RectI{932, 55, 344, 595});
            const auto act0 = coca::UpgradeTask::parse_active_drawer_names(f_dr, dr0);
            CHECK(!act0.empty(), "final_vm0.png extracts active upgrading builder items");
            CHECK(!act0.contains("建筑和英雄") && !act0.contains("正在升级") && !act0.contains("其他升级"),
                  "parse_active_drawer_names excludes drawer headers");
        }
    }

    // 3. Strict blocking queue selection
    {
        coca::UpgradeTask::BuilderRowInfo r_dragon;
        r_dragon.name = "飞龙王";
        r_dragon.raw_text = "飞龙王 31 500 000";
        r_dragon.affordable = false;
        r_dragon.page = 0;

        coca::UpgradeTask::BuilderRowInfo r_cc;
        r_cc.name = "部落城堡";
        r_cc.raw_text = "部落城堡 24 000 000";
        r_cc.affordable = true;
        r_cc.page = 0;

        coca::UpgradeTask::BuilderRowInfo r_super;
        r_super.name = "X连弩 充能";
        r_super.raw_text = "X连弩 充能 14 000 000";
        r_super.affordable = true;
        r_super.is_supercharge = true;
        r_super.page = 1;

        const std::vector<std::string> prio{"飞龙王", "部落城堡", "X连弩"};
        const auto d_wait = coca::UpgradeTask::select_strict_upgrade_target(
            prio, {r_dragon, r_cc}, {}, {}, {}, false);
        CHECK(d_wait.action == coca::UpgradeTask::StrictUpgradeDecision::Action::WaitForResources &&
                  d_wait.target_priority_index == 0 && d_wait.target_queue_name == "飞龙王",
              "Strict priority blocks on unaffordable #1 and never skips to affordable #2");

        const auto d_active = coca::UpgradeTask::select_strict_upgrade_target(
            prio, {r_cc}, {"飞龙王"}, {}, {}, false);
        CHECK(d_active.action == coca::UpgradeTask::StrictUpgradeDecision::Action::Upgrade &&
                  d_active.target_priority_index == 1 && d_active.target_row.name == "部落城堡",
              "Strict priority advances past active #1 to affordable #2");

        const auto d_maxed = coca::UpgradeTask::select_strict_upgrade_target(
            prio, {r_cc}, {}, {"飞龙王"}, {}, false);
        CHECK(d_maxed.action == coca::UpgradeTask::StrictUpgradeDecision::Action::Upgrade &&
                  d_maxed.target_priority_index == 1 && d_maxed.target_row.name == "部落城堡",
              "Strict priority advances past cached maxed #1 to affordable #2");

        const auto d_no_sc = coca::UpgradeTask::select_strict_upgrade_target(
            {"X连弩", "部落城堡"}, {r_super, r_cc}, {}, {}, {}, false);
        CHECK(d_no_sc.action == coca::UpgradeTask::StrictUpgradeDecision::Action::Upgrade &&
                  d_no_sc.target_row.name == "部落城堡",
              "Supercharge row ignored when allow_supercharge=false");

        const auto d_sc = coca::UpgradeTask::select_strict_upgrade_target(
            {"X连弩", "部落城堡"}, {r_super, r_cc}, {}, {}, {}, true);
        CHECK(d_sc.action == coca::UpgradeTask::StrictUpgradeDecision::Action::Upgrade &&
                  d_sc.target_priority_index == 0,
              "Supercharge row eligible when allow_supercharge=true");
    }

    // 4. AccountStore per-account persistence, maxed caching & invalidation
    {
        const auto tmp_dir = fs::temp_directory_path() / "coca_test_account_store";
        std::error_code ec;
        fs::remove_all(tmp_dir, ec);

        std::string key0, key2;
        {
            coca::AccountStore store(tmp_dir.string());
            store.load();
            key0 = store.bind_vm_account(0, "梦海", 294);
            key2 = store.bind_vm_account(2, "kianakaslana", 206);
            CHECK(!key0.empty() && !key2.empty() && key0 != key2,
                  "AccountStore assigns distinct keys to VM0 (梦海) and VM2 (kianakaslana)");

            const std::vector<std::string> targets{"部落城堡", "反击木", "野蛮人之王"};
            // Scan reached bottom: 部落城堡 saw level 13, 反击木 saw nothing + not active -> maxed, 野蛮人之王 active -> not maxed
            store.record_scan_result(key0, "buildings", {{"部落城堡", 13}}, {"野蛮人之王"}, targets, true);

            const auto maxed = store.get_fresh_maxed_set(key0, "buildings");
            CHECK(maxed.contains("反击木"), "Absent queued item marked maxed after full bottom scan");
            CHECK(!maxed.contains("部落城堡"), "Upgradable item NOT marked maxed");
            CHECK(!maxed.contains("野蛮人之王"), "Active upgrading item NOT marked maxed");
            CHECK(!store.are_all_targets_maxed(key0, "buildings", targets),
                  "are_all_targets_maxed false when queued items still upgradable/active");
            CHECK(store.are_all_targets_maxed(key0, "buildings", {"反击木"}),
                  "are_all_targets_maxed true when all queried targets maxed");

            const auto rec_opt = store.get_account(key0);
            CHECK(rec_opt.has_value() && rec_opt->buildings.at("部落城堡").level == 13,
                  "AccountStore retains recorded level 13");
        }

        // Reload persisted accounts.json cleanly
        {
            coca::AccountStore reloaded(tmp_dir.string());
            CHECK(reloaded.load(), "AccountStore loads persisted accounts.json");
            CHECK(reloaded.get_vm_account_key(0) == key0 && reloaded.get_vm_account_key(2) == key2,
                  "AccountStore restores vm_bindings on reload");
            CHECK(reloaded.are_all_targets_maxed(key0, "buildings", {"反击木"}),
                  "Reloaded AccountStore preserves cached maxed flag");
            const auto rec = reloaded.get_account(key0);
            CHECK(rec.has_value() && rec->xp_level == 294 && rec->buildings.at("部落城堡").level == 13,
                  "Reloaded AccountStore preserves XP and building level");

            CHECK(reloaded.invalidate_maxed(key0, "buildings"),
                  "invalidate_maxed returns true when clearing buildings maxed flag");
            CHECK(!reloaded.are_all_targets_maxed(key0, "buildings", {"反击木"}),
                  "After invalidate_maxed, are_all_targets_maxed returns false");
        }

        fs::remove_all(tmp_dir, ec);
    }
}

void test_stability_improvements() {
    std::cout << "\n--- [10] Stability Improvements (Multi-Color, Variants/Multiscale, Tencent Overlays) ---\n";

    // 1. Matcher::match_multi_color & match_multi_color_1280
    {
        cv::Mat canvas(180, 320, CV_8UC3, cv::Scalar(20, 30, 40)); // B=20, G=30, R=40
        canvas.at<cv::Vec3b>(50, 100) = cv::Vec3b(10, 210, 245);    // R=245, G=210, B=10
        canvas.at<cv::Vec3b>(55, 108) = cv::Vec3b(30, 150, 220);    // R=220, G=150, B=30
        canvas.at<cv::Vec3b>(60, 112) = cv::Vec3b(200, 100, 50);    // R=50,  G=100, B=200

        const std::vector<coca::ColorPoint> pts{
            {0, 0, 245, 210, 10, 12},
            {8, 5, 220, 150, 30, 12},
            {12, 10, 50, 100, 200, 12},
        };
        CHECK(coca::Matcher::match_multi_color(canvas, 100, 50, pts, 1.0),
              "match_multi_color matches exact 3-point signature");
        CHECK(!coca::Matcher::match_multi_color(canvas, 105, 50, pts, 1.0),
              "match_multi_color rejects shifted anchor");

        // Tolerance boundary & min_ratio
        std::vector<coca::ColorPoint> pts_tol = pts;
        pts_tol[2].r = 90; // delta=40 > tol=12 -> 2/3 match
        CHECK(!coca::Matcher::match_multi_color(canvas, 100, 50, pts_tol, 1.0),
              "match_multi_color rejects 2/3 match when min_ratio=1.0");
        CHECK(coca::Matcher::match_multi_color(canvas, 100, 50, pts_tol, 0.66),
              "match_multi_color accepts 2/3 match when min_ratio=0.66");

        // 1280x720 scaled multi-color
        cv::Mat big(720, 1280, CV_8UC3, cv::Scalar(15, 25, 35));
        big.at<cv::Vec3b>(200, 400) = cv::Vec3b(0, 200, 250);
        big.at<cv::Vec3b>(210, 420) = cv::Vec3b(250, 200, 0);
        CHECK(coca::Matcher::match_multi_color_1280(big, 400, 200, {
                  {0, 0, 250, 200, 0, 10},
                  {20, 10, 0, 200, 250, 10},
              }, 1.0),
              "match_multi_color_1280 matches 1280x720 scaled anchor & offsets");
    }

    // 2. Matcher::find_template_variants & find_template_multiscale
    {
        coca::Matcher matcher("assets/templates");
        cv::Mat scene(220, 320, CV_8UC3, cv::Scalar(25, 35, 45));

        // Primary template (checkerboard pattern) vs _fb1 (striped diamond pattern)
        cv::Mat tmpl_a(36, 36, CV_8UC3, cv::Scalar(20, 20, 20));
        cv::rectangle(tmpl_a, cv::Rect(4, 4, 28, 28), cv::Scalar(220, 80, 40), -1);
        cv::circle(tmpl_a, cv::Point(18, 18), 8, cv::Scalar(40, 230, 230), -1);

        cv::Mat tmpl_b(36, 36, CV_8UC3, cv::Scalar(20, 20, 20));
        cv::rectangle(tmpl_b, cv::Rect(3, 10, 30, 16), cv::Scalar(50, 210, 70), -1);
        cv::line(tmpl_b, cv::Point(2, 2), cv::Point(34, 34), cv::Scalar(240, 240, 240), 3);

        const std::string base = "__tmp_test_variant";
        const std::string fb1 = "__tmp_test_variant_fb1";
        matcher.save_template_crop(base, tmpl_a, {0, 0, 36, 36});
        matcher.save_template_crop(fb1, tmpl_b, {0, 0, 36, 36});

        // Place tmpl_b in scene; base won't match, _fb1 must match
        tmpl_b.copyTo(scene(cv::Rect(140, 90, 36, 36)));
        const auto m_var = matcher.find_template_variants(scene, base, 0.85);
        CHECK(m_var.found && std::abs(m_var.x - 140) <= 2 && std::abs(m_var.y - 90) <= 2,
              "find_template_variants falls back to _fb1 when primary template absent");

        // Multiscale: place 1.04x scaled tmpl_a in a fresh scene
        cv::Mat scene_ms(220, 320, CV_8UC3, cv::Scalar(25, 35, 45));
        cv::Mat tmpl_a_scaled;
        cv::resize(tmpl_a, tmpl_a_scaled, cv::Size(), 1.04, 1.04, cv::INTER_LINEAR);
        tmpl_a_scaled.copyTo(scene_ms(cv::Rect(80, 60, tmpl_a_scaled.cols, tmpl_a_scaled.rows)));
        const auto m_ms = matcher.find_template_multiscale(scene_ms, base, 0.85, {}, {1.0, 0.96, 1.04});
        CHECK(m_ms.found && std::abs(m_ms.x - 80) <= 2 && std::abs(m_ms.y - 60) <= 2,
              "find_template_multiscale matches 1.04x target cleanly");

        matcher.delete_template(base);
        matcher.delete_template(fb1);
    }

    // 3. Real frozen-screen screenshot regressions (Tencent Payment Sheet & Event Center)
    {
        coca::ConfigManager cfg("data");
        cfg.load_all();
        const auto settings = cfg.app_settings();

        coca::MuMuManager mumu(settings.mumu_root);
        coca::AdbDriver adb(settings.adb_path);
        coca::Matcher matcher(settings.templates_dir);
        coca::OcrEngine ocr;
        ocr.init(settings.models_dir, 2);
        coca::IpcDriver ipc;
        coca::TaskHooks hooks;
        hooks.get_profile = [&cfg]() { return cfg.get_profile(0); };
        hooks.get_app_settings = [&cfg]() { return cfg.app_settings(); };
        coca::TaskContext ctx(0, ipc, adb, mumu, matcher, ocr, hooks);

        // 3a. Tencent 648 payment bottom sheet
        if (cv::Mat f_pay = cv::imread("data/logs/screenshots/vm0________20261205_140220_877.png");
            !f_pay.empty()) {
            CHECK(coca::GuardTask::is_tencent_payment_sheet(f_pay),
                  "is_tencent_payment_sheet true on real Tencent payment screenshot");
            CHECK(!coca::GuardTask::is_tencent_event_center(f_pay),
                  "is_tencent_event_center false on Tencent payment screenshot");
            CHECK(coca::GuardTask::detect_screen(ctx, f_pay) == coca::GuardTask::ScreenState::PopupOverlay,
                  "detect_screen classifies real Tencent payment screenshot as PopupOverlay (not Unknown)");
        }

        // 3b. Tencent Event Center ("大事件 | 年度大版本 | 日常")
        if (cv::Mat f_evt = cv::imread("data/logs/screenshots/vm2________20261205_144126_158.png");
            !f_evt.empty()) {
            const auto arrow = coca::GuardTask::find_top_left_gold_back_arrow(f_evt);
            CHECK(arrow.has_value() &&
                      arrow->first >= 60 && arrow->first <= 100 &&
                      arrow->second >= 75 && arrow->second <= 118,
                  "find_top_left_gold_back_arrow locates gold '<' on real Event Center screenshot");
            CHECK(coca::GuardTask::is_tencent_event_center(f_evt),
                  "is_tencent_event_center true on real Event Center screenshot");
            CHECK(!coca::GuardTask::is_tencent_payment_sheet(f_evt),
                  "is_tencent_payment_sheet false on Event Center screenshot");
            CHECK(coca::GuardTask::detect_screen(ctx, f_evt) == coca::GuardTask::ScreenState::PopupOverlay,
                  "detect_screen classifies real Event Center screenshot as PopupOverlay");
        }

        // 3b2. Real Season Pass ("月度令牌") must NOT trigger Event Center gold arrow (it closes via top-right red X)
        if (cv::Mat f_pass = cv::imread(
                R"(C:\Users\elysia\.gemini\antigravity\brain\883650a6-8a8a-4440-be1b-1b688c96e544\scratch\live_vm0_pass_stuck.png)");
            !f_pass.empty()) {
            const auto rx = coca::GuardTask::find_top_right_red_close_x(f_pass);
            CHECK(rx.has_value() && rx->first >= 1200 && rx->second <= 85,
                  "find_top_right_red_close_x locates top-right X on Season Pass screenshot");
            CHECK(!coca::GuardTask::find_top_left_gold_back_arrow(f_pass).has_value(),
                  "find_top_left_gold_back_arrow false on Season Pass screenshot");
            CHECK(!coca::GuardTask::is_tencent_event_center(f_pass),
                  "is_tencent_event_center false on Season Pass screenshot");
            CHECK(coca::GuardTask::detect_screen(ctx, f_pass) == coca::GuardTask::ScreenState::PopupOverlay,
                  "detect_screen classifies Season Pass screenshot as PopupOverlay");
        }

        // 3c. Normal HomeVillage screenshot & pure white cloud transition must NOT trigger false positives
        if (cv::Mat f_home = cv::imread("data/logs/verify_vm0.png"); !f_home.empty()) {
            CHECK(!coca::GuardTask::is_tencent_payment_sheet(f_home),
                  "is_tencent_payment_sheet false on normal verify_vm0.png");
            CHECK(!coca::GuardTask::is_tencent_event_center(f_home),
                  "is_tencent_event_center false on normal verify_vm0.png");
        }

        cv::Mat white_clouds(720, 1280, CV_8UC3, cv::Scalar(248, 248, 250));
        CHECK(!coca::GuardTask::is_tencent_payment_sheet(white_clouds),
              "is_tencent_payment_sheet rejects pure-white cloud transition screen");
        CHECK(!coca::GuardTask::is_tencent_event_center(white_clouds),
              "is_tencent_event_center rejects pure-white cloud transition screen");

        // 4. Verify 9 newly installed core UI templates load and match cleanly
        for (const char* tname : {"home_attack", "clan_chat_open", "btn_find_match", "army_window",
                                  "battle_end", "builder_icon", "btn_clan_chat", "lab_tab_icon", "pet_tab_icon"}) {
            CHECK(matcher.has_template(tname), std::string("Matcher loads core UI template: ") + tname);
        }

        const std::string scratch =
            R"(C:\Users\elysia\.gemini\antigravity\brain\0bbdcbf8-c496-4252-8e76-ebf78ac7716a\scratch)";
        auto load_s = [&](const std::string& fn) {
            return cv::imread(scratch + "\\" + fn);
        };

        if (cv::Mat f_home = load_s("final_vm0_home.png"); !f_home.empty()) {
            CHECK(matcher.find_template(f_home, "home_attack", 0.80, {10, 560, 160, 150}).found,
                  "home_attack matches final_vm0_home");
            CHECK(matcher.find_template(f_home, "builder_icon", 0.80, {1080, 480, 180, 140}).found,
                  "builder_icon matches final_vm0_home");
            CHECK(matcher.find_template(f_home, "btn_clan_chat", 0.80, {0, 280, 140, 150}).found,
                  "btn_clan_chat matches final_vm0_home");
            CHECK(!matcher.find_template(f_home, "army_window", 0.84, {140, 40, 240, 75}).found,
                  "army_window does not false-match HomeVillage");
            CHECK(!matcher.find_template(f_home, "battle_end", 0.82, {5, 490, 200, 100}).found,
                  "battle_end does not false-match HomeVillage");
            CHECK(coca::GuardTask::detect_screen(ctx, f_home) == coca::GuardTask::ScreenState::HomeVillage,
                  "detect_screen fast-path classifies final_vm0_home as HomeVillage");
        }
        if (cv::Mat f_chat = load_s("step1_vm0_chat1.png"); !f_chat.empty()) {
            CHECK(matcher.find_template(f_chat, "clan_chat_open", 0.82, {480, 295, 85, 115}).found,
                  "clan_chat_open matches step1_vm0_chat1");
            CHECK(coca::GuardTask::detect_screen(ctx, f_chat) == coca::GuardTask::ScreenState::ClanChat,
                  "detect_screen fast-path classifies step1_vm0_chat1 as ClanChat");
        }
        if (cv::Mat f_atk = load_s("recon_attack_menu.png"); !f_atk.empty()) {
            CHECK(matcher.find_template(f_atk, "btn_find_match", 0.84, {40, 470, 320, 110}).found,
                  "btn_find_match matches recon_attack_menu");
            CHECK(coca::GuardTask::detect_screen(ctx, f_atk) == coca::GuardTask::ScreenState::PopupOverlay,
                  "detect_screen fast-path classifies recon_attack_menu as PopupOverlay");
        }
        if (cv::Mat f_army = load_s("recon_army.png"); !f_army.empty()) {
            CHECK(matcher.find_template(f_army, "army_window", 0.84, {140, 40, 240, 75}).found,
                  "army_window matches recon_army");
            CHECK(coca::GuardTask::detect_screen(ctx, f_army) == coca::GuardTask::ScreenState::PopupOverlay,
                  "detect_screen fast-path classifies recon_army as PopupOverlay");
        }
        if (cv::Mat f_scout = load_s("recon_scout.png"); !f_scout.empty()) {
            CHECK(matcher.find_template(f_scout, "battle_end", 0.82, {5, 490, 200, 100}).found,
                  "battle_end matches recon_scout");
            CHECK(coca::GuardTask::detect_screen(ctx, f_scout) == coca::GuardTask::ScreenState::BattleScreen,
                  "detect_screen fast-path classifies recon_scout as BattleScreen");
            const auto loot = coca::BattleTask::parse_enemy_loot_frame(ctx, f_scout);
            CHECK(loot.valid && loot.gold == 935541 && loot.elixir == 962359 && loot.dark == 11628,
                  "Refactored single-OCR read_enemy_loot matches 935541 / 962359 / 11628 on recon_scout");
        }
        if (cv::Mat f_t2 = load_s("recon_drawer_tab2.png"); !f_t2.empty()) {
            CHECK(matcher.find_template(f_t2, "lab_tab_icon", 0.82, {920, 625, 360, 95}).found,
                  "lab_tab_icon matches recon_drawer_tab2");
        }
        if (cv::Mat f_t4 = load_s("recon_drawer_tab4.png"); !f_t4.empty()) {
            CHECK(matcher.find_template(f_t4, "pet_tab_icon", 0.82, {920, 625, 360, 95}).found,
                  "pet_tab_icon matches recon_drawer_tab4");
        }

        // 5. Round 3 templates & 15 user-uploaded real screenshots regression
        for (const char* tname : {"btn_next", "kick_dialog", "reconnect_btn", "reconnect_btn_fb1",
                                  "reconnect_btn_fb2", "helper_hut", "helper_hut_fb1",
                                  "helper_hut_fb2", "helper_hut_fb3", "forge_icon",
                                  "capital_airship", "clan_games_cart"}) {
            CHECK(matcher.has_template(tname), std::string("Matcher loads Round 3 template: ") + tname);
        }

        const std::string up_dir =
            R"(C:\Users\elysia\.gemini\antigravity\brain\883650a6-8a8a-4440-be1b-1b688c96e544\.user_uploaded)";
        auto load_u = [&](const std::string& fn) {
            cv::Mat img = cv::imread(up_dir + "\\" + fn);
            if (!img.empty() && img.cols == 1024 && img.rows == 576) {
                cv::resize(img, img, cv::Size(1280, 720), 0.0, 0.0, cv::INTER_CUBIC);
            }
            return img;
        };

        if (cv::Mat f_reconn = load_u("media_1796470302500_f9420f26.png"); !f_reconn.empty()) {
            CHECK(matcher.find_template_variants(f_reconn, "reconnect_btn", 0.84).found,
                  "reconnect_btn matches f9420f26");
            CHECK(coca::GuardTask::detect_screen(ctx, f_reconn) == coca::GuardTask::ScreenState::Disconnected,
                  "detect_screen classifies f9420f26 as Disconnected");
        }
        if (cv::Mat f_kick = load_u("media_1796470678937_40131430.jpg"); !f_kick.empty()) {
            CHECK(matcher.find_template_variants(f_kick, "kick_dialog", 0.80, {220, 200, 840, 260}).found,
                  "kick_dialog matches 40131430");
            CHECK(coca::GuardTask::detect_screen(ctx, f_kick) == coca::GuardTask::ScreenState::KickedByOtherDevice,
                  "detect_screen classifies 40131430 as KickedByOtherDevice");
        }
        if (cv::Mat f_next = load_u("media_1796470586583_2374f835.jpg"); !f_next.empty()) {
            CHECK(matcher.find_template_variants(f_next, "btn_next", 0.80, {980, 440, 295, 145}).found,
                  "btn_next matches 2374f835");
            CHECK(coca::GuardTask::detect_screen(ctx, f_next) == coca::GuardTask::ScreenState::BattleScreen,
                  "detect_screen classifies 2374f835 as BattleScreen");
        }
        if (cv::Mat f_star = load_u("media_1796515284398_2c45c401.jpg"); !f_star.empty()) {
            CHECK(!coca::GuardTask::is_tencent_event_center(f_star),
                  "is_tencent_event_center false on Star Bonus modal 2c45c401");
            CHECK(!coca::GuardTask::is_season_piggy_bank_scene(f_star),
                  "is_season_piggy_bank_scene false on Star Bonus modal 2c45c401");
            CHECK(!coca::GuardTask::is_normal_chest_scene(f_star),
                  "is_normal_chest_scene false on Star Bonus modal 2c45c401");
            CHECK(coca::GuardTask::detect_screen(ctx, f_star) == coca::GuardTask::ScreenState::PopupOverlay,
                  "detect_screen classifies Star Bonus modal 2c45c401 as PopupOverlay");
        }
        if (cv::Mat f_warden = load_u("media_1796518592582_11f802e2.jpg"); !f_warden.empty()) {
            CHECK(coca::GuardTask::detect_screen(ctx, f_warden) == coca::GuardTask::ScreenState::BattleScreen,
                  "detect_screen classifies battle with Warden swap popup 11f802e2 as BattleScreen");
        }
        if (cv::Mat f_lay = load_u("media_1796521572024_fd641e3b.jpg"); !f_lay.empty()) {
            CHECK(!matcher.find_template(f_lay, "btn_donate", 0.84, {300, 128, 168, 505}).found,
                  "btn_donate does not match centered [复制] layout share button inside donate_btn_roi");
            const coca::OcrResult r_lay_chat = ocr.recognize(f_lay, {10, 128, 468, 505});
            CHECK(coca::DonateTask::find_chat_donate_buttons(f_lay, r_lay_chat).empty(),
                  "find_chat_donate_buttons rejects [复制] layout share card");
            CHECK(coca::GuardTask::detect_screen(ctx, f_lay) == coca::GuardTask::ScreenState::ClanChat,
                  "detect_screen classifies fd641e3b with open chat as ClanChat");
            cv::Mat f_lay_editor = f_lay.clone();
            cv::rectangle(f_lay_editor, cv::Rect(0, 0, 565, 720), cv::Scalar(40, 40, 40), -1);
            CHECK(coca::GuardTask::detect_screen(ctx, f_lay_editor) == coca::GuardTask::ScreenState::PopupOverlay,
                  "detect_screen classifies Layout Editor fd641e3b (chat closed) as PopupOverlay");
        }
        if (cv::Mat f_piggy = load_u("media_1796470897699_82ef5a31.jpg"); !f_piggy.empty()) {
            CHECK(coca::GuardTask::is_season_piggy_bank_scene(f_piggy),
                  "is_season_piggy_bank_scene true on 82ef5a31");
            CHECK(!coca::GuardTask::is_normal_chest_scene(f_piggy),
                  "is_normal_chest_scene false on 82ef5a31");
            CHECK(coca::GuardTask::detect_screen(ctx, f_piggy) == coca::GuardTask::ScreenState::PopupOverlay,
                  "detect_screen classifies 82ef5a31 piggy bank as PopupOverlay");
        }
        if (cv::Mat f_chest = load_u("media_1796470927281_31b822aa.jpg"); !f_chest.empty()) {
            CHECK(coca::GuardTask::is_normal_chest_scene(f_chest),
                  "is_normal_chest_scene true on 31b822aa");
            CHECK(!coca::GuardTask::is_season_piggy_bank_scene(f_chest),
                  "is_season_piggy_bank_scene false on 31b822aa");
            CHECK(coca::GuardTask::detect_screen(ctx, f_chest) == coca::GuardTask::ScreenState::PopupOverlay,
                  "detect_screen classifies 31b822aa chest as PopupOverlay");
        }
        for (const char* popup_fn : {"media_1796470459945_c2dcf0a9.jpg",
                                     "media_1796470495818_2c20180a.jpg",
                                     "media_1796470529808_6e2cd8f0.jpg",
                                     "media_1796470634056_c7e5445b.jpg",
                                     "media_1796471107918_96ad838a.jpg",
                                     "media_1796471130776_f0aded7a.jpg"}) {
            if (cv::Mat f_pop = load_u(popup_fn); !f_pop.empty()) {
                CHECK(!coca::GuardTask::is_season_piggy_bank_scene(f_pop),
                      std::string("is_season_piggy_bank_scene false on ") + popup_fn);
                CHECK(!coca::GuardTask::is_normal_chest_scene(f_pop),
                      std::string("is_normal_chest_scene false on ") + popup_fn);
                CHECK(coca::GuardTask::detect_screen(ctx, f_pop) == coca::GuardTask::ScreenState::PopupOverlay,
                      std::string("detect_screen classifies as PopupOverlay: ") + popup_fn);
            }
        }
        for (const char* home_fn : {"media_1796470481972_d3dd2630.jpg",
                                    "media_1796470488741_584720b7.jpg",
                                    "media_1796470629924_5dfb476b.jpg",
                                    "media_1796470638857_d36f5e1b.jpg"}) {
            if (cv::Mat f_hm = load_u(home_fn); !f_hm.empty()) {
                CHECK(!coca::GuardTask::is_season_piggy_bank_scene(f_hm),
                      std::string("is_season_piggy_bank_scene false on ") + home_fn);
                CHECK(!coca::GuardTask::is_normal_chest_scene(f_hm),
                      std::string("is_normal_chest_scene false on ") + home_fn);
                CHECK(coca::GuardTask::detect_screen(ctx, f_hm) == coca::GuardTask::ScreenState::HomeVillage,
                      std::string("detect_screen classifies as HomeVillage: ") + home_fn);
            }
        }
        if (cv::Mat f_hh1 = load_u("media_1796470481972_d3dd2630.jpg"); !f_hh1.empty()) {
            CHECK(matcher.find_template_variants(f_hh1, "helper_hut", 0.78, {180, 100, 920, 440}).found,
                  "helper_hut variants match d3dd2630");
        }
        if (cv::Mat f_hh2 = load_u("media_1796470488741_584720b7.jpg"); !f_hh2.empty()) {
            CHECK(matcher.find_template_variants(f_hh2, "helper_hut", 0.78, {180, 100, 920, 440}).found,
                  "helper_hut variants match 584720b7");
        }
    }
}

void test_pet_house_upgrade_fix() {
    std::cout << "\n--- [11] Pet House Idle vs Busy Detection & Reference Pet Templates ---\n";

    coca::ConfigManager cfg("data");
    cfg.load_all();
    const auto settings = cfg.app_settings();

    coca::MuMuManager mumu(settings.mumu_root);
    coca::AdbDriver adb(settings.adb_path);
    coca::Matcher matcher(settings.templates_dir);
    coca::OcrEngine ocr;
    CHECK(ocr.init(settings.models_dir, 2), "OcrEngine::init for Pet House tests");
    coca::IpcDriver ipc;
    coca::TaskHooks hooks;
    hooks.get_profile = [&cfg]() { return cfg.get_profile(0); };
    hooks.get_app_settings = [&cfg]() { return cfg.app_settings(); };
    coca::TaskContext ctx(0, ipc, adb, mumu, matcher, ocr, hooks);

    // 1. Verify all 17 borrowed Pet House & drawer badge templates load cleanly
    for (const char* tname : {
             "pet_name_莱希", "pet_name_闪枭", "pet_name_大牦", "pet_name_独角",
             "pet_name_冰牙", "pet_name_地兽", "pet_name_猛蜥", "pet_name_凤凰",
             "pet_name_灵狐", "pet_name_愤怒水母", "pet_name_阿啾", "pet_name_贪婪渡鸦",
             "drawer_digit_0", "drawer_digit_1", "drawer_digit_slash",
             "pet_locked_icon", "drawer_worker_idle"}) {
        CHECK(matcher.has_template(tname), std::string("Matcher loads Pet/Drawer template: ") + tname);
    }

    // 2. Real idle Pet House frames (1/1, "工人空闲中", card #1 has "6天 12小时") must NOT report upgrading!
    const std::string cur_scratch =
        R"(C:\Users\elysia\.gemini\antigravity\brain\d9e4b1ed-b02f-498b-a211-a80750b80068\scratch)";
    if (cv::Mat f_idle = cv::imread(cur_scratch + "\\live_6_pet_tab_fresh.png"); !f_idle.empty()) {
        std::set<std::string> act;
        CHECK(!coca::UpgradeTask::is_pet_house_upgrading_frame(ctx, f_idle, &act),
              "is_pet_house_upgrading_frame returns FALSE on idle 1/1 Pet House (no false positive from card #1 timer)");
        CHECK(act.empty(), "Idle Pet House reports empty active_names");

        const auto rows = coca::UpgradeTask::scan_pet_drawer_rows(ctx, f_idle, {932, 62, 344, 582});
        CHECK(rows.size() == 6, "scan_pet_drawer_rows finds all 6 upgradable pets on live_6_pet_tab_fresh.png");
        bool found_unicorn = false;
        for (const auto& r : rows) {
            CHECK(r.affordable, std::string("Pet affordable on white Dark Elixir cost: ") + r.name);
            if (r.name == "独角") {
                found_unicorn = true;
                CHECK(r.center_y >= 295 && r.center_y <= 335, "独角 card center_y accurately aligned");
            }
        }
        CHECK(found_unicorn, "scan_pet_drawer_rows identifies 独角 accurately");

        const std::vector<std::string> prio{"独角", "冰牙", "地兽", "猛蜥", "凤凰"};
        const auto dec = coca::UpgradeTask::select_strict_upgrade_target(prio, rows, {}, {}, {}, false);
        CHECK(dec.action == coca::UpgradeTask::StrictUpgradeDecision::Action::Upgrade &&
                  dec.target_row.name == "独角",
              "select_strict_upgrade_target picks #1 priority 独角 when idle and affordable");
    }

    if (cv::Mat f_scrolled = cv::imread(cur_scratch + "\\live_3_pet_tab_p1.png"); !f_scrolled.empty()) {
        CHECK(!coca::UpgradeTask::is_pet_house_upgrading_frame(ctx, f_scrolled, nullptr),
              "is_pet_house_upgrading_frame returns FALSE on scrolled 1/1 Pet House drawer");
    }

    // 3. Real active Lab frame (0/1, "熔岩猎犬 6天 4小时") must report upgrading!
    if (cv::Mat f_lab_busy = cv::imread(cur_scratch + "\\live_5_lab_tab_active.png"); !f_lab_busy.empty()) {
        std::set<std::string> lab_act;
        CHECK(coca::UpgradeTask::is_lab_upgrading_frame(ctx, f_lab_busy, &lab_act),
              "is_lab_upgrading_frame returns TRUE on active 0/1 Lab drawer");
    }

    // 4. Real active Pet House frame (0/1, "愤怒水母 10小时 5分钟", red costs) must report upgrading!
    const std::string prev_scratch =
        R"(C:\Users\elysia\.gemini\antigravity\brain\0bbdcbf8-c496-4252-8e76-ebf78ac7716a\scratch)";
    if (cv::Mat f_pet_busy = cv::imread(prev_scratch + "\\recon_drawer_tab4.png"); !f_pet_busy.empty()) {
        std::set<std::string> pet_act;
        CHECK(coca::UpgradeTask::is_pet_house_upgrading_frame(ctx, f_pet_busy, &pet_act),
              "is_pet_house_upgrading_frame returns TRUE on active 0/1 Pet House (愤怒水母)");
        CHECK(pet_act.contains("愤怒水母"),
              "is_pet_house_upgrading_frame extracts active pet 愤怒水母 via template/OCR");

        const auto rows_red = coca::UpgradeTask::scan_pet_drawer_rows(ctx, f_pet_busy, {932, 62, 344, 582});
        CHECK(rows_red.size() == 5, "scan_pet_drawer_rows finds 5 non-active pets on recon_drawer_tab4.png");
        for (const auto& r : rows_red) {
            CHECK(!r.affordable, std::string("Pet marked unaffordable on red Dark Elixir cost: ") + r.name);
            CHECK(r.name != "愤怒水母", "Active upgrading pet on green bar is excluded from upgradable rows");
        }
    }
}

} // namespace

int main(int argc, char* argv[]) {
    SetConsoleOutputCP(CP_UTF8);
    bool run_live_modules = false;
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--live-modules") {
            run_live_modules = true;
        }
    }

    std::cout << "=== COCA Verification Suite ===\n";

    test_config_and_profiles();
    test_donate_evaluate_mode();
    test_resource_bar_fill_estimation();
    test_mumu_and_ipc_and_ocr();
    test_matcher();
    test_live_guard_and_scheduler();
    test_donate_button_and_slot_filtering();
    test_all_modules_on_real_frames();
    test_pause_squads_and_upgrade_aliases();
    test_account_store_and_strict_upgrade();
    test_stability_improvements();
    test_pet_house_upgrade_fix();

    if (run_live_modules) {
        test_live_all_modules_vm0();
    }

    std::cout << "\n=== Summary: " << g_passed_tests << "/" << g_total_tests
              << " passed, " << g_failed_tests << " failed ===\n";
    return g_failed_tests == 0 ? 0 : 1;
}
