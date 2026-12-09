// Usbix - storage device helpers shared by all platforms
// Copyright (C) 2026 Usbix contributors. Derived from Rufus (C) Pete Batard. GPLv3.
#include "device.h"

#include <unistd.h>

namespace usbix {

std::string Device::displayName() const {
  std::string n = trim(vendor + " " + model);
  if (n.empty()) n = "Bilinmeyen sürücü";
  return n + " (" + id + ") " + humanSize(size);
}

static std::string stripDev(std::string s) {
  if (startsWith(s, "/dev/")) s = s.substr(5);
  if (startsWith(s, "rdisk")) s = s.substr(1);  // macOS raw alias
  return s;
}

Device findDevice(const std::string& pathOrId) {
  std::string want = stripDev(pathOrId);
  for (auto& d : listDevices(true))
    if (d.id == want) return d;
  throw Error("Sürücü bulunamadı: " + pathOrId + " (bir bölüm değil, tüm diski verin)");
}

void checkWritable(const Device& d, const WritePolicy& p) {
  if (d.system) throw Error(d.id + " işletim sisteminin bulunduğu disk; yazılamaz.");
  if (d.size == 0) throw Error(d.id + " içinde ortam yok (boyut 0).");
  if (d.virt) {
    if (!p.allowVirtual) throw Error(d.id + " sanal bir disk (imaj/loop). Yazmak için --allow-virtual gerekli.");
    return;
  }
  if (d.internal && !d.usb && !d.removable && !p.allowInternal)
    throw Error(d.id + " dahili bir disk. Yazmak için --allow-internal gerekli.");
}

bool isRoot() { return geteuid() == 0; }

}  // namespace usbix
