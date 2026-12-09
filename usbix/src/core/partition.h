// Usbix - MBR / GPT partition table creation
// Copyright (C) 2026 Usbix contributors. Derived from Rufus (C) Pete Batard. GPLv3.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "device.h"

namespace usbix {

enum class Scheme { MBR, GPT };
enum class PartKind { Data, ESP, Linux };

Scheme parseScheme(const std::string& s);
const char* schemeName(Scheme s);

struct PartSpec {
  PartKind kind = PartKind::Data;
  std::string fs;          // fat32, exfat, ntfs, ext4 - selects the MBR type byte
  std::string name;        // GPT partition name
  uint64_t startLba = 0;   // in device logical blocks
  uint64_t sectors = 0;
  bool active = false;     // MBR boot flag
};

struct Layout {
  Scheme scheme = Scheme::MBR;
  std::vector<PartSpec> parts;
};

// One main partition filling the disk (minus optional trailing partitions of `tailSizes` bytes).
// Partitions start 1 MiB aligned.
Layout planLayout(const Device& d, Scheme s, const std::string& fs,
                  const std::vector<std::pair<PartKind, uint64_t>>& tail = {});

// Writes the partition table (and protective MBR / backup GPT) to an open device.
// Wipes old tables first. Keeps the first 440 bytes (boot code) zeroed.
void writeLayout(int fd, const Device& d, const Layout& l, const Reporter& r);

uint32_t crc32(const void* data, size_t len, uint32_t crc = 0);

}  // namespace usbix
