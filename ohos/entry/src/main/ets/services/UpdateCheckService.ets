import { common } from '@kit.AbilityKit';
import {
  ALICEHUB_RELEASES_API,
  ALICEHUB_REPO_URL,
  APP_BUILD_COMMIT,
  APP_VERSION_NAME,
  CancelToken,
  UpdateCheckResult,
  UpdateReleaseInfo
} from '../model/Types';
import { decodeUtf8 } from './FileUtil';
import { httpGetText, HttpTextResponse } from './HttpUtil';

export interface BuildInfo {
  versionName: string;
  commit: string;
}

interface RawBuildInfo {
  versionName?: string;
  commit?: string;
}

interface RawGithubRelease {
  tag_name?: string;
  name?: string;
  body?: string;
  html_url?: string;
  published_at?: string;
}

export class UpdateCheckService {
  private static instance: UpdateCheckService | null = null;
  private cachedBuildInfo: BuildInfo | null = null;

  public static getInstance(): UpdateCheckService {
    if (UpdateCheckService.instance === null) {
      UpdateCheckService.instance = new UpdateCheckService();
    }
    return UpdateCheckService.instance;
  }

  public getBuildInfo(ctx?: common.UIAbilityContext): BuildInfo {
    if (this.cachedBuildInfo !== null) {
      return this.cachedBuildInfo;
    }
    const fallback: BuildInfo = {
      versionName: APP_VERSION_NAME,
      commit: APP_BUILD_COMMIT
    };
    const context: common.UIAbilityContext | undefined =
      ctx !== undefined ? ctx : AppStorage.get<common.UIAbilityContext>('alicehub_context');
    if (context === undefined) {
      return fallback;
    }
    try {
      const bytes: Uint8Array = context.resourceManager.getRawFileContentSync('build_info.json');
      const text: string = decodeUtf8(bytes);
      const raw: RawBuildInfo = JSON.parse(text) as RawBuildInfo;
      const commit: string = raw.commit !== undefined ? raw.commit.trim() : '';
      const versionName: string = raw.versionName !== undefined ? raw.versionName.trim() : '';
      const resolved: BuildInfo = {
        versionName: versionName.length > 0 ? versionName : (commit.length > 0 ? commit : APP_VERSION_NAME),
        commit: commit.length > 0 ? commit : APP_BUILD_COMMIT
      };
      this.cachedBuildInfo = resolved;
      return resolved;
    } catch (_err) {
      this.cachedBuildInfo = fallback;
      return fallback;
    }
  }

  public async checkLatestRelease(cancelToken?: CancelToken): Promise<UpdateCheckResult> {
    try {
      const resp: HttpTextResponse = await httpGetText(
        ALICEHUB_RELEASES_API,
        12000,
        2,
        'application/vnd.github+json',
        cancelToken
      );
      if (resp.statusCode !== 200) {
        return {
          status: 'failed',
          release: null,
          errorMessage: '无法连接 GitHub Release API (HTTP ' + resp.statusCode.toString() + ')'
        };
      }
      const raw: RawGithubRelease = JSON.parse(resp.body) as RawGithubRelease;
      const tag: string = raw.tag_name !== undefined ? raw.tag_name.trim() : '';
      if (tag.length === 0) {
        return {
          status: 'failed',
          release: null,
          errorMessage: '未找到有效的发布版本号'
        };
      }

      const title: string = raw.name !== undefined && raw.name.trim().length > 0
        ? raw.name.trim()
        : ('AliceHub ' + tag);
      const notes: string = raw.body !== undefined ? raw.body.trim() : '';
      const htmlUrl: string = raw.html_url !== undefined && raw.html_url.startsWith('https://')
        ? raw.html_url.trim()
        : (ALICEHUB_REPO_URL + '/releases/tag/' + encodeURIComponent(tag));
      const publishedAt: string = raw.published_at !== undefined ? raw.published_at.replace('T', ' ').substring(0, 16) : '';

      const release: UpdateReleaseInfo = {
        tag: tag,
        title: title,
        notes: notes,
        releaseUrl: htmlUrl,
        publishedAt: publishedAt
      };

      const buildInfo: BuildInfo = this.getBuildInfo();
      const tagLower: string = tag.toLowerCase();
      const shortTag: string = tagLower.substring(0, 7);
      const localCommit: string = buildInfo.commit.toLowerCase();
      const localVersion: string = buildInfo.versionName.toLowerCase();
      const isSameVersion: boolean =
        (localCommit.length >= 7 && shortTag.length >= 7 && localCommit.startsWith(shortTag)) ||
        (localCommit.length > 0 && tagLower === localCommit) ||
        (localVersion.length > 0 && tagLower === localVersion);

      return {
        status: isSameVersion ? 'up_to_date' : 'update_available',
        release: release,
        errorMessage: ''
      };
    } catch (err) {
      const msg: string = err instanceof Error ? err.message : String(err);
      return {
        status: 'failed',
        release: null,
        errorMessage: msg
      };
    }
  }
}
