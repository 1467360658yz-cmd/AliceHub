using System.Collections.Concurrent;
using System.Drawing;
using System.Text;
using System.Text.Json;
using AliceHub.Core;

internal static class RuntimeControlChecks
{
    internal static void Run(string root, Action<bool, string> check)
    {
        string path = Path.Combine(root, "control-prefs.json");
        check(!RuntimeControlPreferences.LoadFromPath(path).FloatingControlsEnabled,
            "A new instance leaves the runtime window closed");
        File.WriteAllText(path, """{"gameSpeedPercent":150}""");
        var prefs = RuntimeControlPreferences.LoadFromPath(path);
        check(!prefs.FloatingControlsEnabled && prefs.GameSpeedPercent == 150,
            "Older preferences without an auto-open setting keep their speed and default to closed");
        prefs.FloatingControlsEnabled = true;
        prefs.SaveToPath(path);
        check(RuntimeControlPreferences.LoadFromPath(path).FloatingControlsEnabled,
            "An existing auto-open selection is preserved");
        File.WriteAllText(path, "{");
        check(!RuntimeControlPreferences.LoadFromPath(path).FloatingControlsEnabled,
            "Corrupt preferences do not cause a window to open");

        var desktop = new Rectangle(0, 0, 1920, 1032);
        check(RuntimeControlLayout.Fit(desktop, 120, 88, 96, compact: false) == new Rectangle(120, 88, 480, 720),
            "The expanded window keeps an in-bounds saved position at 100%");
        check(RuntimeControlLayout.Fit(desktop, 1768, 55, 144, compact: false) == new Rectangle(1200, 0, 720, 1032),
            "At 150% a previously clipped window fits above the taskbar");
        var leftDisplay = new Rectangle(-1920, 40, 1920, 1040);
        check(RuntimeControlLayout.Fit(leftDisplay, -810, 900, 192, compact: true) == new Rectangle(-810, 808, 800, 272),
            "Compact mode scales and keeps signed secondary-display coordinates");
        check(RuntimeControlLayout.Fit(leftDisplay, -810, 808, 192, compact: false) == new Rectangle(-960, 40, 960, 1040),
            "Expanding near the bottom edge stays on the same display");

        RunAudioMixerAndQuickSaveChecksAsync(root, check).GetAwaiter().GetResult();
    }

    private static async Task RunAudioMixerAndQuickSaveChecksAsync(string root, Action<bool, string> check)
    {
        string ipcDir = Path.Combine(root, "runtime-control-mixer-quicksave");
        Directory.CreateDirectory(ipcDir);

        int simMaster = 100;
        int simBgm = 100;
        int simSe = 100;
        int simVoice = 100;
        int simMuteMask = 0;
        bool simSlot3Exists = false;
        long simSlot3Timestamp = 0;
        string? simSlot3Thumb = null;
        bool simulateUnsupported = false;
        bool simulateTopLevelError = false;
        int quickLoadDelayMs = 0;

        var observedTtlByOp = new ConcurrentDictionary<string, double>(StringComparer.Ordinal);
        int lastReceivedMaster = -1;
        int lastReceivedBgm = -1;
        int lastReceivedSe = -1;
        int lastReceivedVoice = -1;
        int lastReceivedMute = -1;

        string BuildMixerJson() => JsonSerializer.Serialize(new
        {
            supported = true,
            initialized = true,
            hasVoice = true,
            master = simMaster,
            bgm = simBgm,
            se = simSe,
            voice = simVoice,
            muteMask = simMuteMask,
        });

        string BuildQuickSaveListJson()
        {
            var slots = new object[]
            {
                new
                {
                    slot = 1,
                    exists = true,
                    compatible = true,
                    timestampMs = 1700000000000L,
                    sizeBytes = 12345L,
                    thumbnailPath = @"C:\saves\qs1.png",
                },
                new
                {
                    slot = 2,
                    exists = true,
                    compatible = false,
                    timestampMs = 1700000005000L,
                    sizeBytes = 23456L,
                },
                simSlot3Exists
                    ? (object)new
                    {
                        slot = 3,
                        exists = true,
                        compatible = true,
                        timestampMs = simSlot3Timestamp,
                        sizeBytes = 4096L,
                        thumbnailPath = simSlot3Thumb,
                    }
                    : new
                    {
                        slot = 3,
                        exists = false,
                        compatible = false,
                        timestampMs = 0L,
                    },
                new
                {
                    slot = 4,
                    exists = false,
                    compatible = false,
                    timestampMs = 0L,
                },
            };
            return JsonSerializer.Serialize(new
            {
                supported = true,
                maxSlots = 4,
                ainSig = "0123456789abcdef",
                slots,
            });
        }

        using var cts = new CancellationTokenSource(TimeSpan.FromSeconds(15));
        string reqPath = Path.Combine(ipcDir, RuntimeControlClient.RequestFileName);
        string respPath = Path.Combine(ipcDir, RuntimeControlClient.ResponseFileName);

        var workerTask = Task.Run(async () =>
        {
            string? lastId = null;
            while (!cts.IsCancellationRequested)
            {
                if (File.Exists(reqPath))
                {
                    try
                    {
                        string raw;
                        using (var fs = new FileStream(reqPath, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete))
                        using (var sr = new StreamReader(fs, Encoding.UTF8))
                            raw = sr.ReadToEnd();

                        using var doc = JsonDocument.Parse(raw);
                        var r = doc.RootElement;
                        string id = r.GetProperty("id").GetString() ?? string.Empty;
                        string op = r.GetProperty("op").GetString() ?? string.Empty;
                        if (!string.IsNullOrEmpty(id) && id != lastId)
                        {
                            lastId = id;
                            if (r.TryGetProperty("expires", out var expProp) && expProp.TryGetDouble(out double expires))
                            {
                                double nowSec = DateTimeOffset.UtcNow.ToUnixTimeMilliseconds() / 1000.0;
                                observedTtlByOp[op] = expires - nowSec;
                            }

                            object reply;
                            if (Volatile.Read(ref simulateTopLevelError))
                            {
                                reply = new { id, error = "Request expired" };
                            }
                            else if (Volatile.Read(ref simulateUnsupported))
                            {
                                reply = op switch
                                {
                                    "getAudioMixer" => new { id, json = """{"supported":false}""" },
                                    "setAudioMixer" => new { id, value = false, json = """{"supported":false}""" },
                                    "quicksaveList" => new { id, json = """{"supported":false,"maxSlots":0,"slots":[]}""" },
                                    "quicksaveSave" or "quicksaveLoad" or "quicksaveDelete" => new { id, json = """{"ok":false,"error":"unsupported"}""" },
                                    _ => new { id, error = "Unsupported operation" },
                                };
                            }
                            else
                            {
                                switch (op)
                                {
                                    case "getAudioMixer":
                                        reply = new { id, json = BuildMixerJson() };
                                        break;
                                    case "setAudioMixer":
                                        simMaster = r.GetProperty("master").GetInt32();
                                        simBgm = r.GetProperty("bgm").GetInt32();
                                        simSe = r.GetProperty("se").GetInt32();
                                        simVoice = r.GetProperty("voice").GetInt32();
                                        simMuteMask = r.GetProperty("muteMask").GetInt32();
                                        Volatile.Write(ref lastReceivedMaster, simMaster);
                                        Volatile.Write(ref lastReceivedBgm, simBgm);
                                        Volatile.Write(ref lastReceivedSe, simSe);
                                        Volatile.Write(ref lastReceivedVoice, simVoice);
                                        Volatile.Write(ref lastReceivedMute, simMuteMask);
                                        reply = new { id, value = true, json = BuildMixerJson() };
                                        break;
                                    case "quicksaveList":
                                        reply = new { id, json = BuildQuickSaveListJson() };
                                        break;
                                    case "quicksaveSave":
                                    {
                                        int slot = r.GetProperty("slot").GetInt32();
                                        if (slot == 3)
                                        {
                                            simSlot3Exists = true;
                                            simSlot3Timestamp = 1700000010000L;
                                            simSlot3Thumb = @"C:\saves\qs3.png";
                                            reply = new
                                            {
                                                id,
                                                json = JsonSerializer.Serialize(new
                                                {
                                                    ok = true,
                                                    slot = 3,
                                                    timestampMs = simSlot3Timestamp,
                                                    thumbnailPath = simSlot3Thumb,
                                                }),
                                            };
                                        }
                                        else
                                        {
                                            reply = new
                                            {
                                                id,
                                                json = JsonSerializer.Serialize(new
                                                {
                                                    ok = false,
                                                    slot,
                                                    error = "movie_playing",
                                                }),
                                            };
                                        }
                                        break;
                                    }
                                    case "quicksaveLoad":
                                    {
                                        int delay = Volatile.Read(ref quickLoadDelayMs);
                                        if (delay > 0)
                                            await Task.Delay(delay, cts.Token);
                                        int slot = r.GetProperty("slot").GetInt32();
                                        reply = slot == 1
                                            ? new { id, json = JsonSerializer.Serialize(new { ok = true, slot = 1 }) }
                                            : new { id, json = JsonSerializer.Serialize(new { ok = false, slot, error = "ain_mismatch" }) };
                                        break;
                                    }
                                    case "quicksaveDelete":
                                    {
                                        int slot = r.GetProperty("slot").GetInt32();
                                        if (slot == 3)
                                        {
                                            simSlot3Exists = false;
                                            simSlot3Timestamp = 0;
                                            simSlot3Thumb = null;
                                            reply = new { id, json = JsonSerializer.Serialize(new { ok = true, slot = 3 }) };
                                        }
                                        else
                                        {
                                            reply = new { id, json = JsonSerializer.Serialize(new { ok = false, slot, error = "invalid_slot" }) };
                                        }
                                        break;
                                    }
                                    default:
                                        reply = new { id, error = "Unsupported operation" };
                                        break;
                                }
                            }

                            string respJson = JsonSerializer.Serialize(reply);
                            WriteResponseAtomic(respPath, respJson);
                        }
                    }
                    catch (OperationCanceledException)
                    {
                        break;
                    }
                    catch
                    {
                        // Retry on concurrent write.
                    }
                }
                try { await Task.Delay(10, cts.Token); } catch (OperationCanceledException) { break; }
            }
        });

        try
        {
            using (var client = new RuntimeControlClient(ipcDir, TimeSpan.FromSeconds(2)))
            {
                var mixer = await client.GetAudioMixerAsync();
                check(mixer is not null &&
                      mixer.Supported &&
                      mixer.Initialized &&
                      mixer.HasVoice &&
                      mixer.Master == 100 &&
                      mixer.Bgm == 100 &&
                      mixer.Se == 100 &&
                      mixer.Voice == 100 &&
                      mixer.MuteMask == 0,
                    "RuntimeControlClient.GetAudioMixerAsync parses mixer state");

                check(observedTtlByOp.TryGetValue("getAudioMixer", out double mixerTtl) &&
                      mixerTtl is >= 0.5 and <= 5.0,
                    "Normal IPC requests keep the default client TTL");

                int muteBits = AudioMixerState.MuteBgm | AudioMixerState.MuteVoice;
                var updatedMixer = await client.SetAudioMixerAsync(135, 75, 160, 190, muteBits);
                check(updatedMixer is not null &&
                      updatedMixer.Supported &&
                      updatedMixer.Master == 135 &&
                      updatedMixer.Bgm == 75 &&
                      updatedMixer.Se == 160 &&
                      updatedMixer.Voice == 190 &&
                      updatedMixer.MuteMask == muteBits &&
                      updatedMixer.IsMuted(AudioMixerState.MuteBgm) &&
                      updatedMixer.IsMuted(AudioMixerState.MuteVoice) &&
                      !updatedMixer.IsMuted(AudioMixerState.MuteMaster),
                    "RuntimeControlClient.SetAudioMixerAsync updates channels and mute mask");

                var clampedMixer = await client.SetAudioMixerAsync(999, -20, 350, 250, 0xFF);
                check(clampedMixer is not null &&
                      Volatile.Read(ref lastReceivedMaster) == 150 &&
                      Volatile.Read(ref lastReceivedBgm) == 0 &&
                      Volatile.Read(ref lastReceivedSe) == 200 &&
                      Volatile.Read(ref lastReceivedVoice) == 200 &&
                      Volatile.Read(ref lastReceivedMute) == AudioMixerState.MuteAllMask &&
                      clampedMixer.Master == 150 &&
                      clampedMixer.Bgm == 0 &&
                      clampedMixer.Se == 200 &&
                      clampedMixer.Voice == 200 &&
                      clampedMixer.MuteMask == AudioMixerState.MuteAllMask,
                    "RuntimeControlClient.SetAudioMixerAsync clamps out-of-range volumes and mute bits");

                var resetMixer = await client.SetAudioMixerAsync(100, 100, 100, 100, 0);
                check(resetMixer is not null &&
                      resetMixer.Master == 100 &&
                      resetMixer.Bgm == 100 &&
                      resetMixer.Se == 100 &&
                      resetMixer.Voice == 100 &&
                      resetMixer.MuteMask == 0,
                    "RuntimeControlClient.SetAudioMixerAsync resets mixer to defaults");

                var qsList = await client.GetQuickSaveListAsync();
                check(qsList is not null &&
                      qsList.Supported &&
                      qsList.MaxSlots == 4 &&
                      qsList.AinSignature == "0123456789abcdef" &&
                      qsList.Slots.Count == 4 &&
                      qsList.Slots[0] == new QuickSaveSlotInfo(1, true, true, 1700000000000L, 12345L, @"C:\saves\qs1.png") &&
                      qsList.Slots[1] == new QuickSaveSlotInfo(2, true, false, 1700000005000L, 23456L, null) &&
                      qsList.Slots[2] == new QuickSaveSlotInfo(3, false, false, 0L, 0L, null),
                    "RuntimeControlClient.GetQuickSaveListAsync parses compatible, incompatible, and empty slots");

                var saveOk = await client.QuickSaveAsync(3);
                check(saveOk is not null &&
                      saveOk.Ok &&
                      saveOk.Slot == 3 &&
                      saveOk.TimestampMs == 1700000010000L &&
                      saveOk.ThumbnailPath == @"C:\saves\qs3.png" &&
                      saveOk.Error is null,
                    "RuntimeControlClient.QuickSaveAsync saves slot and parses result metadata");

                check(observedTtlByOp.TryGetValue("quicksaveSave", out double saveTtl) &&
                      saveTtl is >= 9.5 and <= 14.5,
                    "RuntimeControlClient.QuickSaveAsync uses a 12-second request expires TTL");

                var saveErr = await client.QuickSaveAsync(4);
                check(saveErr is not null &&
                      !saveErr.Ok &&
                      saveErr.Slot == 4 &&
                      saveErr.Error == "movie_playing",
                    "RuntimeControlClient.QuickSaveAsync propagates engine error codes");

                var loadOk = await client.QuickLoadAsync(1);
                check(loadOk is not null &&
                      loadOk.Ok &&
                      loadOk.Slot == 1 &&
                      loadOk.Error is null,
                    "RuntimeControlClient.QuickLoadAsync loads a compatible slot");

                check(observedTtlByOp.TryGetValue("quicksaveLoad", out double loadTtl) &&
                      loadTtl is >= 9.5 and <= 14.5,
                    "RuntimeControlClient.QuickLoadAsync uses a 12-second request expires TTL");

                var loadErr = await client.QuickLoadAsync(2);
                check(loadErr is not null &&
                      !loadErr.Ok &&
                      loadErr.Slot == 2 &&
                      loadErr.Error == "ain_mismatch",
                    "RuntimeControlClient.QuickLoadAsync propagates incompatibility errors");

                var deleteOk = await client.DeleteQuickSaveAsync(3);
                var afterDeleteList = await client.GetQuickSaveListAsync();
                check(deleteOk is not null &&
                      deleteOk.Ok &&
                      deleteOk.Slot == 3 &&
                      deleteOk.Error is null &&
                      afterDeleteList is not null &&
                      !afterDeleteList.Slots[2].Exists,
                    "RuntimeControlClient.DeleteQuickSaveAsync removes the slot cleanly");

                var deleteErr = await client.DeleteQuickSaveAsync(99);
                check(deleteErr is not null &&
                      !deleteErr.Ok &&
                      deleteErr.Slot == 99 &&
                      deleteErr.Error == "invalid_slot",
                    "RuntimeControlClient.DeleteQuickSaveAsync propagates invalid slot errors");

                Volatile.Write(ref simulateUnsupported, true);
                var unsupMixer = await client.GetAudioMixerAsync();
                var unsupList = await client.GetQuickSaveListAsync();
                var unsupSave = await client.QuickSaveAsync(1);
                check(unsupMixer is not null && !unsupMixer.Supported &&
                      unsupList is not null && !unsupList.Supported && unsupList.MaxSlots == 0 && unsupList.Slots.Count == 0 &&
                      unsupSave is not null && !unsupSave.Ok && unsupSave.Error == "unsupported",
                    "Unsupported engine responses decode cleanly without errors");
                Volatile.Write(ref simulateUnsupported, false);

                Volatile.Write(ref simulateTopLevelError, true);
                check(await client.GetAudioMixerAsync() is null &&
                      await client.QuickSaveAsync(1) is null,
                    "Top-level mailbox errors return null");
                Volatile.Write(ref simulateTopLevelError, false);
            }

            // Verify 12s timeoutOverride extends the polling deadline beyond a short default client timeout.
            Volatile.Write(ref quickLoadDelayMs, 450);
            using (var shortTimeoutClient = new RuntimeControlClient(ipcDir, TimeSpan.FromMilliseconds(250)))
            {
                var delayedLoad = await shortTimeoutClient.QuickLoadAsync(1);
                check(delayedLoad is not null && delayedLoad.Ok && delayedLoad.Slot == 1,
                    "RuntimeControlClient.QuickLoadAsync extends polling deadline beyond default timeout");
            }
            Volatile.Write(ref quickLoadDelayMs, 0);
        }
        finally
        {
            cts.Cancel();
            try { await workerTask; } catch { }
        }
    }

    private static void WriteResponseAtomic(string targetPath, string content)
    {
        string tmpPath = $"{targetPath}.test.tmp";
        byte[] bytes = Encoding.UTF8.GetBytes(content);
        using (var fs = new FileStream(tmpPath, FileMode.Create, FileAccess.Write, FileShare.ReadWrite | FileShare.Delete))
        {
            fs.Write(bytes, 0, bytes.Length);
            fs.Flush();
        }
        for (int attempt = 0; attempt < 5; attempt++)
        {
            try
            {
                File.Move(tmpPath, targetPath, overwrite: true);
                return;
            }
            catch (IOException) when (attempt < 4)
            {
                Thread.Sleep(5);
            }
        }
        try { File.Delete(tmpPath); } catch { }
    }
}
