using System.Diagnostics;
using AliceHub.Core;

internal static class System4GraphicsChecks
{
    internal static async Task<int> RunFixtureAsync(string mode)
    {
        if (Environment.GetEnvironmentVariable("ALICEHUB_RUNTIME_IPC_DIR") is not null)
            return 2;
        if (mode == "timeout")
            await Task.Delay(TimeSpan.FromSeconds(30));
        if (mode == "unsupported")
        {
            Console.WriteLine("ALICEHUB_GL_FAILED\nGDI Generic\n1.1.0");
            Console.Error.WriteLine("Required OpenGL features are unavailable.");
            return 1;
        }
        if (mode != "old-engine")
            Console.WriteLine("ALICEHUB_GL_OK");
        return mode == "crash" ? 1 : 0;
    }

    internal static async Task RunAsync(string root, string? packagedAppDir, Action<bool, string> check)
    {
        foreach (string mode in new[] { "success", "unsupported", "old-engine", "crash", "timeout" })
        {
            var start = new ProcessStartInfo(Environment.ProcessPath!);
            if (Path.GetFileNameWithoutExtension(start.FileName).Equals("dotnet", StringComparison.OrdinalIgnoreCase))
                start.ArgumentList.Add(typeof(System4GraphicsChecks).Assembly.Location);
            start.ArgumentList.Add("--graphics-fixture");
            start.ArgumentList.Add(mode);
            start.Environment["ALICEHUB_RUNTIME_IPC_DIR"] = root;
            try
            {
                await System4GraphicsProbe.RunProbeAsync(start, TimeSpan.FromSeconds(mode == "timeout" ? 0.3 : 15));
                check(mode == "success", $"Only a successful graphics probe permits launching ({mode})");
            }
            catch (System4GraphicsException ex)
            {
                check(mode != "success", $"Failed graphics probe blocks launching ({mode})");
                if (mode == "unsupported")
                {
                    var messages = new[] { "zh", "en", "ja" }.Select(ex.GetLocalizedMessage).ToArray();
                    check(messages.Distinct().Count() == 3 && messages.All(m =>
                        m.Contains("OpenGL 3.1") && m.Contains("GDI Generic") && m.Contains("1.1.0")),
                        "Localized errors include the renderer, version and OpenGL requirement");
                }
            }
        }

        string directory = RuntimeInstanceIdentity.CreateLaunchIpcDirectory(root, "graphics-check");
        var game = new GameEntry { Id = "test", Title = "test", FolderPath = root, Engine = GameEngine.System4 };
        using var session = new RuntimeGameSession("graphics-check", "test", game, root, directory, "", new(), null);
        Task wait = System4GraphicsProbe.WaitForGraphicsAsync(session);
        check(!wait.IsCompleted, "A live process alone does not signal graphics readiness");
        File.WriteAllText(Path.Combine(directory, "graphics.ready"), "1");
        await wait.WaitAsync(TimeSpan.FromSeconds(5));
        session.Dispose();
        try
        {
            await System4GraphicsProbe.WaitForGraphicsAsync(session);
            check(false, "An exited session cannot report successful initialization");
        }
        catch (System4GraphicsException ex)
        {
            check(ex.GetLocalizedMessage("en").Contains("exited"), "Exit during graphics initialization is reported");
        }

        // Exercise the packaged engine even on a Windows runner without a GPU.
        if (packagedAppDir is not null)
        {
            string engine = PortablePaths.FindEngineExecutable(GameEngine.System4, packagedAppDir)!;
            var start = new ProcessStartInfo(engine) { WorkingDirectory = Path.GetDirectoryName(engine)! };
            start.Environment["SDL_VIDEODRIVER"] = "dummy";
            try
            {
                await System4GraphicsProbe.RunProbeAsync(start, TimeSpan.FromSeconds(20));
                check(false, "SDL dummy cannot create the required OpenGL context");
            }
            catch (System4GraphicsException ex)
            {
                check(ex.GetLocalizedMessage("en").Contains("OpenGL 3.1"),
                    "The packaged engine reports the native graphics failure without starting a game");
            }
        }
    }
}
