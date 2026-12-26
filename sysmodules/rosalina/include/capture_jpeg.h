/* Luma+ built-in screen recording: minimal baseline JPEG encoder.
   Ported to C from the Luma+ capture plugin (capture/Sources/jpeg.hpp).
   GPL-3.0-or-later, same as the rest of Luma+. */
#pragma once

#include <3ds/types.h>

// Encode RGB888 (width/height multiples of 16) as baseline JPEG
// (4:2:0, standard Huffman tables) into out[0..outCapacity).
// Returns the encoded size, or 0 on bad input / overflow.
u32 CaptureJpeg_Encode(const u8 *rgb, int width, int height, int quality,
                       u8 *out, u32 outCapacity);
