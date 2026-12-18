package io.github.kichikuou.xsystem4

import android.app.Activity
import android.app.AlertDialog
import android.app.Dialog
import android.content.ActivityNotFoundException
import android.content.Context
import android.content.Intent
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.text.Editable
import android.text.TextWatcher
import android.util.Log
import android.view.LayoutInflater
import android.view.Menu
import android.view.MenuItem
import android.view.View
import android.view.ViewGroup
import android.view.WindowManager
import android.view.inputmethod.EditorInfo
import android.view.inputmethod.InputMethodManager
import android.window.OnBackInvokedCallback
import android.window.OnBackInvokedDispatcher
import android.widget.AbsListView
import android.widget.BaseAdapter
import android.widget.Button
import android.widget.EditText
import android.widget.HorizontalScrollView
import android.widget.ImageButton
import android.widget.ImageView
import android.widget.ListView
import android.widget.ProgressBar
import android.widget.TextView
import android.widget.Toast
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.util.concurrent.atomic.AtomicInteger

private const val LAUNCHER_INSTALL_ARCHIVE_REQ = 31
private const val LAUNCHER_INSTALL_DIR_REQ = 32
private const val LAUNCHER_ONBOARDING_REQ = 34
private const val LAUNCHER_LINK_DIR_REQ = 35
private const val STATE_ONBOARDING_LAUNCHED = "STATE_ONBOARDING_LAUNCHED"
private const val STATE_SEARCH_VISIBLE = "STATE_SEARCH_VISIBLE"
private const val STATE_SEARCH_QUERY = "STATE_SEARCH_QUERY"
private const val STATE_AVAILABLE_RELEASE = "STATE_AVAILABLE_RELEASE"
private const val STATE_ACTIVE_FILTER = "STATE_ACTIVE_FILTER"
private const val STATE_DEFAULT_HOME_FILTER = "STATE_DEFAULT_HOME_FILTER"
private const val STATE_ENGINES_EXPANDED = "STATE_ENGINES_EXPANDED"
private const val STATE_PENDING_LINK_PERMISSION = "STATE_PENDING_LINK_PERMISSION"

private class GameSelectAdapter(
    private val activity: Activity,
    private var gameList: GameList,
    initialRunningRoot: String? = GameCatalog.getRunningGameRoot(activity)
) : BaseAdapter() {
    companion object {
        const val VIEW_TYPE_GAME = 0
        const val VIEW_TYPE_HEADER = 1
    }

    private data class BoundRow(
        val entry: GameSelectEntry,
        val engine: GameEngine,
        val badgeLabel: String,
        val badgeTone: UiKit.Tone,
        val translationLabel: String,
        val translationTone: UiKit.Tone,
        val iconKey: String
    )

    private sealed class AdapterItem {
        data class SectionHeader(
            val titleRes: Int,
            val count: Int,
            val isFavorites: Boolean
        ) : AdapterItem()

        data class GameRow(val row: BoundRow) : AdapterItem()
    }

    private class HeaderViewHolder(
        val container: View,
        val icon: ImageView,
        val title: TextView,
        val count: TextView
    )

    private class RowViewHolder(
        val card: View,
        val colors: UiKit.ListColors,
        val night: Boolean,
        var boundAccent: Int,
        var boundGameId: String,
        val iconFrame: View,
        val icon: ImageView,
        val title: TextView,
        val badge: TextView,
        val translationBadge: TextView,
        val engineBadge: TextView,
        val favoriteStar: ImageView
    ) {
        val cardStyle = UiKit.AccentCard(card.context, boundAccent, R.dimen.ui_radius_card, clickable = true, colors = colors)
        var boundIconKey: String? = null
        var boundChipTone: UiKit.Tone? = null
        var boundTranslationTone: UiKit.Tone? = null
        var boundEngineTone: UiKit.Tone? = null
        var boundEngineLabel: String? = null
        var boundIsFavorite: Boolean? = null

        init {
            card.background = cardStyle.background
        }
    }

    private val context: Context = activity
    private val inflater: LayoutInflater = LayoutInflater.from(context)
    private val favoriteStarDesc: String = context.getString(R.string.action_favorite)
    // ThemedActivity recreates this adapter on palette and night-mode changes.
    private val colors = UiKit.ListColors(context)
    private var runningRoot: String? = initialRunningRoot
    private var allRows: List<BoundRow> = buildRows(GameCatalog.buildSelectEntries(activity, gameList))
    private var filterQuery: String = ""
    private var categoryFilter: LauncherHomeFilter = LauncherHomeFilter.ALL
    private var favoriteIds: Set<String> = AppSettings.getFavoriteGameIds(context)
    private var displayItems: List<AdapterItem> = buildDisplayItems(allRows, favoriteIds)
    internal var deferAsyncIconDecode: Boolean = false

    fun updateGameList(newGameList: GameList, runningGameRoot: String? = GameCatalog.getRunningGameRoot(context)) {
        gameList = newGameList
        reload(runningGameRoot)
    }

    fun reload(runningGameRoot: String? = GameCatalog.getRunningGameRoot(context)) {
        runningRoot = runningGameRoot
        allRows = buildRows(GameCatalog.buildSelectEntries(context, gameList))
        applyFilter()
    }

    fun refreshTransientStates(runningGameRoot: String? = GameCatalog.getRunningGameRoot(context)) {
        runningRoot = runningGameRoot
        allRows = buildRows(allRows.map { it.entry })
        applyFilter()
    }

    fun refreshFavorites() {
        applyFilter()
    }

    private fun buildRows(entries: List<GameSelectEntry>): List<BoundRow> {
        AppSettings.migrateReclassifiedFavorites(context, entries)
        val runRoot = runningRoot
        return entries.map { entry ->
            val desc = entry.descriptor
            val primary = entry.primaryItem
            val isRunning = runRoot != null && entry.items.any { it.path.path == runRoot }
            val isInstalling = gameList.isInstallingForGame(desc.id)
            val badgeTone: UiKit.Tone
            val badgeLabel: String
            when {
                isInstalling -> {
                    badgeLabel = context.getString(R.string.game_status_installing)
                    badgeTone = UiKit.Tone.INFO
                }
                isRunning -> {
                    badgeLabel = context.getString(R.string.game_status_running)
                    badgeTone = UiKit.Tone.SUCCESS
                }
                primary != null && primary.error != null -> {
                    badgeLabel = context.getString(R.string.game_status_error)
                    badgeTone = UiKit.Tone.DANGER
                }
                primary != null -> {
                    badgeLabel = context.getString(R.string.game_status_installed)
                    badgeTone = UiKit.Tone.SUCCESS
                }
                else -> {
                    badgeLabel = context.getString(R.string.game_status_not_installed)
                    badgeTone = UiKit.Tone.NEUTRAL
                }
            }
            val modInfo = if (primary != null) gameList.getInstalledModInfo(primary) else null
            val hasChinese = GameCatalog.hasChineseTranslation(desc, primary, modInfo)
            val translationLabel = context.getString(
                if (hasChinese) R.string.game_translation_cn else R.string.game_translation_raw
            )
            val translationTone = if (hasChinese) UiKit.Tone.PRIMARY else UiKit.Tone.WARNING
            val iconKey = if (GameCatalog.isBuiltInGameId(desc.id)) {
                "res:${desc.id}:${desc.iconRes}:${desc.iconFrameColor}"
            } else {
                "file:${desc.id}:${desc.iconFrameColor}:${primary?.icon?.absolutePath.orEmpty()}:${primary?.iconFingerprint().orEmpty()}"
            }
            val engine = GameCatalog.resolveEngine(desc, primary)
            BoundRow(entry, engine, badgeLabel, badgeTone, translationLabel, translationTone, iconKey)
        }
    }

    fun setFilter(query: String) {
        val trimmed = query.trim()
        if (trimmed == filterQuery) return
        filterQuery = trimmed
        applyFilter()
    }

    fun setCategoryFilter(filter: LauncherHomeFilter) {
        if (filter == categoryFilter) return
        categoryFilter = filter
        applyFilter()
    }

    fun getCategoryFilter(): LauncherHomeFilter = categoryFilter

    fun hasQuery(): Boolean = filterQuery.isNotEmpty()

    private fun applyFilter() {
        val favoriteIds = AppSettings.getFavoriteGameIds(context)
        this.favoriteIds = favoriteIds
        val byCategory = when (categoryFilter) {
            LauncherHomeFilter.ALL -> allRows
            LauncherHomeFilter.FAVORITES -> allRows.filter { it.entry.descriptor.id in favoriteIds }
            LauncherHomeFilter.INSTALLED -> allRows.filter { it.entry.primaryItem != null }
            LauncherHomeFilter.SYSTEM4 -> allRows.filter { it.engine == GameEngine.SYSTEM4 }
            LauncherHomeFilter.SYSTEM35 -> allRows.filter { it.engine == GameEngine.SYSTEM35 }
            LauncherHomeFilter.SYSTEM13 -> allRows.filter { it.engine == GameEngine.SYSTEM13 }
        }
        val filtered = if (filterQuery.isEmpty()) {
            byCategory
        } else {
            byCategory.filter {
                it.translationLabel.contains(filterQuery, ignoreCase = true) ||
                    matchesQuery(it.entry, filterQuery)
            }
        }
        deferAsyncIconDecode = false
        displayItems = buildDisplayItems(filtered, favoriteIds)
        notifyDataSetChanged()
    }

    fun bindVisibleDeferredIcons(listView: ListView) {
        val firstVisible = listView.firstVisiblePosition
        val headerCount = listView.headerViewsCount
        for (i in 0 until listView.childCount) {
            val child = listView.getChildAt(i) ?: continue
            val holder = child.tag as? RowViewHolder ?: continue
            val adapterPos = firstVisible + i - headerCount
            val item = displayItems.getOrNull(adapterPos) as? AdapterItem.GameRow ?: continue
            val row = item.row
            if (holder.boundIconKey == row.iconKey) continue
            val entry = row.entry
            val bound = UiKit.bindGameIcon(
                frame = holder.iconFrame,
                iconView = holder.icon,
                desc = entry.descriptor,
                item = entry.primaryItem,
                radiusDp = 16f,
                deferAsyncDecode = false
            )
            holder.boundIconKey = if (bound) row.iconKey else null
        }
    }

    private fun buildDisplayItems(filtered: List<BoundRow>, favoriteIds: Set<String>): List<AdapterItem> {
        if (filtered.isEmpty()) return emptyList()
        if (categoryFilter == LauncherHomeFilter.FAVORITES || favoriteIds.isEmpty()) {
            return filtered.map { AdapterItem.GameRow(it) }
        }
        val (favRows, otherRows) = filtered.partition { it.entry.descriptor.id in favoriteIds }
        if (favRows.isEmpty()) {
            return filtered.map { AdapterItem.GameRow(it) }
        }
        val built = ArrayList<AdapterItem>(filtered.size + 2)
        built.add(AdapterItem.SectionHeader(R.string.launcher_section_favorites, favRows.size, isFavorites = true))
        for (row in favRows) {
            built.add(AdapterItem.GameRow(row))
        }
        if (otherRows.isNotEmpty()) {
            built.add(AdapterItem.SectionHeader(R.string.launcher_section_all_games, otherRows.size, isFavorites = false))
            for (row in otherRows) {
                built.add(AdapterItem.GameRow(row))
            }
        }
        return built
    }

    private fun matchesQuery(entry: GameSelectEntry, q: String): Boolean {
        val desc = entry.descriptor
        if (desc.title.contains(q, ignoreCase = true) ||
            desc.defaultDirName.contains(q, ignoreCase = true) ||
            desc.id.removePrefix(GameCatalog.PREFIX_CUSTOM).contains(q, ignoreCase = true) ||
            (desc.expectedAinName?.contains(q, ignoreCase = true) == true) ||
            (desc.id == GameCatalog.ID_RANCE04 && GameCatalog.isRance04Alias(q)) ||
            (desc.id == GameCatalog.ID_RANCE41 && GameCatalog.isRance41Alias(q)) ||
            (desc.id == GameCatalog.ID_RANCE42 && GameCatalog.isRance42Alias(q)) ||
            (desc.id == GameCatalog.ID_RANCE5D && GameCatalog.isRance5dAlias(q)) ||
            (desc.id == GameCatalog.ID_RANCE06 && GameCatalog.isRance06Alias(q)) ||
            (desc.id == GameCatalog.ID_DAIAKUJI && GameCatalog.isDaiakujiAlias(q)) ||
            (desc.id == GameCatalog.ID_DAIBANCHOU && GameCatalog.isDaibanchouAlias(q)) ||
            (desc.id == GameCatalog.ID_DAITEIKOKU && GameCatalog.isDaiteikokuAlias(q)) ||
            (desc.id == GameCatalog.ID_GALZOO && GameCatalog.isGalzooAlias(q)) ||
            (desc.id == GameCatalog.ID_IXSEAL && GameCatalog.isIxsealAlias(q)) ||
            (desc.id == GameCatalog.ID_HARUKA && GameCatalog.isHarukaAlias(q)) ||
            (desc.id == GameCatalog.ID_TSUMASHIBORI && GameCatalog.isTsumashiboriAlias(q)) ||
            (desc.id == GameCatalog.ID_TSUMAMIGUI && GameCatalog.isTsumamiguiAlias(q)) ||
            (desc.id == GameCatalog.ID_TSUMAMIGUI3 && GameCatalog.isTsumamigui3Alias(q)) ||
            (desc.id == GameCatalog.ID_KAERUNYO && GameCatalog.isKaerunyoAlias(q)) ||
            (desc.id == GameCatalog.ID_ATLACHNACHA && GameCatalog.isAtlachnachaAlias(q)) ||
            (desc.id == GameCatalog.ID_REISHIKI && GameCatalog.isReishikiAlias(q)) ||
            (desc.id == GameCatalog.ID_HARUURARE && GameCatalog.isHaruurareAlias(q)) ||
            (desc.id == GameCatalog.ID_OKUSAMAJUN && GameCatalog.isOkusamaJunAlias(q)) ||
            (desc.id == GameCatalog.ID_OKUSAMANTR && GameCatalog.isOkusamaNtrAlias(q)) ||
            (desc.id == GameCatalog.ID_EVENICLE2RANCE && GameCatalog.isEvenicle2RanceAlias(q)) ||
            (desc.id == GameCatalog.ID_EVENICLEGAIDEN && GameCatalog.isEvenicleGaidenAlias(q)) ||
            (desc.id == GameCatalog.ID_WAIDONYO && GameCatalog.isWaidonyoAlias(q)) ||
            (desc.id == GameCatalog.ID_RANCE6AFTER && GameCatalog.isRance6AfterAlias(q)) ||
            (desc.id == GameCatalog.ID_YAKATA2 && GameCatalog.isYakata2Alias(q)) ||
            (desc.id == GameCatalog.ID_SDPSMARIA && GameCatalog.isSdpsMariaAlias(q)) ||
            (desc.id == GameCatalog.ID_TOUSHIN3 && GameCatalog.isToushin3Alias(q)) ||
            (desc.id == GameCatalog.ID_OYAKORANKAN && GameCatalog.isOyakorankanAlias(q)) ||
            (desc.id == GameCatalog.ID_YORUGAKURU && GameCatalog.isYorugakuruAlias(q)) ||
            (desc.id == GameCatalog.ID_RANCE1DIGEST && GameCatalog.isRance1DigestAlias(q)) ||
            (desc.id == GameCatalog.ID_MAMAN && GameCatalog.isMamanAlias(q)) ||
            (desc.id == GameCatalog.ID_EVENICLERANCE && GameCatalog.isEvenicleRanceAlias(q)) ||
            (desc.id == GameCatalog.ID_HAHARANMAN && GameCatalog.isHaharanmanAlias(q)) ||
            (desc.id == GameCatalog.ID_TSUMAMIGUI2 && GameCatalog.isTsumamigui2Alias(q)) ||
            (desc.id == GameCatalog.ID_TSUMAMIGUI3JUN && ("tsuma3so_junai".contains(q, ignoreCase = true) || GameCatalog.isTsumamigui3JunAlias(q))) ||
            (desc.id == GameCatalog.ID_TSUMAMIGUI3NTR && ("tsuma3so_netorare".contains(q, ignoreCase = true) || GameCatalog.isTsumamigui3NtrAlias(q))) ||
            (desc.id == GameCatalog.ID_DIABOLIQUE && GameCatalog.isDiaboliqueAlias(q)) ||
            (desc.id == GameCatalog.ID_GAKUENKING && GameCatalog.isGakuenKingAlias(q)) ||
            (desc.id == GameCatalog.ID_GAKUENKINGEX && GameCatalog.isGakuenKingExAlias(q)) ||
            (desc.id == GameCatalog.ID_OUDOUYUUSHA && GameCatalog.isOudouYuushaAlias(q)) ||
            (desc.id == GameCatalog.ID_TOUSHIN1 && GameCatalog.isToushin1Alias(q)) ||
            (desc.id == GameCatalog.ID_TOUSHIN2 && GameCatalog.isToushin2Alias(q)) ||
            (desc.id == GameCatalog.ID_DARCROWS && GameCatalog.isDarcrowsAlias(q)) ||
            (desc.id == GameCatalog.ID_IKUSAMIKO && GameCatalog.isIkusaMikoAlias(q)) ||
            (desc.id == GameCatalog.ID_ONLYYOU && GameCatalog.isOnlyYouAlias(q)) ||
            (desc.id == GameCatalog.ID_SANBIKI && GameCatalog.isSanbikiAlias(q)) ||
            (desc.id == GameCatalog.ID_PERSIOM && GameCatalog.isPersiomAlias(q)) ||
            (desc.id == GameCatalog.ID_SEEINAO && GameCatalog.isSeeInAoAlias(q)) ||
            (desc.id == GameCatalog.ID_HUSHABY && GameCatalog.isHushabyAlias(q)) ||
            (desc.id == GameCatalog.ID_AYUMI && GameCatalog.isAyumiAlias(q)) ||
            (desc.id == GameCatalog.ID_CIELCLAIRE && GameCatalog.isCielClaireAlias(q)) ||
            (desc.id == GameCatalog.ID_NIGHTDEMON && GameCatalog.isNightDemonAlias(q)) ||
            (desc.id == GameCatalog.ID_KATSUMI && GameCatalog.isKatsumiAlias(q)) ||
            (desc.id == GameCatalog.ID_DRSTOP && GameCatalog.isDrStopAlias(q)) ||
            (desc.id == GameCatalog.ID_DPSALL && GameCatalog.isDpsAllAlias(q)) ||
            (desc.id == GameCatalog.ID_KOREDPS && GameCatalog.isKoreDpsAlias(q)) ||
            (desc.id == GameCatalog.ID_KAERUALICE && GameCatalog.isKaeruAliceAlias(q)) ||
            (desc.id == GameCatalog.ID_PROSTUDENTG && GameCatalog.isProstudentGAlias(q)) ||
            (desc.id == GameCatalog.ID_PROSTUDENTGOOD && GameCatalog.isProstudentGoodAlias(q)) ||
            (desc.id == GameCatalog.ID_PASTELCHIME && GameCatalog.isPastelChimeAlias(q)) ||
            (desc.id == GameCatalog.ID_PASTELCHIME2 && GameCatalog.isPastelChime2Alias(q)) ||
            (desc.id == GameCatalog.ID_YAKATA3 && GameCatalog.isYakata3Alias(q)) ||
            (desc.id == GameCatalog.ID_DALK && GameCatalog.isDalkAlias(q)) ||
            (desc.id == GameCatalog.ID_NINGENGARI && GameCatalog.isNingenGariAlias(q)) ||
            (desc.id == GameCatalog.ID_PASCHACPP && GameCatalog.isPaschaCppAlias(q)) ||
            (desc.id == GameCatalog.ID_PASCHA3 && GameCatalog.isPascha3Alias(q)) ||
            (desc.id == GameCatalog.ID_MAMATOTO && GameCatalog.isMamatotoAlias(q)) ||
            (desc.id == GameCatalog.ID_ONLYYOURECROSS && GameCatalog.isOnlyYouReCrossAlias(q)) ||
            (desc.id == GameCatalog.ID_MAMORIGAMI && GameCatalog.isMamorigamiAlias(q)) ||
            (desc.id == GameCatalog.ID_AMBIVALENZ && GameCatalog.isAmbivalenzAlias(q)) ||
            (desc.id == GameCatalog.ID_FUNNYBEE && GameCatalog.isFunnyBeeAlias(q)) ||
            (desc.id == GameCatalog.ID_TOUSHIN2SP && GameCatalog.isToushin2SpAlias(q)) ||
            (desc.id == GameCatalog.ID_MUGENHOUYOU && GameCatalog.isMugenHouyouAlias(q)) ||
            (desc.id == GameCatalog.ID_OTOMESENKI && GameCatalog.isOtomeSenkiAlias(q)) ||
            (desc.id == GameCatalog.ID_GAKUENHYOURYUU && GameCatalog.isGakuenHyouryuuAlias(q)) ||
            (desc.id == GameCatalog.ID_MAIDNOSUSUME && GameCatalog.isMaidNoSusumeAlias(q)) ||
            (desc.id == GameCatalog.ID_DALKGAIDEN && GameCatalog.isDalkGaidenAlias(q)) ||
            (desc.id == GameCatalog.ID_MAMANYONYO && GameCatalog.isMamanyonyoAlias(q)) ||
            (desc.id == GameCatalog.ID_MAJONOSHOKUZAI && GameCatalog.isMajoNoShokuzaiAlias(q)) ||
            (desc.id == GameCatalog.ID_SABOTEN && GameCatalog.isSabotenAlias(q)) ||
            (desc.id == GameCatalog.ID_DOUBLESENSEI && GameCatalog.isDoubleSenseiAlias(q)) ||
            (desc.id == GameCatalog.ID_OJOUSAMA && GameCatalog.isOjousamaAlias(q)) ||
            (desc.id == GameCatalog.ID_EDORANZE && GameCatalog.isEdoranzeAlias(q)) ||
            (desc.id == GameCatalog.ID_VANISH && GameCatalog.isVanishAlias(q)) ||
            (desc.id == GameCatalog.ID_HOKENSHITSU && GameCatalog.isHokenshitsuAlias(q)) ||
            (desc.id == GameCatalog.ID_KAMUNAGARA && GameCatalog.isKamunagaraAlias(q)) ||
            (desc.id == GameCatalog.ID_ERUMEIFLOWER && GameCatalog.isErumeiFlowerAlias(q)) ||
            (desc.id == GameCatalog.ID_ERUMEIWAKARE && GameCatalog.isErumeiWakareAlias(q)) ||
            (desc.id == GameCatalog.ID_MANANA1 && GameCatalog.isManana1Alias(q)) ||
            (desc.id == GameCatalog.ID_MANANA2 && GameCatalog.isManana2Alias(q)) ||
            (desc.id == GameCatalog.ID_MANANA3 && GameCatalog.isManana3Alias(q)) ||
            (desc.id == GameCatalog.ID_MANANA4 && GameCatalog.isManana4Alias(q)) ||
            (desc.id == GameCatalog.ID_MANANA5 && GameCatalog.isManana5Alias(q)) ||
            (desc.id == GameCatalog.ID_TSUMASAKURA && GameCatalog.isTsumaSakuraAlias(q)) ||
            (desc.id == GameCatalog.ID_SHAMANSSANCTUARY && GameCatalog.isShamansSanctuaryAlias(q)) ||
            (desc.id == GameCatalog.ID_ALIVEZ && GameCatalog.isAliveZAlias(q)) ||
            (desc.id == GameCatalog.ID_DUNGEONSDOLLS && GameCatalog.isDungeonsDollsAlias(q)) ||
            (desc.id == GameCatalog.ID_SUZUMIYA && GameCatalog.isSuzumiyaAlias(q)) ||
            (desc.id == GameCatalog.ID_SHIMAIMA && GameCatalog.isShimaimaAlias(q)) ||
            (desc.id == GameCatalog.ID_DAIBANCHOUGAIDEN && GameCatalog.isDaibanchouGaidenAlias(q)) ||
            (desc.id == GameCatalog.ID_COSPLAYLEMON && GameCatalog.isCosplayLemonAlias(q)) ||
            (desc.id == GameCatalog.ID_WHIPHONEY && GameCatalog.isWhipHoneyAlias(q)) ||
            (desc.id == GameCatalog.ID_ONIMUSU && GameCatalog.isOnimusuAlias(q)) ||
            (desc.id == GameCatalog.ID_PROGRX && GameCatalog.isProGrxAlias(q)) ||
            (desc.id == GameCatalog.ID_DPSVERN && GameCatalog.isDpsVerNAlias(q)) ||
            (desc.id == GameCatalog.ID_SUKIIRONO && GameCatalog.isSukiironoAlias(q)) ||
            (desc.id == GameCatalog.ID_GIRLS && GameCatalog.isGirlsAlias(q)) ||
            (desc.id == GameCatalog.ID_DEBUT && GameCatalog.isDebutAlias(q)) ||
            (desc.id == GameCatalog.ID_HARUKAVSESCA && GameCatalog.isHarukaVsEscaAlias(q)) ||
            (desc.id == GameCatalog.ID_HARUKANINJA && GameCatalog.isHarukaNinjaAlias(q)) ||
            (desc.id == GameCatalog.ID_MEGANE && GameCatalog.isMeganeAlias(q)) ||
            (desc.id == GameCatalog.ID_RACHELSAKURA && GameCatalog.isRachelSakuraAlias(q)) ||
            (desc.id == GameCatalog.ID_SABAKUNIKA && GameCatalog.isSabakuNikaAlias(q)) ||
            (desc.id == GameCatalog.ID_VANISHPALM && GameCatalog.isVanishPalmAlias(q)) ||
            (desc.id == GameCatalog.ID_BLADEBRIDERS && GameCatalog.isBladeBridersAlias(q)) ||
            (desc.id == GameCatalog.ID_DORAPEKO && GameCatalog.isDorapekoAlias(q)) ||
            (desc.id == GameCatalog.ID_HANIWAPETIT && GameCatalog.isHaniwaPetitAlias(q)) ||
            (desc.id == GameCatalog.ID_YAKATA456 && GameCatalog.isYakata456Alias(q)) ||
            (desc.id == GameCatalog.ID_UMINIOCHITE && GameCatalog.isUmiNiOchiteAlias(q)) ||
            (desc.id == GameCatalog.ID_GAKUENHYOURYUU2 && GameCatalog.isGakuenHyouryuu2Alias(q)) ||
            (desc.id == GameCatalog.ID_YOUSEI && GameCatalog.isYouseiAlias(q)) ||
            (desc.id == GameCatalog.ID_TOBIRA && GameCatalog.isTobiraAlias(q)) ||
            (desc.id == GameCatalog.ID_BUROBURO && GameCatalog.isBuroburoAlias(q)) ||
            (desc.id == GameCatalog.ID_KUDAKERO && GameCatalog.isKudakeroAlias(q)) ||
            (desc.id == GameCatalog.ID_LITTLEVAMPIRE && GameCatalog.isLittleVampireAlias(q)) ||
            (desc.id == GameCatalog.ID_INTRUDER && GameCatalog.isIntruderAlias(q)) ||
            (desc.id == GameCatalog.ID_CRESCENT && GameCatalog.isCrescentAlias(q)) ||
            (desc.id == GameCatalog.ID_TENGU && GameCatalog.isTenguAlias(q)) ||
            (desc.id == GameCatalog.ID_DPS && GameCatalog.isDpsAlias(q)) ||
            (desc.id == GameCatalog.ID_YAKATA1 && GameCatalog.isYakata1Alias(q)) ||
            (desc.id == GameCatalog.ID_SDPSTONO && GameCatalog.isSdpsTonoAlias(q)) ||
            (desc.id == GameCatalog.ID_SDPSKAIZOKU && GameCatalog.isSdpsKaizokuAlias(q)) ||
            (desc.id == GameCatalog.ID_PROGOMAKE && GameCatalog.isProgOmakeAlias(q)) ||
            (desc.id == GameCatalog.ID_AYUMIHINT && GameCatalog.isAyumiHintAlias(q)) ||
            (desc.id == GameCatalog.ID_AYUMILIVE && GameCatalog.isAyumiLiveAlias(q)) ||
            (desc.id == GameCatalog.ID_NISENAGURI && GameCatalog.isNiseNaguriAlias(q)) ||
            (desc.id == GameCatalog.ID_CAROL && GameCatalog.isCarolAlias(q)) ||
            (desc.id == GameCatalog.ID_OTHELLOT && GameCatalog.isOthellotAlias(q)) ||
            (desc.id == GameCatalog.ID_MASQUERADE && GameCatalog.isMasqueradeAlias(q)) ||
            (desc.id == GameCatalog.ID_DEKIRUKANA && GameCatalog.isDekirukanaAlias(q)) ||
            (desc.id == GameCatalog.ID_TATAKIKOROSHI && GameCatalog.isTatakikoroshiAlias(q)) ||
            (desc.id == GameCatalog.ID_BALLOONPOP && GameCatalog.isBalloonPopAlias(q)) ||
            (desc.id == GameCatalog.ID_HIYOKO2 && GameCatalog.isHiyoko2Alias(q)) ||
            (desc.id == GameCatalog.ID_SELFGAME && GameCatalog.isSelfGameAlias(q)) ||
            (desc.id == GameCatalog.ID_MOMOIROGUARDIAN && GameCatalog.isMomoiroGuardianAlias(q)) ||
            (desc.id == GameCatalog.ID_RANCE1CLASSIC && GameCatalog.isRance1ClassicAlias(q)) ||
            (desc.id == GameCatalog.ID_RANCE2CLASSIC && GameCatalog.isRance2ClassicAlias(q)) ||
            (desc.id == GameCatalog.ID_RANCE3CLASSIC && GameCatalog.isRance3ClassicAlias(q)) ||
            (desc.id == GameCatalog.ID_DPSSGFAHREN && GameCatalog.isDpsSgFahrenAlias(q)) ||
            (desc.id == GameCatalog.ID_DPSSGKATEI && GameCatalog.isDpsSgKateiAlias(q)) ||
            (desc.id == GameCatalog.ID_DPSSGNOBUNAGA && GameCatalog.isDpsSgNobunagaAlias(q)) ||
            (desc.id == GameCatalog.ID_DPSSG2ANTIQUE && GameCatalog.isDpsSg2AntiqueAlias(q)) ||
            (desc.id == GameCatalog.ID_DPSSG2IKENAI && GameCatalog.isDpsSg2IkenaiAlias(q)) ||
            (desc.id == GameCatalog.ID_DPSSG2AKAI && GameCatalog.isDpsSg2AkaiAlias(q)) ||
            (desc.id == GameCatalog.ID_DPSSG3RABBIT && GameCatalog.isDpsSg3RabbitAlias(q)) ||
            (desc.id == GameCatalog.ID_DPSSG3SHINKON && GameCatalog.isDpsSg3ShinkonAlias(q)) ||
            (desc.id == GameCatalog.ID_DPSSG3SOTSUGYOU && GameCatalog.isDpsSg3SotsugyouAlias(q)) ||
            (desc.id == GameCatalog.ID_FUKEI && GameCatalog.isFukeiAlias(q)) ||
            (desc.id == GameCatalog.ID_BUNKASAI && GameCatalog.isBunkasaiAlias(q)) ||
            (desc.id == GameCatalog.ID_NINGYO && GameCatalog.isNingyoAlias(q))
        ) {
            return true
        }
        return entry.items.any {
            it.name.contains(q, ignoreCase = true) || it.path.name.contains(q, ignoreCase = true)
        }
    }

    override fun getViewTypeCount(): Int = 2

    override fun getItemViewType(position: Int): Int = when (displayItems[position]) {
        is AdapterItem.GameRow -> VIEW_TYPE_GAME
        is AdapterItem.SectionHeader -> VIEW_TYPE_HEADER
    }

    override fun areAllItemsEnabled(): Boolean = false

    override fun isEnabled(position: Int): Boolean =
        displayItems.getOrNull(position) is AdapterItem.GameRow

    override fun getCount(): Int = displayItems.size

    override fun getItem(position: Int): Any = when (val item = displayItems[position]) {
        is AdapterItem.GameRow -> item.row.entry
        is AdapterItem.SectionHeader -> context.getString(item.titleRes)
    }

    fun getGameEntry(position: Int): GameSelectEntry? =
        (displayItems.getOrNull(position) as? AdapterItem.GameRow)?.row?.entry

    override fun getItemId(position: Int): Long = position.toLong()

    override fun getView(position: Int, convertView: View?, parent: ViewGroup?): View {
        when (val item = displayItems[position]) {
            is AdapterItem.SectionHeader -> {
                val view: View
                val holder: HeaderViewHolder
                if (convertView != null && convertView.tag is HeaderViewHolder) {
                    view = convertView
                    holder = view.tag as HeaderViewHolder
                } else {
                    view = inflater.inflate(R.layout.launcher_section_header, parent, false)
                    holder = HeaderViewHolder(
                        container = view.findViewById(R.id.section_header_container),
                        icon = view.findViewById(R.id.section_header_icon),
                        title = view.findViewById(R.id.section_header_title),
                        count = view.findViewById(R.id.section_header_count)
                    )
                    view.tag = holder
                }
                holder.icon.visibility = if (item.isFavorites) View.VISIBLE else View.GONE
                holder.title.setText(item.titleRes)
                holder.title.setTextColor(colors.primary)
                holder.count.text = item.count.toString()
                val sidePad = UiKit.dpInt(context, 4)
                val topPad = UiKit.dpInt(context, if (item.isFavorites) 4 else 12)
                holder.container.setPaddingRelative(sidePad, topPad, sidePad, 0)
                return view
            }
            is AdapterItem.GameRow -> {
                val row = item.row
                val entry = row.entry
                val desc = entry.descriptor
                val primary = entry.primaryItem
                val view: View
                val holder: RowViewHolder
                val night = UiKit.isNight(context)
                val recycled = convertView?.tag as? RowViewHolder
                if (convertView != null && recycled != null && recycled.colors === colors && recycled.night == night) {
                    view = convertView
                    holder = recycled
                } else {
                    view = inflater.inflate(R.layout.launcher_item, parent, false)
                    holder = RowViewHolder(
                        card = view.findViewById(R.id.card_container),
                        colors = colors,
                        night = night,
                        boundAccent = desc.accentColor,
                        boundGameId = desc.id,
                        iconFrame = view.findViewById(R.id.icon_frame),
                        icon = view.findViewById(R.id.icon),
                        title = view.findViewById(R.id.title),
                        badge = view.findViewById(R.id.status_badge),
                        translationBadge = view.findViewById(R.id.translation_badge),
                        engineBadge = view.findViewById(R.id.engine_badge),
                        favoriteStar = view.findViewById(R.id.favorite_star)
                    )
                    view.tag = holder
                }

                if (holder.boundGameId != desc.id) {
                    // End the outgoing row's ripple even when the next game has the same accent.
                    if (holder.card.isPressed) holder.card.isPressed = false
                    holder.cardStyle.background.jumpToCurrentState()
                    holder.boundGameId = desc.id
                }
                if (holder.boundAccent != desc.accentColor) {
                    holder.cardStyle.setAccent(desc.accentColor)
                    holder.boundAccent = desc.accentColor
                }

                if (holder.boundIconKey != row.iconKey) {
                    val bound = UiKit.bindGameIcon(
                        frame = holder.iconFrame,
                        iconView = holder.icon,
                        desc = desc,
                        item = primary,
                        radiusDp = 16f,
                        deferAsyncDecode = deferAsyncIconDecode
                    )
                    holder.boundIconKey = if (bound) row.iconKey else null
                }

                if (holder.title.text != desc.title) {
                    holder.title.text = desc.title
                }
                if (holder.badge.text != row.badgeLabel) {
                    holder.badge.text = row.badgeLabel
                }
                if (holder.boundChipTone != row.badgeTone) {
                    UiKit.styleChip(holder.badge, row.badgeTone, dot = true, colors = colors)
                    holder.boundChipTone = row.badgeTone
                }
                if (holder.translationBadge.text != row.translationLabel) {
                    holder.translationBadge.text = row.translationLabel
                }
                if (holder.boundTranslationTone != row.translationTone) {
                    UiKit.styleChip(holder.translationBadge, row.translationTone, dot = false, colors = colors)
                    holder.boundTranslationTone = row.translationTone
                }
                val engineLabel = row.engine.versionBadgeLabel()
                if (holder.boundEngineLabel != engineLabel) {
                    holder.engineBadge.text = engineLabel
                    holder.boundEngineLabel = engineLabel
                }
                val engineTone = row.engine.versionBadgeTone()
                if (holder.boundEngineTone != engineTone) {
                    UiKit.styleChip(holder.engineBadge, engineTone, dot = false, colors = colors)
                    holder.boundEngineTone = engineTone
                }
                val isFavorite = row.entry.descriptor.id in favoriteIds
                if (holder.boundIsFavorite != isFavorite) {
                    holder.favoriteStar.visibility = if (isFavorite) View.VISIBLE else View.GONE
                    holder.favoriteStar.contentDescription = if (isFavorite) favoriteStarDesc else null
                    holder.boundIsFavorite = isFavorite
                }

                return view
            }
        }
    }
}

class LauncherActivity : ThemedActivity(), GameListObserver {
    companion object {
        private var savedGameList: GameList? = null

        internal fun peekSavedGameListSnapshot(context: Context): Pair<GameList, List<Item>>? {
            val existing = savedGameList ?: return null
            if (existing.isClosed) return null
            if (existing.appFilesDir != context.applicationContext.filesDir) return null
            if (existing.publicStorageRoot != AppStorage.publicRoot(context)) return null
            if (existing.scannedLinkedStateGen != LinkedGameStorage.stateGeneration()) return null
            val snap = existing.snapshotItems()
            if (!existing.hasCompletedInitialDiskScan && snap.isEmpty()) return null
            return existing to snap
        }

        internal fun startVerifiedStorageMigration(activity: Activity, retry: Boolean = false, onComplete: () -> Unit): Boolean {
            if (SharedStorageMigration.attach(activity, onComplete)) return true
            if (savedGameList?.canRelocateStorage() == false || SaveManagerActivity.hasActiveSaveOperation() ||
                UncensoredPatchManager.isAnyDownloading() ||
                GameCatalog.isGameProcessRunning(activity)
            ) return false
            SharedStorageMigration.start(activity, retry, onFinished = {
                savedGameList?.close()
                savedGameList = null
                GameList.clearStartupCache(activity)
            }, onComplete = onComplete)
            return true
        }

        internal fun showStorageMigration(activity: Activity, retry: Boolean = false, onComplete: () -> Unit): Boolean {
            if (SharedStorageMigration.attach(activity, onComplete)) return true
            if (savedGameList?.canRelocateStorage() == false || SaveManagerActivity.hasActiveSaveOperation() ||
                UncensoredPatchManager.isAnyDownloading() ||
                GameCatalog.isGameProcessRunning(activity)
            ) return false
            if (!AppStorage.needsPublicStoragePreparation(activity, retry)) {
                SharedStorageMigration.showPendingFailureNotice(activity)
                return false
            }

            SharedStorageMigration.start(activity, retry, onFinished = {
                savedGameList?.close()
                savedGameList = null
                GameList.clearStartupCache(activity)
            }, onComplete = onComplete)
            return true
        }

        @JvmOverloads
        fun obtainGameList(activity: Activity, refresh: Boolean = false, allowAsyncInit: Boolean = false): GameList {
            val existing = savedGameList
            if (existing == null ||
                existing.isClosed ||
                existing.appFilesDir != activity.applicationContext.filesDir ||
                (refresh && existing.installState is InstallState.Idle && !existing.isRestoringMod) ||
                (existing.publicStorageRoot != AppStorage.publicRoot(activity) && existing.canRelocateStorage())
            ) {
                existing?.close()
                val created = GameList(activity, initialScanAsync = allowAsyncInit && !refresh)
                savedGameList = created
                return created
            }
            return existing
        }
    }

    private lateinit var gameList: GameList
    private lateinit var adapter: GameSelectAdapter
    private lateinit var listView: ListView
    private lateinit var searchBarContainer: View
    private lateinit var searchInput: EditText
    private lateinit var searchEmptyView: TextView
    private lateinit var filterScrollView: HorizontalScrollView
    private lateinit var engineChip: TextView
    private lateinit var engineSubFilterScroll: HorizontalScrollView
    private val engineFilters = setOf(LauncherHomeFilter.SYSTEM4, LauncherHomeFilter.SYSTEM35, LauncherHomeFilter.SYSTEM13)
    private var enginesExpanded = false
    private var filterChips: Map<LauncherHomeFilter, TextView> = emptyMap()
    private var activeFilter: LauncherHomeFilter = LauncherHomeFilter.ALL
    private var lastAppliedDefaultHomeFilter: LauncherHomeFilter = LauncherHomeFilter.ALL
    private var progressDialog: Dialog? = null
    private var pendingPostResumeAction: (() -> Unit)? = null
    private var searchBackCallback: Any? = null
    private var lastProgressRenderMs: Long = 0L
    private var lastRenderedInstallingGameId: String? = null
    private var lastRenderedDataVersion: Long = -1L
    private var lastRenderedSortMode: GameSortMode? = null
    private var lastRenderedLocaleTag: String? = null
    private var lastRenderedRunningRoot: String? = null
    private var lastRenderedFavoriteIds: Set<String> = emptySet()
    private var availableRelease: String? = null
    private var initialState: Bundle? = null
    private var onboardingLaunched = false
    private var resumed = false
    private var pendingLinkAfterStoragePermission = false
    private val launcherScope = CoroutineScope(SupervisorJob() + Dispatchers.Main.immediate)
    private val storageCheckGeneration = AtomicInteger(0)
    private var storageCheckJob: Job? = null
    private val searchDebounceHandler = Handler(Looper.getMainLooper())
    private var pendingSearchRunnable: Runnable? = null
    private val searchDebounceMs = 100L

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        AppSettings.clearLegacyDownloadRoutePref(this)
        AppSettings.applyPlatformNightMode(this)
        setContentView(R.layout.launcher)
        title = getString(R.string.select_game_title)
        initialState = savedInstanceState
        availableRelease = savedInstanceState?.getString(STATE_AVAILABLE_RELEASE)
        val defaultHome = AppSettings.getDefaultHomeFilter(this)
        activeFilter = if (savedInstanceState != null && savedInstanceState.containsKey(STATE_ACTIVE_FILTER)) {
            LauncherHomeFilter.fromKey(savedInstanceState.getString(STATE_ACTIVE_FILTER))
        } else {
            defaultHome
        }
        lastAppliedDefaultHomeFilter = if (savedInstanceState != null && savedInstanceState.containsKey(STATE_DEFAULT_HOME_FILTER)) {
            LauncherHomeFilter.fromKey(savedInstanceState.getString(STATE_DEFAULT_HOME_FILTER))
        } else {
            defaultHome
        }
        enginesExpanded = savedInstanceState?.getBoolean(STATE_ENGINES_EXPANDED) == true
        bindFilterChipViews()
        renderFilterChips()
        renderUpdateBanner()
        onboardingLaunched = savedInstanceState?.getBoolean(STATE_ONBOARDING_LAUNCHED) == true
        pendingLinkAfterStoragePermission = savedInstanceState?.getBoolean(STATE_PENDING_LINK_PERMISSION) == true
    }

    private fun bindFilterChipViews() {
        filterScrollView = findViewById(R.id.engine_filter_scroll)
        engineSubFilterScroll = findViewById(R.id.engine_subfilter_scroll)
        engineChip = findViewById(R.id.filter_chip_engine)
        engineChip.setOnClickListener {
            enginesExpanded = !enginesExpanded
            renderFilterChips()
        }
        filterChips = linkedMapOf(
            LauncherHomeFilter.ALL to findViewById(R.id.filter_chip_all),
            LauncherHomeFilter.FAVORITES to findViewById(R.id.filter_chip_favorites),
            LauncherHomeFilter.INSTALLED to findViewById(R.id.filter_chip_installed),
            LauncherHomeFilter.SYSTEM4 to findViewById(R.id.filter_chip_system4),
            LauncherHomeFilter.SYSTEM35 to findViewById(R.id.filter_chip_system35),
            LauncherHomeFilter.SYSTEM13 to findViewById(R.id.filter_chip_system13)
        )
    }

    private fun renderFilterChips() {
        if (::engineSubFilterScroll.isInitialized) {
            engineSubFilterScroll.visibility = if (enginesExpanded) View.VISIBLE else View.GONE
        }
        for ((filter, chip) in filterChips) {
            if (filter in engineFilters) chip.visibility = if (enginesExpanded) View.VISIBLE else View.GONE
            UiKit.styleFilterChip(chip, filter == activeFilter)
        }
        val selected = activeFilter in engineFilters && !enginesExpanded
        val label = if (selected) filterChips.getValue(activeFilter).text else getString(R.string.launcher_filter_engine)
        engineChip.text = if (enginesExpanded) "$label  ▴" else "$label  ▾"
        UiKit.styleFilterChip(engineChip, selected)
    }

    private fun scrollSelectedFilterChipIntoView() {
        if (!::filterScrollView.isInitialized) return
        val inSecondRow = enginesExpanded && activeFilter in engineFilters
        val chip = if (!enginesExpanded && activeFilter in engineFilters) engineChip else filterChips.getValue(activeFilter)
        val scroll = if (inSecondRow && ::engineSubFilterScroll.isInitialized) engineSubFilterScroll else filterScrollView
        scroll.post {
            val targetX = (chip.left - (scroll.width - chip.width) / 2).coerceAtLeast(0)
            scroll.smoothScrollTo(targetX, 0)
        }
    }

    private fun selectCategoryFilter(filter: LauncherHomeFilter, scrollChip: Boolean = false) {
        activeFilter = filter
        if (filter !in engineFilters) {
            enginesExpanded = false
        }
        renderFilterChips()
        if (::adapter.isInitialized) {
            adapter.setCategoryFilter(filter)
            if (::listView.isInitialized) {
                listView.setSelection(0)
            }
            updateSearchEmptyState()
        }
        if (scrollChip) {
            scrollSelectedFilterChipIntoView()
        }
    }

    private fun initializeLauncher(): String? {
        val savedInstanceState = initialState
        initialState = null
        gameList = obtainGameList(this, refresh = false, allowAsyncInit = true)
        val initialRunningRoot = GameCatalog.getRunningGameRoot(this)
        adapter = GameSelectAdapter(this, gameList, initialRunningRoot)
        recordRenderedSnapshot(initialRunningRoot)

        val banner = findViewById<TextView>(R.id.active_install_banner)
        banner.setOnClickListener { onActiveInstallBannerClick() }
        findViewById<TextView>(R.id.update_banner).setOnClickListener {
            val tag = availableRelease ?: return@setOnClickListener
            val cached = AppUpdater.getAvailableRelease()?.takeIf { it.tag.equals(tag, ignoreCase = true) }
            if (cached != null) {
                AppUpdater.showUpdateDialog(this, cached)
            } else {
                AppUpdater.checkManually(this) { release ->
                    availableRelease = release.tag
                    renderUpdateBanner()
                }
            }
        }

        searchBarContainer = findViewById(R.id.search_bar_container)
        searchInput = findViewById(R.id.search_input)
        searchEmptyView = findViewById(R.id.search_empty_view)
        listView = findViewById(R.id.list)
        UiKit.bindEmptyState(searchEmptyView, R.drawable.ic_search, getString(R.string.search_empty))

        searchInput.addTextChangedListener(object : TextWatcher {
            override fun beforeTextChanged(s: CharSequence?, start: Int, count: Int, after: Int) {}
            override fun onTextChanged(s: CharSequence?, start: Int, before: Int, count: Int) {
                val query = s?.toString().orEmpty()
                cancelPendingSearchDebounce()
                if (query.isEmpty()) {
                    adapter.setFilter("")
                    updateSearchEmptyState()
                } else {
                    val runnable = Runnable {
                        pendingSearchRunnable = null
                        if (!isFinishing && !isDestroyed && ::adapter.isInitialized) {
                            adapter.setFilter(query)
                            updateSearchEmptyState()
                        }
                    }
                    pendingSearchRunnable = runnable
                    searchDebounceHandler.postDelayed(runnable, searchDebounceMs)
                }
            }
            override fun afterTextChanged(s: Editable?) {}
        })
        searchInput.setOnEditorActionListener { _, actionId, _ ->
            if (actionId == EditorInfo.IME_ACTION_SEARCH) {
                flushPendingSearchFilter()
                hideSoftKeyboard()
                searchInput.clearFocus()
                true
            } else {
                false
            }
        }
        findViewById<ImageButton>(R.id.btn_search_clear).setOnClickListener {
            if (searchInput.text.isNotEmpty()) {
                searchInput.setText("")
            } else {
                setSearchVisible(false)
            }
        }

        findViewById<ImageButton>(R.id.fab_import_game).setOnClickListener {
            onImportOtherGameClicked()
        }

        listView.adapter = adapter
        listView.setOnScrollListener(object : AbsListView.OnScrollListener {
            override fun onScrollStateChanged(view: AbsListView?, scrollState: Int) {
                when (scrollState) {
                    AbsListView.OnScrollListener.SCROLL_STATE_FLING -> {
                        adapter.deferAsyncIconDecode = true
                    }
                    AbsListView.OnScrollListener.SCROLL_STATE_IDLE,
                    AbsListView.OnScrollListener.SCROLL_STATE_TOUCH_SCROLL -> {
                        if (adapter.deferAsyncIconDecode) {
                            adapter.deferAsyncIconDecode = false
                            adapter.bindVisibleDeferredIcons(listView)
                        }
                    }
                }
            }

            override fun onScroll(
                view: AbsListView?,
                firstVisibleItem: Int,
                visibleItemCount: Int,
                totalItemCount: Int
            ) = Unit
        })
        for ((filter, chip) in filterChips) {
            chip.setOnClickListener { selectCategoryFilter(filter) }
        }
        adapter.setCategoryFilter(activeFilter)
        renderFilterChips()
        updateSearchEmptyState()
        if (activeFilter != LauncherHomeFilter.ALL) {
            scrollSelectedFilterChipIntoView()
        }
        listView.setOnItemClickListener { _, _, pos, _ ->
            val entry = adapter.getGameEntry(pos) ?: return@setOnItemClickListener
            val explicitPath = if (!GameCatalog.isBuiltInGameId(entry.descriptor.id)) {
                entry.primaryItem?.path?.path
            } else {
                null
            }
            openGameHub(
                gameId = entry.descriptor.id,
                gamePath = explicitPath,
                restoreInstallDialog = gameList.isInstallingForGame(entry.descriptor.id)
            )
        }

        if (savedInstanceState != null) {
            val savedVisible = savedInstanceState.getBoolean(STATE_SEARCH_VISIBLE, false)
            val savedQuery = savedInstanceState.getString(STATE_SEARCH_QUERY, "")
            if (savedVisible || savedQuery.isNotEmpty()) {
                searchBarContainer.visibility = View.VISIBLE
                searchInput.setText(savedQuery)
                searchInput.setSelection(searchInput.text.length)
                adapter.setFilter(savedQuery)
                updateSearchEmptyState()
                syncSearchBackCallback(true)
            }
        }

        handleRestoreDialogIntent(intent)
        if (savedInstanceState == null && AppSettings.isUpdateCheckEnabled(this)) {
            val lang = AppSettings.resolveLocale(this).language
            Thread({
                val res = UpdateCheck.checkForUpdate(BuildConfig.GIT_COMMIT, BuildConfig.VERSION_CODE, lang)
                if (res is UpdateCheck.CheckResult.UpdateAvailable) runOnUiThread {
                    if (!isFinishing && !isDestroyed && AppSettings.isUpdateCheckEnabled(this)) {
                        AppUpdater.setAvailableRelease(res.release)
                        availableRelease = res.release.tag
                        renderUpdateBanner()
                    }
                }
            }, "AliceHub update check").apply { isDaemon = true }.start()
        }
        return initialRunningRoot
    }

    private fun renderUpdateBanner() {
        if (!AppSettings.isUpdateCheckEnabled(this)) availableRelease = null
        val tag = availableRelease
        val banner = findViewById<TextView>(R.id.update_banner)
        banner.visibility = if (tag == null) View.GONE else View.VISIBLE
        if (tag != null) banner.text = getString(R.string.update_available_message, tag)
    }

    override fun onSaveInstanceState(outState: Bundle) {
        super.onSaveInstanceState(outState)
        initialState?.let { outState.putAll(it) }
        outState.putBoolean(STATE_ONBOARDING_LAUNCHED, onboardingLaunched)
        outState.putString(STATE_AVAILABLE_RELEASE, availableRelease)
        outState.putString(STATE_ACTIVE_FILTER, activeFilter.key)
        outState.putString(STATE_DEFAULT_HOME_FILTER, lastAppliedDefaultHomeFilter.key)
        outState.putBoolean(STATE_ENGINES_EXPANDED, enginesExpanded)
        outState.putBoolean(STATE_PENDING_LINK_PERMISSION, pendingLinkAfterStoragePermission)
        if (::searchBarContainer.isInitialized) {
            outState.putBoolean(STATE_SEARCH_VISIBLE, searchBarContainer.visibility == View.VISIBLE)
            outState.putString(STATE_SEARCH_QUERY, searchInput.text?.toString().orEmpty())
        }
    }

    @Deprecated("Deprecated in Java")
    @Suppress("DEPRECATION")
    override fun onBackPressed() {
        if (::searchBarContainer.isInitialized && searchBarContainer.visibility == View.VISIBLE) {
            setSearchVisible(false)
            return
        }
        super.onBackPressed()
    }

    private fun syncSearchBackCallback(active: Boolean) {
        if (Build.VERSION.SDK_INT < 33) return
        if (active) {
            if (searchBackCallback == null) {
                val cb = OnBackInvokedCallback { setSearchVisible(false) }
                onBackInvokedDispatcher.registerOnBackInvokedCallback(
                    OnBackInvokedDispatcher.PRIORITY_DEFAULT,
                    cb
                )
                searchBackCallback = cb
            }
        } else {
            val cb = searchBackCallback as? OnBackInvokedCallback ?: return
            try {
                onBackInvokedDispatcher.unregisterOnBackInvokedCallback(cb)
            } catch (_: Throwable) {
            }
            searchBackCallback = null
        }
    }

    private fun recordRenderedSnapshot(runningRoot: String?) {
        lastRenderedDataVersion = gameList.dataVersion
        lastRenderedSortMode = AppSettings.getGameSortMode(this)
        lastRenderedLocaleTag = AppSettings.resolveLocale(this).toLanguageTag()
        lastRenderedRunningRoot = runningRoot
        lastRenderedInstallingGameId = gameList.activeTargetGameId
        lastRenderedFavoriteIds = AppSettings.getFavoriteGameIds(this)
    }

    private fun reloadEntries(runningRoot: String? = GameCatalog.getRunningGameRoot(this)) {
        adapter.reload(runningRoot)
        recordRenderedSnapshot(runningRoot)
        updateSearchEmptyState()
    }

    private fun updateSearchEmptyState() {
        val showEmpty = adapter.count == 0 && (adapter.hasQuery() || activeFilter != LauncherHomeFilter.ALL)
        if (showEmpty) {
            when {
                adapter.hasQuery() ->
                    UiKit.bindEmptyState(searchEmptyView, R.drawable.ic_search, getString(R.string.search_empty))
                activeFilter == LauncherHomeFilter.FAVORITES ->
                    UiKit.bindEmptyState(searchEmptyView, R.drawable.ic_star_outline, getString(R.string.launcher_empty_favorites))
                activeFilter == LauncherHomeFilter.INSTALLED ->
                    UiKit.bindEmptyState(searchEmptyView, R.drawable.ic_folder_open, getString(R.string.launcher_empty_installed))
                else ->
                    UiKit.bindEmptyState(searchEmptyView, R.drawable.ic_extension, getString(R.string.launcher_empty_engine))
            }
        }
        searchEmptyView.visibility = if (showEmpty) View.VISIBLE else View.GONE
        listView.visibility = if (showEmpty) View.GONE else View.VISIBLE
    }

    private fun cancelPendingSearchDebounce() {
        pendingSearchRunnable?.let { searchDebounceHandler.removeCallbacks(it) }
        pendingSearchRunnable = null
    }

    private fun flushPendingSearchFilter() {
        if (pendingSearchRunnable != null) {
            cancelPendingSearchDebounce()
            if (::adapter.isInitialized && ::searchInput.isInitialized) {
                adapter.setFilter(searchInput.text?.toString().orEmpty())
                updateSearchEmptyState()
            }
        }
    }

    private fun setSearchVisible(visible: Boolean) {
        if (visible) {
            searchBarContainer.visibility = View.VISIBLE
            syncSearchBackCallback(true)
            searchInput.requestFocus()
            searchInput.post {
                val imm = getSystemService(Context.INPUT_METHOD_SERVICE) as? InputMethodManager
                imm?.showSoftInput(searchInput, InputMethodManager.SHOW_IMPLICIT)
            }
        } else {
            cancelPendingSearchDebounce()
            syncSearchBackCallback(false)
            hideSoftKeyboard()
            searchInput.setText("")
            searchInput.clearFocus()
            searchBarContainer.visibility = View.GONE
            adapter.setFilter("")
            updateSearchEmptyState()
        }
    }

    private fun hideSoftKeyboard() {
        val imm = getSystemService(Context.INPUT_METHOD_SERVICE) as? InputMethodManager
        imm?.hideSoftInputFromWindow(searchInput.windowToken, 0)
    }

    override fun onNewIntent(intent: Intent?) {
        super.onNewIntent(intent)
        setIntent(intent)
        handleRestoreDialogIntent(intent)
        if (::gameList.isInitialized) {
            reloadEntries()
            renderInstallState(gameList.installState)
        }
    }

    override fun onRequestPermissionsResult(
        requestCode: Int,
        permissions: Array<out String>,
        grantResults: IntArray
    ) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults)
        if (requestCode == InstallForegroundService.REQ_POST_NOTIFICATIONS) {
            InstallForegroundService.flushLatestNotification(this)
        } else if (requestCode == STORAGE_PERMISSION_REQUEST && pendingLinkAfterStoragePermission) {
            pendingLinkAfterStoragePermission = false
            if (AppStorage.hasPermission(this)) {
                pendingPostResumeAction = { startDirectPathLinkFlow() }
            }
        }
    }

    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        super.onActivityResult(requestCode, resultCode, data)
        if (requestCode == LAUNCHER_ONBOARDING_REQ) {
            onboardingLaunched = false
            if (resultCode != RESULT_OK) finish()
            return
        }
        if (requestCode == STORAGE_PERMISSION_REQUEST) {
            if (pendingLinkAfterStoragePermission) {
                pendingLinkAfterStoragePermission = false
                if (AppStorage.hasPermission(this)) {
                    pendingPostResumeAction = { startDirectPathLinkFlow() }
                }
            }
            return
        }
        if (resultCode != RESULT_OK) return
        val uri = data?.data ?: return
        when (requestCode) {
            LAUNCHER_INSTALL_DIR_REQ -> {
                pendingPostResumeAction = {
                    InstallForegroundService.requestNotificationPermissionIfNeeded(this)
                    gameList.installDirectory(uri = uri)
                    reloadEntries()
                    renderInstallState(gameList.installState)
                }
            }
            LAUNCHER_INSTALL_ARCHIVE_REQ -> {
                pendingPostResumeAction = {
                    InstallForegroundService.requestNotificationPermissionIfNeeded(this)
                    gameList.installArchive(uri = uri)
                    reloadEntries()
                    renderInstallState(gameList.installState)
                }
            }
            LAUNCHER_LINK_DIR_REQ -> {
                pendingPostResumeAction = {
                    LinkedPathUi.handlePickedTreeUri(
                        activity = this,
                        uri = uri,
                        onResolvedDir = { dir -> linkExternalDirectory(dir) }
                    )
                }
            }
        }
    }

    private fun startDirectPathLinkFlow() {
        LinkedPathUi.showLinkPathChooser(
            activity = this,
            treePickerReqCode = LAUNCHER_LINK_DIR_REQ,
            onPermissionRequested = { pendingLinkAfterStoragePermission = true },
            onManualPathSelected = { dir -> linkExternalDirectory(dir) }
        )
    }

    private fun linkExternalDirectory(dir: java.io.File) {
        if (!::gameList.isInitialized) return
        gameList.linkDirectoryAsync(dir = dir) { result ->
            if (isFinishing || isDestroyed) return@linkDirectoryAsync
            if (result.error == null) {
                reloadEntries()
            }
            LinkedPathUi.showLinkResultFeedback(
                activity = this,
                result = result,
                onPermissionRequested = { pendingLinkAfterStoragePermission = true }
            )
        }
    }

    private fun onImportOtherGameClicked() {
        if (gameList.installState is InstallState.Installing) {
            onActiveInstallBannerClick()
            return
        }
        GameCatalog.showLocalGameImportDialog(
            activity = this,
            titleRes = R.string.action_import_other_game,
            archiveReqCode = LAUNCHER_INSTALL_ARCHIVE_REQ,
            dirReqCode = LAUNCHER_INSTALL_DIR_REQ,
            onLinkDirectPath = { startDirectPathLinkFlow() }
        )
    }

    private fun handleRestoreDialogIntent(srcIntent: Intent?) {
        if (::gameList.isInitialized &&
            srcIntent?.getBooleanExtra(InstallForegroundService.EXTRA_RESTORE_INSTALL_DIALOG, false) == true
        ) {
            srcIntent.removeExtra(InstallForegroundService.EXTRA_RESTORE_INSTALL_DIALOG)
            val targetGameId = gameList.activeTargetGameId
            if (!targetGameId.isNullOrBlank()) {
                pendingPostResumeAction = {
                    openGameHub(targetGameId, restoreInstallDialog = true)
                }
            } else {
                gameList.restoreInstallProgress()
            }
        }
    }

    override fun onResume() {
        super.onResume()
        resumed = true
        if (!AppSettings.isOnboardingComplete(this)) {
            if (!onboardingLaunched && !isFinishing) {
                onboardingLaunched = true
                startActivityForResult(Intent(this, OnboardingActivity::class.java), LAUNCHER_ONBOARDING_REQ)
            }
            return
        }
        val onMigrationComplete = {
            if (resumed && !isFinishing && !isDestroyed) {
                continueResumeAfterStorageCheck()
            }
        }
        if (SharedStorageMigration.attach(this, onMigrationComplete)) return

        val publicRoot = AppStorage.publicRoot(this)
        if (publicRoot == null) {
            continueResumeAfterStorageCheck()
            return
        }

        val canCheckMigration = savedGameList?.canRelocateStorage() != false &&
            !SaveManagerActivity.hasActiveSaveOperation() &&
            !UncensoredPatchManager.isAnyDownloading() &&
            !GameCatalog.isGameProcessRunning(this)
        val rootPreparedBefore = AppStorage.isPublicRootPreparedInPrefs(this, publicRoot)

        if (!canCheckMigration) {
            continueResumeAfterStorageCheck()
            return
        }

        if (rootPreparedBefore) {
            // Already prepared for this root: show launcher immediately and verify residual/conflict
            // storage state off the main thread so onResume never blocks on recursive SHA-256 walks.
            continueResumeAfterStorageCheck()
            launchAsyncStoragePreparationCheck(blockLauncherInit = false, onMigrationComplete = onMigrationComplete)
        } else {
            // First-time preparation on a new public storage root: run the check off the main thread
            // before starting disk sync to avoid racing with migration.
            launchAsyncStoragePreparationCheck(blockLauncherInit = true, onMigrationComplete = onMigrationComplete)
        }
    }

    private fun continueResumeAfterStorageCheck() {
        val didInitialize = !::gameList.isInitialized
        val initialRunningRoot = if (didInitialize) initializeLauncher() else null
        resumeLauncher(initialRunningRoot, hasPrecomputedRunningRoot = didInitialize)
        WebDavSaveSync.flushPendingExitUploadAsync(this)
        AppUpdater.resumePendingInstall(this)
    }

    private fun launchAsyncStoragePreparationCheck(
        blockLauncherInit: Boolean,
        onMigrationComplete: () -> Unit
    ) {
        storageCheckJob?.cancel()
        val gen = storageCheckGeneration.incrementAndGet()
        val appCtx = applicationContext
        storageCheckJob = launcherScope.launch {
            val needsPrep = withContext(Dispatchers.IO) {
                AppStorage.checkPublicStoragePreparationCached(appCtx)
            }
            if (!resumed || isFinishing || isDestroyed || storageCheckGeneration.get() != gen) {
                return@launch
            }
            if (needsPrep) {
                val started = startVerifiedStorageMigration(
                    this@LauncherActivity,
                    retry = false,
                    onComplete = onMigrationComplete
                )
                if (!started && blockLauncherInit) {
                    continueResumeAfterStorageCheck()
                }
            } else {
                SharedStorageMigration.showPendingFailureNotice(this@LauncherActivity)
                if (blockLauncherInit) {
                    continueResumeAfterStorageCheck()
                }
            }
        }
    }

    private fun resumeLauncher(
        precomputedRunningRoot: String? = null,
        hasPrecomputedRunningRoot: Boolean = false
    ) {
        val latestList = obtainGameList(this, refresh = false, allowAsyncInit = true)
        val runningRoot = if (hasPrecomputedRunningRoot) precomputedRunningRoot else GameCatalog.getRunningGameRoot(this)
        if (latestList !== gameList) {
            setGameList(latestList, runningRoot)
        } else {
            gameList.observer = this
            val curVersion = gameList.dataVersion
            val curSort = AppSettings.getGameSortMode(this)
            val curLocale = AppSettings.resolveLocale(this).toLanguageTag()
            val curInstalling = gameList.activeTargetGameId
            val curFavIds = AppSettings.getFavoriteGameIds(this)
            val curDefaultHome = AppSettings.getDefaultHomeFilter(this)
            when {
                curVersion != lastRenderedDataVersion ||
                    curSort != lastRenderedSortMode ||
                    curLocale != lastRenderedLocaleTag -> {
                    val sortChanged = curSort != lastRenderedSortMode
                    reloadEntries(runningRoot)
                    if (sortChanged) {
                        if (::listView.isInitialized) listView.setSelection(0)
                        invalidateOptionsMenu()
                    }
                }
                runningRoot != lastRenderedRunningRoot ||
                    curInstalling != lastRenderedInstallingGameId -> {
                    adapter.refreshTransientStates(runningRoot)
                    recordRenderedSnapshot(runningRoot)
                }
                curFavIds != lastRenderedFavoriteIds -> {
                    adapter.refreshFavorites()
                    recordRenderedSnapshot(runningRoot)
                    updateSearchEmptyState()
                }
            }
            if (curDefaultHome != lastAppliedDefaultHomeFilter) {
                lastAppliedDefaultHomeFilter = curDefaultHome
                selectCategoryFilter(curDefaultHome, scrollChip = true)
            } else {
                renderFilterChips()
            }
            renderInstallState(gameList.installState)
        }
        gameList.syncFromDiskAsync {
            if (!isFinishing && !isDestroyed) {
                reloadEntries()
            }
        }
        if (::adapter.isInitialized && adapter.deferAsyncIconDecode) {
            adapter.deferAsyncIconDecode = false
            if (::listView.isInitialized) {
                adapter.bindVisibleDeferredIcons(listView)
            }
        }
        val postAction = pendingPostResumeAction
        pendingPostResumeAction = null
        postAction?.invoke()
        ErrorReportKit.checkAndShowPendingCrash(this)
        renderUpdateBanner()
    }

    override fun onPause() {
        resumed = false
        storageCheckJob?.cancel()
        if (::gameList.isInitialized && gameList.observer === this) {
            gameList.observer = null
        }
        dismissProgressDialog()
        super.onPause()
    }

    override fun onDestroy() {
        cancelPendingSearchDebounce()
        storageCheckJob?.cancel()
        launcherScope.cancel()
        SharedStorageMigration.detach(this)
        syncSearchBackCallback(false)
        if (::gameList.isInitialized && gameList.observer === this) {
            gameList.observer = null
        }
        dismissProgressDialog()
        super.onDestroy()
    }

    override fun onCreateOptionsMenu(menu: Menu): Boolean {
        menuInflater.inflate(R.menu.launcher_menu, menu)
        return true
    }

    private fun sortMenuItemId(mode: GameSortMode): Int = when (mode) {
        GameSortMode.CATALOG -> R.id.action_sort_catalog
        GameSortMode.NAME -> R.id.action_sort_name
        GameSortMode.RATING -> R.id.action_sort_rating
        GameSortMode.RELEASE_DATE -> R.id.action_sort_release_date
    }

    private fun sortModeShortLabelRes(mode: GameSortMode): Int = when (mode) {
        GameSortMode.CATALOG -> R.string.game_sort_catalog_short
        GameSortMode.NAME -> R.string.game_sort_name_short
        GameSortMode.RATING -> R.string.game_sort_rating_short
        GameSortMode.RELEASE_DATE -> R.string.game_sort_release_date_short
    }

    override fun onPrepareOptionsMenu(menu: Menu): Boolean {
        val mode = AppSettings.getGameSortMode(this)
        val sortItem = menu.findItem(R.id.action_sort)
        if (sortItem != null) {
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
                sortItem.contentDescription =
                    "${getString(R.string.settings_game_sort)}, ${getString(sortModeShortLabelRes(mode))}"
            }
            val sortMenu = sortItem.subMenu
            if (sortMenu != null) {
                sortMenu.clearHeader()
                for (candidate in GameSortMode.values()) {
                    sortMenu.findItem(sortMenuItemId(candidate))?.isCheckable = true
                }
                // Radio-style group: checking the selected item also clears the previous one.
                // Avoid also setting false on siblings, which can clear the group's checked state.
                sortMenu.findItem(sortMenuItemId(mode))?.isChecked = true
            }
        }
        return super.onPrepareOptionsMenu(menu)
    }

    private fun applyGameSortMode(mode: GameSortMode) {
        if (AppSettings.getGameSortMode(this) == mode) return
        AppSettings.setGameSortMode(this, mode)
        if (::gameList.isInitialized) {
            reloadEntries()
            if (::listView.isInitialized) {
                listView.setSelection(0)
            }
        }
        invalidateOptionsMenu()
    }

    override fun onOptionsItemSelected(item: MenuItem): Boolean {
        if (!::gameList.isInitialized) return super.onOptionsItemSelected(item)
        return when (item.itemId) {
            R.id.action_search -> {
                setSearchVisible(searchBarContainer.visibility != View.VISIBLE)
                true
            }
            R.id.action_sort_catalog -> { applyGameSortMode(GameSortMode.CATALOG); true }
            R.id.action_sort_name -> { applyGameSortMode(GameSortMode.NAME); true }
            R.id.action_sort_rating -> { applyGameSortMode(GameSortMode.RATING); true }
            R.id.action_sort_release_date -> { applyGameSortMode(GameSortMode.RELEASE_DATE); true }
            R.id.action_settings -> {
                startActivity(Intent(this, SettingsActivity::class.java))
                true
            }
            else -> super.onOptionsItemSelected(item)
        }
    }

    private fun openGameHub(gameId: String, gamePath: String? = null, restoreInstallDialog: Boolean = false) {
        val intent = Intent(this, GameHubActivity::class.java)
            .putExtra(GameHubActivity.EXTRA_GAME_ID, gameId)
        if (!gamePath.isNullOrBlank()) {
            intent.putExtra(GameHubActivity.EXTRA_GAME_PATH, gamePath)
        }
        if (restoreInstallDialog) {
            intent.putExtra(InstallForegroundService.EXTRA_RESTORE_INSTALL_DIALOG, true)
        }
        startActivity(intent)
    }

    private fun onActiveInstallBannerClick() {
        val targetGameId = gameList.activeTargetGameId
        if (!targetGameId.isNullOrBlank()) {
            openGameHub(targetGameId, restoreInstallDialog = true)
        } else {
            gameList.restoreInstallProgress()
            renderInstallState(gameList.installState)
        }
    }

    override fun onInstallProgress(path: String) {
        val now = android.os.SystemClock.uptimeMillis()
        val curTargetId = gameList.activeTargetGameId
        if (curTargetId != lastRenderedInstallingGameId) {
            lastRenderedInstallingGameId = curTargetId
            adapter.refreshTransientStates(lastRenderedRunningRoot)
        }
        if (now - lastProgressRenderMs < 80L) return
        lastProgressRenderMs = now
        renderInstallState(gameList.installState)
    }

    override fun onInstallSuccess() {
        lastProgressRenderMs = 0L
        lastRenderedInstallingGameId = null
        val st = gameList.installState
        if (st is InstallState.Idle) {
            reloadEntries()
        }
        renderInstallState(st)
    }

    override fun onInstallCancelled() {
        lastProgressRenderMs = 0L
        lastRenderedInstallingGameId = null
        val st = gameList.installState
        if (st is InstallState.Idle) {
            reloadEntries()
        }
        renderInstallState(st)
    }

    override fun onInstallFailure(msgId: Int) {
        lastProgressRenderMs = 0L
        lastRenderedInstallingGameId = null
        val st = gameList.installState
        if (st is InstallState.Idle) {
            reloadEntries()
        }
        renderInstallState(st)
    }

    private fun setGameList(
        newGameList: GameList,
        runningRoot: String? = GameCatalog.getRunningGameRoot(this)
    ) {
        if (gameList.observer === this) {
            gameList.observer = null
        }
        gameList = newGameList
        gameList.observer = this
        adapter.updateGameList(gameList, runningRoot)
        adapter.setFilter(searchInput.text?.toString().orEmpty())
        recordRenderedSnapshot(runningRoot)
        updateSearchEmptyState()
        renderInstallState(gameList.installState)
    }

    private fun renderInstallState(state: InstallState) {
        if (isFinishing || isDestroyed) return
        val banner = findViewById<TextView>(R.id.active_install_banner)
        banner?.visibility = if (state is InstallState.Installing) View.VISIBLE else View.GONE

        when (state) {
            InstallState.Idle -> dismissProgressDialog()
            is InstallState.Installing -> {
                val targetGameId = gameList.activeTargetGameId
                if (gameList.isProgressMinimized || !targetGameId.isNullOrBlank()) {
                    dismissProgressDialog()
                } else {
                    showProgressDialog(
                        progress = state.progress,
                        permille = state.permille,
                        cancellable = state.cancellable,
                        resumable = state.resumable
                    )
                }
            }
            InstallState.Succeeded -> {
                dismissProgressDialog()
                reloadEntries()
                Toast.makeText(this, R.string.install_done_toast, Toast.LENGTH_SHORT).show()
                gameList.consumeInstallResult()
            }
            is InstallState.Cancelled -> {
                dismissProgressDialog()
                reloadEntries()
                if (state.paused) {
                    Toast.makeText(this, R.string.online_download_paused_toast, Toast.LENGTH_LONG).show()
                } else {
                    Toast.makeText(this, R.string.install_cancelled_toast, Toast.LENGTH_SHORT).show()
                }
                gameList.consumeInstallResult()
            }
            is InstallState.Failed -> {
                dismissProgressDialog()
                reloadEntries()
                gameList.consumeInstallResult()
                AlertDialog.Builder(this).setTitle(R.string.error)
                    .setMessage(state.msgId)
                    .setPositiveButton(R.string.ok, null)
                    .show()
                    .also { HighRefreshRate.apply(it) }
            }
        }
    }

    private fun showProgressDialog(
        progress: String? = null,
        permille: Int? = null,
        cancellable: Boolean = false,
        resumable: Boolean = false
    ) {
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        if (progressDialog == null) {
            progressDialog = Dialog(this).apply {
                setTitle(R.string.install_dialog_title)
                setCancelable(false)
                setContentView(R.layout.progress_dialog)
                findViewById<Button>(R.id.btn_bg_install)?.setOnClickListener {
                    gameList.minimizeInstallProgress()
                    dismissProgressDialog()
                    renderInstallState(gameList.installState)
                    InstallForegroundService.requestNotificationPermissionIfNeeded(
                        this@LauncherActivity,
                        forceIfRationale = true
                    )
                    Toast.makeText(
                        this@LauncherActivity,
                        R.string.install_background_toast,
                        Toast.LENGTH_SHORT
                    ).show()
                }
                findViewById<Button>(R.id.btn_pause_install)?.setOnClickListener {
                    gameList.pauseInstall()
                }
                findViewById<Button>(R.id.btn_cancel_install)?.setOnClickListener {
                    gameList.cancelInstall()
                }
                HighRefreshRate.apply(this)
                show()
            }
        }
        val dlg = progressDialog ?: return
        progress?.let {
            dlg.findViewById<TextView>(R.id.text)?.text = getString(R.string.install_progress, it)
        }
        val bar = dlg.findViewById<ProgressBar>(R.id.progress_bar)
        if (bar != null) {
            if (permille != null) {
                bar.visibility = View.VISIBLE
                bar.progress = permille.coerceIn(0, 1000)
            } else {
                bar.visibility = View.GONE
            }
        }
        val pauseBtn = dlg.findViewById<Button>(R.id.btn_pause_install)
        if (pauseBtn != null) {
            pauseBtn.visibility = if (cancellable && resumable) View.VISIBLE else View.GONE
        }
        val cancelBtn = dlg.findViewById<Button>(R.id.btn_cancel_install)
        if (cancelBtn != null) {
            cancelBtn.visibility = if (cancellable) View.VISIBLE else View.GONE
            cancelBtn.setText(R.string.cancel)
        }
    }

    private fun dismissProgressDialog() {
        window.clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        val dlg = progressDialog
        progressDialog = null
        if (dlg != null && !isDestroyed && dlg.isShowing) {
            try {
                dlg.dismiss()
            } catch (_: Throwable) {
            }
        }
    }
}
