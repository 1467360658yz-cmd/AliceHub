import { common } from '@kit.AbilityKit';
import { image } from '@kit.ImageKit';
import { hilog } from '@kit.PerformanceAnalysisKit';

const LOG_DOMAIN: number = 0xA11C;
const LOG_TAG: string = 'IconCacheService';

// Bound both rawfile reads and native WebP work, including LazyForEach's cached rows.
const MAX_ACTIVE_DECODES: number = 2;
const DEFAULT_MAX_ENTRIES: number = 48;
const DEFAULT_MAX_BYTES: number = 16 * 1024 * 1024;
const MAX_MISSING_KEYS: number = 256;
const MIN_THUMBNAIL_PX: number = 64;
const MAX_THUMBNAIL_PX: number = 256;

interface IconCacheEntry {
  key: string;
  pixelMap: image.PixelMap;
  estimatedBytes: number;
}

function clampThumbnailPx(rawPx: number): number {
  const rounded: number = Math.round(rawPx);
  if (rounded < MIN_THUMBNAIL_PX) {
    return MIN_THUMBNAIL_PX;
  }
  if (rounded > MAX_THUMBNAIL_PX) {
    return MAX_THUMBNAIL_PX;
  }
  return rounded;
}

type ThumbnailResolveCallback = (pm: image.PixelMap | null) => void;

interface ThumbnailWaiter {
  resolve: ThumbnailResolveCallback;
  retain: boolean;
  needed: () => boolean;
}

interface ThumbnailJob {
  iconFile: string;
  targetPx: number;
  key: string;
  waiters: ThumbnailWaiter[];
}

export class IconCacheService {
  private static instance: IconCacheService | null = null;

  private readonly maxEntries: number;
  private readonly maxBytes: number;
  private cache: Map<string, IconCacheEntry> = new Map<string, IconCacheEntry>();
  private pendingRetainWaiters: Map<string, ThumbnailWaiter[]> = new Map<string, ThumbnailWaiter[]>();
  private decodeQueue: ThumbnailJob[] = [];
  private activeDecodes: number = 0;
  private visibleFiles: Set<string> = new Set<string>();
  private missingKeys: Set<string> = new Set<string>();
  private refCounts: Map<image.PixelMap, number> = new Map<image.PixelMap, number>();
  private deferredRelease: Set<image.PixelMap> = new Set<image.PixelMap>();
  private totalEstimatedBytes: number = 0;
  private epoch: number = 0;

  constructor(maxEntries: number = DEFAULT_MAX_ENTRIES, maxBytes: number = DEFAULT_MAX_BYTES) {
    this.maxEntries = Math.max(8, maxEntries);
    this.maxBytes = Math.max(1024 * 1024, maxBytes);
  }

  public static getInstance(): IconCacheService {
    if (IconCacheService.instance === null) {
      IconCacheService.instance = new IconCacheService();
    }
    return IconCacheService.instance;
  }

  public buildCacheKey(iconFile: string, desiredPx: number): string {
    const clean: string = iconFile.trim();
    const px: number = clampThumbnailPx(desiredPx);
    return clean + '@' + px.toString();
  }

  public getCacheSize(): number {
    return this.cache.size;
  }

  public getEstimatedBytes(): number {
    return this.totalEstimatedBytes;
  }

  public getCached(iconFile: string, desiredPx: number = 192): image.PixelMap | null | undefined {
    const clean: string = iconFile.trim();
    if (clean.length === 0) {
      return null;
    }
    const key: string = this.buildCacheKey(clean, desiredPx);
    if (this.missingKeys.has(key)) {
      return null;
    }
    const entry: IconCacheEntry | undefined = this.cache.get(key);
    if (entry === undefined) {
      return undefined;
    }
    // Promote hit to most-recently-used position
    this.cache.delete(key);
    this.cache.set(key, entry);
    return entry.pixelMap;
  }

  public retainPixelMap(pm: image.PixelMap): void {
    const cur: number | undefined = this.refCounts.get(pm);
    this.refCounts.set(pm, cur !== undefined ? cur + 1 : 1);
  }

  public releasePixelMap(pm: image.PixelMap): void {
    const cur: number | undefined = this.refCounts.get(pm);
    if (cur === undefined) {
      return;
    }
    if (cur <= 1) {
      this.refCounts.delete(pm);
      if (this.deferredRelease.has(pm)) {
        this.deferredRelease.delete(pm);
        this.safeReleaseNativePixelMap(pm);
      }
    } else {
      this.refCounts.set(pm, cur - 1);
    }
  }

  public setVisibleIcons(files: string[]): void {
    this.visibleFiles.clear();
    for (let i = 0; i < files.length; i++) {
      this.visibleFiles.add(files[i].trim());
    }
  }

  public loadThumbnail(iconFile: string, desiredPx: number = 192): Promise<image.PixelMap | null> {
    return this.requestThumbnail(iconFile, desiredPx, false, () => true);
  }

  public loadAndRetainThumbnail(
    iconFile: string,
    desiredPx: number = 192,
    needed: () => boolean = () => true
  ): Promise<image.PixelMap | null> {
    return this.requestThumbnail(iconFile, desiredPx, true, needed);
  }

  private requestThumbnail(
    iconFile: string,
    desiredPx: number,
    retain: boolean,
    needed: () => boolean
  ): Promise<image.PixelMap | null> {
    const clean: string = iconFile.trim();
    const targetPx: number = clampThumbnailPx(desiredPx);
    const cached: image.PixelMap | null | undefined = this.getCached(clean, targetPx);
    if (cached !== undefined) {
      if (retain && cached !== null) {
        this.retainPixelMap(cached);
      }
      return Promise.resolve(cached);
    }

    const key: string = this.buildCacheKey(clean, targetPx);
    return new Promise<image.PixelMap | null>((resolve: ThumbnailResolveCallback) => {
      const waiter: ThumbnailWaiter = { resolve: resolve, retain: retain, needed: needed };
      const existing: ThumbnailWaiter[] | undefined = this.pendingRetainWaiters.get(key);
      if (existing !== undefined) {
        existing.push(waiter);
        return;
      }
      const waiters: ThumbnailWaiter[] = [waiter];
      this.pendingRetainWaiters.set(key, waiters);
      this.decodeQueue.push({ iconFile: clean, targetPx: targetPx, key: key, waiters: waiters });
      this.drainQueue();
    });
  }

  private drainQueue(): void {
    while (this.activeDecodes < MAX_ACTIVE_DECODES && this.decodeQueue.length > 0) {
      // Prefer visible rows over the List's lookahead in either scroll direction.
      const visible: number = this.decodeQueue.findIndex((job: ThumbnailJob) => this.visibleFiles.has(job.iconFile));
      const job: ThumbnailJob = this.decodeQueue.splice(Math.max(0, visible), 1)[0];
      if (!job.waiters.some((w: ThumbnailWaiter) => w.needed())) {
        this.pendingRetainWaiters.delete(job.key);
        job.waiters.forEach((w: ThumbnailWaiter) => w.resolve(null));
        continue;
      }
      this.activeDecodes += 1;
      this.decodeAndStoreThumbnail(job, this.epoch).finally(() => {
        this.activeDecodes -= 1;
        this.drainQueue();
      });
    }
  }

  private async decodeAndStoreThumbnail(job: ThumbnailJob, startEpoch: number): Promise<void> {
    const key: string = job.key;
    let pm: image.PixelMap | null = null;
    try {
      pm = await this.decodeThumbnailAsync(job.iconFile, job.targetPx);
    } catch (_err) {
      pm = null;
    }
    // releaseAll settled the old waiters. A new request may already own this key.
    if (this.epoch !== startEpoch) {
      if (pm !== null) {
        this.safeReleaseNativePixelMap(pm);
      }
      return;
    }
    this.pendingRetainWaiters.delete(key);
    const live: ThumbnailWaiter[] = [];
    for (let i = 0; i < job.waiters.length; i++) {
      const waiter: ThumbnailWaiter = job.waiters[i];
      if (pm === null || !waiter.needed()) {
        waiter.resolve(null);
        continue;
      }
      // Pin before eviction or promise resolution can release the PixelMap.
      if (waiter.retain) {
        this.retainPixelMap(pm);
      }
      live.push(waiter);
    }
    if (pm === null) {
      this.recordMissingKey(key);
      return;
    }
    if (live.length === 0) {
      this.safeReleaseNativePixelMap(pm);
      return;
    }
    const estimatedBytes: number = job.targetPx * job.targetPx * 4;
    this.putLruEntry(key, pm, estimatedBytes);
    for (let i = 0; i < live.length; i++) {
      live[i].resolve(pm);
    }
  }

  public releaseAll(): void {
    this.epoch += 1;
    const toRelease: Set<image.PixelMap> = new Set<image.PixelMap>();
    const nextDeferred: Set<image.PixelMap> = new Set<image.PixelMap>();
    const handleCandidate = (pm: image.PixelMap): void => {
      const refs: number | undefined = this.refCounts.get(pm);
      if (refs !== undefined && refs > 0) {
        nextDeferred.add(pm);
      } else {
        toRelease.add(pm);
      }
    };
    this.cache.forEach((entry: IconCacheEntry) => {
      handleCandidate(entry.pixelMap);
    });
    this.deferredRelease.forEach((pm: image.PixelMap) => {
      handleCandidate(pm);
    });
    this.cache.clear();
    this.deferredRelease = nextDeferred;
    this.decodeQueue = [];
    this.visibleFiles.clear();
    this.pendingRetainWaiters.forEach((waiters: ThumbnailWaiter[]) => {
      waiters.forEach((w: ThumbnailWaiter) => w.resolve(null));
    });
    this.pendingRetainWaiters.clear();
    this.missingKeys.clear();
    this.totalEstimatedBytes = 0;

    const staleRefKeys: image.PixelMap[] = [];
    this.refCounts.forEach((count: number, pm: image.PixelMap) => {
      if (count <= 0) {
        staleRefKeys.push(pm);
      }
    });
    for (let i = 0; i < staleRefKeys.length; i++) {
      this.refCounts.delete(staleRefKeys[i]);
    }

    let releasedCount: number = 0;
    toRelease.forEach((pm: image.PixelMap) => {
      releasedCount += 1;
      this.safeReleaseNativePixelMap(pm);
    });
    if (releasedCount > 0 || nextDeferred.size > 0) {
      hilog.info(
        LOG_DOMAIN,
        LOG_TAG,
        'Released %{public}d cached thumbnail PixelMaps (%{public}d deferred while bound)',
        releasedCount,
        nextDeferred.size
      );
    }
  }

  private recordMissingKey(key: string): void {
    if (this.missingKeys.size >= MAX_MISSING_KEYS) {
      this.missingKeys.clear();
    }
    this.missingKeys.add(key);
  }

  private putLruEntry(key: string, pm: image.PixelMap, estimatedBytes: number): void {
    const existing: IconCacheEntry | undefined = this.cache.get(key);
    if (existing !== undefined) {
      this.cache.delete(key);
      this.totalEstimatedBytes = Math.max(0, this.totalEstimatedBytes - existing.estimatedBytes);
      if (existing.pixelMap !== pm) {
        this.retirePixelMap(existing.pixelMap);
      }
    }
    const nextEntry: IconCacheEntry = {
      key: key,
      pixelMap: pm,
      estimatedBytes: estimatedBytes
    };
    this.cache.set(key, nextEntry);
    this.totalEstimatedBytes += estimatedBytes;
    this.evictIfNeeded(key);
  }

  private evictIfNeeded(protectKey: string): void {
    while (this.cache.size > this.maxEntries || this.totalEstimatedBytes > this.maxBytes) {
      let unpinnedOldestKey: string | null = null;
      let anyOldestKey: string | null = null;

      this.cache.forEach((entry: IconCacheEntry, key: string) => {
        if (key === protectKey) {
          return;
        }
        if (anyOldestKey === null) {
          anyOldestKey = key;
        }
        if (unpinnedOldestKey === null) {
          const refs: number | undefined = this.refCounts.get(entry.pixelMap);
          if (refs === undefined || refs <= 0) {
            unpinnedOldestKey = key;
          }
        }
      });

      const victimKey: string | null = unpinnedOldestKey !== null ? unpinnedOldestKey : anyOldestKey;
      if (victimKey === null) {
        break;
      }
      const victim: IconCacheEntry | undefined = this.cache.get(victimKey);
      this.cache.delete(victimKey);
      if (victim !== undefined) {
        this.totalEstimatedBytes = Math.max(0, this.totalEstimatedBytes - victim.estimatedBytes);
        this.retirePixelMap(victim.pixelMap);
      }
    }
  }

  private retirePixelMap(pm: image.PixelMap): void {
    const refs: number | undefined = this.refCounts.get(pm);
    if (refs !== undefined && refs > 0) {
      this.deferredRelease.add(pm);
      return;
    }
    this.safeReleaseNativePixelMap(pm);
  }

  private safeReleaseNativePixelMap(pm: image.PixelMap): void {
    pm.release().catch((_err: Error) => {
      // Ignore native PixelMap release warnings during teardown
    });
  }

  private async decodeThumbnailAsync(iconFile: string, targetPx: number): Promise<image.PixelMap | null> {
    const context: common.UIAbilityContext | undefined =
      AppStorage.get<common.UIAbilityContext>('alicehub_context');
    if (context === undefined) {
      return null;
    }
    let src: image.ImageSource | null = null;
    try {
      const rawBytes: Uint8Array = await context.resourceManager.getRawFileContent('icons/' + iconFile);
      const buffer = rawBytes.buffer;
      if (buffer instanceof ArrayBuffer && rawBytes.byteOffset === 0 && rawBytes.byteLength === buffer.byteLength) {
        src = image.createImageSource(buffer);
      } else {
        const buf: ArrayBuffer = rawBytes.buffer.slice(rawBytes.byteOffset, rawBytes.byteOffset + rawBytes.byteLength);
        src = image.createImageSource(buf);
      }
      const desiredSize: image.Size = {
        width: targetPx,
        height: targetPx
      };
      const decodingOptions: image.DecodingOptions = {
        editable: false,
        desiredPixelFormat: image.PixelMapFormat.RGBA_8888,
        desiredSize: desiredSize
      };
      const pm: image.PixelMap = await src.createPixelMap(decodingOptions);
      return pm;
    } catch (_err) {
      return null;
    } finally {
      if (src !== null) {
        src.release().catch((_e: Error) => {
          // Ignore ImageSource release warnings
        });
      }
    }
  }
}
