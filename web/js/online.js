/**
 * AliceHub Web Player — Optional Online Resource Engine (Phases 1 & 2)
 *
 * Strictly opt-in (OFF by default) behind the full localized online download terms.
 * Supports:
 *  - Static 173-game catalog loading & local-game -> catalogGameId matching
 *  - Official AliceSoft store links ("支持正版") for every matched game
 *  - Online All-CG Save installation (72 games, SHA-256 verified, auto-backup, Rance 10 mirror)
 *  - Virtual Uncensored CG Overlay (12 titles, zero-extract RemoteRangeFile or OPFS cache)
 *  - Instant Range-Streaming Online Game Play (166+ unpacked games + auxiliary ZIPs)
 *  - Optional Full Offline OPFS Download (resumable, quota pre-check, Wake Lock, persist())
 *  - Online `.zip` CN Patches & Stored-ZIP Mods (zero-extract STORE streaming or O(1)-RAM Deflate->OPFS)
 */

import { detectGameFromFiles, deriveSaveKey, parseIniBytes } from './detect.js';
import {
  DEFAULT_REMOTE_CHUNK_SIZE,
  MOVIE_REMOTE_CHUNK_SIZE,
  createPersistentChunkStore,
  createRemoteRangeFile,
  createRemoteSubRangeFile,
  inspectRemoteZipLayout,
} from './remote_fs.js';
import {
  DEFAULT_PRELOAD_THREADS,
  MAX_PRELOAD_THREADS,
  normalizeStreamPreloadThreads,
  getPreloadWorkerCount,
  createPreloadWorkerPool,
} from './preload_pool.js';
export {
  DEFAULT_PRELOAD_THREADS,
  MAX_PRELOAD_THREADS,
  normalizeStreamPreloadThreads,
  getPreloadWorkerCount,
  createPreloadWorkerPool,
};
import {
  accessSaveBackup,
  deleteOpfsGame,
  exportSaveSlotZip,
  getOpfsGameDir,
  importSaveZipToSlot,
  isOpfsSupported,
  listOpfsGameFiles,
  openIdbfsDb,
  writeFileToOpfs,
  IDBFS_STORE_NAME,
} from './storage.js';
import { openZip, sanitizeZipPath } from './zip.js';

export const DEFAULT_CDN_BASE_URL = 'https://alicehub.000.moe';
export const ONLINE_SETTINGS_KEY = 'alicehub.web.online.v1';
export const ONLINE_TERMS_VERSION = 2;
export const STREAM_PRELOAD_MODES = Object.freeze(['balanced', 'aggressive', 'off']);
export const DEFAULT_STREAM_PRELOAD_MODE = 'balanced';

const MAX_ALLCG_ZIP_BYTES = 64 * 1024 * 1024;
const CORE_PRELOAD_MAX_BYTES = 4 * 1024 * 1024;
const AIN_PRELOAD_MAX_BYTES = 24 * 1024 * 1024;
const FONT_PRELOAD_MAX_BYTES = 32 * 1024 * 1024;
const LOOSE_AUDIO_PRELOAD_FILE_MAX = 1 * 1024 * 1024;
const LOOSE_AUDIO_PRELOAD_TOTAL_MAX = 16 * 1024 * 1024;
const AUX_ZIP_MAX_EXTRACT_BYTES = 80 * 1024 * 1024;
const OPFS_CORE_CACHE_ROOT = 'alicehub-online-core';
const OPFS_OVERLAYS_ROOT = 'alicehub-overlays';
const OPFS_BACKUPS_ROOT = 'alicehub-save-backups';

const LOOSE_AUDIO_RE = /\.(?:ogg|wav|mp3|opus|flac|mid|midi|m4a)$/i;
const AIN_PRELOAD_RE = /\.(?:ain|chs)$/i;
const FONT_PRELOAD_RE = /\.(?:ttf|otf|ttc)$/i;
const CORE_CONFIG_RE = /\.(?:ini|ex|tbl|inc|slk|txt|bgi|wai|fnl|dat|cfg|xml|json)$/i;
const MOVIE_RE = /\.(?:apeg|mpg|mpeg|ogv|webm|mp4)$/i;
const MANUAL_ZIP_RE = /^manual\.zip$/i;
const SYS3_HEADER_DAT_RE = /(?:^|\/)(?:adisk|gdisk|agame)\.dat$/i;

// Ported directly from OverlayCatalog.cs for high-precision local folder identification
const OVERLAY_TITLE_MARKERS = [
  { id: 'rance10', engine: 'xsystem4', markers: ['rance10.ain'] },
  { id: 'evenicle2', engine: 'xsystem4', markers: ['evenicle2.ain'] },
  { id: 'evenicle', engine: 'xsystem4', markers: ['evenicle.ain', 'eveniclecg.afa'] },
  {
    id: 'sengokurance',
    engine: 'xsystem4',
    markers: [
      'rance7.ain', 'sengokurance.ain', 'daisengoku.ain', 'daisengokuga.ald',
      '戦国ランス.ain', '戦国ランスga.ald', '战国兰斯.ain', '战国兰斯ga.ald',
      '愴崙儔儞僗.ain', '愴崙儔儞僗ga.ald',
    ],
  },
  { id: 'dohnadohna', engine: 'xsystem4', markers: ['dohnadohna.ain', 'dohnadohnacg.afa'] },
  {
    id: 'haruka',
    engine: 'xsystem4',
    markers: [
      'haruka.ain', 'beatbladesharuka.ain', 'choukousenninharuka.ain',
      '超昂閃忍ハルカ.ain', '超昂閃忍ハルカga.ald', 'ハルカ.ain',
      '超昂闪忍遥.ain', '超昂闪忍遥ga.ald', '超昂閃忍遥.ain',
      '挻峍慚擡僴儖僇.ain', '挻峍慚擡僴儖僇ga.ald',
    ],
  },
  { id: 'rance01', engine: 'xsystem4', markers: ['rance01.ain'] },
  { id: 'rance02', engine: 'xsystem4', markers: ['rance02.ain', 'ランス０２.ain', 'ランス０２ga.ald', '儔儞僗俷俲.ain', '儔儞僗俷俲ga.ald'] },
  { id: 'rance03', engine: 'xsystem4', markers: ['rance03.ain'] },
  { id: 'rance5d', engine: 'xsystem35', markers: ['r5d_sa.ald'] },
  { id: 'rance06', engine: 'xsystem4', markers: ['rance6.ain', 'rance06.ain', 'rance6.chs', 'rance6ga.ald', 'rance6cg.afa', 'rance6dll.inc'] },
  {
    id: 'rance08',
    engine: 'xsystem4',
    markers: [
      'rance8.ain', 'rance08.ain', 'rancequest.ain',
      'ランス・クエスト.ain', 'ランス・クエストcg.afa',
      '儔儞僗丒僋僄僗僩.ain', '儔儞僗丒僋僄僗僩cg.afa',
    ],
  },
  { id: 'rance09', engine: 'xsystem4', markers: ['rance9.ain', 'rance09.ain'] },
];

const OVERLAY_EXCLUSION_MARKERS = new Set([
  'rance6after.ain', 'rance1.ain', 'evenicle2rance.ain', 'eveniclerance.ain',
  'evenicleapc.ain', 'eveniclegaiden.ain', 'eveniclegaiten.ain',
  'ハルカvs.ain', '疾風!?忍者大作戦.ain',
]);

const RANCE10_MIRROR_FILES = new Set([
  'afbgmmode.asd',
  'afcgmode.asd',
  'collection.asd',
  'globalsave.asd',
  'commonsystemdata.sav',
]);

// Complete 7-article disclaimer verbatim from Android (project/app/src/main/res/values*/strings.xml)
export const ONLINE_TERMS = {
  zh: `开启并使用「在线安装」功能前，请您完整阅读并确认以下全部条款。点击「已阅读并同意」即视为您已充分理解并自愿受本条款约束。

第一条 · 应用性质与非商业声明
1. AliceHub 为免费开源的跨平台运行环境与本地文件管理工具，仅用于引擎兼容性研究、个人技术学习及本地资源管理。
2. 本应用安装包本身不包含、不内置、不附带任何商业游戏本体、剧本、图像、音频、字体或其他受著作权保护的资产。
3. 本项目为非营利开源项目，开发者不提供任何付费会员、有偿资源、代下载或商业化服务。任何以本应用名义进行的收费、倒卖或引流行为均与开发者无关。

第二条 · 远程资源与知识产权归属
1. 「在线安装」默认处于关闭状态，仅在用户主动阅读同意本条款并手动触发下载后，按用户指令连接远程索引与文件节点获取数据。
2. 通过该通道获取的数据包、汉化补丁、MOD、扩展补丁及相关元信息均整理或来源于互联网公开渠道及第三方社区，开发者不制作、不主张、不享有上述内容的任何权利。
3. 相关游戏作品及其美术、音乐、文本、商标与程序之全部知识产权均归原著作权人、发行商及对应制作团队所有。AliceHub 及其开发者与原权利人无任何隶属、授权、背书或合作关系。

第三条 · 合法授权与禁止行为
1. 用户声明并保证，仅在已通过合法渠道取得对应作品正版授权的前提下，将本功能用于个人跨平台运行验证、兼容性测试与个人备份恢复。
2. 若您尚未取得对应作品的合法授权，请通过官方渠道购买正版，不得下载、使用或留存相关文件；如不慎下载，应立即停止使用并彻底删除本地全部相关数据。
3. 严禁将本应用及通过本功能获取的任何文件用于商业用途、有偿代装、打包售卖、付费群分发、广告引流、二次打包再分发、公开传播下载链接，或用于公开直播、公开录屏及其他侵犯权利人权益的行为。

第四条 · 年龄分级与地区法律合规
1. 部分游戏作品及相关扩展内容可能包含仅面向成年人的题材或画面。
2. 用户确认自身已年满所在国家或司法辖区规定的法定成年年龄（不低于 18 周岁，如当地法律规定更高年龄标准则从其规定），具备完全民事行为能力，并承诺不向未成年人展示、提供或传播相关内容。
3. 用户须自行确认并严格遵守所在国家或地区关于数字内容访问、下载、存储及使用的全部适用法律法规。如当地法律禁止使用相关功能或持有相关内容，请立即停止使用。

第五条 · 权利人通知与下架处理
如任何著作权人或合法权利人认为本应用在线索引中包含涉嫌侵犯其合法权益的条目或链接，请通过项目 GitHub 仓库或公开联系方式提供有效权属证明及具体条目信息。开发者在核实后将第一时间断开对应索引或移除相关条目，且不因此承担任何额外赔偿责任。

第六条 · 隐私、网络与风险免责
1. 开启本功能后，应用仅在用户主动刷新目录、检查资源或下载文件时发起必要网络请求，不收集用户个人身份信息，不上传用户本地游戏文件或个人存档。
2. 在线通道、第三方补丁及 MOD 均按「现状」与「现有可用状态」提供，开发者不对网络连通性、下载速度、文件完整性、安全性、适配稳定性及持续可用性作任何明示或暗示担保。
3. 开发者有权在无需事先通知的情况下，随时对在线通道进行维护、限流、调整条目、暂停或永久终止服务。
4. 因使用本功能或第三方补丁/MOD 导致的设备异常、存储占用、流量费用、存档损坏或数据丢失，以及因用户违反法律法规或本条款引发的一切纠纷、索赔与法律责任，均由用户本人独立承担，与 AliceHub 及其开发者无关。

第七条 · 条款生效、变更与可分割性
1. 点击「已阅读并同意」即表示您已完整阅读、充分理解并无条件接受本条款全部内容；如不同意任何一条，请点击「取消」保持关闭状态。
2. 您可随时在应用设置中关闭「在线安装」功能，关闭后已下载到本地的文件需由您自行管理或删除。
3. 开发者有权根据法律法规变化或项目需要随时修订本条款，修订后继续使用本功能即视为接受更新后的条款。
4. 如本条款中任何部分在特定司法辖区被认定为无效或不可执行，该部分应在法律允许范围内作最小限度调整或视为可分割，不影响其余条款的效力与执行。`,
  en: `Before enabling and using “Online Install,” please read and confirm all of the following terms in full. Selecting “Read & Agree” means you fully understand these terms and voluntarily agree to be bound by them.

Article 1 · Nature of the Application and Noncommercial Status
1. AliceHub is a free and open-source cross-platform runtime environment and local file management tool intended solely for engine compatibility research, personal technical learning, and local resource management.
2. The application package itself does not contain, embed, or include any commercial games, scripts, images, audio, fonts, or other copyrighted assets.
3. This is a nonprofit open-source project. Its developers do not offer paid memberships, paid resources, downloads on behalf of users, or commercial services. The developers are not associated with any fees charged, resale, or traffic diversion carried out in the name of this application.

Article 2 · Remote Resources and Intellectual Property Ownership
1. Online Install is disabled by default. It connects to remote indexes and file servers to retrieve data as directed by the user only after the user has actively read and agreed to these terms and manually initiated a download.
2. Data packages, Chinese translation patches, mods, expansion patches, and related metadata obtained through this feature are compiled from or sourced from publicly accessible internet sources and third-party communities. The developers do not create this content and do not claim or hold any rights to it.
3. All intellectual property rights in the relevant games and their artwork, music, text, trademarks, and software belong to the original copyright holders, publishers, and respective production teams. Neither AliceHub nor its developers are affiliated with, authorized by, endorsed by, or partnered with the original rights holders.

Article 3 · Lawful Licensing and Prohibited Conduct
1. You represent and warrant that you will use this feature for personal cross-platform verification, compatibility testing, and restoration of personal backups only if you have obtained a legitimate license for the relevant work through lawful channels.
2. If you do not have a lawful license for the relevant work, purchase a legitimate copy through official channels. Do not download, use, or retain the associated files. If you download them inadvertently, stop using them immediately and completely delete all related local data.
3. You must not use this application or any files obtained through this feature for commercial purposes, paid installation services, bundling for sale, distribution in paid groups, driving traffic for advertising, repackaging and redistributing, publicly sharing download links, public livestreaming, public screen recordings, or any other conduct that infringes the rights or interests of rights holders.

Article 4 · Age Ratings and Compliance with Local Law
1. Some games and related expansions may contain themes or imagery intended only for adults.
2. You confirm that you have reached the legal age of majority in your country or jurisdiction (at least 18 years old, or older if required by local law), have full legal capacity, and will not show, provide, or distribute related content to minors.
3. You are responsible for checking and strictly complying with all applicable laws and regulations on accessing, downloading, storing, and using digital content in your country or region. If local law prohibits use of the feature or possession of the relevant content, stop using it immediately.

Article 5 · Notices from Rights Holders and Takedowns
If a copyright holder or lawful rights holder believes an entry or link in the online index may infringe their lawful rights or interests, they should provide valid proof of ownership and details of the specific entry through the project’s GitHub repository or public contact channels. Once the claim is verified, the developers will promptly disable the corresponding index link or remove the relevant entry without incurring any additional liability for compensation as a result.

Article 6 · Privacy, Network Access, and Disclaimer of Risk
1. When this feature is enabled, the application makes only necessary network requests and only when you actively refresh the catalog, check resources, or download files. It does not collect personally identifiable information or upload local game files or personal saves.
2. Online access, third-party patches, and mods are provided “as is” and “as available.” The developers make no express or implied warranties about connectivity, download speeds, file integrity, security, compatibility or stability, or continued availability.
3. The developers may maintain or throttle online access, change entries, suspend service, or permanently discontinue it at any time without prior notice.
4. You alone are responsible for device issues, storage usage, data charges, save corruption, or data loss resulting from use of this feature or third-party patches or mods, and for any disputes, claims, or legal liability arising from your violation of applicable laws, regulations, or these terms. Neither AliceHub nor its developers are responsible.

Article 7 · Acceptance, Changes, and Severability
1. Selecting “Read & Agree” means you have read these terms in full, fully understand them, and accept them unconditionally. If you disagree with any term, select “Cancel” to keep the feature disabled.
2. You can turn off Online Install at any time in the application settings. You are responsible for managing or deleting any files you have already downloaded locally.
3. The developers may revise these terms at any time in response to changes in law or regulations or to meet project needs. Continued use of the feature after a revision constitutes acceptance of the revised terms.
4. If any part of these terms is held invalid or unenforceable in a particular jurisdiction, that part will be modified to the minimum extent permitted by law or deemed severed, without affecting the validity or enforceability of the remaining terms.`,
  ja: `「オンラインインストール」を有効にして利用する前に、以下のすべての条項を最後までお読みになり、内容をご確認ください。「同意して有効化」を選択すると、本規約を十分に理解し、自らの意思でこれに拘束されることに同意したものとみなします。

第1条 · 本アプリの性質と非商用に関する声明
1. AliceHub は、無料かつオープンソースのクロスプラットフォーム実行環境およびローカルファイル管理ツールです。エンジンの互換性研究、個人の技術学習およびローカルリソース管理のみを目的としています。
2. 本アプリのインストールパッケージには、商用ゲーム本体、シナリオ、画像、音声、フォントその他著作権で保護される素材は一切含まれず、内蔵も同梱もされていません。
3. 本プロジェクトは非営利のオープンソースプロジェクトです。開発者は有料会員制度、有料リソース、ダウンロード代行または商用サービスを提供しません。本アプリの名を使った料金の徴収、転売、他のサイトやサービスへの誘導は、開発者とは一切関係ありません。

第2条 · リモートリソースと知的財産権の帰属
1. 「オンラインインストール」は初期状態では無効です。利用者が自ら本規約を読み、同意し、手動でダウンロードを開始した場合にのみ、利用者の指示に従ってリモートのインデックスおよびファイル配信サーバーに接続し、データを取得します。
2. この経路で取得されるデータパッケージ、中国語化パッチ、MOD、拡張パッチおよび関連メタデータは、インターネット上の公開情報源や第三者のコミュニティから収集されたもの、またはそれらを出所とするものです。開発者はこれらを制作せず、これらに関するいかなる権利も主張せず、保有しません。
3. 対象ゲームならびにその画像、音楽、テキスト、商標およびプログラムに関するすべての知的財産権は、原著作権者、販売元および各制作チームに帰属します。AliceHub およびその開発者は、原権利者に所属せず、その許諾や推奨を受けておらず、提携関係にもありません。

第3条 · 正規ライセンスと禁止行為
1. 利用者は、正規の経路で対象作品の有効なライセンスを取得した場合に限り、個人でのクロスプラットフォーム動作検証、互換性テストおよび個人バックアップの復元に本機能を利用することを表明し、保証します。
2. 対象作品の正規ライセンスを取得していない場合は、公式の販売経路で正規版を購入してください。関連ファイルのダウンロード、使用または保管は禁止します。誤ってダウンロードした場合は、直ちに使用を中止し、端末上の関連データをすべて完全に削除してください。
3. 本アプリおよび本機能を通じて取得したファイルの商用利用、有償でのインストール代行、パッケージにまとめての販売、有料グループでの配布、広告への誘導、再パッケージ化しての再配布、ダウンロードリンクの公開、公開ライブ配信、画面録画の公開、その他権利者の権利や利益を侵害する行為を固く禁じます。

第4条 · 年齢区分と地域の法令遵守
1. 一部のゲームおよび関連する拡張コンテンツには、成人のみを対象とした題材や映像が含まれる場合があります。
2. 利用者は、所在する国または法域で定められた法定成年年齢（満18歳以上とし、現地法がそれより高い年齢を定める場合はその年齢）に達し、完全な民事上の行為能力を有することを確認し、未成年者に関連コンテンツを見せたり、提供したり、配布したりしないことを約束します。
3. 利用者は、所在する国または地域におけるデジタルコンテンツへのアクセス、ダウンロード、保存および利用に関するすべての適用法令を自ら確認し、厳格に遵守してください。現地法が本機能の利用または関連コンテンツの所持を禁じている場合は、直ちに利用を中止してください。

第5条 · 権利者からの通知と削除対応
著作権者または正当な権利者が、本アプリのオンラインインデックスに自己の正当な権利や利益を侵害するおそれのある項目やリンクが含まれていると考える場合は、プロジェクトの GitHub リポジトリまたは公開されている連絡先を通じて、権利を証明する有効な資料と対象項目の詳細をご提供ください。開発者は確認後、速やかに該当するインデックスのリンクを無効にするか、対象項目を削除します。この対応により追加の賠償責任を負うことはありません。

第6条 · プライバシー、ネットワークおよびリスクに関する免責
1. 本機能を有効にした場合、本アプリは利用者が自らカタログを更新し、リソースを確認し、またはファイルをダウンロードするときに限り、必要な通信を行います。利用者個人を識別できる情報を収集せず、端末上のゲームファイルや個人のセーブデータをアップロードすることもありません。
2. オンライン機能、第三者のパッチおよび MOD は「現状有姿」かつ「提供可能な状態」で提供されます。開発者は、ネットワーク接続、ダウンロード速度、ファイルの完全性、安全性、互換性や安定性、継続的な利用可能性について、明示または黙示を問わず、いかなる保証も行いません。
3. 開発者は、事前の通知なく、いつでもオンライン機能の保守、通信制限、掲載項目の変更、サービスの一時停止または恒久的な終了を行うことができます。
4. 本機能または第三者のパッチや MOD の利用によって生じる端末の不具合、ストレージの使用、通信料金、セーブデータの破損やデータの消失、および利用者の法令違反または本規約違反に起因する一切の紛争、請求および法的責任は、利用者本人のみが負担し、AliceHub およびその開発者は責任を負いません。

第7条 · 規約の発効、変更および分離可能性
1. 「同意して有効化」を選択すると、本規約のすべてを最後まで読み、十分に理解し、無条件で受け入れたものとみなします。いずれかの条項に同意しない場合は、「キャンセル」を選択し、無効のままにしてください。
2. 「オンラインインストール」は、アプリの設定からいつでも無効にできます。すでに端末にダウンロードしたファイルは、ご自身で管理または削除してください。
3. 開発者は、法令の変更やプロジェクトの必要に応じて、いつでも本規約を改定することができます。改定後も本機能を利用し続ける場合は、改定後の規約に同意したものとみなします。
4. 特定の法域において本規約の一部が無効または執行不能と判断された場合、その部分は法令で認められる範囲で必要最小限の修正が加えられるか、分離されたものとみなします。その他の条項の有効性および執行可能性には影響しません。`,
};

/* ==========================================================================
   Settings & Persistence
   ========================================================================== */

export function normalizeCdnBaseUrl(raw) {
  const trimmed = String(raw || '').trim().replace(/\/+$/, '');
  if (!trimmed) return DEFAULT_CDN_BASE_URL;
  try {
    const u = new URL(trimmed);
    if (u.protocol === 'https:' || (u.protocol === 'http:' && (u.hostname === 'localhost' || u.hostname === '127.0.0.1'))) {
      return u.origin + u.pathname.replace(/\/+$/, '');
    }
  } catch {
    // invalid URL -> fall back to default
  }
  return DEFAULT_CDN_BASE_URL;
}

export function normalizeStreamPreloadMode(raw) {
  const v = String(raw || '').trim().toLowerCase();
  return STREAM_PRELOAD_MODES.includes(v) ? v : DEFAULT_STREAM_PRELOAD_MODE;
}

export function getRemotePrefetchWindowForMode(mode = DEFAULT_STREAM_PRELOAD_MODE) {
  const m = normalizeStreamPreloadMode(mode);
  if (m === 'off') return 0;
  if (m === 'aggressive') return 6;
  return 4;
}

export function loadOnlineSettings(storage = globalThis.localStorage) {
  const defaults = {
    enabled: false,
    termsAccepted: false,
    termsVersion: 0,
    cdnBaseUrl: DEFAULT_CDN_BASE_URL,
    cacheLimitMb: 512,
    streamPreloadMode: DEFAULT_STREAM_PRELOAD_MODE,
    streamPreloadThreads: DEFAULT_PRELOAD_THREADS,
  };
  try {
    const raw = storage?.getItem?.(ONLINE_SETTINGS_KEY);
    if (!raw) return defaults;
    const parsed = JSON.parse(raw);
    return {
      enabled: Boolean(parsed.enabled),
      termsAccepted: Boolean(parsed.termsAccepted) && Number(parsed.termsVersion || 0) >= ONLINE_TERMS_VERSION,
      termsVersion: Number(parsed.termsVersion || 0),
      cdnBaseUrl: normalizeCdnBaseUrl(parsed.cdnBaseUrl),
      cacheLimitMb: Math.max(64, Math.min(4096, Math.round(Number(parsed.cacheLimitMb) || 512))),
      streamPreloadMode: normalizeStreamPreloadMode(parsed.streamPreloadMode),
      streamPreloadThreads: normalizeStreamPreloadThreads(parsed.streamPreloadThreads),
    };
  } catch {
    return defaults;
  }
}

export function saveOnlineSettings(next, storage = globalThis.localStorage) {
  const clean = {
    enabled: Boolean(next?.enabled),
    termsAccepted: Boolean(next?.termsAccepted),
    termsVersion: next?.termsAccepted ? ONLINE_TERMS_VERSION : 0,
    cdnBaseUrl: normalizeCdnBaseUrl(next?.cdnBaseUrl),
    cacheLimitMb: Math.max(64, Math.min(4096, Math.round(Number(next?.cacheLimitMb) || 512))),
    streamPreloadMode: normalizeStreamPreloadMode(next?.streamPreloadMode),
    streamPreloadThreads: normalizeStreamPreloadThreads(next?.streamPreloadThreads),
  };
  try {
    storage?.setItem?.(ONLINE_SETTINGS_KEY, JSON.stringify(clean));
  } catch {
    // ignore storage quota errors
  }
  return clean;
}

export function isOnlineConsentGranted(settings) {
  return Boolean(settings?.enabled && settings?.termsAccepted);
}

/* ==========================================================================
   Shared Remote Chunk Store Singleton & Catalog Loader
   ========================================================================== */

let sharedChunkStore = null;
let catalogPromise = null;

export function getSharedRemoteChunkStore(cacheLimitMb = 512) {
  const bytes = Math.max(64, Number(cacheLimitMb) || 512) * 1024 * 1024;
  if (!sharedChunkStore) {
    sharedChunkStore = createPersistentChunkStore({ maxBytes: bytes });
  } else {
    sharedChunkStore.setMaxBytes(bytes);
  }
  return sharedChunkStore;
}

export async function loadWebCatalog(fetchFn = globalThis.fetch?.bind(globalThis)) {
  if (catalogPromise) return catalogPromise;
  catalogPromise = (async () => {
    const res = await fetchFn('./assets/catalog.json');
    if (!res || !res.ok) {
      throw new Error(`Failed to load web catalog (HTTP ${res?.status || 'ERR'})`);
    }
    return res.json();
  })().catch((err) => {
    catalogPromise = null;
    throw err;
  });
  return catalogPromise;
}

export function normalizeCatalogGameId(id) {
  if (!id) return null;
  const low = String(id).trim().toLowerCase();
  if (!low) return null;
  if (low === 'escalayer_reboot') return 'escalayerreboot';
  return low;
}

function normalizeMatchText(s) {
  return String(s || '')
    .normalize('NFKC')
    .toLowerCase()
    .replace(/[\s_\-.:：・～~!?！？()（）[\]【】「」『』/\\]+/g, '');
}

/**
 * Match a locally imported or online library game to its canonical 173-game catalog ID.
 */
export function matchCatalogGameId(game, fileNames = [], catalog = null) {
  if (!game) return null;
  if (game.catalogGameId) {
    return normalizeCatalogGameId(game.catalogGameId);
  }

  const lowerNames = new Set();
  for (const name of fileNames || []) {
    const base = String(name || '').replace(/\\/g, '/').split('/').pop()?.toLowerCase();
    if (base) lowerNames.add(base);
  }
  if (game.codeFile) {
    const base = String(game.codeFile).replace(/\\/g, '/').split('/').pop()?.toLowerCase();
    if (base) lowerNames.add(base);
  }

  // 1. High-precision overlay/canonical file markers (respecting spin-off exclusions)
  let excluded = false;
  for (const ex of OVERLAY_EXCLUSION_MARKERS) {
    if (lowerNames.has(ex)) {
      excluded = true;
      break;
    }
  }
  if (!excluded && lowerNames.size > 0) {
    for (const rule of OVERLAY_TITLE_MARKERS) {
      if (game.engine && game.engine !== rule.engine) continue;
      if (rule.markers.some((m) => lowerNames.has(m))) {
        return rule.id;
      }
    }
  }

  // 2. Match against static catalog (expected .ain, exact id/slug/dir/titles in pass 1, aliases in pass 2)
  const games = catalog?.games || [];
  if (games.length === 0) return null;

  // 2a. Exact .ain filename match (for xsystem4)
  if (lowerNames.size > 0) {
    for (const entry of games) {
      if (game.engine && entry.engine !== game.engine) continue;
      if (entry.ain && lowerNames.has(entry.ain.toLowerCase())) {
        return normalizeCatalogGameId(entry.id);
      }
    }
  }

  const saveLeaf = typeof game.saveKey === 'string' && game.saveKey.includes('/')
    ? game.saveKey.split('/').slice(1).join('/')
    : game.saveKey;
  const candidates = [game.title, game.gameId, game.sourceName, saveLeaf]
    .map(normalizeMatchText)
    .filter((c) => c.length >= 2);
  if (candidates.length === 0) return null;

  // Pass 1: exact canonical ID, slug, defaultDir, or localized titles (zero cross-title ambiguity)
  for (const entry of games) {
    if (game.engine && entry.engine !== game.engine) continue;
    const primaryKeys = [
      entry.id,
      entry.slug,
      entry.defaultDir,
      entry.titles?.zh,
      entry.titles?.en,
      entry.titles?.ja,
    ]
      .map(normalizeMatchText)
      .filter((k) => k.length >= 2);

    for (const cand of candidates) {
      if (primaryKeys.includes(cand)) {
        return normalizeCatalogGameId(entry.id);
      }
    }
  }

  // Pass 2: aliases (only when Pass 1 found no exact match)
  for (const entry of games) {
    if (game.engine && entry.engine !== game.engine) continue;
    const aliasKeys = (entry.aliases || [])
      .map(normalizeMatchText)
      .filter((k) => k.length >= 2);
    for (const cand of candidates) {
      if (aliasKeys.includes(cand)) {
        return normalizeCatalogGameId(entry.id);
      }
    }
  }
  return null;
}

const STORE_LABELS = {
  alicesoft: { zh: 'AliceSoft 官网', en: 'AliceSoft Official', ja: 'アリスソフト公式' },
  dlsite: { zh: 'DLsite', en: 'DLsite', ja: 'DLsite' },
  dlsite_maker: { zh: 'DLsite 官方商店', en: 'DLsite Official Store', ja: 'DLsite 公式ストア' },
  fanza: { zh: 'FANZA / DMM', en: 'FANZA / DMM', ja: 'FANZA / DMM' },
  steam: { zh: 'Steam', en: 'Steam', ja: 'Steam' },
  mangagamer: { zh: 'MangaGamer', en: 'MangaGamer', ja: 'MangaGamer' },
  gog: { zh: 'GOG', en: 'GOG', ja: 'GOG' },
  johren: { zh: 'Johren', en: 'Johren', ja: 'Johren' },
  jast: { zh: 'JAST USA', en: 'JAST USA', ja: 'JAST USA' },
  kagura: { zh: 'Kagura Games', en: 'Kagura Games', ja: 'Kagura Games' },
  dmm_pkg: { zh: 'DMM 实体版', en: 'DMM Package', ja: 'DMM パッケージ' },
};

const STORE_LANG_TAGS = {
  'zh-Hans': { zh: '简中', en: 'CN', ja: '簡体字' },
  'zh-Hant': { zh: '繁中', en: 'TC', ja: '繁体字' },
  ja: { zh: '日文', en: 'JP', ja: '日本語' },
  en: { zh: '英文', en: 'EN', ja: '英語' },
};

export function formatOfficialStoreLabel(store, lang, uiLang = 'zh') {
  const base = STORE_LABELS[store]?.[uiLang] || STORE_LABELS[store]?.en || store;
  if (store === 'alicesoft' || store === 'dlsite_maker') return base;
  const tag = STORE_LANG_TAGS[lang]?.[uiLang] || '';
  return tag ? `${base} (${tag})` : base;
}

export function getOfficialStoresForGame(catalogGameId, catalog, uiLang = 'zh') {
  const norm = normalizeCatalogGameId(catalogGameId);
  const entry = (catalog?.games || []).find((g) => g.id === norm || normalizeCatalogGameId(g.id) === norm);
  const rawList = entry?.stores?.length ? entry.stores : (catalog?.fallbackStores || []);
  return rawList.map((item) => ({
    store: item.s,
    lang: item.l,
    url: item.u,
    label: formatOfficialStoreLabel(item.s, item.l, uiLang),
  }));
}

/* ==========================================================================
   SHA-256 & Key Validation Helpers
   ========================================================================== */

export function isValidSha256(s) {
  return typeof s === 'string' && /^[0-9a-fA-F]{64}$/.test(s);
}

export function isSafeRemoteKey(key) {
  if (typeof key !== 'string' || !key) return false;
  if (key.includes('\\') || key.includes(':') || /[\x00-\x1f]/.test(key)) return false;
  const segs = key.split('/');
  return segs.every((seg) => seg.length > 0 && seg !== '.' && seg !== '..');
}

function fnv1a64Hex(input) {
  const bytes = new TextEncoder().encode(String(input || ''));
  let hash = 0xcbf29ce484222325n;
  const prime = 0x100000001b3n;
  const mask = 0xffffffffffffffffn;
  for (let i = 0; i < bytes.length; i++) {
    hash ^= BigInt(bytes[i]);
    hash = (hash * prime) & mask;
  }
  return hash.toString(16).padStart(16, '0');
}

function makeSafeOpfsKey(raw) {
  const str = String(raw || 'default');
  const ascii = str.replace(/[^a-zA-Z0-9._-]/g, '_').slice(0, 48);
  return `${ascii}_${fnv1a64Hex(str)}`;
}

// Compact FIPS 180-4 incremental SHA-256 hasher for O(1)-RAM verification of >32 MiB streamed downloads
const SHA256_K = new Uint32Array([
  0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
  0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
  0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
  0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
  0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
  0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
  0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
  0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
]);

export function createSha256Hasher() {
  let h0 = 0x6a09e667, h1 = 0xbb67ae85, h2 = 0x3c6ef372, h3 = 0xa54ff53a;
  let h4 = 0x510e527f, h5 = 0x9b05688c, h6 = 0x1f83d9ab, h7 = 0x5be0cd19;
  const buf = new Uint8Array(64);
  const w = new Uint32Array(64);
  let bufLen = 0;
  let totalBytes = 0;

  function compress(block, off) {
    for (let i = 0; i < 16; i++) {
      const p = off + i * 4;
      w[i] = ((block[p] << 24) | (block[p + 1] << 16) | (block[p + 2] << 8) | block[p + 3]) >>> 0;
    }
    for (let i = 16; i < 64; i++) {
      const a = w[i - 15], b = w[i - 2];
      const s0 = ((a >>> 7) | (a << 25)) ^ ((a >>> 18) | (a << 14)) ^ (a >>> 3);
      const s1 = ((b >>> 17) | (b << 15)) ^ ((b >>> 19) | (b << 13)) ^ (b >>> 10);
      w[i] = (w[i - 16] + s0 + w[i - 7] + s1) >>> 0;
    }
    let a = h0, b = h1, c = h2, d = h3, e = h4, f = h5, g = h6, h = h7;
    for (let i = 0; i < 64; i++) {
      const S1 = ((e >>> 6) | (e << 26)) ^ ((e >>> 11) | (e << 21)) ^ ((e >>> 25) | (e << 7));
      const ch = (e & f) ^ (~e & g);
      const t1 = (h + S1 + ch + SHA256_K[i] + w[i]) >>> 0;
      const S0 = ((a >>> 2) | (a << 30)) ^ ((a >>> 13) | (a << 19)) ^ ((a >>> 22) | (a << 10));
      const maj = (a & b) ^ (a & c) ^ (b & c);
      const t2 = (S0 + maj) >>> 0;
      h = g; g = f; f = e; e = (d + t1) >>> 0;
      d = c; c = b; b = a; a = (t1 + t2) >>> 0;
    }
    h0 = (h0 + a) >>> 0; h1 = (h1 + b) >>> 0; h2 = (h2 + c) >>> 0; h3 = (h3 + d) >>> 0;
    h4 = (h4 + e) >>> 0; h5 = (h5 + f) >>> 0; h6 = (h6 + g) >>> 0; h7 = (h7 + h) >>> 0;
  }

  return {
    update(chunk) {
      const u8 = chunk instanceof Uint8Array ? chunk : new Uint8Array(chunk);
      let off = 0;
      totalBytes += u8.byteLength;
      if (bufLen > 0) {
        const take = Math.min(64 - bufLen, u8.byteLength);
        buf.set(u8.subarray(0, take), bufLen);
        bufLen += take;
        off += take;
        if (bufLen === 64) {
          compress(buf, 0);
          bufLen = 0;
        }
      }
      while (off + 64 <= u8.byteLength) {
        compress(u8, off);
        off += 64;
      }
      if (off < u8.byteLength) {
        buf.set(u8.subarray(off), 0);
        bufLen = u8.byteLength - off;
      }
    },
    digestHex() {
      const bitHi = Math.floor(totalBytes / 0x20000000);
      const bitLo = (totalBytes * 8) >>> 0;
      buf[bufLen++] = 0x80;
      if (bufLen > 56) {
        buf.fill(0, bufLen, 64);
        compress(buf, 0);
        bufLen = 0;
      }
      buf.fill(0, bufLen, 56);
      const dv = new DataView(buf.buffer);
      dv.setUint32(56, bitHi >>> 0, false);
      dv.setUint32(60, bitLo >>> 0, false);
      compress(buf, 0);
      return [h0, h1, h2, h3, h4, h5, h6, h7].map((x) => x.toString(16).padStart(8, '0')).join('');
    },
  };
}

export async function sha256Hex(bytes) {
  const view = bytes instanceof Uint8Array ? bytes : new Uint8Array(bytes);
  const subtle = globalThis.crypto?.subtle;
  if (subtle && typeof subtle.digest === 'function') {
    const digest = await subtle.digest('SHA-256', view);
    const arr = new Uint8Array(digest);
    let hex = '';
    for (let i = 0; i < arr.length; i++) {
      hex += arr[i].toString(16).padStart(2, '0');
    }
    return hex;
  }
  const hasher = createSha256Hasher();
  hasher.update(view);
  return hasher.digestHex();
}

function buildPayloadUrl(cdnBaseUrl, slug, key) {
  const base = normalizeCdnBaseUrl(cdnBaseUrl);
  const encodedKey = key
    .split('/')
    .map((seg) => encodeURIComponent(seg))
    .join('/');
  return `${base}/${encodeURIComponent(slug)}/files/${encodedKey}`;
}

export async function requestPersistentStorage() {
  try {
    if (typeof navigator !== 'undefined' && typeof navigator.storage?.persist === 'function') {
      return await navigator.storage.persist();
    }
  } catch {
    // ignore
  }
  return false;
}

export async function checkStorageHeadroom(requiredBytes) {
  if (typeof navigator === 'undefined' || typeof navigator.storage?.estimate !== 'function') {
    return { ok: true, freeBytes: null, quotaBytes: null, usageBytes: null };
  }
  try {
    const est = await navigator.storage.estimate();
    const quota = Number(est?.quota || 0);
    const usage = Number(est?.usage || 0);
    if (quota <= 0) return { ok: true, freeBytes: null, quotaBytes: null, usageBytes: null };
    const freeBytes = Math.max(0, quota - usage);
    const needed = Math.round(requiredBytes * 1.1);
    return { ok: freeBytes >= needed, freeBytes, quotaBytes: quota, usageBytes: usage };
  } catch {
    return { ok: true, freeBytes: null, quotaBytes: null, usageBytes: null };
  }
}

/* ==========================================================================
   Phase 1: Online All-CG Saves (72 games) + Auto-Backup + Rance 10 Mirror
   ========================================================================== */

const allCgManifestCache = new Map(); // cdnBaseUrl -> { data, expiresAt }

export async function fetchAllCgManifest(cdnBaseUrl = DEFAULT_CDN_BASE_URL, fetchFn = globalThis.fetch?.bind(globalThis)) {
  const base = normalizeCdnBaseUrl(cdnBaseUrl);
  const cached = allCgManifestCache.get(base);
  if (cached && cached.expiresAt > Date.now()) {
    return cached.data;
  }
  const url = `${base}/allcgsaves/manifest.json`;
  const res = await fetchFn(url, { mode: 'cors' });
  if (!res || !res.ok) {
    throw new Error(`All-CG manifest HTTP ${res?.status || 'ERR'}`);
  }
  const doc = await res.json();
  const rawPacks = Array.isArray(doc?.packs) ? doc.packs : Array.isArray(doc?.games) ? doc.games : [];
  const packsById = new Map();
  for (const row of rawPacks) {
    const gid = normalizeCatalogGameId(row?.gameId || row?.id);
    const key = String(row?.key || '').trim();
    const sha256 = String(row?.sha256 || '').trim().toLowerCase();
    const size = Number(row?.size || 0);
    if (!gid || !isSafeRemoteKey(key) || !isValidSha256(sha256) || size <= 0 || size > MAX_ALLCG_ZIP_BYTES) {
      continue;
    }
    packsById.set(gid, {
      gameId: gid,
      key,
      size,
      sha256,
      fileCount: Number(row?.fileCount || 0),
      url: buildPayloadUrl(base, 'allcgsaves', key),
    });
  }
  const parsed = { packsById, count: packsById.size };
  allCgManifestCache.set(base, { data: parsed, expiresAt: Date.now() + 10 * 60 * 1000 });
  return parsed;
}

export async function readSaveBackupZip(saveKey, idb = globalThis.indexedDB) {
  const backup = await accessSaveBackup(idb, saveKey);
  if (backup) return backup;
  // Retain access to OPFS backups created by previous releases.
  if (isOpfsSupported()) {
    try {
      const safeName = `${makeSafeOpfsKey(saveKey)}.zip`;
      const root = await navigator.storage.getDirectory();
      const dir = await root.getDirectoryHandle(OPFS_BACKUPS_ROOT);
      const fh = await dir.getFileHandle(safeName);
      const f = await fh.getFile();
      return new Uint8Array(await f.arrayBuffer());
    } catch {
      return null;
    }
  }
  return null;
}

async function mirrorRance10UnlockFilesInIdbfs(saveKey, idb = globalThis.indexedDB, zipIncludedSaveDataNames = new Set()) {
  const cleanKey = sanitizeZipPath(saveKey);
  if (!cleanKey) return;
  const prefix = `/save/${cleanKey}/`;
  const db = await openIdbfsDb(idb);
  try {
    const tx = db.transaction(IDBFS_STORE_NAME, 'readwrite');
    const txDone = new Promise((resolve, reject) => {
      tx.oncomplete = () => resolve();
      tx.onerror = () => reject(tx.error || new Error('IDBFS mirror transaction failed'));
      tx.onabort = () => reject(tx.error || new Error('IDBFS mirror transaction aborted'));
    });
    const store = tx.objectStore(IDBFS_STORE_NAME);
    const topFiles = [];
    let saveDataDirName = null;

    await new Promise((resolve, reject) => {
      const range =
        typeof globalThis.IDBKeyRange?.bound === 'function'
          ? globalThis.IDBKeyRange.bound(prefix, `${prefix}\uffff`)
          : undefined;
      const req = range ? store.openCursor(range) : store.openCursor();
      req.onsuccess = () => {
        try {
          const cursor = req.result;
          if (!cursor) {
            // Queue mirror puts synchronously inside the final cursor callback before tx auto-commits.
            if (saveDataDirName && topFiles.length > 0) {
              const now = new Date();
              store.put({ timestamp: now, mode: 0o040777 }, `${prefix}${saveDataDirName}`);
              for (const item of topFiles) {
                if (!zipIncludedSaveDataNames.has(item.name.toLowerCase())) {
                  store.put(
                    {
                      timestamp: now,
                      mode: item.entry.mode || 0o100666,
                      contents: item.entry.contents,
                    },
                    `${prefix}${saveDataDirName}/${item.name}`,
                  );
                }
              }
            }
            resolve();
            return;
          }
          const key = String(cursor.key);
          if (key.startsWith(prefix)) {
            const rel = key.slice(prefix.length);
            const firstSeg = rel.split('/')[0];
            if (firstSeg && firstSeg.toLowerCase() === 'savedata') {
              if (!saveDataDirName) saveDataDirName = firstSeg;
            } else if (!rel.includes('/') && RANCE10_MIRROR_FILES.has(rel.toLowerCase()) && cursor.value?.contents) {
              topFiles.push({ name: rel, entry: cursor.value });
            }
          }
          cursor.continue();
        } catch (err) {
          reject(err);
        }
      };
      req.onerror = () => reject(req.error || new Error('Failed scanning IDBFS for Rance 10 mirror'));
    });

    await txDone;
  } finally {
    db.close();
  }
}

export async function installAllCgSave({
  saveKey,
  catalogGameId,
  cdnBaseUrl = DEFAULT_CDN_BASE_URL,
  fetchFn = globalThis.fetch?.bind(globalThis),
  idb = globalThis.indexedDB,
} = {}) {
  const gid = normalizeCatalogGameId(catalogGameId);
  if (!gid) throw new Error('Game not matched to online catalog');
  const manifest = await fetchAllCgManifest(cdnBaseUrl, fetchFn);
  const pack = manifest.packsById.get(gid);
  if (!pack) {
    throw new Error(`No All-CG save available for ${gid}`);
  }

  const res = await fetchFn(pack.url, { mode: 'cors' });
  if (!res || !res.ok) {
    throw new Error(`Failed to download All-CG save (HTTP ${res?.status || 'ERR'})`);
  }
  const bytes = new Uint8Array(await res.arrayBuffer());
  if (bytes.byteLength === 0 || bytes.byteLength > MAX_ALLCG_ZIP_BYTES || (pack.size > 0 && bytes.byteLength !== pack.size)) {
    throw new Error('Downloaded All-CG save has invalid size');
  }
  if (pack.sha256) {
    const actual = await sha256Hex(bytes);
    if (actual && actual !== pack.sha256) {
      throw new Error('All-CG save SHA-256 verification failed');
    }
  }

  // Track whether the imported ZIP itself already supplies SaveData/<file> entries
  const zipSaveDataNames = new Set();
  if (gid === 'rance10') {
    try {
      const { entries } = await openZip(bytes);
      for (const ze of entries) {
        const clean = sanitizeZipPath(ze.path);
        if (clean && /^savedata\/[^/]+$/i.test(clean)) {
          zipSaveDataNames.add(clean.split('/')[1].toLowerCase());
        }
      }
    } catch {
      // let importSaveZipToSlot surface any ZIP errors
    }
  }

  // The slot writer covers the original snapshot, durable backup and replacement.
  let backedUp = false;
  const imported = await importSaveZipToSlot(saveKey, bytes, idb, {
    async beforeWrite() {
      const existing = await exportSaveSlotZip(saveKey, idb);
      if (!existing) return;
      await accessSaveBackup(idb, saveKey, existing);
      backedUp = true;
    },
    async afterWrite() {
      if (gid === 'rance10') {
        await mirrorRance10UnlockFilesInIdbfs(saveKey, idb, zipSaveDataNames);
      }
    },
  });
  requestPersistentStorage().catch(() => {});
  return { ...imported, backedUp, pack };
}

export async function restoreSaveBackup(saveKey, idb = globalThis.indexedDB) {
  const backup = await readSaveBackupZip(saveKey, idb);
  if (!backup) {
    throw new Error('No saved backup found for this slot');
  }
  return importSaveZipToSlot(saveKey, backup, idb, { stripSaveDataWrapper: false, clearExisting: true });
}

/* ==========================================================================
   Phase 1: Virtual Uncensored CG Overlay (12 titles)
   ========================================================================== */

export async function fetchUncensoredManifest(
  catalogGameId,
  cdnBaseUrl = DEFAULT_CDN_BASE_URL,
  fetchFn = globalThis.fetch?.bind(globalThis),
) {
  const gid = normalizeCatalogGameId(catalogGameId);
  if (!gid) throw new Error('Invalid game ID');
  const url = buildPayloadUrl(cdnBaseUrl, gid, 'uncensored/manifest.json');
  const res = await fetchFn(url, { mode: 'cors' });
  if (!res || !res.ok) {
    throw new Error(`Uncensored manifest HTTP ${res?.status || 'ERR'}`);
  }
  const doc = await res.json();
  const key = String(doc?.key || '').trim();
  const fileName = String(doc?.fileName || '').trim();
  const sha256 = String(doc?.sha256 || '').trim().toLowerCase();
  const size = Number(doc?.size || 0);
  if (
    normalizeCatalogGameId(doc?.gameId) !== gid ||
    !key.startsWith('uncensored/') ||
    !isSafeRemoteKey(key) ||
    !fileName ||
    fileName.includes('/') ||
    fileName.includes('\\') ||
    !/uncensored.*\.(?:afa|ald)$/i.test(fileName) ||
    !isValidSha256(sha256) ||
    size <= 0
  ) {
    throw new Error('Invalid uncensored patch manifest');
  }
  return {
    gameId: gid,
    version: String(doc?.version || '1.0'),
    key,
    fileName,
    size,
    sha256,
    summary: String(doc?.summary || ''),
    url: buildPayloadUrl(cdnBaseUrl, gid, key),
  };
}

/* ==========================================================================
   Phase 2: Online `.zip` CN Patches & Mods (4 titles)
   ========================================================================== */

export async function fetchModReleases(
  catalogGameId,
  { isCnPatch = false, cdnBaseUrl = DEFAULT_CDN_BASE_URL, fetchFn = globalThis.fetch?.bind(globalThis) } = {},
) {
  const gid = normalizeCatalogGameId(catalogGameId);
  if (!gid) throw new Error('Invalid game ID');
  const relDir = isCnPatch ? 'cn-patch' : 'mods';
  const url = buildPayloadUrl(cdnBaseUrl, gid, `${relDir}/index.json`);
  const res = await fetchFn(url, { mode: 'cors' });
  if (!res || !res.ok) {
    throw new Error(`Mod catalog HTTP ${res?.status || 'ERR'}`);
  }
  const doc = await res.json();
  const rows = Array.isArray(doc?.releases) ? doc.releases : [];
  const parsed = [];
  for (const row of rows) {
    const key = String(row?.key || '').trim();
    const fileName = String(row?.fileName || '').trim();
    const version = String(row?.version || '').trim();
    const sha256 = String(row?.sha256 || '').trim().toLowerCase();
    const size = Number(row?.size || 0);
    if (!isSafeRemoteKey(key) || !fileName || fileName.includes('/') || fileName.includes('\\') || !version) {
      continue;
    }
    if (sha256 && !isValidSha256(sha256)) continue;
    const isZip = /\.zip$/i.test(fileName);
    const isRar = /\.(?:rar|7z)$/i.test(fileName);
    parsed.push({
      id: Number(row?.fileId || 0),
      version,
      group: String(row?.group || ''),
      isPatch: Boolean(row?.isPatch) || /补丁/.test(version) || /补丁/.test(fileName),
      fileName,
      key,
      size: size > 0 ? size : 0,
      sha256,
      notes: String(row?.changelog || row?.summary || ''),
      url: buildPayloadUrl(cdnBaseUrl, gid, key),
      webSupported: isZip,
      unsupportedReason: isRar ? 'rar' : isZip ? '' : 'archive',
    });
  }
  return parsed;
}

async function getOpfsOverlayDir(gameRecordId, subName, create = false) {
  const root = await navigator.storage.getDirectory();
  const ovRoot = await root.getDirectoryHandle(OPFS_OVERLAYS_ROOT, { create });
  const safeId = makeSafeOpfsKey(gameRecordId);
  const gDir = await ovRoot.getDirectoryHandle(safeId, { create });
  return gDir.getDirectoryHandle(subName, { create });
}

async function removeOpfsOverlaySubDir(gameRecordId, subName) {
  if (!isOpfsSupported() || !subName) return;
  try {
    const root = await navigator.storage.getDirectory();
    const ovRoot = await root.getDirectoryHandle(OPFS_OVERLAYS_ROOT);
    const safeId = makeSafeOpfsKey(gameRecordId);
    const gDir = await ovRoot.getDirectoryHandle(safeId);
    await gDir.removeEntry(subName, { recursive: true });
  } catch {
    // ignore if absent
  }
}

export async function removeOnlineModOverlayFiles(gameRecordId, { keepSubDir = null } = {}) {
  if (!isOpfsSupported()) return;
  try {
    const root = await navigator.storage.getDirectory();
    const ovRoot = await root.getDirectoryHandle(OPFS_OVERLAYS_ROOT);
    const safeId = makeSafeOpfsKey(gameRecordId);
    const gDir = await ovRoot.getDirectoryHandle(safeId);
    const toRemove = [];
    for await (const [name] of gDir.entries()) {
      if ((name === 'mod' || name.startsWith('mod_')) && name !== keepSubDir) {
        toRemove.push(name);
      }
    }
    for (const name of toRemove) {
      await gDir.removeEntry(name, { recursive: true }).catch(() => {});
    }
  } catch {
    // ignore if absent
  }
}

export async function clearOnlineCoreCache(slug = null) {
  if (!isOpfsSupported()) return;
  try {
    const root = await navigator.storage.getDirectory();
    if (!slug) {
      await root.removeEntry(OPFS_CORE_CACHE_ROOT, { recursive: true });
      return;
    }
    const coreRoot = await root.getDirectoryHandle(OPFS_CORE_CACHE_ROOT);
    await coreRoot.removeEntry(String(slug).replace(/[^a-zA-Z0-9._-]/g, '_'), { recursive: true });
  } catch {
    // ignore if absent
  }
}

export async function deletePartialOfflineDownload(slug) {
  if (!isOpfsSupported() || !slug) return;
  const opfsDirName = `online_${String(slug).replace(/[^a-zA-Z0-9._-]/g, '_')}`;
  await deleteOpfsGame(opfsDirName).catch(() => {});
}

async function probeRemoteFileSize(url, fetchFn) {
  try {
    const head = await fetchFn(url, { method: 'HEAD', mode: 'cors' });
    if (head && head.ok) {
      const cl = Number(head.headers?.get?.('content-length') || 0);
      if (cl > 0) return cl;
    }
  } catch {
    // fall through to 1-byte Range probe
  }
  try {
    const res = await fetchFn(url, { method: 'GET', mode: 'cors', headers: { Range: 'bytes=0-0' } });
    if (res && (res.status === 206 || res.status === 200)) {
      res.body?.cancel?.().catch(() => {});
      const cr = res.headers?.get?.('content-range') || '';
      const m = /\/(\d+)$/.exec(cr);
      if (m) return Number(m[1]);
      const cl = Number(res.headers?.get?.('content-length') || 0);
      if (cl > 0) return cl;
    }
  } catch {
    // ignore
  }
  return 0;
}

/**
 * Install or mount a `.zip` online Mod / CN patch for a game.
 * - If all entries are Method 0 STORE (e.g. Rance 10 `bfyy-0.62-full.zip` 3.51 GiB),
 *   inspects Central Directory + LFHs via HTTP Range and returns a zero-extract
 *   `remote-store` overlay descriptor (0 MB disk, <2s install!).
 * - If entries use Deflate, streams each entry through `DecompressionStream` directly
 *   into a unique staging OPFS subdir with O(1) RAM so failures never corrupt active overlays.
 */
export async function installOnlineZipModOverlay({
  gameRecordId,
  release,
  chunkStore = null,
  fetchFn = globalThis.fetch?.bind(globalThis),
  onProgress = null,
  signal = null,
} = {}) {
  if (!release?.webSupported || !release?.url) {
    throw new Error('Only .zip releases are supported in Web Player');
  }
  const store = chunkStore || getSharedRemoteChunkStore();
  let effectiveSize = Number(release.size || 0);
  if (effectiveSize <= 0) {
    effectiveSize = await probeRemoteFileSize(release.url, fetchFn);
  }
  if (effectiveSize <= 0) {
    throw new Error(`Unable to determine size for ${release.fileName}`);
  }
  const remoteZip = createRemoteRangeFile({
    url: release.url,
    size: effectiveSize,
    name: release.fileName,
    sha256: release.sha256,
    chunkSize: DEFAULT_REMOTE_CHUNK_SIZE,
    chunkStore: store,
    fetchFn,
  });

  onProgress?.({ phase: 'inspect', done: 0, total: effectiveSize || 1 });
  const layout = await inspectRemoteZipLayout(remoteZip);
  if (signal?.aborted) throw new DOMException('Aborted', 'AbortError');
  if (!layout.entries.length) {
    throw new Error('Mod ZIP archive contains no valid files');
  }

  // Zero-extract streaming fast path for 100% Method 0 STORE archives!
  if (layout.allStored) {
    return {
      mode: 'remote-store',
      version: release.version,
      group: release.group,
      fileName: release.fileName,
      url: release.url,
      size: effectiveSize,
      sha256: release.sha256,
      entryCount: layout.entries.length,
      entries: layout.entries.map((e) => ({
        path: e.path,
        dataOffset: e.dataOffset,
        size: e.size,
      })),
    };
  }

  // Deflate `.zip`: stage extraction into a unique OPFS subdir so any failure
  // preserves the previously active overlay intact until the caller commits.
  if (!isOpfsSupported()) {
    throw new Error('OPFS storage is required to extract compressed Mod/Patch ZIP archives');
  }
  const totalUncompressed = layout.entries.reduce((acc, e) => acc + (e.size || 0), 0);
  const headroom = await checkStorageHeadroom(totalUncompressed);
  if (!headroom.ok) {
    const err = new Error(`Insufficient browser storage space for ${release.fileName}`);
    err.code = 'STORAGE_QUOTA_LOW';
    err.requiredBytes = totalUncompressed;
    err.freeBytes = headroom.freeBytes;
    throw err;
  }

  await requestPersistentStorage();
  const opfsSubDir = `mod_${Date.now().toString(36)}_${Math.random().toString(36).slice(2, 6)}`;
  const modDir = await getOpfsOverlayDir(gameRecordId, opfsSubDir, true);

  let doneBytes = 0;
  let count = 0;
  try {
    for (const item of layout.entries) {
      if (signal?.aborted) {
        throw new DOMException('Aborted', 'AbortError');
      }
      const stream = await item.rawEntry.openStream();
      await writeFileToOpfs(modDir, item.path, stream);
      doneBytes += item.size || 0;
      count += 1;
      onProgress?.({
        phase: 'extract',
        done: doneBytes,
        total: Math.max(1, totalUncompressed),
        count,
        totalFiles: layout.entries.length,
        currentFile: item.path,
      });
    }
  } catch (err) {
    await removeOpfsOverlaySubDir(gameRecordId, opfsSubDir);
    throw err;
  }

  return {
    mode: 'opfs',
    opfsSubDir,
    version: release.version,
    group: release.group,
    fileName: release.fileName,
    url: release.url,
    size: effectiveSize,
    sha256: release.sha256,
    entryCount: count,
    extractedBytes: doneBytes,
  };
}

/**
 * Case-insensitively merge active virtual overlays (Mod/CN-Patch + Uncensored CG)
 * on top of a game's base `fileMap` before mounting into `LAZYFS`, preserving
 * existing directory-segment casing on case-sensitive Emscripten MEMFS.
 */
export async function applyVirtualOverlays(
  game,
  baseFileMap,
  { chunkStore = null, fetchFn = globalThis.fetch?.bind(globalThis), onNetworkActivity = null } = {},
) {
  const overlays = game?.onlineOverlays;
  if (!overlays || (!overlays.mod && !overlays.uncensored?.enabled)) {
    return baseFileMap;
  }

  const merged = new Map(baseFileMap);
  const lowerKeyIndex = new Map();
  const dirCaseMap = new Map(); // lower dir path -> original cased dir path

  const indexDirSegments = (relPath) => {
    const segs = relPath.split('/');
    segs.pop();
    let cur = '';
    for (const seg of segs) {
      cur = cur ? `${cur}/${seg}` : seg;
      const low = cur.toLowerCase();
      if (!dirCaseMap.has(low)) dirCaseMap.set(low, cur);
    }
  };

  for (const k of merged.keys()) {
    lowerKeyIndex.set(k.toLowerCase(), k);
    indexDirSegments(k);
  }

  const normalizeDirCasing = (relPath) => {
    const segs = relPath.split('/');
    const fileName = segs.pop();
    if (segs.length === 0) return fileName;
    let built = '';
    for (const seg of segs) {
      const candidate = built ? `${built}/${seg}` : seg;
      const canonical = dirCaseMap.get(candidate.toLowerCase());
      built = canonical || candidate;
      if (!canonical) dirCaseMap.set(candidate.toLowerCase(), built);
    }
    return `${built}/${fileName}`;
  };

  const putOverlayEntry = (relPath, fileObj) => {
    const rawNorm = sanitizeZipPath(relPath);
    if (!rawNorm) return;
    const norm = normalizeDirCasing(rawNorm);
    const existing = lowerKeyIndex.get(norm.toLowerCase());
    if (existing && existing !== norm) {
      merged.delete(existing);
    }
    merged.set(norm, fileObj);
    lowerKeyIndex.set(norm.toLowerCase(), norm);
  };

  const store = chunkStore || getSharedRemoteChunkStore();

  // 1. Mod / CN Patch overlay
  if (overlays.mod) {
    const mod = overlays.mod;
    if (mod.mode === 'remote-store' && Array.isArray(mod.entries) && mod.url) {
      const parentRange = createRemoteRangeFile({
        url: mod.url,
        size: mod.size,
        name: mod.fileName,
        sha256: mod.sha256,
        chunkSize: DEFAULT_REMOTE_CHUNK_SIZE,
        chunkStore: store,
        fetchFn,
        onNetworkActivity,
      });
      for (const entry of mod.entries) {
        const sub = createRemoteSubRangeFile(parentRange, entry.dataOffset, entry.size, entry.path);
        putOverlayEntry(entry.path, sub);
      }
    } else if (mod.mode === 'opfs' && isOpfsSupported()) {
      try {
        const modDir = await getOpfsOverlayDir(game.id, mod.opfsSubDir || 'mod', false);
        const files = await collectOpfsDirFiles(modDir);
        for (const [rel, file] of files.entries()) {
          putOverlayEntry(rel, file);
        }
      } catch {
        // ignore missing OPFS overlay
      }
    }
  }

  // 2. Uncensored CG overlay (highest priority)
  if (overlays.uncensored?.enabled && overlays.uncensored.url && overlays.uncensored.fileName) {
    const unc = overlays.uncensored;
    const rangeFile = createRemoteRangeFile({
      url: unc.url,
      size: unc.size,
      name: unc.fileName,
      sha256: unc.sha256,
      chunkSize: DEFAULT_REMOTE_CHUNK_SIZE,
      chunkStore: store,
      fetchFn,
      onNetworkActivity,
    });
    putOverlayEntry(unc.fileName, rangeFile);
  }

  return merged;
}

/**
 * Re-resolve exact activeIni / codeFile / xsystem35Gr after virtual overlays merge
 * (handles mods/CN-patches adding AsraTest.ini, AliceStart.CHS, AliceStart2.ini,
 * DaiSengoku.ain, or changing filename casing on case-sensitive Emscripten MEMFS).
 */
export async function resolveLaunchTargetAfterOverlays(game, fileMap) {
  if (!game || !fileMap || fileMap.size === 0) return game;
  const topFiles = new Map(); // lower filename -> exact filename
  for (const relPath of fileMap.keys()) {
    if (!relPath.includes('/')) {
      topFiles.set(relPath.toLowerCase(), relPath);
    }
  }

  if (game.engine === 'xsystem4') {
    // 1. Check mod-specific launch targets matching desktop OverlayManager.cs
    const gid = normalizeCatalogGameId(game.catalogGameId);
    let nextIni = game.activeIni || null;
    let nextCode = game.codeFile || '';

    // Check if an overlay changed casing of existing activeIni / codeFile
    if (nextIni && topFiles.has(nextIni.toLowerCase())) {
      nextIni = topFiles.get(nextIni.toLowerCase());
    }
    if (nextCode && topFiles.has(nextCode.toLowerCase())) {
      nextCode = topFiles.get(nextCode.toLowerCase());
    }

    const hasSystem4CodeName = async (iniName) => {
      if (!iniName || !fileMap.has(iniName)) return false;
      try {
        const src = fileMap.get(iniName);
        let raw = null;
        if (src instanceof Uint8Array) {
          raw = src;
        } else if (src && typeof src.arrayBuffer === 'function') {
          raw = new Uint8Array(await src.arrayBuffer());
        }
        if (!raw || raw.byteLength === 0 || raw.byteLength > 1024 * 1024) return false;
        const parsed = parseIniBytes(raw, { preferGbk: iniName.toLowerCase() === 'alicestart.chs' });
        return Boolean(sanitizeZipPath(String(parsed.get('codename') || '')));
      } catch {
        return false;
      }
    };

    const hasValidAsraTestIni = topFiles.has('asratest.ini')
      && await hasSystem4CodeName(topFiles.get('asratest.ini'));

    // Priority promotion for CN patches & mods (launch-config AsraTest.ini > AliceStart.CHS > AliceStart2.ini).
    // Ignore MOD runtime UID files (e.g. Rance 10 Ribuluo's `DKuid:...` AsraTest.ini) that lack CodeName=.
    if (hasValidAsraTestIni) {
      nextIni = topFiles.get('asratest.ini');
    } else if (topFiles.has('alicestart.chs') && topFiles.has('chs.tbl')) {
      nextIni = topFiles.get('alicestart.chs');
    } else if (topFiles.has('alicestart2.ini')) {
      nextIni = topFiles.get('alicestart2.ini');
    } else if (!nextIni) {
      if (topFiles.has('alicestart.ini')) nextIni = topFiles.get('alicestart.ini');
      else if (topFiles.has('system40.ini')) nextIni = topFiles.get('system40.ini');
    }

    if (gid === 'sengokurance' && topFiles.has('daisengoku.ain') && !hasValidAsraTestIni) {
      nextCode = topFiles.get('daisengoku.ain');
      if (nextIni && nextIni.toLowerCase() === 'alicestart.ini') {
        nextIni = null; // Launch DaiSengoku.ain directly if mod lacks AsraTest.ini
      }
    } else if (nextIni && fileMap.has(nextIni)) {
      // Refresh CodeName from the active INI (mods/CN patches often redirect CodeName to a new .ain/.chs)
      try {
        const iniSource = fileMap.get(nextIni);
        let rawBytes = null;
        if (iniSource instanceof Uint8Array) {
          rawBytes = iniSource;
        } else if (iniSource && typeof iniSource.arrayBuffer === 'function') {
          rawBytes = new Uint8Array(await iniSource.arrayBuffer());
        }
        if (rawBytes && rawBytes.byteLength > 0 && rawBytes.byteLength <= 1024 * 1024) {
          const parsed = parseIniBytes(rawBytes, { preferGbk: nextIni.toLowerCase() === 'alicestart.chs' });
          const codeName = sanitizeZipPath(String(parsed.get('codename') || ''));
          if (codeName) {
            const matchedExact = topFiles.get(codeName.toLowerCase());
            if (matchedExact) {
              nextCode = matchedExact;
            } else {
              for (const rel of fileMap.keys()) {
                if (rel.toLowerCase() === codeName.toLowerCase()) {
                  nextCode = rel;
                  break;
                }
              }
            }
          }
        }
      } catch {
        // Keep existing codeFile if INI cannot be read
      }
    }

    return { ...game, activeIni: nextIni, codeFile: nextCode };
  }

  if (game.engine === 'xsystem35') {
    let nextGr = game.xsystem35Gr || null;
    if (nextGr && topFiles.has(nextGr.toLowerCase())) {
      nextGr = topFiles.get(nextGr.toLowerCase());
    } else if (!nextGr && topFiles.has('xsystem35.gr')) {
      nextGr = topFiles.get('xsystem35.gr');
    }
    return { ...game, xsystem35Gr: nextGr };
  }

  return game;
}

async function collectOpfsDirFiles(dirHandle, prefix = '', out = new Map()) {
  for await (const [name, handle] of dirHandle.entries()) {
    const rel = prefix ? `${prefix}/${name}` : name;
    if (handle.kind === 'directory') {
      await collectOpfsDirFiles(handle, rel, out);
    } else if (handle.kind === 'file') {
      out.set(rel, await handle.getFile());
    }
  }
  return out;
}

/* ==========================================================================
   Phase 2: Online Game Manifest, Instant Streaming Play & Resumable Offline Download
   ========================================================================== */

export async function fetchGameManifest(
  slug,
  cdnBaseUrl = DEFAULT_CDN_BASE_URL,
  fetchFn = globalThis.fetch?.bind(globalThis),
  signal = null,
) {
  const base = normalizeCdnBaseUrl(cdnBaseUrl);
  const url = `${base}/${encodeURIComponent(slug)}/manifest.json`;
  const res = await fetchFn(url, { mode: 'cors', signal });
  if (!res || !res.ok) {
    throw new Error(`Game manifest HTTP ${res?.status || 'ERR'} (${slug})`);
  }
  const doc = await res.json();
  const rawFiles = Array.isArray(doc?.files) ? doc.files : [];
  const files = [];
  let totalBytes = 0;
  for (const f of rawFiles) {
    const path = sanitizeZipPath(f?.path || '');
    const key = String(f?.key || '').trim();
    const size = Number(f?.size || 0);
    const sha256 = String(f?.sha256 || '').trim().toLowerCase();
    if (!path || !isSafeRemoteKey(key) || size < 0) continue;
    totalBytes += size;
    files.push({
      path,
      key,
      size,
      sha256: isValidSha256(sha256) ? sha256 : '',
      extract: Boolean(f?.extract),
      url: buildPayloadUrl(base, slug, key),
    });
  }
  if (files.length === 0) {
    throw new Error(`Empty manifest for ${slug}`);
  }
  return {
    slug,
    gameName: String(doc?.gameName || slug),
    baseName: String(doc?.baseName || slug),
    totalBytes,
    files,
  };
}

function shouldPreloadCoreFile(entry, looseAudioBudget) {
  if (entry.extract) return false;
  if (AIN_PRELOAD_RE.test(entry.path) && entry.size <= AIN_PRELOAD_MAX_BYTES) return true;
  if (FONT_PRELOAD_RE.test(entry.path) && entry.size <= FONT_PRELOAD_MAX_BYTES) return true;
  if (LOOSE_AUDIO_RE.test(entry.path)) {
    // Preload small SE/jingles (<=1 MiB, up to 16 MiB total); large MP3/OGG BGM tracks
    // stream on demand via audio_bridge.js's LAZYFS direct read instead of stalling boot.
    if (entry.size <= LOOSE_AUDIO_PRELOAD_FILE_MAX && looseAudioBudget.used + entry.size <= LOOSE_AUDIO_PRELOAD_TOTAL_MAX) {
      looseAudioBudget.used += entry.size;
      return true;
    }
    return false;
  }
  if (entry.size <= CORE_PRELOAD_MAX_BYTES && CORE_CONFIG_RE.test(entry.path)) return true;
  if (entry.size <= 512 * 1024) return true; // Tiny metadata/script files
  return false;
}

export function createStreamingLibraryRecord(catalogEntry, uiLang = 'zh') {
  const title = catalogEntry.titles?.[uiLang] || catalogEntry.titles?.zh || catalogEntry.titles?.en || catalogEntry.id;
  const saveKey = deriveSaveKey(catalogEntry.engine, catalogEntry.defaultDir || catalogEntry.id);
  return {
    id: `online:${catalogEntry.id}`,
    gameId: catalogEntry.id,
    catalogGameId: catalogEntry.id,
    catalogSlug: catalogEntry.slug || catalogEntry.id,
    title,
    engine: catalogEntry.engine,
    codeFile: catalogEntry.ain || '',
    activeIni: null,
    xsystem35Gr: null,
    rootPrefix: '',
    saveKey,
    sourceType: 'online-stream',
    sourceName: catalogEntry.defaultDir || catalogEntry.id,
    totalBytes: catalogEntry.sizeBytes || 0,
    fileCount: 0,
    addedAt: Date.now(),
    lastPlayedAt: 0,
    encoding: 'auto',
    onlineOverlays: {},
  };
}

function createLinkedAbortController(parentSignal) {
  const ctrl = new AbortController();
  const onParentAbort = () => ctrl.abort();
  if (parentSignal) {
    if (parentSignal.aborted) {
      ctrl.abort();
    } else {
      parentSignal.addEventListener('abort', onParentAbort, { once: true });
    }
  }
  return {
    controller: ctrl,
    signal: ctrl.signal,
    cleanup() {
      parentSignal?.removeEventListener?.('abort', onParentAbort);
    },
  };
}

async function removeOpfsFileAtPath(dirHandle, relPath) {
  try {
    const segs = sanitizeZipPath(relPath).split('/').filter(Boolean);
    if (segs.length === 0) return;
    const fileName = segs.pop();
    let cur = dirHandle;
    for (const s of segs) {
      cur = await cur.getDirectoryHandle(s);
    }
    await cur.removeEntry(fileName);
  } catch {
    // ignore if absent
  }
}

export async function buildDetectEntries(fileMap) {
  const detectEntries = [];
  for (const [relPath, fileObj] of fileMap.entries()) {
    const entry = { path: relPath, size: fileObj.size || 0 };
    if (!fileObj.isRemoteRangeFile) {
      if (SYS3_HEADER_DAT_RE.test(relPath) && typeof fileObj.slice === 'function') {
        try {
          entry.bytes = new Uint8Array(await fileObj.slice(0, 4).arrayBuffer());
        } catch {
          // ignore
        }
      } else if (entry.size <= 512 * 1024 || /\.ini$/i.test(relPath)) {
        entry.readBytes = async (maxBytes = 256 * 1024) => {
          const buf =
            typeof fileObj.slice === 'function'
              ? await fileObj.slice(0, maxBytes).arrayBuffer()
              : await fileObj.arrayBuffer();
          const bytes = new Uint8Array(buf);
          return bytes.byteLength > maxBytes ? bytes.subarray(0, maxBytes) : bytes;
        };
      }
    }
    detectEntries.push(entry);
  }
  return detectEntries;
}

/**
 * Resolve a streaming online game into a ready-to-mount `fileMap` (core `.ain`/`.ini`/small
 * assets preloaded into OPFS/RAM; multi-GB `.afa`/`.ald`/`.apeg`/BGM backed by
 * `RemoteRangeFile` + persistent OPFS chunk cache).
 */
export async function resolveOnlineStreamingFiles(
  game,
  {
    cdnBaseUrl = DEFAULT_CDN_BASE_URL,
    chunkStore = null,
    fetchFn = globalThis.fetch?.bind(globalThis),
    onProgress = null,
    onNetworkActivity = null,
    signal = null,
  } = {},
) {
  const slug = game.catalogSlug || game.catalogGameId;
  if (!slug) throw new Error('Missing catalog slug for online streaming game');

  onProgress?.({ phase: 'manifest', done: 0, total: 1 });
  const manifest = await fetchGameManifest(slug, cdnBaseUrl, fetchFn, signal);
  if (signal?.aborted) throw new DOMException('Aborted', 'AbortError');

  const store = chunkStore || getSharedRemoteChunkStore();
  let coreDir = null;
  if (isOpfsSupported()) {
    try {
      const root = await navigator.storage.getDirectory();
      const coreRoot = await root.getDirectoryHandle(OPFS_CORE_CACHE_ROOT, { create: true });
      coreDir = await coreRoot.getDirectoryHandle(slug.replace(/[^a-zA-Z0-9._-]/g, '_'), { create: true });
    } catch {
      coreDir = null;
    }
  }

  let fileMap = new Map();
  const coreQueue = [];
  const auxZips = [];
  const looseAudioBudget = { used: 0 };
  let coreTotalBytes = 0;

  for (const entry of manifest.files) {
    if (entry.extract) {
      if (MANUAL_ZIP_RE.test(entry.path.split('/').pop() || '')) continue; // Skip HTML Manual.zip
      auxZips.push(entry);
      continue;
    }
    if (shouldPreloadCoreFile(entry, looseAudioBudget)) {
      coreQueue.push(entry);
      coreTotalBytes += entry.size;
    } else {
      const isMovie = MOVIE_RE.test(entry.path);
      fileMap.set(
        entry.path,
        createRemoteRangeFile({
          url: entry.url,
          size: entry.size,
          name: entry.path,
          sha256: entry.sha256,
          chunkSize: isMovie ? MOVIE_REMOTE_CHUNK_SIZE : DEFAULT_REMOTE_CHUNK_SIZE,
          chunkStore: store,
          fetchFn,
          onNetworkActivity,
        }),
      );
    }
  }

  // Preload core files in parallel (concurrency = 6) with linked abort on first failure
  const linked = createLinkedAbortController(signal);
  let coreDoneBytes = 0;
  let nextIdx = 0;
  let firstError = null;

  const worker = async () => {
    while (nextIdx < coreQueue.length && !firstError) {
      if (linked.signal.aborted) {
        if (!firstError) firstError = new DOMException('Aborted', 'AbortError');
        return;
      }
      const item = coreQueue[nextIdx++];
      try {
        let fileObj = null;
        if (coreDir) {
          try {
            const existing = await getOpfsFileAtPath(coreDir, item.path);
            if (await matchesManifest(existing, item, linked.signal)) {
              fileObj = existing;
            }
          } catch {
            if (linked.signal.aborted) throw new DOMException('Aborted', 'AbortError');
            // cache miss
          }
        }

        if (!fileObj) {
          const res = await fetchFn(item.url, { mode: 'cors', signal: linked.signal });
          if (!res || !res.ok) {
            throw new Error(`Failed loading core file ${item.path} (HTTP ${res?.status || 'ERR'})`);
          }
          const bytes = new Uint8Array(await res.arrayBuffer());
          if (item.size > 0 && bytes.byteLength !== item.size) {
            throw new Error(`Size mismatch for ${item.path} (${bytes.byteLength} != ${item.size})`);
          }
          if (item.sha256) {
            const actual = await sha256Hex(bytes);
            if (actual && actual !== item.sha256) {
              throw new Error(`SHA-256 mismatch for ${item.path}`);
            }
          }
          if (coreDir) {
            try {
              await writeFileToOpfs(coreDir, item.path, bytes);
              fileObj = await getOpfsFileAtPath(coreDir, item.path);
            } catch {
              fileObj = new Blob([bytes]);
            }
          } else {
            fileObj = new Blob([bytes]);
          }
        }

        fileMap.set(item.path, fileObj);
        coreDoneBytes += item.size;
        onProgress?.({
          phase: 'core',
          done: coreDoneBytes,
          total: Math.max(1, coreTotalBytes),
          currentFile: item.path,
        });
      } catch (err) {
        if (!firstError) {
          firstError = err;
          linked.controller.abort();
        }
        return;
      }
    }
  };

  try {
    await Promise.allSettled(Array.from({ length: Math.min(6, coreQueue.length) }, () => worker()));
    if (firstError) throw firstError;
  } finally {
    linked.cleanup();
  }

  // Extract small auxiliary ZIP entries (e.g. Data_MPD.zip, portraits.zip, Dungeon.zip, Data_NSPic.zip)
  for (const zipEntry of auxZips) {
    if (signal?.aborted) throw new DOMException('Aborted', 'AbortError');
    if (zipEntry.size > AUX_ZIP_MAX_EXTRACT_BYTES && !coreDir) {
      throw new Error(`${zipEntry.path} (${Math.round(zipEntry.size / 1048576)} MiB) requires OPFS offline download`);
    }
    const pathHash = fnv1a64Hex(zipEntry.path).slice(0, 8);
    const markerName = `_extracted_${pathHash}_${zipEntry.sha256.slice(0, 12) || zipEntry.size}.json`;
    let cachedList = null;
    if (coreDir) {
      try {
        const mf = await getOpfsFileAtPath(coreDir, markerName);
        if (mf) cachedList = JSON.parse(await mf.text());
      } catch {
        cachedList = null;
      }
    }
    if (Array.isArray(cachedList) && coreDir) {
      let cacheValid = true;
      const loaded = [];
      for (const rel of cachedList) {
        try {
          const f = await getOpfsFileAtPath(coreDir, rel);
          if (!f) {
            cacheValid = false;
            break;
          }
          loaded.push([rel, f]);
        } catch {
          cacheValid = false;
          break;
        }
      }
      if (cacheValid) {
        for (const [rel, f] of loaded) fileMap.set(rel, f);
        continue;
      }
      await removeOpfsFileAtPath(coreDir, markerName);
    }

    const remoteZip = createRemoteRangeFile({
      url: zipEntry.url,
      size: zipEntry.size,
      name: zipEntry.path,
      sha256: zipEntry.sha256,
      chunkSize: DEFAULT_REMOTE_CHUNK_SIZE,
      chunkStore: store,
      fetchFn,
      onNetworkActivity,
    });
    const { entries } = await openZip(remoteZip);
    const extractedPaths = [];
    for (const ze of entries) {
      if (signal?.aborted) throw new DOMException('Aborted', 'AbortError');
      const safeRel = sanitizeZipPath(ze.path);
      if (!safeRel || safeRel.startsWith('__MACOSX/')) continue;
      if (coreDir) {
        await writeFileToOpfs(coreDir, safeRel, await ze.openStream());
        const f = await getOpfsFileAtPath(coreDir, safeRel);
        if (f) fileMap.set(safeRel, f);
        extractedPaths.push(safeRel);
      } else {
        const bytes = await ze.extract();
        fileMap.set(safeRel, new Blob([bytes]));
      }
    }
    if (coreDir) {
      try {
        await writeFileToOpfs(coreDir, markerName, new TextEncoder().encode(JSON.stringify(extractedPaths)));
      } catch {
        // ignore marker write failure
      }
    }
  }

  // Run engine detection with explicit sourceName so every game gets its own distinct saveKey!
  const sourceName = game.sourceName || game.catalogGameId || slug;
  const detectEntries = await buildDetectEntries(fileMap);
  const detected = await detectGameFromFiles(detectEntries, { sourceName }).catch(() => null);

  // Strip detected.rootPrefix (if manifest/aux ZIP wrapped files under a subdir) so /game/* is always root
  if (detected?.rootPrefix) {
    const pfx = `${detected.rootPrefix}/`;
    const stripped = new Map();
    for (const [k, v] of fileMap.entries()) {
      if (k.startsWith(pfx)) stripped.set(k.slice(pfx.length), v);
    }
    if (stripped.size > 0) {
      fileMap = stripped;
    }
  }

  requestPersistentStorage().catch(() => {});
  return { fileMap, manifest, detected };
}

// File size alone cannot distinguish two releases. Use the browser's native
// digest for small files and bounded reads when resuming large offline archives.
async function matchesManifest(file, item, signal) {
  if (!file || file.size !== item.size || !item.sha256) return false;
  if (file.size <= 32 * 1024 * 1024) {
    return (await sha256Hex(await file.arrayBuffer())) === item.sha256;
  }
  const hash = createSha256Hasher();
  const chunk = 4 * 1024 * 1024;
  for (let offset = 0; offset < file.size; offset += chunk) {
    if (signal?.aborted) throw new DOMException('Aborted', 'AbortError');
    hash.update(new Uint8Array(await file.slice(offset, offset + chunk).arrayBuffer()));
  }
  return hash.digestHex() === item.sha256;
}

async function getOpfsFileAtPath(dirHandle, relPath) {
  const segs = sanitizeZipPath(relPath).split('/').filter(Boolean);
  if (segs.length === 0) return null;
  const fileName = segs.pop();
  let cur = dirHandle;
  for (const s of segs) {
    cur = await cur.getDirectoryHandle(s);
  }
  const fh = await cur.getFileHandle(fileName);
  return fh.getFile();
}

/**
 * Full resumable offline download of an online game directly into OPFS (`sourceType: 'opfs'`).
 */
export async function downloadOnlineGameOffline(
  catalogEntry,
  {
    cdnBaseUrl = DEFAULT_CDN_BASE_URL,
    uiLang = 'zh',
    fetchFn = globalThis.fetch?.bind(globalThis),
    onProgress = null,
    signal = null,
  } = {},
) {
  if (!isOpfsSupported()) {
    throw new Error('OPFS storage is not supported in this browser; use Instant Streaming instead');
  }

  const slug = catalogEntry.slug || catalogEntry.id;
  const manifest = await fetchGameManifest(slug, cdnBaseUrl, fetchFn, signal);
  if (signal?.aborted) throw new DOMException('Aborted', 'AbortError');

  const downloadFiles = manifest.files.filter(
    (f) => !(f.extract && MANUAL_ZIP_RE.test(f.path.split('/').pop() || '')),
  );
  const totalBytes = downloadFiles.reduce((acc, f) => acc + f.size, 0);

  const opfsDirName = `online_${slug.replace(/[^a-zA-Z0-9._-]/g, '_')}`;
  const gameDir = await getOpfsGameDir(opfsDirName, true);

  // Subtract already-downloaded files before quota pre-check so resumable downloads work cleanly
  const looseFiles = downloadFiles.filter((f) => !f.extract);
  const zipFiles = downloadFiles.filter((f) => f.extract);
  const alreadyHavePaths = new Set();
  let alreadyHaveBytes = 0;
  for (const item of looseFiles) {
    try {
      const existing = await getOpfsFileAtPath(gameDir, item.path);
      if (await matchesManifest(existing, item, signal)) {
        alreadyHavePaths.add(item.path);
        alreadyHaveBytes += item.size;
      }
    } catch {
      // not downloaded yet
    }
    if (signal?.aborted) throw new DOMException('Aborted', 'AbortError');
  }

  const remainingBytes = Math.max(0, totalBytes - alreadyHaveBytes);
  const headroom = await checkStorageHeadroom(remainingBytes);
  if (!headroom.ok) {
    const err = new Error('Insufficient browser storage space for full offline download');
    err.code = 'STORAGE_QUOTA_LOW';
    err.requiredBytes = remainingBytes;
    err.freeBytes = headroom.freeBytes;
    throw err;
  }

  await requestPersistentStorage();
  let wakeLock = null;
  try {
    if (typeof navigator !== 'undefined' && typeof navigator.wakeLock?.request === 'function') {
      wakeLock = await navigator.wakeLock.request('screen');
    }
  } catch {
    wakeLock = null;
  }

  let doneBytes = 0;
  let completedFiles = 0;
  const linked = createLinkedAbortController(signal);

  try {
    let nextIdx = 0;
    let firstError = null;
    const worker = async () => {
      while (nextIdx < looseFiles.length && !firstError) {
        if (linked.signal.aborted) {
          if (!firstError) firstError = new DOMException('Aborted', 'AbortError');
          return;
        }
        const item = looseFiles[nextIdx++];
        try {
          if (alreadyHavePaths.has(item.path)) {
            doneBytes += item.size;
            completedFiles += 1;
            onProgress?.({
              done: doneBytes,
              total: Math.max(1, totalBytes),
              filesDone: completedFiles,
              filesTotal: downloadFiles.length,
              currentFile: item.path,
            });
            continue;
          }

          const res = await fetchFn(item.url, { mode: 'cors', signal: linked.signal });
          if (!res || !res.ok) {
            throw new Error(`Download failed for ${item.path} (HTTP ${res?.status || 'ERR'})`);
          }

          if (item.size <= 32 * 1024 * 1024 || !res.body) {
            const bytes = new Uint8Array(await res.arrayBuffer());
            if (item.size > 0 && bytes.byteLength !== item.size) {
              throw new Error(`Size mismatch for ${item.path} (${bytes.byteLength} != ${item.size})`);
            }
            if (item.sha256) {
              const actual = await sha256Hex(bytes);
              if (actual && actual !== item.sha256) {
                throw new Error(`SHA-256 verification failed for ${item.path}`);
              }
            }
            await writeFileToOpfs(gameDir, item.path, bytes);
            doneBytes += bytes.byteLength;
          } else {
            // Stream large (>32 MiB) files directly to OPFS with O(1)-RAM incremental SHA-256 + exact byte verification
            const hasher = item.sha256 ? createSha256Hasher() : null;
            let fileReceived = 0;
            const reader = res.body.getReader();
            const progressStream = new ReadableStream({
              async pull(controller) {
                if (linked.signal.aborted) {
                  reader.cancel().catch(() => {});
                  controller.error(new DOMException('Aborted', 'AbortError'));
                  return;
                }
                const { value, done } = await reader.read();
                if (done) {
                  controller.close();
                  return;
                }
                if (value && value.byteLength > 0) {
                  const u8 = value instanceof Uint8Array ? value : new Uint8Array(value);
                  fileReceived += u8.byteLength;
                  doneBytes += u8.byteLength;
                  if (hasher) hasher.update(u8);
                  onProgress?.({
                    done: doneBytes,
                    total: Math.max(1, totalBytes),
                    filesDone: completedFiles,
                    filesTotal: downloadFiles.length,
                    currentFile: item.path,
                  });
                  controller.enqueue(u8);
                }
              },
              cancel() {
                reader.cancel().catch(() => {});
              },
            });
            try {
              await writeFileToOpfs(gameDir, item.path, progressStream);
              if (item.size > 0 && fileReceived !== item.size) {
                throw new Error(`Size mismatch for ${item.path} (${fileReceived} != ${item.size})`);
              }
              if (hasher && hasher.digestHex() !== item.sha256) {
                throw new Error(`SHA-256 verification failed for ${item.path}`);
              }
            } catch (streamErr) {
              await removeOpfsFileAtPath(gameDir, item.path);
              throw streamErr;
            }
          }

          completedFiles += 1;
          onProgress?.({
            done: doneBytes,
            total: Math.max(1, totalBytes),
            filesDone: completedFiles,
            filesTotal: downloadFiles.length,
            currentFile: item.path,
          });
        } catch (err) {
          if (!firstError) {
            firstError = err;
            linked.controller.abort();
          }
          return;
        }
      }
    };

    await Promise.allSettled(Array.from({ length: Math.min(4, looseFiles.length) }, () => worker()));
    if (firstError) throw firstError;

    // Extract auxiliary `.zip` entries via Range-backed openZip straight into OPFS
    for (const zf of zipFiles) {
      if (signal?.aborted) throw new DOMException('Aborted', 'AbortError');
      const remoteZip = createRemoteRangeFile({
        url: zf.url,
        size: zf.size,
        name: zf.path,
        sha256: zf.sha256,
        chunkSize: DEFAULT_REMOTE_CHUNK_SIZE,
        fetchFn,
      });
      const { entries } = await openZip(remoteZip);
      for (const ze of entries) {
        if (signal?.aborted) throw new DOMException('Aborted', 'AbortError');
        const safeRel = sanitizeZipPath(ze.path);
        if (!safeRel || safeRel.startsWith('__MACOSX/')) continue;
        await writeFileToOpfs(gameDir, safeRel, await ze.openStream());
      }
      doneBytes += zf.size;
      completedFiles += 1;
      onProgress?.({
        done: doneBytes,
        total: Math.max(1, totalBytes),
        filesDone: completedFiles,
        filesTotal: downloadFiles.length,
        currentFile: zf.path,
      });
    }

    // Detect engine/activeIni/codeFile/xsystem35Gr/saveKey with explicit sourceName
    const sourceName = catalogEntry.defaultDir || catalogEntry.id;
    const opfsFiles = await listOpfsGameFiles(opfsDirName);
    const detectEntries = await buildDetectEntries(opfsFiles);
    const detected = await detectGameFromFiles(detectEntries, { sourceName }).catch(() => null);
    const title =
      catalogEntry.titles?.[uiLang] ||
      catalogEntry.titles?.zh ||
      detected?.title ||
      catalogEntry.id;

    return {
      id: `online:${catalogEntry.id}`,
      gameId: catalogEntry.id,
      catalogGameId: catalogEntry.id,
      catalogSlug: slug,
      title,
      engine: detected?.engine || catalogEntry.engine,
      codeFile: detected?.codeFile || catalogEntry.ain || '',
      activeIni: detected?.activeIni || null,
      xsystem35Gr: detected?.xsystem35Gr || null,
      rootPrefix: detected?.rootPrefix || '',
      saveKey: detected?.saveKey || deriveSaveKey(catalogEntry.engine, sourceName),
      sourceType: 'opfs',
      opfsDirName,
      sourceName,
      totalBytes,
      fileCount: opfsFiles.size,
      addedAt: Date.now(),
      lastPlayedAt: 0,
      encoding: 'auto',
      onlineOverlays: {},
    };
  } finally {
    linked.cleanup();
    if (wakeLock && typeof wakeLock.release === 'function') {
      wakeLock.release().catch(() => {});
    }
  }
}

/* ==========================================================================
   Streaming Preloader (Boot Archive Header Warmup + Idle Background Prefetch)
   ========================================================================== */

const ARCHIVE_HEADER_RE = /\.(?:afa|ald|alk|aar|dlf|dat|ex|ain|bgi)$/i;
const HIGH_PRIORITY_ARCHIVE_RE = /(?:^|\/)(?:[^/]*(?:flat|data|ui|sys|script|font|ba|sa|ga|da|adisk|gdisk|agame|ex|ain)[^/]*)\.(?:afa|ald|alk|aar|dlf|dat)$/i;
const AUDIO_ARCHIVE_RE = /(?:^|\/)(?:[^/]*(?:bgm|sound|se|mus|wa|ma|audio)[^/]*)\.(?:afa|ald|alk|aar|dlf|dat)$|\.(?:ogg|mp3|wav|opus|flac|mid|midi|m4a)$/i;
const MAX_AFA_TOC_WARM_BYTES = 2 * 1024 * 1024;
const DEFAULT_HEADER_WARM_BUDGET_BYTES = 12 * 1024 * 1024;

/**
 * Parse the end byte offset of the compressed INFO table from a 44-byte `.afa` v1/v2 header.
 * Returns 0 if the bytes are not an AFAH/AlicArch/INFO header.
 */
export function parseAfaTocEndOffset(headerBytes) {
  if (!(headerBytes instanceof Uint8Array) || headerBytes.byteLength < 36) return 0;
  // "AFAH" at 0..3, header_len == 0x1c at 4..7, "AlicArch" at 8..15, "INFO" at 28..31
  if (
    headerBytes[0] !== 0x41 ||
    headerBytes[1] !== 0x46 ||
    headerBytes[2] !== 0x41 ||
    headerBytes[3] !== 0x48
  ) {
    return 0;
  }
  const view = new DataView(headerBytes.buffer, headerBytes.byteOffset, headerBytes.byteLength);
  if (view.getUint32(4, true) !== 0x1c) return 0;
  if (
    headerBytes[8] !== 0x41 ||
    headerBytes[9] !== 0x6c ||
    headerBytes[10] !== 0x69 ||
    headerBytes[11] !== 0x63 ||
    headerBytes[12] !== 0x41 ||
    headerBytes[13] !== 0x72 ||
    headerBytes[14] !== 0x63 ||
    headerBytes[15] !== 0x68
  ) {
    return 0;
  }
  if (
    headerBytes[28] !== 0x49 ||
    headerBytes[29] !== 0x4e ||
    headerBytes[30] !== 0x46 ||
    headerBytes[31] !== 0x4f
  ) {
    return 0;
  }
  const infoSize = view.getUint32(32, true);
  if (infoSize < 16 || infoSize > 32 * 1024 * 1024) return 0;
  return 28 + infoSize;
}

function classifyRemotePreloadPriority(relPath, size) {
  const pathStr = String(relPath || '');
  if (MOVIE_RE.test(pathStr)) return 3;
  if (HIGH_PRIORITY_ARCHIVE_RE.test(pathStr) || (ARCHIVE_HEADER_RE.test(pathStr) && size <= 32 * 1024 * 1024)) {
    return 0;
  }
  if (AUDIO_ARCHIVE_RE.test(pathStr)) return 1;
  return 2;
}

function assembleSubRangeChunk(parentInfo, parentOutcomes) {
  const { parentStart, expectedLen, descriptors } = parentInfo;
  if (expectedLen <= 0 || descriptors.length !== parentOutcomes.length) return null;
  const out = new Uint8Array(expectedLen);
  let dst = 0;
  for (let i = 0; i < descriptors.length; i++) {
    const d = descriptors[i];
    const outcome = parentOutcomes[i];
    if (!outcome || !outcome.ok || !(outcome.bytes instanceof Uint8Array)) return null;
    const copyFrom = Math.max(0, parentStart - d.start);
    const copyTo = Math.min(outcome.bytes.byteLength, parentStart + expectedLen - d.start);
    if (copyTo > copyFrom) {
      out.set(outcome.bytes.subarray(copyFrom, copyTo), dst);
      dst += copyTo - copyFrom;
    }
  }
  return dst === expectedLen ? out : null;
}

/**
 * Warm chunk 0 (and full `.afa` INFO index tables up to 2 MiB) of all mounted RemoteRangeFile
 * archives in parallel during engine boot so archive_open() hits local OPFS/RAM cache immediately.
 * When `preloadPool` is provided, all header & TOC fetches execute off-thread on Web Workers.
 */
export async function preloadStreamingArchiveHeaders(
  fileMap,
  {
    mode = DEFAULT_STREAM_PRELOAD_MODE,
    signal = null,
    concurrency = 4,
    maxBytes = DEFAULT_HEADER_WARM_BUDGET_BYTES,
    preloadPool = null,
    promoteToRam = null,
    onProgress = null,
  } = {},
) {
  const normalizedMode = normalizeStreamPreloadMode(mode);
  if (normalizedMode === 'off' || !fileMap || signal?.aborted) {
    return { filesWarmed: 0, bytesFetched: 0, chunksFromCache: 0 };
  }

  const candidates = [];
  for (const [relPath, fileObj] of fileMap.entries()) {
    if (!fileObj?.isRemoteRangeFile || !(fileObj.size > 0)) continue;
    if (MOVIE_RE.test(relPath) && normalizedMode !== 'aggressive') continue;
    if (ARCHIVE_HEADER_RE.test(relPath) || AUDIO_ARCHIVE_RE.test(relPath)) {
      candidates.push({
        relPath,
        fileObj,
        priority: classifyRemotePreloadPriority(relPath, fileObj.size),
      });
    }
  }
  candidates.sort((a, b) => a.priority - b.priority || a.fileObj.size - b.fileObj.size);

  const budget = Math.max(0, Number(maxBytes) || DEFAULT_HEADER_WARM_BUDGET_BYTES);
  let bytesUsed = 0;
  let bytesFetched = 0;
  let filesWarmed = 0;
  let chunksFromCache = 0;
  let cursor = 0;

  async function warmChunkViaPool(fileObj, chunkIdx, { needBytes = false } = {}) {
    if (!preloadPool || signal?.aborted) return null;
    if (fileObj.isRemoteSubRangeFile && typeof fileObj.getParentChunkDescriptors === 'function') {
      const parentInfo = fileObj.getParentChunkDescriptors(chunkIdx, fileObj.chunkSize || DEFAULT_REMOTE_CHUNK_SIZE);
      if (!parentInfo) return null;
      const outcomes = await Promise.all(
        parentInfo.descriptors.map((d) =>
          preloadPool.enqueueHot({
            ...d,
            transferBytes: needBytes || Boolean(promoteToRam),
            checkOpfsFirst: true,
            fallbackFn: ({ signal: s, bypassExternalPool }) =>
              fileObj.parentRangeFile.prefetchChunk(d.chunkIdx, { signal: s, bypassExternalPool }),
          }),
        ),
      );
      if (signal?.aborted) return null;
      let fetched = 0;
      let fromCache = 0;
      for (const o of outcomes) {
        if (!o?.ok) continue;
        if (o.fromCache) fromCache += 1;
        else fetched += o.size || 0;
      }
      const assembled = needBytes || promoteToRam ? assembleSubRangeChunk(parentInfo, outcomes) : null;
      if (assembled && promoteToRam) {
        try {
          promoteToRam(fileObj, chunkIdx, assembled);
        } catch {
          // ignore
        }
      }
      return { ok: outcomes.every((o) => o?.ok), bytes: assembled, bytesFetched: fetched, chunksFromCache: fromCache };
    }
    if (typeof fileObj.getChunkDescriptor === 'function') {
      const desc = fileObj.getChunkDescriptor(chunkIdx);
      if (!desc) return null;
      const outcome = await preloadPool.enqueueHot({
        ...desc,
        transferBytes: needBytes || Boolean(promoteToRam),
        checkOpfsFirst: true,
        fallbackFn: ({ signal: s, bypassExternalPool }) =>
          fileObj.prefetchChunk(chunkIdx, { signal: s, bypassExternalPool }),
      });
      if (!outcome?.ok || signal?.aborted) {
        return { ok: false, bytes: null, bytesFetched: 0, chunksFromCache: 0 };
      }
      if (outcome.bytes && promoteToRam) {
        try {
          promoteToRam(fileObj, chunkIdx, outcome.bytes);
        } catch {
          // ignore
        }
      }
      return {
        ok: true,
        bytes: outcome.bytes || null,
        bytesFetched: outcome.fromCache ? 0 : outcome.size || 0,
        chunksFromCache: outcome.fromCache ? 1 : 0,
      };
    }
    return null;
  }

  const effectiveConcurrency = preloadPool
    ? Math.max(Number(concurrency) || 4, preloadPool.getWorkerCount?.() || 4)
    : Number(concurrency) || 4;
  const workerCount = Math.max(1, Math.min(effectiveConcurrency, candidates.length));
  await Promise.all(
    Array.from({ length: workerCount }, async () => {
      while (!signal?.aborted && cursor < candidates.length && bytesUsed < budget) {
        const { relPath, fileObj } = candidates[cursor++];
        const cSize = fileObj.chunkSize || DEFAULT_REMOTE_CHUNK_SIZE;
        const firstEnd = Math.min(fileObj.size, cSize);
        if (bytesUsed + firstEnd > budget && filesWarmed > 0) break;
        bytesUsed += firstEnd;
        try {
          let tocEnd = 0;
          const isAfa = /\.afa$/i.test(relPath);
          const poolRes = preloadPool ? await warmChunkViaPool(fileObj, 0, { needBytes: isAfa }) : null;
          if (poolRes) {
            if (poolRes.ok) {
              filesWarmed += 1;
              bytesFetched += poolRes.bytesFetched;
              chunksFromCache += poolRes.chunksFromCache;
              if (isAfa && poolRes.bytes) {
                tocEnd = Math.min(fileObj.size, MAX_AFA_TOC_WARM_BYTES, parseAfaTocEndOffset(poolRes.bytes));
              }
            }
          } else if (isAfa && typeof fileObj.slice === 'function') {
            // Read 44-byte header at background priority: populates chunk 0 AND exposes INFO TOC size
            const beforePrefetched = fileObj.getPrefetchedBytes?.() || 0;
            const hdrBuf = await fileObj.slice(0, Math.min(44, fileObj.size), { background: true, signal }).arrayBuffer();
            tocEnd = Math.min(fileObj.size, MAX_AFA_TOC_WARM_BYTES, parseAfaTocEndOffset(new Uint8Array(hdrBuf)));
            filesWarmed += 1;
            const fetchedDelta = Math.max(0, (fileObj.getPrefetchedBytes?.() || 0) - beforePrefetched);
            if (fetchedDelta > 0) {
              bytesFetched += fetchedDelta;
            } else {
              chunksFromCache += 1;
            }
          } else if (typeof fileObj.prefetchRange === 'function') {
            const res = await fileObj.prefetchRange(0, firstEnd, { signal, concurrency: 1 });
            filesWarmed += 1;
            bytesFetched += res.bytesFetched || 0;
            chunksFromCache += res.chunksFromCache || 0;
          }
          if (tocEnd > firstEnd && !signal?.aborted) {
            const extraCap = Math.min(tocEnd, firstEnd + Math.max(0, budget - bytesUsed));
            if (extraCap > firstEnd) {
              bytesUsed += extraCap - firstEnd;
              if (preloadPool) {
                const firstTocChunk = Math.floor(firstEnd / cSize);
                const lastTocChunk = Math.floor((extraCap - 1) / cSize);
                let nextTocChunk = firstTocChunk;
                const tocConcurrency = Math.min(2, lastTocChunk - firstTocChunk + 1);
                await Promise.all(
                  Array.from({ length: tocConcurrency }, async () => {
                    while (!signal?.aborted && nextTocChunk <= lastTocChunk) {
                      const idx = nextTocChunk++;
                      const r = await warmChunkViaPool(fileObj, idx, { needBytes: false });
                      if (!r) continue;
                      bytesFetched += r.bytesFetched || 0;
                      chunksFromCache += r.chunksFromCache || 0;
                    }
                  }),
                );
              } else if (typeof fileObj.prefetchRange === 'function') {
                const tocRes = await fileObj.prefetchRange(firstEnd, extraCap, { signal, concurrency: 2 });
                bytesFetched += tocRes.bytesFetched || 0;
                chunksFromCache += tocRes.chunksFromCache || 0;
              }
            }
          }
          onProgress?.({
            phase: 'headers',
            filesWarmed,
            filesTotal: candidates.length,
            bytesFetched,
          });
        } catch (err) {
          if (err?.name === 'AbortError' || signal?.aborted) return;
          // Non-fatal speculative warmup failure
        }
      }
    }),
  );

  return { filesWarmed, bytesFetched, chunksFromCache };
}

/**
 * Multi-threaded streaming preloader backed by Dedicated Web Workers (`preload_pool.js`):
 *   - In-game predictive HOT lookahead (`notifyAccess`): warms sequential streams AND random
 *     archive jump neighborhoods directly into LAZYFS RAM cache for 0-stall synchronous reads.
 *   - Idle background archive warmup (`start`): writes prioritized archive chunks directly to
 *     OPFS off the main thread while yielding instantaneously to foreground demand reads and
 *     hidden tabs.
 */
export function createStreamingPreloader(
  fileMap,
  {
    mode = DEFAULT_STREAM_PRELOAD_MODE,
    threads = DEFAULT_PRELOAD_THREADS,
    hardwareConcurrency = undefined,
    cacheLimitMb = 512,
    chunkStore = null,
    preloadPool = null,
    workerFactory = undefined,
    signal = null,
    isPaused = null,
    saveData = undefined,
    onHotChunk = null,
    isChunkInRam = null,
    onProgress = null,
  } = {},
) {
  const normalizedMode = normalizeStreamPreloadMode(mode);
  const effectiveSaveData =
    saveData !== undefined
      ? Boolean(saveData)
      : Boolean(typeof navigator !== 'undefined' && navigator?.connection?.saveData);

  const RAM_FALLBACK_PRELOAD_BUDGET = 32 * 1024 * 1024;
  const cacheBytes = Math.max(64, Number(cacheLimitMb) || 512) * 1024 * 1024;
  let budgetBytes = 0;
  if (normalizedMode === 'aggressive') {
    budgetBytes = effectiveSaveData ? Math.min(64 * 1024 * 1024, Math.floor(cacheBytes * 0.25)) : Math.floor(cacheBytes * 0.75);
  } else if (normalizedMode === 'balanced') {
    budgetBytes = effectiveSaveData
      ? Math.min(32 * 1024 * 1024, Math.floor(cacheBytes * 0.15))
      : Math.min(192 * 1024 * 1024, Math.floor(cacheBytes * 0.4));
  }
  if (chunkStore?.isOpfsEnabled?.() === false) {
    budgetBytes = Math.min(budgetBytes, RAM_FALLBACK_PRELOAD_BUDGET);
  }

  const workerCount = getPreloadWorkerCount(normalizedMode, {
    hardwareConcurrency,
    saveData: effectiveSaveData,
    explicitThreads: threads,
  });

  const ownsPool = !preloadPool && normalizedMode !== 'off' && workerCount > 0;
  const pool =
    normalizedMode === 'off'
      ? null
      : preloadPool ||
        (workerCount > 0
          ? createPreloadWorkerPool({
              workerCount,
              chunkStore,
              useOpfs: chunkStore ? chunkStore.isOpfsEnabled?.() !== false : true,
              ...(workerFactory !== undefined ? { workerFactory } : {}),
            })
          : null);

  if (pool && chunkStore && typeof chunkStore.setExternalPool === 'function') {
    chunkStore.setExternalPool(pool);
  }

  const controller = new AbortController();
  const linked = createLinkedAbortController(signal);
  const onInternalAbort = () => linked.controller.abort();
  controller.signal.addEventListener('abort', onInternalAbort, { once: true });

  let started = false;
  let stopped = false;
  let manualPaused = false;
  let tabHidden = false;
  let foregroundBusy = false;
  let activeWorkers = 0;
  let preloadedBytes = 0;
  let cachedBytes = 0;
  let chunksDone = 0;
  let hotWarmedChunks = 0;
  let ramPromotedChunks = 0;
  let doneFlag = normalizedMode === 'off' || budgetBytes <= 0;
  let wakeResolvers = [];
  let runPromise = Promise.resolve();
  // Deduplicates pending RAM promotion handlers per (file, chunkIdx) while lookahead is in flight
  const pendingHotPromotions = new WeakMap(); // file -> Set<chunkIdx>

  function claimPendingHot(file, chunkIdx) {
    let set = pendingHotPromotions.get(file);
    if (!set) {
      set = new Set();
      pendingHotPromotions.set(file, set);
    }
    if (set.has(chunkIdx)) return false;
    set.add(chunkIdx);
    return true;
  }

  function releasePendingHot(file, chunkIdx) {
    const set = pendingHotPromotions.get(file);
    if (set) set.delete(chunkIdx);
  }

  // Build prioritized task plan:
  // Pass 1: warm the first 1 MiB (4 chunks) of every priority 0..2 remote file so every archive
  //         has its headers & early assets ready quickly.
  // Pass 2: stream remaining chunks across files in priority order up to budgetBytes.
  const entries = [];
  const remoteFiles = [];
  if (fileMap && normalizedMode !== 'off' && budgetBytes > 0) {
    for (const [relPath, fileObj] of fileMap.entries()) {
      if (!fileObj?.isRemoteRangeFile || !(fileObj.size > 0)) continue;
      if (typeof fileObj.prefetchRange !== 'function' && typeof fileObj.getChunkDescriptor !== 'function') continue;
      const priority = classifyRemotePreloadPriority(relPath, fileObj.size);
      if (priority === 3 && normalizedMode !== 'aggressive') continue;
      remoteFiles.push(fileObj);
      entries.push({
        relPath,
        fileObj,
        priority,
        chunkSize: fileObj.chunkSize || DEFAULT_REMOTE_CHUNK_SIZE,
        totalChunks: Math.ceil(fileObj.size / (fileObj.chunkSize || DEFAULT_REMOTE_CHUNK_SIZE)),
        nextChunk: 0,
      });
    }
    entries.sort((a, b) => a.priority - b.priority || a.fileObj.size - b.fileObj.size);
  }

  const chunkQueue = [];
  let queuedBytes = 0;
  // Pass 1: first 4 chunks (1 MiB) per file
  for (const item of entries) {
    const pass1End = Math.min(item.totalChunks, 4);
    while (item.nextChunk < pass1End && queuedBytes < budgetBytes) {
      const idx = item.nextChunk++;
      const start = idx * item.chunkSize;
      const end = Math.min(item.fileObj.size, start + item.chunkSize);
      chunkQueue.push({ fileObj: item.fileObj, chunkIdx: idx, start, end });
      queuedBytes += end - start;
    }
  }
  // Pass 2: remaining chunks in priority order up to budgetBytes
  for (const item of entries) {
    while (item.nextChunk < item.totalChunks && queuedBytes < budgetBytes) {
      const idx = item.nextChunk++;
      const start = idx * item.chunkSize;
      const end = Math.min(item.fileObj.size, start + item.chunkSize);
      chunkQueue.push({ fileObj: item.fileObj, chunkIdx: idx, start, end });
      queuedBytes += end - start;
    }
  }
  if (chunkQueue.length === 0) doneFlag = true;

  const shouldYield = () => {
    if (stopped || linked.signal.aborted) return false;
    if (manualPaused || tabHidden || foregroundBusy) return true;
    if (typeof isPaused === 'function' && isPaused()) return true;
    for (const fileObj of remoteFiles) {
      if (fileObj.isForegroundBusy?.()) return true;
    }
    return false;
  };

  const syncPoolPauseState = () => {
    if (!pool) return;
    pool.setHotPaused(tabHidden || stopped);
    pool.setForegroundBusy(foregroundBusy);
    pool.setIdlePaused(shouldYield());
  };

  const waitWhilePaused = async () => {
    while (shouldYield() && !stopped && !linked.signal.aborted) {
      syncPoolPauseState();
      await new Promise((resolve) => {
        const timer = setTimeout(() => {
          wakeResolvers = wakeResolvers.filter((fn) => fn !== wake);
          resolve();
        }, 120);
        const wake = () => {
          clearTimeout(timer);
          resolve();
        };
        wakeResolvers.push(wake);
      });
    }
    syncPoolPauseState();
  };

  const wakeAll = () => {
    const list = wakeResolvers;
    wakeResolvers = [];
    for (const fn of list) fn();
  };

  const getStatsSnapshot = () => {
    const poolStats = pool?.getStats?.();
    return {
      mode: normalizedMode,
      preloadedBytes,
      cachedBytes,
      budgetBytes: Math.min(budgetBytes, queuedBytes),
      chunksDone,
      chunksTotal: chunkQueue.length,
      active: activeWorkers > 0 || Boolean(poolStats && poolStats.activeWorkers > 0),
      done: doneFlag,
      workerCount: poolStats ? poolStats.workerCount : workerCount,
      usingWorkers: Boolean(poolStats?.usingWorkers),
      activeWorkers: poolStats ? poolStats.activeWorkers : activeWorkers,
      hotWarmedChunks,
      ramPromotedChunks,
      coalescedHits: poolStats ? poolStats.coalescedHits : 0,
    };
  };

  const emit = () => {
    onProgress?.(getStatsSnapshot());
  };

  /**
   * Live in-game predictive lookahead invoked by LAZYFS on EVERY chunk hit or miss.
   * Dispatches upcoming sequential chunks AND random archive jump neighborhoods onto the
   * multi-threaded Web Worker pool and promotes finished bytes directly into LAZYFS RAM cache.
   */
  function notifyAccess({ file, firstChunk = 0, lastChunk = 0, chunkSize = DEFAULT_REMOTE_CHUNK_SIZE, fileSize = 0, seqStreak = 0, isMiss = false, isJump = false } = {}) {
    if (stopped || linked.signal.aborted || normalizedMode === 'off' || !pool || !file?.isRemoteRangeFile) {
      return false;
    }
    const size = fileSize || file.size || 0;
    const cSize = chunkSize || file.chunkSize || DEFAULT_REMOTE_CHUNK_SIZE;
    if (size <= cSize) return true;

    let aheadCount = 0;
    const isMovie = MOVIE_RE.test(String(file.name || ''));
    if (isMovie && normalizedMode === 'balanced') {
      // Smooth active video playback without burning bandwidth on idle seeks
      aheadCount = seqStreak >= 1 ? (effectiveSaveData ? 1 : 2) : isMiss ? 1 : 0;
    } else if (seqStreak >= 2) {
      aheadCount = normalizedMode === 'aggressive' ? (effectiveSaveData ? 3 : 6) : (effectiveSaveData ? 2 : 4);
    } else if (seqStreak === 1) {
      aheadCount = normalizedMode === 'aggressive' ? (effectiveSaveData ? 2 : 4) : (effectiveSaveData ? 1 : 2);
    } else if (isMiss || isJump || firstChunk === 0) {
      // Scene / CG / Voice jump neighborhood: warm next 2-3 chunks in parallel while WASM decodes current chunk
      aheadCount = normalizedMode === 'aggressive' ? (effectiveSaveData ? 1 : 3) : (effectiveSaveData ? 1 : 2);
    } else {
      aheadCount = 1;
    }

    if (aheadCount <= 0) return true;

    // Batch insertions in reverse order (farthest -> nearest) with deferPump:true, then flush ONCE
    // so LIFO hotQueue dispatches `lastChunk + 1`, `+2`, ... to free workers FIRST!
    let queuedAny = false;
    for (let step = aheadCount; step >= 1; step--) {
      const nextIdx = lastChunk + step;
      if (nextIdx * cSize >= size) continue;
      if (isChunkInRam?.(file, nextIdx)) continue;
      if (!claimPendingHot(file, nextIdx)) continue;

      if (file.isRemoteSubRangeFile && typeof file.getParentChunkDescriptors === 'function') {
        const parentInfo = file.getParentChunkDescriptors(nextIdx, cSize);
        if (!parentInfo) {
          releasePendingHot(file, nextIdx);
          continue;
        }
        // Push parent chunks in reverse order with deferPump:true so earlier parent chunk dispatches first
        const parentPromises = new Array(parentInfo.descriptors.length);
        for (let pi = parentInfo.descriptors.length - 1; pi >= 0; pi--) {
          const d = parentInfo.descriptors[pi];
          parentPromises[pi] = pool.enqueueHot(
            {
              ...d,
              transferBytes: true,
              checkOpfsFirst: true,
              fallbackFn: ({ signal: s, bypassExternalPool }) =>
                file.parentRangeFile.prefetchChunk(d.chunkIdx, { signal: s, bypassExternalPool }),
            },
            { deferPump: true },
          );
        }
        queuedAny = true;
        Promise.all(parentPromises)
          .then((outcomes) => {
            if (stopped || linked.signal.aborted) return;
            const assembled = assembleSubRangeChunk(parentInfo, outcomes);
            if (!assembled) return;
            hotWarmedChunks += 1;
            if (onHotChunk && onHotChunk(file, nextIdx, assembled) !== false) {
              ramPromotedChunks += 1;
            }
            emit();
          })
          .catch(() => {})
          .finally(() => {
            releasePendingHot(file, nextIdx);
          });
        continue;
      }

      if (typeof file.getChunkDescriptor === 'function') {
        const desc = file.getChunkDescriptor(nextIdx);
        if (!desc) {
          releasePendingHot(file, nextIdx);
          continue;
        }
        queuedAny = true;
        pool
          .enqueueHot(
            {
              ...desc,
              transferBytes: true,
              checkOpfsFirst: true,
              fallbackFn: ({ signal: s, bypassExternalPool }) =>
                file.prefetchChunk(nextIdx, { signal: s, bypassExternalPool }),
              onBytes: (bytes, outcome) => {
                if (stopped || linked.signal.aborted) return;
                hotWarmedChunks += 1;
                if (outcome && !outcome.fromCache && outcome.size > 0) {
                  preloadedBytes += outcome.size;
                }
                if (onHotChunk && onHotChunk(file, nextIdx, bytes) !== false) {
                  ramPromotedChunks += 1;
                }
                emit();
              },
            },
            { deferPump: true },
          )
          .catch(() => {})
          .finally(() => {
            releasePendingHot(file, nextIdx);
          });
      } else {
        releasePendingHot(file, nextIdx);
      }
    }
    if (queuedAny) {
      pool.flush?.();
    }
    return true;
  }

  async function runIdleChunk(task) {
    if (!pool) {
      const res = await task.fileObj.prefetchRange(task.start, task.end, {
        signal: linked.signal,
        concurrency: 1,
      });
      return {
        bytesFetched: res.bytesFetched || 0,
        fromCache: res.chunksFromCache > 0 && !res.bytesFetched,
      };
    }

    if (task.fileObj.isRemoteSubRangeFile && typeof task.fileObj.getParentChunkDescriptors === 'function') {
      const parentInfo = task.fileObj.getParentChunkDescriptors(task.chunkIdx, task.fileObj.chunkSize || DEFAULT_REMOTE_CHUNK_SIZE);
      if (!parentInfo) return { bytesFetched: 0, fromCache: true };
      const outcomes = await Promise.all(
        parentInfo.descriptors.map((d) => {
          if (chunkStore?.hasCached?.(d.cacheKey)) {
            return Promise.resolve({ ok: true, fromCache: true, size: d.expectedLen });
          }
          return pool.enqueueIdle({
            ...d,
            transferBytes: false,
            checkOpfsFirst: true,
            fallbackFn: ({ signal: s, bypassExternalPool }) =>
              task.fileObj.parentRangeFile.prefetchChunk(d.chunkIdx, { signal: s, bypassExternalPool }),
          });
        }),
      );
      let bytesFetched = 0;
      let anyFromCache = false;
      for (const o of outcomes) {
        if (!o?.ok) continue;
        if (o.fromCache) anyFromCache = true;
        else bytesFetched += o.size || 0;
      }
      return { bytesFetched, fromCache: anyFromCache && bytesFetched === 0 };
    }

    if (typeof task.fileObj.getChunkDescriptor === 'function') {
      const desc = task.fileObj.getChunkDescriptor(task.chunkIdx);
      if (!desc) return { bytesFetched: 0, fromCache: true };
      if (chunkStore?.hasCached?.(desc.cacheKey)) {
        return { bytesFetched: 0, fromCache: true };
      }
      const outcome = await pool.enqueueIdle({
        ...desc,
        transferBytes: false,
        checkOpfsFirst: true,
        fallbackFn: ({ signal: s, bypassExternalPool }) =>
          task.fileObj.prefetchChunk(task.chunkIdx, { signal: s, bypassExternalPool }),
      });
      if (!outcome?.ok) {
        return { bytesFetched: 0, fromCache: false, aborted: Boolean(outcome?.aborted) };
      }
      return {
        bytesFetched: outcome.fromCache ? 0 : outcome.size || 0,
        fromCache: Boolean(outcome.fromCache),
      };
    }

    const res = await task.fileObj.prefetchRange(task.start, task.end, {
      signal: linked.signal,
      concurrency: 1,
    });
    return {
      bytesFetched: res.bytesFetched || 0,
      fromCache: res.chunksFromCache > 0 && !res.bytesFetched,
    };
  }

  function start() {
    if (started || stopped || doneFlag) return runPromise;
    started = true;
    let cursor = 0;
    const feederCount = Math.max(1, Math.min(workerCount || 2, chunkQueue.length));

    const feeder = async () => {
      activeWorkers += 1;
      try {
        while (!stopped && !linked.signal.aborted && cursor < chunkQueue.length) {
          if (chunkStore?.isOpfsEnabled?.() === false && preloadedBytes + cachedBytes >= RAM_FALLBACK_PRELOAD_BUDGET) {
            break;
          }
          await waitWhilePaused();
          if (stopped || linked.signal.aborted || cursor >= chunkQueue.length) break;
          if (chunkStore?.isOpfsEnabled?.() === false && preloadedBytes + cachedBytes >= RAM_FALLBACK_PRELOAD_BUDGET) {
            break;
          }
          const task = chunkQueue[cursor++];
          try {
            const res = await runIdleChunk(task);
            if (stopped || linked.signal.aborted) break;
            preloadedBytes += res.bytesFetched || 0;
            if (res.fromCache && !res.bytesFetched) {
              cachedBytes += task.end - task.start;
            }
            chunksDone += 1;
            emit();
          } catch (err) {
            if (err?.name === 'AbortError' || stopped || linked.signal.aborted) break;
            // Ignore transient single-chunk background error and continue
          }
        }
      } finally {
        activeWorkers = Math.max(0, activeWorkers - 1);
      }
    };

    runPromise = Promise.all(Array.from({ length: feederCount }, () => feeder())).finally(() => {
      doneFlag = true;
      linked.cleanup();
      controller.signal.removeEventListener('abort', onInternalAbort);
      emit();
    });
    return runPromise;
  }

  function pause() {
    manualPaused = true;
    syncPoolPauseState();
  }

  function resume() {
    manualPaused = false;
    syncPoolPauseState();
    wakeAll();
  }

  function setForegroundBusy(busy) {
    foregroundBusy = Boolean(busy);
    syncPoolPauseState();
    if (!foregroundBusy) wakeAll();
  }

  function setTabHidden(hidden) {
    tabHidden = Boolean(hidden);
    syncPoolPauseState();
    if (!tabHidden) wakeAll();
  }

  function stop() {
    if (stopped) return;
    stopped = true;
    controller.abort();
    if (chunkStore && pool && chunkStore.getExternalPool?.() === pool) {
      chunkStore.setExternalPool(null);
    }
    if (ownsPool && pool) {
      pool.stop();
    }
    wakeAll();
  }

  return {
    start,
    pause,
    resume,
    setForegroundBusy,
    setTabHidden,
    notifyAccess,
    getPool: () => pool,
    stop,
    get done() {
      return runPromise;
    },
    getStats: getStatsSnapshot,
  };
}
