#pragma once

// Luma+: registers dummy nim:* services when the update-notification
// block is enabled, so NS/HOME do not stall waiting for nim at boot.
void NimStub_Init(void);
