using AliceHub.Core;

internal static class OfficialStoreCatalogChecks
{
    internal static void Run(Action<bool, string> check)
    {
        // 1. Rance 10 links
        IReadOnlyList<OfficialStoreLink> rance10 = OfficialStoreCatalog.GetLinks("rance10");
        check(
            rance10.Count == 4 &&
            rance10.Any(l => l.Store == "dlsite" && l.Lang == "zh-Hans" && l.Url.Contains("VJ013573") && l.Host == "dlsite.com") &&
            rance10.Any(l => l.Store == "dlsite" && l.Lang == "ja" && l.Url.Contains("VJ011759") && l.Host == "dlsite.com") &&
            rance10.Any(l => l.Store == "fanza" && l.Lang == "ja" && l.Host == "dlsoft.dmm.co.jp") &&
            rance10.Any(l => l.Store == "alicesoft" && l.Host == "alicesoft.com"),
            "OfficialStoreCatalog.GetLinks(\"rance10\") returns verified DLsite (CN/JP), FANZA, and AliceSoft links");

        // 2. Dohna Dohna multi-store coverage
        IReadOnlyList<OfficialStoreLink> dohna = OfficialStoreCatalog.GetLinks("dohnadohna");
        check(
            dohna.Count == 9 &&
            dohna.Any(l => l.Store == "dlsite" && l.Lang == "zh-Hans") &&
            dohna.Any(l => l.Store == "dlsite" && l.Lang == "zh-Hant") &&
            dohna.Any(l => l.Store == "dlsite" && l.Lang == "ja") &&
            dohna.Any(l => l.Store == "fanza") &&
            dohna.Any(l => l.Store == "mangagamer" && l.Host == "mangagamer.com") &&
            dohna.Any(l => l.Store == "johren" && l.Host == "johren.games") &&
            dohna.Any(l => l.Store == "jast" && l.Host == "jaststore.com") &&
            dohna.Any(l => l.Store == "kagura" && l.Host == "kaguragames.com") &&
            dohna.Any(l => l.Store == "alicesoft" && l.Host == "alicesoft.com"),
            "OfficialStoreCatalog.GetLinks(\"dohnadohna\") returns all verified global and JP/CN stores");

        // 3. Alias & case-insensitive resolution
        IReadOnlyList<OfficialStoreLink> escaAlias = OfficialStoreCatalog.GetLinks("escalayerreboot");
        IReadOnlyList<OfficialStoreLink> escaCanonical = OfficialStoreCatalog.GetLinks("escalayer_reboot");
        check(
            OfficialStoreCatalog.ResolveGameId("escalayerreboot") == "escalayer_reboot" &&
            OfficialStoreCatalog.ResolveGameId("  ESCALAYER_REBOOT  ") == "escalayer_reboot" &&
            escaAlias.Count > 2 &&
            escaAlias.SequenceEqual(escaCanonical) &&
            OfficialStoreCatalog.GetLinks("Rance10").SequenceEqual(rance10),
            "OfficialStoreCatalog resolves escalayerreboot alias and handles case/whitespace");

        // 4. Unknown / null / whitespace fallback
        IReadOnlyList<OfficialStoreLink> fallback = OfficialStoreCatalog.FallbackLinks;
        check(
            fallback.Count == 2 &&
            fallback.Any(l => l.Store == "dlsite_maker" && l.Host == "dlsite.com") &&
            fallback.Any(l => l.Store == "alicesoft" && l.Host == "alicesoft.com") &&
            OfficialStoreCatalog.GetLinks(null).SequenceEqual(fallback) &&
            OfficialStoreCatalog.GetLinks("   ").SequenceEqual(fallback) &&
            OfficialStoreCatalog.GetLinks("nonexistent_custom_game_xyz").SequenceEqual(fallback),
            "OfficialStoreCatalog falls back to AliceSoft official maker links for unknown or null game IDs");

        // 5. Localization labels across zh / en / ja
        check(
            OfficialStoreCatalog.FormatStoreLabel("dlsite", "zh-Hans", "zh") == "DLsite · 官方简体中文" &&
            OfficialStoreCatalog.FormatStoreLabel("dlsite", "zh-Hans", "en") == "DLsite · Simplified Chinese" &&
            OfficialStoreCatalog.FormatStoreLabel("dlsite", "zh-Hans", "ja") == "DLsite · 公式簡体字中国語" &&
            OfficialStoreCatalog.FormatStoreLabel("fanza", "ja", "zh") == "FANZA / DMM · 数字版" &&
            OfficialStoreCatalog.FormatStoreLabel("fanza", "ja", "en") == "FANZA / DMM · Digital" &&
            OfficialStoreCatalog.FormatStoreLabel("fanza", "ja", "ja") == "FANZA / DMM・DL版" &&
            OfficialStoreCatalog.FormatStoreLabel("alicesoft", "ja", "zh") == "AliceSoft 官网" &&
            OfficialStoreCatalog.FormatStoreLabel("alicesoft", "ja", "en") == "AliceSoft Official Site" &&
            OfficialStoreCatalog.FormatStoreLabel("alicesoft", "ja", "ja") == "アリスソフト公式サイト",
            "OfficialStoreCatalog.FormatStoreLabel formats localized labels for zh, en, and ja");

        // 6. All catalog games & fallback links have valid HTTPS URLs, non-empty stripped hosts, and localized labels
        bool allValid = true;
        foreach (CatalogGameDescriptor desc in GameCatalogMetadata.All)
        {
            IReadOnlyList<OfficialStoreLink> links = OfficialStoreCatalog.GetLinks(desc.Id);
            if (links.Count == 0)
            {
                allValid = false;
                break;
            }
            foreach (OfficialStoreLink link in links)
            {
                if (!Uri.TryCreate(link.Url, UriKind.Absolute, out Uri? uri) ||
                    uri.Scheme != Uri.UriSchemeHttps ||
                    string.IsNullOrWhiteSpace(link.Host) ||
                    link.Host.StartsWith("www.", StringComparison.OrdinalIgnoreCase) ||
                    string.IsNullOrWhiteSpace(link.FormatLabel("zh")) ||
                    string.IsNullOrWhiteSpace(link.FormatLabel("en")) ||
                    string.IsNullOrWhiteSpace(link.FormatLabel("ja")))
                {
                    allValid = false;
                    break;
                }
            }
            if (!allValid)
                break;
        }
        check(
            allValid && GameCatalogMetadata.All.Count >= 170,
            "Every catalog game resolves to valid HTTPS official store links with stripped hosts and localized labels");
    }
}
