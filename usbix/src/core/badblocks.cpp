// Usbix - destructive bad block / fake capacity test
// Copyright (C) 2026 Usbix contributors. Derived from Rufus (C) Pete Batard. GPLv3.
#include "badblocks.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>

namespace usbix {

static const uint8_t kPatterns[4] = {0xAA, 0x55, 0xFF, 0x00};
static const size_t kChunk = 4u << 20;

static void fill(uint8_t* buf, size_t len, uint64_t off, uint8_t pat, uint32_t bs) {
  memset(buf, pat, len);
  for (size_t b = 0; b + bs <= len; b += bs) {
    uint64_t stamp = (off + b) ^ (0x0101010101010101ULL * pat);
    memcpy(buf + b, &stamp, sizeof stamp);
  }
}

BadBlocksResult checkBadBlocks(const Device& d, int passes, const WritePolicy& p, const Reporter& r) {
  checkWritable(d, p);
  passes = std::max(1, std::min(4, passes));
  unmountDevice(d, r);
  BadBlocksResult res;
  const uint64_t size = d.size / d.blockSize * d.blockSize;
  const uint32_t bs = d.blockSize;
  AlignedBuffer wbuf(kChunk), rbuf(kChunk);

  for (int pass = 0; pass < passes; pass++) {
    uint8_t pat = kPatterns[pass];
    char stage[64];
    snprintf(stage, sizeof stage, "Geçiş %d/%d: 0x%02X yazılıyor", pass + 1, passes, pat);
    int fd = openDevice(d, true);
    try {
      for (uint64_t off = 0; off < size; off += kChunk) {
        r.checkCancel();
        size_t n = (size_t)std::min<uint64_t>(kChunk, size - off);
        fill(wbuf.data(), n, off, pat, bs);
        try {
          writeAll(fd, wbuf.data(), n, off);
        } catch (const Error&) {
          // Retry block by block to pinpoint the failure
          for (size_t b = 0; b < n; b += bs) {
            if (pwrite(fd, wbuf.data() + b, bs, (off_t)(off + b)) != (ssize_t)bs) {
              res.badBlocks++;
              if (res.firstBad.size() < 64) res.firstBad.push_back(off + b);
            }
          }
        }
        r.stage(stage, off + n, size);
      }
    } catch (...) { closeDevice(fd); throw; }
    closeDevice(fd);

    snprintf(stage, sizeof stage, "Geçiş %d/%d: 0x%02X doğrulanıyor", pass + 1, passes, pat);
    fd = openDevice(d, false);
#ifdef __linux__
    posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED);
#endif
    try {
      for (uint64_t off = 0; off < size; off += kChunk) {
        r.checkCancel();
        size_t n = (size_t)std::min<uint64_t>(kChunk, size - off);
        fill(wbuf.data(), n, off, pat, bs);
        ssize_t got = pread(fd, rbuf.data(), n, (off_t)off);
        for (size_t b = 0; b < n; b += bs) {
          bool ok = got >= (ssize_t)(b + bs) && memcmp(wbuf.data() + b, rbuf.data() + b, bs) == 0;
          if (!ok) {
            res.badBlocks++;
            if (res.firstBad.size() < 64) res.firstBad.push_back(off + b);
            // Another block's stamp here means the drive wraps addresses (fake capacity)
            uint64_t stamp;
            memcpy(&stamp, rbuf.data() + b, sizeof stamp);
            stamp ^= 0x0101010101010101ULL * pat;
            if (got >= (ssize_t)(b + bs) && stamp != off + b && stamp < size && stamp % bs == 0)
              res.fakeCapacity = true;
          }
        }
        r.stage(stage, off + n, size);
      }
    } catch (...) { close(fd); throw; }
    close(fd);
    r.info(std::string(stage) + ": " + std::to_string(res.badBlocks) + " hatalı blok");
  }
  std::sort(res.firstBad.begin(), res.firstBad.end());
  res.firstBad.erase(std::unique(res.firstBad.begin(), res.firstBad.end()), res.firstBad.end());
  return res;
}

}  // namespace usbix
