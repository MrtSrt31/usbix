// Usbix - raw ("DD") image writing with on-the-fly decompression
// Copyright (C) 2026 Usbix contributors. Derived from Rufus (C) Pete Batard. GPLv3.
#pragma once
#include <string>

#include "device.h"

namespace usbix {

struct ImageInfo {
  std::string path;
  uint64_t fileSize = 0;
  uint64_t dataSize = 0;     // uncompressed size, 0 if unknown until written
  std::string compression;   // "none", "gzip", "xz", "bzip2", "zstd", "lz4", "zip" ...
  bool isoHybrid = false;    // has an MBR/GPT so it boots when written raw
  bool isIso9660 = false;
};

ImageInfo inspectImage(const std::string& path);

struct WriteOptions {
  bool verify = true;
  WritePolicy policy;
};

// Writes the (possibly compressed) image to the whole device. Returns the SHA-256 of
// the written data.
std::string writeImage(const std::string& image, const Device& dev, const WriteOptions& o, const Reporter& r);

// Zeroes the first and last MiB (partition tables, backup GPT) - used before partitioning.
void wipeTables(int fd, const Device& dev);

}  // namespace usbix
