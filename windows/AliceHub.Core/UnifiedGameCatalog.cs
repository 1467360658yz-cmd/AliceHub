namespace AliceHub.Core;

public enum LibraryCategoryFilter
{
    All = 0,
    Favorites = 1,
    Installed = 2,
    System4 = 3,
    System35 = 4,
    System3 = 5,
}

public enum GameSortMode
{
    Catalog = 0,
    Name = 1,
    RatingDesc = 2,
    ReleaseDesc = 3,
    ReleaseAsc = 4,
}

public sealed record LibraryCategoryCounts(
    int All,
    int Favorites,
    int Installed,
    int System4,
    int System35,
    int System3);

public sealed class UnifiedLibraryItem
{
    public required string TitleKey { get; init; }
    public CatalogGameDescriptor? CatalogDescriptor { get; init; }
    public required string DisplayTitle { get; init; }
    public required GameEngine Engine { get; init; }
    public required IReadOnlyList<GameEntry> Instances { get; init; }
    public GameEntry? PrimaryInstance { get; init; }
    public bool IsFavorite { get; set; }
    public bool IsRunning { get; set; }
    public string? RunningInstanceId { get; set; }

    public bool IsInstalled => Instances.Count > 0;
    public bool IsUnknownGame => CatalogDescriptor is null;
    public bool SupportsMultiInstance =>
        CatalogDescriptor?.SupportsMultiInstance == true || Instances.Count > 1;
    public string? CatalogGameId => CatalogDescriptor?.Id;
    public int CatalogOrder => CatalogDescriptor?.CatalogOrder ?? int.MaxValue;
    public double? Rating => CatalogDescriptor?.Rating;
    public string? ReleaseDate => CatalogDescriptor?.ReleaseDate;
    public bool HasChinese => CatalogDescriptor?.HasChinese ?? false;
    public string? ManifestUrl => CatalogDescriptor?.ManifestUrl;
    public string EngineDisplayName => Engine switch
    {
        GameEngine.System4 => "System 4",
        GameEngine.System35 => "System 3.5",
        GameEngine.System3 => "System 1–3",
        _ => "Unknown",
    };

    public string? LocalCoverPath => PrimaryInstance?.CoverPath;
    public string? ExtractedIconPath => PrimaryInstance?.ExtractedIconPath;
    public string ArtworkLookupId => CatalogGameId ?? PrimaryInstance?.Id ?? TitleKey;
}

public static class UnifiedGameCatalog
{
    public static LibraryCategoryFilter ParseCategory(string? value) =>
        value?.Trim().ToLowerInvariant() switch
        {
            "favorites" => LibraryCategoryFilter.Favorites,
            "installed" => LibraryCategoryFilter.Installed,
            "system4" => LibraryCategoryFilter.System4,
            "system35" => LibraryCategoryFilter.System35,
            "system3" or "system13" => LibraryCategoryFilter.System3,
            _ => LibraryCategoryFilter.All,
        };

    public static string SerializeCategory(LibraryCategoryFilter category) => category switch
    {
        LibraryCategoryFilter.Favorites => "favorites",
        LibraryCategoryFilter.Installed => "installed",
        LibraryCategoryFilter.System4 => "system4",
        LibraryCategoryFilter.System35 => "system35",
        LibraryCategoryFilter.System3 => "system3",
        _ => "all",
    };

    public static GameSortMode ParseSortMode(string? value) =>
        value?.Trim().ToLowerInvariant() switch
        {
            "name" => GameSortMode.Name,
            "rating_desc" or "rating" => GameSortMode.RatingDesc,
            "release_desc" or "release_newest" => GameSortMode.ReleaseDesc,
            "release_asc" or "release_oldest" => GameSortMode.ReleaseAsc,
            _ => GameSortMode.Catalog,
        };

    public static string SerializeSortMode(GameSortMode sortMode) => sortMode switch
    {
        GameSortMode.Name => "name",
        GameSortMode.RatingDesc => "rating_desc",
        GameSortMode.ReleaseDesc => "release_desc",
        GameSortMode.ReleaseAsc => "release_asc",
        _ => "catalog",
    };

    /// <summary>
    /// Builds the full unified catalog combining all built-in AliceSoft titles and any scanned
    /// local/linked/cloned installations (including unknown/custom games).
    /// </summary>
    public static List<UnifiedLibraryItem> BuildAll(
        IReadOnlyList<GameEntry> scannedGames,
        AppSettings settings,
        string lang = "en",
        RunningGameState? runningState = null)
    {
        var byCatalogId = new Dictionary<string, List<GameEntry>>(StringComparer.OrdinalIgnoreCase);
        var unknownGames = new List<GameEntry>();

        foreach (GameEntry game in scannedGames)
        {
            if (!string.IsNullOrWhiteSpace(game.CatalogGameId) &&
                GameCatalogMetadata.FindById(game.CatalogGameId) is not null)
            {
                if (!byCatalogId.TryGetValue(game.CatalogGameId, out List<GameEntry>? list))
                {
                    list = [];
                    byCatalogId[game.CatalogGameId] = list;
                }
                list.Add(game);
            }
            else
            {
                unknownGames.Add(game);
            }
        }

        var items = new List<UnifiedLibraryItem>(GameCatalogMetadata.All.Count + unknownGames.Count);

        foreach (CatalogGameDescriptor desc in GameCatalogMetadata.All)
        {
            List<GameEntry> instances = byCatalogId.TryGetValue(desc.Id, out List<GameEntry>? found)
                ? SortInstances(found, desc.DefaultDirName)
                : [];
            GameEntry? primary = SelectPrimaryInstance(desc.Id, instances, settings);
            bool isRunning = runningState is { IsRunning: true } &&
                             (string.Equals(runningState.TitleKey, desc.Id, StringComparison.OrdinalIgnoreCase) ||
                              instances.Any(i => string.Equals(i.InstanceId, runningState.InstanceId, StringComparison.OrdinalIgnoreCase)));

            items.Add(new UnifiedLibraryItem
            {
                TitleKey = desc.Id,
                CatalogDescriptor = desc,
                DisplayTitle = desc.GetLocalizedTitle(lang),
                Engine = desc.Engine,
                Instances = instances,
                PrimaryInstance = primary,
                IsFavorite = settings.IsFavorite(desc.Id),
                IsRunning = isRunning,
                RunningInstanceId = isRunning ? runningState?.InstanceId : null,
            });
        }

        foreach (GameEntry unknown in unknownGames)
        {
            bool isRunning = runningState is { IsRunning: true } &&
                             string.Equals(runningState.InstanceId, unknown.InstanceId, StringComparison.OrdinalIgnoreCase);
            items.Add(new UnifiedLibraryItem
            {
                TitleKey = unknown.TitleKey,
                CatalogDescriptor = null,
                DisplayTitle = unknown.Title,
                Engine = unknown.Engine,
                Instances = [unknown],
                PrimaryInstance = unknown,
                IsFavorite = settings.IsFavorite(unknown.TitleKey),
                IsRunning = isRunning,
                RunningInstanceId = isRunning ? runningState?.InstanceId : null,
            });
        }

        return items;
    }

    public static bool UpdateRunningState(
        IReadOnlyList<UnifiedLibraryItem> items,
        RunningGameState? runningState)
    {
        bool anyChanged = false;
        foreach (UnifiedLibraryItem item in items)
        {
            bool isRunning = false;
            if (runningState is { IsRunning: true })
            {
                isRunning = item.CatalogDescriptor is { } desc
                    ? string.Equals(runningState.TitleKey, desc.Id, StringComparison.OrdinalIgnoreCase) ||
                      item.Instances.Any(i => string.Equals(i.InstanceId, runningState.InstanceId, StringComparison.OrdinalIgnoreCase))
                    : item.Instances.Any(i => string.Equals(i.InstanceId, runningState.InstanceId, StringComparison.OrdinalIgnoreCase));
            }
            string? runningId = isRunning ? runningState?.InstanceId : null;
            if (item.IsRunning != isRunning || !string.Equals(item.RunningInstanceId, runningId, StringComparison.OrdinalIgnoreCase))
            {
                item.IsRunning = isRunning;
                item.RunningInstanceId = runningId;
                anyChanged = true;
            }
        }
        return anyChanged;
    }

    public static LibraryCategoryCounts ComputeCounts(IReadOnlyList<UnifiedLibraryItem> allItems)
    {
        int fav = 0, installed = 0, s4 = 0, s35 = 0, s3 = 0;
        foreach (UnifiedLibraryItem item in allItems)
        {
            if (item.IsFavorite) fav++;
            if (item.IsInstalled) installed++;
            switch (item.Engine)
            {
                case GameEngine.System4: s4++; break;
                case GameEngine.System35: s35++; break;
                case GameEngine.System3: s3++; break;
            }
        }
        return new LibraryCategoryCounts(allItems.Count, fav, installed, s4, s35, s3);
    }

    public static List<UnifiedLibraryItem> FilterAndSort(
        IReadOnlyList<UnifiedLibraryItem> allItems,
        LibraryCategoryFilter category,
        GameSortMode sortMode,
        string? searchQuery = null,
        bool pinInstalledFirstInCatalogMode = false)
    {
        string query = searchQuery?.Trim() ?? string.Empty;

        var filtered = new List<UnifiedLibraryItem>(allItems.Count);
        foreach (UnifiedLibraryItem item in allItems)
        {
            bool matchesCategory = category switch
            {
                LibraryCategoryFilter.All => true,
                LibraryCategoryFilter.Favorites => item.IsFavorite,
                LibraryCategoryFilter.Installed => item.IsInstalled,
                LibraryCategoryFilter.System4 => item.Engine == GameEngine.System4,
                LibraryCategoryFilter.System35 => item.Engine == GameEngine.System35,
                LibraryCategoryFilter.System3 => item.Engine == GameEngine.System3,
                _ => true,
            };
            if (!matchesCategory)
                continue;

            if (query.Length > 0 && !MatchesSearch(item, query))
                continue;

            filtered.Add(item);
        }

        filtered.Sort((a, b) => CompareItems(a, b, sortMode, pinInstalledFirstInCatalogMode));
        return filtered;
    }

    private static bool MatchesSearch(UnifiedLibraryItem item, string query)
    {
        if (item.DisplayTitle.Contains(query, StringComparison.OrdinalIgnoreCase))
            return true;
        if (item.TitleKey.Contains(query, StringComparison.OrdinalIgnoreCase))
            return true;
        if (item.CatalogDescriptor is { } desc)
        {
            if (desc.TitleEn.Contains(query, StringComparison.OrdinalIgnoreCase) ||
                desc.TitleZh.Contains(query, StringComparison.OrdinalIgnoreCase) ||
                desc.TitleJa.Contains(query, StringComparison.OrdinalIgnoreCase) ||
                desc.Id.Contains(query, StringComparison.OrdinalIgnoreCase) ||
                desc.DefaultDirName.Contains(query, StringComparison.OrdinalIgnoreCase))
            {
                return true;
            }
        }
        foreach (GameEntry inst in item.Instances)
        {
            if (inst.Title.Contains(query, StringComparison.OrdinalIgnoreCase) ||
                inst.Id.Contains(query, StringComparison.OrdinalIgnoreCase))
            {
                return true;
            }
        }
        return false;
    }

    private static int CompareItems(
        UnifiedLibraryItem a,
        UnifiedLibraryItem b,
        GameSortMode sortMode,
        bool pinInstalledFirstInCatalogMode)
    {
        int cmp;
        switch (sortMode)
        {
            case GameSortMode.Name:
                cmp = string.Compare(a.DisplayTitle, b.DisplayTitle, StringComparison.OrdinalIgnoreCase);
                if (cmp != 0) return cmp;
                break;

            case GameSortMode.RatingDesc:
                cmp = CompareNullableDoubleDesc(a.Rating, b.Rating);
                if (cmp != 0) return cmp;
                break;

            case GameSortMode.ReleaseDesc:
                cmp = CompareNullableDate(a.ReleaseDate, b.ReleaseDate, descending: true);
                if (cmp != 0) return cmp;
                break;

            case GameSortMode.ReleaseAsc:
                cmp = CompareNullableDate(a.ReleaseDate, b.ReleaseDate, descending: false);
                if (cmp != 0) return cmp;
                break;

            case GameSortMode.Catalog:
            default:
                if (pinInstalledFirstInCatalogMode && a.IsInstalled != b.IsInstalled)
                    return a.IsInstalled ? -1 : 1;
                break;
        }

        cmp = a.CatalogOrder.CompareTo(b.CatalogOrder);
        if (cmp != 0) return cmp;
        return string.Compare(a.DisplayTitle, b.DisplayTitle, StringComparison.OrdinalIgnoreCase);
    }

    private static int CompareNullableDoubleDesc(double? a, double? b)
    {
        if (a.HasValue && b.HasValue)
            return b.Value.CompareTo(a.Value);
        if (a.HasValue) return -1;
        if (b.HasValue) return 1;
        return 0;
    }

    private static int CompareNullableDate(string? a, string? b, bool descending)
    {
        bool hasA = !string.IsNullOrWhiteSpace(a);
        bool hasB = !string.IsNullOrWhiteSpace(b);
        if (hasA && hasB)
            return descending
                ? string.Compare(b, a, StringComparison.Ordinal)
                : string.Compare(a, b, StringComparison.Ordinal);
        if (hasA) return -1;
        if (hasB) return 1;
        return 0;
    }

    private static List<GameEntry> SortInstances(List<GameEntry> instances, string defaultDirName)
    {
        instances.Sort((a, b) =>
        {
            bool aPrimary = a.Id.Equals(defaultDirName, StringComparison.OrdinalIgnoreCase);
            bool bPrimary = b.Id.Equals(defaultDirName, StringComparison.OrdinalIgnoreCase);
            if (aPrimary != bPrimary) return aPrimary ? -1 : 1;
            int cmp = string.Compare(a.Id, b.Id, StringComparison.OrdinalIgnoreCase);
            return cmp != 0 ? cmp : string.Compare(a.InstanceId, b.InstanceId, StringComparison.OrdinalIgnoreCase);
        });
        return instances;
    }

    private static GameEntry? SelectPrimaryInstance(
        string titleKey,
        List<GameEntry> instances,
        AppSettings settings)
    {
        if (instances.Count == 0)
            return null;
        string? preferredId = settings.GetSelectedInstanceId(titleKey);
        if (!string.IsNullOrWhiteSpace(preferredId))
        {
            GameEntry? matched = instances.FirstOrDefault(
                i => string.Equals(i.InstanceId, preferredId, StringComparison.OrdinalIgnoreCase));
            if (matched is not null)
                return matched;
        }
        return instances[0];
    }
}
