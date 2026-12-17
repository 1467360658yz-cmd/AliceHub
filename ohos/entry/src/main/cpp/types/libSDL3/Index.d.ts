import { abilityAccessCtrl, Configuration, UIAbility } from '@kit.AbilityKit';
import { window } from '@kit.ArkUI';
import { inputMethod } from '@kit.IMEKit';

export const provideArkTSObjects: (
  ability: UIAbility,
  atManager: abilityAccessCtrl.AtManager,
  i18nSystem: object,
  setPointerVisibleSync: (visible: boolean) => void,
  imeController: inputMethod.InputMethodController,
  takeOverAbility?: boolean
) => void;

export const setMainWindow: (mainWindow: window.Window | null) => void;
export const onForeground: () => void;
export const onBackground: () => void;
export const onWillForeground: () => void;
export const onDidForeground: () => void;
export const onWillBackground: () => void;
export const onDidBackground: () => void;
export const onDestroy: () => void;
export const onMemoryLevel: (level: number) => void;
export const onConfigurationUpdate: (config: Configuration) => void;
