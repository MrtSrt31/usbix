// Usbix - ISO image analysis and extraction (libcdio: UDF + ISO9660/Joliet/Rock Ridge)
// Copyright (C) 2026 Usbix contributors. Derived from Rufus (C) Pete Batard. GPLv3.
#pragma once
#include <functional>
#include <set>
#include <string>

#include "util.h"

namespace usbix {

struct IsoReport {
  std::string path;
  std::string label;
  bool udf = false;
  uint64_t totalSize = 0;     // sum of file sizes
  uint64_t fileCount = 0;
  uint64_t largestSize = 0;
  std::string largestPath;
  bool isoHybrid = false;     // boots when written raw (DD)
  bool hasBootmgr = false;    // /bootmgr (Windows BIOS boot)
  bool hasEfi = false;        // /efi/boot/boot*.efi
  bool hasGrub2 = false;      // /boot/grub
  bool hasSyslinux = false;   // isolinux / syslinux config
  bool isWindows = false;     // sources/install.wim|esd or boot.wim
  std::string installImage;   // "/sources/install.wim" or ".esd"
  uint64_t installImageSize = 0;
  std::string efiArch;        // x64, ia32, aa64 ...

  bool needsFat32Split() const { return largestSize >= 0xFFFFFFFFull; }
};

IsoReport scanIso(const std::string& path, const Reporter& r);

// Extracts every file of the ISO to `dest`, except paths (lower-case, leading '/') in `skip`.
void extractIso(const std::string& path, const std::string& dest, const std::set<std::string>& skip,
                const Reporter& r);

}  // namespace usbix
