#include <3ds.h>

#include "section.h"
#include "../core/core.h"

// Luma+ bundled build: in-app update is disabled on purpose.
// The upstream FBI-JP build checked Yu08083/FBI-JP (then Steveice10/FBI)
// releases on GitHub and installed the downloaded CIA/3DSX over itself.
// For the copy bundled with Luma+, that would silently replace the bundled
// build with an external one, so no network check is performed at all here.
// Updates are delivered by updating Luma+ itself.
void update_open() {
    prompt_display_notify("更新は無効です",
                          "このFBI日本語版はLuma+同梱版のため、\n"
                          "アプリ内更新は無効になっています。\n"
                          "\n"
                          "更新はLuma+本体の更新で行ってください。",
                          COLOR_TEXT, NULL, NULL, NULL);
}
