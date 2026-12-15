#pragma once
#include <QString>

// Data-root resolution. Mirrors cmake/switch/hub/platform_linux.c (resolve_root_once) so the
// desktop client shares one library / saves tree with the AliceHub Steam Deck (SDL AppImage) hub:
//   $ALICEHUB_DATA_DIR | $ALICEHUB_ROOT  >  <exe dir>/AliceHub-data (portable)
//   >  storage-location.json (Windows-style bootstrap, in XDG_CONFIG_HOME/AliceHub)
//   >  $XDG_DATA_HOME/AliceHub  >  ~/.local/share/AliceHub
namespace Paths {
void bootstrap();               // apply storage-location.json before the core resolves its root
QString dataRoot();                  // == hub_root() from the shared C core
QString configDir();                 // $XDG_CONFIG_HOME/AliceHub
QString settingsFile();              // <root>/settings.json  (field names match Windows AppSettings)
QString engineId(int engine);        // "system3" | "xsystem35" | "xsystem4"
QString gamesDir(int engine);        // <root>/<engine>/games
QString savesDir(int engine);        // <root>/<engine>/saves
QString logsDir();
QString findEngineBinary(int engine); // $APPDIR/usr/lib/alicehub, <exe>/engines, /usr/lib/alicehub, ...
QString assetDir();                  // fonts/soundfonts shared by the engines
}
