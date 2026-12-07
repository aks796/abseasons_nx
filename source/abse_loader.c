/* abse_loader.c -- loading Angry Birds Seasons' engine.
 *
 * The APK carries three armeabi-v7a libraries; only one is the game:
 *   libAngryBirdsSeasonsFull.so  Rovio's Fusion engine + the game (Lua 5.1,
 *                            Box2D, libpng/jpeg/webp, libVorbis, libcurl,
 *                            BoringSSL, protobuf, Breakpad...), all
 *                            statically linked; imports only bionic libc/m,
 *                            pthread, GLES2, five AAssetManager calls and
 *                            liblog
 *   libjs.so, libadcolony.so   the AdColony ad SDK: not loaded
 * Java loads it with System.loadLibrary (Globals.loadLibraries): its
 * constructors run then, JNI_OnLoad right after (abse_boot.c).
 *
 * Unlike Angry Birds Space's engine, Seasons' (as Classic's) calls the Linux kernel's user
 * helpers, __kuser_cmpxchg (0xffff0fc0) and __kuser_memory_barrier
 * (0xffff0fa0), where Horizon has nothing: not from code literals (what the
 * runtime's so_fix_kuser_helpers looks for in the executable segment) but
 * through function pointers in .data -- protobuf's atomicops for ARM keep
 * pLinuxKernelCmpxchg and pLinuxKernelMemoryBarrier in every file that
 * includes them, 11 pairs here. Both kinds are pointed at the runtime's
 * kuser.S before the image is sealed. (The emulator found these: the first
 * protobuf constructor jumped to 0xffff0fa0.)
 *
 * Under an emulator (Ryujinx 1.1.1098: never on a Switch) the image runs
 * where it is staged. That is an svcMapMemory alias of a heap block, below
 * 0x80000000: Ryujinx's heap starts there, and its Thumb CBZ/CBNZ jump to a
 * sign-extended address (0xffffffff8...) in code above it -- the C++
 * runtime's std::string constructor died that way. Two kinds of the image's
 * instructions are rewritten for the emulator's decoder:
 *   - ARM VSWP and fixed-point VCVT: the runtime's stubs (emu_fixups.c), in a
 *     pool right behind the image;
 *   - the statically linked C++ runtime's Thumb atomics. Ryujinx's T32
 *     decoder has no LDREX/STREX, and __cxa_guard_acquire uses them in the
 *     static constructors (Angry Birds Space stops there in Ryujinx). The
 *     sequences are all "ldrex; op; strex Rd; cmp Rd, #0; bne/beq": each
 *     LDREX becomes LDR.W and each STREX STR.W, and the compare becomes
 *     MOVS Rd, #0 -- the success a store-exclusive reports, with Z set as the
 *     compare would set it. The same widths, so nothing moves. An emulator
 *     test loses the atomicity of these (rare) updates; hardware runs the
 *     originals.
 *
 * Nothing else writes code at run time, so the module is mapped and sealed
 * in one go. The only other change made to it is data: before its Lua states
 * exist, abse_lua_install() points a few entries of Lua's math library table
 * at the controller bridge (abse_lua.c). MIT.
 */
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>

#include "abse.h"
#include "config.h"
#include "dcr_path.h"
#include "emu_fixups.h"
#include "error.h"
#include "imports.h"
#include "so_util.h"
#include "util.h"

so_module g_mod_game;

#define EMU_POOL_BYTES 0x10000u

void *abse_native(const char *symbol) { return so_resolve_external(symbol); }

/* The kernel helpers' addresses kept as data (see the top). */
void dcr_kuser_cmpxchg(void);        /* kuser.S */
void dcr_kuser_memory_barrier(void); /* kuser.S */
static void fix_kuser_data(so_module *m) {
  int cmpxchg = 0, barrier = 0;
  for (int i = 0; i < m->phnum; i++) {
    const Elf32_Phdr *ph = &m->phdr[i];
    if (ph->p_type != PT_LOAD || !(ph->p_flags & PF_W))
      continue;
    uint32_t *w = (uint32_t *)(((uintptr_t)m->load_base + ph->p_vaddr + 3) & ~3u);
    const size_t nw = ph->p_filesz / 4;
    for (size_t k = 0; k < nw; k++) {
      if (w[k] == 0xffff0fc0u) {
        w[k] = (uint32_t)(uintptr_t)dcr_kuser_cmpxchg;
        cmpxchg++;
      } else if (w[k] == 0xffff0fa0u) {
        w[k] = (uint32_t)(uintptr_t)dcr_kuser_memory_barrier;
        barrier++;
      }
    }
  }
  debugPrintf("[boot] %s: kernel helper pointers in its data -> kuser.S (%d cmpxchg, %d barrier)\n",
              m->base_name, cmpxchg, barrier);
}

/* EMULATOR ONLY: the Thumb exclusive-access sequences, in .text. */
static void emu_thumb_exclusives(so_module *m) {
  uint32_t tlo = 0, thi = 0;
  for (int i = 0; i < m->elf_hdr->e_shnum; i++)
    if (!strcmp(m->shstrtab + m->sec_hdr[i].sh_name, ".text")) {
      tlo = m->sec_hdr[i].sh_addr;
      thi = tlo + m->sec_hdr[i].sh_size;
    }
  if (!thi)
    return;
  uint16_t *h = (uint16_t *)m->load_base;
  int st = 0, ld = 0, odd = 0;
  for (uint32_t off = tlo; off + 8 <= thi; off += 2) {
    uint16_t *p = (uint16_t *)((uint8_t *)h + off);
    if ((p[0] & 0xFFF0u) != 0xE840u)
      continue;
    /* STREX Rd, Rt, [Rn, #imm8*4] */
    const unsigned rn = p[0] & 15, rt = p[1] >> 12, rd = (p[1] >> 8) & 15, imm = (p[1] & 0xFFu) * 4;
    if (rn == 15)
      continue;
    uint16_t *c = p + 2;
    int wide;
    if (rd < 8 && c[0] == (uint16_t)(0x2800u | rd << 8)) {
      wide = 0; /* cmp rd, #0 */
    } else if (c[0] == (uint16_t)(0xF1B0u | rd) && c[1] == 0x0F00u) {
      wide = 1; /* cmp.w rd, #0 */
    } else {
      odd++;
      continue;
    }
    p[0] = (uint16_t)(0xF8C0u | rn); /* str.w rt, [rn, #imm] */
    p[1] = (uint16_t)(rt << 12 | imm);
    if (!wide) {
      c[0] = (uint16_t)(0x2000u | rd << 8); /* movs rd, #0 */
    } else {
      c[0] = 0xF05Fu; /* movs.w rd, #0 */
      c[1] = (uint16_t)(rd << 8);
    }
    st++;
    /* its LDREX, a few instructions before */
    for (int back = 1; back <= 10 && off >= tlo + 2u * back; back++) {
      uint16_t *q = p - back;
      if ((q[0] & 0xFFF0u) == 0xE850u && (q[1] & 0x0F00u) == 0x0F00u && (q[0] & 15) != 15) {
        const unsigned qn = q[0] & 15, qt = q[1] >> 12, qi = (q[1] & 0xFFu) * 4;
        q[0] = (uint16_t)(0xF8D0u | qn); /* ldr.w rt, [rn, #imm] */
        q[1] = (uint16_t)(qt << 12 | qi);
        ld++;
        break;
      }
    }
  }
  debugPrintf("[emu] %s: Thumb exclusives for Ryujinx's T32 decoder: %d STREX, %d LDREX rewritten "
              "(%d look-alikes left)\n", m->base_name, st, ld, odd);
}

/* EMULATOR ONLY: VQDMULH / VQRDMULH by scalar (abse_emu.S). Each site
 * becomes a branch to a stub in the pool:
 *   push {r0-r3, r12, lr}; ldr r0, =insn; ldr r12, =abse_emu_neon_call;
 *   blx r12; pop {r0-r3, r12, lr}; b back */
void abse_emu_neon_call(void); /* abse_emu.S */

static int64_t sat_s(int64_t v, int bits) {
  const int64_t hi = ((int64_t)1 << (bits - 1)) - 1, lo = -hi - 1;
  return v > hi ? hi : v < lo ? lo : v;
}

/* d: the saved registers (d16..d31, then d0..d15) */
void abse_emu_neon(uint64_t *d, uint32_t w) {
#define DREG(i) (d[(i) < 16 ? 16 + (i) : (i) - 16])
  const int quad = (w >> 24) & 1, size = (w >> 20) & 3, round = (w >> 8) & 1;
  const unsigned rd = ((w >> 22) & 1) << 4 | ((w >> 12) & 15), rn = ((w >> 7) & 1) << 4 | ((w >> 16) & 15);
  const int esize = size == 1 ? 16 : 32, lanes = 64 / esize;
  unsigned rm, idx;
  if (size == 1) {
    rm = w & 7;
    idx = ((w >> 5) & 1) << 1 | ((w >> 3) & 1);
  } else {
    rm = w & 15;
    idx = (w >> 5) & 1;
  }
  const uint64_t mv = DREG(rm);
  const int64_t b = esize == 16 ? (int16_t)(mv >> (16 * idx)) : (int32_t)(mv >> (32 * idx));
  uint64_t out[2];
  for (int r = 0; r <= quad; r++) {
    const uint64_t nv = DREG(rn + r);
    uint64_t o = 0;
    for (int l = 0; l < lanes; l++) {
      const int64_t a = esize == 16 ? (int16_t)(nv >> (16 * l)) : (int32_t)(nv >> (32 * l));
      int64_t v = 2 * a * b + (round ? (int64_t)1 << (esize - 1) : 0);
      v = sat_s(v >> esize, esize);
      o |= ((uint64_t)v & (esize == 16 ? 0xffffu : 0xffffffffu)) << (esize * l);
    }
    out[r] = o;
  }
  for (int r = 0; r <= quad; r++)
    DREG(rd + r) = out[r];
#undef DREG
}

static uint32_t arm_b(uint32_t from, uint32_t to) { return 0xEA000000u | (((to - from - 8) >> 2) & 0xFFFFFFu); }

static int emu_qdmulh_scalar(so_module *m, uint32_t *pool, size_t words) {
  uint32_t tlo = 0, thi = 0;
  for (int i = 0; i < m->elf_hdr->e_shnum; i++)
    if (!strcmp(m->shstrtab + m->sec_hdr[i].sh_name, ".text")) {
      tlo = m->sec_hdr[i].sh_addr;
      thi = tlo + m->sec_hdr[i].sh_size;
    }
  size_t used = 0;
  int n = 0, skipped = 0;
  for (uint32_t off = (tlo + 3) & ~3u; off + 4 <= thi; off += 4) {
    uint32_t *site = (uint32_t *)((uint8_t *)m->load_base + off);
    const uint32_t w = *site, size = (w >> 20) & 3;
    if ((w & 0xFE800E50u) != 0xF2800C40u || size == 0 || size == 3)
      continue;
    if (used + 8 > words) {
      skipped++;
      continue;
    }
    uint32_t *s = pool + used;
    const uint32_t at = (uint32_t)(uintptr_t)s;
    s[0] = 0xE92D500Fu; /* push {r0-r3, r12, lr} */
    s[1] = 0xE59F000Cu; /* ldr r0, [pc, #12]  (s[6]) */
    s[2] = 0xE59FC00Cu; /* ldr r12, [pc, #12] (s[7]) */
    s[3] = 0xE12FFF3Cu; /* blx r12 */
    s[4] = 0xE8BD500Fu; /* pop {r0-r3, r12, lr} */
    s[5] = arm_b(at + 20, (uint32_t)(uintptr_t)(site + 1));
    s[6] = w;
    s[7] = (uint32_t)(uintptr_t)abse_emu_neon_call;
    *site = arm_b((uint32_t)(uintptr_t)site, at);
    used += 8;
    n++;
  }
  debugPrintf("[emu] %s: %d VQDMULH/VQRDMULH by scalar -> C (%d left: no room)\n", m->base_name, n, skipped);
  return n;
}

int abse_load_module(void) {
  char path[512];
  snprintf(path, sizeof path, "%s/%s", dcr_game_root(), ABSE_LIB_GAME);
  /* Under an emulator the image runs where it is staged: stage it with room
   * behind it for the instruction stubs (emu_fixups.c), within branch range,
   * seen through an alias below 0x80000000 (see the top). */
  void *base = NULL;
  if (dcr_is_emulator()) {
    void *heap = memalign(0x1000, PORT_SO_REGION_BYTES);
    base = heap;
    virtmemLock();
    void *alias = heap ? virtmemFindStack(PORT_SO_REGION_BYTES, 0x1000) : NULL;
    Result rc = alias ? svcMapMemory(alias, heap, PORT_SO_REGION_BYTES) : MAKERESULT(Module_Libnx, LibnxError_OutOfMemory);
    virtmemUnlock();
    if (R_SUCCEEDED(rc))
      base = alias;
    else
      debugPrintf("[emu] no alias below 0x80000000 for the library (0x%x): its Thumb CBZ may fail\n", rc);
  }
  int rc = so_load(&g_mod_game, path, base, base ? PORT_SO_REGION_BYTES - EMU_POOL_BYTES : PORT_SO_REGION_BYTES);
  if (rc < 0) {
    const char *why = rc == -1 ? "cannot open it, or it is not a 32-bit ARM ELF"
                    : rc == -2 ? "out of memory"
                    : rc == -3 ? "larger than PORT_SO_REGION_BYTES"
                    : rc == -4 ? "too many program headers" : "?";
    debugPrintf("[boot] so_load(%s) failed rc=%d: %s\n", path, rc, why);
    return -1;
  }
  so_relocate(&g_mod_game);
  int missing = so_resolve(&g_mod_game, dcr_imports, dcr_imports_count, 1);
  so_fix_kuser_helpers(&g_mod_game); /* code literals (none in 6.6.2) */
  fix_kuser_data(&g_mod_game);       /* protobuf's pointers */
  if (base) {
    uint32_t *pool = (uint32_t *)((uint8_t *)base + g_mod_game.load_size);
    memset(pool, 0, EMU_POOL_BYTES);
    /* the runtime's stubs in the first three quarters, the port's behind */
    dcr_emu_fix_module(&g_mod_game, pool, EMU_POOL_BYTES / 4 * 3 / 4);
    emu_qdmulh_scalar(&g_mod_game, pool + EMU_POOL_BYTES / 4 * 3 / 4, EMU_POOL_BYTES / 4 / 4);
    emu_thumb_exclusives(&g_mod_game);
  }
  debugPrintf("[boot] %s %u KB staged %p -> %p (%d unresolved imports)\n", g_mod_game.base_name,
              (unsigned)(g_mod_game.load_size >> 10), g_mod_game.load_base,
              g_mod_game.load_virtbase, missing);
  so_finalize(&g_mod_game);
  so_flush_caches(&g_mod_game);
  /* Data only (the RW segment): Lua's math library table, before any
   * lua_State registers it. */
  abse_lua_install();
  /* the guest player's name (abse_guest.c) */
  abse_guest_install();
  return 0;
}

/* System.loadLibrary runs the library's constructors. */
void abse_run_constructors(void) {
  extern int g_so_trace_ctors;
  g_so_trace_ctors = dcr_is_emulator();
  u64 t0 = armGetSystemTick();
  so_execute_init_array(&g_mod_game);
  debugPrintf("[boot] %s constructors done in %llu ms\n", g_mod_game.base_name,
              (unsigned long long)(armTicksToNs(armGetSystemTick() - t0) / 1000000ull));
}
