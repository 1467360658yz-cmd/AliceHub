"""Generate the offline Switch index from Android's downloadable entries."""
import json
from pathlib import Path
import re
import sys
import xml.etree.ElementTree as ET


def _normalize_alias(name):
    lowered = name.translate(str.maketrans(
        "ABCDEFGHIJKLMNOPQRSTUVWXYZ", "abcdefghijklmnopqrstuvwxyz"))
    return re.sub(r"[^a-z0-9\x80-\U0010ffff]", "", lowered)


def generate(root):
    src = root / "project/app/src/main"
    kotlin = src / "java/io/github/kichikuou/xsystem4"
    catalog = (kotlin / "GameCatalog.kt").read_text(encoding="utf-8")
    installer = (kotlin / "OnlineInstaller.kt").read_text(encoding="utf-8")
    strings = {element.attrib["name"]: "".join(element.itertext())
               for element in ET.parse(src / "res/values/strings.xml").getroot()
               if element.tag == "string"}
    all_strings = {}
    for path in sorted((src / "res").glob("values*/strings.xml")):
        for element in ET.parse(path).getroot().findall("string"):
            all_strings.setdefault(element.attrib["name"], set()).add(
                "".join(element.itertext()).replace(r"\'", "'"))
    urls = dict(re.findall(r'const val (\w+) = "https://alicehub\.000\.moe/([a-z0-9_-]+)"',
                           installer))
    ids = dict(re.findall(r'const val (ID_\w+) = "([^"]+)"', catalog))
    descriptors = {}
    alias_candidates = {}
    file_candidates = {}
    for key, body in re.findall(r"(ID_\w+) -> GameDescriptor\((.*?)\n {12}\)", catalog, re.S):
        url_match = re.search(r"onlineBaseCdnUrl = OnlineInstaller\.(\w+)", body)
        title_match = re.search(r"title = stringResolver\(R.string\.(\w+)\)", body)
        if url_match and url_match[1] in urls:
            slug = urls[url_match[1]]
            if "supportsOnlineBaseInstall = true" in body and title_match:
                descriptors[key] = slug, strings[title_match[1]].replace(r"\'", "'")
            names = {slug}
            if key in ids:
                names.add(ids[key])
            names.update(re.findall(r'defaultDirName = "([^"]+)"', body))
            if title_match:
                names.update(all_strings.get(title_match[1], ()))
            for name in names:
                norm = _normalize_alias(name)
                if norm:
                    alias_candidates.setdefault(norm, set()).add(slug)
            ain_match = re.search(r'expectedAinName = "([^"]+)"', body)
            if ain_match:
                file_candidates.setdefault(ain_match[1].lower(), set()).add(slug)

    order = catalog.split("private val BUILT_IN_SELECT_ORDER: List<String> = listOf(", 1)[1]
    order = re.findall(r"ID_\w+", order.split(")", 1)[0])
    assert descriptors and set(descriptors) <= set(order)
    games = [descriptors[key] for key in order if key in descriptors]
    assert len({game[0] for game in games}) == len(games)
    quote = lambda s: json.dumps(s, ensure_ascii=False)
    rows = [f"    {{{quote(slug)}, {quote(title)}}}," for slug, title in games]

    unique_aliases = sorted(
        ((k, next(iter(v))) for k, v in alias_candidates.items() if len(v) == 1),
        key=lambda kv: kv[0].encode("utf-8"),
    )
    alias_rows = [f"    {{{quote(k)}, {quote(slug)}}}," for k, slug in unique_aliases]

    unique_files = sorted(
        ((k, next(iter(v))) for k, v in file_candidates.items() if len(v) == 1),
        key=lambda kv: kv[0].encode("utf-8"),
    )
    file_rows = [f"    {{{quote(k)}, {quote(slug)}}}," for k, slug in unique_files]

    return (
        "#ifndef ALICEHUB_ONLINE_ALIASES_ONLY\n"
        "static const OnlineGame online_games[] = {\n"
        + "\n".join(rows)
        + "\n};\n"
        "#endif\n"
        "#ifdef ALICEHUB_ONLINE_ALIASES\n"
        "typedef struct { const char *alias, *slug; } OnlineSlugAlias;\n"
        "static const OnlineSlugAlias online_slug_aliases[] = {\n"
        + "\n".join(alias_rows)
        + "\n};\n"
        "typedef struct { const char *file, *slug; } OnlineFileAlias;\n"
        "static const OnlineFileAlias online_file_aliases[] = {\n"
        + "\n".join(file_rows)
        + "\n};\n"
        "#endif\n"
    )


if __name__ == "__main__":
    Path(sys.argv[2]).write_text(generate(Path(sys.argv[1])), encoding="utf-8")
