using System.Text.Json;

namespace AliceHub.Core;

public sealed record OverlayRelease(int Id, string Version, string Group, bool IsPatch, string FileName,
    string Url, long? Size, string Sha256, string Notes);

public sealed record OverlayVersion(string Version, string Group = "", int ReleaseId = 0, int BaseId = 0);

public sealed record OverlayPlan(IReadOnlyList<OverlayRelease> Steps, OverlayVersion Version, bool Incremental,
    OverlayVersion? ExpectedInstalled = null);

public static class OverlayCatalog
{
    private static readonly (string Id, string[] Markers)[] Titles =
    [
        ("rance10", ["rance10.ain"]),
        ("evenicle2", ["evenicle2.ain"]),
        ("evenicle", ["evenicle.ain", "eveniclecg.afa"]),
        ("sengokurance", ["rance7.ain", "sengokurance.ain", "daisengoku.ain", "daisengokuga.ald",
            "戦国ランス.ain", "戦国ランスga.ald", "战国兰斯.ain", "战国兰斯ga.ald", "愴崙儔儞僗.ain", "愴崙儔儞僗ga.ald"]),
        ("dohnadohna", ["dohnadohna.ain", "dohnadohnacg.afa"]),
        ("haruka", ["haruka.ain", "beatbladesharuka.ain", "choukousenninharuka.ain",
            "超昂閃忍ハルカ.ain", "超昂閃忍ハルカga.ald", "ハルカ.ain",
            "超昂闪忍遥.ain", "超昂闪忍遥ga.ald", "超昂閃忍遥.ain", "挻峍慚擡僴儖僇.ain", "挻峍慚擡僴儖僇ga.ald"]),
        ("rance01", ["rance01.ain"]),
        ("rance02", ["rance02.ain", "ランス０２.ain", "ランス０２ga.ald", "儔儞僗俷俲.ain", "儔儞僗俷俲ga.ald"]),
        ("rance03", ["rance03.ain"]),
        ("rance5d", ["r5d_sa.ald"]),
        ("rance06", ["rance6.ain", "rance06.ain", "rance6.chs", "rance6ga.ald", "rance6cg.afa", "rance6dll.inc"]),
        ("rance08", ["rance8.ain", "rance08.ain", "rancequest.ain", "ランス・クエスト.ain", "ランス・クエストcg.afa",
            "儔儞僗丒僋僄僗僩.ain", "儔儞僗丒僋僄僗僩cg.afa"]),
        ("rance09", ["rance9.ain", "rance09.ain"]),
    ];

    public static string? IdentifyGame(GameEntry game)
    {
        string? catalogId = OverlayInstanceBridge.GetCatalogGameId(game);
        if (catalogId is not null)
            return Titles.Any(t => t.Id == catalogId) ? catalogId : null;
        string dir = GameLibrary.ResolveEffectiveGameDirectory(game.FolderPath);
        if (!Directory.Exists(dir))
            return null;
        var names = Directory.EnumerateFiles(dir).Select(Path.GetFileName).ToHashSet(StringComparer.OrdinalIgnoreCase);
        if (new[] { "rance6after.ain", "rance1.ain", "evenicle2rance.ain", "eveniclerance.ain", "evenicleapc.ain",
            "eveniclegaiden.ain", "eveniclegaiten.ain", "ハルカvs.ain", "疾風!?忍者大作戦.ain" }.Any(names.Contains))
            return null;
        return Titles.FirstOrDefault(title =>
            game.Engine == (title.Id == "rance5d" ? GameEngine.System35 : GameEngine.System4) &&
            title.Markers.Any(names.Contains)).Id;
    }

    public static bool HasMods(string? id) => id is "rance10" or "sengokurance" or "evenicle" or "evenicle2";

    public static bool HasUncensoredPatch(string? id) => id is not null and not "evenicle2" && Titles.Any(t => t.Id == id);

    public static bool IsTranslation(string id) => id is "evenicle" or "evenicle2";

    public static readonly IReadOnlyList<string> ArchiveExtensions =
        Array.AsReadOnly(new[] { ".zip", ".rar", ".7z", ".tar", ".tar.gz", ".tar.xz", ".tgz", ".txz" });

    internal static bool IsArchive(string name) =>
        ArchiveExtensions.Any(ext => name.EndsWith(ext, StringComparison.OrdinalIgnoreCase));

    internal static bool IsPatchFile(string name) =>
        name.Contains("uncensored", StringComparison.OrdinalIgnoreCase) &&
        (name.EndsWith(".afa", StringComparison.OrdinalIgnoreCase) || name.EndsWith(".ald", StringComparison.OrdinalIgnoreCase));

    public static async Task<IReadOnlyList<OverlayRelease>> FetchModsAsync(HttpClient http, string id, CancellationToken ct)
    {
        if (!HasMods(id))
            throw new ArgumentException("No online MOD catalog for this title.", nameof(id));
        string path = IsTranslation(id) ? "cn-patch" : "mods";
        return ParseMods(await http.GetStringAsync(BinaryInstaller.BuildPayloadUrl(id, $"{path}/index.json"), ct), id);
    }

    public static IReadOnlyList<OverlayRelease> ParseMods(string json, string id)
    {
        using var document = JsonDocument.Parse(json);
        var rows = new List<OverlayRelease>();
        foreach (var row in document.RootElement.GetProperty("releases").EnumerateArray())
        {
            string key = Field(row, "key"), file = Field(row, "fileName"), version = Field(row, "version");
            string sizeText = Field(row, "size"), sha = Field(row, "sha256"), notes = Field(row, "changelog");
            long? size = long.TryParse(sizeText, out long value) ? value : null;
            if (!IsKey(key) || !IsArchive(file) || file.Contains('/') || file.Contains('\\') || version.Length == 0 ||
                (sizeText.Length > 0 && (size is null or <= 0)) || (sha.Length > 0 && !IsSha256(sha)))
                continue;
            int fileId = int.TryParse(Field(row, "fileId"), out int parsedId) ? parsedId : 0;
            bool patch = bool.TryParse(Field(row, "isPatch"), out bool parsedPatch) ? parsedPatch :
                version.Contains("补丁") || file.Contains("补丁");
            rows.Add(new(fileId, version, Field(row, "group"), patch, file, BinaryInstaller.BuildPayloadUrl(id, key),
                size, sha, notes.Length == 0 ? Field(row, "summary") : notes));
        }
        if (rows.Count == 0)
            throw new InvalidDataException("The MOD catalog contains no valid releases.");
        return rows;
    }

    public static async Task<OverlayRelease> FetchPatchAsync(HttpClient http, string id, CancellationToken ct)
    {
        if (!HasUncensoredPatch(id))
            throw new ArgumentException("No standalone patch for this title.", nameof(id));
        string json = await http.GetStringAsync(BinaryInstaller.BuildPayloadUrl(id, "uncensored/manifest.json"), ct);
        return ParsePatch(json, id);
    }

    public static OverlayRelease ParsePatch(string json, string id)
    {
        if (json.Length > 1024 * 1024)
            throw new InvalidDataException("The standalone patch manifest is too large.");
        using var document = JsonDocument.Parse(json);
        JsonElement row = document.RootElement;
        string key = Field(row, "key"), file = Field(row, "fileName"), sha = Field(row, "sha256");
        if (Field(row, "gameId") != id || !key.StartsWith("uncensored/", StringComparison.Ordinal) || !IsKey(key) ||
            !IsPatchFile(file) || !OverlayManager.IsSafePath(file) || file.Contains('/') ||
            !IsSha256(sha) || !long.TryParse(Field(row, "size"), out long size) || size <= 0)
            throw new InvalidDataException("Invalid standalone patch manifest.");
        string version = Field(row, "version");
        return new(0, version.Length == 0 ? "1.0" : version, "", false, file, BinaryInstaller.BuildPayloadUrl(id, key),
            size, sha, Field(row, "summary"));
    }

    public static OverlayPlan? PlanLatest(IReadOnlyList<OverlayRelease> releases, string group, OverlayVersion? installed)
    {
        OverlayRelease? latest = releases.FirstOrDefault(r => SameGroup(r.Group, group));
        if (latest is null || (installed is not null && SameGroup(installed.Group, group) &&
            (Matches(latest, installed) || (latest.Id > 0 && installed.ReleaseId > latest.Id &&
                !releases.Any(r => SameGroup(r.Group, group) && Matches(r, installed))))))
            return null;
        return PlanSelected(releases, latest, installed);
    }

    public static OverlayPlan? PlanSelected(IReadOnlyList<OverlayRelease> releases, OverlayRelease target, OverlayVersion? installed)
    {
        var series = releases.Where(r => SameGroup(r.Group, target.Group)).ToList();
        int targetIndex = series.IndexOf(target);
        if (targetIndex < 0)
            return null;
        if (!target.IsPatch)
            return new([target], new(target.Version, target.Group, target.Id, target.Id), false);
        int baseIndex = series.FindIndex(targetIndex + 1, r => !r.IsPatch);
        if (baseIndex < 0)
            return null;
        var basis = series[baseIndex];
        var version = new OverlayVersion(target.Version, target.Group, target.Id, basis.Id);
        if (installed is not null && SameGroup(installed.Group, target.Group))
        {
            int installedIndex = series.FindIndex(r => Matches(r, installed));
            if (installedIndex >= 0 && installedIndex <= targetIndex)
                return null;
            if (installedIndex < 0 && target.Id > 0 && installed.ReleaseId >= target.Id)
                return null;
            if (installedIndex > targetIndex && installedIndex <= baseIndex)
                return new(series.GetRange(targetIndex, installedIndex - targetIndex).AsEnumerable().Reverse().ToArray(),
                    version, true, installed);
        }
        return new(series.GetRange(targetIndex, baseIndex - targetIndex + 1).AsEnumerable().Reverse().ToArray(), version, false);
    }

    private static bool Matches(OverlayRelease release, OverlayVersion installed) =>
        installed.ReleaseId > 0 && release.Id > 0 ? installed.ReleaseId == release.Id :
        installed.ReleaseId == 0 && installed.BaseId == 0 &&
        release.Version.Equals(installed.Version, StringComparison.OrdinalIgnoreCase);

    private static bool SameGroup(string a, string b) => a.Equals(b, StringComparison.OrdinalIgnoreCase);
    private static bool IsSha256(string value) => value.Length == 64 && value.All(char.IsAsciiHexDigit);
    private static bool IsKey(string value) => value.Split('/').All(p => p.Length > 0 && p is not "." and not ".." &&
        !p.Contains('\\') && !p.Contains(':') && !p.Any(char.IsControl));
    private static string Field(JsonElement row, string name) =>
        row.ValueKind == JsonValueKind.Object && row.TryGetProperty(name, out var value) ? value.ToString().Trim() : "";
}
