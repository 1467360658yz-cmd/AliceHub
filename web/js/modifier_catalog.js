/**
 * AliceHub Web Player — Complete 58-Game Modifier Catalog (System 4 + System 3.5 + System 3)
 * Generated from verified linux-desktop/data/modifier-catalog.json and xsystem4/src/modifier.c.
 */

export const SYS35_MODIFIER_SPECS = Object.freeze({
  "escalayer": {
    "id": "escalayer",
    "name": "超昂天使 エスカレイヤー",
    "engine": "xsystem35",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "战斗锁定我方满 HP",
        "en": "Lock full HP in battle",
        "ja": "戦闘中に味方の HP を最大に固定"
      },
      {
        "bit": 2,
        "zh": "锁定满性欲值",
        "en": "Lock max libido",
        "ja": "リビドーを最大に固定"
      },
      {
        "bit": 4,
        "zh": "敌方 1 血秒杀",
        "en": "One-hit KO enemies",
        "ja": "敵の HP を 1 に固定"
      },
      {
        "bit": 8,
        "zh": "锁定满爱意值",
        "en": "Lock max love",
        "ja": "愛情度を最大に固定"
      }
    ],
    "locks": [
      "Lock full HP in battle",
      "Lock max libido",
      "One-hit KO enemies",
      "Lock max love"
    ],
    "actions": [],
    "resources": [],
    "charGroups": []
  },
  "daiakuji": {
    "id": "daiakuji",
    "name": "大悪司 / Daiakuji",
    "engine": "xsystem35",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "无限资金",
        "en": "Infinite Gold",
        "ja": "資金無限"
      },
      {
        "bit": 2,
        "zh": "债务清零",
        "en": "Zero Debt",
        "ja": "借金ゼロ"
      },
      {
        "bit": 4,
        "zh": "全员高体力",
        "en": "Keep High HP",
        "ja": "全員HP維持"
      },
      {
        "bit": 8,
        "zh": "满忠诚与人气",
        "en": "Max Loyalty & Popularity",
        "ja": "忠誠・人気最大"
      }
    ],
    "locks": [
      "Infinite Gold",
      "Zero Debt",
      "Keep High HP",
      "Max Loyalty & Popularity"
    ],
    "actions": [
      {
        "zh": "资金 +10000",
        "en": "Gold +10,000",
        "ja": "資金 +10000",
        "payload": "da_gold_add=10000",
        "confirm": false
      },
      {
        "zh": "资金设为 60000",
        "en": "Max Gold (60,000)",
        "ja": "資金 60000",
        "payload": "da_gold_max",
        "confirm": true
      },
      {
        "zh": "债务清零",
        "en": "Clear Debt",
        "ja": "借金ゼロ",
        "payload": "da_debt_zero",
        "confirm": true
      },
      {
        "zh": "全员体力强化 999",
        "en": "Boost All HP to 999",
        "ja": "全員HP999強化",
        "payload": "da_hp_boost",
        "confirm": true
      },
      {
        "zh": "满忠诚与店铺人气",
        "en": "Max Loyalty & Popularity",
        "ja": "忠誠・人気最大",
        "payload": "da_love_max",
        "confirm": true
      },
      {
        "zh": "区域治安最佳",
        "en": "Best Region Security",
        "ja": "地域治安良好",
        "payload": "da_security_max",
        "confirm": true
      },
      {
        "zh": "解锁全部特殊道具",
        "en": "Unlock All Special Items",
        "ja": "特殊アイテム全解放",
        "payload": "da_items_unlock",
        "confirm": true
      }
    ],
    "resources": [],
    "charGroups": []
  },
  "rance5d": {
    "id": "rance5d",
    "name": "ランス5D / Rance 5D",
    "engine": "xsystem35",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "全员满 HP",
        "en": "Party Full HP",
        "ja": "全員HP最大"
      },
      {
        "bit": 2,
        "zh": "无限迷宫行动",
        "en": "Infinite Actions",
        "ja": "迷宮行動回数無限"
      },
      {
        "bit": 4,
        "zh": "道具满耐久",
        "en": "Max Durability",
        "ja": "持ち物耐久最大"
      },
      {
        "bit": 8,
        "zh": "金块与经验玉满额",
        "en": "Max Gold & EXP Orbs",
        "ja": "金塊・超経験玉99"
      }
    ],
    "locks": [
      "Party Full HP",
      "Infinite Actions",
      "Max Durability",
      "Max Gold & EXP Orbs"
    ],
    "actions": [
      {
        "zh": "全员回满 HP",
        "en": "Full Heal Party",
        "ja": "全員HP全回復",
        "payload": "r5d_heal",
        "confirm": false
      },
      {
        "zh": "全员能力大幅强化",
        "en": "Boost All Stats",
        "ja": "全員ステータス強化",
        "payload": "r5d_stats_boost",
        "confirm": true
      },
      {
        "zh": "金块与经验玉补满 99",
        "en": "99 Gold Bars & EXP Orbs",
        "ja": "金塊・経験玉99",
        "payload": "r5d_gold_exp",
        "confirm": true
      },
      {
        "zh": "全女主好感度 100",
        "en": "Max Heroine Affection",
        "ja": "ヒロイン愛P最大",
        "payload": "r5d_love_max",
        "confirm": true
      },
      {
        "zh": "道具耐久度补满 99",
        "en": "Max Item Durability",
        "ja": "持ち物耐久99",
        "payload": "r5d_durability",
        "confirm": true
      }
    ],
    "resources": [],
    "charGroups": []
  },
  "tsumamigui": {
    "id": "tsumamigui",
    "name": "妻みぐい / Tsumamigui",
    "engine": "xsystem35",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "无限耐久力",
        "en": "Infinite Stamina",
        "ja": "耐久力無限"
      },
      {
        "bit": 2,
        "zh": "技巧等级全满",
        "en": "Max Tech Levels",
        "ja": "技巧レベル最大"
      }
    ],
    "locks": [
      "Infinite Stamina",
      "Max Tech Levels"
    ],
    "actions": [
      {
        "zh": "耐久力设为 999",
        "en": "Stamina = 999",
        "ja": "耐久力 999",
        "payload": "tm1_stamina_max",
        "confirm": true
      },
      {
        "zh": "全技巧等级设为 10",
        "en": "All Tech Lv 10",
        "ja": "全技巧レベル10",
        "payload": "tm1_tech_max",
        "confirm": true
      },
      {
        "zh": "女主等级设为 10",
        "en": "Heroine Lv 10",
        "ja": "ヒロインレベル10",
        "payload": "tm1_heroine_max",
        "confirm": true
      },
      {
        "zh": "经验值 +500",
        "en": "EXP +500",
        "ja": "経験値 +500",
        "payload": "tm1_exp_add=500",
        "confirm": false
      }
    ],
    "resources": [],
    "charGroups": []
  },
  "kichikuou": {
    "id": "kichikuou",
    "name": "鬼畜王ランス / Kichikuou Rance",
    "engine": "xsystem35",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "无限资金",
        "en": "Infinite Gold",
        "ja": "資金無限"
      },
      {
        "bit": 2,
        "zh": "我方无限行动",
        "en": "Unlimited Actions",
        "ja": "味方無限行動"
      }
    ],
    "locks": [
      "Infinite Gold",
      "Unlimited Actions"
    ],
    "actions": [
      {
        "zh": "资金 +1000（×10万G）",
        "en": "Gold +1,000",
        "ja": "資金 +1000",
        "payload": "kr_gold_add=1000",
        "confirm": false
      },
      {
        "zh": "资金拉满 60000",
        "en": "Max Gold",
        "ja": "資金最大",
        "payload": "kr_gold_max",
        "confirm": true
      },
      {
        "zh": "重置部队行动",
        "en": "Reset Unit Actions",
        "ja": "部隊行動リセット",
        "payload": "kr_reset_actions",
        "confirm": false
      }
    ],
    "resources": [],
    "charGroups": []
  },
  "kaerunyo": {
    "id": "kaerunyo",
    "name": "かえるにょ・ぱにょ〜ん / Kaerunyo Panyon",
    "engine": "xsystem35",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "无限金钱",
        "en": "Infinite Gold",
        "ja": "所持金無限"
      },
      {
        "bit": 2,
        "zh": "无限捕获绳",
        "en": "Infinite Ropes",
        "ja": "捕獲ロープ無限"
      }
    ],
    "locks": [
      "Infinite Gold",
      "Infinite Ropes"
    ],
    "actions": [
      {
        "zh": "金钱 +10000",
        "en": "Gold +10,000",
        "ja": "所持金 +10000",
        "payload": "kn_gold_add=10000",
        "confirm": false
      },
      {
        "zh": "金钱拉满 60000",
        "en": "Max Gold",
        "ja": "所持金最大",
        "payload": "kn_gold_max",
        "confirm": true
      },
      {
        "zh": "捕获绳与命中羽补满 99",
        "en": "Refill Ropes & Feathers",
        "ja": "ロープ・羽 99補充",
        "payload": "kn_items_max",
        "confirm": true
      }
    ],
    "resources": [],
    "charGroups": []
  },
  "rance04": {
    "id": "rance04",
    "name": "ランスIV / Rance IV",
    "engine": "xsystem35",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "全员满 HP 与气力",
        "en": "Party Full HP & SP",
        "ja": "全員HP・気力最大"
      },
      {
        "bit": 2,
        "zh": "敌方 1 HP 秒杀",
        "en": "Enemy 1 HP",
        "ja": "敵全員HP1"
      },
      {
        "bit": 4,
        "zh": "无限金钱",
        "en": "Infinite Gold",
        "ja": "所持金無限"
      }
    ],
    "locks": [
      "Party Full HP & SP",
      "Enemy 1 HP",
      "Infinite Gold"
    ],
    "actions": [
      {
        "zh": "金钱 +10000",
        "en": "Gold +10,000",
        "ja": "所持金 +10000",
        "payload": "r04_gold_add=10000",
        "confirm": false
      },
      {
        "zh": "金钱拉满",
        "en": "Max Gold",
        "ja": "所持金最大",
        "payload": "r04_gold_max",
        "confirm": true
      },
      {
        "zh": "全员回满 HP 与气力",
        "en": "Full Heal HP & SP",
        "ja": "全員HP・気力全回復",
        "payload": "r04_heal",
        "confirm": false
      },
      {
        "zh": "敌方 HP 设为 1",
        "en": "Enemy HP = 1",
        "ja": "敵HPを1にする",
        "payload": "r04_enemy_onehit",
        "confirm": false
      },
      {
        "zh": "重置全员行动",
        "en": "Reset Party Actions",
        "ja": "全員行動リセット",
        "payload": "r04_reset_actions",
        "confirm": false
      },
      {
        "zh": "经验值 +5000",
        "en": "EXP +5,000",
        "ja": "EXP +5000",
        "payload": "r04_exp_add=5000",
        "confirm": true
      },
      {
        "zh": "全员属性强化",
        "en": "Boost All Stats",
        "ja": "全員ステータス強化",
        "payload": "r04_stats_boost",
        "confirm": true
      }
    ],
    "resources": [],
    "charGroups": []
  },
  "tsumamigui2": {
    "id": "tsumamigui2",
    "name": "妻みぐい2 / Tsumamigui 2",
    "engine": "xsystem35",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "无限体力",
        "en": "Infinite Stamina",
        "ja": "体力無限"
      },
      {
        "bit": 2,
        "zh": "无限金钱",
        "en": "Infinite Gold",
        "ja": "所持金無限"
      },
      {
        "bit": 4,
        "zh": "零惩罚与零优树不满度",
        "en": "Zero Penalty & Discontent",
        "ja": "ペナルティ・優樹不満度0"
      }
    ],
    "locks": [
      "Infinite Stamina",
      "Infinite Gold",
      "Zero Penalty & Discontent"
    ],
    "actions": [
      {
        "zh": "体力回满",
        "en": "Max Stamina",
        "ja": "体力全回復",
        "payload": "tm2_stamina_max",
        "confirm": false
      },
      {
        "zh": "金钱 +1000",
        "en": "Gold +1,000",
        "ja": "所持金 +1000",
        "payload": "tm2_gold_add=1000",
        "confirm": false
      },
      {
        "zh": "金钱拉满",
        "en": "Max Gold",
        "ja": "所持金最大",
        "payload": "tm2_gold_max",
        "confirm": true
      },
      {
        "zh": "全属性拉满",
        "en": "Max All Stats",
        "ja": "全ステータス最大",
        "payload": "tm2_stats_max",
        "confirm": true
      },
      {
        "zh": "全女主好感拉满",
        "en": "Max Heroine Affection",
        "ja": "全ヒロイン好感度最大",
        "payload": "tm2_love_max",
        "confirm": true
      },
      {
        "zh": "清除惩罚与不满度",
        "en": "Clear Penalty & Discontent",
        "ja": "ペナルティ・不満度クリア",
        "payload": "tm2_clear_penalty",
        "confirm": false
      },
      {
        "zh": "解锁全回想",
        "en": "Unlock All Recalls",
        "ja": "全回想解放",
        "payload": "tm2_unlock_recall",
        "confirm": true
      }
    ],
    "resources": [],
    "charGroups": []
  },
  "toushin1": {
    "id": "toushin1",
    "name": "闘神都市 / Toushin Toshi",
    "engine": "xsystem35",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "锁定满 HP 与气力",
        "en": "Lock Full HP & VT",
        "ja": "HP・気力最大ロック"
      },
      {
        "bit": 2,
        "zh": "敌方 1 HP 秒杀",
        "en": "Enemy 1 HP",
        "ja": "敵HP1"
      },
      {
        "bit": 4,
        "zh": "无限金钱",
        "en": "Infinite Gold",
        "ja": "所持金無限"
      }
    ],
    "locks": [
      "Lock Full HP & VT",
      "Enemy 1 HP",
      "Infinite Gold"
    ],
    "actions": [
      {
        "zh": "金钱 +10000",
        "en": "Gold +10,000",
        "ja": "所持金 +10000",
        "payload": "t1_gold_add=10000",
        "confirm": false
      },
      {
        "zh": "金钱拉满",
        "en": "Max Gold",
        "ja": "所持金最大",
        "payload": "t1_gold_max",
        "confirm": true
      },
      {
        "zh": "回满 HP 与气力",
        "en": "Full Heal HP & VT",
        "ja": "HP・気力全回復",
        "payload": "t1_heal",
        "confirm": false
      },
      {
        "zh": "敌方 HP 设为 1",
        "en": "Enemy HP = 1",
        "ja": "敵HPを1にする",
        "payload": "t1_enemy_onehit",
        "confirm": false
      },
      {
        "zh": "经验值 +5000",
        "en": "EXP +5,000",
        "ja": "EXP +5000",
        "payload": "t1_exp_add=5000",
        "confirm": true
      },
      {
        "zh": "消耗道具补满",
        "en": "Max Consumable Items",
        "ja": "消費アイテム補充",
        "payload": "t1_items_max",
        "confirm": true
      },
      {
        "zh": "角色属性强化",
        "en": "Boost Stats",
        "ja": "ステータス強化",
        "payload": "t1_stats_boost",
        "confirm": true
      }
    ],
    "resources": [],
    "charGroups": []
  },
  "toushin2": {
    "id": "toushin2",
    "name": "闘神都市II / Toushin Toshi II",
    "engine": "xsystem35",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "锁定满 HP 与 SP",
        "en": "Lock Full HP & SP",
        "ja": "HP・SP最大ロック"
      },
      {
        "bit": 2,
        "zh": "敌方 1 HP 秒杀",
        "en": "Enemy 1 HP",
        "ja": "敵HP1"
      },
      {
        "bit": 4,
        "zh": "无限金钱",
        "en": "Infinite Gold",
        "ja": "所持金無限"
      }
    ],
    "locks": [
      "Lock Full HP & SP",
      "Enemy 1 HP",
      "Infinite Gold"
    ],
    "actions": [
      {
        "zh": "金钱 +10000",
        "en": "Gold +10,000",
        "ja": "所持金 +10000",
        "payload": "t2_gold_add=10000",
        "confirm": false
      },
      {
        "zh": "金钱拉满",
        "en": "Max Gold",
        "ja": "所持金最大",
        "payload": "t2_gold_max",
        "confirm": true
      },
      {
        "zh": "回满 HP 与 SP",
        "en": "Full Heal HP & SP",
        "ja": "HP・SP全回復",
        "payload": "t2_heal",
        "confirm": false
      },
      {
        "zh": "敌方 HP 设为 1",
        "en": "Enemy HP = 1",
        "ja": "敵HPを1にする",
        "payload": "t2_enemy_onehit",
        "confirm": false
      },
      {
        "zh": "经验值 +5000",
        "en": "EXP +5,000",
        "ja": "EXP +5000",
        "payload": "t2_exp_add=5000",
        "confirm": true
      },
      {
        "zh": "角色属性强化",
        "en": "Boost Stats",
        "ja": "ステータス強化",
        "payload": "t2_stats_boost",
        "confirm": true
      }
    ],
    "resources": [],
    "charGroups": []
  },
  "onlyyourecross": {
    "id": "onlyyourecross",
    "name": "Only you -リ・クルス- / Only You -Re Cross-",
    "engine": "xsystem35",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "全员满 HP",
        "en": "Party Full HP",
        "ja": "全員HP最大"
      },
      {
        "bit": 2,
        "zh": "敌方 1 HP 秒杀",
        "en": "Enemy 1 HP",
        "ja": "敵HP1"
      },
      {
        "bit": 4,
        "zh": "冻结大王倒计时",
        "en": "Freeze Timer",
        "ja": "魔王カウント停止"
      },
      {
        "bit": 8,
        "zh": "满汉值",
        "en": "Max Otoko",
        "ja": "漢度最大"
      }
    ],
    "locks": [
      "Party Full HP",
      "Enemy 1 HP",
      "Freeze Timer",
      "Max Otoko"
    ],
    "actions": [
      {
        "zh": "全员回满 HP",
        "en": "Full Heal Party",
        "ja": "全員HP全回復",
        "payload": "oyr_heal",
        "confirm": false
      },
      {
        "zh": "敌方 HP 设为 1",
        "en": "Enemy HP = 1",
        "ja": "敵HPを1にする",
        "payload": "oyr_enemy_onehit",
        "confirm": false
      },
      {
        "zh": "重置大王倒计时",
        "en": "Max Timer",
        "ja": "魔王カウント回復",
        "payload": "oyr_timer_max",
        "confirm": false
      },
      {
        "zh": "汉值拉满",
        "en": "Max Otoko",
        "ja": "漢度最大",
        "payload": "oyr_otoko_max",
        "confirm": false
      },
      {
        "zh": "全员属性强化",
        "en": "Boost All Stats",
        "ja": "全員ステータス強化",
        "payload": "oyr_stats_boost",
        "confirm": true
      },
      {
        "zh": "解锁全部技能",
        "en": "Unlock All Skills",
        "ja": "全スキル解放",
        "payload": "oyr_skills_unlock",
        "confirm": true
      },
      {
        "zh": "解锁全鉴赏",
        "en": "Unlock All Gallery",
        "ja": "全ギャラリー解放",
        "payload": "oyr_unlock_gallery",
        "confirm": true
      }
    ],
    "resources": [],
    "charGroups": []
  },
  "pastelchime": {
    "id": "pastelchime",
    "name": "ぱすてるチャイム / Pastel Chime",
    "engine": "xsystem35",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "全员满 HP/MP/CP",
        "en": "Party Full HP/MP/CP",
        "ja": "全員HP・MP・CP最大"
      },
      {
        "bit": 2,
        "zh": "敌方 1 HP 秒杀",
        "en": "Enemy 1 HP",
        "ja": "敵全員HP1"
      },
      {
        "bit": 4,
        "zh": "无限金钱",
        "en": "Infinite Gold",
        "ja": "所持金無限"
      }
    ],
    "locks": [
      "Party Full HP/MP/CP",
      "Enemy 1 HP",
      "Infinite Gold"
    ],
    "actions": [
      {
        "zh": "金钱 +10000",
        "en": "Gold +10,000",
        "ja": "所持金 +10000",
        "payload": "pc1_gold_add=10000",
        "confirm": false
      },
      {
        "zh": "金钱拉满",
        "en": "Max Gold",
        "ja": "所持金最大",
        "payload": "pc1_gold_max",
        "confirm": true
      },
      {
        "zh": "学分 +100",
        "en": "Credits +100",
        "ja": "単位 +100",
        "payload": "pc1_credits_add=100",
        "confirm": false
      },
      {
        "zh": "全员回满 HP/MP/CP",
        "en": "Full Heal HP/MP/CP",
        "ja": "全員HP・MP・CP全回復",
        "payload": "pc1_heal",
        "confirm": false
      },
      {
        "zh": "敌方 HP 设为 1",
        "en": "Enemy HP = 1",
        "ja": "敵HPを1にする",
        "payload": "pc1_enemy_onehit",
        "confirm": false
      },
      {
        "zh": "经验值 +5000",
        "en": "EXP +5,000",
        "ja": "EXP +5000",
        "payload": "pc1_exp_add=5000",
        "confirm": true
      },
      {
        "zh": "全女主好感拉满",
        "en": "Max Heroine Affection",
        "ja": "全ヒロイン好感度最大",
        "payload": "pc1_love_max",
        "confirm": true
      },
      {
        "zh": "全员属性强化",
        "en": "Boost All Stats",
        "ja": "全員ステータス強化",
        "payload": "pc1_stats_boost",
        "confirm": true
      }
    ],
    "resources": [],
    "charGroups": []
  },
  "dalk": {
    "id": "dalk",
    "name": "DALK",
    "engine": "xsystem35",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "全员满 HP",
        "en": "Party Full HP",
        "ja": "全員HP最大"
      },
      {
        "bit": 2,
        "zh": "敌方 1 HP 秒杀",
        "en": "Enemy 1 HP",
        "ja": "敵全員HP1"
      },
      {
        "bit": 4,
        "zh": "无限金钱",
        "en": "Infinite Gold",
        "ja": "所持金無限"
      }
    ],
    "locks": [
      "Party Full HP",
      "Enemy 1 HP",
      "Infinite Gold"
    ],
    "actions": [
      {
        "zh": "金钱 +10000",
        "en": "Gold +10,000",
        "ja": "所持金 +10000",
        "payload": "dk_gold_add=10000",
        "confirm": false
      },
      {
        "zh": "金钱拉满",
        "en": "Max Gold",
        "ja": "所持金最大",
        "payload": "dk_gold_max",
        "confirm": true
      },
      {
        "zh": "DIP 点数 +5000",
        "en": "DIP +5,000",
        "ja": "DIP +5000 増加",
        "payload": "dk_dip_add=5000",
        "confirm": false
      },
      {
        "zh": "全员回满 HP",
        "en": "Full Heal Party",
        "ja": "全員HP全回復",
        "payload": "dk_heal",
        "confirm": false
      },
      {
        "zh": "敌方 HP 设为 1",
        "en": "Enemy HP = 1",
        "ja": "敵HPを1にする",
        "payload": "dk_enemy_onehit",
        "confirm": false
      },
      {
        "zh": "回复药补满",
        "en": "Max Potions",
        "ja": "回復薬補充",
        "payload": "dk_potions_max",
        "confirm": true
      },
      {
        "zh": "经验值 +5000",
        "en": "EXP +5,000",
        "ja": "EXP +5000",
        "payload": "dk_exp_add=5000",
        "confirm": true
      },
      {
        "zh": "全员属性强化",
        "en": "Boost All Stats",
        "ja": "全員ステータス強化",
        "payload": "dk_stats_boost",
        "confirm": true
      }
    ],
    "resources": [],
    "charGroups": []
  },
  "oudouyuusha": {
    "id": "oudouyuusha",
    "name": "王道勇者 / Oudou Yuusha",
    "engine": "xsystem35",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "锁定满 HP 与 MP",
        "en": "Lock Full HP & MP",
        "ja": "HP・MP最大ロック"
      },
      {
        "bit": 2,
        "zh": "敌方 1 HP 秒杀",
        "en": "Enemy 1 HP",
        "ja": "敵HP1"
      },
      {
        "bit": 4,
        "zh": "无限金钱",
        "en": "Infinite Gold",
        "ja": "所持金無限"
      }
    ],
    "locks": [
      "Lock Full HP & MP",
      "Enemy 1 HP",
      "Infinite Gold"
    ],
    "actions": [
      {
        "zh": "金钱 +10000",
        "en": "Gold +10,000",
        "ja": "所持金 +10000",
        "payload": "oy_gold_add=10000",
        "confirm": false
      },
      {
        "zh": "金钱拉满",
        "en": "Max Gold",
        "ja": "所持金最大",
        "payload": "oy_gold_max",
        "confirm": true
      },
      {
        "zh": "回满 HP 与 MP",
        "en": "Full Heal HP & MP",
        "ja": "HP・MP全回復",
        "payload": "oy_heal",
        "confirm": false
      },
      {
        "zh": "敌方 HP 设为 1",
        "en": "Enemy HP = 1",
        "ja": "敵HPを1にする",
        "payload": "oy_enemy_onehit",
        "confirm": false
      },
      {
        "zh": "经验值 +5000",
        "en": "EXP +5,000",
        "ja": "EXP +5000",
        "payload": "oy_exp_add=5000",
        "confirm": true
      },
      {
        "zh": "解锁全部技能",
        "en": "Unlock All Skills",
        "ja": "全スキル解放",
        "payload": "oy_skills_unlock",
        "confirm": true
      },
      {
        "zh": "消耗道具补满",
        "en": "Max Items",
        "ja": "アイテム補充",
        "payload": "oy_items_max",
        "confirm": true
      },
      {
        "zh": "全员属性强化",
        "en": "Boost All Stats",
        "ja": "全員ステータス強化",
        "payload": "oy_stats_boost",
        "confirm": true
      }
    ],
    "resources": [],
    "charGroups": []
  }
});

export const SYS4_FULL_CATALOG = Object.freeze({
  "rance10": {
    "id": "rance10",
    "name": "Rance X",
    "engine": "xsystem4",
    "cheatCodes": true,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "锁定我方满生命",
        "en": "Lock party full HP",
        "ja": "味方の HP を最大に固定"
      },
      {
        "bit": 2,
        "zh": "锁定无限 AP",
        "en": "Lock infinite AP",
        "ja": "AP 無限を固定"
      },
      {
        "bit": 4,
        "zh": "锁定 999 连击加成",
        "en": "Lock 999 combo bonus",
        "ja": "999 コンボ倍率を固定"
      },
      {
        "bit": 8,
        "zh": "锁定战斗回合为 1",
        "en": "Lock battle turn to 1",
        "ja": "戦闘ターンを 1 に固定"
      },
      {
        "bit": 16,
        "zh": "敌方 1 血秒杀",
        "en": "Enemies 1 HP",
        "ja": "敵の HP を 1 に固定"
      },
      {
        "bit": 32,
        "zh": "敌方 0 攻击 0 防御",
        "en": "Enemies 0 ATK / 0 DEF",
        "ja": "敵の攻撃・防御を 0 に固定"
      },
      {
        "bit": 64,
        "zh": "全员蓄力必暴连击",
        "en": "Party charge + crit + combo",
        "ja": "味方全員にチャージ・必殺・連撃を付与"
      },
      {
        "bit": 128,
        "zh": "技能无限使用次数",
        "en": "Infinite skill uses",
        "ja": "スキル使用回数を無限に固定"
      },
      {
        "bit": 256,
        "zh": "无限悔棋打火机",
        "en": "Infinite undo lighters",
        "ja": "巻き戻しライターを無限に固定"
      },
      {
        "bit": 512,
        "zh": "资源不低于 999",
        "en": "Resources >= 999",
        "ja": "資源を 999 以上に維持"
      },
      {
        "bit": 1024,
        "zh": "宝箱 100% 掉落",
        "en": "100% treasure drop",
        "ja": "宝箱ドロップ率を 100% に固定"
      },
      {
        "bit": 2048,
        "zh": "关闭主播模式",
        "en": "Disable Streamer Mode",
        "ja": "配信者モード無効"
      }
    ],
    "locks": [
      "Lock party full HP",
      "Lock infinite AP",
      "Lock 999 combo bonus",
      "Lock battle turn to 1",
      "Enemies 1 HP",
      "Enemies 0 ATK / 0 DEF",
      "Party charge + crit + combo",
      "Infinite skill uses",
      "Infinite undo lighters",
      "Resources >= 999",
      "100% treasure drop",
      "Disable Streamer Mode"
    ],
    "actions": [
      {
        "zh": "战斗中我方血量全满",
        "en": "Full heal in battle",
        "ja": "戦闘中の味方 HP を全回復",
        "payload": {
          "cheatCode": "血量全满"
        },
        "confirm": false
      },
      {
        "zh": "击杀当前敌人",
        "en": "Defeat current enemy",
        "ja": "現在の敵を撃破",
        "payload": {
          "cheatCode": "whosyourdaddy"
        },
        "confirm": false
      },
      {
        "zh": "部队点数 +10",
        "en": "Party points +10",
        "ja": "部隊ポイント +10",
        "payload": {
          "cheatCode": "部队点数up10"
        },
        "confirm": false
      }
    ],
    "resources": [
      {
        "key": "foodTicket",
        "actionKey": "foodTicket",
        "stateKey": "foodTicket",
        "zh": "食券",
        "en": "Food Tickets",
        "ja": "食券"
      },
      {
        "key": "honor",
        "actionKey": "honor",
        "stateKey": "honor",
        "zh": "勋章",
        "en": "Honor",
        "ja": "勲章"
      },
      {
        "key": "friendPoint",
        "actionKey": "friendPoint",
        "stateKey": "friendPoint",
        "zh": "好友点数",
        "en": "Friend Points",
        "ja": "フレンドP"
      },
      {
        "key": "totalExp",
        "actionKey": "totalExp",
        "stateKey": "totalExp",
        "zh": "总经验",
        "en": "Total EXP",
        "ja": "累計EXP"
      },
      {
        "key": "partyRank",
        "actionKey": "partyRank",
        "stateKey": "partyRank",
        "zh": "部队等级",
        "en": "Party Rank",
        "ja": "部隊ランク"
      },
      {
        "key": "partyHp",
        "actionKey": "partyHp",
        "stateKey": "partyHp",
        "zh": "部队当前 HP",
        "en": "Party HP",
        "ja": "部隊現在HP"
      },
      {
        "key": "partyMaxHp",
        "actionKey": "partyMaxHp",
        "stateKey": "partyMaxHp",
        "zh": "部队最大 HP",
        "en": "Party Max HP",
        "ja": "部隊最大HP"
      },
      {
        "key": "rareLuck",
        "actionKey": "rareLuck",
        "stateKey": "rareLuck",
        "zh": "稀有掉落运",
        "en": "Rare Luck",
        "ja": "レア運"
      },
      {
        "key": "hannyZippo",
        "actionKey": "hannyZippo",
        "stateKey": "hannyZippo",
        "zh": "哈尼打火机",
        "en": "Hanny Zippo",
        "ja": "ハニージッポ"
      },
      {
        "key": "allStatusPer",
        "actionKey": "allStatusPer",
        "stateKey": "allStatusPer",
        "zh": "全属性倍率%",
        "en": "All Status %",
        "ja": "全能力倍率%"
      },
      {
        "key": "difficulty",
        "actionKey": "difficulty",
        "stateKey": "difficulty",
        "zh": "难度",
        "en": "Difficulty",
        "ja": "難易度"
      },
      {
        "key": "curseTurn",
        "actionKey": "curseTurn",
        "stateKey": "curseTurn",
        "zh": "魔人诅咒回合",
        "en": "Curse Turn",
        "ja": "呪いターン"
      }
    ],
    "charGroups": []
  },
  "dohnadohna": {
    "id": "dohnadohna",
    "name": "ドーナドーナ",
    "engine": "xsystem4",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "战斗锁定我方全员满 HP",
        "en": "Lock party full HP",
        "ja": "戦闘中に味方全員の HP を最大に固定"
      },
      {
        "bit": 2,
        "zh": "战斗锁定我方全员满 MP",
        "en": "Lock party full MP",
        "ja": "戦闘中に味方全員の MP を最大に固定"
      },
      {
        "bit": 4,
        "zh": "战斗锁定我方全员满怒气 VP",
        "en": "Lock party full VP",
        "ja": "戦闘中に味方全員の VP を最大に固定"
      },
      {
        "bit": 8,
        "zh": "战斗敌方全员 1 血秒杀",
        "en": "Enemies 1 HP in battle",
        "ja": "戦闘中の敵全員の HP を 1 に固定"
      },
      {
        "bit": 16,
        "zh": "无限资金 · 保底 99999999",
        "en": "Infinite money (>= 99,999,999)",
        "ja": "資金を 99,999,999 以上に維持"
      },
      {
        "bit": 32,
        "zh": "无限调教点 · TP 不减",
        "en": "Infinite TP",
        "ja": "TP を減らさない"
      },
      {
        "bit": 64,
        "zh": "人材满精神满避孕药不崩溃",
        "en": "Workers full mental / safe",
        "ja": "人材のメンタルを最大・安全状態に維持"
      },
      {
        "bit": 128,
        "zh": "春销营业配对倒计时锁定不减",
        "en": "Freeze shop timer",
        "ja": "営業マッチングの残り時間を固定"
      }
    ],
    "locks": [
      "Lock party full HP",
      "Lock party full MP",
      "Lock party full VP",
      "Enemies 1 HP in battle",
      "Infinite money (>= 99,999,999)",
      "Infinite TP",
      "Workers full mental / safe",
      "Freeze shop timer"
    ],
    "actions": [
      {
        "zh": "资金增加 100 万",
        "en": "Add 1,000,000 Money",
        "ja": "資金を 100 万追加",
        "payload": {
          "ddCheatAddMoney": 1000000
        },
        "confirm": false
      },
      {
        "zh": "在籍战斗成员全员状态回满",
        "en": "Full heal party HP/MP/VP",
        "ja": "戦闘メンバー全員の HP・MP・VP を全回復",
        "payload": {
          "ddCheatPartyFullHeal": true
        },
        "confirm": false
      },
      {
        "zh": "全体春销人材状态回满并治愈异常",
        "en": "Heal all workers",
        "ja": "全人材の体力回復と異常治療",
        "payload": {
          "ddCheatWorkersHeal": true
        },
        "confirm": false
      },
      {
        "zh": "全体人材属性拉满",
        "en": "Max all worker stats",
        "ja": "全人材ステータス最大",
        "payload": {
          "ddCheatWorkersMaxStats": true
        },
        "confirm": true
      },
      {
        "zh": "战斗成员一键强化",
        "en": "Super boost party",
        "ja": "戦闘メンバー一括強化",
        "payload": {
          "ddCheatPartySuperBoost": true
        },
        "confirm": true
      }
    ],
    "resources": [
      {
        "key": "ddMoney",
        "actionKey": "ddMoney",
        "stateKey": "money",
        "zh": "资金",
        "en": "Money",
        "ja": "資金"
      },
      {
        "key": "ddTp",
        "actionKey": "ddTp",
        "stateKey": "tp",
        "zh": "调教点 TP",
        "en": "TP",
        "ja": "TP"
      },
      {
        "key": "ddTpMax",
        "actionKey": "ddTpMax",
        "stateKey": "tpMax",
        "zh": "调教点上限",
        "en": "Max TP",
        "ja": "最大TP"
      }
    ],
    "charGroups": [
      {
        "listKey": "ddPlayers",
        "editKey": "ddPlayerEdit",
        "indexKey": "target",
        "scopeKey": null,
        "zh": "战斗成员",
        "en": "Party Members",
        "ja": "戦闘メンバー",
        "fields": [
          {
            "key": "level",
            "zh": "等级",
            "en": "Level",
            "ja": "レベル"
          },
          {
            "key": "exp",
            "zh": "经验",
            "en": "EXP",
            "ja": "経験値"
          },
          {
            "key": "hp",
            "zh": "当前 HP",
            "en": "Current HP",
            "ja": "現在 HP"
          },
          {
            "key": "mp",
            "zh": "当前 MP",
            "en": "Current MP",
            "ja": "現在 MP"
          },
          {
            "key": "vp",
            "zh": "VP",
            "en": "VP",
            "ja": "VP"
          },
          {
            "key": "feel",
            "zh": "干劲",
            "en": "Feel",
            "ja": "やる気"
          },
          {
            "key": "alterHp",
            "zh": "强化 HP",
            "en": "Alter HP",
            "ja": "強化 HP"
          },
          {
            "key": "alterMp",
            "zh": "强化 MP",
            "en": "Alter MP",
            "ja": "強化 MP"
          },
          {
            "key": "alterVp",
            "zh": "强化 VP",
            "en": "Alter VP",
            "ja": "強化 VP"
          },
          {
            "key": "alterPow",
            "zh": "强化攻击 POW",
            "en": "Alter POW",
            "ja": "強化攻撃 POW"
          },
          {
            "key": "alterTec",
            "zh": "强化技巧 TEC",
            "en": "Alter TEC",
            "ja": "強化技巧 TEC"
          },
          {
            "key": "alterSpd",
            "zh": "强化速度 SPD",
            "en": "Alter SPD",
            "ja": "強化速度 SPD"
          }
        ]
      },
      {
        "listKey": "ddWorkers",
        "editKey": "ddWorkerEdit",
        "indexKey": "index",
        "scopeKey": "scope",
        "zh": "春销人材",
        "en": "Workers",
        "ja": "人材",
        "fields": [
          {
            "key": "rank",
            "zh": "等级",
            "en": "Rank",
            "ja": "ランク"
          },
          {
            "key": "rarity",
            "zh": "稀有度",
            "en": "Rarity",
            "ja": "レアリティ"
          },
          {
            "key": "looks",
            "zh": "容姿",
            "en": "Looks",
            "ja": "ルックス"
          },
          {
            "key": "technic",
            "zh": "技巧",
            "en": "Technic",
            "ja": "テクニック"
          },
          {
            "key": "mental",
            "zh": "精神",
            "en": "Mental",
            "ja": "メンタル"
          },
          {
            "key": "pill",
            "zh": "避孕药",
            "en": "Pill",
            "ja": "ピル"
          }
        ]
      }
    ]
  },
  "evenicle": {
    "id": "evenicle",
    "name": "イブニクル",
    "engine": "xsystem4",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "禁止随机遇敌 · 安全步数锁定满值",
        "en": "No random encounters (safe steps locked)",
        "ja": "ランダムエンカウントなし（安全歩数を固定）"
      },
      {
        "bit": 2,
        "zh": "我方全员满 HP 锁定",
        "en": "Lock party full HP",
        "ja": "味方全員の HP を最大に固定"
      },
      {
        "bit": 4,
        "zh": "无限技能点 · SkillP 至少 99",
        "en": "Infinite SkillP (>= 99)",
        "ja": "スキルポイントを 99 以上に維持"
      },
      {
        "bit": 8,
        "zh": "无限 BP · 战斗 BP 满 5 格",
        "en": "Infinite battle BP (5 bars)",
        "ja": "戦闘 BP を最大（5 ゲージ）に固定"
      },
      {
        "bit": 16,
        "zh": "战斗敌方全员 1 血秒杀",
        "en": "Enemies 1 HP in battle",
        "ja": "戦闘中の敵全員の HP を 1 に固定"
      },
      {
        "bit": 32,
        "zh": "无限所持金 · 保底 9999999",
        "en": "Infinite gold (>= 9,999,999)",
        "ja": "所持金を 9,999,999 以上に維持"
      }
    ],
    "locks": [
      "No random encounters (safe steps locked)",
      "Lock party full HP",
      "Infinite SkillP (>= 99)",
      "Infinite battle BP (5 bars)",
      "Enemies 1 HP in battle",
      "Infinite gold (>= 9,999,999)"
    ],
    "actions": [
      {
        "zh": "所持金增加 10 万",
        "en": "Add 100,000 Gold",
        "ja": "所持金を 10 万追加",
        "payload": {
          "evCheatAddMoney": 100000
        },
        "confirm": false
      },
      {
        "zh": "所持金拉满",
        "en": "Max Gold",
        "ja": "所持金最大",
        "payload": {
          "evCheatMaxMoney": true
        },
        "confirm": true
      },
      {
        "zh": "出战角色全员满 HP 与满 5 BP",
        "en": "Full heal party HP & BP",
        "ja": "出撃キャラ全員の HP・BP を最大回復",
        "payload": {
          "evCheatPartyFullHeal": true
        },
        "confirm": false
      },
      {
        "zh": "全员技能点 999",
        "en": "Party SkillP 999",
        "ja": "全員スキルP 999",
        "payload": {
          "evCheatPartySkillP999": true
        },
        "confirm": true
      },
      {
        "zh": "清空当前遇敌危险度至安全状态",
        "en": "Clear encounter danger",
        "ja": "エンカウント危険度をリセット",
        "payload": {
          "evCheatClearEncounter": true
        },
        "confirm": false
      },
      {
        "zh": "立即触发遇敌",
        "en": "Trigger encounter",
        "ja": "エンカウント発生",
        "payload": {
          "evCheatTriggerEncounter": true
        },
        "confirm": false
      }
    ],
    "resources": [
      {
        "key": "evMoney",
        "actionKey": "evMoney",
        "stateKey": "money",
        "zh": "所持金",
        "en": "Money",
        "ja": "所持金"
      }
    ],
    "charGroups": [
      {
        "listKey": "evCharacters",
        "editKey": "evCharEdit",
        "indexKey": "target",
        "scopeKey": null,
        "zh": "角色属性",
        "en": "Characters",
        "ja": "キャラ属性",
        "fields": [
          {
            "key": "lv",
            "zh": "等级",
            "en": "Level",
            "ja": "レベル"
          },
          {
            "key": "hp",
            "zh": "当前 HP",
            "en": "Current HP",
            "ja": "現在 HP"
          },
          {
            "key": "hpMax",
            "zh": "最大 HP",
            "en": "Max HP",
            "ja": "最大 HP"
          },
          {
            "key": "atk",
            "zh": "攻击",
            "en": "ATK",
            "ja": "攻撃"
          },
          {
            "key": "def",
            "zh": "防御",
            "en": "DEF",
            "ja": "防御"
          },
          {
            "key": "mag",
            "zh": "魔力",
            "en": "MAG",
            "ja": "魔力"
          },
          {
            "key": "spd",
            "zh": "速度",
            "en": "SPD",
            "ja": "速度"
          },
          {
            "key": "skillP",
            "zh": "技能点",
            "en": "Skill P",
            "ja": "スキルP"
          },
          {
            "key": "bp",
            "zh": "BP",
            "en": "BP",
            "ja": "BP"
          }
        ]
      }
    ]
  },
  "eveniclerance": {
    "id": "eveniclerance",
    "name": "イブニクル ランス",
    "engine": "xsystem4",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "禁止随机遇敌 · 安全步数锁定满值",
        "en": "No random encounters (safe steps locked)",
        "ja": "ランダムエンカウントなし（安全歩数を固定）"
      },
      {
        "bit": 2,
        "zh": "我方全员满 HP 锁定",
        "en": "Lock party full HP",
        "ja": "味方全員の HP を最大に固定"
      },
      {
        "bit": 4,
        "zh": "无限技能点 · SkillP 至少 99",
        "en": "Infinite SkillP (>= 99)",
        "ja": "スキルポイントを 99 以上に維持"
      },
      {
        "bit": 8,
        "zh": "无限 BP · 战斗 BP 满 5 格",
        "en": "Infinite battle BP (5 bars)",
        "ja": "戦闘 BP を最大（5 ゲージ）に固定"
      },
      {
        "bit": 16,
        "zh": "战斗敌方全员 1 血秒杀",
        "en": "Enemies 1 HP in battle",
        "ja": "戦闘中の敵全員の HP を 1 に固定"
      },
      {
        "bit": 32,
        "zh": "无限所持金 · 保底 9999999",
        "en": "Infinite gold (>= 9,999,999)",
        "ja": "所持金を 9,999,999 以上に維持"
      }
    ],
    "locks": [
      "No random encounters (safe steps locked)",
      "Lock party full HP",
      "Infinite SkillP (>= 99)",
      "Infinite battle BP (5 bars)",
      "Enemies 1 HP in battle",
      "Infinite gold (>= 9,999,999)"
    ],
    "actions": [
      {
        "zh": "所持金增加 10 万",
        "en": "Add 100,000 Gold",
        "ja": "所持金を 10 万追加",
        "payload": {
          "evCheatAddMoney": 100000
        },
        "confirm": false
      },
      {
        "zh": "所持金拉满",
        "en": "Max Gold",
        "ja": "所持金最大",
        "payload": {
          "evCheatMaxMoney": true
        },
        "confirm": true
      },
      {
        "zh": "出战角色全员满 HP 与满 5 BP",
        "en": "Full heal party HP & BP",
        "ja": "出撃キャラ全員の HP・BP を最大回復",
        "payload": {
          "evCheatPartyFullHeal": true
        },
        "confirm": false
      },
      {
        "zh": "全员技能点 999",
        "en": "Party SkillP 999",
        "ja": "全員スキルP 999",
        "payload": {
          "evCheatPartySkillP999": true
        },
        "confirm": true
      },
      {
        "zh": "清空当前遇敌危险度至安全状态",
        "en": "Clear encounter danger",
        "ja": "エンカウント危険度をリセット",
        "payload": {
          "evCheatClearEncounter": true
        },
        "confirm": false
      },
      {
        "zh": "立即触发遇敌",
        "en": "Trigger encounter",
        "ja": "エンカウント発生",
        "payload": {
          "evCheatTriggerEncounter": true
        },
        "confirm": false
      }
    ],
    "resources": [
      {
        "key": "evMoney",
        "actionKey": "evMoney",
        "stateKey": "money",
        "zh": "所持金",
        "en": "Money",
        "ja": "所持金"
      }
    ],
    "charGroups": [
      {
        "listKey": "evCharacters",
        "editKey": "evCharEdit",
        "indexKey": "target",
        "scopeKey": null,
        "zh": "角色属性",
        "en": "Characters",
        "ja": "キャラ属性",
        "fields": [
          {
            "key": "lv",
            "zh": "等级",
            "en": "Level",
            "ja": "レベル"
          },
          {
            "key": "hp",
            "zh": "当前 HP",
            "en": "Current HP",
            "ja": "現在 HP"
          },
          {
            "key": "hpMax",
            "zh": "最大 HP",
            "en": "Max HP",
            "ja": "最大 HP"
          },
          {
            "key": "atk",
            "zh": "攻击",
            "en": "ATK",
            "ja": "攻撃"
          },
          {
            "key": "def",
            "zh": "防御",
            "en": "DEF",
            "ja": "防御"
          },
          {
            "key": "mag",
            "zh": "魔力",
            "en": "MAG",
            "ja": "魔力"
          },
          {
            "key": "spd",
            "zh": "速度",
            "en": "SPD",
            "ja": "速度"
          },
          {
            "key": "skillP",
            "zh": "技能点",
            "en": "Skill P",
            "ja": "スキルP"
          },
          {
            "key": "bp",
            "zh": "BP",
            "en": "BP",
            "ja": "BP"
          }
        ]
      }
    ]
  },
  "eveniclegaiden": {
    "id": "eveniclegaiden",
    "name": "イブニクル 外伝",
    "engine": "xsystem4",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "禁止随机遇敌 · 安全步数锁定满值",
        "en": "No random encounters (safe steps locked)",
        "ja": "ランダムエンカウントなし（安全歩数を固定）"
      },
      {
        "bit": 2,
        "zh": "我方全员满 HP 锁定",
        "en": "Lock party full HP",
        "ja": "味方全員の HP を最大に固定"
      },
      {
        "bit": 4,
        "zh": "无限技能点 · SkillP 至少 99",
        "en": "Infinite SkillP (>= 99)",
        "ja": "スキルポイントを 99 以上に維持"
      },
      {
        "bit": 8,
        "zh": "无限 BP · 战斗 BP 满 5 格",
        "en": "Infinite battle BP (5 bars)",
        "ja": "戦闘 BP を最大（5 ゲージ）に固定"
      },
      {
        "bit": 16,
        "zh": "战斗敌方全员 1 血秒杀",
        "en": "Enemies 1 HP in battle",
        "ja": "戦闘中の敵全員の HP を 1 に固定"
      },
      {
        "bit": 32,
        "zh": "无限所持金 · 保底 9999999",
        "en": "Infinite gold (>= 9,999,999)",
        "ja": "所持金を 9,999,999 以上に維持"
      }
    ],
    "locks": [
      "No random encounters (safe steps locked)",
      "Lock party full HP",
      "Infinite SkillP (>= 99)",
      "Infinite battle BP (5 bars)",
      "Enemies 1 HP in battle",
      "Infinite gold (>= 9,999,999)"
    ],
    "actions": [
      {
        "zh": "所持金增加 10 万",
        "en": "Add 100,000 Gold",
        "ja": "所持金を 10 万追加",
        "payload": {
          "evCheatAddMoney": 100000
        },
        "confirm": false
      },
      {
        "zh": "所持金拉满",
        "en": "Max Gold",
        "ja": "所持金最大",
        "payload": {
          "evCheatMaxMoney": true
        },
        "confirm": true
      },
      {
        "zh": "出战角色全员满 HP 与满 5 BP",
        "en": "Full heal party HP & BP",
        "ja": "出撃キャラ全員の HP・BP を最大回復",
        "payload": {
          "evCheatPartyFullHeal": true
        },
        "confirm": false
      },
      {
        "zh": "全员技能点 999",
        "en": "Party SkillP 999",
        "ja": "全員スキルP 999",
        "payload": {
          "evCheatPartySkillP999": true
        },
        "confirm": true
      },
      {
        "zh": "清空当前遇敌危险度至安全状态",
        "en": "Clear encounter danger",
        "ja": "エンカウント危険度をリセット",
        "payload": {
          "evCheatClearEncounter": true
        },
        "confirm": false
      },
      {
        "zh": "立即触发遇敌",
        "en": "Trigger encounter",
        "ja": "エンカウント発生",
        "payload": {
          "evCheatTriggerEncounter": true
        },
        "confirm": false
      }
    ],
    "resources": [
      {
        "key": "evMoney",
        "actionKey": "evMoney",
        "stateKey": "money",
        "zh": "所持金",
        "en": "Money",
        "ja": "所持金"
      }
    ],
    "charGroups": [
      {
        "listKey": "evCharacters",
        "editKey": "evCharEdit",
        "indexKey": "target",
        "scopeKey": null,
        "zh": "角色属性",
        "en": "Characters",
        "ja": "キャラ属性",
        "fields": [
          {
            "key": "lv",
            "zh": "等级",
            "en": "Level",
            "ja": "レベル"
          },
          {
            "key": "hp",
            "zh": "当前 HP",
            "en": "Current HP",
            "ja": "現在 HP"
          },
          {
            "key": "hpMax",
            "zh": "最大 HP",
            "en": "Max HP",
            "ja": "最大 HP"
          },
          {
            "key": "atk",
            "zh": "攻击",
            "en": "ATK",
            "ja": "攻撃"
          },
          {
            "key": "def",
            "zh": "防御",
            "en": "DEF",
            "ja": "防御"
          },
          {
            "key": "mag",
            "zh": "魔力",
            "en": "MAG",
            "ja": "魔力"
          },
          {
            "key": "spd",
            "zh": "速度",
            "en": "SPD",
            "ja": "速度"
          },
          {
            "key": "skillP",
            "zh": "技能点",
            "en": "Skill P",
            "ja": "スキルP"
          },
          {
            "key": "bp",
            "zh": "BP",
            "en": "BP",
            "ja": "BP"
          }
        ]
      }
    ]
  },
  "sengokurance": {
    "id": "sengokurance",
    "name": "戦国ランス",
    "engine": "xsystem4",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "无限军资金",
        "en": "Infinite war funds",
        "ja": "軍資金無限"
      },
      {
        "bit": 2,
        "zh": "无限行动次数",
        "en": "Infinite action points",
        "ja": "行動回数無限"
      },
      {
        "bit": 4,
        "zh": "最大满足度",
        "en": "Max satisfaction",
        "ja": "満足度最大"
      },
      {
        "bit": 8,
        "zh": "我方兵力与技数全满",
        "en": "Full troops and skill uses",
        "ja": "味方の兵数と技回数を最大に固定"
      },
      {
        "bit": 16,
        "zh": "敌方兵力锁定为 1",
        "en": "Set enemy troops to 1",
        "ja": "敵兵数を 1 に固定"
      },
      {
        "bit": 32,
        "zh": "武将无限行动",
        "en": "Unlimited commander actions",
        "ja": "武将の行動回数無限"
      }
    ],
    "locks": [
      "Infinite war funds",
      "Infinite action points",
      "Max satisfaction",
      "Full troops and skill uses",
      "Set enemy troops to 1",
      "Unlimited commander actions"
    ],
    "actions": [
      {
        "zh": "回满行动点",
        "en": "Refill AP",
        "ja": "行動力全回復",
        "payload": {
          "srRefillAp": true
        },
        "confirm": false
      },
      {
        "zh": "全武将回满兵力",
        "en": "Heal All Troops",
        "ja": "全武将兵数回復",
        "payload": {
          "srHealAllTroops": true
        },
        "confirm": false
      },
      {
        "zh": "重置全武将行动",
        "en": "Reset All Actions",
        "ja": "全武将行動リセット",
        "payload": {
          "srResetAllActions": true
        },
        "confirm": false
      },
      {
        "zh": "全武将强化",
        "en": "Boost All Generals",
        "ja": "全武将強化",
        "payload": {
          "srBoostAllParty": true
        },
        "confirm": true
      },
      {
        "zh": "解锁多周目与通关奖励",
        "en": "Unlock NG+ & Clear Bonuses",
        "ja": "周回・クリア特典解放",
        "payload": {
          "srUnlockNgPlus": true
        },
        "confirm": true
      },
      {
        "zh": "解锁全 CG 与 BGM",
        "en": "Unlock All CG & BGM",
        "ja": "全 CG・BGM 解放",
        "payload": {
          "srUnlockGallery": true
        },
        "confirm": true
      }
    ],
    "resources": [
      {
        "key": "srGold",
        "actionKey": "srGold",
        "stateKey": "gold",
        "zh": "军资金",
        "en": "Gold",
        "ja": "軍資金"
      },
      {
        "key": "srAp",
        "actionKey": "srAp",
        "stateKey": "ap",
        "zh": "行动力",
        "en": "AP",
        "ja": "行動力"
      },
      {
        "key": "srApMax",
        "actionKey": "srApMax",
        "stateKey": "apMax",
        "zh": "行动力上限",
        "en": "Max AP",
        "ja": "最大行動力"
      },
      {
        "key": "srSatisfaction",
        "actionKey": "srSatisfaction",
        "stateKey": "satisfaction",
        "zh": "满足度",
        "en": "Satisfaction",
        "ja": "満足度"
      },
      {
        "key": "srTroopLimit",
        "actionKey": "srTroopLimit",
        "stateKey": "troopLimit",
        "zh": "兵力上限",
        "en": "Troop Limit",
        "ja": "兵力上限"
      },
      {
        "key": "srClearPoints",
        "actionKey": "srClearPoints",
        "stateKey": "clearPoints",
        "zh": "周目点数",
        "en": "Clear Points",
        "ja": "クリアP"
      }
    ],
    "charGroups": [
      {
        "listKey": "srCharacters",
        "editKey": "srCharEdit",
        "indexKey": "charIdx",
        "scopeKey": "factionIdx",
        "zh": "武将属性",
        "en": "Generals",
        "ja": "武将",
        "fields": [
          {
            "key": "troops",
            "zh": "兵力",
            "en": "Troops",
            "ja": "兵数"
          },
          {
            "key": "troopsMax",
            "zh": "最大兵力",
            "en": "Max Troops",
            "ja": "最大兵数"
          },
          {
            "key": "atk",
            "zh": "攻击",
            "en": "ATK",
            "ja": "攻撃"
          },
          {
            "key": "def",
            "zh": "防御",
            "en": "DEF",
            "ja": "防御"
          },
          {
            "key": "intel",
            "zh": "智力",
            "en": "INT",
            "ja": "知"
          },
          {
            "key": "spd",
            "zh": "速度",
            "en": "SPD",
            "ja": "速度"
          },
          {
            "key": "wazaNow",
            "zh": "特技次数",
            "en": "Skill Uses",
            "ja": "特技回数"
          },
          {
            "key": "wazaMax",
            "zh": "特技上限",
            "en": "Max Skill Uses",
            "ja": "最大特技"
          }
        ]
      }
    ]
  },
  "rance01": {
    "id": "rance01",
    "name": "Rance 01",
    "engine": "xsystem4",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "锁定我方满 HP",
        "en": "Lock full HP",
        "ja": "味方の HP を最大に固定"
      },
      {
        "bit": 2,
        "zh": "敌方 1 血秒杀",
        "en": "Enemies 1 HP",
        "ja": "敵の HP を 1 に固定"
      },
      {
        "bit": 4,
        "zh": "锁定无限所持金",
        "en": "Lock infinite gold",
        "ja": "所持金を無限に固定"
      },
      {
        "bit": 8,
        "zh": "宝箱与卡片必掉",
        "en": "Guaranteed chest and card drops",
        "ja": "宝箱とカードのドロップ率 100%"
      },
      {
        "bit": 16,
        "zh": "免疫异常状态",
        "en": "Prevent status ailments",
        "ja": "状態異常無効"
      }
    ],
    "locks": [
      "Lock full HP",
      "Enemies 1 HP",
      "Lock infinite gold",
      "Guaranteed chest and card drops",
      "Prevent status ailments"
    ],
    "actions": [
      {
        "zh": "全状态回满",
        "en": "Full Heal",
        "ja": "HP 全回復",
        "payload": {
          "r01HealFull": true
        },
        "confirm": false
      },
      {
        "zh": "筹码上限最大",
        "en": "Max Chip Cap",
        "ja": "チップ上限最大",
        "payload": {
          "r01MaxChipCap": true
        },
        "confirm": true
      },
      {
        "zh": "解锁全 CG 与画廊",
        "en": "Unlock Gallery",
        "ja": "全ギャラリー解放",
        "payload": {
          "r01UnlockGallery": true
        },
        "confirm": true
      }
    ],
    "resources": [
      {
        "key": "r01Gold",
        "actionKey": "r01Gold",
        "stateKey": "gold",
        "zh": "所持金",
        "en": "Gold",
        "ja": "所持金"
      },
      {
        "key": "r01Level",
        "actionKey": "r01Level",
        "stateKey": "level",
        "zh": "等级",
        "en": "Level",
        "ja": "レベル"
      },
      {
        "key": "r01MaxLevelCap",
        "actionKey": "r01MaxLevelCap",
        "stateKey": "maxLevelCap",
        "zh": "等级上限",
        "en": "Level Cap",
        "ja": "レベル上限"
      },
      {
        "key": "r01Hp",
        "actionKey": "r01Hp",
        "stateKey": "hp",
        "zh": "当前 HP",
        "en": "HP",
        "ja": "現在HP"
      },
      {
        "key": "r01MaxHp",
        "actionKey": "r01MaxHp",
        "stateKey": "maxHp",
        "zh": "最大 HP",
        "en": "Max HP",
        "ja": "最大HP"
      },
      {
        "key": "r01Exp",
        "actionKey": "r01Exp",
        "stateKey": "exp",
        "zh": "经验值",
        "en": "EXP",
        "ja": "経験値"
      },
      {
        "key": "r01Luck",
        "actionKey": "r01Luck",
        "stateKey": "luck",
        "zh": "幸运",
        "en": "Luck",
        "ja": "運"
      }
    ],
    "charGroups": []
  },
  "rance02": {
    "id": "rance02",
    "name": "Rance 02",
    "engine": "xsystem4",
    "cheatCodes": false,
    "encounterControl": true,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "我方全员满 HP 与 SP",
        "en": "Full party HP and SP",
        "ja": "味方全員の HP と SP を最大に固定"
      },
      {
        "bit": 2,
        "zh": "敌方一击必杀",
        "en": "One-hit kills",
        "ja": "敵を一撃で倒す"
      },
      {
        "bit": 4,
        "zh": "锁定无限所持金",
        "en": "Lock infinite gold",
        "ja": "所持金を無限に固定"
      },
      {
        "bit": 8,
        "zh": "无限消耗品",
        "en": "Infinite consumables",
        "ja": "消耗アイテム無限"
      },
      {
        "bit": 16,
        "zh": "禁止随机遇敌",
        "en": "Disable random encounters",
        "ja": "ランダムエンカウント無効"
      }
    ],
    "locks": [
      "Full party HP and SP",
      "One-hit kills",
      "Lock infinite gold",
      "Infinite consumables",
      "Disable random encounters"
    ],
    "actions": [
      {
        "zh": "全员回满 HP/SP",
        "en": "Full Heal Party",
        "ja": "全員HP・SP全回復",
        "payload": {
          "r02HealAll": true
        },
        "confirm": false
      },
      {
        "zh": "补满消耗道具",
        "en": "Refill Consumables",
        "ja": "消耗品補充",
        "payload": {
          "r02SupplyItems": true
        },
        "confirm": true
      },
      {
        "zh": "遇敌率 0%（不遇敌）",
        "en": "Encounter Rate 0%",
        "ja": "エンカウント率 0%",
        "payload": {
          "r02EncountRate": 0
        },
        "confirm": false
      },
      {
        "zh": "遇敌率 50%",
        "en": "Encounter Rate 50%",
        "ja": "エンカウント率 50%",
        "payload": {
          "r02EncountRate": 50
        },
        "confirm": false
      },
      {
        "zh": "遇敌率 100%（默认）",
        "en": "Encounter Rate 100%",
        "ja": "エンカウント率 100%",
        "payload": {
          "r02EncountRate": 100
        },
        "confirm": false
      },
      {
        "zh": "遇敌率 200%",
        "en": "Encounter Rate 200%",
        "ja": "エンカウント率 200%",
        "payload": {
          "r02EncountRate": 200
        },
        "confirm": false
      },
      {
        "zh": "清空遇敌步数计数",
        "en": "Clear Encounter Steps",
        "ja": "エンカウント歩数クリア",
        "payload": {
          "r02EncountClear": true
        },
        "confirm": false
      },
      {
        "zh": "下一步强制遇敌",
        "en": "Trigger Encounter Next Step",
        "ja": "次歩で強制エンカウント",
        "payload": {
          "r02EncountTrigger": true
        },
        "confirm": false
      },
      {
        "zh": "解锁全 CG 与通关标记",
        "en": "Unlock Gallery & Clear Flags",
        "ja": "全 CG・クリアフラグ解放",
        "payload": {
          "r02UnlockGallery": true
        },
        "confirm": true
      }
    ],
    "resources": [
      {
        "key": "r02Gold",
        "actionKey": "r02Gold",
        "stateKey": "gold",
        "zh": "所持金",
        "en": "Gold",
        "ja": "所持金"
      },
      {
        "key": "r02Karma",
        "actionKey": "r02Karma",
        "stateKey": "karma",
        "zh": "业力值",
        "en": "Karma",
        "ja": "カルマ"
      },
      {
        "key": "r02EncountRate",
        "actionKey": "r02EncountRate",
        "stateKey": "encountRate",
        "zh": "遇敌率%",
        "en": "Encounter Rate %",
        "ja": "エンカウント率%"
      }
    ],
    "charGroups": [
      {
        "listKey": "r02Characters",
        "editKey": "r02CharEdit",
        "indexKey": "target",
        "scopeKey": null,
        "zh": "角色属性",
        "en": "Characters",
        "ja": "キャラ属性",
        "fields": [
          {
            "key": "lv",
            "zh": "等级",
            "en": "Level",
            "ja": "レベル"
          },
          {
            "key": "hp",
            "zh": "当前 HP",
            "en": "Current HP",
            "ja": "現在 HP"
          },
          {
            "key": "hpMax",
            "zh": "最大 HP",
            "en": "Max HP",
            "ja": "最大 HP"
          },
          {
            "key": "sp",
            "zh": "当前 SP",
            "en": "Current SP",
            "ja": "現在 SP"
          },
          {
            "key": "spMax",
            "zh": "最大 SP",
            "en": "Max SP",
            "ja": "最大 SP"
          },
          {
            "key": "atk",
            "zh": "攻击",
            "en": "ATK",
            "ja": "攻撃"
          },
          {
            "key": "def",
            "zh": "防御",
            "en": "DEF",
            "ja": "防御"
          },
          {
            "key": "spd",
            "zh": "速度",
            "en": "SPD",
            "ja": "速度"
          },
          {
            "key": "exp",
            "zh": "经验",
            "en": "EXP",
            "ja": "経験値"
          }
        ]
      }
    ]
  },
  "rance03": {
    "id": "rance03",
    "name": "Rance 03",
    "engine": "xsystem4",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "我方 HP 不减",
        "en": "Prevent party HP loss",
        "ja": "味方の HP が減らない"
      },
      {
        "bit": 2,
        "zh": "技能零冷却",
        "en": "No skill cooldowns",
        "ja": "スキルのクールタイムなし"
      },
      {
        "bit": 4,
        "zh": "无限道具",
        "en": "Infinite items",
        "ja": "アイテム無限"
      },
      {
        "bit": 8,
        "zh": "战利品必掉",
        "en": "Guaranteed loot drops",
        "ja": "ドロップ率 100%"
      },
      {
        "bit": 16,
        "zh": "敌方一击必杀",
        "en": "One-hit kills",
        "ja": "敵を一撃で倒す"
      }
    ],
    "locks": [
      "Prevent party HP loss",
      "No skill cooldowns",
      "Infinite items",
      "Guaranteed loot drops",
      "One-hit kills"
    ],
    "actions": [
      {
        "zh": "全员回满 HP",
        "en": "Full Heal Party",
        "ja": "全員HP全回復",
        "payload": {
          "r03HealAllParty": true
        },
        "confirm": false
      },
      {
        "zh": "全员经验最大化",
        "en": "Max All EXP",
        "ja": "全員経験値最大",
        "payload": {
          "r03MaxAllExp": true
        },
        "confirm": true
      }
    ],
    "resources": [
      {
        "key": "r03Gold",
        "actionKey": "r03Gold",
        "stateKey": "gold",
        "zh": "所持金",
        "en": "Gold",
        "ja": "所持金"
      }
    ],
    "charGroups": [
      {
        "listKey": "r03Characters",
        "editKey": "r03CharEdit",
        "indexKey": "target",
        "scopeKey": null,
        "zh": "角色属性",
        "en": "Characters",
        "ja": "キャラ属性",
        "fields": [
          {
            "key": "lv",
            "zh": "等级",
            "en": "Level",
            "ja": "レベル"
          },
          {
            "key": "hp",
            "zh": "当前 HP",
            "en": "Current HP",
            "ja": "現在 HP"
          },
          {
            "key": "hpMax",
            "zh": "最大 HP",
            "en": "Max HP",
            "ja": "最大 HP"
          },
          {
            "key": "atk",
            "zh": "攻击",
            "en": "ATK",
            "ja": "攻撃"
          },
          {
            "key": "def",
            "zh": "防御",
            "en": "DEF",
            "ja": "防御"
          },
          {
            "key": "mag",
            "zh": "魔力",
            "en": "MAG",
            "ja": "魔力"
          },
          {
            "key": "res",
            "zh": "魔防",
            "en": "RES",
            "ja": "魔防"
          },
          {
            "key": "spd",
            "zh": "速度",
            "en": "SPD",
            "ja": "速度"
          },
          {
            "key": "exp",
            "zh": "经验",
            "en": "EXP",
            "ja": "経験値"
          }
        ]
      }
    ]
  },
  "rance08": {
    "id": "rance08",
    "name": "Rance Quest Magnum",
    "engine": "xsystem4",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "锁定我方满 HP",
        "en": "Lock full HP",
        "ja": "味方の HP を最大に固定"
      },
      {
        "bit": 2,
        "zh": "敌方一击必杀",
        "en": "One-hit kills",
        "ja": "敵を一撃で倒す"
      },
      {
        "bit": 4,
        "zh": "无限技能次数",
        "en": "Infinite skill uses",
        "ja": "スキル使用回数無限"
      },
      {
        "bit": 8,
        "zh": "魔剑满蓄力",
        "en": "Max Magnum charge",
        "ja": "マグナム力最大"
      },
      {
        "bit": 16,
        "zh": "锁定无限所持金",
        "en": "Lock infinite gold",
        "ja": "所持金を無限に固定"
      },
      {
        "bit": 32,
        "zh": "禁止随机遇敌",
        "en": "Disable random encounters",
        "ja": "ランダムエンカウント無効"
      }
    ],
    "locks": [
      "Lock full HP",
      "One-hit kills",
      "Infinite skill uses",
      "Max Magnum charge",
      "Lock infinite gold",
      "Disable random encounters"
    ],
    "actions": [
      {
        "zh": "全员回满 HP",
        "en": "Full Heal Party",
        "ja": "全員HP全回復",
        "payload": {
          "r08HealAllParty": true
        },
        "confirm": false
      },
      {
        "zh": "魔剑蓄力拉满",
        "en": "Max Magnum Charge",
        "ja": "マグナム最大",
        "payload": {
          "r08MagnumMax": true
        },
        "confirm": false
      }
    ],
    "resources": [
      {
        "key": "r08Gold",
        "actionKey": "r08Gold",
        "stateKey": "gold",
        "zh": "所持金",
        "en": "Gold",
        "ja": "所持金"
      },
      {
        "key": "r08Fame",
        "actionKey": "r08Fame",
        "stateKey": "fame",
        "zh": "名声",
        "en": "Fame",
        "ja": "名声"
      },
      {
        "key": "r08FameMax",
        "actionKey": "r08FameMax",
        "stateKey": "fameMax",
        "zh": "名声上限",
        "en": "Max Fame",
        "ja": "最大名声"
      }
    ],
    "charGroups": [
      {
        "listKey": "r08Characters",
        "editKey": "r08CharEdit",
        "indexKey": "target",
        "scopeKey": null,
        "zh": "角色属性",
        "en": "Characters",
        "ja": "キャラ属性",
        "fields": [
          {
            "key": "lv",
            "zh": "等级",
            "en": "Level",
            "ja": "レベル"
          },
          {
            "key": "lvMax",
            "zh": "等级上限",
            "en": "Level Cap",
            "ja": "レベル上限"
          },
          {
            "key": "hp",
            "zh": "当前 HP",
            "en": "Current HP",
            "ja": "現在 HP"
          },
          {
            "key": "hpMax",
            "zh": "最大 HP",
            "en": "Max HP",
            "ja": "最大 HP"
          },
          {
            "key": "atk",
            "zh": "攻击",
            "en": "ATK",
            "ja": "攻撃"
          },
          {
            "key": "def",
            "zh": "防御",
            "en": "DEF",
            "ja": "防御"
          },
          {
            "key": "mag",
            "zh": "魔力",
            "en": "MAG",
            "ja": "魔力"
          },
          {
            "key": "res",
            "zh": "魔防",
            "en": "RES",
            "ja": "魔防"
          },
          {
            "key": "spd",
            "zh": "速度",
            "en": "SPD",
            "ja": "速度"
          },
          {
            "key": "exp",
            "zh": "经验",
            "en": "EXP",
            "ja": "経験値"
          }
        ]
      }
    ]
  },
  "rance09": {
    "id": "rance09",
    "name": "Rance 09",
    "engine": "xsystem4",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "我方无伤满 HP",
        "en": "Party invulnerability and full HP",
        "ja": "味方無敵・HP 最大"
      },
      {
        "bit": 2,
        "zh": "敌方一击必杀",
        "en": "One-hit kills",
        "ja": "敵を一撃で倒す"
      },
      {
        "bit": 4,
        "zh": "无限行动",
        "en": "Unlimited actions",
        "ja": "行動回数無限"
      },
      {
        "bit": 8,
        "zh": "金币必掉",
        "en": "Guaranteed gold drops",
        "ja": "ゴールドのドロップ率 100%"
      },
      {
        "bit": 16,
        "zh": "无限资源",
        "en": "Infinite resources",
        "ja": "資源無限"
      }
    ],
    "locks": [
      "Party invulnerability and full HP",
      "One-hit kills",
      "Unlimited actions",
      "Guaranteed gold drops",
      "Infinite resources"
    ],
    "actions": [
      {
        "zh": "全员回满 HP",
        "en": "Full Heal Party",
        "ja": "全員HP全回復",
        "payload": {
          "r09HealAllParty": true
        },
        "confirm": false
      },
      {
        "zh": "全员技能强化拉满",
        "en": "Max All Skill Upgrades",
        "ja": "全員スキル最大強化",
        "payload": {
          "r09MaxAllSkillUp": true
        },
        "confirm": true
      }
    ],
    "resources": [
      {
        "key": "r09Gold",
        "actionKey": "r09Gold",
        "stateKey": "gold",
        "zh": "所持金",
        "en": "Gold",
        "ja": "所持金"
      },
      {
        "key": "r09SeimaPoint",
        "actionKey": "r09SeimaPoint",
        "stateKey": "seimaPoint",
        "zh": "圣魔点数",
        "en": "Seima Points",
        "ja": "聖魔P"
      },
      {
        "key": "r09SeimaStone",
        "actionKey": "r09SeimaStone",
        "stateKey": "seimaStone",
        "zh": "圣魔石",
        "en": "Seima Stones",
        "ja": "聖魔石"
      }
    ],
    "charGroups": [
      {
        "listKey": "r09Characters",
        "editKey": "r09CharEdit",
        "indexKey": "target",
        "scopeKey": null,
        "zh": "角色属性",
        "en": "Characters",
        "ja": "キャラ属性",
        "fields": [
          {
            "key": "lv",
            "zh": "等级",
            "en": "Level",
            "ja": "レベル"
          },
          {
            "key": "hp",
            "zh": "当前 HP",
            "en": "Current HP",
            "ja": "現在 HP"
          },
          {
            "key": "hpMax",
            "zh": "最大 HP",
            "en": "Max HP",
            "ja": "最大 HP"
          },
          {
            "key": "atk",
            "zh": "攻击",
            "en": "ATK",
            "ja": "攻撃"
          },
          {
            "key": "def",
            "zh": "防御",
            "en": "DEF",
            "ja": "防御"
          },
          {
            "key": "mag",
            "zh": "魔力",
            "en": "MAG",
            "ja": "魔力"
          },
          {
            "key": "res",
            "zh": "魔防",
            "en": "RES",
            "ja": "魔防"
          },
          {
            "key": "hit",
            "zh": "命中",
            "en": "HIT",
            "ja": "命中"
          },
          {
            "key": "eva",
            "zh": "回避",
            "en": "EVA",
            "ja": "回避"
          },
          {
            "key": "mov",
            "zh": "移动",
            "en": "MOV",
            "ja": "移動"
          },
          {
            "key": "exp",
            "zh": "经验",
            "en": "EXP",
            "ja": "経験値"
          }
        ]
      }
    ]
  },
  "rance06": {
    "id": "rance06",
    "name": "兰斯 6 / Rance 06",
    "engine": "xsystem4",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "无限金钱",
        "en": "Infinite Gold",
        "ja": "所持金無限"
      },
      {
        "bit": 2,
        "zh": "我方满 HP 与行动力",
        "en": "Party Full HP & AP",
        "ja": "味方HP・活動力最大"
      },
      {
        "bit": 4,
        "zh": "敌方 1 HP 秒杀",
        "en": "Enemy 1 HP",
        "ja": "敵全員HP1"
      },
      {
        "bit": 8,
        "zh": "无限消耗品",
        "en": "Infinite Items",
        "ja": "消費アイテム無限"
      },
      {
        "bit": 16,
        "zh": "最高开运值",
        "en": "Max Luck",
        "ja": "開運最大"
      }
    ],
    "locks": [
      "Infinite Gold",
      "Party Full HP & AP",
      "Enemy 1 HP",
      "Infinite Items",
      "Max Luck"
    ],
    "actions": [
      {
        "zh": "金钱 +10 万",
        "en": "Gold +100K",
        "ja": "所持金 +10万",
        "payload": {
          "addGold": 100000
        },
        "confirm": false
      },
      {
        "zh": "金钱设为 9999999",
        "en": "Set Gold 9,999,999",
        "ja": "所持金 9999999",
        "payload": {
          "gold": 9999999
        },
        "confirm": true
      },
      {
        "zh": "全员回满 HP 与行动力",
        "en": "Full Heal Party",
        "ja": "全員HP・活動力全回復",
        "payload": {
          "cheat": "fullHeal"
        },
        "confirm": false
      },
      {
        "zh": "敌方 HP 设为 1",
        "en": "Enemy HP = 1",
        "ja": "敵HPを1にする",
        "payload": {
          "cheat": "enemy1Hp"
        },
        "confirm": false
      },
      {
        "zh": "持有道具补满 99",
        "en": "Refill Held Items to 99",
        "ja": "所持アイテム99補充",
        "payload": {
          "cheat": "maxItems"
        },
        "confirm": true
      },
      {
        "zh": "全员一键强化",
        "en": "Boost All Characters",
        "ja": "全員一括強化",
        "payload": {
          "exCharEdit": {
            "target": -1,
            "lv": 99,
            "lvMax": 99,
            "hp": 9999,
            "hpMax": 9999,
            "ap": 99,
            "apMax": 99,
            "atk": 999,
            "def": 999,
            "mag": 999,
            "res": 999,
            "hit": 200,
            "eva": 100,
            "fullHeal": true
          }
        },
        "confirm": true
      }
    ],
    "resources": [
      {
        "key": "gold",
        "actionKey": "gold",
        "stateKey": "gold",
        "zh": "金钱",
        "en": "Gold",
        "ja": "所持金"
      },
      {
        "key": "luck",
        "actionKey": "luck",
        "stateKey": "luck",
        "zh": "开运值",
        "en": "Luck",
        "ja": "開運"
      }
    ],
    "charGroups": [
      {
        "listKey": "exCharacters",
        "editKey": "exCharEdit",
        "indexKey": "target",
        "scopeKey": null,
        "zh": "角色属性",
        "en": "Characters",
        "ja": "キャラ属性",
        "fields": [
          {
            "key": "lv",
            "zh": "等级",
            "en": "Level",
            "ja": "レベル"
          },
          {
            "key": "lvMax",
            "zh": "等级上限",
            "en": "Level Cap",
            "ja": "レベル上限"
          },
          {
            "key": "hp",
            "zh": "当前 HP",
            "en": "Current HP",
            "ja": "現在 HP"
          },
          {
            "key": "hpMax",
            "zh": "最大 HP",
            "en": "Max HP",
            "ja": "最大 HP"
          },
          {
            "key": "ap",
            "zh": "行动点",
            "en": "AP",
            "ja": "行動力"
          },
          {
            "key": "apMax",
            "zh": "行动上限",
            "en": "Max AP",
            "ja": "行動上限"
          },
          {
            "key": "exp",
            "zh": "经验",
            "en": "EXP",
            "ja": "経験値"
          },
          {
            "key": "atk",
            "zh": "攻击",
            "en": "ATK",
            "ja": "攻撃"
          },
          {
            "key": "def",
            "zh": "防御",
            "en": "DEF",
            "ja": "防御"
          },
          {
            "key": "mag",
            "zh": "魔力",
            "en": "MAG",
            "ja": "魔力"
          },
          {
            "key": "res",
            "zh": "魔防",
            "en": "RES",
            "ja": "魔防"
          },
          {
            "key": "hit",
            "zh": "命中",
            "en": "HIT",
            "ja": "命中"
          },
          {
            "key": "eva",
            "zh": "回避",
            "en": "EVA",
            "ja": "回避"
          }
        ]
      }
    ]
  },
  "evenicle2": {
    "id": "evenicle2",
    "name": "イブニクル2 / Evenicle 2",
    "engine": "xsystem4",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "禁止随机遇敌",
        "en": "Disable Encounters",
        "ja": "ランダムエンカウント無効"
      },
      {
        "bit": 2,
        "zh": "我方全员满 HP",
        "en": "Party Full HP",
        "ja": "味方全員HP最大"
      },
      {
        "bit": 4,
        "zh": "无限技能点",
        "en": "Infinite Skill Points",
        "ja": "スキルP無限"
      },
      {
        "bit": 8,
        "zh": "无限 BP",
        "en": "Infinite BP",
        "ja": "BP無限"
      },
      {
        "bit": 16,
        "zh": "敌方 1 HP 秒杀",
        "en": "Enemy 1 HP",
        "ja": "敵全員HP1"
      },
      {
        "bit": 32,
        "zh": "无限所持金",
        "en": "Infinite Gold",
        "ja": "所持金無限"
      }
    ],
    "locks": [
      "Disable Encounters",
      "Party Full HP",
      "Infinite Skill Points",
      "Infinite BP",
      "Enemy 1 HP",
      "Infinite Gold"
    ],
    "actions": [
      {
        "zh": "金钱 +10 万",
        "en": "Gold +100K",
        "ja": "所持金 +10万",
        "payload": {
          "addGold": 100000
        },
        "confirm": false
      },
      {
        "zh": "金钱设为 99999999",
        "en": "Set Gold 99,999,999",
        "ja": "所持金 99999999",
        "payload": {
          "gold": 99999999
        },
        "confirm": true
      },
      {
        "zh": "全员回满 HP 与 BP",
        "en": "Full Heal & BP",
        "ja": "全員HP・BP全回復",
        "payload": {
          "cheat": "fullHeal"
        },
        "confirm": false
      },
      {
        "zh": "敌方 HP 设为 1",
        "en": "Enemy HP = 1",
        "ja": "敵HPを1にする",
        "payload": {
          "cheat": "enemy1Hp"
        },
        "confirm": false
      },
      {
        "zh": "已持有道具补满 99",
        "en": "Refill Held Items to 99",
        "ja": "所持アイテム99補充",
        "payload": {
          "cheat": "maxItems"
        },
        "confirm": true
      },
      {
        "zh": "全员一键强化",
        "en": "Boost All Characters",
        "ja": "全員一括強化",
        "payload": {
          "exCharEdit": {
            "target": -1,
            "lv": 99,
            "hp": 9999,
            "hpMax": 9999,
            "atk": 999,
            "mag": 999,
            "def": 999,
            "spd": 999,
            "skillP": 999,
            "bp": 5,
            "fullHeal": true
          }
        },
        "confirm": true
      }
    ],
    "resources": [
      {
        "key": "gold",
        "actionKey": "gold",
        "stateKey": "gold",
        "zh": "金钱",
        "en": "Gold",
        "ja": "所持金"
      }
    ],
    "charGroups": [
      {
        "listKey": "exCharacters",
        "editKey": "exCharEdit",
        "indexKey": "target",
        "scopeKey": null,
        "zh": "角色属性",
        "en": "Characters",
        "ja": "キャラ属性",
        "fields": [
          {
            "key": "lv",
            "zh": "等级",
            "en": "Level",
            "ja": "レベル"
          },
          {
            "key": "hp",
            "zh": "当前 HP",
            "en": "Current HP",
            "ja": "現在 HP"
          },
          {
            "key": "hpMax",
            "zh": "最大 HP",
            "en": "Max HP",
            "ja": "最大 HP"
          },
          {
            "key": "atk",
            "zh": "攻击",
            "en": "ATK",
            "ja": "攻撃"
          },
          {
            "key": "mag",
            "zh": "魔力",
            "en": "MAG",
            "ja": "魔力"
          },
          {
            "key": "def",
            "zh": "防御",
            "en": "DEF",
            "ja": "防御"
          },
          {
            "key": "spd",
            "zh": "速度",
            "en": "SPD",
            "ja": "速度"
          },
          {
            "key": "exp",
            "zh": "经验",
            "en": "EXP",
            "ja": "経験値"
          },
          {
            "key": "skillP",
            "zh": "技能点",
            "en": "Skill P",
            "ja": "スキルP"
          },
          {
            "key": "bp",
            "zh": "BP",
            "en": "BP",
            "ja": "BP"
          }
        ]
      }
    ]
  },
  "evenicle2rance": {
    "id": "evenicle2rance",
    "name": "イブニクル2 ランス / Evenicle 2 Rance",
    "engine": "xsystem4",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "禁止随机遇敌",
        "en": "Disable Encounters",
        "ja": "ランダムエンカウント無効"
      },
      {
        "bit": 2,
        "zh": "我方全员满 HP",
        "en": "Party Full HP",
        "ja": "味方全員HP最大"
      },
      {
        "bit": 4,
        "zh": "无限技能点",
        "en": "Infinite Skill Points",
        "ja": "スキルP無限"
      },
      {
        "bit": 8,
        "zh": "无限 BP",
        "en": "Infinite BP",
        "ja": "BP無限"
      },
      {
        "bit": 16,
        "zh": "敌方 1 HP 秒杀",
        "en": "Enemy 1 HP",
        "ja": "敵全員HP1"
      },
      {
        "bit": 32,
        "zh": "无限所持金",
        "en": "Infinite Gold",
        "ja": "所持金無限"
      }
    ],
    "locks": [
      "Disable Encounters",
      "Party Full HP",
      "Infinite Skill Points",
      "Infinite BP",
      "Enemy 1 HP",
      "Infinite Gold"
    ],
    "actions": [
      {
        "zh": "金钱 +10 万",
        "en": "Gold +100K",
        "ja": "所持金 +10万",
        "payload": {
          "addGold": 100000
        },
        "confirm": false
      },
      {
        "zh": "金钱设为 99999999",
        "en": "Set Gold 99,999,999",
        "ja": "所持金 99999999",
        "payload": {
          "gold": 99999999
        },
        "confirm": true
      },
      {
        "zh": "全员回满 HP 与 BP",
        "en": "Full Heal & BP",
        "ja": "全員HP・BP全回復",
        "payload": {
          "cheat": "fullHeal"
        },
        "confirm": false
      },
      {
        "zh": "敌方 HP 设为 1",
        "en": "Enemy HP = 1",
        "ja": "敵HPを1にする",
        "payload": {
          "cheat": "enemy1Hp"
        },
        "confirm": false
      },
      {
        "zh": "已持有道具补满 99",
        "en": "Refill Held Items to 99",
        "ja": "所持アイテム99補充",
        "payload": {
          "cheat": "maxItems"
        },
        "confirm": true
      },
      {
        "zh": "全员一键强化",
        "en": "Boost All Characters",
        "ja": "全員一括強化",
        "payload": {
          "exCharEdit": {
            "target": -1,
            "lv": 99,
            "hp": 9999,
            "hpMax": 9999,
            "atk": 999,
            "mag": 999,
            "def": 999,
            "spd": 999,
            "skillP": 999,
            "bp": 5,
            "fullHeal": true
          }
        },
        "confirm": true
      }
    ],
    "resources": [
      {
        "key": "gold",
        "actionKey": "gold",
        "stateKey": "gold",
        "zh": "金钱",
        "en": "Gold",
        "ja": "所持金"
      }
    ],
    "charGroups": [
      {
        "listKey": "exCharacters",
        "editKey": "exCharEdit",
        "indexKey": "target",
        "scopeKey": null,
        "zh": "角色属性",
        "en": "Characters",
        "ja": "キャラ属性",
        "fields": [
          {
            "key": "lv",
            "zh": "等级",
            "en": "Level",
            "ja": "レベル"
          },
          {
            "key": "hp",
            "zh": "当前 HP",
            "en": "Current HP",
            "ja": "現在 HP"
          },
          {
            "key": "hpMax",
            "zh": "最大 HP",
            "en": "Max HP",
            "ja": "最大 HP"
          },
          {
            "key": "atk",
            "zh": "攻击",
            "en": "ATK",
            "ja": "攻撃"
          },
          {
            "key": "mag",
            "zh": "魔力",
            "en": "MAG",
            "ja": "魔力"
          },
          {
            "key": "def",
            "zh": "防御",
            "en": "DEF",
            "ja": "防御"
          },
          {
            "key": "spd",
            "zh": "速度",
            "en": "SPD",
            "ja": "速度"
          },
          {
            "key": "exp",
            "zh": "经验",
            "en": "EXP",
            "ja": "経験値"
          },
          {
            "key": "skillP",
            "zh": "技能点",
            "en": "Skill P",
            "ja": "スキルP"
          },
          {
            "key": "bp",
            "zh": "BP",
            "en": "BP",
            "ja": "BP"
          }
        ]
      }
    ]
  },
  "daibanchou": {
    "id": "daibanchou",
    "name": "大番長 / Daibanchou",
    "engine": "xsystem4",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "无限资金",
        "en": "Infinite Gold",
        "ja": "資金無限"
      },
      {
        "bit": 2,
        "zh": "部下满体力与精力",
        "en": "Full Servant HP & Vit",
        "ja": "配下HP・気力最大"
      },
      {
        "bit": 4,
        "zh": "部下满忠诚度",
        "en": "Max Loyalty",
        "ja": "忠誠度最大"
      },
      {
        "bit": 8,
        "zh": "锁定回合为 1",
        "en": "Lock Turn to 1",
        "ja": "ターン1固定"
      }
    ],
    "locks": [
      "Infinite Gold",
      "Full Servant HP & Vit",
      "Max Loyalty",
      "Lock Turn to 1"
    ],
    "actions": [
      {
        "zh": "资金 +10 万",
        "en": "Gold +100K",
        "ja": "資金 +10万",
        "payload": {
          "addGold": 100000
        },
        "confirm": false
      },
      {
        "zh": "资金设为 9999999",
        "en": "Set Gold 9,999,999",
        "ja": "資金 9999999",
        "payload": {
          "gold": 9999999
        },
        "confirm": true
      },
      {
        "zh": "部下满状态与忠诚",
        "en": "Full Heal & Loyalty",
        "ja": "配下全回復・忠誠最大",
        "payload": {
          "cheat": "fullHeal"
        },
        "confirm": true
      },
      {
        "zh": "全员一键强化",
        "en": "Boost All Characters",
        "ja": "全員一括強化",
        "payload": {
          "exCharEdit": {
            "target": -1,
            "lv": 99,
            "hp": 9999,
            "hpMax": 9999,
            "vit": 999,
            "vitMax": 999,
            "atk": 999,
            "hit": 200,
            "eva": 200,
            "love": 100,
            "fullHeal": true
          }
        },
        "confirm": true
      }
    ],
    "resources": [
      {
        "key": "gold",
        "actionKey": "gold",
        "stateKey": "gold",
        "zh": "金钱",
        "en": "Gold",
        "ja": "所持金"
      },
      {
        "key": "turn",
        "actionKey": "turn",
        "stateKey": "turn",
        "zh": "回合",
        "en": "Turn",
        "ja": "ターン"
      }
    ],
    "charGroups": [
      {
        "listKey": "exCharacters",
        "editKey": "exCharEdit",
        "indexKey": "target",
        "scopeKey": null,
        "zh": "角色属性",
        "en": "Characters",
        "ja": "キャラ属性",
        "fields": [
          {
            "key": "lv",
            "zh": "等级",
            "en": "Level",
            "ja": "レベル"
          },
          {
            "key": "exp",
            "zh": "经验",
            "en": "EXP",
            "ja": "経験値"
          },
          {
            "key": "hp",
            "zh": "当前 HP",
            "en": "Current HP",
            "ja": "現在 HP"
          },
          {
            "key": "hpMax",
            "zh": "最大 HP",
            "en": "Max HP",
            "ja": "最大 HP"
          },
          {
            "key": "vit",
            "zh": "当前精力",
            "en": "Vit",
            "ja": "現在気力"
          },
          {
            "key": "vitMax",
            "zh": "最大精力",
            "en": "Max Vit",
            "ja": "最大気力"
          },
          {
            "key": "atk",
            "zh": "攻击",
            "en": "ATK",
            "ja": "攻撃"
          },
          {
            "key": "hit",
            "zh": "命中",
            "en": "HIT",
            "ja": "命中"
          },
          {
            "key": "eva",
            "zh": "回避",
            "en": "EVA",
            "ja": "回避"
          },
          {
            "key": "love",
            "zh": "忠诚度",
            "en": "Loyalty",
            "ja": "忠誠度"
          }
        ]
      }
    ]
  },
  "daiteikoku": {
    "id": "daiteikoku",
    "name": "大帝国 / Daiteikoku",
    "engine": "xsystem4",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "无限资源",
        "en": "Infinite Resources",
        "ja": "資源無限"
      },
      {
        "bit": 2,
        "zh": "无限技术",
        "en": "Infinite Technology",
        "ja": "技術無限"
      },
      {
        "bit": 4,
        "zh": "我方提督满 HP",
        "en": "Full Admiral HP",
        "ja": "提督HP最大"
      },
      {
        "bit": 8,
        "zh": "我方无限行动",
        "en": "Unlimited Actions",
        "ja": "味方無限行動"
      },
      {
        "bit": 16,
        "zh": "我方星域满治安",
        "en": "Max Star Peace",
        "ja": "自国治安100"
      }
    ],
    "locks": [
      "Infinite Resources",
      "Infinite Technology",
      "Full Admiral HP",
      "Unlimited Actions",
      "Max Star Peace"
    ],
    "actions": [
      {
        "zh": "资源 +10 万",
        "en": "Resource +100K",
        "ja": "資源 +10万",
        "payload": {
          "addResource": 100000
        },
        "confirm": false
      },
      {
        "zh": "技术 +10 万",
        "en": "Tech +100K",
        "ja": "技術 +10万",
        "payload": {
          "addTechnology": 100000
        },
        "confirm": false
      },
      {
        "zh": "资源与技术拉满",
        "en": "Max Resource & Tech",
        "ja": "資源・技術最大",
        "payload": {
          "resource": 9999999,
          "technology": 9999999
        },
        "confirm": true
      },
      {
        "zh": "提督回满 HP 并重置行动",
        "en": "Heal & Reset Actions",
        "ja": "提督全回復・行動リセット",
        "payload": {
          "cheat": "fullHeal"
        },
        "confirm": false
      },
      {
        "zh": "解锁全部战舰并补满 99",
        "en": "Unlock All Ships x99",
        "ja": "全艦船解放・99補充",
        "payload": {
          "cheat": "unlockShips"
        },
        "confirm": true
      },
      {
        "zh": "全员一键强化",
        "en": "Boost All Characters",
        "ja": "全員一括強化",
        "payload": {
          "exCharEdit": {
            "target": -1,
            "lv": 99,
            "hp": 9999,
            "hpMax": 9999,
            "atk": 999,
            "scout": 999,
            "fullHeal": true
          }
        },
        "confirm": true
      }
    ],
    "resources": [
      {
        "key": "resource",
        "actionKey": "resource",
        "stateKey": "resource",
        "zh": "资源",
        "en": "Resource",
        "ja": "資源"
      },
      {
        "key": "technology",
        "actionKey": "technology",
        "stateKey": "technology",
        "zh": "技术",
        "en": "Technology",
        "ja": "技術"
      }
    ],
    "charGroups": [
      {
        "listKey": "exCharacters",
        "editKey": "exCharEdit",
        "indexKey": "target",
        "scopeKey": null,
        "zh": "角色属性",
        "en": "Characters",
        "ja": "キャラ属性",
        "fields": [
          {
            "key": "lv",
            "zh": "等级",
            "en": "Level",
            "ja": "レベル"
          },
          {
            "key": "exp",
            "zh": "经验",
            "en": "EXP",
            "ja": "経験値"
          },
          {
            "key": "hp",
            "zh": "当前 HP",
            "en": "Current HP",
            "ja": "現在 HP"
          },
          {
            "key": "hpMax",
            "zh": "最大 HP",
            "en": "Max HP",
            "ja": "最大 HP"
          },
          {
            "key": "atk",
            "zh": "攻击",
            "en": "ATK",
            "ja": "攻撃"
          },
          {
            "key": "scout",
            "zh": "索敌",
            "en": "Scout",
            "ja": "索敵"
          }
        ]
      }
    ]
  },
  "galzoo": {
    "id": "galzoo",
    "name": "GALZOOアイランド / Galzoo Island",
    "engine": "xsystem4",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "无限金钱",
        "en": "Infinite Gold",
        "ja": "所持金無限"
      },
      {
        "bit": 2,
        "zh": "敌方 1 HP 秒杀",
        "en": "Enemy 1 HP",
        "ja": "敵全員HP1"
      },
      {
        "bit": 4,
        "zh": "100% 掉落",
        "en": "100% Drop Rate",
        "ja": "ドロップ率100%"
      },
      {
        "bit": 8,
        "zh": "禁止随机遇敌",
        "en": "No Encounters",
        "ja": "エンカウント無効"
      },
      {
        "bit": 16,
        "zh": "无限消耗品",
        "en": "Infinite Items",
        "ja": "消費アイテム無限"
      }
    ],
    "locks": [
      "Infinite Gold",
      "Enemy 1 HP",
      "100% Drop Rate",
      "No Encounters",
      "Infinite Items"
    ],
    "actions": [
      {
        "zh": "金钱 +10 万",
        "en": "Gold +100K",
        "ja": "所持金 +10万",
        "payload": {
          "addGold": 100000
        },
        "confirm": false
      },
      {
        "zh": "金钱设为 9999999",
        "en": "Set Gold 9,999,999",
        "ja": "所持金 9999999",
        "payload": {
          "gold": 9999999
        },
        "confirm": true
      },
      {
        "zh": "敌方 HP 设为 1",
        "en": "Enemy HP = 1",
        "ja": "敵HPを1にする",
        "payload": {
          "cheat": "enemy1Hp"
        },
        "confirm": false
      },
      {
        "zh": "持有道具补满 99",
        "en": "Refill Held Items to 99",
        "ja": "所持アイテム99補充",
        "payload": {
          "cheat": "maxItems"
        },
        "confirm": true
      },
      {
        "zh": "全员一键强化",
        "en": "Boost All Characters",
        "ja": "全員一括強化",
        "payload": {
          "exCharEdit": {
            "target": -1,
            "lv": 99,
            "hp": 9999,
            "atk": 999,
            "def": 999,
            "mag": 999,
            "res": 999,
            "eva": 100,
            "love": 999,
            "boostBase": 1
          }
        },
        "confirm": true
      }
    ],
    "resources": [
      {
        "key": "gold",
        "actionKey": "gold",
        "stateKey": "gold",
        "zh": "金钱",
        "en": "Gold",
        "ja": "所持金"
      },
      {
        "key": "exp",
        "actionKey": "exp",
        "stateKey": "exp",
        "zh": "迷宫经验",
        "en": "Dungeon EXP",
        "ja": "迷宮EXP"
      }
    ],
    "charGroups": [
      {
        "listKey": "exCharacters",
        "editKey": "exCharEdit",
        "indexKey": "target",
        "scopeKey": null,
        "zh": "角色属性",
        "en": "Characters",
        "ja": "キャラ属性",
        "fields": [
          {
            "key": "lv",
            "zh": "等级",
            "en": "Level",
            "ja": "レベル"
          },
          {
            "key": "hp",
            "zh": "当前 HP",
            "en": "Current HP",
            "ja": "現在 HP"
          },
          {
            "key": "atk",
            "zh": "攻击",
            "en": "ATK",
            "ja": "攻撃"
          },
          {
            "key": "def",
            "zh": "防御",
            "en": "DEF",
            "ja": "防御"
          },
          {
            "key": "mag",
            "zh": "魔力",
            "en": "MAG",
            "ja": "魔力"
          },
          {
            "key": "res",
            "zh": "魔防",
            "en": "RES",
            "ja": "魔防"
          },
          {
            "key": "eva",
            "zh": "回避",
            "en": "EVA",
            "ja": "回避"
          },
          {
            "key": "love",
            "zh": "好感度",
            "en": "Affection",
            "ja": "好感度"
          }
        ]
      }
    ]
  },
  "toushin3": {
    "id": "toushin3",
    "name": "闘神都市III / Toushin Toshi III",
    "engine": "xsystem4",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "无限金钱",
        "en": "Infinite Gold",
        "ja": "所持金無限"
      },
      {
        "bit": 2,
        "zh": "主角满 HP",
        "en": "Full Hero HP",
        "ja": "主人公HP最大"
      },
      {
        "bit": 4,
        "zh": "敌方 1 HP 秒杀",
        "en": "Enemy 1 HP",
        "ja": "敵HP1"
      },
      {
        "bit": 8,
        "zh": "禁止随机遇敌",
        "en": "No Encounters",
        "ja": "エンカウント無効"
      },
      {
        "bit": 16,
        "zh": "无限消耗品",
        "en": "Infinite Items",
        "ja": "消費アイテム無限"
      }
    ],
    "locks": [
      "Infinite Gold",
      "Full Hero HP",
      "Enemy 1 HP",
      "No Encounters",
      "Infinite Items"
    ],
    "actions": [
      {
        "zh": "金钱 +10 万",
        "en": "Gold +100K",
        "ja": "所持金 +10万",
        "payload": {
          "addGold": 100000
        },
        "confirm": false
      },
      {
        "zh": "金钱设为 9999999",
        "en": "Set Gold 9,999,999",
        "ja": "所持金 9999999",
        "payload": {
          "gold": 9999999
        },
        "confirm": true
      },
      {
        "zh": "主角回满 HP",
        "en": "Full Heal Hero",
        "ja": "主人公HP全回復",
        "payload": {
          "cheat": "fullHeal"
        },
        "confirm": false
      },
      {
        "zh": "敌方 HP 设为 1",
        "en": "Enemy HP = 1",
        "ja": "敵HPを1にする",
        "payload": {
          "cheat": "enemy1Hp"
        },
        "confirm": false
      },
      {
        "zh": "持有道具补满 99",
        "en": "Refill Held Items to 99",
        "ja": "所持アイテム99補充",
        "payload": {
          "cheat": "maxItems"
        },
        "confirm": true
      },
      {
        "zh": "主角一键强化",
        "en": "Boost Hero Stats",
        "ja": "主人公一括強化",
        "payload": {
          "cheat": "boostAll"
        },
        "confirm": true
      }
    ],
    "resources": [
      {
        "key": "gold",
        "actionKey": "gold",
        "stateKey": "gold",
        "zh": "金钱",
        "en": "Gold",
        "ja": "所持金"
      },
      {
        "key": "lv",
        "actionKey": "lv",
        "stateKey": "lv",
        "zh": "等级",
        "en": "Level",
        "ja": "レベル"
      },
      {
        "key": "hp",
        "actionKey": "hp",
        "stateKey": "hp",
        "zh": "当前 HP",
        "en": "Current HP",
        "ja": "現在 HP"
      },
      {
        "key": "hpMax",
        "actionKey": "hpMax",
        "stateKey": "hpMax",
        "zh": "最大 HP",
        "en": "Max HP",
        "ja": "最大 HP"
      },
      {
        "key": "atk",
        "actionKey": "atk",
        "stateKey": "atk",
        "zh": "攻击",
        "en": "ATK",
        "ja": "攻撃"
      },
      {
        "key": "def",
        "actionKey": "def",
        "stateKey": "def",
        "zh": "防御",
        "en": "DEF",
        "ja": "防御"
      },
      {
        "key": "hit",
        "actionKey": "hit",
        "stateKey": "hit",
        "zh": "命中",
        "en": "HIT",
        "ja": "命中"
      },
      {
        "key": "eva",
        "actionKey": "eva",
        "stateKey": "eva",
        "zh": "回避",
        "en": "EVA",
        "ja": "回避"
      },
      {
        "key": "exp",
        "actionKey": "exp",
        "stateKey": "exp",
        "zh": "经验",
        "en": "EXP",
        "ja": "経験値"
      }
    ],
    "charGroups": []
  },
  "bladebriders": {
    "id": "bladebriders",
    "name": "ブレードブライダース / Blade Briders",
    "engine": "xsystem4",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "无限金钱",
        "en": "Infinite Gold",
        "ja": "所持金無限"
      },
      {
        "bit": 2,
        "zh": "我方满 HP",
        "en": "Party Full HP",
        "ja": "味方HP最大"
      },
      {
        "bit": 4,
        "zh": "敌方 1 HP 秒杀",
        "en": "Enemy 1 HP",
        "ja": "敵HP1"
      },
      {
        "bit": 8,
        "zh": "无限行动点数",
        "en": "Infinite AP",
        "ja": "行動P無限"
      },
      {
        "bit": 16,
        "zh": "开启成长加成",
        "en": "Growth Bonus ON",
        "ja": "成長ボーナス有効"
      }
    ],
    "locks": [
      "Infinite Gold",
      "Party Full HP",
      "Enemy 1 HP",
      "Infinite AP",
      "Growth Bonus ON"
    ],
    "actions": [
      {
        "zh": "金钱 +10 万",
        "en": "Gold +100K",
        "ja": "所持金 +10万",
        "payload": {
          "addGold": 100000
        },
        "confirm": false
      },
      {
        "zh": "金钱设为 9999999",
        "en": "Set Gold 9,999,999",
        "ja": "所持金 9999999",
        "payload": {
          "gold": 9999999
        },
        "confirm": true
      },
      {
        "zh": "我方回满 HP",
        "en": "Full Heal Party",
        "ja": "味方HP全回復",
        "payload": {
          "cheat": "fullHeal"
        },
        "confirm": false
      },
      {
        "zh": "敌方 HP 设为 1",
        "en": "Enemy HP = 1",
        "ja": "敵HPを1にする",
        "payload": {
          "cheat": "enemy1Hp"
        },
        "confirm": false
      },
      {
        "zh": "全员一键强化",
        "en": "Boost All Characters",
        "ja": "全員一括強化",
        "payload": {
          "exCharEdit": {
            "target": -1,
            "lv": 99,
            "hp": 9999,
            "hpMax": 9999,
            "atk": 999,
            "def": 999,
            "hit": 200,
            "eva": 200,
            "move": 15,
            "fullHeal": true
          }
        },
        "confirm": true
      }
    ],
    "resources": [
      {
        "key": "gold",
        "actionKey": "gold",
        "stateKey": "gold",
        "zh": "金钱",
        "en": "Gold",
        "ja": "所持金"
      },
      {
        "key": "ap",
        "actionKey": "ap",
        "stateKey": "ap",
        "zh": "行动点",
        "en": "AP",
        "ja": "行動力"
      }
    ],
    "charGroups": [
      {
        "listKey": "exCharacters",
        "editKey": "exCharEdit",
        "indexKey": "target",
        "scopeKey": null,
        "zh": "角色属性",
        "en": "Characters",
        "ja": "キャラ属性",
        "fields": [
          {
            "key": "lv",
            "zh": "等级",
            "en": "Level",
            "ja": "レベル"
          },
          {
            "key": "exp",
            "zh": "经验",
            "en": "EXP",
            "ja": "経験値"
          },
          {
            "key": "hp",
            "zh": "当前 HP",
            "en": "Current HP",
            "ja": "現在 HP"
          },
          {
            "key": "hpMax",
            "zh": "最大 HP",
            "en": "Max HP",
            "ja": "最大 HP"
          },
          {
            "key": "atk",
            "zh": "攻击",
            "en": "ATK",
            "ja": "攻撃"
          },
          {
            "key": "def",
            "zh": "防御",
            "en": "DEF",
            "ja": "防御"
          },
          {
            "key": "hit",
            "zh": "命中",
            "en": "HIT",
            "ja": "命中"
          },
          {
            "key": "eva",
            "zh": "回避",
            "en": "EVA",
            "ja": "回避"
          },
          {
            "key": "move",
            "zh": "移动力",
            "en": "Move",
            "ja": "移動力"
          }
        ]
      }
    ]
  },
  "yorugakuru": {
    "id": "yorugakuru",
    "name": "夜が来る！ / Yoru ga Kuru!",
    "engine": "xsystem4",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "无限金钱",
        "en": "Infinite Gold",
        "ja": "所持金無限"
      },
      {
        "bit": 2,
        "zh": "我方满 HP",
        "en": "Party Full HP",
        "ja": "味方HP最大"
      },
      {
        "bit": 4,
        "zh": "免疫异常状态",
        "en": "Debuff Immunity",
        "ja": "状態異常無効"
      },
      {
        "bit": 8,
        "zh": "开启休闲双倍收益",
        "en": "Casual Mode Boost",
        "ja": "カジュアル強化有効"
      }
    ],
    "locks": [
      "Infinite Gold",
      "Party Full HP",
      "Debuff Immunity",
      "Casual Mode Boost"
    ],
    "actions": [
      {
        "zh": "金钱 +10 万",
        "en": "Gold +100K",
        "ja": "所持金 +10万",
        "payload": {
          "addGold": 100000
        },
        "confirm": false
      },
      {
        "zh": "金钱设为 999999",
        "en": "Set Gold 999,999",
        "ja": "所持金 999999",
        "payload": {
          "gold": 999999
        },
        "confirm": true
      },
      {
        "zh": "全员回血并清除异常",
        "en": "Full Heal & Cure",
        "ja": "全員全回復・異常解除",
        "payload": {
          "cheat": "fullHeal"
        },
        "confirm": false
      },
      {
        "zh": "全员一键强化",
        "en": "Boost All Characters",
        "ja": "全員一括強化",
        "payload": {
          "exCharEdit": {
            "target": -1,
            "lv": 99,
            "hp": 9999,
            "hpMax": 9999,
            "atk": 999,
            "spd": 999,
            "hit": 999,
            "mag": 999,
            "fullHeal": true
          }
        },
        "confirm": true
      }
    ],
    "resources": [
      {
        "key": "gold",
        "actionKey": "gold",
        "stateKey": "gold",
        "zh": "金钱",
        "en": "Gold",
        "ja": "所持金"
      }
    ],
    "charGroups": [
      {
        "listKey": "exCharacters",
        "editKey": "exCharEdit",
        "indexKey": "target",
        "scopeKey": null,
        "zh": "角色属性",
        "en": "Characters",
        "ja": "キャラ属性",
        "fields": [
          {
            "key": "lv",
            "zh": "等级",
            "en": "Level",
            "ja": "レベル"
          },
          {
            "key": "hp",
            "zh": "当前 HP",
            "en": "Current HP",
            "ja": "現在 HP"
          },
          {
            "key": "hpMax",
            "zh": "最大 HP",
            "en": "Max HP",
            "ja": "最大 HP"
          },
          {
            "key": "exp",
            "zh": "经验",
            "en": "EXP",
            "ja": "経験値"
          },
          {
            "key": "atk",
            "zh": "攻击",
            "en": "ATK",
            "ja": "攻撃"
          },
          {
            "key": "spd",
            "zh": "速度",
            "en": "SPD",
            "ja": "速度"
          },
          {
            "key": "hit",
            "zh": "命中",
            "en": "HIT",
            "ja": "命中"
          },
          {
            "key": "mag",
            "zh": "魔力",
            "en": "MAG",
            "ja": "魔力"
          }
        ]
      }
    ]
  },
  "waidonyo": {
    "id": "waidonyo",
    "name": "わいどにょ / Waidonyo",
    "engine": "xsystem4",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "我方满 HP",
        "en": "Party Full HP",
        "ja": "味方HP最大"
      },
      {
        "bit": 2,
        "zh": "无限金钱",
        "en": "Infinite Gold",
        "ja": "所持金無限"
      },
      {
        "bit": 4,
        "zh": "敌方 1 HP 秒杀",
        "en": "Enemy 1 HP",
        "ja": "敵HP1"
      }
    ],
    "locks": [
      "Party Full HP",
      "Infinite Gold",
      "Enemy 1 HP"
    ],
    "actions": [
      {
        "zh": "金钱设为 9999999",
        "en": "Set Gold 9,999,999",
        "ja": "所持金 9999999",
        "payload": {
          "gold": 9999999
        },
        "confirm": true
      },
      {
        "zh": "我方回满 HP",
        "en": "Full Heal Party",
        "ja": "味方HP全回復",
        "payload": {
          "cheat": "fullHeal"
        },
        "confirm": false
      },
      {
        "zh": "敌方 HP 设为 1",
        "en": "Enemy HP = 1",
        "ja": "敵HPを1にする",
        "payload": {
          "cheat": "enemy1Hp"
        },
        "confirm": false
      },
      {
        "zh": "全员一键强化",
        "en": "Boost All Characters",
        "ja": "全員一括強化",
        "payload": {
          "exCharEdit": {
            "target": -1,
            "lv": 99,
            "hp": 9999,
            "hpMax": 9999,
            "atk": 999,
            "def": 999,
            "mag": 999,
            "res": 999,
            "hit": 999,
            "fullHeal": true
          }
        },
        "confirm": true
      }
    ],
    "resources": [
      {
        "key": "gold",
        "actionKey": "gold",
        "stateKey": "gold",
        "zh": "金钱",
        "en": "Gold",
        "ja": "所持金"
      }
    ],
    "charGroups": [
      {
        "listKey": "exCharacters",
        "editKey": "exCharEdit",
        "indexKey": "target",
        "scopeKey": null,
        "zh": "角色属性",
        "en": "Characters",
        "ja": "キャラ属性",
        "fields": [
          {
            "key": "lv",
            "zh": "等级",
            "en": "Level",
            "ja": "レベル"
          },
          {
            "key": "hp",
            "zh": "当前 HP",
            "en": "Current HP",
            "ja": "現在 HP"
          },
          {
            "key": "hpMax",
            "zh": "最大 HP",
            "en": "Max HP",
            "ja": "最大 HP"
          },
          {
            "key": "atk",
            "zh": "攻击",
            "en": "ATK",
            "ja": "攻撃"
          },
          {
            "key": "def",
            "zh": "防御",
            "en": "DEF",
            "ja": "防御"
          },
          {
            "key": "mag",
            "zh": "魔力",
            "en": "MAG",
            "ja": "魔力"
          },
          {
            "key": "res",
            "zh": "魔防",
            "en": "RES",
            "ja": "魔防"
          },
          {
            "key": "hit",
            "zh": "命中",
            "en": "HIT",
            "ja": "命中"
          }
        ]
      }
    ]
  },
  "sanbiki": {
    "id": "sanbiki",
    "name": "三匹が斬る！ / Sanbiki",
    "engine": "xsystem4",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "无限金钱",
        "en": "Infinite Gold",
        "ja": "所持金無限"
      },
      {
        "bit": 2,
        "zh": "我方满 HP",
        "en": "Party Full HP",
        "ja": "味方HP最大"
      },
      {
        "bit": 4,
        "zh": "满幸运且零厄运",
        "en": "Max Luck & 0 Bad Luck",
        "ja": "幸運最大・不運0"
      },
      {
        "bit": 8,
        "zh": "无限消耗品",
        "en": "Infinite Items",
        "ja": "消費アイテム無限"
      }
    ],
    "locks": [
      "Infinite Gold",
      "Party Full HP",
      "Max Luck & 0 Bad Luck",
      "Infinite Items"
    ],
    "actions": [
      {
        "zh": "金钱 +10 万",
        "en": "Gold +100K",
        "ja": "所持金 +10万",
        "payload": {
          "addGold": 100000
        },
        "confirm": false
      },
      {
        "zh": "金钱设为 9999999",
        "en": "Set Gold 9,999,999",
        "ja": "所持金 9999999",
        "payload": {
          "gold": 9999999
        },
        "confirm": true
      },
      {
        "zh": "全员回满 HP",
        "en": "Full Heal Party",
        "ja": "全員HP全回復",
        "payload": {
          "cheat": "fullHeal"
        },
        "confirm": false
      },
      {
        "zh": "持有道具补满",
        "en": "Refill Held Items",
        "ja": "所持アイテム補充",
        "payload": {
          "cheat": "maxItems"
        },
        "confirm": true
      },
      {
        "zh": "全员一键强化",
        "en": "Boost All Characters",
        "ja": "全員一括強化",
        "payload": {
          "exCharEdit": {
            "target": -1,
            "hp": 9999,
            "hpMax": 9999,
            "atk": 999,
            "def": 999,
            "mag": 999,
            "spd": 999,
            "fullHeal": true
          }
        },
        "confirm": true
      }
    ],
    "resources": [
      {
        "key": "gold",
        "actionKey": "gold",
        "stateKey": "gold",
        "zh": "金钱",
        "en": "Gold",
        "ja": "所持金"
      },
      {
        "key": "luck",
        "actionKey": "luck",
        "stateKey": "luck",
        "zh": "幸运",
        "en": "Luck",
        "ja": "幸運"
      }
    ],
    "charGroups": [
      {
        "listKey": "exCharacters",
        "editKey": "exCharEdit",
        "indexKey": "target",
        "scopeKey": null,
        "zh": "角色属性",
        "en": "Characters",
        "ja": "キャラ属性",
        "fields": [
          {
            "key": "hp",
            "zh": "当前 HP",
            "en": "Current HP",
            "ja": "現在 HP"
          },
          {
            "key": "hpMax",
            "zh": "最大 HP",
            "en": "Max HP",
            "ja": "最大 HP"
          },
          {
            "key": "atk",
            "zh": "攻击",
            "en": "ATK",
            "ja": "攻撃"
          },
          {
            "key": "def",
            "zh": "防御",
            "en": "DEF",
            "ja": "防御"
          },
          {
            "key": "mag",
            "zh": "魔力",
            "en": "MAG",
            "ja": "魔力"
          },
          {
            "key": "spd",
            "zh": "速度",
            "en": "SPD",
            "ja": "速度"
          }
        ]
      }
    ]
  },
  "dorapeko": {
    "id": "dorapeko",
    "name": "どらぺこ！ / Dorapeko",
    "engine": "xsystem4",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "我方满 HP",
        "en": "Party Full HP",
        "ja": "味方HP最大"
      },
      {
        "bit": 2,
        "zh": "满好感度",
        "en": "Max Affection",
        "ja": "好感度最大"
      },
      {
        "bit": 4,
        "zh": "我方无限行动",
        "en": "Unlimited Actions",
        "ja": "味方無限行動"
      }
    ],
    "locks": [
      "Party Full HP",
      "Max Affection",
      "Unlimited Actions"
    ],
    "actions": [
      {
        "zh": "全员回满 HP 并重置行动",
        "en": "Full Heal & Reset Actions",
        "ja": "全員全回復・行動リセット",
        "payload": {
          "cheat": "fullHeal"
        },
        "confirm": false
      },
      {
        "zh": "全员一键强化",
        "en": "Boost All Characters",
        "ja": "全員一括強化",
        "payload": {
          "exCharEdit": {
            "target": -1,
            "lv": 99,
            "hp": 9999,
            "hpMax": 9999,
            "atk": 999,
            "love": 100,
            "fullHeal": true
          }
        },
        "confirm": true
      }
    ],
    "resources": [],
    "charGroups": [
      {
        "listKey": "exCharacters",
        "editKey": "exCharEdit",
        "indexKey": "target",
        "scopeKey": null,
        "zh": "角色属性",
        "en": "Characters",
        "ja": "キャラ属性",
        "fields": [
          {
            "key": "lv",
            "zh": "等级",
            "en": "Level",
            "ja": "レベル"
          },
          {
            "key": "hp",
            "zh": "当前 HP",
            "en": "Current HP",
            "ja": "現在 HP"
          },
          {
            "key": "hpMax",
            "zh": "最大 HP",
            "en": "Max HP",
            "ja": "最大 HP"
          },
          {
            "key": "atk",
            "zh": "攻击",
            "en": "ATK",
            "ja": "攻撃"
          },
          {
            "key": "love",
            "zh": "好感度",
            "en": "Affection",
            "ja": "好感度"
          },
          {
            "key": "exp",
            "zh": "经验",
            "en": "EXP",
            "ja": "経験値"
          }
        ]
      }
    ]
  },
  "haruurare": {
    "id": "haruurare",
    "name": "はるうられ / Haruurare",
    "engine": "xsystem4",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "无限金钱",
        "en": "Infinite Gold",
        "ja": "所持金無限"
      },
      {
        "bit": 2,
        "zh": "成员满体力",
        "en": "Full Member HP",
        "ja": "メンバー体力最大"
      },
      {
        "bit": 4,
        "zh": "最高信用等级",
        "en": "Max Credit",
        "ja": "信用度最大"
      }
    ],
    "locks": [
      "Infinite Gold",
      "Full Member HP",
      "Max Credit"
    ],
    "actions": [
      {
        "zh": "金钱 +10 万",
        "en": "Gold +100K",
        "ja": "所持金 +10万",
        "payload": {
          "addGold": 100000
        },
        "confirm": false
      },
      {
        "zh": "金钱设为 9999999",
        "en": "Set Gold 9,999,999",
        "ja": "所持金 9999999",
        "payload": {
          "gold": 9999999
        },
        "confirm": true
      },
      {
        "zh": "上缴额度清零",
        "en": "Zero Quota",
        "ja": "上納額ゼロ",
        "payload": {
          "quota": 0
        },
        "confirm": true
      },
      {
        "zh": "全员体力回满",
        "en": "Full Heal Members",
        "ja": "全員体力全回復",
        "payload": {
          "cheat": "fullHeal"
        },
        "confirm": false
      },
      {
        "zh": "解锁全部商品购买",
        "en": "Unlock All Shop Items",
        "ja": "全アイテム購入解放",
        "payload": {
          "cheat": "unlockItems"
        },
        "confirm": true
      },
      {
        "zh": "全员一键强化",
        "en": "Boost All Characters",
        "ja": "全員一括強化",
        "payload": {
          "exCharEdit": {
            "target": -1,
            "hp": 100,
            "skill": 999,
            "visual": 999
          }
        },
        "confirm": true
      }
    ],
    "resources": [
      {
        "key": "gold",
        "actionKey": "gold",
        "stateKey": "gold",
        "zh": "金钱",
        "en": "Gold",
        "ja": "所持金"
      },
      {
        "key": "credit",
        "actionKey": "credit",
        "stateKey": "credit",
        "zh": "信用点数",
        "en": "Credit",
        "ja": "信用ポイント"
      },
      {
        "key": "quota",
        "actionKey": "quota",
        "stateKey": "quota",
        "zh": "上缴额度",
        "en": "Quota",
        "ja": "上納額"
      }
    ],
    "charGroups": [
      {
        "listKey": "exCharacters",
        "editKey": "exCharEdit",
        "indexKey": "target",
        "scopeKey": null,
        "zh": "角色属性",
        "en": "Characters",
        "ja": "キャラ属性",
        "fields": [
          {
            "key": "hp",
            "zh": "当前 HP",
            "en": "Current HP",
            "ja": "現在 HP"
          },
          {
            "key": "skill",
            "zh": "技巧",
            "en": "Skill",
            "ja": "テクニック"
          },
          {
            "key": "visual",
            "zh": "魅力",
            "en": "Visual",
            "ja": "ビジュアル"
          }
        ]
      }
    ]
  },
  "oyakorankan": {
    "id": "oyakorankan",
    "name": "母娘乱館 / Oyakorankan",
    "engine": "xsystem4",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "满爱情防卫值",
        "en": "Max Love Guard",
        "ja": "ラブガード最大"
      },
      {
        "bit": 2,
        "zh": "满星级评价",
        "en": "Max Stars",
        "ja": "勝ち星最大"
      },
      {
        "bit": 4,
        "zh": "清空受孕槽",
        "en": "Zero Fertilization",
        "ja": "受精ゲージ0"
      },
      {
        "bit": 8,
        "zh": "敌方能力清零",
        "en": "Weaken Enemies",
        "ja": "敵能力ゼロ"
      }
    ],
    "locks": [
      "Max Love Guard",
      "Max Stars",
      "Zero Fertilization",
      "Weaken Enemies"
    ],
    "actions": [
      {
        "zh": "全员满防卫与星级并清零受孕槽",
        "en": "Full Guard & Clear Fert",
        "ja": "全員全回復・受精ゼロ",
        "payload": {
          "cheat": "fullHeal"
        },
        "confirm": false
      },
      {
        "zh": "敌方攻击与精力清零",
        "en": "Weaken Enemies",
        "ja": "敵の攻撃・精力ゼロ",
        "payload": {
          "cheat": "weakenEnemy"
        },
        "confirm": false
      }
    ],
    "resources": [],
    "charGroups": [
      {
        "listKey": "exCharacters",
        "editKey": "exCharEdit",
        "indexKey": "target",
        "scopeKey": null,
        "zh": "角色属性",
        "en": "Characters",
        "ja": "キャラ属性",
        "fields": [
          {
            "key": "hp",
            "zh": "防卫值",
            "en": "Love Guard",
            "ja": "ラブガード"
          },
          {
            "key": "star",
            "zh": "星级",
            "en": "Stars",
            "ja": "勝ち星"
          },
          {
            "key": "fert",
            "zh": "受孕槽",
            "en": "Fert Gauge",
            "ja": "受精ゲージ"
          }
        ]
      }
    ]
  },
  "tsumashibori": {
    "id": "tsumashibori",
    "name": "妻しぼり / Tsumashibori",
    "engine": "xsystem4",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "无限金钱",
        "en": "Infinite Gold",
        "ja": "所持金無限"
      },
      {
        "bit": 2,
        "zh": "满体力与精力",
        "en": "Full HP & SP",
        "ja": "体力・精力最大"
      },
      {
        "bit": 4,
        "zh": "女主满好感零嫉妒",
        "en": "Max Love & 0 Jealousy",
        "ja": "ヒロイン愛情最大・嫉妬0"
      },
      {
        "bit": 8,
        "zh": "情敌精力清零",
        "en": "Weaken Rivals",
        "ja": "ライバル精力0"
      },
      {
        "bit": 16,
        "zh": "无限消耗品",
        "en": "Infinite Items",
        "ja": "アイテム無限"
      }
    ],
    "locks": [
      "Infinite Gold",
      "Full HP & SP",
      "Max Love & 0 Jealousy",
      "Weaken Rivals",
      "Infinite Items"
    ],
    "actions": [
      {
        "zh": "金钱 +10 万",
        "en": "Gold +100K",
        "ja": "所持金 +10万",
        "payload": {
          "addGold": 100000
        },
        "confirm": false
      },
      {
        "zh": "金钱设为 9999999",
        "en": "Set Gold 9,999,999",
        "ja": "所持金 9999999",
        "payload": {
          "gold": 9999999
        },
        "confirm": true
      },
      {
        "zh": "回满体力精力与好感",
        "en": "Full Heal & Love",
        "ja": "体力・精力・愛情回復",
        "payload": {
          "cheat": "fullHeal"
        },
        "confirm": true
      },
      {
        "zh": "情敌精力与好感清零",
        "en": "Weaken Rivals",
        "ja": "ライバル無力化",
        "payload": {
          "cheat": "weakenEnemy"
        },
        "confirm": false
      },
      {
        "zh": "持有道具补满 99",
        "en": "Refill Held Items to 99",
        "ja": "所持アイテム99補充",
        "payload": {
          "cheat": "maxItems"
        },
        "confirm": true
      }
    ],
    "resources": [
      {
        "key": "gold",
        "actionKey": "gold",
        "stateKey": "gold",
        "zh": "金钱",
        "en": "Gold",
        "ja": "所持金"
      },
      {
        "key": "hp",
        "actionKey": "hp",
        "stateKey": "hp",
        "zh": "当前 HP",
        "en": "Current HP",
        "ja": "現在 HP"
      },
      {
        "key": "hpMax",
        "actionKey": "hpMax",
        "stateKey": "hpMax",
        "zh": "最大 HP",
        "en": "Max HP",
        "ja": "最大 HP"
      },
      {
        "key": "sp",
        "actionKey": "sp",
        "stateKey": "sp",
        "zh": "当前 SP",
        "en": "Current SP",
        "ja": "現在 SP"
      },
      {
        "key": "spMax",
        "actionKey": "spMax",
        "stateKey": "spMax",
        "zh": "最大 SP",
        "en": "Max SP",
        "ja": "最大 SP"
      },
      {
        "key": "lv",
        "actionKey": "lv",
        "stateKey": "lv",
        "zh": "等级",
        "en": "Level",
        "ja": "レベル"
      },
      {
        "key": "exp",
        "actionKey": "exp",
        "stateKey": "exp",
        "zh": "经验",
        "en": "EXP",
        "ja": "経験値"
      }
    ],
    "charGroups": []
  },
  "okusamajun": {
    "id": "okusamajun",
    "name": "奥様管理人 純愛 / Okusama Junai",
    "engine": "xsystem4",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "无限金钱",
        "en": "Infinite Gold",
        "ja": "所持金無限"
      },
      {
        "bit": 2,
        "zh": "全员满 HP 与 MP",
        "en": "Party Full HP & MP",
        "ja": "全員HP・MP最大"
      }
    ],
    "locks": [
      "Infinite Gold",
      "Party Full HP & MP"
    ],
    "actions": [
      {
        "zh": "金钱 +10 万",
        "en": "Gold +100K",
        "ja": "所持金 +10万",
        "payload": {
          "addGold": 100000
        },
        "confirm": false
      },
      {
        "zh": "金钱设为 9999999",
        "en": "Set Gold 9,999,999",
        "ja": "所持金 9999999",
        "payload": {
          "gold": 9999999
        },
        "confirm": true
      },
      {
        "zh": "全员回满 HP 与 MP",
        "en": "Full Heal HP & MP",
        "ja": "全員HP・MP全回復",
        "payload": {
          "cheat": "fullHeal"
        },
        "confirm": false
      },
      {
        "zh": "全员一键强化",
        "en": "Boost All Characters",
        "ja": "全員一括強化",
        "payload": {
          "exCharEdit": {
            "target": -1,
            "lv": 99,
            "hp": 9999,
            "hpMax": 9999,
            "mp": 999,
            "mpMax": 999,
            "atk": 999,
            "def": 999,
            "fullHeal": true
          }
        },
        "confirm": true
      }
    ],
    "resources": [
      {
        "key": "gold",
        "actionKey": "gold",
        "stateKey": "gold",
        "zh": "金钱",
        "en": "Gold",
        "ja": "所持金"
      }
    ],
    "charGroups": [
      {
        "listKey": "exCharacters",
        "editKey": "exCharEdit",
        "indexKey": "target",
        "scopeKey": null,
        "zh": "角色属性",
        "en": "Characters",
        "ja": "キャラ属性",
        "fields": [
          {
            "key": "lv",
            "zh": "等级",
            "en": "Level",
            "ja": "レベル"
          },
          {
            "key": "exp",
            "zh": "经验",
            "en": "EXP",
            "ja": "経験値"
          },
          {
            "key": "hp",
            "zh": "当前 HP",
            "en": "Current HP",
            "ja": "現在 HP"
          },
          {
            "key": "hpMax",
            "zh": "最大 HP",
            "en": "Max HP",
            "ja": "最大 HP"
          },
          {
            "key": "mp",
            "zh": "当前 MP",
            "en": "Current MP",
            "ja": "現在 MP"
          },
          {
            "key": "mpMax",
            "zh": "最大 MP",
            "en": "Max MP",
            "ja": "最大 MP"
          },
          {
            "key": "atk",
            "zh": "攻击",
            "en": "ATK",
            "ja": "攻撃"
          },
          {
            "key": "def",
            "zh": "防御",
            "en": "DEF",
            "ja": "防御"
          }
        ]
      }
    ]
  },
  "okusamantr": {
    "id": "okusamantr",
    "name": "奥様管理人 NTR / Okusama NTR",
    "engine": "xsystem4",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "无限金钱",
        "en": "Infinite Gold",
        "ja": "所持金無限"
      },
      {
        "bit": 2,
        "zh": "全员满 HP 与 MP",
        "en": "Party Full HP & MP",
        "ja": "全員HP・MP最大"
      }
    ],
    "locks": [
      "Infinite Gold",
      "Party Full HP & MP"
    ],
    "actions": [
      {
        "zh": "金钱 +10 万",
        "en": "Gold +100K",
        "ja": "所持金 +10万",
        "payload": {
          "addGold": 100000
        },
        "confirm": false
      },
      {
        "zh": "金钱设为 9999999",
        "en": "Set Gold 9,999,999",
        "ja": "所持金 9999999",
        "payload": {
          "gold": 9999999
        },
        "confirm": true
      },
      {
        "zh": "全员回满 HP 与 MP",
        "en": "Full Heal HP & MP",
        "ja": "全員HP・MP全回復",
        "payload": {
          "cheat": "fullHeal"
        },
        "confirm": false
      },
      {
        "zh": "全员一键强化",
        "en": "Boost All Characters",
        "ja": "全員一括強化",
        "payload": {
          "exCharEdit": {
            "target": -1,
            "lv": 99,
            "hp": 9999,
            "hpMax": 9999,
            "mp": 999,
            "mpMax": 999,
            "atk": 999,
            "def": 999,
            "fullHeal": true
          }
        },
        "confirm": true
      }
    ],
    "resources": [
      {
        "key": "gold",
        "actionKey": "gold",
        "stateKey": "gold",
        "zh": "金钱",
        "en": "Gold",
        "ja": "所持金"
      }
    ],
    "charGroups": [
      {
        "listKey": "exCharacters",
        "editKey": "exCharEdit",
        "indexKey": "target",
        "scopeKey": null,
        "zh": "角色属性",
        "en": "Characters",
        "ja": "キャラ属性",
        "fields": [
          {
            "key": "lv",
            "zh": "等级",
            "en": "Level",
            "ja": "レベル"
          },
          {
            "key": "exp",
            "zh": "经验",
            "en": "EXP",
            "ja": "経験値"
          },
          {
            "key": "hp",
            "zh": "当前 HP",
            "en": "Current HP",
            "ja": "現在 HP"
          },
          {
            "key": "hpMax",
            "zh": "最大 HP",
            "en": "Max HP",
            "ja": "最大 HP"
          },
          {
            "key": "mp",
            "zh": "当前 MP",
            "en": "Current MP",
            "ja": "現在 MP"
          },
          {
            "key": "mpMax",
            "zh": "最大 MP",
            "en": "Max MP",
            "ja": "最大 MP"
          },
          {
            "key": "atk",
            "zh": "攻击",
            "en": "ATK",
            "ja": "攻撃"
          },
          {
            "key": "def",
            "zh": "防御",
            "en": "DEF",
            "ja": "防御"
          }
        ]
      }
    ]
  },
  "escalayer_reboot": {
    "id": "escalayer_reboot",
    "name": "エスカレイヤーR / Escalayer Reboot",
    "engine": "xsystem4",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "满能量与 Libido",
        "en": "Max Energy & Libido",
        "ja": "エネルギー・リビドー最大"
      },
      {
        "bit": 2,
        "zh": "满和平点与爱情",
        "en": "Max Peace & Love",
        "ja": "ピース・愛情最大"
      },
      {
        "bit": 4,
        "zh": "常驻 Boost 强化",
        "en": "Always Boosted",
        "ja": "ブースト常時有効"
      },
      {
        "bit": 8,
        "zh": "强化护盾与攻防速",
        "en": "Boost Combat Stats",
        "ja": "シールド・能力強化"
      }
    ],
    "locks": [
      "Max Energy & Libido",
      "Max Peace & Love",
      "Always Boosted",
      "Boost Combat Stats"
    ],
    "actions": [
      {
        "zh": "和平点 +50000",
        "en": "Peace +50,000",
        "ja": "ピース +50000",
        "payload": {
          "addPeace": 50000
        },
        "confirm": false
      },
      {
        "zh": "回满能量并开启 Boost",
        "en": "Full Energy & Boost",
        "ja": "エネルギー全快・ブースト",
        "payload": {
          "cheat": "fullHeal"
        },
        "confirm": false
      },
      {
        "zh": "全属性一键强化",
        "en": "Boost All Stats",
        "ja": "全ステータス強化",
        "payload": {
          "cheat": "boostAll"
        },
        "confirm": true
      }
    ],
    "resources": [
      {
        "key": "peace",
        "actionKey": "peace",
        "stateKey": "peace",
        "zh": "和平点",
        "en": "Peace",
        "ja": "ピース"
      },
      {
        "key": "love",
        "actionKey": "love",
        "stateKey": "love",
        "zh": "爱情",
        "en": "Love",
        "ja": "愛情"
      },
      {
        "key": "libido",
        "actionKey": "libido",
        "stateKey": "libido",
        "zh": "Libido",
        "en": "Libido",
        "ja": "リビドー"
      },
      {
        "key": "energy",
        "actionKey": "energy",
        "stateKey": "energy",
        "zh": "能量",
        "en": "Energy",
        "ja": "エネルギー"
      },
      {
        "key": "shield",
        "actionKey": "shield",
        "stateKey": "shield",
        "zh": "护盾",
        "en": "Shield",
        "ja": "シールド"
      },
      {
        "key": "atk",
        "actionKey": "atk",
        "stateKey": "atk",
        "zh": "攻击",
        "en": "ATK",
        "ja": "攻撃"
      },
      {
        "key": "def",
        "actionKey": "def",
        "stateKey": "def",
        "zh": "防御",
        "en": "DEF",
        "ja": "防御"
      },
      {
        "key": "spd",
        "actionKey": "spd",
        "stateKey": "spd",
        "zh": "速度",
        "en": "SPD",
        "ja": "速度"
      }
    ],
    "charGroups": []
  },
  "ixseal": {
    "id": "ixseal",
    "name": "イクシール / Ixseal",
    "engine": "xsystem4",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "女主满 HP 与能量",
        "en": "Full HP & Energy",
        "ja": "ヒロインHP・エネルギー最大"
      },
      {
        "bit": 2,
        "zh": "清除污染度",
        "en": "Zero Pollution",
        "ja": "汚染度ゼロ"
      },
      {
        "bit": 4,
        "zh": "女主满好感度",
        "en": "Max Favorability",
        "ja": "好感度最大"
      },
      {
        "bit": 8,
        "zh": "无限魔石板",
        "en": "Infinite Magic Plates",
        "ja": "マジックプレート無限"
      }
    ],
    "locks": [
      "Full HP & Energy",
      "Zero Pollution",
      "Max Favorability",
      "Infinite Magic Plates"
    ],
    "actions": [
      {
        "zh": "魔石板拉满 (12)",
        "en": "Max Magic Plates (12)",
        "ja": "マジックプレート最大 (12)",
        "payload": {
          "gold": 12
        },
        "confirm": true
      },
      {
        "zh": "全员回满 HP/能量并清除污染",
        "en": "Full Heal & Purify",
        "ja": "全員全回復・汚染除去",
        "payload": {
          "cheat": "fullHeal"
        },
        "confirm": false
      },
      {
        "zh": "能源与魔石板拉满",
        "en": "Max Energy & Magic Plates",
        "ja": "エネルギー・魔石板最大",
        "payload": {
          "cheat": "maxItems"
        },
        "confirm": true
      },
      {
        "zh": "全员一键强化",
        "en": "Boost All Characters",
        "ja": "全員一括強化",
        "payload": {
          "exCharEdit": {
            "target": -1,
            "hp": 999,
            "hpMax": 999,
            "atk": 999,
            "def": 999,
            "spd": 999,
            "energy": 100,
            "love": 999,
            "pollute": 0
          }
        },
        "confirm": true
      }
    ],
    "resources": [
      {
        "key": "gold",
        "actionKey": "gold",
        "stateKey": "gold",
        "zh": "魔石板",
        "en": "Magic Plates",
        "ja": "マジックプレート"
      },
      {
        "key": "energy",
        "actionKey": "energy",
        "stateKey": "energy",
        "zh": "能源",
        "en": "Energy",
        "ja": "エネルギー"
      }
    ],
    "charGroups": [
      {
        "listKey": "exCharacters",
        "editKey": "exCharEdit",
        "indexKey": "target",
        "scopeKey": null,
        "zh": "角色属性",
        "en": "Characters",
        "ja": "キャラ属性",
        "fields": [
          {
            "key": "hp",
            "zh": "当前 HP",
            "en": "Current HP",
            "ja": "現在 HP"
          },
          {
            "key": "hpMax",
            "zh": "最大 HP",
            "en": "Max HP",
            "ja": "最大 HP"
          },
          {
            "key": "atk",
            "zh": "攻击",
            "en": "ATK",
            "ja": "攻撃"
          },
          {
            "key": "def",
            "zh": "防御",
            "en": "DEF",
            "ja": "防御"
          },
          {
            "key": "spd",
            "zh": "速度",
            "en": "SPD",
            "ja": "速度"
          },
          {
            "key": "energy",
            "zh": "能量",
            "en": "Energy",
            "ja": "エネルギー"
          },
          {
            "key": "love",
            "zh": "好感度",
            "en": "Affection",
            "ja": "好感度"
          },
          {
            "key": "pollute",
            "zh": "污染度",
            "en": "Pollution",
            "ja": "汚染度"
          }
        ]
      }
    ]
  },
  "pascha3": {
    "id": "pascha3",
    "name": "パステルチャイム3 / Pastel Chime 3",
    "engine": "xsystem4",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "无限金钱",
        "en": "Infinite Gold",
        "ja": "所持金無限"
      },
      {
        "bit": 2,
        "zh": "无限行动点数",
        "en": "Infinite AP",
        "ja": "行動P無限"
      },
      {
        "bit": 4,
        "zh": "全员满 HP/SP 与士气",
        "en": "Full HP/SP & Tension",
        "ja": "全員HP・SP・テンション最大"
      },
      {
        "bit": 8,
        "zh": "女主满好感度",
        "en": "Max Favorability",
        "ja": "ヒロイン好感度最大"
      },
      {
        "bit": 16,
        "zh": "无限消耗品",
        "en": "Infinite Items",
        "ja": "アイテム無限"
      }
    ],
    "locks": [
      "Infinite Gold",
      "Infinite AP",
      "Full HP/SP & Tension",
      "Max Favorability",
      "Infinite Items"
    ],
    "actions": [
      {
        "zh": "金钱 +10 万",
        "en": "Gold +100K",
        "ja": "所持金 +10万",
        "payload": {
          "addGold": 100000
        },
        "confirm": false
      },
      {
        "zh": "金钱设为 9999999",
        "en": "Set Gold 9,999,999",
        "ja": "所持金 9999999",
        "payload": {
          "gold": 9999999
        },
        "confirm": true
      },
      {
        "zh": "全员回满 HP/SP 与 AP",
        "en": "Full Heal & AP",
        "ja": "全員HP・SP・AP全回復",
        "payload": {
          "cheat": "fullHeal"
        },
        "confirm": false
      },
      {
        "zh": "持有道具补满 99",
        "en": "Refill Held Items to 99",
        "ja": "所持アイテム99補充",
        "payload": {
          "cheat": "maxItems"
        },
        "confirm": true
      },
      {
        "zh": "全员一键强化",
        "en": "Boost All Characters",
        "ja": "全員一括強化",
        "payload": {
          "exCharEdit": {
            "target": -1,
            "lv": 99,
            "bp": 999,
            "hp": 9999,
            "sp": 999
          }
        },
        "confirm": true
      }
    ],
    "resources": [
      {
        "key": "gold",
        "actionKey": "gold",
        "stateKey": "gold",
        "zh": "金钱",
        "en": "Gold",
        "ja": "所持金"
      },
      {
        "key": "ap",
        "actionKey": "ap",
        "stateKey": "ap",
        "zh": "行动点",
        "en": "AP",
        "ja": "行動力"
      }
    ],
    "charGroups": [
      {
        "listKey": "exCharacters",
        "editKey": "exCharEdit",
        "indexKey": "target",
        "scopeKey": null,
        "zh": "角色属性",
        "en": "Characters",
        "ja": "キャラ属性",
        "fields": [
          {
            "key": "lv",
            "zh": "等级",
            "en": "Level",
            "ja": "レベル"
          },
          {
            "key": "exp",
            "zh": "经验",
            "en": "EXP",
            "ja": "経験値"
          },
          {
            "key": "bp",
            "zh": "BP",
            "en": "BP",
            "ja": "BP"
          },
          {
            "key": "hp",
            "zh": "当前 HP",
            "en": "Current HP",
            "ja": "現在 HP"
          },
          {
            "key": "sp",
            "zh": "当前 SP",
            "en": "Current SP",
            "ja": "現在 SP"
          }
        ]
      }
    ]
  },
  "haharanman": {
    "id": "haharanman",
    "name": "母爛漫 / Haharanman",
    "engine": "xsystem4",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "无限行动点数",
        "en": "Infinite AP",
        "ja": "行動P無限"
      },
      {
        "bit": 2,
        "zh": "满精神与恢复点",
        "en": "Max Mental & Refresh",
        "ja": "メンタル・回復P最大"
      },
      {
        "bit": 4,
        "zh": "开启免消耗与经验加成",
        "en": "No Spend & EXP Boost",
        "ja": "消費無効・経験値UP"
      },
      {
        "bit": 8,
        "zh": "解除时段与行动限制",
        "en": "Remove Restrictions",
        "ja": "時間帯・制限解除"
      }
    ],
    "locks": [
      "Infinite AP",
      "Max Mental & Refresh",
      "No Spend & EXP Boost",
      "Remove Restrictions"
    ],
    "actions": [
      {
        "zh": "回满行动点与精神",
        "en": "Full AP & Mental",
        "ja": "行動P・メンタル全回復",
        "payload": {
          "cheat": "fullHeal"
        },
        "confirm": false
      },
      {
        "zh": "开启全部官方辅助",
        "en": "Enable All Assists",
        "ja": "全アシスト機能有効化",
        "payload": {
          "cheat": "boostAll"
        },
        "confirm": true
      }
    ],
    "resources": [
      {
        "key": "ap",
        "actionKey": "ap",
        "stateKey": "ap",
        "zh": "行动点",
        "en": "AP",
        "ja": "行動力"
      },
      {
        "key": "lv",
        "actionKey": "lv",
        "stateKey": "lv",
        "zh": "等级",
        "en": "Level",
        "ja": "レベル"
      },
      {
        "key": "exp",
        "actionKey": "exp",
        "stateKey": "exp",
        "zh": "经验",
        "en": "EXP",
        "ja": "経験値"
      },
      {
        "key": "mental",
        "actionKey": "mental",
        "stateKey": "mental",
        "zh": "精神力",
        "en": "Mental",
        "ja": "メンタル"
      },
      {
        "key": "refresh",
        "actionKey": "refresh",
        "stateKey": "refresh",
        "zh": "恢复点数",
        "en": "Refresh Point",
        "ja": "リフレッシュP"
      },
      {
        "key": "days",
        "actionKey": "days",
        "stateKey": "days",
        "zh": "剩余天数",
        "en": "Days Left",
        "ja": "残り日数"
      }
    ],
    "charGroups": []
  },
  "tsumamigui3": {
    "id": "tsumamigui3",
    "name": "妻みぐい3 / Tsumamigui 3",
    "engine": "xsystem4",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "无限金钱",
        "en": "Infinite Gold",
        "ja": "所持金無限"
      },
      {
        "bit": 2,
        "zh": "无限精力",
        "en": "Infinite Energy",
        "ja": "精力無限"
      },
      {
        "bit": 4,
        "zh": "清除情敌痕迹",
        "en": "Clear Rival Traces",
        "ja": "ライバル値ゼロ"
      },
      {
        "bit": 8,
        "zh": "无限消耗品",
        "en": "Infinite Items",
        "ja": "アイテム無限"
      }
    ],
    "locks": [
      "Infinite Gold",
      "Infinite Energy",
      "Clear Rival Traces",
      "Infinite Items"
    ],
    "actions": [
      {
        "zh": "金钱 +10 万",
        "en": "Gold +100K",
        "ja": "所持金 +10万",
        "payload": {
          "addGold": 100000
        },
        "confirm": false
      },
      {
        "zh": "金钱设为 999999",
        "en": "Set Gold 999,999",
        "ja": "所持金 999999",
        "payload": {
          "gold": 999999
        },
        "confirm": true
      },
      {
        "zh": "回满精力并清除情敌",
        "en": "Full Energy & Clear Rival",
        "ja": "精力全快・ライバル除去",
        "payload": {
          "cheat": "fullHeal"
        },
        "confirm": false
      },
      {
        "zh": "持有道具补满 99",
        "en": "Refill Held Items to 99",
        "ja": "所持アイテム99補充",
        "payload": {
          "cheat": "maxItems"
        },
        "confirm": true
      },
      {
        "zh": "全员一键强化",
        "en": "Boost All Characters",
        "ja": "全員一括強化",
        "payload": {
          "exCharEdit": {
            "target": -1,
            "lv": 10,
            "love": 999,
            "rival": 0
          }
        },
        "confirm": true
      }
    ],
    "resources": [
      {
        "key": "gold",
        "actionKey": "gold",
        "stateKey": "gold",
        "zh": "金钱",
        "en": "Gold",
        "ja": "所持金"
      },
      {
        "key": "energy",
        "actionKey": "energy",
        "stateKey": "energy",
        "zh": "精力",
        "en": "Energy",
        "ja": "精力"
      }
    ],
    "charGroups": [
      {
        "listKey": "exCharacters",
        "editKey": "exCharEdit",
        "indexKey": "target",
        "scopeKey": null,
        "zh": "角色属性",
        "en": "Characters",
        "ja": "キャラ属性",
        "fields": [
          {
            "key": "lv",
            "zh": "等级",
            "en": "Level",
            "ja": "レベル"
          },
          {
            "key": "love",
            "zh": "好感度",
            "en": "Affection",
            "ja": "好感度"
          },
          {
            "key": "seed",
            "zh": "主角进度",
            "en": "Seed",
            "ja": "進行値"
          },
          {
            "key": "rival",
            "zh": "情敌值",
            "en": "Rival",
            "ja": "敵値"
          }
        ]
      }
    ]
  },
  "maman": {
    "id": "maman",
    "name": "は〜とふるママン / Heartful Maman",
    "engine": "xsystem4",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "无限道具",
        "en": "Infinite Items",
        "ja": "アイテム無限"
      },
      {
        "bit": 2,
        "zh": "满野性与心情",
        "en": "Max Wild & Humor",
        "ja": "ワイルド・機嫌最大"
      },
      {
        "bit": 4,
        "zh": "女主满好感度",
        "en": "Max Fondness",
        "ja": "好感度最大"
      }
    ],
    "locks": [
      "Infinite Items",
      "Max Wild & Humor",
      "Max Fondness"
    ],
    "actions": [
      {
        "zh": "补满道具与心情",
        "en": "Refill Items & Humor",
        "ja": "アイテム・機嫌全快",
        "payload": {
          "cheat": "fullHeal"
        },
        "confirm": true
      },
      {
        "zh": "全属性与好感强化",
        "en": "Boost All & Fondness",
        "ja": "全能力・好感度最大",
        "payload": {
          "cheat": "boostAll"
        },
        "confirm": true
      }
    ],
    "resources": [
      {
        "key": "condom",
        "actionKey": "condom",
        "stateKey": "condom",
        "zh": "道具数",
        "en": "Items",
        "ja": "アイテム数"
      },
      {
        "key": "wild",
        "actionKey": "wild",
        "stateKey": "wild",
        "zh": "野性度",
        "en": "Wild",
        "ja": "ワイルド"
      },
      {
        "key": "mcon",
        "actionKey": "mcon",
        "stateKey": "mcon",
        "zh": "恋母度",
        "en": "Mother Complex",
        "ja": "マザコン度"
      },
      {
        "key": "humor",
        "actionKey": "humor",
        "stateKey": "humor",
        "zh": "心情",
        "en": "Humor",
        "ja": "機嫌"
      }
    ],
    "charGroups": []
  },
  "haruka": {
    "id": "haruka",
    "name": "超昂閃忍ハルカ / Beat Blades Haruka",
    "engine": "xsystem4",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "我方满障壁与淫力",
        "en": "Full Barrier HP & Energy",
        "ja": "味方障壁・淫力最大"
      },
      {
        "bit": 2,
        "zh": "敌方 1 HP 秒杀",
        "en": "Enemy 1 HP",
        "ja": "敵HP1・一撃撃破"
      },
      {
        "bit": 4,
        "zh": "行动骰子满 (8)",
        "en": "Max Action Dice (8)",
        "ja": "サイコロ数最大 (8)"
      },
      {
        "bit": 8,
        "zh": "和平度锁定 100",
        "en": "Lock Peace at 100",
        "ja": "ピースポイント100固定"
      },
      {
        "bit": 16,
        "zh": "鬼畜度锁定 0",
        "en": "Lock Dark Point at 0",
        "ja": "鬼畜度ゼロ固定"
      },
      {
        "bit": 32,
        "zh": "女主满好感度",
        "en": "Max Affection",
        "ja": "ヒロイン好感度最大"
      }
    ],
    "locks": [
      "Full Barrier HP & Energy",
      "Enemy 1 HP",
      "Max Action Dice (8)",
      "Lock Peace at 100",
      "Lock Dark Point at 0",
      "Max Affection"
    ],
    "actions": [
      {
        "zh": "全员回满障壁与淫力",
        "en": "Full Heal & Energy",
        "ja": "全員障壁・淫力全回復",
        "payload": {
          "cheat": "fullHeal"
        },
        "confirm": false
      },
      {
        "zh": "敌方 HP 设为 1",
        "en": "Set Enemy HP to 1",
        "ja": "敵HPを1にする",
        "payload": {
          "cheat": "enemy1Hp"
        },
        "confirm": false
      },
      {
        "zh": "和平度 100 且鬼畜度清零",
        "en": "Max Peace & Zero Dark",
        "ja": "ピース100・鬼畜度0",
        "payload": {
          "peace": 100,
          "dark": 0
        },
        "confirm": true
      },
      {
        "zh": "清除败北与凌辱计数",
        "en": "Clear Defeat & Abuse Counts",
        "ja": "敗北・凌辱回数クリア",
        "payload": {
          "cheat": "clearDefeats"
        },
        "confirm": true
      },
      {
        "zh": "全员一键强化",
        "en": "Boost All Characters",
        "ja": "全員一括強化",
        "payload": {
          "exCharEdit": {
            "target": -1,
            "hp": 99,
            "hpMax": 99,
            "energy": 99,
            "love": 99,
            "atk": 99,
            "def": 99,
            "spd": 99,
            "border": 10
          }
        },
        "confirm": true
      }
    ],
    "resources": [
      {
        "key": "sai",
        "actionKey": "sai",
        "stateKey": "sai",
        "zh": "行动骰子",
        "en": "Dice",
        "ja": "サイコロ"
      },
      {
        "key": "peace",
        "actionKey": "peace",
        "stateKey": "peace",
        "zh": "和平度",
        "en": "Peace",
        "ja": "ピース"
      },
      {
        "key": "dark",
        "actionKey": "dark",
        "stateKey": "dark",
        "zh": "鬼畜度",
        "en": "Dark",
        "ja": "鬼畜度"
      },
      {
        "key": "libido",
        "actionKey": "libido",
        "stateKey": "libido",
        "zh": "欲求度",
        "en": "Libido",
        "ja": "リビドー"
      },
      {
        "key": "days",
        "actionKey": "days",
        "stateKey": "days",
        "zh": "期限天数",
        "en": "Limit Days",
        "ja": "リミット日数"
      }
    ],
    "charGroups": [
      {
        "listKey": "exCharacters",
        "editKey": "exCharEdit",
        "indexKey": "target",
        "scopeKey": null,
        "zh": "角色属性",
        "en": "Characters",
        "ja": "キャラ属性",
        "fields": [
          {
            "key": "hp",
            "zh": "当前 HP",
            "en": "Current HP",
            "ja": "現在 HP"
          },
          {
            "key": "hpMax",
            "zh": "最大 HP",
            "en": "Max HP",
            "ja": "最大 HP"
          },
          {
            "key": "energy",
            "zh": "淫力",
            "en": "Energy",
            "ja": "淫力"
          },
          {
            "key": "love",
            "zh": "好感度",
            "en": "Affection",
            "ja": "好感度"
          },
          {
            "key": "atk",
            "zh": "攻击",
            "en": "ATK",
            "ja": "攻撃"
          },
          {
            "key": "def",
            "zh": "防御",
            "en": "DEF",
            "ja": "防御"
          },
          {
            "key": "spd",
            "zh": "反应",
            "en": "Reaction",
            "ja": "反応力"
          },
          {
            "key": "border",
            "zh": "恋爱值",
            "en": "Romance",
            "ja": "恋愛値"
          }
        ]
      }
    ]
  },
  "pastelchime2": {
    "id": "pastelchime2",
    "name": "ぱすてるチャイムContinue / Pastel Chime Continue",
    "engine": "xsystem4",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "全员满 HP/MP/CP",
        "en": "Party Full HP/MP/CP",
        "ja": "全員HP・MP・CP最大"
      },
      {
        "bit": 2,
        "zh": "敌方 1 HP 秒杀",
        "en": "Enemy 1 HP",
        "ja": "敵全員HP1"
      },
      {
        "bit": 4,
        "zh": "迷宫时间冻结",
        "en": "Freeze Dungeon Timer",
        "ja": "迷宮時間停止"
      }
    ],
    "locks": [
      "Party Full HP/MP/CP",
      "Enemy 1 HP",
      "Freeze Dungeon Timer"
    ],
    "actions": [
      {
        "zh": "金钱 +10 万",
        "en": "Gold +100K",
        "ja": "所持金 +10万",
        "payload": {
          "addGold": 100000
        },
        "confirm": false
      },
      {
        "zh": "金钱设为 9999999",
        "en": "Set Gold 9,999,999",
        "ja": "所持金 9999999",
        "payload": {
          "gold": 9999999
        },
        "confirm": true
      },
      {
        "zh": "学分 +100",
        "en": "Credits +100",
        "ja": "単位 +100",
        "payload": {
          "addCredits": 100
        },
        "confirm": false
      },
      {
        "zh": "全员回满 HP/MP/CP",
        "en": "Full Heal HP/MP/CP",
        "ja": "全員HP・MP・CP全回復",
        "payload": {
          "cheat": "fullHeal"
        },
        "confirm": false
      },
      {
        "zh": "敌方 HP 设为 1",
        "en": "Enemy HP = 1",
        "ja": "敵HPを1にする",
        "payload": {
          "cheat": "enemy1Hp"
        },
        "confirm": false
      },
      {
        "zh": "已持有道具补满 99",
        "en": "Refill Held Items to 99",
        "ja": "所持アイテム99補充",
        "payload": {
          "cheat": "maxItems"
        },
        "confirm": true
      },
      {
        "zh": "全女主好感与恋爱值拉满",
        "en": "Max Heroine Affection & Romance",
        "ja": "全ヒロイン好感・恋愛値最大",
        "payload": {
          "cheat": "maxAffection"
        },
        "confirm": true
      },
      {
        "zh": "全员一键强化",
        "en": "Boost All Characters",
        "ja": "全員一括強化",
        "payload": {
          "exCharEdit": {
            "target": -1,
            "lv": 50,
            "hp": 9999,
            "hpMax": 9999,
            "mp": 999,
            "mpMax": 999,
            "cp": 999,
            "cpMax": 999,
            "atk": 999,
            "spd": 999,
            "mag": 999,
            "hit": 999
          }
        },
        "confirm": true
      }
    ],
    "resources": [
      {
        "key": "gold",
        "actionKey": "gold",
        "stateKey": "gold",
        "zh": "金钱",
        "en": "Gold",
        "ja": "所持金"
      },
      {
        "key": "credits",
        "actionKey": "credits",
        "stateKey": "credits",
        "zh": "学分",
        "en": "Credits",
        "ja": "単位"
      }
    ],
    "charGroups": [
      {
        "listKey": "exCharacters",
        "editKey": "exCharEdit",
        "indexKey": "target",
        "scopeKey": null,
        "zh": "角色属性",
        "en": "Characters",
        "ja": "キャラ属性",
        "fields": [
          {
            "key": "lv",
            "zh": "等级",
            "en": "Level",
            "ja": "レベル"
          },
          {
            "key": "exp",
            "zh": "经验",
            "en": "EXP",
            "ja": "経験値"
          },
          {
            "key": "hp",
            "zh": "当前 HP",
            "en": "Current HP",
            "ja": "現在 HP"
          },
          {
            "key": "hpMax",
            "zh": "最大 HP",
            "en": "Max HP",
            "ja": "最大 HP"
          },
          {
            "key": "mp",
            "zh": "当前 MP",
            "en": "Current MP",
            "ja": "現在 MP"
          },
          {
            "key": "mpMax",
            "zh": "最大 MP",
            "en": "Max MP",
            "ja": "最大 MP"
          },
          {
            "key": "cp",
            "zh": "当前 CP",
            "en": "Current CP",
            "ja": "現在 CP"
          },
          {
            "key": "cpMax",
            "zh": "最大 CP",
            "en": "Max CP",
            "ja": "最大 CP"
          },
          {
            "key": "atk",
            "zh": "攻击",
            "en": "ATK",
            "ja": "攻撃"
          },
          {
            "key": "spd",
            "zh": "速度",
            "en": "SPD",
            "ja": "速度"
          },
          {
            "key": "mag",
            "zh": "魔力",
            "en": "MAG",
            "ja": "魔力"
          },
          {
            "key": "hit",
            "zh": "命中",
            "en": "HIT",
            "ja": "命中"
          },
          {
            "key": "love",
            "zh": "好感度",
            "en": "Affection",
            "ja": "好感度"
          },
          {
            "key": "romance",
            "zh": "恋爱值",
            "en": "Romance",
            "ja": "恋愛値"
          },
          {
            "key": "credits",
            "zh": "学分",
            "en": "Credits",
            "ja": "単位"
          }
        ]
      }
    ]
  },
  "paschacpp": {
    "id": "paschacpp",
    "name": "ぱすてるチャイムContinue++ / Pastel Chime Continue++",
    "engine": "xsystem4",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "全员满 HP/MP/CP",
        "en": "Party Full HP/MP/CP",
        "ja": "全員HP・MP・CP最大"
      },
      {
        "bit": 2,
        "zh": "敌方 1 HP 秒杀",
        "en": "Enemy 1 HP",
        "ja": "敵全員HP1"
      }
    ],
    "locks": [
      "Party Full HP/MP/CP",
      "Enemy 1 HP"
    ],
    "actions": [
      {
        "zh": "金钱 +10 万",
        "en": "Gold +100K",
        "ja": "所持金 +10万",
        "payload": {
          "addGold": 100000
        },
        "confirm": false
      },
      {
        "zh": "金钱设为 9999999",
        "en": "Set Gold 9,999,999",
        "ja": "所持金 9999999",
        "payload": {
          "gold": 9999999
        },
        "confirm": true
      },
      {
        "zh": "学分 +100",
        "en": "Credits +100",
        "ja": "単位 +100",
        "payload": {
          "addCredits": 100
        },
        "confirm": false
      },
      {
        "zh": "全员回满 HP/MP/CP",
        "en": "Full Heal HP/MP/CP",
        "ja": "全員HP・MP・CP全回復",
        "payload": {
          "cheat": "fullHeal"
        },
        "confirm": false
      },
      {
        "zh": "敌方 HP 设为 1",
        "en": "Enemy HP = 1",
        "ja": "敵HPを1にする",
        "payload": {
          "cheat": "enemy1Hp"
        },
        "confirm": false
      },
      {
        "zh": "已持有道具补满 99",
        "en": "Refill Held Items to 99",
        "ja": "所持アイテム99補充",
        "payload": {
          "cheat": "maxItems"
        },
        "confirm": true
      },
      {
        "zh": "全女主好感与恋爱值拉满",
        "en": "Max Heroine Affection & Romance",
        "ja": "全ヒロイン好感・恋愛値最大",
        "payload": {
          "cheat": "maxAffection"
        },
        "confirm": true
      },
      {
        "zh": "全员一键强化",
        "en": "Boost All Characters",
        "ja": "全員一括強化",
        "payload": {
          "exCharEdit": {
            "target": -1,
            "lv": 50,
            "hp": 9999,
            "hpMax": 9999,
            "mp": 999,
            "mpMax": 999,
            "cp": 999,
            "cpMax": 999,
            "atk": 999,
            "spd": 999,
            "mag": 999,
            "hit": 999
          }
        },
        "confirm": true
      }
    ],
    "resources": [
      {
        "key": "gold",
        "actionKey": "gold",
        "stateKey": "gold",
        "zh": "金钱",
        "en": "Gold",
        "ja": "所持金"
      },
      {
        "key": "credits",
        "actionKey": "credits",
        "stateKey": "credits",
        "zh": "学分",
        "en": "Credits",
        "ja": "単位"
      }
    ],
    "charGroups": [
      {
        "listKey": "exCharacters",
        "editKey": "exCharEdit",
        "indexKey": "target",
        "scopeKey": null,
        "zh": "角色属性",
        "en": "Characters",
        "ja": "キャラ属性",
        "fields": [
          {
            "key": "lv",
            "zh": "等级",
            "en": "Level",
            "ja": "レベル"
          },
          {
            "key": "exp",
            "zh": "经验",
            "en": "EXP",
            "ja": "経験値"
          },
          {
            "key": "hp",
            "zh": "当前 HP",
            "en": "Current HP",
            "ja": "現在 HP"
          },
          {
            "key": "hpMax",
            "zh": "最大 HP",
            "en": "Max HP",
            "ja": "最大 HP"
          },
          {
            "key": "mp",
            "zh": "当前 MP",
            "en": "Current MP",
            "ja": "現在 MP"
          },
          {
            "key": "mpMax",
            "zh": "最大 MP",
            "en": "Max MP",
            "ja": "最大 MP"
          },
          {
            "key": "cp",
            "zh": "当前 CP",
            "en": "Current CP",
            "ja": "現在 CP"
          },
          {
            "key": "cpMax",
            "zh": "最大 CP",
            "en": "Max CP",
            "ja": "最大 CP"
          },
          {
            "key": "atk",
            "zh": "攻击",
            "en": "ATK",
            "ja": "攻撃"
          },
          {
            "key": "spd",
            "zh": "速度",
            "en": "SPD",
            "ja": "速度"
          },
          {
            "key": "mag",
            "zh": "魔力",
            "en": "MAG",
            "ja": "魔力"
          },
          {
            "key": "hit",
            "zh": "命中",
            "en": "HIT",
            "ja": "命中"
          },
          {
            "key": "love",
            "zh": "好感度",
            "en": "Affection",
            "ja": "好感度"
          },
          {
            "key": "romance",
            "zh": "恋爱值",
            "en": "Romance",
            "ja": "恋愛値"
          },
          {
            "key": "credits",
            "zh": "学分",
            "en": "Credits",
            "ja": "単位"
          }
        ]
      }
    ]
  },
  "dalkgaiden": {
    "id": "dalkgaiden",
    "name": "DALK外伝 / DALK Gaiden",
    "engine": "xsystem4",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "全员满体力/移动/必杀",
        "en": "Full HP, MOV & Special",
        "ja": "全員体力・移動・必殺最大"
      },
      {
        "bit": 2,
        "zh": "敌方 1 HP 秒杀",
        "en": "Enemy 1 HP",
        "ja": "敵全員HP1"
      }
    ],
    "locks": [
      "Full HP, MOV & Special",
      "Enemy 1 HP"
    ],
    "actions": [
      {
        "zh": "全员回满体力与行动",
        "en": "Full Heal HP & Actions",
        "ja": "全員体力・行動全回復",
        "payload": {
          "cheat": "fullHeal"
        },
        "confirm": false
      },
      {
        "zh": "敌方 HP 设为 1",
        "en": "Enemy HP = 1",
        "ja": "敵HPを1にする",
        "payload": {
          "cheat": "enemy1Hp"
        },
        "confirm": false
      },
      {
        "zh": "重置当前回合为 1",
        "en": "Reset Turn to 1",
        "ja": "現在ターンを1にリセット",
        "payload": {
          "cheat": "resetTurn"
        },
        "confirm": true
      },
      {
        "zh": "全员一键强化",
        "en": "Boost All Characters",
        "ja": "全員一括強化",
        "payload": {
          "exCharEdit": {
            "target": -1,
            "lv": 50,
            "hp": 9999,
            "hpMax": 9999,
            "atk": 999,
            "def": 999,
            "mag": 999,
            "mdef": 999,
            "hit": 999,
            "eva": 999,
            "mov": 20,
            "movMax": 20,
            "special": 99
          }
        },
        "confirm": true
      }
    ],
    "resources": [],
    "charGroups": [
      {
        "listKey": "exCharacters",
        "editKey": "exCharEdit",
        "indexKey": "target",
        "scopeKey": null,
        "zh": "角色属性",
        "en": "Characters",
        "ja": "キャラ属性",
        "fields": [
          {
            "key": "lv",
            "zh": "等级",
            "en": "Level",
            "ja": "レベル"
          },
          {
            "key": "exp",
            "zh": "经验",
            "en": "EXP",
            "ja": "経験値"
          },
          {
            "key": "hp",
            "zh": "当前 HP",
            "en": "Current HP",
            "ja": "現在 HP"
          },
          {
            "key": "hpMax",
            "zh": "最大 HP",
            "en": "Max HP",
            "ja": "最大 HP"
          },
          {
            "key": "atk",
            "zh": "攻击",
            "en": "ATK",
            "ja": "攻撃"
          },
          {
            "key": "def",
            "zh": "防御",
            "en": "DEF",
            "ja": "防御"
          },
          {
            "key": "mag",
            "zh": "魔力",
            "en": "MAG",
            "ja": "魔力"
          },
          {
            "key": "mdef",
            "zh": "魔抵",
            "en": "MDEF",
            "ja": "魔抵力"
          },
          {
            "key": "hit",
            "zh": "命中",
            "en": "HIT",
            "ja": "命中"
          },
          {
            "key": "eva",
            "zh": "回避",
            "en": "EVA",
            "ja": "回避"
          },
          {
            "key": "mov",
            "zh": "移动",
            "en": "MOV",
            "ja": "移動"
          },
          {
            "key": "movMax",
            "zh": "最大移动",
            "en": "Max MOV",
            "ja": "最大移動"
          },
          {
            "key": "special",
            "zh": "必杀次数",
            "en": "Special",
            "ja": "必殺回数"
          }
        ]
      }
    ]
  },
  "dungeonsdolls": {
    "id": "dungeonsdolls",
    "name": "Dungeons & Dolls",
    "engine": "xsystem4",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "全员满 HP 并解麻痹",
        "en": "Full HP & Cure Palsy",
        "ja": "全員HP最大・麻痺解除"
      },
      {
        "bit": 2,
        "zh": "敌方 1 HP 秒杀",
        "en": "Enemy 1 HP",
        "ja": "敵HP1"
      },
      {
        "bit": 4,
        "zh": "禁止随机遇敌",
        "en": "Disable Encounters",
        "ja": "ランダムエンカウント無効"
      }
    ],
    "locks": [
      "Full HP & Cure Palsy",
      "Enemy 1 HP",
      "Disable Encounters"
    ],
    "actions": [
      {
        "zh": "全员回满 HP 与槽位",
        "en": "Full Heal HP & Gauges",
        "ja": "全員HP・ゲージ全回復",
        "payload": {
          "cheat": "fullHeal"
        },
        "confirm": false
      },
      {
        "zh": "敌方 HP 设为 1",
        "en": "Enemy HP = 1",
        "ja": "敵HPを1にする",
        "payload": {
          "cheat": "enemy1Hp"
        },
        "confirm": false
      },
      {
        "zh": "解锁全部人偶",
        "en": "Unlock All Dolls",
        "ja": "全ドール解放",
        "payload": {
          "cheat": "unlockDolls"
        },
        "confirm": true
      },
      {
        "zh": "全员一键强化",
        "en": "Boost All Characters",
        "ja": "全員一括強化",
        "payload": {
          "exCharEdit": {
            "target": -1,
            "lv": 99,
            "hp": 9999,
            "hpMax": 9999,
            "atk": 999
          }
        },
        "confirm": true
      }
    ],
    "resources": [],
    "charGroups": [
      {
        "listKey": "exCharacters",
        "editKey": "exCharEdit",
        "indexKey": "target",
        "scopeKey": null,
        "zh": "角色属性",
        "en": "Characters",
        "ja": "キャラ属性",
        "fields": [
          {
            "key": "lv",
            "zh": "等级",
            "en": "Level",
            "ja": "レベル"
          },
          {
            "key": "exp",
            "zh": "经验",
            "en": "EXP",
            "ja": "経験値"
          },
          {
            "key": "hp",
            "zh": "当前 HP",
            "en": "Current HP",
            "ja": "現在 HP"
          },
          {
            "key": "hpMax",
            "zh": "最大 HP",
            "en": "Max HP",
            "ja": "最大 HP"
          },
          {
            "key": "atk",
            "zh": "攻击",
            "en": "ATK",
            "ja": "攻撃"
          }
        ]
      }
    ]
  },
  "shamanssanctuary": {
    "id": "shamanssanctuary",
    "name": "しゃーまんず・さんくちゅあり / Shaman's Sanctuary",
    "engine": "xsystem4",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "全员满体力/精神/气合",
        "en": "Full HP, MP & Ki",
        "ja": "全員体力・精神・気合最大"
      },
      {
        "bit": 2,
        "zh": "敌方 1 HP 秒杀",
        "en": "Enemy 1 HP",
        "ja": "敵全員HP1"
      }
    ],
    "locks": [
      "Full HP, MP & Ki",
      "Enemy 1 HP"
    ],
    "actions": [
      {
        "zh": "共享经验 +50000",
        "en": "Shared EXP +50,000",
        "ja": "共有EXP +50000",
        "payload": {
          "addExp": 50000
        },
        "confirm": false
      },
      {
        "zh": "共享经验设为 999999",
        "en": "Set Shared EXP 999,999",
        "ja": "共有EXP 999999",
        "payload": {
          "exp": 999999
        },
        "confirm": true
      },
      {
        "zh": "全员回满体力/精神/气合",
        "en": "Full Heal HP, MP & Ki",
        "ja": "全員体力・精神・気合全回復",
        "payload": {
          "cheat": "fullHeal"
        },
        "confirm": false
      },
      {
        "zh": "敌方 HP 设为 1",
        "en": "Enemy HP = 1",
        "ja": "敵HPを1にする",
        "payload": {
          "cheat": "enemy1Hp"
        },
        "confirm": false
      },
      {
        "zh": "全员一键强化",
        "en": "Boost All Characters",
        "ja": "全員一括強化",
        "payload": {
          "exCharEdit": {
            "target": -1,
            "hp": 9999,
            "hpMax": 9999,
            "mp": 999,
            "mpMax": 999,
            "ki": 999,
            "kiMax": 999,
            "atk": 999,
            "mag": 999,
            "def": 999,
            "mdef": 999,
            "hit": 999,
            "eva": 999,
            "act": 999,
            "pts": 999
          }
        },
        "confirm": true
      }
    ],
    "resources": [
      {
        "key": "exp",
        "actionKey": "exp",
        "stateKey": "exp",
        "zh": "共享经验",
        "en": "Shared EXP",
        "ja": "共有EXP"
      }
    ],
    "charGroups": [
      {
        "listKey": "exCharacters",
        "editKey": "exCharEdit",
        "indexKey": "target",
        "scopeKey": null,
        "zh": "角色属性",
        "en": "Characters",
        "ja": "キャラ属性",
        "fields": [
          {
            "key": "hp",
            "zh": "当前 HP",
            "en": "Current HP",
            "ja": "現在 HP"
          },
          {
            "key": "hpMax",
            "zh": "最大 HP",
            "en": "Max HP",
            "ja": "最大 HP"
          },
          {
            "key": "mp",
            "zh": "当前 MP",
            "en": "Current MP",
            "ja": "現在 MP"
          },
          {
            "key": "mpMax",
            "zh": "最大 MP",
            "en": "Max MP",
            "ja": "最大 MP"
          },
          {
            "key": "ki",
            "zh": "气合",
            "en": "Ki",
            "ja": "気合"
          },
          {
            "key": "kiMax",
            "zh": "气合上限",
            "en": "Max Ki",
            "ja": "気合上限"
          },
          {
            "key": "atk",
            "zh": "攻击",
            "en": "ATK",
            "ja": "攻撃"
          },
          {
            "key": "mag",
            "zh": "魔力",
            "en": "MAG",
            "ja": "魔力"
          },
          {
            "key": "def",
            "zh": "防御",
            "en": "DEF",
            "ja": "防御"
          },
          {
            "key": "mdef",
            "zh": "抵抗",
            "en": "RES",
            "ja": "抵抗力"
          },
          {
            "key": "hit",
            "zh": "命中",
            "en": "HIT",
            "ja": "命中"
          },
          {
            "key": "eva",
            "zh": "回避",
            "en": "EVA",
            "ja": "回避"
          },
          {
            "key": "act",
            "zh": "行动",
            "en": "ACT",
            "ja": "行動"
          },
          {
            "key": "pts",
            "zh": "加点",
            "en": "Pts",
            "ja": "振り分け"
          }
        ]
      }
    ]
  },
  "harukaninja": {
    "id": "harukaninja",
    "name": "疾風！？忍者大作戦 / Shippuu!? Ninja Daisakusen",
    "engine": "xsystem4",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "全员满 HP 与 SP",
        "en": "Party Full HP & SP",
        "ja": "全員HP・SP最大"
      },
      {
        "bit": 2,
        "zh": "敌方 1 HP 秒杀",
        "en": "Enemy 1 HP",
        "ja": "敵全員HP1"
      }
    ],
    "locks": [
      "Party Full HP & SP",
      "Enemy 1 HP"
    ],
    "actions": [
      {
        "zh": "技能券 +100",
        "en": "Tickets +100",
        "ja": "スキルチケット +100",
        "payload": {
          "addTickets": 100
        },
        "confirm": false
      },
      {
        "zh": "技能券设为 9999",
        "en": "Set Tickets 9,999",
        "ja": "スキルチケット 9999",
        "payload": {
          "tickets": 9999
        },
        "confirm": true
      },
      {
        "zh": "全员回满 HP 与 SP",
        "en": "Full Heal HP & SP",
        "ja": "全員HP・SP全回復",
        "payload": {
          "cheat": "fullHeal"
        },
        "confirm": false
      },
      {
        "zh": "敌方 HP 设为 1",
        "en": "Enemy HP = 1",
        "ja": "敵HPを1にする",
        "payload": {
          "cheat": "enemy1Hp"
        },
        "confirm": false
      },
      {
        "zh": "技能与被动补满",
        "en": "Max Skills & Passives",
        "ja": "スキル・パッシブ最大補充",
        "payload": {
          "cheat": "maxItems"
        },
        "confirm": true
      },
      {
        "zh": "全员一键强化",
        "en": "Boost All Characters",
        "ja": "全員一括強化",
        "payload": {
          "exCharEdit": {
            "target": -1,
            "lv": 99,
            "hp": 9999,
            "hpMax": 9999,
            "sp": 999,
            "spMax": 999,
            "atk": 999,
            "def": 999,
            "spd": 999,
            "skillSpace": 99
          }
        },
        "confirm": true
      }
    ],
    "resources": [
      {
        "key": "tickets",
        "actionKey": "tickets",
        "stateKey": "tickets",
        "zh": "技能券",
        "en": "Tickets",
        "ja": "スキルチケット"
      }
    ],
    "charGroups": [
      {
        "listKey": "exCharacters",
        "editKey": "exCharEdit",
        "indexKey": "target",
        "scopeKey": null,
        "zh": "角色属性",
        "en": "Characters",
        "ja": "キャラ属性",
        "fields": [
          {
            "key": "lv",
            "zh": "等级",
            "en": "Level",
            "ja": "レベル"
          },
          {
            "key": "exp",
            "zh": "经验",
            "en": "EXP",
            "ja": "経験値"
          },
          {
            "key": "hp",
            "zh": "当前 HP",
            "en": "Current HP",
            "ja": "現在 HP"
          },
          {
            "key": "hpMax",
            "zh": "最大 HP",
            "en": "Max HP",
            "ja": "最大 HP"
          },
          {
            "key": "sp",
            "zh": "当前 SP",
            "en": "Current SP",
            "ja": "現在 SP"
          },
          {
            "key": "spMax",
            "zh": "最大 SP",
            "en": "Max SP",
            "ja": "最大 SP"
          },
          {
            "key": "atk",
            "zh": "攻击",
            "en": "ATK",
            "ja": "攻撃"
          },
          {
            "key": "def",
            "zh": "防御",
            "en": "DEF",
            "ja": "防御"
          },
          {
            "key": "spd",
            "zh": "速度",
            "en": "SPD",
            "ja": "速度"
          },
          {
            "key": "skillSpace",
            "zh": "技能槽",
            "en": "Skill Space",
            "ja": "スキル枠"
          }
        ]
      }
    ]
  },
  "escalayerreboot": {
    "id": "escalayer_reboot",
    "name": "エスカレイヤーR / Escalayer Reboot",
    "engine": "xsystem4",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "满能量与 Libido",
        "en": "Max Energy & Libido",
        "ja": "エネルギー・リビドー最大"
      },
      {
        "bit": 2,
        "zh": "满和平点与爱情",
        "en": "Max Peace & Love",
        "ja": "ピース・愛情最大"
      },
      {
        "bit": 4,
        "zh": "常驻 Boost 强化",
        "en": "Always Boosted",
        "ja": "ブースト常時有効"
      },
      {
        "bit": 8,
        "zh": "强化护盾与攻防速",
        "en": "Boost Combat Stats",
        "ja": "シールド・能力強化"
      }
    ],
    "locks": [
      "Max Energy & Libido",
      "Max Peace & Love",
      "Always Boosted",
      "Boost Combat Stats"
    ],
    "actions": [
      {
        "zh": "和平点 +50000",
        "en": "Peace +50,000",
        "ja": "ピース +50000",
        "payload": {
          "addPeace": 50000
        },
        "confirm": false
      },
      {
        "zh": "回满能量并开启 Boost",
        "en": "Full Energy & Boost",
        "ja": "エネルギー全快・ブースト",
        "payload": {
          "cheat": "fullHeal"
        },
        "confirm": false
      },
      {
        "zh": "全属性一键强化",
        "en": "Boost All Stats",
        "ja": "全ステータス強化",
        "payload": {
          "cheat": "boostAll"
        },
        "confirm": true
      }
    ],
    "resources": [
      {
        "key": "peace",
        "actionKey": "peace",
        "stateKey": "peace",
        "zh": "和平点",
        "en": "Peace",
        "ja": "ピース"
      },
      {
        "key": "love",
        "actionKey": "love",
        "stateKey": "love",
        "zh": "爱情",
        "en": "Love",
        "ja": "愛情"
      },
      {
        "key": "libido",
        "actionKey": "libido",
        "stateKey": "libido",
        "zh": "Libido",
        "en": "Libido",
        "ja": "リビドー"
      },
      {
        "key": "energy",
        "actionKey": "energy",
        "stateKey": "energy",
        "zh": "能量",
        "en": "Energy",
        "ja": "エネルギー"
      },
      {
        "key": "shield",
        "actionKey": "shield",
        "stateKey": "shield",
        "zh": "护盾",
        "en": "Shield",
        "ja": "シールド"
      },
      {
        "key": "atk",
        "actionKey": "atk",
        "stateKey": "atk",
        "zh": "攻击",
        "en": "ATK",
        "ja": "攻撃"
      },
      {
        "key": "def",
        "actionKey": "def",
        "stateKey": "def",
        "zh": "防御",
        "en": "DEF",
        "ja": "防御"
      },
      {
        "key": "spd",
        "actionKey": "spd",
        "stateKey": "spd",
        "zh": "速度",
        "en": "SPD",
        "ja": "速度"
      }
    ],
    "charGroups": []
  }
});

export const SYS3_FULL_CATALOG = Object.freeze({
  "rance41": {
    "id": "rance41",
    "name": "ランス4.1 / Rance 4.1",
    "engine": "system3",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "全员满体力/生命/气力",
        "en": "Full HP, Life & Spirit",
        "ja": "全員体力・生命・気力最大"
      },
      {
        "bit": 2,
        "zh": "敌方 1 HP 秒杀",
        "en": "Enemy 1 HP",
        "ja": "敵HP1"
      }
    ],
    "locks": [
      "Full HP, Life & Spirit",
      "Enemy 1 HP"
    ],
    "actions": [
      {
        "zh": "全员回满体力/生命/气力",
        "en": "Full Heal Party",
        "ja": "全員全回復",
        "payload": "r41_heal",
        "confirm": false
      },
      {
        "zh": "敌方 HP 设为 1",
        "en": "Enemy HP = 1",
        "ja": "敵HPを1にする",
        "payload": "r41_enemy_onehit",
        "confirm": false
      },
      {
        "zh": "道具补满",
        "en": "Max Items",
        "ja": "アイテム補充",
        "payload": "r41_items_max",
        "confirm": true
      },
      {
        "zh": "经验值拉满",
        "en": "Max EXP",
        "ja": "経験値最大",
        "payload": "r41_exp_max",
        "confirm": true
      },
      {
        "zh": "全员属性强化",
        "en": "Boost All Stats",
        "ja": "全員ステータス強化",
        "payload": "r41_stats_boost",
        "confirm": true
      }
    ],
    "resources": [],
    "charGroups": []
  },
  "rance42": {
    "id": "rance42",
    "name": "ランス4.2 / Rance 4.2",
    "engine": "system3",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "全员满体力/生命/气力",
        "en": "Full HP, Life & Spirit",
        "ja": "全員体力・生命・気力最大"
      },
      {
        "bit": 2,
        "zh": "敌方 1 HP 秒杀",
        "en": "Enemy 1 HP",
        "ja": "敵HP1"
      }
    ],
    "locks": [
      "Full HP, Life & Spirit",
      "Enemy 1 HP"
    ],
    "actions": [
      {
        "zh": "全员回满体力/生命/气力",
        "en": "Full Heal Party",
        "ja": "全員全回復",
        "payload": "r42_heal",
        "confirm": false
      },
      {
        "zh": "敌方 HP 设为 1",
        "en": "Enemy HP = 1",
        "ja": "敵HPを1にする",
        "payload": "r42_enemy_onehit",
        "confirm": false
      },
      {
        "zh": "道具补满",
        "en": "Max Items",
        "ja": "アイテム補充",
        "payload": "r42_items_max",
        "confirm": true
      },
      {
        "zh": "经验值拉满",
        "en": "Max EXP",
        "ja": "経験値最大",
        "payload": "r42_exp_max",
        "confirm": true
      },
      {
        "zh": "全员属性强化",
        "en": "Boost All Stats",
        "ja": "全員ステータス強化",
        "payload": "r42_stats_boost",
        "confirm": true
      }
    ],
    "resources": [],
    "charGroups": []
  },
  "gakuenking": {
    "id": "gakuenking",
    "name": "学園KING / Gakuen King",
    "engine": "system3",
    "cheatCodes": false,
    "encounterControl": false,
    "locksLocalized": [
      {
        "bit": 1,
        "zh": "满兵力与必杀槽",
        "en": "Full Troops & Special",
        "ja": "兵力・必殺ゲージ最大"
      },
      {
        "bit": 2,
        "zh": "敌方 1 兵力秒杀",
        "en": "Enemy 1 Troop",
        "ja": "敵兵力1"
      },
      {
        "bit": 4,
        "zh": "无限资金",
        "en": "Infinite Money",
        "ja": "資金無限"
      }
    ],
    "locks": [
      "Full Troops & Special",
      "Enemy 1 Troop",
      "Infinite Money"
    ],
    "actions": [
      {
        "zh": "资金 +10000",
        "en": "Money +10,000",
        "ja": "資金 +10000",
        "payload": "gk_money_add=10000",
        "confirm": false
      },
      {
        "zh": "资金拉满",
        "en": "Max Money",
        "ja": "資金最大",
        "payload": "gk_money_max",
        "confirm": true
      },
      {
        "zh": "补满兵力与必杀槽",
        "en": "Fill Troops & Special",
        "ja": "兵力・必殺全回復",
        "payload": "gk_troops_fill",
        "confirm": false
      },
      {
        "zh": "预备兵 +5000",
        "en": "Reserve +5,000",
        "ja": "予備兵 +5000",
        "payload": "gk_reserve_add=5000",
        "confirm": false
      },
      {
        "zh": "敌方兵力设为 1",
        "en": "Enemy Troops = 1",
        "ja": "敵兵力を1にする",
        "payload": "gk_enemy_onehit",
        "confirm": false
      },
      {
        "zh": "道具补满",
        "en": "Max Items",
        "ja": "アイテム補充",
        "payload": "gk_items_max",
        "confirm": true
      },
      {
        "zh": "全员属性强化",
        "en": "Boost All Stats",
        "ja": "全員ステータス強化",
        "payload": "gk_stats_boost",
        "confirm": true
      }
    ],
    "resources": [],
    "charGroups": []
  }
});
