/* abse_guest.c -- the guest player's name: the Switch user's nickname.
 *
 * The guest log-in (made by itself, abse_ctl.lua's OX.auto_login, or the
 * game's own at start-up for a returning guest) logs in to the edition's
 * PlayFab server; on success the engine names the player "Guest" and six
 * characters of its PlayFab id and passes that through
 * PlayFabWrapper::setUserName (lib+0xf6dd8: r0 the returned std::string, r1
 * the wrapper, r2 the name, r3 a suffix), which sends it as the display name
 * (UpdateUserTitleDisplayName: "name$<device id>", what leaderboards show
 * before the '$') and returns it -- the name the menus show
 * (getFacebookUserName: the journal, the Pig Challenge). Here that
 * function's entry is hooked: a "Guest" name of that shape is replaced by
 * the Switch user's nickname (abse_user.c; round 1 asked for a name on the
 * keyboard -- the player chose the profile's, with no buttons). The name is
 * made a std::string by the library's own constructor (gnustl's copy-on-write
 * string: lib+0x651674, Thumb). The function's first two instructions are
 * checked first; another build of the game is left alone. The original runs
 * on through abse_hooks.S. MIT. */
#include <stdio.h>
#include <string.h>
#include <switch.h>

#include "abse.h"
#include "dcr_config.h"
#include "so_util.h"
#include "util.h"


#define SETUSERNAME 0xf6dd8u
#define STRING_CTOR 0x651674u /* std::string(const char *, const allocator &), Thumb */

void *abse_setusername_orig(void *ret, void *self, void *name, void *suffix); /* abse_hooks.S */
uintptr_t abse_setusername_cont;                                             /* (its jump back) */

/* ------------------------------------------------------ the player's name */
/* The Switch user's nickname, cleaned: printable ASCII without '"', '\\', '$',
 * ':' (the request is not escaped; '$' and ':' are the name's own
 * separators; the game's fonts have ASCII), 12 characters at most (the
 * game's name boxes are sized for that). "" when nothing usable: the game's
 * Guest name stays. */
#define NAME_MAX_LEN 12

static void clean_name(const char *in, char *out, size_t cap) {
  size_t k = 0;
  for (; in && *in && k + 1 < cap && k < NAME_MAX_LEN; in++) {
    const unsigned char c = (unsigned char)*in;
    if (c < 0x20 || c > 0x7e || c == '"' || c == '\\' || c == '$' || c == ':')
      continue;
    if (c == ' ' && k == 0)
      continue;
    out[k++] = (char)c;
  }
  while (k && out[k - 1] == ' ')
    k--;
  out[k] = 0;
}

static void player_name(char *out, size_t cap) { clean_name(abse_user_nickname(), out, cap); }

/* The name as the library's std::string, made once per name (and kept:
 * copies of a gnustl string share it) */
static void *name_string(void) {
  static char made[64];
  static uint32_t obj;
  char name[64];
  player_name(name, sizeof name);
  if (!name[0])
    return NULL;
  if (strcmp(name, made)) {
    void (*ctor)(void *self, const char *s, const void *alloc) =
        (void (*)(void *, const char *, const void *))((uintptr_t)g_mod_game.load_virtbase + STRING_CTOR + 1);
    static const uint32_t alloc; /* std::allocator<char>: empty */
    ctor(&obj, name, &alloc);    /* (the last one is not freed: copies may still share it) */
    snprintf(made, sizeof made, "%s", name);
    debugPrintf("[guest] the guest player's name: %s\n", made);
  }
  return &obj;
}

static void *setusername_hook(void *ret, void *self, void *name, void *suffix) {
  const char *p = name ? *(const char *const *)name : NULL;
  if (p && ((const int *)p)[-3] == 11 && !memcmp(p, "Guest", 5)) {
    void *mine = name_string();
    if (mine)
      name = mine;
  }
  return abse_setusername_orig(ret, self, name, suffix);
}

void abse_guest_install(void) {
  if (!dcr_config()->online)
    return;
  const uintptr_t base = (uintptr_t)g_mod_game.load_virtbase;
  const uint32_t *w = (const uint32_t *)(base + SETUSERNAME);
  const uint16_t *t = (const uint16_t *)(base + STRING_CTOR);
  if (w[0] != 0xe92d4ff0u || w[1] != 0xe24ddfa1u || t[0] != 0xb570u) {
    debugPrintf("[guest] PlayFabWrapper::setUserName is not where 6.6.2 has it: the guest keeps its name\n");
    return;
  }
  abse_user_nickname(); /* (read now, not inside the game's call) */
  abse_setusername_cont = base + SETUSERNAME + 8;
  hook_arm(base + SETUSERNAME, (uintptr_t)setusername_hook);
  debugPrintf("[guest] the guest player's name will be the Switch user's\n");
}
