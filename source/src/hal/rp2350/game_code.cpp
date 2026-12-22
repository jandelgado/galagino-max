#ifdef HAL_RP2350
#include "game_code.h"
#include <string.h>
#include <hardware/sync.h>
#include "sys.h"

extern "C" uint32_t __ovl_start[];

namespace hal {

extern const GameCode GAME_CODE[];
extern const uint32_t GAME_CODE_COUNT;

void loadGameCode(uint8_t machineType) {
  for (uint32_t i = 0; i < GAME_CODE_COUNT; i++) {
    const GameCode &code = GAME_CODE[i];
    if (code.type == machineType) {
      memcpy(__ovl_start, code.start, (uintptr_t)code.stop - (uintptr_t)code.start);
      __dsb();
      __isb();
      crashNoteGame(machineType);
      return;
    }
  }
}

} // namespace hal
#endif // HAL_RP2350
