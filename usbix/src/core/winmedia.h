// Usbix - Windows installation media helpers (WIM split, unattend.xml)
// Copyright (C) 2026 Usbix contributors. Derived from Rufus (C) Pete Batard. GPLv3.
#pragma once
#include <string>

#include "util.h"

namespace usbix {

struct WinOptions {
  bool bypassHardware = false;    // TPM 2.0 / Secure Boot / 4 GB RAM checks
  bool bypassOnlineAccount = false;
  std::string localAccount;       // create this local admin (blank password, change at first logon)
  bool noDataCollection = false;  // privacy questions answered "no"
  bool noBitlocker = false;       // disable automatic device encryption
  std::string arch = "amd64";     // amd64, arm64, x86

  bool any() const {
    return bypassHardware || bypassOnlineAccount || !localAccount.empty() || noDataCollection || noBitlocker;
  }
};

std::string unattendXml(const WinOptions& o);

// Splits a WIM into install.swm, install2.swm, ... (each < 4 GB) in `destDir`.
void splitWim(const std::string& wimPath, const std::string& destDir, const Reporter& r);

// "x64" (EFI boot file suffix) -> "amd64" (unattend processorArchitecture)
std::string efiArchToWin(const std::string& efiArch);

}  // namespace usbix
