using System.Net;
using System.Net.Sockets;
using System.Text;
using System.Text.Json;
using System.Xml.Linq;
using AliceHub.Core;

internal static class WebDavSyncChecks
{
    public static async Task RunAsync(string root, Action<bool, string> check)
    {
        CheckFinalStatus(check);
        CheckFailureMessages(check);
        using var server = new TestDav();
        using var deadline = new CancellationTokenSource(TimeSpan.FromSeconds(45));
        var ct = deadline.Token;
        var sync = new WebDavSaveSync(root);
        var endpoint = new WebDavEndpoint(server.Url, "", "", WebDavEndpoint.DefaultRemotePath);
        var target = new Target();
        const string path = "/AliceHub/Saves/Example/スロット.asd";
        const string slot = "スロット.asd";

        await sync.TestConnectionAsync(endpoint, ct);
        target.Files[slot] = [1];
        var result = await sync.SyncAsync(endpoint, target, ct: ct);
        check(result.Uploaded == 1 && server.Get(path).SequenceEqual(new byte[] { 1 }),
            "WebDAV uploads to the Android-compatible collection and escapes Unicode filenames");

        server.Set(path, [2, 3]);
        server.TruncateDownload = true;
        bool interrupted = false;
        try { await sync.SyncAsync(endpoint, target, ct: ct); }
        catch (IOException) { interrupted = true; }
        check(interrupted && target.Files[slot].SequenceEqual(new byte[] { 1 }) && target.Backups.Count == 0,
            "WebDAV never imports or backs up a truncated download");
        server.TruncateDownload = false;
        result = await new WebDavSaveSync(root).SyncAsync(endpoint, target, ct: ct);
        check(result.Downloaded == 1 && target.Files[slot].SequenceEqual(new byte[] { 2, 3 }) &&
              target.Backups.Single().SequenceEqual(new byte[] { 1 }),
            "WebDAV restart resumes a remote-only change and preserves a backup of the overwritten save");

        target.Files[slot] = [4];
        server.Set(path, [5]);
        result = await sync.SyncAsync(endpoint, target, uploadOnly: true, ct: ct);
        check(result.Conflicts == 1 && target.Files.Count == 1 && server.Get(path).SequenceEqual(new byte[] { 5 }),
            "WebDAV automatic upload neither overwrites nor imports a diverged remote save");
        result = await sync.SyncAsync(endpoint, target, ct: ct);
        await new WebDavSaveSync(root).SyncAsync(endpoint, target, ct: ct);
        check(result.Conflicts == 1 && target.Files[slot].SequenceEqual(new byte[] { 4 }) &&
              target.Files.Single(f => f.Key.Contains(".conflict-")).Value.SequenceEqual(new byte[] { 5 }),
            "WebDAV two-way conflict creates one copy across retries and preserves both originals");

        target.Files[slot] = [5];
        await sync.SyncAsync(endpoint, target, ct: ct);
        target.Files[slot] = [6, 8];
        server.FailedStage = true;
        bool failedUpload = false;
        try { await sync.SyncAsync(endpoint, target, ct: ct); }
        catch (HttpRequestException) { failedUpload = true; }
        check(failedUpload && server.Get(path).SequenceEqual(new byte[] { 5 }),
            "WebDAV failed staging upload does not publish partial data at the destination");
        server.FailedStage = false;
        result = await new WebDavSaveSync(root).SyncAsync(endpoint, target, ct: ct);
        check(result.Uploaded == 1 && server.Get(path).SequenceEqual(new byte[] { 6, 8 }),
            "WebDAV retries a failed staging upload without publishing partial data");
        target.Files[slot] = [9];
        server.ChangeBeforeMove = [7];
        result = await sync.SyncAsync(endpoint, target, ct: ct);
        check(result.Conflicts == 1 && server.Get(path).SequenceEqual(new byte[] { 7 }),
            "WebDAV MOVE does not replace a destination changed after the download");

        target.Running = true;
        bool blocked = false;
        try { await sync.SyncAsync(endpoint, target, ct: ct); }
        catch (InvalidOperationException) { blocked = true; }
        check(blocked, "WebDAV does not sync a running instance");

        await CheckSharedTargetAsync(root, server, endpoint, check, ct);
        await CheckAliasesAsync(root, server, endpoint, check, ct);
        await CheckDiscoveryAndCancellationAsync(root, check, ct);
        await CheckFullLibraryTargetsAsync(root, check, ct);
        await CheckSharedOwnershipAsync(root, check, ct);
        await CheckPendingUploadsAsync(root, check, ct);
        await CheckEtagCachingAndConflictResolutionAsync(root, check, ct);
        await CheckMultiProtocolAndNativeTransportAsync(root, check, ct);
    }

    private static void CheckFinalStatus(Action<bool, string> check)
    {
        var success = WebDavSyncStatus.ForResult("en", new(1, 2, 0));
        var conflict = WebDavSyncStatus.ForResult("en", new(0, 1, 1));
        var conflicts = WebDavSyncStatus.ForResult("en", new(0, 0, 2));
        check(success == new WebDavSyncStatus("WebDAV: 1 uploaded, 2 downloaded, 0 conflicts.", WebDavStatusSeverity.Success) &&
              conflict == new WebDavSyncStatus("WebDAV: 0 uploaded, 1 downloaded, 1 conflict.", WebDavStatusSeverity.Warning) &&
              conflicts == new WebDavSyncStatus("WebDAV: 0 uploaded, 0 downloaded, 2 conflicts.", WebDavStatusSeverity.Warning),
            "WebDAV result text uses English singular only for one conflict and warns on conflicts");

        var game = new GameEntry { Id = "example", Title = "Example", FolderPath = "Example", Engine = GameEngine.System4 };
        var synced = new WebDavGameSyncResult(game, new(0, 0, 0));
        var conflicted = new WebDavGameSyncResult(game, new(0, 1, 1));
        var skipped = new WebDavGameSyncResult(game, null, SkippedBusy: true);
        var failed = new WebDavGameSyncResult(game, null, Error: "failed");
        check(WebDavSyncStatus.ForBatch("en", [synced]) ==
                  new WebDavSyncStatus("WebDAV: 1 game processed, 0 skipped, 0 failed, 0 conflicts.", WebDavStatusSeverity.Success) &&
              WebDavSyncStatus.ForBatch("en", [synced, conflicted]) ==
                  new WebDavSyncStatus("WebDAV: 2 games processed, 0 skipped, 0 failed, 1 conflict.", WebDavStatusSeverity.Warning) &&
              WebDavSyncStatus.ForBatch("en", [synced, conflicted, skipped, failed]) ==
                  new WebDavSyncStatus("WebDAV: 4 games processed, 1 skipped, 1 failed, 1 conflict.", WebDavStatusSeverity.Error),
            "WebDAV batch final status summarizes partial results and prioritizes failures over conflicts");
        check(WebDavSyncStatus.ForBatch("en", [skipped]).Severity == WebDavStatusSeverity.Warning &&
              WebDavSyncStatus.Skipped("en").Severity == WebDavStatusSeverity.Warning &&
              WebDavSyncStatus.ForBatch("en", []).Severity == WebDavStatusSeverity.Informational &&
              WebDavSyncStatus.Cancelled("en").Severity == WebDavStatusSeverity.Informational,
            "WebDAV final status distinguishes skipped, empty and canceled syncs");
    }

    private static void CheckFailureMessages(Action<bool, string> check)
    {
        const string raw = "Raw diagnostic text";
        var cases = new (Exception? Error, string Zh, string En, string Ja)[]
        {
            (new HttpRequestException(raw, null, HttpStatusCode.Forbidden), "访问被拒绝", "access was denied", "アクセスが拒否"),
            (new HttpRequestException(raw, null, HttpStatusCode.Conflict), "发生冲突", "reported a conflict", "競合が発生"),
            (new HttpRequestException(raw, null, HttpStatusCode.ServiceUnavailable), "返回 HTTP 503", "returned HTTP 503", "HTTP 503 を返しました"),
            (new HttpRequestException(raw), "无法连接", "Could not connect", "接続できません"),
            (new OperationCanceledException(raw), "请求超时", "timed out", "タイムアウト"),
            (new System.Xml.XmlException(raw), "有效的文件列表", "valid file listing", "有効なファイル一覧"),
            (new ArgumentException(raw), "设置无效", "settings are invalid", "設定が無効"),
            (new UnauthorizedAccessException(raw), "无法访问存档", "Could not access the saves", "セーブにアクセスできません"),
            (new IOException(raw), "操作失败", "operation failed", "操作に失敗"),
            (null, "操作失败", "operation failed", "操作に失敗"),
        };
        var game = new GameEntry { Id = "example", Title = "Example", FolderPath = "Example", Engine = GameEngine.System4 };
        foreach (var (error, zh, en, ja) in cases)
        {
            var failed = new WebDavGameSyncResult(game, null, Error: raw) { Failure = error };
            foreach (var (lang, expected) in new[] { ("zh", zh), ("en", en), ("ja", ja) })
            {
                string message = WebDavSyncStatus.ForGame(lang, failed);
                check(message.Contains(expected, StringComparison.Ordinal) && !message.Contains(raw, StringComparison.Ordinal),
                    $"WebDAV failure detail uses the localized {lang} message for {error?.GetType().Name ?? "unknown reason"} ({expected})");
            }
        }
    }

    private static async Task CheckAliasesAsync(string root, TestDav server, WebDavEndpoint endpoint,
        Action<bool, string> check, CancellationToken ct)
    {
        string data = Path.Combine(root, "webdav-aliases");
        var tracker = new RunningGameTracker();
        var service = new SaveManagementService(data, tracker);
        var sync = new WebDavSaveSync(data);
        GameEntry Instance(string parent, string leaf, string title, bool linked = false)
        {
            string folder = Path.Combine(data, parent, leaf);
            string saves = Path.Combine(folder, "SaveData");
            Directory.CreateDirectory(saves);
            return new() { Id = leaf, Title = title, Engine = GameEngine.System4, FolderPath = folder,
                SaveDirectory = saves, IsLinked = linked,
                InstanceId = GameInstanceIdentity.ComputeInstanceId(folder, data, linked),
                SaveIdentityKey = GameInstanceIdentity.ComputeSaveIdentityKey(folder, data, GameEngine.System4, linked) };
        }
        var legacy = Instance("games", "Legacy Folder", "Legacy Title");
        var a = Instance("a", "Same", "Same", true);
        var b = Instance("b", "Same", "Same", true);
        var collision = Instance("games", "Other", "Legacy Folder");
        GameEntry[] library = [legacy, a, b, collision];
        SharedWebDavSaveTarget Open(GameEntry game) => new(data, tracker, game, library);
        async Task Put(GameEntry game, byte value)
        {
            var target = service.ListTargets(game).Single(t => t.IsSelected);
            Directory.CreateDirectory(target.Directory);
            await File.WriteAllBytesAsync(Path.Combine(target.Directory, "slot.asd"), [value], ct);
        }
        const string remote = "/AliceHub/Saves/";
        var old = Open(legacy);
        check(old.LegacyRemoteAliases.SequenceEqual(new[] { "Legacy Title" }) &&
            Open(collision).LegacyRemoteAliases.Count == 0, "WebDAV legacy title cannot claim another instance's Android alias");
        server.AddCollection(remote + "Legacy Title");
        server.Set(remote + "Legacy Title/slot.asd", [1]);
        var download = await sync.SyncAsync(endpoint, old, ct: ct);
        await Put(legacy, 6);
        var upload = await sync.SyncAsync(endpoint, old, ct: ct);
        check(download.Downloaded == 1 && upload.Uploaded == 1 &&
            server.Get(remote + "Legacy Title/slot.asd").SequenceEqual(new byte[] { 6 }) &&
            !server.HasCollection(remote + "Legacy Folder"),
            "WebDAV reuses an existing legacy collection and remembers its baseline without creating a duplicate");
        server.AddCollection(remote + "Legacy Folder");
        string[] aliases = ["Legacy Folder", "Legacy Title"];
        var requests = new System.Collections.Concurrent.ConcurrentQueue<string>();
        server.OnRequest = (_, path) => requests.Enqueue(path);
        var checkedGame = await sync.SyncAllAsync(endpoint, library, [legacy.InstanceId], Open, ct);
        bool blocked = true;
        foreach (bool uploadOnly in new[] { false, true })
        {
            try { await sync.SyncAsync(endpoint, old, uploadOnly, ct); blocked = false; }
            catch (WebDavAmbiguousCollectionException ex)
            {
                blocked &= ex.Collections.Select(item => item.Name).ToHashSet().SetEquals(aliases);
            }
        }
        server.OnRequest = null;
        check(blocked && checkedGame.Games.Single().Failure is WebDavAmbiguousCollectionException &&
              checkedGame.RemoteOnly.Select(item => item.Name).ToHashSet().SetEquals(aliases) &&
              requests.All(path => path == remote) &&
              server.Get(remote + "Legacy Title/slot.asd").SequenceEqual(new byte[] { 6 }),
            "WebDAV selected, two-way and exit sync stop before touching either canonical or historical collection and offer both for retrieval");

        await Put(a, 2);
        await Put(b, 3);
        var targetA = Open(a);
        var targetB = Open(b);
        var profile = service.CreateTarget(a, "Alternate");
        service.SelectTarget(a, profile.Id);
        var alternate = Open(a);
        await Put(a, 4);
        string previousId = "linked/" + a.InstanceId["linked/".Length..].ToLowerInvariant();
        string previousKey = "s4:" + previousId + "__" + profile.Id.Profile;
        string previousAlias = "~win-" + WebDavSaveSync.Hash(Encoding.UTF8.GetBytes(previousKey));
        server.AddCollection(remote + previousAlias);
        server.Set(remote + previousAlias + "/slot.asd", [9]);
        {
            string stateDir = Path.Combine(data, "webdav_sync_state");
            Directory.CreateDirectory(stateDir);
            string stateScope = $"{new Uri(server.Url).AbsoluteUri}\n\nAliceHub/Saves";
            string scope = JsonSerializer.Serialize(new[] { stateScope, previousId, previousKey, previousAlias });
            File.WriteAllText(Path.Combine(stateDir, WebDavSaveSync.Hash(Encoding.UTF8.GetBytes(scope)) + ".json"),
                JsonSerializer.Serialize(new Dictionary<string, object> { ["slot.asd"] = new { Hash = WebDavSaveSync.Hash([9]) } }));
        }
        foreach (var target in new[] { targetA, targetB })
            await sync.SyncAsync(endpoint, target, ct: ct);
        var migrated = await sync.SyncAsync(endpoint, alternate, ct: ct);
        check(migrated.Uploaded == 1 && migrated.Conflicts == 0 &&
            server.Get(remote + previousAlias + "/slot.asd").SequenceEqual(new byte[] { 4 }) &&
            !server.HasCollection(remote + alternate.RemoteAlias),
            "WebDAV reuses pre-be4e6644 linked profile collection and conflict baseline");
        server.Set(remote + previousAlias + "/slot.asd", [5]);
        await sync.SyncAsync(endpoint, alternate, ct: ct);
        check(new[] { targetA.RemoteAlias, targetB.RemoteAlias, alternate.RemoteAlias }.Distinct().Count() == 3 &&
            server.Get(remote + targetA.RemoteAlias + "/slot.asd").SequenceEqual(new byte[] { 2 }) &&
            server.Get(remote + targetB.RemoteAlias + "/slot.asd").SequenceEqual(new byte[] { 3 }) &&
            (await targetA.ReadAsync("slot.asd", ct)).SequenceEqual(new byte[] { 2 }) &&
            (await targetB.ReadAsync("slot.asd", ct)).SequenceEqual(new byte[] { 3 }) &&
            (await alternate.ReadAsync("slot.asd", ct)).SequenceEqual(new byte[] { 5 }),
            "WebDAV isolates same-name linked instances and non-default profiles in both directions");
    }

    private static async Task CheckSharedTargetAsync(string root, TestDav server, WebDavEndpoint endpoint,
        Action<bool, string> check, CancellationToken ct)
    {
        string data = Path.Combine(root, "webdav-real");
        string gamePath = Path.Combine(data, "games", "ランス03");
        string saves = Path.Combine(gamePath, "SaveData");
        Directory.CreateDirectory(saves);
        var game = new GameEntry { Id = "ランス03", Title = "Rance 03 display title", FolderPath = gamePath,
            SaveDirectory = saves, Engine = GameEngine.System4,
            InstanceId = "games/ランス03", SaveIdentityKey = "s4:games/ランス03" };
        var tracker = new RunningGameTracker();
        var saveService = new SaveManagementService(data, tracker);
        var adapter = new SharedWebDavSaveTarget(data, tracker, game, [game]);
        var sync = new WebDavSaveSync(data);
        const string rel = "nested/保存.asd";
        const string remoteFolder = "/AliceHub/Saves/ランス03";
        string local = Path.Combine(saves, rel);
        Directory.CreateDirectory(Path.GetDirectoryName(local)!);
        byte[] initial = [1, 0, 2], changed = [3, 0, 4];
        await File.WriteAllBytesAsync(local, initial, ct);
        var result = await sync.SyncAsync(endpoint, adapter, ct: ct);
        check(adapter.RemoteAlias == "ランス03" && result.Uploaded == 1 &&
              server.Get(remoteFolder + "/" + rel).SequenceEqual(initial),
            "Integrated WebDAV uses the Android instance directory name, not its display title");

        server.Set(remoteFolder + "/" + rel, changed);
        result = await sync.SyncAsync(endpoint, adapter, ct: ct);
        var target = saveService.ListTargets(game).Single(t => t.IsSelected);
        check(result.Downloaded == 1 && (await File.ReadAllBytesAsync(local, ct)).SequenceEqual(changed) &&
              saveService.ListBackups(target.Id).Count == 1 && !File.Exists(Path.Combine(saves, "保存.asd")),
            "Integrated WebDAV preserves the nested path and backs up before replacing the expected local bytes");

        using (adapter.AcquireSyncLock())
        {
            bool absentConflict = false;
            try { await adapter.ImportAsync(new(rel, [5], null), ct); }
            catch (IOException) { absentConflict = true; }
            bool staleConflict = false;
            try { await adapter.ImportAsync(new(rel, [5], WebDavSaveSync.Hash(initial)), ct); }
            catch (IOException) { staleConflict = true; }
            check(absentConflict && staleConflict && (await File.ReadAllBytesAsync(local, ct)).SequenceEqual(changed),
                "Integrated WebDAV refuses both a create-only collision and a stale overwrite");
        }
        using (tracker.AcquireMutationLock(game.InstanceId, operation: "other save task"))
        {
            bool blocked = false;
            try { await sync.SyncAsync(endpoint, adapter, ct: ct); }
            catch (GameInstanceBusyException) { blocked = true; }
            check(blocked, "Integrated WebDAV uses the same mutation gate as the save service");
        }

        server.AddCollection(remoteFolder + "/nested/章 #2");
        server.AddCollection(remoteFolder + "/nested/章 #2/SLOT");
        const string child = "nested/章 #2/slot/new/セーブ #4.asd";
        Directory.CreateDirectory(Path.GetDirectoryName(Path.Combine(saves, child))!);
        File.WriteAllBytes(Path.Combine(saves, child), [9]);
        var mixedUpload = await sync.SyncAsync(endpoint, adapter, ct: ct);
        const string actual = "nested/章 #2/SLOT/new/セーブ #4.asd";
        bool reused = !server.HasCollection(remoteFolder + "/nested/章 #2/slot");
        check(mixedUpload.Uploaded == 1 && reused &&
              server.Get(remoteFolder + "/" + actual).SequenceEqual(new byte[] { 9 }),
            "WebDAV uploads new files into existing case-variant subdirectories with spaces, # and Japanese characters");
        if (reused)
        {
            server.Set(remoteFolder + "/" + actual, [10]);
            var mixedDownload = await new WebDavSaveSync(data).SyncAsync(endpoint, adapter, ct: ct);
            check(mixedDownload.Downloaded == 1 &&
                  File.ReadAllBytes(Path.Combine(saves, child)).SequenceEqual(new byte[] { 10 }),
                "WebDAV download after restart reuses both remote spelling and local spelling");
        }

        var profile = saveService.CreateTarget(game, "Separate playthrough");
        saveService.SelectTarget(game, profile.Id);
        var profileAdapter = new SharedWebDavSaveTarget(data, tracker, game, [game]);
        check(profileAdapter.RemoteAlias.StartsWith("~win-", StringComparison.Ordinal) &&
              profileAdapter.SaveIdentityKey != adapter.SaveIdentityKey,
            "Integrated WebDAV uses a valid isolated collection for non-default save profiles");

        GameEntry OtherGame(string name)
        {
            string folder = Path.Combine(data, "games", name);
            string directory = Path.Combine(folder, "SaveData");
            Directory.CreateDirectory(directory);
            File.WriteAllBytes(Path.Combine(directory, "slot.asd"), [7]);
            return new() { Id = name, Title = name, FolderPath = folder, SaveDirectory = directory,
                Engine = GameEngine.System4, InstanceId = $"games/{name}", SaveIdentityKey = $"s4:games/{name}" };
        }
        var first = OtherGame("BatchOne");
        var second = OtherGame("BatchTwo");
        var failing = OtherGame("BatchFailure");
        GameEntry[] library = [game, first, failing, second];
        IWebDavSaveTarget Open(GameEntry entry) => entry == failing
            ? throw new IOException("Fixture target unavailable")
            : new SharedWebDavSaveTarget(data, tracker, entry, library);
        var selection = await sync.SyncAllAsync(endpoint, library, [second.InstanceId], Open, ct);
        check(selection.Games.Count == 1 && selection.Games[0].Game == second && selection.Games[0].Summary?.Uploaded == 1,
            "WebDAV selection sync only opens checked instances");
        server.Set("/AliceHub/Saves/BatchTwo/slot.asd", [8]);
        using (tracker.AcquireMutationLock(game.InstanceId, operation: "other save task"))
        {
            var batch = (await sync.SyncAllAsync(endpoint, library, null, Open, ct)).Games;
            check(batch.Count == 4 && batch[0].SkippedBusy && batch[1].Summary?.Uploaded == 1 &&
                batch[2].Error == "Fixture target unavailable" && batch[3].Summary?.Downloaded == 1 &&
                File.ReadAllBytes(Path.Combine(second.SaveDirectory!, "slot.asd")).SequenceEqual(new byte[] { 8 }),
                "WebDAV library batch skips a busy instance, reports failures and syncs two other games");
            check(batch.Count > 2 && batch[2].Failure is IOException &&
                !WebDavSyncStatus.ForGame("ja", batch[2]).Contains("Fixture target unavailable", StringComparison.Ordinal),
                "WebDAV partial batch preserves the exception type without displaying the raw failure detail");
        }
    }

    private static async Task CheckDiscoveryAndCancellationAsync(string root, Action<bool, string> check, CancellationToken ct)
    {
        using var server = new TestDav();
        string data = Path.Combine(root, "webdav-discovery");
        var sync = new WebDavSaveSync(data);
        var tracker = new RunningGameTracker();
        var endpoint = new WebDavEndpoint(server.Url, "", "", WebDavEndpoint.DefaultRemotePath);
        const string remote = "/AliceHub/Saves";
        server.AddCollection(remote);
        server.AddCollection(remote + "/catalog-match");
        server.AddCollection(remote + "/Unmatched #町");
        server.AddCollection(remote + "/shared-id");
        server.Set(remote + "/catalog-match/a.asd", [1]);
        server.Set(remote + "/Unmatched #町/セーブ #1.asd", [2]);
        server.Set(remote + "/shared-id/a.asd", [3]);

        GameEntry Game(string name, string catalog) => new()
        {
            Id = name, Title = name, CatalogGameId = catalog, Engine = GameEngine.System4,
            FolderPath = Path.Combine(data, "games", name), SaveDirectory = Path.Combine(data, "games", name, "SaveData"),
            InstanceId = $"games/{name}", SaveIdentityKey = $"s4:games/{name}",
        };
        var mapped = Game("Renamed Instance", "catalog-match");
        var first = Game("First", "shared-id");
        var second = Game("Second", "shared-id");
        GameEntry[] library = [mapped, first, second];
        IWebDavSaveTarget Open(GameEntry game) => new SharedWebDavSaveTarget(data, tracker, game, library);

        var empty = await sync.SyncAllAsync(endpoint, [], null, Open, ct);
        check(empty.Games.Count == 0 && empty.RemoteOnly.Count == 3,
            "WebDAV full sync discovers remote folders in an empty library");
        var batch = await sync.SyncAllAsync(endpoint, library, null, Open, ct);
        check(batch.Games[0].Summary?.Downloaded == 1 && File.ReadAllBytes(Path.Combine(mapped.SaveDirectory!, "a.asd")).SequenceEqual(new byte[] { 1 }) &&
              !server.HasCollection(remote + "/Renamed Instance") && batch.RemoteOnly.Select(item => item.Name).SequenceEqual(["shared-id", "Unmatched #町"]) &&
              !Directory.Exists(first.SaveDirectory!) && !Directory.Exists(second.SaveDirectory!),
            "WebDAV uses a unique catalog match but never guesses between instances sharing a catalog ID");

        var unmatched = batch.RemoteOnly.Single(item => item.Name == "Unmatched #町");
        var (summary, directory) = await sync.RetrieveAsync(endpoint, unmatched, tracker, ct);
        string restored = Path.Combine(directory, "セーブ #1.asd");
        File.WriteAllBytes(restored, [4]);
        var retry = await sync.RetrieveAsync(endpoint, unmatched, tracker, ct);
        check(summary.Downloaded == 1 && directory.StartsWith(Path.Combine(data, "webdav-retrieved")) &&
              retry.Summary.Uploaded == 0 && File.ReadAllBytes(restored).SequenceEqual(new byte[] { 4 }) &&
              server.Get(remote + "/Unmatched #町/セーブ #1.asd").SequenceEqual(new byte[] { 2 }),
            "WebDAV retrieves unmatched saves into an isolated download-only target without overwriting remote originals");

        server.RemoveCollection(remote + "/shared-id", "a.asd");
        server.AddCollection(remote + "/First");
        server.Set(remote + "/First/a.asd", [5]);
        server.Set(remote + "/First/b.asd", [6]);
        server.AddCollection(remote + "/Second");
        server.Set(remote + "/Second/a.asd", [7]);
        using var stop = CancellationTokenSource.CreateLinkedTokenSource(ct);
        server.OnGet = path =>
        {
            if (path == remote + "/First/a.asd")
                stop.Cancel();
        };
        var selection = library.Select(game => game.InstanceId).ToArray();
        var cancelled = await sync.SyncAllAsync(endpoint, library, selection, Open, stop.Token);
        check(cancelled.Cancelled && cancelled.Games.Count == 2 && cancelled.Games[1].Summary?.Downloaded == 1 &&
              File.ReadAllBytes(Path.Combine(first.SaveDirectory!, "a.asd")).SequenceEqual(new byte[] { 5 }) &&
              !File.Exists(Path.Combine(first.SaveDirectory!, "b.asd")) && !Directory.Exists(second.SaveDirectory!) &&
              WebDavSyncStatus.ForBatch("en", cancelled).Message.StartsWith("WebDAV sync canceled."),
            "WebDAV cancellation finishes the active file, keeps partial results and skips the remaining files and games");
        server.OnGet = null;
        var resumed = await sync.SyncAllAsync(endpoint, library, selection, Open, ct);
        check(!resumed.Cancelled && resumed.RemoteOnly.Count == 0 && resumed.Games[1].Summary?.Downloaded == 1 &&
              File.ReadAllBytes(Path.Combine(first.SaveDirectory!, "b.asd")).SequenceEqual(new byte[] { 6 }) &&
              File.ReadAllBytes(Path.Combine(second.SaveDirectory!, "a.asd")).SequenceEqual(new byte[] { 7 }),
            "WebDAV selected retry resumes canceled downloads without rediscovering or duplicating files");
    }

    private static async Task CheckFullLibraryTargetsAsync(string root, Action<bool, string> check, CancellationToken ct)
    {
        using var server = new TestDav();
        string data = Path.Combine(root, "webdav-remote-only-targets");
        var tracker = new RunningGameTracker();
        var saves = new SaveManagementService(data, tracker);
        var sync = new WebDavSaveSync(data);
        var endpoint = new WebDavEndpoint(server.Url, "", "", WebDavEndpoint.DefaultRemotePath);
        const string remote = "/AliceHub/Saves";
        server.AddCollection(remote);

        GameEntry Game(string leaf, bool linked = false)
        {
            string folder = Path.Combine(data, "games", leaf);
            string directory = Path.Combine(folder, "SaveData");
            Directory.CreateDirectory(directory);
            return new() { Id = leaf, Title = leaf, FolderPath = folder, SaveDirectory = directory,
                Engine = GameEngine.System4, IsLinked = linked,
                InstanceId = GameInstanceIdentity.ComputeInstanceId(folder, data, linked),
                SaveIdentityKey = GameInstanceIdentity.ComputeSaveIdentityKey(folder, data, GameEngine.System4, linked) };
        }
        var game = Game("Android Case");
        var linked = Game("Linked", linked: true);
        var ambiguous = Game("Ambiguous");
        GameEntry[] library = [game, linked, ambiguous];
        SharedWebDavSaveTarget Open(GameEntry item) => new(data, tracker, item, library);
        var alternate = saves.CreateTarget(game, "PC review #2");
        var inactive = Open(game).InactiveTargets().Single();
        var linkedTarget = Open(linked);
        string oldLinkedAlias = linkedTarget.LegacyRemoteAliases.Single();
        File.WriteAllBytes(Path.Combine(alternate.Directory, "existing.asd"), [4]);
        string original = Path.Combine(ambiguous.SaveDirectory!, "slot.asd");
        File.WriteAllBytes(original, [5]);
        void Remote(string name, string file, byte value)
        {
            server.AddCollection(remote + "/" + name);
            server.Set(remote + "/" + name + "/" + file, [value]);
        }
        Remote("android CASE", "slot.asd", 1);
        Remote(inactive.RemoteAlias, "slot.asd", 2);
        Remote(inactive.RemoteAlias, "existing.asd", 9);
        Remote(oldLinkedAlias, "slot.asd", 3);
        Remote("Ambiguous", "slot.asd", 6);
        Remote("AMBIGUOUS", "slot.asd", 7);
        var batch = await sync.SyncAllAsync(endpoint, library, null, Open, ct);
        check(batch.Games[0].Summary?.Downloaded == 2 &&
              File.ReadAllBytes(Path.Combine(game.SaveDirectory!, "slot.asd")).SequenceEqual(new byte[] { 1 }) &&
              File.ReadAllBytes(Path.Combine(alternate.Directory, "slot.asd")).SequenceEqual(new byte[] { 2 }) &&
              File.ReadAllBytes(Path.Combine(alternate.Directory, "existing.asd")).SequenceEqual(new byte[] { 4 }) &&
              server.Get(remote + "/" + inactive.RemoteAlias + "/existing.asd").SequenceEqual(new byte[] { 9 }) &&
              saves.ListTargets(game).Single(item => item.IsSelected).Id.Profile == "default",
            "WebDAV full sync resolves a unique case-variant directory and restores missing files to an inactive named target");
        check(batch.Games[1].Summary?.Downloaded == 1 &&
              File.ReadAllBytes(Path.Combine(linked.SaveDirectory!, "slot.asd")).SequenceEqual(new byte[] { 3 }) &&
              !server.HasCollection(remote + "/" + linkedTarget.RemoteAlias),
            "WebDAV full sync restores a legacy linked PC collection into its normal save folder");
        check(batch.Games[2].Failure is IOException && File.ReadAllBytes(original).SequenceEqual(new byte[] { 5 }) &&
              batch.RemoteOnly.Select(item => item.Name).ToHashSet(StringComparer.Ordinal).SetEquals(["Ambiguous", "AMBIGUOUS"]),
            "WebDAV full sync leaves case-colliding collections untouched and available for manual retrieval");
        var first = await sync.RetrieveAsync(endpoint, batch.RemoteOnly.Single(item => item.Name == "Ambiguous"), tracker, ct);
        var second = await sync.RetrieveAsync(endpoint, batch.RemoteOnly.Single(item => item.Name == "AMBIGUOUS"), tracker, ct);
        check(first.Directory != second.Directory &&
              File.ReadAllBytes(Path.Combine(first.Directory, "slot.asd")).SequenceEqual(new byte[] { 6 }) &&
              File.ReadAllBytes(Path.Combine(second.Directory, "slot.asd")).SequenceEqual(new byte[] { 7 }) &&
              File.ReadAllBytes(original).SequenceEqual(new byte[] { 5 }) &&
              server.Get(remote + "/Ambiguous/slot.asd").SequenceEqual(new byte[] { 6 }) &&
              server.Get(remote + "/AMBIGUOUS/slot.asd").SequenceEqual(new byte[] { 7 }),
            "WebDAV exact-name manual retrieval separates both case-colliding collections without overwriting originals");
    }

    private static async Task CheckSharedOwnershipAsync(string root, Action<bool, string> check, CancellationToken ct)
    {
        using var server = new TestDav();
        string data = Path.Combine(root, "webdav-shared-alias");
        var tracker = new RunningGameTracker();
        var sync = new WebDavSaveSync(data);
        var endpoint = new WebDavEndpoint(server.Url, "", "", WebDavEndpoint.DefaultRemotePath);
        const string remote = "/AliceHub/Saves";
        server.AddCollection(remote);
        GameEntry Game(string leaf, string title, byte? local = null, string? sharedIdentity = null)
        {
            string directory = Path.Combine(data, "games", leaf, "SaveData");
            Directory.CreateDirectory(directory);
            if (local.HasValue)
                File.WriteAllBytes(Path.Combine(directory, "local.asd"), [local.Value]);
            return new() { Id = leaf, Title = title, FolderPath = Path.GetDirectoryName(directory)!, SaveDirectory = directory,
                InstanceId = $"games/{leaf}", SaveIdentityKey = sharedIdentity ?? $"s4:games/{leaf}",
                IsLinked = sharedIdentity is not null, Engine = GameEngine.System4 };
        }
        var first = Game("Shared Folder", "First", 1);
        var second = Game("Renamed", "SHARED FOLDER", 2);
        var other = Game("Other", "Other");
        var linkedA = Game("LinkA", "LinkA", 4, "s4:linked/fixture");
        var linkedB = Game("LinkB", "LinkB", 5, "s4:linked/fixture");
        GameEntry[] library = [first, second, other, linkedA, linkedB];
        SharedWebDavSaveTarget Open(GameEntry game) => new(data, tracker, game, library);
        const string alias = "shared FOLDER";
        string hashAlias = Open(linkedA).RemoteAlias;
        void Seed(string collection, byte value)
        {
            server.AddCollection(remote + "/" + collection);
            server.Set(remote + "/" + collection + "/remote.asd", [value]);
        }
        Seed(alias, 6);
        Seed(hashAlias, 7);
        Seed("Other", 8);
        var requests = new System.Collections.Concurrent.ConcurrentQueue<(string Method, string Path)>();
        server.OnRequest = (method, path) => requests.Enqueue((method, path));
        var batch = await sync.SyncAllAsync(endpoint, library, null, Open, ct);
        check(batch.Games.Count(item => item.Failure is WebDavAmbiguousCollectionException) == 4 &&
              batch.Games.Single(item => item.Game == other).Summary?.Downloaded == 1 &&
              batch.RemoteOnly.Select(item => item.Name).ToHashSet().SetEquals([alias, hashAlias]),
            "WebDAV full sync blocks both owners of shared case-insensitive PC aliases and hashes while unrelated games sync");
        var selected = await sync.SyncAllAsync(endpoint, library, [second.InstanceId], Open, ct);
        check(selected.Games.Single().Failure is WebDavAmbiguousCollectionException &&
              selected.RemoteOnly.Single().Name == alias,
            "WebDAV checked sync detects an unchecked competing owner and offers only separate retrieval");
        bool rejected = true;
        foreach (var game in new[] { first, second, linkedA, linkedB })
        foreach (bool uploadOnly in new[] { false, true })
        {
            try { await sync.SyncAsync(endpoint, Open(game), uploadOnly, ct); rejected = false; }
            catch (WebDavAmbiguousCollectionException ex)
            {
                rejected &= ex.Collections.Count == 1 &&
                    WebDavSyncStatus.FailureMessage("en", ex).Contains("ownership is ambiguous");
            }
        }
        bool SharedRequest((string Method, string Path) request) => new[] { alias, hashAlias }.Any(name =>
            request.Path.StartsWith(remote + "/" + name + "/", StringComparison.Ordinal));
        check(rejected && !requests.Any(SharedRequest) &&
              new[] { first, second, linkedA, linkedB }.Zip(new byte[] { 1, 2, 4, 5 }).All(pair =>
                  Directory.GetFiles(pair.First.SaveDirectory!).Length == 1 &&
                  File.ReadAllBytes(Path.Combine(pair.First.SaveDirectory!, "local.asd")).SequenceEqual(new[] { pair.Second })),
            "WebDAV single, pre-launch two-way and exit upload-only modes reject shared aliases before any file requests");
        var recovered = await sync.RetrieveAsync(endpoint, selected.RemoteOnly.Single(), tracker, ct);
        check(recovered.Summary.Downloaded == 1 &&
              recovered.Directory.StartsWith(Path.Combine(data, "webdav-retrieved")) &&
              File.ReadAllBytes(Path.Combine(recovered.Directory, "remote.asd")).SequenceEqual(new byte[] { 6 }) &&
              server.Get(remote + "/" + alias + "/remote.asd").SequenceEqual(new byte[] { 6 }) &&
              !requests.Any(r => SharedRequest(r) && r.Method is "PUT" or "MOVE" or "DELETE" or "MKCOL"),
            "WebDAV shared collection can only be downloaded to an independent folder without remote writes");

        var saves = new SaveManagementService(data, tracker);
        var slot = saves.CreateTarget(linkedA, "Review");
        saves.SelectTarget(linkedA, slot.Id);
        string slotAlias = Open(linkedA).RemoteAlias;
        Seed(slotAlias, 9);
        var slots = await sync.SyncAllAsync(endpoint, library, [linkedB.InstanceId], Open, ct);
        check(Open(linkedB).RemoteAlias == slotAlias &&
              slots.Games.Single().Failure is WebDavAmbiguousCollectionException &&
              slots.RemoteOnly.Any(collection => collection.Name == slotAlias) &&
              !Directory.EnumerateFiles(slot.Directory).Any() &&
              !requests.Any(r => r.Path.StartsWith(remote + "/" + slotAlias + "/", StringComparison.Ordinal)),
            "WebDAV checked sync refuses a shared named slot even when only one owner is selected");
    }

    private static async Task CheckPendingUploadsAsync(string root, Action<bool, string> check, CancellationToken ct)
    {
        using var server = new TestDav();
        string data = Path.Combine(root, "webdav-pending");
        var tracker = new RunningGameTracker();
        var saves = new SaveManagementService(data, tracker);
        var endpoint = new WebDavEndpoint(server.Url, "", "", WebDavEndpoint.DefaultRemotePath);
        string scope = server.Url;
        const string remote = "/AliceHub/Saves/";
        string markers = Path.Combine(data, "webdav_pending");
        int PendingCount() => Directory.GetFiles(markers, "*.json").Length;

        GameEntry Game(string name)
        {
            string folder = Path.Combine(data, "games", name);
            string directory = Path.Combine(folder, "SaveData");
            Directory.CreateDirectory(directory);
            return new() { Id = name, Title = name, FolderPath = folder, SaveDirectory = directory,
                Engine = GameEngine.System4, InstanceId = $"games/{name}", SaveIdentityKey = $"s4:games/{name}" };
        }
        GameEntry[] library = [Game("One"), Game("Two")];
        SharedWebDavSaveTarget Open(GameEntry game) => new(data, tracker, game, library);
        var pending = new WebDavPendingUploads(data);
        var errors = new List<Exception>();
        async Task Retry()
        {
            errors.Clear();
            var sync = new WebDavSaveSync(data);
            await new WebDavPendingUploads(data).RetryAsync(scope,
                id => Open(library.Single(game => game.InstanceId == id)),
                target => sync.SyncAsync(endpoint, target, uploadOnly: true, ct: ct),
                errors.Add);
        }

        foreach (var game in library)
        {
            string path = Path.Combine(game.SaveDirectory!, "slot.asd");
            File.WriteAllBytes(path, [1]);
            await new WebDavSaveSync(data).SyncAsync(endpoint, Open(game), ct: ct);
            pending.Record(scope, Open(game));
            File.WriteAllBytes(path, [2, 3]);
        }

        // Fail the first upload regardless of directory enumeration order.
        int puts = 0;
        server.OnRequest = (method, _) =>
        {
            if (method == "PUT")
                server.FailedStage = ++puts == 1;
        };
        await Retry();
        string RemoteFile(GameEntry game) => remote + game.Id + "/slot.asd";
        var failed = library.Single(game => server.Get(RemoteFile(game)).SequenceEqual(new byte[] { 1 }));
        var other = library.Single(game => game != failed);
        check(errors.Single() is HttpRequestException { StatusCode: HttpStatusCode.ServiceUnavailable } &&
              PendingCount() == 1 && server.Get(RemoteFile(other)).SequenceEqual(new byte[] { 2, 3 }),
            "WebDAV keeps a failed exit upload after HTTP 503 and continues with the next pending game");

        var original = saves.ListTargets(failed).Single(target => target.IsSelected);
        var alternate = saves.CreateTarget(failed, "Second");
        saves.SelectTarget(failed, alternate.Id);
        File.WriteAllBytes(Path.Combine(alternate.Directory, "slot.asd"), [4]);
        var requests = new System.Collections.Concurrent.ConcurrentQueue<string>();
        server.OnRequest = (_, path) => requests.Enqueue(path);
        await Retry();
        check(errors.Count == 0 && requests.IsEmpty && PendingCount() == 1,
            "WebDAV restart after switching profiles leaves the failed profile pending without touching the server");
        var current = Open(failed);
        pending.Record(scope, current);
        pending.Record(scope, current);
        pending.Record("another endpoint", current);
        check(PendingCount() == 3, "WebDAV stores one pending marker per endpoint, instance and profile");
        await Retry();
        check(PendingCount() == 2 && server.Get(remote + current.RemoteAlias + "/slot.asd").SequenceEqual(new byte[] { 4 }),
            "WebDAV retry clears only the current profile and endpoint");
        saves.SelectTarget(failed, original.Id);
        server.AddCollection(remote + failed.Id.ToUpperInvariant());
        requests.Clear();
        await Retry();
        check(errors.Single() is WebDavAmbiguousCollectionException && PendingCount() == 2 &&
              requests.All(path => path == remote) && server.Get(RemoteFile(failed)).SequenceEqual(new byte[] { 1 }),
            "WebDAV exit retry retains its marker and original remote file when two collections match");
        server.RemoveCollection(remote + failed.Id.ToUpperInvariant(), "slot.asd");
        server.Set(RemoteFile(failed), [9]);
        await Retry();
        check(errors.Count == 0 && PendingCount() == 2 &&
              server.Get(RemoteFile(failed)).SequenceEqual(new byte[] { 9 }) &&
              File.ReadAllBytes(Path.Combine(original.Directory, "slot.asd")).SequenceEqual(new byte[] { 2, 3 }),
            "WebDAV retry keeps the pending marker and both versions on a save conflict");
        server.Set(RemoteFile(failed), [1]);
        await Retry();
        check(errors.Count == 0 && PendingCount() == 1 &&
              server.Get(RemoteFile(failed)).SequenceEqual(new byte[] { 2, 3 }),
            "WebDAV resumes a failed upload after restart once both profile and collection are unambiguous");

        foreach (var game in library)
            File.WriteAllText(Path.Combine(markers, game.Id + ".json"),
                JsonSerializer.Serialize(new { game.InstanceId, Scope = scope }));
        await Retry();
        check(errors.Count == 0 && File.Exists(Path.Combine(markers, failed.Id + ".json")) &&
              !File.Exists(Path.Combine(markers, other.Id + ".json")),
            "WebDAV retries legacy profile-less markers only when exactly one save target exists");
    }

    private static async Task CheckEtagCachingAndConflictResolutionAsync(string root, Action<bool, string> check, CancellationToken ct)
    {
        using var server = new TestDav();
        string data = Path.Combine(root, "webdav-etag-conflicts");
        string gamePath = Path.Combine(data, "games", "ConflictGame");
        string saves = Path.Combine(gamePath, "SaveData");
        Directory.CreateDirectory(saves);
        var game = new GameEntry
        {
            Id = "ConflictGame", Title = "Conflict Game", FolderPath = gamePath,
            SaveDirectory = saves, Engine = GameEngine.System4,
            InstanceId = "games/ConflictGame", SaveIdentityKey = "s4:games/ConflictGame",
        };
        var tracker = new RunningGameTracker();
        var saveService = new SaveManagementService(data, tracker);
        var adapter = new SharedWebDavSaveTarget(data, tracker, game, [game]);
        var sync = new WebDavSaveSync(data);
        var endpoint = new WebDavEndpoint(server.Url, "", "", WebDavEndpoint.DefaultRemotePath);
        const string rel = "nested/slot.asd";
        const string remotePath = "/AliceHub/Saves/ConflictGame/nested/slot.asd";
        string localPath = Path.Combine(saves, rel);
        Directory.CreateDirectory(Path.GetDirectoryName(localPath)!);

        int getCount = 0;
        server.OnGet = _ => Interlocked.Increment(ref getCount);

        // 1. Upload populates cached remote ETag; subsequent sync does ZERO GET requests.
        await File.WriteAllBytesAsync(localPath, [1, 2], ct);
        var firstSync = await sync.SyncAsync(endpoint, adapter, ct: ct);
        check(firstSync.Uploaded == 1 && firstSync.Downloaded == 0 && firstSync.Conflicts == 0,
            "WebDAV initial upload succeeds before ETag fast-skip check");

        Volatile.Write(ref getCount, 0);
        var secondSync = await new WebDavSaveSync(data).SyncAsync(endpoint, adapter, ct: ct);
        check(Volatile.Read(ref getCount) == 0 &&
              secondSync.Uploaded == 0 && secondSync.Downloaded == 0 && secondSync.Conflicts == 0,
            "WebDAV skips GET completely when remote ETag and local hash are unchanged across restarts");

        // 2. Local-only edit with unchanged remote ETag skips GET and uploads directly.
        await File.WriteAllBytesAsync(localPath, [1, 2, 3], ct);
        Volatile.Write(ref getCount, 0);
        var localEditSync = await sync.SyncAsync(endpoint, adapter, ct: ct);
        check(Volatile.Read(ref getCount) == 0 && localEditSync.Uploaded == 1 &&
              server.Get(remotePath).SequenceEqual(new byte[] { 1, 2, 3 }),
            "WebDAV skips GET on local-only edit when cached remote ETag matches PROPFIND");

        // 3. Remote-only edit downloads once, caches new ETag, and next sync skips GET.
        server.Set(remotePath, [4, 5, 6, 7]);
        Volatile.Write(ref getCount, 0);
        var remoteEditSync = await sync.SyncAsync(endpoint, adapter, ct: ct);
        int getsForRemoteEdit = Volatile.Read(ref getCount);
        Volatile.Write(ref getCount, 0);
        var postDownloadSync = await sync.SyncAsync(endpoint, adapter, ct: ct);
        check(remoteEditSync.Downloaded == 1 && getsForRemoteEdit == 1 &&
              Volatile.Read(ref getCount) == 0 && postDownloadSync.Downloaded == 0 &&
              (await File.ReadAllBytesAsync(localPath, ct)).SequenceEqual(new byte[] { 4, 5, 6, 7 }),
            "WebDAV downloads changed remote file once and skips GET on subsequent syncs");

        // 4. Backward-compatible legacy baseline JSON (without RemoteEtag/RemoteLastModified/RemoteSize) upgrades cleanly.
        string stateDir = Path.Combine(data, "webdav_sync_state");
        string stateFile = Directory.GetFiles(stateDir, "*.json").Single();
        await File.WriteAllTextAsync(stateFile,
            JsonSerializer.Serialize(new Dictionary<string, object> { [rel] = new { Hash = WebDavSaveSync.Hash([4, 5, 6, 7]) } }), ct);
        Volatile.Write(ref getCount, 0);
        var legacyUpgrade = await new WebDavSaveSync(data).SyncAsync(endpoint, adapter, ct: ct);
        int getsOnUpgrade = Volatile.Read(ref getCount);
        Volatile.Write(ref getCount, 0);
        var afterUpgrade = await new WebDavSaveSync(data).SyncAsync(endpoint, adapter, ct: ct);
        check(legacyUpgrade.Uploaded == 0 && legacyUpgrade.Downloaded == 0 && getsOnUpgrade == 1 &&
              Volatile.Read(ref getCount) == 0 && afterUpgrade.Conflicts == 0,
            "WebDAV deserializes legacy baseline JSON cleanly and upgrades to ETag-cached fast-skip");

        // 5. Last-Modified + Size fallback skips GET when server omits ETag.
        server.OmitEtag = true;
        server.Set(remotePath, [4, 5, 6, 7], "Wed, 16 Dec 2026 12:00:00 GMT");
        await sync.SyncAsync(endpoint, adapter, ct: ct); // refreshes metadata with LastModified + Size
        Volatile.Write(ref getCount, 0);
        var lastModSkip = await sync.SyncAsync(endpoint, adapter, ct: ct);
        check(Volatile.Read(ref getCount) == 0 && lastModSkip.Uploaded == 0 && lastModSkip.Downloaded == 0,
            "WebDAV skips GET using Last-Modified + Size when strong ETag is unavailable");
        server.Set(remotePath, [8, 9, 10, 11], "Wed, 16 Dec 2026 12:05:00 GMT");
        Volatile.Write(ref getCount, 0);
        var lastModChanged = await sync.SyncAsync(endpoint, adapter, ct: ct);
        check(Volatile.Read(ref getCount) == 1 && lastModChanged.Downloaded == 1 &&
              (await File.ReadAllBytesAsync(localPath, ct)).SequenceEqual(new byte[] { 8, 9, 10, 11 }),
            "WebDAV downloads when Last-Modified changes even if file size is identical");
        server.OmitEtag = false;
        await sync.SyncAsync(endpoint, adapter, ct: ct); // re-cache strong ETag

        // 5b. When MOVE omits ETag/Last-Modified, do not cache unverified metadata from a later PROPFIND
        // so a same-size concurrent cloud overwrite is still detected on the next sync.
        server.OmitMoveMetadata = true;
        await File.WriteAllBytesAsync(localPath, [9, 9, 9, 9], ct);
        var noMetaUpload = await sync.SyncAsync(endpoint, adapter, ct: ct);
        server.Set(remotePath, [7, 7, 7, 7]); // same size overwrite by another client
        Volatile.Write(ref getCount, 0);
        var detectSameSize = await sync.SyncAsync(endpoint, adapter, ct: ct);
        check(noMetaUpload.Uploaded == 1 && Volatile.Read(ref getCount) == 1 &&
              detectSameSize.Downloaded == 1 &&
              (await File.ReadAllBytesAsync(localPath, ct)).SequenceEqual(new byte[] { 7, 7, 7, 7 }),
            "WebDAV verifies remote content on next sync when MOVE omits metadata (detects same-size concurrent overwrite)");
        server.OmitMoveMetadata = false;

        // 6. Conflict resolution: Keep Local force-uploads local, updates baseline, removes .conflict-* sidecar.
        await File.WriteAllBytesAsync(localPath, [31, 32], ct);
        server.Set(remotePath, [41, 42]);
        var conflict1 = await sync.SyncAsync(endpoint, adapter, ct: ct);
        var conflicts1 = sync.ListConflicts(endpoint, adapter);
        check(conflict1.Conflicts == 1 && conflicts1.Count == 1 &&
              conflicts1[0].RelativePath == rel &&
              conflicts1[0].LocalHash == WebDavSaveSync.Hash([31, 32]) &&
              conflicts1[0].RemoteHash == WebDavSaveSync.Hash([41, 42]) &&
              conflicts1[0].ConflictCopyPath is { Length: > 0 } copy1 &&
              File.Exists(Path.Combine(saves, copy1)),
            "WebDAV ListConflicts reports active conflict path, hashes, and .conflict-* sidecar");

        string conflict1Sidecar = Path.Combine(saves, conflicts1[0].ConflictCopyPath!);
        await sync.ResolveConflictKeepLocalAsync(endpoint, adapter, rel, ct);
        Volatile.Write(ref getCount, 0);
        var afterKeepLocal = await sync.SyncAsync(endpoint, adapter, ct: ct);
        check(server.Get(remotePath).SequenceEqual(new byte[] { 31, 32 }) &&
              (await File.ReadAllBytesAsync(localPath, ct)).SequenceEqual(new byte[] { 31, 32 }) &&
              !File.Exists(conflict1Sidecar) &&
              sync.ListConflicts(endpoint, adapter).Count == 0 &&
              Volatile.Read(ref getCount) == 0 && afterKeepLocal.Conflicts == 0 &&
              afterKeepLocal.Uploaded == 0 && afterKeepLocal.Downloaded == 0,
            "WebDAV ResolveConflictKeepLocalAsync uploads local, deletes sidecar, clears conflict, and caches new ETag");

        // 7. Conflict resolution: Keep Cloud creates backup first, replaces local, updates baseline, removes sidecar.
        await File.WriteAllBytesAsync(localPath, [51, 52], ct);
        server.Set(remotePath, [61, 62]);
        var conflict2 = await sync.SyncAsync(endpoint, adapter, ct: ct);
        var conflicts2 = sync.ListConflicts(endpoint, adapter);
        var saveTarget = saveService.ListTargets(game).Single(t => t.IsSelected);
        int backupsBefore = saveService.ListBackups(saveTarget.Id).Count;
        string conflict2Sidecar = Path.Combine(saves, conflicts2.Single().ConflictCopyPath!);

        await sync.ResolveConflictKeepCloudAsync(endpoint, adapter, rel, ct);
        var backupsAfter = saveService.ListBackups(saveTarget.Id);
        bool backupHasOldLocal = false;
        if (backupsAfter.Count > 0)
        {
            using var backupZip = System.IO.Compression.ZipFile.OpenRead(saveService.GetBackupPath(backupsAfter[0]));
            var entry = backupZip.GetEntry(rel);
            if (entry is not null)
            {
                using var ms = new MemoryStream();
                await using var s = entry.Open();
                await s.CopyToAsync(ms, ct);
                backupHasOldLocal = ms.ToArray().SequenceEqual(new byte[] { 51, 52 });
            }
        }
        Volatile.Write(ref getCount, 0);
        var afterKeepCloud = await sync.SyncAsync(endpoint, adapter, ct: ct);
        check(conflict2.Conflicts == 1 &&
              (await File.ReadAllBytesAsync(localPath, ct)).SequenceEqual(new byte[] { 61, 62 }) &&
              backupsAfter.Count == Math.Min(SaveManagementService.MaxRetainedBackups, backupsBefore + 1) &&
              backupHasOldLocal &&
              !File.Exists(conflict2Sidecar) &&
              sync.ListConflicts(endpoint, adapter).Count == 0 &&
              Volatile.Read(ref getCount) == 0 && afterKeepCloud.Conflicts == 0 &&
              afterKeepCloud.Uploaded == 0 && afterKeepCloud.Downloaded == 0,
            "WebDAV ResolveConflictKeepCloudAsync backs up local first, restores cloud bytes, removes sidecar, clears conflict, and caches ETag");

        // 8. Keep Cloud falls back to local .conflict-* sidecar if remote file disappeared.
        await File.WriteAllBytesAsync(localPath, [71], ct);
        server.Set(remotePath, [81]);
        await sync.SyncAsync(endpoint, adapter, ct: ct);
        server.DeleteFile(remotePath);
        await sync.ResolveConflictKeepCloudAsync(endpoint, adapter, rel, ct);
        check((await File.ReadAllBytesAsync(localPath, ct)).SequenceEqual(new byte[] { 81 }) &&
              sync.ListConflicts(endpoint, adapter).Count == 0 &&
              !Directory.EnumerateFiles(saves, "*.conflict-*", SearchOption.AllDirectories).Any(),
            "WebDAV ResolveConflictKeepCloudAsync falls back to local conflict sidecar if remote was removed");
    }

    private static async Task CheckMultiProtocolAndNativeTransportAsync(
        string root, Action<bool, string> check, CancellationToken ct)
    {
        check(SyncProtocolInfo.FromWireName("smb") == SyncProtocol.Smb &&
              SyncProtocolInfo.FromWireName("SMB3") == SyncProtocol.Smb &&
              SyncProtocolInfo.FromWireName("sftp") == SyncProtocol.Sftp &&
              SyncProtocolInfo.FromWireName("ftps") == SyncProtocol.Ftp &&
              SyncProtocolInfo.FromWireName("nfs4") == SyncProtocol.Nfs &&
              SyncProtocolInfo.FromWireName(null) == SyncProtocol.WebDav &&
              SyncProtocolInfo.DetectFromUrl("smb://nas/share") == SyncProtocol.Smb &&
              SyncProtocolInfo.DetectFromUrl("sftp://host") == SyncProtocol.Sftp &&
              SyncProtocolInfo.DetectFromUrl("ftpes://host") == SyncProtocol.Ftp &&
              SyncProtocolInfo.DetectFromUrl("nfs://nas/export") == SyncProtocol.Nfs &&
              SyncProtocolInfo.DetectFromUrl("https://dav.example.com") == SyncProtocol.WebDav,
            "SyncProtocolInfo parses wire names and detects URL schemes for all 5 protocols");

        check(SyncProtocolInfo.TryNormalizeEndpoint(
                  new WebDavEndpoint("https://dav.example.com/dav", "alice", "", "/AliceHub/Saves"),
                  out _, out _, out string davScope) &&
              davScope == "https://dav.example.com/dav/\nalice\nAliceHub/Saves",
            "SyncProtocolInfo preserves exact legacy WebDAV state scope");

        check(SyncProtocolInfo.TryNormalizeEndpoint(
                  new WebDavEndpoint("192.168.1.10/Share", "alice", "", "/AliceHub/Saves", SyncProtocol.Smb),
                  out string smbUrl, out _, out string smbScope) &&
              smbUrl == "smb://192.168.1.10/Share" &&
              smbScope.StartsWith("smb\nsmb://192.168.1.10/Share\n", StringComparison.Ordinal) &&
              SyncProtocolInfo.TryNormalizeEndpoint(
                  new WebDavEndpoint("sftp://[::1]:2222/saves", "bob", "", "/AliceHub/Saves", SyncProtocol.Sftp),
                  out string sftpUrl, out _, out string sftpScope) &&
              sftpUrl == "sftp://[::1]:2222/saves" &&
              SyncProtocolInfo.TryNormalizeEndpoint(
                  new WebDavEndpoint("ftpes://ftp.example.com:2121", "bob", "", "/AliceHub/Saves", SyncProtocol.Ftp),
                  out string ftpUrl, out _, out string ftpScope) &&
              ftpUrl == "ftpes://ftp.example.com:2121" &&
              SyncProtocolInfo.TryNormalizeEndpoint(
                  new WebDavEndpoint("nfs://192.168.1.20/export/alice", "", "", "/AliceHub/Saves", SyncProtocol.Nfs),
                  out string nfsUrl, out _, out string nfsScope) &&
              nfsUrl == "nfs://192.168.1.20/export/alice" &&
              new[] { davScope, smbScope, sftpScope, ftpScope, nfsScope }.Distinct().Count() == 5,
            "SyncProtocolInfo normalizes all 5 protocol URLs and produces distinct state scopes");

        WebDavEndpoint[] invalidEndpoints =
        [
            new("smb://192.168.1.10", "", "", "/AliceHub/Saves", SyncProtocol.Smb),
            new("nfs://192.168.1.10", "", "", "/AliceHub/Saves", SyncProtocol.Nfs),
            new("http://192.168.1.10/share", "", "", "/AliceHub/Saves", SyncProtocol.Smb),
            new("sftp://user@192.168.1.10", "user", "", "/AliceHub/Saves", SyncProtocol.Sftp),
            new("ftp://192.168.1.10?q=1", "", "", "/AliceHub/Saves", SyncProtocol.Ftp),
            new("ftp://192.168.1.10\r\nQUIT", "", "", "/AliceHub/Saves", SyncProtocol.Ftp),
            new("ftp://192.168.1.10", "", "", "/AliceHub/../escape", SyncProtocol.Ftp),
        ];
        check(invalidEndpoints.All(ep => !SyncProtocolInfo.TryNormalizeEndpoint(ep, out _, out _, out _)),
            "SyncProtocolInfo rejects missing SMB share, missing NFS export, scheme mismatch, userinfo, CRLF, and traversal");

        string syncDll = Path.Combine(AppContext.BaseDirectory, "engines", "alicehub_sync_transport.dll");
        if (!OperatingSystem.IsWindows() || !File.Exists(syncDll))
        {
            Console.WriteLine("SKIP native multi-protocol sync checks: alicehub_sync_transport.dll not staged");
            return;
        }

        check(SyncProtocolInfo.PickerOrder.All(NativeSyncTransport.IsProtocolSupported),
            "Native alicehub_sync_transport.dll reports SMB, SFTP, WebDAV, FTP, and NFS all supported");
        check(NativeSyncTransport.TryNormalizeUrlViaNative(SyncProtocol.Smb, "192.168.1.5/Saves", out string nativeSmb) &&
              nativeSmb == "smb://192.168.1.5/Saves" &&
              NativeSyncTransport.TryNormalizeUrlViaNative(SyncProtocol.Nfs, "192.168.1.5/export/a", out string nativeNfs) &&
              nativeNfs == "nfs://192.168.1.5/export/a" &&
              !NativeSyncTransport.TryNormalizeUrlViaNative(SyncProtocol.Smb, "192.168.1.5", out _),
            "Native alicehub_sync_transport.dll normalizes and validates URLs across P/Invoke");

        using var ftp = new TestFtp("alice", "s3cr3t");
        string ftpData = Path.Combine(root, "native-ftp-sync");
        var sync = new WebDavSaveSync(ftpData);
        var endpoint = new WebDavEndpoint($"ftp://127.0.0.1:{ftp.Port}", "alice", "s3cr3t",
            WebDavEndpoint.DefaultRemotePath, SyncProtocol.Ftp);
        var badAuth = endpoint with { Password = "wrong" };

        await sync.TestConnectionAsync(endpoint, ct);
        bool authDenied = false;
        try { await sync.TestConnectionAsync(badAuth, ct); }
        catch (HttpRequestException ex) when (ex.StatusCode == HttpStatusCode.Unauthorized) { authDenied = true; }
        check(authDenied, "Native FTP transport succeeds on valid login and maps auth failure to HTTP 401");

        var target = new Target();
        const string slot = "スロット.asd";
        const string remoteSlot = "/AliceHub/Saves/Example/スロット.asd";
        target.Files[slot] = [1, 2, 3];
        var up = await sync.SyncAsync(endpoint, target, ct: ct);
        check(up.Uploaded == 1 && up.Downloaded == 0 && up.Conflicts == 0 &&
              ftp.Get(remoteSlot).SequenceEqual(new byte[] { 1, 2, 3 }),
            "Native FTP transport uploads Unicode save file end-to-end through WebDavSaveSync");

        var noop = await sync.SyncAsync(endpoint, target, ct: ct);
        check(noop.Uploaded == 0 && noop.Downloaded == 0 && noop.Conflicts == 0,
            "Native FTP transport fast-skips unchanged save on second sync");

        ftp.Set(remoteSlot, [4, 5, 6, 7]);
        var down = await sync.SyncAsync(endpoint, target, ct: ct);
        check(down.Downloaded == 1 && down.Uploaded == 0 &&
              target.Files[slot].SequenceEqual(new byte[] { 4, 5, 6, 7 }) &&
              target.Backups.Count == 1,
            "Native FTP transport downloads remote changes and backs up overwritten local save");

        target.Files[slot] = [11, 12];
        ftp.Set(remoteSlot, [21, 22]);
        var conflict = await sync.SyncAsync(endpoint, target, ct: ct);
        var conflicts = sync.ListConflicts(endpoint, target);
        check(conflict.Conflicts == 1 && conflicts.Count == 1 &&
              conflicts[0].RelativePath == slot &&
              conflicts[0].ConflictCopyPath is not null,
            "Native FTP transport detects two-way conflict and preserves conflict copy");

        await sync.ResolveConflictKeepLocalAsync(endpoint, target, slot, ct);
        check(ftp.Get(remoteSlot).SequenceEqual(new byte[] { 11, 12 }) &&
              sync.ListConflicts(endpoint, target).Count == 0 &&
              target.Files.Count == 1,
            "Native FTP transport resolves conflict with Keep Local and cleans sidecar");

        target.Files[slot] = [31, 32];
        ftp.Set(remoteSlot, [41, 42]);
        await sync.SyncAsync(endpoint, target, ct: ct);
        await sync.ResolveConflictKeepCloudAsync(endpoint, target, slot, ct);
        check(target.Files[slot].SequenceEqual(new byte[] { 41, 42 }) &&
              sync.ListConflicts(endpoint, target).Count == 0 &&
              target.Files.Count == 1,
            "Native FTP transport resolves conflict with Keep Cloud and cleans sidecar");
        Console.WriteLine("Multi-protocol native sync checks: SMB/SFTP/WebDAV/FTP/NFS capabilities + live FTP end-to-end passed");
    }

    private sealed class TestFtp : IDisposable
    {
        private readonly string expectedUser;
        private readonly string expectedPass;
        private readonly TcpListener listener;
        private readonly object state = new();
        private readonly Dictionary<string, (byte[] Data, DateTimeOffset Mtime)> files = new(StringComparer.Ordinal);
        private readonly HashSet<string> folders = new(StringComparer.Ordinal) { "/" };
        private DateTimeOffset nextMtime = new(2025, 1, 1, 0, 0, 0, TimeSpan.Zero);
        private volatile bool stopping;
        private readonly Task acceptLoop;
        public int Port { get; }

        public TestFtp(string user, string pass)
        {
            expectedUser = user;
            expectedPass = pass;
            listener = new TcpListener(IPAddress.Loopback, 0);
            listener.Start();
            Port = ((IPEndPoint)listener.LocalEndpoint).Port;
            acceptLoop = Task.Run(AcceptAsync);
        }

        public byte[] Get(string path) { lock (state) return files[Normalize(path)].Data; }

        public void Set(string path, byte[] bytes)
        {
            lock (state)
            {
                string norm = Normalize(path);
                EnsureParentsLocked(norm);
                nextMtime = nextMtime.AddMinutes(1);
                files[norm] = (bytes, nextMtime);
            }
        }

        private void EnsureParentsLocked(string norm)
        {
            int idx = norm.IndexOf('/', 1);
            while (idx > 0)
            {
                folders.Add(norm[..idx]);
                idx = norm.IndexOf('/', idx + 1);
            }
        }

        private static string Normalize(string raw, string cwd = "/")
        {
            string combined = string.IsNullOrEmpty(raw) ? cwd : (raw.StartsWith('/') ? raw : $"{cwd.TrimEnd('/')}/{raw}");
            var parts = new List<string>();
            foreach (string p in combined.Split('/', StringSplitOptions.RemoveEmptyEntries))
            {
                if (p == ".") continue;
                if (p == "..") { if (parts.Count > 0) parts.RemoveAt(parts.Count - 1); }
                else parts.Add(p);
            }
            return parts.Count == 0 ? "/" : "/" + string.Join('/', parts);
        }

        private async Task AcceptAsync()
        {
            while (!stopping)
            {
                TcpClient client;
                try { client = await listener.AcceptTcpClientAsync(); }
                catch (SocketException) when (stopping) { break; }
                catch (ObjectDisposedException) { break; }
                _ = Task.Run(() => HandleClientAsync(client));
            }
        }

        private async Task HandleClientAsync(TcpClient client)
        {
            TcpListener? dataListener = null;
            using (client)
            {
                try
                {
                    await using var stream = client.GetStream();
                    using var reader = new StreamReader(stream, new UTF8Encoding(false), leaveOpen: true);
                    using var writer = new StreamWriter(stream, new UTF8Encoding(false), leaveOpen: true)
                    {
                        NewLine = "\r\n",
                        AutoFlush = true,
                    };
                    await writer.WriteLineAsync("220 AliceHub Test FTP Ready");
                    bool authed = false;
                    string pendingUser = "";
                    string cwd = "/";
                    string? rnfr = null;

                    while (await reader.ReadLineAsync() is { } line)
                    {
                        int sp = line.IndexOf(' ');
                        string cmd = (sp < 0 ? line : line[..sp]).ToUpperInvariant();
                        string arg = sp < 0 ? "" : line[(sp + 1)..];
                        if (cmd == "QUIT")
                        {
                            await writer.WriteLineAsync("221 Goodbye");
                            break;
                        }
                        if (cmd == "USER")
                        {
                            pendingUser = arg;
                            await writer.WriteLineAsync("331 Password required");
                            continue;
                        }
                        if (cmd == "PASS")
                        {
                            if (pendingUser == expectedUser && arg == expectedPass)
                            {
                                authed = true;
                                await writer.WriteLineAsync("230 Logged in");
                            }
                            else
                            {
                                await writer.WriteLineAsync("530 Login incorrect");
                            }
                            continue;
                        }
                        if (!authed)
                        {
                            await writer.WriteLineAsync("530 Please login first");
                            continue;
                        }
                        if (cmd is "OPTS" or "TYPE")
                        {
                            await writer.WriteLineAsync("200 OK");
                            continue;
                        }
                        if (cmd == "EPSV")
                        {
                            dataListener?.Stop();
                            dataListener = new TcpListener(IPAddress.Loopback, 0);
                            dataListener.Start();
                            int dport = ((IPEndPoint)dataListener.LocalEndpoint).Port;
                            await writer.WriteLineAsync($"229 Entering Extended Passive Mode (|||{dport}|)");
                            continue;
                        }
                        if (cmd == "CWD")
                        {
                            string dir = Normalize(arg, cwd);
                            bool ok;
                            lock (state) ok = folders.Contains(dir);
                            if (ok) { cwd = dir; await writer.WriteLineAsync("250 OK"); }
                            else await writer.WriteLineAsync("550 Not found");
                            continue;
                        }
                        if (cmd == "MKD")
                        {
                            string dir = Normalize(arg, cwd);
                            bool created;
                            lock (state) created = folders.Add(dir);
                            await writer.WriteLineAsync(created ? $"257 \"{dir}\" created" : "550 Already exists");
                            continue;
                        }
                        if (cmd == "DELE")
                        {
                            string target = Normalize(arg, cwd);
                            bool removed;
                            lock (state) removed = files.Remove(target);
                            await writer.WriteLineAsync(removed ? "250 Deleted" : "550 Not found");
                            continue;
                        }
                        if (cmd == "RNFR")
                        {
                            string target = Normalize(arg, cwd);
                            bool exists;
                            lock (state) exists = files.ContainsKey(target);
                            if (exists) { rnfr = target; await writer.WriteLineAsync("350 Ready for RNTO"); }
                            else await writer.WriteLineAsync("550 Not found");
                            continue;
                        }
                        if (cmd == "RNTO")
                        {
                            string dst = Normalize(arg, cwd);
                            bool ok = false;
                            lock (state)
                            {
                                if (rnfr is not null && files.TryGetValue(rnfr, out var entry))
                                {
                                    files.Remove(rnfr);
                                    EnsureParentsLocked(dst);
                                    files[dst] = entry;
                                    ok = true;
                                }
                                rnfr = null;
                            }
                            await writer.WriteLineAsync(ok ? "250 Renamed" : "550 Rename failed");
                            continue;
                        }
                        if (cmd == "MLST")
                        {
                            string target = Normalize(arg, cwd);
                            string? fact = null;
                            lock (state)
                            {
                                if (files.TryGetValue(target, out var f))
                                    fact = $"type=file;size={f.Data.Length};modify={f.Mtime:yyyyMMddHHmmss}; {target}";
                                else if (folders.Contains(target))
                                    fact = $"type=dir;modify={nextMtime:yyyyMMddHHmmss}; {target}";
                            }
                            if (fact is null) await writer.WriteLineAsync("550 Not found");
                            else
                            {
                                await writer.WriteLineAsync("250-Listing");
                                await writer.WriteLineAsync(" " + fact);
                                await writer.WriteLineAsync("250 End");
                            }
                            continue;
                        }
                        if (cmd == "MLSD")
                        {
                            if (dataListener is null) { await writer.WriteLineAsync("425 No passive port"); continue; }
                            var sb = new StringBuilder();
                            string prefix = cwd == "/" ? "/" : cwd + "/";
                            lock (state)
                            {
                                foreach (string dir in folders)
                                {
                                    if (dir == cwd || !dir.StartsWith(prefix, StringComparison.Ordinal)) continue;
                                    string tail = dir[prefix.Length..];
                                    if (tail.Contains('/')) continue;
                                    sb.Append($"type=dir;modify={nextMtime:yyyyMMddHHmmss}; {tail}\r\n");
                                }
                                foreach (var (fpath, f) in files)
                                {
                                    if (!fpath.StartsWith(prefix, StringComparison.Ordinal)) continue;
                                    string tail = fpath[prefix.Length..];
                                    if (tail.Contains('/')) continue;
                                    sb.Append($"type=file;size={f.Data.Length};modify={f.Mtime:yyyyMMddHHmmss}; {tail}\r\n");
                                }
                            }
                            await writer.WriteLineAsync("150 Opening data connection");
                            using (var dataClient = await dataListener.AcceptTcpClientAsync())
                            await using (var ds = dataClient.GetStream())
                                await ds.WriteAsync(Encoding.UTF8.GetBytes(sb.ToString()));
                            dataListener.Stop();
                            dataListener = null;
                            await writer.WriteLineAsync("226 Transfer complete");
                            continue;
                        }
                        if (cmd == "RETR")
                        {
                            if (dataListener is null) { await writer.WriteLineAsync("425 No passive port"); continue; }
                            string target = Normalize(arg, cwd);
                            byte[]? payload;
                            lock (state) payload = files.TryGetValue(target, out var f) ? f.Data : null;
                            if (payload is null)
                            {
                                dataListener.Stop();
                                dataListener = null;
                                await writer.WriteLineAsync("550 Not found");
                                continue;
                            }
                            await writer.WriteLineAsync("150 Opening data connection");
                            using (var dataClient = await dataListener.AcceptTcpClientAsync())
                            await using (var ds = dataClient.GetStream())
                                await ds.WriteAsync(payload);
                            dataListener.Stop();
                            dataListener = null;
                            await writer.WriteLineAsync("226 Transfer complete");
                            continue;
                        }
                        if (cmd == "STOR")
                        {
                            if (dataListener is null) { await writer.WriteLineAsync("425 No passive port"); continue; }
                            string target = Normalize(arg, cwd);
                            await writer.WriteLineAsync("150 Opening data connection");
                            byte[] received;
                            using (var dataClient = await dataListener.AcceptTcpClientAsync())
                            await using (var ds = dataClient.GetStream())
                            using (var ms = new MemoryStream())
                            {
                                await ds.CopyToAsync(ms);
                                received = ms.ToArray();
                            }
                            dataListener.Stop();
                            dataListener = null;
                            Set(target, received);
                            await writer.WriteLineAsync("226 Transfer complete");
                            continue;
                        }
                        await writer.WriteLineAsync("502 Command not implemented");
                    }
                }
                catch { }
                finally { dataListener?.Stop(); }
            }
        }

        public void Dispose()
        {
            stopping = true;
            listener.Stop();
            try { acceptLoop.GetAwaiter().GetResult(); } catch { }
        }
    }

    private sealed class Target : IWebDavSaveTarget
    {
        public string InstanceId => "games/Example";
        public string SaveIdentityKey => "Example";
        public string RemoteAlias => "Example";
        public Dictionary<string, byte[]> Files { get; } = new();
        public List<byte[]> Backups { get; } = new();
        public bool Running { get; set; }
        private bool locked;

        public bool IsAllowedPath(string relativePath) => relativePath.EndsWith(".asd");
        public IReadOnlyCollection<string> ListFiles() => Files.Keys;
        public IDisposable AcquireSyncLock()
        {
            if (Running || locked)
                throw new InvalidOperationException();
            locked = true;
            return new Scope(() => locked = false);
        }

        public Task<byte[]> ReadAsync(string relativePath, CancellationToken ct) =>
            Task.FromResult(Files[relativePath]);

        public Task CreateBackupAsync(CancellationToken ct)
        {
            if (!locked)
                throw new InvalidOperationException("Backups must hold the mutation gate.");
            Backups.Add(Files.First(f => !f.Key.Contains(".conflict-", StringComparison.OrdinalIgnoreCase)).Value);
            return Task.CompletedTask;
        }

        public Task ImportAsync(WebDavImport file, CancellationToken ct)
        {
            if (!locked)
                throw new InvalidOperationException("Local writes must hold the mutation gate.");
            string? current = Files.TryGetValue(file.RelativePath, out byte[]? old) ? WebDavSaveSync.Hash(old) : null;
            if (file.ExpectedHash != current)
                throw new IOException("Unexpected target contents.");
            Files[file.RelativePath] = file.Content;
            return Task.CompletedTask;
        }

        public Task DeleteAsync(string relativePath, CancellationToken ct)
        {
            if (!locked)
                throw new InvalidOperationException("Local deletes must hold the mutation gate.");
            Files.Remove(relativePath);
            return Task.CompletedTask;
        }

        private sealed class Scope(Action release) : IDisposable
        {
            public void Dispose() => release();
        }
    }

    private sealed class TestDav : IDisposable
    {
        private readonly HttpListener listener = new();
        private readonly Task worker;
        private readonly object state = new();
        private readonly Dictionary<string, byte[]> files = new();
        private readonly Dictionary<string, string> lastModified = new();
        private readonly HashSet<string> folders = ["/"];
        private volatile bool stopping;
        public string Url { get; }
        public volatile bool TruncateDownload;
        public volatile bool FailedStage;
        public volatile bool OmitEtag;
        public volatile bool OmitMoveMetadata;
        public volatile byte[]? ChangeBeforeMove;
        public Action<string>? OnGet { get; set; }
        public Action<string, string>? OnRequest { get; set; }

        public TestDav()
        {
            var socket = new TcpListener(IPAddress.Loopback, 0);
            socket.Start();
            int port = ((IPEndPoint)socket.LocalEndpoint).Port;
            socket.Stop();
            Url = $"http://127.0.0.1:{port}/";
            listener.Prefixes.Add(Url);
            listener.Start();
            worker = ServeAsync();
        }

        public byte[] Get(string path) { lock (state) return files[path]; }
        public void AddCollection(string path) { lock (state) folders.Add(path + "/"); }
        public void RemoveCollection(string path, string file)
        {
            lock (state)
            {
                folders.Remove(path + "/");
                files.Remove(path + "/" + file);
            }
        }
        public bool HasCollection(string path) { lock (state) return folders.Contains(path + "/"); }
        public void Set(string path, byte[] bytes, string? modified = null)
        {
            lock (state)
            {
                files[path] = bytes;
                if (modified is not null)
                    lastModified[path] = modified;
                else
                    lastModified.Remove(path);
            }
        }
        public void DeleteFile(string path)
        {
            lock (state)
            {
                files.Remove(path);
                lastModified.Remove(path);
            }
        }

        private async Task ServeAsync()
        {
            while (!stopping)
            {
                HttpListenerContext context;
                try { context = await listener.GetContextAsync(); }
                catch (HttpListenerException) when (stopping) { break; }
                catch (ObjectDisposedException) { break; }
                try { await RespondAsync(context); }
                catch (HttpListenerException) { context.Response.Abort(); }
            }
        }

        private async Task RespondAsync(HttpListenerContext context)
        {
            var request = context.Request;
            var response = context.Response;
            string path = Uri.UnescapeDataString(request.Url!.AbsolutePath);
            OnRequest?.Invoke(request.HttpMethod, path);
            byte[]? body = null;
            lock (state)
            {
                response.StatusCode = request.HttpMethod switch
                {
                    "MKCOL" => folders.Add(path) ? 201 : 405,
                    "PROPFIND" => folders.Contains(path) ? 207 : 404,
                    "GET" => files.ContainsKey(path) ? 200 : 404,
                    "DELETE" => files.Remove(path) ? 204 : 404,
                    _ => 200,
                };
                if (response.StatusCode == 207)
                {
                    XNamespace dav = "DAV:";
                    var children = folders.Where(p => p != path && p.StartsWith(path) &&
                            !p[path.Length..].TrimEnd('/').Contains('/')).Append(path)
                        .Select(p => Entry(p, null))
                        .Concat(files.Where(f => f.Key.StartsWith(path) && !f.Key[path.Length..].Contains('/'))
                            .Select(f => Entry(f.Key, f.Value)));
                    body = Encoding.UTF8.GetBytes(new XElement(dav + "multistatus", children).ToString());
                    XElement Entry(string name, byte[]? data) =>
                        new(dav + "response",
                            new XElement(dav + "href", string.Join('/', name.Split('/').Select(Uri.EscapeDataString))),
                            new XElement(dav + "propstat", new XElement(dav + "prop",
                                    new XElement(dav + "resourcetype", data is null ? new XElement(dav + "collection") : null),
                                    data is null || OmitEtag ? null : new XElement(dav + "getetag", ETag(data)),
                                    data is not null && lastModified.TryGetValue(name, out string? lm) ? new XElement(dav + "getlastmodified", lm) : null,
                                    data is null ? null : new XElement(dav + "getcontentlength", data.Length)),
                                new XElement(dav + "status", "HTTP/1.1 200 OK")));
                }
                else if (request.HttpMethod == "GET" && files.TryGetValue(path, out body))
                {
                    if (!OmitEtag)
                        response.Headers["ETag"] = ETag(body);
                    OnGet?.Invoke(path);
                }
                else if (request.HttpMethod == "MOVE")
                {
                    string destination = Uri.UnescapeDataString(new Uri(request.Headers["Destination"]!).AbsolutePath);
                    if (ChangeBeforeMove is byte[] changed)
                    {
                        files[destination] = changed;
                        ChangeBeforeMove = null;
                    }
                    bool exists = files.TryGetValue(destination, out byte[]? current);
                    if (request.Headers["Overwrite"] == "F" ? exists :
                        !exists || request.Headers["If"]?.Contains($"([{ETag(current!)}])", StringComparison.Ordinal) != true)
                        response.StatusCode = 412;
                    else
                    {
                        files[destination] = files[path];
                        files.Remove(path);
                        if (!OmitEtag && !OmitMoveMetadata)
                            response.Headers["ETag"] = ETag(files[destination]);
                        response.StatusCode = exists ? 204 : 201;
                    }
                }
            }
            if (request.HttpMethod == "PUT")
            {
                using var memory = new MemoryStream();
                await request.InputStream.CopyToAsync(memory);
                byte[] bytes = memory.ToArray();
                Set(path, FailedStage ? bytes[..1] : bytes);
                response.StatusCode = FailedStage ? 503 : 201;
            }
            if (body is not null)
            {
                response.ContentLength64 = body.Length;
                if (TruncateDownload && request.HttpMethod == "GET")
                {
                    await response.OutputStream.WriteAsync(body.AsMemory(0, 1));
                    response.Abort();
                    return;
                }
                await response.OutputStream.WriteAsync(body);
            }
            response.Close();
        }

        private static string ETag(byte[] bytes) => "\"" + WebDavSaveSync.Hash(bytes) + "\"";

        public void Dispose()
        {
            stopping = true;
            listener.Close();
            worker.GetAwaiter().GetResult();
        }
    }
}
