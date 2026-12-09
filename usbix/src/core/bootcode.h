// Usbix - BIOS boot records (MBR / partition boot records) from ms-sys and Rufus
// Copyright (C) 2026 Usbix contributors. Derived from Rufus (C) Pete Batard. GPLv3.
#pragma once
#include <string>

#include "device.h"

namespace usbix {

enum class MbrCode {
  Rufus,    // boots the active partition; asks for a key if another disk is bootable
  Windows7, // stock Windows 7 MBR
  Syslinux, // syslinux MBR
};

// Writes the first 440 bytes (boot code) of the MBR; keeps signature + partition table.
void writeMbrBootcode(int fd, const Device& d, MbrCode code);

// GRUB2 boot.img into the MBR and core.img right after it (before the first partition).
// `resDir` points at Rufus' res/ folder (or wherever grub2/core.img lives).
void installGrub2(int fd, const Device& d, uint64_t firstPartOffset, const std::string& coreImgPath);

// Partition boot record that loads BOOTMGR (Windows Vista+) on FAT32. Also fixes the
// BPB hidden-sectors field and BIOS drive number, primary + backup boot sector.
void writeFat32BootmgrPbr(int fd, const Device& d, uint64_t partOffset);
// Generic FAT32 PBR (loads NTLDR / chainloads) - used for non-Windows images.
void writeFat32GenericPbr(int fd, const Device& d, uint64_t partOffset);
// NTFS PBR that loads BOOTMGR.
void writeNtfsPbr(int fd, const Device& d, uint64_t partOffset);

}  // namespace usbix
