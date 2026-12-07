/* abse_stdio.c -- fopen for the engine's C++ file streams.
 *
 * Seasons' engine measures the device at start (gamelogic.lua's first lines
 * call NativePlatformScore.getPerformanceScore / getMemoryScore): it reads
 * /proc/meminfo and /proc/cpuinfo with std::ifstream. The C++ library linked
 * into the game (gnustl) opens a file with fopen() and then reads it with
 * read() on the FILE's descriptor -- bionic's fileno, inlined: the short at
 * offset 14 of the FILE, which newlib's FILE has at the same place.
 *
 * The runtime answers /proc/ files with a FILE of its own (funopen over one of
 * its in-memory descriptors), whose _file is -1: the stream's first read()
 * failed, gnustl threw ios_base::failure ("basic_filebuf::underflow error
 * reading the file") and nothing caught it -- abort() at nativeInit. (Angry
 * Birds Classic reads the same files only later, through stdio.)
 *
 * Here the game's fopen is the runtime's, and such a FILE is given its
 * descriptor (the cookie funopen was handed, first in newlib's own record) as
 * _file, so read() through fileno reaches the same in-memory
 * file (bionic_io.c serves read, lseek and close on it). Nothing else changes:
 * the FILE still reads through its own functions. A port-side overlay of the
 * import (port_imports, imports.h); the runtime itself is untouched. MIT.
 */
#include <stdint.h>
#include <stdio.h>

#include <string.h>

#include "dcr_path.h"
#include "imports.h"
#include "util.h"

void *b_fopen(const char *path, const char *mode); /* bionic_stdio.c */
int b_is_fake_fd(int fd);                          /* bionic_io.c */

/* The engine also scores the device (NativePlatformScore: effects such as
 * particles are left out on a low score) from the CPU's top clock,
 * /sys/devices/system/cpu/cpuN/cpufreq/cpuinfo_max_freq, which Horizon does
 * not have: it reads the Switch's top clock (1785 MHz, the A57's boost) from
 * a file of the port's next to the saves, made on first use (a real file: a
 * stream reads it through its descriptor). */
static const char *cpu_freq_file(const char *path, char *buf, size_t cap) {
  int cpu = -1;
  char tail[40];
  if (!path || sscanf(path, "/sys/devices/system/cpu/cpu%d/cpufreq/%39s", &cpu, tail) != 2 || cpu < 0 || cpu > 3)
    return NULL;
  if (strcmp(tail, "cpuinfo_max_freq") && strcmp(tail, "scaling_max_freq") && strcmp(tail, "scaling_cur_freq"))
    return NULL;
  snprintf(buf, cap, "%s/data/cpu_max_freq", dcr_game_root());
  FILE *t = fopen(buf, "r");
  if (t) {
    fclose(t);
    return buf;
  }
  if ((t = fopen(buf, "w"))) {
    fputs("1785000\n", t);
    fclose(t);
    return buf;
  }
  return NULL;
}

static void *abse_fopen(const char *path, const char *mode) {
  char real[300];
  const char *freq = mode && mode[0] == 'r' ? cpu_freq_file(path, real, sizeof real) : NULL;
  if (freq) {
    FILE *ff = fopen(freq, "r");
    static int said;
    if (ff && !said++)
      debugPrintf("[io] %s: the Switch's top CPU clock, 1785 MHz\n", path);
    if (ff)
      return ff;
  }
  FILE *f = b_fopen(path, mode);
  if (f && f->_file < 0 && f->_cookie) {
    /* newlib's funopen keeps its own record as the cookie, the one it was
     * given (the runtime's descriptor) first in it */
    const int fd = (int)*(intptr_t *)f->_cookie;
    if (fd > 0 && fd <= 0x7fff && b_is_fake_fd(fd)) {
      f->_file = (short)fd;
      static int said;
      if (!said++)
        debugPrintf("[io] %s: the stream reads its in-memory file through fd %d\n", path, fd);
    }
  }
  return f;
}

const DynLibFunction port_imports[] = {
    {"fopen", (uintptr_t)abse_fopen},
};
const int port_imports_count = sizeof port_imports / sizeof port_imports[0];
