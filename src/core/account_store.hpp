#pragma once

#include <cstdint>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <json.hpp>

namespace coca {

struct UnitProgress {
    int level = 0;
    bool maxed = false;
    int64_t updated_epoch = 0;
    std::string updated_at;
};

struct AccountRecord {
    std::string account_key;
    std::string display_name;
    int xp_level = 0;
    int last_vm_id = -1;
    std::string last_seen;
    std::string last_building_scan;
    std::string last_lab_scan;
    std::string last_pet_scan;
    std::map<std::string, UnitProgress> buildings;
    std::map<std::string, UnitProgress> lab;
    std::map<std::string, UnitProgress> pets;
};

// Thread-safe persistent store of per-account building, lab, and pet levels & maxed flags.
class AccountStore {
public:
    explicit AccountStore(std::string data_dir = "data");

    void set_data_dir(std::string data_dir);
    bool load();
    bool save() const;

    // Normalizes drawer OCR names (strips " x 2", "x2", "×2", " Lv15" suffixes and trims).
    static std::string normalize_unit_name(const std::string& raw);

    // Binds a VM to the recognized player account name (creates/updates record). Returns account_key.
    std::string bind_vm_account(int vm_id, const std::string& display_name, int xp_level);
    std::string get_vm_account_key(int vm_id) const;
    std::optional<AccountRecord> get_vm_account(int vm_id) const;

    std::optional<AccountRecord> get_account(const std::string& account_key) const;
    std::vector<AccountRecord> list_accounts() const;

    // Records observed upgradable items & active upgrading items; if reached_bottom is true,
    // queued_targets absent from both seen_upgradable and active_upgrading are marked maxed.
    void record_scan_result(const std::string& account_key,
                            const std::string& category,
                            const std::vector<std::pair<std::string, int>>& seen_upgradable,
                            const std::set<std::string>& active_upgrading,
                            const std::vector<std::string>& queued_targets,
                            bool reached_bottom);

    // Returns normalized/queued target names still within fresh maxed TTL (default 24h).
    std::set<std::string> get_fresh_maxed_set(const std::string& account_key,
                                              const std::string& category,
                                              int ttl_hours = 24) const;

    // True only if targets is non-empty and EVERY target is freshly marked maxed for this account.
    bool are_all_targets_maxed(const std::string& account_key,
                               const std::string& category,
                               const std::vector<std::string>& targets,
                               int ttl_hours = 24) const;

    // Clears maxed flags ("buildings" | "lab" | "pets" | "all").
    bool invalidate_maxed(const std::string& account_key, const std::string& category = "all");

    nlohmann::json to_json_all() const;
    nlohmann::json vm_bindings_json() const;

private:
    std::string store_path() const;
    bool save_unlocked() const;
    static std::map<std::string, UnitProgress>* map_for_category(AccountRecord& rec, const std::string& cat);
    static const std::map<std::string, UnitProgress>* map_for_category_const(const AccountRecord& rec,
                                                                             const std::string& cat);

    mutable std::mutex mutex_;
    std::string data_dir_;
    std::map<std::string, AccountRecord> accounts_;
    std::map<int, std::string> vm_bindings_;
};

} // namespace coca
