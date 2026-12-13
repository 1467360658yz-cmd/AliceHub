namespace AliceHub.Core;

internal static class OverlayInstanceBridge
{
    public static string? GetCatalogGameId(GameEntry game) => game.CatalogGameId;

    public static IDisposable AcquireMutationLock(GameEntry game, string operation) =>
        RunningGameTracker.Shared.AcquireMutationLock(game.InstanceId, game.FolderPath, game.SaveDirectory, operation);

    public static void CheckBeforeCommit(IDisposable? mutation, GameEntry game)
    {
        if (mutation is null && RunningGameTracker.Shared.IsInstanceRunning(game.InstanceId))
            throw new GameInstanceBusyException(game.InstanceId, isRunning: true, operation: "overlay", "Close the game before modifying its files.");
    }
}
