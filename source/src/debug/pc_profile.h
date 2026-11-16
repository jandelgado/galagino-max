#ifndef PC_PROFILE_H
#define PC_PROFILE_H

#include <stdint.h>
#include <string.h>

// Where one core spends its time: program counter samples of a timer
// interrupt (hal::profileInit), counted per 64 byte bucket of code.
// DEBUG_PROFILE builds only; read with the debug link ("@prof").
//
//   timer IRQ, per core:  add(pc) / addIdle()
//   video core:           each() after hal::profileRun(false), clear()
//
// Why buckets and not functions: the question is how many bytes of flash
// code are hot (they compete for the flash cache), the host tool maps the
// buckets to symbols. A hash table of SLOTS buckets keeps the RAM at 2 KB
// per core; samples that find it full are counted in dropped().
class PcProfile {
public:
  static const uint16_t SLOTS = 512;  // 32 KB of sampled code in 64 B buckets
  static const uint8_t BUCKET_SHIFT = 6;
  static const uint32_t BUCKET_BYTES = 1u << BUCKET_SHIFT;
  static const uint32_t RANGE = 65536u << BUCKET_SHIFT;  // 4 MB of code from base

  explicit PcProfile(uint32_t codeBase) : base(codeBase) { clear(); }

  // not while samples arrive
  void clear() {
    memset(key, 0, sizeof(key));
    memset(count, 0, sizeof(count));
    total = idleCount = outsideCount = droppedCount = 0;
  }

  void addIdle() {
    total++;
    idleCount++;
  }

  void add(uint32_t pc) {
    total++;
    const uint32_t offset = pc - base;
    if (offset >= RANGE) {
      outsideCount++;
      return;
    }

    // linear probing; a slot is free while its count is 0
    const uint16_t k = (uint16_t)(offset >> BUCKET_SHIFT);
    uint16_t slot = (uint16_t)(k * HASH_MUL) >> (16 - SLOT_BITS);
    for (uint16_t probes = 0; probes < SLOTS; probes++, slot = (slot + 1) & (SLOTS - 1)) {
      if (count[slot] == 0) {
        key[slot] = k;
        count[slot] = 1;
        return;
      }
      if (key[slot] == k) {
        count[slot] += count[slot] != UINT16_MAX;
        return;
      }
    }
    droppedCount++;
  }

  // f(first address of the bucket, hits) for every bucket hit
  template <class F> void each(F f) const {
    for (uint16_t slot = 0; slot < SLOTS; slot++) {
      if (count[slot]) {
        f(base + ((uint32_t)key[slot] << BUCKET_SHIFT), count[slot]);
      }
    }
  }

  uint32_t samples() const { return total; }
  uint32_t idle() const { return idleCount; }
  uint32_t outside() const { return outsideCount; }  // PC not in the code range
  uint32_t dropped() const { return droppedCount; }  // table full

private:
  static const uint8_t SLOT_BITS = 9;
  static const uint16_t HASH_MUL = 40503;  // 2^16 / golden ratio
  static_assert(SLOTS == 1u << SLOT_BITS, "SLOTS must match SLOT_BITS");

  uint32_t base;
  uint16_t key[SLOTS];
  uint16_t count[SLOTS];
  uint32_t total, idleCount, outsideCount, droppedCount;
};

#endif // PC_PROFILE_H
