// Usbix - file system creation (wraps the OS' mkfs tools)
// Copyright (C) 2026 Usbix contributors. Derived from Rufus (C) Pete Batard. GPLv3.
#pragma once
#include <string>
#include <vector>

#include "device.h"

namespace usbix {

struct FormatOptions {
  std::string fs = "fat32";   // fat32, exfat, ntfs, ext2, ext3, ext4
  std::string label = "USBIX";
  uint32_t clusterSize = 0;   // bytes, 0 = tool default
};

struct FsSupport {
  std::string fs;
  std::string tool;   // full path, empty if missing
  std::string hint;   // how to install when missing
};

std::vector<FsSupport> filesystemSupport();
bool fsAvailable(const std::string& fs);
std::string normalizeFs(const std::string& fs);  // "FAT32" -> "fat32", validates
std::string sanitizeLabel(const std::string& fs, const std::string& label);

// Creates a file system on partition `partNo` (1-based) that starts at byte `partOffset`.
void formatPartition(const Device& d, int partNo, uint64_t partOffset, const FormatOptions& o, const Reporter& r);

}  // namespace usbix
