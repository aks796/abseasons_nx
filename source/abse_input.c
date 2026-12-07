/* abse_input.c -- Switch controllers and the touchscreen as the game's input.
 *
 * The engine takes touches (MyInputHandler.nativeInput(action, x, y, id):
 * 0 down, 1 up, 2 move, in surface pixels) and keys (nativeKeyInput: Android
 * keycodes, BACK = 4). The touchscreen is passed straight through. The
 * controllers play one of two ways, R switching between them in a level:
 *
 * CONSOLE (the default): the way Angry Birds Trilogy plays on consoles,
 * turned into touches with what the controller script sees in the game
 * (abse_lua.c / abse_ctl.lua: where the bird sits, how far the band stretches,
 * whether a bird is flying with its power unused, the menu's buttons):
 *
 *   In a level
 *     Left stick   pull the bird back and aim (config.ini [controls] aim:
 *                  pull = the bird goes where the stick points, as in
 *                  Trilogy; push = the stick points where it will fly).
 *                  Letting go returns it to the slingshot.
 *     D-pad        with a bird pulled back: fine aim -- up/down raise and
 *                  lower the shot, left/right less/more power; the aim then
 *                  stays when the stick is let go. Otherwise left/right move
 *                  the camera to the slingshot / the target.
 *     A            launch the bird; while it flies, A again: its power (a
 *                  tap). The stick has to come back to the middle before
 *                  it takes the next bird. A power aimed where it is
 *                  touched (the Teleport bird goes where the finger
 *                  lifts): the hand comes out at the bird, the left stick
 *                  moves it, A uses the power there -- as in Angry Birds
 *                  Space's port.
 *     B            let go of the bird without shooting (it does not pause)
 *     Right stick  left / right move the view along the level at its height,
 *                  up / down zoom in / out with the ground kept at the
 *                  bottom (inside the level); ZL / ZR zoom out / in
 *     Y            the game's own camera again: it follows the bird if one
 *                  is out, else shows the slingshot (after a shot it comes
 *                  back to the slingshot by itself unless the right stick
 *                  moved it)
 *     L            camera: slingshot / target in turn
 *     X (hold)     restart the level
 *     -            the level's own menu: the power-ups, the Mighty Eagle,
 *                  the power birds (a focus ring; A uses one; - or B
 *                  closes it)
 *     +            pause / resume
 *   Menus, the pause page, the level's end
 *     D-pad / left stick  move between the buttons, locked levels too, in 8
 *                  directions; held, the moves repeat, quickening (a world's
 *                  episodes go by fast), and a scrolling page goes straight
 *                  to the button the focus is on, the focus moving on while
 *                  it slides. A ring along the button's own outline, read
 *                  from its sprite (abse_shape.c, kept on the card once
 *                  worked out); past the last button of a page, the next
 *                  page. A popup takes the focus, on its best button.
 *     A / B / L R  press a button the way a finger does: in while held (the
 *                  game shows it pushed in), the game acts and clicks when
 *                  let go. A the focused button; B the screen's back or
 *                  close button (else the game's back; on the pause page
 *                  Resume, as +; never "quit?" from the main menu,
 *                  where B closes an open options / links slider); L / R
 *                  (ZL / ZR) the page arrows, or the shop's power-up icons
 *                  (else the previous / next page). In the credits up /
 *                  down scroll them, quickening.
 *                  A finger's page turn stays: the next button press brings
 *                  the focus onto the page on the screen.
 *     Right stick  the pointer
 *
 * CURSOR: a pointer (Angry Birds Space's port's hand, abse_cursor.c): the
 * stick moves it, A / ZL / ZR touch and drag, B back, L centres it, + hides
 * it, - gyro. It is also what the controller does when the script cannot see
 * the game (another build of it, or [debug] lua_bridge = false).
 *
 * The game's dialogs (abse_dialog.c) take the controller while they are up.
 *
 * Synthesised touches use pointer id 0, as a first finger does, and are held
 * off while a real finger is on the screen. Runs on the engine's update
 * thread, right before each nativeUpdate; the pictures (focus ring, pointer,
 * restart bar, messages) are drawn on the render thread before each present.
 * From Angry Birds Space's port, where these controls were tuned on hardware.
 * MIT.
 */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <switch.h>

#include "abse.h"
#include "dcr_config.h"
#include "rt_pad.h"
#include "util.h"

int abse_verbose; /* (abse.h: ABSE_VLOG) */

#define ACT_DOWN 0
#define ACT_UP 1
#define ACT_MOVE 2
#define KEY_BACK 4
#define SYN_ID 0

/* Slingshot.lua: the band's full stretch (getRubberBandMaxLength, 2.2 +
 * 3.2) and the pull a release must pass to shoot
 * (isStretchedEnoughToShootBird: more than 2), in physics units */
#define BAND_MAX 5.4f
#define BAND_CANCEL 2.0f

typedef void (*fn_input)(void *env, void *thiz, jint action, jfloat x, jfloat y, jint id);
typedef void (*fn_key)(void *env, void *thiz, jint code, jint event, jint unicode, jint device);

static struct {
  fn_input input;
  fn_key key;
  JObj *handler;
} N;

static PadState g_pad;
static int g_ready;
/* the script's last report (static: 256 items) */
static AbseLuaState g_st;

const char *abse_cursor_step(PadState *pad, u64 down, u64 held, float mx, float my, u64 k_a, u64 k_b,
                            int real_touch, int menu);

/* ---------------------------------------------------------------- output */
void abse_touch(int action, float x, float y, int id) {
  if (N.input)
    N.input(g_jni_env, N.handler, action, x, y, id);
}

void abse_key(int keycode, int down) {
  if (N.key)
    N.key(g_jni_env, N.handler, keycode, down ? 1 : 0, 0, 1);
}

/* the one synthesised finger */
static struct {
  int down;
  float x, y;
  int up_next;  /* a tap: lift it on the next update */
} g_syn;

static void syn_down(float x, float y) {
  if (g_syn.down)
    abse_touch(ACT_UP, g_syn.x, g_syn.y, SYN_ID);
  g_syn.up_next = 0; /* (a tap's lift still due is done above: not this finger's) */
  g_syn.down = 1;
  g_syn.x = x, g_syn.y = y;
  abse_touch(ACT_DOWN, x, y, SYN_ID);
}
static void syn_move(float x, float y) {
  if (!g_syn.down)
    return;
  if (fabsf(x - g_syn.x) < 0.25f && fabsf(y - g_syn.y) < 0.25f)
    return;
  g_syn.x = x, g_syn.y = y;
  abse_touch(ACT_MOVE, x, y, SYN_ID);
}
static void syn_up(void) {
  if (!g_syn.down)
    return;
  g_syn.down = 0;
  abse_touch(ACT_UP, g_syn.x, g_syn.y, SYN_ID);
}
static void syn_tap(float x, float y) {
  syn_down(x, y);
  g_syn.up_next = 1;
}

/* abse_cursor.c's touches: 0 down, 1 up, 2 move */
void abse_input_syn(int phase, float x, float y) {
  if (phase == 0)
    syn_down(x, y);
  else if (phase == 2)
    syn_move(x, y);
  else {
    g_syn.x = x, g_syn.y = y;
    syn_up();
  }
}

/* ------------------------------------------------------------ the state */
#define MEMS 8
static struct {
  int scheme;      /* ABSE_SCHEME_* */
  /* aiming */
  int aiming;      /* our finger holds the bird */
  int held;        /* fine-aimed: the aim stays when the stick is let go */
  float ax, ay;    /* the pull, in units of a full stretch (screen axes) */
  int returning;   /* stick let go: easing back to the slingshot */
  int pending_up;  /* lift the finger on the next update */
  int launched;    /* a bird was just launched: no new grab until the stick rests */
  u64 launched_at;
  int pcur;        /* the aiming cursor is out (a flying bird's aimed power) */
  int cam_castle;  /* L: the camera was last sent to the target */
  u64 cam_back_at; /* when the camera was last sent back to the slingshot for a grab */
  /* menus */
  int focus_on;    /* an item is focused (and ringed) */
  int touch_mode;  /* the touchscreen was used last: no ring until a button */
  float fx, fy;    /* its centre (kept across frames: the list reorders) */
  AbseItem fitem;
  char sig[32];    /* the screen the focus is on */
  int moved;       /* the player moved the focus on this screen */
  u64 screen_at;   /* when this screen came */
  int mcursor;     /* menus: the pointer is out (the right stick brought it) */
  struct {
    char sig[32];
    float fx, fy;
    int key;       /* the button it was on (0: not a plain button) */
    u64 at;        /* when the screen was left */
  } mem[MEMS];     /* where the focus was on the last few screens */
  int mem_next;
  int nav_dir;     /* the direction held (1..8, 0 none) ... */
  u64 nav_next;    /* ... its next repeat ... */
  int nav_reps;    /* ... how many so far (they quicken) */
  int nav_block;   /* the push that brought the ring back from the pointer: not a move */
  int nav_pending; /* a move that had to wait (a page turning): tried again next update */
  int turn_logged; /* the wait for a turning page is in the log */
  u64 hidden_since; /* the focus went to an item off the screen (its page is turning) */
  u64 turn_since;   /* a page has been turning since */
  u64 repage;       /* ZL/ZR (or a push past the last item) turned the page: the focus follows */
  u64 retab;        /* a season tab pressed (L/R, ZL/ZR): the focus goes to the season's pack */
  int pick_done;    /* the script's last season pack answer taken (its seq) */
  int reveal_id;    /* a push put the focus on this item, off the screen: its page turns to it */
  u64 reveal_at;
  int key_restored; /* the focus came back to a button by its key on a new screen */
  /* restart hold */
  u64 x_since;
  int x_fired;
  u32 last_tap_seq;
  int real_touch;  /* a finger is on the screen */
} S;

static Mutex g_draw_lock;
static struct {
  int focus_on, cursor, restart;
  AbseItem fitem;
  const AbseShape *shape; /* the focused button's outline (NULL: its box) */
  int flip;              /* drawn mirrored: 1 across, 2 up-down */
  float scale, pu, pv;   /* drawn smaller while held down, about this point of its box */
  float restart_frac;
} g_draw;

static void release_bird(void) {
  syn_up();
  S.aiming = S.held = S.returning = S.pending_up = 0;
}

/* ------------------------------------------------------------- setup */
void abse_input_init(void) {
  abse_verbose = dcr_config()->log_lua;
  rt_pad_setup(RT_PAD_MAX_PLAYERS, 1); /* one player, standard styles (rt_pad.c) */
  padInitializeDefault(&g_pad);
  hidInitializeTouchScreen();
  N.input = (fn_input)abse_native("Java_com_rovio_fusion_MyInputHandler_nativeInput");
  N.key = (fn_key)abse_native("Java_com_rovio_fusion_MyInputHandler_nativeKeyInput");
  N.handler = jni_singleton("com/rovio/fusion/MyInputHandler");
  g_ready = N.input && N.key;
  S.scheme = dcr_config()->scheme;
  abse_test_init();
  if (dcr_config()->focus_outline)
    abse_shape_init();
  abse_cursor_init();
  abse_font_init();
  debugPrintf("[input] natives: touch %p key %p; controls: %s (aim %s)%s; R switches\n", (void *)N.input,
              (void *)N.key, S.scheme == ABSE_SCHEME_CURSOR ? "cursor" : "console",
              dcr_config()->aim == ABSE_AIM_PULL ? "pull" : "push", dcr_config()->swap_ab ? ", A/B swapped" : "");
}

/* ------------------------------------------------------------ touch */
static void touched_at(float x, float y);

/* (test_t: a scripted finger at test_x, test_y: abse_test.c, as the first
 * finger: the engine's cursor follows pointer 0) */
static void touchscreen(int test_t, float test_x, float test_y) {
  HidTouchScreenState ts = {0};
  static int active[16];
  static float lx[16], ly[16];
  int now[16] = {0};
  if (hidGetTouchScreenStates(&ts, 1) == 0)
    ts.count = 0;
  const float sx = (float)abse_surface_w() / 1280.0f, sy = (float)abse_surface_h() / 720.0f;
  int any = 0;
  const int count = ts.count < 9 ? ts.count : 9;
  for (int i = 0; i < count + test_t; i++) {
    const int scripted = i == count;
    int id = scripted ? 0 : (int)(ts.touches[i].finger_id % 10);
    float x = scripted ? test_x : ts.touches[i].x * sx, y = scripted ? test_y : ts.touches[i].y * sy;
    now[id] = 1;
    any = 1;
    if (!S.real_touch && g_syn.down) {
      /* a finger takes over from the controller's */
      release_bird();
    }
    if (!active[id]) {
      abse_touch(ACT_DOWN, x, y, id);
      if (!scripted)
        touched_at(x, y);
    } else if (x != lx[id] || y != ly[id]) {
      abse_touch(ACT_MOVE, x, y, id);
    }
    lx[id] = x, ly[id] = y;
    active[id] = 1;
  }
  for (int id = 0; id < 16; id++)
    if (active[id] && !now[id]) {
      abse_touch(ACT_UP, lx[id], ly[id], id);
      active[id] = 0;
    }
  S.real_touch = any;
  if (any && !S.touch_mode) {
    S.touch_mode = 1; /* touching: no ring until a button is used again */
    S.reveal_id = 0;
    if (S.focus_on)
      ABSE_VLOG("[nav] touch: the focus hides until a button is pressed\n");
  }
}

/* ------------------------------------------------------------ helpers */
static void dz(float *x, float *y, float d) {
  float m = sqrtf(*x * *x + *y * *y);
  if (m < d) {
    *x = *y = 0;
    return;
  }
  float s = (m > 1.0f ? 1.0f : m);
  float k = (s - d) / (1.0f - d) / m;
  *x *= k, *y *= k;
}

/* ----------------------------------------------------------- the level */
static void level(const AbseLuaState *st, u64 down, u64 held, float lsx, float lsy, float rsx, float rsy,
                  u64 k_a, u64 k_b) {
  const DcrConfig *cfg = dcr_config();
  if (!(st->mode == ABSE_MODE_FLIGHT && st->special == 2))
    S.pcur = 0;
  /* ---- camera: the right stick moves it along the level, ZR / ZL zoom ---- */
  float zoom = 0;
  if (held & HidNpadButton_ZR)
    zoom += 1.0f;
  if (held & HidNpadButton_ZL)
    zoom -= 1.0f;
  abse_lua_set_analog(rsx, rsy, zoom);
  if (down & HidNpadButton_L) {
    /* the slingshot's view and the target's, in turn */
    S.cam_castle = !S.cam_castle;
    abse_lua_command(S.cam_castle ? ABSE_CMD_CAMERA_CASTLE : ABSE_CMD_CAMERA_SLING);
  }
  if (down & HidNpadButton_Plus)
    abse_lua_command(ABSE_CMD_PAUSE);
  /* Y: the game's own camera again (the right stick's view let go): the
   * bird followed if one is out, else the slingshot's view */
  if (down & HidNpadButton_Y) {
    ABSE_VLOG("[level] Y: the game's camera\n");
    abse_lua_command(ABSE_CMD_CAMERA_DEFAULT);
  }
  if (down & HidNpadButton_Minus)
    abse_lua_command(ABSE_CMD_POWERUPS);
  /* X held half a second: restart */
  if (held & HidNpadButton_X) {
    if (!S.x_since)
      S.x_since = armGetSystemTick();
    if (!S.x_fired && armTicksToNs(armGetSystemTick() - S.x_since) >= 500000000ull) {
      S.x_fired = 1;
      if (S.aiming)
        release_bird();
      abse_lua_command(ABSE_CMD_RESTART);
    }
  } else {
    S.x_since = 0;
    S.x_fired = 0;
  }

  const float R = st->pull > 1.0f ? st->pull : abse_surface_h() * 0.12f;
  float sx = lsx, sy = -lsy; /* screen axes: y down */
  if (cfg->aim == ABSE_AIM_PUSH)
    sx = -sx, sy = -sy;
  float m = sqrtf(sx * sx + sy * sy);

  /* Just launched: the stick that aimed is usually still pushed, and for an
   * update or two the game still reports the bird as on the slingshot (the
   * report comes from before the release was seen). Taking the bird again
   * then puts a finger down on it in the air -- and a touch while a bird
   * flies is its power. So no grab until the stick has come back to the
   * middle, and not for 0.4 s in any case; A again is the power. */
  if (S.launched) {
    const u64 now = armGetSystemTick();
    if (m == 0.0f && armTicksToNs(now - S.launched_at) > 400000000ull)
      S.launched = 0;
  }

  /* ---- aiming ----
   * Each step is its own update, so the game's Lua sees it as a phone's
   * finger would be seen: the touch lands on the bird (the slingshot hit-tests
   * that spot), THEN the pull moves; the release happens where the last move
   * left the bird. */
  if (st->mode == ABSE_MODE_AIM || S.aiming) {
    const float ox = st->sling_x >= 0 ? st->sling_x : st->bird_x;
    const float oy = st->sling_y >= 0 ? st->sling_y : st->bird_y;
    if (S.pending_up) {
      /* the shot (or the let-go) decided last update: lift the finger now */
      S.pending_up = 0;
      release_bird();
      return;
    }
    if (!S.aiming && m > 0.0f && st->mode == ABSE_MODE_AIM && !S.real_touch && !S.launched) {
      if (st->bird_x < 0 || st->bird_y < 0 || st->bird_x > abse_surface_w() || st->bird_y > abse_surface_h()) {
        /* the camera is away from the slingshot: back to it first (a touch
         * can only take a bird it sees) */
        u64 now = armGetSystemTick();
        if (armTicksToNs(now - S.cam_back_at) > 600000000ull) {
          S.cam_back_at = now;
          S.cam_castle = 0;
          abse_lua_command(ABSE_CMD_CAMERA_SLING);
        }
        return;
      }
      /* grab the bird where it sits; the pull starts next update */
      syn_down(st->bird_x, st->bird_y);
      S.aiming = 1;
      S.held = S.returning = 0;
      S.ax = S.ay = 0;
      return;
    }
    if (S.aiming) {
      if (down & k_a) {
        /* launch from where the bird is now (under the cancel limit the
         * game would put it back: then keep aiming) */
        const float pull = sqrtf(S.ax * S.ax + S.ay * S.ay);
        if (pull * BAND_MAX > BAND_CANCEL) {
          release_bird();
          S.launched = 1;
          S.launched_at = armGetSystemTick();
          ABSE_VLOG("[level] A: launch (pull %.0f %%, aim %.0f deg)\n", (double)(pull * 100.0f),
                      (double)(atan2f(-S.ay, -S.ax) * 57.29578f));
          return;
        }
      } else if (down & k_b) {
        /* back to the slingshot, then let go: under the cancel limit the
         * game puts the bird back */
        S.returning = 1;
        S.held = 0;
      }
      if (m > 0.0f && !S.returning) {
        /* the stick's travel covers the pulls that fire: just past the
         * cancel limit up to a full stretch */
        const float lo = (BAND_CANCEL + 0.15f) / BAND_MAX, hi = 1.02f;
        float want = lo + (hi - lo) * m;
        float tx = sx / m * want, ty = sy / m * want;
        S.ax += (tx - S.ax) * 0.55f;
        S.ay += (ty - S.ay) * 0.55f;
        S.held = 0;
      } else if (m > 0.0f && S.returning && !(down & k_b)) {
        S.returning = 0; /* the stick again: aiming again */
      } else if (!S.held) {
        S.returning = 1;
      }
      /* fine aim with the D-pad: angle and power of the shot */
      int du = !!(down & HidNpadButton_Up) - !!(down & HidNpadButton_Down);
      int dp = !!(down & HidNpadButton_Right) - !!(down & HidNpadButton_Left);
      if ((du || dp) && !S.returning) {
        float len = sqrtf(S.ax * S.ax + S.ay * S.ay);
        if (len < 0.05f) {
          /* nothing yet: a level shot toward the target side */
          S.ax = st->bird_x <= abse_surface_w() * 0.5f ? -0.8f : 0.8f;
          S.ay = 0.0f, len = 0.8f;
        }
        float ang = atan2f(S.ay, S.ax);
        /* the shot goes the other way from the pull: "up" raises it */
        float fire_x = -S.ax;
        ang += (float)du * 0.0087f * cfg->aim_speed * (fire_x >= 0 ? 1.0f : -1.0f);
        len += (float)dp * 0.01f * cfg->aim_speed;
        if (len > 1.02f)
          len = 1.02f;
        if (len < 0.1f)
          len = 0.1f;
        S.ax = cosf(ang) * len, S.ay = sinf(ang) * len;
        S.held = 1;
      }
      if (S.returning) {
        S.ax *= 0.5f, S.ay *= 0.5f;
        if (fabsf(S.ax) < 0.02f && fabsf(S.ay) < 0.02f) {
          /* at the slingshot: lift next update, under the cancel limit */
          S.ax = S.ay = 0;
          syn_move(ox, oy);
          S.pending_up = 1;
          return;
        }
      }
      syn_move(ox + S.ax * R, oy + S.ay * R);
      return;
    }
  }

  /* ---- not aiming ---- */
  if (down & HidNpadButton_Left) {
    S.cam_castle = 0;
    abse_lua_command(ABSE_CMD_CAMERA_SLING);
  }
  if (down & HidNpadButton_Right) {
    S.cam_castle = 1;
    abse_lua_command(ABSE_CMD_CAMERA_CASTLE);
  }
  if (st->mode == ABSE_MODE_FLIGHT && st->special == 2) {
    /* a bird in the air whose power is aimed where it is touched (the
     * Teleport bird goes where the touch lifts): the hand comes out at the bird,
     * the left stick moves it, A uses the power there */
    if (!S.pcur) {
      S.pcur = 1;
      const float W = (float)abse_surface_w(), H = (float)abse_surface_h();
      const int on = st->bird_x >= 0 && st->bird_y >= 0 && st->bird_x < W && st->bird_y < H;
      abse_cursor_aim_start(on ? st->bird_x : W * 0.5f, on ? st->bird_y : H * 0.55f);
      ABSE_VLOG("[level] an aimed power: the hand is out\n");
    }
    abse_cursor_aim(lsx, lsy);
    if (down & k_a) {
      float x, y;
      abse_cursor_pos(&x, &y);
      ABSE_VLOG("[level] A: the bird's power, aimed at %.0f,%.0f\n", (double)x, (double)y);
      syn_tap(x, y);
      abse_cursor_click();
    }
    return;
  }
  if (down & k_a) {
    /* a bird in the air: its power. Otherwise a tap on the scene (tutorial
     * notes, skipping the camera tour) */
    if (st->special)
      ABSE_VLOG("[level] A: the bird's power\n");
    syn_tap(abse_surface_w() * 0.5f, abse_surface_h() * 0.55f);
  }
  /* B does not pause (+ does) */
}

/* ------------------------------------------------------------- menus */
static float icx(const AbseItem *r) { return r->x + r->w * 0.5f; }
static float icy(const AbseItem *r) { return r->y + r->h * 0.5f; }

/* a focus stop (the page arrows are not: L / R press them) */
static int is_stop(const AbseItem *r) { return r->role != ABSE_ROLE_PAGE_PREV && r->role != ABSE_ROLE_PAGE_NEXT; }

/* the item nearest (x, y), on the screen if any is, or -1 */
static int nearest(const AbseLuaState *st, float x, float y) {
  for (int pass_vis = 1; pass_vis >= 0; pass_vis--) {
    int best = -1;
    float bd = 1e18f;
    for (int i = 0; i < st->nitems; i++) {
      if (st->items[i].vis != pass_vis || !is_stop(&st->items[i]))
        continue;
      float dx = icx(&st->items[i]) - x, dy = icy(&st->items[i]) - y;
      float d = dx * dx + dy * dy;
      if (d < bd)
        bd = d, best = i;
    }
    if (best >= 0)
      return best;
  }
  return -1;
}

/* the item on the screen nearest (x, y) (kept on the screen), or -1 */
static int nearest_visible(const AbseLuaState *st, float x, float y) {
  const float W = abse_surface_w(), H = abse_surface_h();
  x = x < 0 ? 0 : x > W ? W : x, y = y < 0 ? 0 : y > H ? H : y;
  int n = -1;
  float bd = 1e18f;
  for (int i = 0; i < st->nitems; i++) {
    const AbseItem *it = &st->items[i];
    if (!it->vis || !is_stop(it))
      continue;
    float dx = icx(it) - x, dy = icy(it) - y, d = dx * dx + dy * dy;
    if (d < bd)
      bd = d, n = i;
  }
  return n;
}

/* the focused item in this frame's list: the same item (its id), or the
 * nearest */
static int refind(const AbseLuaState *st) {
  for (int i = 0; i < st->nitems; i++)
    if (st->items[i].id == S.fitem.id && S.fitem.id)
      return i;
  return nearest(st, S.fx, S.fy);
}

/* how far apart two spans are on one axis (0 when they overlap) */
static float span_gap(float a0, float a1, float b0, float b1) {
  return b0 > a1 ? b0 - a1 : a0 > b1 ? a0 - b1 : 0.0f;
}

/* The best item from the focus in direction (dx, dy) (8 directions), or -1.
 * By the items' boxes, not only their centres:
 *   straight -- in line first (the boxes overlap across the move, or within
 *     35 degrees), the nearest edge to edge, one off to the side counting
 *     double; then anything within 60 degrees.
 *   diagonal -- anything that way on both axes, the nearest, those closer to
 *     the diagonal first.
 * Items on another page count only when nothing on this one does (one off to
 * the side within 60 degrees comes after them), and then the nearest that
 * way: the next page's near edge, not one in line far across it.
 * From a card on the episode strip, a push with any left / right in it goes
 * along the strip, to its cards only: past its first and last pack, nothing
 * (not up to the season tabs); up and down leave it. */
static int step(const AbseLuaState *st, float dx, float dy) {
  if (S.fitem.strip && dx != 0)
    dy = 0;
  const int straight = dx == 0 || dy == 0;
  const int along_strip = S.fitem.strip && dy == 0;
  const float len = sqrtf(dx * dx + dy * dy);
  if (len <= 0)
    return -1;
  dx /= len, dy /= len;
  const float cw = S.fitem.w > 0 ? S.fitem.w : 40, ch = S.fitem.h > 0 ? S.fitem.h : 40;
  const float c0x = S.fx - cw * 0.5f, c1x = S.fx + cw * 0.5f, c0y = S.fy - ch * 0.5f, c1y = S.fy + ch * 0.5f;
  int wide_vis = -1;
  for (int pass_vis = 1; pass_vis >= 0; pass_vis--) {
    int best = -1, wide = -1;
    float bs = 1e18f, ws = 1e18f;
    for (int i = 0; i < st->nitems; i++) {
      const AbseItem *it = &st->items[i];
      if (it->vis != pass_vis || it->id == S.fitem.id || !is_stop(it) || (along_strip && !it->strip))
        continue;
      const float vx = icx(it) - S.fx, vy = icy(it) - S.fy;
      const float along = vx * dx + vy * dy, across = fabsf(vx * dy - vy * dx);
      if (along < 8.0f)
        continue;
      if (straight && !pass_vis) {
        /* another page */
        if (across <= along * 1.73f) {
          const float d = sqrtf(vx * vx + vy * vy);
          if (d < bs)
            bs = d, best = i;
        }
      } else if (straight) {
        float edge = dx > 0 ? it->x - c1x : dx < 0 ? c0x - (it->x + it->w) : dy > 0 ? it->y - c1y : c0y - (it->y + it->h);
        if (edge < 0)
          edge = 0;
        const float side = dx != 0 ? span_gap(c0y, c1y, it->y, it->y + it->h) : span_gap(c0x, c1x, it->x, it->x + it->w);
        const float score = edge + side * 2.0f + across * 0.25f;
        if (side == 0 || across <= along * 0.70f) {
          if (score < bs)
            bs = score, best = i;
        } else if (across <= along * 1.73f && score < ws) {
          ws = score, wide = i;
        }
      } else {
        if (vx * dx <= 4.0f || vy * dy <= 4.0f)
          continue; /* not that way on both axes */
        const float dist = sqrtf(vx * vx + vy * vy);
        const float score = dist * (2.0f - along / dist); /* along / dist: 1 on the diagonal */
        if (score < bs)
          bs = score, best = i;
      }
    }
    if (best >= 0)
      return best;
    if (wide >= 0 && !(straight && pass_vis))
      return wide;
    if (wide >= 0)
      wide_vis = wide; /* off to the side on this page: after the next page's items straight on */
  }
  return wide_vis;
}

static const char *dir_name(float dx, float dy) {
  static const char *k[3][3] = {{"up-left", "left", "down-left"}, {"up", "-", "down"}, {"up-right", "right", "down-right"}};
  return k[(dx > 0) - (dx < 0) + 1][(dy > 0) - (dy < 0) + 1];
}

/* the buttons focused or touched last (their keys), the most recent first:
 * a screen made again (an episode page after its levels, a world's levels
 * after one of them) puts the focus back on the one that was used */
#define RECENT 16
static int g_recent[RECENT];

/* the button pressed last (A or B) and when: a screen that opens over the
 * same page (the main menu's sliders) keeps the focus on it */
static int g_pressed_id;
static u64 g_pressed_at;
static int g_pressed_role; /* (a back button: the screen it opens does not keep the focus on it) */
static int g_pressed_strip; /* (a card of the episode strip: its world opens on its newest level) */

/* the buttons used -- pressed with A, touched, the level played -- the most
 * recent first: a screen made again puts the focus back on the one used
 * there (the episode after its levels, the level left, the shop's category,
 * the main menu's shop button) */
#define USED 32
static int g_used[USED];
static u64 g_used_at[USED];

static void remember_used(int key) {
  if (!key)
    return;
  int i = 0;
  while (i < USED - 1 && g_used[i] != key)
    i++;
  memmove(&g_used[1], &g_used[0], sizeof g_used[0] * (size_t)i);
  memmove(&g_used_at[1], &g_used_at[0], sizeof g_used_at[0] * (size_t)i);
  g_used[0] = key;
  g_used_at[0] = armGetSystemTick();
}

static void remember_key(int key) {
  if (!key)
    return;
  int i = 0;
  while (i < RECENT - 1 && g_recent[i] != key)
    i++;
  memmove(&g_recent[1], &g_recent[0], sizeof g_recent[0] * (size_t)i);
  g_recent[0] = key;
}

static void focus_set(const AbseLuaState *st, int i) {
  const AbseItem *it = &st->items[i];
  if (it->id != S.fitem.id && it->role == ABSE_ROLE_BUTTON)
    remember_key(it->key);
  if (it->id != S.fitem.id || !S.focus_on)
    ABSE_VLOG("[input] focus: item %d (id %d) at %.0f,%.0f prio %d%s%s on %s (%d items)\n", i, it->id,
                (double)(it->x + it->w * 0.5f), (double)(it->y + it->h * 0.5f), it->prio,
                it->disabled ? " locked" : "", it->vis ? "" : " off-screen", st->sig, st->nitems);
  S.fx = icx(it);
  S.fy = icy(it);
  S.fitem = *it;
  S.focus_on = 1;
}

/* A finger went down on the screen: the button under it is remembered as
 * used (a level started by touch is where the focus comes back to), and the
 * focus moves onto it for when a button is pressed again. */
static void touched_at(float x, float y) {
  const AbseLuaState *st = &g_st;
  for (int i = 0; i < st->nitems; i++) {
    const AbseItem *it = &st->items[i];
    if (!it->vis || it->role != ABSE_ROLE_BUTTON || x < it->x || y < it->y || x > it->x + it->w || y > it->y + it->h)
      continue;
    remember_key(it->key);
    remember_used(it->key);
    if (st->sig[0] && !strcmp(st->sig, S.sig) && it->id != S.fitem.id) {
      S.fx = icx(it), S.fy = icy(it);
      S.fitem = *it;
      S.moved = 1;
    }
    return;
  }
}

/* the first focus on a screen: its best item (a popup's OK, Play...), the
 * one nearest the middle among equals */
static int best_item(const AbseLuaState *st) {
  int best = -1, bp = -1;
  float bd = 1e18f;
  const float mx = abse_surface_w() * 0.5f, my = abse_surface_h() * 0.5f;
  for (int i = 0; i < st->nitems; i++) {
    const AbseItem *it = &st->items[i];
    if (!it->vis || !is_stop(it))
      continue;
    float dx = icx(it) - mx, dy = icy(it) - my, d = dx * dx + dy * dy;
    if (it->prio > bp || (it->prio == bp && d < bd))
      best = i, bp = it->prio, bd = d;
  }
  return best;
}

/* a screen's first focus: its best item on the screen, or a better one off
 * it -- the game's pick (a world's newest open level, the pack last played:
 * priority 6 and up) on another page; *far says which */
static int first_choice(const AbseLuaState *st, int *far) {
  const int n = best_item(st);
  int f = -1;
  for (int i = 0; i < st->nitems; i++)
    if (!st->items[i].vis && is_stop(&st->items[i]) && st->items[i].prio >= 6 &&
        (n < 0 || st->items[i].prio > st->items[n].prio) && (f < 0 || st->items[i].prio > st->items[f].prio))
      f = i;
  *far = f >= 0;
  return f >= 0 ? f : n;
}

/* a new screen (or popup): remember where the focus was on the old one; on
 * the new one go back to where it was, or to its best item */
/* where the focus is on the screen showing, for when that screen comes back
 * (also while the game is busy between screens: round 7 dropped the focus
 * there before keeping its place, and came back to an old one -- the main
 * menu's gear after the shop, the episode page's second card after a world) */
static void mem_save(void) {
  if (!S.sig[0] || !S.focus_on)
    return;
  int slot = -1;
  for (int i = 0; i < MEMS; i++)
    if (!strcmp(S.mem[i].sig, S.sig))
      slot = i;
  if (slot < 0)
    slot = S.mem_next++ % MEMS;
  snprintf(S.mem[slot].sig, sizeof S.mem[slot].sig, "%s", S.sig);
  S.mem[slot].fx = S.fx, S.mem[slot].fy = S.fy;
  S.mem[slot].key = S.fitem.role == ABSE_ROLE_BUTTON ? S.fitem.key : 0;
  S.mem[slot].at = armGetSystemTick();
}

/* the focus onto the button of this key on this screen, if there is exactly
 * one (several of one name -- the shop's tabs -- say nothing); a locked one
 * only if allowed */
static int restore_key(const AbseLuaState *st, int key, int locked_ok, const char *what) {
  int found = -1, count = 0;
  for (int i = 0; i < st->nitems; i++)
    if (st->items[i].key == key && st->items[i].role == ABSE_ROLE_BUTTON) {
      found = i;
      count++;
    }
  if (count != 1 || (!locked_ok && st->items[found].disabled))
    return 0;
  focus_set(st, found);
  S.moved = 1;
  S.key_restored = 1;
  ABSE_VLOG("[nav] %s: back on the button %s (id %d)\n", st->sig, what, st->items[found].id);
  return 1;
}

/* the focus onto the button used most recently (after `since`) that this
 * screen has -- never a locked one */
static int restore_used(const AbseLuaState *st, u64 since, const char *what) {
  for (int r = 0; r < USED && g_used[r]; r++) {
    if (g_used_at[r] <= since)
      break; /* (most recent first) */
    if (restore_key(st, g_used[r], 0, what))
      return 1;
  }
  return 0;
}

static void screen_changed(const AbseLuaState *st) {
  mem_save();
  /* the same page with something slid out over it or taken away (the main
   * menu's options or links slider, opened or closed): the focus stays on
   * the button it is on, or else goes to the button just pressed (B on a
   * slider's button) -- never to where it was the last time this slider was
   * open (round 5 did that: the gear or the links button, pressed, sent the
   * ring to the shop's icon if it had been there before). After a back
   * button (the shop's back to its categories) the focus does not go to the
   * back button itself: then as a new screen. (Round 8 also let go of the
   * focused button after B: closing a slider sent the ring to its button.) */
  const char *ns = strchr(st->sig, '/'), *os = strchr(S.sig, '/');
  const int same_page = S.sig[0] && S.focus_on && ns && os && ns - st->sig == os - S.sig &&
                        !strncmp(st->sig, S.sig, (size_t)(ns - st->sig));
  snprintf(S.sig, sizeof S.sig, "%s", st->sig);
  S.moved = 0;
  S.reveal_id = 0;
  /* (a page turn asked for on the old screen is not this one's: the pushes
   * past the episode page's last card, the Golden Eggs, to reach it left
   * one waiting, and once the new screen settled it brought the focus from
   * the first egg, off the screen on the page it opens on, to the button
   * nearest it there: the back button. Nor is the old screen's time off it.) */
  S.repage = 0;
  S.hidden_since = 0;
  S.screen_at = armGetSystemTick();
  const int pressed =
      g_pressed_id && armTicksToNs(S.screen_at - g_pressed_at) < 2000000000ull ? g_pressed_id : 0;
  if (same_page) {
    for (int pass = 0; pass < 2; pass++) {
      const int want = pass == 0 ? S.fitem.id : g_pressed_role == ABSE_ROLE_BACK ? 0 : pressed;
      if (!want)
        continue;
      for (int i = 0; i < st->nitems; i++)
        if (st->items[i].id == want && st->items[i].vis && is_stop(&st->items[i])) {
          focus_set(st, i);
          S.moved = 1; /* kept: not moved to the screen's "best" button */
          ABSE_VLOG("[nav] %s: the same page; the focus %s id %d\n", st->sig,
                      pass == 0 ? "stays on" : "goes to the button pressed,", want);
          return;
        }
    }
  }
  S.key_restored = 0;
  /* Coming back to a screen (the one left, if it is the same):
   *   1. a button used since it was left -- the level played from it (by
   *      "next level" too): the level left;
   *   2. the button the focus was on when it was left -- by its key: a
   *      scrolling page moves (the episode page after the main menu: the
   *      episode last looked at -- the player tried the one last played,
   *      for its background, and found this smoother);
   *   3. where the focus was;
   *   but never a locked level: on one when the world was left, the world
   *   comes back as on a first visit, on its newest open level (only a
   *   level played since comes first).
   * A new screen: a button used lately that it has (the shop's category
   * after a page of products; a world's level played, when the game made
   * its page again) -- not the pause page, which starts on Retry -- else
   * its best button: a world's newest open level, the pack last played
   * (the script centres it the first time), turned to if on another page. */
  int slot = -1;
  for (int i = 0; i < MEMS; i++)
    if (!strcmp(S.mem[i].sig, st->sig))
      slot = i;
  if (slot >= 0) {
    /* was the focus on a locked level when the screen was left? */
    int locked = 0;
    for (int i = 0; i < st->nitems && S.mem[slot].key; i++)
      if (st->items[i].key == S.mem[slot].key && st->items[i].disabled)
        locked = 1;
    if (restore_used(st, S.mem[slot].at, "used since it was left"))
      return;
    if (!locked) {
      if (S.mem[slot].key && restore_key(st, S.mem[slot].key, 0, "the focus was on"))
        return;
      S.fx = S.mem[slot].fx, S.fy = S.mem[slot].fy;
      S.fitem.id = 0;
      int n = refind(st);
      if (n >= 0 && !st->items[n].disabled) {
        S.moved = 1; /* the player's own choice: keep it */
        focus_set(st, n);
        ABSE_VLOG("[nav] %s: back where the focus was (%.0f,%.0f)\n", st->sig, (double)S.fx, (double)S.fy);
        return;
      }
    }
    /* the focus was on a locked level: back as on a first visit -- the
     * world's newest open level -- not on the lock again (nor on a level
     * played before it was left) */
    ABSE_VLOG("[nav] %s: the focus was on a locked button: the first focus instead\n", st->sig);
  } else if (!(st->flags & ABSE_FLAG_PAUSE_PAGE) && !(pressed && g_pressed_strip) &&
             restore_used(st, 0, "used last")) {
    /* (a world opened from its card on the episode strip starts on its
     * newest level -- the first open one not completed, the script's pick --
     * not on the one played last; back from a level, it is that level) */
    return;
  }
  int far = 0;
  const int n = first_choice(st, &far);
  S.focus_on = 0;
  if (n >= 0 && far) {
    focus_set(st, n);
    S.moved = 1;
    S.key_restored = 1; /* (its page turns to it once the screen settles) */
    ABSE_VLOG("[nav] %s: the first focus is on another page (id %d)\n", st->sig, st->items[n].id);
    return;
  }
  if (n >= 0)
    focus_set(st, n);
}

/* ------------------------------------------------------ a held button */
/* A, B and L / R press a button the way a finger does: the finger goes down
 * on it when the controller's button goes down -- the game shows the button
 * pushed in while it is held -- and lifts when it is let go, where the game
 * acts on it and plays its click (ImageButton: LPRESS starts the click, the
 * hold shrinks it, LRELEASE on it clicks). Round 4 tapped (down, up an
 * update later): nothing to see. */
static struct {
  u64 key;    /* the controller's button holding it (0: none) */
  int role;   /* what it pressed (ABSE_ROLE_*), -1 nothing (a press that only showed the focus) */
  int id;     /* the item pressed (0: none) */
  u64 since;
} g_hold;

static void hold_start(u64 key, const AbseItem *it, int role, const char *what) {
  g_hold.key = key;
  g_hold.role = role;
  g_hold.id = it ? it->id : 0;
  g_hold.since = armGetSystemTick();
  if (it && (role == ABSE_ROLE_BUTTON || role == ABSE_ROLE_BACK)) {
    g_pressed_id = it->id, g_pressed_at = g_hold.since, g_pressed_role = role;
    g_pressed_strip = it->strip;
    if (role == ABSE_ROLE_BUTTON)
      remember_used(it->key);
  }
  if (it) {
    syn_down(it->ax, it->ay);
    ABSE_VLOG("[nav] %s: id %d (%.0f,%.0f) pressed%s\n", what, it->id, (double)it->ax, (double)it->ay,
                it->disabled ? " (locked)" : "");
  }
}

/* the held button let go: the finger lifts (the game acts) */
static void hold_update(u64 held) {
  if (!g_hold.key || (held & g_hold.key))
    return;
  if (g_hold.id && g_syn.down) {
    syn_up();
    ABSE_VLOG("[nav] id %d let go after %llu ms\n", g_hold.id,
                (unsigned long long)(armTicksToNs(armGetSystemTick() - g_hold.since) / 1000000ull));
    if (g_hold.role >= ABSE_ROLE_PAGE_PREV) {
      S.repage = armGetSystemTick(); /* the page turns from under the focus: it follows once it rests */
      S.reveal_id = 0;
    }
  }
  g_hold.key = 0;
  g_hold.id = 0;
}

/* the screen's first visible item of a role, or NULL */
static const AbseItem *find_role(const AbseLuaState *st, int role) {
  for (int i = 0; i < st->nitems; i++)
    if (st->items[i].role == role && st->items[i].vis)
      return &st->items[i];
  return NULL;
}

/* B in the menus: the screen's back or close button pressed as a finger
 * would (on the pause page, Resume: back to the level); without one, the
 * game's back -- except on the main menu (the game would ask to quit: HOME
 * closes it; an open slider's button is its back button). */
static void back_press(const AbseLuaState *st, u64 k_b) {
  if (st->flags & ABSE_FLAG_HUD_MENU) {
    /* the level's own menu: B folds it (the script closes the power-ups) */
    ABSE_VLOG("[nav] B: the level's menu closes\n");
    abse_lua_command(ABSE_CMD_POWERUPS);
    return;
  }
  const AbseItem *b = find_role(st, ABSE_ROLE_BACK);
  if (b && strcmp(st->sig, "busy")) {
    if (k_b) {
      hold_start(k_b, b, ABSE_ROLE_BACK, "B");
    } else {
      ABSE_VLOG("[nav] B: id %d tapped\n", b->id);
      syn_tap(b->ax, b->ay);
    }
    return;
  }
  if (st->flags & ABSE_FLAG_PAUSE_PAGE) {
    ABSE_VLOG("[nav] B: back to the level\n");
    abse_lua_command(ABSE_CMD_PAUSE); /* (no Resume button seen: the HUD's resume) */
    return;
  }
  if ((st->flags & ABSE_FLAG_MAIN_MENU) && (st->flags & ABSE_FLAG_SIDE_OPEN)) {
    /* an open options / links slider: B closes it (its button, touched) */
    ABSE_VLOG("[nav] B: close the main menu's slider\n");
    abse_lua_command(ABSE_CMD_CLOSE_SIDE);
    return;
  }
  if (st->flags & ABSE_FLAG_MAIN_MENU)
    return;
  ABSE_VLOG("[nav] B: the game's back\n");
  abse_key(KEY_BACK, 1), abse_key(KEY_BACK, 0);
}

/* L / R (ZL / ZR): the page's arrow pressed as a finger would (or the tab
 * of the page before / after: the shop's power-up icons), else the page
 * turned */
static void page_press(const AbseLuaState *st, u64 key, int next) {
  /* The episode page's seasons: the script picks the season beside the
   * focused pack's -- not beside the tab the game shows (the stick moves the
   * focus along the strip, the game's tab stays: round 7 found no tab left
   * of 2016's with the focus on a 2011 pack, and turned a page instead) --
   * and names its tab and pack (pick seq:pack:tab); the tab is tapped and
   * the focus put on the pack when the answer comes (an answer already here
   * is an older press's). None at the first or last season: nothing. */
  int strip = 0;
  for (int i = 0; i < st->nitems && !strip; i++)
    strip = st->items[i].strip;
  if (strip) {
    S.pick_done = st->pick_seq;
    abse_lua_set_year_tab(next ? -2 : -1);
    S.retab = armGetSystemTick();
    return;
  }
  const AbseItem *a = find_role(st, next ? ABSE_ROLE_PAGE_NEXT : ABSE_ROLE_PAGE_PREV);
  if (!a)
    a = find_role(st, next ? ABSE_ROLE_TAB_NEXT : ABSE_ROLE_TAB_PREV); /* the shop's power-up icons */
  if (a) {
    hold_start(key, a, a->role, next ? "R" : "L");
    return;
  }
  ABSE_VLOG("[nav] %s: %s page\n", next ? "R" : "L", next ? "next" : "previous");
  abse_lua_command(next ? ABSE_CMD_PAGE_NEXT : ABSE_CMD_PAGE_PREV);
  S.repage = armGetSystemTick();
  S.reveal_id = 0;
}

/* ------------------------------------------------------ held directions */
/* The direction held, 1..8 (0: none; 1 right, then clockwise on the
 * screen): the D-pad's (two together a diagonal), else the left stick's --
 * past 0.6 to start, kept down to 0.45, and kept while the stick wanders up
 * to 10 degrees past the next direction's edge, so a held push does not
 * flicker between two. */
static int dir_of(int dx, int dy) {
  static const int k[3][3] = {{6, 5, 4}, {7, 0, 3}, {8, 1, 2}}; /* [dx+1][dy+1] */
  return k[dx + 1][dy + 1];
}
static void dir_vec(int d, float *dx, float *dy) {
  const float a = (float)(d - 1) * 0.78539816f;
  *dx = roundf(cosf(a)), *dy = roundf(sinf(a));
}
static int held_dir(u64 held, float lsx, float lsy) {
  const int r = !!(held & HidNpadButton_Right), l = !!(held & HidNpadButton_Left);
  const int dn = !!(held & HidNpadButton_Down), up = !!(held & HidNpadButton_Up);
  if (r || l || dn || up)
    return dir_of(r - l, dn - up);
  const float m2 = lsx * lsx + lsy * lsy, on = S.nav_dir ? 0.45f : 0.6f;
  if (m2 < on * on)
    return 0;
  const float a = atan2f(-lsy, lsx); /* screen axes */
  if (S.nav_dir) {
    float da = a - (float)(S.nav_dir - 1) * 0.78539816f;
    while (da > 3.14159265f)
      da -= 6.2831853f;
    while (da < -3.14159265f)
      da += 6.2831853f;
    if (fabsf(da) < 0.5672320f) /* 22.5 + 10 degrees */
      return S.nav_dir;
  }
  return 1 + ((int)lroundf(a / 0.78539816f) + 8) % 8;
}

/* A move now? The first at once, then after 300 ms one every 130 ms,
 * quickening to one every 50 ms (round 4: the stick repeated slowly, the
 * D-pad not at all). */
#define NAV_FIRST_NS 300000000ull
#define NAV_REPEAT_NS 130000000.0f
#define NAV_FAST_NS 50000000.0f
static int nav_due(int d, u64 now) {
  if (d != S.nav_dir) {
    S.nav_dir = d;
    S.nav_reps = 0;
    S.nav_next = now + armNsToTicks(NAV_FIRST_NS);
    return d != 0;
  }
  if (!d || now < S.nav_next)
    return 0;
  float iv = NAV_REPEAT_NS * powf(0.84f, (float)S.nav_reps);
  if (iv < NAV_FAST_NS)
    iv = NAV_FAST_NS;
  S.nav_reps++;
  S.nav_next = now + armNsToTicks((u64)iv);
  return 1;
}

/* a move that has to wait (a page still turning): tried again next update,
 * the repeat's timing left as it is */
static void nav_defer(void) { S.nav_pending = 1; }

/* ------------------------------------------------------ the outlines */
/* Every button of a new screen has its outline worked out at once (those on
 * the screen first), so the ring has the right shape the moment the focus
 * gets to it -- round 4 asked when the focus arrived and the ring showed
 * the box's shape for a moment. Asked again now and then (buttons come). */
static void prefetch_outlines(const AbseLuaState *st) {
  static char sig[32];
  static int n;
  static u64 at;
  const u64 now = armGetSystemTick();
  if (!strcmp(sig, st->sig) && n == st->nitems && armTicksToNs(now - at) < 500000000ull)
    return;
  snprintf(sig, sizeof sig, "%s", st->sig);
  n = st->nitems, at = now;
  const char *last = "";
  for (int pass_vis = 1; pass_vis >= 0; pass_vis--)
    for (int i = 0; i < st->nitems; i++) {
      const AbseItem *it = &st->items[i];
      if (it->vis != pass_vis || !it->spr[0] || !is_stop(it) || !strcmp(it->spr, last))
        continue;
      const AbseShape *sh;
      abse_shape_lookup(it->spr, 0, &sh);
      last = it->spr;
    }
}

/* ------------------------------------------------------ the menus */
static void menus(const AbseLuaState *st, u64 down, u64 held, float lsx, float lsy, float rsx, float rsy, u64 k_a,
                  u64 k_b) {
  /* the right stick brings out the pointer, the left stick and the D-pad
   * bring the ring back */
  const u64 dpad = HidNpadButton_Up | HidNpadButton_Down | HidNpadButton_Left | HidNpadButton_Right;
  const u64 now = armGetSystemTick();
  hold_update(held);
  if (!S.mcursor && rsx * rsx + rsy * rsy > 0.25f * 0.25f && !g_hold.key) {
    S.mcursor = 1;
    abse_cursor_show(S.focus_on ? S.fitem.ax : -1, S.focus_on ? S.fitem.ay : -1);
  } else if (S.mcursor && ((down & dpad) || lsx * lsx + lsy * lsy > 0.5f * 0.5f)) {
    S.mcursor = 0;
    abse_cursor_hide();
    S.nav_block = 1; /* the push that brought the ring back does not also move it */
  }
  if (S.mcursor) {
    const char *say = abse_cursor_step(&g_pad, down, held, rsx, rsy, k_a, k_b, S.real_touch, 1);
    if (say)
      abse_message("%s", say);
    if (down & k_b)
      back_press(st, 0); /* (no hold: the pointer's own touches are A's) */
    if ((down & HidNpadButton_Plus) && st->mode == ABSE_MODE_PAUSED)
      abse_lua_command(ABSE_CMD_PAUSE);
    return;
  }
  if (st->nitems > 0)
    prefetch_outlines(st);

  /* the season's pack the script names for a ZL/ZR press (seq new each
   * press; older answers were marked done at the press): taken the moment
   * it comes, whatever the strip is doing -- round 6 took it only after the
   * strip's glide, and a second press then got the first one's pack */
  if (st->pick_seq && st->pick_seq != S.pick_done) {
    S.pick_done = st->pick_seq; /* (once, found or not) */
    int pack = -1;
    for (int i = 0; i < st->nitems; i++)
      if (st->items[i].id == st->pick_id)
        pack = i;
    if (pack >= 0) {
      /* its tab, tapped as a finger would (the game highlights it, scrolls) */
      for (int i = 0; i < st->nitems && st->pick_tab; i++)
        if (st->items[i].id == st->pick_tab && !g_hold.key && !g_syn.down) {
          syn_tap(st->items[i].ax, st->items[i].ay);
          break;
        }
      focus_set(st, pack);
      S.focus_on = 1;
      S.reveal_id = 0;
      S.retab = 0;
      /* (the player's choice: kept -- not taken back by the screen's
       * "better first choice", the pack last played, nor by the
       * off-screen rule while the strip glides to it) */
      S.moved = 1;
      S.key_restored = 0;
      S.repage = 0;
      S.hidden_since = 0;
      ABSE_VLOG("[nav] the season beside: its tab id %d tapped, the focus to its pack, id %d\n", st->pick_tab,
                st->pick_id);
    }
  }

  /* a button held down: nothing else until it is let go (a finger does one
   * thing at a time) */
  const int holding = g_hold.key != 0;
  if (holding)
    down &= ~(k_a | k_b | HidNpadButton_L | HidNpadButton_R | HidNpadButton_ZL | HidNpadButton_ZR);

  if ((down & HidNpadButton_Plus) && st->mode == ABSE_MODE_PAUSED)
    abse_lua_command(ABSE_CMD_PAUSE);
  /* the level's own menu (power-ups, the Mighty Eagle): - folds it again,
   * + pauses the level */
  if (st->flags & ABSE_FLAG_HUD_MENU) {
    if (down & HidNpadButton_Minus)
      abse_lua_command(ABSE_CMD_POWERUPS);
    if (down & HidNpadButton_Plus)
      abse_lua_command(ABSE_CMD_PAUSE);
  }
  /* a popup with no buttons (a hint): A taps it, as a finger anywhere
   * does; B is the game's back, which closes it too */
  if ((st->flags & ABSE_FLAG_TAP_ANYWHERE) && st->nitems == 0 && (down & k_a)) {
    ABSE_VLOG("[nav] A: a popup with no buttons, tapped\n");
    syn_tap(abse_surface_w() * 0.5f, abse_surface_h() * 0.5f);
  }

  /* the credits: up / down scroll them (the script eases it, quicker the
   * longer it is held); left / right move between their buttons */
  const int credits = (st->flags & ABSE_FLAG_CREDITS) != 0;
  if (credits) {
    float v = -lsy; /* down positive */
    if (held & HidNpadButton_Down)
      v = 1.0f;
    else if (held & HidNpadButton_Up)
      v = -1.0f;
    if (fabsf(lsx) > fabsf(lsy) * 1.2f)
      v = 0; /* a push across */
    abse_lua_set_analog(0, holding ? 0 : v, 0);
    held &= ~(HidNpadButton_Up | HidNpadButton_Down);
    if (fabsf(lsy) >= fabsf(lsx))
      lsy = 0, lsx = 0;
  }

  /* a direction, in 8, held: repeats */
  int d = holding ? 0 : held_dir(held, lsx, lsy);
  if (S.nav_block) {
    if (d == 0)
      S.nav_block = 0;
    d = 0;
  }
  float dx = 0, dy = 0;
  int dir = nav_due(d, now);
  if (S.nav_pending) {
    S.nav_pending = 0;
    if (d)
      dir = 1;
  }
  if (dir)
    dir_vec(d, &dx, &dy);
  int from_touch = 0;
  if (dir || (down & k_a)) {
    if (S.touch_mode) {
      /* back from the touchscreen: show the focus first (below: on the
       * screen as the finger left it) -- the press does nothing more */
      S.touch_mode = 0;
      from_touch = 1;
      dir = 0;
      if (down & k_a)
        hold_start(k_a, NULL, -1, "A");
      down &= ~k_a;
    }
  }

  if (st->nitems <= 0 || !st->sig[0] || !strcmp(st->sig, "busy")) {
    mem_save(); /* (its place first: the screen comes back to it) */
    S.focus_on = 0;
    if ((down & k_a) && st->nitems <= 0 && strcmp(st->sig, "busy"))
      syn_tap(abse_surface_w() * 0.5f, abse_surface_h() * 0.5f); /* nothing known to press: the middle */
    if (down & k_b)
      back_press(st, k_b);
    return;
  }
  if (down & (HidNpadButton_L | HidNpadButton_ZL))
    page_press(st, down & HidNpadButton_L ? HidNpadButton_L : HidNpadButton_ZL, 0);
  else if (down & (HidNpadButton_R | HidNpadButton_ZR))
    page_press(st, down & HidNpadButton_R ? HidNpadButton_R : HidNpadButton_ZR, 1);

  /* a page turning on its own (a finger, L / R): the ring stays on its
   * item, followed by id as the page slides, and a push waits for the page
   * (at most 1.5 s). Turning toward the focus (a push's), pushes go on. */
  if ((st->flags & ABSE_FLAG_TURNING) && !(st->flags & ABSE_FLAG_REVEALING) && S.focus_on) {
    if (!S.turn_since)
      S.turn_since = now;
    int go = 0;
    if (dir) {
      /* a move to a button on the screen goes on now (round 8 held every
       * push, and a held push stopped for up to a second near the
       * episodes' first page) */
      for (int i = 0; i < st->nitems; i++)
        if (S.fitem.id && st->items[i].id == S.fitem.id) {
          focus_set(st, i);
          break;
        }
      const int n = step(st, dx, dy);
      go = n >= 0 && st->items[n].vis;
      if (!go && !S.turn_logged) {
        S.turn_logged = 1;
        ABSE_VLOG("[nav] push %s waits: the page is turning (not toward the focus)\n", dir_name(dx, dy));
      }
    }
    if (!go && armTicksToNs(now - S.turn_since) < 1500000000ull) {
      for (int i = 0; i < st->nitems; i++)
        if (S.fitem.id && st->items[i].id == S.fitem.id) {
          focus_set(st, i);
          break;
        }
      if (dir)
        nav_defer();
      if (down & k_b)
        back_press(st, k_b);
      return;
    }
  } else {
    S.turn_since = 0;
    S.turn_logged = 0;
  }
  /* (a season's tab asked for: the answer comes in a frame or two; none at
   * the first or last season -- the focus stays) */
  if (S.retab && armTicksToNs(now - S.retab) > 3000000000ull)
    S.retab = 0;
  /* the page was turned from under the focus (L / R): once it rests, the
   * focus comes onto it, to the item nearest where it was */
  if (S.repage) {
    if (armTicksToNs(now - S.repage) > 3000000000ull) {
      S.repage = 0;
    } else if (S.focus_on && !S.fitem.vis && !(st->flags & ABSE_FLAG_TURNING) && !strcmp(st->sig, S.sig)) {
      const int n = nearest_visible(st, S.fx, S.fy);
      if (n >= 0)
        focus_set(st, n);
      S.repage = 0;
    }
  }
  if (strcmp(st->sig, S.sig))
    screen_changed(st);
  int cur = S.focus_on ? refind(st) : -1;
  if (cur >= 0)
    focus_set(st, cur);
  else {
    cur = best_item(st);
    if (cur < 0)
      return;
    focus_set(st, cur);
  }
  /* back from the touchscreen and the focused item is no longer on the
   * screen (a finger turned the page): the focus comes to the item on the
   * screen nearest where it was -- the page stays where the finger put it */
  if (from_touch && !S.fitem.vis) {
    const int was = S.fitem.id;
    const int n = nearest_visible(st, S.fx, S.fy);
    if (n >= 0) {
      focus_set(st, n);
      ABSE_VLOG("[nav] back from touch: id %d was off the screen; the focus comes to id %d\n", was, S.fitem.id);
    }
  } else if (from_touch) {
    ABSE_VLOG("[nav] back from touch: the focus shows on id %d\n", S.fitem.id);
  }
  /* until the player moves it, the focus goes to a better first choice when
   * one shows up (a popup's OK that comes a little after the others); for
   * the screen's first second, to its best item as it settles (a page's
   * buttons slide in, and are laid out a frame or two after it shows) */
  /* (the game's pick stays the first choice when its page moves it off the
   * screen: the episode page opens with its cards at 0,0, the pack last
   * played among them, then goes to its far end -- the focus went to the
   * card in the middle there; now the pick stays, and its page turns to it) */
  if (!S.moved) {
    int far = 0;
    const int b = first_choice(st, &far);
    const int settling = armTicksToNs(now - S.screen_at) < 1000000000ull;
    if (b >= 0 && (st->items[b].prio > S.fitem.prio || (settling && st->items[b].id != S.fitem.id)))
      focus_set(st, b);
    if (b >= 0 && far && st->items[b].id == S.fitem.id && !S.fitem.vis && !S.reveal_id && !S.key_restored)
      S.key_restored = 1; /* (turned to once the screen settles) */
  }

  /* the button the focus came back to is still off the screen once the
   * screen has settled: its page turns to it */
  if (S.key_restored && S.focus_on && !S.reveal_id && armTicksToNs(now - S.screen_at) > 500000000ull) {
    S.key_restored = 0;
    if (!S.fitem.vis) {
      S.reveal_id = S.fitem.id;
      S.reveal_at = now;
      ABSE_VLOG("[nav] id %d is off the screen: its page turns to it\n", S.fitem.id);
    }
  }
  /* the focus is on an item off the screen while its page turns toward it:
   * the next move waits until it is on the screen (a quarter of a second at
   * most: the page goes straight there), so the ring is never far ahead of
   * the screen */
  if (S.focus_on && !S.fitem.vis) {
    if (!S.hidden_since)
      S.hidden_since = now;
    if (dir && S.reveal_id && armTicksToNs(now - S.hidden_since) < 250000000ull) {
      nav_defer();
      dir = 0;
    }
    /* still off the screen a second on, nothing turning toward it (no page
     * turn asked for, none moving, not a button coming back by its key):
     * the ring would be lost -- it comes to the nearest button on the
     * screen */
    if (!S.reveal_id && !S.key_restored && !S.repage && !(st->flags & ABSE_FLAG_TURNING) &&
        armTicksToNs(now - S.hidden_since) > 1000000000ull) {
      const int n = nearest_visible(st, S.fx, S.fy);
      if (n >= 0) {
        ABSE_VLOG("[nav] id %d stayed off the screen: the focus comes to id %d\n", S.fitem.id, st->items[n].id);
        focus_set(st, n);
        S.hidden_since = 0;
      }
    }
  } else {
    S.hidden_since = 0;
  }
  if (dir) {
    S.moved = 1;
    S.repage = 0;
    const int from = S.fitem.id;
    const float fx = S.fx, fy = S.fy;
    int n = step(st, dx, dy);
    if (n < 0 && dx != 0 && S.fitem.strip) {
      ABSE_VLOG("[nav] push %s from id %d: the end of the episode strip\n", dir_name(dx, dy), from);
    } else if (n < 0 && dy == 0 && (S.reveal_id || !S.fitem.vis)) {
      /* the last button that way, its page still bringing it onto the
       * screen: nothing more to do (round 9 turned the page from under it
       * here, and the turn toward it started over) */
    } else if (n < 0 && dy == 0) {
      abse_lua_command(dx < 0 ? ABSE_CMD_PAGE_PREV : ABSE_CMD_PAGE_NEXT);
      S.repage = now;
      S.reveal_id = 0;
      ABSE_VLOG("[nav] push %s from id %d (%.0f,%.0f): nothing that way on %s (%d items): %s page\n",
                  dir_name(dx, dy), from, (double)fx, (double)fy, st->sig, st->nitems, dx < 0 ? "previous" : "next");
    } else if (n < 0) {
      ABSE_VLOG("[nav] push %s from id %d (%.0f,%.0f): nothing that way\n", dir_name(dx, dy), from, (double)fx,
                  (double)fy);
    }
    if (n >= 0) {
      focus_set(st, n);
      const AbseItem *it = &st->items[n];
      ABSE_VLOG("[nav] push %s%s from id %d (%.0f,%.0f) to id %d (%.0f,%.0f)%s%s\n", dir_name(dx, dy),
                  S.nav_reps ? " (held)" : "", from, (double)fx, (double)fy, it->id, (double)icx(it),
                  (double)icy(it), it->disabled ? " locked" : "", it->vis ? "" : " off the screen: its page turns to it");
      if (!it->vis) {
        S.reveal_id = it->id;
        S.reveal_at = now;
        S.hidden_since = now;
      } else {
        S.reveal_id = 0;
      }
    }
  }
  /* the page turn toward the focus is asked for until the item is on the
   * screen (3 s at most) */
  if (S.reveal_id && (S.fitem.id != S.reveal_id || S.fitem.vis || armTicksToNs(now - S.reveal_at) > 3000000000ull))
    S.reveal_id = 0;
  if ((down & k_a) && S.fitem.vis)
    hold_start(k_a, &S.fitem, S.fitem.role, "A");
  if (down & k_b)
    back_press(st, k_b);
}

/* ------------------------------------------------------------- per update */
static void set_scheme(int scheme) {
  if (scheme == S.scheme)
    return;
  S.scheme = scheme;
  if (S.aiming || g_syn.down)
    release_bird();
  if (scheme == ABSE_SCHEME_CURSOR) {
    abse_cursor_show(-1, -1);
    abse_message("Pointer controls  -  R: console controls");
  } else {
    abse_cursor_hide();
    abse_message("Console controls  -  R: pointer controls");
  }
  ABSE_VLOG("[input] controls: %s\n", scheme == ABSE_SCHEME_CURSOR ? "cursor" : "console");
}

void abse_input_update(void) {
  if (!g_ready)
    return;
  padUpdate(&g_pad);
  /* (through rt_pad_read: a lone Joy-Con held sideways has its face buttons
   * as A B X Y, SL / SR as L / R, its + or - as +, its stick's click as ZL,
   * and its stick as the left one, turned -- read straight, a left Joy-Con
   * alone had no A, and a right one's stick was the right stick) */
  static u64 last_held;
  float sticks[4];
  u64 held = rt_pad_read(&g_pad, sticks);
  u64 down = held & ~last_held;
  last_held = held;
  const u64 k_a = dcr_config()->swap_ab ? HidNpadButton_B : HidNpadButton_A;
  const u64 k_b = dcr_config()->swap_ab ? HidNpadButton_A : HidNpadButton_B;
  int cursor = 0;

  if (g_syn.up_next) {
    g_syn.up_next = 0;
    syn_up();
  }
  float lsx = sticks[0], lsy = sticks[1], rsx = sticks[2], rsy = sticks[3];
  dz(&lsx, &lsy, 0.18f);
  dz(&rsx, &rsy, 0.25f);
  int t_touch = 0;
  float t_x = 0, t_y = 0;
  abse_test_apply(&down, &held, &lsx, &lsy, &rsx, &rsy, &t_touch, &t_x, &t_y);

  AbseLuaState *const st = &g_st;
  if (abse_dialog_active()) {
    /* the game's dialogs take every input */
    HidTouchScreenState ts = {0};
    static int was_touching;
    int n = hidGetTouchScreenStates(&ts, 1) ? ts.count : 0;
    float tx = n ? ts.touches[0].x * (float)abse_surface_w() / 1280.0f : t_x;
    float ty = n ? ts.touches[0].y * (float)abse_surface_h() / 720.0f : t_y;
    n += t_touch;
    int tap = n && !was_touching;
    was_touching = n > 0;
    if (S.aiming || g_syn.down)
      release_bird();
    g_hold.key = 0, g_hold.id = 0;
    abse_dialog_input(down, tap, tx, ty);
    abse_lua_set_analog(0, 0, 0);
    abse_lua_set_focus(0);
    abse_lua_set_reveal(0);
    goto publish;
  }
  touchscreen(t_touch, t_x, t_y);
  abse_lua_set_touching(S.real_touch);
  if (down & ~(u64)(HidNpadButton_Up | HidNpadButton_Down | HidNpadButton_Left | HidNpadButton_Right |
                    HidNpadButton_StickLLeft | HidNpadButton_StickLUp | HidNpadButton_StickLRight |
                    HidNpadButton_StickLDown | HidNpadButton_StickRLeft | HidNpadButton_StickRUp |
                    HidNpadButton_StickRRight | HidNpadButton_StickRDown))
    abse_lua_note_input();
  if (S.real_touch)
    g_hold.key = 0, g_hold.id = 0; /* a finger took over (its finger lifted ours) */

  abse_lua_snapshot(st);
  g_abse_mode = st->valid ? st->mode : 0;
  /* in a level: its button on its world's page is the one to come back to
   * (the level played last, "next level" included -- not the one clicked) */
  if (st->level_key && st->level_key != g_used[0])
    remember_used(st->level_key);
  if (st->tap_seq != S.last_tap_seq) {
    S.last_tap_seq = st->tap_seq;
    if (!S.real_touch)
      syn_tap(st->tap_x, st->tap_y);
  }

  const int in_level =
      st->mode == ABSE_MODE_AIM || st->mode == ABSE_MODE_FLIGHT || st->mode == ABSE_MODE_WAIT || S.aiming;
  /* R: the controls, in a level (in the menus the right stick brings the
   * pointer out whenever it is wanted) */
  if ((down & HidNpadButton_R) && in_level)
    set_scheme(S.scheme == ABSE_SCHEME_CURSOR ? ABSE_SCHEME_CONSOLE : ABSE_SCHEME_CURSOR);

  /* the pointer in a level: chosen; anywhere, when the script cannot see the
   * game; in the menus, when config.ini turns the ring off */
  cursor = (in_level && S.scheme == ABSE_SCHEME_CURSOR) || !abse_lua_active() || (!in_level && !dcr_config()->menu_focus);
  if (cursor) {
    S.focus_on = 0;
    S.mcursor = 0;
    if (S.aiming)
      release_bird();
    abse_lua_set_analog(rsx, rsy, 0); /* the right stick still moves the camera */
    /* B: back, but it does not pause a level, resume from the pause page or
     * ask to quit from the main menu */
    const u64 cdown = (in_level || (st->flags & (ABSE_FLAG_PAUSE_PAGE | ABSE_FLAG_MAIN_MENU))) ? down & ~k_b : down;
    const char *say = abse_cursor_step(&g_pad, cdown, held, lsx, lsy, k_a, k_b, S.real_touch, 0);
    if (say)
      abse_message("%s", say);
    if ((down & HidNpadButton_Plus) && in_level && abse_lua_active())
      abse_lua_command(ABSE_CMD_PAUSE);
  } else if (in_level) {
    mem_save(); /* (the screen the level was started from: its place, once) */
    S.focus_on = 0;
    S.sig[0] = 0; /* the next menu is a new screen */
    if (g_hold.key) {
      /* a menu button was held as the level came: let go of it */
      if (g_hold.id)
        syn_up();
      g_hold.key = 0, g_hold.id = 0;
    }
    if (S.mcursor) {
      S.mcursor = 0;
      abse_cursor_hide();
    }
    if (!S.real_touch)
      level(st, down, held, lsx, lsy, rsx, rsy, k_a, k_b);
    else
      abse_lua_set_analog(0, 0, 0); /* a finger works the camera now */
  } else {
    abse_lua_set_analog(0, 0, 0);
    if (S.aiming)
      release_bird();
    if (!S.real_touch)
      menus(st, down, held, lsx, lsy, rsx, rsy, k_a, k_b);
  }
  if (!in_level || cursor || S.real_touch)
    S.pcur = 0;
  /* which hand: pointing where a power is aimed, open in a level, pointing
   * in the menus */
  abse_cursor_style(S.pcur || (cursor && in_level && st->special == 2) ? ABSE_CURSOR_POINT
                   : in_level                                         ? ABSE_CURSOR_LEVEL
                                                                      : ABSE_CURSOR_MENU);
  /* the focused item (how it is drawn: the ring follows its press) and the
   * one to bring into view: not while the touchscreen is in use -- a
   * finger's page turn stays */
  const int show = S.focus_on && !S.mcursor && !cursor && !S.touch_mode && !in_level;
  abse_lua_set_focus(show ? S.fitem.id : 0);
  abse_lua_set_reveal(show ? S.reveal_id : 0);

publish:;
  /* the ring's shape: the focused button's outline once it is known; while
   * it is being worked out (rare: a screen's are asked for as it comes, and
   * kept on the card) the ring waits a moment, then takes the box's */
  static int pend_id;
  static u64 pend_since;
  const AbseShape *shape = NULL;
  int focus_on = S.focus_on && !cursor && !S.mcursor && !S.touch_mode && S.fitem.vis && !abse_dialog_active();
  if (focus_on && dcr_config()->focus_outline && S.fitem.spr[0]) {
    const int r = abse_shape_lookup(S.fitem.spr, 1, &shape);
    if (r == ABSE_SHAPE_PENDING) {
      const u64 now = armGetSystemTick();
      if (pend_id != S.fitem.id)
        pend_id = S.fitem.id, pend_since = now;
      if (armTicksToNs(now - pend_since) < 400000000ull)
        focus_on = 0;
    }
  }
  mutexLock(&g_draw_lock);
  g_draw.focus_on = focus_on;
  g_draw.fitem = S.fitem;
  g_draw.shape = shape;
  g_draw.flip = S.fitem.flip;
  g_draw.scale = 1.0f, g_draw.pu = g_draw.pv = 0.5f;
  if (st->fstate_id && st->fstate_id == S.fitem.id && st->fscale > 0.5f && st->fscale < 1.5f) {
    g_draw.scale = st->fscale;
    g_draw.pu = st->fpu, g_draw.pv = st->fpv;
  }
  g_draw.cursor = (cursor || S.mcursor || S.pcur) && !abse_dialog_active();
  g_draw.restart = S.x_since && !S.x_fired;
  g_draw.restart_frac =
      S.x_since ? (float)armTicksToNs(armGetSystemTick() - S.x_since) / 500000000.0f : 0.0f;
  mutexUnlock(&g_draw_lock);
}

/* ------------------------------------------------------------- drawing */
/* The focus ring, Angry Birds Space's port's: a soft pulsing glow, a dark
 * edge, then the warm yellow ring, its brightness pulsing once a second.
 *
 * Its path: along the button's own outline when its sprite's is known
 * (abse_shape.c) -- the outline's points in the button's box, pushed out
 * along their normals -- else around the box (round buttons a circle, the
 * others a rectangle with rounded corners), as points too: the same 64
 * directions from the middle either way. So when the focus moves the ring
 * glides from the old button's path to the new one's in a tenth of a second
 * instead of jumping, and a button held down (drawn smaller by the game)
 * has its ring drawn smaller with it. */
#define PAD_SHAPE 3.0f   /* px at 720p between the picture's edge and the ring */
#define PAD_BOX 4.0f     /* ... the box's edge and the ring */
#define GLIDE_NS 100000000ull

/* the outward normals of a closed path (it runs either way round) */
static void normals(const float *pt, int n, float *nm) {
  float area = 0;
  for (int i = 0; i < n; i++) {
    const int j = (i + 1) % n;
    area += pt[2 * i] * pt[2 * j + 1] - pt[2 * j] * pt[2 * i + 1];
  }
  const float sgn = area >= 0 ? 1.0f : -1.0f;
  for (int i = 0; i < n; i++) {
    const int a = (i + n - 1) % n, b = (i + 1) % n;
    float tx = pt[2 * b] - pt[2 * a], ty = pt[2 * b + 1] - pt[2 * a + 1];
    float l = sqrtf(tx * tx + ty * ty);
    if (l < 1e-4f)
      tx = 1, ty = 0, l = 1;
    nm[2 * i] = sgn * ty / l;
    nm[2 * i + 1] = -sgn * tx / l;
  }
}

/* a rounded box's edge along the ray from its middle (dx, dy): how far */
static float rbox_hit(float hx, float hy, float r, float dx, float dy) {
  float lo = 0, hi = 4.0f * (hx + hy) / (fabsf(dx) + fabsf(dy) + 1e-6f);
  for (int k = 0; k < 24; k++) {
    const float t = (lo + hi) * 0.5f;
    const float qx = fabsf(dx * t) - (hx - r), qy = fabsf(dy * t) - (hy - r);
    const float ox = qx > 0 ? qx : 0, oy = qy > 0 ? qy : 0;
    const float in = qx > qy ? qx : qy;
    const float sd = sqrtf(ox * ox + oy * oy) + (in < 0 ? in : 0) - r;
    if (sd > 0)
      hi = t;
    else
      lo = t;
  }
  return lo;
}

/* the ring's path (its inner edge) for an item: n points into pt */
static int ring_path(const AbseItem *it, const AbseShape *sh, int flip, float scale, float pu, float pv, float *pt) {
  const float k = (float)abse_surface_h() / 720.0f;
  /* the button as drawn: smaller about its pivot while held down */
  const float px = it->x + pu * it->w, py = it->y + pv * it->h;
  const float bx = px + (it->x - px) * scale, by = py + (it->y - py) * scale;
  const float bw = it->w * scale, bh = it->h * scale;
  const int n = ABSE_SHAPE_N;
  if (sh && sh->n == n) {
    for (int i = 0; i < n; i++) {
      float u = sh->pt[i][0], v = sh->pt[i][1];
      if (flip & 1)
        u = 1.0f - u;
      if (flip & 2)
        v = 1.0f - v;
      pt[2 * i] = bx + u * bw;
      pt[2 * i + 1] = by + v * bh;
    }
    float nm[2 * ABSE_SHAPE_N];
    normals(pt, n, nm);
    for (int i = 0; i < 2 * n; i++)
      pt[i] += nm[i] * PAD_SHAPE * k;
    return n;
  }
  /* the box: round buttons a circle around the button itself (their
   * pictures' boxes take in a shadow underneath, taller than wide: the
   * circle sits at the top of the box, as wide as the button), the others
   * a rectangle with corners rounded by a seventh of their short side */
  const float pad = PAD_BOX * k;
  float cx = bx + bw * 0.5f, cy = by + bh * 0.5f, hx = bw * 0.5f + pad, hy = bh * 0.5f + pad, r;
  if (it->round) {
    const float d = bw < bh ? bw : bh;
    cx = bx + bw * 0.5f;
    cy = bh > bw ? by + d * 0.5f : by + bh * 0.5f;
    hx = hy = d * 0.5f + pad;
    r = hx;
  } else {
    r = (bw < bh ? bw : bh) * 0.14f + pad;
  }
  for (int i = 0; i < n; i++) {
    /* the directions abse_shape.c's outlines are taken in */
    const float th = (float)i * 6.2831853f / (float)n;
    const float dx = cosf(th) * hx, dy = sinf(th) * hy;
    const float t = rbox_hit(hx, hy, r, dx, dy);
    pt[2 * i] = cx + dx * t;
    pt[2 * i + 1] = cy + dy * t;
  }
  return n;
}

static void ring_draw(const float *pt, int n, float t) {
  const float k = (float)abse_surface_h() / 720.0f, th = 4.0f * k;
  const float pulse = 0.5f + 0.5f * sinf(t * 6.2831853f);
  float nm[2 * ABSE_SHAPE_N];
  normals(pt, n, nm);
  const uint32_t glow_a = (uint32_t)(40 + 50 * pulse);
  abse_ov_band(pt, nm, n, th * 0.5f, th * 2.2f, 0xffd23000u | glow_a);
  abse_ov_band(pt, nm, n, 0.0f, th, 0x2a1a00a0u);                                     /* dark edge inside */
  abse_ov_band(pt, nm, n, -th * 0.25f, th, 0xffe63c00u | (uint32_t)(190 + 65 * pulse)); /* the ring */
}

void abse_input_draw(void) {
  mutexLock(&g_draw_lock);
  typeof(g_draw) d = g_draw;
  mutexUnlock(&g_draw_lock);
  const int dialog = abse_dialog_active();
  if (!d.focus_on && !d.cursor && !d.restart && !dialog && !abse_message_active())
    return; /* nothing of the port's on this frame: the engine's state is left alone */
  const int W = abse_surface_w(), H = abse_surface_h();
  if (!abse_ov_begin(W, H))
    return;
  const u64 now = armGetSystemTick();
  const float t = (float)(armTicksToNs(now) % 1000000000ull) / 1e9f;
  if (d.focus_on) {
    /* the ring last drawn, and the glide from it */
    static float last[2 * ABSE_SHAPE_N], from[2 * ABSE_SHAPE_N];
    static int last_n, last_id, gliding;
    static const AbseShape *last_shape;
    static u64 last_at, glide_at;
    float pt[2 * ABSE_SHAPE_N];
    const int n = ring_path(&d.fitem, d.shape, d.flip, d.scale, d.pu, d.pv, pt);
    if (d.fitem.id != last_id || d.shape != last_shape) {
      /* another button (or its outline just came): glide from the ring on
       * the screen now, if there is one */
      gliding = last_n == n && armTicksToNs(now - last_at) < 150000000ull;
      if (gliding) {
        memcpy(from, last, sizeof from);
        glide_at = now;
      }
      last_id = d.fitem.id, last_shape = d.shape;
    }
    if (gliding) {
      const float e = (float)armTicksToNs(now - glide_at) / (float)GLIDE_NS;
      if (e >= 1.0f) {
        gliding = 0;
      } else {
        const float q = 1.0f - (1.0f - e) * (1.0f - e) * (1.0f - e); /* eased out */
        for (int i = 0; i < 2 * n; i++)
          pt[i] = from[i] + (pt[i] - from[i]) * q;
      }
    }
    memcpy(last, pt, sizeof(float) * 2 * (size_t)n);
    last_n = n, last_at = now;
    ring_draw(pt, n, t);
  }
  if (d.restart) {
    float f = d.restart_frac > 1 ? 1 : d.restart_frac;
    const float bw = W * 0.24f, bh = 10.0f * H / 720.0f, bx = (W - bw) * 0.5f, by = H * 0.08f;
    abse_ov_rect(bx - 2, by - 2, bw + 4, bh + 4, 0x000000a0u);
    abse_ov_rect(bx, by, bw * f, bh, 0xffffffe0u);
  }
  if (dialog)
    abse_dialog_draw();
  abse_message_draw();
  if (d.cursor)
    abse_cursor_draw();
  abse_ov_end();
}
