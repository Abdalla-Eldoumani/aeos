/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: include/aeos/framebuffer.h
 * Description: Drawing into the picture that virtio_gpu.c sends to the display
 *
 * Everything is cut off at the edges of the screen, so coordinates can be
 * negative or too large.
 * ============================================================================ */

#ifndef AEOS_FRAMEBUFFER_H
#define AEOS_FRAMEBUFFER_H

#include <aeos/types.h>

#define FB_WIDTH        640
#define FB_HEIGHT       480

/* Colours are 0xFFRRGGBB. As the background of text, this one leaves what is
 * already there. */
#define FB_NO_BACKGROUND 0u

/**
 * Allocate the framebuffer. Returns -1 when there is no memory for it.
 */
int fb_init(void);

/**
 * FB_WIDTH * FB_HEIGHT pixels, row by row, or NULL before fb_init.
 */
uint32_t *fb_pixels(void);

void fb_putpixel(int32_t x, int32_t y, uint32_t color);
uint32_t fb_getpixel(int32_t x, int32_t y);

void fb_fill_rect(int32_t x, int32_t y, int32_t width, int32_t height, uint32_t color);

/**
 * Like fb_fill_rect, but the colour covers only alpha_q8 / 256 of what is there.
 */
void fb_blend_rect(int32_t x, int32_t y, int32_t width, int32_t height,
                   uint32_t color, uint32_t alpha_q8);

/**
 * The outline of a rectangle, one pixel wide.
 */
void fb_draw_rect(int32_t x, int32_t y, int32_t width, int32_t height, uint32_t color);

void fb_draw_line(int32_t x1, int32_t y1, int32_t x2, int32_t y2, uint32_t color);

/**
 * Text in the 8x8 font, and the same in 8x16.
 */
void fb_putchar(int32_t x, int32_t y, char c, uint32_t fg, uint32_t bg);
void fb_puts(int32_t x, int32_t y, const char *str, uint32_t fg, uint32_t bg);
void fb_putchar_large(int32_t x, int32_t y, char c, uint32_t fg, uint32_t bg);
void fb_puts_large(int32_t x, int32_t y, const char *str, uint32_t fg, uint32_t bg);

#endif /* AEOS_FRAMEBUFFER_H */

/* ============================================================================
 * End of framebuffer.h
 * ============================================================================ */
