#include "core/account_store.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace fs = std::filesystem;

namespace coca {

namespace {

int64_t now_epoch_sec() {
    return std::chrono::duration_cast<std::chrono::seconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

std::string now_str() {
    auto now = std::chrono::system_clock::now();
    auto tt = std::chrono::system_clock::to_time_t(now);
    std::tm tm_buf{};
    localtime_s(&tm_buf, &tt);
    std::ostringstream oss;
    oss << std::put_time(&tm_buf, "%Y-%m-%d %H:%M:%S");
    return oss.str();
}

std::string trim_spaces(std::string s) {
    auto is_ws = [](unsigned char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    while (!s.empty() && is_ws(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
    while (!s.empty() && is_ws(static_cast<unsigned char>(s.back()))) s.pop_back();
    return s;
}

bool names_match(const std::string& a, const std::string& b) {
    if (a.empty() || b.empty()) return false;
    return a.find(b) != std::string::npos || b.find(a) != std::string::npos;
}

nlohmann::json progress_to_json(const UnitProgress& p) {
    return nlohmann::json{
        {"level", p.level},
        {"maxed", p.maxed},
        {"updated_epoch", p.updated_epoch},
        {"updated_at", p.updated_at},
    };
}

UnitProgress progress_from_json(const nlohmann::json& j) {
    UnitProgress p;
    if (!j.is_object()) return p;
    p.level = j.value("level", 0);
    p.maxed = j.value("maxed", false);
    p.updated_epoch = j.value("updated_epoch", int64_t{0});
    p.updated_at = j.value("updated_at", std::string{});
    return p;
}

nlohmann::json map_to_json(const std::map<std::string, UnitProgress>& m) {
    nlohmann::json obj = nlohmann::json::object();
    for (const auto& [k, v] : m) {
        obj[k] = progress_to_json(v);
    }
    return obj;
}

void map_from_json(const nlohmann::json& j, std::map<std::string, UnitProgress>& out) {
    out.clear();
    if (!j.is_object()) return;
    for (const auto& [k, v] : j.items()) {
        out[k] = progress_from_json(v);
    }
}

} // namespace

AccountStore::AccountStore(std::string data_dir) : data_dir_(std::move(data_dir)) {}

void AccountStore::set_data_dir(std::string data_dir) {
    std::lock_guard<std::mutex> lock(mutex_);
    data_dir_ = std::move(data_dir);
}

std::string AccountStore::store_path() const {
    return (fs::path(data_dir_) / "accounts.json").string();
}

std::string AccountStore::normalize_unit_name(const std::string& raw) {
    std::string s = trim_spaces(raw);
    if (s.empty()) return s;

    // Strip trailing multiplier suffixes like " x 2", "x2", "×2", "× 3"
    auto strip_suffix_marker = [&](const std::string& marker) {
        const size_t pos = s.rfind(marker);
        if (pos == std::string::npos || pos == 0) return;
        std::string tail = trim_spaces(s.substr(pos + marker.size()));
        if (!tail.empty() && std::all_of(tail.begin(), tail.end(),
                                         [](unsigned char c) { return std::isdigit(c) != 0; })) {
            s = trim_spaces(s.substr(0, pos));
        }
    };
    strip_suffix_marker("×");
    strip_suffix_marker(" x ");
    strip_suffix_marker(" X ");

    // Also handle "名称x2" without space (only when 'x' is directly followed by digits at end)
    for (size_t i = s.size(); i > 1; --i) {
        if (!std::isdigit(static_cast<unsigned char>(s[i - 1]))) {
            if ((s[i - 1] == 'x' || s[i - 1] == 'X') && i < s.size()) {
                s = trim_spaces(s.substr(0, i - 1));
            }
            break;
        }
    }

    // Strip trailing " Lv15" / " Lv.15"
    for (const char* lv_tok : {" Lv.", " lv.", " Lv", " lv", "Lv.", "Lv"}) {
        const size_t pos = s.rfind(lv_tok);
        if (pos != std::string::npos && pos > 0) {
            std::string tail = trim_spaces(s.substr(pos + std::strlen(lv_tok)));
            if (!tail.empty() && std::all_of(tail.begin(), tail.end(),
                                             [](unsigned char c) { return std::isdigit(c) != 0; })) {
                s = trim_spaces(s.substr(0, pos));
                break;
            }
        }
    }

    s = trim_spaces(s);
    if (s == "情怒水母" || s == "水母") return "愤怒水母";
    if (s == "闪泉" || s == "闪鸟") return "闪枭";
    if (s == "大耗" || s == "大毛") return "大牦";
    if (s == "菜希" || s == "来希") return "莱希";
    if (s == "啊啾") return "阿啾";
    if (s == "渡鸦" || s == "贪梦渡鸦") return "贪婪渡鸦";
    if (s == "猛晰") return "猛蜥";
    if (s == "野瘤人之王") return "野蛮人之王";
    if (s == "写箭女皇") return "弓箭女皇";
    if (s == "十字连号") return "十字连弩";
    if (s == "诈弹塔") return "炸弹塔";
    if (s == "隐形弹寞") return "隐形弹簧";
    if (s == "骷陷阱") return "骷髅陷阱";
    return s;
}

bool AccountStore::load() {
    std::lock_guard<std::mutex> lock(mutex_);
    accounts_.clear();
    vm_bindings_.clear();

    const fs::path p = store_path();
    std::error_code ec;
    if (!fs::exists(p, ec)) {
        return true;
    }

    try {
        std::ifstream ifs(p, std::ios::binary);
        if (!ifs) return false;
        nlohmann::json j;
        ifs >> j;
        if (!j.is_object()) return false;

        if (j.contains("vm_bindings") && j["vm_bindings"].is_object()) {
            for (const auto& [k, v] : j["vm_bindings"].items()) {
                if (v.is_string()) {
                    try {
                        vm_bindings_[std::stoi(k)] = v.get<std::string>();
                    } catch (...) {
                    }
                }
            }
        }

        if (j.contains("accounts") && j["accounts"].is_object()) {
            for (const auto& [k, v] : j["accounts"].items()) {
                if (!v.is_object()) continue;
                AccountRecord rec;
                rec.account_key = v.value("account_key", k);
                rec.display_name = v.value("display_name", k);
                rec.xp_level = v.value("xp_level", 0);
                rec.last_vm_id = v.value("last_vm_id", -1);
                rec.last_seen = v.value("last_seen", std::string{});
                rec.last_building_scan = v.value("last_building_scan", std::string{});
                rec.last_lab_scan = v.value("last_lab_scan", std::string{});
                rec.last_pet_scan = v.value("last_pet_scan", std::string{});
                if (v.contains("buildings")) map_from_json(v["buildings"], rec.buildings);
                if (v.contains("lab")) map_from_json(v["lab"], rec.lab);
                if (v.contains("pets")) map_from_json(v["pets"], rec.pets);
                accounts_[rec.account_key] = std::move(rec);
            }
        }
        return true;
    } catch (...) {
        return false;
    }
}

bool AccountStore::save_unlocked() const {
    std::error_code ec;
    fs::create_directories(fs::path(data_dir_), ec);

    nlohmann::json bindings = nlohmann::json::object();
    for (const auto& [vm_id, key] : vm_bindings_) {
        bindings[std::to_string(vm_id)] = key;
    }

    nlohmann::json accs = nlohmann::json::object();
    for (const auto& [key, rec] : accounts_) {
        accs[key] = nlohmann::json{
            {"account_key", rec.account_key},
            {"display_name", rec.display_name},
            {"xp_level", rec.xp_level},
            {"last_vm_id", rec.last_vm_id},
            {"last_seen", rec.last_seen},
            {"last_building_scan", rec.last_building_scan},
            {"last_lab_scan", rec.last_lab_scan},
            {"last_pet_scan", rec.last_pet_scan},
            {"buildings", map_to_json(rec.buildings)},
            {"lab", map_to_json(rec.lab)},
            {"pets", map_to_json(rec.pets)},
        };
    }

    nlohmann::json root{
        {"vm_bindings", std::move(bindings)},
        {"accounts", std::move(accs)},
    };

    const fs::path p = store_path();
    std::ofstream ofs(p, std::ios::binary | std::ios::trunc);
    if (!ofs) return false;
    ofs << root.dump(2) << "\n";
    return ofs.good();
}

bool AccountStore::save() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return save_unlocked();
}

std::string AccountStore::bind_vm_account(int vm_id, const std::string& display_name, int xp_level) {
    const std::string cleaned = trim_spaces(display_name);
    if (cleaned.empty()) {
        return get_vm_account_key(vm_id);
    }

    std::lock_guard<std::mutex> lock(mutex_);
    const std::string key = cleaned;
    vm_bindings_[vm_id] = key;

    auto& rec = accounts_[key];
    rec.account_key = key;
    rec.display_name = cleaned;
    if (xp_level > 0) {
        rec.xp_level = xp_level;
    }
    rec.last_vm_id = vm_id;
    rec.last_seen = now_str();
    save_unlocked();
    return key;
}

std::string AccountStore::get_vm_account_key(int vm_id) const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (auto it = vm_bindings_.find(vm_id); it != vm_bindings_.end() && !it->second.empty()) {
        return it->second;
    }
    return "vm_" + std::to_string(vm_id);
}

std::optional<AccountRecord> AccountStore::get_vm_account(int vm_id) const {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = vm_bindings_.find(vm_id);
    if (it == vm_bindings_.end()) {
        return std::nullopt;
    }
    auto ait = accounts_.find(it->second);
    if (ait == accounts_.end()) {
        return std::nullopt;
    }
    return ait->second;
}

std::optional<AccountRecord> AccountStore::get_account(const std::string& account_key) const {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = accounts_.find(account_key);
    if (it == accounts_.end()) return std::nullopt;
    return it->second;
}

std::vector<AccountRecord> AccountStore::list_accounts() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<AccountRecord> out;
    out.reserve(accounts_.size());
    for (const auto& [_, rec] : accounts_) {
        out.push_back(rec);
    }
    return out;
}

std::map<std::string, UnitProgress>* AccountStore::map_for_category(AccountRecord& rec, const std::string& cat) {
    if (cat == "buildings") return &rec.buildings;
    if (cat == "lab") return &rec.lab;
    if (cat == "pets") return &rec.pets;
    return nullptr;
}

const std::map<std::string, UnitProgress>* AccountStore::map_for_category_const(const AccountRecord& rec,
                                                                                const std::string& cat) {
    if (cat == "buildings") return &rec.buildings;
    if (cat == "lab") return &rec.lab;
    if (cat == "pets") return &rec.pets;
    return nullptr;
}

void AccountStore::record_scan_result(const std::string& account_key,
                                      const std::string& category,
                                      const std::vector<std::pair<std::string, int>>& seen_upgradable,
                                      const std::set<std::string>& active_upgrading,
                                      const std::vector<std::string>& queued_targets,
                                      bool reached_bottom) {
    if (account_key.empty()) return;
    std::lock_guard<std::mutex> lock(mutex_);

    auto& rec = accounts_[account_key];
    if (rec.account_key.empty()) rec.account_key = account_key;
    if (rec.display_name.empty()) rec.display_name = account_key;

    auto* target_map = map_for_category(rec, category);
    if (!target_map) return;

    const int64_t ts_epoch = now_epoch_sec();
    const std::string ts_str = now_str();
    if (category == "buildings") rec.last_building_scan = ts_str;
    else if (category == "lab") rec.last_lab_scan = ts_str;
    else if (category == "pets") rec.last_pet_scan = ts_str;

    std::vector<std::string> seen_norm;
    seen_norm.reserve(seen_upgradable.size());
    for (const auto& [raw_name, lvl] : seen_upgradable) {
        const std::string norm = normalize_unit_name(raw_name);
        if (norm.empty()) continue;
        seen_norm.push_back(norm);

        auto& entry = (*target_map)[norm];
        if (lvl > 0) {
            entry.level = lvl;
        }
        entry.maxed = false;
        entry.updated_epoch = ts_epoch;
        entry.updated_at = ts_str;
    }

    std::vector<std::string> active_norm;
    active_norm.reserve(active_upgrading.size());
    for (const auto& raw_act : active_upgrading) {
        const std::string norm = normalize_unit_name(raw_act);
        if (norm.empty()) continue;
        active_norm.push_back(norm);

        auto& entry = (*target_map)[norm];
        entry.maxed = false;
        entry.updated_epoch = ts_epoch;
        entry.updated_at = ts_str;
    }

    if (reached_bottom) {
        for (const auto& q_raw : queued_targets) {
            const std::string q = normalize_unit_name(q_raw);
            if (q.empty()) continue;

            bool found_upgradable = false;
            for (const auto& sn : seen_norm) {
                if (names_match(sn, q)) {
                    found_upgradable = true;
                    break;
                }
            }
            if (found_upgradable) {
                auto& entry = (*target_map)[q];
                entry.maxed = false;
                entry.updated_epoch = ts_epoch;
                entry.updated_at = ts_str;
                continue;
            }

            bool found_active = false;
            for (const auto& an : active_norm) {
                if (names_match(an, q)) {
                    found_active = true;
                    break;
                }
            }
            if (!found_active) {
                auto& entry = (*target_map)[q];
                entry.maxed = true;
                entry.updated_epoch = ts_epoch;
                entry.updated_at = ts_str;
            }
        }
    }

    save_unlocked();
}

std::set<std::string> AccountStore::get_fresh_maxed_set(const std::string& account_key,
                                                        const std::string& category,
                                                        int ttl_hours) const {
    std::set<std::string> out;
    if (account_key.empty()) return out;

    std::lock_guard<std::mutex> lock(mutex_);
    auto ait = accounts_.find(account_key);
    if (ait == accounts_.end()) return out;

    const auto* map_ptr = map_for_category_const(ait->second, category);
    if (!map_ptr) return out;

    const int64_t cutoff = (ttl_hours > 0)
                               ? (now_epoch_sec() - static_cast<int64_t>(ttl_hours) * 3600)
                               : 0;
    for (const auto& [name, prog] : *map_ptr) {
        if (prog.maxed && prog.updated_epoch >= cutoff) {
            out.insert(name);
        }
    }
    return out;
}

bool AccountStore::are_all_targets_maxed(const std::string& account_key,
                                         const std::string& category,
                                         const std::vector<std::string>& targets,
                                         int ttl_hours) const {
    if (account_key.empty() || targets.empty()) {
        return false;
    }
    const auto maxed_set = get_fresh_maxed_set(account_key, category, ttl_hours);
    if (maxed_set.empty()) {
        return false;
    }
    for (const auto& t : targets) {
        const std::string norm = normalize_unit_name(t);
        if (norm.empty()) continue;
        bool is_maxed = maxed_set.contains(norm);
        if (!is_maxed) {
            for (const auto& m : maxed_set) {
                if (names_match(m, norm)) {
                    is_maxed = true;
                    break;
                }
            }
        }
        if (!is_maxed) {
            return false;
        }
    }
    return true;
}

bool AccountStore::invalidate_maxed(const std::string& account_key, const std::string& category) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto clear_rec = [&](AccountRecord& rec) {
        auto clear_cat = [&](std::map<std::string, UnitProgress>& m) {
            for (auto& [_, p] : m) {
                p.maxed = false;
            }
        };
        if (category == "all" || category == "buildings") {
            clear_cat(rec.buildings);
            rec.last_building_scan.clear();
        }
        if (category == "all" || category == "lab") {
            clear_cat(rec.lab);
            rec.last_lab_scan.clear();
        }
        if (category == "all" || category == "pets") {
            clear_cat(rec.pets);
            rec.last_pet_scan.clear();
        }
    };

    if (account_key.empty()) {
        for (auto& [_, rec] : accounts_) {
            clear_rec(rec);
        }
        save_unlocked();
        return true;
    }

    auto it = accounts_.find(account_key);
    if (it == accounts_.end()) {
        return false;
    }
    clear_rec(it->second);
    save_unlocked();
    return true;
}

nlohmann::json AccountStore::to_json_all() const {
    std::lock_guard<std::mutex> lock(mutex_);
    nlohmann::json arr = nlohmann::json::array();
    for (const auto& [_, rec] : accounts_) {
        arr.push_back({
            {"account_key", rec.account_key},
            {"display_name", rec.display_name},
            {"xp_level", rec.xp_level},
            {"last_vm_id", rec.last_vm_id},
            {"last_seen", rec.last_seen},
            {"last_building_scan", rec.last_building_scan},
            {"last_lab_scan", rec.last_lab_scan},
            {"last_pet_scan", rec.last_pet_scan},
            {"buildings", map_to_json(rec.buildings)},
            {"lab", map_to_json(rec.lab)},
            {"pets", map_to_json(rec.pets)},
        });
    }
    return arr;
}

nlohmann::json AccountStore::vm_bindings_json() const {
    std::lock_guard<std::mutex> lock(mutex_);
    nlohmann::json obj = nlohmann::json::object();
    for (const auto& [vm_id, key] : vm_bindings_) {
        obj[std::to_string(vm_id)] = key;
    }
    return obj;
}

} // namespace coca
