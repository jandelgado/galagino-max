// separate translation unit: burgertime.cpp and bnj.cpp both define
// xy_swap; same access as the test, so both see one class layout
#if __has_include("../../src/machines/burgertime/burgertime_rom_main.h") && \
    __has_include("../../src/machines/bnj/bnj_rom_main.h")
#define ENABLE_BURGERTIME
#define ENABLE_BNJ
#include "../../src/emulation/ay8910.cpp"
#define private public
#define protected public
#include "../../src/machines/burgertime/burgertime.cpp"
#undef private
#undef protected
#endif
