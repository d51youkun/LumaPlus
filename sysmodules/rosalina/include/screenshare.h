/* Luma+ screen share & web control.
   L + R + DPadDown toggles. Frames go to the relay at
   https://3dsweb.by-youhei.workers.dev/ (passwordless, per user
   request) and browser/keyboard/gamepad input comes back in the
   frame POST response. Works in any title (HOME and games).
   GPL-3.0-or-later, same as the rest of Luma+. */
#pragma once

#include <3ds/types.h>

void ScreenShare_Init(void);
// Called from the menu thread loop with currently held keys.
void ScreenShare_Poll(u32 keysHeld);
bool ScreenShare_IsActive(void);
// True once after hotkey start: menu thread should show info screen.
bool ScreenShare_InfoRequested(void);
// Info screen (URL/QR/status). Call with menu entered.
void ScreenShare_ShowInfo(void);
// Menu item handler: toggle + info screen.
void ScreenShare_MenuToggle(void);
