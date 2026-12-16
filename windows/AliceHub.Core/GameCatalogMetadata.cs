// Generated from Android GameCatalog.kt, GameSortMetadata.kt, and strings.xml
namespace AliceHub.Core;

public sealed record CatalogGameDescriptor(
    string Id,
    int CatalogOrder,
    GameEngine Engine,
    string TitleEn,
    string TitleZh,
    string TitleJa,
    string DefaultDirName,
    string? ExpectedAinName,
    string ManifestUrl,
    bool HasChinese,
    bool SupportsMultiInstance,
    string? ReleaseDate,
    double? Rating)
{
    public string GetLocalizedTitle(string lang) => lang switch
    {
        "zh" => !string.IsNullOrWhiteSpace(TitleZh) ? TitleZh : TitleEn,
        "ja" => !string.IsNullOrWhiteSpace(TitleJa) ? TitleJa : TitleEn,
        _ => TitleEn,
    };

    public string EngineDisplayName => Engine switch
    {
        GameEngine.System4 => "System 4",
        GameEngine.System35 => "System 3.5",
        GameEngine.System3 => "System 1–3",
        _ => "Unknown",
    };
}

public static class GameCatalogMetadata
{
    public static IReadOnlyList<CatalogGameDescriptor> All { get; } =
    [
        new("rance10", 0, GameEngine.System4, "Rance 10: Showdown", "兰斯10 决战", "ランス10 決戦", "Rance10", "Rance10.ain", "https://alicehub.000.moe/rance10/manifest.json", true, true, "2018-02-23", 90.7),
        new("dohnadohna", 1, GameEngine.System4, "Dohna Dohna: Let's Do Bad Things Together", "多娜多娜 一起来干坏事吧", "ドーナドーナ いっしょにわるいことをしよう", "dohnadohna", "dohnadohna.ain", "https://alicehub.000.moe/dohnadohna/manifest.json", true, false, "2020-11-27", 80.4),
        new("evenicle", 2, GameEngine.System4, "Evenicle", "夏娃年代记", "イブニクル", "Evenicle", "Evenicle.ain", "https://alicehub.000.moe/evenicle/manifest.json", true, false, "2015-04-24", 76.8),
        new("evenicle2", 3, GameEngine.System4, "Evenicle 2", "夏娃年代记2", "イブニクル2", "Evenicle2", "Evenicle2.ain", "https://alicehub.000.moe/evenicle2/manifest.json", true, false, "2019-02-22", 74.1),
        new("rance01", 4, GameEngine.System4, "Rance 01: Quest for Hikari", "兰斯01 寻找小光", "ランス01 光をもとめて", "Rance01", "Rance01.ain", "https://alicehub.000.moe/rance01/manifest.json", true, false, "2013-09-27", 70.9),
        new("rance02", 5, GameEngine.System4, "Rance 02: The Rebellious Maidens", "兰斯02 反叛的少女们", "ランス02 －反逆の少女たち－", "Rance02", null, "https://alicehub.000.moe/rance02/manifest.json", true, false, "2009-12-18", null),
        new("rance03", 6, GameEngine.System4, "Rance 03: Fall of Leazas", "兰斯03 利萨斯陷落", "ランス03 リーザス陥落", "Rance03", "Rance03.ain", "https://alicehub.000.moe/rance03/manifest.json", true, false, "2015-08-28", 85.4),
        new("rance04", 7, GameEngine.System35, "Rance IV: The Legacy of the Sect", "兰斯IV 教团的遗产", "ランスIV 教団の遺産", "Rance04", null, "https://alicehub.000.moe/rance04/manifest.json", true, false, "1993-12-11", 62.0),
        new("rance41", 8, GameEngine.System3, "Rance 4.1: Save the Medicine Plant!", "兰斯4.1 拯救制药厂！", "ランス4.1 ～お薬工場を救え！～", "Rance41", null, "https://alicehub.000.moe/rance41/manifest.json", true, false, "1995-12-01", 53.3),
        new("rance42", 9, GameEngine.System3, "Rance 4.2: Angel Army", "兰斯4.2 天使组", "ランス4.2 ～エンジェル組～", "Rance42", null, "https://alicehub.000.moe/rance42/manifest.json", true, false, "1995-12-08", 53.7),
        new("rance5d", 10, GameEngine.System35, "Rance 5D: The Lonely Girl", "兰斯5D", "ランス５Ｄ", "Rance5D", null, "https://alicehub.000.moe/rance5d/manifest.json", true, false, "2002-10-25", 57.5),
        new("rance06", 11, GameEngine.System4, "Rance 06: The Collapse of Zeth", "兰斯06 赛斯崩坏", "ランス06 ゼス崩壊", "Rance06", null, "https://alicehub.000.moe/rance06/manifest.json", true, false, "2004-08-27", 79.3),
        new("sengokurance", 12, GameEngine.System4, "Sengoku Rance", "战国兰斯", "戦国ランス", "SengokuRance", null, "https://alicehub.000.moe/sengokurance/manifest.json", true, true, "2006-12-15", 83.7),
        new("rance08", 13, GameEngine.System4, "Rance 08: Rance Quest Magnum", "兰斯08 兰斯Quest Magnum", "ランス08 ランスクエスト マグナム", "Rance08", null, "https://alicehub.000.moe/rance08/manifest.json", true, false, "2012-02-24", 80.0),
        new("rance09", 14, GameEngine.System4, "Rance 09: The Helman Revolution", "兰斯09 赫尔曼革命", "ランス09 ヘルマン革命", "Rance09", null, "https://alicehub.000.moe/rance09/manifest.json", true, false, "2014-04-25", 83.5),
        new("kichikuou", 15, GameEngine.System35, "Kichikuou Rance", "鬼畜王兰斯", "鬼畜王ランス", "KichikuRance", null, "https://alicehub.000.moe/kichikuou/manifest.json", true, false, "1996-12-19", 84.0),
        new("daiakuji", 16, GameEngine.System35, "Daiakuji", "大恶司", "大悪司", "Daiakuji", null, "https://alicehub.000.moe/daiakuji/manifest.json", true, false, "2001-11-30", 77.2),
        new("daibanchou", 17, GameEngine.System4, "Daibanchou: Big Bang Age", "大番长 -Big Bang Age-", "大番長 -Big Bang Age-", "Daibanchou", null, "https://alicehub.000.moe/daibanchou/manifest.json", true, false, "2003-12-19", 75.0),
        new("daiteikoku", 18, GameEngine.System4, "Daiteikoku", "大帝国", "大帝国", "Daiteikoku", null, "https://alicehub.000.moe/daiteikoku/manifest.json", true, false, "2011-04-28", 77.0),
        new("escalayer", 19, GameEngine.System35, "Beat Angel Escalayer", "超昂天使 艾斯卡蕾雅", "超昂天使エスカレイヤー", "Escalayer", "DOKI_SA.ALD", "https://alicehub.000.moe/escalayer/manifest.json", false, false, "2002-08-02", 71.7),
        new("escalayerreboot", 20, GameEngine.System4, "Beat Angel Escalayer Reboot", "超昂天使 艾斯卡蕾雅 Reboot", "超昂天使エスカレイヤー・リブート", "escalayerreboot", null, "https://alicehub.000.moe/escalayerreboot/manifest.json", false, false, null, null),
        new("galzoo", 21, GameEngine.System4, "GALZOO Island", "GALZOO艾兰德", "GALZOOアイランド", "GALZOO", null, "https://alicehub.000.moe/galzoo/manifest.json", true, false, "2005-12-09", 76.8),
        new("ixseal", 22, GameEngine.System4, "Beat Valkyrie Ixseal", "超昂神骑", "超昂神騎エクシール", "Ixseal", "Ixseal.ain", "https://alicehub.000.moe/ixseal/manifest.json", true, false, "2017-07-28", 72.0),
        new("haruka", 23, GameEngine.System4, "Beat Blades Haruka", "超昂闪忍遥", "超昂閃忍ハルカ", "Haruka", null, "https://alicehub.000.moe/haruka/manifest.json", true, false, "2008-02-29", 67.9),
        new("tsumashibori", 24, GameEngine.System4, "Tsumashibori", "妻管严", "妻しぼり", "Tsumashibori", null, "https://alicehub.000.moe/tsumashibori/manifest.json", true, false, "2006-08-04", 79.0),
        new("tsumamigui", 25, GameEngine.System35, "Tsumamigui", "妻中蜜", "妻みぐい", "Tsumamigui", null, "https://alicehub.000.moe/tsumamigui/manifest.json", true, false, "2002-03-15", 66.4),
        new("tsumamigui3", 26, GameEngine.System4, "Tsumamigui 3", "妻中蜜３", "妻みぐい３", "Tsumamigui3", null, "https://alicehub.000.moe/tsumamigui3/manifest.json", true, false, "2016-01-29", 79.5),
        new("kaerunyo", 27, GameEngine.System35, "Kaeru nyo Panyon", "回家扭·帕扭", "かえるにょ・ぱにょ～ん", "Kaerunyo", null, "https://alicehub.000.moe/kaerunyo/manifest.json", true, false, "1997-08-29", 56.4),
        new("atlachnacha", 28, GameEngine.System35, "ATLACH=NACHA", "阿特拉克=纳克亚", "アトラク＝ナクア", "AtlachNacha", null, "https://alicehub.000.moe/atlachnacha/manifest.json", true, false, "1997-12-18", 76.5),
        new("reishiki", 29, GameEngine.System35, "Zero Shiki", "零式", "零式", "Reishiki", null, "https://alicehub.000.moe/reishiki/manifest.json", true, false, "1997-12-18", 65.6),
        new("haruurare", 30, GameEngine.System4, "Haru Urare", "校内赤线区", "はるうられ -校内赤線区域-", "Haruurare", null, "https://alicehub.000.moe/haruurare/manifest.json", true, false, "2009-12-18", 65.3),
        new("okusamajun", 31, GameEngine.System4, "Okusama no Kaifuku Jutsu: Pure Love", "太太的恢复术 纯爱篇", "奥さまの回復術 純愛編", "OkusamaJun", null, "https://alicehub.000.moe/okusamajun/manifest.json", true, false, "2022-05-27", 67.3),
        new("okusamantr", 32, GameEngine.System4, "Okusama no Kaifuku Jutsu: NTR", "太太的恢复术 夺爱篇", "奥さまの回復術 奪愛編", "OkusamaNtr", null, "https://alicehub.000.moe/okusamantr/manifest.json", true, false, "2022-05-27", 67.3),
        new("evenicle2rance", 33, GameEngine.System4, "Evenicle 2 Rance", "夏娃年代记2 兰斯版", "イブニクル２ランス版", "Evenicle2Rance", null, "https://alicehub.000.moe/evenicle2rance/manifest.json", true, false, "2019-02-22", 71.1),
        new("eveniclegaiden", 34, GameEngine.System4, "Evenicle Gaiten", "夏娃年代记外典", "イブニクル外典", "EvenicleGaiden", null, "https://alicehub.000.moe/eveniclegaiden/manifest.json", true, false, "2015-06-11", 65.3),
        new("waidonyo", 35, GameEngine.System4, "Waidonyo", "异空窟探险", "わいどにょ", "Waidonyo", null, "https://alicehub.000.moe/waidonyo/manifest.json", true, false, "2009-12-18", null),
        new("rance6after", 36, GameEngine.System4, "Rance VI: Aftermath", "兰斯06 后日谈", "ランス６その後", "Rance6After", null, "https://alicehub.000.moe/rance6after/manifest.json", true, false, "2004-12-17", 63.0),
        new("yakata2", 37, GameEngine.System3, "ALICE no Yakata II", "爱丽丝之馆2", "ALICEの館II", "Yakata2", null, "https://alicehub.000.moe/yakata2/manifest.json", true, false, "1992-07-15", 58.2),
        new("sdpsmaria", 38, GameEngine.System3, "Super D.P.S.: Maria & Kanpan", "Super D.P.S 玛利亚和坎潘", "Super D.P.S マリアとカンパン", "SuperDpsMaria", null, "https://alicehub.000.moe/sdpsmaria/manifest.json", true, false, "1992-09-01", 61.2),
        new("toushin3", 39, GameEngine.System4, "Toushin Toshi III", "斗神都市3", "闘神都市III", "Toushin3", null, "https://alicehub.000.moe/toushin3/manifest.json", true, false, "2008-11-28", 74.4),
        new("oyakorankan", 40, GameEngine.System4, "Oyako Rankan", "母娘乱馆", "母娘乱館", "Oyakorankan", null, "https://alicehub.000.moe/oyakorankan/manifest.json", true, false, "2012-09-14", 78.1),
        new("yorugakuru", 41, GameEngine.System4, "Yoru ga Kuru! Remastered", "邪夜将至 Remastered", "夜が来る！ Remastered", "Yorugakuru", null, "https://alicehub.000.moe/yorugakuru/manifest.json", true, false, "2024-04-19", 66.9),
        new("rance1digest", 42, GameEngine.System4, "Rance 1 Digest", "兰斯1 摘要版", "ランス1 ダイジェスト版", "Rance1Digest", null, "https://alicehub.000.moe/rance1digest/manifest.json", true, false, "2004-08-27", 54.4),
        new("maman", 43, GameEngine.System4, "Heartful Maman", "再婚妈妈", "は～とふるママン", "Maman", "Maman.ain", "https://alicehub.000.moe/maman/manifest.json", true, false, "2017-01-27", 78.1),
        new("eveniclerance", 44, GameEngine.System4, "Evenicle Rance", "夏娃年代记 兰斯版", "イブニクル ランス版", "EvenicleRance", null, "https://alicehub.000.moe/eveniclerance/manifest.json", true, false, "2015-04-24", 67.4),
        new("haharanman", 45, GameEngine.System4, "Haha Ranman", "母烂漫", "母爛漫", "Haharanman", null, "https://alicehub.000.moe/haharanman/manifest.json", true, false, "2019-04-26", 76.7),
        new("tsumamigui2", 46, GameEngine.System35, "Tsumamigui 2", "妻中蜜2", "妻みぐい２", "Tsumamigui2", null, "https://alicehub.000.moe/tsumamigui2/manifest.json", true, false, "2003-03-28", 67.5),
        new("tsumamigui3jun", 47, GameEngine.System4, "Tsumamigui 3 Spin-off: Pure Love", "妻中蜜3 番外 纯爱篇", "妻みぐい３ スピンオフ 純愛編", "Tsumamigui3Jun", null, "https://alicehub.000.moe/tsumamigui3jun/manifest.json", true, false, "2016-06-24", 69.9),
        new("tsumamigui3ntr", 48, GameEngine.System4, "Tsumamigui 3 Spin-off: NTR", "妻中蜜3 番外 寝取篇", "妻みぐい３ スピンオフ 寝取られ編", "Tsumamigui3Ntr", null, "https://alicehub.000.moe/tsumamigui3ntr/manifest.json", true, false, "2016-06-24", 69.9),
        new("diabolique", 49, GameEngine.System35, "DiaboLiQuE", "魔鬼恋曲 DiaboLiQuE", "DiaboLiQuE－デアボリカ－", "DiaboLiQuE", null, "https://alicehub.000.moe/diabolique/manifest.json", false, false, "1998-05-28", 76.4),
        new("gakuenking", 50, GameEngine.System3, "Gakuen King", "学园KING", "学園KING －日出彦 学校をつくる－", "GakuenKING", null, "https://alicehub.000.moe/gakuenking/manifest.json", false, false, "1996-06-07", 65.1),
        new("gakuenkingex", 51, GameEngine.System35, "Gakuen King Bangai Hen", "学园KING 番外篇", "学園KING番外編", "GakuenKINGEx", null, "https://alicehub.000.moe/gakuenkingex/manifest.json", false, false, "1998-11-26", null),
        new("oudouyuusha", 52, GameEngine.System35, "Oudou Yuusha", "王道勇者", "王道勇者", "OudouYuusha", null, "https://alicehub.000.moe/oudouyuusha/manifest.json", false, false, "1998-04-02", 65.3),
        new("toushin1", 53, GameEngine.System35, "Toushin Toshi", "斗神都市", "闘神都市", "Toushin1", null, "https://alicehub.000.moe/toushin1/manifest.json", false, false, "1990-12-15", 59.9),
        new("toushin2", 54, GameEngine.System35, "Toushin Toshi II", "斗神都市II", "闘神都市II", "Toushin2", null, "https://alicehub.000.moe/toushin2/manifest.json", false, false, "1994-12-10", 76.4),
        new("darcrows", 55, GameEngine.System35, "DARCROWS", "暗鸦 DARCROWS", "DARCROWS -ダークロウズ-", "DARCROWS", null, "https://alicehub.000.moe/darcrows/manifest.json", true, false, "1999-11-18", 70.5),
        new("ikusamiko", 56, GameEngine.System35, "Ikusa Miko -Vestal Virgin-", "战巫女", "戦巫女 －Vestal virgin－", "IkusaMiko", null, "https://alicehub.000.moe/ikusamiko/manifest.json", false, false, "1997-10-30", 54.8),
        new("onlyyou", 57, GameEngine.System3, "Only You", "Only You 世纪末的朱丽叶们", "Only You －世紀末のジュリエット達－", "OnlyYou", null, "https://alicehub.000.moe/onlyyou/manifest.json", false, false, "1996-01-01", 71.2),
        new("sanbiki", 58, GameEngine.System4, "Sengoku Rance: Sanbiki", "战国兰斯 三匹が斬ったり突いたり燃やしたり", "戦国ランス～三匹が斬ったり突いたり燃やしたり～", "Sanbiki", null, "https://alicehub.000.moe/sanbiki/manifest.json", true, false, "2008-04-11", 58.1),
        new("persiom", 59, GameEngine.System35, "PERSIOM", "PERSIOM 约定汇聚之所", "PERSIOM‐約束の集う場所‐", "PERSIOM", null, "https://alicehub.000.moe/persiom/manifest.json", false, false, "2000-04-13", 65.8),
        new("seeinao", 60, GameEngine.System35, "SeeIn AO -Scene AO-", "SeeIn青 ～Scene AO～", "See In 青 －シーンAO－", "SeeInAO", null, "https://alicehub.000.moe/seeinao/manifest.json", false, false, "2000-07-06", 64.6),
        new("hushaby", 61, GameEngine.System35, "HUSHABY BABY", "HUSHABY BABY", "HUSHABY BABY", "HushabyBaby", null, "https://alicehub.000.moe/hushaby/manifest.json", false, false, "1999-09-30", 51.9),
        new("ayumi", 62, GameEngine.System3, "Ayumi-chan Monogatari", "步美物语", "あゆみちゃん物語", "AyumiChan", null, "https://alicehub.000.moe/ayumi/manifest.json", false, false, "1992-12-15", 58.9),
        new("cielclaire", 63, GameEngine.System35, "Les Chairs Cruelles", "残酷的爱恋", "シェル・クレイル～愛しあう逃避の中で～", "CielClaire", null, "https://alicehub.000.moe/cielclaire/manifest.json", false, false, "2003-06-27", 68.5),
        new("nightdemon", 64, GameEngine.System35, "Night Demon -Yume Oni-", "梦鬼 Night Demon", "ナイトデーモン－夢鬼－", "NightDemon", null, "https://alicehub.000.moe/nightdemon/manifest.json", false, false, "2003-08-29", 62.4),
        new("katsumi", 65, GameEngine.System35, "Ikenai Katsumi Sensei", "不靠谱的胜美大夫", "いけないかつみ先生", "Katsumi", null, "https://alicehub.000.moe/katsumi/manifest.json", false, false, "1997-04-25", null),
        new("drstop", 66, GameEngine.System35, "Dr.STOP!", "Dr.STOP!", "Dr.STOP!", "DrStop", null, "https://alicehub.000.moe/drstop/manifest.json", false, false, "1992-04-15", 60.0),
        new("dpsall", 67, GameEngine.System3, "D.P.S. Zenbu", "D.P.S. 全部", "D.P.S.全部", "DpsAll", null, "https://alicehub.000.moe/dpsall/manifest.json", false, false, "1995-11-10", 58.7),
        new("koredps", 68, GameEngine.System35, "Kore D.P.S.?", "这是D.P.S.？", "これD.P.S.？", "KoreDps", null, "https://alicehub.000.moe/koredps/manifest.json", false, false, "2000-12-07", null),
        new("kaerualice", 69, GameEngine.System35, "Kaeru nyo Kuni nyo Alice", "蛙国爱丽丝", "かえるにょ国にょアリス", "KaeruAlice", null, "https://alicehub.000.moe/kaerualice/manifest.json", false, false, "2000-12-07", null),
        new("prostudentg", 70, GameEngine.System3, "Prostudent G", "职业学生G", "ぷろすちゅーでんとG", "ProstudentG", null, "https://alicehub.000.moe/prostudentg/manifest.json", false, false, "1993-05-15", 69.7),
        new("prostudentgood", 71, GameEngine.System35, "Prostu★dent Good", "职业学生Good", "ぷろすちゅ★でんとGood", "ProstudentGood", null, "https://alicehub.000.moe/prostudentgood/manifest.json", false, false, "1999-01-14", 68.7),
        new("pastelchime", 72, GameEngine.System35, "Pastel Chime -Koi no Skill Up-", "粉彩铃音", "ぱすてるチャイム－恋のスキルアップ－", "PastelChime", null, "https://alicehub.000.moe/pastelchime/manifest.json", false, false, "1998-11-26", 62.4),
        new("pastelchime2", 73, GameEngine.System4, "Pastel Chime Continue", "粉彩铃音 Continue", "ぱすてるチャイムContinue", "PastelChime2", null, "https://alicehub.000.moe/pastelchime2/manifest.json", false, false, "2005-06-17", 72.6),
        new("yakata3", 74, GameEngine.System3, "ALICE no Yakata 3", "爱丽丝之馆3", "ALICEの館3", "Yakata3", null, "https://alicehub.000.moe/yakata3/manifest.json", false, false, "1995-04-01", 57.0),
        new("dalk", 75, GameEngine.System35, "DALK", "DALK", "DALK", "DALK", null, "https://alicehub.000.moe/dalk/manifest.json", false, false, "1992-12-15", 59.0),
        new("ningengari", 76, GameEngine.System35, "Ningen Gari", "人间狩猎", "人間狩り", "NingenGari", null, "https://alicehub.000.moe/ningengari/manifest.json", false, false, "1997-12-18", 57.4),
        new("paschacpp", 77, GameEngine.System4, "Pascha C++", "粉彩铃音 C++", "ぱすちゃC＋＋", "PaschaCpp", null, "https://alicehub.000.moe/paschacpp/manifest.json", false, false, "2005-12-09", 71.7),
        new("pascha3", 78, GameEngine.System4, "Pastel Chime 3 Bind Seeker", "粉彩铃音3 封神追寻者", "パステルチャイム3 バインドシーカー", "Pascha3", null, "https://alicehub.000.moe/pascha3/manifest.json", true, false, "2013-02-15", 74.8),
        new("mamatoto", 79, GameEngine.System35, "Mamatoto ~a record of war~", "妈妈托托 ～a record of war～", "ママトト ～a record of war～", "Mamatoto", null, "https://alicehub.000.moe/mamatoto/manifest.json", false, false, "1999-07-01", 67.6),
        new("onlyyourecross", 80, GameEngine.System35, "Only You -Re Cross-", "Only You -Re Cross-", "Only you -リ・クルス-", "OnlyYouReCross", null, "https://alicehub.000.moe/onlyyourecross/manifest.json", false, false, "2001-07-26", 73.5),
        new("mamorigami", 81, GameEngine.System35, "Mamorigami-sama", "守护神大人", "守り神様", "Mamorigami", null, "https://alicehub.000.moe/mamorigami/manifest.json", false, false, "1999-03-25", 66.1),
        new("ambivalenz", 82, GameEngine.System3, "AmbivalenZ -Niritsu Haihan-", "AmbivalenZ -二律背反-", "AmbivalenZ -二律背反-", "AmbivalenZ", null, "https://alicehub.000.moe/ambivalenz/manifest.json", false, false, "1994-04-28", 66.5),
        new("funnybee", 83, GameEngine.System3, "Uchuu Kaitou Funny Bee", "宇宙快盗Funny Bee", "宇宙快盗ファニーBee", "FunnyBee", null, "https://alicehub.000.moe/funnybee/manifest.json", false, false, "1994-08-10", 70.5),
        new("toushin2sp", 84, GameEngine.System3, "Toushin Toshi II - Soshite, Sorekara…", "斗神都市II 然后，从那以后…", "闘神都市II そして、それから…", "Toushin2Sp", null, "https://alicehub.000.moe/toushin2sp/manifest.json", false, false, "1995-12-08", 70.4),
        new("mugenhouyou", 85, GameEngine.System3, "Mugen Houyou", "梦幻泡影", "夢幻泡影", "MugenHouyou", null, "https://alicehub.000.moe/mugenhouyou/manifest.json", false, false, "1995-07-07", 58.2),
        new("otomesenki", 86, GameEngine.System3, "Otome Senki", "乙女战记", "乙女戦記", "OtomeSenki", null, "https://alicehub.000.moe/otomesenki/manifest.json", false, false, "1997-01-01", null),
        new("gakuenhyouryuu", 87, GameEngine.System35, "Gakuen Hyouryuu Senki", "学园漂流战记", "学園漂流戦記", "GakuenHyouryuu", null, "https://alicehub.000.moe/gakuenhyouryuu/manifest.json", false, false, "1999-07-01", 65.6),
        new("maidnosusume", 88, GameEngine.System35, "Maid no Susume", "女仆的推荐", "メイドのススメ", "MaidNoSusume", null, "https://alicehub.000.moe/maidnosusume/manifest.json", false, false, "1999-07-01", null),
        new("dalkgaiden", 89, GameEngine.System4, "Dalk Gaiden", "DALK外传", "DALK外伝", "DalkGaiden", null, "https://alicehub.000.moe/dalkgaiden/manifest.json", false, false, "2002-09-27", 58.7),
        new("mamanyonyo", 90, GameEngine.System4, "Mamanyonyo", "妈妈软软", "ままにょにょ", "Mamanyonyo", null, "https://alicehub.000.moe/mamanyonyo/manifest.json", false, false, "2003-02-07", 66.1),
        new("majonoshokuzai", 91, GameEngine.System4, "Majo no Shokuzai", "魔女的赎罪", "魔女の贖罪", "MajoNoShokuzai", null, "https://alicehub.000.moe/majonoshokuzai/manifest.json", false, false, "2004-04-16", 71.2),
        new("saboten", 92, GameEngine.System4, "Yokubari Saboten", "贪心仙人掌", "よくばりサボテン", "Saboten", null, "https://alicehub.000.moe/saboten/manifest.json", false, false, "2006-04-21", 65.6),
        new("doublesensei", 93, GameEngine.System4, "Double Sensei Life", "双倍教师生活", "だぶる先生らいふっ", "DoubleSensei", null, "https://alicehub.000.moe/doublesensei/manifest.json", false, false, "2007-06-29", 68.7),
        new("ojousama", 94, GameEngine.System4, "Ojou-sama o Iinari ni Suru Game", "让大小姐言听计从的游戏", "お嬢様をいいなりにするゲーム", "Ojousama", null, "https://alicehub.000.moe/ojousama/manifest.json", false, false, "2007-10-05", 56.8),
        new("edoranze", 95, GameEngine.System4, "Edo Ranze ~Come on! Mito Hime-sama~", "江户乱世 ～Come on!水户姬大人～", "エドランゼ ～Come on!水戸姫様～", "Edoranze", null, "https://alicehub.000.moe/edoranze/manifest.json", false, false, "2008-10-12", 58.9),
        new("vanish", 96, GameEngine.System4, "Vanish! ~Oppai no Kieta Oukoku~", "Vanish! 消失的王国", "ばにしゅ！～おっぱいの消えた王国～", "Vanish", null, "https://alicehub.000.moe/vanish/manifest.json", false, false, "2009-02-27", 64.1),
        new("hokenshitsu", 97, GameEngine.System4, "Boku Dake no Hokenshitsu", "只属于我的保健室", "僕だけの保健室", "Hokenshitsu", null, "https://alicehub.000.moe/hokenshitsu/manifest.json", false, false, "2009-07-24", 72.1),
        new("kamunagara", 98, GameEngine.System4, "Jinmu - Kamunagara -", "神武 -卡姆纳加拉-", "神武－カムナガラ－", "Kamunagara", null, "https://alicehub.000.moe/kamunagara/manifest.json", false, false, "2005-09-30", 57.7),
        new("erumeiflower", 99, GameEngine.System4, "El Mayflower", "艾尔梅花", "エルメイフラワー", "ErumeiFlower", null, "https://alicehub.000.moe/erumeiflower/manifest.json", false, false, "2004-12-17", null),
        new("erumeiwakare", 100, GameEngine.System4, "El Mayflower ~Wakare no Yoru~", "艾尔梅花 ～别离之夜～", "エルメイフラワー ～別れの夜～", "ErumeiWakare", null, "https://alicehub.000.moe/erumeiwakare/manifest.json", false, false, "2006-06-02", null),
        new("manana1", 101, GameEngine.System4, "Ultra Mahou Shoujo Manana Vol.1", "超级魔法少女玛娜娜 Vol.1", "ウルトラ魔法少女まなな Vol.1", "Manana1", null, "https://alicehub.000.moe/manana1/manifest.json", false, false, "2004-08-27", 61.1),
        new("manana2", 102, GameEngine.System4, "Ultra Mahou Shoujo Manana Vol.2", "超级魔法少女玛娜娜 Vol.2", "ウルトラ魔法少女まなな Vol.2", "Manana2", null, "https://alicehub.000.moe/manana2/manifest.json", false, false, "2004-10-11", 59.5),
        new("manana3", 103, GameEngine.System4, "Ultra Mahou Shoujo Manana Vol.3", "超级魔法少女玛娜娜 Vol.3", "ウルトラ魔法少女まなな Vol.3", "Manana3", null, "https://alicehub.000.moe/manana3/manifest.json", false, false, "2004-12-17", 59.6),
        new("manana4", 104, GameEngine.System4, "Ultra Mahou Shoujo Manana Vol.4", "超级魔法少女玛娜娜 Vol.4", "ウルトラ魔法少女まなな Vol.4", "Manana4", null, "https://alicehub.000.moe/manana4/manifest.json", false, false, "2005-05-04", 59.1),
        new("manana5", 105, GameEngine.System4, "Ultra Mahou Shoujo Manana Vol.5", "超级魔法少女玛娜娜 Vol.5", "ウルトラ魔法少女まなな Vol.5", "Manana5", null, "https://alicehub.000.moe/manana5/manifest.json", false, false, "2005-06-17", 61.8),
        new("tsumasakura", 106, GameEngine.System4, "Tsuma-tachi no Sakuragai", "妻们的樱贝", "妻たちの桜貝", "TsumaSakura", null, "https://alicehub.000.moe/tsumasakura/manifest.json", false, false, "2010-07-14", 57.9),
        new("shamanssanctuary", 107, GameEngine.System4, "Shaman's Sanctuary -Miko no Seiiki-", "巫女的圣域", "しゃーまんず・さんくちゅあり－巫女の聖域－", "ShamansSanctuary", null, "https://alicehub.000.moe/shamanssanctuary/manifest.json", false, false, "2010-11-26", 65.5),
        new("alivez", 108, GameEngine.System4, "AliveZ", "AliveZ", "AliveZ", "AliveZ", null, "https://alicehub.000.moe/alivez/manifest.json", false, false, "2008-09-26", 57.8),
        new("dungeonsdolls", 109, GameEngine.System4, "DUNGEONS & DOLLS", "DUNGEONS & DOLLS", "DUNGEONS & DOLLS", "DungeonsDolls", null, "https://alicehub.000.moe/dungeonsdolls/manifest.json", false, false, "2004-12-17", null),
        new("suzumiya", 110, GameEngine.System4, "Suzumiya Keimu Shoukan", "铃宫刑务娼馆", "鈴宮刑務娼館", "Suzumiya", null, "https://alicehub.000.moe/suzumiya/manifest.json", false, false, "2004-12-17", 65.9),
        new("shimaima", 111, GameEngine.System4, "Shimaima.", "姐妹。", "しまいま。", "Shimaima", null, "https://alicehub.000.moe/shimaima/manifest.json", false, false, "2004-12-17", 61.0),
        new("daibanchougaiden", 112, GameEngine.System4, "Daibanchou Gaiden", "大番长外传", "大番長外伝", "DaibanchouGaiden", null, "https://alicehub.000.moe/daibanchougaiden/manifest.json", false, false, "2004-12-17", null),
        new("cosplaylemon", 113, GameEngine.System4, "Cosplay Lemon", "Cosplay柠檬", "こすぷれれもん", "CosplayLemon", null, "https://alicehub.000.moe/cosplaylemon/manifest.json", false, false, "2004-12-17", null),
        new("whiphoney", 114, GameEngine.System4, "Whip Honey", "奶油哈尼", "ほいっぷハニー", "WhipHoney", null, "https://alicehub.000.moe/whiphoney/manifest.json", false, false, "2004-12-17", null),
        new("onimusu", 115, GameEngine.System4, "Onimusu", "鬼女", "オニむス", "Onimusu", null, "https://alicehub.000.moe/onimusu/manifest.json", false, false, "2004-12-17", null),
        new("progrx", 116, GameEngine.System4, "Pro GRX", "职业GRX", "ぷろGRX", "ProGrx", null, "https://alicehub.000.moe/progrx/manifest.json", false, false, "2004-12-17", null),
        new("dpsvern", 117, GameEngine.System4, "D.P.S. Ver_N", "D.P.S. Ver_N", "でーぴーえすVer_N", "DpsVerN", null, "https://alicehub.000.moe/dpsvern/manifest.json", false, false, "2004-12-17", null),
        new("sukiirono", 118, GameEngine.System4, "Sukiiro", "透色", "透色", "Sukiirono", null, "https://alicehub.000.moe/sukiirono/manifest.json", false, false, "2004-12-17", null),
        new("girls", 119, GameEngine.System4, "Girls", "Girls", "Girls", "Girls", null, "https://alicehub.000.moe/girls/manifest.json", false, false, "2004-12-17", null),
        new("debut", 120, GameEngine.System4, "DEBUT", "DEBUT", "DEBUT", "Debut", null, "https://alicehub.000.moe/debut/manifest.json", false, false, "2004-12-17", null),
        new("harukavsesca", 121, GameEngine.System4, "Choukou Sennin Haruka: Haruka VS Escalayer", "超昂闪忍遥 遥VS艾斯卡蕾雅", "超昂閃忍ハルカ ハルカVSエスカレイヤー", "HarukaVsEsca", null, "https://alicehub.000.moe/harukavsesca/manifest.json", false, false, "2009-12-18", 64.0),
        new("harukaninja", 122, GameEngine.System4, "Choukou Sennin Haruka -Shippuu!? Ninja Dai Sakusen-", "超昂闪忍遥 疾风！？忍者大作战", "超昂閃忍ハルカ ―疾風！？忍者大作戦―", "HarukaNinja", null, "https://alicehub.000.moe/harukaninja/manifest.json", false, false, "2009-12-18", 60.3),
        new("megane", 123, GameEngine.System4, "Megane no Mei to Natsuyasumi", "眼镜梅与暑假", "眼鏡のメイと夏休み", "Megane", null, "https://alicehub.000.moe/megane/manifest.json", false, false, "2009-12-18", 51.8),
        new("rachelsakura", 124, GameEngine.System4, "Rachell no Sakuragai", "蕾切尔的樱贝", "レイチェルの桜貝", "RachelSakura", null, "https://alicehub.000.moe/rachelsakura/manifest.json", false, false, "2009-12-18", 54.5),
        new("sabakunika", 125, GameEngine.System4, "Sabaku no Nikka", "沙漠的妮卡", "砂漠のニッカ", "SabakuNika", null, "https://alicehub.000.moe/sabakunika/manifest.json", false, false, "2009-12-18", 58.5),
        new("vanishpalm", 126, GameEngine.System4, "Vanish! ~Kono Te no Hira ni Oppai o~", "Vanish! 掌中奇缘", "ばにしゅ！～この手のひらにおっぱいを～", "VanishPalm", null, "https://alicehub.000.moe/vanishpalm/manifest.json", false, false, "2009-12-18", 60.9),
        new("bladebriders", 127, GameEngine.System4, "Busou Shoujotai Blade☆Briders", "武想少女队", "武想少女隊ぶれいど☆ブライダーズ", "BladeBriders", null, "https://alicehub.000.moe/bladebriders/manifest.json", true, false, "2014-10-24", 67.1),
        new("dorapeko", 128, GameEngine.System4, "Drapeko! ~Onedari Dragon to Oppai Yuusha~", "饥饿龙娘！", "どらぺこ！ ～おねだりドラゴンとおっぱい勇者～", "Dorapeko", null, "https://alicehub.000.moe/dorapeko/manifest.json", false, false, "2013-06-28", 73.6),
        new("haniwapetit", 129, GameEngine.System4, "Haniwa Yami Kaihatsushitsu Petit", "哈尼瓦暗黑开发室 迷你版", "ハニワ闇開発室ぷち", "HaniwaPetit", null, "https://alicehub.000.moe/haniwapetit/manifest.json", true, false, "2012-12-25", null),
        new("yakata456", 130, GameEngine.System35, "ALICE no Yakata 4·5·6", "爱丽丝之馆4・5・6", "アリスの館４・５・６", "Yakata456", null, "https://alicehub.000.moe/yakata456/manifest.json", false, false, "1997-12-18", null),
        new("uminiochite", 131, GameEngine.System35, "Umi ni Ochite…", "坠入苍海…", "蒼海に堕ちて…", "UmiNiOchite", null, "https://alicehub.000.moe/uminiochite/manifest.json", false, false, "1998-11-26", null),
        new("gakuenhyouryuu2", 132, GameEngine.System35, "Gakuen Hyouryuu Senki Ep. 2", "学园漂流战记 第2话", "学園漂流戦記 第2話", "GakuenHyouryuu2", null, "https://alicehub.000.moe/gakuenhyouryuu2/manifest.json", false, false, "2000-04-13", 66.8),
        new("yousei", 133, GameEngine.System35, "Yousei", "妖精", "妖精", "Yousei", null, "https://alicehub.000.moe/yousei/manifest.json", false, false, "2000-07-06", null),
        new("tobira", 134, GameEngine.System35, "[Tobira] -TOBIRA-", "［扉］ -TOBIRA-", "［扉］ -TOBIRA-", "Tobira", null, "https://alicehub.000.moe/tobira/manifest.json", false, false, "2001-04-19", null),
        new("buroburo", 135, GameEngine.System35, "Buroburo", "噗咯噗咯", "ぶろぶろ", "Buroburo", null, "https://alicehub.000.moe/buroburo/manifest.json", false, false, "2001-07-26", null),
        new("kudakero", 136, GameEngine.System35, "Atatte!! KUDAKERO Preview", "撞碎吧!!KUDAKERO 预告篇", "当たって!!KUDAKERO 予告編", "Kudakero", null, "https://alicehub.000.moe/kudakero/manifest.json", false, false, "2000-07-06", null),
        new("littlevampire", 137, GameEngine.System3, "Little Vampire", "小吸血鬼 Little Vampire", "Little Vampire", "LittleVampire", null, "https://alicehub.000.moe/littlevampire/manifest.json", false, false, "1988-05-05", 44.3),
        new("intruder", 138, GameEngine.System3, "Intruder -Sakura Yashiki no Tansaku-", "侵入者 -樱屋敷的探索-", "Intruder -桜屋敷の探索-", "Intruder", null, "https://alicehub.000.moe/intruder/manifest.json", false, false, "1989-07-15", 56.5),
        new("crescent", 139, GameEngine.System3, "CRESCENT MOON Girl", "新月少女", "クレセントムーンがぁる", "CrescentMoonGirl", null, "https://alicehub.000.moe/crescent/manifest.json", false, false, "1989-08-15", 57.6),
        new("tengu", 140, GameEngine.System3, "Abunai Tengu Densetsu", "危险的天狗传说", "あぶないてんぐ伝説", "AbunaiTengu", null, "https://alicehub.000.moe/tengu/manifest.json", false, false, "1989-10-15", 58.3),
        new("dps", 141, GameEngine.System3, "D.P.S. -Dream Program System-", "D.P.S. 梦幻程序系统", "D.P.S -Dream Program System-", "DPS", null, "https://alicehub.000.moe/dps/manifest.json", false, false, "1989-12-15", 45.0),
        new("yakata1", 142, GameEngine.System3, "ALICE no Yakata", "爱丽丝之馆", "ALICEの館", "Yakata1", null, "https://alicehub.000.moe/yakata1/manifest.json", false, false, "1990-02-15", 51.5),
        new("sdpstono", 143, GameEngine.System3, "Super D.P.S. -Tono no Mori-", "Super D.P.S 远野之森", "Super D.P.S -遠野の森-", "SuperDpsTono", null, "https://alicehub.000.moe/sdpstono/manifest.json", false, false, "1992-09-01", 61.2),
        new("sdpskaizoku", 144, GameEngine.System3, "Super D.P.S. -Ureshi Tanoshi Kaizoku Kagyou-", "Super D.P.S 欢乐海盗生涯", "Super D.P.S -うれしたのし海賊稼業-", "SuperDpsKaizoku", null, "https://alicehub.000.moe/sdpskaizoku/manifest.json", false, false, "1992-09-01", 61.2),
        new("progomake", 145, GameEngine.System3, "Prostudent G Omake", "职业学生G 附赠盘", "ぷろすちゅーでんとG おまけ", "ProstudentGOmake", null, "https://alicehub.000.moe/progomake/manifest.json", false, false, "1993-05-15", null),
        new("ayumihint", 146, GameEngine.System3, "Ayumi-chan Monogatari Hint Disk", "步美物语 提示盘", "あゆみちゃん物語 ヒントディスク", "AyumiHint", null, "https://alicehub.000.moe/ayumihint/manifest.json", false, false, "1993-11-04", null),
        new("ayumilive", 147, GameEngine.System3, "Ayumi-chan Monogatari Live Action", "步美物语 真人版", "あゆみちゃん物語 実写版", "AyumiLive", null, "https://alicehub.000.moe/ayumilive/manifest.json", false, false, "1995-01-12", null),
        new("nisenaguri", 148, GameEngine.System3, "Nise Nagurimakuri Tower", "伪殴打狂魔塔", "にせなぐりまくりたわあ", "NiseNaguri", null, "https://alicehub.000.moe/nisenaguri/manifest.json", false, false, "1995-04-01", null),
        new("carol", 149, GameEngine.System35, "Carol ~Seinaru Kane ga Hibiku Yoru~", "卡萝尔 ～圣钟鸣响之夜～", "キャロル ～聖なる鐘が響く夜～", "Carol", null, "https://alicehub.000.moe/carol/manifest.json", false, false, "2001-04-19", null),
        new("othellot", 150, GameEngine.System35, "Othellot", "黑白棋娘", "おせろっと", "Othellot", null, "https://alicehub.000.moe/othellot/manifest.json", false, false, "1999-11-18", null),
        new("masquerade", 151, GameEngine.System35, "Masquerade", "假面舞会", "マスカレイド", "Masquerade", null, "https://alicehub.000.moe/masquerade/manifest.json", false, false, "2001-04-19", null),
        new("dekirukana", 152, GameEngine.System35, "Dekiru kana?", "能做到吗？", "できるかなー？", "Dekirukana", null, "https://alicehub.000.moe/dekirukana/manifest.json", false, false, "1999-03-25", null),
        new("tatakikoroshi", 153, GameEngine.System35, "Tatakikoroshi Tarou", "敲杀太郎", "たたき殺し太郎", "Tatakikoroshi", null, "https://alicehub.000.moe/tatakikoroshi/manifest.json", false, false, "1999-07-01", null),
        new("balloonpop", 154, GameEngine.System35, "Balloon Pop", "气球爆破", "ばるーんぽっぷ", "BalloonPop", null, "https://alicehub.000.moe/balloonpop/manifest.json", false, false, "1999-03-25", null),
        new("hiyoko2", 155, GameEngine.System35, "Kousoku Hiyoko 2", "高速小鸡2", "高速ひよこ２", "Hiyoko2", null, "https://alicehub.000.moe/hiyoko2/manifest.json", false, false, "2000-04-13", null),
        new("selfgame", 156, GameEngine.System35, "self", "self", "self", "SelfGame", null, "https://alicehub.000.moe/selfgame/manifest.json", false, false, "1999-11-18", null),
        new("momoiroguardian", 157, GameEngine.System4, "Momoiro Guardian", "桃色守护者", "ももいろガーディアン", "MomoiroGuardian", null, "https://alicehub.000.moe/momoiroguardian/manifest.json", false, false, "2009-09-18", 69.2),
        new("rance1classic", 158, GameEngine.System35, "Rance -Hikari o Motomete- (Classic)", "兰斯I 寻找小光（原版）", "Rance －光を求めて－（原版）", "Rance1Classic", null, "https://alicehub.000.moe/rance1classic/manifest.json", false, false, "1989-07-15", 54.4),
        new("rance2classic", 159, GameEngine.System35, "Rance II -Hangyaku no Shoujo-tachi- (Classic)", "兰斯II 反叛的少女们（原版）", "ランスII －反逆の少女たち－（原版）", "Rance2Classic", null, "https://alicehub.000.moe/rance2classic/manifest.json", false, false, "1990-05-15", 61.9),
        new("rance3classic", 160, GameEngine.System35, "Rance III -Leazas Kanraku- (Classic)", "兰斯III 利萨斯陷落（原版）", "ランスIII －リーザス陥落－（原版）", "Rance3Classic", null, "https://alicehub.000.moe/rance3classic/manifest.json", false, false, "1991-10-15", 65.5),
        new("dpssgfahren", 161, GameEngine.System3, "D.P.S. SG - Fahren Fliegen", "D.P.S. SG 飞翔的梦", "D.P.S. SG －Fahren Fliegen－", "DpsSgFahren", null, "https://alicehub.000.moe/dpssgfahren/manifest.json", false, false, "1990-08-15", 58.2),
        new("dpssgkatei", 162, GameEngine.System3, "D.P.S. SG - Kateikyoushi wa Suteki na Oshigoto", "D.P.S. SG 家庭教师是美妙的工作", "D.P.S. SG －家庭教師はステキなお仕事－", "DpsSgKatei", null, "https://alicehub.000.moe/dpssgkatei/manifest.json", false, false, "1990-08-15", 58.2),
        new("dpssgnobunaga", 163, GameEngine.System3, "D.P.S. SG - Nobunaga no Inbou", "D.P.S. SG 信长的淫谋", "D.P.S. SG －信長の淫謀－", "DpsSgNobunaga", null, "https://alicehub.000.moe/dpssgnobunaga/manifest.json", false, false, "1990-08-15", 58.2),
        new("dpssg2antique", 164, GameEngine.System3, "D.P.S. SG set2 - ANTIQUE HOUSE", "D.P.S. SG set2 古董屋", "D.P.S. SG set2 －ANTIQUE HOUSE－", "DpsSg2Antique", null, "https://alicehub.000.moe/dpssg2antique/manifest.json", false, false, "1991-04-15", 58.1),
        new("dpssg2ikenai", 165, GameEngine.System3, "D.P.S. SG set2 - Ikenai Naika Kenshin Futatabi", "D.P.S. SG set2 不妙的内科体检再临", "D.P.S. SG set2 －いけない内科検診再び－", "DpsSg2Ikenai", null, "https://alicehub.000.moe/dpssg2ikenai/manifest.json", false, false, "1991-04-15", 58.1),
        new("dpssg2akai", 166, GameEngine.System3, "D.P.S. SG set2 - Akai Yoru", "D.P.S. SG set2 朱红之夜", "D.P.S. SG set2 －朱い夜－", "DpsSg2Akai", null, "https://alicehub.000.moe/dpssg2akai/manifest.json", false, false, "1991-04-15", 58.1),
        new("dpssg3rabbit", 167, GameEngine.System3, "D.P.S. SG set3 - Rabbit P4P", "D.P.S. SG set3 Rabbit P4P", "D.P.S. SG set3 －Rabbit P4P－", "DpsSg3Rabbit", null, "https://alicehub.000.moe/dpssg3rabbit/manifest.json", false, false, "1991-12-15", 59.4),
        new("dpssg3shinkon", 168, GameEngine.System3, "D.P.S. SG set3 - Shinkon-san Monogatari", "D.P.S. SG set3 新婚物语", "D.P.S. SG set3 －しんこんさんものがたり－", "DpsSg3Shinkon", null, "https://alicehub.000.moe/dpssg3shinkon/manifest.json", false, false, "1991-12-15", 59.4),
        new("dpssg3sotsugyou", 169, GameEngine.System3, "D.P.S. SG set3 - Sotsugyou", "D.P.S. SG set3 毕业", "D.P.S. SG set3 －卒業－", "DpsSg3Sotsugyou", null, "https://alicehub.000.moe/dpssg3sotsugyou/manifest.json", false, false, "1991-12-15", 59.4),
        new("fukei", 170, GameEngine.System3, "Fukei-san VX", "妇警小姐VX", "婦警さんVX", "FukeiSanVX", null, "https://alicehub.000.moe/fukei/manifest.json", true, false, "1989-07-15", null),
        new("bunkasai", 171, GameEngine.System3, "Abunai Bunkasai Zenya", "危险的文化祭前夜", "あぶない文化祭前夜", "AbunaiBunkasai", null, "https://alicehub.000.moe/bunkasai/manifest.json", false, false, "1992-02-10", null),
        new("ningyo", 172, GameEngine.System3, "Ningyo -Tsutako-", "人鱼 -萝子-", "人魚 -蘿子-", "NingyoTsutako", null, "https://alicehub.000.moe/ningyo/manifest.json", false, false, "1996-10-01", null),
    ];

    private static readonly Dictionary<string, CatalogGameDescriptor> ById =
        All.ToDictionary(d => d.Id, StringComparer.OrdinalIgnoreCase);

    public static CatalogGameDescriptor? FindById(string? id) =>
        !string.IsNullOrWhiteSpace(id) && ById.TryGetValue(id.Trim(), out CatalogGameDescriptor? d) ? d : null;

    /// <summary>
    /// Resolves the localized display title for a game entry according to the active UI language,
    /// preserving custom or untranslated original titles without altering persisted identities.
    /// </summary>
    public static string GetDisplayTitle(GameEntry game, string lang)
    {
        ArgumentNullException.ThrowIfNull(game);
        string? catalogId = !string.IsNullOrWhiteSpace(game.CatalogGameId)
            ? game.CatalogGameId
            : MatchCatalogGameId(game.FolderPath, game.Title, game.Engine);
        return GetDisplayTitle(catalogId, game.Title, lang);
    }

    public static string GetDisplayTitle(string? catalogId, string fallbackTitle, string lang)
    {
        if (!string.IsNullOrWhiteSpace(catalogId))
        {
            CatalogGameDescriptor? desc = FindById(catalogId);
            if (desc is not null)
            {
                string localized = desc.GetLocalizedTitle(lang);
                if (!string.IsNullOrWhiteSpace(localized))
                    return localized;
            }
        }
        return fallbackTitle;
    }

    /// <summary>
    /// Matches a scanned local game installation to an official built-in catalog ID when possible.
    /// Returns null for unknown/custom games so they stay distinct and launchable.
    /// </summary>
    public static string? MatchCatalogGameId(string folderPath, string? detectedTitle, GameEngine engine)
    {
        GameSourceMetadata sourceMeta = GameInstanceIdentity.ReadSourceMetadata(folderPath, GameLibrary.IsReparsePoint(folderPath));
        return MatchCatalogGameId(folderPath, detectedTitle, engine, sourceMeta, effectiveDir: null, effectiveFiles: null);
    }

    internal static string? MatchCatalogGameId(
        string folderPath,
        string? detectedTitle,
        GameEngine engine,
        GameSourceMetadata sourceMeta,
        string? effectiveDir,
        IReadOnlyList<string>? effectiveFiles)
    {
        if (!string.IsNullOrWhiteSpace(sourceMeta.CatalogGameId) && FindById(sourceMeta.CatalogGameId) is { } recorded)
            return recorded.Id;

        string folderName = Path.GetFileName(folderPath.TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar)) ?? string.Empty;
        string normFolder = NormalizeMatchToken(folderName);

        // 1. Folder name match against Id or DefaultDirName (including multi-instance suffixes like Rance10-2).
        foreach (CatalogGameDescriptor desc in All)
        {
            if (engine != GameEngine.Unknown && desc.Engine != engine)
                continue;
            if (MatchesInstanceFolderName(folderName, desc.Id) || MatchesInstanceFolderName(folderName, desc.DefaultDirName))
                return desc.Id;
        }

        // 2. System 4 ExpectedAinName match.
        if (engine == GameEngine.System4)
        {
            try
            {
                IEnumerable<string>? files = effectiveFiles;
                if (files is null)
                {
                    string resolvedDir = effectiveDir ?? GameLibrary.ResolveEffectiveGameDirectory(folderPath);
                    if (Directory.Exists(resolvedDir))
                        files = Directory.EnumerateFiles(resolvedDir, "*.ain");
                }
                if (files is not null)
                {
                    HashSet<string>? ainNames = null;
                    foreach (string file in files)
                    {
                        string? name = Path.GetFileName(file);
                        if (!string.IsNullOrWhiteSpace(name) && name.EndsWith(".ain", StringComparison.OrdinalIgnoreCase))
                        {
                            ainNames ??= new HashSet<string>(StringComparer.OrdinalIgnoreCase);
                            ainNames.Add(name);
                        }
                    }
                    if (ainNames is not null && ainNames.Count > 0)
                    {
                        foreach (CatalogGameDescriptor desc in All)
                        {
                            if (desc.Engine == GameEngine.System4 && !string.IsNullOrWhiteSpace(desc.ExpectedAinName) &&
                                ainNames.Contains(desc.ExpectedAinName))
                            {
                                return desc.Id;
                            }
                        }
                    }
                }
            }
            catch
            {
            }
        }

        // 3. System 3.5 ALD scenario archive prefix match (e.g. KichikuRanceSA.ALD -> DefaultDirName "KichikuRance").
        if (engine == GameEngine.System35)
        {
            try
            {
                IEnumerable<string>? files = effectiveFiles;
                if (files is null)
                {
                    string resolvedDir = effectiveDir ?? GameLibrary.ResolveEffectiveGameDirectory(folderPath);
                    if (Directory.Exists(resolvedDir))
                        files = Directory.EnumerateFiles(resolvedDir, "*.ald");
                }
                if (files is not null)
                {
                    HashSet<string>? aldPrefixes = null;
                    foreach (string file in files)
                    {
                        if (!file.EndsWith(".ald", StringComparison.OrdinalIgnoreCase))
                            continue;
                        string stem = Path.GetFileNameWithoutExtension(file);
                        if (stem.EndsWith("_chs", StringComparison.OrdinalIgnoreCase) && stem.Length > 4)
                            stem = stem[..^4];
                        if (stem.Length > 2 && char.ToUpperInvariant(stem[^2]) == 'S' && char.IsAsciiLetter(stem[^1]))
                        {
                            aldPrefixes ??= new HashSet<string>(StringComparer.OrdinalIgnoreCase);
                            aldPrefixes.Add(NormalizeMatchToken(stem[..^2]));
                        }
                    }
                    if (aldPrefixes is not null && aldPrefixes.Count > 0)
                    {
                        foreach (CatalogGameDescriptor desc in All)
                        {
                            if (desc.Engine == GameEngine.System35 &&
                                (aldPrefixes.Contains(NormalizeMatchToken(desc.DefaultDirName)) ||
                                 aldPrefixes.Contains(NormalizeMatchToken(desc.Id))))
                            {
                                return desc.Id;
                            }
                        }
                    }
                }
            }
            catch
            {
            }
        }

        // 4. Exact localized title match.
        if (!string.IsNullOrWhiteSpace(detectedTitle))
        {
            string normTitle = NormalizeMatchToken(detectedTitle);
            if (normTitle.Length >= 3)
            {
                foreach (CatalogGameDescriptor desc in All)
                {
                    if (engine != GameEngine.Unknown && desc.Engine != engine)
                        continue;
                    if (normTitle == NormalizeMatchToken(desc.TitleEn) ||
                        normTitle == NormalizeMatchToken(desc.TitleZh) ||
                        normTitle == NormalizeMatchToken(desc.TitleJa))
                    {
                        return desc.Id;
                    }
                }
            }
        }

        // 5. Normalized folder token match (exact).
        if (normFolder.Length >= 3)
        {
            foreach (CatalogGameDescriptor desc in All)
            {
                if (engine != GameEngine.Unknown && desc.Engine != engine)
                    continue;
                if (normFolder == NormalizeMatchToken(desc.Id) || normFolder == NormalizeMatchToken(desc.DefaultDirName))
                    return desc.Id;
            }
        }

        return null;
    }

    private static bool MatchesInstanceFolderName(string folderName, string target)
    {
        if (string.IsNullOrWhiteSpace(folderName) || string.IsNullOrWhiteSpace(target))
            return false;
        if (folderName.Equals(target, StringComparison.OrdinalIgnoreCase))
            return true;
        if (folderName.Length > target.Length + 1 &&
            folderName.StartsWith(target, StringComparison.OrdinalIgnoreCase))
        {
            char sep = folderName[target.Length];
            if (sep is '-' or '_' or ' ')
                return true;
        }
        return false;
    }

    private static string NormalizeMatchToken(string value)
    {
        var chars = new List<char>(value.Length);
        foreach (char c in value)
        {
            if (char.IsLetterOrDigit(c))
                chars.Add(char.ToLowerInvariant(c));
        }
        return new string(chars.ToArray());
    }
}
