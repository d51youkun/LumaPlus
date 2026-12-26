#ifndef CTRPLUGINFRAMEWORK_CUSTOMICON_HPP
#define CTRPLUGINFRAMEWORK_CUSTOMICON_HPP

#include "types.h"

namespace CTRPluginFramework
{
    class CustomIcon {

    public:
        struct Pixel
        {
            u8 a;
            u8 b;
            u8 g;
            u8 r;
        };

        /*
         * pixArray holds either raw pixels (sizeX * sizeY Pixel, a/b/g/r) or, with isPacked, the packed format.
         * Pixels go column by column (x outer, y inner) in both. Packed format:
         *   u8 n                 number of colours of the drawn pixels (0-255)
         *   u8 bits              alpha bits per pixel: 2, 4 or 8
         *   u8 palette[n][3]     b, g, r
         *   alpha                sizeX * sizeY values of `bits` bits, (LSB first) alpha = value * 255 / (2^bits - 1)
         *   index                for each drawn pixel (alpha > 25), its palette index, LSB first, in ceil(log2(n))
         *                        bits (absent if n <= 1), then one padding byte (indices are read 16 bits at a time)
         * Pixels with alpha <= 25 are not drawn in either format.
         */
        Pixel*  pixArray;
        int     sizeX;
        int     sizeY;
        bool    isEnabled;
        bool    isPacked;

        CustomIcon(Pixel* pixArray, int sizeX, int sizeY, bool isEnabled, bool isPacked = false);
        CustomIcon();
    };

}

#endif
