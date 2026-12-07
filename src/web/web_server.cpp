#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#include <winsock2.h>
#include <windows.h>
#include <httplib.h>

#include "web/web_server.hpp"
#include "tasks/tasks.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cctype>
#include <deque>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>
#include <thread>
#include <vector>

#include <json.hpp>

namespace fs = std::filesystem;

namespace coca {

namespace {

const std::set<std::string>& super_troop_names() {
    static const std::set<std::string> kSuperNames{
        "超级野蛮人", "超级弓箭手", "超级巨人", "隐秘哥布林", "超级炸弹人",
        "火箭气球兵", "超级法师", "超级飞龙", "地狱飞龙", "超级亡灵",
        "超级瓦基丽武神", "超级女巫", "寒冰猎犬", "超级巨石投手",
        "超级矿工", "超级野猪骑士", "超级大雪怪"
    };
    return kSuperNames;
}

bool is_safe_single_name(const std::string& name) {
    if (name.empty() || name.size() > 128) {
        return false;
    }
    if (name.find("..") != std::string::npos ||
        name.find('/') != std::string::npos ||
        name.find('\\') != std::string::npos ||
        name.find('\0') != std::string::npos) {
        return false;
    }
    return true;
}

std::string url_encode(const std::string& value) {
    std::ostringstream escaped;
    escaped.fill('0');
    escaped << std::hex << std::uppercase;
    for (unsigned char c : value) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            escaped << static_cast<char>(c);
        } else {
            escaped << '%' << std::setw(2) << static_cast<int>(c);
        }
    }
    return escaped.str();
}

void set_json_response(httplib::Response& res, int status, const nlohmann::json& j) {
    res.status = status;
    res.set_content(j.dump(), "application/json; charset=utf-8");
}

void set_error_response(httplib::Response& res, int status, const std::string& message) {
    set_json_response(res, status, nlohmann::json{{"ok", false}, {"error", message}, {"message", message}});
}

bool parse_vm_id(const std::string& s, int& out_id) {
    if (s.empty()) return false;
    try {
        size_t idx = 0;
        int val = std::stoi(s, &idx);
        if (idx != s.size() || val < 0 || val >= ConfigManager::kVmCount) {
            return false;
        }
        out_id = val;
        return true;
    } catch (...) {
        return false;
    }
}

std::string build_preset_label(const ArmySettings& army) {
    if (army.use_player_army) {
        return "使用玩家当前配兵";
    }
    std::vector<std::string> parts;
    for (const auto& [name, count] : army.squads) {
        if (count > 0) {
            parts.push_back(std::to_string(count) + " " + name);
        }
    }
    for (const auto& [name, count] : army.troops) {
        if (count > 0) {
            parts.push_back(std::to_string(count) + " " + name);
        }
    }
    for (const auto& [name, count] : army.spells) {
        if (count > 0) {
            parts.push_back(name);
            break;
        }
    }
    for (const auto& [name, count] : army.siege_machines) {
        if (count > 0) {
            parts.push_back(name);
            break;
        }
    }
    if (parts.empty()) {
        return army.preset_label.empty() ? "自定义配兵" : army.preset_label;
    }
    std::string out;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i > 0) out += " + ";
        out += parts[i];
    }
    return out;
}

nlohmann::json profile_to_web_json(const VmProfile& p) {
    nlohmann::json regular_troops = nlohmann::json::object();
    nlohmann::json super_troops = nlohmann::json::object();
    const auto& supers = super_troop_names();

    for (const auto& [name, count] : p.army.troops) {
        if (supers.contains(name)) {
            super_troops[name] = count;
        } else {
            regular_troops[name] = count;
        }
    }
    for (const auto& st_name : p.army.super_troops) {
        if (!super_troops.contains(st_name)) {
            super_troops[st_name] = 1;
        }
    }

    auto merge_unique = [](const std::vector<std::vector<std::string>>& lists) {
        std::vector<std::string> out;
        std::set<std::string> seen;
        for (const auto& lst : lists) {
            for (const auto& item : lst) {
                if (!item.empty() && seen.insert(item).second) {
                    out.push_back(item);
                }
            }
        }
        return out;
    };

    const std::vector<std::string> web_building_priority =
        !p.upgrade.building_priority_list.empty()
            ? p.upgrade.building_priority_list
            : merge_unique({p.upgrade.whitelist_heroes,
                            p.upgrade.whitelist_resource_military,
                            p.upgrade.whitelist_defense_gearup,
                            p.upgrade.whitelist_traps_collectors});

    const std::vector<std::string> web_lab_priority =
        !p.upgrade.lab_priority_list.empty()
            ? p.upgrade.lab_priority_list
            : merge_unique({p.upgrade.lab_whitelist_troops,
                            p.upgrade.lab_whitelist_spells,
                            p.upgrade.lab_whitelist_siege,
                            p.upgrade.lab_whitelist_raid_squad});

    return nlohmann::json{
        {"vm_id", p.vm_id},
        {"vm_name", p.name},
        {"auto_start_bot", p.auto_start_bot},
        {"guard", p.guard},
        {"army", {
            {"use_player_army", p.army.use_player_army},
            {"clear_old_army_on_first_run", p.army.clear_old_army_on_first_run},
            {"auto_claim_event_troops", p.army.auto_claim_event_troops},
            {"preset_label", p.army.preset_label},
            {"troops", regular_troops},
            {"super_troops", super_troops},
            {"squads", p.army.squads},
            {"spells", p.army.spells},
            {"siege_machines", p.army.siege_machines},
        }},
        {"battle", p.battle},
        {"ranked_war", p.ranked_war},
        {"donate", p.donate},
        {"upgrade", {
            {"upgrade_buildings_enabled", p.upgrade.upgrade_buildings_enabled},
            {"building_priority_list", web_building_priority},
            {"building_whitelists", {
                {"heroes", p.upgrade.whitelist_heroes},
                {"resource_military", p.upgrade.whitelist_resource_military},
                {"defense_gearup", p.upgrade.whitelist_defense_gearup},
                {"traps_collectors", p.upgrade.whitelist_traps_collectors},
            }},
            {"building_supercharge", p.upgrade.building_supercharge},
            {"use_builder_potion", p.upgrade.use_builder_potion},
            {"lab_enabled", p.upgrade.lab_enabled},
            {"lab_priority_list", web_lab_priority},
            {"lab_whitelists", {
                {"troops", p.upgrade.lab_whitelist_troops},
                {"spells", p.upgrade.lab_whitelist_spells},
                {"siege", p.upgrade.lab_whitelist_siege},
                {"raid_squad", p.upgrade.lab_whitelist_raid_squad},
            }},
            {"lab_assistant", p.upgrade.lab_assistant},
            {"use_research_potion", p.upgrade.use_research_potion},
            {"pet_enabled", p.upgrade.pet_enabled},
            {"pet_whitelist", p.upgrade.pet_whitelist},
            {"use_pet_potion", p.upgrade.use_pet_potion},
            {"wall_enabled", p.upgrade.wall_enabled},
            {"wall_reserve_one_builder", p.upgrade.wall_reserve_one_builder},
            {"wall_resource_threshold_pct", p.upgrade.wall_resource_threshold_pct},
        }},
        {"daily", p.daily},
    };
}

VmProfile web_json_to_profile(int vm_id, const nlohmann::json& j, const VmProfile& base) {
    VmProfile p = base;
    from_json(j, p);
    p.vm_id = vm_id;

    if (j.contains("vm_name") && j["vm_name"].is_string()) {
        std::string nm = j["vm_name"].get<std::string>();
        if (!nm.empty()) {
            p.name = nm;
        }
    }

    if (j.contains("army") && j["army"].is_object()) {
        const auto& a = j["army"];
        if (a.contains("use_player_army") && a["use_player_army"].is_boolean()) {
            p.army.use_player_army = a["use_player_army"].get<bool>();
        }
        std::map<std::string, int> merged_troops;
        std::vector<std::string> super_list;

        if (a.contains("troops") && a["troops"].is_object()) {
            for (const auto& [k, v] : a["troops"].items()) {
                int cnt = v.is_number() ? v.get<int>() : 0;
                if (cnt > 0) {
                    merged_troops[k] = cnt;
                }
            }
        }
        if (a.contains("super_troops")) {
            if (a["super_troops"].is_object()) {
                for (const auto& [k, v] : a["super_troops"].items()) {
                    int cnt = v.is_number() ? v.get<int>() : 0;
                    if (cnt > 0) {
                        merged_troops[k] = cnt;
                        super_list.push_back(k);
                    }
                }
            } else if (a["super_troops"].is_array()) {
                for (const auto& item : a["super_troops"]) {
                    if (item.is_string()) {
                        super_list.push_back(item.get<std::string>());
                    }
                }
            }
        }
        p.army.troops = std::move(merged_troops);
        p.army.super_troops = std::move(super_list);

        // Strip zero entries from squads / spells / siege_machines to keep JSON tidy
        std::map<std::string, int> clean_squads;
        for (const auto& [k, v] : p.army.squads) {
            if (v > 0) clean_squads[k] = v;
        }
        p.army.squads = std::move(clean_squads);

        std::map<std::string, int> clean_spells;
        for (const auto& [k, v] : p.army.spells) {
            if (v > 0) clean_spells[k] = v;
        }
        p.army.spells = std::move(clean_spells);

        std::map<std::string, int> clean_siege;
        for (const auto& [k, v] : p.army.siege_machines) {
            if (v > 0) clean_siege[k] = v;
        }
        p.army.siege_machines = std::move(clean_siege);

        p.army.preset_label = build_preset_label(p.army);
    }

    if (j.contains("upgrade") && j["upgrade"].is_object()) {
        const auto& u = j["upgrade"];
        if (u.contains("lab_priority_list") && u["lab_priority_list"].is_array()) {
            p.upgrade.lab_priority_list = u["lab_priority_list"].get<std::vector<std::string>>();
        }
        {
            std::vector<std::string> normalized_pets;
            normalized_pets.reserve(p.upgrade.pet_whitelist.size());
            for (std::string pet : p.upgrade.pet_whitelist) {
                if (pet == "啊啾") pet = "阿啾";
                else if (pet == "水母") pet = "愤怒水母";
                else if (pet == "渡鸦") pet = "贪婪渡鸦";
                if (!pet.empty() &&
                    std::find(normalized_pets.begin(), normalized_pets.end(), pet) == normalized_pets.end()) {
                    normalized_pets.push_back(std::move(pet));
                }
            }
            p.upgrade.pet_whitelist = std::move(normalized_pets);
        }
        if (u.contains("building_whitelists") && u["building_whitelists"].is_object()) {
            const auto& bw = u["building_whitelists"];
            if (bw.contains("heroes") && bw["heroes"].is_array()) {
                p.upgrade.whitelist_heroes = bw["heroes"].get<std::vector<std::string>>();
            }
            if (bw.contains("resource_military") && bw["resource_military"].is_array()) {
                p.upgrade.whitelist_resource_military = bw["resource_military"].get<std::vector<std::string>>();
            }
            if (bw.contains("defense_gearup") && bw["defense_gearup"].is_array()) {
                p.upgrade.whitelist_defense_gearup = bw["defense_gearup"].get<std::vector<std::string>>();
            }
            if (bw.contains("traps_collectors") && bw["traps_collectors"].is_array()) {
                p.upgrade.whitelist_traps_collectors = bw["traps_collectors"].get<std::vector<std::string>>();
            }
        }
        if (u.contains("lab_whitelists") && u["lab_whitelists"].is_object()) {
            const auto& lw = u["lab_whitelists"];
            if (lw.contains("troops") && lw["troops"].is_array()) {
                p.upgrade.lab_whitelist_troops = lw["troops"].get<std::vector<std::string>>();
            }
            if (lw.contains("spells") && lw["spells"].is_array()) {
                p.upgrade.lab_whitelist_spells = lw["spells"].get<std::vector<std::string>>();
            }
            if (lw.contains("siege") && lw["siege"].is_array()) {
                p.upgrade.lab_whitelist_siege = lw["siege"].get<std::vector<std::string>>();
            }
            if (lw.contains("raid_squad") && lw["raid_squad"].is_array()) {
                p.upgrade.lab_whitelist_raid_squad = lw["raid_squad"].get<std::vector<std::string>>();
            }
        }
    }

    return p;
}

nlohmann::json build_overview_json(Scheduler& scheduler) {
    auto host = scheduler.get_host_metrics();
    auto vms = scheduler.get_all_overviews();
    nlohmann::json vms_arr = nlohmann::json::array();
    for (const auto& o : vms) {
        vms_arr.push_back({
            {"id", o.id},
            {"name", o.name},
            {"vm_running", o.vm_running},
            {"bot_running", o.bot_running},
            {"bot_paused", o.bot_paused},
            {"account_name", o.account_name},
            {"account_xp", o.account_xp},
            {"status_text", o.status_text},
            {"mode_text", o.mode_text},
            {"capture_ms", o.capture_ms},
            {"fps", o.fps},
            {"stats", {
                {"gold", o.stats.gold},
                {"elixir", o.stats.elixir},
                {"dark", o.stats.dark},
                {"donated", o.stats.donated},
                {"battles", o.stats.battles},
                {"wins", o.stats.wins},
                {"ranked_battles", o.stats.ranked_battles},
                {"war_battles", o.stats.war_battles},
            }},
            {"profile_summary", o.profile_summary},
        });
    }
    return nlohmann::json{
        {"host", {{"cpu_pct", host.cpu_pct}, {"rss_mb", host.rss_mb}}},
        {"vms", std::move(vms_arr)},
    };
}

struct SseClientQueue {
    std::mutex mutex;
    std::condition_variable cv;
    std::deque<std::pair<std::string, std::string>> events;
    bool closed = false;
};

} // namespace

struct WebServer::Impl {
    ConfigManager& config;
    Scheduler& scheduler;
    MuMuManager& mumu;
    Matcher& matcher;
    OcrEngine& ocr;

    httplib::Server server;
    std::jthread server_thread;
    std::atomic<bool> running{false};
    std::string host = "127.0.0.1";
    int port = 18080;

    std::mutex sse_mutex;
    std::vector<std::shared_ptr<SseClientQueue>> sse_clients;

    Impl(ConfigManager& c, Scheduler& s, MuMuManager& m, Matcher& mt, OcrEngine& o)
        : config(c), scheduler(s), mumu(m), matcher(mt), ocr(o) {}

    void setup_routes();
    void close_all_sse();
};

void WebServer::Impl::close_all_sse() {
    std::lock_guard<std::mutex> lock(sse_mutex);
    for (const auto& client : sse_clients) {
        std::lock_guard<std::mutex> qlock(client->mutex);
        client->closed = true;
        client->cv.notify_all();
    }
    sse_clients.clear();
}

void WebServer::Impl::setup_routes() {
    const auto settings = config.app_settings();
    fs::path web_root = fs::path(settings.web_dir);
    {
        std::error_code ec;
        if (!fs::exists(web_root / "index.html", ec)) {
            std::wstring buf(MAX_PATH, L'\0');
            DWORD len = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
            if (len > 0 && len < buf.size()) {
                buf.resize(len);
                fs::path exe_dir = fs::path(buf).parent_path();
                for (int depth = 0; depth <= 3 && !exe_dir.empty(); ++depth) {
                    const fs::path candidate = exe_dir / settings.web_dir;
                    if (fs::exists(candidate / "index.html", ec)) {
                        web_root = candidate;
                        break;
                    }
                    const fs::path parent = exe_dir.parent_path();
                    if (parent == exe_dir) break;
                    exe_dir = parent;
                }
            }
        }
    }

    server.set_mount_point("/static", web_root.string());

    // GET / -> web/static/index.html
    server.Get("/", [web_root](const httplib::Request&, httplib::Response& res) {
        const fs::path index_path = web_root / "index.html";
        std::ifstream ifs(index_path, std::ios::binary);
        if (!ifs) {
            res.status = 404;
            res.set_content("index.html not found", "text/plain; charset=utf-8");
            return;
        }
        std::ostringstream oss;
        oss << ifs.rdbuf();
        res.status = 200;
        res.set_content(oss.str(), "text/html; charset=utf-8");
    });

    // GET /api/overview
    server.Get("/api/overview", [this](const httplib::Request&, httplib::Response& res) {
        set_json_response(res, 200, build_overview_json(scheduler));
    });

    // GET /api/frame/:vm (?full=1 or ?w=480&q=75)
    server.Get(R"(/api/frame/(\d+))", [this](const httplib::Request& req, httplib::Response& res) {
        int vm_id = 0;
        if (!parse_vm_id(req.matches[1].str(), vm_id)) {
            set_error_response(res, 400, "无效的模拟器编号");
            return;
        }

        const bool full = req.has_param("full") &&
                          (req.get_param_value("full") == "1" || req.get_param_value("full") == "true");
        int width = 0;
        int quality = 75;
        if (!full) {
            if (req.has_param("w")) {
                try {
                    width = std::clamp(std::stoi(req.get_param_value("w")), 120, 1920);
                } catch (...) {}
            } else {
                width = 480;
            }
            if (req.has_param("q")) {
                try {
                    quality = std::clamp(std::stoi(req.get_param_value("q")), 20, 100);
                } catch (...) {}
            }
        } else {
            quality = 92;
        }

        cv::Mat frame;
        if (!scheduler.get_frame(vm_id, frame, full) || frame.empty()) {
            set_error_response(res, 503, "未能获取到模拟器画面");
            return;
        }

        std::vector<unsigned char> jpg;
        if (!Matcher::encode_jpeg(frame, jpg, quality, width)) {
            set_error_response(res, 500, "画面编码失败");
            return;
        }

        res.status = 200;
        res.set_header("Cache-Control", "no-store");
        res.set_content(reinterpret_cast<const char*>(jpg.data()), jpg.size(), "image/jpeg");
    });

    // POST /api/bot/:vm/start
    server.Post(R"(/api/bot/(\d+)/start)", [this](const httplib::Request& req, httplib::Response& res) {
        int vm_id = 0;
        if (!parse_vm_id(req.matches[1].str(), vm_id)) {
            set_error_response(res, 400, "无效的模拟器编号");
            return;
        }
        const bool ok = scheduler.start_vm_bot(vm_id);
        set_json_response(res, ok ? 200 : 500, {
            {"ok", ok},
            {"vm", vm_id},
            {"bot_running", scheduler.is_bot_running(vm_id)},
            {"bot_paused", scheduler.is_bot_paused(vm_id)},
            {"message", ok ? "挂机已启动" : "启动失败"}
        });
    });

    // POST /api/bot/:vm/pause
    server.Post(R"(/api/bot/(\d+)/pause)", [this](const httplib::Request& req, httplib::Response& res) {
        int vm_id = 0;
        if (!parse_vm_id(req.matches[1].str(), vm_id)) {
            set_error_response(res, 400, "无效的模拟器编号");
            return;
        }
        if (!scheduler.is_bot_running(vm_id)) {
            set_error_response(res, 400, "该模拟器挂机任务未运行");
            return;
        }
        const bool ok = scheduler.pause_vm_bot(vm_id);
        set_json_response(res, ok ? 200 : 500, {
            {"ok", ok},
            {"vm", vm_id},
            {"bot_running", scheduler.is_bot_running(vm_id)},
            {"bot_paused", scheduler.is_bot_paused(vm_id)},
            {"message", ok ? "挂机已暂停" : "暂停失败"}
        });
    });

    // POST /api/bot/:vm/resume
    server.Post(R"(/api/bot/(\d+)/resume)", [this](const httplib::Request& req, httplib::Response& res) {
        int vm_id = 0;
        if (!parse_vm_id(req.matches[1].str(), vm_id)) {
            set_error_response(res, 400, "无效的模拟器编号");
            return;
        }
        if (!scheduler.is_bot_running(vm_id)) {
            set_error_response(res, 400, "该模拟器挂机任务未运行");
            return;
        }
        const bool ok = scheduler.resume_vm_bot(vm_id);
        set_json_response(res, ok ? 200 : 500, {
            {"ok", ok},
            {"vm", vm_id},
            {"bot_running", scheduler.is_bot_running(vm_id)},
            {"bot_paused", scheduler.is_bot_paused(vm_id)},
            {"message", ok ? "挂机已继续" : "恢复失败"}
        });
    });

    // POST /api/bot/:vm/stop
    server.Post(R"(/api/bot/(\d+)/stop)", [this](const httplib::Request& req, httplib::Response& res) {
        int vm_id = 0;
        if (!parse_vm_id(req.matches[1].str(), vm_id)) {
            set_error_response(res, 400, "无效的模拟器编号");
            return;
        }
        const bool ok = scheduler.stop_vm_bot(vm_id);
        set_json_response(res, ok ? 200 : 500, {
            {"ok", ok},
            {"vm", vm_id},
            {"bot_running", scheduler.is_bot_running(vm_id)},
            {"bot_paused", scheduler.is_bot_paused(vm_id)},
            {"message", ok ? "挂机已停止" : "停止失败"}
        });
    });

    // GET /api/profile/:vm
    server.Get(R"(/api/profile/(\d+))", [this](const httplib::Request& req, httplib::Response& res) {
        int vm_id = 0;
        if (!parse_vm_id(req.matches[1].str(), vm_id)) {
            set_error_response(res, 400, "无效的模拟器编号");
            return;
        }
        const auto profile = config.get_profile(vm_id);
        set_json_response(res, 200, {{"profile", profile_to_web_json(profile)}});
    });

    // PUT /api/profile/:vm
    server.Put(R"(/api/profile/(\d+))", [this](const httplib::Request& req, httplib::Response& res) {
        int vm_id = 0;
        if (!parse_vm_id(req.matches[1].str(), vm_id)) {
            set_error_response(res, 400, "无效的模拟器编号");
            return;
        }
        nlohmann::json body;
        try {
            body = nlohmann::json::parse(req.body);
        } catch (...) {
            set_error_response(res, 400, "无效的 JSON 格式");
            return;
        }
        if (body.contains("profile") && body["profile"].is_object()) {
            body = body["profile"];
        }

        const auto base = config.get_profile(vm_id);
        const VmProfile updated = web_json_to_profile(vm_id, body, base);
        if (!config.save_profile(vm_id, updated, true)) {
            set_error_response(res, 500, "保存配置文件失败");
            return;
        }
        scheduler.append_log(vm_id, LogLevel::Info, "配置", "已更新并保存挂机方案");
        scheduler.broadcast_overview();
        set_json_response(res, 200, {{"ok", true}, {"profile", profile_to_web_json(updated)}});
    });

    // POST /api/profile/:vm/copy-from/:src
    server.Post(R"(/api/profile/(\d+)/copy-from/(\d+))",
                [this](const httplib::Request& req, httplib::Response& res) {
        int dst_id = 0;
        int src_id = 0;
        if (!parse_vm_id(req.matches[1].str(), dst_id) ||
            !parse_vm_id(req.matches[2].str(), src_id) ||
            dst_id == src_id) {
            set_error_response(res, 400, "无效的源或目标模拟器编号");
            return;
        }
        if (!config.copy_profile(dst_id, src_id)) {
            set_error_response(res, 500, "复制挂机方案失败");
            return;
        }
        const auto updated = config.get_profile(dst_id);
        scheduler.append_log(dst_id, LogLevel::Info, "配置",
                             "已从 " + std::to_string(src_id + 1) + " 号机复制方案");
        scheduler.broadcast_overview();
        set_json_response(res, 200, {{"ok", true}, {"profile", profile_to_web_json(updated)}});
    });

    // GET /api/profile/:vm/backups
    server.Get(R"(/api/profile/(\d+)/backups)", [this](const httplib::Request& req, httplib::Response& res) {
        int vm_id = 0;
        if (!parse_vm_id(req.matches[1].str(), vm_id)) {
            set_error_response(res, 400, "无效的模拟器编号");
            return;
        }
        const auto list = config.list_backups(vm_id);
        nlohmann::json arr = nlohmann::json::array();
        for (const auto& b : list) {
            arr.push_back({
                {"filename", b.filename},
                {"ts", b.created_at},
                {"size_bytes", b.size_bytes},
            });
        }
        set_json_response(res, 200, {{"backups", std::move(arr)}});
    });

    // POST /api/profile/:vm/restore
    server.Post(R"(/api/profile/(\d+)/restore)", [this](const httplib::Request& req, httplib::Response& res) {
        int vm_id = 0;
        if (!parse_vm_id(req.matches[1].str(), vm_id)) {
            set_error_response(res, 400, "无效的模拟器编号");
            return;
        }
        std::string filename;
        try {
            auto j = nlohmann::json::parse(req.body);
            filename = j.value("filename", "");
        } catch (...) {
            set_error_response(res, 400, "无效的请求体");
            return;
        }
        if (!config.restore_backup(vm_id, filename)) {
            set_error_response(res, 404, "备份文件不存在或恢复失败");
            return;
        }
        const auto updated = config.get_profile(vm_id);
        scheduler.append_log(vm_id, LogLevel::Info, "配置", "已从备份恢复方案：" + filename);
        scheduler.broadcast_overview();
        set_json_response(res, 200, {{"ok", true}, {"profile", profile_to_web_json(updated)}});
    });

    // GET /api/accounts
    server.Get("/api/accounts", [this](const httplib::Request&, httplib::Response& res) {
        set_json_response(res, 200, {
            {"accounts", scheduler.account_store().to_json_all()},
            {"vm_bindings", scheduler.account_store().vm_bindings_json()},
        });
    });

    // POST /api/accounts/rescan
    server.Post("/api/accounts/rescan", [this](const httplib::Request& req, httplib::Response& res) {
        nlohmann::json body = nlohmann::json::object();
        if (!req.body.empty()) {
            try {
                auto parsed = nlohmann::json::parse(req.body);
                if (parsed.is_object()) body = std::move(parsed);
            } catch (...) {
                set_error_response(res, 400, "无效的 JSON 格式");
                return;
            }
        }
        int vm_id = body.value("vm_id", -1);
        std::string account_key = body.value("account_key", "");
        const std::string category = body.value("category", "all");

        if (account_key.empty() && vm_id >= 0 && vm_id < Scheduler::kVmCount) {
            account_key = scheduler.account_store().get_vm_account_key(vm_id);
        }
        bool cleared = false;
        if (!account_key.empty()) {
            cleared = scheduler.account_store().invalidate_maxed(account_key, category);
        }
        if (vm_id >= 0 && vm_id < Scheduler::kVmCount) {
            UpgradeTask::reset_vm_upgrade_throttle(vm_id);
            scheduler.append_log(vm_id, LogLevel::Info, "账号缓存",
                                 "已清空满级缓存并重设扫描节流，下轮循环将重新识别各项目等级");
        }
        set_json_response(res, 200, {
            {"ok", true},
            {"cleared", cleared},
            {"account_key", account_key},
            {"category", category},
            {"accounts", scheduler.account_store().to_json_all()},
            {"vm_bindings", scheduler.account_store().vm_bindings_json()},
        });
    });

    // GET /api/logs
    server.Get("/api/logs", [this](const httplib::Request& req, httplib::Response& res) {
        int vm_filter = -1;
        if (req.has_param("vm")) {
            const auto v = req.get_param_value("vm");
            if (!v.empty() && v != "all") {
                int parsed = -1;
                if (parse_vm_id(v, parsed)) {
                    vm_filter = parsed;
                }
            }
        }
        std::string level_filter;
        if (req.has_param("level")) {
            const auto lv = req.get_param_value("level");
            if (!lv.empty() && lv != "all") {
                level_filter = lv;
            }
        }
        size_t limit = 200;
        if (req.has_param("limit")) {
            try {
                limit = static_cast<size_t>(std::clamp(std::stoi(req.get_param_value("limit")), 1, 1000));
            } catch (...) {}
        }

        const auto logs = scheduler.query_logs(vm_filter, level_filter, limit);
        nlohmann::json arr = nlohmann::json::array();
        for (const auto& entry : logs) {
            arr.push_back({
                {"id", entry.id},
                {"ts", entry.ts},
                {"vm", entry.vm},
                {"level", entry.level},
                {"task", entry.task},
                {"message", entry.message},
                {"screenshot", entry.screenshot},
            });
        }
        set_json_response(res, 200, {{"logs", std::move(arr)}});
    });

    // GET /api/screenshots/:file
    server.Get(R"(/api/screenshots/([^/]+))", [this](const httplib::Request& req, httplib::Response& res) {
        const std::string filename = req.matches[1].str();
        if (!is_safe_single_name(filename)) {
            set_error_response(res, 400, "非法文件名");
            return;
        }
        const fs::path p = scheduler.screenshot_path(filename);
        if (p.empty() || !fs::exists(p)) {
            set_error_response(res, 404, "截图不存在");
            return;
        }
        std::ifstream ifs(p, std::ios::binary);
        if (!ifs) {
            set_error_response(res, 500, "无法读取截图");
            return;
        }
        std::ostringstream oss;
        oss << ifs.rdbuf();
        res.status = 200;
        res.set_content(oss.str(), "image/png");
    });

    // GET /api/events (SSE)
    server.Get("/api/events", [this](const httplib::Request&, httplib::Response& res) {
        res.set_header("Cache-Control", "no-cache");
        res.set_header("Connection", "keep-alive");
        res.set_header("X-Accel-Buffering", "no");

        auto client = std::make_shared<SseClientQueue>();
        {
            std::lock_guard<std::mutex> lock(sse_mutex);
            sse_clients.push_back(client);
        }

        // Send initial overview immediately
        {
            std::lock_guard<std::mutex> qlock(client->mutex);
            client->events.emplace_back("overview", build_overview_json(scheduler).dump());
        }

        const uint64_t sub_id = scheduler.subscribe_events(
            [client](const std::string& event_name, const std::string& payload) {
                std::lock_guard<std::mutex> qlock(client->mutex);
                if (client->closed) return;
                if (client->events.size() >= 256) {
                    client->events.pop_front();
                }
                client->events.emplace_back(event_name, payload);
                client->cv.notify_one();
            });

        res.set_chunked_content_provider(
            "text/event-stream; charset=utf-8",
            [this, client](size_t, httplib::DataSink& sink) -> bool {
                std::pair<std::string, std::string> item;
                bool has_item = false;

                {
                    std::unique_lock<std::mutex> qlock(client->mutex);
                    if (client->events.empty() && !client->closed && running.load()) {
                        client->cv.wait_for(qlock, std::chrono::seconds(10), [&] {
                            return !client->events.empty() || client->closed || !running.load();
                        });
                    }
                    if (client->closed || !running.load()) {
                        return false;
                    }
                    if (!client->events.empty()) {
                        item = std::move(client->events.front());
                        client->events.pop_front();
                        has_item = true;
                    }
                }

                if (!sink.is_writable()) {
                    return false;
                }

                if (has_item) {
                    std::string chunk = "event: " + item.first + "\ndata: " + item.second + "\n\n";
                    if (!sink.write(chunk.data(), chunk.size())) {
                        return false;
                    }
                } else {
                    static constexpr char kKeepAlive[] = ": keepalive\n\n";
                    if (!sink.write(kKeepAlive, sizeof(kKeepAlive) - 1)) {
                        return false;
                    }
                }
                return true;
            },
            [this, client, sub_id](bool) {
                scheduler.unsubscribe_events(sub_id);
                {
                    std::lock_guard<std::mutex> qlock(client->mutex);
                    client->closed = true;
                    client->cv.notify_all();
                }
                std::lock_guard<std::mutex> lock(sse_mutex);
                sse_clients.erase(
                    std::remove(sse_clients.begin(), sse_clients.end(), client),
                    sse_clients.end());
            });
    });

    // GET /api/templates
    server.Get("/api/templates", [this](const httplib::Request&, httplib::Response& res) {
        const auto list = matcher.list_templates();
        nlohmann::json arr = nlohmann::json::array();
        for (const auto& t : list) {
            arr.push_back({
                {"name", t.name},
                {"width", t.width},
                {"height", t.height},
                {"url", "/api/templates/image/" + url_encode(t.name)},
            });
        }
        set_json_response(res, 200, {{"templates", std::move(arr)}});
    });

    // POST /api/templates/crop
    server.Post("/api/templates/crop", [this](const httplib::Request& req, httplib::Response& res) {
        nlohmann::json body;
        try {
            body = nlohmann::json::parse(req.body);
        } catch (...) {
            set_error_response(res, 400, "无效的 JSON 请求");
            return;
        }

        int vm_id = body.value("vm", 0);
        if (vm_id < 0 || vm_id >= ConfigManager::kVmCount) {
            set_error_response(res, 400, "无效的模拟器编号");
            return;
        }
        std::string name = body.value("name", "");
        if (!is_safe_single_name(name)) {
            set_error_response(res, 400, "模板名称非法");
            return;
        }
        RectI roi{
            body.value("x", 0),
            body.value("y", 0),
            body.value("w", 0),
            body.value("h", 0),
        };
        if (!roi.valid()) {
            set_error_response(res, 400, "请先框选有效的截取区域");
            return;
        }

        cv::Mat frame;
        if (!scheduler.get_frame(vm_id, frame, false) || frame.empty()) {
            set_error_response(res, 503, "未能获取到模拟器画面");
            return;
        }
        if (!matcher.save_template_crop(name, frame, roi)) {
            set_error_response(res, 500, "保存模板失败");
            return;
        }

        auto saved = matcher.get_template(name);
        const int w = saved ? saved->cols : roi.w;
        const int h = saved ? saved->rows : roi.h;
        set_json_response(res, 200, {
            {"ok", true},
            {"template", {
                {"name", name},
                {"width", w},
                {"height", h},
                {"url", "/api/templates/image/" + url_encode(name)},
            }}
        });
    });

    // GET /api/templates/image/:name
    server.Get(R"(/api/templates/image/([^/]+))", [this](const httplib::Request& req, httplib::Response& res) {
        const std::string name = req.matches[1].str();
        if (!is_safe_single_name(name)) {
            set_error_response(res, 400, "模板名称非法");
            return;
        }
        auto mat = matcher.get_template(name);
        if (!mat.has_value() || mat->empty()) {
            set_error_response(res, 404, "模板不存在");
            return;
        }
        std::vector<unsigned char> png;
        if (!Matcher::encode_png(*mat, png)) {
            set_error_response(res, 500, "模板编码失败");
            return;
        }
        res.status = 200;
        res.set_content(reinterpret_cast<const char*>(png.data()), png.size(), "image/png");
    });

    // DELETE /api/templates/:name
    server.Delete(R"(/api/templates/([^/]+))", [this](const httplib::Request& req, httplib::Response& res) {
        const std::string name = req.matches[1].str();
        if (!is_safe_single_name(name)) {
            set_error_response(res, 400, "模板名称非法");
            return;
        }
        if (!matcher.delete_template(name)) {
            set_error_response(res, 404, "模板不存在或删除失败");
            return;
        }
        set_json_response(res, 200, {{"ok", true}});
    });

    // POST /api/debug/ocr
    server.Post("/api/debug/ocr", [this](const httplib::Request& req, httplib::Response& res) {
        nlohmann::json body;
        try {
            body = nlohmann::json::parse(req.body);
        } catch (...) {
            set_error_response(res, 400, "无效的 JSON 请求");
            return;
        }
        const int vm_id = body.value("vm", 0);
        if (vm_id < 0 || vm_id >= ConfigManager::kVmCount) {
            set_error_response(res, 400, "无效的模拟器编号");
            return;
        }
        if (!ocr.is_ready()) {
            set_error_response(res, 503, "OCR 引擎尚未就绪：" + ocr.last_error());
            return;
        }

        cv::Mat frame;
        if (!scheduler.get_frame(vm_id, frame, false) || frame.empty()) {
            set_error_response(res, 503, "未能获取到模拟器画面");
            return;
        }

        RectI roi{
            body.value("x", 0),
            body.value("y", 0),
            body.value("w", 0),
            body.value("h", 0),
        };
        const OcrResult ocr_res = ocr.recognize(frame, roi);

        nlohmann::json lines = nlohmann::json::array();
        for (const auto& line : ocr_res.lines) {
            lines.push_back({
                {"text", line.text},
                {"confidence", line.confidence},
                {"box", {line.x, line.y, line.w, line.h}},
            });
        }
        set_json_response(res, 200, {
            {"text", ocr_res.full_text},
            {"elapsed_ms", ocr_res.elapsed_ms},
            {"lines", std::move(lines)},
        });
    });

    // POST /api/debug/match
    server.Post("/api/debug/match", [this](const httplib::Request& req, httplib::Response& res) {
        nlohmann::json body;
        try {
            body = nlohmann::json::parse(req.body);
        } catch (...) {
            set_error_response(res, 400, "无效的 JSON 请求");
            return;
        }
        const int vm_id = body.value("vm", 0);
        const std::string tpl_name = body.value("template", "");
        const double threshold = std::clamp(body.value("threshold", 0.80), 0.05, 0.99);
        if (vm_id < 0 || vm_id >= ConfigManager::kVmCount || !is_safe_single_name(tpl_name)) {
            set_error_response(res, 400, "参数无效");
            return;
        }
        if (!matcher.has_template(tpl_name)) {
            set_error_response(res, 404, "模板不存在");
            return;
        }

        cv::Mat frame;
        if (!scheduler.get_frame(vm_id, frame, false) || frame.empty()) {
            set_error_response(res, 503, "未能获取到模拟器画面");
            return;
        }

        RectI roi{
            body.value("x", 0),
            body.value("y", 0),
            body.value("w", 0),
            body.value("h", 0),
        };

        auto t0 = std::chrono::steady_clock::now();
        auto matches = matcher.find_all_templates(frame, tpl_name, threshold, roi, 20, 0.35);
        double best_score = 0.0;
        if (!matches.empty()) {
            best_score = matches.front().score;
        } else {
            auto probe = matcher.find_template(frame, tpl_name, 0.0, roi);
            best_score = probe.score;
        }
        auto t1 = std::chrono::steady_clock::now();
        const double elapsed_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();

        nlohmann::json arr = nlohmann::json::array();
        for (const auto& m : matches) {
            arr.push_back({
                {"x", m.x},
                {"y", m.y},
                {"w", m.w},
                {"h", m.h},
                {"score", m.score},
            });
        }
        set_json_response(res, 200, {
            {"found", !matches.empty()},
            {"confidence", best_score},
            {"best_score", best_score},
            {"elapsed_ms", elapsed_ms},
            {"matches", std::move(arr)},
        });
    });

    // GET /api/vms
    server.Get("/api/vms", [this](const httplib::Request&, httplib::Response& res) {
        auto list = mumu.list_vms();
        if (list.empty()) {
            for (int i = 0; i < ConfigManager::kVmCount; ++i) {
                VmInfo fallback;
                fallback.index = i;
                fallback.name = config.get_profile(i).name;
                fallback.adb_port = 16384 + i * 32;
                list.push_back(std::move(fallback));
            }
        }
        nlohmann::json arr = nlohmann::json::array();
        for (const auto& vm : list) {
            arr.push_back({
                {"id", vm.index},
                {"name", vm.name},
                {"running", vm.running},
                {"adb_port", vm.adb_port},
                {"pid", vm.pid},
                {"max_fps", vm.max_fps},
                {"dynamic_fps", vm.dynamic_fps},
                {"muted", vm.muted},
                {"gpu_mode", vm.gpu_mode},
                {"performance_mode", vm.performance_mode},
            });
        }
        set_json_response(res, 200, {{"vms", std::move(arr)}});
    });

    // POST /api/vms/:vm/launch
    server.Post(R"(/api/vms/(\d+)/launch)", [this](const httplib::Request& req, httplib::Response& res) {
        int vm_id = 0;
        if (!parse_vm_id(req.matches[1].str(), vm_id)) {
            set_error_response(res, 400, "无效的模拟器编号");
            return;
        }
        const bool ok = mumu.launch_vm(vm_id);
        scheduler.append_log(vm_id, ok ? LogLevel::Info : LogLevel::Warn,
                             "模拟器", ok ? "已发送启动指令" : "启动指令执行失败");
        set_json_response(res, ok ? 200 : 500, {
            {"ok", ok},
            {"message", ok ? "模拟器启动指令已发送" : "启动失败"}
        });
    });

    // POST /api/vms/:vm/shutdown
    server.Post(R"(/api/vms/(\d+)/shutdown)", [this](const httplib::Request& req, httplib::Response& res) {
        int vm_id = 0;
        if (!parse_vm_id(req.matches[1].str(), vm_id)) {
            set_error_response(res, 400, "无效的模拟器编号");
            return;
        }
        if (scheduler.is_bot_running(vm_id)) {
            scheduler.stop_vm_bot(vm_id);
        }
        const bool ok = mumu.shutdown_vm(vm_id);
        scheduler.append_log(vm_id, ok ? LogLevel::Info : LogLevel::Warn,
                             "模拟器", ok ? "已发送关机指令" : "关机指令执行失败");
        set_json_response(res, ok ? 200 : 500, {
            {"ok", ok},
            {"message", ok ? "模拟器关机指令已发送" : "关机失败"}
        });
    });

    // POST /api/vms/:vm/low-load
    server.Post(R"(/api/vms/(\d+)/low-load)", [this](const httplib::Request& req, httplib::Response& res) {
        int vm_id = 0;
        if (!parse_vm_id(req.matches[1].str(), vm_id)) {
            set_error_response(res, 400, "无效的模拟器编号");
            return;
        }
        const bool ok = mumu.apply_low_load_preset(vm_id);
        scheduler.append_log(vm_id, ok ? LogLevel::Info : LogLevel::Warn,
                             "模拟器", ok ? "已应用低负载参数（锁30帧/静音/低耗）" : "应用低负载参数失败");
        set_json_response(res, ok ? 200 : 500, {
            {"ok", ok},
            {"message", ok ? "已应用低负载参数" : "应用低负载参数失败"}
        });
    });
}

WebServer::WebServer(ConfigManager& config,
                     Scheduler& scheduler,
                     MuMuManager& mumu,
                     Matcher& matcher,
                     OcrEngine& ocr)
    : impl_(std::make_unique<Impl>(config, scheduler, mumu, matcher, ocr)) {}

WebServer::~WebServer() {
    stop();
}

bool WebServer::start(const std::string& host, int port) {
    if (impl_->running.load()) {
        return true;
    }
    impl_->host = host;
    impl_->port = port;
    impl_->setup_routes();

    if (!impl_->server.bind_to_port(host, port)) {
        return false;
    }

    impl_->running.store(true);
    impl_->server_thread = std::jthread([this](std::stop_token) {
        impl_->server.listen_after_bind();
        impl_->running.store(false);
    });
    return true;
}

void WebServer::stop() {
    if (!impl_->running.exchange(false)) {
        if (impl_->server_thread.joinable()) {
            impl_->server_thread.join();
        }
        return;
    }
    impl_->close_all_sse();
    impl_->server.stop();
    if (impl_->server_thread.joinable()) {
        impl_->server_thread.join();
    }
}

bool WebServer::is_running() const {
    return impl_->running.load();
}

std::string WebServer::host() const {
    return impl_->host;
}

int WebServer::port() const {
    return impl_->port;
}

} // namespace coca
