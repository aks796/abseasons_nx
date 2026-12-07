/* port_config.h -- Angry Birds Seasons' settings for the android32 runtime.
 *
 * Macros only: the runtime's C files, its assembly and the launcher all read
 * this (runtime/source/rt_settings.h). What each setting does is next to its
 * default in the runtime; runtime/docs/ lists them all. MIT.
 */
#ifndef PORT_CONFIG_H
#define PORT_CONFIG_H

/* ------------------------------------------------------------------ the game */
#define PORT_TITLE    "Angry Birds Seasons"
#define PORT_NAME     "abseasons_nx"
#define PORT_PACKAGE  "com.rovio.angrybirdsseasons.wp"
#define PORT_BANNER   "abseasons_nx: Angry Birds Seasons (Rovio Fusion engine, armeabi-v7a)"

/* The APK, by what is in it (any name): it holds Seasons' library. Of
 * several, the "Angry Birds Seasons WebPit" fan edition (com.rovio.angrybirdsseasons.wp,
 * built on Rovio's Seasons 6.6.2) first; Rovio's own Seasons 6.6.2
 * (com.rovio.angrybirdsseasons) has the same library and runs as well. It
 * becomes game.apk, as in the other ports (the one there before
 * game.apk.previous, other copies *.unused); .setup goes by the entries'
 * CRCs, so a new name unpacks nothing again. */
#define PORT_APK_DESC "Angry Birds Seasons (com.rovio.angrybirdsseasons.wp, armeabi-v7a)"
#define PORT_APK_ROLES                                                                              \
  {.what = "the game", .name = "game.apk",                                                        \
   .need = (const char *const[]){"lib/armeabi-v7a/libAngryBirdsSeasonsFull.so", NULL},            \
   .package = "com.rovio.angrybirdsseasons.wp", .flags = RT_APK_PACKAGE_BONUS | RT_APK_ADOPT}
#define PORT_LAUNCHER_START_NOTE "(the first start unpacks the game's library from the APK)"

/* ------------------------------------------------------------------ libc */
#define RT_PROC_COMM "com.rovio.angry" /* /proc/self/stat's comm: the package, cut at 15 */

/* ------------------------------------------------------------------ input */
#define RT_PAD_MAX_PLAYERS 1

#endif
