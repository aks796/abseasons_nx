/* dcr_config.c -- Angry Birds Seasons' settings: config.ini's
 * options, on the runtime's INI engine (runtime/source/rt_cfg.c).
 *
 * Written with every option, its default and a line of explanation on the
 * first start; an existing file gets the options a newer build adds, at the
 * end, so edits and comments survive updates. Read once at start-up: changes
 * apply the next time the game starts. MIT.
 */
#include <stdio.h>
#include <stdlib.h>
#include <strings.h>
#include <switch.h>

#include "dcr_config.h"
#include "rt_cfg.h"
#include "util.h"

static DcrConfig g_cfg = {
    .aim = ABSE_AIM_PULL,
    .aim_speed = 1.0f,
    .pointer_speed = 14.0f,
    .menu_focus = 1,
    .scheme = ABSE_SCHEME_CONSOLE,
    .cursor_size = 1.0f,
    .focus_outline = 1,
    .free_shop = 1,
    .online = 1,
    .res_w = 1280,
    .res_h = 720,
    .boost = 1,
    .lua_bridge = 1,
};

const DcrConfig *dcr_config(void) { return &g_cfg; }

static const CfgOpt k_opts[] = {
    {"game", "language", "auto",
     "auto (the console's language) or one of: en fr de it es pt ru nl sv da fi\n"
     "# nb pl tr ja ko zh (zh = simplified, zh_tw = traditional).",
     CFG_TEXT, NULL, NULL, 0, 0, 0, 0},
    {"game", "free_shop", "true",
     "The shop works offline and is free: real-money items (bird coin packs,\n"
     "# the Mighty Eagle, Ham Dunk, the Ragnahog calendar) cost nothing and\n"
     "# bird-coin items are not charged (Rovio's store is gone); ads are removed.\n"
     "# Power-ups cost no coins in the shop either, and the game's offers (the\n"
     "# pause page's power birds, power-up reminders, Sling Scope offers, the\n"
     "# rating prompt) are not shown.\n"
     "# false: the shop as the game has it offline.",
     CFG_BOOL, NULL, &g_cfg.free_shop, 0, 0, 0, 0},
    {"game", "all_bird_wear", "false",
     "Every piece of Bird Wear (the hats) collected in the journal, to put on.\n"
     "# The save keeps only what was earned: false again, the collection is as it\n"
     "# was (a hat put on stays on).",
     CFG_BOOL, NULL, &g_cfg.all_bird_wear, 0, 0, 0, 0},
    {"network", "online", "true",
     "The game's own online parts through the console's internet: the edition's\n"
     "# server (the date, the cloud settings, the Pig Challenge's leaderboards; a\n"
     "# guest log-in by itself, named after the Switch profile). false: offline,\n"
     "# as on a phone with no network.",
     CFG_BOOL, NULL, &g_cfg.online, 0, 0, 0, 0},
    CFG_ROW_SWAP_AB("Swap A and B (true: B launches and selects, A goes back).", &g_cfg.swap_ab),
    {"controls", "aim", "pull",
     "pull: the left stick pulls the bird back the way it points, as in Angry\n"
     "# Birds Trilogy (push the stick left to fire right). push: the stick points\n"
     "# the way the bird will fly.",
     CFG_CHOICE, "pull,push", &g_cfg.aim, 0, 0, 0, 0},
    {"controls", "fine_aim_speed", "1.0",
     "How far one D-pad press moves the aim while a bird is pulled back:\n"
     "# 0.25 to 4.",
     CFG_FLOAT, NULL, &g_cfg.aim_speed, 0.25f, 4.0f, 0, 0},
    {"controls", "pointer_speed", "14",
     "Speed of the pointer (the finger): pixels per frame at full stick, 4 to 40.",
     CFG_FLOAT, NULL, &g_cfg.pointer_speed, 4.0f, 40.0f, 0, 0},
    {"controls", "menu_focus", "true",
     "Menus: the D-pad and the left stick jump between the buttons on screen and\n"
     "# A presses the highlighted one. false: the pointer in menus instead.",
     CFG_BOOL, NULL, &g_cfg.menu_focus, 0, 0, 0, 0},
    {"controls", "scheme", "console",
     "The controls at start. console: aim with the stick, highlighted buttons.\n"
     "# cursor: a pointer you tap and drag with (A). R switches between them\n"
     "# while playing.",
     CFG_CHOICE, "console,cursor", &g_cfg.scheme, 0, 0, 0, 0},
    {"controls", "cursor_size", "1.0",
     "Size of the pointer (the game's tutorial finger), 0.5 to 3.",
     CFG_FLOAT, NULL, &g_cfg.cursor_size, 0.5f, 3.0f, 0, 0},
    {"controls", "focus_outline", "true",
     "Menus: the ring around the highlighted button follows the button's own\n"
     "# shape (read from the APK's sprite sheets). false: the button's box.",
     CFG_BOOL, NULL, &g_cfg.focus_outline, 0, 0, 0, 0},
    CFG_ROW_RESOLUTION("720",
                       "Rendering resolution: 720, 1080 or auto (1080 if docked when the game\n"
                       "# starts). The Switch scales the picture to the screen either way."),
    CFG_ROW_BOOST(CFG_HELP_BOOST, &g_cfg.boost),
    CFG_ROW_GL_SELFTEST(&g_cfg.gl_selftest),
    CFG_ROW_BOOT_LOG(CFG_HELP_BOOT_LOG, &g_cfg.boot_log),
    CFG_ROW_LOG_JNI(CFG_HELP_LOG_JNI, &g_cfg.log_jni),
    {"debug", "lua_bridge", "true",
     "The controller script that runs inside the game (aiming, camera, menu\n"
     "# buttons). false: touch and the pointer only.",
     CFG_BOOL, NULL, &g_cfg.lua_bridge, 0, 0, 0, 0},
    {"debug", "log_lua", "false",
     "Log the controls in detail, for bug reports: each button move, screen and\n"
     "# page turn, the camera, and the controller script's view once a second.\n"
     "# Leave it off to play: it costs a little speed.",
     CFG_BOOL, NULL, &g_cfg.log_lua, 0, 0, 0, 0},
    {"debug", "profile", "true",
     "Every 45 s, for 3 s, note where the game's frames spend their time and\n"
     "# write the busiest code to debug.log (for finding what slows the menus).\n"
     "# Costs next to nothing; false: off.",
     CFG_BOOL, NULL, &g_cfg.profile, 0, 0, 0, 0},
};

static void apply(void) {
  const RtConfig *rt = rt_config();
  g_cfg.res_w = rt->res_w;
  g_cfg.res_h = rt->res_h;

  const char *lang = rt_config_get("game", "language");
  g_cfg.locale[0] = 0;
  if (lang && strcasecmp(lang, "auto"))
    snprintf(g_cfg.locale, sizeof g_cfg.locale, "%s", lang);

  const char *r = rt_config_get("display", "resolution");
  int docked = appletGetOperationMode() == AppletOperationMode_Console;
  debugPrintf("[config] language %s; %dx%d (%s, %s); A/B %s; aim %s, fine aim %.2f, pointer %.0f; "
              "menu focus %s (%s); controls %s; CPU boost %s; Lua bridge %s; free shop %s; online %s\n",
              g_cfg.locale[0] ? g_cfg.locale : "auto", g_cfg.res_w, g_cfg.res_h, r ? r : "720",
              docked ? "docked" : "handheld", g_cfg.swap_ab ? "swapped" : "normal",
              g_cfg.aim == ABSE_AIM_PULL ? "pull" : "push", (double)g_cfg.aim_speed,
              (double)g_cfg.pointer_speed, g_cfg.menu_focus ? "on" : "off",
              g_cfg.focus_outline ? "shaped ring" : "box ring", g_cfg.scheme == ABSE_SCHEME_CURSOR ? "cursor" : "console",
              g_cfg.boost ? "on" : "off", g_cfg.lua_bridge ? "on" : "off", g_cfg.free_shop ? "on" : "off",
              g_cfg.online ? "on" : "off");
}

static const CfgTable k_table = {
    .opts = k_opts,
    .nopts = CFG_COUNT(k_opts),
    .version = 1,
    .apply = apply,
};

void dcr_config_load(void) { rt_config_load(&k_table); }
