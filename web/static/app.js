(() => {
  "use strict";

  // =========================================================================
  // 静态游戏词典（用于生成玩家友好的配置网格，不含任何敏感或技术词条）
  // =========================================================================
  const TROOP_CATALOG = [
    "野蛮人", "弓箭手", "巨人", "哥布林", "炸弹人", "气球兵", "法师", "天使",
    "飞龙", "皮卡超人", "飞龙宝宝", "掘地矿工", "雷龙", "大雪怪", "飞龙骑士",
    "雷电泰坦", "根蔓骑士", "巨矛投手", "陨石戈仑",
    "亡灵", "野猪骑士", "瓦基丽武神", "戈仑石人",
    "女巫", "熔岩猎犬", "巨石投手", "戈仑冰人", "英雄猎手", "学徒守卫", "德鲁伊", "熔炉", "废墟女巫"
  ];

  const SUPER_TROOP_CATALOG = [
    "超级野蛮人", "超级弓箭手", "超级巨人", "隐秘哥布林", "超级炸弹人",
    "火箭气球兵", "超级法师", "超级飞龙", "地狱飞龙", "超级亡灵",
    "超级瓦基丽武神", "超级女巫", "寒冰猎犬", "超级巨石投手",
    "超级矿工", "超级野猪骑士", "超级大雪怪"
  ];

  const SQUAD_CATALOG = [
    "野蛮人弓箭手小队", "巨人法师小队", "炸弹人小队", "亡灵小队",
    "气球兵小队", "女巫戈仑小队", "野猪骑士小队", "掘地矿工小队",
    "天使小队", "皮卡泰坦小队", "飞龙小队", "飞龙宝宝小队"
  ];

  const SPELL_CATALOG = [
    "雷电法术", "疗伤法术", "狂暴法术", "弹跳法术", "冰冻法术", "镜像法术",
    "隐形法术", "回溯法术", "复苏法术", "图腾法术", "英勇法术",
    "毒药法术", "地震法术", "急速法术", "骷髅法术", "蝙蝠法术", "蔓生法术", "冰障法术", "愤怒法术"
  ];

  const SIEGE_CATALOG = [
    "攻城战车", "攻城飞艇", "攻城气球", "攻城训练营",
    "攻城滚木车", "攻城烈焰车", "攻城钻机", "部队发射器", "空中战车"
  ];

  const WAR_DONATE_TROOPS = [...TROOP_CATALOG, ...SUPER_TROOP_CATALOG];

  const DONATE_TROOP_WHITELIST = [...TROOP_CATALOG, ...SUPER_TROOP_CATALOG];

  const DONATE_SPELL_WHITELIST = [...SPELL_CATALOG];

  const UNIT_ALIAS_MAP = {
    "猎手": "英雄猎手",
    "烈焰熔炉": "熔炉",
    "龙骑士": "飞龙骑士",
    "雷霆泰坦": "雷电泰坦",
    "雷电龙": "雷龙",
    "冰人": "戈仑冰人",
    "投矛手": "巨矛投手",
    "龙宝": "飞龙宝宝",
    "疗伤学徒": "学徒守卫",
    "超龙": "超级飞龙",
    "超弓": "超级弓箭手",
    "超法": "超级法师",
    "超亡": "超级亡灵",
    "超女巫": "超级女巫",
    "疯狂蔓生法术": "蔓生法术",
    "伤害药水法术": "英勇法术"
  };

  const UNIT_ICON_MAP = {
    // 32 种普通兵种
    "野蛮人": "ym.png", "弓箭手": "gj.png", "巨人": "jr.png", "哥布林": "gbl.png",
    "炸弹人": "zd.png", "气球兵": "qq.png", "法师": "fs.png", "天使": "ts.png",
    "飞龙": "fl.png", "皮卡超人": "pk.png", "飞龙宝宝": "lb.png", "掘地矿工": "kg.png",
    "雷龙": "ll.png", "大雪怪": "xg.png", "飞龙骑士": "lqs.png", "雷电泰坦": "tt.png",
    "根蔓骑士": "gq.png", "巨矛投手": "jm.png", "陨石戈仑": "ysgl.png",
    "亡灵": "wl.png", "野猪骑士": "yz.png", "瓦基丽武神": "ws.png", "戈仑石人": "st.png",
    "女巫": "nw.png", "熔岩猎犬": "lq.png", "巨石投手": "lp.png", "戈仑冰人": "br.png",
    "英雄猎手": "ls.png", "学徒守卫": "xt.png", "德鲁伊": "ly.png", "熔炉": "rl.png",
    "废墟女巫": "fxnw.png",
    // 17 种超级兵种
    "超级野蛮人": "cym.png", "超级弓箭手": "cgj.png", "超级巨人": "cjr.png", "隐秘哥布林": "cgbl.png",
    "超级炸弹人": "czd.png", "火箭气球兵": "cqq.png", "超级法师": "cfs.png", "超级飞龙": "cfl.png",
    "地狱飞龙": "clb.png", "超级亡灵": "cwl.png", "超级瓦基丽武神": "cws.png", "超级女巫": "cnw.png",
    "寒冰猎犬": "clq.png", "超级巨石投手": "clp.png", "超级矿工": "ckg.png", "超级野猪骑士": "cyz.png",
    "超级大雪怪": "cxg.png",
    // 12 种小队
    "野蛮人弓箭手小队": "mgxd.png", "巨人法师小队": "jfxd.png", "炸弹人小队": "zdxd.png", "亡灵小队": "wlxd.png",
    "气球兵小队": "qqxd.png", "女巫戈仑小队": "wsxd.png", "野猪骑士小队": "yzxd.png", "掘地矿工小队": "kgxd.png",
    "天使小队": "tsxd.png", "皮卡泰坦小队": "ptxd.png", "飞龙小队": "flxd.png", "飞龙宝宝小队": "lbxd.png",
    // 19 种法术
    "雷电法术": "ld.png", "疗伤法术": "zl.png", "狂暴法术": "kb.png", "弹跳法术": "ttfs.png",
    "冰冻法术": "bd.png", "镜像法术": "jx.png", "隐形法术": "yx.png", "回溯法术": "hs.png",
    "复苏法术": "fh.png", "图腾法术": "tutengfs.png", "英勇法术": "yy.png", "毒药法术": "dy.png",
    "地震法术": "dz.png", "急速法术": "js.png", "骷髅法术": "kl.png", "蝙蝠法术": "bf.png",
    "蔓生法术": "ms.png", "冰障法术": "bzfs.png", "愤怒法术": "fnfs.png",
    // 9 种攻城机器
    "攻城战车": "zc.png", "攻城飞艇": "ft.png", "攻城气球": "zq.png", "攻城训练营": "zy.png",
    "攻城滚木车": "gm.png", "攻城烈焰车": "lyzc.png", "攻城钻机": "zj.png", "部队发射器": "bdfsq.png",
    "空中战车": "kzzc.png"
  };

  const UNIT_HOUSING_SPACE = {
    // 32 种普通兵种
    "野蛮人": 1, "弓箭手": 1, "巨人": 5, "哥布林": 1, "炸弹人": 2, "气球兵": 5, "法师": 4, "天使": 14,
    "飞龙": 20, "皮卡超人": 25, "飞龙宝宝": 10, "掘地矿工": 6, "雷龙": 30, "大雪怪": 18, "飞龙骑士": 25,
    "雷电泰坦": 32, "根蔓骑士": 20, "巨矛投手": 16, "陨石戈仑": 40,
    "亡灵": 2, "野猪骑士": 5, "瓦基丽武神": 8, "戈仑石人": 30,
    "女巫": 12, "熔岩猎犬": 30, "巨石投手": 6, "戈仑冰人": 15, "英雄猎手": 6, "学徒守卫": 20,
    "德鲁伊": 16, "熔炉": 18, "废墟女巫": 26,
    // 17 种超级兵种
    "超级野蛮人": 5, "超级弓箭手": 12, "超级巨人": 10, "隐秘哥布林": 3, "超级炸弹人": 8,
    "火箭气球兵": 8, "超级法师": 10, "超级飞龙": 40, "地狱飞龙": 15, "超级亡灵": 12,
    "超级瓦基丽武神": 20, "超级女巫": 40, "寒冰猎犬": 40, "超级巨石投手": 30,
    "超级矿工": 24, "超级野猪骑士": 12, "超级大雪怪": 40,
    // 12 种小队
    "野蛮人弓箭手小队": 15, "巨人法师小队": 25, "炸弹人小队": 8, "亡灵小队": 12,
    "气球兵小队": 16, "女巫戈仑小队": 55, "野猪骑士小队": 45, "掘地矿工小队": 36,
    "天使小队": 42, "皮卡泰坦小队": 57, "飞龙小队": 40, "飞龙宝宝小队": 20,
    // 19 种法术
    "雷电法术": 1, "疗伤法术": 2, "狂暴法术": 2, "弹跳法术": 2, "冰冻法术": 1, "镜像法术": 3,
    "隐形法术": 1, "回溯法术": 2, "复苏法术": 1, "图腾法术": 1, "英勇法术": 1,
    "毒药法术": 1, "地震法术": 1, "急速法术": 1, "骷髅法术": 1, "蝙蝠法术": 1, "蔓生法术": 2,
    "冰障法术": 1, "愤怒法术": 1,
    // 9 种攻城机器
    "攻城战车": 1, "攻城飞艇": 1, "攻城气球": 1, "攻城训练营": 1,
    "攻城滚木车": 1, "攻城烈焰车": 1, "攻城钻机": 1, "部队发射器": 1, "空中战车": 1
  };

  function canonicalizeUnitName(raw) {
    return UNIT_ALIAS_MAP[raw] || raw;
  }

  function normalizeUnitMap(mapObj) {
    if (!mapObj || typeof mapObj !== "object" || Array.isArray(mapObj)) return {};
    const out = {};
    Object.keys(mapObj).forEach((rawKey) => {
      const cnt = Number(mapObj[rawKey] || 0);
      if (cnt <= 0) return;
      const canon = canonicalizeUnitName(rawKey);
      if (canon) {
        out[canon] = Math.max(out[canon] || 0, cnt);
      }
    });
    return out;
  }

  function normalizeUnitList(list) {
    if (!Array.isArray(list)) return [];
    const out = [];
    list.forEach((raw) => {
      const canon = canonicalizeUnitName(raw);
      if (canon && !out.includes(canon)) {
        out.push(canon);
      }
    });
    return out;
  }

  function calcMapHousingSpace(mapObj) {
    if (!mapObj || typeof mapObj !== "object") return 0;
    return Object.keys(mapObj).reduce((sum, name) => {
      const count = Number(mapObj[name]) || 0;
      const space = UNIT_HOUSING_SPACE[canonicalizeUnitName(name)] || 0;
      return sum + (count > 0 ? count * space : 0);
    }, 0);
  }

  const BUILDING_WHITELIST_CATALOG = {
    heroes: ["野蛮人之王", "弓箭女皇", "大守护者", "飞盾战神", "亡灵王子", "巨龙公爵"],
    resource_military: [
      "大本营", "英雄殿堂", "部落城堡", "实验室", "战宠小屋", "铁匠铺",
      "训练营", "暗黑训练营", "小队训练营", "法术工厂", "暗黑法术工厂", "攻城机器工坊",
      "兵营", "建筑工人小屋", "帮手小屋", "精制台", "储金罐", "圣水瓶", "暗黑重油罐"
    ],
    defense_gearup: [
      "反击木", "烟花炮手塔", "复仇之塔", "超级法师塔", "复合机械塔",
      "火焰喷射器", "多人箭塔", "跳弹加农炮", "天鹰火炮", "巨石碑", "投石炮",
      "地狱之塔", "X连弩", "法术塔", "防空火箭", "法师塔", "空气炮",
      "特斯拉电磁塔", "迫击炮", "箭塔", "加农炮", "炸弹塔", "哨岗塔"
    ],
    traps_collectors: [
      "隐形炸弹", "巨型炸弹", "终极炸弹", "搜空地雷", "空中炸弹",
      "隐形弹簧", "骷髅陷阱", "飓风陷阱", "金矿", "圣水收集器", "暗黑重油钻井"
    ]
  };

  const LAB_WHITELIST_CATALOG = {
    troops: [...TROOP_CATALOG],
    spells: [...SPELL_CATALOG],
    siege: [...SIEGE_CATALOG],
    raid_squad: [...SQUAD_CATALOG]
  };

  const PET_CATALOG = ["莱希", "闪枭", "大牦", "独角", "冰牙", "地兽", "猛蜥", "凤凰", "灵狐", "愤怒水母", "阿啾", "贪婪渡鸦"];

  const PET_ALIAS_MAP = {
    "啊啾": "阿啾",
    "水母": "愤怒水母",
    "渡鸦": "贪婪渡鸦"
  };

  function normalizePetWhitelist(list) {
    if (!Array.isArray(list)) return [];
    const out = [];
    list.forEach((raw) => {
      const mapped = PET_ALIAS_MAP[raw] || raw;
      if (mapped && !out.includes(mapped)) {
        out.push(mapped);
      }
    });
    return out;
  }

  const PRIORITY_GROUPS = [
    { title: "英雄", items: BUILDING_WHITELIST_CATALOG.heroes },
    { title: "核心与军事建筑", items: BUILDING_WHITELIST_CATALOG.resource_military },
    { title: "防御塔与新防卫建筑", items: BUILDING_WHITELIST_CATALOG.defense_gearup },
    { title: "陷阱与采集器", items: BUILDING_WHITELIST_CATALOG.traps_collectors }
  ];

  const LAB_PRIORITY_GROUPS = [
    { title: "兵种", items: TROOP_CATALOG },
    { title: "法术", items: SPELL_CATALOG },
    { title: "攻城机器", items: SIEGE_CATALOG },
    { title: "小队", items: SQUAD_CATALOG }
  ];

  // =========================================================================
  // 默认挂机方案工厂
  // =========================================================================
  function createDefaultProfile(vmId) {
    const id = Number(vmId) || 0;
    const isVm0 = id === 0;
    const isVm1 = id === 1;

    const troops = {};
    TROOP_CATALOG.forEach((n) => { troops[n] = 0; });
    const superTroops = {};
    SUPER_TROOP_CATALOG.forEach((n) => { superTroops[n] = 0; });
    const squads = {};
    SQUAD_CATALOG.forEach((n) => { squads[n] = 0; });
    const spells = {};
    SPELL_CATALOG.forEach((n) => { spells[n] = 0; });
    const sieges = {};
    SIEGE_CATALOG.forEach((n) => { sieges[n] = 0; });

    if (isVm0) {
      troops["飞龙宝宝"] = 2;
      troops["雷龙"] = 11;
      spells["雷电法术"] = 11;
      sieges["攻城战车"] = 1;
    } else if (isVm1) {
      superTroops["超级飞龙"] = 7;
      spells["狂暴法术"] = 3;
      sieges["攻城战车"] = 1;
    } else {
      troops["飞龙宝宝"] = 2;
      troops["雷龙"] = 11;
      spells["雷电法术"] = 11;
      sieges["攻城战车"] = 1;
    }

    return {
      vm_id: id,
      vm_name: `${id + 1} 号机`,
      guard: {
        enabled: true,
        kick_wait_minutes: isVm1 ? 6 : 3,
        online_minutes: 180,
        rest_minutes: 10,
        freeze_restart_seconds: 120,
        popup_auto_close: true,
        auto_restart_on_crash: true
      },
      army: {
        use_player_army: false,
        clear_old_army_on_first_run: true,
        auto_claim_event_troops: true,
        troops,
        super_troops: superTroops,
        squads,
        spells,
        siege_machines: sieges
      },
      battle: {
        rounds_per_loop: 2,
        stop_on_gold_full: true,
        stop_on_elixir_full: true,
        stop_on_dark_full: true,
        min_gold: 150000,
        min_elixir: 150000,
        min_dark: 0,
        search_interval_sec: 2,
        max_searches_per_round: 150,
        cloud_timeout_sec: 100,
        cloud_pause_min: 80,
        dead_base_detect: true,
        force_attack_enabled: true,
        force_attack_multiplier: 1.5,
        deploy_strategy: "four_side_two_finger",
        deploy_heroes: true,
        deploy_spells: true,
        zap_collectors: true,
        early_return_remain_pct: 10,
        stagnation_sec: 15,
        stop_at_100_pct: true
      },
      ranked_war: {
        ranked_enabled: false,
        ranked_attacks_per_round: 2,
        war_attack_enabled: false,
        war_second_attack_bottom_up: true,
        war_auto_start: isVm1,
        war_donate_enabled: isVm0,
        war_donate_troops: { "熔炉": 1, "女巫": 2, "英雄猎手": 2 }
      },
      donate: {
        daily_donate_enabled: true,
        mode_switch_enabled: isVm0,
        switch_trigger: "schedule",
        schedule_donate_start: "08:00",
        schedule_donate_end: "22:00",
        resource_enter_donate_pct: 90,
        resource_exit_donate_pct: 30,
        donate_keep_upgrade_buildings: true,
        donate_keep_upgrade_lab: true,
        donate_keep_war_donate: true,
        donate_troops_whitelist: ["雷龙", "飞龙宝宝", "超级飞龙", "气球兵", "熔炉", "女巫", "英雄猎手"],
        donate_spells_whitelist: ["狂暴法术", "冰冻法术", "雷电法术", "毒药法术"]
      },
      upgrade: {
        upgrade_buildings_enabled: true,
        building_priority_list: ["大本营", "部落城堡", "实验室", "战宠小屋"],
        building_whitelists: {
          heroes: [],
          resource_military: [],
          defense_gearup: [],
          traps_collectors: []
        },
        building_supercharge: true,
        use_builder_potion: isVm1,
        lab_enabled: true,
        lab_priority_list: ["雷龙", "飞龙宝宝", "气球兵", "雷电法术", "狂暴法术", "攻城战车"],
        lab_whitelists: {
          troops: [],
          spells: [],
          siege: [],
          raid_squad: []
        },
        lab_assistant: true,
        use_research_potion: isVm1,
        pet_enabled: true,
        pet_whitelist: [...PET_CATALOG],
        use_pet_potion: true,
        wall_enabled: isVm0,
        wall_reserve_one_builder: true,
        wall_resource_threshold_pct: 90
      },
      daily: {
        collect_resources: true,
        collect_treasury: true,
        alchemist_auto_convert: true,
        capital_auto_raid: true,
        capital_claim_forge_donate: true,
        claim_weekly_free: true,
        claim_season_pass: true,
        claim_delegation: true,
        clan_contribution: true,
        clan_games_enabled: true,
        clan_games_target_points: 10000,
        clan_games_claim_rewards: true
      }
    };
  }

  function deepClone(obj) {
    return JSON.parse(JSON.stringify(obj));
  }

  const REPLACE_MAP_KEYS = new Set(["war_donate_troops", "troops", "spells", "siege_machines", "squads"]);

  function mergeProfile(base, incoming) {
    if (!incoming || typeof incoming !== "object") return base;
    const out = deepClone(base);
    function mergeObj(target, src) {
      Object.keys(src).forEach((k) => {
        const sv = src[k];
        if (sv === null || sv === undefined) return;
        if (Array.isArray(sv)) {
          target[k] = sv.slice();
        } else if (typeof sv === "object") {
          if (REPLACE_MAP_KEYS.has(k)) {
            target[k] = deepClone(sv);
            return;
          }
          if (!target[k] || typeof target[k] !== "object" || Array.isArray(target[k])) {
            target[k] = {};
          }
          mergeObj(target[k], sv);
        } else {
          target[k] = sv;
        }
      });
    }
    mergeObj(out, incoming);
    if (out.army) {
      out.army.troops = normalizeUnitMap(out.army.troops);
      out.army.squads = normalizeUnitMap(out.army.squads);
      out.army.spells = normalizeUnitMap(out.army.spells);
      out.army.siege_machines = normalizeUnitMap(out.army.siege_machines);
      if (Array.isArray(out.army.super_troops)) {
        out.army.super_troops = normalizeUnitList(out.army.super_troops);
      } else {
        out.army.super_troops = normalizeUnitMap(out.army.super_troops);
      }
    }
    if (out.ranked_war) {
      out.ranked_war.war_donate_troops = normalizeUnitMap(out.ranked_war.war_donate_troops);
    }
    if (out.donate) {
      out.donate.donate_troops_whitelist = normalizeUnitList(out.donate.donate_troops_whitelist);
      out.donate.donate_spells_whitelist = normalizeUnitList(out.donate.donate_spells_whitelist);
    }
    if (out.upgrade) {
      if (Array.isArray(out.upgrade.pet_whitelist)) {
        out.upgrade.pet_whitelist = normalizePetWhitelist(out.upgrade.pet_whitelist);
      }
      if (out.upgrade.lab_whitelists) {
        ["troops", "spells", "siege"].forEach((lk) => {
          if (Array.isArray(out.upgrade.lab_whitelists[lk])) {
            out.upgrade.lab_whitelists[lk] = normalizeUnitList(out.upgrade.lab_whitelists[lk]);
          }
        });
      }
    }
    return out;
  }

  // =========================================================================
  // 全局应用状态
  // =========================================================================
  const state = {
    activeVm: 0,
    activeTab: "overview",
    activeModule: "guard",
    overview: {
      host: { cpu_pct: 0, rss_mb: 0 },
      vms: [0, 1, 2].map((id) => ({
        id,
        name: `${id + 1} 号机`,
        vm_running: false,
        bot_running: false,
        bot_paused: false,
        account_name: "",
        account_xp: 0,
        status_text: "待机中",
        mode_text: "正常模式",
        stats: { gold: 0, elixir: 0, dark: 0, donated: 0, battles: 0, wins: 0 },
        profile_summary: "等待读取方案"
      }))
    },
    profiles: {
      0: createDefaultProfile(0),
      1: createDefaultProfile(1),
      2: createDefaultProfile(2)
    },
    savedProfiles: {
      0: createDefaultProfile(0),
      1: createDefaultProfile(1),
      2: createDefaultProfile(2)
    },
    profileLoaded: { 0: false, 1: false, 2: false },
    logs: [],
    logFilterVm: "all",
    logFilterLevel: "all",
    unreadAlertCount: 0,
    vms: [],
    templates: [],
    vision: {
      vm: 0,
      img: null,
      width: 0,
      height: 0,
      dragging: false,
      startX: 0,
      startY: 0,
      selection: null,
      ocrLines: [],
      matches: []
    },
    vmLastLog: {},
    sseConnected: false,
    sseSource: null,
    prioSearch: {},
    dragState: { path: null, index: -1 },
    accounts: { accounts: {}, vm_bindings: {} }
  };

  // =========================================================================
  // 通用工具与 API 封装
  // =========================================================================
  function escapeHtml(str) {
    return String(str == null ? "" : str)
      .replace(/&/g, "&amp;")
      .replace(/</g, "&lt;")
      .replace(/>/g, "&gt;")
      .replace(/"/g, "&quot;")
      .replace(/'/g, "&#39;");
  }

  function formatRes(num) {
    const n = Number(num) || 0;
    if (n >= 100000000) return `${(n / 100000000).toFixed(2)}亿`;
    if (n >= 10000) return `${(n / 10000).toFixed(1)}万`;
    return n.toLocaleString("zh-CN");
  }

  function vmLabel(id) {
    const vm = state.overview.vms.find((v) => Number(v.id) === Number(id));
    return vm && vm.name ? vm.name : `${Number(id) + 1} 号机`;
  }

  function showToast(message, type = "ok") {
    const stack = document.getElementById("toast-stack");
    if (!stack) return;
    const el = document.createElement("div");
    el.className = `toast ${type}`;
    el.textContent = message;
    stack.appendChild(el);
    setTimeout(() => {
      el.style.opacity = "0";
      el.style.transition = "opacity 0.25s ease";
      setTimeout(() => el.remove(), 260);
    }, 3200);
  }

  async function apiRequest(url, options = {}) {
    const resp = await fetch(url, {
      headers: { "Content-Type": "application/json", ...(options.headers || {}) },
      ...options
    });
    const text = await resp.text();
    let data = {};
    if (text) {
      try {
        data = JSON.parse(text);
      } catch {
        data = { raw: text };
      }
    }
    if (!resp.ok) {
      const msg = data.error || data.message || `请求失败（${resp.status}）`;
      throw new Error(msg);
    }
    return data;
  }

  function apiGet(url) { return apiRequest(url, { method: "GET" }); }
  function apiPost(url, body) {
    return apiRequest(url, {
      method: "POST",
      body: body !== undefined ? JSON.stringify(body) : undefined
    });
  }
  function apiPut(url, body) {
    return apiRequest(url, {
      method: "PUT",
      body: JSON.stringify(body)
    });
  }
  function apiDelete(url) { return apiRequest(url, { method: "DELETE" }); }

  function getByPath(obj, path) {
    return path.split(".").reduce((acc, k) => (acc && acc[k] !== undefined ? acc[k] : undefined), obj);
  }

  function setByPath(obj, path, value) {
    const parts = path.split(".");
    let cur = obj;
    for (let i = 0; i < parts.length - 1; i++) {
      const k = parts[i];
      if (!cur[k] || typeof cur[k] !== "object") cur[k] = {};
      cur = cur[k];
    }
    cur[parts[parts.length - 1]] = value;
  }

  function isSameValue(a, b) {
    if (Array.isArray(a) || Array.isArray(b)) {
      const aa = Array.isArray(a) ? a : [];
      const bb = Array.isArray(b) ? b : [];
      return JSON.stringify(aa) === JSON.stringify(bb);
    }
    if (typeof a === "object" && a !== null && typeof b === "object" && b !== null) {
      return JSON.stringify(a) === JSON.stringify(b);
    }
    return a === b;
  }

  function countDiffFields(cur, saved) {
    if (cur === saved) return 0;
    if (cur == null || saved == null || typeof cur !== typeof saved) return 1;
    if (Array.isArray(cur) || Array.isArray(saved)) {
      return isSameValue(cur, saved) ? 0 : 1;
    }
    if (typeof cur === "object") {
      const keys = new Set([...Object.keys(cur), ...Object.keys(saved)]);
      let total = 0;
      keys.forEach((k) => {
        total += countDiffFields(cur[k], saved[k]);
      });
      return total;
    }
    return cur === saved ? 0 : 1;
  }

  // =========================================================================
  // 顶部栏、三机队列卡片与工作台头部同步
  // =========================================================================
  function renderHostHud() {
    const cpuEl = document.getElementById("host-cpu");
    const memEl = document.getElementById("host-mem");
    if (cpuEl) cpuEl.textContent = `${(Number(state.overview.host.cpu_pct) || 0).toFixed(1)}%`;
    if (memEl) memEl.textContent = `${Math.round(Number(state.overview.host.rss_mb) || 0)} MB`;
  }

  function renderSseBadge() {
    const pill = document.getElementById("sse-status");
    const text = document.getElementById("sse-status-text");
    if (!pill || !text) return;
    if (state.sseConnected) {
      pill.classList.remove("disconnected");
      text.textContent = "实时同步中";
    } else {
      pill.classList.add("disconnected");
      text.textContent = "正在重连";
    }
  }

  function getStatusClass(vm) {
    if (vm.bot_running && vm.bot_paused) return "paused";
    if (vm.bot_running) return "online";
    if (vm.vm_running) return "warn";
    return "offline";
  }

  function getStatusLabel(vm) {
    if (vm.bot_running && vm.bot_paused) return "已暂停";
    if (vm.bot_running) return vm.status_text || "挂机中";
    if (vm.vm_running) return vm.status_text || "已就绪";
    return "未启动";
  }

  function isDonateMode(modeText) {
    return String(modeText || "").includes("捐兵");
  }

  const TASK_ICON_SVGS = {
    battle: `<svg width="28" height="28" viewBox="0 0 28 28" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M6 22l5-5m-3-1l2 2M22 6l-11 11"/><path d="M18 5h5v5"/><path d="M22 22l-5-5m3-1l-2 2M6 6l11 11"/><path d="M10 5H5v5"/></svg>`,
    army: `<svg width="28" height="28" viewBox="0 0 28 28" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M14 3l9 4v6c0 5.6-3.8 10.2-9 12-5.2-1.8-9-6.4-9-12V7l9-4z"/><path d="M10 13l4-4 4 4M10 18l4-4 4 4"/></svg>`,
    donate: `<svg width="28" height="28" viewBox="0 0 28 28" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><polygon points="14,3 23,9 23,19 14,25 5,19 5,9"/><path d="M14 9v10M10 13l4-4 4 4"/></svg>`,
    upgrade: `<svg width="28" height="28" viewBox="0 0 28 28" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M15 5l8 8-3 3-8-8 3-3z"/><path d="M13 11L5 19l4 4 8-8"/><path d="M6 7h4M8 5v4"/></svg>`,
    collect: `<svg width="28" height="28" viewBox="0 0 28 28" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><polygon points="9,5 19,5 24,11 14,23 4,11"/><path d="M4 11h20M9 5l3 6 2 12 2-12 3-6"/></svg>`,
    guard: `<svg width="28" height="28" viewBox="0 0 28 28" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><circle cx="14" cy="14" r="9"/><circle cx="14" cy="14" r="4"/><path d="M14 2v3M14 23v3M2 14h3M23 14h3"/></svg>`,
    paused: `<svg width="28" height="28" viewBox="0 0 28 28" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><polygon points="9,4 19,4 24,9 24,19 19,24 9,24 4,19 4,9"/><path d="M11 10v8M17 10v8"/></svg>`,
    offline: `<svg width="28" height="28" viewBox="0 0 28 28" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M9.5 7.5a8 8 0 1 0 9 0"/><path d="M14 4v9"/></svg>`,
    ready: `<svg width="28" height="28" viewBox="0 0 28 28" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><polygon points="14,3 23.5,8.5 23.5,19.5 14,25 4.5,19.5 4.5,8.5"/><polygon points="11,10 19,14 11,18"/></svg>`
  };

  const OVERVIEW_PIPELINE_STAGES = [
    { stage: "guard", label: "保活" },
    { stage: "collect", label: "采集" },
    { stage: "army", label: "造兵" },
    { stage: "donate", label: "捐兵" },
    { stage: "battle", label: "对战" },
    { stage: "upgrade", label: "养成" }
  ];

  const STAT_TILE_DEFS = [
    {
      cls: "stat-gold",
      role: "stat-gold",
      label: "今日金币",
      svg: `<svg width="13" height="13" viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"><circle cx="8" cy="8" r="5.5"/><path d="M8 5v6M6 7h4"/></svg>`
    },
    {
      cls: "stat-elixir",
      role: "stat-elixir",
      label: "今日圣水",
      svg: `<svg width="13" height="13" viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"><path d="M8 2.2C6 5.2 4 7.5 4 10a4 4 0 0 0 8 0c0-2.5-2-4.8-4-7.8z"/></svg>`
    },
    {
      cls: "stat-dark",
      role: "stat-dark",
      label: "今日黑油",
      svg: `<svg width="13" height="13" viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"><polygon points="8,2 13,6.5 11,13.5 5,13.5 3,6.5"/></svg>`
    },
    {
      cls: "stat-donate",
      role: "stat-donated",
      label: "今日捐兵",
      svg: `<svg width="13" height="13" viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"><path d="M8 13V3M4.5 6.5L8 3l3.5 3.5"/></svg>`
    }
  ];

  function classifyVmTask(vm) {
    const vmRunning = Boolean(vm && vm.vm_running);
    const botRunning = Boolean(vm && vm.bot_running);
    const botPaused = Boolean(vm && vm.bot_paused);
    const statusText = String((vm && vm.status_text) || "").trim();
    const profileSummary = String((vm && vm.profile_summary) || "").trim();

    if (!vmRunning) {
      return {
        state: "offline",
        tone: "idle",
        category: "设备离线",
        stage: "",
        title: "模拟器未启动",
        desc: "请先在模拟器管理页启动设备，或点击启动挂机自动拉起",
        liveLabel: "离线",
        iconSvg: TASK_ICON_SVGS.offline
      };
    }

    if (!botRunning) {
      return {
        state: "ready",
        tone: "idle",
        category: "待机就绪",
        stage: "",
        title: "等待启动挂机",
        desc: profileSummary || "模拟器已运行，随时可启动自动挂机",
        liveLabel: "已就绪",
        iconSvg: TASK_ICON_SVGS.ready
      };
    }

    if (botPaused) {
      return {
        state: "paused",
        tone: "paused",
        category: "任务暂停",
        stage: "",
        title: "挂机已暂停",
        desc: "任务进度已保留，点击「继续」恢复执行",
        liveLabel: "已暂停",
        iconSvg: TASK_ICON_SVGS.paused
      };
    }

    const title = statusText || "挂机中";
    if (!/部落战捐兵/.test(statusText) && /(搜鱼|战斗|排位|部落战|飘云|进攻)/.test(statusText)) {
      return {
        state: "running",
        tone: "battle",
        category: "打鱼与对战",
        stage: "battle",
        title,
        desc: "正在执行搜鱼匹配与自动进攻，实时追踪战果收益",
        liveLabel: "执行中",
        iconSvg: TASK_ICON_SVGS.battle
      };
    }
    if (/(造兵|军队)/.test(statusText)) {
      return {
        state: "running",
        tone: "army",
        category: "军队整备",
        stage: "army",
        title,
        desc: "正在按当前方案检查并补充部队、法术与攻城机器",
        liveLabel: "执行中",
        iconSvg: TASK_ICON_SVGS.army
      };
    }
    if (/捐兵/.test(statusText)) {
      return {
        state: "running",
        tone: "donate",
        category: "部落捐兵",
        stage: "donate",
        title,
        desc: "正在巡检部落请求并按白名单自动支援兵力与法术",
        liveLabel: "执行中",
        iconSvg: TASK_ICON_SVGS.donate
      };
    }
    if (/(升级|建筑|实验室|战宠|刷墙|研究)/.test(statusText)) {
      return {
        state: "running",
        tone: "upgrade",
        category: "村庄养成",
        stage: "upgrade",
        title,
        desc: "正在依据优先级自动升级建筑、科技研究、战宠或城墙",
        liveLabel: "执行中",
        iconSvg: TASK_ICON_SVGS.upgrade
      };
    }
    if (/(采集|宝库|炼金|都城|奖励|竞赛)/.test(statusText)) {
      return {
        state: "running",
        tone: "collect",
        category: "日常与采集",
        stage: "collect",
        title,
        desc: "正在处理资源采集、宝库领取、都城与日常活动任务",
        liveLabel: "执行中",
        iconSvg: TASK_ICON_SVGS.collect
      };
    }
    if (/(重启|加载|等待|黑屏|顶号|维护|断线|休息|启动模拟器|保活)/.test(statusText)) {
      return {
        state: "running",
        tone: "guard",
        category: "保活与恢复",
        stage: "guard",
        title,
        desc: "正在守护在线状态与进程稳定，自动处理异常恢复",
        liveLabel: "执行中",
        iconSvg: TASK_ICON_SVGS.guard
      };
    }
    return {
      state: "running",
      tone: "guard",
      category: "循环巡检",
      stage: "guard",
      title,
      desc: profileSummary || "正在按挂机方案依次巡检各项任务状态",
      liveLabel: "执行中",
      iconSvg: TASK_ICON_SVGS.guard
    };
  }

  function formatAccountBadgeText(vm) {
    const acc = String((vm && vm.account_name) || "").trim();
    if (!acc) return "";
    const xp = Number(vm && vm.account_xp) || 0;
    return xp > 0 ? `${acc} Lv.${xp}` : acc;
  }

  function formatTickerTime(ts) {
    const raw = String(ts || "").trim();
    if (!raw) return "";
    const m = raw.match(/(?:T|\s)(\d{2}:\d{2}:\d{2})/);
    if (m) return m[1];
    if (/^\d{2}:\d{2}:\d{2}/.test(raw)) return raw.slice(0, 8);
    return raw;
  }

  function renderFleetCards() {
    const grid = document.getElementById("fleet-grid");
    if (!grid) return;

    const vms = state.overview.vms || [];
    const counter = document.getElementById("fleet-counter");
    if (counter) {
      const runningBots = vms.filter((v) => v.bot_running).length;
      counter.textContent = `${runningBots} / ${vms.length} 挂机中`;
    }

    grid.innerHTML = vms.map((vm) => {
      const selected = Number(vm.id) === Number(state.activeVm);
      const stClass = getStatusClass(vm);
      const stText = getStatusLabel(vm);
      const modeText = vm.mode_text || "正常模式";
      const modeCls = isDonateMode(modeText) ? "donate" : "normal";
      const task = classifyVmTask(vm);
      const accText = formatAccountBadgeText(vm);
      const subText = accText || vm.profile_summary || "常规挂机方案";
      const taskStripText = task.state === "running" ? `当前：${task.title}` : task.title;

      return `
        <article class="vm-card ${selected ? "selected" : ""}" data-select-vm="${vm.id}">
          <div class="vm-card-top">
            <div class="vm-card-id">
              <div class="vm-index-hex">#${Number(vm.id) + 1}</div>
              <div>
                <div class="vm-name">${escapeHtml(vm.name || `${Number(vm.id) + 1} 号机`)}</div>
                <div class="vm-sub">${escapeHtml(subText)}</div>
              </div>
            </div>
            <span class="status-chip ${stClass}">${escapeHtml(stText)}</span>
          </div>

          <div class="vm-card-task-strip">
            <span class="vm-task-dot ${task.tone}"></span>
            <span class="vm-task-now">${escapeHtml(taskStripText)}</span>
            <span class="mode-badge ${modeCls}">${escapeHtml(modeText)}</span>
          </div>

          <div class="vm-card-actions">
            <button class="coc-btn ${vm.bot_running ? "coc-btn-danger" : "coc-btn-cyan"} compact"
              type="button" data-toggle-bot="${vm.id}" data-running="${vm.bot_running ? "1" : "0"}">
              ${vm.bot_running ? "停止" : "启动"}
            </button>
            <button class="coc-btn ${vm.bot_paused ? "coc-btn-emerald" : "coc-btn-amber"} compact"
              type="button" data-pause-bot="${vm.id}" data-paused="${vm.bot_paused ? "1" : "0"}"
              ${vm.bot_running ? "" : "disabled"}>
              ${vm.bot_paused ? "继续" : "暂停"}
            </button>
            <button class="coc-btn ${selected ? "coc-btn-blue" : "coc-btn-light"} compact"
              type="button" data-jump-profile="${vm.id}">
              方案
            </button>
          </div>
        </article>
      `;
    }).join("");
  }

  function renderActiveVmBanner() {
    const vm = state.overview.vms.find((v) => Number(v.id) === Number(state.activeVm)) || state.overview.vms[0];
    if (!vm) return;

    const crystal = document.getElementById("active-vm-crystal");
    const title = document.getElementById("active-vm-title");
    const statusChip = document.getElementById("active-vm-status");
    const modeBadge = document.getElementById("active-vm-mode");
    const meta = document.getElementById("active-vm-meta");
    const select = document.getElementById("quick-vm-select");
    const toggleBtn = document.getElementById("btn-active-toggle");
    const pauseBtn = document.getElementById("btn-active-pause");

    if (crystal) {
      crystal.classList.toggle("offline", !vm.bot_running);
      crystal.classList.toggle("paused", Boolean(vm.bot_running && vm.bot_paused));
    }
    if (title) title.textContent = vm.name || `${Number(vm.id) + 1} 号机`;
    if (statusChip) {
      statusChip.className = `status-chip ${getStatusClass(vm)}`;
      statusChip.textContent = getStatusLabel(vm);
    }
    if (modeBadge) {
      const modeText = vm.mode_text || "正常模式";
      modeBadge.className = `mode-badge ${isDonateMode(modeText) ? "donate" : "normal"}`;
      modeBadge.textContent = modeText;
    }
    if (meta) {
      const stats = vm.stats || {};
      const accPrefix = vm.account_name
        ? `当前账号：${vm.account_name}${Number(vm.account_xp) > 0 ? ` (Lv.${Number(vm.account_xp)})` : ""} · `
        : "";
      meta.textContent = `${accPrefix}今日战绩：进攻 ${Number(stats.battles || 0)} 场 · 胜利 ${Number(stats.wins || 0)} 场 · 捐兵 ${Number(stats.donated || 0)} 单位`;
    }
    if (select) {
      select.innerHTML = state.overview.vms.map((v) =>
        `<option value="${v.id}" ${Number(v.id) === Number(state.activeVm) ? "selected" : ""}>${escapeHtml(v.name || `${Number(v.id) + 1} 号机`)}</option>`
      ).join("");
    }
    if (pauseBtn) {
      pauseBtn.disabled = !vm.bot_running;
      pauseBtn.className = `coc-btn ${vm.bot_paused ? "coc-btn-emerald" : "coc-btn-amber"} compact`;
      pauseBtn.textContent = vm.bot_paused ? "继续" : "暂停";
    }
    if (toggleBtn) {
      toggleBtn.className = `coc-btn ${vm.bot_running ? "coc-btn-danger" : "coc-btn-cyan"} compact`;
      toggleBtn.textContent = vm.bot_running ? "停止挂机" : "启动挂机";
    }
  }

  function selectActiveVm(vmId) {
    const id = Number(vmId);
    if (Number.isNaN(id)) return;
    state.activeVm = id;
    renderFleetCards();
    renderActiveVmBanner();
    if (state.activeTab === "overview") {
      renderOverviewCards();
    } else if (state.activeTab === "profile") {
      ensureProfileLoaded(id).then(() => renderProfileEditor());
    } else if (state.activeTab === "vision") {
      const visSel = document.getElementById("vision-vm-select");
      if (visSel) visSel.value = String(id);
      state.vision.vm = id;
    }
    updateSaveDock();
  }

  async function toggleBot(vmId, currentlyRunning) {
    const id = Number(vmId);
    try {
      if (currentlyRunning) {
        await apiPost(`/api/bot/${id}/stop`);
        showToast(`${vmLabel(id)} 已停止挂机`, "ok");
      } else {
        await apiPost(`/api/bot/${id}/start`);
        showToast(`${vmLabel(id)} 已启动挂机`, "ok");
      }
      await loadOverview();
    } catch (err) {
      showToast(err.message || "操作失败", "err");
    }
  }

  async function togglePauseBot(vmId, currentlyPaused) {
    const id = Number(vmId);
    try {
      if (currentlyPaused) {
        await apiPost(`/api/bot/${id}/resume`);
        showToast(`${vmLabel(id)} 已继续挂机`, "ok");
      } else {
        await apiPost(`/api/bot/${id}/pause`);
        showToast(`${vmLabel(id)} 已暂停挂机`, "ok");
      }
      await loadOverview();
    } catch (err) {
      showToast(err.message || "暂停/继续操作失败", "err");
    }
  }

  // =========================================================================
  // Tab 1: 实时总览（三机当前任务指令台）
  // =========================================================================
  function renderOverviewCards() {
    const grid = document.getElementById("live-preview-grid");
    if (!grid) return;

    const vms = state.overview.vms || [];
    const existingCards = Array.from(grid.querySelectorAll(".live-vm-card"));
    const sameOrder = existingCards.length === vms.length &&
      existingCards.every((el, idx) => Number(el.dataset.overviewVm) === Number(vms[idx].id));

    if (!sameOrder) {
      const pipelineHtml = OVERVIEW_PIPELINE_STAGES.map((s) =>
        `<span class="pipe-step" data-stage="${s.stage}">${s.label}</span>`
      ).join("");
      const statsHtml = STAT_TILE_DEFS.map((tile) => `
        <div class="live-stat-cell ${tile.cls}">
          <div class="stat-cell-head">${tile.svg}<span>${tile.label}</span></div>
          <strong data-role="${tile.role}"></strong>
        </div>
      `).join("");

      grid.innerHTML = vms.map((vm) => `
        <div class="live-vm-card" data-overview-vm="${vm.id}" data-state="offline" data-tone="idle">
          <div class="live-vm-head" data-select-vm="${vm.id}">
            <div class="live-vm-title">
              <span class="crystal-dot"></span>
              <span data-role="vm-name"></span>
              <span class="vm-acc-tag" data-role="vm-account" style="display:none;"></span>
            </div>
            <div class="live-vm-badges">
              <span class="mode-badge" data-role="mode-badge"></span>
              <span class="status-chip" data-role="status-chip"></span>
            </div>
          </div>

          <div class="task-stage-panel" data-select-vm="${vm.id}">
            <div class="task-stage-bg"></div>
            <div class="task-stage-main">
              <div class="task-emblem-wrap">
                <div class="task-pulse-ring"></div>
                <div class="task-emblem" data-role="task-icon"></div>
              </div>
              <div class="task-stage-copy">
                <div class="task-stage-eyebrow">
                  <span class="task-cat-pill" data-role="task-category"></span>
                  <span class="task-live-state" data-role="task-live-state"></span>
                </div>
                <div class="task-current-title" data-role="task-title"></div>
                <div class="task-current-sub" data-role="task-desc"></div>
              </div>
            </div>
            <div class="task-pipeline" data-role="task-pipeline">${pipelineHtml}</div>
            <div class="task-ticker">
              <span class="task-ticker-label">最新动态</span>
              <span class="task-ticker-text" data-role="task-ticker-text"></span>
              <span class="task-ticker-time" data-role="task-ticker-time"></span>
            </div>
          </div>

          <div class="live-vm-stats">${statsHtml}</div>

          <div class="live-vm-footer">
            <span class="live-vm-submeta" data-role="submeta"></span>
            <div class="live-vm-btns">
              <button class="coc-btn coc-btn-light compact" type="button" data-jump-profile="${vm.id}">方案</button>
              <button class="coc-btn compact" type="button" data-pause-bot="${vm.id}"></button>
              <button class="coc-btn compact" type="button" data-toggle-bot="${vm.id}"></button>
            </div>
          </div>
        </div>
      `).join("");
    }

    vms.forEach((vm) => {
      const card = grid.querySelector(`.live-vm-card[data-overview-vm="${vm.id}"]`);
      if (!card) return;

      const isFocus = Number(vm.id) === Number(state.activeVm);
      const stClass = getStatusClass(vm);
      const stText = getStatusLabel(vm);
      const modeText = vm.mode_text || "正常模式";
      const modeCls = isDonateMode(modeText) ? "donate" : "normal";
      const stats = vm.stats || {};
      const task = classifyVmTask(vm);
      const accText = formatAccountBadgeText(vm);
      const lastLog = state.vmLastLog[Number(vm.id)];

      card.classList.toggle("active-focus", isFocus);
      card.dataset.state = task.state;
      card.dataset.tone = task.tone;

      const nameEl = card.querySelector('[data-role="vm-name"]');
      if (nameEl) nameEl.textContent = vm.name || `${Number(vm.id) + 1} 号机`;

      const accEl = card.querySelector('[data-role="vm-account"]');
      if (accEl) {
        accEl.textContent = accText;
        accEl.style.display = accText ? "" : "none";
      }

      const modeEl = card.querySelector('[data-role="mode-badge"]');
      if (modeEl) {
        modeEl.className = `mode-badge ${modeCls}`;
        modeEl.textContent = modeText;
      }
      const statusEl = card.querySelector('[data-role="status-chip"]');
      if (statusEl) {
        statusEl.className = `status-chip ${stClass}`;
        statusEl.textContent = stText;
      }

      const iconEl = card.querySelector('[data-role="task-icon"]');
      if (iconEl) {
        const iconKey = `${task.tone}:${task.state}`;
        if (iconEl.dataset.iconKey !== iconKey) {
          iconEl.dataset.iconKey = iconKey;
          iconEl.innerHTML = task.iconSvg;
        }
      }

      const catEl = card.querySelector('[data-role="task-category"]');
      if (catEl) catEl.textContent = task.category;

      const liveEl = card.querySelector('[data-role="task-live-state"]');
      if (liveEl) liveEl.textContent = task.liveLabel;

      const titleEl = card.querySelector('[data-role="task-title"]');
      if (titleEl) titleEl.textContent = task.title;

      const descEl = card.querySelector('[data-role="task-desc"]');
      if (descEl) descEl.textContent = task.desc;

      const pipeEl = card.querySelector('[data-role="task-pipeline"]');
      if (pipeEl) {
        pipeEl.querySelectorAll(".pipe-step").forEach((stepEl) => {
          stepEl.classList.toggle("active", Boolean(task.stage) && stepEl.dataset.stage === task.stage);
        });
      }

      const tickerTextEl = card.querySelector('[data-role="task-ticker-text"]');
      if (tickerTextEl) {
        let tickerText = "等待任务动态...";
        if (lastLog && (lastLog.message || lastLog.task)) {
          if (lastLog.task && lastLog.message) {
            tickerText = `${lastLog.task} · ${lastLog.message}`;
          } else {
            tickerText = String(lastLog.message || lastLog.task);
          }
        }
        tickerTextEl.textContent = tickerText;
      }

      const tickerTimeEl = card.querySelector('[data-role="task-ticker-time"]');
      if (tickerTimeEl) {
        const timeText = lastLog ? formatTickerTime(lastLog.ts) : "";
        tickerTimeEl.textContent = timeText;
        tickerTimeEl.style.display = timeText ? "" : "none";
      }

      const goldEl = card.querySelector('[data-role="stat-gold"]');
      if (goldEl) goldEl.textContent = formatRes(stats.gold);
      const elixirEl = card.querySelector('[data-role="stat-elixir"]');
      if (elixirEl) elixirEl.textContent = formatRes(stats.elixir);
      const darkEl = card.querySelector('[data-role="stat-dark"]');
      if (darkEl) darkEl.textContent = formatRes(stats.dark);
      const donatedEl = card.querySelector('[data-role="stat-donated"]');
      if (donatedEl) donatedEl.textContent = String(Number(stats.donated || 0));

      const subEl = card.querySelector('[data-role="submeta"]');
      if (subEl) {
        const metaParts = [
          `进攻 ${Number(stats.battles || 0)}`,
          `胜利 ${Number(stats.wins || 0)}`
        ];
        if (Number(stats.ranked_attacks || 0) > 0) {
          metaParts.push(`排位 ${Number(stats.ranked_attacks)}`);
        }
        if (Number(stats.war_attacks || 0) > 0) {
          metaParts.push(`部落战 ${Number(stats.war_attacks)}`);
        }
        subEl.textContent = metaParts.join(" · ");
      }

      const pauseBtn = card.querySelector("[data-pause-bot]");
      if (pauseBtn) {
        pauseBtn.className = `coc-btn ${vm.bot_paused ? "coc-btn-emerald" : "coc-btn-amber"} compact`;
        pauseBtn.dataset.paused = vm.bot_paused ? "1" : "0";
        pauseBtn.disabled = !vm.bot_running;
        pauseBtn.textContent = vm.bot_paused ? "继续" : "暂停";
      }
      const toggleBtn = card.querySelector("[data-toggle-bot]");
      if (toggleBtn) {
        toggleBtn.className = `coc-btn ${vm.bot_running ? "coc-btn-danger" : "coc-btn-cyan"} compact`;
        toggleBtn.dataset.running = vm.bot_running ? "1" : "0";
        toggleBtn.textContent = vm.bot_running ? "停止" : "启动";
      }
    });
  }

  function startOverviewPolling() {
    stopOverviewPolling();
    state.overviewDataTimer = setInterval(() => {
      if (state.activeTab === "overview" && !document.hidden) loadOverview();
    }, 3000);
  }

  function stopOverviewPolling() {
    if (state.overviewDataTimer) {
      clearInterval(state.overviewDataTimer);
      state.overviewDataTimer = null;
    }
  }

  // =========================================================================
  // Tab 2: 挂机方案（五大核心模块 + 一键互拷 + 悬浮保存条 + 备份恢复）
  // =========================================================================
  async function ensureProfileLoaded(vmId, force = false) {
    const id = Number(vmId);
    if (state.profileLoaded[id] && !force) return;
    try {
      const data = await apiGet(`/api/profile/${id}`);
      const raw = data && data.profile ? data.profile : data;
      const merged = mergeProfile(createDefaultProfile(id), raw);
      state.profiles[id] = deepClone(merged);
      state.savedProfiles[id] = deepClone(merged);
      state.profileLoaded[id] = true;
    } catch {
      // 保留本地默认模板，确保首次配置时仍可编辑与保存
      state.profileLoaded[id] = true;
    }
  }

  function updateSaveDock() {
    const id = state.activeVm;
    const dirtyCount = countDiffFields(state.profiles[id], state.savedProfiles[id]);
    const dock = document.getElementById("save-dock");
    const countEl = document.getElementById("dock-dirty-count");
    const targetEl = document.getElementById("dock-target-vm");
    const tabBadge = document.getElementById("tab-dirty-badge");

    if (tabBadge) {
      if (dirtyCount > 0) {
        tabBadge.textContent = String(dirtyCount);
        tabBadge.classList.remove("hidden");
      } else {
        tabBadge.classList.add("hidden");
      }
    }

    if (!dock) return;
    if (dirtyCount > 0 && state.activeTab === "profile") {
      dock.classList.remove("hidden");
      if (countEl) countEl.textContent = String(dirtyCount);
      if (targetEl) targetEl.textContent = `目标设备：${vmLabel(id)}`;
    } else {
      dock.classList.add("hidden");
    }
  }

  function renderFieldSwitch(path, label, profile, saved) {
    const val = Boolean(getByPath(profile, path));
    const dirty = Boolean(getByPath(saved, path)) !== val;
    return `
      <div class="field-row ${dirty ? "dirty" : ""}">
        <div class="field-label-wrap">
          <div class="field-label">${escapeHtml(label)}</div>
        </div>
        <div class="field-control">
          <label class="dragon-switch">
            <input type="checkbox" data-bind-bool="${escapeHtml(path)}" ${val ? "checked" : ""} />
            <span class="dragon-slider"></span>
          </label>
        </div>
      </div>
    `;
  }

  function renderFieldNumber(path, label, unit, profile, saved, opts = {}) {
    const val = Number(getByPath(profile, path) ?? 0);
    const sVal = Number(getByPath(saved, path) ?? 0);
    const dirty = val !== sVal;
    const min = opts.min !== undefined ? `min="${opts.min}"` : "";
    const max = opts.max !== undefined ? `max="${opts.max}"` : "";
    const step = opts.step !== undefined ? `step="${opts.step}"` : `step="1"`;
    return `
      <div class="field-row ${dirty ? "dirty" : ""}">
        <div class="field-label-wrap">
          <div class="field-label">${escapeHtml(label)}</div>
        </div>
        <div class="field-control">
          <input class="coc-input" type="number" ${min} ${max} ${step}
            data-bind-num="${escapeHtml(path)}" value="${val}" />
          ${unit ? `<span class="field-unit">${escapeHtml(unit)}</span>` : ""}
        </div>
      </div>
    `;
  }

  function renderFieldSelect(path, label, options, profile, saved) {
    const val = String(getByPath(profile, path) ?? "");
    const dirty = val !== String(getByPath(saved, path) ?? "");
    return `
      <div class="field-row ${dirty ? "dirty" : ""}">
        <div class="field-label-wrap">
          <div class="field-label">${escapeHtml(label)}</div>
        </div>
        <div class="field-control">
          <select class="coc-select" data-bind-str="${escapeHtml(path)}">
            ${options.map((opt) => `
              <option value="${escapeHtml(opt.value)}" ${opt.value === val ? "selected" : ""}>
                ${escapeHtml(opt.label)}
              </option>
            `).join("")}
          </select>
        </div>
      </div>
    `;
  }

  function renderChipGroup(path, title, catalog, profile, saved, dimmed = false) {
    const list = Array.isArray(getByPath(profile, path)) ? getByPath(profile, path) : [];
    const savedList = Array.isArray(getByPath(saved, path)) ? getByPath(saved, path) : [];
    const curSet = new Set(list);
    const savedSet = new Set(savedList);
    const allItems = [...new Set([...catalog, ...list])];

    return `
      <div class="chip-group-box ${dimmed ? "dimmed" : ""}">
        <div class="chip-group-head">
          <div class="chip-group-title">${escapeHtml(title)}（已选 ${list.length} 项）</div>
          <div class="chip-batch-actions">
            <button class="chip-batch-btn" type="button" data-chip-all="${escapeHtml(path)}" data-catalog="${escapeHtml(allItems.join("|"))}">全选</button>
            <button class="chip-batch-btn" type="button" data-chip-none="${escapeHtml(path)}">清空</button>
          </div>
        </div>
        <div class="toggle-chip-grid">
          ${allItems.map((item) => {
            const on = curSet.has(item);
            const wasOn = savedSet.has(item);
            const dirty = on !== wasOn;
            return `
              <button type="button" class="toggle-chip ${on ? "on" : ""} ${dirty ? "dirty" : ""}"
                data-toggle-chip="${escapeHtml(path)}" data-item="${escapeHtml(item)}">
                <span class="chip-gem"></span>
                <span>${escapeHtml(item)}</span>
              </button>
            `;
          }).join("")}
        </div>
      </div>
    `;
  }

  function renderSortableWhitelist(opts) {
    const {
      path,
      title,
      subtitle = "",
      groupsOrItems,
      profile,
      saved,
      dimmed = false,
      customPlaceholder = "输入自定义名称（如：反击木）",
      searchable = true
    } = opts;

    const list = Array.isArray(getByPath(profile, path)) ? [...getByPath(profile, path)] : [];
    const savedList = Array.isArray(getByPath(saved, path)) ? [...getByPath(saved, path)] : [];
    const dirty = !isSameValue(list, savedList);
    const rankMap = new Map();
    list.forEach((item, idx) => rankMap.set(item, idx + 1));

    const groups = Array.isArray(groupsOrItems) && groupsOrItems.length > 0 && typeof groupsOrItems[0] === "object"
      ? groupsOrItems
      : [{ title: "", items: Array.isArray(groupsOrItems) ? groupsOrItems : [] }];

    const allKnown = [];
    groups.forEach((g) => {
      (g.items || []).forEach((item) => {
        if (!allKnown.includes(item)) allKnown.push(item);
      });
    });
    const extraCustom = list.filter((item) => !allKnown.includes(item));
    const displayGroups = extraCustom.length > 0
      ? [...groups, { title: "自定义条目", items: extraCustom }]
      : groups;
    const allCatalogFlat = [...allKnown, ...extraCustom];
    const query = String(state.prioSearch[path] || "").trim().toLowerCase();

    return `
      <div class="prio-builder ${dimmed ? "dimmed" : ""} ${dirty ? "dirty" : ""}" data-prio-builder="${escapeHtml(path)}">
        <div class="prio-head">
          <div>
            <div class="prio-title">
              <span>${escapeHtml(title)}</span>
              <span class="prio-count-pill">已选 ${list.length} 项</span>
            </div>
            ${subtitle ? `<div class="prio-sub">${escapeHtml(subtitle)}</div>` : ""}
          </div>
          <div class="chip-batch-actions">
            <button class="chip-batch-btn" type="button" data-prio-all="${escapeHtml(path)}" data-catalog="${escapeHtml(allCatalogFlat.join("|"))}">全部加入</button>
            <button class="chip-batch-btn" type="button" data-prio-clear="${escapeHtml(path)}">清空队列</button>
          </div>
        </div>

        <div class="prio-queue-panel">
          <div class="prio-queue-label">
            <span>当前优先顺序（从左到右 #1 → #N 依次匹配，支持拖拽卡片调序）</span>
          </div>
          <div class="prio-queue" data-prio-queue="${escapeHtml(path)}">
            ${list.length === 0 ? `
              <div class="prio-queue-empty">暂未选择项目，请点击下方图鉴加入，或输入自定义名称添加</div>
            ` : list.map((item, idx) => `
              <div class="prio-card" draggable="true" data-prio-path="${escapeHtml(path)}" data-prio-idx="${idx}">
                <span class="prio-handle" title="按住拖拽排序">⋮⋮</span>
                <span class="prio-rank">#${idx + 1}</span>
                <span class="prio-name">${escapeHtml(item)}</span>
                <span class="prio-actions">
                  <button class="prio-mini-btn" type="button" title="置顶" data-prio-top="${escapeHtml(path)}" data-idx="${idx}" ${idx === 0 ? "disabled" : ""}>顶</button>
                  <button class="prio-mini-btn" type="button" title="前移一位" data-prio-move="${escapeHtml(path)}" data-idx="${idx}" data-dir="-1" ${idx === 0 ? "disabled" : ""}>↑</button>
                  <button class="prio-mini-btn" type="button" title="后移一位" data-prio-move="${escapeHtml(path)}" data-idx="${idx}" data-dir="1" ${idx === list.length - 1 ? "disabled" : ""}>↓</button>
                  <button class="prio-mini-btn danger" type="button" title="移出队列" data-prio-remove="${escapeHtml(path)}" data-idx="${idx}">×</button>
                </span>
              </div>
            `).join("")}
          </div>
        </div>

        <div class="prio-catalog-panel">
          <div class="prio-toolbar">
            ${searchable && allCatalogFlat.length > 8 ? `
              <input class="coc-input prio-search-input" type="search"
                data-prio-search="${escapeHtml(path)}"
                value="${escapeHtml(state.prioSearch[path] || "")}"
                placeholder="筛选名称（如：反击塔、烟花、小队）" />
            ` : `<span></span>`}
            <div class="prio-custom-bar">
              <input class="coc-input" type="text"
                data-prio-custom-input="${escapeHtml(path)}"
                placeholder="${escapeHtml(customPlaceholder)}" />
              <button class="chip-batch-btn" type="button" data-prio-custom-add="${escapeHtml(path)}">+ 添加</button>
            </div>
          </div>

          ${displayGroups.map((grp) => {
            const items = grp.items || [];
            if (items.length === 0) return "";
            const visibleCount = items.filter((it) => !query || it.toLowerCase().includes(query)).length;
            return `
              <div class="prio-group ${visibleCount === 0 ? "hidden" : ""}" data-prio-group="${escapeHtml(path)}">
                ${grp.title ? `<div class="prio-group-title">${escapeHtml(grp.title)}</div>` : ""}
                <div class="prio-pick-grid">
                  ${items.map((item) => {
                    const rank = rankMap.get(item);
                    const on = rank !== undefined;
                    const hide = query && !item.toLowerCase().includes(query);
                    return `
                      <button type="button" class="prio-pick-chip ${on ? "on" : ""} ${hide ? "hidden" : ""}"
                        data-prio-toggle="${escapeHtml(path)}" data-item="${escapeHtml(item)}">
                        ${on
                          ? `<span class="prio-pick-rank">#${rank}</span>`
                          : `<span class="prio-pick-plus">+</span>`}
                        <span>${escapeHtml(item)}</span>
                      </button>
                    `;
                  }).join("")}
                </div>
              </div>
            `;
          }).join("")}
        </div>
      </div>
    `;
  }

  function renderArmyNumGrid(path, title, catalog, profile, saved) {
    const mapObj = getByPath(profile, path) || {};
    const savedObj = getByPath(saved, path) || {};
    const items = [...new Set([...catalog, ...Object.keys(mapObj).map(canonicalizeUnitName)])];
    const total = items.reduce((sum, name) => sum + (Number(mapObj[name]) || 0), 0);
    const totalSpace = items.reduce((sum, name) => {
      const cnt = Number(mapObj[name]) || 0;
      const sp = UNIT_HOUSING_SPACE[name] || 0;
      return sum + (cnt > 0 ? cnt * sp : 0);
    }, 0);

    let summaryText = `共 ${total} 个 · ${totalSpace} 人口`;
    let unitSuffix = "人口";
    if (path === "army.spells") {
      summaryText = `共 ${total} 瓶 · ${totalSpace} 法术空间`;
      unitSuffix = "空间";
    } else if (path === "army.siege_machines") {
      summaryText = `共 ${total} 台`;
      unitSuffix = "台";
    }

    return `
      <div class="chip-group-box">
        <div class="chip-group-head">
          <div class="chip-group-title">${escapeHtml(title)}（${summaryText}）</div>
          <div class="chip-batch-actions">
            <button class="chip-batch-btn" type="button" data-army-zero="${escapeHtml(path)}">全部清零</button>
          </div>
        </div>
        <div class="army-num-grid">
          ${items.map((name) => {
            const count = Number(mapObj[name] || 0);
            const sCount = Number(savedObj[name] || 0);
            const dirty = count !== sCount;
            const iconFile = UNIT_ICON_MAP[name];
            const sp = UNIT_HOUSING_SPACE[name];
            const badgeText = path === "army.siege_machines"
              ? "1台"
              : (sp ? `${sp}${unitSuffix}` : "");
            return `
              <div class="army-num-cell ${count > 0 ? "nonzero" : ""} ${dirty ? "dirty" : ""}">
                <div class="army-unit-left">
                  ${iconFile ? `<img class="army-unit-icon" src="/static/icons/${escapeHtml(iconFile)}" alt="${escapeHtml(name)}" loading="lazy" />` : ""}
                  <div class="army-unit-meta">
                    <span class="army-unit-name">${escapeHtml(name)}</span>
                    ${badgeText ? `<span class="army-unit-space">${badgeText}</span>` : ""}
                  </div>
                </div>
                <input type="number" min="0" max="99" step="1"
                  data-bind-map-num="${escapeHtml(path)}" data-key="${escapeHtml(name)}" value="${count}" />
              </div>
            `;
          }).join("")}
        </div>
      </div>
    `;
  }

  function renderProfileModuleGuard(p, s) {
    return `
      <div class="config-section-card">
        <div class="config-section-head">
          <div>
            <h3><span class="crystal-dot"></span>保活与异常处理</h3>
            <p>断线重连、弹窗清理、被顶号等待与防卡死自动重启设置</p>
          </div>
        </div>
        <div class="fields-grid">
          ${renderFieldSwitch("guard.enabled", "启用保活与异常恢复", p, s)}
          ${renderFieldSwitch("guard.popup_auto_close", "自动清理登录与活动弹窗", p, s)}
          ${renderFieldSwitch("guard.auto_restart_on_crash", "游戏闪退或黑屏自动重启", p, s)}
          ${renderFieldNumber("guard.kick_wait_minutes", "被顶号后等待重连时长", "分钟", p, s, { min: 1, max: 60 })}
          ${renderFieldNumber("guard.online_minutes", "单轮连续在线时长", "分钟", p, s, { min: 10, max: 720 })}
          ${renderFieldNumber("guard.rest_minutes", "在线满时长后休息间隔", "分钟", p, s, { min: 0, max: 180 })}
          ${renderFieldNumber("guard.freeze_restart_seconds", "画面长时间无变化重启阈值", "秒", p, s, { min: 30, max: 600 })}
        </div>
      </div>
    `;
  }

  function renderProfileModuleBattle(p, s) {
    const usePlayerArmy = Boolean(p.army && p.army.use_player_army);
    const fixedStyle = usePlayerArmy ? ' style="opacity:0.45;pointer-events:none;"' : "";
    const playerArmyBanner = usePlayerArmy
      ? '<div class="empty-tip" style="margin-bottom:12px;">当前已开启「使用玩家当前配兵」：挂机时直接沿用玩家在游戏内自行搭配的军队，不清空旧军队也不自动改兵/造兵。</div>'
      : "";
    return `
      <div class="config-section-card">
        <div class="config-section-head">
          <div>
            <h3><span class="crystal-dot"></span>固定流派造兵</h3>
            <p>按固定配兵自动补充军队，支持一键套用常用配兵组合或直接沿用玩家当前配兵</p>
          </div>
        </div>
        <div class="preset-strip">
          <span class="preset-strip-label">常用流派一键套用：</span>
          <button class="coc-btn coc-btn-blue compact" type="button" data-army-preset="edrag">2 龙宝 + 11 雷龙 + 雷电法术 + 攻城战车</button>
          <button class="coc-btn coc-btn-slate compact" type="button" data-army-preset="sdrag">超级飞龙 + 狂暴法术 + 攻城战车</button>
          <button class="coc-btn coc-btn-cyan compact" type="button" data-army-preset="player">使用玩家当前配兵（不管配兵）</button>
        </div>
        <div class="fields-grid">
          ${renderFieldSwitch("army.use_player_army", "直接使用玩家当前配兵（不自动清空/改兵）", p, s)}
          <div${fixedStyle}>${renderFieldSwitch("army.clear_old_army_on_first_run", "首次启动先清空旧军队重造", p, s)}</div>
          ${renderFieldSwitch("army.auto_claim_event_troops", "自动领取活动兵种奖励", p, s)}
        </div>
        ${playerArmyBanner}
        ${(() => {
          const armyObj = p.army || {};
          const troopSpace = calcMapHousingSpace(armyObj.squads) + calcMapHousingSpace(armyObj.troops) +
            (Array.isArray(armyObj.super_troops) ? 0 : calcMapHousingSpace(armyObj.super_troops));
          const spellSpace = calcMapHousingSpace(armyObj.spells);
          const siegeObj = armyObj.siege_machines || {};
          const siegeCount = Object.keys(siegeObj).reduce((s, k) => s + (Number(siegeObj[k]) || 0), 0);
          return `<div class="army-space-summary"${fixedStyle}>当前配兵总计：部队/小队 <strong>${troopSpace}</strong> 人口 · 法术 <strong>${spellSpace}</strong> 空间 · 攻城机器 <strong>${siegeCount}</strong> 台</div>`;
        })()}
        <div${fixedStyle}>
          ${renderArmyNumGrid("army.squads", "小队配比（点击即入队，需已在村庄解锁对应小队）", SQUAD_CATALOG, p, s)}
          ${renderArmyNumGrid("army.troops", "普通兵种配比", TROOP_CATALOG, p, s)}
          ${renderArmyNumGrid("army.super_troops", "超级兵种配比", SUPER_TROOP_CATALOG, p, s)}
          ${renderArmyNumGrid("army.spells", "法术配比", SPELL_CATALOG, p, s)}
          ${renderArmyNumGrid("army.siege_machines", "攻城机器配比", SIEGE_CATALOG, p, s)}
        </div>
      </div>

      <div class="config-section-card">
        <div class="config-section-head">
          <div>
            <h3><span class="crystal-dot"></span>主世界打鱼与下兵</h3>
            <p>控制搜鱼资源门槛、飘云保护、死鱼强攻判断与提前回营时机</p>
          </div>
        </div>
        <div class="fields-grid">
          ${renderFieldNumber("battle.rounds_per_loop", "每轮循环打鱼局数", "场", p, s, { min: 0, max: 20 })}
          ${renderFieldSwitch("battle.stop_on_gold_full", "金币满仓后停止打鱼", p, s)}
          ${renderFieldSwitch("battle.stop_on_elixir_full", "圣水满仓后停止打鱼", p, s)}
          ${renderFieldSwitch("battle.stop_on_dark_full", "黑油满仓后停止打鱼", p, s)}
          ${renderFieldNumber("battle.min_gold", "搜鱼金币最低门槛", "金币", p, s, { min: 0, step: 10000 })}
          ${renderFieldNumber("battle.min_elixir", "搜鱼圣水最低门槛", "圣水", p, s, { min: 0, step: 10000 })}
          ${renderFieldNumber("battle.min_dark", "搜鱼黑油最低门槛", "黑油", p, s, { min: 0, step: 500 })}
          ${renderFieldNumber("battle.search_interval_sec", "搜鱼点击间隔", "秒", p, s, { min: 1, max: 15 })}
          ${renderFieldNumber("battle.max_searches_per_round", "单轮连续搜鱼上限", "次", p, s, { min: 10, max: 500 })}
          ${renderFieldNumber("battle.cloud_timeout_sec", "飘白云超时判定", "秒", p, s, { min: 20, max: 300 })}
          ${renderFieldNumber("battle.cloud_pause_min", "触发飘云保护后暂停", "分钟", p, s, { min: 10, max: 240 })}
          ${renderFieldSwitch("battle.dead_base_detect", "自动识别死鱼阵型", p, s)}
          ${renderFieldSwitch("battle.force_attack_enabled", "开启高资源强攻模式", p, s)}
          ${renderFieldNumber("battle.force_attack_multiplier", "强攻资源倍数门槛", "倍", p, s, { min: 1, max: 5, step: 0.1 })}
          ${renderFieldSelect("battle.deploy_strategy", "主力下兵滑屏策略", [
            { value: "four_side_two_finger", label: "四面双指滑屏（死鱼推荐）" },
            { value: "random_one_side", label: "随机单面滑屏（强攻/部落战）" }
          ], p, s)}
          ${renderFieldSwitch("battle.deploy_heroes", "自动释放英雄", p, s)}
          ${renderFieldSwitch("battle.deploy_spells", "自动释放法术", p, s)}
          ${renderFieldSwitch("battle.zap_collectors", "雷电法术自动劈外置采集器", p, s)}
          ${renderFieldNumber("battle.early_return_remain_pct", "剩余资源低于此比例提前回营", "%", p, s, { min: 0, max: 50 })}
          ${renderFieldNumber("battle.stagnation_sec", "资源与摧毁率无变化自动回营", "秒", p, s, { min: 5, max: 60 })}
          ${renderFieldSwitch("battle.stop_at_100_pct", "摧毁率达 100% 立即结束回营", p, s)}
        </div>
      </div>

      <div class="config-section-card">
        <div class="config-section-head">
          <div>
            <h3><span class="crystal-dot"></span>排位战与部落战</h3>
            <p>自动打排位、部落战进攻目标策略、自动发起部落战与备战捐兵</p>
          </div>
        </div>
        <div class="fields-grid">
          ${renderFieldSwitch("ranked_war.ranked_enabled", "开启排位战自动进攻", p, s)}
          ${renderFieldNumber("ranked_war.ranked_attacks_per_round", "每轮执行排位战次数", "场", p, s, { min: 1, max: 10 })}
          ${renderFieldSwitch("ranked_war.war_attack_enabled", "开启部落战自动进攻", p, s)}
          ${renderFieldSwitch("ranked_war.war_second_attack_bottom_up", "第二刀从末尾往上寻找目标", p, s)}
          ${renderFieldSwitch("ranked_war.war_auto_start", "非对战日自动发起部落战", p, s)}
          ${renderFieldSwitch("ranked_war.war_donate_enabled", "准备日自动捐赠部落战援兵", p, s)}
        </div>
        ${renderArmyNumGrid("ranked_war.war_donate_troops", "部落战备战捐兵配比", WAR_DONATE_TROOPS, p, s)}
      </div>
    `;
  }

  function renderProfileModuleDonate(p, s) {
    const startVal = String(getByPath(p, "donate.schedule_donate_start") || "08:00");
    const endVal = String(getByPath(p, "donate.schedule_donate_end") || "22:00");
    const sStart = String(getByPath(s, "donate.schedule_donate_start") || "08:00");
    const sEnd = String(getByPath(s, "donate.schedule_donate_end") || "22:00");
    const timeDirty = startVal !== sStart || endVal !== sEnd;

    return `
      <div class="config-section-card">
        <div class="config-section-head">
          <div>
            <h3><span class="crystal-dot"></span>部落捐兵与模式自动互切</h3>
            <p>支持按时间段或资源储量比例在「正常打鱼」与「纯捐兵模式」间自动切换</p>
          </div>
        </div>
        <div class="fields-grid">
          ${renderFieldSwitch("donate.daily_donate_enabled", "开启日常部落聊天捐兵", p, s)}
          ${renderFieldSwitch("donate.mode_switch_enabled", "开启正常 / 纯捐兵模式自动互切", p, s)}
          ${renderFieldSelect("donate.switch_trigger", "模式互切触发条件", [
            { value: "schedule", label: "按时间段定时切换" },
            { value: "resource", label: "按仓库资源比例切换" },
            { value: "both", label: "定时（高于最低阈值）或满仓强制捐兵" }
          ], p, s)}
          <div class="field-row wide ${timeDirty ? "dirty" : ""}">
            <div class="field-label-wrap">
              <div class="field-label">每日纯捐兵时段（起止时间）</div>
            </div>
            <div class="field-control time-range-group">
              <input class="coc-input" style="width:96px;" type="time" data-bind-str="donate.schedule_donate_start" value="${escapeHtml(startVal)}" />
              <span class="field-unit">至</span>
              <input class="coc-input" style="width:96px;" type="time" data-bind-str="donate.schedule_donate_end" value="${escapeHtml(endVal)}" />
            </div>
          </div>
          ${renderFieldNumber("donate.resource_enter_donate_pct", "金/水/黑均达此比例切入纯捐兵", "%", p, s, { min: 50, max: 100 })}
          ${renderFieldNumber("donate.resource_exit_donate_pct", "任一资源低于此比例切回正常打鱼", "%", p, s, { min: 0, max: 80 })}
          ${renderFieldSwitch("donate.donate_keep_upgrade_buildings", "纯捐兵期间仍执行主村庄升建筑", p, s)}
          ${renderFieldSwitch("donate.donate_keep_upgrade_lab", "纯捐兵期间仍执行实验室升科技", p, s)}
          ${renderFieldSwitch("donate.donate_keep_war_donate", "纯捐兵期间仍执行部落战捐兵", p, s)}
        </div>
        ${renderChipGroup("donate.donate_troops_whitelist", "日常响应捐兵白名单（兵种）", DONATE_TROOP_WHITELIST, p, s)}
        ${renderChipGroup("donate.donate_spells_whitelist", "日常响应捐兵白名单（法术）", DONATE_SPELL_WHITELIST, p, s)}
      </div>
    `;
  }

  function renderAccountCacheBox(title, unitsObj, lastScan) {
    const entries = Object.entries(unitsObj || {});
    entries.sort((a, b) => {
      const am = a[1] && a[1].maxed ? 1 : 0;
      const bm = b[1] && b[1].maxed ? 1 : 0;
      if (am !== bm) return bm - am;
      return (Number(b[1]?.level) || 0) - (Number(a[1]?.level) || 0);
    });
    const maxedCount = entries.filter(([, u]) => Boolean(u && u.maxed)).length;
    const pills = entries.slice(0, 16).map(([name, info]) => {
      const lvl = Number(info?.level) || 0;
      const maxed = Boolean(info?.maxed);
      const label = maxed
        ? (lvl > 0 ? `${name} Lv.${lvl} · 已满级` : `${name} · 已满级`)
        : (lvl > 0 ? `${name} Lv.${lvl}` : name);
      return `<span class="account-unit-pill ${maxed ? "maxed" : ""}">${escapeHtml(label)}</span>`;
    }).join("");
    const extra = entries.length > 16 ? `<span class="account-unit-pill">其余 ${entries.length - 16} 项</span>` : "";

    return `
      <div class="account-cache-box">
        <div class="account-cache-box-head">
          <strong>${escapeHtml(title)}</strong>
          <span>已记录 ${entries.length} 项 · 满级 ${maxedCount} 项${lastScan ? ` · ${escapeHtml(lastScan)}` : ""}</span>
        </div>
        <div class="account-unit-pills">
          ${pills || '<span class="account-empty-note">暂未扫描记录</span>'}${extra}
        </div>
      </div>
    `;
  }

  function renderProfileModuleUpgrade(p, s) {
    const bEnabled = Boolean(getByPath(p, "upgrade.upgrade_buildings_enabled"));
    const labEnabled = Boolean(getByPath(p, "upgrade.lab_enabled"));
    const petEnabled = Boolean(getByPath(p, "upgrade.pet_enabled"));

    const activeVmObj = (state.overview.vms || []).find((v) => Number(v.id) === Number(state.activeVm)) || {};
    const boundKey = (state.accounts.vm_bindings || {})[String(state.activeVm)] || "";
    const accRec = boundKey ? (state.accounts.accounts || {})[boundKey] : null;
    const accName = (accRec && accRec.display_name) || activeVmObj.account_name || "";
    const accXp = Number((accRec && accRec.xp_level) || activeVmObj.account_xp || 0);

    const accountBody = accRec ? `
      <div class="account-summary-strip">
        <span class="account-badge-pill">${escapeHtml(accName || "未命名账号")}${accXp > 0 ? ` · Lv.${accXp}` : ""}</span>
        <span class="account-meta-note">最近识别：${escapeHtml(accRec.last_seen || "刚刚")}</span>
      </div>
      <div class="account-cache-grid">
        ${renderAccountCacheBox("建筑与英雄", accRec.buildings, accRec.last_building_scan)}
        ${renderAccountCacheBox("研究室科技", accRec.lab, accRec.last_lab_scan)}
        ${renderAccountCacheBox("英雄战宠", accRec.pets, accRec.last_pet_scan)}
      </div>
    ` : (accName ? `
      <div class="account-summary-strip">
        <span class="account-badge-pill">${escapeHtml(accName)}${accXp > 0 ? ` · Lv.${accXp}` : ""}</span>
        <span class="account-meta-note">已识别当前村庄账号，首次执行升级扫描后将写入本地等级与满级缓存</span>
      </div>
    ` : `
      <div class="account-empty-banner">
        等待在主村庄界面自动识别账号名称与经验等级，识别后将按账号独立缓存建筑/部队/战宠等级与满级状态（队列内全部满级后自动跳过抽屉扫描）
      </div>
    `);

    return `
      <div class="config-section-card">
        <div class="config-section-head">
          <div>
            <h3><span class="crystal-dot"></span>当前账号识别与等级缓存</h3>
            <p>自动区分多账号独立保存建筑、科技与战宠等级，已缓存满级的项目免去重复扫抽屉</p>
          </div>
          <button class="coc-btn coc-btn-light compact" type="button" data-rescan-account="1" data-rescan-category="all">
            重新扫描等级
          </button>
        </div>
        ${accountBody}
      </div>

      <div class="config-section-card">
        <div class="config-section-head">
          <div>
            <h3><span class="crystal-dot"></span>工人（建筑与英雄升级）</h3>
            <p>严格按 #1 → #N 顺序执行；前序项目资源不足时等待资源，不会跳过升级后面顺位；正在升级中或已缓存满级的项目会自动顺延</p>
          </div>
        </div>
        <div class="fields-grid">
          ${renderFieldSwitch("upgrade.upgrade_buildings_enabled", "开启自动升级建筑与英雄", p, s)}
          ${renderFieldSwitch("upgrade.building_supercharge", "自动为可充能建筑进行充能", p, s)}
          ${renderFieldSwitch("upgrade.use_builder_potion", "自动使用建筑工人药水加速", p, s)}
        </div>
        ${renderSortableWhitelist({
          path: "upgrade.building_priority_list",
          title: "工人升级优先队列",
          subtitle: "严格按 #1 → #N 顺序扫描；#1 资源不足时等待不顺延，仅在 #1 正在升级或已满级时检查 #2（若队列留空则按游戏内推荐顺序升级）",
          groupsOrItems: PRIORITY_GROUPS,
          profile: p,
          saved: s,
          dimmed: !bEnabled,
          customPlaceholder: "自定义名称（如：反击木）",
          searchable: true
        })}
      </div>

      <div class="config-section-card">
        <div class="config-section-head">
          <div>
            <h3><span class="crystal-dot"></span>研究室（兵种、法术、攻城、小队）</h3>
            <p>严格按 #1 → #N 顺序执行；前序科技资源不足时等待资源，不会跳过研究后面顺位；已缓存满级时自动顺延</p>
          </div>
        </div>
        <div class="fields-grid">
          ${renderFieldSwitch("upgrade.lab_enabled", "开启研究室自动研究", p, s)}
          ${renderFieldSwitch("upgrade.lab_assistant", "自动指派实验室助手加速", p, s)}
          ${renderFieldSwitch("upgrade.use_research_potion", "自动使用研究药水加速", p, s)}
        </div>
        ${renderSortableWhitelist({
          path: "upgrade.lab_priority_list",
          title: "研究室升级优先队列",
          subtitle: "严格按 #1 → #N 顺序匹配可研究科技（涵盖兵种、烈焰熔炉、各类法术、空中战车及 12 种小队）",
          groupsOrItems: LAB_PRIORITY_GROUPS,
          profile: p,
          saved: s,
          dimmed: !labEnabled,
          customPlaceholder: "添加自定义研究项目",
          searchable: true
        })}
      </div>

      <div class="config-section-card">
        <div class="config-section-head">
          <div>
            <h3><span class="crystal-dot"></span>战宠小屋（战宠升级与刷墙）</h3>
            <p>严格按 #1 → #N 顺序升级战宠，前序战宠资源不足时等待不顺延；支持保留 1 名空闲工人专门刷墙</p>
          </div>
        </div>
        <div class="fields-grid">
          ${renderFieldSwitch("upgrade.pet_enabled", "开启战宠小屋自动升级", p, s)}
          ${renderFieldSwitch("upgrade.use_pet_potion", "自动使用战宠药水", p, s)}
          ${renderFieldSwitch("upgrade.wall_enabled", "开启主村庄自动刷墙", p, s)}
          ${renderFieldSwitch("upgrade.wall_reserve_one_builder", "刷墙时始终预留 1 名工人", p, s)}
          ${renderFieldNumber("upgrade.wall_resource_threshold_pct", "金币或圣水达到此比例开始刷墙", "%", p, s, { min: 20, max: 100 })}
        </div>
        ${renderSortableWhitelist({
          path: "upgrade.pet_whitelist",
          title: "战宠小屋升级优先队列",
          subtitle: "严格按 #1 → #N 顺序升级 12 只战宠；正在升级或已缓存满级自动顺延",
          groupsOrItems: PET_CATALOG,
          profile: p,
          saved: s,
          dimmed: !petEnabled,
          customPlaceholder: "添加自定义战宠",
          searchable: false
        })}
      </div>
    `;
  }

  function renderProfileModuleDaily(p, s) {
    return `
      <div class="config-section-card">
        <div class="config-section-head">
          <div>
            <h3><span class="crystal-dot"></span>日常收集、都城与免费奖励</h3>
            <p>自动收集村庄资源与宝库、炼金转换、都城币与部落竞赛日常</p>
          </div>
        </div>
        <div class="fields-grid">
          ${renderFieldSwitch("daily.collect_resources", "自动收集金矿、圣水与黑油钻井", p, s)}
          ${renderFieldSwitch("daily.collect_treasury", "自动收取部落城堡宝库资源", p, s)}
          ${renderFieldSwitch("daily.alchemist_auto_convert", "炼金术士自动最多转最少资源", p, s)}
          ${renderFieldSwitch("daily.capital_auto_raid", "都城周末自动发起突袭", p, s)}
          ${renderFieldSwitch("daily.capital_claim_forge_donate", "自动领取、铸造与捐献都城币", p, s)}
          ${renderFieldSwitch("daily.claim_weekly_free", "自动领取每周精选免费奖励", p, s)}
          ${renderFieldSwitch("daily.claim_season_pass", "自动领取月度挑战令牌奖励", p, s)}
          ${renderFieldSwitch("daily.claim_delegation", "自动领取委托任务奖励", p, s)}
          ${renderFieldSwitch("daily.clan_contribution", "自动参与部落贡献活动并领奖", p, s)}
          ${renderFieldSwitch("daily.clan_games_enabled", "自动接取并完成主世界部落竞赛", p, s)}
          ${renderFieldNumber("daily.clan_games_target_points", "部落竞赛目标积分", "分", p, s, { min: 1000, max: 20000, step: 500 })}
          ${renderFieldSwitch("daily.clan_games_claim_rewards", "竞赛结束后自动领取奖励", p, s)}
        </div>
      </div>
    `;
  }

  function renderProfileEditor() {
    const body = document.getElementById("profile-editor-body");
    if (!body) return;

    const id = state.activeVm;
    const p = state.profiles[id];
    const s = state.savedProfiles[id];

    document.querySelectorAll("#profile-module-tabs .cat-chip").forEach((btn) => {
      btn.classList.toggle("active", btn.dataset.mod === state.activeModule);
    });

    const copySel = document.getElementById("copy-source-select");
    if (copySel) {
      const prev = copySel.value;
      const others = state.overview.vms.filter((v) => Number(v.id) !== Number(id));
      copySel.innerHTML = others.map((v) =>
        `<option value="${v.id}">从 ${escapeHtml(v.name || `${Number(v.id) + 1} 号机`)} 复制</option>`
      ).join("");
      if (others.some((v) => String(v.id) === prev)) copySel.value = prev;
    }

    let html = "";
    if (state.activeModule === "guard") html = renderProfileModuleGuard(p, s);
    else if (state.activeModule === "battle") html = renderProfileModuleBattle(p, s);
    else if (state.activeModule === "donate") html = renderProfileModuleDonate(p, s);
    else if (state.activeModule === "upgrade") html = renderProfileModuleUpgrade(p, s);
    else html = renderProfileModuleDaily(p, s);

    body.innerHTML = html;
    updateSaveDock();
  }

  async function saveActiveProfile() {
    const id = state.activeVm;
    try {
      const payload = deepClone(state.profiles[id]);
      payload.vm_id = id;
      if (payload.upgrade) {
        payload.upgrade.building_whitelists = { heroes: [], resource_military: [], defense_gearup: [], traps_collectors: [] };
        payload.upgrade.lab_whitelists = { troops: [], spells: [], siege: [], raid_squad: [] };
      }
      const res = await apiPut(`/api/profile/${id}`, payload);
      const updated = res && res.profile ? mergeProfile(createDefaultProfile(id), res.profile) : payload;
      state.profiles[id] = deepClone(updated);
      state.savedProfiles[id] = deepClone(updated);
      renderProfileEditor();
      loadOverview();
      showToast(`${vmLabel(id)} 挂机方案已保存`, "ok");
    } catch (err) {
      showToast(err.message || "保存方案失败", "err");
    }
  }

  function discardProfileChanges() {
    const id = state.activeVm;
    state.profiles[id] = deepClone(state.savedProfiles[id]);
    renderProfileEditor();
    showToast("已还原未保存的修改", "ok");
  }

  async function copyProfileFromSource() {
    const dst = state.activeVm;
    const sel = document.getElementById("copy-source-select");
    if (!sel) return;
    const src = Number(sel.value);
    if (src === dst) return;
    try {
      const res = await apiPost(`/api/profile/${dst}/copy-from/${src}`);
      const raw = res && res.profile ? res.profile : null;
      if (raw) {
        const merged = mergeProfile(createDefaultProfile(dst), raw);
        merged.vm_id = dst;
        merged.vm_name = vmLabel(dst);
        state.profiles[dst] = deepClone(merged);
        state.savedProfiles[dst] = deepClone(merged);
      } else {
        await ensureProfileLoaded(dst, true);
      }
      renderProfileEditor();
      loadOverview();
      showToast(`已将 ${vmLabel(src)} 方案复制到 ${vmLabel(dst)}`, "ok");
    } catch (err) {
      showToast(err.message || "复制方案失败", "err");
    }
  }

  async function openBackupModal() {
    const modal = document.getElementById("backup-modal");
    const listEl = document.getElementById("backup-list");
    const titleEl = document.getElementById("backup-modal-title");
    if (!modal || !listEl) return;

    const id = state.activeVm;
    if (titleEl) titleEl.textContent = `${vmLabel(id)} · 历史备份与恢复`;
    listEl.innerHTML = `<div class="empty-state">正在读取历史备份...</div>`;
    modal.classList.remove("hidden");

    try {
      const data = await apiGet(`/api/profile/${id}/backups`);
      const backups = Array.isArray(data.backups) ? data.backups : [];
      if (backups.length === 0) {
        listEl.innerHTML = `<div class="empty-state">暂无历史备份，保存修改时会自动生成备份</div>`;
        return;
      }
      listEl.innerHTML = backups.map((b) => `
        <div class="backup-item">
          <div class="backup-meta">
            <div class="backup-name">${escapeHtml(b.filename)}</div>
            <div class="backup-sub">${escapeHtml(b.ts || "")} ${b.size_bytes ? `· ${(b.size_bytes / 1024).toFixed(1)} KB` : ""}</div>
          </div>
          <button class="coc-btn coc-btn-blue compact" type="button" data-restore-backup="${escapeHtml(b.filename)}">恢复此备份</button>
        </div>
      `).join("");
    } catch (err) {
      listEl.innerHTML = `<div class="empty-state">${escapeHtml(err.message || "读取备份失败")}</div>`;
    }
  }

  async function restoreBackup(filename) {
    const id = state.activeVm;
    try {
      const res = await apiPost(`/api/profile/${id}/restore`, { filename });
      if (res && res.profile) {
        const merged = mergeProfile(createDefaultProfile(id), res.profile);
        state.profiles[id] = deepClone(merged);
        state.savedProfiles[id] = deepClone(merged);
      } else {
        await ensureProfileLoaded(id, true);
      }
      document.getElementById("backup-modal")?.classList.add("hidden");
      renderProfileEditor();
      loadOverview();
      showToast(`已从备份恢复 ${vmLabel(id)} 方案`, "ok");
    } catch (err) {
      showToast(err.message || "恢复备份失败", "err");
    }
  }

  // =========================================================================
  // Tab 3: 运行日志（筛选 + 实时推送 + 异常截图灯箱）
  // =========================================================================
  function levelDisplayText(level) {
    const lv = String(level || "INFO").toUpperCase();
    if (lv === "WARN") return "提醒";
    if (lv === "ERROR") return "异常";
    return "常规";
  }

  function renderLogBadge() {
    const badge = document.getElementById("tab-log-badge");
    if (!badge) return;
    if (state.unreadAlertCount > 0) {
      badge.textContent = String(state.unreadAlertCount);
      badge.classList.remove("hidden");
    } else {
      badge.classList.add("hidden");
    }
  }

  function matchesLogFilter(entry) {
    if (state.logFilterVm !== "all" && String(entry.vm) !== String(state.logFilterVm)) return false;
    const lv = String(entry.level || "INFO").toUpperCase();
    if (state.logFilterLevel !== "all" && lv !== state.logFilterLevel) return false;
    return true;
  }

  function createLogRowHtml(entry) {
    const lv = String(entry.level || "INFO").toUpperCase();
    const shot = entry.screenshot ? String(entry.screenshot) : "";
    const shotUrl = shot ? `/api/screenshots/${encodeURIComponent(shot)}` : "";
    const caption = `${vmLabel(entry.vm)} · ${entry.ts || ""} · ${entry.task || "运行记录"}`;
    return `
      <div class="log-row level-${escapeHtml(lv)}">
        <div class="log-main">
          <span class="log-ts">${escapeHtml(entry.ts || "")}</span>
          <span class="log-vm-tag">${escapeHtml(vmLabel(entry.vm))}</span>
          <span class="log-level-badge ${escapeHtml(lv)}">${escapeHtml(levelDisplayText(lv))}</span>
          ${entry.task ? `<span class="log-task-tag">${escapeHtml(entry.task)}</span>` : ""}
          <span class="log-msg">${escapeHtml(entry.message || "")}</span>
        </div>
        ${shot ? `
          <button class="log-thumb-btn" type="button"
            data-open-shot="${escapeHtml(shotUrl)}" data-shot-title="${escapeHtml(caption)}">
            <img src="${escapeHtml(shotUrl)}" alt="异常截图" loading="lazy" />
            <span>查看截图</span>
          </button>
        ` : ""}
      </div>
    `;
  }

  function renderLogs() {
    const feed = document.getElementById("log-feed");
    if (!feed) return;
    const filtered = state.logs.filter(matchesLogFilter);
    if (filtered.length === 0) {
      feed.innerHTML = `<div class="empty-state">当前筛选条件下暂无日志</div>`;
      return;
    }
    feed.innerHTML = filtered.map(createLogRowHtml).join("");
    const autoScroll = document.getElementById("log-auto-scroll");
    if (autoScroll && autoScroll.checked) {
      feed.scrollTop = feed.scrollHeight;
    }
  }

  async function loadLogs() {
    try {
      const qs = new URLSearchParams({
        vm: state.logFilterVm,
        level: state.logFilterLevel,
        limit: "200"
      });
      const data = await apiGet(`/api/logs?${qs.toString()}`);
      state.logs = Array.isArray(data.logs) ? data.logs : [];
      renderLogs();
    } catch {
      renderLogs();
    }
  }

  async function loadRecentVmLogs() {
    try {
      const data = await apiGet("/api/logs?limit=60");
      const list = Array.isArray(data.logs) ? data.logs : [];
      list.forEach((entry) => {
        if (!entry || entry.vm === undefined || entry.vm === null) return;
        const vmId = Number(entry.vm);
        if (!Number.isNaN(vmId)) {
          state.vmLastLog[vmId] = entry;
        }
      });
      if (state.activeTab === "overview") {
        renderOverviewCards();
      }
    } catch {
      // 忽略暂未连接时的最近动态加载错误
    }
  }

  function appendLogEntry(entry) {
    if (!entry) return;
    state.logs.push(entry);
    if (state.logs.length > 500) state.logs.shift();

    if (entry.vm !== undefined && entry.vm !== null) {
      const vmId = Number(entry.vm);
      if (!Number.isNaN(vmId)) {
        state.vmLastLog[vmId] = entry;
        if (state.activeTab === "overview") {
          renderOverviewCards();
        }
      }
    }

    const lv = String(entry.level || "INFO").toUpperCase();
    if (state.activeTab !== "logs" && (lv === "WARN" || lv === "ERROR")) {
      state.unreadAlertCount += 1;
      renderLogBadge();
    }

    if (state.activeTab === "logs" && matchesLogFilter(entry)) {
      const feed = document.getElementById("log-feed");
      if (!feed) return;
      if (feed.querySelector(".empty-state")) feed.innerHTML = "";
      feed.insertAdjacentHTML("beforeend", createLogRowHtml(entry));
      while (feed.children.length > 300) {
        feed.firstElementChild.remove();
      }
      const autoScroll = document.getElementById("log-auto-scroll");
      if (autoScroll && autoScroll.checked) {
        feed.scrollTop = feed.scrollHeight;
      }
    }
  }

  function openLightbox(url, title) {
    const modal = document.getElementById("lightbox-modal");
    const img = document.getElementById("lightbox-img");
    const titleEl = document.getElementById("lightbox-title");
    if (!modal || !img) return;
    img.src = url;
    if (titleEl) titleEl.textContent = title || "异常现场截图";
    modal.classList.remove("hidden");
  }

  // =========================================================================
  // Tab 4: 采图与识别调试（高清帧画布 + 框选保存模板 + 文字识别 & 图标匹配）
  // =========================================================================
  function getVisionRegionPayload() {
    const v = state.vision;
    if (v.selection && v.selection.w >= 4 && v.selection.h >= 4) {
      return { ...v.selection };
    }
    return { x: 0, y: 0, w: v.width || 0, h: v.height || 0 };
  }

  function updateVisionReadout() {
    const readout = document.getElementById("vision-box-readout");
    const dimEl = document.getElementById("vision-frame-dim");
    const v = state.vision;
    if (dimEl) {
      dimEl.textContent = v.width > 0 ? `画面尺寸：${v.width} × ${v.height}` : "画面尺寸：-- × --";
    }
    if (readout) {
      if (v.selection && v.selection.w > 0 && v.selection.h > 0) {
        readout.textContent = `当前选区：X ${v.selection.x} · Y ${v.selection.y} · 宽 ${v.selection.w} · 高 ${v.selection.h}`;
      } else {
        readout.textContent = "选区：未框选（将使用整张画面）";
      }
    }
  }

  function redrawVisionCanvas() {
    const canvas = document.getElementById("vision-canvas");
    if (!canvas) return;
    const v = state.vision;
    const ctx = canvas.getContext("2d");
    if (!ctx) return;

    if (!v.img || !v.width || !v.height) {
      ctx.clearRect(0, 0, canvas.width, canvas.height);
      return;
    }

    if (canvas.width !== v.width || canvas.height !== v.height) {
      canvas.width = v.width;
      canvas.height = v.height;
    }

    ctx.clearRect(0, 0, canvas.width, canvas.height);
    ctx.drawImage(v.img, 0, 0, v.width, v.height);

    // 绘制文字识别框
    if (Array.isArray(v.ocrLines)) {
      v.ocrLines.forEach((line) => {
        if (!Array.isArray(line.box) || line.box.length < 4) return;
        const [bx, by, bw, bh] = line.box;
        ctx.save();
        ctx.strokeStyle = "#ffb938";
        ctx.lineWidth = 2;
        ctx.strokeRect(bx, by, bw, bh);
        const label = `${line.text || ""} (${Math.round((line.confidence || 0) * 100)}%)`;
        ctx.font = "bold 14px Microsoft YaHei UI, sans-serif";
        const tw = ctx.measureText(label).width + 10;
        const ly = by > 22 ? by - 20 : by + bh + 2;
        ctx.fillStyle = "rgba(25, 16, 4, 0.84)";
        ctx.fillRect(bx, ly, tw, 18);
        ctx.fillStyle = "#ffe285";
        ctx.fillText(label, bx + 5, ly + 14);
        ctx.restore();
      });
    }

    // 绘制图标匹配框
    if (Array.isArray(v.matches)) {
      v.matches.forEach((m) => {
        ctx.save();
        ctx.strokeStyle = "#36f9c7";
        ctx.lineWidth = 3;
        ctx.strokeRect(m.x, m.y, m.w, m.h);
        const scoreTxt = `匹配 ${Math.round((m.score || 0) * 100)}%`;
        ctx.font = "bold 14px Microsoft YaHei UI, sans-serif";
        const tw = ctx.measureText(scoreTxt).width + 10;
        const ly = m.y > 22 ? m.y - 20 : m.y + m.h + 2;
        ctx.fillStyle = "rgba(5, 32, 30, 0.88)";
        ctx.fillRect(m.x, ly, tw, 18);
        ctx.fillStyle = "#98fff0";
        ctx.fillText(scoreTxt, m.x + 5, ly + 14);
        ctx.restore();
      });
    }

    // 绘制用户鼠标拖拽选区
    if (v.selection && v.selection.w > 0 && v.selection.h > 0) {
      const { x, y, w, h } = v.selection;
      ctx.save();
      ctx.fillStyle = "rgba(40, 215, 255, 0.16)";
      ctx.fillRect(x, y, w, h);
      ctx.strokeStyle = "#7dfff5";
      ctx.lineWidth = 2.5;
      ctx.setLineDash([6, 4]);
      ctx.strokeRect(x, y, w, h);
      ctx.setLineDash([]);
      const dimTag = `${w} × ${h}`;
      ctx.font = "bold 13px Microsoft YaHei UI, sans-serif";
      const tw = ctx.measureText(dimTag).width + 10;
      const ly = y > 22 ? y - 20 : y + h + 2;
      ctx.fillStyle = "rgba(9, 20, 38, 0.88)";
      ctx.fillRect(x, ly, tw, 18);
      ctx.fillStyle = "#b8fff9";
      ctx.fillText(dimTag, x + 5, ly + 13);
      ctx.restore();
    }
  }

  function clientToCanvasPoint(canvas, clientX, clientY) {
    const rect = canvas.getBoundingClientRect();
    if (!rect.width || !rect.height) return { x: 0, y: 0 };
    const sx = canvas.width / rect.width;
    const sy = canvas.height / rect.height;
    return {
      x: Math.max(0, Math.min(canvas.width, Math.round((clientX - rect.left) * sx))),
      y: Math.max(0, Math.min(canvas.height, Math.round((clientY - rect.top) * sy)))
    };
  }

  function initVisionCanvasEvents() {
    const canvas = document.getElementById("vision-canvas");
    if (!canvas) return;

    canvas.addEventListener("mousedown", (e) => {
      if (e.button !== 0 || !state.vision.img) return;
      const pt = clientToCanvasPoint(canvas, e.clientX, e.clientY);
      state.vision.dragging = true;
      state.vision.startX = pt.x;
      state.vision.startY = pt.y;
      state.vision.selection = { x: pt.x, y: pt.y, w: 0, h: 0 };
      updateVisionReadout();
      redrawVisionCanvas();
    });

    window.addEventListener("mousemove", (e) => {
      if (!state.vision.dragging) return;
      const pt = clientToCanvasPoint(canvas, e.clientX, e.clientY);
      const x = Math.min(state.vision.startX, pt.x);
      const y = Math.min(state.vision.startY, pt.y);
      const w = Math.abs(pt.x - state.vision.startX);
      const h = Math.abs(pt.y - state.vision.startY);
      state.vision.selection = { x, y, w, h };
      updateVisionReadout();
      redrawVisionCanvas();
    });

    window.addEventListener("mouseup", () => {
      if (!state.vision.dragging) return;
      state.vision.dragging = false;
      if (state.vision.selection && (state.vision.selection.w < 4 || state.vision.selection.h < 4)) {
        state.vision.selection = null;
      }
      updateVisionReadout();
      redrawVisionCanvas();
    });
  }

  async function pullVisionFrame() {
    const sel = document.getElementById("vision-vm-select");
    const vm = sel ? Number(sel.value) : state.vision.vm;
    state.vision.vm = vm;
    const ph = document.getElementById("vision-placeholder");

    try {
      const resp = await fetch(`/api/frame/${vm}?full=1&_t=${Date.now()}`, { cache: "no-store" });
      if (!resp.ok) throw new Error("未能获取到模拟器高清画面，请确认模拟器已运行");
      const blob = await resp.blob();
      const objUrl = URL.createObjectURL(blob);
      const img = new Image();
      img.onload = () => {
        if (state.vision.lastObjUrl) URL.revokeObjectURL(state.vision.lastObjUrl);
        state.vision.lastObjUrl = objUrl;
        state.vision.img = img;
        state.vision.width = img.naturalWidth;
        state.vision.height = img.naturalHeight;
        state.vision.ocrLines = [];
        state.vision.matches = [];
        if (ph) ph.style.display = "none";
        updateVisionReadout();
        redrawVisionCanvas();
      };
      img.onerror = () => {
        URL.revokeObjectURL(objUrl);
        showToast("画面解析失败", "err");
      };
      img.src = objUrl;
    } catch (err) {
      showToast(err.message || "拉取画面失败", "err");
    }
  }

  function renderTemplatesGallery() {
    const gallery = document.getElementById("template-gallery");
    const matchSel = document.getElementById("match-template-select");
    const list = state.templates || [];

    if (matchSel) {
      const prev = matchSel.value;
      matchSel.innerHTML = `<option value="">请选择要匹配的模板</option>` + list.map((t) =>
        `<option value="${escapeHtml(t.name)}">${escapeHtml(t.name)} (${t.width}×${t.height})</option>`
      ).join("");
      if (list.some((t) => t.name === prev)) matchSel.value = prev;
    }

    if (!gallery) return;
    if (list.length === 0) {
      gallery.innerHTML = `<div class="empty-state" style="grid-column: 1 / -1; padding: 14px;">暂无已保存模板</div>`;
      return;
    }
    gallery.innerHTML = list.map((t) => {
      const imgUrl = t.url || `/api/templates/image/${encodeURIComponent(t.name)}`;
      return `
        <div class="template-card">
          <div class="template-thumb-wrap">
            <img src="${escapeHtml(imgUrl)}?_t=${Date.now()}" alt="${escapeHtml(t.name)}" />
          </div>
          <div class="template-name">${escapeHtml(t.name)}</div>
          <div class="template-dim">${t.width || 0} × ${t.height || 0}</div>
          <div class="template-actions">
            <button class="coc-btn coc-btn-light compact" type="button" data-pick-tpl="${escapeHtml(t.name)}">选用</button>
            <button class="coc-btn coc-btn-danger compact" type="button" data-del-tpl="${escapeHtml(t.name)}">删除</button>
          </div>
        </div>
      `;
    }).join("");
  }

  async function loadTemplates() {
    try {
      const data = await apiGet("/api/templates");
      state.templates = Array.isArray(data.templates) ? data.templates : [];
      renderTemplatesGallery();
    } catch {
      renderTemplatesGallery();
    }
  }

  async function cropAndSaveTemplate() {
    const sel = state.vision.selection;
    if (!sel || sel.w < 4 || sel.h < 4) {
      showToast("请先在左侧画面上框选一个有效区域", "err");
      return;
    }
    const nameInput = document.getElementById("tpl-crop-name");
    const name = nameInput ? nameInput.value.trim() : "";
    if (!name) {
      showToast("请输入模板名称", "err");
      return;
    }
    try {
      await apiPost("/api/templates/crop", {
        vm: state.vision.vm,
        name,
        x: sel.x,
        y: sel.y,
        w: sel.w,
        h: sel.h
      });
      if (nameInput) nameInput.value = "";
      await loadTemplates();
      showToast(`已保存图标模板「${name}」`, "ok");
    } catch (err) {
      showToast(err.message || "保存模板失败", "err");
    }
  }

  async function deleteTemplate(name) {
    try {
      await apiDelete(`/api/templates/${encodeURIComponent(name)}`);
      await loadTemplates();
      showToast(`已删除模板「${name}」`, "ok");
    } catch (err) {
      showToast(err.message || "删除模板失败", "err");
    }
  }

  async function runVisionOcrTest() {
    if (!state.vision.img) {
      showToast("请先拉取高清画面", "err");
      return;
    }
    const box = getVisionRegionPayload();
    const resultEl = document.getElementById("vision-debug-result");
    if (resultEl) resultEl.textContent = "正在识别文字...";

    try {
      const res = await apiPost("/api/debug/ocr", {
        vm: state.vision.vm,
        x: box.x,
        y: box.y,
        w: box.w,
        h: box.h
      });
      const lines = Array.isArray(res.lines) ? res.lines : [];
      state.vision.ocrLines = lines;
      state.vision.matches = [];
      redrawVisionCanvas();

      if (resultEl) {
        const textOut = res.text || lines.map((l) => l.text).join(" / ") || "未识别到文字";
        resultEl.innerHTML = `
          <div><strong>识别结果</strong>（耗时 ${Number(res.elapsed_ms || 0).toFixed(1)} 毫秒）</div>
          <div style="margin-top:4px; font-weight:800; color: var(--dragon-deep);">${escapeHtml(textOut)}</div>
          ${lines.length ? `
            <div class="ocr-line-list">
              ${lines.map((l) => `
                <div class="ocr-line-item">
                  <span>${escapeHtml(l.text || "")}</span>
                  <span>可信度 ${Math.round((l.confidence || 0) * 100)}%</span>
                </div>
              `).join("")}
            </div>
          ` : ""}
        `;
      }
    } catch (err) {
      if (resultEl) resultEl.textContent = err.message || "文字识别失败";
      showToast(err.message || "文字识别失败", "err");
    }
  }

  async function runVisionMatchTest() {
    if (!state.vision.img) {
      showToast("请先拉取高清画面", "err");
      return;
    }
    const tplSel = document.getElementById("match-template-select");
    const thrInput = document.getElementById("match-threshold-input");
    const template = tplSel ? tplSel.value : "";
    const threshold = thrInput ? Number(thrInput.value || 0.8) : 0.8;
    if (!template) {
      showToast("请先选择要匹配的图标模板", "err");
      return;
    }
    const box = getVisionRegionPayload();
    const resultEl = document.getElementById("vision-debug-result");
    if (resultEl) resultEl.textContent = "正在比对模板...";

    try {
      const res = await apiPost("/api/debug/match", {
        vm: state.vision.vm,
        template,
        threshold,
        x: box.x,
        y: box.y,
        w: box.w,
        h: box.h
      });
      const matches = Array.isArray(res.matches) ? res.matches : [];
      state.vision.matches = matches;
      state.vision.ocrLines = [];
      redrawVisionCanvas();

      if (resultEl) {
        const scorePct = Math.round(Number(res.best_score ?? res.confidence ?? 0) * 100);
        resultEl.innerHTML = `
          <div><strong>图标匹配结果</strong>（耗时 ${Number(res.elapsed_ms || 0).toFixed(1)} 毫秒）</div>
          <div style="margin-top:4px; font-weight:800; color: ${res.found ? "#06635b" : "#a1172f"};">
            ${res.found ? `匹配成功（命中 ${matches.length} 处）` : "未达到匹配阈值"} · 最高相似度 ${scorePct}%
          </div>
        `;
      }
    } catch (err) {
      if (resultEl) resultEl.textContent = err.message || "图标匹配失败";
      showToast(err.message || "图标匹配失败", "err");
    }
  }

  // =========================================================================
  // Tab 5: 模拟器管理（启停 + 单机/批量低负载参数应用）
  // =========================================================================
  function formatGpuMode(mode) {
    const m = String(mode || "").toLowerCase();
    if (m === "low") return "低耗渲染";
    if (m === "middle") return "均衡渲染";
    if (m === "high") return "高性能";
    if (m === "default" || !m) return "默认渲染";
    return "均衡渲染";
  }

  function formatPerfMode(mode) {
    const m = String(mode || "").toLowerCase();
    if (m === "low") return "低耗模式";
    if (m === "middle") return "均衡模式";
    if (m === "high") return "性能模式";
    if (m === "default" || !m) return "默认模式";
    return "均衡模式";
  }

  function renderVmManager() {
    const grid = document.getElementById("vm-mgr-grid");
    if (!grid) return;

    const list = state.vms.length ? state.vms : [0, 1, 2].map((id) => ({
      id,
      name: `${id + 1} 号模拟器`,
      running: false,
      adb_port: 16384 + id * 32,
      pid: 0,
      max_fps: 60,
      dynamic_fps: false,
      muted: false,
      gpu_mode: "default",
      performance_mode: "middle"
    }));

    grid.innerHTML = list.map((vm) => {
      const fpsOptimal = Number(vm.max_fps) <= 30 && Number(vm.max_fps) > 0;
      const lowGpu = String(vm.gpu_mode || "").toLowerCase() === "low";
      const lowPerf = String(vm.performance_mode || "").toLowerCase() === "low";

      return `
        <article class="vm-mgr-card">
          <div class="vm-mgr-head">
            <div class="vm-card-id">
              <div class="vm-index-hex">#${Number(vm.id) + 1}</div>
              <div>
                <div class="vm-name">${escapeHtml(vm.name || `${Number(vm.id) + 1} 号模拟器`)}</div>
                <div class="vm-sub">连接端口 ${Number(vm.adb_port || 0)}${vm.running && vm.pid ? ` · 进程号 ${vm.pid}` : ""}</div>
              </div>
            </div>
            <span class="status-chip ${vm.running ? "online" : "offline"}">${vm.running ? "运行中" : "已关机"}</span>
          </div>

          <div class="vm-mgr-chips">
            <div class="vm-mgr-chip ${fpsOptimal ? "optimal" : ""}">
              <span>最高帧率上限</span>
              <strong>${Number(vm.max_fps || 0)} 帧</strong>
            </div>
            <div class="vm-mgr-chip ${!vm.dynamic_fps ? "optimal" : ""}">
              <span>后台自动降帧</span>
              <strong>${vm.dynamic_fps ? "已开启" : "未开启"}</strong>
            </div>
            <div class="vm-mgr-chip ${vm.muted ? "optimal" : ""}">
              <span>系统静音状态</span>
              <strong>${vm.muted ? "已静音" : "未静音"}</strong>
            </div>
            <div class="vm-mgr-chip ${lowGpu && lowPerf ? "optimal" : ""}">
              <span>画面与性能档位</span>
              <strong>${escapeHtml(formatGpuMode(vm.gpu_mode))} · ${escapeHtml(formatPerfMode(vm.performance_mode))}</strong>
            </div>
          </div>

          <div class="vm-mgr-actions">
            <button class="coc-btn coc-btn-blue compact" type="button" data-vm-launch="${vm.id}" ${vm.running ? "disabled" : ""}>启动模拟器</button>
            <button class="coc-btn coc-btn-danger compact" type="button" data-vm-shutdown="${vm.id}" ${!vm.running ? "disabled" : ""}>关机</button>
            <button class="coc-btn coc-btn-cyan compact" type="button" data-vm-lowload="${vm.id}">低负载调优</button>
          </div>
        </article>
      `;
    }).join("");
  }

  async function loadVms() {
    try {
      const data = await apiGet("/api/vms");
      state.vms = Array.isArray(data.vms) ? data.vms : [];
      renderVmManager();
    } catch {
      renderVmManager();
    }
  }

  async function applyLowLoadAll() {
    const ids = (state.vms.length ? state.vms : [{ id: 0 }, { id: 1 }, { id: 2 }]).map((v) => v.id);
    try {
      await Promise.all(ids.map((id) => apiPost(`/api/vms/${id}/low-load`)));
      await loadVms();
      showToast("已为全部模拟器应用低负载参数（锁 30 帧 / 静音 / 低耗）", "ok");
    } catch (err) {
      showToast(err.message || "批量调优失败", "err");
    }
  }

  // =========================================================================
  // 总览加载与 SSE 实时事件通道
  // =========================================================================
  function applyOverviewPayload(data) {
    if (!data || typeof data !== "object") return;
    if (data.host) state.overview.host = data.host;
    if (Array.isArray(data.vms) && data.vms.length > 0) {
      state.overview.vms = data.vms;
    }
    renderHostHud();
    renderFleetCards();
    renderActiveVmBanner();
    if (state.activeTab === "overview") {
      renderOverviewCards();
    }
  }

  async function loadAccounts() {
    try {
      const data = await apiGet("/api/accounts");
      if (data && typeof data === "object") {
        state.accounts = {
          accounts: data.accounts && typeof data.accounts === "object" ? data.accounts : {},
          vm_bindings: data.vm_bindings && typeof data.vm_bindings === "object" ? data.vm_bindings : {}
        };
      }
      if (state.activeTab === "profile" && state.activeModule === "upgrade") {
        renderProfileEditor();
      }
    } catch {
      // 忽略暂未连接时的账号查询错误
    }
  }

  async function rescanAccountCache(vmId, category = "all") {
    try {
      const data = await apiPost("/api/accounts/rescan", { vm_id: Number(vmId), category });
      if (data && typeof data === "object") {
        state.accounts = {
          accounts: data.accounts && typeof data.accounts === "object" ? data.accounts : {},
          vm_bindings: data.vm_bindings && typeof data.vm_bindings === "object" ? data.vm_bindings : {}
        };
      }
      if (state.activeTab === "profile" && state.activeModule === "upgrade") {
        renderProfileEditor();
      }
      showToast("已清空满级缓存，下轮将重新扫描账号等级", "ok");
    } catch (err) {
      showToast(err.message || "重置账号缓存失败", "err");
    }
  }

  async function loadOverview() {
    try {
      const data = await apiGet("/api/overview");
      applyOverviewPayload(data);
    } catch {
      renderHostHud();
      renderFleetCards();
      renderActiveVmBanner();
    }
  }

  function connectSse() {
    if (state.sseSource) {
      state.sseSource.close();
      state.sseSource = null;
    }
    if (typeof EventSource === "undefined") return;

    const es = new EventSource("/api/events");
    state.sseSource = es;

    es.onopen = () => {
      state.sseConnected = true;
      renderSseBadge();
    };

    es.onerror = () => {
      state.sseConnected = false;
      renderSseBadge();
    };

    es.addEventListener("overview", (ev) => {
      try {
        applyOverviewPayload(JSON.parse(ev.data));
      } catch {
        // 忽略异常帧
      }
    });

    es.addEventListener("log", (ev) => {
      try {
        appendLogEntry(JSON.parse(ev.data));
      } catch {
        // 忽略异常日志
      }
    });
  }

  // =========================================================================
  // 标签页切换与全局事件委托
  // =========================================================================
  async function switchTab(tab) {
    state.activeTab = tab;
    document.querySelectorAll(".mode-tab").forEach((btn) => {
      btn.classList.toggle("active", btn.dataset.tab === tab);
    });
    document.querySelectorAll(".tab-panel").forEach((panel) => {
      panel.classList.toggle("hidden", panel.id !== `tab-${tab}`);
    });

    if (tab === "overview") {
      renderOverviewCards();
      startOverviewPolling();
    } else {
      stopOverviewPolling();
    }

    if (tab === "profile") {
      await Promise.all([ensureProfileLoaded(state.activeVm), loadAccounts()]);
      renderProfileEditor();
    } else if (tab === "logs") {
      state.unreadAlertCount = 0;
      renderLogBadge();
      loadLogs();
    } else if (tab === "vision") {
      const sel = document.getElementById("vision-vm-select");
      if (sel) sel.value = String(state.activeVm);
      state.vision.vm = state.activeVm;
      loadTemplates();
    } else if (tab === "vms") {
      loadVms();
    }

    updateSaveDock();
  }

  function bindEvents() {
    // 顶部刷新按钮
    document.getElementById("btn-refresh-all")?.addEventListener("click", async () => {
      await Promise.all([loadOverview(), loadVms(), loadTemplates(), loadAccounts(), loadRecentVmLogs()]);
      if (state.activeTab === "logs") await loadLogs();
      if (state.activeTab === "profile") {
        await ensureProfileLoaded(state.activeVm, true);
        renderProfileEditor();
      }
      showToast("状态已刷新", "ok");
    });

    // 快捷下拉切换设备 & 启动/停止按钮
    document.getElementById("quick-vm-select")?.addEventListener("change", (e) => {
      selectActiveVm(e.target.value);
    });

    document.getElementById("btn-active-toggle")?.addEventListener("click", () => {
      const vm = state.overview.vms.find((v) => Number(v.id) === Number(state.activeVm));
      toggleBot(state.activeVm, Boolean(vm && vm.bot_running));
    });

    document.getElementById("btn-active-pause")?.addEventListener("click", () => {
      const vm = state.overview.vms.find((v) => Number(v.id) === Number(state.activeVm));
      if (!vm || !vm.bot_running) return;
      togglePauseBot(state.activeVm, Boolean(vm.bot_paused));
    });

    // 主工作台 5 大页面切换
    document.querySelectorAll(".mode-tab").forEach((btn) => {
      btn.addEventListener("click", () => switchTab(btn.dataset.tab));
    });

    // 挂机方案 5 大子模块切换
    document.getElementById("profile-module-tabs")?.addEventListener("click", (e) => {
      const btn = e.target.closest("[data-mod]");
      if (!btn) return;
      state.activeModule = btn.dataset.mod;
      if (state.activeModule === "upgrade") {
        loadAccounts();
      }
      renderProfileEditor();
    });

    // 挂机方案操作按钮
    document.getElementById("btn-save-profile")?.addEventListener("click", saveActiveProfile);
    document.getElementById("btn-discard-profile")?.addEventListener("click", discardProfileChanges);
    document.getElementById("btn-copy-profile")?.addEventListener("click", copyProfileFromSource);
    document.getElementById("btn-open-backups")?.addEventListener("click", openBackupModal);
    document.getElementById("btn-close-backup-modal")?.addEventListener("click", () => {
      document.getElementById("backup-modal")?.classList.add("hidden");
    });

    // 弹窗背景与 ESC 关闭
    document.getElementById("backup-modal")?.addEventListener("click", (e) => {
      if (e.target.id === "backup-modal") e.target.classList.add("hidden");
    });
    document.getElementById("lightbox-modal")?.addEventListener("click", (e) => {
      if (e.target.id === "lightbox-modal") e.target.classList.add("hidden");
    });
    document.getElementById("btn-close-lightbox")?.addEventListener("click", () => {
      document.getElementById("lightbox-modal")?.classList.add("hidden");
    });
    document.addEventListener("keydown", (e) => {
      if (e.key === "Escape") {
        document.getElementById("backup-modal")?.classList.add("hidden");
        document.getElementById("lightbox-modal")?.classList.add("hidden");
      }
    });

    // 日志筛选按钮
    document.getElementById("log-vm-filters")?.addEventListener("click", (e) => {
      const btn = e.target.closest("[data-vm]");
      if (!btn) return;
      state.logFilterVm = btn.dataset.vm;
      document.querySelectorAll("#log-vm-filters .filter-pill").forEach((el) => {
        el.classList.toggle("active", el.dataset.vm === state.logFilterVm);
      });
      loadLogs();
    });

    document.getElementById("log-level-filters")?.addEventListener("click", (e) => {
      const btn = e.target.closest("[data-level]");
      if (!btn) return;
      state.logFilterLevel = btn.dataset.level;
      document.querySelectorAll("#log-level-filters .filter-pill").forEach((el) => {
        el.classList.toggle("active", el.dataset.level === state.logFilterLevel);
      });
      loadLogs();
    });

    document.getElementById("btn-refresh-logs")?.addEventListener("click", loadLogs);
    document.getElementById("btn-clear-logs-view")?.addEventListener("click", () => {
      state.logs = [];
      renderLogs();
    });

    // 采图与识别调试按钮
    document.getElementById("vision-vm-select")?.addEventListener("change", (e) => {
      state.vision.vm = Number(e.target.value);
    });
    document.getElementById("btn-pull-frame")?.addEventListener("click", pullVisionFrame);
    document.getElementById("btn-clear-selection")?.addEventListener("click", () => {
      state.vision.selection = null;
      state.vision.ocrLines = [];
      state.vision.matches = [];
      updateVisionReadout();
      redrawVisionCanvas();
    });
    document.getElementById("btn-crop-template")?.addEventListener("click", cropAndSaveTemplate);
    document.getElementById("btn-test-ocr")?.addEventListener("click", runVisionOcrTest);
    document.getElementById("btn-test-match")?.addEventListener("click", runVisionMatchTest);
    document.getElementById("btn-refresh-templates")?.addEventListener("click", loadTemplates);

    // 模拟器管理头部按钮
    document.getElementById("btn-refresh-vms")?.addEventListener("click", loadVms);
    document.getElementById("btn-all-low-load")?.addEventListener("click", applyLowLoadAll);

    // 全局点击事件委托（队列卡片、方案芯片、流派预设、备份恢复、截图灯箱、模板库、模拟器管理）
    document.addEventListener("click", async (e) => {
      const toggleBotBtn = e.target.closest("[data-toggle-bot]");
      if (toggleBotBtn) {
        e.stopPropagation();
        toggleBot(toggleBotBtn.dataset.toggleBot, toggleBotBtn.dataset.running === "1");
        return;
      }

      const pauseBotBtn = e.target.closest("[data-pause-bot]");
      if (pauseBotBtn) {
        e.stopPropagation();
        togglePauseBot(pauseBotBtn.dataset.pauseBot, pauseBotBtn.dataset.paused === "1");
        return;
      }

      const jumpBtn = e.target.closest("[data-jump-profile]");
      if (jumpBtn) {
        e.stopPropagation();
        selectActiveVm(jumpBtn.dataset.jumpProfile);
        switchTab("profile");
        return;
      }

      const selectCard = e.target.closest("[data-select-vm]");
      if (selectCard) {
        selectActiveVm(selectCard.dataset.selectVm);
        return;
      }

      const presetBtn = e.target.closest("[data-army-preset]");
      if (presetBtn) {
        const p = state.profiles[state.activeVm];
        if (presetBtn.dataset.armyPreset === "player") {
          p.army.use_player_army = true;
          renderProfileEditor();
          return;
        }
        p.army.use_player_army = false;
        Object.keys(p.army.squads || {}).forEach((k) => { p.army.squads[k] = 0; });
        Object.keys(p.army.troops).forEach((k) => { p.army.troops[k] = 0; });
        Object.keys(p.army.super_troops).forEach((k) => { p.army.super_troops[k] = 0; });
        Object.keys(p.army.spells).forEach((k) => { p.army.spells[k] = 0; });
        Object.keys(p.army.siege_machines).forEach((k) => { p.army.siege_machines[k] = 0; });
        if (presetBtn.dataset.armyPreset === "edrag") {
          p.army.troops["飞龙宝宝"] = 2;
          p.army.troops["雷龙"] = 11;
          p.army.spells["雷电法术"] = 11;
          p.army.siege_machines["攻城战车"] = 1;
        } else {
          p.army.super_troops["超级飞龙"] = 7;
          p.army.spells["狂暴法术"] = 3;
          p.army.siege_machines["攻城战车"] = 1;
        }
        renderProfileEditor();
        return;
      }

      const zeroBtn = e.target.closest("[data-army-zero]");
      if (zeroBtn) {
        const mapObj = getByPath(state.profiles[state.activeVm], zeroBtn.dataset.armyZero);
        if (mapObj) Object.keys(mapObj).forEach((k) => { mapObj[k] = 0; });
        renderProfileEditor();
        return;
      }

      const chipBtn = e.target.closest("[data-toggle-chip]");
      if (chipBtn) {
        const path = chipBtn.dataset.toggleChip;
        const item = chipBtn.dataset.item;
        const p = state.profiles[state.activeVm];
        const list = Array.isArray(getByPath(p, path)) ? [...getByPath(p, path)] : [];
        const idx = list.indexOf(item);
        if (idx >= 0) list.splice(idx, 1);
        else list.push(item);
        setByPath(p, path, list);
        renderProfileEditor();
        return;
      }

      const chipAllBtn = e.target.closest("[data-chip-all]");
      if (chipAllBtn) {
        const path = chipAllBtn.dataset.chipAll;
        const catalog = chipAllBtn.dataset.catalog ? chipAllBtn.dataset.catalog.split("|").filter(Boolean) : [];
        setByPath(state.profiles[state.activeVm], path, catalog);
        renderProfileEditor();
        return;
      }

      const chipNoneBtn = e.target.closest("[data-chip-none]");
      if (chipNoneBtn) {
        setByPath(state.profiles[state.activeVm], chipNoneBtn.dataset.chipNone, []);
        renderProfileEditor();
        return;
      }

      const addPrioBtn = e.target.closest("[data-add-prio]");
      if (addPrioBtn) {
        const name = addPrioBtn.dataset.addPrio;
        const p = state.profiles[state.activeVm];
        const cur = Array.isArray(p.upgrade.building_priority_list) ? [...p.upgrade.building_priority_list] : [];
        if (!cur.includes(name)) {
          cur.push(name);
          p.upgrade.building_priority_list = cur;
          renderProfileEditor();
        }
        return;
      }

      const prioToggleBtn = e.target.closest("[data-prio-toggle]");
      if (prioToggleBtn) {
        const path = prioToggleBtn.dataset.prioToggle;
        const item = prioToggleBtn.dataset.item;
        const p = state.profiles[state.activeVm];
        const list = Array.isArray(getByPath(p, path)) ? [...getByPath(p, path)] : [];
        const idx = list.indexOf(item);
        if (idx >= 0) list.splice(idx, 1);
        else list.push(item);
        setByPath(p, path, list);
        renderProfileEditor();
        return;
      }

      const prioTopBtn = e.target.closest("[data-prio-top]");
      if (prioTopBtn) {
        const path = prioTopBtn.dataset.prioTop;
        const idx = Number(prioTopBtn.dataset.idx);
        const p = state.profiles[state.activeVm];
        const list = Array.isArray(getByPath(p, path)) ? [...getByPath(p, path)] : [];
        if (idx > 0 && idx < list.length) {
          const [picked] = list.splice(idx, 1);
          list.unshift(picked);
          setByPath(p, path, list);
          renderProfileEditor();
        }
        return;
      }

      const prioMoveBtn = e.target.closest("[data-prio-move]");
      if (prioMoveBtn) {
        const path = prioMoveBtn.dataset.prioMove;
        const idx = Number(prioMoveBtn.dataset.idx);
        const dir = Number(prioMoveBtn.dataset.dir);
        const targetIdx = idx + dir;
        const p = state.profiles[state.activeVm];
        const list = Array.isArray(getByPath(p, path)) ? [...getByPath(p, path)] : [];
        if (idx >= 0 && targetIdx >= 0 && targetIdx < list.length) {
          const tmp = list[idx];
          list[idx] = list[targetIdx];
          list[targetIdx] = tmp;
          setByPath(p, path, list);
          renderProfileEditor();
        }
        return;
      }

      const prioRemoveBtn = e.target.closest("[data-prio-remove]");
      if (prioRemoveBtn) {
        const path = prioRemoveBtn.dataset.prioRemove;
        const idx = Number(prioRemoveBtn.dataset.idx);
        const p = state.profiles[state.activeVm];
        const list = Array.isArray(getByPath(p, path)) ? [...getByPath(p, path)] : [];
        if (idx >= 0 && idx < list.length) {
          list.splice(idx, 1);
          setByPath(p, path, list);
          renderProfileEditor();
        }
        return;
      }

      const prioAllBtn = e.target.closest("[data-prio-all]");
      if (prioAllBtn) {
        const path = prioAllBtn.dataset.prioAll;
        const catalog = prioAllBtn.dataset.catalog ? prioAllBtn.dataset.catalog.split("|").filter(Boolean) : [];
        const p = state.profiles[state.activeVm];
        const existing = Array.isArray(getByPath(p, path)) ? [...getByPath(p, path)] : [];
        catalog.forEach((it) => {
          if (!existing.includes(it)) existing.push(it);
        });
        setByPath(p, path, existing);
        renderProfileEditor();
        return;
      }

      const prioClearBtn = e.target.closest("[data-prio-clear]");
      if (prioClearBtn) {
        setByPath(state.profiles[state.activeVm], prioClearBtn.dataset.prioClear, []);
        renderProfileEditor();
        return;
      }

      const rescanBtn = e.target.closest("[data-rescan-account]");
      if (rescanBtn) {
        await rescanAccountCache(state.activeVm, rescanBtn.dataset.rescanCategory || "all");
        return;
      }

      const prioCustomBtn = e.target.closest("[data-prio-custom-add]");
      if (prioCustomBtn) {
        const path = prioCustomBtn.dataset.prioCustomAdd;
        const builder = prioCustomBtn.closest("[data-prio-builder]");
        const input = builder?.querySelector("[data-prio-custom-input]");
        let val = input ? input.value.trim() : "";
        if (!val) {
          showToast("请输入要添加的名称", "err");
          return;
        }
        if (path === "upgrade.pet_whitelist") {
          val = PET_ALIAS_MAP[val] || val;
        }
        const p = state.profiles[state.activeVm];
        const list = Array.isArray(getByPath(p, path)) ? [...getByPath(p, path)] : [];
        if (!list.includes(val)) {
          list.push(val);
          setByPath(p, path, list);
          renderProfileEditor();
        }
        return;
      }

      const restoreBtn = e.target.closest("[data-restore-backup]");
      if (restoreBtn) {
        restoreBackup(restoreBtn.dataset.restoreBackup);
        return;
      }

      const shotBtn = e.target.closest("[data-open-shot]");
      if (shotBtn) {
        openLightbox(shotBtn.dataset.openShot, shotBtn.dataset.shotTitle);
        return;
      }

      const pickTplBtn = e.target.closest("[data-pick-tpl]");
      if (pickTplBtn) {
        const sel = document.getElementById("match-template-select");
        if (sel) sel.value = pickTplBtn.dataset.pickTpl;
        showToast(`已选中模板「${pickTplBtn.dataset.pickTpl}」`, "ok");
        return;
      }

      const delTplBtn = e.target.closest("[data-del-tpl]");
      if (delTplBtn) {
        deleteTemplate(delTplBtn.dataset.delTpl);
        return;
      }

      const launchBtn = e.target.closest("[data-vm-launch]");
      if (launchBtn) {
        try {
          await apiPost(`/api/vms/${launchBtn.dataset.vmLaunch}/launch`);
          showToast("模拟器启动指令已发送", "ok");
          setTimeout(loadVms, 1200);
        } catch (err) {
          showToast(err.message || "启动失败", "err");
        }
        return;
      }

      const shutdownBtn = e.target.closest("[data-vm-shutdown]");
      if (shutdownBtn) {
        try {
          await apiPost(`/api/vms/${shutdownBtn.dataset.vmShutdown}/shutdown`);
          showToast("模拟器关机指令已发送", "ok");
          setTimeout(loadVms, 1200);
        } catch (err) {
          showToast(err.message || "关机失败", "err");
        }
        return;
      }

      const lowLoadBtn = e.target.closest("[data-vm-lowload]");
      if (lowLoadBtn) {
        try {
          await apiPost(`/api/vms/${lowLoadBtn.dataset.vmLowload}/low-load`);
          await loadVms();
          showToast("已应用低负载参数", "ok");
        } catch (err) {
          showToast(err.message || "应用低负载参数失败", "err");
        }
      }
    });

    // 方案表单字段双向同步
    const profileBody = document.getElementById("profile-editor-body");

    profileBody?.addEventListener("input", (e) => {
      const t = e.target;
      if (t.dataset.prioSearch) {
        const path = t.dataset.prioSearch;
        const q = t.value.trim().toLowerCase();
        state.prioSearch[path] = t.value;
        const builder = t.closest("[data-prio-builder]");
        if (builder) {
          builder.querySelectorAll("[data-prio-group]").forEach((grpEl) => {
            let visible = 0;
            grpEl.querySelectorAll("[data-prio-toggle]").forEach((chip) => {
              const hit = !q || (chip.dataset.item || "").toLowerCase().includes(q);
              chip.classList.toggle("hidden", !hit);
              if (hit) visible += 1;
            });
            grpEl.classList.toggle("hidden", visible === 0);
          });
        }
      }
    });

    profileBody?.addEventListener("keydown", (e) => {
      if (e.key === "Enter" && e.target.dataset.prioCustomInput) {
        e.preventDefault();
        const builder = e.target.closest("[data-prio-builder]");
        builder?.querySelector("[data-prio-custom-add]")?.click();
      }
    });

    // 优先队列拖拽排序（HTML5 Drag and Drop）
    profileBody?.addEventListener("dragstart", (e) => {
      const card = e.target.closest(".prio-card");
      if (!card) return;
      state.dragState = {
        path: card.dataset.prioPath,
        index: Number(card.dataset.prioIdx)
      };
      card.classList.add("dragging");
      if (e.dataTransfer) {
        e.dataTransfer.effectAllowed = "move";
        e.dataTransfer.setData("text/plain", String(state.dragState.index));
      }
    });

    profileBody?.addEventListener("dragover", (e) => {
      const card = e.target.closest(".prio-card");
      if (!card || card.dataset.prioPath !== state.dragState.path) return;
      e.preventDefault();
      if (e.dataTransfer) e.dataTransfer.dropEffect = "move";
      card.classList.add("drag-over");
    });

    profileBody?.addEventListener("dragleave", (e) => {
      const card = e.target.closest(".prio-card");
      if (card) card.classList.remove("drag-over");
    });

    profileBody?.addEventListener("drop", (e) => {
      const card = e.target.closest(".prio-card");
      if (!card || card.dataset.prioPath !== state.dragState.path) return;
      e.preventDefault();
      card.classList.remove("drag-over");
      const fromIdx = state.dragState.index;
      const toIdx = Number(card.dataset.prioIdx);
      const path = state.dragState.path;
      state.dragState = { path: null, index: -1 };
      if (fromIdx < 0 || toIdx < 0 || fromIdx === toIdx) return;
      const p = state.profiles[state.activeVm];
      const list = Array.isArray(getByPath(p, path)) ? [...getByPath(p, path)] : [];
      if (fromIdx < list.length && toIdx < list.length) {
        const [moved] = list.splice(fromIdx, 1);
        list.splice(toIdx, 0, moved);
        setByPath(p, path, list);
        renderProfileEditor();
      }
    });

    profileBody?.addEventListener("dragend", () => {
      state.dragState = { path: null, index: -1 };
      profileBody.querySelectorAll(".prio-card.dragging, .prio-card.drag-over").forEach((el) => {
        el.classList.remove("dragging", "drag-over");
      });
    });

    profileBody?.addEventListener("change", (e) => {
      const p = state.profiles[state.activeVm];
      const s = state.savedProfiles[state.activeVm];
      const t = e.target;

      if (t.dataset.bindBool) {
        setByPath(p, t.dataset.bindBool, Boolean(t.checked));
        const row = t.closest(".field-row");
        if (row) row.classList.toggle("dirty", Boolean(t.checked) !== Boolean(getByPath(s, t.dataset.bindBool)));
        if (t.dataset.bindBool.startsWith("upgrade.") || t.dataset.bindBool === "army.use_player_army") renderProfileEditor();
        else updateSaveDock();
      } else if (t.dataset.bindNum) {
        const val = Number(t.value);
        setByPath(p, t.dataset.bindNum, Number.isNaN(val) ? 0 : val);
        const row = t.closest(".field-row");
        if (row) row.classList.toggle("dirty", Number(val) !== Number(getByPath(s, t.dataset.bindNum) ?? 0));
        updateSaveDock();
      } else if (t.dataset.bindStr) {
        setByPath(p, t.dataset.bindStr, t.value);
        renderProfileEditor();
      } else if (t.dataset.bindList) {
        const arr = t.value.split(/[,，]/).map((x) => x.trim()).filter(Boolean);
        setByPath(p, t.dataset.bindList, arr);
        renderProfileEditor();
      } else if (t.dataset.bindMapNum) {
        const mapPath = t.dataset.bindMapNum;
        const key = t.dataset.key;
        const mapObj = getByPath(p, mapPath) || {};
        const val = Math.max(0, Math.round(Number(t.value) || 0));
        mapObj[key] = val;
        setByPath(p, mapPath, mapObj);
        renderProfileEditor();
      }
    });

    // 页面可见性切换时暂停或恢复总览状态轮询
    document.addEventListener("visibilitychange", () => {
      if (document.hidden) stopOverviewPolling();
      else if (state.activeTab === "overview") startOverviewPolling();
    });
  }

  // =========================================================================
  // 启动入口
  // =========================================================================
  async function init() {
    bindEvents();
    initVisionCanvasEvents();
    renderHostHud();
    renderSseBadge();
    renderFleetCards();
    renderActiveVmBanner();
    renderOverviewCards();

    await Promise.all([loadOverview(), loadAccounts(), loadRecentVmLogs()]);
    startOverviewPolling();
    connectSse();
  }

  document.addEventListener("DOMContentLoaded", init);
})();
