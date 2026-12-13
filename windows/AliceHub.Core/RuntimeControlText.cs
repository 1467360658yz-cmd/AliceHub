using System.Text.Json;

namespace AliceHub.Core;

public static class RuntimeControlText
{
    public static string FormatLiveStateSummary(RuntimeLiveSnapshot snapshot, string lang)
    {
        string T(string zh, string en, string ja) => Strings.T(lang, zh, en, ja);
        string toggle = snapshot.CtrlSkipEnabled ? T("开启", "ON", "オン") : T("关闭", "OFF", "オフ");
        var parts = new List<string>
        {
            T("引擎已连接", "Engine connected", "エンジンに接続済み"),
            T($"速度 {snapshot.SpeedPercent}%", $"Speed {snapshot.SpeedPercent}%", $"速度 {snapshot.SpeedPercent}%"),
            T($"Ctrl 快进：{toggle}", $"Ctrl Skip: {toggle}", $"Ctrl 早送り：{toggle}"),
        };

        if (!string.IsNullOrWhiteSpace(snapshot.RawStateJson))
        {
            try
            {
                using var doc = JsonDocument.Parse(snapshot.RawStateJson);
                if (doc.RootElement.ValueKind == JsonValueKind.Object)
                {
                    foreach (var prop in doc.RootElement.EnumerateObject())
                    {
                        if (parts.Count == 6)
                            break;
                        string? label = prop.Name switch
                        {
                            "ready" => T("就绪", "Ready", "準備完了"),
                            "inGame" => T("游戏中", "In game", "ゲーム中"),
                            "inBattle" => T("战斗中", "In battle", "戦闘中"),
                            "turn" => T("回合", "Turn", "ターン"),
                            "chapter" => T("章节", "Chapter", "章"),
                            "difficulty" => T("难度", "Difficulty", "難易度"),
                            "battleCount" => T("战斗次数", "Battles", "戦闘回数"),
                            "gold" => T("所持金", "Gold", "所持金"),
                            "lv" => T("等级", "Level", "レベル"),
                            "hp" => "HP",
                            "hpMax" => T("最大 HP", "Max HP", "最大 HP"),
                            "enemyHp" => T("敌方 HP", "Enemy HP", "敵の HP"),
                            "mp" => "MP",
                            _ => null,
                        };
                        string? value = prop.Value.ValueKind switch
                        {
                            JsonValueKind.True => T("是", "Yes", "はい"),
                            JsonValueKind.False => T("否", "No", "いいえ"),
                            JsonValueKind.Number => prop.Value.GetRawText(),
                            _ => null,
                        };
                        if (label is not null && value is not null)
                            parts.Add($"{label}: {value}");
                    }
                }
            }
            catch (JsonException)
            {
                return string.Join(" · ", parts);
            }
        }
        return string.Join(" · ", parts);
    }
}
