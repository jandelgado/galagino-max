#ifndef DEBUG_LINK_H
#define DEBUG_LINK_H

#include <stdint.h>

#include "../emulation/frame_stats.h"
#include "pc_profile.h"

// Debug link: line commands over the console, in every build. A host tool
// (source/tools/fps_gate.py) drives the device with it.
//
//   host                         device (video core, once per frame)
//   "@perf\n"  ----------------> poll() -> Command{PERF}
//              <---------------- "@perf video frames=.. max=.. hist=.."
//
// Commands, one per line, replies start with '@' too:
//   @info       games, running game
//   @perf       frame time histograms of both cores, then restarts them
//   @game N     start game N (index of the menu), "@game menu": the menu
//   @sound 0|1  demo sounds of the attract mode
//   @prof 1|0   DEBUG_PROFILE builds: start PC sampling / stop and print it
// Lines that do not start with '@' are ignored.
class DebugLink {
public:
  enum Kind : uint8_t { NONE, INFO, PERF, GAME, SOUND, PROF };
  static const int16_t MENU = -1; // GAME argument

  struct Command {
    Kind kind;
    int16_t arg;
  };

  // Reads what the console has; a complete line gives its command. Never
  // blocks. An unknown or malformed line is answered here and gives NONE.
  Command poll();

  // "@perf <name> frames=N max=US hist=BUCKET:FRAMES,..." (buckets of
  // FrameStats::BUCKET_US, empty ones left out)
  static void printStats(const char *name, const FrameStats &stats);

  // "@prof <name> samples=N idle=N outside=N dropped=N", then lines of
  // "@prof <name> ADDRESS:HITS ..." (hex address of a 64 byte code bucket)
  static void printProfile(const char *name, const PcProfile &profile);

private:
  static const uint8_t LINE_SIZE = 24;

  char line[LINE_SIZE];
  uint8_t len = 0;
  bool overflow = false;

  Command parse();
};

#endif // DEBUG_LINK_H
