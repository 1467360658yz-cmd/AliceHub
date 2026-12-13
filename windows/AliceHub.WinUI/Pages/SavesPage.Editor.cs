using System.Globalization;
using System.Text.Json;
using System.Text.RegularExpressions;
using AliceHub.Core;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;

namespace AliceHub.WinUI.Pages;

public sealed partial class SavesPage
{
    internal static IOfflineSaveEditorStore? EditorStore { get; set; }
    private readonly Dictionary<Button, EventHandler> _editButtons = [];
    private static readonly Regex LocalSlot = new(@"^LocalSave[0-9]+\.asd$", RegexOptions.IgnoreCase | RegexOptions.CultureInvariant);

    private static string Translate(string zh, string en, string ja) =>
        Strings.T(Strings.ResolveLanguage(App.Settings.Language), zh, en, ja);

    private void EditSaveButton_Loaded(object sender, RoutedEventArgs e)
    {
        if (sender is not Button button)
            return;
        button.Content = Translate("离线编辑", "Offline Edit", "オフライン編集");
        if (EditorStore is not { } store)
        {
            button.IsEnabled = false;
            ToolTipService.SetToolTip(button, Translate("离线存档事务服务不可用。", "Offline save transactions are not available.", "オフラインセーブの更新サービスが利用できません。"));
            return;
        }
        EventHandler update = (_, _) => button.DispatcherQueue.TryEnqueue(() =>
        {
            bool running = Game is { } game && store.IsRunning(game);
            UpdateButtons();
            ToolTipService.SetToolTip(button, running ? RunningMessage() : null);
        });
        if (_editButtons.TryAdd(button, update))
            store.RunningStateChanged += update;
        update(null, EventArgs.Empty);
    }

    private void EditSaveButton_Unloaded(object sender, RoutedEventArgs e)
    {
        if (sender is Button button && _editButtons.Remove(button, out var handler) && EditorStore is { } store)
            store.RunningStateChanged -= handler;
    }

    private static string RunningMessage() =>
        Translate("请先关闭正在运行的游戏。", "Close the running game before editing its saves.", "編集する前にゲームを終了してください。");

    private async void EditSaveButton_Click(object sender, RoutedEventArgs e) => await Run(async () =>
    {
        if (Game is not { } game)
            return;
        try
        {
            if (game.Engine != GameEngine.System4)
                throw new OfflineSaveFormatException();
            if (EditorStore is not { } store)
            {
                App.MainAppWindow?.ShowBanner(Translate("离线存档事务服务不可用。", "Offline save transactions are not available.", "オフラインセーブの更新サービスが利用できません。"), isError: true);
                return;
            }
            if (store.IsRunning(game))
            {
                App.MainAppWindow?.ShowBanner(RunningMessage(), isError: true);
                return;
            }
            await EditSelectedSaveAsync(game, store);
        }
        catch (OfflineSaveFormatException)
        {
            App.MainAppWindow?.ShowBanner(Translate("不支持此存档格式或版本，或文件已损坏。", "This save format or version is unsupported, or the file is damaged.", "未対応の形式・バージョン、または破損したセーブです。"), isError: true);
        }
        catch (GameInstanceBusyException ex) when (ex.IsRunning)
        {
            Show(RunningMessage(), true);
        }
    });

    private async Task EditSelectedSaveAsync(GameEntry game, IOfflineSaveEditorStore store)
    {
        var snapshot = await store.ReadSelectedTargetAsync(game, default);
        if (!snapshot.IsRance10)
        {
            Show(Translate("离线编辑仅支持兰斯 10。", "Offline editing is only supported for Rance 10.", "オフライン編集はランス10にのみ対応しています。"), true);
            return;
        }
        var options = new List<EditorOption>();
        var files = new Dictionary<string, byte[]>(snapshot.Files, StringComparer.OrdinalIgnoreCase);
        string? global = FindNamed(files, "GlobalSave.asd");
        string? collection = FindNamed(files, "Collection.asd");
        string? csd = FindNamed(files, "CommonSystemData.sav");
        if (global is not null || collection is not null || csd is not null)
        {
            string anchor = collection ?? csd ?? "";
            string fallback = anchor.Contains('/') ? anchor[..(anchor.LastIndexOf('/') + 1)] + "GlobalSave.asd" : "GlobalSave.asd";
            options.Add(new(Translate("全局存档 / CSD", "Global Save / CSD", "全体セーブ / CSD"),
                OfflineSaveFormat.Global, global ?? fallback, collection));
        }
        options.Add(new(Translate("安装全解锁存档", "Install Full Unlock Save", "全解放セーブを適用"), null, ""));
        if (Target is { } target && saves.ListBackups(target.Id).Count > 0)
            options.Add(new(Translate("恢复备份", "Restore Backup", "バックアップを復元"), null, "", Restore: true));
        foreach (string path in files.Keys.Order(StringComparer.OrdinalIgnoreCase))
        {
            if (Path.GetExtension(path).Equals(".rsm", StringComparison.OrdinalIgnoreCase))
                options.Add(new(path, OfflineSaveFormat.Resume, path));
            else if (LocalSlot.IsMatch(Path.GetFileName(path)))
                options.Add(new(path, OfflineSaveFormat.Slot, path));
        }
        if (options.Count == 0)
            throw new OfflineSaveFormatException();
        var list = new ComboBox { ItemsSource = options, DisplayMemberPath = nameof(EditorOption.Name), SelectedIndex = 0, HorizontalAlignment = HorizontalAlignment.Stretch };
        var select = EditorDialog($"{game.GetDisplayTitle(lang)} · {snapshot.TargetName}", list, Translate("继续", "Continue", "続行"));
        if (await ShowGuardedAsync(select, game, store) != ContentDialogResult.Primary || list.SelectedItem is not EditorOption option)
            return;
        if (option.Restore)
        {
            await ShowBackupHistoryAsync();
            return;
        }

        IReadOnlyDictionary<string, byte[]> replacements;
        if (option.Format is not { } format)
        {
            using var archive = typeof(SavesPage).Assembly.GetManifestResourceStream("AliceHub.WinUI.full_unlock_saves.zip")!;
            replacements = await OfflineSaveEditor.LoadUnlockAsync(archive, snapshot.HasSaveData, default);
        }
        else
        {
            var relevant = files.Where(pair => format == OfflineSaveFormat.Global
                ? pair.Key.Equals(global, StringComparison.OrdinalIgnoreCase) || pair.Key.Equals(collection, StringComparison.OrdinalIgnoreCase)
                    || pair.Key.Equals(csd, StringComparison.OrdinalIgnoreCase)
                : pair.Key.Equals(option.Path, StringComparison.OrdinalIgnoreCase))
                .ToDictionary(pair => pair.Key, pair => pair.Value, StringComparer.OrdinalIgnoreCase);
            var editor = new OfflineSaveEditor(PortablePaths.GetStagingDirectory(App.DataRoot), new System4OfflineSaveCodec());
            JsonElement summary;
            try
            {
                summary = await editor.InspectAsync(format, option.Path, option.Collection, relevant, snapshot.Encoding, default);
            }
            catch (OfflineSaveFormatException) when (format == OfflineSaveFormat.Slot)
            {
                format = OfflineSaveFormat.Resume;
                summary = await editor.InspectAsync(format, option.Path, null, relevant, snapshot.Encoding, default);
            }
            var edits = await ReadEditsAsync(option.Name, format, summary, game, store);
            if (edits is not { } changes)
                return;
            replacements = await editor.EditAsync(format, option.Path, option.Collection, relevant, snapshot.Encoding, changes, default);
        }
        if (replacements.Count == 0)
        {
            App.MainAppWindow?.ShowBanner(Translate("没有需要写入的改动。", "No save changes to write.", "書き込む変更はありません。"));
            return;
        }
        if (store.IsRunning(game))
        {
            Show(RunningMessage(), true);
            return;
        }
        using var plan = await store.PlanAsync(snapshot, replacements, default);
        bool overwrite = plan.Conflicts.Count > 0;
        string message = Translate("写入前会备份原存档。", "Original saves will be backed up before writing.", "書き込む前に元のセーブをバックアップします。");
        if (overwrite)
            message += "\n\n" + Translate("将覆盖：", "Will overwrite:", "上書き対象:") + "\n" + string.Join("\n", plan.Conflicts);
        var confirm = EditorDialog(option.Name, new TextBlock { Text = message, TextWrapping = TextWrapping.Wrap },
            overwrite ? Translate("备份并覆盖", "Back Up and Overwrite", "バックアップして上書き") : Translate("写入", "Write", "書き込む"));
        if (await ShowGuardedAsync(confirm, game, store) != ContentDialogResult.Primary)
            return;
        await plan.ApplyWithBackupAsync(overwrite, default);
        ReloadFiles();
        App.MainAppWindow?.ShowBanner(Translate("已保存离线修改。", "Offline save changes applied.", "オフライン編集を適用しました。"));
    }

    private async Task<JsonElement?> ReadEditsAsync(string title, OfflineSaveFormat format, JsonElement summary,
        GameEntry game, IOfflineSaveEditorStore store)
    {
        var fields = new StackPanel { Spacing = 8 };
        var input = new Dictionary<string, TextBox>();
        string? presetJson = null;
        if (format == OfflineSaveFormat.Resume)
        {
            int version = summary.GetProperty("version").GetInt32();
            if (version < 7 || !summary.TryGetProperty("comments", out var comments) || comments.GetArrayLength() == 0)
                throw new OfflineSaveFormatException();
            for (int i = 0; i < comments.GetArrayLength(); i++)
            {
                var box = new TextBox { Header = $"{Translate("备注", "Comment", "コメント")} {i + 1}", Text = comments[i].GetString() ?? "" };
                input.Add(i.ToString(CultureInfo.InvariantCulture), box);
                fields.Children.Add(box);
            }
        }
        else
        {
            var specs = format == OfflineSaveFormat.Global ? GlobalFields(summary) : SlotFields();
            var presets = format == OfflineSaveFormat.Global
                ? new[] { new EditorPreset(Translate("满 CP / 勋章 / 实绩", "Max CP / Medals / Achievements", "CP・メダル・実績最大"), MaxGlobal) }
                : SlotPresets();
            foreach (var preset in presets)
            {
                var button = new Button { Content = preset.Label };
                button.Click += (_, _) =>
                {
                    presetJson = preset.Json;
                    using var doc = JsonDocument.Parse(preset.Json);
                    foreach (var property in doc.RootElement.EnumerateObject())
                        if (input.TryGetValue(property.Name, out var box))
                            box.Text = property.Value.GetRawText();
                };
                fields.Children.Add(button);
            }
            foreach (var spec in specs)
            {
                var box = new TextBox { Header = spec.Label, Text = summary.TryGetProperty(spec.Key, out var value) ? value.GetRawText() : "" };
                input.Add(spec.Key, box);
                fields.Children.Add(box);
            }
        }
        var error = new TextBlock { TextWrapping = TextWrapping.Wrap };
        var body = new StackPanel { Spacing = 8 };
        body.Children.Add(new ScrollViewer { MaxHeight = 420, Content = fields });
        body.Children.Add(error);
        var dialog = EditorDialog(title, body, Translate("检查改动", "Review Changes", "変更を確認"));
        JsonElement? changes = null;
        dialog.PrimaryButtonClick += (_, args) =>
        {
            if (format == OfflineSaveFormat.Resume)
            {
                var comments = summary.GetProperty("comments");
                var changed = input.Values.Select((box, i) => box.Text == comments[i].GetString() ? null : box.Text).ToArray();
                if (changed.Any(x => x is not null))
                    changes = JsonSerializer.SerializeToElement(new { comments = changed });
                return;
            }
            var values = new Dictionary<string, object>();
            if (presetJson is not null)
            {
                using var preset = JsonDocument.Parse(presetJson);
                foreach (var entry in preset.RootElement.EnumerateObject())
                    if (input.ContainsKey(entry.Name) || format == OfflineSaveFormat.Slot)
                        values[entry.Name] = entry.Value.Clone();
            }
            foreach ((string key, TextBox box) in input)
            {
                string raw = box.Text.Trim();
                if (raw.Length == 0 || (summary.TryGetProperty(key, out var before) && raw == before.GetRawText()))
                {
                    values.Remove(key);
                    continue;
                }
                if (key == "leaderAtkRatio" && double.TryParse(raw, CultureInfo.InvariantCulture, out double number) && double.IsFinite(number))
                    values[key] = number;
                else if (int.TryParse(raw, NumberStyles.Integer, CultureInfo.InvariantCulture, out int integer)
                    && (!Flags.Contains(key) || integer is 0 or 1))
                    values[key] = integer;
                else
                {
                    error.Text = Translate("请输入有效数值：", "Enter a valid number: ", "有効な数値を入力してください: ") + box.Header;
                    args.Cancel = true;
                    return;
                }
            }
            if (values.Count != 0)
                changes = JsonSerializer.SerializeToElement(values);
        };
        return await ShowGuardedAsync(dialog, game, store) == ContentDialogResult.Primary ? changes : null;
    }

    private ContentDialog EditorDialog(string title, object content, string primary) => new()
    {
        XamlRoot = XamlRoot, Title = title, Content = content, PrimaryButtonText = primary,
        CloseButtonText = Translate("取消", "Cancel", "キャンセル"), DefaultButton = ContentDialogButton.Close,
    };

    private async Task<ContentDialogResult> ShowGuardedAsync(ContentDialog dialog, GameEntry game, IOfflineSaveEditorStore store)
    {
        void Update() => dialog.IsPrimaryButtonEnabled = !store.IsRunning(game);
        EventHandler change = (_, _) => DispatcherQueue.TryEnqueue(Update);
        store.RunningStateChanged += change;
        try
        {
            Update();
            return await dialog.ShowAsync();
        }
        finally { store.RunningStateChanged -= change; }
    }

    private static string? FindNamed(Dictionary<string, byte[]> files, string name) =>
        files.Keys.FirstOrDefault(key => key.Equals(name, StringComparison.OrdinalIgnoreCase)) ??
        files.Keys.FirstOrDefault(key => key.Equals($"SaveData/{name}", StringComparison.OrdinalIgnoreCase));

    private sealed record EditorOption(string Name, OfflineSaveFormat? Format, string Path, string? Collection = null, bool Restore = false);
    private sealed record EditorPreset(string Label, string Json);
    private sealed record EditorField(string Key, string Label);
    private static EditorField Field(string key, string zh, string en, string ja) => new(key, Translate(zh, en, ja));
    private static readonly HashSet<string> Flags = ["CollectionClearB", "OpenMonsterpedia", "TrophyComplete", "CardComplete", "partyIsFixStatus", "isUsedHannyZippo"];

    private static IEnumerable<EditorField> GlobalFields(JsonElement summary)
    {
        bool Has(string key) => summary.TryGetProperty(key, out var value) && value.ValueKind == JsonValueKind.True;
        if (Has("hasGlobal"))
        {
            yield return Field("gamePlayCount", "周回次数", "Playthroughs", "周回数");
            yield return Field("itemStarRank", "装备星级上限", "Item Star Rank", "装備★ランク");
            yield return Field("setAllCharRank", "所有角色阶级", "All Character Ranks", "全キャラランク");
            yield return Field("setTakeOverCardCount", "继承卡数量", "Takeover Cards", "引継カード枚数");
        }
        if (Has("hasCollection"))
        {
            yield return Field("leaderAtkRatio", "首领攻击倍率", "Leader ATK Ratio", "リーダー攻撃倍率");
            yield return Field("trophyExpBonus", "实绩经验加成%", "Trophy EXP Bonus %", "実績経験値ボーナス%");
            yield return Field("trophyStatusMaxPer", "属性上限加成%", "Trophy Stat Cap %", "実績ステータス上限%");
        }
        yield return Field("totalClearPoint", "总 CP", "Total CP", "総CP");
        yield return Field("clearBPointMax", "二部 CP 上限", "Part 2 CP Cap", "第2部CP上限");
        yield return Field("TotalClearCount", "总通关次数", "Total Clears", "総クリア回数");
        yield return Field("Clear_A_Count", "A 路线通关次数", "Route A Clears", "Aルートクリア回数");
        yield return Field("Clear_B_Count", "B 路线通关次数", "Route B Clears", "Bルートクリア回数");
        yield return Field("Clear_C_Count", "C 路线通关次数", "Route C Clears", "Cルートクリア回数");
        yield return Field("AutoBattleMedal", "自动战斗勋章", "Auto Battle Medals", "自動戦闘メダル");
        yield return Field("AchievementPoint", "实绩点数", "Achievement Points", "実績ポイント");
        yield return Field("BestScore", "最高得分", "Best Score", "最高スコア");
        yield return Field("LeaderSmallestTurn", "魔王最少回合", "Demon Lord Min Turns", "魔王最小ターン");
        yield return Field("RealSmallestTurn", "第二部最少回合", "Part 2 Min Turns", "第2部最小ターン");
        yield return Field("CollectionClearB", "第二部通关 0/1", "Part 2 Cleared 0/1", "第2部クリア 0/1");
        yield return Field("OpenMonsterpedia", "解锁魔物图鉴 0/1", "Monsterpedia Unlocked 0/1", "魔物図鑑解放 0/1");
        yield return Field("TrophyComplete", "全实绩达成 0/1", "All Trophies 0/1", "全実績達成 0/1");
        yield return Field("CardComplete", "全卡牌收集 0/1", "All Cards 0/1", "全カード収集 0/1");
    }

    private static EditorField[] SlotFields() =>
    [
        Field("turn", "回合", "Turn", "ターン"), Field("chapter", "章节", "Chapter", "章"),
        Field("difficulty", "难度", "Difficulty", "難易度"), Field("foodTicket", "食券", "Food Tickets", "食券"),
        Field("honor", "勋章", "Medals", "勲章"), Field("friendPoint", "友情点数", "Friend Points", "友好ポイント"),
        Field("totalExp", "累计经验", "Total EXP", "累計経験値"), Field("partyRank", "部队等级", "Party Rank", "部隊ランク"),
        Field("itemStar", "装备星级加成", "Item Star Bonus", "装備★加算"), Field("treasureNotGetCount", "稀有保底", "Rare Treasure Pity", "レア宝箱カウント"),
        Field("hannyZippo", "悔棋打火机", "Zippo Count", "ジッポ回数"),
        Field("partyHp", "部队生命", "Party HP", "部隊HP"), Field("partyMaxHp", "部队最大生命", "Max Party HP", "部隊最大HP"),
        Field("partyAvailCount", "出击人数", "Deployment Slots", "出撃枠数"), Field("partyIsFixStatus", "锁定属性 0/1", "Lock Stats 0/1", "ステータス固定 0/1"),
        Field("partyAtk", "部队攻击", "Party ATK", "部隊攻撃力"), Field("atkPerPhys", "物理攻击%", "Physical ATK %", "物理攻撃%"),
        Field("atkPerMag", "魔法攻击%", "Magic ATK %", "魔法攻撃%"), Field("defPerPhys", "物理防御%", "Physical DEF %", "物理防御%"),
        Field("defPerMag", "魔法防御%", "Magic DEF %", "魔法防御%"), Field("perCrit", "暴击%", "Critical %", "クリティカル%"),
        Field("perMulti", "连击%", "Multi-Hit %", "連撃%"), Field("perExpUp", "经验加成%", "EXP Bonus %", "経験値加算%"),
        Field("perFindTreasure", "宝箱掉落%", "Treasure Drop %", "宝箱発見率%"),
        Field("humanCount", "人类存活", "Human Survivors", "人類生存人口"), Field("humanDead", "人类死亡", "Human Casualties", "人類死亡人口"),
        Field("curseTurn", "诅咒回合", "Curse Turns", "大呪いターン"), Field("rareLuck", "稀有运", "Rare Luck", "レア運"),
        Field("seaPlayerArmy", "兰斯船团兵力", "Sea Fleet Army", "ランス船団兵力"),
        Field("leazasPArmy", "利萨斯我军", "Leazas Allies", "リーザス味方兵力"), Field("helmanPArmy", "赫尔曼我军", "Helman Allies", "ヘルマン味方兵力"),
        Field("zethPArmy", "赛斯我军", "Zeth Allies", "ゼス味方兵力"), Field("freeCitiesPArmy", "自由都市我军", "Free Cities Allies", "自由都市味方兵力"),
        Field("leazasEArmy", "利萨斯魔军", "Leazas Enemies", "リーザス魔軍兵力"), Field("helmanEArmy", "赫尔曼魔军", "Helman Enemies", "ヘルマン魔軍兵力"),
        Field("zethEArmy", "赛斯魔军", "Zeth Enemies", "ゼス魔軍兵力"), Field("freeCitiesEArmy", "自由都市魔军", "Free Cities Enemies", "自由都市魔軍兵力"),
        Field("setCardCount", "全卡牌叠卡数", "Set All Card Counts", "全カード枚数指定"), Field("addCardCount", "增加叠卡数", "Add to Card Counts", "カード枚数加算"),
        Field("cardAtkBonus", "全卡牌攻击加成", "All Cards ATK Bonus", "全カード攻撃加算"), Field("cardHpBonus", "全卡牌生命加成", "All Cards HP Bonus", "全カードHP加算"),
        Field("setCharStar", "全角色星级", "All Character Stars", "全キャラ★"), Field("setCharExp", "全角色经验", "All Character EXP", "全キャラ経験値"),
    ];

    private const string MaxGlobal = """{"totalClearPoint":999,"clearBPointMax":999,"TotalClearCount":99,"Clear_A_Count":99,"Clear_B_Count":99,"Clear_C_Count":99,"AutoBattleMedal":999,"AchievementPoint":999,"BestScore":999999,"LeaderSmallestTurn":1,"RealSmallestTurn":1,"CollectionClearB":1,"OpenMonsterpedia":1,"TrophyComplete":1,"CardComplete":1,"gamePlayCount":50,"itemStarRank":20,"setAllCharRank":10,"setTakeOverCardCount":99,"leaderAtkRatio":10.0,"trophyExpBonus":9999,"trophyStatusMaxPer":999}""";
    private static EditorPreset[] SlotPresets() =>
    [
        new(Translate("满资源与属性", "Max Resources & Stats", "リソース・部隊ステータス最大"),
            """{"difficulty":0,"foodTicket":999,"honor":999,"friendPoint":999,"totalExp":99999999,"partyRank":999,"treasureNotGetCount":99,"itemStar":99,"isUsedHannyZippo":0,"hannyZippo":99,"partyBonusMaxPoint":99,"partyHp":999999,"partyMaxHp":999999,"partyAvailCount":9,"partyIsFixStatus":1,"partyAtk":99999,"allStatusPer":999}"""),
        new(Translate("宝箱 100% 掉落", "100% Treasure Drop", "宝箱100%ドロップ"),
            """{"perFindTreasure":999,"rareLuck":999,"treasureNotGetCount":99}"""),
        new(Translate("全卡 99 叠与 5 星", "All Cards ×99 & 5★", "全カード99枚＋全キャラ★5"),
            """{"setCardCount":99,"cardAtkBonus":999,"cardHpBonus":999,"setCharStar":5,"setCharExp":999999}"""),
        new(Translate("满兵力与零伤亡", "Max Armies & Zero Casualties", "四国兵力最大＋人類被害ゼロ"),
            """{"humanCount":350000,"humanDead":0,"humanAlivePer":100,"humanDeadPer":0,"curseTurn":0,"rareLuck":999,"seaPlayerArmy":99999,"seaEnemyArmy":0,"leazasState":0,"helmanState":0,"zethState":0,"freeCitiesState":0,"leazasPArmy":99999,"helmanPArmy":99999,"zethPArmy":99999,"freeCitiesPArmy":99999,"leazasEArmy":100,"helmanEArmy":100,"zethEArmy":100,"freeCitiesEArmy":100,"subRemnant":99999,"subDwarf":99999,"subGeneral":99999,"subHanny":99999}"""),
    ];
}
