using System.Diagnostics;

namespace AliceHub.Core;

public sealed class System4GraphicsException : InvalidOperationException
{
    internal enum Failure { Unsupported, Probe, Exited, Timeout }
    private readonly Failure failure;
    private readonly string? renderer;
    private readonly string? version;

    internal System4GraphicsException(Failure failure, string diagnostic, string? renderer = null, string? version = null)
        : base(diagnostic)
    {
        this.failure = failure;
        this.renderer = renderer;
        this.version = version;
    }

    public string GetLocalizedMessage(string lang)
    {
        string details = string.Join(", ", new[] { renderer, version }.Where(s => !string.IsNullOrWhiteSpace(s)));
        string detected = details.Length == 0 ? "" : $" ({details})";
        return failure switch
        {
            Failure.Unsupported => Strings.T(lang,
                $"System 4 需要支持着色器和帧缓冲的 OpenGL 3.1 或更高版本{detected}。请更新显卡驱动，或在 engines 目录使用兼容的 64 位 Mesa。",
                $"System 4 requires OpenGL 3.1 or newer with shader and framebuffer support{detected}. Update the GPU driver or use compatible 64-bit Mesa in the engines folder.",
                $"System 4 にはシェーダーとフレームバッファに対応した OpenGL 3.1 以上が必要です{detected}。GPU ドライバーを更新するか、engines フォルダーで互換性のある 64 ビット版 Mesa を使用してください。"),
            Failure.Exited => Strings.T(lang,
                "System 4 在图形初始化完成前退出。请检查游戏文件和引擎日志。",
                "System 4 exited before graphics initialization finished. Check the game files and engine log.",
                "グラフィックスの初期化が完了する前に System 4 が終了しました。ゲームファイルとエンジンログを確認してください。"),
            Failure.Timeout => Strings.T(lang,
                "尚未收到 System 4 图形就绪信号。请检查游戏窗口，进程仍在运行。",
                "System 4 has not confirmed graphics initialization. Check the game window. The process is still running.",
                "System 4 のグラフィックス初期化を確認できません。プロセスは実行中です。ゲーム画面を確認してください。"),
            _ => Strings.T(lang,
                "无法完成 System 4 图形检查。请检查引擎文件是否完整，并确认启动器与引擎来自同一版本。",
                "System 4 graphics check failed. Check the engine files and use the launcher and engine from the same build.",
                "System 4 のグラフィックスを確認できません。エンジンのファイルを確認し、同じビルドのランチャーとエンジンを使用してください。"),
        };
    }
}

public static class System4GraphicsProbe
{
    // Run the exact engine that will launch. A WGL compatibility context in the
    // launcher can select a different driver, and a local Mesa DLL may be unusable.
    public static async Task EnsureOpenGlReadyAsync(string? executable)
    {
        if (string.IsNullOrWhiteSpace(executable))
            throw new System4GraphicsException(System4GraphicsException.Failure.Probe, "Missing xsystem4.exe.");
        var start = new ProcessStartInfo(executable) { WorkingDirectory = Path.GetDirectoryName(executable)! };
        await RunProbeAsync(start, TimeSpan.FromSeconds(30));
    }

    internal static async Task RunProbeAsync(ProcessStartInfo start, TimeSpan timeout)
    {
        start.UseShellExecute = false;
        start.CreateNoWindow = true;
        start.RedirectStandardOutput = true;
        start.RedirectStandardError = true;
        start.Environment.Remove("ALICEHUB_RUNTIME_IPC_DIR");
        start.ArgumentList.Add("--check-opengl");
        using var process = Process.Start(start) ?? throw new InvalidOperationException("Could not start xsystem4.");
        using var limit = new CancellationTokenSource(timeout);
        Task<string> output = process.StandardOutput.ReadToEndAsync(limit.Token);
        Task<string> error = process.StandardError.ReadToEndAsync(limit.Token);
        try
        {
            await process.WaitForExitAsync(limit.Token).ConfigureAwait(false);
            string[] lines = (await output.ConfigureAwait(false)).ReplaceLineEndings("\n").TrimEnd().Split('\n');
            string diagnostic = (await error.ConfigureAwait(false)).Trim();
            if (process.ExitCode == 0 && lines is ["ALICEHUB_GL_OK"])
                return;
            if (process.ExitCode != 0 && lines[0] == "ALICEHUB_GL_FAILED")
                throw new System4GraphicsException(System4GraphicsException.Failure.Unsupported, diagnostic,
                    lines.ElementAtOrDefault(1), lines.ElementAtOrDefault(2));
            throw new System4GraphicsException(System4GraphicsException.Failure.Probe,
                $"Unexpected xsystem4 graphics check result ({process.ExitCode}): {diagnostic}");
        }
        catch (OperationCanceledException)
        {
            try { process.Kill(entireProcessTree: true); }
            catch (InvalidOperationException) { }
            throw new System4GraphicsException(System4GraphicsException.Failure.Probe, "System 4 graphics check timed out.");
        }
    }

    // A successful probe cannot guarantee that graphics initialization in the
    // actual game succeeds. Wait for the per-launch signal from gfx_init.
    public static async Task WaitForGraphicsAsync(RuntimeGameSession session)
    {
        string signal = Path.Combine(session.IpcDirectory, "graphics.ready");
        var elapsed = Stopwatch.StartNew();
        while (session.IsAlive)
        {
            if (File.Exists(signal) && session.IsAlive)
                return;
            if (elapsed.Elapsed >= TimeSpan.FromMinutes(1))
                throw new System4GraphicsException(System4GraphicsException.Failure.Timeout, "No graphics.ready signal.");
            await Task.Delay(50).ConfigureAwait(false);
        }
        throw new System4GraphicsException(System4GraphicsException.Failure.Exited, "System 4 exited before gfx_init completed.");
    }
}
