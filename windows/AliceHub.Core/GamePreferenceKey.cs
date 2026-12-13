namespace AliceHub.Core;

public static class GamePreferenceKey
{
    public static string Get(GameEntry game, string dataRoot) =>
        GameInstanceIdentity.ResolveInstanceId(game, dataRoot);
}
