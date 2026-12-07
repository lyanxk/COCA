#include "core/config.hpp"

#include <algorithm>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace fs = std::filesystem;

namespace coca {

namespace {

template <typename T>
void read_opt(const nlohmann::json& j, const char* key, T& out) {
    if (j.is_object() && j.contains(key) && !j.at(key).is_null()) {
        try {
            out = j.at(key).get<T>();
        } catch (...) {
            // Keep existing default on type mismatch
        }
    }
}

std::string format_timestamp_compact() {
    auto now = std::chrono::system_clock::now();
    auto tt = std::chrono::system_clock::to_time_t(now);
    std::tm tm_buf{};
    localtime_s(&tm_buf, &tt);
    std::ostringstream oss;
    oss << std::put_time(&tm_buf, "%Y%m%d_%H%M%S");
    return oss.str();
}

std::string format_file_time(const fs::file_time_type& ftime) {
    auto sctp = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
        ftime - fs::file_time_type::clock::now() + std::chrono::system_clock::now());
    auto tt = std::chrono::system_clock::to_time_t(sctp);
    std::tm tm_buf{};
    localtime_s(&tm_buf, &tt);
    std::ostringstream oss;
    oss << std::put_time(&tm_buf, "%Y-%m-%d %H:%M:%S");
    return oss.str();
}

std::string canonicalize_unit_name(const std::string& name) {
    static const std::map<std::string, std::string> kAliases{
        {"猎手", "英雄猎手"},
        {"烈焰熔炉", "熔炉"},
        {"龙骑士", "飞龙骑士"},
        {"雷霆泰坦", "雷电泰坦"},
        {"雷电龙", "雷龙"},
        {"冰人", "戈仑冰人"},
        {"投矛手", "巨矛投手"},
        {"龙宝", "飞龙宝宝"},
        {"疗伤学徒", "学徒守卫"},
        {"超龙", "超级飞龙"},
        {"超弓", "超级弓箭手"},
        {"超法", "超级法师"},
        {"超亡", "超级亡灵"},
        {"超女巫", "超级女巫"},
        {"疯狂蔓生法术", "蔓生法术"},
        {"伤害药水法术", "英勇法术"},
    };
    const auto it = kAliases.find(name);
    return (it != kAliases.end()) ? it->second : name;
}

void normalize_unit_map(std::map<std::string, int>& m) {
    std::map<std::string, int> normalized;
    for (const auto& [raw_key, count] : m) {
        if (count <= 0) {
            continue;
        }
        const std::string canon = canonicalize_unit_name(raw_key);
        if (canon.empty()) {
            continue;
        }
        auto it = normalized.find(canon);
        if (it == normalized.end()) {
            normalized.emplace(canon, count);
        } else {
            it->second = std::max(it->second, count);
        }
    }
    m = std::move(normalized);
}

void normalize_unit_list(std::vector<std::string>& list) {
    std::vector<std::string> out;
    for (const auto& raw : list) {
        const std::string canon = canonicalize_unit_name(raw);
        if (!canon.empty() && std::find(out.begin(), out.end(), canon) == out.end()) {
            out.push_back(canon);
        }
    }
    list = std::move(out);
}

bool is_safe_backup_filename(const std::string& filename) {
    if (filename.empty()) {
        return false;
    }
    if (filename.find("..") != std::string::npos ||
        filename.find('/') != std::string::npos ||
        filename.find('\\') != std::string::npos) {
        return false;
    }
    return filename.ends_with(".json");
}

} // namespace

VmProfile VmProfile::make_default(int vm_id) {
    VmProfile p;
    p.vm_id = vm_id;

    if (vm_id == 0) {
        p.name = "#0 MuMu安卓设备";
        p.guard.kick_wait_minutes = 3;

        p.army.preset_label = "2 龙宝 + 11 雷龙 + 雷电法术 + 攻城战车";
        p.army.troops = {{"飞龙宝宝", 2}, {"雷龙", 11}};
        p.army.spells = {{"雷电法术", 11}};
        p.army.siege_machines = {{"攻城战车", 1}};

        p.ranked_war.war_auto_start = false;
        p.ranked_war.war_donate_enabled = true;

        p.donate.mode_switch_enabled = true;

        p.upgrade.whitelist_heroes = {"野蛮人之王", "飞盾战神"};
        p.upgrade.use_builder_potion = false;
        p.upgrade.use_research_potion = false;
        p.upgrade.wall_enabled = true;
    } else if (vm_id == 1) {
        p.name = "#1 MuMu安卓设备-1";
        p.guard.kick_wait_minutes = 6;

        p.army.preset_label = "超级飞龙 + 狂暴法术 + 攻城战车";
        p.army.troops = {{"超级飞龙", 8}};
        p.army.super_troops = {"超级飞龙"};
        p.army.spells = {{"狂暴法术", 5}};
        p.army.siege_machines = {{"攻城战车", 1}};

        p.ranked_war.war_auto_start = true;
        p.ranked_war.war_donate_enabled = false;

        p.donate.mode_switch_enabled = false;

        p.upgrade.whitelist_heroes = {"野蛮人之王", "弓箭女皇", "大守护者", "飞盾战神", "亡灵王子", "第6英雄"};
        p.upgrade.use_builder_potion = true;
        p.upgrade.use_research_potion = true;
        p.upgrade.wall_enabled = false;
    } else {
        p.name = "#2 MuMu安卓设备-1-1";
        p.guard.kick_wait_minutes = 3;

        p.army.preset_label = "自定义配兵";
        p.army.troops = {{"飞龙宝宝", 2}, {"雷龙", 11}};
        p.army.spells = {{"雷电法术", 11}};
        p.army.siege_machines = {{"攻城战车", 1}};

        p.ranked_war.war_auto_start = false;
        p.ranked_war.war_donate_enabled = false;

        p.donate.mode_switch_enabled = false;

        p.upgrade.use_builder_potion = false;
        p.upgrade.use_research_potion = false;
        p.upgrade.wall_enabled = false;
    }

    return p;
}

void to_json(nlohmann::json& j, const AppSettings& v) {
    j = nlohmann::json{
        {"mumu_root", v.mumu_root},
        {"adb_path", v.adb_path},
        {"mumu_manager_path", v.mumu_manager_path},
        {"ipc_dll_primary", v.ipc_dll_primary},
        {"ipc_dll_fallback", v.ipc_dll_fallback},
        {"package_name", v.package_name},
        {"server_host", v.server_host},
        {"server_port", v.server_port},
        {"models_dir", v.models_dir},
        {"templates_dir", v.templates_dir},
        {"data_dir", v.data_dir},
        {"web_dir", v.web_dir},
    };
}

void from_json(const nlohmann::json& j, AppSettings& v) {
    read_opt(j, "mumu_root", v.mumu_root);
    read_opt(j, "adb_path", v.adb_path);
    read_opt(j, "mumu_manager_path", v.mumu_manager_path);
    read_opt(j, "ipc_dll_primary", v.ipc_dll_primary);
    read_opt(j, "ipc_dll_fallback", v.ipc_dll_fallback);
    read_opt(j, "package_name", v.package_name);
    read_opt(j, "server_host", v.server_host);
    read_opt(j, "server_port", v.server_port);
    read_opt(j, "models_dir", v.models_dir);
    read_opt(j, "templates_dir", v.templates_dir);
    read_opt(j, "data_dir", v.data_dir);
    read_opt(j, "web_dir", v.web_dir);
}

void to_json(nlohmann::json& j, const GuardSettings& v) {
    j = nlohmann::json{
        {"enabled", v.enabled},
        {"kick_wait_minutes", v.kick_wait_minutes},
        {"online_minutes", v.online_minutes},
        {"rest_minutes", v.rest_minutes},
        {"freeze_restart_seconds", v.freeze_restart_seconds},
        {"popup_auto_close", v.popup_auto_close},
        {"auto_restart_on_crash", v.auto_restart_on_crash},
    };
}

void from_json(const nlohmann::json& j, GuardSettings& v) {
    read_opt(j, "enabled", v.enabled);
    read_opt(j, "kick_wait_minutes", v.kick_wait_minutes);
    read_opt(j, "online_minutes", v.online_minutes);
    read_opt(j, "rest_minutes", v.rest_minutes);
    read_opt(j, "freeze_restart_seconds", v.freeze_restart_seconds);
    read_opt(j, "popup_auto_close", v.popup_auto_close);
    read_opt(j, "auto_restart_on_crash", v.auto_restart_on_crash);
}

void to_json(nlohmann::json& j, const ArmySettings& v) {
    j = nlohmann::json{
        {"use_player_army", v.use_player_army},
        {"clear_old_army_on_first_run", v.clear_old_army_on_first_run},
        {"auto_claim_event_troops", v.auto_claim_event_troops},
        {"preset_label", v.preset_label},
        {"troops", v.troops},
        {"super_troops", v.super_troops},
        {"squads", v.squads},
        {"spells", v.spells},
        {"siege_machines", v.siege_machines},
    };
}

void from_json(const nlohmann::json& j, ArmySettings& v) {
    read_opt(j, "use_player_army", v.use_player_army);
    read_opt(j, "clear_old_army_on_first_run", v.clear_old_army_on_first_run);
    read_opt(j, "auto_claim_event_troops", v.auto_claim_event_troops);
    read_opt(j, "preset_label", v.preset_label);
    read_opt(j, "troops", v.troops);
    read_opt(j, "super_troops", v.super_troops);
    read_opt(j, "squads", v.squads);
    read_opt(j, "spells", v.spells);
    read_opt(j, "siege_machines", v.siege_machines);
    normalize_unit_map(v.troops);
    normalize_unit_list(v.super_troops);
    normalize_unit_map(v.squads);
    normalize_unit_map(v.spells);
    normalize_unit_map(v.siege_machines);
}

void to_json(nlohmann::json& j, const BattleSettings& v) {
    j = nlohmann::json{
        {"enabled", v.enabled},
        {"rounds_per_loop", v.rounds_per_loop},
        {"stop_on_gold_full", v.stop_on_gold_full},
        {"stop_on_elixir_full", v.stop_on_elixir_full},
        {"stop_on_dark_full", v.stop_on_dark_full},
        {"min_gold", v.min_gold},
        {"min_elixir", v.min_elixir},
        {"min_dark", v.min_dark},
        {"search_interval_sec", v.search_interval_sec},
        {"max_searches_per_round", v.max_searches_per_round},
        {"cloud_timeout_sec", v.cloud_timeout_sec},
        {"cloud_pause_min", v.cloud_pause_min},
        {"dead_base_detect", v.dead_base_detect},
        {"force_attack_enabled", v.force_attack_enabled},
        {"force_attack_multiplier", v.force_attack_multiplier},
        {"deploy_strategy", v.deploy_strategy},
        {"force_deploy_strategy", v.force_deploy_strategy},
        {"deploy_heroes", v.deploy_heroes},
        {"deploy_spells", v.deploy_spells},
        {"zap_collectors", v.zap_collectors},
        {"early_return_remain_pct", v.early_return_remain_pct},
        {"stagnation_sec", v.stagnation_sec},
        {"stop_at_100_pct", v.stop_at_100_pct},
    };
}

void from_json(const nlohmann::json& j, BattleSettings& v) {
    read_opt(j, "enabled", v.enabled);
    read_opt(j, "rounds_per_loop", v.rounds_per_loop);
    read_opt(j, "stop_on_gold_full", v.stop_on_gold_full);
    read_opt(j, "stop_on_elixir_full", v.stop_on_elixir_full);
    read_opt(j, "stop_on_dark_full", v.stop_on_dark_full);
    read_opt(j, "min_gold", v.min_gold);
    read_opt(j, "min_elixir", v.min_elixir);
    read_opt(j, "min_dark", v.min_dark);
    read_opt(j, "search_interval_sec", v.search_interval_sec);
    read_opt(j, "max_searches_per_round", v.max_searches_per_round);
    read_opt(j, "cloud_timeout_sec", v.cloud_timeout_sec);
    read_opt(j, "cloud_pause_min", v.cloud_pause_min);
    read_opt(j, "dead_base_detect", v.dead_base_detect);
    read_opt(j, "force_attack_enabled", v.force_attack_enabled);
    read_opt(j, "force_attack_multiplier", v.force_attack_multiplier);
    read_opt(j, "deploy_strategy", v.deploy_strategy);
    read_opt(j, "force_deploy_strategy", v.force_deploy_strategy);
    read_opt(j, "deploy_heroes", v.deploy_heroes);
    read_opt(j, "deploy_spells", v.deploy_spells);
    read_opt(j, "zap_collectors", v.zap_collectors);
    read_opt(j, "early_return_remain_pct", v.early_return_remain_pct);
    read_opt(j, "stagnation_sec", v.stagnation_sec);
    read_opt(j, "stop_at_100_pct", v.stop_at_100_pct);
}

void to_json(nlohmann::json& j, const RankedWarSettings& v) {
    j = nlohmann::json{
        {"ranked_enabled", v.ranked_enabled},
        {"ranked_attacks_per_round", v.ranked_attacks_per_round},
        {"war_attack_enabled", v.war_attack_enabled},
        {"war_second_attack_bottom_up", v.war_second_attack_bottom_up},
        {"war_auto_start", v.war_auto_start},
        {"war_donate_enabled", v.war_donate_enabled},
        {"war_donate_troops", v.war_donate_troops},
    };
}

void from_json(const nlohmann::json& j, RankedWarSettings& v) {
    read_opt(j, "ranked_enabled", v.ranked_enabled);
    read_opt(j, "ranked_attacks_per_round", v.ranked_attacks_per_round);
    read_opt(j, "war_attack_enabled", v.war_attack_enabled);
    read_opt(j, "war_second_attack_bottom_up", v.war_second_attack_bottom_up);
    read_opt(j, "war_auto_start", v.war_auto_start);
    read_opt(j, "war_donate_enabled", v.war_donate_enabled);
    read_opt(j, "war_donate_troops", v.war_donate_troops);
    normalize_unit_map(v.war_donate_troops);
}

void to_json(nlohmann::json& j, const DonateSettings& v) {
    j = nlohmann::json{
        {"daily_donate_enabled", v.daily_donate_enabled},
        {"mode_switch_enabled", v.mode_switch_enabled},
        {"switch_trigger", v.switch_trigger},
        {"schedule_donate_start", v.schedule_donate_start},
        {"schedule_donate_end", v.schedule_donate_end},
        {"resource_enter_donate_pct", v.resource_enter_donate_pct},
        {"resource_exit_donate_pct", v.resource_exit_donate_pct},
        {"donate_keep_upgrade_buildings", v.donate_keep_upgrade_buildings},
        {"donate_keep_upgrade_lab", v.donate_keep_upgrade_lab},
        {"donate_keep_war_donate", v.donate_keep_war_donate},
        {"donate_troops_whitelist", v.donate_troops_whitelist},
        {"donate_spells_whitelist", v.donate_spells_whitelist},
    };
}

void from_json(const nlohmann::json& j, DonateSettings& v) {
    read_opt(j, "daily_donate_enabled", v.daily_donate_enabled);
    read_opt(j, "mode_switch_enabled", v.mode_switch_enabled);
    read_opt(j, "switch_trigger", v.switch_trigger);
    read_opt(j, "schedule_donate_start", v.schedule_donate_start);
    read_opt(j, "schedule_donate_end", v.schedule_donate_end);
    read_opt(j, "resource_enter_donate_pct", v.resource_enter_donate_pct);
    read_opt(j, "resource_exit_donate_pct", v.resource_exit_donate_pct);
    read_opt(j, "donate_keep_upgrade_buildings", v.donate_keep_upgrade_buildings);
    read_opt(j, "donate_keep_upgrade_lab", v.donate_keep_upgrade_lab);
    read_opt(j, "donate_keep_war_donate", v.donate_keep_war_donate);
    read_opt(j, "donate_troops_whitelist", v.donate_troops_whitelist);
    read_opt(j, "donate_spells_whitelist", v.donate_spells_whitelist);
    normalize_unit_list(v.donate_troops_whitelist);
    normalize_unit_list(v.donate_spells_whitelist);
}

void to_json(nlohmann::json& j, const UpgradeSettings& v) {
    j = nlohmann::json{
        {"upgrade_buildings_enabled", v.upgrade_buildings_enabled},
        {"building_priority_list", v.building_priority_list},
        {"whitelist_heroes", v.whitelist_heroes},
        {"whitelist_resource_military", v.whitelist_resource_military},
        {"whitelist_defense_gearup", v.whitelist_defense_gearup},
        {"whitelist_traps_collectors", v.whitelist_traps_collectors},
        {"building_supercharge", v.building_supercharge},
        {"use_builder_potion", v.use_builder_potion},
        {"lab_enabled", v.lab_enabled},
        {"lab_priority_list", v.lab_priority_list},
        {"lab_whitelist_troops", v.lab_whitelist_troops},
        {"lab_whitelist_spells", v.lab_whitelist_spells},
        {"lab_whitelist_siege", v.lab_whitelist_siege},
        {"lab_whitelist_raid_squad", v.lab_whitelist_raid_squad},
        {"lab_assistant", v.lab_assistant},
        {"use_research_potion", v.use_research_potion},
        {"pet_enabled", v.pet_enabled},
        {"pet_whitelist", v.pet_whitelist},
        {"use_pet_potion", v.use_pet_potion},
        {"wall_enabled", v.wall_enabled},
        {"wall_reserve_one_builder", v.wall_reserve_one_builder},
        {"wall_resource_threshold_pct", v.wall_resource_threshold_pct},
    };
}

void from_json(const nlohmann::json& j, UpgradeSettings& v) {
    read_opt(j, "upgrade_buildings_enabled", v.upgrade_buildings_enabled);
    read_opt(j, "building_priority_list", v.building_priority_list);
    read_opt(j, "whitelist_heroes", v.whitelist_heroes);
    read_opt(j, "whitelist_resource_military", v.whitelist_resource_military);
    read_opt(j, "whitelist_defense_gearup", v.whitelist_defense_gearup);
    read_opt(j, "whitelist_traps_collectors", v.whitelist_traps_collectors);
    read_opt(j, "building_supercharge", v.building_supercharge);
    read_opt(j, "use_builder_potion", v.use_builder_potion);
    read_opt(j, "lab_enabled", v.lab_enabled);
    read_opt(j, "lab_priority_list", v.lab_priority_list);
    read_opt(j, "lab_whitelist_troops", v.lab_whitelist_troops);
    read_opt(j, "lab_whitelist_spells", v.lab_whitelist_spells);
    read_opt(j, "lab_whitelist_siege", v.lab_whitelist_siege);
    read_opt(j, "lab_whitelist_raid_squad", v.lab_whitelist_raid_squad);
    read_opt(j, "lab_assistant", v.lab_assistant);
    read_opt(j, "use_research_potion", v.use_research_potion);
    read_opt(j, "pet_enabled", v.pet_enabled);
    read_opt(j, "pet_whitelist", v.pet_whitelist);
    read_opt(j, "use_pet_potion", v.use_pet_potion);
    read_opt(j, "wall_enabled", v.wall_enabled);
    read_opt(j, "wall_reserve_one_builder", v.wall_reserve_one_builder);
    read_opt(j, "wall_resource_threshold_pct", v.wall_resource_threshold_pct);

    std::vector<std::string> normalized;
    normalized.reserve(v.pet_whitelist.size());
    for (std::string item : v.pet_whitelist) {
        if (item == "啊啾") item = "阿啾";
        else if (item == "水母") item = "愤怒水母";
        else if (item == "渡鸦") item = "贪婪渡鸦";
        if (!item.empty() &&
            std::find(normalized.begin(), normalized.end(), item) == normalized.end()) {
            normalized.push_back(std::move(item));
        }
    }
    v.pet_whitelist = std::move(normalized);
}

void to_json(nlohmann::json& j, const DailySettings& v) {
    j = nlohmann::json{
        {"collect_resources", v.collect_resources},
        {"collect_treasury", v.collect_treasury},
        {"alchemist_auto_convert", v.alchemist_auto_convert},
        {"capital_auto_raid", v.capital_auto_raid},
        {"capital_claim_forge_donate", v.capital_claim_forge_donate},
        {"claim_weekly_free", v.claim_weekly_free},
        {"claim_season_pass", v.claim_season_pass},
        {"claim_delegation", v.claim_delegation},
        {"clan_contribution", v.clan_contribution},
        {"clan_games_enabled", v.clan_games_enabled},
        {"clan_games_target_points", v.clan_games_target_points},
        {"clan_games_claim_rewards", v.clan_games_claim_rewards},
    };
}

void from_json(const nlohmann::json& j, DailySettings& v) {
    read_opt(j, "collect_resources", v.collect_resources);
    read_opt(j, "collect_treasury", v.collect_treasury);
    read_opt(j, "alchemist_auto_convert", v.alchemist_auto_convert);
    read_opt(j, "capital_auto_raid", v.capital_auto_raid);
    read_opt(j, "capital_claim_forge_donate", v.capital_claim_forge_donate);
    read_opt(j, "claim_weekly_free", v.claim_weekly_free);
    read_opt(j, "claim_season_pass", v.claim_season_pass);
    read_opt(j, "claim_delegation", v.claim_delegation);
    read_opt(j, "clan_contribution", v.clan_contribution);
    read_opt(j, "clan_games_enabled", v.clan_games_enabled);
    read_opt(j, "clan_games_target_points", v.clan_games_target_points);
    read_opt(j, "clan_games_claim_rewards", v.clan_games_claim_rewards);
}

void to_json(nlohmann::json& j, const VmProfile& v) {
    j = nlohmann::json{
        {"vm_id", v.vm_id},
        {"name", v.name},
        {"auto_start_bot", v.auto_start_bot},
        {"guard", v.guard},
        {"army", v.army},
        {"battle", v.battle},
        {"ranked_war", v.ranked_war},
        {"donate", v.donate},
        {"upgrade", v.upgrade},
        {"daily", v.daily},
    };
}

void from_json(const nlohmann::json& j, VmProfile& v) {
    read_opt(j, "vm_id", v.vm_id);
    read_opt(j, "name", v.name);
    read_opt(j, "auto_start_bot", v.auto_start_bot);
    read_opt(j, "guard", v.guard);
    read_opt(j, "army", v.army);
    read_opt(j, "battle", v.battle);
    read_opt(j, "ranked_war", v.ranked_war);
    read_opt(j, "donate", v.donate);
    read_opt(j, "upgrade", v.upgrade);
    read_opt(j, "daily", v.daily);
}

ConfigManager::ConfigManager(std::string data_dir)
    : data_dir_(std::move(data_dir)) {
    app_settings_.data_dir = data_dir_;
    profiles_.reserve(kVmCount);
    for (int i = 0; i < kVmCount; ++i) {
        profiles_.push_back(VmProfile::make_default(i));
    }
}

std::string ConfigManager::app_settings_path() const {
    return (fs::path(data_dir_) / "settings.json").string();
}

std::string ConfigManager::profile_path(int vm_id) const {
    return (fs::path(data_dir_) / "profiles" / ("vm_" + std::to_string(vm_id) + ".json")).string();
}

std::string ConfigManager::backups_dir() const {
    return (fs::path(data_dir_) / "profiles" / "backups").string();
}

bool ConfigManager::ensure_directories() const {
    std::error_code ec;
    fs::create_directories(fs::path(data_dir_) / "profiles" / "backups", ec);
    fs::create_directories(fs::path(data_dir_) / "stats", ec);
    fs::create_directories(fs::path(data_dir_) / "logs" / "screenshots", ec);
    return !ec;
}

bool ConfigManager::load_all() {
    std::lock_guard<std::mutex> lock(mutex_);
    ensure_directories();

    // Load global app settings if present, else write defaults
    const auto settings_file = app_settings_path();
    if (fs::exists(settings_file)) {
        try {
            std::ifstream ifs(settings_file, std::ios::binary);
            nlohmann::json j;
            ifs >> j;
            AppSettings loaded;
            loaded.data_dir = data_dir_;
            from_json(j, loaded);
            app_settings_ = loaded;
        } catch (...) {
            // Keep default app_settings_
        }
    } else {
        std::ofstream ofs(settings_file, std::ios::binary | std::ios::trunc);
        if (ofs) {
            ofs << nlohmann::json(app_settings_).dump(2) << "\n";
        }
    }

    bool all_ok = true;
    for (int i = 0; i < kVmCount; ++i) {
        const auto path = profile_path(i);
        if (fs::exists(path)) {
            try {
                std::ifstream ifs(path, std::ios::binary);
                nlohmann::json j;
                ifs >> j;
                VmProfile p = VmProfile::make_default(i);
                from_json(j, p);
                p.vm_id = i;
                profiles_[i] = std::move(p);
            } catch (...) {
                all_ok = false;
            }
        } else {
            profiles_[i] = VmProfile::make_default(i);
            std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
            if (ofs) {
                ofs << nlohmann::json(profiles_[i]).dump(2) << "\n";
            }
        }
    }
    return all_ok;
}

AppSettings ConfigManager::app_settings() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return app_settings_;
}

bool ConfigManager::save_app_settings(const AppSettings& settings) {
    std::lock_guard<std::mutex> lock(mutex_);
    ensure_directories();
    app_settings_ = settings;
    std::ofstream ofs(app_settings_path(), std::ios::binary | std::ios::trunc);
    if (!ofs) {
        return false;
    }
    ofs << nlohmann::json(app_settings_).dump(2) << "\n";
    return ofs.good();
}

VmProfile ConfigManager::get_profile(int vm_id) const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (vm_id < 0 || vm_id >= kVmCount) {
        return VmProfile::make_default(vm_id);
    }
    return profiles_[vm_id];
}

bool ConfigManager::load_profile(int vm_id) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (vm_id < 0 || vm_id >= kVmCount) {
        return false;
    }
    const auto path = profile_path(vm_id);
    if (!fs::exists(path)) {
        profiles_[vm_id] = VmProfile::make_default(vm_id);
        return false;
    }
    try {
        std::ifstream ifs(path, std::ios::binary);
        nlohmann::json j;
        ifs >> j;
        VmProfile p = VmProfile::make_default(vm_id);
        from_json(j, p);
        p.vm_id = vm_id;
        profiles_[vm_id] = std::move(p);
        return true;
    } catch (...) {
        return false;
    }
}

void ConfigManager::create_backup_unlocked(int vm_id) const {
    const auto current_path = profile_path(vm_id);
    if (!fs::exists(current_path)) {
        return;
    }
    std::error_code ec;
    const std::string stamp = format_timestamp_compact();
    std::string backup_name = "vm_" + std::to_string(vm_id) + "_" + stamp + ".json";
    fs::path dst = fs::path(backups_dir()) / backup_name;
    int suffix = 1;
    while (fs::exists(dst, ec)) {
        backup_name = "vm_" + std::to_string(vm_id) + "_" + stamp + "_" + std::to_string(suffix++) + ".json";
        dst = fs::path(backups_dir()) / backup_name;
    }
    fs::copy_file(current_path, dst, fs::copy_options::overwrite_existing, ec);

    // Keep at most 30 backups per VM
    const std::string prefix = "vm_" + std::to_string(vm_id) + "_";
    std::vector<fs::directory_entry> entries;
    for (const auto& entry : fs::directory_iterator(backups_dir(), ec)) {
        if (!entry.is_regular_file()) continue;
        const auto fname = entry.path().filename().string();
        if (fname.starts_with(prefix) && fname.ends_with(".json")) {
            entries.push_back(entry);
        }
    }
    if (entries.size() > 30) {
        std::sort(entries.begin(), entries.end(), [](const auto& a, const auto& b) {
            return a.path().filename().string() > b.path().filename().string();
        });
        for (size_t i = 30; i < entries.size(); ++i) {
            fs::remove(entries[i].path(), ec);
        }
    }
}

bool ConfigManager::save_profile(int vm_id, const VmProfile& profile, bool create_backup) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (vm_id < 0 || vm_id >= kVmCount) {
        return false;
    }
    ensure_directories();
    if (create_backup) {
        create_backup_unlocked(vm_id);
    }

    VmProfile clean = profile;
    clean.vm_id = vm_id;
    if (clean.name.empty()) {
        clean.name = VmProfile::make_default(vm_id).name;
    }

    const auto path = profile_path(vm_id);
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        return false;
    }
    ofs << nlohmann::json(clean).dump(2) << "\n";
    if (!ofs.good()) {
        return false;
    }
    profiles_[vm_id] = std::move(clean);
    return true;
}

bool ConfigManager::copy_profile(int dst_vm_id, int src_vm_id) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (dst_vm_id < 0 || dst_vm_id >= kVmCount ||
        src_vm_id < 0 || src_vm_id >= kVmCount ||
        dst_vm_id == src_vm_id) {
        return false;
    }
    ensure_directories();
    create_backup_unlocked(dst_vm_id);

    VmProfile copied = profiles_[src_vm_id];
    copied.vm_id = dst_vm_id;
    copied.name = profiles_[dst_vm_id].name;

    std::ofstream ofs(profile_path(dst_vm_id), std::ios::binary | std::ios::trunc);
    if (!ofs) {
        return false;
    }
    ofs << nlohmann::json(copied).dump(2) << "\n";
    if (!ofs.good()) {
        return false;
    }
    profiles_[dst_vm_id] = std::move(copied);
    return true;
}

std::vector<ConfigManager::BackupInfo> ConfigManager::list_backups(int vm_id) const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<BackupInfo> out;
    if (vm_id < 0 || vm_id >= kVmCount) {
        return out;
    }
    const std::string prefix = "vm_" + std::to_string(vm_id) + "_";
    std::error_code ec;
    if (!fs::exists(backups_dir(), ec)) {
        return out;
    }
    for (const auto& entry : fs::directory_iterator(backups_dir(), ec)) {
        if (!entry.is_regular_file()) continue;
        const auto fname = entry.path().filename().string();
        if (fname.starts_with(prefix) && fname.ends_with(".json")) {
            BackupInfo info;
            info.filename = fname;
            info.size_bytes = entry.file_size(ec);
            auto ft = entry.last_write_time(ec);
            info.created_at = ec ? "" : format_file_time(ft);
            out.push_back(std::move(info));
        }
    }
    std::sort(out.begin(), out.end(), [](const BackupInfo& a, const BackupInfo& b) {
        return a.filename > b.filename;
    });
    return out;
}

bool ConfigManager::restore_backup(int vm_id, const std::string& filename) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (vm_id < 0 || vm_id >= kVmCount || !is_safe_backup_filename(filename)) {
        return false;
    }
    const std::string prefix = "vm_" + std::to_string(vm_id) + "_";
    if (!filename.starts_with(prefix)) {
        return false;
    }
    const fs::path backup_path = fs::path(backups_dir()) / filename;
    if (!fs::exists(backup_path)) {
        return false;
    }
    try {
        std::ifstream ifs(backup_path, std::ios::binary);
        nlohmann::json j;
        ifs >> j;
        VmProfile p = VmProfile::make_default(vm_id);
        from_json(j, p);
        p.vm_id = vm_id;

        create_backup_unlocked(vm_id);
        std::ofstream ofs(profile_path(vm_id), std::ios::binary | std::ios::trunc);
        if (!ofs) {
            return false;
        }
        ofs << nlohmann::json(p).dump(2) << "\n";
        if (!ofs.good()) {
            return false;
        }
        profiles_[vm_id] = std::move(p);
        return true;
    } catch (...) {
        return false;
    }
}

std::string ConfigManager::profile_summary(int vm_id) const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (vm_id < 0 || vm_id >= kVmCount) {
        return "";
    }
    const auto& p = profiles_[vm_id];
    std::string summary = p.army.use_player_army ? "使用玩家当前配兵" : p.army.preset_label;
    if (p.donate.mode_switch_enabled) {
        summary += " · 捐兵互切";
    }
    if (p.ranked_war.war_auto_start) {
        summary += " · 自动开战";
    }
    if (p.ranked_war.war_donate_enabled) {
        summary += " · 部落战捐兵";
    }
    if (p.upgrade.wall_enabled) {
        summary += " · 刷墙";
    }
    return summary;
}

} // namespace coca
