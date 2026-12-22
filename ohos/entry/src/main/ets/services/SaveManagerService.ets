import { common } from '@kit.AbilityKit';
import { fileIo as fs, picker } from '@kit.CoreFileKit';
import alicehub, { ExtractResult } from 'libalicehub_ohos.so';
import { SaveFileEntry } from '../model/Types';
import {
  baseName,
  copyFileStreamAsync,
  copyFileToUriAsync,
  ensureDirSync,
  isDirectoryPath,
  joinPath,
  removeRecursiveAsync,
  removeRecursiveSync,
  uriToLocalPath
} from './FileUtil';
import { GameStorageService } from './GameStorageService';

function isArchiveExtension(name: string): boolean {
  const lower: string = name.toLowerCase();
  return lower.endsWith('.zip') || lower.endsWith('.7z') || lower.endsWith('.rar') ||
    lower.endsWith('.tar') || lower.endsWith('.gz');
}

export class SaveManagerService {
  private static instance: SaveManagerService | null = null;

  public static getInstance(): SaveManagerService {
    if (SaveManagerService.instance === null) {
      SaveManagerService.instance = new SaveManagerService();
    }
    return SaveManagerService.instance;
  }

  private getContext(): common.UIAbilityContext {
    const ctx: common.UIAbilityContext | undefined =
      AppStorage.get<common.UIAbilityContext>('alicehub_context');
    if (ctx === undefined) {
      throw new Error('应用上下文未初始化');
    }
    return ctx;
  }

  public listSaves(saveDir: string): SaveFileEntry[] {
    if (!isDirectoryPath(saveDir)) {
      return [];
    }
    const items: SaveFileEntry[] = [];
    const walk = (curDir: string, relPrefix: string): void => {
      let entries: string[] = [];
      try {
        entries = fs.listFileSync(curDir);
      } catch (_e) {
        return;
      }
      for (let i = 0; i < entries.length; i++) {
        const name: string = entries[i];
        if (name.startsWith('.')) {
          continue;
        }
        const full: string = joinPath(curDir, name);
        const rel: string = relPrefix.length > 0 ? relPrefix + '/' + name : name;
        try {
          const st: fs.Stat = fs.statSync(full);
          if (st.isDirectory()) {
            walk(full, rel);
          } else if (st.isFile()) {
            items.push({
              name: name,
              relativePath: rel,
              fullPath: full,
              sizeBytes: st.size,
              modifiedMs: st.mtime * 1000
            });
          }
        } catch (_e) {
          // Skip unreadable entry
        }
      }
    };
    walk(saveDir, '');
    items.sort((a: SaveFileEntry, b: SaveFileEntry) => b.modifiedMs - a.modifiedMs);
    return items;
  }

  public async importSaves(saveDir: string): Promise<number> {
    ensureDirSync(saveDir);
    const ctx: common.UIAbilityContext = this.getContext();
    const docPicker: picker.DocumentViewPicker = new picker.DocumentViewPicker(ctx);
    const opt: picker.DocumentSelectOptions = new picker.DocumentSelectOptions();
    opt.maxSelectNumber = 20;
    opt.selectMode = picker.DocumentSelectMode.FILE;
    const uris: string[] = await docPicker.select(opt);
    if (uris.length === 0) {
      return 0;
    }

    let importedCount: number = 0;
    const cacheDir: string = GameStorageService.getInstance().getCacheDir();

    for (let i = 0; i < uris.length; i++) {
      const uri: string = uris[i];
      const fileName: string = baseName(uriToLocalPath(uri));
      const cleanName: string = fileName.replace(/[\\/:*?"<>|]/g, '_');
      if (isArchiveExtension(cleanName)) {
        const tempDir: string = joinPath(cacheDir, 'save_import_' + Date.now().toString() + '_' + i.toString());
        const tempArchive: string = joinPath(tempDir, cleanName);
        ensureDirSync(tempDir);
        try {
          await copyFileStreamAsync(uri, tempArchive);
          const res: ExtractResult = await alicehub.extractArchive(tempArchive, saveDir);
          if (!res.ok) {
            throw new Error(res.error !== undefined && res.error.length > 0 ? res.error : '存档压缩包解压失败');
          }
          importedCount += res.filesExtracted > 0 ? res.filesExtracted : 1;
        } finally {
          await removeRecursiveAsync(tempDir);
        }
      } else {
        const targetName: string = cleanName.length > 0 ? cleanName : ('save_' + Date.now().toString());
        await copyFileStreamAsync(uri, joinPath(saveDir, targetName));
        importedCount++;
      }
    }
    return importedCount;
  }

  public async exportSave(entry: SaveFileEntry): Promise<boolean> {
    const ctx: common.UIAbilityContext = this.getContext();
    const docPicker: picker.DocumentViewPicker = new picker.DocumentViewPicker(ctx);
    const opt: picker.DocumentSaveOptions = new picker.DocumentSaveOptions();
    opt.newFileNames = [entry.name];
    const uris: string[] = await docPicker.save(opt);
    if (uris.length === 0) {
      return false;
    }
    await copyFileToUriAsync(entry.fullPath, uris[0]);
    return true;
  }

  public async exportPcSave(entry: SaveFileEntry): Promise<boolean> {
    const ctx: common.UIAbilityContext = this.getContext();
    const docPicker: picker.DocumentViewPicker = new picker.DocumentViewPicker(ctx);
    const opt: picker.DocumentSaveOptions = new picker.DocumentSaveOptions();
    opt.newFileNames = [entry.name];
    const uris: string[] = await docPicker.save(opt);
    if (uris.length === 0) {
      return false;
    }
    const cacheDir: string = GameStorageService.getInstance().getCacheDir();
    const tempOut: string = joinPath(cacheDir, 'pc_export_' + Date.now().toString() + '_' + entry.name.replace(/[\\/:*?"<>|]/g, '_'));
    try {
      const converted: boolean = alicehub.exportPcSaveFile(entry.fullPath, tempOut);
      if (converted) {
        await copyFileToUriAsync(tempOut, uris[0]);
        return true;
      }
      await copyFileToUriAsync(entry.fullPath, uris[0]);
      return true;
    } finally {
      await removeRecursiveAsync(tempOut);
    }
  }

  public deleteSave(entry: SaveFileEntry): void {
    removeRecursiveSync(entry.fullPath);
  }

  public clearAllSaves(saveDir: string): void {
    if (!isDirectoryPath(saveDir)) {
      return;
    }
    try {
      const entries: string[] = fs.listFileSync(saveDir);
      for (let i = 0; i < entries.length; i++) {
        if (!entries[i].startsWith('.')) {
          removeRecursiveSync(joinPath(saveDir, entries[i]));
        }
      }
    } catch (_err) {
      // Ignore
    }
  }
}
