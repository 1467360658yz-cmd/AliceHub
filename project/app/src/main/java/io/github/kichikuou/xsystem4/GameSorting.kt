package io.github.kichikuou.xsystem4

import java.text.Collator
import java.util.Locale

/**
 * Persist stable keys, never enum ordinals. Default puts Chinese-translated (熟肉) titles ahead
 * of raw (生肉) titles within each installation group, retaining catalog/import order within each tier.
 */
enum class GameSortMode(val key: String) {
    CATALOG("catalog"), NAME("name"), RATING("rating"), RELEASE_DATE("release_date");

    companion object {
        fun fromKey(key: String?): GameSortMode =
            if (key == "popularity") RATING else values().firstOrNull { it.key == key } ?: CATALOG
    }
}

object GameSorting {
    @JvmOverloads
    fun sorted(
        entries: List<GameSelectEntry>,
        mode: GameSortMode,
        locale: Locale,
        metadata: (String) -> GameSortInfo? = GameSortMetadata::forGame,
        hasChinese: (GameSelectEntry) -> Boolean = { entry ->
            GameCatalog.hasChineseTranslation(entry.descriptor, entry.primaryItem, null)
        }
    ): List<GameSelectEntry> {
        val collator = if (mode == GameSortMode.NAME) {
            Collator.getInstance(locale).apply { strength = Collator.SECONDARY }
        } else {
            null
        }
        val cnById = if (mode == GameSortMode.CATALOG) {
            HashMap<GameSelectEntry, Boolean>(entries.size * 2).apply {
                for (entry in entries) {
                    put(entry, hasChinese(entry))
                }
            }
        } else {
            null
        }
        // sortedWith is stable: equal keys (including missing keys) retain catalog/import order.
        return entries.sortedWith(Comparator { a, b ->
            // Use the same scanned installation presence as the launcher badge, not dates or downloads.
            val installed = (b.primaryItem != null).compareTo(a.primaryItem != null)
            if (installed != 0) installed else when (mode) {
                GameSortMode.CATALOG -> (cnById!![b] == true).compareTo(cnById[a] == true)
                GameSortMode.NAME -> collator!!.compare(a.descriptor.title, b.descriptor.title)
                GameSortMode.RATING -> descendingKnownFirst(
                    metadata(a.descriptor.id)?.rating,
                    metadata(b.descriptor.id)?.rating
                )
                GameSortMode.RELEASE_DATE -> descendingKnownFirst(
                    metadata(a.descriptor.id)?.releaseDate,
                    metadata(b.descriptor.id)?.releaseDate
                )
            }
        })
    }

    internal fun <T : Comparable<T>> descendingKnownFirst(a: T?, b: T?): Int = when {
        a == null && b == null -> 0
        a == null -> 1
        b == null -> -1
        else -> b.compareTo(a)
    }
}
