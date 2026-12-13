using System.Text;
using System.Text.RegularExpressions;

namespace AliceHub.Core;

internal sealed class SaveImportPaths
{
    internal const string FolderMarker = ".alicehub-save-folder-layout-v1";
    private static readonly StringComparer Paths = StringComparer.OrdinalIgnoreCase;
    private static readonly Regex Scenario = new(@"^(.*)S[A-Z](_chs)?\.ald$", RegexOptions.IgnoreCase | RegexOptions.CultureInvariant);
    private static readonly Regex Slot = new(@"^(.*)(s[a-z]\.asd)$", RegexOptions.IgnoreCase | RegexOptions.CultureInvariant);
    private static readonly Regex Sleep = new(@"^[a-z]sleep\.asd$", RegexOptions.IgnoreCase | RegexOptions.CultureInvariant);
    private static readonly Regex Map = new(@"^王子_M-?\d+\.asd$", RegexOptions.IgnoreCase | RegexOptions.CultureInvariant);
    private static readonly Regex Numbered = new(@"^(?:.*[ _.-])?(?:(?:save(?:data)?|slot)[ _.-]*)?\d+$",
        RegexOptions.IgnoreCase | RegexOptions.CultureInvariant);
    private static readonly Regex NamedState = new(
        @"^(?:.*[_-])?(?:af[a-z]+|config|settings?|system(?:data)?|sys|common(?:system)?(?:data)?|global(?:save)?(?:data)?|collection|extra|progress|volume|msgskip(?:flag)?)$",
        RegexOptions.IgnoreCase | RegexOptions.CultureInvariant);
    private readonly GameEngine engine;
    private readonly string? prefix;
    private readonly string? configured;

    static SaveImportPaths() => Encoding.RegisterProvider(CodePagesEncodingProvider.Instance);

    internal SaveImportPaths(GameEntry game)
    {
        engine = game.Engine;
        string gameDir = GameLibrary.ResolveEffectiveGameDirectory(game.FolderPath);
        if (engine == GameEngine.System4)
            configured = GameLibrary.ReadSystem4SaveFolder(gameDir)?.Replace('\\', '/');
        if (engine == GameEngine.System35 && Directory.Exists(gameDir))
        {
            var names = Directory.EnumerateFiles(gameDir).Select(Path.GetFileName).ToArray();
            if (!names.Any(name => Paths.Equals(name, "xsystem35.gr")))
            {
                var scenarios = names.Where(name => !name!.Contains("uncensored", StringComparison.OrdinalIgnoreCase))
                    .Select(name => Scenario.Match(name!)).Where(match => match.Success).ToArray();
                prefix = (scenarios.LastOrDefault(match => match.Groups[2].Length > 0) ?? scenarios.FirstOrDefault())?.Groups[1].Value;
            }
        }
    }

    internal string PcFolder => configured is { Length: > 0 } && !configured.Contains('/') &&
        !configured.StartsWith('.') ? SaveManager.ValidateRelative(configured) : "SaveData";

    private static bool State(string name) =>
        Paths.Equals(name, "msgskip.dat") || Paths.Equals(name, "keyfile.dat") ||
        name.EndsWith(".vsf", StringComparison.OrdinalIgnoreCase) ||
        name.EndsWith(".msgskip", StringComparison.OrdinalIgnoreCase) ||
        name.EndsWith(".sav", StringComparison.OrdinalIgnoreCase) && !Numbered.IsMatch(Path.GetFileNameWithoutExtension(name)) ||
        GameLibrary.IsLooseSaveFileName(name) && NamedState.IsMatch(Path.GetFileNameWithoutExtension(name));

    internal bool IsLooseSave(string name) => GameLibrary.IsLooseSaveFileName(name, engine) ||
        name.EndsWith(".comment", StringComparison.OrdinalIgnoreCase) &&
        GameLibrary.IsLooseSaveFileName(name[..^8], engine);

    internal string Normalize(string relative)
    {
        string[] parts = SaveManager.ValidateRelative(relative).Split('/');
        for (int i = 0; i < parts.Length; i++)
        {
            string name = parts[i];
            string fixedName = RepairName(name);
            if (engine != GameEngine.System35 || Map.IsMatch(fixedName))
                parts[i] = fixedName;
            if (i != 0 || parts.Length != 1 || engine != GameEngine.System35)
                continue;
            if (Paths.Equals(name, "Volume.sav")) parts[i] = "Volume.sav";
            else if (Paths.Equals(name, "msgskip.dat")) parts[i] = "msgskip.dat";
            else if (Sleep.IsMatch(name)) parts[i] = name.ToLowerInvariant();
            else if (prefix is not null)
            {
                Match match = Slot.Match(name);
                if (match.Success && Equivalent(match.Groups[1].Value, prefix))
                    parts[i] = prefix + match.Groups[2].Value.ToLowerInvariant();
                else if (name.EndsWith(".msgskip", StringComparison.OrdinalIgnoreCase) && Equivalent(name[..^8], prefix))
                    parts[i] = prefix.Length == 0 ? "msgskip.dat" : prefix + ".msgskip";
            }
        }
        return SaveManager.ValidateRelative(string.Join('/', parts));
    }

    internal IEnumerable<(string Source, string Relative)> Select(IEnumerable<string> source, bool archive)
    {
        string[] all = source.ToArray();
        var visible = all.Where(path => !path.Split('/').Any(part => part.StartsWith('.'))).ToArray();
        bool managedFolder = all.Contains(FolderMarker, Paths);
        bool managedZip = all.Contains(SaveManager.LayoutMarker, Paths);
        string root = "";

        string[] Direct(string parent) => visible.Where(path => path.StartsWith(parent, StringComparison.OrdinalIgnoreCase))
            .Select(path => path[parent.Length..].Split('/')[0]).Distinct(Paths).ToArray();
        string[] Dirs(string parent) => Direct(parent).Where(name =>
            visible.Any(path => path.StartsWith(parent + name + "/", StringComparison.OrdinalIgnoreCase))).ToArray();
        bool HasSave(string parent) => visible.Any(path => path.StartsWith(parent, StringComparison.OrdinalIgnoreCase) &&
            IsLooseSave(Path.GetFileName(path)));

        if (managedZip && Dirs("").Length == 1 && Direct("").Length == 1)
            root = Dirs("")[0] + "/";
        else if (!managedFolder && (archive || !visible.Any(path => !path.Contains('/') &&
            IsLooseSave(path) && !State(path))))
        {
            var level = new[] { "" };
            for (int depth = 0; depth < 3 && root.Length == 0; depth++)
            {
                level = level.SelectMany(parent => Dirs(parent).Select(dir => parent + dir + "/")).ToArray();
                root = level.FirstOrDefault(dir => configured is not null && HasSave(dir) &&
                    (Equivalent(dir.TrimEnd('/'), configured) ||
                     Equivalent(dir.TrimEnd('/').Split('/')[^1], configured))) ??
                    level.FirstOrDefault(dir => HasSave(dir) && Equivalent(dir.TrimEnd('/').Split('/')[^1], "SaveData")) ?? "";
            }
            if (root.Length == 0)
            {
                for (int depth = 0; depth < 3; depth++)
                {
                    var dirs = Dirs(root);
                    if (dirs.Length != 1 || visible.Any(path => path.StartsWith(root, StringComparison.OrdinalIgnoreCase) &&
                        !path[root.Length..].Contains('/') && IsLooseSave(path[root.Length..]) && !State(path[root.Length..])))
                        break;
                    string next = root + dirs[0] + "/";
                    if (!HasSave(next))
                        break;
                    root = next;
                }
            }
        }

        var selected = visible.Where(path => path.StartsWith(root, StringComparison.OrdinalIgnoreCase))
            .Select(path => (Source: path, Relative: path[root.Length..])).ToList();
        if (!managedFolder && !managedZip)
            selected.RemoveAll(item => !IsLooseSave(Path.GetFileName(item.Relative)));
        var used = new HashSet<string>(selected.Select(item => Normalize(item.Relative)), Paths);
        string ancestor = root.TrimEnd('/');
        while (ancestor.Length != 0)
        {
            int end = ancestor.LastIndexOf('/');
            ancestor = end < 0 ? "" : ancestor[..(end + 1)];
            foreach (string path in visible.Where(path => path.StartsWith(ancestor, StringComparison.OrdinalIgnoreCase)))
            {
                string name = path[ancestor.Length..];
                if (!name.Contains('/') && State(name) && used.Add(Normalize(name)))
                    selected.Add((path, name));
            }
            ancestor = ancestor.TrimEnd('/');
        }
        return selected.Select(item => (item.Source, Normalize(item.Relative)));
    }

    private static Encoding Strict(int codePage) => Encoding.GetEncoding(codePage,
        EncoderFallback.ExceptionFallback, DecoderFallback.ExceptionFallback);

    private static bool Equivalent(string a, string b)
    {
        bool SameBytes(int first, int second)
        {
            try { return Strict(first).GetBytes(a).AsSpan().SequenceEqual(Strict(second).GetBytes(b)); }
            catch (EncoderFallbackException) { return false; }
        }
        return Paths.Equals(a, b) || a.Any(c => c > 127) && b.Any(c => c > 127) &&
            (SameBytes(932, 936) || SameBytes(936, 932));
    }

    private static int CjkScore(string value)
    {
        bool japanese = value.Any(c => c is >= '\u3040' and <= '\u30ff');
        return value.Sum(c => c switch
        {
            >= '\u3400' and <= '\u9fff' => 3,
            >= '\u3040' and <= '\u30ff' => 4,
            >= '\uff61' and <= '\uff9f' => japanese ? 1 : -3,
            '\ufffd' => -10,
            _ => 0,
        });
    }

    internal static string DecodeZipName(string name)
    {
        if (!name.Any(c => c is >= '\u0080' and <= '\u00ff') || name.Any(c => c > '\u00ff'))
            return name;
        byte[] raw = Encoding.Latin1.GetBytes(name);
        string best = name;
        foreach (int page in new[] { 65001, 932, 936 })
        {
            try
            {
                string candidate = Strict(page).GetString(raw);
                if (CjkScore(candidate) > CjkScore(best))
                    best = candidate;
                if (page == 65001 && CjkScore(candidate) > 0)
                    return candidate;
            }
            catch (DecoderFallbackException) { }
        }
        return best;
    }

    private static string RepairName(string name)
    {
        if (!name.Any(c => c > 127))
            return name;

        static int Encoded(char c, int codePage)
        {
            try
            {
                byte[] bytes = Strict(codePage).GetBytes(c.ToString());
                return bytes.Length == 2 ? bytes[0] << 8 | bytes[1] : -1;
            }
            catch (EncoderFallbackException) { return -1; }
        }
        static int Japanese(char c)
        {
            int code = Encoded(c, 932);
            return code switch
            {
                >= 0x8140 and <= 0x81ac or >= 0x824f and <= 0x8258 or
                >= 0x829f and <= 0x82f1 or >= 0x8340 and <= 0x8396 => 4,
                >= 0x8260 and <= 0x8279 or >= 0x889f and <= 0x9872 => 3,
                >= 0x989f and <= 0xeaa4 => -1,
                _ => -4,
            };
        }
        try
        {
            byte[] bytes = Strict(936).GetBytes(name);
            for (int i = 0; i < bytes.Length; i++)
            {
                byte lead = bytes[i];
                if (lead < 0x80)
                    continue;
                if (lead is not (>= 0x81 and <= 0x9f or >= 0xe0 and <= 0xef) || ++i >= bytes.Length)
                    return name;
                byte tail = bytes[i];
                if (tail is not (>= 0x40 and <= 0x7e or >= 0x80 and <= 0xfc) || lead >= 0xa1 && tail >= 0xa1)
                    return name;
            }
            string repaired = Strict(932).GetString(bytes);
            char[] original = name.Where(c => c > 127).ToArray();
            char[] candidate = repaired.Where(c => c > 127).ToArray();
            if (original.All(c => Japanese(c) > 0) || candidate.Any(c => Japanese(c) < -1) ||
                (!candidate.Any(c => c is >= '\u3041' and <= '\u30ff') &&
                 original.All(c => Encoded(c, 950) is >= 0xa140 and <= 0xc67e)))
                return name;
            int score = candidate.Sum(Japanese);
            return score > 0 && score > original.Sum(Japanese) ? repaired : name;
        }
        catch (ArgumentException) { return name; }
    }
}
