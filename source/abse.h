/* abse.h -- the Angry Birds Seasons side of the port: the pieces that stand in
 * for the game's Java activity (com.rovio.fusion.App and its GLSurfaceView),
 * talking to each other. MIT. */
#ifndef ABSE_H
#define ABSE_H
#include <stddef.h>
#include <stdint.h>
#include "jni.h"
#include "so_util.h"

/* ---------------------------------------------------------- abse_loader.c */
extern so_module g_mod_game;
int abse_load_module(void);
void abse_run_constructors(void);
/* A JNI export of the engine ("Java_com_rovio_..."), NULL if absent. */
void *abse_native(const char *symbol);

/* ------------------------------------------------------------ abse_java.c */
/* The Java objects the engine is handed. */
extern JObj *g_activity, *g_asset_manager, *g_class_loader, *g_surface_view;
void abse_java_init(void);
const char *abse_locale(void); /* "en_US": the game's language */

/* ---------------------------------------------------------- abse_assets.c */
/* The APK's assets/ as an AAssetManager (AAssetManager_open & co). */
int abse_assets_init(const char *apk_path);
/* Whole file of assets/<name> into a new malloc()ed buffer (NULL if absent). */
void *abse_asset_read(const char *name, size_t *len);
/* every asset path starting with prefix and ending with suffix */
int abse_assets_list(const char *prefix, const char *suffix, void (*fn)(const char *name, void *ud), void *ud);
void abse_assets_report(void);

/* ------------------------------------------------------------- abse_egl.c */
/* EGL the way GLSurfaceView sets it up (ES 2, RGBA8888, depth, stencil) on
 * the default window; current on the calling thread. */
int abse_egl_init(void);
void abse_egl_swap(void);
/* com.rovio.fusion.EGLWrapper (abse_java.c calls these). */
void abse_eglw_init(void);
int abse_eglw_current(void);
int abse_eglw_create_shared(int parent);
void abse_eglw_destroy_shared(int idx);
int abse_eglw_register_thread(int idx);
void abse_eglw_unregister_thread(void);

/* ----------------------------------------------------------- abse_audio.c */
/* com.rovio.fusion.AudioOutput: the engine's mixer, pulled by us. */
void abse_audio_new(JObj *obj, int64_t handle, int rate, int channels, int bits, int bufsize);
int abse_audio_start(JObj *obj);
void abse_audio_stop(JObj *obj);
void abse_audio_pause(int paused); /* background: no pulls, silence out */
uint32_t abse_audio_mixes(void);
void abse_audio_selftest(void);

/* ------------------------------------------------------------ abse_boot.c */
int abse_boot_run(void);
void abse_request_exit(void);           /* App.quitRequested / the game quitting */
int abse_surface_w(void);
int abse_surface_h(void);
/* Globals.runOnGLThread / runOnAppThread: queued work for the engine's
 * update thread (it runs before the next nativeUpdate). */
void abse_post_update(void (*fn)(void *), void *arg);
int abse_is_multithreaded(void);
int abse_is_paused(void);               /* Globals.isPaused(): the activity is in the background */

/* ----------------------------------------------------------- abse_input.c */
void abse_input_init(void);
/* On the update thread, right before each nativeUpdate: controllers, touch
 * and the pointer, turned into the engine's touch and key events. */
void abse_input_update(void);
/* On the render thread, before each present: the focus ring, the pointer. */
void abse_input_draw(void);
/* The engine's input entry points (MyInputHandler.nativeInput & co). */
void abse_touch(int action, float x, float y, int id);
void abse_key(int keycode, int down);
/* abse_cursor.c's touches: 0 down, 1 up, 2 move */
void abse_input_syn(int phase, float x, float y);

/* ---------------------------------------------------------- abse_cursor.c */
/* The pointer: the game's own tutorial finger (TUTORIAL_FINGER_SLIDE, cut
 * from the player's APK), moved by a stick, touching with A. */
void abse_cursor_init(void);
void abse_cursor_show(float x, float y); /* bring it out at x, y */
void abse_cursor_hide(void);
int abse_cursor_visible(void);
void abse_cursor_pos(float *x, float *y);
/* Move it by (sx, sy) in -1..1 (up positive) times `speed`, drawn pressing
 * while `touch` (abse_input.c's own uses; the cursor controls themselves are
 * abse_cursor_step, declared in abse_input.c with the pad's types). */
void abse_cursor_update(float sx, float sy, int touch, float speed);
void abse_cursor_draw(void);
enum { ABSE_CURSOR_MENU, ABSE_CURSOR_LEVEL, ABSE_CURSOR_POINT }; /* which hand */
void abse_cursor_style(int style);
/* the aiming cursor: a flying bird's power aimed where it is used */
void abse_cursor_aim_start(float x, float y);
void abse_cursor_aim(float lsx, float lsy);
void abse_cursor_click(void);

/* ------------------------------------------------------------- abse_lua.c */
/* The controller script inside the game's Lua (see abse_lua.c). */
enum {
  ABSE_MODE_NONE = 0,  /* no game state seen (yet) */
  ABSE_MODE_MENU,      /* menus: buttons to focus */
  ABSE_MODE_AIM,       /* a level, a bird on the slingshot waiting for us */
  ABSE_MODE_FLIGHT,    /* a level, a bird in the air (A: its power, if unused) */
  ABSE_MODE_WAIT,      /* a level, nothing to aim (camera, birds hopping...) */
  ABSE_MODE_PAUSED,    /* the pause page */
  ABSE_MODE_ENDED,     /* the level's end screens */
};
/* a screen's buttons, every page of it (round 4 kept 48: a world of three
 * pages of levels has 65 and lost its first levels) */
#define ABSE_MAX_ITEMS 256
enum {
  ABSE_ROLE_BUTTON = 0, /* a button: a focus stop */
  ABSE_ROLE_BACK,       /* the screen's back / close button: a focus stop, and what B presses */
  ABSE_ROLE_PAGE_PREV,  /* the page arrows: what L / R press, not focus stops */
  ABSE_ROLE_PAGE_NEXT,
  ABSE_ROLE_TAB_PREV,   /* the page tabs either side of the page showing (the shop's power-up */
  ABSE_ROLE_TAB_NEXT,   /* icons): what L / R press, focus stops too */
};
typedef struct {
  float x, y, w, h;   /* screen pixels of the game's surface: its box */
  float ax, ay;       /* where to touch it */
  int round;          /* round (ring: a circle) or boxy (a rounded rectangle) */
  int strip;          /* a card on the episode strip: a push along it stays on it */
  int disabled;       /* a locked or disabled button: focusable, never the first focus */
  int key;            /* the same button when its screen is made again (its name, hashed) */
  int prio;           /* how good a first focus it is */
  int id;             /* the same item across updates */
  int vis;            /* on the screen (0: on another page of a scrolling list) */
  int role;           /* ABSE_ROLE_* */
  int flip;           /* its picture drawn mirrored: 1 across, 2 up-down */
  char spr[40];       /* its picture's sprite ("" none): the ring's shape */
} AbseItem;
typedef struct {
  int valid;             /* the script ran in the game's state this frame */
  int mode;              /* ABSE_MODE_* */
  float scr_w, scr_h;    /* the game's screen (Lua screenWidth/Height) */
  float bird_x, bird_y;  /* the bird to grab, screen */
  float sling_x, sling_y;/* the slingshot's rest point, screen */
  float pull;            /* full pull, screen pixels */
  int special;           /* the flying bird's power is still unused (2: aimed where touched) */
  int aiming;            /* a bird is held (touch or ours) */
  char sig[32];          /* the screen or popup on top: changes with it */
  int pick_seq, pick_id, pick_tab; /* L/R on the episode page: the season's pack and tab (the script's answer; seq new each time) */
  int fstate_id;         /* the focused item as last reported (0: none) ... */
  float fscale;          /* ... drawn at this scale now (a button held down shrinks) ... */
  float fpu, fpv;        /* ... about this point of its box (0..1) */
  int level_key;         /* in a level: its button's key on its world's page (0: none) */
  int flags;             /* ABSE_FLAG_* */
  int nitems;
  AbseItem items[ABSE_MAX_ITEMS];
  float tap_x, tap_y;    /* a HUD button to press (restart...) ... */
  uint32_t tap_seq;      /* ... new when this changes */
  uint32_t frame;        /* bumps every time the script reports */
} AbseLuaState;

enum {
  ABSE_FLAG_PAUSE_PAGE = 1, /* the pause page is on top: B does nothing there (+ resumes) */
  ABSE_FLAG_TURNING = 2,    /* a page of levels or episodes is moving: the ring holds still */
  ABSE_FLAG_MAIN_MENU = 4,  /* the main menu: B does not ask to quit */
  ABSE_FLAG_SIDE_OPEN = 8,  /* the main menu's options or links slider is open: B closes it */
  ABSE_FLAG_PAGED = 16,     /* the screen scrolls (episodes, levels, the shop's products) */
  ABSE_FLAG_REVEALING = 32, /* ... and is turning toward the focused button (pushes go on) */
  ABSE_FLAG_CREDITS = 64,   /* the credits: up / down scroll them (abse_lua_set_analog's y) */
  ABSE_FLAG_HUD_MENU = 128, /* a level's own menu (power-ups, the Mighty Eagle): - / B close it, + pauses */
  ABSE_FLAG_TAP_ANYWHERE = 256, /* a popup with no buttons: A taps it, as a finger anywhere does */
};

void abse_lua_install(void);          /* before the engine's Lua exists */
int abse_lua_active(void);            /* the bridge found the game's state */
void abse_lua_snapshot(AbseLuaState *out);
/* Requests for the script's next run (update thread). */
enum {
  ABSE_CMD_CAMERA_SLING = 1,  /* the slingshot view */
  ABSE_CMD_CAMERA_CASTLE,     /* the target view */
  ABSE_CMD_PAUSE,             /* the pause page, open / closed */
  ABSE_CMD_RESTART,           /* the level's restart */
  ABSE_CMD_PAGE_NEXT,         /* the scrolling page on screen: next ... */
  ABSE_CMD_PAGE_PREV,         /* ... previous */
  ABSE_CMD_POWERUPS,          /* a level's power-ups: open / fold them */
  ABSE_CMD_CLOSE_SIDE,        /* the main menu: close the open options / links slider */
  ABSE_CMD_CAMERA_DEFAULT,    /* the game's own camera again (following the bird, else the slingshot) */
};
void abse_lua_command(int cmd); /* -1: the script's view into debug.log once */
/* the camera, per frame: the right stick (x, y; up positive) and the zoom
 * buttons (+1 in, -1 out) */
void abse_lua_set_analog(float x, float y, float zoom);
void abse_lua_frame_tick(void);                  /* once per update, before nativeUpdate */
void abse_lua_set_focus(int id);                 /* the focused item (0: none): its sprite reported */
void abse_lua_set_reveal(int id);                /* the item a push moved the focus onto, off the
                                                   screen: its page turns to it (0: none) */
void abse_lua_set_touching(int on);              /* a finger is on the screen (for the log) */
void abse_lua_note_input(void);                  /* a button (not a direction) was pressed */
void abse_lua_set_year_tab(int step);             /* L/R on the episode page: -1 the season left, -2 right */
u64 abse_lua_script_ticks_take(void);            /* the controller script's time since the last call */
/* abse_prof.c: the frame thread sampled now and then ([debug] profile) */
void abse_prof_start(void);
void *abse_lua_game_state(void); /* abse_lua.c: the game's lua_State (the profiler's) */
extern volatile int g_abse_mode; /* the script's mode this update (ABSE_MODE_*) */

/* ------------------------------------------------------------ abse_shape.c */
/* The outline of a sprite's opaque part (the focus ring follows it). */
#define ABSE_SHAPE_N 64
typedef struct {
  int n;
  float pt[ABSE_SHAPE_N][2]; /* in 0..1 of the sprite (x right, y down), around its middle */
} AbseShape;
void abse_shape_init(void);                   /* starts indexing the APK's sprite sheets */
enum { ABSE_SHAPE_NONE, ABSE_SHAPE_PENDING, ABSE_SHAPE_READY };
/* A sprite's outline: READY (*out set, kept for good), PENDING (being worked
 * out: asked for now, ahead of the others if urgent) or NONE (not a sprite
 * of the sheets, or no opaque part). */
int abse_shape_lookup(const char *sprite, int urgent, const AbseShape **out);
const AbseShape *abse_shape_get(const char *sprite); /* NULL: not (yet) known */

/* ---------------------------------------------------------- abse_overlay.c */
/* Drawing over the game's frame (GLES2, the engine's state kept). */
int abse_ov_begin(int w, int h);
void abse_ov_rect(float x, float y, float w, float h, uint32_t rgba);
void abse_ov_tri(const float *xy, uint32_t rgba); /* xy: three points */
void abse_ov_frame(float x, float y, float w, float h, float t, uint32_t rgba);
/* A ring of thickness t just outside the box: a rounded rectangle with corner
 * radius r, or (r < 0) the ellipse the box holds. */
void abse_ov_ring(float x, float y, float w, float h, float r, float t, uint32_t rgba);
/* A band along a closed outline: between pt + nm * off and pt + nm * (off + t)
 * (pt, nm: n points and their outward unit normals, x y pairs). */
void abse_ov_band(const float *pt, const float *nm, int n, float off, float t, uint32_t rgba);
/* A filled rounded rectangle. */
void abse_ov_rrect(float x, float y, float w, float h, float r, uint32_t rgba);
/* Pictures: an RGBA8 image made into a texture (render thread; 0 = failed),
 * drawn tinted by rgba (0xffffffff = as it is). */
unsigned abse_ov_texture(const uint8_t *rgba, int w, int h);
void abse_ov_image(unsigned tex, float x, float y, float w, float h, uint32_t rgba);
void abse_ov_text(float x, float y, float px, uint32_t rgba, const char *utf8);
float abse_ov_text_width(float px, const char *utf8);
void abse_ov_end(void);
/* The Switch's shared font (pl), rasterised by abse_font.c. */
int abse_font_init(void);
int abse_font_ready(void);
int abse_font_measure(float px, const char *utf8, int *w, int *left);
int abse_font_render_argb(float px, const char *utf8, uint32_t color, int outline,
                         uint32_t outline_color, uint32_t *out, int w, int h, int ascent);

/* PNG files (the pointer's picture): RGBA8, malloc()ed; NULL if not a PNG
 * this can read. */
uint8_t *abse_png_decode(const uint8_t *data, size_t len, int *w, int *h);

/* ----------------------------------------------------------- abse_dialog.c */
/* com.rovio.fusion.ShowAlertRunnable.showAlert: an alert of the game's
 * (errors, "rate the game"), shown by the port over the game; the answer
 * goes to ShowAlertResultRunnable.showAlertResultCallback. */
void abse_dialog_show(jlong owner, jlong listener, jint id, const char *title, const char *message,
                     const char *positive, const char *neutral, const char *negative);
int abse_dialog_active(void);
/* Controller/touch for an open dialog (abse_input.c). */
void abse_dialog_input(uint64_t down, int touch, float tx, float ty);
void abse_dialog_draw(void);

/* abse_user.c: the Switch user's profile nickname (UTF-8), NULL if none */
const char *abse_user_nickname(void);
/* abse_guest.c: the guest player's name -- the Switch user's (installed
 * after load) */
void abse_guest_install(void);

/* ------------------------------------------------------------- the log */
/* config.ini [debug] log_lua: the controls' moment-to-moment lines ([nav],
 * [input] focus, [level], each outline worked out, the 10-second figures)
 * go to debug.log only then, for bug reports. Set by abse_input_init. */
extern int abse_verbose;
#define ABSE_VLOG(...)                                                                                              \
  do {                                                                                                             \
    if (abse_verbose)                                                                                               \
      debugPrintf(__VA_ARGS__);                                                                                    \
  } while (0)

/* ------------------------------------------------------------- abse_test.c */
/* <game folder>/test_script.txt: timed inputs and pictures (unattended runs). */
void abse_test_init(void);
int abse_test_active(void);
int abse_test_apply(uint64_t *down, uint64_t *held, float *lsx, float *lsy, float *rsx, float *rsy, int *touch,
                   float *tx, float *ty);

/* ----------------------------------------------------------- abse_message.c */
/* A short line at the top of the screen for a few seconds (controls
 * switched, a hint). */
void abse_message(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
int abse_message_active(void);
void abse_message_draw(void);

#endif
