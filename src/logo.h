/* Splash logo: a fox and a pineapple, 64 x 48 pixels, 4-bit indexed (tools/gen_logo.py writes logo.c). */
#ifndef PF_LOGO_H
#define PF_LOGO_H
#include <stdint.h>

#define LOGO_W 64u
#define LOGO_H 48u
extern const uint16_t logo_pal[];  /* RGB565; index 0 is the background (not drawn from here) */
extern const uint8_t logo_px[];    /* two pixels per byte, low nibble left */

#endif
