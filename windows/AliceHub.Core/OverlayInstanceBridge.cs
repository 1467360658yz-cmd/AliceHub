using System.Diagnostics;
using System.Reflection;
using System.Runtime.ExceptionServices;

namespace AliceHub.Core;

// Remove this bridge after the game-library patch lands and reference its shared types directly.
internal static class OverlayInstanceBridge
{
    private static readonly Type? Tracker = typeof(GameEntry).Assembly.GetType("AliceHub.Core.RunningGameTracker");
    private static readonly PropertyInfo? InstanceId = typeof(GameEntry).GetProperty("InstanceId");
    private static readonly PropertyInfo? CatalogGameId = typeof(GameEntry).GetProperty("CatalogGameId");

    public static string? GetCatalogGameId(GameEntry game) => CatalogGameId?.GetValue(game) as string;

    public static IDisposable? AcquireMutationLock(GameEntry game, string operation)
    {
        if (Tracker is null && InstanceId is null)
        {
            RefuseRunningEngine(game);
            return null;
        }

        object shared = Tracker?.GetProperty("Shared", BindingFlags.Public | BindingFlags.Static)?.GetValue(null) ??
            throw new InvalidOperationException("The shared game tracker is unavailable.");
        string instance = InstanceId?.GetValue(game) as string ??
            throw new InvalidOperationException("The game instance identity is unavailable.");
        var method = typeof(GameEntry).Assembly.GetType("AliceHub.Core.IRunningGameTracker")?.GetMethod("AcquireMutationLock") ??
            throw new InvalidOperationException("The shared mutation lock is unavailable.");
        try
        {
            return (IDisposable)method.Invoke(shared, [instance, game.FolderPath, game.SaveDirectory, operation])!;
        }
        catch (TargetInvocationException ex) when (ex.InnerException is not null)
        {
            ExceptionDispatchInfo.Capture(ex.InnerException).Throw();
            throw;
        }
    }

    public static void CheckBeforeCommit(IDisposable? mutation, GameEntry game)
    {
        if (mutation is null)
            RefuseRunningEngine(game);
    }

    private static void RefuseRunningEngine(GameEntry game)
    {
        string? engine = game.Engine switch
        {
            GameEngine.System4 => "xsystem4",
            GameEngine.System35 => "xsystem35",
            GameEngine.System3 => "system3",
            _ => null,
        };
        if (!OperatingSystem.IsWindows() || engine is null)
            return;
        Process[] processes = Process.GetProcessesByName(engine);
        try
        {
            if (processes.Any(process => !process.HasExited))
                throw new InvalidOperationException("Close the game before modifying its files.");
        }
        finally
        {
            foreach (var process in processes)
                process.Dispose();
        }
    }
}
