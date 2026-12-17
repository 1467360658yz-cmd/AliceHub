using AliceHub.Core;

internal static class InputProfileChecks
{
    internal static void Run(string root, Action<bool, string> check)
    {
        string data = Path.Combine(root, "input-profile-checks");
        GameEntry Entry(string folder) => new()
        {
            Id = "SameTitle", Title = "SameTitle", Engine = GameEngine.System4, FolderPath = folder
        };
        var first = Entry(Path.Combine(root, "outside-a", "SameTitle"));
        var second = Entry(Path.Combine(root, "outside-b", "SameTitle"));
        InputProfiles.Reset(data, first);
        check(!InputProfiles.Load(data, first).TouchEnabled, "Touch stays disabled by default");
        check(!InputProfiles.Load(data, first).AbxyXboxLayout, "Xbox ABXY layout stays disabled by default");

        var global = new InputProfile { Deadzone = 25 };
        string defaultPayload = global.EnginePayload();
        check(defaultPayload.Split(' ').Length == 44, "Default engine payload omits optional Xbox ABXY flag");
        check(new InputProfile { Deadzone = 25, AbxyXboxLayout = true }.EnginePayload() == defaultPayload + " 1",
            "Xbox ABXY layout appends trailing 1 to engine payload");
        InputProfiles.Save(data, global);
        var custom = InputProfiles.Load(data, first);
        custom.TouchEnabled = true;
        custom.AbxyXboxLayout = true;
        custom.Sensitivity = 120;
        custom.Bindings[4] = 5;
        var old = custom.Touch[0];
        var occupied = custom.Touch[1];
        custom.MoveTouch(0, occupied.Column, occupied.Row);
        InputProfiles.Save(data, custom, first);
        var loaded = InputProfiles.Load(data, first);
        check(loaded.TouchEnabled && loaded.AbxyXboxLayout && loaded.Deadzone == 25 && loaded.Sensitivity == 120 &&
              loaded.Bindings[4] == 5 && loaded.Touch[0].Column == occupied.Column &&
              loaded.Touch[0].Row == occupied.Row && loaded.Touch[1].Column == old.Column &&
              loaded.Touch[1].Row == old.Row, "Controller mapping and swapped touch layout persist for an instance");
        check(loaded.EnginePayload().EndsWith(" 1", StringComparison.Ordinal),
            "Saved Xbox ABXY profile appends trailing 1 to engine payload");
        check(!InputProfiles.Load(data, second).TouchEnabled && InputProfiles.Load(data, second).Deadzone == 25,
            "Same-named external game inherits global controller profile, not another instance's override");
        InputProfiles.Reset(data, first);
        check(!InputProfiles.Load(data, first).TouchEnabled && InputProfiles.Load(data, first).Deadzone == 25,
            "Reset instance controller profile restores global inheritance");
    }
}
