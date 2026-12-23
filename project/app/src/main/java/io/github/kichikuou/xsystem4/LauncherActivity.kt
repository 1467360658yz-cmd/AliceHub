package io.github.kichikuou.xsystem4

import android.app.Activity
import android.app.AlertDialog
import android.app.Dialog
import android.content.ActivityNotFoundException
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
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
import java.lang.ref.WeakReference
import java.util.Locale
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

internal class GameSelectAdapter(
    private val activity: Activity,
    private var gameList: GameList,
    initialRunningRoot: String? = GameCatalog.getRunningGameRoot(activity)
) : BaseAdapter() {
    companion object {
        const val VIEW_TYPE_GAME = 0
        const val VIEW_TYPE_HEADER = 1
        private const val HEADER_ID_FAVORITES = -1L
        private const val HEADER_ID_ALL_GAMES = -2L
        private const val TOUCH_ICON_DELAY_MS = 100L
        private const val PREFETCH_ROWS = 6
        private const val SEARCH_FIELD_SEP = '\u0000'

        private val EXTRA_SEARCH_KEYWORDS: Map<String, String> = mapOf(
            GameCatalog.ID_TSUMAMIGUI3JUN to "tsuma3so_junai",
            GameCatalog.ID_TSUMAMIGUI3NTR to "tsuma3so_netorare"
        )

        /**
         * Prebuilt O(1) lookup index mapping catalog game IDs to their alias predicate,
         * avoiding a 160-branch sequential scan per row on every search keystroke.
         */
        internal val ALIAS_MATCHERS: Map<String, (String) -> Boolean> = HashMap<String, (String) -> Boolean>(256).apply {
            put(GameCatalog.ID_RANCE04, GameCatalog::isRance04Alias)
            put(GameCatalog.ID_RANCE41, GameCatalog::isRance41Alias)
            put(GameCatalog.ID_RANCE42, GameCatalog::isRance42Alias)
            put(GameCatalog.ID_RANCE5D, GameCatalog::isRance5dAlias)
            put(GameCatalog.ID_RANCE06, GameCatalog::isRance06Alias)
            put(GameCatalog.ID_DAIAKUJI, GameCatalog::isDaiakujiAlias)
            put(GameCatalog.ID_DAIBANCHOU, GameCatalog::isDaibanchouAlias)
            put(GameCatalog.ID_DAITEIKOKU, GameCatalog::isDaiteikokuAlias)
            put(GameCatalog.ID_GALZOO, GameCatalog::isGalzooAlias)
            put(GameCatalog.ID_IXSEAL, GameCatalog::isIxsealAlias)
            put(GameCatalog.ID_HARUKA, GameCatalog::isHarukaAlias)
            put(GameCatalog.ID_TSUMASHIBORI, GameCatalog::isTsumashiboriAlias)
            put(GameCatalog.ID_TSUMAMIGUI, GameCatalog::isTsumamiguiAlias)
            put(GameCatalog.ID_TSUMAMIGUI3, GameCatalog::isTsumamigui3Alias)
            put(GameCatalog.ID_KAERUNYO, GameCatalog::isKaerunyoAlias)
            put(GameCatalog.ID_ATLACHNACHA, GameCatalog::isAtlachnachaAlias)
            put(GameCatalog.ID_REISHIKI, GameCatalog::isReishikiAlias)
            put(GameCatalog.ID_HARUURARE, GameCatalog::isHaruurareAlias)
            put(GameCatalog.ID_OKUSAMAJUN, GameCatalog::isOkusamaJunAlias)
            put(GameCatalog.ID_OKUSAMANTR, GameCatalog::isOkusamaNtrAlias)
            put(GameCatalog.ID_EVENICLE2RANCE, GameCatalog::isEvenicle2RanceAlias)
            put(GameCatalog.ID_EVENICLEGAIDEN, GameCatalog::isEvenicleGaidenAlias)
            put(GameCatalog.ID_WAIDONYO, GameCatalog::isWaidonyoAlias)
            put(GameCatalog.ID_RANCE6AFTER, GameCatalog::isRance6AfterAlias)
            put(GameCatalog.ID_YAKATA2, GameCatalog::isYakata2Alias)
            put(GameCatalog.ID_SDPSMARIA, GameCatalog::isSdpsMariaAlias)
            put(GameCatalog.ID_TOUSHIN3, GameCatalog::isToushin3Alias)
            put(GameCatalog.ID_OYAKORANKAN, GameCatalog::isOyakorankanAlias)
            put(GameCatalog.ID_YORUGAKURU, GameCatalog::isYorugakuruAlias)
            put(GameCatalog.ID_RANCE1DIGEST, GameCatalog::isRance1DigestAlias)
            put(GameCatalog.ID_MAMAN, GameCatalog::isMamanAlias)
            put(GameCatalog.ID_EVENICLERANCE, GameCatalog::isEvenicleRanceAlias)
            put(GameCatalog.ID_HAHARANMAN, GameCatalog::isHaharanmanAlias)
            put(GameCatalog.ID_TSUMAMIGUI2, GameCatalog::isTsumamigui2Alias)
            put(GameCatalog.ID_TSUMAMIGUI3JUN, GameCatalog::isTsumamigui3JunAlias)
            put(GameCatalog.ID_TSUMAMIGUI3NTR, GameCatalog::isTsumamigui3NtrAlias)
            put(GameCatalog.ID_DIABOLIQUE, GameCatalog::isDiaboliqueAlias)
            put(GameCatalog.ID_GAKUENKING, GameCatalog::isGakuenKingAlias)
            put(GameCatalog.ID_GAKUENKINGEX, GameCatalog::isGakuenKingExAlias)
            put(GameCatalog.ID_OUDOUYUUSHA, GameCatalog::isOudouYuushaAlias)
            put(GameCatalog.ID_TOUSHIN1, GameCatalog::isToushin1Alias)
            put(GameCatalog.ID_TOUSHIN2, GameCatalog::isToushin2Alias)
            put(GameCatalog.ID_DARCROWS, GameCatalog::isDarcrowsAlias)
            put(GameCatalog.ID_IKUSAMIKO, GameCatalog::isIkusaMikoAlias)
            put(GameCatalog.ID_ONLYYOU, GameCatalog::isOnlyYouAlias)
            put(GameCatalog.ID_SANBIKI, GameCatalog::isSanbikiAlias)
            put(GameCatalog.ID_PERSIOM, GameCatalog::isPersiomAlias)
            put(GameCatalog.ID_SEEINAO, GameCatalog::isSeeInAoAlias)
            put(GameCatalog.ID_HUSHABY, GameCatalog::isHushabyAlias)
            put(GameCatalog.ID_AYUMI, GameCatalog::isAyumiAlias)
            put(GameCatalog.ID_CIELCLAIRE, GameCatalog::isCielClaireAlias)
            put(GameCatalog.ID_NIGHTDEMON, GameCatalog::isNightDemonAlias)
            put(GameCatalog.ID_KATSUMI, GameCatalog::isKatsumiAlias)
            put(GameCatalog.ID_DRSTOP, GameCatalog::isDrStopAlias)
            put(GameCatalog.ID_DPSALL, GameCatalog::isDpsAllAlias)
            put(GameCatalog.ID_KOREDPS, GameCatalog::isKoreDpsAlias)
            put(GameCatalog.ID_KAERUALICE, GameCatalog::isKaeruAliceAlias)
            put(GameCatalog.ID_PROSTUDENTG, GameCatalog::isProstudentGAlias)
            put(GameCatalog.ID_PROSTUDENTGOOD, GameCatalog::isProstudentGoodAlias)
            put(GameCatalog.ID_PASTELCHIME, GameCatalog::isPastelChimeAlias)
            put(GameCatalog.ID_PASTELCHIME2, GameCatalog::isPastelChime2Alias)
            put(GameCatalog.ID_YAKATA3, GameCatalog::isYakata3Alias)
            put(GameCatalog.ID_DALK, GameCatalog::isDalkAlias)
            put(GameCatalog.ID_NINGENGARI, GameCatalog::isNingenGariAlias)
            put(GameCatalog.ID_PASCHACPP, GameCatalog::isPaschaCppAlias)
            put(GameCatalog.ID_PASCHA3, GameCatalog::isPascha3Alias)
            put(GameCatalog.ID_MAMATOTO, GameCatalog::isMamatotoAlias)
            put(GameCatalog.ID_ONLYYOURECROSS, GameCatalog::isOnlyYouReCrossAlias)
            put(GameCatalog.ID_MAMORIGAMI, GameCatalog::isMamorigamiAlias)
            put(GameCatalog.ID_AMBIVALENZ, GameCatalog::isAmbivalenzAlias)
            put(GameCatalog.ID_FUNNYBEE, GameCatalog::isFunnyBeeAlias)
            put(GameCatalog.ID_TOUSHIN2SP, GameCatalog::isToushin2SpAlias)
            put(GameCatalog.ID_MUGENHOUYOU, GameCatalog::isMugenHouyouAlias)
            put(GameCatalog.ID_OTOMESENKI, GameCatalog::isOtomeSenkiAlias)
            put(GameCatalog.ID_GAKUENHYOURYUU, GameCatalog::isGakuenHyouryuuAlias)
            put(GameCatalog.ID_MAIDNOSUSUME, GameCatalog::isMaidNoSusumeAlias)
            put(GameCatalog.ID_DALKGAIDEN, GameCatalog::isDalkGaidenAlias)
            put(GameCatalog.ID_MAMANYONYO, GameCatalog::isMamanyonyoAlias)
            put(GameCatalog.ID_MAJONOSHOKUZAI, GameCatalog::isMajoNoShokuzaiAlias)
            put(GameCatalog.ID_SABOTEN, GameCatalog::isSabotenAlias)
            put(GameCatalog.ID_DOUBLESENSEI, GameCatalog::isDoubleSenseiAlias)
            put(GameCatalog.ID_OJOUSAMA, GameCatalog::isOjousamaAlias)
            put(GameCatalog.ID_EDORANZE, GameCatalog::isEdoranzeAlias)
            put(GameCatalog.ID_VANISH, GameCatalog::isVanishAlias)
            put(GameCatalog.ID_HOKENSHITSU, GameCatalog::isHokenshitsuAlias)
            put(GameCatalog.ID_KAMUNAGARA, GameCatalog::isKamunagaraAlias)
            put(GameCatalog.ID_ERUMEIFLOWER, GameCatalog::isErumeiFlowerAlias)
            put(GameCatalog.ID_ERUMEIWAKARE, GameCatalog::isErumeiWakareAlias)
            put(GameCatalog.ID_MANANA1, GameCatalog::isManana1Alias)
            put(GameCatalog.ID_MANANA2, GameCatalog::isManana2Alias)
            put(GameCatalog.ID_MANANA3, GameCatalog::isManana3Alias)
            put(GameCatalog.ID_MANANA4, GameCatalog::isManana4Alias)
            put(GameCatalog.ID_MANANA5, GameCatalog::isManana5Alias)
            put(GameCatalog.ID_TSUMASAKURA, GameCatalog::isTsumaSakuraAlias)
            put(GameCatalog.ID_SHAMANSSANCTUARY, GameCatalog::isShamansSanctuaryAlias)
            put(GameCatalog.ID_ALIVEZ, GameCatalog::isAliveZAlias)
            put(GameCatalog.ID_DUNGEONSDOLLS, GameCatalog::isDungeonsDollsAlias)
            put(GameCatalog.ID_SUZUMIYA, GameCatalog::isSuzumiyaAlias)
            put(GameCatalog.ID_SHIMAIMA, GameCatalog::isShimaimaAlias)
            put(GameCatalog.ID_DAIBANCHOUGAIDEN, GameCatalog::isDaibanchouGaidenAlias)
            put(GameCatalog.ID_COSPLAYLEMON, GameCatalog::isCosplayLemonAlias)
            put(GameCatalog.ID_WHIPHONEY, GameCatalog::isWhipHoneyAlias)
            put(GameCatalog.ID_ONIMUSU, GameCatalog::isOnimusuAlias)
            put(GameCatalog.ID_PROGRX, GameCatalog::isProGrxAlias)
            put(GameCatalog.ID_DPSVERN, GameCatalog::isDpsVerNAlias)
            put(GameCatalog.ID_SUKIIRONO, GameCatalog::isSukiironoAlias)
            put(GameCatalog.ID_GIRLS, GameCatalog::isGirlsAlias)
            put(GameCatalog.ID_DEBUT, GameCatalog::isDebutAlias)
            put(GameCatalog.ID_HARUKAVSESCA, GameCatalog::isHarukaVsEscaAlias)
            put(GameCatalog.ID_HARUKANINJA, GameCatalog::isHarukaNinjaAlias)
            put(GameCatalog.ID_MEGANE, GameCatalog::isMeganeAlias)
            put(GameCatalog.ID_RACHELSAKURA, GameCatalog::isRachelSakuraAlias)
            put(GameCatalog.ID_SABAKUNIKA, GameCatalog::isSabakuNikaAlias)
            put(GameCatalog.ID_VANISHPALM, GameCatalog::isVanishPalmAlias)
            put(GameCatalog.ID_BLADEBRIDERS, GameCatalog::isBladeBridersAlias)
            put(GameCatalog.ID_DORAPEKO, GameCatalog::isDorapekoAlias)
            put(GameCatalog.ID_HANIWAPETIT, GameCatalog::isHaniwaPetitAlias)
            put(GameCatalog.ID_YAKATA456, GameCatalog::isYakata456Alias)
            put(GameCatalog.ID_UMINIOCHITE, GameCatalog::isUmiNiOchiteAlias)
            put(GameCatalog.ID_GAKUENHYOURYUU2, GameCatalog::isGakuenHyouryuu2Alias)
            put(GameCatalog.ID_YOUSEI, GameCatalog::isYouseiAlias)
            put(GameCatalog.ID_TOBIRA, GameCatalog::isTobiraAlias)
            put(GameCatalog.ID_BUROBURO, GameCatalog::isBuroburoAlias)
            put(GameCatalog.ID_KUDAKERO, GameCatalog::isKudakeroAlias)
            put(GameCatalog.ID_LITTLEVAMPIRE, GameCatalog::isLittleVampireAlias)
            put(GameCatalog.ID_INTRUDER, GameCatalog::isIntruderAlias)
            put(GameCatalog.ID_CRESCENT, GameCatalog::isCrescentAlias)
            put(GameCatalog.ID_TENGU, GameCatalog::isTenguAlias)
            put(GameCatalog.ID_DPS, GameCatalog::isDpsAlias)
            put(GameCatalog.ID_YAKATA1, GameCatalog::isYakata1Alias)
            put(GameCatalog.ID_SDPSTONO, GameCatalog::isSdpsTonoAlias)
            put(GameCatalog.ID_SDPSKAIZOKU, GameCatalog::isSdpsKaizokuAlias)
            put(GameCatalog.ID_PROGOMAKE, GameCatalog::isProgOmakeAlias)
            put(GameCatalog.ID_AYUMIHINT, GameCatalog::isAyumiHintAlias)
            put(GameCatalog.ID_AYUMILIVE, GameCatalog::isAyumiLiveAlias)
            put(GameCatalog.ID_NISENAGURI, GameCatalog::isNiseNaguriAlias)
            put(GameCatalog.ID_CAROL, GameCatalog::isCarolAlias)
            put(GameCatalog.ID_OTHELLOT, GameCatalog::isOthellotAlias)
            put(GameCatalog.ID_MASQUERADE, GameCatalog::isMasqueradeAlias)
            put(GameCatalog.ID_DEKIRUKANA, GameCatalog::isDekirukanaAlias)
            put(GameCatalog.ID_TATAKIKOROSHI, GameCatalog::isTatakikoroshiAlias)
            put(GameCatalog.ID_BALLOONPOP, GameCatalog::isBalloonPopAlias)
            put(GameCatalog.ID_HIYOKO2, GameCatalog::isHiyoko2Alias)
            put(GameCatalog.ID_SELFGAME, GameCatalog::isSelfGameAlias)
            put(GameCatalog.ID_MOMOIROGUARDIAN, GameCatalog::isMomoiroGuardianAlias)
            put(GameCatalog.ID_RANCE1CLASSIC, GameCatalog::isRance1ClassicAlias)
            put(GameCatalog.ID_RANCE2CLASSIC, GameCatalog::isRance2ClassicAlias)
            put(GameCatalog.ID_RANCE3CLASSIC, GameCatalog::isRance3ClassicAlias)
            put(GameCatalog.ID_DPSSGFAHREN, GameCatalog::isDpsSgFahrenAlias)
            put(GameCatalog.ID_DPSSGKATEI, GameCatalog::isDpsSgKateiAlias)
            put(GameCatalog.ID_DPSSGNOBUNAGA, GameCatalog::isDpsSgNobunagaAlias)
            put(GameCatalog.ID_DPSSG2ANTIQUE, GameCatalog::isDpsSg2AntiqueAlias)
            put(GameCatalog.ID_DPSSG2IKENAI, GameCatalog::isDpsSg2IkenaiAlias)
            put(GameCatalog.ID_DPSSG2AKAI, GameCatalog::isDpsSg2AkaiAlias)
            put(GameCatalog.ID_DPSSG3RABBIT, GameCatalog::isDpsSg3RabbitAlias)
            put(GameCatalog.ID_DPSSG3SHINKON, GameCatalog::isDpsSg3ShinkonAlias)
            put(GameCatalog.ID_DPSSG3SOTSUGYOU, GameCatalog::isDpsSg3SotsugyouAlias)
            put(GameCatalog.ID_FUKEI, GameCatalog::isFukeiAlias)
            put(GameCatalog.ID_BUNKASAI, GameCatalog::isBunkasaiAlias)
            put(GameCatalog.ID_NINGYO, GameCatalog::isNingyoAlias)
        }

        internal fun buildSearchHaystackLower(entry: GameSelectEntry, translationLabel: String?): String {
            val desc = entry.descriptor
            val sb = StringBuilder(96)
            fun appendField(value: String?) {
                if (value.isNullOrEmpty()) return
                if (sb.isNotEmpty()) sb.append(SEARCH_FIELD_SEP)
                sb.append(value.lowercase(Locale.ROOT))
            }
            appendField(translationLabel)
            appendField(desc.title)
            appendField(desc.defaultDirName)
            appendField(desc.id.removePrefix(GameCatalog.PREFIX_CUSTOM))
            appendField(desc.expectedAinName)
            appendField(EXTRA_SEARCH_KEYWORDS[desc.id])
            for (item in entry.items) {
                appendField(item.name)
                appendField(item.path.name)
            }
            return sb.toString()
        }
    }

    private enum class DiffKind {
        UNCHANGED,
        IN_PLACE_CONTENT_ONLY,
        STRUCTURAL
    }

    private data class BoundRow(
        val stableId: Long,
        val entry: GameSelectEntry,
        val engine: GameEngine,
        val badgeLabel: String,
        val badgeTone: UiKit.Tone,
        val translationLabel: String?,
        val translationTone: UiKit.Tone?,
        val iconKey: String,
        val searchHaystackLower: String,
        val aliasMatcher: ((String) -> Boolean)?
    )

    private sealed class AdapterItem {
        data class SectionHeader(
            val titleRes: Int,
            val count: Int,
            val isFavorites: Boolean
        ) : AdapterItem()

        data class GameRow(val row: BoundRow, val isFavorite: Boolean) : AdapterItem()
    }

    private class HeaderViewHolder(
        val container: View,
        val icon: ImageView,
        val title: TextView,
        val count: TextView
    ) {
        var boundTitleRes: Int = 0
        var boundCount: Int = -1
        var boundIsFavorites: Boolean? = null
        var boundPrimaryColor: Int = 0
    }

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
        var boundTitle: String? = null
        var boundBadgeLabel: String? = null
        var boundChipTone: UiKit.Tone? = null
        var boundTranslationVisible: Boolean? = null
        var boundTranslationLabel: String? = null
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
    private val night = UiKit.isNight(context)
    private val headerSidePad = UiKit.dpInt(context, 4)
    private val headerFavTopPad = UiKit.dpInt(context, 4)
    private val headerOtherTopPad = UiKit.dpInt(context, 12)
    private val stableRowIds = HashMap<String, Long>(256)
    private var nextStableRowId: Long = 1L
    private var attachedListViewRef: WeakReference<ListView>? = null
    private var runningRoot: String? = initialRunningRoot
    private var allRows: List<BoundRow> = buildRows(GameCatalog.buildSelectEntries(activity, gameList))
    private var filterQuery: String = ""
    private var categoryFilter: LauncherHomeFilter = LauncherHomeFilter.ALL
    private var cachedFavoriteIds: Set<String> = AppSettings.getFavoriteGameIds(context)
    private var displayItems: List<AdapterItem> = buildDisplayItems(allRows, cachedFavoriteIds)
    private var deferAsyncIconDecode = false
    private var touchScrolling = false
    private var prefetchJob: Job? = null
    private var prefetchStart = 0
    private var prefetchStep = 0
    private var lastFirst = -1
    private var lastTop = 0
    private var fillDueAt = 0L
    private val fillPausedIcons = object : Runnable {
        override fun run() {
            val list = attachedListViewRef?.get() ?: return
            val remaining = fillDueAt - SystemClock.uptimeMillis()
            if (remaining > 0) {
                list.postDelayed(this, remaining)
            } else {
                fillDueAt = 0L
                bindVisibleDeferredIcons(list)
            }
        }
    }
    internal var notifyDataSetChangedCountForTest: Int = 0
    internal var inPlaceRowRebindCountForTest: Int = 0

    fun attachListView(listView: ListView?) {
        cancelPausedIcons()
        cancelPrefetch()
        attachedListViewRef = if (listView != null) WeakReference(listView) else null
    }

    fun cancelPausedIcons() {
        if (fillDueAt == 0L) return
        fillDueAt = 0L
        attachedListViewRef?.get()?.removeCallbacks(fillPausedIcons)
    }

    // One timer per held drag. Moving a few pixels within the same row must push
    // the deadline back too, without removing and posting a callback every frame.
    private fun schedulePausedIcons() {
        val list = attachedListViewRef?.get() ?: return
        if (fillDueAt == 0L) list.postDelayed(fillPausedIcons, TOUCH_ICON_DELAY_MS)
        fillDueAt = SystemClock.uptimeMillis() + TOUCH_ICON_DELAY_MS
    }

    fun cancelPrefetch() {
        prefetchJob?.cancel()
        prefetchJob = null
        prefetchStep = 0
    }

    fun onScroll(list: ListView, scope: CoroutineScope) {
        val top = list.getChildAt(0)?.top ?: return
        val first = list.firstVisiblePosition
        val moved = first != lastFirst || top != lastTop
        if (!moved && prefetchStep != 0) return
        val backwards = first < lastFirst || (first == lastFirst && top > lastTop)
        lastFirst = first
        lastTop = top
        if (moved && fillDueAt != 0L) schedulePausedIcons()

        // Keep a small lead in the direction of travel. Refill halfway through
        // the window or on reversal, not for each pixel or every new row.
        val step = if (backwards) -1 else 1
        val start = (if (backwards) first - 1 else first + list.childCount) - list.headerViewsCount
        if (step == prefetchStep && (start - prefetchStart) * step in 0 until PREFETCH_ROWS / 2) return
        cancelPrefetch()
        prefetchStart = start
        prefetchStep = step
        if (start !in displayItems.indices) return
        val icons = ArrayList<GameDescriptor>(PREFETCH_ROWS)
        for (offset in 0 until PREFETCH_ROWS) {
            getGameEntry(start + offset * step)?.let { icons.add(it.descriptor) }
        }
        prefetchJob = UiKit.prefetchBuiltInIcons(scope, context, icons)
    }

    fun onScrollStateChanged(state: Int) {
        cancelPausedIcons()
        touchScrolling = state == AbsListView.OnScrollListener.SCROLL_STATE_TOUCH_SCROLL
        val wasDeferred = deferAsyncIconDecode
        deferAsyncIconDecode = state != AbsListView.OnScrollListener.SCROLL_STATE_IDLE
        // Catching a fling starts another drag. Don't decode a screenful of passing rows.
        if (touchScrolling && wasDeferred) schedulePausedIcons()
        if (!deferAsyncIconDecode && wasDeferred) {
            attachedListViewRef?.get()?.let { bindVisibleDeferredIcons(it) }
        }
    }

    private fun stableIdFor(gameId: String): Long =
        stableRowIds.getOrPut(gameId) { nextStableRowId++ }

    fun updateGameList(newGameList: GameList, runningGameRoot: String? = GameCatalog.getRunningGameRoot(context)) {
        gameList = newGameList
        reload(runningGameRoot)
    }

    fun reload(runningGameRoot: String? = GameCatalog.getRunningGameRoot(context)) {
        runningRoot = runningGameRoot
        allRows = buildRows(GameCatalog.buildSelectEntries(context, gameList))
        applyFilter(refreshFavorites = true)
    }

    fun refreshTransientStates(runningGameRoot: String? = GameCatalog.getRunningGameRoot(context)) {
        runningRoot = runningGameRoot
        allRows = buildRows(allRows.map { it.entry })
        applyFilter(refreshFavorites = true)
    }

    fun refreshFavorites() {
        applyFilter(refreshFavorites = true)
    }

    private fun buildRows(entries: List<GameSelectEntry>): List<BoundRow> {
        AppSettings.migrateReclassifiedFavorites(context, entries)
        val runRoot = runningRoot
        val onlineInstallEnabled = AppSettings.isOnlineInstallEnabled(context)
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
            val translationLabel: String?
            val translationTone: UiKit.Tone?
            if (onlineInstallEnabled) {
                val modInfo = if (primary != null) gameList.getInstalledModInfo(primary) else null
                val hasChinese = GameCatalog.hasChineseTranslation(desc, primary, modInfo)
                translationLabel = context.getString(
                    if (hasChinese) R.string.game_translation_cn else R.string.game_translation_raw
                )
                translationTone = if (hasChinese) UiKit.Tone.PRIMARY else UiKit.Tone.WARNING
            } else {
                translationLabel = null
                translationTone = null
            }
            val iconKey = if (GameCatalog.isBuiltInGameId(desc.id)) {
                "res:${desc.id}:${desc.iconRes}:${desc.iconFrameColor}"
            } else {
                "file:${desc.id}:${desc.iconFrameColor}:${primary?.icon?.absolutePath.orEmpty()}:${primary?.iconFingerprint().orEmpty()}"
            }
            val engine = GameCatalog.resolveEngine(desc, primary)
            BoundRow(
                stableId = stableIdFor(desc.id),
                entry = entry,
                engine = engine,
                badgeLabel = badgeLabel,
                badgeTone = badgeTone,
                translationLabel = translationLabel,
                translationTone = translationTone,
                iconKey = iconKey,
                searchHaystackLower = buildSearchHaystackLower(entry, translationLabel),
                aliasMatcher = ALIAS_MATCHERS[desc.id]
            )
        }
    }

    fun setFilter(query: String) {
        val trimmed = query.trim()
        if (trimmed == filterQuery) return
        filterQuery = trimmed
        applyFilter(refreshFavorites = false)
    }

    fun setCategoryFilter(filter: LauncherHomeFilter) {
        if (filter == categoryFilter) return
        categoryFilter = filter
        applyFilter(refreshFavorites = true)
    }

    fun getCategoryFilter(): LauncherHomeFilter = categoryFilter

    fun hasQuery(): Boolean = filterQuery.isNotEmpty()

    private fun matchesRow(row: BoundRow, rawQuery: String, normalizedQuery: String): Boolean {
        if (row.searchHaystackLower.contains(normalizedQuery)) {
            return true
        }
        return row.aliasMatcher?.invoke(rawQuery) == true
    }

    private fun sameHeaderVisual(a: AdapterItem.SectionHeader, b: AdapterItem.SectionHeader): Boolean =
        a.titleRes == b.titleRes && a.count == b.count && a.isFavorites == b.isFavorites

    private fun sameRowVisual(a: AdapterItem.GameRow, b: AdapterItem.GameRow): Boolean =
        a.isFavorite == b.isFavorite &&
            a.row.stableId == b.row.stableId &&
            a.row.engine == b.row.engine &&
            a.row.entry.descriptor.title == b.row.entry.descriptor.title &&
            a.row.entry.descriptor.accentColor == b.row.entry.descriptor.accentColor &&
            a.row.badgeLabel == b.row.badgeLabel &&
            a.row.badgeTone == b.row.badgeTone &&
            a.row.translationLabel == b.row.translationLabel &&
            a.row.translationTone == b.row.translationTone &&
            a.row.iconKey == b.row.iconKey &&
            a.row.entry.primaryItem?.path == b.row.entry.primaryItem?.path &&
            a.row.entry.items.size == b.row.entry.items.size

    private fun diffDisplayItems(oldItems: List<AdapterItem>, newItems: List<AdapterItem>): DiffKind {
        if (oldItems.size != newItems.size) return DiffKind.STRUCTURAL
        var contentChanged = false
        for (i in oldItems.indices) {
            val oldItem = oldItems[i]
            val newItem = newItems[i]
            when {
                oldItem is AdapterItem.SectionHeader && newItem is AdapterItem.SectionHeader -> {
                    if (oldItem.isFavorites != newItem.isFavorites) return DiffKind.STRUCTURAL
                    if (!sameHeaderVisual(oldItem, newItem)) contentChanged = true
                }
                oldItem is AdapterItem.GameRow && newItem is AdapterItem.GameRow -> {
                    if (oldItem.row.stableId != newItem.row.stableId) return DiffKind.STRUCTURAL
                    if (!sameRowVisual(oldItem, newItem)) contentChanged = true
                }
                else -> return DiffKind.STRUCTURAL
            }
        }
        return if (contentChanged) DiffKind.IN_PLACE_CONTENT_ONLY else DiffKind.UNCHANGED
    }

    override fun notifyDataSetChanged() {
        notifyDataSetChangedCountForTest++
        super.notifyDataSetChanged()
    }

    private fun applyFilter(refreshFavorites: Boolean = true) {
        if (refreshFavorites) {
            cachedFavoriteIds = AppSettings.getFavoriteGameIds(context)
        }
        val favoriteIds = cachedFavoriteIds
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
            val normalizedQuery = filterQuery.lowercase(Locale.ROOT)
            byCategory.filter { matchesRow(it, filterQuery, normalizedQuery) }
        }
        val previousItems = displayItems
        val nextItems = buildDisplayItems(filtered, favoriteIds)
        val diff = diffDisplayItems(previousItems, nextItems)
        displayItems = nextItems
        when (diff) {
            DiffKind.UNCHANGED -> return
            DiffKind.IN_PLACE_CONTENT_ONLY -> {
                val lv = attachedListViewRef?.get()
                if (lv != null && lv.childCount > 0) {
                    rebindChangedVisibleViews(lv, previousItems, nextItems)
                    return
                }
                notifyDataSetChanged()
            }
            DiffKind.STRUCTURAL -> {
                cancelPrefetch()
                notifyDataSetChanged()
            }
        }
    }

    private fun rebindChangedVisibleViews(
        listView: ListView,
        previousItems: List<AdapterItem>,
        nextItems: List<AdapterItem>
    ) {
        val firstVisible = listView.firstVisiblePosition
        val headerCount = listView.headerViewsCount
        for (i in 0 until listView.childCount) {
            val child = listView.getChildAt(i) ?: continue
            val adapterPos = firstVisible + i - headerCount
            if (adapterPos !in nextItems.indices || adapterPos !in previousItems.indices) continue
            val prev = previousItems[adapterPos]
            val next = nextItems[adapterPos]
            when {
                next is AdapterItem.SectionHeader && prev is AdapterItem.SectionHeader -> {
                    if (!sameHeaderVisual(prev, next)) {
                        val holder = child.tag as? HeaderViewHolder ?: continue
                        bindHeaderViewHolder(holder, next)
                        inPlaceRowRebindCountForTest++
                    }
                }
                next is AdapterItem.GameRow && prev is AdapterItem.GameRow -> {
                    if (!sameRowVisual(prev, next)) {
                        val holder = child.tag as? RowViewHolder ?: continue
                        bindGameRowViewHolder(holder, next.row, next.isFavorite)
                        inPlaceRowRebindCountForTest++
                    }
                }
            }
        }
    }

    private fun bindVisibleDeferredIcons(listView: ListView) {
        val firstVisible = listView.firstVisiblePosition
        val headerCount = listView.headerViewsCount
        for (i in 0 until listView.childCount) {
            val child = listView.getChildAt(i) ?: continue
            val holder = child.tag as? RowViewHolder ?: continue
            val adapterPos = firstVisible + i - headerCount
            val item = displayItems.getOrNull(adapterPos) as? AdapterItem.GameRow ?: continue
            val row = item.row
            if (holder.boundIconKey == row.iconKey || holder.boundGameId != row.entry.descriptor.id) continue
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
            return filtered.map { AdapterItem.GameRow(it, it.entry.descriptor.id in favoriteIds) }
        }
        val (favRows, otherRows) = filtered.partition { it.entry.descriptor.id in favoriteIds }
        if (favRows.isEmpty()) {
            return filtered.map { AdapterItem.GameRow(it, false) }
        }
        val built = ArrayList<AdapterItem>(filtered.size + 2)
        built.add(AdapterItem.SectionHeader(R.string.launcher_section_favorites, favRows.size, isFavorites = true))
        for (row in favRows) {
            built.add(AdapterItem.GameRow(row, isFavorite = true))
        }
        if (otherRows.isNotEmpty()) {
            built.add(AdapterItem.SectionHeader(R.string.launcher_section_all_games, otherRows.size, isFavorites = false))
            for (row in otherRows) {
                built.add(AdapterItem.GameRow(row, isFavorite = false))
            }
        }
        return built
    }

    override fun getViewTypeCount(): Int = 2

    override fun getItemViewType(position: Int): Int = when (displayItems[position]) {
        is AdapterItem.GameRow -> VIEW_TYPE_GAME
        is AdapterItem.SectionHeader -> VIEW_TYPE_HEADER
    }

    override fun areAllItemsEnabled(): Boolean = false

    override fun isEnabled(position: Int): Boolean =
        displayItems.getOrNull(position) is AdapterItem.GameRow

    override fun hasStableIds(): Boolean = true

    override fun getCount(): Int = displayItems.size

    override fun getItem(position: Int): Any = when (val item = displayItems[position]) {
        is AdapterItem.GameRow -> item.row.entry
        is AdapterItem.SectionHeader -> context.getString(item.titleRes)
    }

    fun getGameEntry(position: Int): GameSelectEntry? =
        (displayItems.getOrNull(position) as? AdapterItem.GameRow)?.row?.entry

    override fun getItemId(position: Int): Long {
        // ListView.setSelection(0) can query a stable ID even while the filtered list is empty
        // (for example the Favorites tab with no favorites). Return the adapter's invalid ID
        // rather than indexing into an empty list.
        val item = displayItems.getOrNull(position) ?: return android.widget.AdapterView.INVALID_ROW_ID
        return when (item) {
            is AdapterItem.GameRow -> item.row.stableId
            is AdapterItem.SectionHeader -> if (item.isFavorites) HEADER_ID_FAVORITES else HEADER_ID_ALL_GAMES
        }
    }

    private fun bindHeaderViewHolder(holder: HeaderViewHolder, item: AdapterItem.SectionHeader) {
        if (holder.boundIsFavorites != item.isFavorites) {
            holder.icon.visibility = if (item.isFavorites) View.VISIBLE else View.GONE
            val topPad = if (item.isFavorites) headerFavTopPad else headerOtherTopPad
            holder.container.setPaddingRelative(headerSidePad, topPad, headerSidePad, 0)
            holder.boundIsFavorites = item.isFavorites
        }
        if (holder.boundTitleRes != item.titleRes) {
            holder.title.setText(item.titleRes)
            holder.boundTitleRes = item.titleRes
        }
        if (holder.boundPrimaryColor != colors.primary) {
            holder.title.setTextColor(colors.primary)
            holder.boundPrimaryColor = colors.primary
        }
        if (holder.boundCount != item.count) {
            holder.count.text = item.count.toString()
            holder.boundCount = item.count
        }
    }

    private fun bindGameRowViewHolder(holder: RowViewHolder, row: BoundRow, isFavorite: Boolean) {
        val entry = row.entry
        val desc = entry.descriptor
        val primary = entry.primaryItem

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
            if (!bound && touchScrolling) schedulePausedIcons()
        }

        if (holder.boundTitle != desc.title) {
            holder.title.text = desc.title
            holder.boundTitle = desc.title
        }
        if (holder.boundBadgeLabel != row.badgeLabel) {
            holder.badge.text = row.badgeLabel
            holder.boundBadgeLabel = row.badgeLabel
        }
        if (holder.boundChipTone != row.badgeTone) {
            UiKit.styleChip(holder.badge, row.badgeTone, dot = true, colors = colors)
            holder.boundChipTone = row.badgeTone
        }
        val showTranslation = row.translationLabel != null && row.translationTone != null
        if (holder.boundTranslationVisible != showTranslation) {
            holder.translationBadge.visibility = if (showTranslation) View.VISIBLE else View.GONE
            holder.boundTranslationVisible = showTranslation
        }
        if (showTranslation) {
            if (holder.boundTranslationLabel != row.translationLabel) {
                holder.translationBadge.text = row.translationLabel
                holder.boundTranslationLabel = row.translationLabel
            }
            if (holder.boundTranslationTone != row.translationTone) {
                UiKit.styleChip(holder.translationBadge, row.translationTone!!, dot = false, colors = colors)
                holder.boundTranslationTone = row.translationTone
            }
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
        if (holder.boundIsFavorite != isFavorite) {
            holder.favoriteStar.visibility = if (isFavorite) View.VISIBLE else View.GONE
            holder.favoriteStar.contentDescription = if (isFavorite) favoriteStarDesc else null
            holder.boundIsFavorite = isFavorite
        }
    }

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
                bindHeaderViewHolder(holder, item)
                return view
            }
            is AdapterItem.GameRow -> {
                val row = item.row
                val desc = row.entry.descriptor
                val view: View
                val holder: RowViewHolder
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
                bindGameRowViewHolder(holder, row, item.isFavorite)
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

        internal fun startVerifiedStorageMigration(
            activity: Activity, retry: Boolean = false, manualToPublic: Boolean? = null, onComplete: () -> Unit
        ): Boolean {
            if (SharedStorageMigration.attach(activity, onComplete)) return true
            if (savedGameList?.canRelocateStorage() == false || SaveManagerActivity.hasActiveSaveOperation() ||
                UncensoredPatchManager.isAnyDownloading() ||
                GameCatalog.isGameProcessRunning(activity)
            ) return false
            SharedStorageMigration.start(activity, retry, manualToPublic = manualToPublic, onFinished = {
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

        internal fun canRelocateStorage(): Boolean = savedGameList?.canRelocateStorage() != false

        @JvmOverloads
        fun obtainGameList(activity: Activity, refresh: Boolean = false, allowAsyncInit: Boolean = false): GameList {
            val existing = savedGameList
            val storageChanged = existing != null && existing.publicStorageRoot != AppStorage.publicRoot(activity)
            val gameRunning = GameCatalog.isGameProcessRunning(activity)
            if (existing == null ||
                existing.isClosed ||
                existing.appFilesDir != activity.applicationContext.filesDir ||
                (refresh && existing.installState is InstallState.Idle && !existing.isRestoringMod &&
                    (!storageChanged || !gameRunning)) ||
                (storageChanged && existing.canRelocateStorage() && !gameRunning)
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
    private var lastRenderedOnlineInstallEnabled: Boolean? = null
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
    private var gameProcessExitReceiverRegistered = false
    private val gameProcessExitReceiver = object : BroadcastReceiver() {
        override fun onReceive(context: Context?, intent: Intent?) {
            if (intent?.action == GameCatalog.ACTION_GAME_PROCESS_EXITED &&
                !isFinishing && !isDestroyed && ::adapter.isInitialized && ::gameList.isInitialized
            ) {
                val runningRoot = GameCatalog.getRunningGameRoot(this@LauncherActivity)
                if (runningRoot != lastRenderedRunningRoot) {
                    adapter.refreshTransientStates(runningRoot)
                    recordRenderedSnapshot(runningRoot)
                }
            }
        }
    }

    private fun registerGameProcessExitReceiver() {
        if (gameProcessExitReceiverRegistered) return
        try {
            val filter = IntentFilter(GameCatalog.ACTION_GAME_PROCESS_EXITED)
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                registerReceiver(gameProcessExitReceiver, filter, Context.RECEIVER_NOT_EXPORTED)
            } else {
                registerReceiver(gameProcessExitReceiver, filter)
            }
            gameProcessExitReceiverRegistered = true
        } catch (_: Throwable) {
        }
    }

    private fun unregisterGameProcessExitReceiver() {
        if (!gameProcessExitReceiverRegistered) return
        gameProcessExitReceiverRegistered = false
        try {
            unregisterReceiver(gameProcessExitReceiver)
        } catch (_: Throwable) {
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        UiKit.ensureTrimMemoryRegistered(this)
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
            scrollListToTopIfNotEmpty()
            updateSearchEmptyState()
        }
        if (scrollChip) {
            scrollSelectedFilterChipIntoView()
        }
    }

    /** ListView.setSelection(0) is not safe when the current filtered adapter has no rows. */
    private fun scrollListToTopIfNotEmpty() {
        if (::listView.isInitialized && ::adapter.isInitialized && adapter.count > 0) {
            listView.setSelection(0)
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
        HighRefreshRate.preferSmoothScrolling(listView)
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
        adapter.attachListView(listView)
        listView.setOnScrollListener(object : AbsListView.OnScrollListener {
            override fun onScrollStateChanged(view: AbsListView?, scrollState: Int) {
                if (resumed) adapter.onScrollStateChanged(scrollState)
            }

            override fun onScroll(
                view: AbsListView?,
                firstVisibleItem: Int,
                visibleItemCount: Int,
                totalItemCount: Int
            ) {
                if (resumed) adapter.onScroll(listView, launcherScope)
            }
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
        lastRenderedOnlineInstallEnabled = AppSettings.isOnlineInstallEnabled(this)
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

    override fun onStart() {
        super.onStart()
        registerGameProcessExitReceiver()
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
            val curOnlineEnabled = AppSettings.isOnlineInstallEnabled(this)
            val curInstalling = gameList.activeTargetGameId
            val curFavIds = AppSettings.getFavoriteGameIds(this)
            val curDefaultHome = AppSettings.getDefaultHomeFilter(this)
            when {
                curVersion != lastRenderedDataVersion ||
                    curSort != lastRenderedSortMode ||
                    curLocale != lastRenderedLocaleTag ||
                    curOnlineEnabled != lastRenderedOnlineInstallEnabled -> {
                    val sortChanged = curSort != lastRenderedSortMode
                    reloadEntries(runningRoot)
                    if (sortChanged) {
                        scrollListToTopIfNotEmpty()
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
        adapter.onScrollStateChanged(AbsListView.OnScrollListener.SCROLL_STATE_IDLE)
        val postAction = pendingPostResumeAction
        pendingPostResumeAction = null
        postAction?.invoke()
        ErrorReportKit.checkAndShowPendingCrash(this)
        renderUpdateBanner()
    }

    override fun onPause() {
        resumed = false
        if (::adapter.isInitialized) {
            adapter.cancelPausedIcons()
            adapter.cancelPrefetch()
        }
        storageCheckJob?.cancel()
        if (::gameList.isInitialized && gameList.observer === this) {
            gameList.observer = null
        }
        dismissProgressDialog()
        super.onPause()
    }

    override fun onStop() {
        unregisterGameProcessExitReceiver()
        super.onStop()
    }

    override fun onTrimMemory(level: Int) {
        super.onTrimMemory(level)
        if (::adapter.isInitialized) adapter.cancelPrefetch()
        UiKit.trimMemory(level)
        GameList.trimMemory(level)
    }

    override fun onLowMemory() {
        super.onLowMemory()
        if (::adapter.isInitialized) adapter.cancelPrefetch()
        UiKit.clearIconCaches()
        GameList.clearIconCaches()
    }

    override fun onDestroy() {
        cancelPendingSearchDebounce()
        storageCheckJob?.cancel()
        launcherScope.cancel()
        SharedStorageMigration.detach(this)
        syncSearchBackCallback(false)
        if (::adapter.isInitialized) {
            adapter.attachListView(null)
        }
        if (::gameList.isInitialized && gameList.observer === this) {
            gameList.observer = null
        }
        dismissProgressDialog()
        unregisterGameProcessExitReceiver()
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
            scrollListToTopIfNotEmpty()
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
