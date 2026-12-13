using AliceHub.Core;
using Microsoft.Win32.SafeHandles;
using System.IO.Compression;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;

namespace AliceHub.Tests;

internal static class Program
{
    private const uint FSCTL_SET_SPARSE = 0x000900C4;

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool DeviceIoControl(
        SafeFileHandle hDevice,
        uint dwIoControlCode,
        IntPtr lpInBuffer,
        int nInBufferSize,
        IntPtr lpOutBuffer,
        int nOutBufferSize,
        out int lpBytesReturned,
        IntPtr lpOverlapped);

    private static int _failures;

    private static void Check(bool cond, string message)
    {
        if (!cond)
        {
            Console.Error.WriteLine($"FAIL: {message}");
            _failures++;
        }
    }

    public static async Task<int> Main(string[] args)
    {
        if (args.Length < 2)
        {
            Console.Error.WriteLine("Usage: AliceHub.Tests <isolated-temp-root> <expected-git-commit> [winui-dll-path]");
            return 2;
        }

        string tempRoot = Path.GetFullPath(args[0]);
        string expectedCommit = args[1].Trim();
        string? winuiDll = args.Length >= 3 ? args[2] : null;

        Directory.CreateDirectory(tempRoot);

        await TestBinaryInstallIntegrityAsync(tempRoot);
        TestJunctionSafeDeletion(tempRoot);
        await TestLargeFileAndZipImportAsync(tempRoot);
        TestUpdateCheck(expectedCommit, winuiDll);

        if (_failures == 0)
        {
            Console.WriteLine("ALL WINUI CORE OPS TESTS PASSED (binary install, junction delete, >2GiB file + zip import, update check)");
            return 0;
        }

        Console.Error.WriteLine($"WINUI CORE OPS TESTS FAILED: {_failures} failure(s)");
        return 1;
    }

    private static async Task TestBinaryInstallIntegrityAsync(string tempRoot)
    {
        byte[] payload =
        [
            0x00, 0x0A, 0x0A, 0x0D, 0x0A, 0x1A, 0xFF, 0x0A,
            (byte)'A', (byte)'L', (byte)'I', (byte)'C', (byte)'E', (byte)'\n',
            (byte)'B', (byte)'I', (byte)'N', (byte)'\n', 0x00, 0x1A, 0x0A,
        ];
        string expectedSha = Convert.ToHexString(SHA256.HashData(payload)).ToLowerInvariant();
        string dest = Path.Combine(tempRoot, "binary_stage", "payload.ain");

        await using (var ms = new MemoryStream(payload))
        {
            await BinaryInstaller.StageAndVerifyFileAsync(ms, dest, payload.Length, expectedSha);
        }

        byte[] written = await File.ReadAllBytesAsync(dest);
        Check(written.SequenceEqual(payload), "BinaryInstaller preserves LF/CRLF/0x1A/0x00 bytes identically");
        Check(await BinaryInstaller.ComputeSha256Async(dest) == expectedSha, "BinaryInstaller SHA-256 matches");
    }

    private static void TestJunctionSafeDeletion(string tempRoot)
    {
        if (!OperatingSystem.IsWindows())
            return;

        string target = Path.Combine(tempRoot, "external_target_game");
        string saveSub = Path.Combine(target, "SaveData");
        Directory.CreateDirectory(saveSub);
        string iniPath = Path.Combine(target, "AliceStart.ini");
        string savePath = Path.Combine(saveSub, "slot1.asd");
        byte[] iniBytes = Encoding.UTF8.GetBytes("GameName = WinUI Test\nCodeName = test.ain\n");
        byte[] saveBytes = [(byte)'S', (byte)'A', (byte)'V', (byte)'E', 0x00, 0x0A, 0x1A, 0x42];
        File.WriteAllBytes(iniPath, iniBytes);
        File.WriteAllBytes(savePath, saveBytes);

        string directLink = Path.Combine(tempRoot, "games", "linked_direct");
        Directory.CreateDirectory(Path.GetDirectoryName(directLink)!);
        GameImporter.CreateDirectoryJunction(directLink, target);
        Check(GameLibrary.IsReparsePoint(directLink), "Direct NTFS junction detected as reparse point");

        GameLibrary.SafeDeleteTree(directLink);
        Check(!Directory.Exists(directLink), "Direct NTFS junction removed");
        Check(File.Exists(iniPath) && File.ReadAllBytes(iniPath).SequenceEqual(iniBytes), "External AliceStart.ini preserved after direct junction delete");
        Check(File.Exists(savePath) && File.ReadAllBytes(savePath).SequenceEqual(saveBytes), "External SaveData/slot1.asd preserved after direct junction delete");

        string parentDir = Path.Combine(tempRoot, "parent_with_nested_junction");
        Directory.CreateDirectory(parentDir);
        File.WriteAllText(Path.Combine(parentDir, "local.txt"), "delete me");
        string nestedLink = Path.Combine(parentDir, "nested_link");
        GameImporter.CreateDirectoryJunction(nestedLink, target);

        GameLibrary.SafeDeleteTree(parentDir);
        Check(!Directory.Exists(parentDir), "Parent directory containing nested junction removed");
        Check(File.Exists(iniPath) && File.ReadAllBytes(iniPath).SequenceEqual(iniBytes), "External AliceStart.ini preserved after nested junction delete");
        Check(File.Exists(savePath) && File.ReadAllBytes(savePath).SequenceEqual(saveBytes), "External SaveData/slot1.asd preserved after nested junction delete");
    }

    private static async Task TestLargeFileAndZipImportAsync(string tempRoot)
    {
        if (OperatingSystem.IsWindows())
        {
            string sparsePath = Path.Combine(tempRoot, "large_2p2gib.bin");
            const long offset = 2_362_232_000L; // > 2.2 GiB
            byte[] magic = Encoding.ASCII.GetBytes("ALICEHUB_WINUI64");

            using (var fs = new FileStream(sparsePath, FileMode.Create, FileAccess.ReadWrite, FileShare.None))
            {
                bool sparseOk = DeviceIoControl(fs.SafeFileHandle, FSCTL_SET_SPARSE, IntPtr.Zero, 0, IntPtr.Zero, 0, out _, IntPtr.Zero);
                Check(sparseOk, "NTFS sparse file flag set");
                fs.Seek(offset, SeekOrigin.Begin);
                fs.Write(magic, 0, magic.Length);
                fs.Flush();
            }

            long expectedLen = offset + magic.Length;
            Check(new FileInfo(sparsePath).Length == expectedLen, "64-bit FileInfo.Length accurate past 2 GiB");
            using (var fs = new FileStream(sparsePath, FileMode.Open, FileAccess.Read, FileShare.Read))
            {
                fs.Seek(offset, SeekOrigin.Begin);
                byte[] buf = new byte[magic.Length];
                int n = fs.Read(buf, 0, buf.Length);
                Check(n == magic.Length && buf.SequenceEqual(magic), "64-bit FileStream.Seek/Read accurate past 2 GiB");
            }
            File.Delete(sparsePath);
        }

        // Real ZIP import into isolated dataRoot
        string dataRoot = Path.Combine(tempRoot, "isolated_data");
        string zipPath = Path.Combine(tempRoot, "synthetic_game.zip");
        byte[] ainBytes = [(byte)'V', (byte)'E', (byte)'R', (byte)'S', 0x0A, 0x00, 0x1A, 0x0A, 0x0D, 0x0A, 0xFF];
        byte[] iniBytes = Encoding.UTF8.GetBytes("GameName = Synthetic WinUI Game\nCodeName = game.ain\n");
        using (var zfs = new FileStream(zipPath, FileMode.Create, FileAccess.Write))
        using (var zip = new ZipArchive(zfs, ZipArchiveMode.Create))
        {
            using (var s = zip.CreateEntry("game.ain").Open()) s.Write(ainBytes, 0, ainBytes.Length);
            using (var s = zip.CreateEntry("AliceStart.ini").Open()) s.Write(iniBytes, 0, iniBytes.Length);
        }

        GameEntry imported = await GameImporter.ImportZipAsync(dataRoot, zipPath);
        Check(imported.Engine == GameEngine.System4, "Imported ZIP detected as System 4");
        Check(imported.Title == "Synthetic WinUI Game", "Imported ZIP title parsed from AliceStart.ini");
        byte[] extractedAin = await File.ReadAllBytesAsync(Path.Combine(imported.FolderPath, "game.ain"));
        Check(extractedAin.SequenceEqual(ainBytes), "Imported ZIP binary .ain preserved byte-for-byte");

        var scanned = GameLibrary.ScanGames(dataRoot);
        Check(scanned.Count == 1 && scanned[0].Title == "Synthetic WinUI Game", "GameLibrary.ScanGames finds imported game");
    }

    private static void TestUpdateCheck(string expectedCommit, string? winuiDll)
    {
        Check(UpdateChecker.IsValidCommitSha(expectedCommit), "Expected git commit is valid 40-char SHA");
        Check(!UpdateChecker.IsValidCommitSha("unknown"), "Rejects 'unknown' commit");

        if (!string.IsNullOrWhiteSpace(winuiDll) && File.Exists(winuiDll))
        {
            byte[] dllBytes = File.ReadAllBytes(winuiDll);
            byte[] utf16Sha = Encoding.Unicode.GetBytes(expectedCommit);
            byte[] asciiSha = Encoding.ASCII.GetBytes(expectedCommit);
            bool found = dllBytes.AsSpan().IndexOf(utf16Sha) >= 0 || dllBytes.AsSpan().IndexOf(asciiSha) >= 0;
            Check(found, $"Embedded git commit {expectedCommit} present in {Path.GetFileName(winuiDll)}");
        }

        const string sampleRelease = """
        {
          "tag_name": "abc1234",
          "html_url": "https://github.com/TomorrowX6/AliceHub/releases/tag/abc1234",
          "assets": [
            {
              "name": "AliceHub-abc1234-linux-x86_64.AppImage",
              "size": 1000,
              "browser_download_url": "https://github.com/TomorrowX6/AliceHub/releases/download/abc1234/AliceHub-abc1234-linux-x86_64.AppImage"
            },
            {
              "name": "AliceHub-abc1234-windows-x86_64.zip",
              "size": 45678901,
              "browser_download_url": "https://github.com/TomorrowX6/AliceHub/releases/download/abc1234/AliceHub-abc1234-windows-x86_64.zip"
            }
          ]
        }
        """;
        UpdateReleaseInfo? rel = UpdateChecker.ParseLatestReleaseJson(sampleRelease);
        Check(rel is not null, "Parsed latest GitHub release JSON");
        if (rel is not null)
        {
            Check(rel.TagName == "abc1234", "Parsed release tag matches");
            Check(rel.AssetName.EndsWith("windows-x86_64.zip"), "Matched Windows portable ZIP asset");
            Check(rel.SizeBytes == 45678901, "Parsed asset size matches");
            Check(UpdateChecker.BuildCompareUrl(expectedCommit, rel.TagName) is not null, "Built GitHub compare URL");
        }
        Check(UpdateChecker.IsCompareBehind("{\"status\":\"behind\"}"), "Detects behind status");
        Check(!UpdateChecker.IsCompareBehind("{\"status\":\"identical\"}"), "Detects up-to-date status");
    }
}
