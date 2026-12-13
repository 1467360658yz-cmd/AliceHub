namespace AliceHub.Core;

public static class GamePreferenceKey
{
    public static string Get(GameEntry game, string dataRoot) =>
        !string.IsNullOrWhiteSpace(game.InstanceId)
            ? game.InstanceId
            : GameInstanceIdentity.ComputeInstanceId(game.FolderPath, dataRoot, game.IsLinked);
}
