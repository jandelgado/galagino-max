/* Added to the pico-sdk linker script (CMakeLists.txt), which keeps all of
   libgcc in RAM. To flash: the exception unwinder (linked, never runs) and
   the float to double conversion (filter setup). */
SECTIONS {
  .libgcc_flash : {
    *libgcc.a:unwind-arm.o(.text .text.*)
    *libgcc.a:pr-support.o(.text .text.*)
    *libgcc.a:libunwind.o(.text .text.*)
    *libgcc.a:_arm_addsubdf3.o(.text .text.*)
  } > FLASH
} INSERT AFTER .text;
