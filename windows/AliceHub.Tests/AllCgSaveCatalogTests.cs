using System.IO.Compression;
using System.Net;
using System.Security.Cryptography;
using System.Text;
using AliceHub.Core;

internal static class AllCgSaveCatalogTests
{
    private const string BaseUrl = "https://cdn.allcgsaves.test";

    public static async Task RunAsync(string root, Action<bool, string> check)
    {
        AllCgSaveCatalog.ClearCache();

        // 1. URL builders & NormalizeGameId
        check(
            AllCgSaveCatalog.BuildManifestUrl() == "https://alicehub.000.moe/allcgsaves/manifest.json" &&
            AllCgSaveCatalog.BuildManifestUrl(BaseUrl + "/") == BaseUrl + "/allcgsaves/manifest.json" &&
            AllCgSaveCatalog.BuildPayloadUrl("dohnadohna.zip") == "https://alicehub.000.moe/allcgsaves/files/dohnadohna.zip" &&
            AllCgSaveCatalog.BuildPayloadUrl("my pack.zip", BaseUrl + "/") == BaseUrl + "/allcgsaves/files/my%20pack.zip",
            "AllCgSaveCatalog builds canonical manifest and payload URLs");

        check(
            Throws<ArgumentException>(() => AllCgSaveCatalog.BuildPayloadUrl("../evil.zip")) &&
            Throws<ArgumentException>(() => AllCgSaveCatalog.BuildPayloadUrl("sub/evil.zip")) &&
            Throws<ArgumentException>(() => AllCgSaveCatalog.BuildPayloadUrl(@"sub\evil.zip")),
            "AllCgSaveCatalog.BuildPayloadUrl rejects traversal and nested keys");

        check(
            AllCgSaveCatalog.NormalizeGameId("escalayer_reboot") == "escalayerreboot" &&
            AllCgSaveCatalog.NormalizeGameId("  ESCALAYER_REBOOT  ") == "escalayerreboot" &&
            AllCgSaveCatalog.NormalizeGameId("DohnaDohna") == "dohnadohna" &&
            AllCgSaveCatalog.NormalizeGameId("   ") is null &&
            AllCgSaveCatalog.NormalizeGameId(null) is null,
            "AllCgSaveCatalog.NormalizeGameId trims, lowercases, and normalizes escalayer_reboot");

        // 2. Manifest parsing & malformed/unsafe rejection
        byte[] dohnaZip = CreateZipBytes(
            ("AFBGMMode.asd", "bgm-unlocked"),
            ("AFCGMode.asd", "cg-unlocked-new"),
            ("Collection.asd", "collection-unlocked"));
        string dohnaSha = Sha256Hex(dohnaZip);

        byte[] escaZip = CreateZipBytes(("Esca.sav", "esca-allcg"));
        string escaSha = Sha256Hex(escaZip);

        string validManifestJson = $$"""
            {
              "version": 1,
              "updatedAt": "2026-12-16T09:19:33Z",
              "count": 2,
              "totalBytes": {{dohnaZip.Length + escaZip.Length}},
              "packs": [
                {
                  "gameId": "dohnadohna",
                  "engine": "system4",
                  "key": "dohnadohna.zip",
                  "size": {{dohnaZip.Length}},
                  "sha256": "{{dohnaSha.ToUpperInvariant()}}",
                  "fileCount": 3,
                  "files": ["AFBGMMode.asd", "AFCGMode.asd", "Collection.asd"],
                  "source": "2DFan"
                },
                {
                  "gameId": "escalayer_reboot",
                  "engine": "system4",
                  "key": "escalayerreboot.zip",
                  "size": {{escaZip.Length}},
                  "sha256": "{{escaSha}}",
                  "fileCount": 1,
                  "files": ["Esca.sav"],
                  "source": "2DFan"
                }
              ]
            }
            """;

        AllCgSaveManifest parsed = AllCgSaveCatalog.ParseManifest(validManifestJson, BaseUrl);
        AllCgSavePack? dohnaPack = parsed.FindPack("dohnadohna");
        AllCgSavePack? escaPack = parsed.FindPack("escalayer_reboot");
        check(
            parsed.Version == 1 &&
            parsed.Count == 2 &&
            dohnaPack is not null &&
            dohnaPack.Sha256 == dohnaSha &&
            dohnaPack.DownloadUrl == $"{BaseUrl}/allcgsaves/files/dohnadohna.zip" &&
            dohnaPack.Files.SequenceEqual(["AFBGMMode.asd", "AFCGMode.asd", "Collection.asd"]) &&
            dohnaPack.Source == "2DFan" &&
            escaPack is not null &&
            escaPack.GameId == "escalayerreboot" &&
            parsed.FindPack("escalayerreboot") == escaPack &&
            parsed.FindPack("rance10") is null,
            "AllCgSaveCatalog.ParseManifest parses valid packs, lowercases SHA-256, and normalizes escalayer_reboot");

        string PackManifest(string gameId, string key, long size, string sha, string filesJson = """["AFCGMode.asd"]""") =>
            $$"""{"version":1,"packs":[{"gameId":"{{gameId}}","engine":"system4","key":"{{key}}","size":{{size}},"sha256":"{{sha}}","fileCount":1,"files":{{filesJson}},"source":"2DFan"}]}""";

        // 2b. Safe nested relative paths accepted in manifest; unsafe nested paths & prefix collisions rejected
        string nestedManifestJson = PackManifest(
            "nestedgame",
            "nestedgame.zip",
            128,
            dohnaSha,
            """["SaveData/GlobalSave.asd", "sub/deep/AFCGMode.asd"]""");
        AllCgSaveManifest nestedManifest = AllCgSaveCatalog.ParseManifest(nestedManifestJson, BaseUrl);
        AllCgSavePack? nestedPack = nestedManifest.FindPack("nestedgame");
        check(
            nestedPack is not null &&
            nestedPack.Files.SequenceEqual(["SaveData/GlobalSave.asd", "sub/deep/AFCGMode.asd"]),
            "AllCgSaveCatalog.ParseManifest accepts safe nested relative paths");

        string[] malformedManifests =
        [
            "",
            "{}",
            """{"version":0,"packs":[]}""",
            PackManifest("dohnadohna", "../evil.zip", 10, dohnaSha),
            PackManifest("dohnadohna", "sub/dohnadohna.zip", 10, dohnaSha),
            PackManifest("dohnadohna", @"sub\\dohnadohna.zip", 10, dohnaSha),
            PackManifest("dohnadohna", "dohna..dohna.zip", 10, dohnaSha),
            PackManifest("dohnadohna", ".hidden.zip", 10, dohnaSha),
            PackManifest("dohnadohna", "dohnadohna.zip", 0, dohnaSha),
            PackManifest("dohnadohna", "dohnadohna.zip", -1, dohnaSha),
            PackManifest("dohnadohna", "dohnadohna.zip", AllCgSaveCatalog.MaxPackBytes + 1, dohnaSha),
            PackManifest("dohnadohna", "dohnadohna.zip", 10, "deadbeef"),
            PackManifest("dohnadohna", "dohnadohna.zip", 10, new string('z', 64)),
            PackManifest("../bad", "dohnadohna.zip", 10, dohnaSha),
            PackManifest("dohnadohna", "dohnadohna.zip", 10, dohnaSha, """["../evil.asd"]"""),
            PackManifest("dohnadohna", "dohnadohna.zip", 10, dohnaSha, """["/abs.asd"]"""),
            PackManifest("dohnadohna", "dohnadohna.zip", 10, dohnaSha, """["sub/../evil.asd"]"""),
            PackManifest("dohnadohna", "dohnadohna.zip", 10, dohnaSha, """["sub/.hidden.asd"]"""),
            PackManifest("dohnadohna", "dohnadohna.zip", 10, dohnaSha, """["sub/CON.asd"]"""),
            PackManifest("dohnadohna", "dohnadohna.zip", 10, dohnaSha, """["sub\\evil.asd"]"""),
            PackManifest("dohnadohna", "dohnadohna.zip", 10, dohnaSha, """["C:evil.asd"]"""),
            PackManifest("dohnadohna", "dohnadohna.zip", 10, dohnaSha, """["sub//evil.asd"]"""),
            PackManifest("dohnadohna", "dohnadohna.zip", 10, dohnaSha, """["SaveData", "SaveData/GlobalSave.asd"]"""),
            PackManifest("dohnadohna", "dohnadohna.zip", 10, dohnaSha, """["SaveData/GlobalSave.asd", "SaveData"]"""),
            $$"""{"version":1,"packs":[{"gameId":"escalayer_reboot","key":"a.zip","size":10,"sha256":"{{dohnaSha}}","fileCount":1},{"gameId":"escalayerreboot","key":"b.zip","size":10,"sha256":"{{dohnaSha}}","fileCount":1}]}""",
        ];

        bool allMalformedRejected = malformedManifests.All(bad =>
            Throws<InvalidDataException>(() => AllCgSaveCatalog.ParseManifest(bad, BaseUrl)));
        check(allMalformedRejected,
            "AllCgSaveCatalog.ParseManifest rejects malformed, oversized, unsafe key/nested-path/collision, duplicate, and invalid SHA-256 manifests");

        // 3. Online consent gate & 5-minute TTL cache
        var clock = new FakeClock(new DateTimeOffset(2026, 12, 16, 9, 30, 0, TimeSpan.Zero));
        int manifestRequests = 0;
        using var mockHandler = new StubHttpHandler(request =>
        {
            string url = request.RequestUri!.AbsoluteUri;
            if (url == $"{BaseUrl}/allcgsaves/manifest.json")
            {
                manifestRequests++;
                return new HttpResponseMessage(HttpStatusCode.OK)
                {
                    Content = new StringContent(validManifestJson, Encoding.UTF8, "application/json"),
                };
            }
            if (url == $"{BaseUrl}/allcgsaves/files/dohnadohna.zip")
                return new HttpResponseMessage(HttpStatusCode.OK) { Content = new ByteArrayContent(dohnaZip) };
            if (url == $"{BaseUrl}/allcgsaves/files/short.zip")
                return new HttpResponseMessage(HttpStatusCode.OK) { Content = new ByteArrayContent(dohnaZip[..^1]) };
            if (url == $"{BaseUrl}/allcgsaves/files/long-stream.zip")
            {
                byte[] longer = [.. dohnaZip, (byte)'!'];
                return new HttpResponseMessage(HttpStatusCode.OK) { Content = new StreamContent(new MemoryStream(longer)) };
            }
            if (url == $"{BaseUrl}/allcgsaves/files/badsha.zip")
            {
                byte[] tampered = (byte[])dohnaZip.Clone();
                tampered[^1] ^= 0xFF;
                return new HttpResponseMessage(HttpStatusCode.OK) { Content = new ByteArrayContent(tampered) };
            }
            return new HttpResponseMessage(HttpStatusCode.NotFound);
        });
        using var http = new HttpClient(mockHandler);

        var disabledSettings = new AppSettings();
        check(
            await ThrowsAsync<InvalidOperationException>(() =>
                AllCgSaveCatalog.FetchManifestAsync(http, disabledSettings, BaseUrl)) &&
            await ThrowsAsync<InvalidOperationException>(() =>
                AllCgSaveCatalog.FetchManifestAsync(http, onlineConsentGranted: false, BaseUrl)) &&
            manifestRequests == 0,
            "AllCgSaveCatalog.FetchManifestAsync strictly blocks network calls when online consent is not granted");

        AllCgSaveManifest fetched1 = await AllCgSaveCatalog.FetchManifestAsync(http, onlineConsentGranted: true, BaseUrl, clock: clock);
        clock.Advance(TimeSpan.FromMinutes(4) + TimeSpan.FromSeconds(59));
        AllCgSaveManifest fetched2 = await AllCgSaveCatalog.FetchManifestAsync(http, onlineConsentGranted: true, BaseUrl, clock: clock);
        check(manifestRequests == 1 && ReferenceEquals(fetched1, fetched2),
            "AllCgSaveCatalog.FetchManifestAsync serves cached manifest within 5-minute TTL");

        clock.Advance(TimeSpan.FromSeconds(2));
        AllCgSaveManifest fetched3 = await AllCgSaveCatalog.FetchManifestAsync(http, onlineConsentGranted: true, BaseUrl, clock: clock);
        check(manifestRequests == 2 && !ReferenceEquals(fetched1, fetched3),
            "AllCgSaveCatalog.FetchManifestAsync refreshes manifest after 5-minute TTL expires");

        AllCgSaveCatalog.ClearCache();

        // 3b. Atomic disk-cache fallback on transient CDN outages
        string cacheRoot = Directory.CreateDirectory(Path.Combine(root, "allcgsaves-cache")).FullName;
        string diskCachePath = AllCgSaveCatalog.GetDefaultManifestCachePath(cacheRoot);
        bool failManifest = false;
        using var fallbackHandler = new StubHttpHandler(request =>
        {
            if (failManifest)
                return new HttpResponseMessage(HttpStatusCode.ServiceUnavailable);
            return new HttpResponseMessage(HttpStatusCode.OK)
            {
                Content = new StringContent(validManifestJson, Encoding.UTF8, "application/json"),
            };
        });
        using var fallbackHttp = new HttpClient(fallbackHandler);

        AllCgSaveManifest live = await AllCgSaveCatalog.FetchManifestAsync(
            fallbackHttp, onlineConsentGranted: true, BaseUrl, clock: clock, diskCachePath: diskCachePath);
        bool cacheWrittenCleanly = File.Exists(diskCachePath) &&
            !Directory.GetFiles(Path.GetDirectoryName(diskCachePath)!, "*.tmp").Any();

        AllCgSaveCatalog.ClearCache();
        failManifest = true;
        AllCgSaveManifest fromDisk = await AllCgSaveCatalog.FetchManifestAsync(
            fallbackHttp, onlineConsentGranted: true, BaseUrl, clock: clock, diskCachePath: diskCachePath);
        bool blockedWithoutConsentEvenWithCache = await ThrowsAsync<InvalidOperationException>(() =>
            AllCgSaveCatalog.FetchManifestAsync(fallbackHttp, onlineConsentGranted: false, BaseUrl, clock: clock, diskCachePath: diskCachePath));
        using var canceledCts = new CancellationTokenSource();
        canceledCts.Cancel();
        bool respectedCancellation = await ThrowsAsync<OperationCanceledException>(() =>
            AllCgSaveCatalog.FetchManifestAsync(fallbackHttp, onlineConsentGranted: true, BaseUrl, ct: canceledCts.Token, clock: clock, diskCachePath: diskCachePath));

        File.WriteAllText(diskCachePath, "{corrupt json");
        AllCgSaveCatalog.ClearCache();
        bool corruptCacheRethrows = await ThrowsAsync<HttpRequestException>(() =>
            AllCgSaveCatalog.FetchManifestAsync(fallbackHttp, onlineConsentGranted: true, BaseUrl, clock: clock, diskCachePath: diskCachePath));

        check(cacheWrittenCleanly &&
            fromDisk.Count == live.Count &&
            fromDisk.FindPack("dohnadohna")?.Sha256 == dohnaSha &&
            blockedWithoutConsentEvenWithCache &&
            respectedCancellation &&
            corruptCacheRethrows,
            "AllCgSaveCatalog.FetchManifestAsync atomically caches manifest on disk, falls back during CDN outages, and respects consent/cancellation/integrity");

        AllCgSaveCatalog.ClearCache();

        // 4. DownloadAndVerifyAsync size mismatch, SHA-256 mismatch, consent guard, and temp cleanup
        string workDir = Directory.CreateDirectory(Path.Combine(root, "allcgsaves-work")).FullName;
        string goodZipPath = Path.Combine(workDir, "dohnadohna.zip");
        await AllCgSaveCatalog.DownloadAndVerifyAsync(http, dohnaPack!, goodZipPath);
        check(File.Exists(goodZipPath) && (await File.ReadAllBytesAsync(goodZipPath)).SequenceEqual(dohnaZip),
            "AllCgSaveCatalog.DownloadAndVerifyAsync writes exact verified bytes");

        string badDir = Directory.CreateDirectory(Path.Combine(workDir, "bad-downloads")).FullName;
        string shortPath = Path.Combine(badDir, "short.zip");
        string longPath = Path.Combine(badDir, "long.zip");
        string badShaPath = Path.Combine(badDir, "badsha.zip");
        string missingPath = Path.Combine(badDir, "missing.zip");
        string consentPath = Path.Combine(badDir, "consent.zip");

        bool rejectedShort = await ThrowsAsync<InvalidDataException>(() =>
            AllCgSaveCatalog.DownloadAndVerifyAsync(http, dohnaPack! with { DownloadUrl = $"{BaseUrl}/allcgsaves/files/short.zip" }, shortPath));
        bool rejectedLong = await ThrowsAsync<InvalidDataException>(() =>
            AllCgSaveCatalog.DownloadAndVerifyAsync(http, dohnaPack! with { DownloadUrl = $"{BaseUrl}/allcgsaves/files/long-stream.zip" }, longPath));
        bool rejectedSha = await ThrowsAsync<InvalidDataException>(() =>
            AllCgSaveCatalog.DownloadAndVerifyAsync(http, dohnaPack! with { DownloadUrl = $"{BaseUrl}/allcgsaves/files/badsha.zip" }, badShaPath));
        bool rejectedHttp = await ThrowsAsync<HttpRequestException>(() =>
            AllCgSaveCatalog.DownloadAndVerifyAsync(http, dohnaPack! with { DownloadUrl = $"{BaseUrl}/allcgsaves/files/missing.zip" }, missingPath));
        bool rejectedOverCap = await ThrowsAsync<InvalidDataException>(() =>
            AllCgSaveCatalog.DownloadAndVerifyAsync(http, dohnaPack! with { Size = AllCgSaveCatalog.MaxPackBytes + 1 }, Path.Combine(badDir, "cap.zip")));
        bool rejectedDownloadConsent = await ThrowsAsync<InvalidOperationException>(() =>
            AllCgSaveCatalog.DownloadAndVerifyAsync(http, disabledSettings, dohnaPack!, consentPath));

        check(
            rejectedShort && rejectedLong && rejectedSha && rejectedHttp && rejectedOverCap && rejectedDownloadConsent &&
            Directory.GetFiles(badDir).Length == 0,
            "AllCgSaveCatalog.DownloadAndVerifyAsync rejects size/SHA-256/cap/HTTP/consent failures and cleans up all temp files");

        // 5. ZIP traversal and malformed archive rejection
        string dataRoot = Directory.CreateDirectory(Path.Combine(root, "allcgsaves-data")).FullName;
        string gameDir = Directory.CreateDirectory(Path.Combine(dataRoot, "games", "dohnadohna")).FullName;
        File.WriteAllText(Path.Combine(gameDir, "dohnadohna.ain"), "ain");
        string saveDir = Directory.CreateDirectory(Path.Combine(gameDir, "SaveData")).FullName;
        File.WriteAllText(Path.Combine(saveDir, "01.asd"), "user-slot-01");
        File.WriteAllText(Path.Combine(saveDir, "AFCGMode.asd"), "old-cg-state");

        GameEntry game = GameLibrary.ScanGames(dataRoot).Single(g => g.Id == "dohnadohna");
        var tracker = new RunningGameTracker();
        var saveService = new SaveManagementService(dataRoot, tracker);
        SaveTarget target = saveService.ListTargets(game).Single(t => t.IsSelected);

        check(AllCgSaveCatalog.ResolveGameId(game) == "dohnadohna",
            "AllCgSaveCatalog.ResolveGameId resolves scanned catalog game ID");

        (string Name, byte[] ZipBytes)[] unsafeZips =
        [
            ("empty.zip", CreateZipBytes()),
            ("traversal.zip", CreateZipBytes(("../evil.asd", "bad"))),
            ("nested-traversal.zip", CreateZipBytes(("sub/../evil.asd", "bad"))),
            ("rooted.zip", CreateZipBytes(("/abs.asd", "bad"))),
            ("backslash.zip", CreateZipBytes((@"..\evil.asd", "bad"))),
            ("nested-backslash.zip", CreateZipBytes((@"sub\evil.asd", "bad"))),
            ("hidden.zip", CreateZipBytes((".alicehub-save-layout-v1", "bad"))),
            ("nested-hidden.zip", CreateZipBytes(("sub/.hidden.asd", "bad"))),
            ("macosx.zip", CreateZipBytes(("__MACOSX/AFCGMode.asd", "bad"))),
            ("device.zip", CreateZipBytes(("CON.asd", "bad"))),
            ("nested-device.zip", CreateZipBytes(("sub/CON.asd", "bad"))),
            ("drive.zip", CreateZipBytes(("C:AFCGMode.asd", "bad"))),
            ("prefix-collision-file-first.zip", CreateZipBytes(("SaveData", "file"), ("SaveData/AFCGMode.asd", "nested"))),
            ("prefix-collision-dir-first.zip", CreateZipBytes(("SaveData/AFCGMode.asd", "nested"), ("SaveData", "file"))),
        ];

        bool allUnsafeZipsRejected = true;
        foreach ((string name, byte[] zipBytes) in unsafeZips)
        {
            string badZip = Path.Combine(workDir, name);
            File.WriteAllBytes(badZip, zipBytes);
            if (!await ThrowsAsync<InvalidDataException>(() =>
                    AllCgSaveCatalog.InstallVerifiedZipAsync(saveService, game, target, badZip)))
            {
                allUnsafeZipsRejected = false;
            }
        }
        check(
            allUnsafeZipsRejected &&
            saveService.ListBackups(target.Id).Count == 0 &&
            File.ReadAllText(Path.Combine(saveDir, "01.asd")) == "user-slot-01" &&
            File.ReadAllText(Path.Combine(saveDir, "AFCGMode.asd")) == "old-cg-state",
            "AllCgSaveCatalog.InstallVerifiedZipAsync rejects empty, traversal, rooted, backslash, hidden, __MACOSX, device-name, and prefix-collision ZIPs before touching saves");

        // 6. RunningGameTracker lock check
        bool blockedWhileBusy;
        using (tracker.AcquireMutationLock(game.InstanceId, game.FolderPath, target.Directory, "test-lock"))
        {
            blockedWhileBusy = await ThrowsAsync<GameInstanceBusyException>(() =>
                AllCgSaveCatalog.InstallVerifiedZipAsync(saveService, game, target, goodZipPath));
        }
        check(
            blockedWhileBusy &&
            File.ReadAllText(Path.Combine(saveDir, "AFCGMode.asd")) == "old-cg-state" &&
            !File.Exists(Path.Combine(saveDir, "AFBGMMode.asd")),
            "AllCgSaveCatalog.InstallVerifiedZipAsync respects RunningGameTracker mutation lock");

        // 7. End-to-end install: automatic backup, unrelated save preserved, new files installed, backup restorable
        AllCgSaveInstallResult installed = await AllCgSaveCatalog.InstallVerifiedZipAsync(saveService, game, target, goodZipPath);
        var backups = saveService.ListBackups(target.Id);
        bool backupContainsOriginals = false;
        if (installed.BackupPath is not null && File.Exists(installed.BackupPath))
        {
            using var backupZip = ZipFile.OpenRead(installed.BackupPath);
            string? backedUpSlot = ReadEntryText(backupZip, "01.asd");
            string? backedUpCg = ReadEntryText(backupZip, "AFCGMode.asd");
            backupContainsOriginals = backedUpSlot == "user-slot-01" && backedUpCg == "old-cg-state";
        }

        check(
            installed.ImportedFileCount == 3 &&
            installed.OverwrittenCount == 1 &&
            installed.Backup is not null &&
            installed.BackupPath is not null &&
            File.Exists(installed.BackupPath) &&
            backups.Count == 1 &&
            backupContainsOriginals &&
            File.ReadAllText(Path.Combine(saveDir, "01.asd")) == "user-slot-01" &&
            File.ReadAllText(Path.Combine(saveDir, "AFBGMMode.asd")) == "bgm-unlocked" &&
            File.ReadAllText(Path.Combine(saveDir, "AFCGMode.asd")) == "cg-unlocked-new" &&
            File.ReadAllText(Path.Combine(saveDir, "Collection.asd")) == "collection-unlocked",
            "AllCgSaveCatalog.InstallVerifiedZipAsync creates automatic backup, preserves 01.asd, and installs all-CG saves");

        // Verify the automatic backup restores original AFCGMode.asd cleanly
        SaveChangePlan restorePlan = await saveService.PlanRestoreAsync(target.Id, installed.Backup!.Id, default);
        await saveService.ApplyAsync(restorePlan, SaveConflictPolicy.Overwrite, default);
        check(
            File.ReadAllText(Path.Combine(saveDir, "01.asd")) == "user-slot-01" &&
            File.ReadAllText(Path.Combine(saveDir, "AFCGMode.asd")) == "old-cg-state",
            "Automatic pre-import backup restores original saves cleanly");

        // 8. Empty target install + special save extensions (.AS2, .msk, .qnt, UTF-8 Japanese names)
        SaveTarget freshTarget = saveService.CreateTarget(game, "fresh-allcg");
        string specialZip = Path.Combine(workDir, "special-exts.zip");
        File.WriteAllBytes(specialZip, CreateZipBytes(
            ("戦国ランス_001.AS2", "as2-slot"),
            ("どらぺこ！MsgSkip.msk", "msk-data"),
            ("Thumb0001.qnt", "qnt-thumb"),
            ("ＣＧモード.asd", "cg-jp")));
        AllCgSaveInstallResult specialInstalled = await AllCgSaveCatalog.InstallVerifiedZipAsync(
            saveService, game, freshTarget, specialZip);
        check(
            specialInstalled.ImportedFileCount == 4 &&
            specialInstalled.Backup is null &&
            File.ReadAllText(Path.Combine(freshTarget.Directory, "戦国ランス_001.AS2")) == "as2-slot" &&
            File.ReadAllText(Path.Combine(freshTarget.Directory, "どらぺこ！MsgSkip.msk")) == "msk-data" &&
            File.ReadAllText(Path.Combine(freshTarget.Directory, "Thumb0001.qnt")) == "qnt-thumb" &&
            File.ReadAllText(Path.Combine(freshTarget.Directory, "ＣＧモード.asd")) == "cg-jp",
            "AllCgSaveCatalog.InstallVerifiedZipAsync handles empty targets and UTF-8 / .AS2 / .msk / .qnt save files");

        // 9. InGameRoot loose-save enforcement (System 3 root saves)
        string sys3Dir = Directory.CreateDirectory(Path.Combine(dataRoot, "games", "Rance41")).FullName;
        byte[] adisk = new byte[1024];
        adisk[0] = 1;
        adisk[2] = 2;
        File.WriteAllBytes(Path.Combine(sys3Dir, "ADISK.DAT"), adisk);
        File.WriteAllText(Path.Combine(sys3Dir, "ASLEEP_A.DAT"), "sys3-existing");
        GameEntry sys3Game = GameLibrary.ScanGames(dataRoot).Single(g => g.Id == "Rance41");
        SaveTarget sys3Target = saveService.ListTargets(sys3Game).Single(t => t.IsSelected);

        string nonLooseZip = Path.Combine(workDir, "non-loose.zip");
        File.WriteAllBytes(nonLooseZip, CreateZipBytes(("readme.txt", "not-a-save")));
        bool rejectedNonLoose = await ThrowsAsync<IOException>(() =>
            AllCgSaveCatalog.InstallVerifiedZipAsync(saveService, sys3Game, sys3Target, nonLooseZip));

        string validSys3Zip = Path.Combine(workDir, "sys3-allcg.zip");
        File.WriteAllBytes(validSys3Zip, CreateZipBytes(("ASLEEP_J.DAT", "sys3-allcg")));
        AllCgSaveInstallResult sys3Installed = await AllCgSaveCatalog.InstallVerifiedZipAsync(
            saveService, sys3Game, sys3Target, validSys3Zip);

        check(
            rejectedNonLoose &&
            !File.Exists(Path.Combine(sys3Dir, "readme.txt")) &&
            sys3Installed.ImportedFileCount == 1 &&
            sys3Installed.Backup is not null &&
            File.ReadAllText(Path.Combine(sys3Dir, "ASLEEP_A.DAT")) == "sys3-existing" &&
            File.ReadAllText(Path.Combine(sys3Dir, "ASLEEP_J.DAT")) == "sys3-allcg",
            "AllCgSaveCatalog.InstallVerifiedZipAsync enforces InGameRoot loose-save checks and merges System 3 saves safely");

        // 10. Safe nested relative paths (including explicit directory entry) install preserving subdirectories
        SaveTarget nestedTarget = saveService.CreateTarget(game, "nested-allcg");
        string nestedZipPath = Path.Combine(workDir, "safe-nested.zip");
        File.WriteAllBytes(nestedZipPath, CreateZipBytesWithDirs(
            ["SaveData/", "sub/deep/"],
            ("SaveData/GlobalSave.asd", "nested-global"),
            ("sub/deep/AFCGMode.asd", "nested-cg")));
        AllCgSaveInstallResult nestedInstalled = await AllCgSaveCatalog.InstallVerifiedZipAsync(
            saveService, game, nestedTarget, nestedZipPath);
        check(
            nestedInstalled.ImportedFileCount == 2 &&
            File.ReadAllText(Path.Combine(nestedTarget.Directory, "SaveData", "GlobalSave.asd")) == "nested-global" &&
            File.ReadAllText(Path.Combine(nestedTarget.Directory, "sub", "deep", "AFCGMode.asd")) == "nested-cg",
            "AllCgSaveCatalog.InstallVerifiedZipAsync preserves safe nested relative paths and handles ZIP directory entries");

        // 11. Rance 10 flat install mirrors global/unlock files into existing real non-symlink SaveData/ subdirectory
        string r10Dir = Directory.CreateDirectory(Path.Combine(dataRoot, "games", "Rance10")).FullName;
        File.WriteAllText(Path.Combine(r10Dir, "Rance10.ain"), "ain");
        var r10Game = new GameEntry
        {
            Id = "Rance10", CatalogGameId = "rance10", Title = "Rance 10",
            FolderPath = r10Dir, Engine = GameEngine.System4,
            InstanceId = "games/Rance10", SaveIdentityKey = "s4:games/Rance10",
        };
        SaveTarget r10Default = saveService.ListTargets(r10Game).Single(t => t.IsSelected);
        SaveTarget r10LegacyLayout = saveService.CreateTarget(r10Game, "legacy-layout");
        string r10SubSaveData = Directory.CreateDirectory(Path.Combine(r10LegacyLayout.Directory, "SaveData")).FullName;
        File.WriteAllText(Path.Combine(r10SubSaveData, "GlobalSave.asd"), "stale-global");
        File.WriteAllText(Path.Combine(r10SubSaveData, "Collection.asd"), "stale-collection");
        File.WriteAllText(Path.Combine(r10SubSaveData, "LocalSave01.asd"), "keep-slot");

        string r10ZipPath = Path.Combine(workDir, "rance10-allcg.zip");
        File.WriteAllBytes(r10ZipPath, CreateZipBytes(
            ("AFBGMMode.asd", "r10-bgm"),
            ("AFCGMode.asd", "r10-cg"),
            ("Collection.asd", "r10-collection"),
            ("GlobalSave.asd", "r10-global")));

        AllCgSaveInstallResult r10Mirrored = await AllCgSaveCatalog.InstallVerifiedZipAsync(
            saveService, r10Game, r10LegacyLayout, r10ZipPath);
        check(
            r10Mirrored.ImportedFileCount == 8 &&
            r10Mirrored.OverwrittenCount == 2 &&
            r10Mirrored.Backup is not null &&
            File.ReadAllText(Path.Combine(r10LegacyLayout.Directory, "GlobalSave.asd")) == "r10-global" &&
            File.ReadAllText(Path.Combine(r10LegacyLayout.Directory, "Collection.asd")) == "r10-collection" &&
            File.ReadAllText(Path.Combine(r10SubSaveData, "GlobalSave.asd")) == "r10-global" &&
            File.ReadAllText(Path.Combine(r10SubSaveData, "Collection.asd")) == "r10-collection" &&
            File.ReadAllText(Path.Combine(r10SubSaveData, "AFCGMode.asd")) == "r10-cg" &&
            File.ReadAllText(Path.Combine(r10SubSaveData, "AFBGMMode.asd")) == "r10-bgm" &&
            File.ReadAllText(Path.Combine(r10SubSaveData, "LocalSave01.asd")) == "keep-slot",
            "AllCgSaveCatalog mirrors Rance 10 flat unlock files into existing real SaveData/ subdirectory without touching unrelated slots");

        // Rance 10 target WITHOUT an existing SaveData/ subdir does NOT create a nested SaveData/ folder
        AllCgSaveInstallResult r10FlatOnly = await AllCgSaveCatalog.InstallVerifiedZipAsync(
            saveService, r10Game, r10Default, r10ZipPath);
        check(
            r10FlatOnly.ImportedFileCount == 4 &&
            File.ReadAllText(Path.Combine(r10Default.Directory, "GlobalSave.asd")) == "r10-global" &&
            !Directory.Exists(Path.Combine(r10Default.Directory, "SaveData")),
            "AllCgSaveCatalog does not create SaveData/ subdirectory for Rance 10 when one does not already exist");

        // Rance 10 target with a symlinked SaveData/ subdir must NOT follow or write through the symlink
        if (!OperatingSystem.IsWindows())
        {
            SaveTarget r10SymlinkTarget = saveService.CreateTarget(r10Game, "symlink-savedata");
            string outsideTarget = Directory.CreateDirectory(Path.Combine(workDir, "r10-outside-savedata")).FullName;
            File.WriteAllText(Path.Combine(outsideTarget, "GlobalSave.asd"), "external-untouched");
            Directory.CreateSymbolicLink(Path.Combine(r10SymlinkTarget.Directory, "SaveData"), outsideTarget);

            AllCgSaveInstallResult r10SymlinkResult = await AllCgSaveCatalog.InstallVerifiedZipAsync(
                saveService, r10Game, r10SymlinkTarget, r10ZipPath);
            check(
                r10SymlinkResult.ImportedFileCount == 4 &&
                File.ReadAllText(Path.Combine(r10SymlinkTarget.Directory, "GlobalSave.asd")) == "r10-global" &&
                File.ReadAllText(Path.Combine(outsideTarget, "GlobalSave.asd")) == "external-untouched",
                "AllCgSaveCatalog does not mirror Rance 10 saves into a symlinked SaveData/ directory");
        }
    }

    private static string? ReadEntryText(ZipArchive zip, string name)
    {
        ZipArchiveEntry? entry = zip.GetEntry(name);
        if (entry is null)
            return null;
        using var reader = new StreamReader(entry.Open(), Encoding.UTF8);
        return reader.ReadToEnd();
    }

    private static byte[] CreateZipBytes(params (string Path, string Contents)[] files) =>
        CreateZipBytesWithDirs([], files);

    private static byte[] CreateZipBytesWithDirs(string[] directories, params (string Path, string Contents)[] files)
    {
        using var ms = new MemoryStream();
        using (var archive = new ZipArchive(ms, ZipArchiveMode.Create, leaveOpen: true, entryNameEncoding: Encoding.UTF8))
        {
            foreach (string dir in directories)
                archive.CreateEntry(dir);
            foreach ((string path, string contents) in files)
            {
                ZipArchiveEntry entry = archive.CreateEntry(path);
                using var writer = new StreamWriter(entry.Open(), new UTF8Encoding(encoderShouldEmitUTF8Identifier: false));
                writer.Write(contents);
            }
        }
        return ms.ToArray();
    }

    private static string Sha256Hex(byte[] data) =>
        Convert.ToHexString(SHA256.HashData(data)).ToLowerInvariant();

    private static bool Throws<TException>(Action action) where TException : Exception
    {
        try
        {
            action();
            return false;
        }
        catch (TException)
        {
            return true;
        }
    }

    private static async Task<bool> ThrowsAsync<TException>(Func<Task> action) where TException : Exception
    {
        try
        {
            await action();
            return false;
        }
        catch (TException)
        {
            return true;
        }
    }

    private sealed class StubHttpHandler(Func<HttpRequestMessage, HttpResponseMessage> responder) : HttpMessageHandler
    {
        protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancellationToken)
        {
            cancellationToken.ThrowIfCancellationRequested();
            return Task.FromResult(responder(request));
        }
    }

    private sealed class FakeClock(DateTimeOffset startUtc) : TimeProvider
    {
        private DateTimeOffset _now = startUtc;
        public override DateTimeOffset GetUtcNow() => _now;
        public void Advance(TimeSpan delta) => _now += delta;
    }
}
