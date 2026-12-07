/* abse_aes.c -- AES-256-CBC decryption (FIPS-197), for the game's encrypted
 * JSON (abse_shape.c reads the sprite sheets' frames). libnx32 has no
 * software AES (libnx's uses the ARMv8 crypto instructions). Plain table
 * code: a megabyte of sheets takes a moment once. MIT.
 */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

static const uint8_t k_sbox[256] = {
    0x63, 0x7c, 0x77, 0x7b, 0xf2, 0x6b, 0x6f, 0xc5, 0x30, 0x01, 0x67, 0x2b, 0xfe, 0xd7, 0xab, 0x76, 0xca, 0x82, 0xc9,
    0x7d, 0xfa, 0x59, 0x47, 0xf0, 0xad, 0xd4, 0xa2, 0xaf, 0x9c, 0xa4, 0x72, 0xc0, 0xb7, 0xfd, 0x93, 0x26, 0x36, 0x3f,
    0xf7, 0xcc, 0x34, 0xa5, 0xe5, 0xf1, 0x71, 0xd8, 0x31, 0x15, 0x04, 0xc7, 0x23, 0xc3, 0x18, 0x96, 0x05, 0x9a, 0x07,
    0x12, 0x80, 0xe2, 0xeb, 0x27, 0xb2, 0x75, 0x09, 0x83, 0x2c, 0x1a, 0x1b, 0x6e, 0x5a, 0xa0, 0x52, 0x3b, 0xd6, 0xb3,
    0x29, 0xe3, 0x2f, 0x84, 0x53, 0xd1, 0x00, 0xed, 0x20, 0xfc, 0xb1, 0x5b, 0x6a, 0xcb, 0xbe, 0x39, 0x4a, 0x4c, 0x58,
    0xcf, 0xd0, 0xef, 0xaa, 0xfb, 0x43, 0x4d, 0x33, 0x85, 0x45, 0xf9, 0x02, 0x7f, 0x50, 0x3c, 0x9f, 0xa8, 0x51, 0xa3,
    0x40, 0x8f, 0x92, 0x9d, 0x38, 0xf5, 0xbc, 0xb6, 0xda, 0x21, 0x10, 0xff, 0xf3, 0xd2, 0xcd, 0x0c, 0x13, 0xec, 0x5f,
    0x97, 0x44, 0x17, 0xc4, 0xa7, 0x7e, 0x3d, 0x64, 0x5d, 0x19, 0x73, 0x60, 0x81, 0x4f, 0xdc, 0x22, 0x2a, 0x90, 0x88,
    0x46, 0xee, 0xb8, 0x14, 0xde, 0x5e, 0x0b, 0xdb, 0xe0, 0x32, 0x3a, 0x0a, 0x49, 0x06, 0x24, 0x5c, 0xc2, 0xd3, 0xac,
    0x62, 0x91, 0x95, 0xe4, 0x79, 0xe7, 0xc8, 0x37, 0x6d, 0x8d, 0xd5, 0x4e, 0xa9, 0x6c, 0x56, 0xf4, 0xea, 0x65, 0x7a,
    0xae, 0x08, 0xba, 0x78, 0x25, 0x2e, 0x1c, 0xa6, 0xb4, 0xc6, 0xe8, 0xdd, 0x74, 0x1f, 0x4b, 0xbd, 0x8b, 0x8a, 0x70,
    0x3e, 0xb5, 0x66, 0x48, 0x03, 0xf6, 0x0e, 0x61, 0x35, 0x57, 0xb9, 0x86, 0xc1, 0x1d, 0x9e, 0xe1, 0xf8, 0x98, 0x11,
    0x69, 0xd9, 0x8e, 0x94, 0x9b, 0x1e, 0x87, 0xe9, 0xce, 0x55, 0x28, 0xdf, 0x8c, 0xa1, 0x89, 0x0d, 0xbf, 0xe6, 0x42,
    0x68, 0x41, 0x99, 0x2d, 0x0f, 0xb0, 0x54, 0xbb, 0x16};

static uint8_t g_inv[256];
static uint8_t g_m9[256], g_m11[256], g_m13[256], g_m14[256]; /* GF(2^8) products for InvMixColumns */
static int g_inv_ready;

static uint8_t xt(uint8_t x) { return (uint8_t)((x << 1) ^ ((x & 0x80) ? 0x1b : 0)); }
static uint8_t mul(uint8_t x, uint8_t y) {
  uint8_t r = 0;
  while (y) {
    if (y & 1)
      r ^= x;
    x = xt(x);
    y >>= 1;
  }
  return r;
}

/* 15 round keys of 16 bytes from a 32-byte key */
static void expand(const uint8_t *key, uint8_t rk[240]) {
  memcpy(rk, key, 32);
  uint8_t rcon = 1;
  for (int i = 8; i < 60; i++) {
    uint8_t t[4];
    memcpy(t, rk + 4 * (i - 1), 4);
    if (i % 8 == 0) {
      const uint8_t u = t[0];
      t[0] = (uint8_t)(k_sbox[t[1]] ^ rcon), t[1] = k_sbox[t[2]], t[2] = k_sbox[t[3]], t[3] = k_sbox[u];
      rcon = xt(rcon);
    } else if (i % 8 == 4) {
      for (int j = 0; j < 4; j++)
        t[j] = k_sbox[t[j]];
    }
    for (int j = 0; j < 4; j++)
      rk[4 * i + j] = rk[4 * (i - 8) + j] ^ t[j];
  }
}

static void decrypt_block(const uint8_t rk[240], uint8_t s[16]) {
  for (int j = 0; j < 16; j++)
    s[j] ^= rk[14 * 16 + j];
  for (int round = 13; round >= 0; round--) {
    /* inverse shift rows (state is column-major: s[4c + r]) */
    uint8_t t[16];
    for (int c = 0; c < 4; c++)
      for (int r = 0; r < 4; r++)
        t[4 * ((c + r) % 4) + r] = s[4 * c + r];
    /* inverse s-box, round key */
    for (int j = 0; j < 16; j++)
      s[j] = (uint8_t)(g_inv[t[j]] ^ rk[round * 16 + j]);
    if (round == 0)
      break;
    /* inverse mix columns */
    for (int c = 0; c < 4; c++) {
      const uint8_t a0 = s[4 * c], a1 = s[4 * c + 1], a2 = s[4 * c + 2], a3 = s[4 * c + 3];
      s[4 * c] = (uint8_t)(g_m14[a0] ^ g_m11[a1] ^ g_m13[a2] ^ g_m9[a3]);
      s[4 * c + 1] = (uint8_t)(g_m9[a0] ^ g_m14[a1] ^ g_m11[a2] ^ g_m13[a3]);
      s[4 * c + 2] = (uint8_t)(g_m13[a0] ^ g_m9[a1] ^ g_m14[a2] ^ g_m11[a3]);
      s[4 * c + 3] = (uint8_t)(g_m11[a0] ^ g_m13[a1] ^ g_m9[a2] ^ g_m14[a3]);
    }
  }
}

/* buf (len a multiple of 16) decrypted in place; iv is not changed */
void abse_aes256_cbc_decrypt(const uint8_t key[32], const uint8_t iv_in[16], uint8_t *buf, size_t len) {
  if (!g_inv_ready) {
    for (int i = 0; i < 256; i++) {
      g_inv[k_sbox[i]] = (uint8_t)i;
      g_m9[i] = mul((uint8_t)i, 9), g_m11[i] = mul((uint8_t)i, 11);
      g_m13[i] = mul((uint8_t)i, 13), g_m14[i] = mul((uint8_t)i, 14);
    }
    g_inv_ready = 1;
  }
  uint8_t rk[240], iv[16], next[16];
  expand(key, rk);
  memcpy(iv, iv_in, 16);
  for (size_t off = 0; off + 16 <= len; off += 16) {
    uint8_t *b = buf + off;
    memcpy(next, b, 16);
    decrypt_block(rk, b);
    for (int j = 0; j < 16; j++)
      b[j] ^= iv[j];
    memcpy(iv, next, 16);
  }
}

/* ------------------------------------------------------------ encryption */
/* (abse_fixups.c: a game file the port corrects goes back in the game's
 * container, which the engine insists on for some files) */
static void encrypt_block(const uint8_t rk[240], uint8_t s[16]) {
  for (int j = 0; j < 16; j++)
    s[j] ^= rk[j];
  for (int round = 1; round <= 14; round++) {
    /* s-box, shift rows (state is column-major: s[4c + r]) */
    uint8_t t[16];
    for (int c = 0; c < 4; c++)
      for (int r = 0; r < 4; r++)
        t[4 * c + r] = k_sbox[s[4 * ((c + r) % 4) + r]];
    if (round < 14) {
      /* mix columns */
      for (int c = 0; c < 4; c++) {
        const uint8_t a0 = t[4 * c], a1 = t[4 * c + 1], a2 = t[4 * c + 2], a3 = t[4 * c + 3];
        const uint8_t all = (uint8_t)(a0 ^ a1 ^ a2 ^ a3);
        t[4 * c] = (uint8_t)(a0 ^ all ^ xt((uint8_t)(a0 ^ a1)));
        t[4 * c + 1] = (uint8_t)(a1 ^ all ^ xt((uint8_t)(a1 ^ a2)));
        t[4 * c + 2] = (uint8_t)(a2 ^ all ^ xt((uint8_t)(a2 ^ a3)));
        t[4 * c + 3] = (uint8_t)(a3 ^ all ^ xt((uint8_t)(a3 ^ a0)));
      }
    }
    for (int j = 0; j < 16; j++)
      s[j] = (uint8_t)(t[j] ^ rk[round * 16 + j]);
  }
}

/* buf (len a multiple of 16) encrypted in place; iv is not changed */
void abse_aes256_cbc_encrypt(const uint8_t key[32], const uint8_t iv_in[16], uint8_t *buf, size_t len) {
  uint8_t rk[240], iv[16];
  expand(key, rk);
  memcpy(iv, iv_in, 16);
  for (size_t off = 0; off + 16 <= len; off += 16) {
    uint8_t *b = buf + off;
    for (int j = 0; j < 16; j++)
      b[j] ^= iv[j];
    encrypt_block(rk, b);
    memcpy(iv, b, 16);
  }
}
