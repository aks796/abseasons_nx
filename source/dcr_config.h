/* dcr_config.h -- the player's settings, from <game folder>/config.ini (dcr_config.c). */
#ifndef DCR_USER_CONFIG_H
#define DCR_USER_CONFIG_H

/* [controls] aim: which way the left stick moves the bird in the slingshot. */
enum { ABSE_AIM_PULL, /* the bird goes where the stick points (Angry Birds Trilogy) */
       ABSE_AIM_PUSH  /* the stick points where the bird will fly */ };

/* [controls] scheme: how the controller plays at start (R switches). */
enum { ABSE_SCHEME_CONSOLE, /* aim with the stick, buttons highlighted */
       ABSE_SCHEME_CURSOR   /* a pointer you tap and drag with */ };

typedef struct {
  char locale[8];        /* [game] language: "en_US"... ("" = the console's language) */
  int swap_ab;           /* [controls] swap_a_b */
  int aim;               /* [controls] aim: ABSE_AIM_* */
  float aim_speed;       /* [controls] fine_aim_speed: D-pad precision nudge */
  float pointer_speed;   /* [controls] pointer_speed: px per frame at full stick */
  int menu_focus;        /* [controls] menu_focus: D-pad / stick jump between buttons */
  int scheme;            /* [controls] scheme: ABSE_SCHEME_* at start */
  float cursor_size;     /* [controls] cursor_size: the pointer's size */
  int focus_outline;     /* [controls] focus_outline: the ring follows the button's shape */
  int free_shop;         /* [game] free_shop: purchases are free and the store "online" */
  int all_bird_wear;     /* [game] all_bird_wear: every hat in the journal */
  int online;            /* [network] online: real sockets for the game (abse_net.c) */
  int res_w, res_h;      /* [display] resolution */
  int boost;             /* [performance] boost_cpu_when_loading */
  int gl_selftest;       /* [debug] gl_selftest */
  int boot_log;          /* [debug] boot_log_on_screen */
  int log_jni;           /* [debug] log_java_calls */
  int lua_bridge;        /* [debug] lua_bridge: the controller script inside the game's Lua */
  int log_lua;           /* [debug] log_lua: its per-second state line */
  int profile;           /* [debug] profile: the frame thread sampled now and then (abse_prof.c) */
} DcrConfig;

/* Read config.ini (writing it with the defaults, or adding missing options,
 * first). Early in main(); the defaults hold until then. */
void dcr_config_load(void);
const DcrConfig *dcr_config(void);

#endif
