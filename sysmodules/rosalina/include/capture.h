/* Luma+ built-in screen recording (no plugin loader needed).
   GPL-3.0-or-later, same as the rest of Luma+. */
#pragma once

#include <3ds/types.h>

// Start the encoder thread. Called once from main().
void Capture_Init(void);

// Called from the menu thread loop with the currently held keys.
// Handles the L + DPadDown + START toggle, frame grabbing while
// recording, and the small red indicator at the top-right of the
// top screen (drawn after grabbing, so it is not in the video).
void Capture_Poll(u32 keysHeld);

// True while recording (menu loop polls faster then).
bool Capture_IsRecording(void);
