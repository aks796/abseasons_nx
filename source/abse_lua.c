/* abse_lua.c -- the controller bridge into the game's Lua.
 *
 * Angry Birds Seasons' gameplay and menus are Lua 5.1 scripts (compiled,
 * encrypted, in the APK), and they read no gamepad: aiming, the camera and
 * every button are touch (the PC edition's keyboard handling is still there,
 * for little more than the back key). To play it the way Angry Birds Trilogy
 * plays on consoles, the port has to know where the bird sits on screen, how
 * far the rubber band stretches, whether a bird is in the air with its power
 * unused, and where the buttons of the current menu are. All of that is in
 * the game's Lua, so the port asks there:
 *
 *   - Lua's C API is inside libAngryBirdsSeasonsFull.so (statically linked,
 *     not exported). The functions it needs were located by hand in 6.6.2
 *     (the base library's luaL_Reg table at 0x80a448: luaB_loadstring,
 *     luaB_pcall and luaB_select lead to luaL_loadbuffer, lua_pcall and
 *     lua_gettop; lua_settop follows lua_gettop; luaL_checklstring's first
 *     call is lua_tolstring); their first two instruction words are checked
 *     before anything is used. Another build of the game fails the check, and
 *     the bridge stays off (touch and the pointer still work).
 *   - A way in, on the right thread and at a safe moment: before any Lua
 *     state exists, a few entries of the math library's luaL_Reg table
 *     (math.floor, min, max, abs, sqrt, sin, cos, atan2, random) are pointed
 *     at wrappers here. The game calls them all the time from its own Lua;
 *     the first call after each update request runs abse_ctl.lua's
 *     __abse.frame() -- inside the game's state, on the game's thread, with a
 *     Lua call already in progress -- and then does the real math. Nothing
 *     in the engine's code is changed.
 *   - abse_ctl.lua (built in: abse_res.S) returns one line of numbers, parsed
 *     into the snapshot abse_input.c reads (the level, the menu's buttons),
 *     and carries out the camera, pause, restart and paging requests queued
 *     here. From Angry Birds Forever's port (abf_lua.c, itself from Angry
 *     Birds Space's abs_lua.c), with Seasons' addresses. MIT.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>

#include "abse.h"
#include "dcr_config.h"
#include "so_util.h"
#include "util.h"

typedef struct lua_State lua_State;
typedef int (*lua_CFunction)(lua_State *L);

extern const char abse_ctl_lua[]; /* abse_res.S */
extern const uint32_t abse_ctl_lua_size;

/* ------------------------------------------------ 6.6.2's Lua, located */
typedef struct {
  const char *name;
  uint32_t off;         /* in libAngryBirdsSeasonsFull.so */
  uint32_t w0, w1;      /* its first two instructions (ARM) */
} Fn;

enum { F_LOADBUFFER, F_PCALL, F_GETTOP, F_SETTOP, F_TOLSTRING, F_COUNT };
static const Fn k_fn[F_COUNT] = {
    [F_LOADBUFFER] = {"luaL_loadbuffer", 0x57f454, 0xe52de004, 0xe24dd00c},
    [F_PCALL] = {"lua_pcall", 0x58c6bc, 0xe3530000, 0xe92d4030},
    [F_GETTOP] = {"lua_gettop", 0x5890d0, 0xe5902008, 0xe590300c},
    [F_SETTOP] = {"lua_settop", 0x5890e4, 0xe3510000, 0xba00000b},
    [F_TOLSTRING] = {"lua_tolstring", 0x58a7bc, 0xe92d4070, 0xe2515000},
};
#define MATHLIB_REG 0x80a2e0 /* static const luaL_Reg mathlib[] (lmathlib.c), in the data segment */
#define MATHLIB_N 28

static int (*p_loadbuffer)(lua_State *L, const char *buf, size_t sz, const char *name);
static int (*p_pcall)(lua_State *L, int nargs, int nresults, int errfunc);
static int (*p_gettop)(lua_State *L);
static void (*p_settop)(lua_State *L, int idx);
static const char *(*p_tolstring)(lua_State *L, int idx, size_t *len);

/* ------------------------------------------------ the math wrappers */
static void tick(lua_State *L);

#define HOOKS(X) X(floor) X(min) X(max) X(abs) X(sqrt) X(sin) X(cos) X(atan2) X(random)
/* (the game calls these thousands of times an update, its menus' layout
 * most: the universe that already ran this update returns at once) */
static volatile uint32_t g_want; /* (below) */
static void *global_of(lua_State *L);
static void *g_ran_G;
static uint32_t g_ran_want = 0xffffffffu;
#define DEF(n)                                                                   \
  static lua_CFunction o_##n;                                                    \
  static int h_##n(lua_State *L) {                                               \
    if (g_ran_want != g_want || global_of(L) != g_ran_G)                         \
      tick(L);                                                                   \
    return o_##n(L);                                                             \
  }
HOOKS(DEF)
#undef DEF

static const struct {
  const char *name;
  lua_CFunction hook;
  lua_CFunction *orig;
} k_hooks[] = {
#define ROW(n) {#n, h_##n, &o_##n},
    HOOKS(ROW)
#undef ROW
};

/* ------------------------------------------------ state */
static int g_enabled;                 /* verified and installed */
static volatile uint32_t g_want;      /* bumped once per game update */
static int g_busy;                    /* inside our own Lua (re-entry) */
static int g_failed;                  /* the script would not load */
static Mutex g_lock;                  /* g_snap, g_cmd */
static AbseLuaState g_snap;
static int g_cmds[8], g_ncmds;
static float g_pan, g_pany, g_zoom;
static volatile int g_focus_id; /* the controller's focused item (outlined) */
static volatile int g_reveal_id; /* the item a push moved the focus onto, off the screen */
static int g_dump;              /* log the next report whole (abse_lua_command(-1)) */

/* One entry per Lua universe (global_State): the script is loaded in each,
 * and only the game's (the one with the menus) receives requests. */
typedef struct {
  void *G;
  uint32_t done;
  int loaded, is_game;
} Uni;
static Uni g_uni[6];

static void *global_of(lua_State *L) { return *(void **)((char *)L + 16); /* L->l_G */ }

static Uni *uni_for(void *G) {
  for (unsigned i = 0; i < sizeof g_uni / sizeof g_uni[0]; i++)
    if (g_uni[i].G == G)
      return &g_uni[i];
  for (unsigned i = 0; i < sizeof g_uni / sizeof g_uni[0]; i++)
    if (!g_uni[i].G) {
      g_uni[i].G = G;
      debugPrintf("[lua] a Lua universe (%p): the controller script goes in\n", G);
      return &g_uni[i];
    }
  return NULL;
}

int abse_lua_active(void) { return g_enabled && !g_failed && g_snap.valid; }

void abse_lua_snapshot(AbseLuaState *out) {
  mutexLock(&g_lock);
  *out = g_snap;
  mutexUnlock(&g_lock);
}

void abse_lua_command(int cmd) {
  mutexLock(&g_lock);
  if (g_ncmds < (int)(sizeof g_cmds / sizeof g_cmds[0]))
    g_cmds[g_ncmds++] = cmd;
  mutexUnlock(&g_lock);
}

void abse_lua_set_analog(float x, float y, float zoom) {
  g_pan = x;
  g_pany = y;
  g_zoom = zoom;
}

void abse_lua_frame_tick(void) { g_want++; }

void abse_lua_set_focus(int id) { g_focus_id = id; }

void abse_lua_set_reveal(int id) { g_reveal_id = id; }
/* L/R on the episode page (-1 the season left of the focused pack's, -2
 * right), handed to the script once */
static volatile int g_year_tab;
void abse_lua_set_year_tab(int id) { g_year_tab = id; }

static volatile int g_touching;
void abse_lua_set_touching(int on) { g_touching = on; }
/* a button other than a direction was pressed since the script last ran:
 * it scans the screen in full for a moment (things open) */
static volatile int g_input;
void abse_lua_note_input(void) { g_input = 1; }

/* ------------------------------------------------ the script's answer */
static float next_f(const char **p) {
  char *end;
  float v = strtof(*p, &end);
  *p = end;
  return v;
}

/* the next space-separated word into out */
static void next_word(const char **p, char *out, size_t cap) {
  const char *s = *p;
  while (*s == ' ')
    s++;
  size_t n = 0;
  while (*s && *s != ' ') {
    if (n + 1 < cap)
      out[n++] = *s;
    s++;
  }
  out[n] = 0;
  *p = s;
}

/* "game mode sw sh ready bx by lx ly pull aiming special tx ty sig req
 *  fstate clock lkey flags n, then n items: x y w h ax ay shape prio id vis
 *  dis key role spr" (abse_ctl.lua's header) */
/* "note:..." words anywhere in the answer: lines for the log */
static void log_notes(const char *s) {
  for (const char *n = strstr(s, "note:"); n; n = strstr(n + 5, "note:")) {
    char line[600];
    size_t k = 0;
    for (const char *c = n + 5; *c && *c != ' ' && *c != ',' && k + 1 < sizeof line; c++)
      line[k++] = *c == '_' ? ' ' : *c;
    line[k] = 0;
    if (k)
      debugPrintf("[lua] %s\n", line);
  }
}

/* s: the report; list: its items (a second string: the script hands back
 * the same one while nothing on the screen moves, and then it is not read
 * again -- the last items are kept) */
static void parse(const char *s, const char *list, Uni *u) {
  /* (static: 256 items are too many for the game's stack, deep in its Lua;
   * one report at a time -- g_busy) */
  static AbseLuaState st;
  static char last_list[16384];
  static int last_n = -1;
  memset(&st, 0, sizeof st);
  const char *p = s;
  log_notes(s);
  int was = u->is_game;
  u->is_game = (int)next_f(&p);
  if (!u->is_game)
    return; /* another state (a loader), or the game's before its menus: nothing to show */
  if (!was)
    debugPrintf("[lua] the game's menus are up: the controller script sees them\n");
  st.valid = 1;
  st.mode = (int)next_f(&p);
  st.scr_w = next_f(&p);
  st.scr_h = next_f(&p);
  int ready = (int)next_f(&p);
  const float W = (float)abse_surface_w(), H = (float)abse_surface_h();
  float bx = next_f(&p), by = next_f(&p), lx = next_f(&p), ly = next_f(&p);
  st.pull = next_f(&p) * W;
  st.aiming = (int)next_f(&p);
  st.special = (int)next_f(&p);
  float tx = next_f(&p), ty = next_f(&p);
  st.bird_x = bx * W, st.bird_y = by * H;
  st.sling_x = lx >= 0 ? lx * W : -1, st.sling_y = ly >= 0 ? ly * H : -1;
  if (!ready && st.mode == ABSE_MODE_AIM && !st.aiming)
    st.mode = ABSE_MODE_WAIT;
  char req[160];
  next_word(&p, st.sig, sizeof st.sig);
  next_word(&p, req, sizeof req);
  {
    /* the focused button as drawn now: id:scale:pu:pv (thousandths) */
    char f[80];
    next_word(&p, f, sizeof f);
    int id = 0, sc = 1000, pu = 500, pv = 500;
    if (f[0] != '-' && sscanf(f, "%d:%d:%d:%d", &id, &sc, &pu, &pv) >= 1) {
      st.fstate_id = id;
      st.fscale = (float)sc / 1000.0f;
      st.fpu = (float)pu / 1000.0f, st.fpv = (float)pv / 1000.0f;
    }
  }
  {
    /* a season's pack to focus: seq:id, or '-' */
    char f[40];
    next_word(&p, f, sizeof f);
    if (f[0] != '-')
      sscanf(f, "%d:%d:%d", &st.pick_seq, &st.pick_id, &st.pick_tab);
  }
  const float clock = next_f(&p);
  st.level_key = (int)next_f(&p);
  st.flags = (int)next_f(&p);
  int n = (int)next_f(&p);
  if (n > ABSE_MAX_ITEMS)
    n = ABSE_MAX_ITEMS;
  if (n < 0)
    n = 0;
  if (list && n == last_n && !strcmp(list, last_list)) {
    memcpy(st.items, g_snap.items, sizeof st.items[0] * (size_t)n);
    goto items_done;
  }
  if (list) {
    p = list;
    const size_t len = strlen(list);
    if (len < sizeof last_list) {
      memcpy(last_list, list, len + 1);
      last_n = n;
    } else {
      last_n = -1;
    }
  }
  for (int i = 0; i < n; i++) {
    AbseItem *r = &st.items[i];
    r->x = next_f(&p) * W;
    r->y = next_f(&p) * H;
    r->w = next_f(&p) * W;
    r->h = next_f(&p) * H;
    r->ax = next_f(&p) * W;
    r->ay = next_f(&p) * H;
    const int shape = (int)next_f(&p);
    r->round = shape & 1;
    r->strip = shape >> 1 & 1;
    r->prio = (int)next_f(&p);
    r->id = (int)next_f(&p);
    r->vis = (int)next_f(&p);
    r->disabled = (int)next_f(&p);
    r->key = (int)next_f(&p);
    r->role = (int)next_f(&p);
    /* SPRITE:flip, or '-' */
    char w[48];
    next_word(&p, w, sizeof w);
    char *c = strchr(w, ':');
    if (c && w[0] != '-') {
      *c++ = 0;
      r->flip = atoi(c);
      snprintf(r->spr, sizeof r->spr, "%.39s", w);
    }
  }
items_done:
  st.nitems = n;
  mutexLock(&g_lock);
  /* a HUD button to press (restart): abse_input.c taps it before the next
   * update -- never from in here, inside the game's frame */
  st.tap_x = g_snap.tap_x, st.tap_y = g_snap.tap_y, st.tap_seq = g_snap.tap_seq;
  if (tx >= 0 && ty >= 0) {
    st.tap_x = tx * W, st.tap_y = ty * H;
    st.tap_seq++;
  }
  st.frame = g_snap.frame + 1;
  g_snap = st;
  mutexUnlock(&g_lock);


  /* the game's clock (the sum of its update steps) against the real one,
   * every 10 s: is the game running at full speed? */
  {
    static u64 t0;
    static float c0 = -1;
    u64 now = armGetSystemTick();
    if (clock >= 0) {
      if (c0 < 0 || clock < c0) {
        c0 = clock, t0 = now;
      } else {
        double real = (double)armTicksToNs(now - t0) / 1e9;
        if (real >= 10.0) {
          double game = (double)(clock - c0);
          ABSE_VLOG("[lua] game clock: %.2f s in %.2f s (%.2fx real time)%s\n", game, real, game / real,
                      game / real < 0.9 ? " -- slow" : "");
          c0 = clock, t0 = now;
        }
      }
    }
  }

  if (dcr_config()->log_lua || g_dump) {
    static u64 last;
    static char last_sig[32];
    u64 now = armGetSystemTick();
    int changed = strcmp(last_sig, st.sig) != 0 || g_dump;
    if (changed || armTicksToNs(now - last) >= 1000000000ull) {
      last = now;
      snprintf(last_sig, sizeof last_sig, "%s", st.sig);
      debugPrintf("[lua] mode %d screen %.0fx%.0f bird %.0f,%.0f sling %.0f,%.0f pull %.0f aiming %d "
                  "special %d; %s flags %d, %d items\n",
                  st.mode, (double)st.scr_w, (double)st.scr_h, (double)st.bird_x, (double)st.bird_y,
                  (double)st.sling_x, (double)st.sling_y, (double)st.pull, st.aiming, st.special, st.sig,
                  st.flags, st.nitems);
      if (changed)
        for (int i = 0; i < st.nitems; i++) {
          const AbseItem *r = &st.items[i];
          debugPrintf("[lua]   item %d (id %d): %.0f,%.0f %.0fx%.0f %s prio %d%s%s\n", i, r->id, (double)r->x,
                      (double)r->y, (double)r->w, (double)r->h, r->round ? "round" : "box", r->prio,
                      r->vis ? "" : " (off screen)", r->disabled ? " (disabled)" : "");
        }
    }
  }
}

static void lua_error(lua_State *L, const char *what) {
  static int logged;
  if (logged++ < 8) {
    const char *msg = p_tolstring(L, -1, NULL);
    debugPrintf("[lua] %s: %s\n", what, msg ? msg : "(no message)");
  }
}

/* What the controller script costs the game's frame, and how even the
 * frames are: every 10 s, the script's average and worst time per update and
 * the updates more than 20 ms apart (a dropped frame at 60 fps). Logged
 * always while it matters (the script over 3 ms on average or 10 ms at
 * worst, or frames dropped), every time with [debug] log_lua. */
static volatile u64 g_script_ticks; /* the script's time since abse_lua_script_ticks_take */
u64 abse_lua_script_ticks_take(void) { return __atomic_exchange_n(&g_script_ticks, 0, __ATOMIC_RELAXED); }

static void script_timing(u64 t0, u64 t1) {
  static u64 since, last, sum, worst;
  static unsigned n, late;
  __atomic_fetch_add(&g_script_ticks, t1 - t0, __ATOMIC_RELAXED);
  if (!since)
    since = t0;
  const u64 took = t1 - t0;
  sum += took;
  if (took > worst)
    worst = took;
  n++;
  if (last && armTicksToNs(t0 - last) > 20000000ull)
    late++;
  last = t0;
  const u64 span = armTicksToNs(t1 - since);
  if (span < 10000000000ull)
    return;
  const double avg = (double)armTicksToNs(sum) / 1e6 / n, max = (double)armTicksToNs(worst) / 1e6;
  if (dcr_config()->log_lua || avg > 3.0 || max > 10.0 || late > 5)
    debugPrintf("[lua] script: %.2f ms per update on average, %.2f ms at worst (%u updates in %.1f s, %u more "
                "than 20 ms apart)\n",
                avg, max, n, (double)span / 1e9, late);
  since = t1, sum = worst = 0, n = late = 0;
}

/* the game's Lua state, as it last called in (for abse_prof.c's look at its
 * call stack) */
static void *volatile g_game_L;
void *abse_lua_game_state(void) { return g_game_L; }

/* Inside the game's Lua, on its thread: at most once per update per universe. */
static void tick(lua_State *L) {
  if (g_busy || g_failed)
    return;
  Uni *u = uni_for(global_of(L));
  uint32_t want = g_want;
  if (u && u->done == want) {
    g_ran_G = u->G, g_ran_want = want;
    return;
  }
  if (!u)
    return;
  g_busy = 1;
  u->done = want;
  int top = p_gettop(L);
  if (!u->loaded) {
    if (p_loadbuffer(L, abse_ctl_lua, abse_ctl_lua_size, "=abse_ctl") != 0 || p_pcall(L, 0, 0, 0) != 0) {
      lua_error(L, "the controller script did not load");
      g_failed = 1;
      p_settop(L, top);
      g_busy = 0;
      return;
    }
    u->loaded = 1;
    p_settop(L, top);
  }
  int cmd = 0;
  if (u->is_game) {
    mutexLock(&g_lock);
    if (g_ncmds) {
      cmd = g_cmds[0];
      memmove(&g_cmds[0], &g_cmds[1], sizeof g_cmds[0] * (size_t)--g_ncmds);
    }
    mutexUnlock(&g_lock);
    if (cmd == -1) {
      g_dump = 1;
      cmd = 0;
    }
  }
  /* flags: 1 the menu's items, 2 the log line once a second, 4 the focused
   * button as drawn (its press), 8 the free shop, 16 a finger is on the
   * screen, 32 a button was pressed (not a direction), 64 every hat in the
   * journal */
  const DcrConfig *cfg = dcr_config();
  int flags = 1 | (cfg->log_lua ? 2 : 0) | (cfg->focus_outline ? 4 : 0) | (cfg->free_shop ? 8 : 0) |
              (g_touching ? 16 : 0) | (u->is_game && g_input ? 32 : 0) | (cfg->all_bird_wear ? 64 : 0);
  if (u->is_game)
    g_input = 0;
  const u64 t_start = armGetSystemTick();
  char chunk[192];
  const int year_tab = u->is_game ? __atomic_exchange_n(&g_year_tab, 0, __ATOMIC_RELAXED) : 0;
  int len = snprintf(chunk, sizeof chunk, "return __abse.frame(%d,%.3f,%.3f,%.3f,%d,%d,%d,%d)", cmd,
                     u->is_game ? (double)g_pan : 0.0, u->is_game ? (double)g_pany : 0.0,
                     u->is_game ? (double)g_zoom : 0.0, flags, g_focus_id, g_reveal_id, year_tab);
  if (p_loadbuffer(L, chunk, (size_t)len, "=abse_frame") == 0 && p_pcall(L, 0, 2, 0) == 0) {
    const char *s = p_tolstring(L, -2, NULL);
    const char *list = p_tolstring(L, -1, NULL);
    if (s)
      parse(s, list, u);
  } else {
    lua_error(L, "__abse.frame failed");
  }
  p_settop(L, top);
  if (u->is_game) {
    script_timing(t_start, armGetSystemTick());
    g_game_L = L;
  }
  /* the script's whole view, line by line (the test script's "lua") */
  if (g_dump && u->is_game) {
    static const char k_dump[] = "return __abse.dump()";
    if (p_loadbuffer(L, k_dump, sizeof k_dump - 1, "=abse_dump") == 0 && p_pcall(L, 0, 1, 0) == 0) {
      const char *s = p_tolstring(L, -1, NULL);
      while (s && *s) {
        const char *e = strchr(s, '\n');
        int n = e ? (int)(e - s) : (int)strlen(s);
        debugPrintf("[lua:dump] %.*s\n", n, s);
        s = e ? e + 1 : NULL;
      }
    } else {
      lua_error(L, "__abse.dump failed");
    }
    p_settop(L, top);
    g_dump = 0;
  }
  g_busy = 0;
}

/* ------------------------------------------------ installing */
void abse_lua_install(void) {
  if (!dcr_config()->lua_bridge) {
    debugPrintf("[lua] the controller bridge is off (config.ini [debug] lua_bridge)\n");
    return;
  }
  const uintptr_t base = (uintptr_t)g_mod_game.load_virtbase;
  for (int i = 0; i < F_COUNT; i++) {
    const uint32_t *w = (const uint32_t *)(base + k_fn[i].off);
    if (w[0] != k_fn[i].w0 || w[1] != k_fn[i].w1) {
      debugPrintf("[lua] %s is not where 6.6.2 has it (%08lx %08lx): the controller bridge is off; "
                  "touch and the pointer still work\n",
                  k_fn[i].name, (unsigned long)w[0], (unsigned long)w[1]);
      return;
    }
  }
  p_loadbuffer = (void *)(base + k_fn[F_LOADBUFFER].off);
  p_pcall = (void *)(base + k_fn[F_PCALL].off);
  p_gettop = (void *)(base + k_fn[F_GETTOP].off);
  p_settop = (void *)(base + k_fn[F_SETTOP].off);
  p_tolstring = (void *)(base + k_fn[F_TOLSTRING].off);

  /* luaL_Reg mathlib[]: {name, func} pairs, relocated to this address */
  struct {
    const char *name;
    lua_CFunction func;
  } *reg = (void *)(base + MATHLIB_REG);
  int n = 0;
  for (int i = 0; i < MATHLIB_N; i++) {
    if (!reg[i].name || (uintptr_t)reg[i].name < base || (uintptr_t)reg[i].name >= base + g_mod_game.load_size) {
      debugPrintf("[lua] the math library table is not where 6.6.2 has it: the bridge is off\n");
      return;
    }
    for (unsigned k = 0; k < sizeof k_hooks / sizeof k_hooks[0]; k++)
      if (!strcmp(reg[i].name, k_hooks[k].name)) {
        *k_hooks[k].orig = reg[i].func;
        reg[i].func = k_hooks[k].hook;
        n++;
      }
  }
  if (n != (int)(sizeof k_hooks / sizeof k_hooks[0])) {
    debugPrintf("[lua] only %d of the math functions found: the bridge is off\n", n);
    for (int i = 0; i < MATHLIB_N; i++)
      for (unsigned k = 0; k < sizeof k_hooks / sizeof k_hooks[0]; k++)
        if (reg[i].func == k_hooks[k].hook)
          reg[i].func = *k_hooks[k].orig;
    return;
  }
  g_enabled = 1;
  debugPrintf("[lua] controller bridge installed (%d math functions, script %u bytes)\n", n,
              (unsigned)abse_ctl_lua_size);
}
