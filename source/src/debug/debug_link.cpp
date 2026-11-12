#include "debug_link.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../hal/hal.h"

static const char PREFIX = '@';
static const uint8_t READ_CHUNK = 16;

DebugLink::Command DebugLink::poll() {
  char chunk[READ_CHUNK];
  const int n = hal::consoleRead(chunk, sizeof(chunk));

  for (int i = 0; i < n; i++) {
    const char c = chunk[i];
    if (c != '\n' && c != '\r') {
      if (len < LINE_SIZE - 1) {
        line[len++] = c;
      } else {
        overflow = true;
      }
      continue;
    }

    // end of line: the rest of the chunk waits in no buffer, a host sends
    // one command and reads its reply
    line[len] = 0;
    const bool usable = len > 0 && !overflow && line[0] == PREFIX;
    const Command cmd = usable ? parse() : Command{NONE, 0};
    len = 0;
    overflow = false;
    if (cmd.kind != NONE) {
      return cmd;
    }
  }
  return Command{NONE, 0};
}

// line: "@name" or "@name arg"
DebugLink::Command DebugLink::parse() {
  char *arg = strchr(line, ' ');
  if (arg) {
    *arg++ = 0;
  }
  const char *name = line + 1;

  if (!strcmp(name, "info") && !arg) {
    return Command{INFO, 0};
  }
  if (!strcmp(name, "perf") && !arg) {
    return Command{PERF, 0};
  }
  if (!strcmp(name, "game") && arg) {
    if (!strcmp(arg, "menu")) {
      return Command{GAME, MENU};
    }
    char *end;
    const long index = strtol(arg, &end, 10);
    if (end != arg && !*end && index >= 0 && index <= INT16_MAX) {
      return Command{GAME, (int16_t)index};
    }
  }
  const bool flag = arg && (arg[0] == '0' || arg[0] == '1') && !arg[1];
  if (!strcmp(name, "sound") && flag) {
    return Command{SOUND, (int16_t)(arg[0] - '0')};
  }
  if (!strcmp(name, "prof") && flag) {
    return Command{PROF, (int16_t)(arg[0] - '0')};
  }

  printf("@error %s\n", name);
  return Command{NONE, 0};
}

void DebugLink::printStats(const char *name, const FrameStats &stats) {
  printf("@perf %s frames=%u max=%u hist=", name, (unsigned)stats.frames(), (unsigned)stats.maxUs());
  const char *sep = "";
  for (uint8_t b = 0; b < FrameStats::BUCKETS; b++) {
    const uint16_t frames = stats.frames(b);
    if (frames) {
      printf("%s%u:%u", sep, b, frames);
      sep = ",";
    }
  }
  printf("\n");
}

void DebugLink::printProfile(const char *name, const PcProfile &profile) {
  static const uint8_t PER_LINE = 8;
  printf("@prof %s samples=%u idle=%u outside=%u dropped=%u", name, (unsigned)profile.samples(),
         (unsigned)profile.idle(), (unsigned)profile.outside(), (unsigned)profile.dropped());

  uint32_t n = 0;
  profile.each([&](uint32_t address, uint16_t hits) {
    if (n++ % PER_LINE == 0) {
      printf("\n@prof %s", name);
    }
    printf(" %x:%u", (unsigned)address, hits);
  });
  printf("\n");
}
