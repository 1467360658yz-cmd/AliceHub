import { common } from '@kit.AbilityKit';
import { image } from '@kit.ImageKit';
import { i18n } from '@kit.LocalizationKit';
import { hilog } from '@kit.PerformanceAnalysisKit';
import {
  AppLanguage,
  CatalogFilter,
  CatalogGame,
  CatalogSort,
  GameEngine,
  GameListItem,
  InstalledGameInfo,
  PerGameSettings
} from '../model/Types';
import { decodeUtf8 } from './FileUtil';
import { SettingsService } from './SettingsService';

const LOG_DOMAIN: number = 0xA11C;
const LOG_TAG: string = 'CatalogService';

interface RawCatalogGame {
  id?: string;
  defaultDirName?: string;
  expectedAinName?: string;
  engine?: string;
  iconFile?: string;
  titles?: Record<string, string>;
  accentColor?: string;
  borderColor?: string;
  frameColor?: string;
  supportsOnlineBaseInstall?: boolean;
  onlineBaseCdnUrl?: string;
  supportsOnlineMod?: boolean;
  supportsLocalMod?: boolean;
  isRance10?: boolean;
  isCnPatch?: boolean;
  overlayCdnBaseUrl?: string;
  overlayCatalogRelPath?: string;
  supportsUncensoredPatch?: boolean;
  hasChinese?: boolean;
  releaseDate?: string;
  rating?: number | null;
  aliases?: string[];
}

function normalizeEngine(raw: string | undefined): GameEngine {
  if (raw === 'xsystem35') {
    return 'xsystem35';
  }
  if (raw === 'system3') {
    return 'system3';
  }
  return 'xsystem4';
}

type IconResolveCallback = (pm: image.PixelMap | null) => void;

export class CatalogService {
  private static instance: CatalogService | null = null;
  private games: CatalogGame[] = [];
  private byId: Map<string, CatalogGame> = new Map<string, CatalogGame>();
  private byDirLower: Map<string, CatalogGame> = new Map<string, CatalogGame>();
  private loaded: boolean = false;
  private iconCache: Map<string, image.PixelMap | null> = new Map<string, image.PixelMap | null>();
  private pendingIcons: Map<string, Promise<image.PixelMap | null>> = new Map<string, Promise<image.PixelMap | null>>();
  private pendingRetainWaiters: Map<string, IconResolveCallback[]> = new Map<string, IconResolveCallback[]>();
  private iconRefCounts: Map<image.PixelMap, number> = new Map<image.PixelMap, number>();
  private deferredIconRelease: Set<image.PixelMap> = new Set<image.PixelMap>();
  private iconCacheEpoch: number = 0;

  public static getInstance(): CatalogService {
    if (CatalogService.instance === null) {
      CatalogService.instance = new CatalogService();
    }
    return CatalogService.instance;
  }

  public loadCatalog(ctx?: common.UIAbilityContext): CatalogGame[] {
    if (this.loaded) {
      return this.games;
    }
    const context: common.UIAbilityContext | undefined =
      ctx !== undefined ? ctx : AppStorage.get<common.UIAbilityContext>('alicehub_context');
    if (context === undefined) {
      return [];
    }
    try {
      const bytes: Uint8Array = context.resourceManager.getRawFileContentSync('catalog.json');
      const text: string = decodeUtf8(bytes);
      const rawList: RawCatalogGame[] = JSON.parse(text) as RawCatalogGame[];
      const parsed: CatalogGame[] = [];
      this.byId.clear();
      this.byDirLower.clear();

      for (let i = 0; i < rawList.length; i++) {
        const item: RawCatalogGame = rawList[i];
        const id: string = (item.id !== undefined ? item.id : '').trim().toLowerCase();
        if (id.length === 0) {
          continue;
        }
        const titles: Record<string, string> = item.titles !== undefined ? item.titles : {};
        const aliases: string[] = item.aliases !== undefined ? item.aliases : [];
        const entry: CatalogGame = {
          id: id,
          defaultDirName: item.defaultDirName !== undefined && item.defaultDirName.length > 0 ? item.defaultDirName : id,
          expectedAinName: item.expectedAinName !== undefined ? item.expectedAinName : '',
          engine: normalizeEngine(item.engine),
          iconFile: item.iconFile !== undefined ? item.iconFile : '',
          titles: titles,
          accentColor: item.accentColor !== undefined && item.accentColor.length > 0 ? item.accentColor : '#3F51B5',
          borderColor: item.borderColor !== undefined && item.borderColor.length > 0 ? item.borderColor : '#3F51B5',
          frameColor: item.frameColor !== undefined && item.frameColor.length > 0 ? item.frameColor : '#1E2436',
          supportsOnlineBaseInstall: item.supportsOnlineBaseInstall === true,
          onlineBaseCdnUrl: item.onlineBaseCdnUrl !== undefined ? item.onlineBaseCdnUrl : '',
          supportsOnlineMod: item.supportsOnlineMod === true,
          supportsLocalMod: item.supportsLocalMod !== undefined ? item.supportsLocalMod : true,
          isRance10: item.isRance10 === true,
          isCnPatch: item.isCnPatch === true,
          overlayCdnBaseUrl: item.overlayCdnBaseUrl !== undefined ? item.overlayCdnBaseUrl : '',
          overlayCatalogRelPath: item.overlayCatalogRelPath !== undefined ? item.overlayCatalogRelPath : '',
          supportsUncensoredPatch: item.supportsUncensoredPatch === true,
          hasChinese: item.hasChinese === true,
          releaseDate: item.releaseDate !== undefined ? item.releaseDate : '',
          rating: typeof item.rating === 'number' && !Number.isNaN(item.rating) ? item.rating : null,
          aliases: aliases
        };
        parsed.push(entry);
        this.byId.set(entry.id, entry);
        this.byDirLower.set(entry.defaultDirName.toLowerCase(), entry);
      }

      this.games = parsed;
      this.loaded = true;
      hilog.info(LOG_DOMAIN, LOG_TAG, 'Loaded %{public}d catalog games', parsed.length);
    } catch (err) {
      const msg: string = err instanceof Error ? err.message : String(err);
      hilog.warn(LOG_DOMAIN, LOG_TAG, 'catalog.json unavailable or invalid: %{public}s', msg);
      this.games = [];
    }
    return this.games;
  }

  public getAllGames(): CatalogGame[] {
    if (!this.loaded) {
      this.loadCatalog();
    }
    return this.games;
  }

  public findById(id: string): CatalogGame | null {
    if (!this.loaded) {
      this.loadCatalog();
    }
    const found: CatalogGame | undefined = this.byId.get(id.trim().toLowerCase());
    return found !== undefined ? found : null;
  }

  public findByDirName(dirName: string): CatalogGame | null {
    if (!this.loaded) {
      this.loadCatalog();
    }
    const lower: string = dirName.trim().toLowerCase();
    const exact: CatalogGame | undefined = this.byDirLower.get(lower);
    if (exact !== undefined) {
      return exact;
    }
    const byIdMatch: CatalogGame | undefined = this.byId.get(lower);
    if (byIdMatch !== undefined) {
      return byIdMatch;
    }
    // Match multi-instance prefix like "Rance10 [Mod]" or "Rance10_2"
    for (let i = 0; i < this.games.length; i++) {
      const g: CatalogGame = this.games[i];
      const baseLower: string = g.defaultDirName.toLowerCase();
      if (lower.startsWith(baseLower + ' ') || lower.startsWith(baseLower + '_') || lower.startsWith(baseLower + '-')) {
        return g;
      }
    }
    return null;
  }

  public resolveActiveLanguage(): string {
    const pref: AppLanguage = SettingsService.getInstance().getGlobalSettings().language;
    if (pref === 'zh' || pref === 'en' || pref === 'ja') {
      return pref;
    }
    try {
      const sysLang: string = i18n.System.getSystemLanguage().toLowerCase();
      if (sysLang.startsWith('ja')) {
        return 'ja';
      }
      if (sysLang.startsWith('en')) {
        return 'en';
      }
    } catch (_err) {
      // Default to zh
    }
    return 'zh';
  }

  public getLocalizedTitle(game: CatalogGame): string {
    const lang: string = this.resolveActiveLanguage();
    const preferred: string | undefined = game.titles[lang];
    if (preferred !== undefined && preferred.trim().length > 0) {
      return preferred;
    }
    const zh: string | undefined = game.titles['zh'];
    if (zh !== undefined && zh.trim().length > 0) {
      return zh;
    }
    const en: string | undefined = game.titles['en'];
    if (en !== undefined && en.trim().length > 0) {
      return en;
    }
    const ja: string | undefined = game.titles['ja'];
    if (ja !== undefined && ja.trim().length > 0) {
      return ja;
    }
    return game.defaultDirName;
  }

  public matchesQuery(
    item: GameListItem,
    rawQuery: string,
    includeOnlineBadges: boolean = SettingsService.getInstance().getGlobalSettings().onlineInstallEnabled
  ): boolean {
    const q: string = rawQuery.trim().toLowerCase();
    if (q.length === 0) {
      return true;
    }
    if (item.title.toLowerCase().includes(q) || item.catalogId.toLowerCase().includes(q)) {
      return true;
    }
    if (includeOnlineBadges) {
      if (q === '熟肉' && item.hasChinese) {
        return true;
      }
      if (q === '生肉' && !item.hasChinese) {
        return true;
      }
    }
    if (item.installed !== null && item.installed.dirName.toLowerCase().includes(q)) {
      return true;
    }
    if (item.catalog !== null) {
      if (item.catalog.defaultDirName.toLowerCase().includes(q)) {
        return true;
      }
      const titleKeys: string[] = Object.keys(item.catalog.titles);
      for (let i = 0; i < titleKeys.length; i++) {
        const val: string = item.catalog.titles[titleKeys[i]];
        if (val.toLowerCase().includes(q)) {
          return true;
        }
      }
      for (let i = 0; i < item.catalog.aliases.length; i++) {
        if (item.catalog.aliases[i].toLowerCase().includes(q)) {
          return true;
        }
      }
    }
    return false;
  }

  public buildUnifiedList(
    installedList: InstalledGameInfo[],
    filter: CatalogFilter,
    sort: CatalogSort,
    searchQuery: string
  ): GameListItem[] {
    const settingsSvc: SettingsService = SettingsService.getInstance();
    const catalogGames: CatalogGame[] = this.getAllGames();
    const items: GameListItem[] = [];
    const matchedInstalledDirLower: Set<string> = new Set<string>();

    const installedByCatalogId: Map<string, InstalledGameInfo[]> = new Map<string, InstalledGameInfo[]>();
    for (let i = 0; i < installedList.length; i++) {
      const inst: InstalledGameInfo = installedList[i];
      if (inst.catalogId.length > 0) {
        const existing: InstalledGameInfo[] | undefined = installedByCatalogId.get(inst.catalogId);
        if (existing !== undefined) {
          existing.push(inst);
        } else {
          installedByCatalogId.set(inst.catalogId, [inst]);
        }
      }
    }

    for (let i = 0; i < catalogGames.length; i++) {
      const cat: CatalogGame = catalogGames[i];
      const matches: InstalledGameInfo[] | undefined = installedByCatalogId.get(cat.id);
      if (matches !== undefined && matches.length > 0) {
        for (let j = 0; j < matches.length; j++) {
          const inst: InstalledGameInfo = matches[j];
          matchedInstalledDirLower.add(inst.dirName.toLowerCase());
          const gs: PerGameSettings = settingsSvc.getPerGameSettings(inst.id);
          const baseTitle: string = this.getLocalizedTitle(cat);
          const suffix: string = inst.dirName.toLowerCase() !== cat.defaultDirName.toLowerCase()
            ? ' (' + inst.dirName + ')'
            : '';
          items.push({
            key: inst.id,
            catalogId: cat.id,
            title: baseTitle + suffix,
            engine: inst.engine,
            iconFile: cat.iconFile,
            accentColor: cat.accentColor,
            borderColor: cat.borderColor,
            hasChinese: cat.hasChinese,
            releaseDate: cat.releaseDate,
            rating: cat.rating,
            isInstalled: true,
            isFavorite: gs.favorite,
            lastPlayedMs: gs.lastPlayedMs,
            catalog: cat,
            installed: inst
          });
        }
      } else {
        const gs: PerGameSettings = settingsSvc.getPerGameSettings(cat.id);
        items.push({
          key: cat.id,
          catalogId: cat.id,
          title: this.getLocalizedTitle(cat),
          engine: cat.engine,
          iconFile: cat.iconFile,
          accentColor: cat.accentColor,
          borderColor: cat.borderColor,
          hasChinese: cat.hasChinese,
          releaseDate: cat.releaseDate,
          rating: cat.rating,
          isInstalled: false,
          isFavorite: gs.favorite,
          lastPlayedMs: gs.lastPlayedMs,
          catalog: cat,
          installed: null
        });
      }
    }

    // Include locally imported games that are not in catalog.json
    for (let i = 0; i < installedList.length; i++) {
      const inst: InstalledGameInfo = installedList[i];
      if (matchedInstalledDirLower.has(inst.dirName.toLowerCase())) {
        continue;
      }
      const gs: PerGameSettings = settingsSvc.getPerGameSettings(inst.id);
      items.push({
        key: inst.id,
        catalogId: inst.catalogId,
        title: inst.displayName,
        engine: inst.engine,
        iconFile: '',
        accentColor: '#3F51B5',
        borderColor: '#3F51B5',
        hasChinese: false,
        releaseDate: '',
        rating: null,
        isInstalled: true,
        isFavorite: gs.favorite,
        lastPlayedMs: gs.lastPlayedMs,
        catalog: null,
        installed: inst
      });
    }

    const includeOnlineBadges: boolean = settingsSvc.getGlobalSettings().onlineInstallEnabled;
    const filtered: GameListItem[] = [];
    for (let i = 0; i < items.length; i++) {
      const item: GameListItem = items[i];
      if (!this.matchesQuery(item, searchQuery, includeOnlineBadges)) {
        continue;
      }
      if (filter === 'favorite' && !item.isFavorite) {
        continue;
      }
      if (filter === 'installed' && !item.isInstalled) {
        continue;
      }
      if (filter === 'xsystem4' && item.engine !== 'xsystem4') {
        continue;
      }
      if (filter === 'xsystem35' && item.engine !== 'xsystem35') {
        continue;
      }
      if (filter === 'system3' && item.engine !== 'system3') {
        continue;
      }
      filtered.push(item);
    }

    // Installed games always sort first (matching Android GameSorting.kt),
    // then apply the selected sort mode with stable fallback to catalog order.
    filtered.sort((a: GameListItem, b: GameListItem) => {
      if (a.isInstalled !== b.isInstalled) {
        return a.isInstalled ? -1 : 1;
      }
      if (sort === 'name') {
        return a.title.localeCompare(b.title);
      }
      if (sort === 'rating') {
        if (a.rating === null && b.rating === null) {
          return 0;
        }
        if (a.rating === null) {
          return 1;
        }
        if (b.rating === null) {
          return -1;
        }
        return b.rating - a.rating;
      }
      if (sort === 'releaseDate') {
        const aHas: boolean = a.releaseDate.length > 0;
        const bHas: boolean = b.releaseDate.length > 0;
        if (!aHas && !bHas) {
          return 0;
        }
        if (!aHas) {
          return 1;
        }
        if (!bHas) {
          return -1;
        }
        return b.releaseDate.localeCompare(a.releaseDate);
      }
      if (a.hasChinese !== b.hasChinese) {
        return a.hasChinese ? -1 : 1;
      }
      return 0;
    });
    return filtered;
  }

  public buildSectionedDisplayList(
    sortedGames: GameListItem[],
    filter: CatalogFilter
  ): GameListItem[] {
    if (sortedGames.length === 0 || filter === 'favorite') {
      return sortedGames;
    }
    const favRows: GameListItem[] = [];
    const otherRows: GameListItem[] = [];
    for (let i = 0; i < sortedGames.length; i++) {
      const item: GameListItem = sortedGames[i];
      if (item.isFavorite) {
        favRows.push(item);
      } else {
        otherRows.push(item);
      }
    }
    if (favRows.length === 0) {
      return sortedGames;
    }
    const built: GameListItem[] = [];
    built.push({
      key: '__section_favorites__',
      catalogId: '',
      title: '我的收藏',
      engine: 'xsystem4',
      iconFile: '',
      accentColor: '#3F51B5',
      borderColor: '#3F51B5',
      hasChinese: false,
      releaseDate: '',
      rating: null,
      isInstalled: false,
      isFavorite: false,
      lastPlayedMs: 0,
      catalog: null,
      installed: null,
      sectionHeader: '我的收藏',
      sectionCount: favRows.length,
      sectionIconStar: true
    });
    for (let i = 0; i < favRows.length; i++) {
      built.push(favRows[i]);
    }
    if (otherRows.length > 0) {
      built.push({
        key: '__section_all_games__',
        catalogId: '',
        title: '全部游戏',
        engine: 'xsystem4',
        iconFile: '',
        accentColor: '#3F51B5',
        borderColor: '#3F51B5',
        hasChinese: false,
        releaseDate: '',
        rating: null,
        isInstalled: false,
        isFavorite: false,
        lastPlayedMs: 0,
        catalog: null,
        installed: null,
        sectionHeader: '全部游戏',
        sectionCount: otherRows.length,
        sectionIconStar: false
      });
      for (let i = 0; i < otherRows.length; i++) {
        built.push(otherRows[i]);
      }
    }
    return built;
  }

  public retainIconPixelMap(pm: image.PixelMap): void {
    const cur: number | undefined = this.iconRefCounts.get(pm);
    this.iconRefCounts.set(pm, cur !== undefined ? cur + 1 : 1);
  }

  public releaseIconPixelMap(pm: image.PixelMap): void {
    const cur: number | undefined = this.iconRefCounts.get(pm);
    if (cur === undefined) {
      return;
    }
    if (cur <= 1) {
      this.iconRefCounts.delete(pm);
      if (this.deferredIconRelease.has(pm)) {
        this.deferredIconRelease.delete(pm);
        pm.release().catch((_e: Error) => {
          // Ignore PixelMap release warnings during teardown
        });
      }
    } else {
      this.iconRefCounts.set(pm, cur - 1);
    }
  }

  public releaseIconCache(): void {
    this.iconCacheEpoch++;
    const toRelease: Set<image.PixelMap> = new Set<image.PixelMap>();
    const nextDeferred: Set<image.PixelMap> = new Set<image.PixelMap>();
    const handleCandidate = (pm: image.PixelMap): void => {
      const refs: number | undefined = this.iconRefCounts.get(pm);
      if (refs !== undefined && refs > 0) {
        nextDeferred.add(pm);
      } else {
        toRelease.add(pm);
      }
    };
    this.iconCache.forEach((pm: image.PixelMap | null) => {
      if (pm !== null) {
        handleCandidate(pm);
      }
    });
    this.deferredIconRelease.forEach((pm: image.PixelMap) => {
      handleCandidate(pm);
    });
    this.iconCache.clear();
    this.deferredIconRelease = nextDeferred;
    this.pendingIcons.clear();
    this.pendingRetainWaiters.clear();

    const staleRefKeys: image.PixelMap[] = [];
    this.iconRefCounts.forEach((count: number, pm: image.PixelMap) => {
      if (count <= 0) {
        staleRefKeys.push(pm);
      }
    });
    for (let i = 0; i < staleRefKeys.length; i++) {
      this.iconRefCounts.delete(staleRefKeys[i]);
    }

    AppStorage.setOrCreate<number>('alicehub_icon_epoch', this.iconCacheEpoch);
    let releasedCount: number = 0;
    toRelease.forEach((pm: image.PixelMap) => {
      releasedCount += 1;
      pm.release().catch((_e: Error) => {
        // Ignore PixelMap release warnings during memory pressure
      });
    });
    hilog.info(
      LOG_DOMAIN,
      LOG_TAG,
      'Released %{public}d cached icon PixelMaps (%{public}d deferred while bound)',
      releasedCount,
      nextDeferred.size
    );
  }

  public notifyIconViewsVisible(): void {
    const cur: number | undefined = AppStorage.get<number>('alicehub_icon_visible_rev');
    AppStorage.setOrCreate<number>('alicehub_icon_visible_rev', (cur !== undefined ? cur : 0) + 1);
  }

  public getCachedIcon(iconFile: string): image.PixelMap | null | undefined {
    if (iconFile.length === 0) {
      return null;
    }
    return this.iconCache.get(iconFile);
  }

  private startIconDecodeTask(iconFile: string): Promise<image.PixelMap | null> {
    const inflight: Promise<image.PixelMap | null> | undefined = this.pendingIcons.get(iconFile);
    if (inflight !== undefined) {
      return inflight;
    }
    const startEpoch: number = this.iconCacheEpoch;
    const waiters: IconResolveCallback[] = [];
    this.pendingRetainWaiters.set(iconFile, waiters);
    const taskPromise: Promise<image.PixelMap | null> = this.decodeAndCacheIcon(iconFile, startEpoch, waiters);
    this.pendingIcons.set(iconFile, taskPromise);
    return taskPromise;
  }

  public async loadIconPixelMap(iconFile: string): Promise<image.PixelMap | null> {
    if (iconFile.length === 0) {
      return null;
    }
    if (this.iconCache.has(iconFile)) {
      const existing: image.PixelMap | null | undefined = this.iconCache.get(iconFile);
      return existing !== undefined ? existing : null;
    }
    return await this.startIconDecodeTask(iconFile);
  }

  public loadAndRetainIconPixelMap(iconFile: string): Promise<image.PixelMap | null> {
    if (iconFile.length === 0) {
      return Promise.resolve(null);
    }
    if (this.iconCache.has(iconFile)) {
      const existing: image.PixelMap | null | undefined = this.iconCache.get(iconFile);
      const pm: image.PixelMap | null = existing !== undefined ? existing : null;
      if (pm !== null) {
        this.retainIconPixelMap(pm);
      }
      return Promise.resolve(pm);
    }
    return new Promise<image.PixelMap | null>((resolve: IconResolveCallback) => {
      this.startIconDecodeTask(iconFile);
      const waiters: IconResolveCallback[] | undefined = this.pendingRetainWaiters.get(iconFile);
      if (waiters !== undefined) {
        waiters.push(resolve);
      } else {
        resolve(null);
      }
    });
  }

  private async decodeAndCacheIcon(
    iconFile: string,
    startEpoch: number,
    waiters: IconResolveCallback[]
  ): Promise<image.PixelMap | null> {
    let pm: image.PixelMap | null = null;
    try {
      pm = await this.decodeIconFromRawfile(iconFile);
    } catch (_err) {
      pm = null;
    }
    if (this.pendingRetainWaiters.get(iconFile) === waiters) {
      this.pendingRetainWaiters.delete(iconFile);
      this.pendingIcons.delete(iconFile);
    }
    if (this.iconCacheEpoch !== startEpoch) {
      if (pm !== null) {
        pm.release().catch((_e: Error) => {
          // Ignore
        });
      }
      for (let i = 0; i < waiters.length; i++) {
        waiters[i](null);
      }
      return null;
    }
    // Retain synchronously for every waiting caller BEFORE publishing to cache
    // or resolving promises so releaseIconCache() cannot free pm across a microtask.
    if (pm !== null) {
      for (let i = 0; i < waiters.length; i++) {
        this.retainIconPixelMap(pm);
      }
    }
    this.iconCache.set(iconFile, pm);
    for (let i = 0; i < waiters.length; i++) {
      waiters[i](pm);
    }
    return pm;
  }

  private async decodeIconFromRawfile(iconFile: string): Promise<image.PixelMap | null> {
    const context: common.UIAbilityContext | undefined =
      AppStorage.get<common.UIAbilityContext>('alicehub_context');
    if (context === undefined) {
      return null;
    }
    try {
      const rawBytes: Uint8Array = context.resourceManager.getRawFileContentSync('icons/' + iconFile);
      const buf: ArrayBuffer = rawBytes.buffer.slice(rawBytes.byteOffset, rawBytes.byteOffset + rawBytes.byteLength);
      const src: image.ImageSource = image.createImageSource(buf);
      try {
        const pm: image.PixelMap = await src.createPixelMap();
        return pm;
      } finally {
        src.release().catch((_e: Error) => {
          // Ignore
        });
      }
    } catch (_err) {
      return null;
    }
  }
}
