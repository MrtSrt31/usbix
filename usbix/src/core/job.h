// Usbix - high level operations (what the CLI and the GUI run)
// Copyright (C) 2026 Usbix contributors. Derived from Rufus (C) Pete Batard. GPLv3.
#pragma once
#include <string>

#include "device.h"
#include "format.h"
#include "iso.h"
#include "partition.h"
#include "winmedia.h"

namespace usbix {

// Where Usbix finds Rufus' binary resources (grub2/core.img, uefi/uefi-ntfs.img).
std::string resourceDir();

struct FormatJob {
  Scheme scheme = Scheme::MBR;
  FormatOptions fs;
  int badBlockPasses = 0;  // 0 = skip
  WritePolicy policy;
};
void runFormat(const Device& d, const FormatJob& j, const Reporter& r);

enum class IsoMode { Auto, Extract, DD };
enum class Target { Auto, UEFI, BIOSUEFI };

struct IsoJob {
  std::string image;
  IsoMode mode = IsoMode::Auto;
  Scheme scheme = Scheme::GPT;
  bool schemeSet = false;       // user chose; otherwise derived from target
  Target target = Target::Auto;
  std::string fs;               // empty = auto (fat32, NTFS only on request)
  std::string label;            // empty = ISO label
  WinOptions win;
  WritePolicy policy;
  bool verify = true;           // DD mode
  bool eject = true;
};

// Decides what an IsoJob will actually do, for display before running.
struct IsoPlan {
  IsoReport report;
  bool dd = false;
  Scheme scheme = Scheme::GPT;
  bool bios = false;            // BIOS boot code is installed
  std::string fs;
  bool splitWim = false;
  bool uefiNtfs = false;        // extra UEFI:NTFS partition
  std::string bootloader;       // "bootmgr", "grub2", "efi-only", "dd"
  std::vector<std::string> notes;
};
IsoPlan planIso(const IsoJob& j, const Reporter& r);
void runIso(const Device& d, const IsoJob& j, const Reporter& r);

}  // namespace usbix
