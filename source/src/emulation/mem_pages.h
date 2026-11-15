#ifndef MEM_PAGES_H
#define MEM_PAGES_H

#include <stdint.h>

// Page tables of a MemMap (mem_map.h) in C, for the CPU cores written in C.
// Null entry: the machine's handler serves the page.
#define MEM_PAGE_SHIFT 10
#define MEM_PAGE_MASK ((1u << MEM_PAGE_SHIFT) - 1)
#define MEM_PAGES (0x10000 >> MEM_PAGE_SHIFT)

typedef struct MemPages {
  const uint8_t *read[MEM_PAGES];
  const uint8_t *fetch[MEM_PAGES];  // opcodes, equal to read unless set apart
  uint8_t *write[MEM_PAGES];
} MemPages;

#endif // MEM_PAGES_H
