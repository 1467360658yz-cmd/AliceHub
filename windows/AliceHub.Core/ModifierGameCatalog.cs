namespace AliceHub.Core;

public sealed record ModifierLockItem(int Bit, string TitleZh, string TitleEn, string TitleJa)
{
    public string GetTitle(string lang) => Strings.T(lang, TitleZh, TitleEn, TitleJa);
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
}

public sealed record ModifierGameDefinition(
    string GameId,
    string DisplayName,
    GameEngine Engine,
    IReadOnlyList<ModifierLockItem> Locks,
    IReadOnlyList<ModifierActionItem> QuickActions,
    bool SupportsCheatCodes = false);

/// <summary>
/// Live-lock and quick-action catalog matching xsystem4/src/modifier.c and
/// xsystem35/src/escalayer_modifier.c.
/// </summary>
public static class ModifierGameCatalog
{
    private static readonly IReadOnlyList<ModifierLockItem> EvenicleLocks =
    [
        new(1 << 0, "禁止随机遇敌 · 安全步数锁定满值", "No random encounters (safe steps locked)", "ランダムエンカウントなし（安全歩数を固定）"),
        new(1 << 1, "我方全员满 HP 锁定", "Lock party full HP", "味方全員の HP を最大に固定"),
        new(1 << 2, "无限技能点 · SkillP 至少 99", "Infinite SkillP (>= 99)", "スキルポイントを 99 以上に維持"),
        new(1 << 3, "无限 BP · 战斗 BP 满 5 格", "Infinite battle BP (5 bars)", "戦闘 BP を最大（5 ゲージ）に固定"),
        new(1 << 4, "战斗敌方全员 1 血秒杀", "Enemies 1 HP in battle", "戦闘中の敵全員の HP を 1 に固定"),
        new(1 << 5, "无限所持金 · 保底 9999999", "Infinite gold (>= 9,999,999)", "所持金を 9,999,999 以上に維持"),
    ];

    private static readonly IReadOnlyList<ModifierActionItem> EvenicleActions =
    [
        new("所持金增加 10 万", "Add 100,000 Gold", "所持金を 10 万増やす", "所持金已增加 10 万", "Added 100,000 Gold", "所持金が 10 万増えました",
            new Dictionary<string, object?> { ["evCheatAddMoney"] = 100_000 }),
        new("出战角色全员满 HP 与满 5 BP", "Full heal party HP & BP", "味方全員の HP と BP を全回復", "出战角色已回满 HP 与 BP", "Party HP & BP restored", "味方全員の HP と BP が全回復しました",
            new Dictionary<string, object?> { ["evCheatPartyFullHeal"] = true }),
        new("清空当前遇敌危险度至安全状态", "Clear encounter danger", "エンカウント危険度をリセット", "遇敌危险度已重置", "Encounter danger cleared", "エンカウント危険度をリセットしました",
            new Dictionary<string, object?> { ["evCheatClearEncounter"] = true }),
    ];

    private static readonly IReadOnlyList<ModifierLockItem> System35EscalayerLocks =
    [
        new(1 << 0, "战斗锁定我方满 HP", "Lock full HP in battle", "戦闘中の味方の HP を最大に固定"),
        new(1 << 1, "锁定满性欲值", "Lock max libido", "欲情値を最大に固定"),
        new(1 << 2, "敌方 1 血秒杀", "One-hit KO enemies", "敵を一撃で倒せるようにする"),
        new(1 << 3, "锁定满爱意值", "Lock max love", "愛情値を最大に固定"),
    ];

    private static readonly IReadOnlyList<ModifierGameDefinition> AllDefinitions =
    [
        new(
            "rance10",
            "Rance X",
            GameEngine.System4,
            [
                new(1 << 0, "锁定我方满生命", "Lock party full HP", "味方全員の HP を最大に固定"),
                new(1 << 1, "锁定无限 AP", "Lock infinite AP", "AP を無限にする"),
                new(1 << 2, "锁定 999 连击加成", "Lock 999 combo bonus", "コンボボーナスを 999 に固定"),
                new(1 << 3, "锁定战斗回合为 1", "Lock battle turn to 1", "戦闘ターンを 1 に固定"),
                new(1 << 4, "敌方 1 血秒杀", "Enemies 1 HP", "敵の HP を 1 に固定"),
                new(1 << 5, "敌方 0 攻击 0 防御", "Enemies 0 ATK / 0 DEF", "敵の攻撃力と防御力を 0 に固定"),
                new(1 << 6, "全员蓄力必暴连击", "Party charge + crit + combo", "味方全員にチャージ・クリティカル・コンボ"),
                new(1 << 7, "技能无限使用次数", "Infinite skill uses", "スキル使用回数を無限にする"),
                new(1 << 8, "无限悔棋打火机", "Infinite undo lighters", "やり直し用ライターを無限にする"),
                new(1 << 9, "资源不低于 999", "Resources >= 999", "資源を 999 以上に維持"),
                new(1 << 10, "宝箱 100% 掉落", "100% treasure drop", "宝箱ドロップ率を 100% に固定"),
            ],
            [
                new("战斗中我方血量全满", "Full heal in battle", "戦闘中の味方の HP を全回復", "已执行我方满血", "Applied full heal", "味方の HP が全回復しました",
                    new Dictionary<string, object?> { ["cheatCode"] = "血量全满" }),
                new("击杀当前敌人", "Defeat current enemy", "現在の敵を倒す", "已执行击杀指令", "Applied defeat enemy", "敵を倒すコマンドを適用しました",
                    new Dictionary<string, object?> { ["cheatCode"] = "whosyourdaddy" }),
                new("部队点数 +10", "Party points +10", "部隊ポイントを 10 増やす", "部队点数已增加 10", "Added 10 party points", "部隊ポイントが 10 増えました",
                    new Dictionary<string, object?> { ["cheatCode"] = "部队点数up10" }),
            ],
            SupportsCheatCodes: true),

        new(
            "dohnadohna",
            "ドーナドーナ",
            GameEngine.System4,
            [
                new(1 << 0, "战斗锁定我方全员满 HP", "Lock party full HP", "味方全員の HP を最大に固定"),
                new(1 << 1, "战斗锁定我方全员满 MP", "Lock party full MP", "味方全員の MP を最大に固定"),
                new(1 << 2, "战斗锁定我方全员满怒气 VP", "Lock party full VP", "味方全員の VP を最大に固定"),
                new(1 << 3, "战斗敌方全员 1 血秒杀", "Enemies 1 HP in battle", "戦闘中の敵全員の HP を 1 に固定"),
                new(1 << 4, "无限资金 · 保底 99999999", "Infinite money (>= 99,999,999)", "資金を 99,999,999 以上に維持"),
                new(1 << 5, "无限调教点 · TP 不减", "Infinite TP", "TP を無限にする"),
                new(1 << 6, "人材满精神满避孕药不崩溃", "Workers full mental / safe", "人材のメンタルと避妊薬を最大に固定"),
                new(1 << 7, "春销营业配对倒计时锁定不减", "Freeze shop timer", "営業の残り時間を固定"),
            ],
            [
                new("资金增加 100 万", "Add 1,000,000 Money", "資金を 100 万増やす", "已增加 100 万资金", "Added 1,000,000 Money", "資金が 100 万増えました",
                    new Dictionary<string, object?> { ["ddCheatAddMoney"] = 1_000_000 }),
                new("在籍战斗成员全员状态回满", "Full heal party HP/MP/VP", "味方全員の HP・MP・VP を全回復", "战斗成员状态已回满", "Party healed", "味方全員の状態が全回復しました",
                    new Dictionary<string, object?> { ["ddCheatPartyFullHeal"] = true }),
                new("全体春销人材状态回满并治愈异常", "Heal all workers", "人材全員の状態を回復", "全体人材已恢复", "All workers healed", "人材全員の状態が回復しました",
                    new Dictionary<string, object?> { ["ddCheatWorkersHeal"] = true }),
            ]),

        new("evenicle", "イブニクル", GameEngine.System4, EvenicleLocks, EvenicleActions),
        new("eveniclerance", "イブニクル ランス", GameEngine.System4, EvenicleLocks, EvenicleActions),
        new("eveniclegaiden", "イブニクル 外伝", GameEngine.System4, EvenicleLocks, EvenicleActions),

        new(
            "sengokurance",
            "戦国ランス",
            GameEngine.System4,
            [
                new(1 << 0, "锁定无限行动次数", "Lock infinite actions", "行動回数を無限にする"),
                new(1 << 1, "锁定无限军资金", "Lock infinite gold", "所持金を無限にする"),
                new(1 << 2, "锁定我方战斗满兵力", "Lock full troops in battle", "戦闘中の味方兵数を最大に固定"),
                new(1 << 3, "敌方战斗 1 兵秒杀", "Enemy 1 troop in battle", "戦闘中の敵兵数を 1 に固定"),
                new(1 << 4, "锁定武将满行动", "Lock commander actions", "武将の行動回数を最大に固定"),
            ],
            []),

        new(
            "rance01",
            "Rance 01",
            GameEngine.System4,
            [
                new(1 << 0, "锁定我方满 HP", "Lock full HP", "味方の HP を最大に固定"),
                new(1 << 1, "敌方 1 血秒杀", "Enemies 1 HP", "敵の HP を 1 に固定"),
                new(1 << 2, "锁定无限所持金", "Lock infinite gold", "所持金を無限にする"),
            ],
            []),

        new(
            "rance02",
            "Rance 02",
            GameEngine.System4,
            [
                new(1 << 0, "锁定我方满 HP", "Lock full HP", "味方の HP を最大に固定"),
                new(1 << 1, "敌方 1 血秒杀", "Enemies 1 HP", "敵の HP を 1 に固定"),
                new(1 << 2, "锁定无限所持金", "Lock infinite gold", "所持金を無限にする"),
            ],
            []),

        new(
            "rance03",
            "Rance 03",
            GameEngine.System4,
            [
                new(1 << 0, "锁定我方满 HP", "Lock full HP", "味方の HP を最大に固定"),
                new(1 << 1, "锁定技能无限次数", "Lock infinite skills", "スキル使用回数を無限にする"),
                new(1 << 2, "敌方 1 血秒杀", "Enemies 1 HP", "敵の HP を 1 に固定"),
                new(1 << 3, "锁定无限所持金", "Lock infinite gold", "所持金を無限にする"),
            ],
            []),

        new(
            "rance08",
            "Rance Quest Magnum",
            GameEngine.System4,
            [
                new(1 << 0, "锁定我方满 HP", "Lock full HP", "味方の HP を最大に固定"),
                new(1 << 1, "锁定技能无限次数", "Lock infinite skills", "スキル使用回数を無限にする"),
                new(1 << 2, "敌方 1 血秒杀", "Enemies 1 HP", "敵の HP を 1 に固定"),
                new(1 << 3, "锁定无限所持金", "Lock infinite gold", "所持金を無限にする"),
            ],
            []),

        new(
            "rance09",
            "Rance 09",
            GameEngine.System4,
            [
                new(1 << 0, "锁定我方满 HP", "Lock full HP", "味方の HP を最大に固定"),
                new(1 << 1, "锁定技能无限次数", "Lock infinite skills", "スキル使用回数を無限にする"),
                new(1 << 2, "敌方 1 血秒杀", "Enemies 1 HP", "敵の HP を 1 に固定"),
                new(1 << 3, "锁定无限所持金", "Lock infinite gold", "所持金を無限にする"),
            ],
            []),

        new("escalayer", "超昂天使 エスカレイヤー", GameEngine.System35, System35EscalayerLocks, []),
        new("escalayer_reboot", "超昂天使 エスカレイヤー Reboot", GameEngine.System35, System35EscalayerLocks, []),
    ];

    public static IReadOnlyList<ModifierGameDefinition> All => AllDefinitions;

    public static ModifierGameDefinition? FindByGameId(string? gameId)
    {
        if (string.IsNullOrWhiteSpace(gameId))
            return null;
        return AllDefinitions.FirstOrDefault(
            g => string.Equals(g.GameId, gameId, StringComparison.OrdinalIgnoreCase));
    }
}
