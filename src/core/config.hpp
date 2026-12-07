#pragma once

#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include <json.hpp>

namespace coca {

struct AppSettings {
    std::string mumu_root = R"(E:\game\mumu\MuMuPlayer)";
    std::string adb_path = R"(E:\game\mumu\MuMuPlayer\nx_main\adb.exe)";
    std::string mumu_manager_path = R"(E:\game\mumu\MuMuPlayer\nx_main\MuMuManager.exe)";
    std::string ipc_dll_primary = R"(E:\game\mumu\MuMuPlayer\nx_main\sdk\external_renderer_ipc.dll)";
    std::string ipc_dll_fallback = R"(E:\game\mumu\MuMuPlayer\nx_device\12.0\shell\sdk\external_renderer_ipc.dll)";
    std::string package_name = "com.tencent.tmgp.supercell.clashofclans";
    std::string server_host = "127.0.0.1";
    int server_port = 18080;
    std::string models_dir = "assets/models";
    std::string templates_dir = "assets/templates";
    std::string data_dir = "data";
    std::string web_dir = "web/static";
};

struct GuardSettings {
    bool enabled = true;
    int kick_wait_minutes = 3;         // VM0=3, VM1=6, VM2=3
    int online_minutes = 180;
    int rest_minutes = 5;
    int freeze_restart_seconds = 120;
    bool popup_auto_close = true;
    bool auto_restart_on_crash = true;
};

struct ArmySettings {
    bool use_player_army = false;
    bool clear_old_army_on_first_run = true;
    bool auto_claim_event_troops = true;
    std::string preset_label = "2 龙宝 + 11 雷龙 + 雷电法术 + 攻城战车";
    std::map<std::string, int> troops;
    std::vector<std::string> super_troops;
    std::map<std::string, int> squads;
    std::map<std::string, int> spells;
    std::map<std::string, int> siege_machines;
};

struct BattleSettings {
    bool enabled = true;
    int rounds_per_loop = 2;
    bool stop_on_gold_full = true;
    bool stop_on_elixir_full = true;
    bool stop_on_dark_full = true;
    int min_gold = 150000;
    int min_elixir = 150000;
    int min_dark = 0;
    int search_interval_sec = 2;
    int max_searches_per_round = 150;
    int cloud_timeout_sec = 100;
    int cloud_pause_min = 80;
    bool dead_base_detect = true;
    bool force_attack_enabled = true;
    double force_attack_multiplier = 1.5;
    std::string deploy_strategy = "four_side_two_finger";       // "four_side_two_finger" for dead base
    std::string force_deploy_strategy = "random_one_side";    // "random_one_side" for force/war
    bool deploy_heroes = true;
    bool deploy_spells = true;
    bool zap_collectors = true;
    int early_return_remain_pct = 10;
    int stagnation_sec = 15;
    bool stop_at_100_pct = true;
};

struct RankedWarSettings {
    bool ranked_enabled = true;
    int ranked_attacks_per_round = 2;
    bool war_attack_enabled = true;
    bool war_second_attack_bottom_up = true;
    bool war_auto_start = false;       // VM1=true, others=false
    bool war_donate_enabled = false;   // VM0=true, others=false
    std::map<std::string, int> war_donate_troops{
        {"熔炉", 1},
        {"女巫", 2},
        {"英雄猎手", 2},
    };
};

struct DonateSettings {
    bool daily_donate_enabled = true;
    bool mode_switch_enabled = false;  // VM0=true, others=false
    std::string switch_trigger = "both"; // "schedule" / "resource" / "both"
    std::string schedule_donate_start = "08:00";
    std::string schedule_donate_end = "22:00";
    int resource_enter_donate_pct = 90;
    int resource_exit_donate_pct = 30;
    bool donate_keep_upgrade_buildings = true;
    bool donate_keep_upgrade_lab = true;
    bool donate_keep_war_donate = true;
    std::vector<std::string> donate_troops_whitelist;
    std::vector<std::string> donate_spells_whitelist;
};

struct UpgradeSettings {
    bool upgrade_buildings_enabled = true;
    std::vector<std::string> building_priority_list;
    std::vector<std::string> whitelist_heroes;
    std::vector<std::string> whitelist_resource_military;
    std::vector<std::string> whitelist_defense_gearup;
    std::vector<std::string> whitelist_traps_collectors;
    bool building_supercharge = true;
    bool use_builder_potion = false;   // VM1=true, VM0=false

    bool lab_enabled = true;
    std::vector<std::string> lab_priority_list;
    std::vector<std::string> lab_whitelist_troops;
    std::vector<std::string> lab_whitelist_spells;
    std::vector<std::string> lab_whitelist_siege;
    std::vector<std::string> lab_whitelist_raid_squad;
    bool lab_assistant = true;
    bool use_research_potion = false;  // VM1=true, VM0=false

    bool pet_enabled = true;
    std::vector<std::string> pet_whitelist{
        "莱希", "闪枭", "大牦", "独角", "冰牙", "地兽", "猛蜥", "凤凰", "灵狐", "愤怒水母", "阿啾", "贪婪渡鸦"
    };
    bool use_pet_potion = true;

    bool wall_enabled = false;         // VM0=true, VM1=false
    bool wall_reserve_one_builder = true;
    int wall_resource_threshold_pct = 90;
};

struct DailySettings {
    bool collect_resources = true;
    bool collect_treasury = true;
    bool alchemist_auto_convert = true;
    bool capital_auto_raid = true;
    bool capital_claim_forge_donate = true;
    bool claim_weekly_free = true;
    bool claim_season_pass = true;
    bool claim_delegation = true;
    bool clan_contribution = true;
    bool clan_games_enabled = true;
    int clan_games_target_points = 10000;
    bool clan_games_claim_rewards = true;
};

struct VmProfile {
    int vm_id = 0;
    std::string name;
    bool auto_start_bot = false;
    GuardSettings guard;
    ArmySettings army;
    BattleSettings battle;
    RankedWarSettings ranked_war;
    DonateSettings donate;
    UpgradeSettings upgrade;
    DailySettings daily;

    static VmProfile make_default(int vm_id);
};

// Tolerant nlohmann::json serialization (missing fields keep defaults, unknown fields ignored)
void to_json(nlohmann::json& j, const AppSettings& v);
void from_json(const nlohmann::json& j, AppSettings& v);

void to_json(nlohmann::json& j, const GuardSettings& v);
void from_json(const nlohmann::json& j, GuardSettings& v);

void to_json(nlohmann::json& j, const ArmySettings& v);
void from_json(const nlohmann::json& j, ArmySettings& v);

void to_json(nlohmann::json& j, const BattleSettings& v);
void from_json(const nlohmann::json& j, BattleSettings& v);

void to_json(nlohmann::json& j, const RankedWarSettings& v);
void from_json(const nlohmann::json& j, RankedWarSettings& v);

void to_json(nlohmann::json& j, const DonateSettings& v);
void from_json(const nlohmann::json& j, DonateSettings& v);

void to_json(nlohmann::json& j, const UpgradeSettings& v);
void from_json(const nlohmann::json& j, UpgradeSettings& v);

void to_json(nlohmann::json& j, const DailySettings& v);
void from_json(const nlohmann::json& j, DailySettings& v);

void to_json(nlohmann::json& j, const VmProfile& v);
void from_json(const nlohmann::json& j, VmProfile& v);

class ConfigManager {
public:
    static constexpr int kVmCount = 3;

    struct BackupInfo {
        std::string filename;
        std::string created_at;
        std::uint64_t size_bytes = 0;
    };

    explicit ConfigManager(std::string data_dir = "data");

    bool load_all();

    AppSettings app_settings() const;
    bool save_app_settings(const AppSettings& settings);

    VmProfile get_profile(int vm_id) const;
    bool load_profile(int vm_id);
    bool save_profile(int vm_id, const VmProfile& profile, bool create_backup = true);
    bool copy_profile(int dst_vm_id, int src_vm_id);

    std::vector<BackupInfo> list_backups(int vm_id) const;
    bool restore_backup(int vm_id, const std::string& filename);

    std::string profile_summary(int vm_id) const;

private:
    std::string app_settings_path() const;
    std::string profile_path(int vm_id) const;
    std::string backups_dir() const;
    bool ensure_directories() const;
    void create_backup_unlocked(int vm_id) const;

    mutable std::mutex mutex_;
    std::string data_dir_;
    AppSettings app_settings_;
    std::vector<VmProfile> profiles_;
};

} // namespace coca
