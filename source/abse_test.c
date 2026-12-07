/* abse_test.c -- a script of inputs and pictures for unattended test runs
 * (in an emulator, chiefly): <game folder>/test_script.txt, read at start.
 * Without that file nothing here does anything.
 *
 * One step per line, at a time in seconds from the first picture:
 *   <s> tap <x> <y>             a touch there (thousandths of the screen)
 *   <s> drag <x0> <y0> <x1> <y1> <secs>   a finger from one place to another
 *   <s> press <button> [secs]   a button pressed (held that long; default
 *                               one update): a b x y l r zl zr plus minus up
 *                               down left right
 *   <s> stick <l|r> <x> <y> <secs>  a stick held there (-1..1, up positive)
 *   <s> cap <name>              the next picture saved as test/<name>.bmp
 *   <s> lua                     the controller script's view, into debug.log
 *   <s> quit                    the game closes
 * '#' starts a comment. abse_input.c asks for each update's buttons, sticks
 * and touches. MIT.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <switch.h>

#include "abse.h"
#include "dcr_path.h"
#include "gl_layer.h"
#include "util.h"

enum { T_TAP, T_DRAG, T_PRESS, T_STICK, T_CAP, T_LUA, T_QUIT };
typedef struct {
  float t, dur;
  int kind;
  float x, y, x1, y1;
  u64 button;
  int right; /* stick */
  char name[48];
  int done;
} Step;

#define MAX_STEPS 256
static Step g_steps[MAX_STEPS];
static int g_n;
static u64 g_t0;
static int g_on;

static u64 button_of(const char *s) {
  static const struct {
    const char *n;
    u64 b;
  } k[] = {{"a", HidNpadButton_A},       {"b", HidNpadButton_B},         {"x", HidNpadButton_X},
           {"y", HidNpadButton_Y},       {"l", HidNpadButton_L},         {"r", HidNpadButton_R},
           {"zl", HidNpadButton_ZL},     {"zr", HidNpadButton_ZR},       {"plus", HidNpadButton_Plus},
           {"minus", HidNpadButton_Minus}, {"up", HidNpadButton_Up},     {"down", HidNpadButton_Down},
           {"left", HidNpadButton_Left}, {"right", HidNpadButton_Right}};
  for (unsigned i = 0; i < sizeof k / sizeof k[0]; i++)
    if (!strcasecmp(s, k[i].n))
      return k[i].b;
  return 0;
}

void abse_test_init(void) {
  char path[300];
  snprintf(path, sizeof path, "%s/test_script.txt", dcr_game_root());
  FILE *f = fopen(path, "r");
  if (!f)
    return;
  char line[200];
  while (fgets(line, sizeof line, f) && g_n < MAX_STEPS) {
    char *hash = strchr(line, '#');
    if (hash)
      *hash = 0;
    Step s = {0};
    char kind[16] = "", a[48] = "";
    float v[5] = {0};
    int n = sscanf(line, "%f %15s %47s %f %f %f %f %f", &s.t, kind, a, &v[0], &v[1], &v[2], &v[3], &v[4]);
    if (n < 2)
      continue;
    if (!strcmp(kind, "tap") && n >= 4) {
      s.kind = T_TAP, s.x = strtof(a, NULL) / 1000.0f, s.y = v[0] / 1000.0f;
    } else if (!strcmp(kind, "drag") && n >= 7) {
      s.kind = T_DRAG, s.x = strtof(a, NULL) / 1000.0f, s.y = v[0] / 1000.0f, s.x1 = v[1] / 1000.0f,
      s.y1 = v[2] / 1000.0f, s.dur = v[3];
    } else if (!strcmp(kind, "press") && n >= 3) {
      s.kind = T_PRESS, s.button = button_of(a), s.dur = n >= 4 ? v[0] : 0;
    } else if (!strcmp(kind, "stick") && n >= 6) {
      s.kind = T_STICK, s.right = a[0] == 'r', s.x = v[0], s.y = v[1], s.dur = v[2];
    } else if (!strcmp(kind, "cap") && n >= 3) {
      s.kind = T_CAP, snprintf(s.name, sizeof s.name, "%s", a);
    } else if (!strcmp(kind, "lua")) {
      s.kind = T_LUA;
    } else if (!strcmp(kind, "quit")) {
      s.kind = T_QUIT;
    } else {
      continue;
    }
    g_steps[g_n++] = s;
  }
  fclose(f);
  g_on = g_n > 0;
  debugPrintf("[test] test_script.txt: %d steps\n", g_n);
}

int abse_test_active(void) { return g_on; }

/* One update: what the script holds now. touch: 0 none, 1 down/held at
 * (tx, ty) in surface pixels. Returns 1 when the script is running. */
int abse_test_apply(u64 *down, u64 *held, float *lsx, float *lsy, float *rsx, float *rsy, int *touch, float *tx,
                   float *ty) {
  if (!g_on)
    return 0;
  if (!g_t0) {
    if (dcr_gl_frames() == 0)
      return 1;
    g_t0 = armGetSystemTick();
  }
  const float now = (float)armTicksToNs(armGetSystemTick() - g_t0) / 1e9f;
  const float W = (float)abse_surface_w(), H = (float)abse_surface_h();
  static u64 prev_held;
  u64 h = 0;
  for (int i = 0; i < g_n; i++) {
    Step *s = &g_steps[i];
    if (now < s->t)
      continue;
    const int live = now <= s->t + s->dur || !s->done;
    switch (s->kind) {
    case T_TAP:
      if (!s->done) {
        *touch = 1, *tx = s->x * W, *ty = s->y * H;
        debugPrintf("[test] %.1f s: tap %.0f,%.0f\n", (double)now, (double)*tx, (double)*ty);
      }
      break;
    case T_DRAG:
      if (live) {
        float k = s->dur > 0 ? (now - s->t) / s->dur : 1;
        k = k > 1 ? 1 : k;
        *touch = 1, *tx = (s->x + (s->x1 - s->x) * k) * W, *ty = (s->y + (s->y1 - s->y) * k) * H;
        if (!s->done)
          debugPrintf("[test] %.1f s: drag from %.0f,%.0f\n", (double)now, (double)*tx, (double)*ty);
      }
      break;
    case T_PRESS:
      if (live)
        h |= s->button;
      if (!s->done)
        debugPrintf("[test] %.1f s: press 0x%llx\n", (double)now, (unsigned long long)s->button);
      break;
    case T_STICK:
      if (live) {
        if (s->right)
          *rsx = s->x, *rsy = s->y;
        else
          *lsx = s->x, *lsy = s->y;
      }
      break;
    case T_CAP:
      if (!s->done) {
        dcr_gl_request_capture_named(s->name);
        debugPrintf("[test] %.1f s: capture %s\n", (double)now, s->name);
      }
      break;
    case T_LUA:
      if (!s->done)
        abse_lua_command(-1);
      break;
    case T_QUIT:
      if (!s->done) {
        debugPrintf("[test] %.1f s: quit\n", (double)now);
        abse_request_exit();
      }
      break;
    }
    s->done = 1;
  }
  *held |= h;
  *down |= h & ~prev_held;
  prev_held = h;
  return 1;
}
