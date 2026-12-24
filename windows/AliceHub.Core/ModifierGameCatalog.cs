namespace AliceHub.Core;

public sealed record ModifierLockItem(int Bit, string TitleZh, string TitleEn, string TitleJa)
{
    public string GetTitle(string lang) => Strings.T(lang, TitleZh, TitleEn, TitleJa);
    public string GetTitle(bool isChinese) => isChinese ? TitleZh : TitleEn;
}

public sealed record ModifierFieldItem(string Key, string LabelZh, string LabelEn, string LabelJa, string? StateKey = null)
{
    public string EffectiveStateKey => string.IsNullOrEmpty(StateKey) ? Key : StateKey;
    public string GetLabel(string lang) => Strings.T(lang, LabelZh, LabelEn, LabelJa);
}

public sealed record ModifierCharGroup(
    string ListKey,
    string EditKey,
    string IndexKey,
    string LabelZh,
    string LabelEn,
    string LabelJa,
    IReadOnlyList<ModifierFieldItem> Fields,
    string? ScopeKey = null)
{
    public string GetLabel(string lang) => Strings.T(lang, LabelZh, LabelEn, LabelJa);
}

public sealed record ModifierActionItem(
    string TitleZh,
    string TitleEn,
    string TitleJa,
    string DoneZh,
    string DoneEn,
    string DoneJa,
    IReadOnlyDictionary<string, object?>? System4Action = null,
    string? System35Action = null,
    bool HighRisk = false)
{
    public string GetTitle(string lang) => Strings.T(lang, TitleZh, TitleEn, TitleJa);
    public string GetDone(string lang) => Strings.T(lang, DoneZh, DoneEn, DoneJa);
    public string GetTitle(bool isChinese) => isChinese ? TitleZh : TitleEn;
    public string GetDone(bool isChinese) => isChinese ? DoneZh : DoneEn;
}

public sealed record ModifierGameDefinition(
    string GameId,
    string DisplayName,
    GameEngine Engine,
    IReadOnlyList<ModifierLockItem> Locks,
    IReadOnlyList<ModifierActionItem> QuickActions,
    bool SupportsCheatCodes = false,
    IReadOnlyList<ModifierFieldItem>? Resources = null,
    IReadOnlyList<ModifierFieldItem>? CharFields = null,
    IReadOnlyDictionary<string, object?>? CharBoost = null,
    IReadOnlyList<ModifierFieldItem>? SummaryFields = null,
    IReadOnlyList<ModifierCharGroup>? CharGroups = null)
{
    public IReadOnlyList<ModifierFieldItem> ResourceFields => Resources ?? Array.Empty<ModifierFieldItem>();
    public IReadOnlyList<ModifierFieldItem> CharacterFields => CharFields ?? Array.Empty<ModifierFieldItem>();
    public IReadOnlyDictionary<string, object?> CharacterBoost => CharBoost ?? EmptyDict;
    public IReadOnlyList<ModifierFieldItem> SummarySpecFields => SummaryFields ?? Array.Empty<ModifierFieldItem>();
    public IReadOnlyList<ModifierCharGroup> EffectiveCharGroups =>
        CharGroups is { Count: > 0 }
            ? CharGroups
            : (CharacterFields.Count > 0
                ? [new ModifierCharGroup("exCharacters", "exCharEdit", "target", "角色属性", "Characters", "キャラ属性", CharacterFields)]
                : Array.Empty<ModifierCharGroup>());
    public bool UsesStringActions => Engine is GameEngine.System35 or GameEngine.System3;

    private static readonly IReadOnlyDictionary<string, object?> EmptyDict =
        new Dictionary<string, object?>();
}

/// <summary>
/// Live-lock, runtime field, and quick-action preset catalog matching
/// xsystem4/src/modifier.c, xsystem35/src/escalayer_modifier.c,
/// cmake/system3/system3_modifier.cpp, and Android's GenericModifierRegistry.kt.
/// </summary>
public static class ModifierGameCatalog
{
    private static ModifierLockItem L(int bitIndex, string zh, string ja, string en) =>
        new(1 << bitIndex, zh, en, ja);

    private static ModifierFieldItem F(string key, string zh, string ja, string en, string? stateKey = null) =>
        new(key, zh, en, ja, stateKey);

    private static ModifierActionItem S4(
        string zh,
        string ja,
        string en,
        Dictionary<string, object?> action,
        bool highRisk = false) =>
        new(zh, en, ja, $"已执行：{zh}", $"Applied: {en}", $"適用しました：{ja}", System4Action: action, HighRisk: highRisk);

    private static ModifierActionItem Str(
        string zh,
        string ja,
        string en,
        string cmd,
        bool highRisk = false) =>
        new(zh, en, ja, $"已执行：{zh}", $"Applied: {en}", $"適用しました：{ja}", System35Action: cmd, HighRisk: highRisk);

    private static ModifierActionItem Boost(Dictionary<string, object?> boost, bool highRisk = true)
    {
        var payload = new Dictionary<string, object?> { ["target"] = -1 };
        foreach (var kv in boost)
            payload[kv.Key] = kv.Value;
        return S4(
            "全员一键强化",
            "全員一括強化",
            "Boost All Characters",
            new Dictionary<string, object?> { ["exCharEdit"] = payload },
            highRisk: highRisk);
    }

    private static readonly ModifierFieldItem FLv = F("lv", "等级", "レベル", "Level");
    private static readonly ModifierFieldItem FLvMax = F("lvMax", "等级上限", "レベル上限", "Level Cap");
    private static readonly ModifierFieldItem FExp = F("exp", "经验", "経験値", "EXP");
    private static readonly ModifierFieldItem FHp = F("hp", "当前 HP", "現在 HP", "Current HP");
    private static readonly ModifierFieldItem FHpMax = F("hpMax", "最大 HP", "最大 HP", "Max HP");
    private static readonly ModifierFieldItem FSp = F("sp", "当前 SP", "現在 SP", "Current SP");
    private static readonly ModifierFieldItem FSpMax = F("spMax", "最大 SP", "最大 SP", "Max SP");
    private static readonly ModifierFieldItem FMp = F("mp", "当前 MP", "現在 MP", "Current MP");
    private static readonly ModifierFieldItem FMpMax = F("mpMax", "最大 MP", "最大 MP", "Max MP");
    private static readonly ModifierFieldItem FAp = F("ap", "行动点", "行動力", "AP");
    private static readonly ModifierFieldItem FApMax = F("apMax", "行动上限", "行動上限", "Max AP");
    private static readonly ModifierFieldItem FAtk = F("atk", "攻击", "攻撃", "ATK");
    private static readonly ModifierFieldItem FDef = F("def", "防御", "防御", "DEF");
    private static readonly ModifierFieldItem FMag = F("mag", "魔力", "魔力", "MAG");
    private static readonly ModifierFieldItem FRes = F("res", "魔防", "魔防", "RES");
    private static readonly ModifierFieldItem FSpd = F("spd", "速度", "速度", "SPD");
    private static readonly ModifierFieldItem FHit = F("hit", "命中", "命中", "HIT");
    private static readonly ModifierFieldItem FEva = F("eva", "回避", "回避", "EVA");
    private static readonly ModifierFieldItem FLove = F("love", "好感度", "好感度", "Affection");
    private static readonly ModifierFieldItem FGold = F("gold", "金钱", "所持金", "Gold");

    private static readonly IReadOnlyList<ModifierLockItem> EvenicleLocks =
    [
        new(1 << 0, "禁止随机遇敌 · 安全步数锁定满值", "No random encounters (safe steps locked)", "ランダムエンカウントなし（安全歩数を固定）"),
        new(1 << 1, "我方全员满 HP 锁定", "Lock party full HP", "味方全員の HP を最大に固定"),
        new(1 << 2, "无限技能点 · SkillP 至少 99", "Infinite SkillP (>= 99)", "スキルポイントを 99 以上に維持"),
        new(1 << 3, "无限 BP · 战斗 BP 满 5 格", "Infinite battle BP (5 bars)", "戦闘 BP を最大（5 ゲージ）に固定"),
        new(1 << 4, "战斗敌方全员 1 血秒杀", "Enemies 1 HP in battle", "戦闘中の敵全員の HP を 1 に固定"),
        new(1 << 5, "无限所持金 · 保底 9999999", "Infinite gold (>= 9,999,999)", "所持金を 9,999,999 以上に維持"),
    ];

    private static readonly IReadOnlyList<ModifierFieldItem> EvenicleResources =
    [
        F("evMoney", "所持金", "所持金", "Money", stateKey: "money"),
    ];

    private static readonly IReadOnlyList<ModifierCharGroup> EvenicleCharGroups =
    [
        new(
            "evCharacters",
            "evCharEdit",
            "target",
            "角色属性",
            "Characters",
            "キャラ属性",
            [FLv, FHp, FHpMax, FAtk, FDef, FMag, FSpd, F("skillP", "技能点", "スキルP", "Skill P"), F("bp", "BP", "BP", "BP")]),
    ];

    private static readonly IReadOnlyList<ModifierActionItem> EvenicleActions =
    [
        new("所持金增加 10 万", "Add 100,000 Gold", "所持金を 10 万追加", "所持金已增加 10 万", "Added 100,000 Gold", "所持金を 10 万追加しました",
            new Dictionary<string, object?> { ["evCheatAddMoney"] = 100_000 }),
        new("所持金拉满", "Max Gold", "所持金最大", "所持金已拉满", "Gold maxed", "所持金を最大にしました",
            new Dictionary<string, object?> { ["evCheatMaxMoney"] = true }, HighRisk: true),
        new("出战角色全员满 HP 与满 5 BP", "Full heal party HP & BP", "出撃キャラ全員の HP・BP を最大回復", "出战角色已回满 HP 与 BP", "Party HP & BP restored", "出撃キャラの HP・BP を回復しました",
            new Dictionary<string, object?> { ["evCheatPartyFullHeal"] = true }),
        new("全员技能点 999", "Party SkillP 999", "全員スキルP 999", "技能点已设为 999", "SkillP set to 999", "スキルPを999にしました",
            new Dictionary<string, object?> { ["evCheatPartySkillP999"] = true }, HighRisk: true),
        new("清空当前遇敌危险度至安全状态", "Clear encounter danger", "エンカウント危険度をリセット", "遇敌危险度已重置", "Encounter danger cleared", "エンカウント危険度をリセットしました",
            new Dictionary<string, object?> { ["evCheatClearEncounter"] = true }),
        new("立即触发遇敌", "Trigger encounter", "エンカウント発生", "已触发遇敌", "Encounter triggered", "エンカウントを発生させました",
            new Dictionary<string, object?> { ["evCheatTriggerEncounter"] = true }),
    ];

    private static readonly IReadOnlyList<ModifierLockItem> System35EscalayerLocks =
    [
        new(1 << 0, "战斗锁定我方满 HP", "Lock full HP in battle", "戦闘中に味方の HP を最大に固定"),
        new(1 << 1, "锁定满性欲值", "Lock max libido", "リビドーを最大に固定"),
        new(1 << 2, "敌方 1 血秒杀", "One-hit KO enemies", "敵の HP を 1 に固定"),
        new(1 << 3, "锁定满爱意值", "Lock max love", "愛情度を最大に固定"),
    ];

    private static readonly Dictionary<string, object?> Evenicle2Boost = new()
    {
        ["lv"] = 99, ["hp"] = 9999, ["hpMax"] = 9999, ["atk"] = 999, ["mag"] = 999,
        ["def"] = 999, ["spd"] = 999, ["skillP"] = 999, ["bp"] = 5, ["fullHeal"] = true,
    };

    private static ModifierGameDefinition MakeEvenicle2(string id, string displayName) => new(
        id,
        displayName,
        GameEngine.System4,
        [
            L(0, "禁止随机遇敌", "ランダムエンカウント無効", "Disable Encounters"),
            L(1, "我方全员满 HP", "味方全員HP最大", "Party Full HP"),
            L(2, "无限技能点", "スキルP無限", "Infinite Skill Points"),
            L(3, "无限 BP", "BP無限", "Infinite BP"),
            L(4, "敌方 1 HP 秒杀", "敵全員HP1", "Enemy 1 HP"),
            L(5, "无限所持金", "所持金無限", "Infinite Gold"),
        ],
        [
            S4("金钱 +10 万", "所持金 +10万", "Gold +100K", new() { ["addGold"] = 100_000 }),
            S4("金钱设为 99999999", "所持金 99999999", "Set Gold 99,999,999", new() { ["gold"] = 99_999_999 }, highRisk: true),
            S4("全员回满 HP 与 BP", "全員HP・BP全回復", "Full Heal & BP", new() { ["cheat"] = "fullHeal" }),
            S4("敌方 HP 设为 1", "敵HPを1にする", "Enemy HP = 1", new() { ["cheat"] = "enemy1Hp" }),
            S4("已持有道具补满 99", "所持アイテム99補充", "Refill Held Items to 99", new() { ["cheat"] = "maxItems" }, highRisk: true),
            Boost(Evenicle2Boost),
        ],
        Resources: [FGold],
        CharFields: [FLv, FHp, FHpMax, FAtk, FMag, FDef, FSpd, FExp, F("skillP", "技能点", "スキルP", "Skill P"), F("bp", "BP", "BP", "BP")],
        CharBoost: Evenicle2Boost,
        SummaryFields: [F("gold", "金", "金", "Gold")]);

    private static readonly Dictionary<string, object?> OkusamaBoost = new()
    {
        ["lv"] = 99, ["hp"] = 9999, ["hpMax"] = 9999, ["mp"] = 999, ["mpMax"] = 999,
        ["atk"] = 999, ["def"] = 999, ["fullHeal"] = true,
    };

    private static ModifierGameDefinition MakeOkusama(string id, string displayName) => new(
        id,
        displayName,
        GameEngine.System4,
        [
            L(0, "无限金钱", "所持金無限", "Infinite Gold"),
            L(1, "全员满 HP 与 MP", "全員HP・MP最大", "Party Full HP & MP"),
        ],
        [
            S4("金钱 +10 万", "所持金 +10万", "Gold +100K", new() { ["addGold"] = 100_000 }),
            S4("金钱设为 9999999", "所持金 9999999", "Set Gold 9,999,999", new() { ["gold"] = 9_999_999 }, highRisk: true),
            S4("全员回满 HP 与 MP", "全員HP・MP全回復", "Full Heal HP & MP", new() { ["cheat"] = "fullHeal" }),
            Boost(OkusamaBoost),
        ],
        Resources: [FGold],
        CharFields: [FLv, FExp, FHp, FHpMax, FMp, FMpMax, FAtk, FDef],
        CharBoost: OkusamaBoost,
        SummaryFields: [F("gold", "金", "金", "Gold")]);

    private static readonly Dictionary<string, object?> Pc2Boost = new()
    {
        ["lv"] = 50, ["hp"] = 9999, ["hpMax"] = 9999, ["mp"] = 999, ["mpMax"] = 999,
        ["cp"] = 999, ["cpMax"] = 999, ["atk"] = 999, ["spd"] = 999, ["mag"] = 999, ["hit"] = 999,
    };

    private static ModifierGameDefinition MakePastelChime2(string id, string displayName, bool includeDungeonTimerLock)
    {
        var locks = new List<ModifierLockItem>
        {
            L(0, "全员满 HP/MP/CP", "全員HP・MP・CP最大", "Party Full HP/MP/CP"),
            L(1, "敌方 1 HP 秒杀", "敵全員HP1", "Enemy 1 HP"),
        };
        if (includeDungeonTimerLock)
            locks.Add(L(2, "迷宫时间冻结", "迷宮時間停止", "Freeze Dungeon Timer"));

        return new(
            id,
            displayName,
            GameEngine.System4,
            locks,
            [
                S4("金钱 +10 万", "所持金 +10万", "Gold +100K", new() { ["addGold"] = 100_000 }),
                S4("金钱设为 9999999", "所持金 9999999", "Set Gold 9,999,999", new() { ["gold"] = 9_999_999 }, highRisk: true),
                S4("学分 +100", "単位 +100", "Credits +100", new() { ["addCredits"] = 100 }),
                S4("全员回满 HP/MP/CP", "全員HP・MP・CP全回復", "Full Heal HP/MP/CP", new() { ["cheat"] = "fullHeal" }),
                S4("敌方 HP 设为 1", "敵HPを1にする", "Enemy HP = 1", new() { ["cheat"] = "enemy1Hp" }),
                S4("已持有道具补满 99", "所持アイテム99補充", "Refill Held Items to 99", new() { ["cheat"] = "maxItems" }, highRisk: true),
                S4("全女主好感与恋爱值拉满", "全ヒロイン好感・恋愛値最大", "Max Heroine Affection & Romance", new() { ["cheat"] = "maxAffection" }, highRisk: true),
                Boost(Pc2Boost),
            ],
            Resources: [FGold, F("credits", "学分", "単位", "Credits")],
            CharFields:
            [
                FLv, FExp, FHp, FHpMax, FMp, FMpMax,
                F("cp", "当前 CP", "現在 CP", "Current CP"),
                F("cpMax", "最大 CP", "最大 CP", "Max CP"),
                FAtk, FSpd, FMag, FHit, FLove,
                F("romance", "恋爱值", "恋愛値", "Romance"),
                F("credits", "学分", "単位", "Credits"),
            ],
            CharBoost: Pc2Boost,
            SummaryFields: [F("gold", "金", "金", "Gold"), F("credits", "学分", "単位", "Credits")]);
    }

    private static readonly Dictionary<string, object?> Rance06Boost = new()
    {
        ["lv"] = 99, ["lvMax"] = 99, ["hp"] = 9999, ["hpMax"] = 9999,
        ["ap"] = 99, ["apMax"] = 99, ["atk"] = 999, ["def"] = 999,
        ["mag"] = 999, ["res"] = 999, ["hit"] = 200, ["eva"] = 100, ["fullHeal"] = true,
    };

    private static readonly Dictionary<string, object?> DaibanchouBoost = new()
    {
        ["lv"] = 99, ["hp"] = 9999, ["hpMax"] = 9999, ["vit"] = 999, ["vitMax"] = 999,
        ["atk"] = 999, ["hit"] = 200, ["eva"] = 200, ["love"] = 100, ["fullHeal"] = true,
    };

    private static readonly Dictionary<string, object?> DaiteikokuBoost = new()
    {
        ["lv"] = 99, ["hp"] = 9999, ["hpMax"] = 9999, ["atk"] = 999, ["scout"] = 999, ["fullHeal"] = true,
    };

    private static readonly Dictionary<string, object?> GalzooBoost = new()
    {
        ["lv"] = 99, ["hp"] = 9999, ["atk"] = 999, ["def"] = 999, ["mag"] = 999, ["res"] = 999,
        ["eva"] = 100, ["love"] = 999, ["boostBase"] = 1,
    };

    private static readonly Dictionary<string, object?> BladeBridersBoost = new()
    {
        ["lv"] = 99, ["hp"] = 9999, ["hpMax"] = 9999, ["atk"] = 999, ["def"] = 999,
        ["hit"] = 200, ["eva"] = 200, ["move"] = 15, ["fullHeal"] = true,
    };

    private static readonly Dictionary<string, object?> YorugakuruBoost = new()
    {
        ["lv"] = 99, ["hp"] = 9999, ["hpMax"] = 9999, ["atk"] = 999, ["spd"] = 999,
        ["hit"] = 999, ["mag"] = 999, ["fullHeal"] = true,
    };

    private static readonly Dictionary<string, object?> WaidonyoBoost = new()
    {
        ["lv"] = 99, ["hp"] = 9999, ["hpMax"] = 9999, ["atk"] = 999, ["def"] = 999,
        ["mag"] = 999, ["res"] = 999, ["hit"] = 999, ["fullHeal"] = true,
    };

    private static readonly Dictionary<string, object?> SanbikiBoost = new()
    {
        ["hp"] = 9999, ["hpMax"] = 9999, ["atk"] = 999, ["def"] = 999, ["mag"] = 999, ["spd"] = 999, ["fullHeal"] = true,
    };

    private static readonly Dictionary<string, object?> DorapekoBoost = new()
    {
        ["lv"] = 99, ["hp"] = 9999, ["hpMax"] = 9999, ["atk"] = 999, ["love"] = 100, ["fullHeal"] = true,
    };

    private static readonly Dictionary<string, object?> HaruurareBoost = new()
    {
        ["hp"] = 100, ["skill"] = 999, ["visual"] = 999,
    };

    private static readonly Dictionary<string, object?> OyakorankanBoost = new()
    {
        ["hp"] = 999, ["star"] = 99, ["fert"] = 0,
    };

    private static readonly Dictionary<string, object?> IxsealBoost = new()
    {
        ["hp"] = 999, ["hpMax"] = 999, ["atk"] = 999, ["def"] = 999, ["spd"] = 999,
        ["energy"] = 100, ["love"] = 999, ["pollute"] = 0,
    };

    private static readonly Dictionary<string, object?> Pascha3Boost = new()
    {
        ["lv"] = 99, ["bp"] = 999, ["hp"] = 9999, ["sp"] = 999,
    };

    private static readonly Dictionary<string, object?> Tsumamigui3Boost = new()
    {
        ["lv"] = 10, ["love"] = 999, ["rival"] = 0,
    };

    private static readonly Dictionary<string, object?> HarukaBoost = new()
    {
        ["hp"] = 99, ["hpMax"] = 99, ["energy"] = 99, ["love"] = 99,
        ["atk"] = 99, ["def"] = 99, ["spd"] = 99, ["border"] = 10,
    };

    private static readonly Dictionary<string, object?> DalkGaidenBoost = new()
    {
        ["lv"] = 50, ["hp"] = 9999, ["hpMax"] = 9999, ["atk"] = 999, ["def"] = 999,
        ["mag"] = 999, ["mdef"] = 999, ["hit"] = 999, ["eva"] = 999,
        ["mov"] = 20, ["movMax"] = 20, ["special"] = 99,
    };

    private static readonly Dictionary<string, object?> DungeonsDollsBoost = new()
    {
        ["lv"] = 99, ["hp"] = 9999, ["hpMax"] = 9999, ["atk"] = 999,
    };

    private static readonly Dictionary<string, object?> ShamansSanctuaryBoost = new()
    {
        ["hp"] = 9999, ["hpMax"] = 9999, ["mp"] = 999, ["mpMax"] = 999,
        ["ki"] = 999, ["kiMax"] = 999, ["atk"] = 999, ["mag"] = 999,
        ["def"] = 999, ["mdef"] = 999, ["hit"] = 999, ["eva"] = 999,
        ["act"] = 999, ["pts"] = 999,
    };

    private static readonly Dictionary<string, object?> HarukaNinjaBoost = new()
    {
        ["lv"] = 99, ["hp"] = 9999, ["hpMax"] = 9999, ["sp"] = 999, ["spMax"] = 999,
        ["atk"] = 999, ["def"] = 999, ["spd"] = 999, ["skillSpace"] = 99,
    };

    private static readonly IReadOnlyList<ModifierGameDefinition> AllDefinitions =
    [
        // =====================================================================
        // Core Dedicated System 4 / System 3.5 Games (11 entries)
        // =====================================================================
        new(
            "rance10",
            "Rance X",
            GameEngine.System4,
            [
                new(1 << 0, "锁定我方满生命", "Lock party full HP", "味方の HP を最大に固定"),
                new(1 << 1, "锁定无限 AP", "Lock infinite AP", "AP 無限を固定"),
                new(1 << 2, "锁定 999 连击加成", "Lock 999 combo bonus", "999 コンボ倍率を固定"),
                new(1 << 3, "锁定战斗回合为 1", "Lock battle turn to 1", "戦闘ターンを 1 に固定"),
                new(1 << 4, "敌方 1 血秒杀", "Enemies 1 HP", "敵の HP を 1 に固定"),
                new(1 << 5, "敌方 0 攻击 0 防御", "Enemies 0 ATK / 0 DEF", "敵の攻撃・防御を 0 に固定"),
                new(1 << 6, "全员蓄力必暴连击", "Party charge + crit + combo", "味方全員にチャージ・必殺・連撃を付与"),
                new(1 << 7, "技能无限使用次数", "Infinite skill uses", "スキル使用回数を無限に固定"),
                new(1 << 8, "无限悔棋打火机", "Infinite undo lighters", "巻き戻しライターを無限に固定"),
                new(1 << 9, "资源不低于 999", "Resources >= 999", "資源を 999 以上に維持"),
                new(1 << 10, "宝箱 100% 掉落", "100% treasure drop", "宝箱ドロップ率を 100% に固定"),
            ],
            [
                new("战斗中我方血量全满", "Full heal in battle", "戦闘中の味方 HP を全回復", "已执行我方满血", "Applied full heal", "味方の HP を全回復しました",
                    new Dictionary<string, object?> { ["cheatCode"] = "血量全满" }),
                new("击杀当前敌人", "Defeat current enemy", "現在の敵を撃破", "已执行击杀指令", "Applied defeat enemy", "敵撃破コマンドを適用しました",
                    new Dictionary<string, object?> { ["cheatCode"] = "whosyourdaddy" }),
                new("部队点数 +10", "Party points +10", "部隊ポイント +10", "部队点数已增加 10", "Added 10 party points", "部隊ポイントを 10 追加しました",
                    new Dictionary<string, object?> { ["cheatCode"] = "部队点数up10" }),
            ],
            SupportsCheatCodes: true,
            Resources:
            [
                F("foodTicket", "食券", "食券", "Food Tickets"),
                F("honor", "勋章", "勲章", "Honor"),
                F("friendPoint", "好友点数", "フレンドP", "Friend Points"),
                F("totalExp", "总经验", "累計EXP", "Total EXP"),
                F("partyRank", "部队等级", "部隊ランク", "Party Rank"),
                F("partyHp", "部队当前 HP", "部隊現在HP", "Party HP"),
                F("partyMaxHp", "部队最大 HP", "部隊最大HP", "Party Max HP"),
                F("rareLuck", "稀有掉落运", "レア運", "Rare Luck"),
                F("hannyZippo", "哈尼打火机", "ハニージッポ", "Hanny Zippo"),
                F("allStatusPer", "全属性倍率%", "全能力倍率%", "All Status %"),
                F("difficulty", "难度", "難易度", "Difficulty"),
                F("curseTurn", "魔人诅咒回合", "呪いターン", "Curse Turn"),
            ],
            SummaryFields: [F("foodTicket", "食券", "食", "Food"), F("honor", "勋", "勲", "Hon")]),

        new(
            "dohnadohna",
            "ドーナドーナ",
            GameEngine.System4,
            [
                new(1 << 0, "战斗锁定我方全员满 HP", "Lock party full HP", "戦闘中に味方全員の HP を最大に固定"),
                new(1 << 1, "战斗锁定我方全员满 MP", "Lock party full MP", "戦闘中に味方全員の MP を最大に固定"),
                new(1 << 2, "战斗锁定我方全员满怒气 VP", "Lock party full VP", "戦闘中に味方全員の VP を最大に固定"),
                new(1 << 3, "战斗敌方全员 1 血秒杀", "Enemies 1 HP in battle", "戦闘中の敵全員の HP を 1 に固定"),
                new(1 << 4, "无限资金 · 保底 99999999", "Infinite money (>= 99,999,999)", "資金を 99,999,999 以上に維持"),
                new(1 << 5, "无限调教点 · TP 不减", "Infinite TP", "TP を減らさない"),
                new(1 << 6, "人材满精神满避孕药不崩溃", "Workers full mental / safe", "人材のメンタルを最大・安全状態に維持"),
                new(1 << 7, "春销营业配对倒计时锁定不减", "Freeze shop timer", "営業マッチングの残り時間を固定"),
            ],
            [
                new("资金增加 100 万", "Add 1,000,000 Money", "資金を 100 万追加", "已增加 100 万资金", "Added 1,000,000 Money", "資金を 100 万追加しました",
                    new Dictionary<string, object?> { ["ddCheatAddMoney"] = 1_000_000 }),
                new("在籍战斗成员全员状态回满", "Full heal party HP/MP/VP", "戦闘メンバー全員の HP・MP・VP を全回復", "战斗成员状态已回满", "Party healed", "戦闘メンバーの状態を全回復しました",
                    new Dictionary<string, object?> { ["ddCheatPartyFullHeal"] = true }),
                new("全体春销人材状态回满并治愈异常", "Heal all workers", "全人材の体力回復と異常治療", "全体人材已恢复", "All workers healed", "全人材の状態を回復しました",
                    new Dictionary<string, object?> { ["ddCheatWorkersHeal"] = true }),
                new("全体人材属性拉满", "Max all worker stats", "全人材ステータス最大", "全体人材属性已拉满", "All worker stats maxed", "全人材のステータスを最大にしました",
                    new Dictionary<string, object?> { ["ddCheatWorkersMaxStats"] = true }, HighRisk: true),
                new("战斗成员一键强化", "Super boost party", "戦闘メンバー一括強化", "战斗成员已强化", "Party boosted", "戦闘メンバーを強化しました",
                    new Dictionary<string, object?> { ["ddCheatPartySuperBoost"] = true }, HighRisk: true),
            ],
            Resources:
            [
                F("ddMoney", "资金", "資金", "Money", stateKey: "money"),
                F("ddTp", "调教点 TP", "TP", "TP", stateKey: "tp"),
                F("ddTpMax", "调教点上限", "最大TP", "Max TP", stateKey: "tpMax"),
            ],
            SummaryFields: [F("money", "金", "金", "Money"), F("tp", "TP", "TP", "TP")],
            CharGroups:
            [
                new(
                    "ddPlayers",
                    "ddPlayerEdit",
                    "target",
                    "战斗成员",
                    "Party Members",
                    "戦闘メンバー",
                    [
                        F("level", "等级", "レベル", "Level"),
                        FExp,
                        FHp,
                        FMp,
                        F("vp", "VP", "VP", "VP"),
                        F("feel", "干劲", "やる気", "Feel"),
                        F("alterHp", "强化 HP", "強化 HP", "Alter HP"),
                        F("alterMp", "强化 MP", "強化 MP", "Alter MP"),
                        F("alterVp", "强化 VP", "強化 VP", "Alter VP"),
                        F("alterPow", "强化攻击 POW", "強化攻撃 POW", "Alter POW"),
                        F("alterTec", "强化技巧 TEC", "強化技巧 TEC", "Alter TEC"),
                        F("alterSpd", "强化速度 SPD", "強化速度 SPD", "Alter SPD"),
                    ]),
                new(
                    "ddWorkers",
                    "ddWorkerEdit",
                    "index",
                    "春销人材",
                    "Workers",
                    "人材",
                    [
                        F("rank", "等级", "ランク", "Rank"),
                        F("rarity", "稀有度", "レアリティ", "Rarity"),
                        F("looks", "容姿", "ルックス", "Looks"),
                        F("technic", "技巧", "テクニック", "Technic"),
                        F("mental", "精神", "メンタル", "Mental"),
                        F("pill", "避孕药", "ピル", "Pill"),
                    ],
                    ScopeKey: "scope"),
            ]),

        new("evenicle", "イブニクル", GameEngine.System4, EvenicleLocks, EvenicleActions, Resources: EvenicleResources, SummaryFields: [F("money", "金", "金", "Gold")], CharGroups: EvenicleCharGroups),
        new("eveniclerance", "イブニクル ランス", GameEngine.System4, EvenicleLocks, EvenicleActions, Resources: EvenicleResources, SummaryFields: [F("money", "金", "金", "Gold")], CharGroups: EvenicleCharGroups),
        new("eveniclegaiden", "イブニクル 外伝", GameEngine.System4, EvenicleLocks, EvenicleActions, Resources: EvenicleResources, SummaryFields: [F("money", "金", "金", "Gold")], CharGroups: EvenicleCharGroups),

        new(
            "sengokurance",
            "戦国ランス",
            GameEngine.System4,
            [
                new(1 << 0, "无限军资金", "Infinite war funds", "軍資金無限"),
                new(1 << 1, "无限行动次数", "Infinite action points", "行動回数無限"),
                new(1 << 2, "最大满足度", "Max satisfaction", "満足度最大"),
                new(1 << 3, "我方兵力与技数全满", "Full troops and skill uses", "味方の兵数と技回数を最大に固定"),
                new(1 << 4, "敌方兵力锁定为 1", "Set enemy troops to 1", "敵兵数を 1 に固定"),
                new(1 << 5, "武将无限行动", "Unlimited commander actions", "武将の行動回数無限"),
            ],
            [
                S4("回满行动点", "行動力全回復", "Refill AP", new() { ["srRefillAp"] = true }),
                S4("全武将回满兵力", "全武将兵数回復", "Heal All Troops", new() { ["srHealAllTroops"] = true }),
                S4("重置全武将行动", "全武将行動リセット", "Reset All Actions", new() { ["srResetAllActions"] = true }),
                S4("全武将强化", "全武将強化", "Boost All Generals", new() { ["srBoostAllParty"] = true }, highRisk: true),
                S4("解锁多周目与通关奖励", "周回・クリア特典解放", "Unlock NG+ & Clear Bonuses", new() { ["srUnlockNgPlus"] = true }, highRisk: true),
                S4("解锁全 CG 与 BGM", "全 CG・BGM 解放", "Unlock All CG & BGM", new() { ["srUnlockGallery"] = true }, highRisk: true),
            ],
            Resources:
            [
                F("srGold", "军资金", "軍資金", "Gold", stateKey: "gold"),
                F("srAp", "行动力", "行動力", "AP", stateKey: "ap"),
                F("srApMax", "行动力上限", "最大行動力", "Max AP", stateKey: "apMax"),
                F("srSatisfaction", "满足度", "満足度", "Satisfaction", stateKey: "satisfaction"),
                F("srTroopLimit", "兵力上限", "兵力上限", "Troop Limit", stateKey: "troopLimit"),
                F("srClearPoints", "周目点数", "クリアP", "Clear Points", stateKey: "clearPoints"),
            ],
            SummaryFields: [F("gold", "金", "金", "Gold"), F("ap", "AP", "AP", "AP")],
            CharGroups:
            [
                new(
                    "srCharacters",
                    "srCharEdit",
                    "charIdx",
                    "武将属性",
                    "Generals",
                    "武将",
                    [
                        F("troops", "兵力", "兵数", "Troops"),
                        F("troopsMax", "最大兵力", "最大兵数", "Max Troops"),
                        FAtk, FDef,
                        F("intel", "智力", "知", "INT"),
                        FSpd,
                        F("wazaNow", "特技次数", "特技回数", "Skill Uses"),
                        F("wazaMax", "特技上限", "最大特技", "Max Skill Uses"),
                    ],
                    ScopeKey: "factionIdx"),
            ]),

        new(
            "rance01",
            "Rance 01",
            GameEngine.System4,
            [
                new(1 << 0, "锁定我方满 HP", "Lock full HP", "味方の HP を最大に固定"),
                new(1 << 1, "敌方 1 血秒杀", "Enemies 1 HP", "敵の HP を 1 に固定"),
                new(1 << 2, "锁定无限所持金", "Lock infinite gold", "所持金を無限に固定"),
                new(1 << 3, "宝箱与卡片必掉", "Guaranteed chest and card drops", "宝箱とカードのドロップ率 100%"),
                new(1 << 4, "免疫异常状态", "Prevent status ailments", "状態異常無効"),
            ],
            [
                S4("全状态回满", "HP 全回復", "Full Heal", new() { ["r01HealFull"] = true }),
                S4("筹码上限最大", "チップ上限最大", "Max Chip Cap", new() { ["r01MaxChipCap"] = true }, highRisk: true),
                S4("解锁全 CG 与画廊", "全ギャラリー解放", "Unlock Gallery", new() { ["r01UnlockGallery"] = true }, highRisk: true),
            ],
            Resources:
            [
                F("r01Gold", "所持金", "所持金", "Gold", stateKey: "gold"),
                F("r01Level", "等级", "レベル", "Level", stateKey: "level"),
                F("r01MaxLevelCap", "等级上限", "レベル上限", "Level Cap", stateKey: "maxLevelCap"),
                F("r01Hp", "当前 HP", "現在HP", "HP", stateKey: "hp"),
                F("r01MaxHp", "最大 HP", "最大HP", "Max HP", stateKey: "maxHp"),
                F("r01Exp", "经验值", "経験値", "EXP", stateKey: "exp"),
                F("r01Luck", "幸运", "運", "Luck", stateKey: "luck"),
            ],
            SummaryFields: [F("gold", "金", "金", "Gold"), F("level", "Lv", "Lv", "Lv")]),

        new(
            "rance02",
            "Rance 02",
            GameEngine.System4,
            [
                new(1 << 0, "我方全员满 HP 与 SP", "Full party HP and SP", "味方全員の HP と SP を最大に固定"),
                new(1 << 1, "敌方一击必杀", "One-hit kills", "敵を一撃で倒す"),
                new(1 << 2, "锁定无限所持金", "Lock infinite gold", "所持金を無限に固定"),
                new(1 << 3, "无限消耗品", "Infinite consumables", "消耗アイテム無限"),
                new(1 << 4, "禁止随机遇敌", "Disable random encounters", "ランダムエンカウント無効"),
            ],
            [
                S4("全员回满 HP/SP", "全員HP・SP全回復", "Full Heal Party", new() { ["r02HealAll"] = true }),
                S4("补满消耗道具", "消耗品補充", "Refill Consumables", new() { ["r02SupplyItems"] = true }, highRisk: true),
                S4("遇敌率 0%（不遇敌）", "エンカウント率 0%", "Encounter Rate 0%", new() { ["r02EncountRate"] = 0 }),
                S4("遇敌率 50%", "エンカウント率 50%", "Encounter Rate 50%", new() { ["r02EncountRate"] = 50 }),
                S4("遇敌率 100%（默认）", "エンカウント率 100%", "Encounter Rate 100%", new() { ["r02EncountRate"] = 100 }),
                S4("遇敌率 200%", "エンカウント率 200%", "Encounter Rate 200%", new() { ["r02EncountRate"] = 200 }),
                S4("清空遇敌步数计数", "エンカウント歩数クリア", "Clear Encounter Steps", new() { ["r02EncountClear"] = true }),
                S4("下一步强制遇敌", "次歩で強制エンカウント", "Trigger Encounter Next Step", new() { ["r02EncountTrigger"] = true }),
                S4("解锁全 CG 与通关标记", "全 CG・クリアフラグ解放", "Unlock Gallery & Clear Flags", new() { ["r02UnlockGallery"] = true }, highRisk: true),
            ],
            Resources:
            [
                F("r02Gold", "所持金", "所持金", "Gold", stateKey: "gold"),
                F("r02Karma", "业力值", "カルマ", "Karma", stateKey: "karma"),
                F("r02EncountRate", "遇敌率%", "エンカウント率%", "Encounter Rate %", stateKey: "encountRate"),
            ],
            SummaryFields: [F("gold", "金", "金", "Gold"), F("encountRate", "遇敌", "遇敵", "Enc")],
            CharGroups:
            [
                new(
                    "r02Characters",
                    "r02CharEdit",
                    "target",
                    "角色属性",
                    "Characters",
                    "キャラ属性",
                    [FLv, FHp, FHpMax, FSp, FSpMax, FAtk, FDef, FSpd, FExp]),
            ]),

        new(
            "rance03",
            "Rance 03",
            GameEngine.System4,
            [
                new(1 << 0, "我方 HP 不减", "Prevent party HP loss", "味方の HP が減らない"),
                new(1 << 1, "技能零冷却", "No skill cooldowns", "スキルのクールタイムなし"),
                new(1 << 2, "无限道具", "Infinite items", "アイテム無限"),
                new(1 << 3, "战利品必掉", "Guaranteed loot drops", "ドロップ率 100%"),
                new(1 << 4, "敌方一击必杀", "One-hit kills", "敵を一撃で倒す"),
            ],
            [
                S4("全员回满 HP", "全員HP全回復", "Full Heal Party", new() { ["r03HealAllParty"] = true }),
                S4("全员经验最大化", "全員経験値最大", "Max All EXP", new() { ["r03MaxAllExp"] = true }, highRisk: true),
            ],
            Resources: [F("r03Gold", "所持金", "所持金", "Gold", stateKey: "gold")],
            SummaryFields: [F("gold", "金", "金", "Gold")],
            CharGroups:
            [
                new(
                    "r03Characters",
                    "r03CharEdit",
                    "target",
                    "角色属性",
                    "Characters",
                    "キャラ属性",
                    [FLv, FHp, FHpMax, FAtk, FDef, FMag, FRes, FSpd, FExp]),
            ]),

        new(
            "rance08",
            "Rance Quest Magnum",
            GameEngine.System4,
            [
                new(1 << 0, "锁定我方满 HP", "Lock full HP", "味方の HP を最大に固定"),
                new(1 << 1, "敌方一击必杀", "One-hit kills", "敵を一撃で倒す"),
                new(1 << 2, "无限技能次数", "Infinite skill uses", "スキル使用回数無限"),
                new(1 << 3, "魔剑满蓄力", "Max Magnum charge", "マグナム力最大"),
                new(1 << 4, "锁定无限所持金", "Lock infinite gold", "所持金を無限に固定"),
                new(1 << 5, "禁止随机遇敌", "Disable random encounters", "ランダムエンカウント無効"),
            ],
            [
                S4("全员回满 HP", "全員HP全回復", "Full Heal Party", new() { ["r08HealAllParty"] = true }),
                S4("魔剑蓄力拉满", "マグナム最大", "Max Magnum Charge", new() { ["r08MagnumMax"] = true }),
            ],
            Resources:
            [
                F("r08Gold", "所持金", "所持金", "Gold", stateKey: "gold"),
                F("r08Fame", "名声", "名声", "Fame", stateKey: "fame"),
                F("r08FameMax", "名声上限", "最大名声", "Max Fame", stateKey: "fameMax"),
            ],
            SummaryFields: [F("gold", "金", "金", "Gold"), F("fame", "名声", "名声", "Fame")],
            CharGroups:
            [
                new(
                    "r08Characters",
                    "r08CharEdit",
                    "target",
                    "角色属性",
                    "Characters",
                    "キャラ属性",
                    [FLv, FLvMax, FHp, FHpMax, FAtk, FDef, FMag, FRes, FSpd, FExp]),
            ]),

        new(
            "rance09",
            "Rance 09",
            GameEngine.System4,
            [
                new(1 << 0, "我方无伤满 HP", "Party invulnerability and full HP", "味方無敵・HP 最大"),
                new(1 << 1, "敌方一击必杀", "One-hit kills", "敵を一撃で倒す"),
                new(1 << 2, "无限行动", "Unlimited actions", "行動回数無限"),
                new(1 << 3, "金币必掉", "Guaranteed gold drops", "ゴールドのドロップ率 100%"),
                new(1 << 4, "无限资源", "Infinite resources", "資源無限"),
            ],
            [
                S4("全员回满 HP", "全員HP全回復", "Full Heal Party", new() { ["r09HealAllParty"] = true }),
                S4("全员技能强化拉满", "全員スキル最大強化", "Max All Skill Upgrades", new() { ["r09MaxAllSkillUp"] = true }, highRisk: true),
            ],
            Resources:
            [
                F("r09Gold", "所持金", "所持金", "Gold", stateKey: "gold"),
                F("r09SeimaPoint", "圣魔点数", "聖魔P", "Seima Points", stateKey: "seimaPoint"),
                F("r09SeimaStone", "圣魔石", "聖魔石", "Seima Stones", stateKey: "seimaStone"),
            ],
            SummaryFields: [F("gold", "金", "金", "Gold"), F("seimaPoint", "圣魔", "聖魔", "Seima")],
            CharGroups:
            [
                new(
                    "r09Characters",
                    "r09CharEdit",
                    "target",
                    "角色属性",
                    "Characters",
                    "キャラ属性",
                    [FLv, FHp, FHpMax, FAtk, FDef, FMag, FRes, FHit, FEva, F("mov", "移动", "移動", "MOV"), FExp]),
            ]),

        new("escalayer", "超昂天使 エスカレイヤー", GameEngine.System35, System35EscalayerLocks, []),

        // =====================================================================
        // System 4 Extended Games (GenericModifierRegistry — 30 games)
        // =====================================================================
        new(
            "rance06",
            "兰斯 6 / Rance 06",
            GameEngine.System4,
            [
                L(0, "无限金钱", "所持金無限", "Infinite Gold"),
                L(1, "我方满 HP 与行动力", "味方HP・活動力最大", "Party Full HP & AP"),
                L(2, "敌方 1 HP 秒杀", "敵全員HP1", "Enemy 1 HP"),
                L(3, "无限消耗品", "消費アイテム無限", "Infinite Items"),
                L(4, "最高开运值", "開運最大", "Max Luck"),
            ],
            [
                S4("金钱 +10 万", "所持金 +10万", "Gold +100K", new() { ["addGold"] = 100_000 }),
                S4("金钱设为 9999999", "所持金 9999999", "Set Gold 9,999,999", new() { ["gold"] = 9_999_999 }, highRisk: true),
                S4("全员回满 HP 与行动力", "全員HP・活動力全回復", "Full Heal Party", new() { ["cheat"] = "fullHeal" }),
                S4("敌方 HP 设为 1", "敵HPを1にする", "Enemy HP = 1", new() { ["cheat"] = "enemy1Hp" }),
                S4("持有道具补满 99", "所持アイテム99補充", "Refill Held Items to 99", new() { ["cheat"] = "maxItems" }, highRisk: true),
                Boost(Rance06Boost),
            ],
            Resources: [FGold, F("luck", "开运值", "開運", "Luck")],
            CharFields: [FLv, FLvMax, FHp, FHpMax, FAp, FApMax, FExp, FAtk, FDef, FMag, FRes, FHit, FEva],
            CharBoost: Rance06Boost,
            SummaryFields: [F("gold", "金", "金", "Gold"), F("luck", "运", "運", "Luck")]),

        MakeEvenicle2("evenicle2", "イブニクル2 / Evenicle 2"),
        MakeEvenicle2("evenicle2rance", "イブニクル2 ランス / Evenicle 2 Rance"),

        new(
            "daibanchou",
            "大番長 / Daibanchou",
            GameEngine.System4,
            [
                L(0, "无限资金", "資金無限", "Infinite Gold"),
                L(1, "部下满体力与精力", "配下HP・気力最大", "Full Servant HP & Vit"),
                L(2, "部下满忠诚度", "忠誠度最大", "Max Loyalty"),
                L(3, "锁定回合为 1", "ターン1固定", "Lock Turn to 1"),
            ],
            [
                S4("资金 +10 万", "資金 +10万", "Gold +100K", new() { ["addGold"] = 100_000 }),
                S4("资金设为 9999999", "資金 9999999", "Set Gold 9,999,999", new() { ["gold"] = 9_999_999 }, highRisk: true),
                S4("部下满状态与忠诚", "配下全回復・忠誠最大", "Full Heal & Loyalty", new() { ["cheat"] = "fullHeal" }, highRisk: true),
                Boost(DaibanchouBoost),
            ],
            Resources: [FGold, F("turn", "回合", "ターン", "Turn")],
            CharFields: [FLv, FExp, FHp, FHpMax, F("vit", "当前精力", "現在気力", "Vit"), F("vitMax", "最大精力", "最大気力", "Max Vit"), FAtk, FHit, FEva, F("love", "忠诚度", "忠誠度", "Loyalty")],
            CharBoost: DaibanchouBoost,
            SummaryFields: [F("gold", "金", "金", "Gold"), F("turn", "T", "T", "T")]),

        new(
            "daiteikoku",
            "大帝国 / Daiteikoku",
            GameEngine.System4,
            [
                L(0, "无限资源", "資源無限", "Infinite Resources"),
                L(1, "无限技术", "技術無限", "Infinite Technology"),
                L(2, "我方提督满 HP", "提督HP最大", "Full Admiral HP"),
                L(3, "我方无限行动", "味方無限行動", "Unlimited Actions"),
                L(4, "我方星域满治安", "自国治安100", "Max Star Peace"),
            ],
            [
                S4("资源 +10 万", "資源 +10万", "Resource +100K", new() { ["addResource"] = 100_000 }),
                S4("技术 +10 万", "技術 +10万", "Tech +100K", new() { ["addTechnology"] = 100_000 }),
                S4("资源与技术拉满", "資源・技術最大", "Max Resource & Tech", new() { ["resource"] = 9_999_999, ["technology"] = 9_999_999 }, highRisk: true),
                S4("提督回满 HP 并重置行动", "提督全回復・行動リセット", "Heal & Reset Actions", new() { ["cheat"] = "fullHeal" }),
                S4("解锁全部战舰并补满 99", "全艦船解放・99補充", "Unlock All Ships x99", new() { ["cheat"] = "unlockShips" }, highRisk: true),
                Boost(DaiteikokuBoost),
            ],
            Resources: [F("resource", "资源", "資源", "Resource"), F("technology", "技术", "技術", "Technology")],
            CharFields: [FLv, FExp, FHp, FHpMax, FAtk, F("scout", "索敌", "索敵", "Scout")],
            CharBoost: DaiteikokuBoost,
            SummaryFields: [F("resource", "资源", "資源", "Res"), F("technology", "技术", "技術", "Tech")]),

        new(
            "galzoo",
            "GALZOOアイランド / Galzoo Island",
            GameEngine.System4,
            [
                L(0, "无限金钱", "所持金無限", "Infinite Gold"),
                L(1, "敌方 1 HP 秒杀", "敵全員HP1", "Enemy 1 HP"),
                L(2, "100% 掉落", "ドロップ率100%", "100% Drop Rate"),
                L(3, "禁止随机遇敌", "エンカウント無効", "No Encounters"),
                L(4, "无限消耗品", "消費アイテム無限", "Infinite Items"),
            ],
            [
                S4("金钱 +10 万", "所持金 +10万", "Gold +100K", new() { ["addGold"] = 100_000 }),
                S4("金钱设为 9999999", "所持金 9999999", "Set Gold 9,999,999", new() { ["gold"] = 9_999_999 }, highRisk: true),
                S4("敌方 HP 设为 1", "敵HPを1にする", "Enemy HP = 1", new() { ["cheat"] = "enemy1Hp" }),
                S4("持有道具补满 99", "所持アイテム99補充", "Refill Held Items to 99", new() { ["cheat"] = "maxItems" }, highRisk: true),
                Boost(GalzooBoost),
            ],
            Resources: [FGold, F("exp", "迷宫经验", "迷宮EXP", "Dungeon EXP")],
            CharFields: [FLv, FHp, FAtk, FDef, FMag, FRes, FEva, FLove],
            CharBoost: GalzooBoost,
            SummaryFields: [F("gold", "金", "金", "Gold"), F("exp", "经验", "EXP", "EXP")]),

        new(
            "toushin3",
            "闘神都市III / Toushin Toshi III",
            GameEngine.System4,
            [
                L(0, "无限金钱", "所持金無限", "Infinite Gold"),
                L(1, "主角满 HP", "主人公HP最大", "Full Hero HP"),
                L(2, "敌方 1 HP 秒杀", "敵HP1", "Enemy 1 HP"),
                L(3, "禁止随机遇敌", "エンカウント無効", "No Encounters"),
                L(4, "无限消耗品", "消費アイテム無限", "Infinite Items"),
            ],
            [
                S4("金钱 +10 万", "所持金 +10万", "Gold +100K", new() { ["addGold"] = 100_000 }),
                S4("金钱设为 9999999", "所持金 9999999", "Set Gold 9,999,999", new() { ["gold"] = 9_999_999 }, highRisk: true),
                S4("主角回满 HP", "主人公HP全回復", "Full Heal Hero", new() { ["cheat"] = "fullHeal" }),
                S4("敌方 HP 设为 1", "敵HPを1にする", "Enemy HP = 1", new() { ["cheat"] = "enemy1Hp" }),
                S4("持有道具补满 99", "所持アイテム99補充", "Refill Held Items to 99", new() { ["cheat"] = "maxItems" }, highRisk: true),
                S4("主角一键强化", "主人公一括強化", "Boost Hero Stats", new() { ["cheat"] = "boostAll" }, highRisk: true),
            ],
            Resources: [FGold, FLv, FHp, FHpMax, FAtk, FDef, FHit, FEva, FExp],
            SummaryFields: [F("gold", "金", "金", "Gold"), F("hp", "HP", "HP", "HP")]),

        new(
            "bladebriders",
            "ブレードブライダース / Blade Briders",
            GameEngine.System4,
            [
                L(0, "无限金钱", "所持金無限", "Infinite Gold"),
                L(1, "我方满 HP", "味方HP最大", "Party Full HP"),
                L(2, "敌方 1 HP 秒杀", "敵HP1", "Enemy 1 HP"),
                L(3, "无限行动点数", "行動P無限", "Infinite AP"),
                L(4, "开启成长加成", "成長ボーナス有効", "Growth Bonus ON"),
            ],
            [
                S4("金钱 +10 万", "所持金 +10万", "Gold +100K", new() { ["addGold"] = 100_000 }),
                S4("金钱设为 9999999", "所持金 9999999", "Set Gold 9,999,999", new() { ["gold"] = 9_999_999 }, highRisk: true),
                S4("我方回满 HP", "味方HP全回復", "Full Heal Party", new() { ["cheat"] = "fullHeal" }),
                S4("敌方 HP 设为 1", "敵HPを1にする", "Enemy HP = 1", new() { ["cheat"] = "enemy1Hp" }),
                Boost(BladeBridersBoost),
            ],
            Resources: [FGold, FAp],
            CharFields: [FLv, FExp, FHp, FHpMax, FAtk, FDef, FHit, FEva, F("move", "移动力", "移動力", "Move")],
            CharBoost: BladeBridersBoost,
            SummaryFields: [F("gold", "金", "金", "Gold"), F("ap", "AP", "AP", "AP")]),

        new(
            "yorugakuru",
            "夜が来る！ / Yoru ga Kuru!",
            GameEngine.System4,
            [
                L(0, "无限金钱", "所持金無限", "Infinite Gold"),
                L(1, "我方满 HP", "味方HP最大", "Party Full HP"),
                L(2, "免疫异常状态", "状態異常無効", "Debuff Immunity"),
                L(3, "开启休闲双倍收益", "カジュアル強化有効", "Casual Mode Boost"),
            ],
            [
                S4("金钱 +10 万", "所持金 +10万", "Gold +100K", new() { ["addGold"] = 100_000 }),
                S4("金钱设为 999999", "所持金 999999", "Set Gold 999,999", new() { ["gold"] = 999_999 }, highRisk: true),
                S4("全员回血并清除异常", "全員全回復・異常解除", "Full Heal & Cure", new() { ["cheat"] = "fullHeal" }),
                Boost(YorugakuruBoost),
            ],
            Resources: [FGold],
            CharFields: [FLv, FHp, FHpMax, FExp, FAtk, FSpd, FHit, FMag],
            CharBoost: YorugakuruBoost,
            SummaryFields: [F("gold", "金", "金", "Gold")]),

        new(
            "waidonyo",
            "わいどにょ / Waidonyo",
            GameEngine.System4,
            [
                L(0, "我方满 HP", "味方HP最大", "Party Full HP"),
                L(1, "无限金钱", "所持金無限", "Infinite Gold"),
                L(2, "敌方 1 HP 秒杀", "敵HP1", "Enemy 1 HP"),
            ],
            [
                S4("金钱设为 9999999", "所持金 9999999", "Set Gold 9,999,999", new() { ["gold"] = 9_999_999 }, highRisk: true),
                S4("我方回满 HP", "味方HP全回復", "Full Heal Party", new() { ["cheat"] = "fullHeal" }),
                S4("敌方 HP 设为 1", "敵HPを1にする", "Enemy HP = 1", new() { ["cheat"] = "enemy1Hp" }),
                Boost(WaidonyoBoost),
            ],
            Resources: [FGold],
            CharFields: [FLv, FHp, FHpMax, FAtk, FDef, FMag, FRes, FHit],
            CharBoost: WaidonyoBoost,
            SummaryFields: [F("gold", "金", "金", "Gold")]),

        new(
            "sanbiki",
            "三匹が斬る！ / Sanbiki",
            GameEngine.System4,
            [
                L(0, "无限金钱", "所持金無限", "Infinite Gold"),
                L(1, "我方满 HP", "味方HP最大", "Party Full HP"),
                L(2, "满幸运且零厄运", "幸運最大・不運0", "Max Luck & 0 Bad Luck"),
                L(3, "无限消耗品", "消費アイテム無限", "Infinite Items"),
            ],
            [
                S4("金钱 +10 万", "所持金 +10万", "Gold +100K", new() { ["addGold"] = 100_000 }),
                S4("金钱设为 9999999", "所持金 9999999", "Set Gold 9,999,999", new() { ["gold"] = 9_999_999 }, highRisk: true),
                S4("全员回满 HP", "全員HP全回復", "Full Heal Party", new() { ["cheat"] = "fullHeal" }),
                S4("持有道具补满", "所持アイテム補充", "Refill Held Items", new() { ["cheat"] = "maxItems" }, highRisk: true),
                Boost(SanbikiBoost),
            ],
            Resources: [FGold, F("luck", "幸运", "幸運", "Luck")],
            CharFields: [FHp, FHpMax, FAtk, FDef, FMag, FSpd],
            CharBoost: SanbikiBoost,
            SummaryFields: [F("gold", "金", "金", "Gold"), F("luck", "运", "運", "Luck")]),

        new(
            "dorapeko",
            "どらぺこ！ / Dorapeko",
            GameEngine.System4,
            [
                L(0, "我方满 HP", "味方HP最大", "Party Full HP"),
                L(1, "满好感度", "好感度最大", "Max Affection"),
                L(2, "我方无限行动", "味方無限行動", "Unlimited Actions"),
            ],
            [
                S4("全员回满 HP 并重置行动", "全員全回復・行動リセット", "Full Heal & Reset Actions", new() { ["cheat"] = "fullHeal" }),
                Boost(DorapekoBoost),
            ],
            CharFields: [FLv, FHp, FHpMax, FAtk, FLove, FExp],
            CharBoost: DorapekoBoost),

        new(
            "haruurare",
            "はるうられ / Haruurare",
            GameEngine.System4,
            [
                L(0, "无限金钱", "所持金無限", "Infinite Gold"),
                L(1, "成员满体力", "メンバー体力最大", "Full Member HP"),
                L(2, "最高信用等级", "信用度最大", "Max Credit"),
            ],
            [
                S4("金钱 +10 万", "所持金 +10万", "Gold +100K", new() { ["addGold"] = 100_000 }),
                S4("金钱设为 9999999", "所持金 9999999", "Set Gold 9,999,999", new() { ["gold"] = 9_999_999 }, highRisk: true),
                S4("上缴额度清零", "上納額ゼロ", "Zero Quota", new() { ["quota"] = 0 }, highRisk: true),
                S4("全员体力回满", "全員体力全回復", "Full Heal Members", new() { ["cheat"] = "fullHeal" }),
                S4("解锁全部商品购买", "全アイテム購入解放", "Unlock All Shop Items", new() { ["cheat"] = "unlockItems" }, highRisk: true),
                Boost(HaruurareBoost),
            ],
            Resources: [FGold, F("credit", "信用点数", "信用ポイント", "Credit"), F("quota", "上缴额度", "上納額", "Quota")],
            CharFields: [FHp, F("skill", "技巧", "テクニック", "Skill"), F("visual", "魅力", "ビジュアル", "Visual")],
            CharBoost: HaruurareBoost,
            SummaryFields: [F("gold", "金", "金", "Gold"), F("credit", "信用", "信用", "Credit")]),

        new(
            "oyakorankan",
            "母娘乱館 / Oyakorankan",
            GameEngine.System4,
            [
                L(0, "满爱情防卫值", "ラブガード最大", "Max Love Guard"),
                L(1, "满星级评价", "勝ち星最大", "Max Stars"),
                L(2, "清空受孕槽", "受精ゲージ0", "Zero Fertilization"),
                L(3, "敌方能力清零", "敵能力ゼロ", "Weaken Enemies"),
            ],
            [
                S4("全员满防卫与星级并清零受孕槽", "全員全回復・受精ゼロ", "Full Guard & Clear Fert", new() { ["cheat"] = "fullHeal" }),
                S4("敌方攻击与精力清零", "敵の攻撃・精力ゼロ", "Weaken Enemies", new() { ["cheat"] = "weakenEnemy" }),
            ],
            CharFields: [F("hp", "防卫值", "ラブガード", "Love Guard"), F("star", "星级", "勝ち星", "Stars"), F("fert", "受孕槽", "受精ゲージ", "Fert Gauge")],
            CharBoost: OyakorankanBoost,
            SummaryFields: [F("day", "第", "日", "Day")]),

        new(
            "tsumashibori",
            "妻しぼり / Tsumashibori",
            GameEngine.System4,
            [
                L(0, "无限金钱", "所持金無限", "Infinite Gold"),
                L(1, "满体力与精力", "体力・精力最大", "Full HP & SP"),
                L(2, "女主满好感零嫉妒", "ヒロイン愛情最大・嫉妬0", "Max Love & 0 Jealousy"),
                L(3, "情敌精力清零", "ライバル精力0", "Weaken Rivals"),
                L(4, "无限消耗品", "アイテム無限", "Infinite Items"),
            ],
            [
                S4("金钱 +10 万", "所持金 +10万", "Gold +100K", new() { ["addGold"] = 100_000 }),
                S4("金钱设为 9999999", "所持金 9999999", "Set Gold 9,999,999", new() { ["gold"] = 9_999_999 }, highRisk: true),
                S4("回满体力精力与好感", "体力・精力・愛情回復", "Full Heal & Love", new() { ["cheat"] = "fullHeal" }, highRisk: true),
                S4("情敌精力与好感清零", "ライバル無力化", "Weaken Rivals", new() { ["cheat"] = "weakenEnemy" }),
                S4("持有道具补满 99", "所持アイテム99補充", "Refill Held Items to 99", new() { ["cheat"] = "maxItems" }, highRisk: true),
            ],
            Resources: [FGold, FHp, FHpMax, FSp, FSpMax, FLv, FExp],
            SummaryFields: [F("gold", "金", "金", "Gold"), F("hp", "体力", "体力", "HP")]),

        MakeOkusama("okusamajun", "奥様管理人 純愛 / Okusama Junai"),
        MakeOkusama("okusamantr", "奥様管理人 NTR / Okusama NTR"),

        new(
            "escalayer_reboot",
            "エスカレイヤーR / Escalayer Reboot",
            GameEngine.System4,
            [
                L(0, "满能量与 Libido", "エネルギー・リビドー最大", "Max Energy & Libido"),
                L(1, "满和平点与爱情", "ピース・愛情最大", "Max Peace & Love"),
                L(2, "常驻 Boost 强化", "ブースト常時有効", "Always Boosted"),
                L(3, "强化护盾与攻防速", "シールド・能力強化", "Boost Combat Stats"),
            ],
            [
                S4("和平点 +50000", "ピース +50000", "Peace +50,000", new() { ["addPeace"] = 50_000 }),
                S4("回满能量并开启 Boost", "エネルギー全快・ブースト", "Full Energy & Boost", new() { ["cheat"] = "fullHeal" }),
                S4("全属性一键强化", "全ステータス強化", "Boost All Stats", new() { ["cheat"] = "boostAll" }, highRisk: true),
            ],
            Resources:
            [
                F("peace", "和平点", "ピース", "Peace"),
                F("love", "爱情", "愛情", "Love"),
                F("libido", "Libido", "リビドー", "Libido"),
                F("energy", "能量", "エネルギー", "Energy"),
                F("shield", "护盾", "シールド", "Shield"),
                FAtk, FDef, FSpd,
            ],
            SummaryFields: [F("peace", "和平", "P", "Peace"), F("energy", "能量", "EN", "EN")]),

        new(
            "ixseal",
            "イクシール / Ixseal",
            GameEngine.System4,
            [
                L(0, "女主满 HP 与能量", "ヒロインHP・エネルギー最大", "Full HP & Energy"),
                L(1, "清除污染度", "汚染度ゼロ", "Zero Pollution"),
                L(2, "女主满好感度", "好感度最大", "Max Favorability"),
                L(3, "无限魔石板", "マジックプレート無限", "Infinite Magic Plates"),
            ],
            [
                S4("魔石板拉满 (12)", "マジックプレート最大 (12)", "Max Magic Plates (12)", new() { ["gold"] = 12 }, highRisk: true),
                S4("全员回满 HP/能量并清除污染", "全員全回復・汚染除去", "Full Heal & Purify", new() { ["cheat"] = "fullHeal" }),
                S4("能源与魔石板拉满", "エネルギー・魔石板最大", "Max Energy & Magic Plates", new() { ["cheat"] = "maxItems" }, highRisk: true),
                Boost(IxsealBoost),
            ],
            Resources: [F("gold", "魔石板", "マジックプレート", "Magic Plates"), F("energy", "能源", "エネルギー", "Energy")],
            CharFields: [FHp, FHpMax, FAtk, FDef, FSpd, F("energy", "能量", "エネルギー", "Energy"), FLove, F("pollute", "污染度", "汚染度", "Pollution")],
            CharBoost: IxsealBoost,
            SummaryFields: [F("gold", "魔石", "板", "Plate"), F("energy", "能源", "EN", "EN")]),

        new(
            "pascha3",
            "パステルチャイム3 / Pastel Chime 3",
            GameEngine.System4,
            [
                L(0, "无限金钱", "所持金無限", "Infinite Gold"),
                L(1, "无限行动点数", "行動P無限", "Infinite AP"),
                L(2, "全员满 HP/SP 与士气", "全員HP・SP・テンション最大", "Full HP/SP & Tension"),
                L(3, "女主满好感度", "ヒロイン好感度最大", "Max Favorability"),
                L(4, "无限消耗品", "アイテム無限", "Infinite Items"),
            ],
            [
                S4("金钱 +10 万", "所持金 +10万", "Gold +100K", new() { ["addGold"] = 100_000 }),
                S4("金钱设为 9999999", "所持金 9999999", "Set Gold 9,999,999", new() { ["gold"] = 9_999_999 }, highRisk: true),
                S4("全员回满 HP/SP 与 AP", "全員HP・SP・AP全回復", "Full Heal & AP", new() { ["cheat"] = "fullHeal" }),
                S4("持有道具补满 99", "所持アイテム99補充", "Refill Held Items to 99", new() { ["cheat"] = "maxItems" }, highRisk: true),
                Boost(Pascha3Boost),
            ],
            Resources: [FGold, FAp],
            CharFields: [FLv, FExp, F("bp", "BP", "BP", "BP"), FHp, FSp],
            CharBoost: Pascha3Boost,
            SummaryFields: [F("gold", "金", "金", "Gold"), F("ap", "AP", "AP", "AP")]),

        new(
            "haharanman",
            "母爛漫 / Haharanman",
            GameEngine.System4,
            [
                L(0, "无限行动点数", "行動P無限", "Infinite AP"),
                L(1, "满精神与恢复点", "メンタル・回復P最大", "Max Mental & Refresh"),
                L(2, "开启免消耗与经验加成", "消費無効・経験値UP", "No Spend & EXP Boost"),
                L(3, "解除时段与行动限制", "時間帯・制限解除", "Remove Restrictions"),
            ],
            [
                S4("回满行动点与精神", "行動P・メンタル全回復", "Full AP & Mental", new() { ["cheat"] = "fullHeal" }),
                S4("开启全部官方辅助", "全アシスト機能有効化", "Enable All Assists", new() { ["cheat"] = "boostAll" }, highRisk: true),
            ],
            Resources:
            [
                FAp, FLv, FExp,
                F("mental", "精神力", "メンタル", "Mental"),
                F("refresh", "恢复点数", "リフレッシュP", "Refresh Point"),
                F("days", "剩余天数", "残り日数", "Days Left"),
            ],
            SummaryFields: [F("ap", "AP", "AP", "AP"), F("mental", "精神", "心", "Mental")]),

        new(
            "tsumamigui3",
            "妻みぐい3 / Tsumamigui 3",
            GameEngine.System4,
            [
                L(0, "无限金钱", "所持金無限", "Infinite Gold"),
                L(1, "无限精力", "精力無限", "Infinite Energy"),
                L(2, "清除情敌痕迹", "ライバル値ゼロ", "Clear Rival Traces"),
                L(3, "无限消耗品", "アイテム無限", "Infinite Items"),
            ],
            [
                S4("金钱 +10 万", "所持金 +10万", "Gold +100K", new() { ["addGold"] = 100_000 }),
                S4("金钱设为 999999", "所持金 999999", "Set Gold 999,999", new() { ["gold"] = 999_999 }, highRisk: true),
                S4("回满精力并清除情敌", "精力全快・ライバル除去", "Full Energy & Clear Rival", new() { ["cheat"] = "fullHeal" }),
                S4("持有道具补满 99", "所持アイテム99補充", "Refill Held Items to 99", new() { ["cheat"] = "maxItems" }, highRisk: true),
                Boost(Tsumamigui3Boost),
            ],
            Resources: [FGold, F("energy", "精力", "精力", "Energy")],
            CharFields: [FLv, FLove, F("seed", "主角进度", "進行値", "Seed"), F("rival", "情敌值", "敵値", "Rival")],
            CharBoost: Tsumamigui3Boost,
            SummaryFields: [F("gold", "金", "金", "Gold"), F("energy", "精力", "精力", "EN")]),

        new(
            "maman",
            "は〜とふるママン / Heartful Maman",
            GameEngine.System4,
            [
                L(0, "无限道具", "アイテム無限", "Infinite Items"),
                L(1, "满野性与心情", "ワイルド・機嫌最大", "Max Wild & Humor"),
                L(2, "女主满好感度", "好感度最大", "Max Fondness"),
            ],
            [
                S4("补满道具与心情", "アイテム・機嫌全快", "Refill Items & Humor", new() { ["cheat"] = "fullHeal" }, highRisk: true),
                S4("全属性与好感强化", "全能力・好感度最大", "Boost All & Fondness", new() { ["cheat"] = "boostAll" }, highRisk: true),
            ],
            Resources:
            [
                F("condom", "道具数", "アイテム数", "Items"),
                F("wild", "野性度", "ワイルド", "Wild"),
                F("mcon", "恋母度", "マザコン度", "Mother Complex"),
                F("humor", "心情", "機嫌", "Humor"),
            ],
            SummaryFields: [F("condom", "道具", "道具", "Item"), F("wild", "野性", "W", "Wild")]),

        new(
            "haruka",
            "超昂閃忍ハルカ / Beat Blades Haruka",
            GameEngine.System4,
            [
                L(0, "我方满障壁与淫力", "味方障壁・淫力最大", "Full Barrier HP & Energy"),
                L(1, "敌方 1 HP 秒杀", "敵HP1・一撃撃破", "Enemy 1 HP"),
                L(2, "行动骰子满 (8)", "サイコロ数最大 (8)", "Max Action Dice (8)"),
                L(3, "和平度锁定 100", "ピースポイント100固定", "Lock Peace at 100"),
                L(4, "鬼畜度锁定 0", "鬼畜度ゼロ固定", "Lock Dark Point at 0"),
                L(5, "女主满好感度", "ヒロイン好感度最大", "Max Affection"),
            ],
            [
                S4("全员回满障壁与淫力", "全員障壁・淫力全回復", "Full Heal & Energy", new() { ["cheat"] = "fullHeal" }),
                S4("敌方 HP 设为 1", "敵HPを1にする", "Set Enemy HP to 1", new() { ["cheat"] = "enemy1Hp" }),
                S4("和平度 100 且鬼畜度清零", "ピース100・鬼畜度0", "Max Peace & Zero Dark", new() { ["peace"] = 100, ["dark"] = 0 }, highRisk: true),
                S4("清除败北与凌辱计数", "敗北・凌辱回数クリア", "Clear Defeat & Abuse Counts", new() { ["cheat"] = "clearDefeats" }, highRisk: true),
                Boost(HarukaBoost),
            ],
            Resources:
            [
                F("sai", "行动骰子", "サイコロ", "Dice"),
                F("peace", "和平度", "ピース", "Peace"),
                F("dark", "鬼畜度", "鬼畜度", "Dark"),
                F("libido", "欲求度", "リビドー", "Libido"),
                F("days", "期限天数", "リミット日数", "Limit Days"),
            ],
            CharFields:
            [
                FHp, FHpMax,
                F("energy", "淫力", "淫力", "Energy"),
                FLove, FAtk, FDef,
                F("spd", "反应", "反応力", "Reaction"),
                F("border", "恋爱值", "恋愛値", "Romance"),
            ],
            CharBoost: HarukaBoost,
            SummaryFields: [F("sai", "骰子", "賽", "Dice"), F("peace", "和平", "P", "Peace"), F("dark", "鬼畜", "鬼", "Dark")]),

        MakePastelChime2("pastelchime2", "ぱすてるチャイムContinue / Pastel Chime Continue", includeDungeonTimerLock: true),
        MakePastelChime2("paschacpp", "ぱすてるチャイムContinue++ / Pastel Chime Continue++", includeDungeonTimerLock: false),

        new(
            "dalkgaiden",
            "DALK外伝 / DALK Gaiden",
            GameEngine.System4,
            [
                L(0, "全员满体力/移动/必杀", "全員体力・移動・必殺最大", "Full HP, MOV & Special"),
                L(1, "敌方 1 HP 秒杀", "敵全員HP1", "Enemy 1 HP"),
            ],
            [
                S4("全员回满体力与行动", "全員体力・行動全回復", "Full Heal HP & Actions", new() { ["cheat"] = "fullHeal" }),
                S4("敌方 HP 设为 1", "敵HPを1にする", "Enemy HP = 1", new() { ["cheat"] = "enemy1Hp" }),
                S4("重置当前回合为 1", "現在ターンを1にリセット", "Reset Turn to 1", new() { ["cheat"] = "resetTurn" }, highRisk: true),
                Boost(DalkGaidenBoost),
            ],
            CharFields:
            [
                FLv, FExp, FHp, FHpMax, FAtk, FDef, FMag,
                F("mdef", "魔抵", "魔抵力", "MDEF"),
                FHit, FEva,
                F("mov", "移动", "移動", "MOV"),
                F("movMax", "最大移动", "最大移動", "Max MOV"),
                F("special", "必杀次数", "必殺回数", "Special"),
            ],
            CharBoost: DalkGaidenBoost,
            SummaryFields: [F("floor", "层", "階", "Fl"), F("turn", "T", "T", "T")]),

        new(
            "dungeonsdolls",
            "Dungeons & Dolls",
            GameEngine.System4,
            [
                L(0, "全员满 HP 并解麻痹", "全員HP最大・麻痺解除", "Full HP & Cure Palsy"),
                L(1, "敌方 1 HP 秒杀", "敵HP1", "Enemy 1 HP"),
                L(2, "禁止随机遇敌", "ランダムエンカウント無効", "Disable Encounters"),
            ],
            [
                S4("全员回满 HP 与槽位", "全員HP・ゲージ全回復", "Full Heal HP & Gauges", new() { ["cheat"] = "fullHeal" }),
                S4("敌方 HP 设为 1", "敵HPを1にする", "Enemy HP = 1", new() { ["cheat"] = "enemy1Hp" }),
                S4("解锁全部人偶", "全ドール解放", "Unlock All Dolls", new() { ["cheat"] = "unlockDolls" }, highRisk: true),
                Boost(DungeonsDollsBoost),
            ],
            CharFields: [FLv, FExp, FHp, FHpMax, FAtk],
            CharBoost: DungeonsDollsBoost,
            SummaryFields: [F("floor", "层", "階", "Fl"), F("cleanup", "扫", "掃", "Clean"), F("detox", "净", "浄", "Detox")]),

        new(
            "shamanssanctuary",
            "しゃーまんず・さんくちゅあり / Shaman's Sanctuary",
            GameEngine.System4,
            [
                L(0, "全员满体力/精神/气合", "全員体力・精神・気合最大", "Full HP, MP & Ki"),
                L(1, "敌方 1 HP 秒杀", "敵全員HP1", "Enemy 1 HP"),
            ],
            [
                S4("共享经验 +50000", "共有EXP +50000", "Shared EXP +50,000", new() { ["addExp"] = 50_000 }),
                S4("共享经验设为 999999", "共有EXP 999999", "Set Shared EXP 999,999", new() { ["exp"] = 999_999 }, highRisk: true),
                S4("全员回满体力/精神/气合", "全員体力・精神・気合全回復", "Full Heal HP, MP & Ki", new() { ["cheat"] = "fullHeal" }),
                S4("敌方 HP 设为 1", "敵HPを1にする", "Enemy HP = 1", new() { ["cheat"] = "enemy1Hp" }),
                Boost(ShamansSanctuaryBoost),
            ],
            Resources: [F("exp", "共享经验", "共有EXP", "Shared EXP")],
            CharFields:
            [
                FHp, FHpMax, FMp, FMpMax,
                F("ki", "气合", "気合", "Ki"),
                F("kiMax", "气合上限", "気合上限", "Max Ki"),
                FAtk, FMag, FDef,
                F("mdef", "抵抗", "抵抗力", "RES"),
                FHit, FEva,
                F("act", "行动", "行動", "ACT"),
                F("pts", "加点", "振り分け", "Pts"),
            ],
            CharBoost: ShamansSanctuaryBoost,
            SummaryFields: [F("exp", "经验", "EXP", "EXP"), F("day", "日", "日", "Day")]),

        new(
            "harukaninja",
            "疾風！？忍者大作戦 / Shippuu!? Ninja Daisakusen",
            GameEngine.System4,
            [
                L(0, "全员满 HP 与 SP", "全員HP・SP最大", "Party Full HP & SP"),
                L(1, "敌方 1 HP 秒杀", "敵全員HP1", "Enemy 1 HP"),
            ],
            [
                S4("技能券 +100", "スキルチケット +100", "Tickets +100", new() { ["addTickets"] = 100 }),
                S4("技能券设为 9999", "スキルチケット 9999", "Set Tickets 9,999", new() { ["tickets"] = 9999 }, highRisk: true),
                S4("全员回满 HP 与 SP", "全員HP・SP全回復", "Full Heal HP & SP", new() { ["cheat"] = "fullHeal" }),
                S4("敌方 HP 设为 1", "敵HPを1にする", "Enemy HP = 1", new() { ["cheat"] = "enemy1Hp" }),
                S4("技能与被动补满", "スキル・パッシブ最大補充", "Max Skills & Passives", new() { ["cheat"] = "maxItems" }, highRisk: true),
                Boost(HarukaNinjaBoost),
            ],
            Resources: [F("tickets", "技能券", "スキルチケット", "Tickets")],
            CharFields: [FLv, FExp, FHp, FHpMax, FSp, FSpMax, FAtk, FDef, FSpd, F("skillSpace", "技能槽", "スキル枠", "Skill Space")],
            CharBoost: HarukaNinjaBoost,
            SummaryFields: [F("tickets", "券", "券", "Tkt")]),

        // =====================================================================
        // System 3.5 Extended Games (GenericModifierRegistry — 13 games)
        // =====================================================================
        new(
            "daiakuji",
            "大悪司 / Daiakuji",
            GameEngine.System35,
            [
                L(0, "无限资金", "資金無限", "Infinite Gold"),
                L(1, "债务清零", "借金ゼロ", "Zero Debt"),
                L(2, "全员高体力", "全員HP維持", "Keep High HP"),
                L(3, "满忠诚与人气", "忠誠・人気最大", "Max Loyalty & Popularity"),
            ],
            [
                Str("资金 +10000", "資金 +10000", "Gold +10,000", "da_gold_add=10000"),
                Str("资金设为 60000", "資金 60000", "Max Gold (60,000)", "da_gold_max", highRisk: true),
                Str("债务清零", "借金ゼロ", "Clear Debt", "da_debt_zero", highRisk: true),
                Str("全员体力强化 999", "全員HP999強化", "Boost All HP to 999", "da_hp_boost", highRisk: true),
                Str("满忠诚与店铺人气", "忠誠・人気最大", "Max Loyalty & Popularity", "da_love_max", highRisk: true),
                Str("区域治安最佳", "地域治安良好", "Best Region Security", "da_security_max", highRisk: true),
                Str("解锁全部特殊道具", "特殊アイテム全解放", "Unlock All Special Items", "da_items_unlock", highRisk: true),
            ],
            SummaryFields: [F("gold", "资金", "金", "Gold"), F("debt", "债务", "借", "Debt")]),

        new(
            "rance5d",
            "ランス5D / Rance 5D",
            GameEngine.System35,
            [
                L(0, "全员满 HP", "全員HP最大", "Party Full HP"),
                L(1, "无限迷宫行动", "迷宮行動回数無限", "Infinite Actions"),
                L(2, "道具满耐久", "持ち物耐久最大", "Max Durability"),
                L(3, "金块与经验玉满额", "金塊・超経験玉99", "Max Gold & EXP Orbs"),
            ],
            [
                Str("全员回满 HP", "全員HP全回復", "Full Heal Party", "r5d_heal"),
                Str("全员能力大幅强化", "全員ステータス強化", "Boost All Stats", "r5d_stats_boost", highRisk: true),
                Str("金块与经验玉补满 99", "金塊・経験玉99", "99 Gold Bars & EXP Orbs", "r5d_gold_exp", highRisk: true),
                Str("全女主好感度 100", "ヒロイン愛P最大", "Max Heroine Affection", "r5d_love_max", highRisk: true),
                Str("道具耐久度补满 99", "持ち物耐久99", "Max Item Durability", "r5d_durability", highRisk: true),
            ],
            SummaryFields: [F("hp", "HP", "HP", "HP"), F("ap", "行动", "行", "AP")]),

        new(
            "tsumamigui",
            "妻みぐい / Tsumamigui",
            GameEngine.System35,
            [
                L(0, "无限耐久力", "耐久力無限", "Infinite Stamina"),
                L(1, "技巧等级全满", "技巧レベル最大", "Max Tech Levels"),
            ],
            [
                Str("耐久力设为 999", "耐久力 999", "Stamina = 999", "tm1_stamina_max", highRisk: true),
                Str("全技巧等级设为 10", "全技巧レベル10", "All Tech Lv 10", "tm1_tech_max", highRisk: true),
                Str("女主等级设为 10", "ヒロインレベル10", "Heroine Lv 10", "tm1_heroine_max", highRisk: true),
                Str("经验值 +500", "経験値 +500", "EXP +500", "tm1_exp_add=500"),
            ],
            SummaryFields: [F("stamina", "耐久", "耐久", "Sta"), F("lv", "Lv", "Lv", "Lv")]),

        new(
            "kichikuou",
            "鬼畜王ランス / Kichikuou Rance",
            GameEngine.System35,
            [
                L(0, "无限资金", "資金無限", "Infinite Gold"),
                L(1, "我方无限行动", "味方無限行動", "Unlimited Actions"),
            ],
            [
                Str("资金 +1000（×10万G）", "資金 +1000", "Gold +1,000", "kr_gold_add=1000"),
                Str("资金拉满 60000", "資金最大", "Max Gold", "kr_gold_max", highRisk: true),
                Str("重置部队行动", "部隊行動リセット", "Reset Unit Actions", "kr_reset_actions"),
            ],
            SummaryFields: [F("gold", "资金", "金", "Gold"), F("month", "月", "月", "M")]),

        new(
            "kaerunyo",
            "かえるにょ・ぱにょ〜ん / Kaerunyo Panyon",
            GameEngine.System35,
            [
                L(0, "无限金钱", "所持金無限", "Infinite Gold"),
                L(1, "无限捕获绳", "捕獲ロープ無限", "Infinite Ropes"),
            ],
            [
                Str("金钱 +10000", "所持金 +10000", "Gold +10,000", "kn_gold_add=10000"),
                Str("金钱拉满 60000", "所持金最大", "Max Gold", "kn_gold_max", highRisk: true),
                Str("捕获绳与命中羽补满 99", "ロープ・羽 99補充", "Refill Ropes & Feathers", "kn_items_max", highRisk: true),
            ],
            SummaryFields: [F("gold", "金", "金", "Gold"), F("ropes", "绳", "縄", "Ropes")]),

        new(
            "rance04",
            "ランスIV / Rance IV",
            GameEngine.System35,
            [
                L(0, "全员满 HP 与气力", "全員HP・気力最大", "Party Full HP & SP"),
                L(1, "敌方 1 HP 秒杀", "敵全員HP1", "Enemy 1 HP"),
                L(2, "无限金钱", "所持金無限", "Infinite Gold"),
            ],
            [
                Str("金钱 +10000", "所持金 +10000", "Gold +10,000", "r04_gold_add=10000"),
                Str("金钱拉满", "所持金最大", "Max Gold", "r04_gold_max", highRisk: true),
                Str("全员回满 HP 与气力", "全員HP・気力全回復", "Full Heal HP & SP", "r04_heal"),
                Str("敌方 HP 设为 1", "敵HPを1にする", "Enemy HP = 1", "r04_enemy_onehit"),
                Str("重置全员行动", "全員行動リセット", "Reset Party Actions", "r04_reset_actions"),
                Str("经验值 +5000", "EXP +5000", "EXP +5,000", "r04_exp_add=5000", highRisk: true),
                Str("全员属性强化", "全員ステータス強化", "Boost All Stats", "r04_stats_boost", highRisk: true),
            ],
            SummaryFields: [F("gold", "金", "金", "Gold"), F("hp", "HP", "HP", "HP"), F("sp", "气", "気", "SP")]),

        new(
            "tsumamigui2",
            "妻みぐい2 / Tsumamigui 2",
            GameEngine.System35,
            [
                L(0, "无限体力", "体力無限", "Infinite Stamina"),
                L(1, "无限金钱", "所持金無限", "Infinite Gold"),
                L(2, "零惩罚与零优树不满度", "ペナルティ・優樹不満度0", "Zero Penalty & Discontent"),
            ],
            [
                Str("体力回满", "体力全回復", "Max Stamina", "tm2_stamina_max"),
                Str("金钱 +1000", "所持金 +1000", "Gold +1,000", "tm2_gold_add=1000"),
                Str("金钱拉满", "所持金最大", "Max Gold", "tm2_gold_max", highRisk: true),
                Str("全属性拉满", "全ステータス最大", "Max All Stats", "tm2_stats_max", highRisk: true),
                Str("全女主好感拉满", "全ヒロイン好感度最大", "Max Heroine Affection", "tm2_love_max", highRisk: true),
                Str("清除惩罚与不满度", "ペナルティ・不満度クリア", "Clear Penalty & Discontent", "tm2_clear_penalty"),
                Str("解锁全回想", "全回想解放", "Unlock All Recalls", "tm2_unlock_recall", highRisk: true),
            ],
            SummaryFields: [F("stamina", "体力", "体", "Sta"), F("gold", "金", "金", "Gold"), F("penalty", "罚", "罰", "Pen")]),

        new(
            "toushin1",
            "闘神都市 / Toushin Toshi",
            GameEngine.System35,
            [
                L(0, "锁定满 HP 与气力", "HP・気力最大ロック", "Lock Full HP & VT"),
                L(1, "敌方 1 HP 秒杀", "敵HP1", "Enemy 1 HP"),
                L(2, "无限金钱", "所持金無限", "Infinite Gold"),
            ],
            [
                Str("金钱 +10000", "所持金 +10000", "Gold +10,000", "t1_gold_add=10000"),
                Str("金钱拉满", "所持金最大", "Max Gold", "t1_gold_max", highRisk: true),
                Str("回满 HP 与气力", "HP・気力全回復", "Full Heal HP & VT", "t1_heal"),
                Str("敌方 HP 设为 1", "敵HPを1にする", "Enemy HP = 1", "t1_enemy_onehit"),
                Str("经验值 +5000", "EXP +5000", "EXP +5,000", "t1_exp_add=5000", highRisk: true),
                Str("消耗道具补满", "消費アイテム補充", "Max Consumable Items", "t1_items_max", highRisk: true),
                Str("角色属性强化", "ステータス強化", "Boost Stats", "t1_stats_boost", highRisk: true),
            ],
            SummaryFields: [F("hp", "HP", "HP", "HP"), F("vt", "气", "気", "VT"), F("gold", "金", "金", "Gold")]),

        new(
            "toushin2",
            "闘神都市II / Toushin Toshi II",
            GameEngine.System35,
            [
                L(0, "锁定满 HP 与 SP", "HP・SP最大ロック", "Lock Full HP & SP"),
                L(1, "敌方 1 HP 秒杀", "敵HP1", "Enemy 1 HP"),
                L(2, "无限金钱", "所持金無限", "Infinite Gold"),
            ],
            [
                Str("金钱 +10000", "所持金 +10000", "Gold +10,000", "t2_gold_add=10000"),
                Str("金钱拉满", "所持金最大", "Max Gold", "t2_gold_max", highRisk: true),
                Str("回满 HP 与 SP", "HP・SP全回復", "Full Heal HP & SP", "t2_heal"),
                Str("敌方 HP 设为 1", "敵HPを1にする", "Enemy HP = 1", "t2_enemy_onehit"),
                Str("经验值 +5000", "EXP +5000", "EXP +5,000", "t2_exp_add=5000", highRisk: true),
                Str("角色属性强化", "ステータス強化", "Boost Stats", "t2_stats_boost", highRisk: true),
            ],
            SummaryFields: [F("hp", "HP", "HP", "HP"), F("sp", "SP", "SP", "SP"), F("gold", "金", "金", "Gold")]),

        new(
            "onlyyourecross",
            "Only you -リ・クルス- / Only You -Re Cross-",
            GameEngine.System35,
            [
                L(0, "全员满 HP", "全員HP最大", "Party Full HP"),
                L(1, "敌方 1 HP 秒杀", "敵HP1", "Enemy 1 HP"),
                L(2, "冻结大王倒计时", "魔王カウント停止", "Freeze Timer"),
                L(3, "满汉值", "漢度最大", "Max Otoko"),
            ],
            [
                Str("全员回满 HP", "全員HP全回復", "Full Heal Party", "oyr_heal"),
                Str("敌方 HP 设为 1", "敵HPを1にする", "Enemy HP = 1", "oyr_enemy_onehit"),
                Str("重置大王倒计时", "魔王カウント回復", "Max Timer", "oyr_timer_max"),
                Str("汉值拉满", "漢度最大", "Max Otoko", "oyr_otoko_max"),
                Str("全员属性强化", "全員ステータス強化", "Boost All Stats", "oyr_stats_boost", highRisk: true),
                Str("解锁全部技能", "全スキル解放", "Unlock All Skills", "oyr_skills_unlock", highRisk: true),
                Str("解锁全鉴赏", "全ギャラリー解放", "Unlock All Gallery", "oyr_unlock_gallery", highRisk: true),
            ],
            SummaryFields: [F("hp", "HP", "HP", "HP"), F("otoko", "汉", "漢", "Otk"), F("timer", "时", "時", "Tmr")]),

        new(
            "pastelchime",
            "ぱすてるチャイム / Pastel Chime",
            GameEngine.System35,
            [
                L(0, "全员满 HP/MP/CP", "全員HP・MP・CP最大", "Party Full HP/MP/CP"),
                L(1, "敌方 1 HP 秒杀", "敵全員HP1", "Enemy 1 HP"),
                L(2, "无限金钱", "所持金無限", "Infinite Gold"),
            ],
            [
                Str("金钱 +10000", "所持金 +10000", "Gold +10,000", "pc1_gold_add=10000"),
                Str("金钱拉满", "所持金最大", "Max Gold", "pc1_gold_max", highRisk: true),
                Str("学分 +100", "単位 +100", "Credits +100", "pc1_credits_add=100"),
                Str("全员回满 HP/MP/CP", "全員HP・MP・CP全回復", "Full Heal HP/MP/CP", "pc1_heal"),
                Str("敌方 HP 设为 1", "敵HPを1にする", "Enemy HP = 1", "pc1_enemy_onehit"),
                Str("经验值 +5000", "EXP +5000", "EXP +5,000", "pc1_exp_add=5000", highRisk: true),
                Str("全女主好感拉满", "全ヒロイン好感度最大", "Max Heroine Affection", "pc1_love_max", highRisk: true),
                Str("全员属性强化", "全員ステータス強化", "Boost All Stats", "pc1_stats_boost", highRisk: true),
            ],
            SummaryFields: [F("gold", "金", "金", "Gold"), F("credits", "学分", "単位", "Cr"), F("hp", "HP", "HP", "HP")]),

        new(
            "dalk",
            "DALK",
            GameEngine.System35,
            [
                L(0, "全员满 HP", "全員HP最大", "Party Full HP"),
                L(1, "敌方 1 HP 秒杀", "敵全員HP1", "Enemy 1 HP"),
                L(2, "无限金钱", "所持金無限", "Infinite Gold"),
            ],
            [
                Str("金钱 +10000", "所持金 +10000", "Gold +10,000", "dk_gold_add=10000"),
                Str("金钱拉满", "所持金最大", "Max Gold", "dk_gold_max", highRisk: true),
                Str("DIP 点数 +5000", "DIP +5000 増加", "DIP +5,000", "dk_dip_add=5000"),
                Str("全员回满 HP", "全員HP全回復", "Full Heal Party", "dk_heal"),
                Str("敌方 HP 设为 1", "敵HPを1にする", "Enemy HP = 1", "dk_enemy_onehit"),
                Str("回复药补满", "回復薬補充", "Max Potions", "dk_potions_max", highRisk: true),
                Str("经验值 +5000", "EXP +5000", "EXP +5,000", "dk_exp_add=5000", highRisk: true),
                Str("全员属性强化", "全員ステータス強化", "Boost All Stats", "dk_stats_boost", highRisk: true),
            ],
            SummaryFields: [F("gold", "金", "金", "Gold"), F("dip", "DIP", "DIP", "DIP"), F("hp", "HP", "HP", "HP")]),

        new(
            "oudouyuusha",
            "王道勇者 / Oudou Yuusha",
            GameEngine.System35,
            [
                L(0, "锁定满 HP 与 MP", "HP・MP最大ロック", "Lock Full HP & MP"),
                L(1, "敌方 1 HP 秒杀", "敵HP1", "Enemy 1 HP"),
                L(2, "无限金钱", "所持金無限", "Infinite Gold"),
            ],
            [
                Str("金钱 +10000", "所持金 +10000", "Gold +10,000", "oy_gold_add=10000"),
                Str("金钱拉满", "所持金最大", "Max Gold", "oy_gold_max", highRisk: true),
                Str("回满 HP 与 MP", "HP・MP全回復", "Full Heal HP & MP", "oy_heal"),
                Str("敌方 HP 设为 1", "敵HPを1にする", "Enemy HP = 1", "oy_enemy_onehit"),
                Str("经验值 +5000", "EXP +5000", "EXP +5,000", "oy_exp_add=5000", highRisk: true),
                Str("解锁全部技能", "全スキル解放", "Unlock All Skills", "oy_skills_unlock", highRisk: true),
                Str("消耗道具补满", "アイテム補充", "Max Items", "oy_items_max", highRisk: true),
                Str("全员属性强化", "全員ステータス強化", "Boost All Stats", "oy_stats_boost", highRisk: true),
            ],
            SummaryFields: [F("hp", "HP", "HP", "HP"), F("mp", "MP", "MP", "MP"), F("gold", "金", "金", "Gold")]),

        // =====================================================================
        // System 1-3 Extended Games (GenericModifierRegistry — 3 games)
        // =====================================================================
        new(
            "rance41",
            "ランス4.1 / Rance 4.1",
            GameEngine.System3,
            [
                L(0, "全员满体力/生命/气力", "全員体力・生命・気力最大", "Full HP, Life & Spirit"),
                L(1, "敌方 1 HP 秒杀", "敵HP1", "Enemy 1 HP"),
            ],
            [
                Str("全员回满体力/生命/气力", "全員全回復", "Full Heal Party", "r41_heal"),
                Str("敌方 HP 设为 1", "敵HPを1にする", "Enemy HP = 1", "r41_enemy_onehit"),
                Str("道具补满", "アイテム補充", "Max Items", "r41_items_max", highRisk: true),
                Str("经验值拉满", "経験値最大", "Max EXP", "r41_exp_max", highRisk: true),
                Str("全员属性强化", "全員ステータス強化", "Boost All Stats", "r41_stats_boost", highRisk: true),
            ],
            SummaryFields: [F("hp", "体", "体", "HP"), F("life", "命", "命", "Life"), F("spirit", "气", "気", "Sp")]),

        new(
            "rance42",
            "ランス4.2 / Rance 4.2",
            GameEngine.System3,
            [
                L(0, "全员满体力/生命/气力", "全員体力・生命・気力最大", "Full HP, Life & Spirit"),
                L(1, "敌方 1 HP 秒杀", "敵HP1", "Enemy 1 HP"),
            ],
            [
                Str("全员回满体力/生命/气力", "全員全回復", "Full Heal Party", "r42_heal"),
                Str("敌方 HP 设为 1", "敵HPを1にする", "Enemy HP = 1", "r42_enemy_onehit"),
                Str("道具补满", "アイテム補充", "Max Items", "r42_items_max", highRisk: true),
                Str("经验值拉满", "経験値最大", "Max EXP", "r42_exp_max", highRisk: true),
                Str("全员属性强化", "全員ステータス強化", "Boost All Stats", "r42_stats_boost", highRisk: true),
            ],
            SummaryFields: [F("hp", "体", "体", "HP"), F("life", "命", "命", "Life"), F("medals", "勋", "勲", "Med")]),

        new(
            "gakuenking",
            "学園KING / Gakuen King",
            GameEngine.System3,
            [
                L(0, "满兵力与必杀槽", "兵力・必殺ゲージ最大", "Full Troops & Special"),
                L(1, "敌方 1 兵力秒杀", "敵兵力1", "Enemy 1 Troop"),
                L(2, "无限资金", "資金無限", "Infinite Money"),
            ],
            [
                Str("资金 +10000", "資金 +10000", "Money +10,000", "gk_money_add=10000"),
                Str("资金拉满", "資金最大", "Max Money", "gk_money_max", highRisk: true),
                Str("补满兵力与必杀槽", "兵力・必殺全回復", "Fill Troops & Special", "gk_troops_fill"),
                Str("预备兵 +5000", "予備兵 +5000", "Reserve +5,000", "gk_reserve_add=5000"),
                Str("敌方兵力设为 1", "敵兵力を1にする", "Enemy Troops = 1", "gk_enemy_onehit"),
                Str("道具补满", "アイテム補充", "Max Items", "gk_items_max", highRisk: true),
                Str("全员属性强化", "全員ステータス強化", "Boost All Stats", "gk_stats_boost", highRisk: true),
            ],
            SummaryFields: [F("money", "金", "金", "Money"), F("troops", "兵", "兵", "Troops"), F("reserve", "备", "備", "Res")]),
    ];

    private static readonly Dictionary<string, ModifierGameDefinition> ById =
        AllDefinitions.ToDictionary(g => g.GameId, StringComparer.OrdinalIgnoreCase);

    public static IReadOnlyList<ModifierGameDefinition> All => AllDefinitions;

    public static ModifierGameDefinition? FindByGameId(string? gameId)
    {
        if (string.IsNullOrWhiteSpace(gameId))
            return null;
        string normalized = gameId.Trim();
        if (ById.TryGetValue(normalized, out var def))
            return def;
        if (string.Equals(normalized, "escalayerreboot", StringComparison.OrdinalIgnoreCase) &&
            ById.TryGetValue("escalayer_reboot", out var escReboot))
            return escReboot;
        return null;
    }
}
