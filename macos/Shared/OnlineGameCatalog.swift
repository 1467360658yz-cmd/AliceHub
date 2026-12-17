// Adapted from ios/App/OnlineGameCatalog.swift by macos/Scripts/port-pages.py
import Foundation

struct OnlineGame: Identifiable, Codable {
    let id: String
    let title: String
    let directory: String
    let hasChinese: Bool
    let aliases: [String]
    var artwork: String { id == "escalayerreboot" ? "escalayer_reboot" : id }
    var baseURL: URL { URL(string: AliceHubCDN.gameBaseURLString(for: id) + "/")! }
    var engine: GameEngine {
        if Self.system13IDs.contains(id) { return .legacySystem3 }
        if Self.system35IDs.contains(id) { return .system3 }
        return .system4
    }

    static let system13IDs: Set<String> = [
        "rance41", "rance42", "yakata2", "sdpsmaria", "gakuenking", "onlyyou", "ayumi",
        "dpsall", "prostudentg", "yakata3", "ambivalenz", "funnybee", "toushin2sp",
        "mugenhouyou", "otomesenki", "littlevampire", "intruder", "crescent", "tengu",
        "dps", "yakata1", "sdpstono", "sdpskaizoku", "progomake", "ayumihint", "ayumilive",
        "nisenaguri", "dpssgfahren", "dpssgkatei", "dpssgnobunaga", "dpssg2antique",
        "dpssg2ikenai", "dpssg2akai", "dpssg3rabbit", "dpssg3shinkon", "dpssg3sotsugyou",
        "fukei", "bunkasai", "ningyo",
    ]

    static let system35IDs: Set<String> = [
        "rance04", "rance5d", "kichikuou", "daiakuji", "escalayer", "tsumamigui", "kaerunyo",
        "atlachnacha", "reishiki", "tsumamigui2", "diabolique", "gakuenkingex", "oudouyuusha",
        "toushin1", "toushin2", "darcrows", "ikusamiko", "persiom", "seeinao", "hushaby",
        "cielclaire", "nightdemon", "katsumi", "drstop", "koredps", "kaerualice",
        "prostudentgood", "pastelchime", "dalk", "ningengari", "mamatoto", "onlyyourecross",
        "mamorigami", "gakuenhyouryuu", "maidnosusume", "yakata456", "uminiochite",
        "gakuenhyouryuu2", "yousei", "tobira", "buroburo", "kudakero", "carol", "othellot",
        "masquerade", "dekirukana", "tatakikoroshi", "balloonpop", "hiyoko2", "selfgame",
        "rance1classic", "rance2classic", "rance3classic",
    ]

    init(id: String, title: String, directory: String, hasChinese: Bool = false, aliases: [String] = []) {
        self.id = id
        self.title = title
        self.directory = directory
        self.hasChinese = hasChinese
        self.aliases = aliases
    }

    func matchesSearch(_ query: String) -> Bool {
        let trimmed = query.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty else { return true }
        let translationTag = hasChinese ? "熟肉" : "生肉"
        if title.localizedCaseInsensitiveContains(trimmed) ||
            id.localizedCaseInsensitiveContains(trimmed) ||
            directory.localizedCaseInsensitiveContains(trimmed) ||
            translationTag.localizedCaseInsensitiveContains(trimmed) {
            return true
        }
        return aliases.contains { $0.localizedCaseInsensitiveContains(trimmed) }
    }

    private static let byArtworkKey: [String: OnlineGame] = Dictionary(uniqueKeysWithValues: all.map { ($0.artwork, $0) })
    private static let byDirectory = Dictionary(uniqueKeysWithValues: all.map { ($0.directory.lowercased(), $0) })

    static func catalogEntry(for game: Game) -> OnlineGame? {
        game.artworkKey.flatMap { byArtworkKey[$0] } ?? byDirectory[game.name.lowercased()]
    }

    func displayTitle(in language: HubLanguage, bundle: Bundle = .main) -> String {
        language.text(title, bundle: bundle)
    }

    static func displayTitle(for game: Game, in language: HubLanguage, bundle: Bundle = .main) -> String {
        let name = game.resolvedDisplayName
        guard let key = game.artworkKey, let entry = byArtworkKey[key] else { return name }
        let title = entry.displayTitle(in: language, bundle: bundle)
        for base in [entry.title, entry.directory] {
            if name.caseInsensitiveCompare(base) == .orderedSame { return title }
            if let prefix = name.range(of: base + " [", options: [.anchored, .caseInsensitive]),
               name.hasSuffix("]") {
                return title + " [" + name[prefix.upperBound...]
            }
        }
        return name
    }

    static func chineseBadgeKey(hasChinese: Bool) -> String {
        hasChinese ? "熟肉" : "生肉"
    }

    static func matchesChineseBadge(_ query: String, hasChinese: Bool, in language: HubLanguage, bundle: Bundle = .main) -> Bool {
        let key = chineseBadgeKey(hasChinese: hasChinese)
        return query.localizedCaseInsensitiveCompare(key) == .orderedSame ||
            query.localizedCaseInsensitiveCompare(language.text(key, bundle: bundle)) == .orderedSame
    }

    static func hasLocalChineseMarkers(in directory: URL) -> Bool {
        guard let contents = try? FileManager.default.contentsOfDirectory(
            at: directory, includingPropertiesForKeys: [.isRegularFileKey, .isDirectoryKey, .isSymbolicLinkKey]
        ) else { return false }
        let regularFiles = contents.filter { item in
            (try? item.resourceValues(forKeys: [.isRegularFileKey]).isRegularFile) == true
        }
        return GameLibrary.hasLocalChineseMarkers(regularFiles: regularFiles, directoryContents: contents)
    }

    static func hasChinese(for game: Game) -> Bool {
        if game.hasInstalledCnPatch || game.hasLocalChineseMarkers {
            return true
        }
        if game.hasExplicitNonChineseEdition {
            return false
        }
        guard let entry = catalogEntry(for: game), entry.id != "haruka" else { return false }
        return entry.hasChinese
    }

    static func defaultSorted(_ list: [OnlineGame]) -> [OnlineGame] {
        let cn = list.filter(\.hasChinese)
        let raw = list.filter { !$0.hasChinese }
        return cn + raw
    }

    static func defaultSortedInstalled(_ list: [Game]) -> [Game] {
        let cn = list.filter { hasChinese(for: $0) }
        let raw = list.filter { !hasChinese(for: $0) }
        return cn + raw
    }

    static let all: [Self] = [
        Self(id: "rance10", title: "兰斯10 决战", directory: "Rance10", hasChinese: true),
        Self(id: "dohnadohna", title: "多娜多娜 一起来干坏事吧", directory: "dohnadohna", hasChinese: true),
        Self(id: "evenicle", title: "夏娃年代记", directory: "Evenicle", hasChinese: true),
        Self(id: "evenicle2", title: "夏娃年代记2", directory: "Evenicle2", hasChinese: true),
        Self(id: "sengokurance", title: "战国兰斯", directory: "SengokuRance", hasChinese: true),
        Self(id: "rance01", title: "兰斯01 寻找小光", directory: "Rance01", hasChinese: true),
        Self(id: "rance02", title: "兰斯02 反叛的少女们", directory: "Rance02", hasChinese: true),
        Self(id: "rance03", title: "兰斯03 利萨斯陷落", directory: "Rance03", hasChinese: true),
        Self(id: "rance04", title: "兰斯IV 教团的遗产", directory: "Rance04", hasChinese: true),
        Self(id: "rance41", title: "兰斯4.1 拯救制药厂！", directory: "Rance41", hasChinese: true),
        Self(id: "rance42", title: "兰斯4.2 天使组", directory: "Rance42", hasChinese: true),
        Self(id: "rance5d", title: "兰斯5D", directory: "Rance5D", hasChinese: true),
        Self(id: "rance06", title: "兰斯06 赛斯崩坏", directory: "Rance06", hasChinese: true),
        Self(id: "rance08", title: "兰斯08 兰斯Quest Magnum", directory: "Rance08", hasChinese: true),
        Self(id: "rance09", title: "兰斯09 赫尔曼革命", directory: "Rance09", hasChinese: true),
        Self(id: "escalayer", title: "超昂天使 艾斯卡蕾雅", directory: "Escalayer"),
        Self(id: "escalayerreboot", title: "超昂天使 艾斯卡蕾雅 Reboot", directory: "EscalayerReboot", hasChinese: true),
        Self(id: "galzoo", title: "GALZOO艾兰德", directory: "GALZOO", hasChinese: true),
        Self(id: "ixseal", title: "超昂神骑", directory: "Ixseal", hasChinese: true),
        Self(id: "haruka", title: "超昂闪忍遥", directory: "Haruka", hasChinese: true),
        Self(id: "tsumashibori", title: "妻管严", directory: "Tsumashibori", hasChinese: true),
        Self(id: "tsumamigui", title: "妻中蜜", directory: "Tsumamigui", hasChinese: true),
        Self(id: "tsumamigui3", title: "妻中蜜３", directory: "Tsumamigui3", hasChinese: true),
        Self(id: "kichikuou", title: "鬼畜王兰斯", directory: "KichikuRance", hasChinese: true),
        Self(id: "daiakuji", title: "大恶司", directory: "Daiakuji", hasChinese: true),
        Self(id: "daibanchou", title: "大番长 -Big Bang Age-", directory: "Daibanchou", hasChinese: true),
        Self(id: "daiteikoku", title: "大帝国", directory: "Daiteikoku", hasChinese: true),
        Self(id: "kaerunyo", title: "回家扭·帕扭", directory: "Kaerunyo", hasChinese: true),
        Self(id: "atlachnacha", title: "阿特拉克=纳克亚", directory: "AtlachNacha", hasChinese: true),
        Self(id: "reishiki", title: "零式", directory: "Reishiki", hasChinese: true),
        Self(id: "haruurare", title: "校内赤线区", directory: "Haruurare", hasChinese: true),
        Self(id: "okusamajun", title: "太太的恢复术 纯爱篇", directory: "OkusamaJun", hasChinese: true),
        Self(id: "okusamantr", title: "太太的恢复术 夺爱篇", directory: "OkusamaNtr", hasChinese: true),
        Self(id: "evenicle2rance", title: "夏娃年代记2 兰斯版", directory: "Evenicle2Rance", hasChinese: true),
        Self(id: "eveniclegaiden", title: "夏娃年代记外典", directory: "EvenicleGaiden", hasChinese: true),
        Self(id: "waidonyo", title: "异空窟探险", directory: "Waidonyo", hasChinese: true),
        Self(id: "rance6after", title: "兰斯06 后日谈", directory: "Rance6After", hasChinese: true),
        Self(id: "yakata2", title: "爱丽丝之馆2", directory: "Yakata2", hasChinese: true),
        Self(id: "sdpsmaria", title: "Super D.P.S 玛利亚和坎潘", directory: "SuperDpsMaria", hasChinese: true),
        Self(id: "toushin3", title: "斗神都市3", directory: "Toushin3", hasChinese: true),
        Self(id: "oyakorankan", title: "母娘乱馆", directory: "Oyakorankan", hasChinese: true),
        Self(id: "yorugakuru", title: "邪夜将至 Remastered", directory: "Yorugakuru", hasChinese: true),
        Self(id: "rance1digest", title: "兰斯1 摘要版", directory: "Rance1Digest", hasChinese: true),
        Self(id: "maman", title: "再婚妈妈", directory: "Maman", hasChinese: true),
        Self(id: "eveniclerance", title: "夏娃年代记 兰斯版", directory: "EvenicleRance", hasChinese: true),
        Self(id: "haharanman", title: "母烂漫", directory: "Haharanman", hasChinese: true),
        Self(id: "tsumamigui2", title: "妻中蜜2", directory: "Tsumamigui2", hasChinese: true),
        Self(id: "tsumamigui3jun", title: "妻中蜜3 番外 纯爱篇", directory: "Tsumamigui3Jun", hasChinese: true),
        Self(id: "tsumamigui3ntr", title: "妻中蜜3 番外 寝取篇", directory: "Tsumamigui3Ntr", hasChinese: true),
        Self(id: "diabolique", title: "魔鬼恋曲 DiaboLiQuE", directory: "DiaboLiQuE"),
        Self(id: "gakuenking", title: "学园KING", directory: "GakuenKING"),
        Self(id: "gakuenkingex", title: "学园KING 番外篇", directory: "GakuenKINGEx"),
        Self(id: "oudouyuusha", title: "王道勇者", directory: "OudouYuusha"),
        Self(id: "toushin1", title: "斗神都市", directory: "Toushin1"),
        Self(id: "toushin2", title: "斗神都市II", directory: "Toushin2"),
        Self(id: "darcrows", title: "暗鸦 DARCROWS", directory: "DARCROWS", hasChinese: true),
        Self(id: "ikusamiko", title: "战巫女", directory: "IkusaMiko"),
        Self(id: "onlyyou", title: "Only You 世纪末的朱丽叶们", directory: "OnlyYou"),
        Self(id: "sanbiki", title: "战国兰斯 三匹が斬ったり突いたり燃やしたり", directory: "Sanbiki", hasChinese: true),
        Self(id: "persiom", title: "PERSIOM 约定汇聚之所", directory: "PERSIOM"),
        Self(id: "seeinao", title: "SeeIn青 ～Scene AO～", directory: "SeeInAO"),
        Self(id: "hushaby", title: "HUSHABY BABY", directory: "HushabyBaby"),
        Self(id: "ayumi", title: "步美物语", directory: "AyumiChan"),
        Self(id: "cielclaire", title: "残酷的爱恋", directory: "CielClaire"),
        Self(id: "nightdemon", title: "梦鬼 Night Demon", directory: "NightDemon"),
        Self(id: "katsumi", title: "不靠谱的胜美大夫", directory: "Katsumi"),
        Self(id: "drstop", title: "Dr.STOP!", directory: "DrStop"),
        Self(id: "dpsall", title: "D.P.S. 全部", directory: "DpsAll"),
        Self(id: "koredps", title: "这是D.P.S.？", directory: "KoreDps"),
        Self(id: "kaerualice", title: "蛙国爱丽丝", directory: "KaeruAlice"),
        Self(id: "prostudentg", title: "职业学生G", directory: "ProstudentG"),
        Self(id: "prostudentgood", title: "职业学生Good", directory: "ProstudentGood"),
        Self(id: "pastelchime", title: "粉彩铃音", directory: "PastelChime"),
        Self(id: "pastelchime2", title: "粉彩铃音 Continue", directory: "PastelChime2"),
        Self(id: "yakata3", title: "爱丽丝之馆3", directory: "Yakata3"),
        Self(id: "dalk", title: "DALK", directory: "DALK"),
        Self(id: "ningengari", title: "人间狩猎", directory: "NingenGari"),
        Self(id: "paschacpp", title: "粉彩铃音 C++", directory: "PaschaCpp"),
        Self(id: "pascha3", title: "粉彩铃音3 封神追寻者", directory: "Pascha3", hasChinese: true),
        Self(id: "mamatoto", title: "妈妈托托 ～a record of war～", directory: "Mamatoto"),
        Self(id: "onlyyourecross", title: "Only You -Re Cross-", directory: "OnlyYouReCross"),
        Self(id: "mamorigami", title: "守护神大人", directory: "Mamorigami"),
        Self(id: "ambivalenz", title: "AmbivalenZ -二律背反-", directory: "AmbivalenZ"),
        Self(id: "funnybee", title: "宇宙快盗Funny Bee", directory: "FunnyBee"),
        Self(id: "toushin2sp", title: "斗神都市II 然后，从那以后…", directory: "Toushin2Sp"),
        Self(id: "mugenhouyou", title: "梦幻泡影", directory: "MugenHouyou"),
        Self(id: "otomesenki", title: "乙女战记", directory: "OtomeSenki"),
        Self(id: "gakuenhyouryuu", title: "学园漂流战记", directory: "GakuenHyouryuu"),
        Self(id: "maidnosusume", title: "女仆的推荐", directory: "MaidNoSusume"),
        Self(id: "dalkgaiden", title: "DALK外传", directory: "DalkGaiden"),
        Self(id: "mamanyonyo", title: "妈妈软软", directory: "Mamanyonyo"),
        Self(id: "majonoshokuzai", title: "魔女的赎罪", directory: "MajoNoShokuzai"),
        Self(id: "saboten", title: "贪心仙人掌", directory: "Saboten"),
        Self(id: "doublesensei", title: "双倍教师生活", directory: "DoubleSensei"),
        Self(id: "ojousama", title: "让大小姐言听计从的游戏", directory: "Ojousama"),
        Self(id: "edoranze", title: "江户乱世 ～Come on!水户姬大人～", directory: "Edoranze"),
        Self(id: "vanish", title: "Vanish! 消失的王国", directory: "Vanish"),
        Self(id: "hokenshitsu", title: "只属于我的保健室", directory: "Hokenshitsu"),
        Self(id: "kamunagara", title: "神武 -卡姆纳加拉-", directory: "Kamunagara"),
        Self(id: "erumeiflower", title: "艾尔梅花", directory: "ErumeiFlower"),
        Self(id: "erumeiwakare", title: "艾尔梅花 ～别离之夜～", directory: "ErumeiWakare"),
        Self(id: "manana1", title: "超级魔法少女玛娜娜 Vol.1", directory: "Manana1"),
        Self(id: "manana2", title: "超级魔法少女玛娜娜 Vol.2", directory: "Manana2"),
        Self(id: "manana3", title: "超级魔法少女玛娜娜 Vol.3", directory: "Manana3"),
        Self(id: "manana4", title: "超级魔法少女玛娜娜 Vol.4", directory: "Manana4"),
        Self(id: "manana5", title: "超级魔法少女玛娜娜 Vol.5", directory: "Manana5"),
        Self(id: "tsumasakura", title: "妻们的樱贝", directory: "TsumaSakura"),
        Self(id: "shamanssanctuary", title: "巫女的圣域", directory: "ShamansSanctuary"),
        Self(id: "alivez", title: "AliveZ", directory: "AliveZ"),
        Self(id: "dungeonsdolls", title: "DUNGEONS & DOLLS", directory: "DungeonsDolls"),
        Self(id: "suzumiya", title: "铃宫刑务娼馆", directory: "Suzumiya"),
        Self(id: "shimaima", title: "姐妹。", directory: "Shimaima"),
        Self(id: "daibanchougaiden", title: "大番长外传", directory: "DaibanchouGaiden"),
        Self(id: "cosplaylemon", title: "Cosplay柠檬", directory: "CosplayLemon"),
        Self(id: "whiphoney", title: "奶油哈尼", directory: "WhipHoney"),
        Self(id: "onimusu", title: "鬼女", directory: "Onimusu"),
        Self(id: "progrx", title: "职业GRX", directory: "ProGrx"),
        Self(id: "dpsvern", title: "D.P.S. Ver_N", directory: "DpsVerN"),
        Self(id: "sukiirono", title: "透色", directory: "Sukiirono"),
        Self(id: "girls", title: "Girls", directory: "Girls"),
        Self(id: "debut", title: "DEBUT", directory: "Debut"),
        Self(id: "harukavsesca", title: "超昂闪忍遥 遥VS艾斯卡蕾雅", directory: "HarukaVsEsca"),
        Self(id: "harukaninja", title: "超昂闪忍遥 疾风！？忍者大作战", directory: "HarukaNinja"),
        Self(id: "megane", title: "眼镜梅与暑假", directory: "Megane"),
        Self(id: "rachelsakura", title: "蕾切尔的樱贝", directory: "RachelSakura"),
        Self(id: "sabakunika", title: "沙漠的妮卡", directory: "SabakuNika"),
        Self(id: "vanishpalm", title: "Vanish! 掌中奇缘", directory: "VanishPalm"),
        Self(id: "bladebriders", title: "武想少女队", directory: "BladeBriders", hasChinese: true),
        Self(id: "dorapeko", title: "饥饿龙娘！", directory: "Dorapeko"),
        Self(id: "haniwapetit", title: "哈尼瓦暗黑开发室 迷你版", directory: "HaniwaPetit", hasChinese: true),
        Self(id: "yakata456", title: "爱丽丝之馆4・5・6", directory: "Yakata456"),
        Self(id: "uminiochite", title: "坠入苍海…", directory: "UmiNiOchite"),
        Self(id: "gakuenhyouryuu2", title: "学园漂流战记 第2话", directory: "GakuenHyouryuu2"),
        Self(id: "yousei", title: "妖精", directory: "Yousei"),
        Self(id: "tobira", title: "［扉］ -TOBIRA-", directory: "Tobira"),
        Self(id: "buroburo", title: "噗咯噗咯", directory: "Buroburo"),
        Self(id: "kudakero", title: "撞碎吧!!KUDAKERO 预告篇", directory: "Kudakero"),
        Self(id: "littlevampire", title: "小吸血鬼 Little Vampire", directory: "LittleVampire"),
        Self(id: "intruder", title: "侵入者 -樱屋敷的探索-", directory: "Intruder"),
        Self(id: "crescent", title: "新月少女", directory: "CrescentMoonGirl"),
        Self(id: "tengu", title: "危险的天狗传说", directory: "AbunaiTengu"),
        Self(id: "dps", title: "D.P.S. 梦幻程序系统", directory: "DPS"),
        Self(id: "yakata1", title: "爱丽丝之馆", directory: "Yakata1"),
        Self(id: "sdpstono", title: "Super D.P.S 远野之森", directory: "SuperDpsTono"),
        Self(id: "sdpskaizoku", title: "Super D.P.S 欢乐海盗生涯", directory: "SuperDpsKaizoku"),
        Self(id: "progomake", title: "职业学生G 附赠盘", directory: "ProstudentGOmake"),
        Self(id: "ayumihint", title: "步美物语 提示盘", directory: "AyumiHint"),
        Self(id: "ayumilive", title: "步美物语 真人版", directory: "AyumiLive"),
        Self(id: "nisenaguri", title: "伪殴打狂魔塔", directory: "NiseNaguri"),
        Self(id: "carol", title: "卡萝尔 ～圣钟鸣响之夜～", directory: "Carol"),
        Self(id: "othellot", title: "黑白棋娘", directory: "Othellot"),
        Self(id: "masquerade", title: "假面舞会", directory: "Masquerade"),
        Self(id: "dekirukana", title: "能做到吗？", directory: "Dekirukana"),
        Self(id: "tatakikoroshi", title: "敲杀太郎", directory: "Tatakikoroshi"),
        Self(id: "balloonpop", title: "气球爆破", directory: "BalloonPop"),
        Self(id: "hiyoko2", title: "高速小鸡2", directory: "Hiyoko2"),
        Self(id: "selfgame", title: "self", directory: "SelfGame"),
        Self(id: "momoiroguardian", title: "桃色守护者", directory: "MomoiroGuardian", aliases: ["Momoiro Guardian", "ももいろガーディアン", "桃色守護者", "ももんが", "Momonga"]),
        Self(id: "rance1classic", title: "兰斯I 寻找小光（原版）", directory: "Rance1Classic", aliases: ["Rance -Hikari o Motomete- (Classic)", "Rance －光を求めて－（原版）", "Rance I", "兰斯1原版", "ランスI"]),
        Self(id: "rance2classic", title: "兰斯II 反叛的少女们（原版）", directory: "Rance2Classic", aliases: ["Rance II -Hangyaku no Shoujo-tachi- (Classic)", "ランスII －反逆の少女たち－（原版）", "Rance II", "兰斯2原版", "ランスII"]),
        Self(id: "rance3classic", title: "兰斯III 利萨斯陷落（原版）", directory: "Rance3Classic", aliases: ["Rance III -Leazas Kanraku- (Classic)", "ランスIII －リーザス陥落－（原版）", "Rance III", "兰斯3原版", "ランスIII"]),
        Self(id: "dpssgfahren", title: "D.P.S. SG 飞翔的梦", directory: "DpsSgFahren", aliases: ["D.P.S. SG - Fahren Fliegen", "D.P.S. SG －Fahren Fliegen－", "Fahren Fliegen", "飛翔的夢"]),
        Self(id: "dpssgkatei", title: "D.P.S. SG 家庭教师是美妙的工作", directory: "DpsSgKatei", aliases: ["D.P.S. SG - Kateikyoushi wa Suteki na Oshigoto", "D.P.S. SG －家庭教師はステキなお仕事－", "家庭教師はステキなお仕事", "Kateikyoushi"]),
        Self(id: "dpssgnobunaga", title: "D.P.S. SG 信长的淫谋", directory: "DpsSgNobunaga", aliases: ["D.P.S. SG - Nobunaga no Inbou", "D.P.S. SG －信長の淫謀－", "信長の淫謀", "Nobunaga no Inbou"]),
        Self(id: "dpssg2antique", title: "D.P.S. SG set2 古董屋", directory: "DpsSg2Antique", aliases: ["D.P.S. SG set2 - ANTIQUE HOUSE", "D.P.S. SG set2 －ANTIQUE HOUSE－", "ANTIQUE HOUSE"]),
        Self(id: "dpssg2ikenai", title: "D.P.S. SG set2 不妙的内科体检再临", directory: "DpsSg2Ikenai", aliases: ["D.P.S. SG set2 - Ikenai Naika Kenshin Futatabi", "D.P.S. SG set2 －いけない内科検診再び－", "いけない内科検診再び"]),
        Self(id: "dpssg2akai", title: "D.P.S. SG set2 朱红之夜", directory: "DpsSg2Akai", aliases: ["D.P.S. SG set2 - Akai Yoru", "D.P.S. SG set2 －朱い夜－", "朱い夜", "Akai Yoru"]),
        Self(id: "dpssg3rabbit", title: "D.P.S. SG set3 Rabbit P4P", directory: "DpsSg3Rabbit", aliases: ["D.P.S. SG set3 - Rabbit P4P", "D.P.S. SG set3 －Rabbit P4P－", "Rabbit P4P"]),
        Self(id: "dpssg3shinkon", title: "D.P.S. SG set3 新婚物语", directory: "DpsSg3Shinkon", aliases: ["D.P.S. SG set3 - Shinkon-san Monogatari", "D.P.S. SG set3 －しんこんさんものがたり－", "しんこんさんものがたり", "新婚物語"]),
        Self(id: "dpssg3sotsugyou", title: "D.P.S. SG set3 毕业", directory: "DpsSg3Sotsugyou", aliases: ["D.P.S. SG set3 - Sotsugyou", "D.P.S. SG set3 －卒業－", "卒業", "Sotsugyou"]),
        Self(id: "fukei", title: "妇警小姐VX", directory: "FukeiSanVX", hasChinese: true, aliases: ["Fukei-san VX", "婦警さんVX", "婦警さん", "妇警小姐", "女警小姐VX", "女警VX"]),
        Self(id: "bunkasai", title: "危险的文化祭前夜", directory: "AbunaiBunkasai", aliases: ["Abunai Bunkasai Zenya", "あぶない文化祭前夜", "文化祭前夜", "危險的文化祭前夜"]),
        Self(id: "ningyo", title: "人鱼 -萝子-", directory: "NingyoTsutako", aliases: ["Ningyo -Tsutako-", "人魚 -蘿子-", "人魚－蘿子－", "蘿子", "Tsutako"])
    ]
}

struct OnlineGameManifest: Codable {
    struct Entry: Codable {
        let path: String
        let key: String
        let size: Int64
        let sha256: String
        let extract: Bool?
    }
    let gameName: String
    let baseName: String
    let files: [Entry]
    var totalBytes: Int64 { files.reduce(0) { $0 + $1.size } }

    static func safePath(_ path: String) -> Bool {
        !path.isEmpty && !path.contains("\\") && !path.contains(":") &&
        !path.unicodeScalars.contains(where: CharacterSet.controlCharacters.contains) &&
        path.split(separator: "/", omittingEmptySubsequences: false).allSatisfy {
            !$0.isEmpty && $0 != "." && $0 != ".."
        }
    }

    static func parse(_ data: Data) throws -> Self {
        guard data.count <= 4 * 1048576 else { throw ModError.message(hubText("下载清单过大")) }
        let manifest = try JSONDecoder().decode(Self.self, from: data)
        guard safePath(manifest.baseName), !manifest.baseName.contains("/"), !manifest.baseName.hasPrefix("."),
              !manifest.files.isEmpty, manifest.files.count <= 10000 else {
            throw ModError.message(hubText("游戏清单无效"))
        }
        var paths = Set<String>(), total: Int64 = 0
        for entry in manifest.files {
            let path = entry.path.precomposedStringWithCanonicalMapping.lowercased()
            let sum = total.addingReportingOverflow(entry.size)
            guard safePath(entry.path), safePath(entry.key), entry.size >= 0, !sum.overflow,
                  entry.sha256.range(of: "^[0-9a-fA-F]{64}$", options: .regularExpression) != nil,
                  paths.insert(path).inserted else { throw ModError.message(hubText("游戏清单包含不安全或重复的文件")) }
            total = sum.partialValue
        }
        for path in paths {
            var parts = path.split(separator: "/"); parts.removeLast()
            while !parts.isEmpty {
                guard !paths.contains(parts.joined(separator: "/")) else { throw ModError.message(hubText("游戏清单文件路径冲突")) }
                parts.removeLast()
            }
        }
        guard total > 0 else { throw ModError.message(hubText("游戏清单为空")) }
        return manifest
    }

    static func fetch(from baseURL: URL) async throws -> Self {
        let canonicalBase = URL(string: AliceHubCDN.canonicalURL(baseURL.absoluteString)) ?? baseURL
        let (data, response) = try await AliceHubCDN.fetchData(
            from: canonicalBase.appendingPathComponent("manifest.json"),
            timeoutInterval: 30,
            maxAttempts: 3,
            acceptJSON: true
        )
        guard response.statusCode == 200 else {
            throw ModError.message(hubText("无法获取游戏清单，请检查网络后重试"))
        }
        return try parse(data)
    }
}

extension ModGameDescriptor {
    static func resolve(for game: Game) -> ModGameDescriptor {
        if let exact = classifyGameRootDir(game.url) {
            return exact
        }
        let catalog = OnlineGame.catalogEntry(for: game)
        if let catalog, !supported.contains(where: { $0.id == catalog.id }) {
            return ModGameDescriptor.localOnly(id: "local:" + catalog.id, title: catalog.title)
        }
        if let classified = classifyDirectory(game.url) {
            return classified
        }
        if let catalog {
            return ModGameDescriptor.localOnly(id: "local:" + catalog.id, title: catalog.title)
        }
        if let key = game.artworkKey, !key.isEmpty {
            return ModGameDescriptor.localOnly(id: "local:" + key, title: game.displayName)
        }
        return ModGameDescriptor.localOnly(id: "local-dir:" + game.id, title: game.displayName)
    }
}

// BEGIN GENERATED OFFICIAL STORE CATALOG
// AUTO-GENERATED from data/official_store_links.json by scripts/generate_official_stores.py.
// Do not edit manually.

struct OfficialStoreLink: Identifiable, Hashable {
    let store: String
    let lang: String
    let url: String
    var id: String { url }

    var host: String {
        let raw = URL(string: url)?.host ?? ""
        return raw.hasPrefix("www.") ? String(raw.dropFirst(4)) : raw
    }

    func displayName(locale: Locale = .current) -> String {
        OfficialStoreCatalog.formatStoreLabel(store: store, lang: lang, locale: locale)
    }
}

enum OfficialStoreCatalog {
    private static let aliases: [String: String] = [
        "escalayerreboot": "escalayer_reboot",
    ]

    static let fallbackLinks: [OfficialStoreLink] = [
        OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"),
        OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/"),
    ]

    private static let games: [String: [OfficialStoreLink]] = [
        "alivez": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/alivez/index.html")],
        "ambivalenz": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/catalog/ambz/")],
        "atlachnacha": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/soft/atlac/index.html")],
        "ayumi": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/catalog/ayumi/index.html")],
        "ayumihint": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/catalog/ayumi/index.html")],
        "ayumilive": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "balloonpop": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "bladebriders": [OfficialStoreLink(store: "dlsite", lang: "ja", url: "https://www.dlsite.com/pro/work/=/product_id/VJ008904.html"), OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0027/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/bladebriders/")],
        "bunkasai": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "buroburo": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "carol": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "cielclaire": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/lcc/index.html")],
        "cosplaylemon": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "crescent": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "daiakuji": [OfficialStoreLink(store: "dlsite", lang: "ja", url: "https://www.dlsite.com/pro/work/=/product_id/VJ003877.html"), OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0004/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/akuji/index.html")],
        "daibanchou": [OfficialStoreLink(store: "dlsite", lang: "ja", url: "https://www.dlsite.com/pro/work/=/product_id/VJ005893.html"), OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0014/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/bancho/")],
        "daibanchougaiden": [OfficialStoreLink(store: "dlsite", lang: "ja", url: "https://www.dlsite.com/pro/work/=/product_id/VJ005893.html"), OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0014/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/yakata7/")],
        "daiteikoku": [OfficialStoreLink(store: "dlsite", lang: "ja", url: "https://www.dlsite.com/pro/work/=/product_id/VJ005786.html"), OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0013/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/daiteikoku/")],
        "dalk": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "dalkgaiden": [OfficialStoreLink(store: "dlsite", lang: "ja", url: "https://www.dlsite.com/pro/work/=/product_id/VJ009202.html"), OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0030/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/dalkg/index.html")],
        "darcrows": [OfficialStoreLink(store: "dlsite", lang: "ja", url: "https://www.dlsite.com/pro/work/=/product_id/VJ004426.html"), OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0006/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/soft/darc/index.html")],
        "debut": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "dekirukana": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "diabolique": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/diabolique_re/")],
        "dohnadohna": [OfficialStoreLink(store: "dlsite", lang: "zh-Hans", url: "https://www.dlsite.com/pro/work/=/product_id/VJ014316.html"), OfficialStoreLink(store: "dlsite", lang: "zh-Hant", url: "https://www.dlsite.com/pro/work/=/product_id/VJ015585.html"), OfficialStoreLink(store: "dlsite", lang: "ja", url: "https://www.dlsite.com/pro/work/=/product_id/VJ013965.html"), OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0053/"), OfficialStoreLink(store: "mangagamer", lang: "en", url: "https://www.mangagamer.com/r18/detail.php?product_code=1336"), OfficialStoreLink(store: "johren", lang: "en", url: "https://www.johren.games/games/download/dohna-dohna-en/"), OfficialStoreLink(store: "jast", lang: "en", url: "https://jaststore.com/games/srvn001/dohna-dohna"), OfficialStoreLink(store: "kagura", lang: "en", url: "https://www.kaguragames.com/product/dohna-dohna-lets-do-bad-things-together/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/dohnadohna/")],
        "dorapeko": [OfficialStoreLink(store: "dlsite", lang: "ja", url: "https://www.dlsite.com/pro/work/=/product_id/VJ007860.html"), OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0022/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/drapeko/")],
        "doublesensei": [OfficialStoreLink(store: "dlsite", lang: "ja", url: "https://www.dlsite.com/pro/work/=/product_id/VJ009206.html"), OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0032/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/teacher/index.html")],
        "dps": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "dpsall": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "dpssg2akai": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "dpssg2antique": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "dpssg2ikenai": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "dpssg3rabbit": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "dpssg3shinkon": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "dpssg3sotsugyou": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "dpssgfahren": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "dpssgkatei": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "dpssgnobunaga": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "dpsvern": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "drstop": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "dungeonsdolls": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "edoranze": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/edo/index.html")],
        "erumeiflower": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/yakata7/")],
        "erumeiwakare": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "escalayer": [OfficialStoreLink(store: "dlsite", lang: "ja", url: "https://www.dlsite.com/pro/work/=/product_id/VJ008694.html"), OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0025/"), OfficialStoreLink(store: "mangagamer", lang: "en", url: "https://www.mangagamer.com/r18/detail.php?product_code=305"), OfficialStoreLink(store: "gog", lang: "en", url: "https://www.gog.com/en/game/beat_angel_escalayer_r"), OfficialStoreLink(store: "jast", lang: "en", url: "https://jaststore.com/games/manga003/beat-angel-escalayer-r"), OfficialStoreLink(store: "kagura", lang: "en", url: "https://www.kaguragames.com/product/beat-angel-escalayer-r/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/escalayerreboot/")],
        "escalayer_reboot": [OfficialStoreLink(store: "dlsite", lang: "ja", url: "https://www.dlsite.com/pro/work/=/product_id/VJ008694.html"), OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0025/"), OfficialStoreLink(store: "mangagamer", lang: "en", url: "https://www.mangagamer.com/r18/detail.php?product_code=305"), OfficialStoreLink(store: "gog", lang: "en", url: "https://www.gog.com/en/game/beat_angel_escalayer_r"), OfficialStoreLink(store: "jast", lang: "en", url: "https://jaststore.com/games/manga003/beat-angel-escalayer-r"), OfficialStoreLink(store: "kagura", lang: "en", url: "https://www.kaguragames.com/product/beat-angel-escalayer-r/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/escalayerreboot/")],
        "evenicle": [OfficialStoreLink(store: "dlsite", lang: "ja", url: "https://www.dlsite.com/pro/work/=/product_id/VJ009220.html"), OfficialStoreLink(store: "steam", lang: "en", url: "https://store.steampowered.com/app/955560/"), OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0028/"), OfficialStoreLink(store: "mangagamer", lang: "en", url: "https://www.mangagamer.com/r18/detail.php?product_code=293"), OfficialStoreLink(store: "gog", lang: "en", url: "https://www.gog.com/en/game/evenicle"), OfficialStoreLink(store: "jast", lang: "en", url: "https://jaststore.com/games/manga001/evenicle"), OfficialStoreLink(store: "kagura", lang: "en", url: "https://www.kaguragames.com/product/evenicle/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/evenicle/")],
        "evenicle2": [OfficialStoreLink(store: "dlsite", lang: "ja", url: "https://www.dlsite.com/pro/work/=/product_id/VJ012466.html"), OfficialStoreLink(store: "dlsite", lang: "en", url: "https://www.dlsite.com/pro/work/=/product_id/VJ015075.html"), OfficialStoreLink(store: "steam", lang: "en", url: "https://store.steampowered.com/app/1350710/"), OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0047/"), OfficialStoreLink(store: "mangagamer", lang: "en", url: "https://www.mangagamer.com/r18/detail.php?product_code=1268"), OfficialStoreLink(store: "gog", lang: "en", url: "https://www.gog.com/en/game/evenicle_2"), OfficialStoreLink(store: "johren", lang: "en", url: "https://www.johren.games/games/download/evenicle-en/"), OfficialStoreLink(store: "jast", lang: "en", url: "https://jaststore.com/games/alcsft001/evenicle-2"), OfficialStoreLink(store: "kagura", lang: "en", url: "https://www.kaguragames.com/product/evenicle-2/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/evenicle2/")],
        "evenicle2rance": [OfficialStoreLink(store: "dlsite", lang: "ja", url: "https://www.dlsite.com/pro/work/=/product_id/VJ012466.html"), OfficialStoreLink(store: "dlsite", lang: "en", url: "https://www.dlsite.com/pro/work/=/product_id/VJ015075.html"), OfficialStoreLink(store: "steam", lang: "en", url: "https://store.steampowered.com/app/1350710/"), OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0047/"), OfficialStoreLink(store: "mangagamer", lang: "en", url: "https://www.mangagamer.com/r18/detail.php?product_code=1268"), OfficialStoreLink(store: "gog", lang: "en", url: "https://www.gog.com/en/game/evenicle_2"), OfficialStoreLink(store: "johren", lang: "en", url: "https://www.johren.games/games/download/evenicle-en/"), OfficialStoreLink(store: "jast", lang: "en", url: "https://jaststore.com/games/alcsft001/evenicle-2"), OfficialStoreLink(store: "kagura", lang: "en", url: "https://www.kaguragames.com/product/evenicle-2/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "eveniclegaiden": [OfficialStoreLink(store: "dlsite", lang: "ja", url: "https://www.dlsite.com/pro/work/=/product_id/VJ009318.html"), OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0039"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://blog.alicesoft.com/archives/4411505.html")],
        "eveniclerance": [OfficialStoreLink(store: "dlsite", lang: "ja", url: "https://www.dlsite.com/pro/work/=/product_id/VJ009220.html"), OfficialStoreLink(store: "steam", lang: "en", url: "https://store.steampowered.com/app/955560/"), OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0028/"), OfficialStoreLink(store: "mangagamer", lang: "en", url: "https://www.mangagamer.com/r18/detail.php?product_code=293"), OfficialStoreLink(store: "gog", lang: "en", url: "https://www.gog.com/en/game/evenicle"), OfficialStoreLink(store: "jast", lang: "en", url: "https://jaststore.com/games/manga001/evenicle"), OfficialStoreLink(store: "kagura", lang: "en", url: "https://www.kaguragames.com/product/evenicle/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "fukei": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/rance6/rance.html")],
        "funnybee": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/catalog/bee/")],
        "gakuenhyouryuu": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "gakuenhyouryuu2": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "gakuenking": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "gakuenkingex": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "galzoo": [OfficialStoreLink(store: "dlsite", lang: "ja", url: "https://www.dlsite.com/pro/work/=/product_id/VJ009204.html"), OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0029/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/galzoo/")],
        "girls": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "haharanman": [OfficialStoreLink(store: "dlsite", lang: "ja", url: "https://www.dlsite.com/pro/work/=/product_id/VJ012614.html"), OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0049/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/haharanman/")],
        "haniwapetit": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/pastelchime3/spec/index.html")],
        "haruka": [OfficialStoreLink(store: "dlsite", lang: "ja", url: "https://www.dlsite.com/pro/work/=/product_id/VJ004563.html"), OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0008/"), OfficialStoreLink(store: "mangagamer", lang: "en", url: "https://www.mangagamer.com/r18/detail.php?product_code=163"), OfficialStoreLink(store: "gog", lang: "en", url: "https://www.gog.com/en/game/beat_blades_haruka"), OfficialStoreLink(store: "jast", lang: "en", url: "https://jaststore.com/games/manga002/beat-blades-haruka"), OfficialStoreLink(store: "kagura", lang: "en", url: "https://www.kaguragames.com/product/beat-blades-haruka/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/haruka/")],
        "harukaninja": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/alice2010/index.html")],
        "harukavsesca": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/escalayerreboot/")],
        "haruurare": [OfficialStoreLink(store: "dmm_pkg", lang: "ja", url: "https://www.dmm.co.jp/mono/pcgame/-/detail/=/cid=storeapc0010903/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/dohnadohna/")],
        "hiyoko2": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "hokenshitsu": [OfficialStoreLink(store: "dlsite", lang: "ja", url: "https://www.dlsite.com/pro/work/=/product_id/VJ009209.html"), OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0035/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/hoken/index.html")],
        "hushaby": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "ikusamiko": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "intruder": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "ixseal": [OfficialStoreLink(store: "dlsite", lang: "ja", url: "https://www.dlsite.com/pro/work/=/product_id/VJ011150.html"), OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0045/"), OfficialStoreLink(store: "mangagamer", lang: "en", url: "https://www.mangagamer.com/r18/detail.php?product_code=348"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/ixseal/")],
        "kaerualice": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "kaerunyo": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/soft/kaeru/index.html")],
        "kamunagara": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/alice2010/index.html")],
        "katsumi": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "kichikuou": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "koredps": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "kudakero": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "littlevampire": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "maidnosusume": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "majonoshokuzai": [OfficialStoreLink(store: "dlsite", lang: "ja", url: "https://www.dlsite.com/pro/work/=/product_id/VJ004358.html"), OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0005/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/majo/index.html")],
        "maman": [OfficialStoreLink(store: "dlsite", lang: "ja", url: "https://www.dlsite.com/pro/work/=/product_id/VJ010640.html"), OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0044/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/heartfulmaman/index.html")],
        "mamanyonyo": [OfficialStoreLink(store: "dlsite", lang: "ja", url: "https://www.dlsite.com/pro/work/=/product_id/VJ009203.html"), OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0031/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/ma2nyo2/")],
        "mamatoto": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/soft/mamatoto/index.html")],
        "mamorigami": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/soft/mamori/index.html")],
        "manana1": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/rance6/")],
        "manana2": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/manana/")],
        "manana3": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/yakata7/")],
        "manana4": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/manana/")],
        "manana5": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/pastel2/index.html")],
        "masquerade": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "megane": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/alice2010/index.html")],
        "momoiroguardian": [OfficialStoreLink(store: "dlsite", lang: "ja", url: "https://www.dlsite.com/pro/work/=/product_id/VJ009210.html"), OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0033/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/momonga/index.html")],
        "mugenhouyou": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/catalog/mugen/")],
        "nightdemon": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/demon/index.html")],
        "ningengari": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "ningyo": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "nisenaguri": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "ojousama": [OfficialStoreLink(store: "dlsite", lang: "ja", url: "https://www.dlsite.com/pro/work/=/product_id/VJ009207.html"), OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0037/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/iinari/index.html")],
        "okusamajun": [OfficialStoreLink(store: "dlsite", lang: "zh-Hans", url: "https://www.dlsite.com/pro/work/=/product_id/VJ015281.html"), OfficialStoreLink(store: "dlsite", lang: "ja", url: "https://www.dlsite.com/pro/work/=/product_id/VJ015275.html"), OfficialStoreLink(store: "dlsite", lang: "en", url: "https://www.dlsite.com/pro/work/=/product_id/VJ015278.html"), OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0054/"), OfficialStoreLink(store: "mangagamer", lang: "en", url: "https://www.mangagamer.com/r18/detail.php?product_code=1286"), OfficialStoreLink(store: "johren", lang: "en", url: "https://www.johren.games/games/download/ahousewifesntrroute-en/"), OfficialStoreLink(store: "jast", lang: "en", url: "https://jaststore.com/games/alcsft002-demo/a-housewife-s-healing-touch-prologue"), OfficialStoreLink(store: "kagura", lang: "en", url: "https://www.kaguragames.com/product/a-housewifes-healing-touch-prologue/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/okusama/?220428")],
        "okusamantr": [OfficialStoreLink(store: "dlsite", lang: "zh-Hans", url: "https://www.dlsite.com/pro/work/=/product_id/VJ015281.html"), OfficialStoreLink(store: "dlsite", lang: "ja", url: "https://www.dlsite.com/pro/work/=/product_id/VJ015275.html"), OfficialStoreLink(store: "dlsite", lang: "en", url: "https://www.dlsite.com/pro/work/=/product_id/VJ015278.html"), OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0054/"), OfficialStoreLink(store: "mangagamer", lang: "en", url: "https://www.mangagamer.com/r18/detail.php?product_code=1286"), OfficialStoreLink(store: "johren", lang: "en", url: "https://www.johren.games/games/download/ahousewifesntrroute-en/"), OfficialStoreLink(store: "jast", lang: "en", url: "https://jaststore.com/games/alcsft002-demo/a-housewife-s-healing-touch-prologue"), OfficialStoreLink(store: "kagura", lang: "en", url: "https://www.kaguragames.com/product/a-housewifes-healing-touch-prologue/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/okusama/?220428")],
        "onimusu": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "onlyyou": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "onlyyourecross": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/onlyyou/index.html")],
        "othellot": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "otomesenki": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "oudouyuusha": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "oyakorankan": [OfficialStoreLink(store: "dlsite", lang: "ja", url: "https://www.dlsite.com/pro/work/=/product_id/VJ007241.html"), OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0019/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/oyakorankan/index.html")],
        "pascha3": [OfficialStoreLink(store: "dlsite", lang: "ja", url: "https://www.dlsite.com/pro/work/=/product_id/VJ007518.html"), OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0021/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/pastelchime3/")],
        "paschacpp": [OfficialStoreLink(store: "dlsite", lang: "ja", url: "https://www.dlsite.com/pro/work/=/product_id/VJ007470.html"), OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0020/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/pastelccplus/")],
        "pastelchime": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/soft/pastel/index.html")],
        "pastelchime2": [OfficialStoreLink(store: "dlsite", lang: "ja", url: "https://www.dlsite.com/pro/work/=/product_id/VJ007470.html"), OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0020/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/pastel2/index.html")],
        "persiom": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/soft/persiom/index.html")],
        "progomake": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "progrx": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "prostudentg": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "prostudentgood": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/soft/progood/index.html")],
        "rachelsakura": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/alice2010/index.html")],
        "rance01": [OfficialStoreLink(store: "dlsite", lang: "ja", url: "https://www.dlsite.com/pro/work/=/product_id/VJ007902.html"), OfficialStoreLink(store: "steam", lang: "zh-Hans", url: "https://store.steampowered.com/app/3867130/"), OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0023/"), OfficialStoreLink(store: "mangagamer", lang: "en", url: "https://www.mangagamer.com/r18/detail.php?product_code=299"), OfficialStoreLink(store: "gog", lang: "en", url: "https://www.gog.com/en/game/rance_01_02"), OfficialStoreLink(store: "jast", lang: "en", url: "https://jaststore.com/games/manga004/rance-01-02"), OfficialStoreLink(store: "kagura", lang: "en", url: "https://www.kaguragames.com/product/rance-01-02/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/rance01/")],
        "rance02": [OfficialStoreLink(store: "mangagamer", lang: "en", url: "https://www.mangagamer.com/r18/detail.php?product_code=299"), OfficialStoreLink(store: "gog", lang: "en", url: "https://www.gog.com/en/game/rance_01_02"), OfficialStoreLink(store: "jast", lang: "en", url: "https://jaststore.com/games/manga004/rance-01-02"), OfficialStoreLink(store: "kagura", lang: "en", url: "https://www.kaguragames.com/product/rance-01-02/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/rance35th/")],
        "rance03": [OfficialStoreLink(store: "dlsite", lang: "zh-Hans", url: "https://www.dlsite.com/pro/work/=/product_id/VJ01002849.html"), OfficialStoreLink(store: "dlsite", lang: "ja", url: "https://www.dlsite.com/pro/work/=/product_id/VJ009553.html"), OfficialStoreLink(store: "steam", lang: "zh-Hans", url: "https://store.steampowered.com/app/3867190/"), OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0038/"), OfficialStoreLink(store: "mangagamer", lang: "en", url: "https://www.mangagamer.com/r18/detail.php?product_code=347"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/rance03/")],
        "rance04": [OfficialStoreLink(store: "dmm_pkg", lang: "ja", url: "https://www.dmm.co.jp/mono/pcgame/-/detail/=/cid=505apc14649/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/rance35th/")],
        "rance06": [OfficialStoreLink(store: "dlsite", lang: "ja", url: "https://www.dlsite.com/pro/work/=/product_id/VJ006497.html"), OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0016/"), OfficialStoreLink(store: "mangagamer", lang: "en", url: "https://www.mangagamer.com/r18/detail.php?product_code=247"), OfficialStoreLink(store: "gog", lang: "en", url: "https://www.gog.com/en/game/rance_vi_5d"), OfficialStoreLink(store: "jast", lang: "en", url: "https://jaststore.com/games/manga005/rance-5-d-vi"), OfficialStoreLink(store: "kagura", lang: "en", url: "https://www.kaguragames.com/product/rance-vi-5d/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/rance6/")],
        "rance08": [OfficialStoreLink(store: "dlsite", lang: "ja", url: "https://www.dlsite.com/pro/work/=/product_id/VJ012123.html"), OfficialStoreLink(store: "steam", lang: "zh-Hans", url: "https://store.steampowered.com/app/3867160/"), OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0048/"), OfficialStoreLink(store: "mangagamer", lang: "en", url: "https://www.mangagamer.com/r18/detail.php?product_code=303"), OfficialStoreLink(store: "gog", lang: "en", url: "https://www.gog.com/en/game/rance_quest_magnum"), OfficialStoreLink(store: "jast", lang: "en", url: "https://jaststore.com/games/manga007/rance-quest-magnum"), OfficialStoreLink(store: "kagura", lang: "en", url: "https://www.kaguragames.com/product/rance-quest-magnum/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/rance8/index.html")],
        "rance09": [OfficialStoreLink(store: "dlsite", lang: "ja", url: "https://www.dlsite.com/pro/work/=/product_id/VJ008529.html"), OfficialStoreLink(store: "steam", lang: "zh-Hans", url: "https://store.steampowered.com/app/3867180/"), OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0024/"), OfficialStoreLink(store: "mangagamer", lang: "en", url: "https://www.mangagamer.com/r18/detail.php?product_code=314"), OfficialStoreLink(store: "gog", lang: "en", url: "https://www.gog.com/en/game/rance_ix_the_helmanian_revolution"), OfficialStoreLink(store: "jast", lang: "en", url: "https://jaststore.com/games/manga008/rance-ix-the-helmanian-revolution"), OfficialStoreLink(store: "kagura", lang: "en", url: "https://www.kaguragames.com/product/rance-ix-the-helmanian-revolution/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/rance9/")],
        "rance10": [OfficialStoreLink(store: "dlsite", lang: "zh-Hans", url: "https://www.dlsite.com/pro/work/=/product_id/VJ013573.html"), OfficialStoreLink(store: "dlsite", lang: "ja", url: "https://www.dlsite.com/pro/work/=/product_id/VJ011759.html"), OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0046/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/rance10/")],
        "rance1classic": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/rance6/rance.html")],
        "rance1digest": [OfficialStoreLink(store: "dlsite", lang: "ja", url: "https://www.dlsite.com/pro/work/=/product_id/VJ007902.html"), OfficialStoreLink(store: "steam", lang: "zh-Hans", url: "https://store.steampowered.com/app/3867130/"), OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0023/"), OfficialStoreLink(store: "mangagamer", lang: "en", url: "https://www.mangagamer.com/r18/detail.php?product_code=299"), OfficialStoreLink(store: "gog", lang: "en", url: "https://www.gog.com/en/game/rance_01_02"), OfficialStoreLink(store: "jast", lang: "en", url: "https://jaststore.com/games/manga004/rance-01-02"), OfficialStoreLink(store: "kagura", lang: "en", url: "https://www.kaguragames.com/product/rance-01-02/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/rance6/rance.html")],
        "rance2classic": [OfficialStoreLink(store: "dlsite", lang: "ja", url: "https://www.dlsite.com/pro/work/=/product_id/VJ01001156.html"), OfficialStoreLink(store: "steam", lang: "zh-Hans", url: "https://store.steampowered.com/app/3867130/"), OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0060/"), OfficialStoreLink(store: "mangagamer", lang: "en", url: "https://www.mangagamer.com/r18/detail.php?product_code=299"), OfficialStoreLink(store: "gog", lang: "en", url: "https://www.gog.com/en/game/rance_01_02"), OfficialStoreLink(store: "jast", lang: "en", url: "https://jaststore.com/games/manga004/rance-01-02"), OfficialStoreLink(store: "kagura", lang: "en", url: "https://www.kaguragames.com/product/rance-01-02/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/rance6/rance.html")],
        "rance3classic": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "rance41": [OfficialStoreLink(store: "dmm_pkg", lang: "ja", url: "https://www.dmm.co.jp/mono/pcgame/-/detail/=/cid=505apc14649/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/rance35th/")],
        "rance42": [OfficialStoreLink(store: "dmm_pkg", lang: "ja", url: "https://www.dmm.co.jp/mono/pcgame/-/detail/=/cid=505apc14649/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/rance35th/")],
        "rance5d": [OfficialStoreLink(store: "dlsite", lang: "ja", url: "https://www.dlsite.com/pro/work/=/product_id/VJ008637.html"), OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0026/"), OfficialStoreLink(store: "mangagamer", lang: "en", url: "https://www.mangagamer.com/r18/detail.php?product_code=247"), OfficialStoreLink(store: "gog", lang: "en", url: "https://www.gog.com/en/game/rance_vi_5d"), OfficialStoreLink(store: "jast", lang: "en", url: "https://jaststore.com/games/manga005/rance-5-d-vi"), OfficialStoreLink(store: "kagura", lang: "en", url: "https://www.kaguragames.com/product/rance-vi-5d/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/rance5d/index.html")],
        "rance6after": [OfficialStoreLink(store: "dlsite", lang: "ja", url: "https://www.dlsite.com/pro/work/=/product_id/VJ006497.html"), OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0016/"), OfficialStoreLink(store: "mangagamer", lang: "en", url: "https://www.mangagamer.com/r18/detail.php?product_code=247"), OfficialStoreLink(store: "gog", lang: "en", url: "https://www.gog.com/en/game/rance_vi_5d"), OfficialStoreLink(store: "jast", lang: "en", url: "https://jaststore.com/games/manga005/rance-5-d-vi"), OfficialStoreLink(store: "kagura", lang: "en", url: "https://www.kaguragames.com/product/rance-vi-5d/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/yakata7/")],
        "reishiki": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/soft/zero/index.html")],
        "sabakunika": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/alice2010/index.html")],
        "saboten": [OfficialStoreLink(store: "dlsite", lang: "ja", url: "https://www.dlsite.com/pro/work/=/product_id/VJ009205.html"), OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0034/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/saboten/index.html")],
        "sanbiki": [OfficialStoreLink(store: "dlsite", lang: "zh-Hans", url: "https://www.dlsite.com/pro/work/=/product_id/VJ014188.html"), OfficialStoreLink(store: "dlsite", lang: "ja", url: "https://www.dlsite.com/pro/work/=/product_id/VJ004938.html"), OfficialStoreLink(store: "steam", lang: "zh-Hans", url: "https://store.steampowered.com/app/3867170/"), OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0009/"), OfficialStoreLink(store: "mangagamer", lang: "en", url: "https://www.mangagamer.com/r18/detail.php?product_code=296"), OfficialStoreLink(store: "gog", lang: "en", url: "https://www.gog.com/en/game/sengoku_rance"), OfficialStoreLink(store: "jast", lang: "en", url: "https://jaststore.com/games/manga006/sengoku-rance"), OfficialStoreLink(store: "kagura", lang: "en", url: "https://www.kaguragames.com/product/sengoku-rance/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://blog.alicesoft.com/archives/3457008.html")],
        "sdpskaizoku": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "sdpsmaria": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "sdpstono": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "seeinao": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/soft/ao/index.html")],
        "selfgame": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "sengokurance": [OfficialStoreLink(store: "dlsite", lang: "zh-Hans", url: "https://www.dlsite.com/pro/work/=/product_id/VJ014188.html"), OfficialStoreLink(store: "dlsite", lang: "ja", url: "https://www.dlsite.com/pro/work/=/product_id/VJ004938.html"), OfficialStoreLink(store: "steam", lang: "zh-Hans", url: "https://store.steampowered.com/app/3867170/"), OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0009/"), OfficialStoreLink(store: "mangagamer", lang: "en", url: "https://www.mangagamer.com/r18/detail.php?product_code=296"), OfficialStoreLink(store: "gog", lang: "en", url: "https://www.gog.com/en/game/sengoku_rance"), OfficialStoreLink(store: "jast", lang: "en", url: "https://jaststore.com/games/manga006/sengoku-rance"), OfficialStoreLink(store: "kagura", lang: "en", url: "https://www.kaguragames.com/product/sengoku-rance/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/rance7/index.html")],
        "shamanssanctuary": [OfficialStoreLink(store: "dlsite", lang: "ja", url: "https://www.dlsite.com/pro/work/=/product_id/VJ005275.html"), OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0012/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/mankuchu/index.html")],
        "shimaima": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/yakata7/")],
        "sukiirono": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "suzumiya": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/yakata7/")],
        "tatakikoroshi": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "tengu": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "tobira": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "toushin1": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "toushin2": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "toushin2sp": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "toushin3": [OfficialStoreLink(store: "dlsite", lang: "ja", url: "https://www.dlsite.com/pro/work/=/product_id/VJ004564.html"), OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0007/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/toushin3/index.html")],
        "tsumamigui": [OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0010/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/tsuma/")],
        "tsumamigui2": [OfficialStoreLink(store: "dlsite", lang: "ja", url: "https://www.dlsite.com/pro/work/=/product_id/VJ005231.html"), OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0011/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "tsumamigui3": [OfficialStoreLink(store: "dlsite", lang: "ja", url: "https://www.dlsite.com/pro/work/=/product_id/VJ009980.html"), OfficialStoreLink(store: "steam", lang: "zh-Hans", url: "https://store.steampowered.com/app/4142530/"), OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0040/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/tsumamigui3/")],
        "tsumamigui3jun": [OfficialStoreLink(store: "dlsite", lang: "ja", url: "https://www.dlsite.com/pro/work/=/product_id/VJ010256.html"), OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0042/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "tsumamigui3ntr": [OfficialStoreLink(store: "dlsite", lang: "ja", url: "https://www.dlsite.com/pro/work/=/product_id/VJ010256.html"), OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0042/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "tsumasakura": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/special/sakuragai/index.html")],
        "tsumashibori": [OfficialStoreLink(store: "dlsite", lang: "ja", url: "https://www.dlsite.com/pro/work/=/product_id/VJ007083.html"), OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0018/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/tsumasibori/")],
        "uminiochite": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "vanish": [OfficialStoreLink(store: "dlsite", lang: "ja", url: "https://www.dlsite.com/pro/work/=/product_id/VJ009208.html"), OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0036/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/banishu/index.html")],
        "vanishpalm": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/alice2010/index.html")],
        "waidonyo": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/alice2010/")],
        "whiphoney": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "yakata1": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "yakata2": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "yakata3": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "yakata456": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
        "yorugakuru": [OfficialStoreLink(store: "dlsite", lang: "ja", url: "https://www.dlsite.com/pro/work/=/product_id/VJ01002141.html"), OfficialStoreLink(store: "steam", lang: "zh-Hans", url: "https://store.steampowered.com/app/2901150/"), OfficialStoreLink(store: "fanza", lang: "ja", url: "https://dlsoft.dmm.co.jp/detail/alice_0061/"), OfficialStoreLink(store: "gog", lang: "en", url: "https://www.gog.com/en/game/yoru_ga_kuru_square_of_the_moon_remastered"), OfficialStoreLink(store: "kagura", lang: "en", url: "https://www.kaguragames.com/product/yoru-ga-kuru-square-of-the-moon-remastered/"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/yorugakurur/")],
        "yousei": [OfficialStoreLink(store: "dlsite_maker", lang: "ja", url: "https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html"), OfficialStoreLink(store: "alicesoft", lang: "ja", url: "https://www.alicesoft.com/")],
    ]

    static func resolveGameID(_ rawID: String?) -> String {
        let key = (rawID ?? "").trimmingCharacters(in: .whitespacesAndNewlines).lowercased()
        return aliases[key] ?? key
    }

    static func links(for gameID: String?) -> [OfficialStoreLink] {
        let canonical = resolveGameID(gameID)
        return games[canonical] ?? fallbackLinks
    }

    static func formatStoreLabel(store: String, lang: String, locale: Locale = .current) -> String {
        let code = locale.identifier.lowercased()
        let isZh = code.hasPrefix("zh")
        let isJa = code.hasPrefix("ja")
        let langTag: String
        switch lang {
        case "zh-Hans": langTag = isZh ? "官方简体中文" : (isJa ? "公式簡体字中国語" : "Simplified Chinese")
        case "zh-Hant": langTag = isZh ? "官方繁体中文" : (isJa ? "公式繁体字中国語" : "Traditional Chinese")
        case "en": langTag = isZh ? "英文版" : (isJa ? "英語版" : "English")
        default: langTag = isZh ? "日文原版" : (isJa ? "日本語版" : "Japanese")
        }
        switch store {
        case "dlsite": return "DLsite · \(langTag)"
        case "steam": return "Steam · \(langTag)"
        case "fanza": return isZh ? "FANZA / DMM · 数字版" : (isJa ? "FANZA / DMM・DL版" : "FANZA / DMM · Digital")
        case "mangagamer": return "MangaGamer · \(langTag)"
        case "gog": return "GOG · \(langTag)"
        case "johren": return "Johren · \(langTag)"
        case "jast": return "JAST USA · \(langTag)"
        case "kagura": return "Kagura Games · \(langTag)"
        case "dmm_pkg": return isZh ? "DMM / FANZA · 合集/实体版" : (isJa ? "DMM / FANZA・パッケージ" : "DMM / FANZA · Package")
        case "dlsite_maker": return isZh ? "DLsite · AliceSoft 官方社团页" : (isJa ? "DLsite・アリスソフト公式ページ" : "DLsite · AliceSoft Catalog")
        case "alicesoft": return isZh ? "AliceSoft 官网" : (isJa ? "アリスソフト公式サイト" : "AliceSoft Official Site")
        default: return store
        }
    }
}
// END GENERATED OFFICIAL STORE CATALOG
