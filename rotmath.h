/* rotmath.h - rotate a 32-bit-per-pixel image. Pure C, no OS headers (unit-testable anywhere).
 *
 * src      : input pixels, sw x sh, `sstride` bytes per row (positive)
 * bottomUp : non-zero if memory row 0 is the BOTTOM image row (default layout of RGB in Media Foundation)
 * dst      : output, always top-down and tightly packed (row length = ow * 4)
 * deg      : 90 = rotate clockwise, 180, 270 = rotate counter-clockwise (= 90 clockwise three times)
 * output size: 180 -> sw x sh, otherwise sh x sw
 */
#include <stddef.h>
#include <stdint.h>

static void RotateImage(const unsigned char *src, int sw, int sh, int sstride, int bottomUp,
                        unsigned char *dst, int deg)
{
    const int T = 32;
    const int ow = (deg == 180) ? sw : sh, oh = (deg == 180) ? sh : sw;
    const ptrdiff_t rs = bottomUp ? -(ptrdiff_t)sstride : (ptrdiff_t)sstride;   /* step to next logical row */
    const unsigned char *p0 = src + (bottomUp ? (size_t)(sh - 1) * (size_t)sstride : 0); /* logical row 0 */

    for (int ty = 0; ty < oh; ty += T) {
        const int ye = (ty + T < oh) ? ty + T : oh;
        for (int tx = 0; tx < ow; tx += T) {
            const int xe = (tx + T < ow) ? tx + T : ow;
            for (int y = ty; y < ye; y++) {
                uint32_t *d = (uint32_t *)(dst + (size_t)y * (size_t)ow * 4);
                const unsigned char *s;
                if (deg == 90) {                       /* out(x,y) = in(x'=y, y'=sh-1-x) */
                    s = p0 + (ptrdiff_t)(sh - 1 - tx) * rs + (ptrdiff_t)y * 4;
                    for (int x = tx; x < xe; x++) { d[x] = *(const uint32_t *)s; s -= rs; }
                } else if (deg == 270) {               /* out(x,y) = in(x'=sw-1-y, y'=x) */
                    s = p0 + (ptrdiff_t)tx * rs + (ptrdiff_t)(sw - 1 - y) * 4;
                    for (int x = tx; x < xe; x++) { d[x] = *(const uint32_t *)s; s += rs; }
                } else {                               /* 180: out(x,y) = in(sw-1-x, sh-1-y) */
                    s = p0 + (ptrdiff_t)(sh - 1 - y) * rs + (ptrdiff_t)(sw - 1 - tx) * 4;
                    for (int x = tx; x < xe; x++) { d[x] = *(const uint32_t *)s; s -= 4; }
                }
            }
        }
    }
}
