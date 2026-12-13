using System.Collections.Concurrent;
using System.Diagnostics;
using System.Net;
using System.Net.Sockets;
using System.Reflection;
using System.Security.AccessControl;
using System.Security.Cryptography;
using System.Security.Principal;
using System.Text.Json;
using AliceHub.Core;

internal static class OnlineHttpTests
{
    private const string ETag = "\"fixture-v1\"";
    private const string UserAgent = "Mozilla/5.0 (Linux; Android 14) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/124.0.0.0 Mobile Safari/537.36";
    private const int Cut = 256 * 1024;
    private const int SmallCut = 1024;
    private static readonly byte[] Payload = Enumerable.Range(0, 4 * Cut).Select(i => (byte)(i % 251)).ToArray();
    private static readonly string Hash = Convert.ToHexString(SHA256.HashData(Payload)).ToLowerInvariant();
    private static readonly byte[] SmallPayload = Payload[..(4 * SmallCut)];
    private static readonly string SmallHash = Convert.ToHexString(SHA256.HashData(SmallPayload)).ToLowerInvariant();

    public static OnlineCatalogItem Item(string slug) => new(slug, slug, "", "System 4", 0);

    public static async Task RunAsync(string root, Action<bool, string> check)
    {
        await using var fixture = new Fixture();
        using var http = new HttpClient();
        var queue = new OnlineInstallQueue(root, http, 1, fixture.Url);
        queue.Start();

        OnlineManifest manifest = await queue.FetchManifestAsync("retry");
        check(manifest.Version == "1.2.3" && manifest.TotalBytes == Payload.Length &&
            manifest.Files[0].DownloadUrl == fixture.Url + "retry/files/game.ain",
            "HTTP manifest exposes the actual payload size, version and object URL");

        Guid retry = queue.Enqueue(Item("retry"));
        await Until(() => queue.Snapshot().Any(task => task.Id == retry &&
            task.State == OnlineInstallState.Reconnecting && task.Retry is { Attempt: 1, IsLowSpeed: false }),
            "HTTP 429 task retry status");
        await State(queue, retry, OnlineInstallState.Installed);
        var requests = fixture.Requests.Where(request => request.Slug == "retry" && request.Payload).ToArray();
        check(requests.Length == 4 && requests[1].Time - requests[0].Time >= TimeSpan.FromMilliseconds(900) &&
            requests[3].Range == $"bytes={Cut}-" && requests[3].IfRange == ETag,
            "HTTP 429 Retry-After, HTTP 503, and truncated response retry with Range/If-Range");
        check((await File.ReadAllBytesAsync(GameFile(root, "retry"))).SequenceEqual(Payload),
            "Resumed HTTP installation publishes exactly the manifest bytes");
        var installedEntry = GameLibrary.ScanGames(root).Single(game => game.Id == "retry");
        check(installedEntry.SourceKind == GameSourceKind.Online &&
            installedEntry.OnlineInstall == new OnlineInstallMetadata("1.2.3", Payload.Length) &&
            installedEntry.OnlineInstall?.DisplayText == "v1.2.3 · 1 MiB",
            "Installed version and download size survive a library rescan");

        Guid kichikuou = queue.Enqueue(BinaryInstaller.GetBuiltInCatalog().Single(item => item.Id == "kichikuou"));
        await State(queue, kichikuou, OnlineInstallState.Installed);
        var kichikuouEntry = GameLibrary.ScanGames(root).Single(game => game.Id == "KichikuRance");
        string engineRoot = Path.Combine(root, "launch-layout");
        Directory.CreateDirectory(engineRoot);
        string expectedLauncher = Path.Combine(engineRoot, "xsystem35.exe");
        File.WriteAllBytes(expectedLauncher, []);
        var launch = EngineLauncher.BuildLaunchInfo(kichikuouEntry, new AppSettings(), root, engineRoot);
        check(kichikuouEntry.Engine == GameEngine.System35 &&
            kichikuouEntry.CatalogGameId == "kichikuou" &&
            kichikuouEntry.EngineDisplayName == BinaryInstaller.GetBuiltInCatalog().Single(item => item.Id == "kichikuou").Engine &&
            launch.FileName == expectedLauncher && launch.ArgumentList.Contains("-gamedir") &&
            launch.ArgumentList.Contains(kichikuouEntry.FolderPath),
            "Kichikuou Store badge, installed ALD detection and xsystem35 launch target agree");

        Guid pause = queue.Enqueue(Item("pause"));
        await Until(() => queue.Snapshot().Any(task => task.Id == pause && task.DownloadedBytes >= Cut), "pause partial bytes");
        check(queue.Enqueue(Item("pause")) == pause && !File.Exists(GameFile(root, "pause")),
            "Duplicate enqueue reuses the active task and partial bytes are outside the game library");
        queue.Pause(pause);
        await State(queue, pause, OnlineInstallState.Paused);
        var restarted = new OnlineInstallQueue(root, http, 1, fixture.Url);
        restarted.Start();
        await State(restarted, pause, OnlineInstallState.Paused);
        restarted.Resume(pause);
        await State(restarted, pause, OnlineInstallState.Installed);
        var pauseRequests = fixture.Requests.Where(request => request.Slug == "pause" && request.Payload).ToArray();
        check(pauseRequests.Length == 2 && pauseRequests[1].Range == $"bytes={Cut}-" &&
            pauseRequests[1].IfRange == ETag &&
            (await File.ReadAllBytesAsync(GameFile(root, "pause"))).SequenceEqual(Payload),
            "Paused task survives reopen; HTTP 200 after If-Range safely restarts instead of appending");

        Guid small = restarted.Enqueue(Item("small"));
        await Until(() => restarted.Snapshot().Any(task => task.Id == small && task.DownloadedBytes == SmallCut),
            "small download reaches 25 percent");
        restarted.Pause(small);
        await State(restarted, small, OnlineInstallState.Paused);
        var reopened = new OnlineInstallQueue(root, http, 1, fixture.Url);
        reopened.Start();
        var smallTask = reopened.Snapshot().Single(task => task.Id == small);
        check(smallTask.State == OnlineInstallState.Paused &&
            smallTask.DownloadedBytes == SmallCut && smallTask.TotalBytes == SmallPayload.Length &&
            OnlineInstallMetadata.FormatSize(smallTask.DownloadedBytes) == "1 KiB" &&
            OnlineInstallMetadata.FormatSize(smallTask.TotalBytes) == "4 KiB" &&
            OnlineInstallMetadata.FormatSize(0) == "0 B" &&
            OnlineInstallMetadata.FormatSize(1023) == "1023 B" &&
            OnlineInstallMetadata.FormatSize(1024L * 1024 * 1024) == "1 GiB",
            "Small paused download retains 25 percent and displays 1 KiB / 4 KiB after reopening");
        reopened.Resume(small);
        await State(reopened, small, OnlineInstallState.Installed);
        check(fixture.Requests.Any(request => request.Slug == "small" && request.Payload &&
                request.Range == $"bytes={SmallCut}-" && request.IfRange == ETag) &&
            (await File.ReadAllBytesAsync(GameFile(root, "small"))).SequenceEqual(SmallPayload),
            "Small download resumes with Range/If-Range and publishes exactly 4 KiB");

        Guid cancel = restarted.Enqueue(Item("cancel"));
        await Until(() => restarted.Snapshot().Any(task => task.Id == cancel && task.DownloadedBytes >= Cut), "cancel partial bytes");
        restarted.Cancel(cancel);
        await State(restarted, cancel, OnlineInstallState.Canceled);
        check(!File.Exists(GameFile(root, "cancel")) && !Directory.Exists(PayloadDirectory(root, cancel)),
            "Cancel removes retained payload without publishing a game");

        Guid badHash = restarted.Enqueue(Item("bad"));
        await State(restarted, badHash, OnlineInstallState.Failed);
        check(!File.Exists(GameFile(root, "bad")) &&
            restarted.Snapshot().Single(task => task.Id == badHash).Error?.Contains("SHA-256 mismatch") == true,
            "Incorrect SHA-256 is rejected without publication");
        check(!restarted.Snapshot().Single(task => task.Id == badHash).FailedAtLowSpeed,
            "An integrity failure is not classified as low speed");

        string guardedRoot = Path.Combine(root, "guarded");
        bool busy = true;
        bool heldUntilPublished = false;
        var guarded = new OnlineInstallQueue(guardedRoot, http, 1, fixture.Url,
            acquireMutationLock: (target, _) =>
            {
                if (busy)
                    throw new InvalidOperationException("Instance is running.");
                return new ReleaseAction(() => heldUntilPublished = File.Exists(Path.Combine(target, "game.ain")));
            },
            stageOnlineIdentity: (staging, _, game) =>
                File.WriteAllText(Path.Combine(staging, "identity.test"), "Online:" + game.Slug));
        guarded.Start();
        Guid guardedId = guarded.Enqueue(Item("guarded"));
        await State(guarded, guardedId, OnlineInstallState.Failed);
        check(!File.Exists(GameFile(guardedRoot, "guarded")), "A denied mutation guard prevents publication");
        busy = false;
        guarded.Resume(guardedId);
        await State(guarded, guardedId, OnlineInstallState.Installed);
        check(heldUntilPublished && File.ReadAllText(Path.Combine(
            Path.GetDirectoryName(GameFile(guardedRoot, "guarded"))!, "identity.test")) == "Online:guarded" &&
            fixture.Requests.Count(r => r.Slug == "guarded" && r.Payload) == 1,
            "Retry reuses the verified payload, publishes staged identity, and retains the guard through publication");

        Guid concurrency = restarted.Enqueue(Item("parallel"));
        await Until(() => fixture.ParallelRequests == 1, "first parallel file");
        await Task.Delay(150);
        check(fixture.ParallelRequests == 1, "Download limit of one blocks other payload requests");
        restarted.SetConcurrency(2);
        await Until(() => fixture.ParallelRequests == 2, "second parallel file");
        await Task.Delay(150);
        check(fixture.ParallelRequests == 2, "Increasing the download limit permits only the newly available slot");
        fixture.ReleaseParallel();
        await State(restarted, concurrency, OnlineInstallState.Installed);

        string queueRoot = Path.Combine(root, "queued");
        var sequential = new OnlineInstallQueue(queueRoot, http, 1, fixture.Url);
        Guid first = sequential.Enqueue(Item("queued-first"));
        Guid second = sequential.Enqueue(Item("queued-second"));
        sequential.Pause(first);
        sequential.Pause(second);
        sequential.Start();
        sequential.Resume(first);
        await Until(() => fixture.Requests.Any(r => r.Slug == "queued-first" && r.Payload), "first resumed payload");
        sequential.Resume(second);
        await Task.Delay(150);
        check(sequential.Snapshot().Single(task => task.Id == first).State == OnlineInstallState.Downloading &&
            sequential.Snapshot().Single(task => task.Id == second).State == OnlineInstallState.Queued &&
            !fixture.Requests.Any(r => r.Slug == "queued-second"),
            "At concurrency one the second resumed task remains queued without sending requests");
        sequential.Pause(second);
        await State(sequential, second, OnlineInstallState.Paused);
        fixture.ReleaseQueue();
        await State(sequential, first, OnlineInstallState.Installed);
        check(!fixture.Requests.Any(r => r.Slug == "queued-second"), "Pausing a waiting task cancels its slot waiter");
        sequential.Resume(second);
        await State(sequential, second, OnlineInstallState.Installed);

        var settings = new AppSettings { DownloadConcurrency = 2 };
        settings.Save(root);
        check(AppSettings.Load(root).DownloadConcurrency == 2, "Download concurrency persists in Windows settings");

        string crashRoot = Path.Combine(root, "crash-root");
        var start = new ProcessStartInfo(Environment.ProcessPath!) { UseShellExecute = false };
        if (Path.GetFileNameWithoutExtension(start.FileName).Equals("dotnet", StringComparison.OrdinalIgnoreCase))
            start.ArgumentList.Add(Assembly.GetExecutingAssembly().Location);
        start.ArgumentList.Add("--online-crash-worker");
        start.ArgumentList.Add(crashRoot);
        start.ArgumentList.Add(fixture.Url);
        using var worker = Process.Start(start)!;
        try
        {
            string staging = PortablePaths.GetStagingDirectory(crashRoot);
            await Until(() => Directory.EnumerateFiles(staging, "*.part", SearchOption.AllDirectories)
                .Any(file => new FileInfo(file).Length >= Cut), "worker persisted partial bytes");
        }
        finally
        {
            if (!worker.HasExited)
                worker.Kill();
            await worker.WaitForExitAsync();
        }
        check(GameLibrary.ScanGames(crashRoot).Count == 0, "A killed process leaves no incomplete installation in the library");
        var recovered = new OnlineInstallQueue(crashRoot, http, 1, fixture.Url);
        Guid crash = recovered.Snapshot().Single(task => task.Slug == "crash").Id;
        recovered.Start();
        await State(recovered, crash, OnlineInstallState.Installed);
        var crashRequests = fixture.Requests.Where(request => request.Slug == "crash" && request.Payload).ToArray();
        check(crashRequests.Length == 2 && crashRequests[1].Range == $"bytes={Cut}-" &&
            crashRequests[1].IfRange == ETag &&
            (await File.ReadAllBytesAsync(GameFile(crashRoot, "crash"))).SequenceEqual(Payload),
            "Unclean process exit auto-recovers with validated HTTP byte resume on the next launch");

        await RunSlowTransferTestsAsync(Path.Combine(root, "slow-transfers"), fixture, http, check);
        await RunReinstallSafetyAsync(Path.Combine(root, "reinstall-safety"), fixture, http, check);

        check(fixture.Requests.All(request => request.UserAgent == UserAgent && request.Encoding == "identity"),
            "Manifest and payload requests send Android's AliceHub CDN User-Agent and request identity encoding");
        Console.WriteLine("Completed Windows online HTTP fixture (retry, pause/resume, cancel, SHA-256, concurrency, process recovery).");
    }

    private static async Task RunReinstallSafetyAsync(string root, Fixture fixture, HttpClient http, Action<bool, string> check)
    {
        CheckReinstallRecovery(Path.Combine(root, "recovery"), check);
        var queue = new OnlineInstallQueue(root, http, 1, fixture.Url);
        queue.Start();
        string games = PortablePaths.GetGamesDirectory(root);
        string regular = Path.Combine(games, "unreadable-save");
        var saves = Directory.CreateDirectory(Path.Combine(regular, "SaveData"));
        string save = Path.Combine(saves.FullName, "slot07.asd");
        byte[] original = [1, 3, 5, 7];
        File.WriteAllBytes(save, original);
        File.WriteAllBytes(Path.Combine(regular, "game.ain"), original);

        Guid blocked;
        using (File.Open(save, FileMode.Open, FileAccess.Read, FileShare.None))
        {
            blocked = queue.Enqueue(Item("unreadable-save"));
            await State(queue, blocked, OnlineInstallState.Failed);
            var reloaded = new OnlineInstallQueue(root, http, 1, fixture.Url).Snapshot().Single(task => task.Id == blocked);
            check(reloaded.UnreadableExistingItem == "slot07.asd" && !reloaded.FailedAtLowSpeed &&
                File.ReadAllBytes(Path.Combine(regular, "game.ain")).SequenceEqual(original),
                "Exclusive save lock persists the specific read failure without publishing");
        }

        if (OperatingSystem.IsWindows())
        {
            var acl = saves.GetAccessControl();
            using var identity = WindowsIdentity.GetCurrent();
            var deny = new FileSystemAccessRule(identity.User!, FileSystemRights.ListDirectory, AccessControlType.Deny);
            acl.AddAccessRule(deny);
            saves.SetAccessControl(acl);
            try
            {
                queue.Resume(blocked);
                await State(queue, blocked, OnlineInstallState.Failed);
                check(queue.Snapshot().Single(task => task.Id == blocked).UnreadableExistingItem == "SaveData" &&
                    File.ReadAllBytes(Path.Combine(regular, "game.ain")).SequenceEqual(original),
                    "ACL-denied directory enumeration reports the existing folder without publishing");
            }
            finally
            {
                acl.RemoveAccessRuleSpecific(deny);
                saves.SetAccessControl(acl);
            }
        }

        queue.Resume(blocked);
        await State(queue, blocked, OnlineInstallState.Installed);
        check(queue.Snapshot().Single(task => task.Id == blocked).UnreadableExistingItem is null &&
            File.ReadAllBytes(save).SequenceEqual(original) && File.ReadAllBytes(GameFile(root, "unreadable-save")).SequenceEqual(Payload),
            "Retry after restoring save access installs the new payload and preserves the old save");

        string external = Path.Combine(root, "external", "linked-reinstall");
        Directory.CreateDirectory(external);
        File.WriteAllBytes(Path.Combine(external, "game.ain"), original);
        string linkedPath = OperatingSystem.IsWindows()
            ? (await GameImporter.ImportFolderAsync(root, external, linkWithJunction: true)).FolderPath
            : Directory.CreateSymbolicLink(Path.Combine(games, "linked-reinstall"), external).FullName;
        string activeSaveDir = GameLibrary.ResolveSaveDirectory(linkedPath, GameEngine.System4, root);
        Directory.CreateDirectory(activeSaveDir);
        string activeSave = Path.Combine(activeSaveDir, "slot07.asd");
        byte[] olderProgress = [2, 4, 6];
        File.WriteAllBytes(activeSave, olderProgress);
        var history = new SaveManagementService(root);
        var linkedGame = GameLibrary.ScanGames(root).Single(game => game.Id == "linked-reinstall");
        var linkedTarget = history.ListTargets(linkedGame).Single(target => target.IsSelected);
        var backup = await history.CreateBackupAsync(linkedTarget.Id, default);
        File.WriteAllBytes(activeSave, original);
        var link = LinkedReinstall.Inspect(linkedPath)!;
        check(queue.Snapshot().Count == 1 && GameLibrary.IsReparsePoint(linkedPath) &&
            File.ReadAllBytes(activeSave).SequenceEqual(original), "Inspecting a linked reinstall does not enqueue or change the link or saves");
        Guid linkedId = queue.Enqueue(Item("linked-reinstall"));
        await State(queue, linkedId, OnlineInstallState.Failed);
        queue.Resume(linkedId, "expired-consent");
        await State(queue, linkedId, OnlineInstallState.Failed);
        check(queue.Snapshot().Single(task => task.Id == linkedId).NeedsLinkedReinstallConfirmation &&
            !fixture.Requests.Any(r => r.Slug == "linked-reinstall" && r.Payload) &&
            GameLibrary.IsReparsePoint(linkedPath) && File.ReadAllBytes(activeSave).SequenceEqual(original),
            "Missing or stale consent blocks payload requests and leaves the link and saves untouched");
        using (File.Open(activeSave, FileMode.Open, FileAccess.Read, FileShare.None))
        {
            queue.Resume(linkedId, link.Consent);
            await State(queue, linkedId, OnlineInstallState.Failed);
            check(queue.Snapshot().Single(task => task.Id == linkedId).UnreadableExistingItem == "slot07.asd" &&
                GameLibrary.IsReparsePoint(linkedPath), "Locked linked saves prevent replacement before the link is removed");
        }
        queue.Resume(linkedId, link.Consent);
        await State(queue, linkedId, OnlineInstallState.Installed);
        var copy = GameLibrary.ScanGames(root).Single(game => game.Id == "linked-reinstall");
        check(!copy.IsLinked && File.ReadAllBytes(Path.Combine(copy.SaveDirectory!, "slot07.asd")).SequenceEqual(original) &&
            fixture.Requests.Count(r => r.Slug == "linked-reinstall" && r.Payload) == 1 &&
            File.ReadAllBytes(activeSave).SequenceEqual(original) &&
            File.ReadAllBytes(Path.Combine(external, "game.ain")).SequenceEqual(original),
            "Confirmed linked reinstall publishes a separate copy with readable saves and does not write to the external source");
        var reopened = new SaveManagementService(root);
        var destination = reopened.ListTargets(copy).Single(target => target.IsSelected);
        var retained = reopened.ListBackups(destination.Id).Single(item => item.Id.Name == backup.Id.Name);
        var restore = await reopened.PlanRestoreAsync(destination.Id, retained.Id, default);
        await reopened.ApplyAsync(restore, SaveConflictPolicy.Overwrite, default);
        check(File.ReadAllBytes(Path.Combine(destination.Directory, "slot07.asd")).SequenceEqual(olderProgress) &&
            File.ReadAllBytes(activeSave).SequenceEqual(original),
            "Restoring linked backup history after reinstall changes only the new library copy");

        var changed = new OnlineInstallQueue(root, http, 1, fixture.Url, stageOnlineIdentity: (_, target, _) =>
        {
            if (OperatingSystem.IsWindows())
                GameImporter.CreateDirectoryJunction(target, external);
            else
                Directory.CreateSymbolicLink(target, external);
        });
        changed.Start();
        Guid lateLink = changed.Enqueue(Item("link-after-download"));
        await State(changed, lateLink, OnlineInstallState.Failed);
        check(changed.Snapshot().Single(task => task.Id == lateLink).NeedsLinkedReinstallConfirmation &&
            GameLibrary.IsReparsePoint(Path.Combine(games, "link-after-download")) &&
            File.ReadAllBytes(Path.Combine(external, "game.ain")).SequenceEqual(original),
            "Publication rechecks consent if a link appears after download");
        Console.WriteLine("Completed reinstall recovery, save lock, retry and linked consent checks.");
    }

    private static void CheckReinstallRecovery(string root, Action<bool, string> check)
    {
        string staging = PortablePaths.GetStagingDirectory(root);
        string suffix = $"Mid-Swap-{Guid.NewGuid():N}";
        string online = Directory.CreateDirectory(Path.Combine(staging, $"online-{suffix}")).FullName;
        string previous = Directory.CreateDirectory(Path.Combine(staging, $"reinstall-prev-{suffix}")).FullName;
        string target = Path.Combine(root, "games", "Mid-Swap");
        File.WriteAllText(Path.Combine(online, "game.ain"), "verified");
        File.WriteAllText(Path.Combine(previous, "slot.asd"), "original");
        // Model another launcher, whose install isn't counted in this process.
        using (new FileStream(Path.Combine(staging, $".online-{suffix}.lock"),
            FileMode.CreateNew, FileAccess.ReadWrite, FileShare.None, 1, FileOptions.DeleteOnClose))
        {
            check(BinaryInstaller.RecoverInterruptedReinstalls(root) == 0 &&
                !Directory.Exists(target) && File.Exists(Path.Combine(previous, "slot.asd")) &&
                File.Exists(Path.Combine(online, "game.ain")),
                "Recovery leaves both sides of another launcher's in-progress swap alone");
        }
        check(BinaryInstaller.RecoverInterruptedReinstalls(root) == 1 &&
            File.ReadAllText(Path.Combine(target, "slot.asd")) == "original" &&
            !Directory.Exists(online) && !Directory.Exists(previous),
            "After the install lock is released, recovery restores the old game and removes orphaned staging");
    }

    private static async Task RunSlowTransferTestsAsync(string root, Fixture fixture, HttpClient http, Action<bool, string> check)
    {
        var queue = new OnlineInstallQueue(root, http, 5, fixture.Url);
        queue.Start();
        Guid resume = queue.Enqueue(Item("slow-resume"));
        Guid persistent = queue.Enqueue(Item("slow-persistent"));
        Guid cancelTrickle = queue.Enqueue(Item("slow-cancel-trickle"));
        Guid healthy = queue.Enqueue(Item("slow-healthy"));
        Task cancelBackoff = RunBackoffCancellationAsync(Path.Combine(root, "cancel-backoff"), check);

        Request[] Requests(string slug) => fixture.Requests.Where(r => r.Slug == slug && r.Payload).ToArray();
        static bool HasResumeRange(Request request) =>
            request.IfRange == ETag && request.Range is string range &&
            range.StartsWith("bytes=", StringComparison.Ordinal) && range.EndsWith('-') &&
            int.TryParse(range.AsSpan(6, range.Length - 7), out int offset) && offset > 0 && offset < Payload.Length;
        OnlineInstallTask TaskInfo(Guid id) => queue.Snapshot().Single(t => t.Id == id);

        await Until(() => TaskInfo(cancelTrickle).DownloadedBytes >= 1024, "cancelable trickle");
        queue.Cancel(cancelTrickle);
        await State(queue, cancelTrickle, OnlineInstallState.Canceled);

        await cancelBackoff;

        await Until(() => Requests("slow-resume").Length == 2, "reconnecting range request");
        long bytesBeforeReconnect = TaskInfo(resume).DownloadedBytes;
        check(TaskInfo(resume).State == OnlineInstallState.Reconnecting &&
            TaskInfo(resume).Retry is { Attempt: 1, IsLowSpeed: true, Remaining.TotalSeconds: <= 0 },
            "Status remains Reconnecting while waiting for a resumed body");
        fixture.AllowReconnectedBody();
        await Until(() => TaskInfo(resume).DownloadedBytes > bytesBeforeReconnect &&
            TaskInfo(resume).State == OnlineInstallState.Downloading && TaskInfo(resume).Retry is null,
            "retry status clears after receiving resumed bytes");
        fixture.ReleaseReconnectedRest();

        await State(queue, resume, OnlineInstallState.Installed);
        var resumed = Requests("slow-resume");
        check(resumed.Length == 2 && HasResumeRange(resumed[1]) &&
            resumed[1].Time - resumed[0].Time >= TimeSpan.FromMilliseconds(20_900) &&
            await BinaryInstaller.ComputeSha256Async(GameFile(root, "slow-resume")) == Hash,
            "Trickled payload reconnects with Range/If-Range after backoff and installs with matching SHA-256");
        if (resumed.Length == 2)
            Console.WriteLine($"Low-speed HTTP fixture: resumed via {resumed[1].Range}, SHA-256 {Hash}.");

        await State(queue, healthy, OnlineInstallState.Installed, TimeSpan.FromSeconds(50));
        check(Requests("slow-healthy").Length == 1 &&
            await BinaryInstaller.ComputeSha256Async(GameFile(root, "slow-healthy")) == Hash,
            "Sustained above-threshold throughput installs without a reconnect");

        await State(queue, persistent, OnlineInstallState.Failed, TimeSpan.FromSeconds(150));
        var retries = Requests("slow-persistent");
        check(retries.Length == 3 && retries.Skip(1).All(HasResumeRange) &&
            retries[1].Time - retries[0].Time >= TimeSpan.FromMilliseconds(20_900) &&
            retries[2].Time - retries[1].Time >= TimeSpan.FromMilliseconds(36_900) &&
            TaskInfo(persistent).Error?.Contains("stalled at low speed", StringComparison.Ordinal) == true &&
            TaskInfo(persistent).FailedAtLowSpeed &&
            TaskInfo(persistent).Retry is null &&
            !File.Exists(GameFile(root, "slow-persistent")),
            "Persistent slowness backs off and fails clearly without publication");
        var reopened = new OnlineInstallQueue(root, http, 5, fixture.Url);
        check(reopened.Snapshot().Single(task => task.Id == persistent) is
            { State: OnlineInstallState.Failed, FailedAtLowSpeed: true, Retry: null },
            "A reload retains the terminal low-speed cause but no transient retry status");
        queue.Resume(persistent);
        await State(queue, persistent, OnlineInstallState.Installed);
        var manualRetry = Requests("slow-persistent");
        check(manualRetry.Length == 4 && HasResumeRange(manualRetry[3]) && !TaskInfo(persistent).FailedAtLowSpeed &&
            await BinaryInstaller.ComputeSha256Async(GameFile(root, "slow-persistent")) == Hash,
            "Manually retrying a failed slow transfer resumes and verifies the file");
        check(!Directory.Exists(PayloadDirectory(root, cancelTrickle)) && !File.Exists(GameFile(root, "slow-cancel-trickle")) &&
            Requests("slow-cancel-trickle").Length == 1, "Cancellation during trickle removes staging and prevents reconnect");
        Console.WriteLine($"Low-speed HTTP fixture: reconnect status, failure after {retries.Length} requests, manual retry, and both cancellations verified.");
    }

    private static async Task RunBackoffCancellationAsync(string root, Action<bool, string> check)
    {
        const string slug = "slow-cancel-backoff";
        await using var fixture = new Fixture();
        using var http = new HttpClient();
        var clock = new BackoffClock();
        var queue = new OnlineInstallQueue(clock, root, http, 1, fixture.Url);
        queue.Start();
        Guid id = queue.Enqueue(Item(slug));
        string payload = PayloadDirectory(root, id);
        OnlineInstallTask Snapshot() => queue.Snapshot().Single(task => task.Id == id);
        int Requests() => fixture.Requests.Count(request => request.Slug == slug && request.Payload);

        try
        {
            TimeSpan delay = await clock.DelayStarted.Task.WaitAsync(TimeSpan.FromSeconds(30));
            var reconnecting = Snapshot();
            check(delay == TimeSpan.FromSeconds(1) && reconnecting.DownloadedBytes >= 1024 &&
                reconnecting.State == OnlineInstallState.Reconnecting &&
                reconnecting.Retry is { Attempt: 1, IsLowSpeed: true, Remaining.TotalSeconds: > 0 } &&
                Requests() == 1, "Slow transfer is between attempts when canceled");
            using (var partial = File.OpenRead(Directory.EnumerateFiles(payload, "*.part").Single()))
                check(partial.Length > 0, "Partial file handle is released during backoff");
            using var journal = JsonDocument.Parse(File.ReadAllBytes(Path.Combine(payload, "..", "task.json")));
            check(journal.RootElement.GetProperty("State").GetInt32() == (int)OnlineInstallState.Downloading &&
                !journal.RootElement.TryGetProperty("Retry", out _), "Reconnection status is not persisted");
        }
        finally
        {
            queue.Cancel(id);
        }

        await State(queue, id, OnlineInstallState.Canceled);
        check(Snapshot().Retry is null, "Cancellation clears retry status");
        check(!Directory.Exists(payload) && !File.Exists(GameFile(root, slug)) && Requests() == 1,
            "Cancellation during backoff removes staging and prevents reconnect");
    }

    private sealed class BackoffClock : TimeProvider
    {
        public TaskCompletionSource<TimeSpan> DelayStarted { get; } = new(TaskCreationOptions.RunContinuationsAsynchronously);

        public override long GetTimestamp() => 0;

        public override ITimer CreateTimer(TimerCallback callback, object? state, TimeSpan dueTime, TimeSpan period)
        {
            ITimer timer = System.CreateTimer(callback, state, Timeout.InfiniteTimeSpan, Timeout.InfiniteTimeSpan);
            DelayStarted.TrySetResult(dueTime);
            return timer;
        }
    }

    private static string GameFile(string root, string slug) =>
        Path.Combine(PortablePaths.GetGamesDirectory(root), slug, "game.ain");

    private static string PayloadDirectory(string root, Guid id) =>
        Path.Combine(PortablePaths.GetStagingDirectory(root), "download-tasks", id.ToString("N"), "payload");

    private static Task State(OnlineInstallQueue queue, Guid id, OnlineInstallState state, TimeSpan? timeout = null) =>
        Until(() =>
        {
            var task = queue.Snapshot().Single(t => t.Id == id);
            if (task.State == OnlineInstallState.Failed && state != OnlineInstallState.Failed)
                throw new InvalidOperationException($"{task.Slug}: {task.Error}");
            return task.State == state;
        }, $"task {id} reaches {state}", timeout);

    private static async Task Until(Func<bool> condition, string description, TimeSpan? wait = null)
    {
        using var timeout = new CancellationTokenSource(wait ?? TimeSpan.FromSeconds(20));
        try
        {
            while (!condition())
                await Task.Delay(20, timeout.Token);
        }
        catch (OperationCanceledException)
        {
            throw new TimeoutException($"Timed out waiting for {description}.");
        }
    }

    private sealed record Request(string Slug, bool Payload, string? Range, string? IfRange,
        string? UserAgent, string? Encoding, TimeSpan Time);

    private sealed class ReleaseAction(Action release) : IDisposable
    {
        public void Dispose() => release();
    }

    private sealed class Fixture : IAsyncDisposable
    {
        private readonly HttpListener _listener = new();
        private readonly CancellationTokenSource _stop = new();
        private readonly TaskCompletionSource _releaseParallel = new(TaskCreationOptions.RunContinuationsAsynchronously);
        private readonly TaskCompletionSource _releaseQueue = new(TaskCreationOptions.RunContinuationsAsynchronously);
        private readonly TaskCompletionSource _allowReconnectedBody = new(TaskCreationOptions.RunContinuationsAsynchronously);
        private readonly TaskCompletionSource _releaseReconnectedRest = new(TaskCreationOptions.RunContinuationsAsynchronously);
        private readonly ConcurrentDictionary<string, int> _counts = new();
        private readonly ConcurrentBag<Task> _handlers = [];
        private readonly Stopwatch _clock = Stopwatch.StartNew();
        private readonly Task _loop;

        public ConcurrentQueue<Request> Requests { get; } = new();
        public int ParallelRequests => _counts.GetValueOrDefault("parallel");
        public string Url { get; }

        public Fixture()
        {
            var probe = new TcpListener(IPAddress.Loopback, 0);
            probe.Start();
            int port = ((IPEndPoint)probe.LocalEndpoint).Port;
            probe.Stop();
            Url = $"http://127.0.0.1:{port}/";
            _listener.Prefixes.Add(Url);
            _listener.Start();
            _loop = ListenAsync();
        }

        public void ReleaseParallel() => _releaseParallel.TrySetResult();

        public void ReleaseQueue() => _releaseQueue.TrySetResult();

        public void AllowReconnectedBody() => _allowReconnectedBody.TrySetResult();

        public void ReleaseReconnectedRest() => _releaseReconnectedRest.TrySetResult();

        private async Task ListenAsync()
        {
            try
            {
                while (!_stop.IsCancellationRequested)
                    _handlers.Add(ServeAsync(await _listener.GetContextAsync()));
            }
            catch (HttpListenerException) when (_stop.IsCancellationRequested) { }
            catch (ObjectDisposedException) when (_stop.IsCancellationRequested) { }
        }

        private async Task ServeAsync(HttpListenerContext context)
        {
            var req = context.Request;
            var res = context.Response;
            string[] parts = req.Url!.AbsolutePath.Trim('/').Split('/');
            string slug = parts[0];
            bool isPayload = parts[1] == "files";
            string? range = req.Headers["Range"];
            string? ifRange = req.Headers["If-Range"];
            var payload = slug == "small" ? SmallPayload : Payload;
            string hash = slug == "small" ? SmallHash : Hash;
            int cut = slug == "small" ? SmallCut : Cut;
            Requests.Enqueue(new Request(slug, isPayload, range, ifRange, req.UserAgent, req.Headers["Accept-Encoding"], _clock.Elapsed));
            try
            {
                if (!isPayload)
                {
                    string[] paths = slug switch
                    {
                        "parallel" => ["game.ain", "a.bin", "b.bin"],
                        "kichikuou" => ["KichikuRanceSA.ALD", "KichikuRanceGA.ald"],
                        _ => ["game.ain"],
                    };
                    byte[] json = JsonSerializer.SerializeToUtf8Bytes(new
                    {
                        version = "1.2.3", baseName = slug == "kichikuou" ? "KichikuRance" : slug,
                        totalBytes = payload.Length * paths.Length,
                        files = paths.Select(path => new { path, size = payload.Length, sha256 = slug == "bad" ? new string('0', 64) : hash }),
                    });
                    res.StatusCode = 200;
                    res.ContentLength64 = json.Length;
                    await res.OutputStream.WriteAsync(json, _stop.Token);
                    return;
                }

                int count = _counts.AddOrUpdate(slug, 1, (_, old) => old + 1);
                if (slug == "retry" && count <= 2)
                {
                    res.StatusCode = count == 1 ? 429 : 503;
                    res.AddHeader("Retry-After", count == 1 ? "1" : "0");
                    return;
                }
                if (slug == "parallel")
                    await _releaseParallel.Task.WaitAsync(_stop.Token);
                if (slug == "queued-first")
                    await _releaseQueue.Task.WaitAsync(_stop.Token);

                int offset = slug != "pause" && ifRange == ETag && range == $"bytes={cut}-" ? cut : 0;
                if (slug.StartsWith("slow-", StringComparison.Ordinal) && ifRange == ETag &&
                    range is not null && range.StartsWith("bytes=", StringComparison.Ordinal) && range.EndsWith('-') &&
                    int.TryParse(range.AsSpan(6, range.Length - 7), out int parsed) && parsed > 0 && parsed < payload.Length)
                    offset = parsed;
                res.StatusCode = offset != 0 ? 206 : 200;
                res.AddHeader("ETag", slug == "pause" && count > 1 ? "\"fixture-v2\"" : ETag);
                if (offset != 0)
                    res.AddHeader("Content-Range", $"bytes {offset}-{payload.Length - 1}/{payload.Length}");
                res.ContentLength64 = payload.Length - offset;

                if ((slug == "retry" && count == 3) || (slug is "pause" or "cancel" or "crash" or "small" && count == 1))
                {
                    await res.OutputStream.WriteAsync(payload.AsMemory(0, cut), _stop.Token);
                    await res.OutputStream.FlushAsync(_stop.Token);
                    if (slug == "retry")
                    {
                        await Task.Delay(200, _stop.Token);
                        res.Abort();
                    }
                    else
                        await Task.Delay(Timeout.InfiniteTimeSpan, _stop.Token);
                    return;
                }
                if (slug == "slow-resume" && count == 2)
                {
                    await _allowReconnectedBody.Task.WaitAsync(_stop.Token);
                    await res.OutputStream.WriteAsync(payload.AsMemory(offset, Cut), _stop.Token);
                    await res.OutputStream.FlushAsync(_stop.Token);
                    await _releaseReconnectedRest.Task.WaitAsync(_stop.Token);
                    offset += Cut;
                }
                else if (slug.StartsWith("slow-", StringComparison.Ordinal) && count <= (slug == "slow-persistent" ? 3 : 1))
                {
                    bool healthy = slug == "slow-healthy";
                    int chunk = healthy ? 8192 : 512;
                    for (int pos = offset; pos < payload.Length; pos += chunk)
                    {
                        await res.OutputStream.WriteAsync(payload.AsMemory(pos, Math.Min(chunk, payload.Length - pos)), _stop.Token);
                        await res.OutputStream.FlushAsync(_stop.Token);
                        await Task.Delay(healthy ? 300 : 150, _stop.Token);
                    }
                    return;
                }
                await res.OutputStream.WriteAsync(payload.AsMemory(offset), _stop.Token);
            }
            catch (Exception ex) when (ex is HttpListenerException or IOException or ObjectDisposedException or OperationCanceledException)
            {
                try { res.Abort(); }
                catch (ObjectDisposedException) { }
            }
            finally
            {
                try { res.Close(); }
                catch (Exception ex) when (ex is HttpListenerException or InvalidOperationException) { }
            }
        }

        public async ValueTask DisposeAsync()
        {
            _stop.Cancel();
            _listener.Close();
            await _loop;
            await Task.WhenAll(_handlers);
            _stop.Dispose();
        }
    }
}
