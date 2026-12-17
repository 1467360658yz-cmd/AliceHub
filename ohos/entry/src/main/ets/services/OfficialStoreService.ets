import { common } from '@kit.AbilityKit';
import { hilog } from '@kit.PerformanceAnalysisKit';
import { OfficialStoreCatalogData, OfficialStoreLink } from '../model/Types';
import { decodeUtf8 } from './FileUtil';
import { CatalogService } from './CatalogService';

const LOG_DOMAIN: number = 0xA11C;
const LOG_TAG: string = 'OfficialStoreService';

interface RawOfficialStoreLink {
  store?: string;
  lang?: string;
  url?: string;
}

interface RawOfficialStoreCatalog {
  version?: number;
  fallback?: RawOfficialStoreLink[];
  aliases?: Record<string, string>;
  games?: Record<string, RawOfficialStoreLink[]>;
}

function createDefaultFallbackLinks(): OfficialStoreLink[] {
  return [
    {
      store: 'dlsite_maker',
      lang: 'ja',
      url: 'https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html'
    },
    {
      store: 'alicesoft',
      lang: 'ja',
      url: 'https://www.alicesoft.com/'
    }
  ];
}

function parseLinkList(rawList: RawOfficialStoreLink[] | undefined): OfficialStoreLink[] {
  if (rawList === undefined) {
    return [];
  }
  const out: OfficialStoreLink[] = [];
  for (let i = 0; i < rawList.length; i++) {
    const item: RawOfficialStoreLink = rawList[i];
    const store: string = item.store !== undefined ? item.store.trim() : '';
    const lang: string = item.lang !== undefined ? item.lang.trim() : 'ja';
    const url: string = item.url !== undefined ? item.url.trim() : '';
    if (store.length > 0 && (url.startsWith('https://') || url.startsWith('http://'))) {
      out.push({ store: store, lang: lang, url: url });
    }
  }
  return out;
}

export class OfficialStoreService {
  private static instance: OfficialStoreService | null = null;
  private data: OfficialStoreCatalogData | null = null;

  public static getInstance(): OfficialStoreService {
    if (OfficialStoreService.instance === null) {
      OfficialStoreService.instance = new OfficialStoreService();
    }
    return OfficialStoreService.instance;
  }

  private ensureLoaded(): OfficialStoreCatalogData {
    if (this.data !== null) {
      return this.data;
    }
    const defaultData: OfficialStoreCatalogData = {
      version: 1,
      fallback: createDefaultFallbackLinks(),
      aliases: { 'escalayerreboot': 'escalayer_reboot' },
      games: {}
    };

    const ctx: common.UIAbilityContext | undefined =
      AppStorage.get<common.UIAbilityContext>('alicehub_context');
    if (ctx === undefined) {
      this.data = defaultData;
      return defaultData;
    }

    try {
      const bytes: Uint8Array = ctx.resourceManager.getRawFileContentSync('official_store_links.json');
      const raw: RawOfficialStoreCatalog = JSON.parse(decodeUtf8(bytes)) as RawOfficialStoreCatalog;
      const fallback: OfficialStoreLink[] = parseLinkList(raw.fallback);
      const gamesMap: Record<string, OfficialStoreLink[]> = {};
      if (raw.games !== undefined) {
        const keys: string[] = Object.keys(raw.games);
        for (let i = 0; i < keys.length; i++) {
          const k: string = keys[i];
          const links: OfficialStoreLink[] = parseLinkList(raw.games[k]);
          if (links.length > 0) {
            gamesMap[k.toLowerCase()] = links;
          }
        }
      }
      const aliasesMap: Record<string, string> = raw.aliases !== undefined ? raw.aliases : { 'escalayerreboot': 'escalayer_reboot' };
      this.data = {
        version: raw.version !== undefined ? raw.version : 1,
        fallback: fallback.length > 0 ? fallback : defaultData.fallback,
        aliases: aliasesMap,
        games: gamesMap
      };
    } catch (err) {
      const msg: string = err instanceof Error ? err.message : String(err);
      hilog.warn(LOG_DOMAIN, LOG_TAG, 'Failed to load official_store_links.json: %{public}s', msg);
      this.data = defaultData;
    }
    return this.data;
  }

  public getLinksForGame(rawGameId: string): OfficialStoreLink[] {
    const catalog: OfficialStoreCatalogData = this.ensureLoaded();
    const key: string = rawGameId.trim().toLowerCase();
    const aliasTarget: string | undefined = catalog.aliases[key];
    const canonical: string = aliasTarget !== undefined && aliasTarget.length > 0 ? aliasTarget.toLowerCase() : key;
    const found: OfficialStoreLink[] | undefined = catalog.games[canonical];
    if (found !== undefined && found.length > 0) {
      return found;
    }
    return catalog.fallback;
  }

  public formatStoreLabel(link: OfficialStoreLink): string {
    const uiLang: string = CatalogService.getInstance().resolveActiveLanguage();
    const isZh: boolean = uiLang === 'zh';
    const isJa: boolean = uiLang === 'ja';
    let langTag: string = '';
    if (link.lang === 'zh-Hans') {
      langTag = isZh ? '官方简体中文' : (isJa ? '公式簡体字中国語' : 'Simplified Chinese');
    } else if (link.lang === 'zh-Hant') {
      langTag = isZh ? '官方繁体中文' : (isJa ? '公式繁体字中国語' : 'Traditional Chinese');
    } else if (link.lang === 'en') {
      langTag = isZh ? '英文版' : (isJa ? '英語版' : 'English');
    } else {
      langTag = isZh ? '日文原版' : (isJa ? '日本語版' : 'Japanese');
    }

    switch (link.store) {
      case 'dlsite':
        return 'DLsite · ' + langTag;
      case 'steam':
        return 'Steam · ' + langTag;
      case 'fanza':
        return isZh ? 'FANZA / DMM · 数字版' : (isJa ? 'FANZA / DMM・DL版' : 'FANZA / DMM · Digital');
      case 'mangagamer':
        return 'MangaGamer · ' + langTag;
      case 'gog':
        return 'GOG · ' + langTag;
      case 'johren':
        return 'Johren · ' + langTag;
      case 'jast':
        return 'JAST USA · ' + langTag;
      case 'kagura':
        return 'Kagura Games · ' + langTag;
      case 'dmm_pkg':
        return isZh ? 'DMM / FANZA · 合集/实体版' : (isJa ? 'DMM / FANZA・パッケージ' : 'DMM / FANZA · Package');
      case 'dlsite_maker':
        return isZh ? 'DLsite · AliceSoft 官方社团页' : (isJa ? 'DLsite・アリスソフト公式ページ' : 'DLsite · AliceSoft Catalog');
      case 'alicesoft':
        return isZh ? 'AliceSoft 官网' : (isJa ? 'アリスソフト公式サイト' : 'AliceSoft Official Site');
      default:
        return link.store + ' · ' + langTag;
    }
  }

  public extractHost(url: string): string {
    const cleaned: string = url.replace(/^https?:\/\//i, '');
    const slashIdx: number = cleaned.indexOf('/');
    const host: string = slashIdx >= 0 ? cleaned.substring(0, slashIdx) : cleaned;
    return host.startsWith('www.') ? host.substring(4) : host;
  }

  public async openExternalUrl(url: string): Promise<void> {
    const ctx: common.UIAbilityContext | undefined =
      AppStorage.get<common.UIAbilityContext>('alicehub_context');
    if (ctx === undefined) {
      throw new Error('无法打开外部链接：上下文未初始化');
    }
    await ctx.openLink(url, { appLinkingOnly: false });
  }
}
