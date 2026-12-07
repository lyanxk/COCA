#pragma once

#include <set>
#include <string>
#include <vector>

#include <opencv2/core.hpp>

#include "core/task_context.hpp"

namespace coca {

namespace GuardTask {

enum class ScreenState {
    Unknown,
    HomeVillage,
    Loading,
    Disconnected,
    KickedByOtherDevice,
    Maintenance,
    CrashOrBlack,
    PopupOverlay,
    BattleScreen,
    ClanChat
};

ScreenState detect_screen(TaskContext& ctx, const cv::Mat& frame);
bool close_popups(TaskContext& ctx, const cv::Mat& frame);
bool ensure_home(TaskContext& ctx, int max_attempts = 8);
bool check_and_recover(TaskContext& ctx);
bool stop_game_app(TaskContext& ctx, const std::string& reason);
bool launch_game_app(TaskContext& ctx, const std::string& reason);
bool read_home_resources(TaskContext& ctx, ResourceSnapshot& out_res);
void estimate_resource_bar_pcts(const cv::Mat& frame,
                                int& out_gold_pct,
                                int& out_elixir_pct,
                                int& out_dark_pct,
                                bool include_dark = true);
bool read_account_identity(TaskContext& ctx, const cv::Mat& frame, std::string& out_name, int& out_xp);
std::optional<std::pair<int, int>> find_top_right_red_close_x(const cv::Mat& frame);
bool is_tencent_payment_sheet(const cv::Mat& frame);
bool is_tencent_event_center(const cv::Mat& frame, const std::string& ocr_full_text = "");
std::optional<std::pair<int, int>> find_top_left_gold_back_arrow(const cv::Mat& frame);
bool is_season_piggy_bank_scene(const cv::Mat& frame);
bool is_normal_chest_scene(const cv::Mat& frame);

} // namespace GuardTask

namespace CollectTask {

void run_daily_cycle(TaskContext& ctx);
bool collect_village_resources(TaskContext& ctx);
bool collect_treasury(TaskContext& ctx);
bool run_alchemist_convert(TaskContext& ctx);
bool run_capital_tasks(TaskContext& ctx);
bool claim_periodic_rewards(TaskContext& ctx);
bool run_clan_games(TaskContext& ctx);
std::vector<cv::Point> detect_collector_points(const cv::Mat& frame, int max_points = 12);

} // namespace CollectTask

namespace ArmyTask {

bool ensure_army_ready(TaskContext& ctx, bool is_first_run = false);
bool clear_existing_army(TaskContext& ctx);
bool train_configured_army(TaskContext& ctx);
bool claim_event_troops(TaskContext& ctx);
bool is_army_full(TaskContext& ctx);
bool is_capacity_full_for_army(int cur, int max_cap, const ArmySettings& army);
bool is_army_window_open_frame(TaskContext& ctx, const cv::Mat& frame);
std::optional<std::pair<int, int>> find_trash_confirm_button_frame(TaskContext& ctx, const cv::Mat& frame);
std::optional<std::pair<int, int>> parse_army_capacity_frame(TaskContext& ctx, const cv::Mat& frame);
std::optional<std::pair<int, int>> parse_spell_capacity_frame(TaskContext& ctx, const cv::Mat& frame);

} // namespace ArmyTask

namespace BattleTask {

enum class BattleOutcome {
    Skipped,
    Victory,
    Defeat,
    CloudTimeout,
    StorageFull,
    Aborted
};

struct EnemyLootInfo {
    int64_t gold = -1;
    int64_t elixir = -1;
    int64_t dark = -1;
    bool valid = false;
};

BattleOutcome run_farming_round(TaskContext& ctx);
bool run_farming_loop(TaskContext& ctx);
bool run_ranked_battles(TaskContext& ctx);
bool is_ranked_available_frame(TaskContext& ctx, const cv::Mat& frame);
bool run_clan_war_tasks(TaskContext& ctx);
EnemyLootInfo parse_enemy_loot_frame(TaskContext& ctx, const cv::Mat& frame);
int count_deploy_slots_frame(TaskContext& ctx, const cv::Mat& frame);
std::pair<int, int> count_deploy_roles_frame(TaskContext& ctx, const cv::Mat& frame);

} // namespace BattleTask

namespace DonateTask {

int run_daily_donations(TaskContext& ctx, int watch_seconds = 0);
int run_war_donations(TaskContext& ctx);
int war_donate_interval_seconds(bool is_cwl);

// Checks whether the left-side chat drawer (any tab: Public/Clan/Friends) is currently open.
bool is_any_chat_drawer_open(const cv::Mat& frame);

// Locates the orange "<" collapse handle on the chat drawer's right-edge tab strip (any tab, including
// the wider "聊天群组" drawer). Returns its center in frame pixels.
std::optional<std::pair<int, int>> find_chat_drawer_handle(const cv::Mat& frame);

// Horizontal shift (1280x720 ref px) of the drawer tab strip vs. the clan-chat layout (handle x=522).
int chat_drawer_x_offset(const cv::Mat& frame);

// Template-first ("clan_chat_open") lookup of the drawer collapse handle, color detector as fallback.
std::optional<std::pair<int, int>> locate_chat_drawer_handle(TaskContext& ctx, const cv::Mat& frame);

// Template-first ("chat_tab_clan") lookup of the clan channel tab icon on the drawer's tab strip.
std::optional<std::pair<int, int>> locate_clan_chat_tab(TaskContext& ctx, const cv::Mat& frame);

// Counts configured war-donation units already in the selected war base's castle (bottom info bar cards,
// "x4" labels). Keys are canonical unit names (aliases such as 猎手/英雄猎手 merged).
std::map<std::string, int> read_war_castle_counts(TaskContext& ctx,
                                                  const cv::Mat& frame,
                                                  const std::map<std::string, int>& war_troops);

// Checks whether the chat drawer is open AND specifically on the Clan Chat tab (not Public channel).
bool is_clan_chat_tab_active(TaskContext& ctx, const cv::Mat& frame);

// Detects the currently selected CWL day tab (1..7) at the bottom bar, or 0 if not visible.
int detect_cwl_active_day(const cv::Mat& frame);

// Checks whether a donation slot in the centered war resource-donation modal is active and non-gem.
bool is_war_donate_slot_usable(const cv::Mat& frame, int cx, int cy);

// True when the selected war base's bottom-bar "增援" button is grey (castle full / not donatable).
bool is_war_donate_button_grey(const cv::Mat& frame);

// Checks whether a donation card slot in an open 1280x720-scaled popup is active/usable (vs greyed-out).
bool is_donate_slot_usable(const cv::Mat& frame, int cx, int cy);

// Visually detects an open donation request popup in <1ms using modal border & left-chat dimness.
bool is_donate_popup_visually_open(const cv::Mat& frame);

// Scans a popup grid row at 1280x720 reference Y and returns usable non-gem slot centers (screen X).
std::vector<int> find_usable_slots_in_row(const cv::Mat& frame, int row_ref_y);

// Filters OCR lines in Clan Chat to find only real green [增援] buttons (never chat message text).
std::vector<std::pair<int, int>> find_chat_donate_buttons(const cv::Mat& frame, const OcrResult& chat_ocr);

// Evaluates Normal <-> DonateOnly mode transitions with schedule + resource hysteresis.
BotMode evaluate_mode(const VmProfile& profile,
                      const DonateModeState& prev_state,
                      const ResourceSnapshot& res,
                      DonateModeState& out_state);

} // namespace DonateTask

namespace UpgradeTask {

struct BuilderRowInfo {
    std::string name;
    std::string raw_text;
    int center_x = 0;
    int center_y = 0;
    int level = 0;
    int page = 0;
    bool affordable = true;
    bool is_supercharge = false;
    bool is_wall = false;
};

struct StrictUpgradeDecision {
    enum class Action {
        None,
        Upgrade,
        WaitForResources
    };
    Action action = Action::None;
    BuilderRowInfo target_row;
    int target_priority_index = -1;
    std::string target_queue_name;
};

void run_upgrade_cycle(TaskContext& ctx,
                       bool allow_buildings,
                       bool allow_lab,
                       bool allow_pets,
                       bool allow_walls);
bool upgrade_buildings(TaskContext& ctx);
bool upgrade_lab(TaskContext& ctx);
bool upgrade_pets(TaskContext& ctx);
bool upgrade_walls(TaskContext& ctx);
bool is_pet_house_upgrading_frame(TaskContext& ctx,
                                  const cv::Mat& frame,
                                  std::set<std::string>* out_active_names = nullptr);
bool is_lab_upgrading_frame(TaskContext& ctx,
                            const cv::Mat& frame,
                            std::set<std::string>* out_active_names = nullptr);
std::vector<BuilderRowInfo> scan_pet_drawer_rows(TaskContext& ctx,
                                                 const cv::Mat& frame,
                                                 const RectI& cards_roi);
std::vector<BuilderRowInfo> parse_builder_drawer_rows(const cv::Mat& frame, const OcrResult& drawer_ocr);
std::set<std::string> parse_active_drawer_names(const cv::Mat& frame, const OcrResult& drawer_ocr);
StrictUpgradeDecision select_strict_upgrade_target(
    const std::vector<std::string>& priority_list,
    const std::vector<BuilderRowInfo>& scanned_rows,
    const std::set<std::string>& active_upgrading_names,
    const std::set<std::string>& cached_maxed_names,
    const std::set<std::string>& attempted_names,
    bool allow_supercharge);
bool matches_upgrade_name(const std::string& ocr_text, const std::string& pattern);
void reset_vm_upgrade_throttle(int vm_id);

} // namespace UpgradeTask

} // namespace coca
