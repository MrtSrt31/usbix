// Usbix - destructive bad block / fake capacity test
// Copyright (C) 2026 Usbix contributors. Derived from Rufus (C) Pete Batard. GPLv3.
#pragma once
#include <vector>

#include "device.h"

namespace usbix {

struct BadBlocksResult {
  uint64_t badBlocks = 0;          // in device blocks
  std::vector<uint64_t> firstBad;  // byte offsets of the first bad blocks (max 64)
  bool fakeCapacity = false;       // data wrapped around: drive is smaller than it claims
};

// passes: 1-4 (patterns 0xAA, 0x55, 0xFF, 0x00). Each block is also stamped with its own
// offset so that address-wrapping fake drives are detected. DESTROYS all data.
BadBlocksResult checkBadBlocks(const Device& d, int passes, const WritePolicy& p, const Reporter& r);

}  // namespace usbix
