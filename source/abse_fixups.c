/* abse_fixups.c -- files of the game's own changed as it reads them (the
 * AAssetManager, abse_assets.c), where the edition's data has a fault.
 *
 * data/images/common/INGAME_BIRDS.compo.json: in the "Angry Birds Seasons WebPit"
 * edition it is a copy of INGAME_POWERUPS.compo.json -- every composite
 * sprite of the power-ups, besides the two the birds' group needs. The
 * birds' group is loaded at start-up, long before the power-ups' sheets,
 * so three of its composites are made with parts that are not there yet
 * ("Could not find sprite SLING_SHOT_01_FRONT", SLINGSHOT_POWERUP,
 * INGAME_HOMINGHAT...: debug.log at start-up), and the first making of a
 * composite is the one kept: with the Sling Scope on (the power-up's
 * tutorial gives one), the slingshot's front is SLINGSHOT_POWERUP_BASIC --
 * drawn without its fork. The birds' copy is served without those three;
 * the power-ups' own file makes them, whole, when their group loads. The
 * file goes back in the game's container (the compo loader takes nothing
 * else: "Unrecognized compressed archive"): "\x89LZMA\r\n\x1a\n" and an
 * LZMA stream (abse_lzenc.c), AES-256-CBC with the game's key, zero IV,
 * PKCS#7. MIT.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "abse.h"
#include "util.h"

char *abse_json_decode(uint8_t *raw, size_t len); /* abse_shape.c */
uint8_t *abse_lzma_alone(const uint8_t *in, size_t len, size_t *out_len); /* abse_lzenc.c */
void abse_aes256_cbc_encrypt(const uint8_t key[32], const uint8_t iv_in[16], uint8_t *buf, size_t len);

/* plain bytes -> the game's container (malloc()ed), or NULL */
static uint8_t *wrap(const uint8_t *in, size_t len, size_t *out_len) {
  static const uint8_t magic[9] = {0x89, 'L', 'Z', 'M', 'A', '\r', '\n', 0x1a, '\n'};
  size_t zl = 0;
  uint8_t *z = abse_lzma_alone(in, len, &zl);
  if (!z)
    return NULL;
  const size_t m = sizeof magic + zl, padded = (m / 16 + 1) * 16;
  uint8_t *c = malloc(padded);
  if (c) {
    memcpy(c, magic, sizeof magic);
    memcpy(c + sizeof magic, z, zl);
    for (size_t i = m; i < padded; i++)
      c[i] = (uint8_t)(padded - m);
    static const uint8_t iv[16];
    abse_aes256_cbc_encrypt((const uint8_t *)"zePhest5faQuX2S2Apre@4reChAtEvUt", iv, c, padded);
    *out_len = padded;
  }
  free(z);
  return c;
}

/* the end of the JSON value starting at p (an object or array; strings
 * skipped), or NULL */
static const char *value_end(const char *p) {
  int depth = 0, str = 0;
  for (; *p; p++) {
    if (str) {
      if (*p == '\\' && p[1])
        p++;
      else if (*p == '"')
        str = 0;
      continue;
    }
    if (*p == '"')
      str = 1;
    else if (*p == '{' || *p == '[')
      depth++;
    else if (*p == '}' || *p == ']') {
      if (--depth == 0)
        return p + 1;
    }
  }
  return NULL;
}

/* the object {"name":"<name>",...} taken out of its array, with its comma */
static int drop_object(char *json, const char *name) {
  char pat[96];
  snprintf(pat, sizeof pat, "{\"name\":\"%s\"", name);
  char *o = strstr(json, pat);
  if (!o)
    return 0;
  const char *e = value_end(o);
  if (!e)
    return 0;
  char *from = o, *to = (char *)e;
  if (*to == ',')
    to++; /* the comma after it */
  else if (from > json && from[-1] == ',')
    from--; /* the last one: the comma before it */
  memmove(from, to, strlen(to) + 1);
  return 1;
}

static const char *const k_birds_extra[] = {"HOMINGHAT_REDBIRD", "HOMINGHAT_RADAR", "SLINGSHOT_POWERUP_BASIC"};

int abse_asset_fixup(const char *name, uint8_t **buf, size_t *len) {
  if (!name || strcmp(name, "data/images/common/INGAME_BIRDS.compo.json"))
    return 0;
  uint8_t *copy = malloc(*len);
  if (!copy)
    return 0;
  memcpy(copy, *buf, *len);
  char *json = abse_json_decode(copy, *len);
  free(copy);
  if (!json)
    return 0;
  int n = 0;
  for (unsigned i = 0; i < sizeof k_birds_extra / sizeof k_birds_extra[0]; i++)
    n += drop_object(json, k_birds_extra[i]);
  if (!n) {
    free(json);
    return 0;
  }
  size_t cl = 0;
  uint8_t *c = wrap((const uint8_t *)json, strlen(json), &cl);
  free(json);
  if (!c)
    return 0;
  free(*buf);
  *buf = c;
  *len = cl;
  static int said;
  if (!said++)
    debugPrintf("[assets] %s: served without the power-ups' %d composites (made with their own group)\n", name,
                n);
  return 1;
}
