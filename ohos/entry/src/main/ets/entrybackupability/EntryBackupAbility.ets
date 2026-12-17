import { BackupExtensionAbility, BundleVersion } from '@kit.CoreFileKit';
import { hilog } from '@kit.PerformanceAnalysisKit';

const LOG_DOMAIN: number = 0xA11C;
const LOG_TAG: string = 'AliceHubBackup';

export default class EntryBackupAbility extends BackupExtensionAbility {
  async onBackup(): Promise<void> {
    hilog.info(LOG_DOMAIN, LOG_TAG, 'onBackup completed');
  }

  async onRestore(bundleVersion: BundleVersion): Promise<void> {
    hilog.info(LOG_DOMAIN, LOG_TAG, 'onRestore completed: %{public}s', JSON.stringify(bundleVersion));
  }
}
