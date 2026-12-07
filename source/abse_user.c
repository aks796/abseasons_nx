/* abse_user.c -- the Switch user playing: their profile's nickname, the name
 * the game's guest player gets on the edition's leaderboards (abse_guest.c).
 *
 * Which user: the one the HOME menu started the game for (the preselected
 * user, when the forwarder asks for one), else the user who last opened a
 * game (the one holding the controller, as a rule), else the console's only
 * or first user. No picker is shown. The account service as Disney Crossy
 * Road's port uses it (dcr_profile.c, tested on hardware). MIT. */
#include <stdio.h>
#include <string.h>
#include <switch.h>

#include "abse.h"
#include "util.h"

static char g_name[0x21];
static int g_tried;

const char *abse_user_nickname(void) {
  if (g_tried)
    return g_name[0] ? g_name : NULL;
  g_tried = 1;
  Result rc = accountInitialize(AccountServiceType_Application);
  if (R_FAILED(rc)) {
    debugPrintf("[user] account service unavailable (0x%x): no nickname\n", rc);
    return NULL;
  }
  AccountUid uid;
  memset(&uid, 0, sizeof uid);
  const char *how = "preselected";
  if (R_FAILED(accountGetPreselectedUser(&uid)) || !accountUidIsValid(&uid)) {
    how = "last to open a game";
    if (R_FAILED(accountGetLastOpenedUser(&uid)) || !accountUidIsValid(&uid)) {
      AccountUid all[ACC_USER_LIST_SIZE];
      s32 n = 0;
      how = "the console's first";
      if (R_FAILED(accountListAllUsers(all, ACC_USER_LIST_SIZE, &n)) || n < 1)
        n = 0;
      if (n > 0)
        uid = all[0];
    }
  }
  AccountProfile pr;
  if (accountUidIsValid(&uid) && R_SUCCEEDED(accountGetProfile(&pr, uid))) {
    AccountProfileBase base;
    AccountUserData ud;
    if (R_SUCCEEDED(accountProfileGet(&pr, &ud, &base))) {
      size_t n = strnlen(base.nickname, sizeof base.nickname);
      if (n >= sizeof g_name)
        n = sizeof g_name - 1;
      memcpy(g_name, base.nickname, n);
      g_name[n] = 0;
    }
    accountProfileClose(&pr);
  }
  debugPrintf("[user] %s user: %s\n", how, g_name[0] ? g_name : "(no nickname)");
  return g_name[0] ? g_name : NULL;
}
