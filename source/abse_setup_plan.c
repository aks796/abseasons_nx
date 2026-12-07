/* abse_setup_plan.c -- Angry Birds Seasons' part of the first launch: its
 * plan for the runtime's dcr_setup.c, which does the work.
 *
 * The bar, in permille of the whole first launch:
 *   100- 500  libAngryBirdsSeasonsFull.so unpacked (by bytes)
 *   550- 950  the Java class list (by dex file)
 *        1000 the game starts
 *
 * .setup keys, which must not change (or every player unpacks again once):
 * libAngryBirdsSeasonsFull.so, classes.txt. MIT.
 */
#include "dcr_setup.h"

static const char *const k_libs[] = {"libAngryBirdsSeasonsFull.so"};

const RtSetupPlan port_setup_plan = {
    .libs = k_libs,
    .nlibs = 1,
    .libs_what = "Unpacking the game",
    .apk_requirement = "This port needs Angry Birds Seasons 6.6.2 (com.rovio.angrybirdsseasons.wp\n"
                       "or com.rovio.angrybirdsseasons, armeabi-v7a): use the APK of that game.",
    .libs_p0 = 100,
    .libs_p1 = 500,
    .classes_p0 = 550,
    .classes_p1 = 950,
};
