/* abse_prof.c -- where the game's frames go, on hardware.
 *
 * The third hardware run (2026-10-06): menus at 33 fps with the frame thread
 * on the CPU 25-26 ms a frame -- the controller script 2-3 ms of it -- and
 * levels at 60 with 8-10 ms. Some 23 ms of each menu frame are the game's
 * own: its Lua, the engine, Mesa (the GL driver), or the runtime's shims
 * under them. This says which. Every 45 s, for 3 s, every 2 ms a thread of
 * its own pauses the frame thread for a moment (as the watchdog does, under
 * b_pause_lock), reads where it is and lets it go; the window's samples, by
 * code (256-byte buckets, named from the game library's exports or as this
 * program's offsets -- abseasons_nx+0x... is named offline against
 * abseasons_nx.elf), go to debug.log, menus and levels apart, the busiest
 * first ([prof] lines).
 * And, the fourth run having put half of a menu frame in the game's Lua
 * (its table lookups, the interpreter), which of the game's Lua functions:
 * at each sample the game's call stack is read from its lua_State (Lua
 * 5.1's layout, as the bridge uses it: L->ci, CallInfo.func, the closure's
 * Proto), the innermost six functions; the log names them by chunk and line
 * range ("[prof] lua ..."), as the decompiled listings number them -- the
 * busiest themselves (self) and the busiest with what they call (incl).
 * [debug] profile = false turns it off. MIT. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>

#include "abse.h"
#include "dcr_config.h"
#include "util.h"

const char *dcr_addr_name(uint32_t a, char *buf, size_t cap); /* exc_handler.c */
size_t dcr_readable(uint32_t p, size_t want);                   /* exc_handler.c */
void b_pause_lock(void);                                        /* bionic_pthread.c */
void b_pause_unlock(void);

volatile int g_abse_mode; /* the controller script's mode, each update (abse_input.c) */

/* the kernel's ThreadContext (svcGetThreadContext3), as watchdog.c reads it */
typedef struct {
  uint64_t r[29];
  uint64_t fp, lr, sp, pc;
  uint32_t psr, _pad;
  uint8_t v[32][16];
  uint32_t fpcr, fpsr;
  uint64_t tpidr;
} KCtx;
_Static_assert(sizeof(KCtx) == 0x320, "kernel ThreadContext is 0x320 bytes");

static Result get_ctx(KCtx *ctx, Handle h) {
  register uint32_t r0 __asm__("r0") = (uint32_t)(uintptr_t)ctx;
  register uint32_t r1 __asm__("r1") = h;
  __asm__ volatile("svc 0x33" : "+r"(r0), "+r"(r1) : : "r2", "r3", "r12", "lr", "memory");
  return r0;
}

#define WINDOW_NS 3000000000ull
#define EVERY_NS 45000000000ull
#define STEP_NS 2000000ll
#define MAX_SAMPLES 2048
#define TOP 12

static Handle g_main = INVALID_HANDLE;
static Thread g_thread;
static uint32_t g_pc[MAX_SAMPLES];
static uint8_t g_mode[MAX_SAMPLES];
static int g_n;

/* ---- the game's Lua call stack (Lua 5.1, 32-bit, 4-byte numbers) ---- */
#define DEPTH 6
static uint32_t g_fn[MAX_SAMPLES][DEPTH]; /* Proto* (a Lua function) or C function | 1u<<0 tag below */
static uint8_t g_fc[MAX_SAMPLES][DEPTH];  /* 1: g_fn is a C function's address */

static int rd32(uint32_t a, uint32_t *v) {
  if (!a || (a & 3) || dcr_readable(a, 4) < 4)
    return 0;
  *v = *(const volatile uint32_t *)(uintptr_t)a;
  return 1;
}

/* L->ci (20), L->base_ci (40); CallInfo: func at +4, 24 bytes; TValue: value,
 * tt (6 = function); Closure: isC at +6, f / p at +16 */
static void lua_stack(int n) {
  memset(g_fn[n], 0, sizeof g_fn[n]);
  const uint32_t L = (uint32_t)(uintptr_t)abse_lua_game_state();
  uint32_t ci, base;
  if (!L || !rd32(L + 20, &ci) || !rd32(L + 40, &base) || ci < base || ci - base > 24 * 4096)
    return;
  for (int d = 0; d < DEPTH && ci >= base; d++, ci -= 24) {
    uint32_t func, val, tt, cl, word, p;
    if (!rd32(ci + 4, &func) || !rd32(func, &val) || !rd32(func + 4, &tt) || tt != 6)
      continue;
    cl = val;
    if (!rd32(cl + 4, &word) || !rd32(cl + 16, &p))
      continue;
    g_fc[n][d] = (uint8_t)((word >> 16) & 0xff) != 0; /* isC: the byte at +6 */
    g_fn[n][d] = p;
  }
}

/* "chunk:first-last" for a Proto (source at +32: TString, its chars at +16;
 * linedefined +60, lastlinedefined +64), the address's name for a C function */
static void fn_name(uint32_t f, int c, char *out, size_t cap) {
  if (c) {
    dcr_addr_name(f, out, cap);
    return;
  }
  uint32_t src = 0, a = 0, b = 0;
  char chunk[48] = "?";
  if (rd32(f + 32, &src) && src && dcr_readable(src + 16, 1)) {
    size_t k = 0;
    const char *t = (const char *)(uintptr_t)(src + 16);
    while (k + 1 < sizeof chunk && dcr_readable(src + 16 + (uint32_t)k, 1) && t[k] >= 0x20 && t[k] < 0x7f)
      chunk[k] = t[k], k++;
    chunk[k] = 0;
    if (!k)
      snprintf(chunk, sizeof chunk, "?");
  }
  rd32(f + 60, &a);
  rd32(f + 64, &b);
  snprintf(out, cap, "lua %s:%u-%u", chunk, (unsigned)a, (unsigned)b);
}

static void sample(void) {
  if (g_n >= MAX_SAMPLES)
    return;
  const int mode = g_abse_mode;
  b_pause_lock();
  if (R_SUCCEEDED(svcSetThreadActivity(g_main, ThreadActivity_Paused))) {
    KCtx ctx;
    /* (the pause holds once the thread leaves its core: a few tries) */
    for (int k = 0; k < 4; k++) {
      if (R_SUCCEEDED(get_ctx(&ctx, g_main))) {
        g_pc[g_n] = (uint32_t)ctx.pc;
        g_mode[g_n] = (uint8_t)mode;
        lua_stack(g_n); /* (still paused: its Lua stack holds still) */
        g_n++;
        break;
      }
      svcSleepThread(20000);
    }
    svcSetThreadActivity(g_main, ThreadActivity_Runnable);
  }
  b_pause_unlock();
}

typedef struct {
  uint32_t at;
  int n;
} Bucket;

static int by_count(const void *a, const void *b) { return ((const Bucket *)b)->n - ((const Bucket *)a)->n; }

/* one group's samples (menus: the script's mode 1; levels: 2-6), busiest first */
static void report(const char *what, int lo, int hi, double secs) {
  static Bucket b[MAX_SAMPLES];
  int nb = 0, total = 0;
  for (int i = 0; i < g_n; i++) {
    if (g_mode[i] < lo || g_mode[i] > hi)
      continue;
    total++;
    const uint32_t at = g_pc[i] & ~0xffu;
    int k = 0;
    while (k < nb && b[k].at != at)
      k++;
    if (k == nb)
      b[nb++] = (Bucket){at, 0};
    b[k].n++;
  }
  if (total < 50)
    return;
  qsort(b, (size_t)nb, sizeof b[0], by_count);
  debugPrintf("[prof] %s: %d samples of the frame thread in %.1f s, the busiest code (256 bytes each):\n", what,
              total, secs);
  for (int k = 0; k < nb && k < TOP; k++) {
    char name[160];
    dcr_addr_name(b[k].at, name, sizeof name);
    debugPrintf("[prof]   %5.1f%%  %s\n", 100.0 * b[k].n / total, name);
  }
}

/* the game's Lua functions in one group's samples: busiest themselves
 * (self: the innermost Lua function, with the C under it) and with what
 * they call (incl: anywhere in the six) */
typedef struct {
  uint32_t f;
  uint8_t c;
  int self, incl;
} LFn;
static int by_self(const void *a, const void *b) { return ((const LFn *)b)->self - ((const LFn *)a)->self; }
static int by_incl(const void *a, const void *b) { return ((const LFn *)b)->incl - ((const LFn *)a)->incl; }

static void report_lua(const char *what, int lo, int hi) {
  static LFn t[1024];
  int nt = 0, total = 0;
  for (int i = 0; i < g_n; i++) {
    if (g_mode[i] < lo || g_mode[i] > hi)
      continue;
    total++;
    int self_done = 0;
    for (int d = 0; d < DEPTH; d++) {
      const uint32_t f = g_fn[i][d];
      if (!f)
        continue;
      int dup = 0;
      for (int e = 0; e < d; e++)
        dup |= g_fn[i][e] == f;
      int k = 0;
      while (k < nt && !(t[k].f == f && t[k].c == g_fc[i][d]))
        k++;
      if (k == nt) {
        if (nt == (int)(sizeof t / sizeof t[0]))
          continue;
        t[nt++] = (LFn){f, g_fc[i][d], 0, 0};
      }
      if (!dup)
        t[k].incl++;
      if (!self_done && !g_fc[i][d]) {
        t[k].self++;
        self_done = 1;
      }
    }
  }
  if (total < 50 || !nt)
    return;
  char name[160];
  qsort(t, (size_t)nt, sizeof t[0], by_self);
  debugPrintf("[prof] %s, the game's Lua: busiest themselves (and the C under them)\n", what);
  for (int k = 0; k < nt && k < 10 && t[k].self; k++) {
    fn_name(t[k].f, t[k].c, name, sizeof name);
    debugPrintf("[prof]   self %5.1f%%  %s\n", 100.0 * t[k].self / total, name);
  }
  qsort(t, (size_t)nt, sizeof t[0], by_incl);
  debugPrintf("[prof] %s, the game's Lua: busiest with what they call\n", what);
  for (int k = 0; k < nt && k < 12; k++) {
    fn_name(t[k].f, t[k].c, name, sizeof name);
    debugPrintf("[prof]   incl %5.1f%%  %s\n", 100.0 * t[k].incl / total, name);
  }
}

static void run(void *arg) {
  (void)arg;
  for (;;) {
    svcSleepThread((s64)EVERY_NS);
    g_n = 0;
    const u64 t0 = armGetSystemTick();
    while (armTicksToNs(armGetSystemTick() - t0) < WINDOW_NS && g_n < MAX_SAMPLES) {
      sample();
      svcSleepThread(STEP_NS);
    }
    const double secs = (double)armTicksToNs(armGetSystemTick() - t0) / 1e9;
    report("menus", ABSE_MODE_MENU, ABSE_MODE_MENU, secs);
    report_lua("menus", ABSE_MODE_MENU, ABSE_MODE_MENU);
    report("levels", ABSE_MODE_AIM, ABSE_MODE_ENDED, secs);
  }
}

/* from the frame thread, once its first picture is up */
void abse_prof_start(void) {
  if (!dcr_config()->profile || g_main != INVALID_HANDLE)
    return;
  g_main = threadGetCurHandle();
  if (R_FAILED(threadCreate(&g_thread, run, NULL, NULL, 0x4000, 0x2A, -2)) || R_FAILED(threadStart(&g_thread))) {
    debugPrintf("[prof] no sampler thread\n");
    return;
  }
  debugPrintf("[prof] sampling the frame thread 3 s every 45 s ([debug] profile)\n");
}
