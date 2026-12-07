/* abse_message.c -- a short line at the top of the screen for a few seconds:
 * which controls are on after R, a hint. Set from any thread, drawn on the
 * render thread before the present (abse_input_draw). MIT.
 */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <switch.h>

#include "abse.h"

#define SHOW_NS 2500000000ull
#define FADE_NS 400000000ull

static Mutex g_lock;
static char g_text[160];
static u64 g_since;

void abse_message(const char *fmt, ...) {
  char buf[160];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof buf, fmt, ap);
  va_end(ap);
  mutexLock(&g_lock);
  snprintf(g_text, sizeof g_text, "%s", buf);
  g_since = armGetSystemTick();
  mutexUnlock(&g_lock);
  abse_font_init();
}

int abse_message_active(void) {
  return g_text[0] && armTicksToNs(armGetSystemTick() - g_since) < SHOW_NS;
}

void abse_message_draw(void) {
  char text[160];
  mutexLock(&g_lock);
  memcpy(text, g_text, sizeof text);
  u64 since = g_since;
  mutexUnlock(&g_lock);
  if (!text[0] || !abse_font_ready())
    return;
  u64 age = armTicksToNs(armGetSystemTick() - since);
  if (age >= SHOW_NS)
    return;
  float a = age > SHOW_NS - FADE_NS ? (float)(SHOW_NS - age) / (float)FADE_NS : 1.0f;
  const float W = (float)abse_surface_w(), H = (float)abse_surface_h();
  const float k = H / 720.0f, px = 26 * k, pad = 14 * k;
  float tw = abse_ov_text_width(px, text);
  float bw = tw + 2 * pad, bh = px + 2 * pad * 0.8f;
  float bx = (W - bw) * 0.5f, by = 24 * k;
  uint32_t alpha = (uint32_t)(a * 200.0f);
  abse_ov_rrect(bx, by, bw, bh, bh * 0.5f, 0x10182800u | alpha);
  abse_ov_text(bx + pad, by + (bh - px) * 0.5f, px, 0xffffff00u | (uint32_t)(a * 255.0f), text);
}
