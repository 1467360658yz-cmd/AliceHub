import Foundation

enum LibrarySortMode: String, CaseIterable {
    case catalog, name, rating
    case releaseDate = "release_date"

    var title: String {
        switch self {
        case .catalog: return "默认（目录顺序）"
        case .name: return "名称（升序）"
        case .rating: return "评分（高到低）"
        case .releaseDate: return "发行时间（由新到旧）"
        }
    }

    var shortTitle: String {
        switch self {
        case .catalog: return "默认"
        case .name: return "名称"
        case .rating: return "评分"
        case .releaseDate: return "发行时间"
        }
    }
}

enum LibraryHomeFilter: String, CaseIterable, Identifiable {
    case all, favorites, installed, system4, system35, system13

    static let storageKey = "hub.defaultHomeFilter"

    var id: String { rawValue }

    var title: String {
        switch self {
        case .all: return "全部"
        case .favorites: return "收藏"
        case .installed: return "已安装"
        case .system4: return "System 4"
        case .system35: return "System 3.5"
        case .system13: return "System 1-3"
        }
    }

    static func resolve(_ raw: String?) -> Self {
        raw.flatMap(Self.init(rawValue:)) ?? .all
    }
}

struct LibraryEntry: Identifiable {
    let catalog: OnlineGame?
    let installations: [Game]

    var id: String { catalog.map { "catalog:" + $0.id } ?? "local:" + installations[0].id }
    var primary: Game? { installations.first }
    var title: String { catalog?.title ?? installations[0].resolvedDisplayName }
    var hasChinese: Bool { primary.map(OnlineGame.hasChinese(for:)) ?? catalog?.hasChinese ?? false }
    var engine: GameEngine { primary?.engine ?? catalog?.engine ?? .system4 }

    func matches(_ filter: LibraryHomeFilter, favoriteIDs: Set<String>) -> Bool {
        switch filter {
        case .all:
            return true
        case .favorites:
            return favoriteIDs.contains(id) ||
                HubFavorites.legacyLocalKeys(catalog: catalog, installations: installations).contains { favoriteIDs.contains($0) }
        case .installed:
            return primary != nil
        case .system4:
            return engine == .system4
        case .system35:
            return engine == .system3
        case .system13:
            return engine == .legacySystem3
        }
    }

    static func filter(_ entries: [Self], by filter: LibraryHomeFilter, favoriteRawIDs: String) -> [Self] {
        guard filter != .all else { return entries }
        let favIDs = filter == .favorites ? HubFavorites.decode(favoriteRawIDs) : []
        return entries.filter { $0.matches(filter, favoriteIDs: favIDs) }
    }

    func displayTitle(in language: HubLanguage, bundle: Bundle = .main) -> String {
        catalog?.displayTitle(in: language, bundle: bundle) ?? title
    }

    func matches(_ search: String, language: HubLanguage = .chinese, includeChineseBadge: Bool = true, bundle: Bundle = .main) -> Bool {
        if search.isEmpty { return true }
        let labels = [displayTitle(in: language, bundle: bundle), title, catalog?.directory, catalog?.id].compactMap { $0 } + (catalog?.aliases ?? [])
        func matchesLanguage(_ chinese: Bool) -> Bool {
            guard includeChineseBadge else { return false }
            return OnlineGame.matchesChineseBadge(search, hasChinese: chinese, in: language, bundle: bundle) ||
                OnlineGame.chineseBadgeKey(hasChinese: chinese).localizedCaseInsensitiveContains(search)
        }
        return labels.contains { $0.localizedCaseInsensitiveContains(search) } ||
            (installations.isEmpty && matchesLanguage(hasChinese)) ||
            installations.contains {
                OnlineGame.displayTitle(for: $0, in: language, bundle: bundle).localizedCaseInsensitiveContains(search) ||
                    $0.resolvedDisplayName.localizedCaseInsensitiveContains(search) ||
                    $0.name.localizedCaseInsensitiveContains(search) ||
                    matchesLanguage(OnlineGame.hasChinese(for: $0))
            }
    }

    static func installation(in games: [Game], selectedID: String?) -> Game? {
        games.first { $0.id == selectedID } ?? games.first
    }

    func matchingInstallations(in games: [Game]) -> [Game] {
        guard let catalog else {
            return games.filter { $0.id == primary?.id }
        }
        let matches = games.filter { OnlineGame.catalogEntry(for: $0)?.id == catalog.id }
        return Self.directoryOrder(matches)
    }

    private static func directoryOrder(_ games: [Game]) -> [Game] {
        games.sorted { $0.name < $1.name }
    }

    static func build(games: [Game], sort: LibrarySortMode, includeOnline: Bool, locale: Locale = .current,
                      language: HubLanguage = .chinese) -> [Self] {
        var grouped: [String: [Game]] = [:]
        var custom: [Self] = []
        for game in games {
            if let catalog = OnlineGame.catalogEntry(for: game) {
                grouped[catalog.id, default: []].append(game)
            } else {
                custom.append(Self(catalog: nil, installations: [game]))
            }
        }

        let entries = catalogOrder.compactMap { catalog -> Self? in
            let installations = grouped[catalog.id] ?? []
            guard includeOnline || !installations.isEmpty else { return nil }
            return Self(catalog: catalog, installations: directoryOrder(installations))
        } + custom
        return entries.enumerated().sorted { a, b in
            let left = a.element, right = b.element
            let leftInstalled = left.primary != nil, rightInstalled = right.primary != nil
            if leftInstalled != rightInstalled { return leftInstalled }
            let leftMetadata = left.catalog.flatMap { metadata[$0.artwork] }
            let rightMetadata = right.catalog.flatMap { metadata[$0.artwork] }
            let order: ComparisonResult
            switch sort {
            case .catalog:
                order = left.hasChinese == right.hasChinese ? .orderedSame : (left.hasChinese ? .orderedAscending : .orderedDescending)
            case .name:
                order = left.displayTitle(in: language).compare(right.displayTitle(in: language),
                                                               options: .caseInsensitive, locale: locale)
            case .rating: order = descending(leftMetadata?.rating, rightMetadata?.rating)
            case .releaseDate: order = descending(leftMetadata?.date, rightMetadata?.date)
            }
            return order == .orderedSame ? a.offset < b.offset : order == .orderedAscending
        }.map(\.element)
    }

    private static func descending<T: Comparable>(_ a: T?, _ b: T?) -> ComparisonResult {
        switch (a, b) {
        case let (a?, b?): return a == b ? .orderedSame : (a > b ? .orderedAscending : .orderedDescending)
        case (_?, nil): return .orderedAscending
        case (nil, _?): return .orderedDescending
        case (nil, nil): return .orderedSame
        }
    }

    private static let catalogOrder: [OnlineGame] = {
        let games = Dictionary(uniqueKeysWithValues: OnlineGame.all.map { ($0.artwork, $0) })
        return androidCatalog.compactMap { games[$0.artwork] } + OnlineGame.all.filter { metadata[$0.artwork] == nil }
    }()

    private static let metadata = Dictionary(uniqueKeysWithValues: androidCatalog.map { ($0.artwork, (date: $0.date, rating: $0.rating)) })

    // GameCatalog.BUILT_IN_SELECT_ORDER and GameSortMetadata (offline VNDB Bayesian scores).
    private static let androidCatalog: [(artwork: String, date: String, rating: Double?)] = [
        ("rance10", "2018-02-23", 90.7),
        ("dohnadohna", "2020-11-27", 80.4),
        ("evenicle", "2015-04-24", 76.8),
        ("evenicle2", "2019-02-22", 74.1),
        ("rance01", "2013-09-27", 70.9),
        ("rance02", "2009-12-18", nil),
        ("rance03", "2015-08-28", 85.4),
        ("rance04", "1993-12-11", 62.0),
        ("rance41", "1995-12-01", 53.3),
        ("rance42", "1995-12-08", 53.7),
        ("rance5d", "2002-10-25", 57.5),
        ("rance06", "2004-08-27", 79.3),
        ("sengokurance", "2006-12-15", 83.7),
        ("rance08", "2012-02-24", 80.0),
        ("rance09", "2014-04-25", 83.5),
        ("kichikuou", "1996-12-19", 84.0),
        ("daiakuji", "2001-11-30", 77.2),
        ("daibanchou", "2003-12-19", 75.0),
        ("daiteikoku", "2011-04-28", 77.0),
        ("escalayer", "2002-08-02", 71.7),
        ("escalayer_reboot", "2014-07-25", 71.7),
        ("galzoo", "2005-12-09", 76.8),
        ("ixseal", "2017-07-28", 72.0),
        ("haruka", "2008-02-29", 67.9),
        ("tsumashibori", "2006-08-04", 79.0),
        ("tsumamigui", "2002-03-15", 66.4),
        ("tsumamigui3", "2016-01-29", 79.5),
        ("kaerunyo", "1997-08-29", 56.4),
        ("atlachnacha", "1997-12-18", 76.5),
        ("reishiki", "1997-12-18", 65.6),
        ("haruurare", "2009-12-18", 65.3),
        ("okusamajun", "2022-05-27", 67.3),
        ("okusamantr", "2022-05-27", 67.3),
        ("evenicle2rance", "2019-02-22", 71.1),
        ("eveniclegaiden", "2015-06-11", 65.3),
        ("waidonyo", "2009-12-18", nil),
        ("rance6after", "2004-12-17", 63.0),
        ("yakata2", "1992-07-15", 58.2),
        ("sdpsmaria", "1992-09-01", 61.2),
        ("toushin3", "2008-11-28", 74.4),
        ("oyakorankan", "2012-09-14", 78.1),
        ("yorugakuru", "2024-04-19", 66.9),
        ("rance1digest", "2004-08-27", 54.4),
        ("maman", "2017-01-27", 78.1),
        ("eveniclerance", "2015-04-24", 67.4),
        ("haharanman", "2019-04-26", 76.7),
        ("tsumamigui2", "2003-03-28", 67.5),
        ("tsumamigui3jun", "2016-06-24", 69.9),
        ("tsumamigui3ntr", "2016-06-24", 69.9),
        ("diabolique", "1998-05-28", 76.4),
        ("gakuenking", "1996-06-07", 65.1),
        ("gakuenkingex", "1998-11-26", nil),
        ("oudouyuusha", "1998-04-02", 65.3),
        ("toushin1", "1990-12-15", 59.9),
        ("toushin2", "1994-12-10", 76.4),
        ("darcrows", "1999-11-18", 70.5),
        ("ikusamiko", "1997-10-30", 54.8),
        ("onlyyou", "1996-01-01", 71.2),
        ("sanbiki", "2008-04-11", 58.1),
        ("persiom", "2000-04-13", 65.8),
        ("seeinao", "2000-07-06", 64.6),
        ("hushaby", "1999-09-30", 51.9),
        ("ayumi", "1992-12-15", 58.9),
        ("cielclaire", "2003-06-27", 68.5),
        ("nightdemon", "2003-08-29", 62.4),
        ("katsumi", "1997-04-25", nil),
        ("drstop", "1992-04-15", 60.0),
        ("dpsall", "1995-11-10", 58.7),
        ("koredps", "2000-12-07", nil),
        ("kaerualice", "2000-12-07", nil),
        ("prostudentg", "1993-05-15", 69.7),
        ("prostudentgood", "1999-01-14", 68.7),
        ("pastelchime", "1998-11-26", 62.4),
        ("pastelchime2", "2005-06-17", 72.6),
        ("yakata3", "1995-04-01", 57.0),
        ("dalk", "1992-12-15", 59.0),
        ("ningengari", "1997-12-18", 57.4),
        ("paschacpp", "2005-12-09", 71.7),
        ("pascha3", "2013-02-15", 74.8),
        ("mamatoto", "1999-07-01", 67.6),
        ("onlyyourecross", "2001-07-26", 73.5),
        ("mamorigami", "1999-03-25", 66.1),
        ("ambivalenz", "1994-04-28", 66.5),
        ("funnybee", "1994-08-10", 70.5),
        ("toushin2sp", "1995-12-08", 70.4),
        ("mugenhouyou", "1995-07-07", 58.2),
        ("otomesenki", "1997-01-01", nil),
        ("gakuenhyouryuu", "1999-07-01", 65.6),
        ("maidnosusume", "1999-07-01", nil),
        ("dalkgaiden", "2002-09-27", 58.7),
        ("mamanyonyo", "2003-02-07", 66.1),
        ("majonoshokuzai", "2004-04-16", 71.2),
        ("saboten", "2006-04-21", 65.6),
        ("doublesensei", "2007-06-29", 68.7),
        ("ojousama", "2007-10-05", 56.8),
        ("edoranze", "2008-10-12", 58.9),
        ("vanish", "2009-02-27", 64.1),
        ("hokenshitsu", "2009-07-24", 72.1),
        ("kamunagara", "2005-09-30", 57.7),
        ("erumeiflower", "2004-12-17", nil),
        ("erumeiwakare", "2006-06-02", nil),
        ("manana1", "2004-08-27", 61.1),
        ("manana2", "2004-10-11", 59.5),
        ("manana3", "2004-12-17", 59.6),
        ("manana4", "2005-05-04", 59.1),
        ("manana5", "2005-06-17", 61.8),
        ("tsumasakura", "2010-07-14", 57.9),
        ("shamanssanctuary", "2010-11-26", 65.5),
        ("alivez", "2008-09-26", 57.8),
        ("dungeonsdolls", "2004-12-17", nil),
        ("suzumiya", "2004-12-17", 65.9),
        ("shimaima", "2004-12-17", 61.0),
        ("daibanchougaiden", "2004-12-17", nil),
        ("cosplaylemon", "2004-12-17", nil),
        ("whiphoney", "2004-12-17", nil),
        ("onimusu", "2004-12-17", nil),
        ("progrx", "2004-12-17", nil),
        ("dpsvern", "2004-12-17", nil),
        ("sukiirono", "2004-12-17", nil),
        ("girls", "2004-12-17", nil),
        ("debut", "2004-12-17", nil),
        ("harukavsesca", "2009-12-18", 64.0),
        ("harukaninja", "2009-12-18", 60.3),
        ("megane", "2009-12-18", 51.8),
        ("rachelsakura", "2009-12-18", 54.5),
        ("sabakunika", "2009-12-18", 58.5),
        ("vanishpalm", "2009-12-18", 60.9),
        ("bladebriders", "2014-10-24", 67.1),
        ("dorapeko", "2013-06-28", 73.6),
        ("haniwapetit", "2012-12-25", nil),
        ("yakata456", "1997-12-18", nil),
        ("uminiochite", "1998-11-26", nil),
        ("gakuenhyouryuu2", "2000-04-13", 66.8),
        ("yousei", "2000-07-06", nil),
        ("tobira", "2001-04-19", nil),
        ("buroburo", "2001-07-26", nil),
        ("kudakero", "2000-07-06", nil),
        ("littlevampire", "1988-05-05", 44.3),
        ("intruder", "1989-07-15", 56.5),
        ("crescent", "1989-08-15", 57.6),
        ("tengu", "1989-10-15", 58.3),
        ("dps", "1989-12-15", 45.0),
        ("yakata1", "1990-02-15", 51.5),
        ("sdpstono", "1992-09-01", 61.2),
        ("sdpskaizoku", "1992-09-01", 61.2),
        ("progomake", "1993-05-15", nil),
        ("ayumihint", "1993-11-04", nil),
        ("ayumilive", "1995-01-12", nil),
        ("nisenaguri", "1995-04-01", nil),
        ("carol", "2001-04-19", nil),
        ("othellot", "1999-11-18", nil),
        ("masquerade", "2001-04-19", nil),
        ("dekirukana", "1999-03-25", nil),
        ("tatakikoroshi", "1999-07-01", nil),
        ("balloonpop", "1999-03-25", nil),
        ("hiyoko2", "2000-04-13", nil),
        ("selfgame", "1999-11-18", nil),
        ("momoiroguardian", "2009-09-18", 69.2),
        ("rance1classic", "1989-07-15", 54.4),
        ("rance2classic", "1990-05-15", 61.9),
        ("rance3classic", "1991-10-15", 65.5),
        ("dpssgfahren", "1990-08-15", 58.2),
        ("dpssgkatei", "1990-08-15", 58.2),
        ("dpssgnobunaga", "1990-08-15", 58.2),
        ("dpssg2antique", "1991-04-15", 58.1),
        ("dpssg2ikenai", "1991-04-15", 58.1),
        ("dpssg2akai", "1991-04-15", 58.1),
        ("dpssg3rabbit", "1991-12-15", 59.4),
        ("dpssg3shinkon", "1991-12-15", 59.4),
        ("dpssg3sotsugyou", "1991-12-15", 59.4),
        ("fukei", "1989-07-15", nil),
        ("bunkasai", "1992-02-10", nil),
        ("ningyo", "1996-10-01", nil),
    ]
}

enum HubFavorites {
    static let idsStorageKey = "hub.favoriteGameIDs"

    private static func isBlank(_ value: String) -> Bool {
        value.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty
    }

    static func key(catalog: OnlineGame?, game: Game?) -> String {
        if let catalog { return "catalog:" + catalog.id }
        if let game, let matched = OnlineGame.catalogEntry(for: game) {
            return "catalog:" + matched.id
        }
        if let game { return "local:" + game.id }
        return ""
    }

    static func legacyLocalKeys(catalog: OnlineGame?, installations: [Game]) -> [String] {
        guard catalog != nil else { return [] }
        return installations.map { "local:" + $0.id }
    }

    static func decode(_ raw: String) -> Set<String> {
        guard !raw.isEmpty,
              let data = raw.data(using: .utf8),
              let array = try? JSONDecoder().decode([String].self, from: data) else {
            return []
        }
        return Set(array.filter { !isBlank($0) })
    }

    static func encode(_ ids: Set<String>) -> String {
        let sorted = ids.filter { !isBlank($0) }.sorted()
        guard !sorted.isEmpty,
              let data = try? JSONEncoder().encode(sorted),
              let text = String(data: data, encoding: .utf8) else {
            return ""
        }
        return text
    }

    static func contains(_ key: String, aliases: [String] = [], in raw: String) -> Bool {
        guard !isBlank(key) else { return false }
        let ids = decode(raw)
        if ids.contains(key) { return true }
        return aliases.contains { !isBlank($0) && ids.contains($0) }
    }

    static func toggled(_ key: String, aliases: [String] = [], in raw: String) -> String {
        guard !isBlank(key) else { return raw }
        var ids = decode(raw)
        let hadFavorite = ids.contains(key) || aliases.contains { !isBlank($0) && ids.contains($0) }
        ids.remove(key)
        for alias in aliases where !isBlank(alias) {
            ids.remove(alias)
        }
        if !hadFavorite {
            ids.insert(key)
        }
        return encode(ids)
    }

    static func migrated(_ raw: String, entries: [LibraryEntry]) -> String {
        var ids = decode(raw)
        guard !ids.isEmpty else { return raw }
        var changed = false
        for entry in entries {
            guard entry.catalog != nil else { continue }
            for alias in legacyLocalKeys(catalog: entry.catalog, installations: entry.installations) {
                if ids.remove(alias) != nil {
                    ids.insert(entry.id)
                    changed = true
                }
            }
        }
        return changed ? encode(ids) : raw
    }

    static func migrated(_ raw: String, catalog: OnlineGame?, installations: [Game]) -> String {
        guard let catalog else { return raw }
        var ids = decode(raw)
        guard !ids.isEmpty else { return raw }
        var changed = false
        let canonical = "catalog:" + catalog.id
        for alias in legacyLocalKeys(catalog: catalog, installations: installations) {
            if ids.remove(alias) != nil {
                ids.insert(canonical)
                changed = true
            }
        }
        return changed ? encode(ids) : raw
    }

    static func partition(_ entries: [LibraryEntry], rawIDs: String)
        -> (favorites: [LibraryEntry], others: [LibraryEntry])
    {
        let ids = decode(rawIDs)
        guard !ids.isEmpty else { return ([], entries) }
        var favorites: [LibraryEntry] = []
        var others: [LibraryEntry] = []
        favorites.reserveCapacity(min(entries.count, ids.count))
        others.reserveCapacity(entries.count)
        for entry in entries {
            let isFav = ids.contains(entry.id) ||
                legacyLocalKeys(catalog: entry.catalog, installations: entry.installations).contains { ids.contains($0) }
            if isFav {
                favorites.append(entry)
            } else {
                others.append(entry)
            }
        }
        return (favorites, others)
    }
}
