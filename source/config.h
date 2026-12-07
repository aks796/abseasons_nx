/* config.h -- Angry Birds Seasons' own constants. The runtime's settings
 * (folder, package, screen size, the library's region) are in port_config.h
 * (runtime/source/rt_settings.h).
 *
 * Angry Birds Seasons "AB Seasons WP" (com.rovio.angrybirdsseasons.wp,
 * versionName 6.7.0, versionCode 6620): a fan edition of Rovio's Angry Birds
 * Seasons 6.6.2, armeabi-v7a. Rovio's own "Fusion" C++ engine (Lua 5.1 +
 * Box2D, GLES2), one native library, Rovio's 6.6.2 build unchanged; the
 * edition changes only the game's data. MIT.
 */
#ifndef ABSE_CONFIG_H
#define ABSE_CONFIG_H

#include "rt_settings.h"

/* The game's library: libAngryBirdsSeasonsFull.so 6.6.2's highest
 * p_vaddr+p_memsz is 0x857188 (~8.3 MB), in PORT_SO_REGION_BYTES (32 MB). */
#define ABSE_LIB_GAME     "libAngryBirdsSeasonsFull.so"
#define ABSE_VERSION      "6.6.2"

#endif /* ABSE_CONFIG_H */
