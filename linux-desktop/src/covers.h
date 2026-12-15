#pragma once
#include <QHash>
#include <QString>

// Cover art lookup. Order: a user/installer-provided cover inside the game folder, then the
// built-in AliceHub catalog artwork (the Android/Switch ic_game_* set). Aliases come from
// cmake/switch/generate_artwork.py:artwork_index(), generated at configure time into
// :/artwork/index.json, so the mapping is exactly the one the Switch / Steam Deck hub uses.
namespace Covers {
QString normalizeKey(const QString &name);                    // same rule as generate_artwork.py
QString builtinIcon(const QString &name);                    // icon id or empty
QString url(const QString &gameDir, const QStringList &names); // "file://…", "qrc:/artwork/….webp" or empty
int builtinCount();
}
