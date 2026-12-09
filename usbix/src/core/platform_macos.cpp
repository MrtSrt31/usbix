// Usbix - macOS disk enumeration and operations (DiskArbitration / IOKit / diskutil)
// Copyright (C) 2026 Usbix contributors. Derived from Rufus (C) Pete Batard. GPLv3.
#include <CoreFoundation/CoreFoundation.h>
#include <DiskArbitration/DiskArbitration.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/storage/IOMedia.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <fcntl.h>
#include <set>
#include <sys/disk.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/param.h>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>

#include "device.h"

namespace usbix {

static std::string cfStr(CFTypeRef v) {
  if (!v || CFGetTypeID(v) != CFStringGetTypeID()) return "";
  char buf[512];
  if (CFStringGetCString((CFStringRef)v, buf, sizeof buf, kCFStringEncodingUTF8)) return trim(buf);
  return "";
}
static uint64_t cfU64(CFTypeRef v) {
  if (!v || CFGetTypeID(v) != CFNumberGetTypeID()) return 0;
  long long x = 0;
  CFNumberGetValue((CFNumberRef)v, kCFNumberLongLongType, &x);
  return (uint64_t)x;
}
static bool cfBool(CFTypeRef v) {
  return v && CFGetTypeID(v) == CFBooleanGetTypeID() && CFBooleanGetValue((CFBooleanRef)v);
}

// Parses `diskutil info -plist <target>` output into a dictionary (caller releases).
static CFDictionaryRef diskutilInfo(const std::string& target) {
  std::string out;
  if (runCommand({"/usr/sbin/diskutil", "info", "-plist", target}, &out) != 0) return nullptr;
  CFDataRef data = CFDataCreate(nullptr, (const UInt8*)out.data(), (CFIndex)out.size());
  CFPropertyListRef pl = CFPropertyListCreateWithData(nullptr, data, kCFPropertyListImmutable, nullptr, nullptr);
  CFRelease(data);
  if (pl && CFGetTypeID(pl) != CFDictionaryGetTypeID()) { CFRelease(pl); return nullptr; }
  return (CFDictionaryRef)pl;
}

static std::string wholeDiskOf(const std::string& bsd) {  // disk0s2 -> disk0
  size_t s = bsd.find('s', 4);
  return s == std::string::npos ? bsd : bsd.substr(0, s);
}

// Whole disks that back "/" (APFS physical stores of the boot container).
static std::set<std::string> systemDisks() {
  std::set<std::string> res;
  for (const char* mp : {"/", "/System/Volumes/Data"}) {
    CFDictionaryRef info = diskutilInfo(mp);
    if (!info) continue;
    res.insert(wholeDiskOf(cfStr(CFDictionaryGetValue(info, CFSTR("DeviceIdentifier")))));
    CFTypeRef stores = CFDictionaryGetValue(info, CFSTR("APFSPhysicalStores"));
    if (stores && CFGetTypeID(stores) == CFArrayGetTypeID()) {
      for (CFIndex i = 0; i < CFArrayGetCount((CFArrayRef)stores); i++) {
        CFTypeRef e = CFArrayGetValueAtIndex((CFArrayRef)stores, i);
        if (CFGetTypeID(e) == CFDictionaryGetTypeID())
          res.insert(wholeDiskOf(cfStr(CFDictionaryGetValue((CFDictionaryRef)e, CFSTR("APFSPhysicalStore")))));
      }
    }
    CFRelease(info);
  }
  res.erase("");
  return res;
}

// APFS containers (synthesized disks) are IOMedia subclasses sitting on a physical store.
static bool parentIsApfsContainer(io_service_t media) {
  if (IOObjectConformsTo(media, "AppleAPFSMedia") || IOObjectConformsTo(media, "AppleAPFSContainer")) return true;
  io_registry_entry_t parent = 0;
  if (IORegistryEntryGetParentEntry(media, kIOServicePlane, &parent) != KERN_SUCCESS) return false;
  bool r = IOObjectConformsTo(parent, "AppleAPFSContainer");
  IOObjectRelease(parent);
  return r;
}

std::vector<Device> listDevices(bool all) {
  std::vector<Device> out;
  std::set<std::string> sys = systemDisks();

  // Mount points per whole disk
  std::vector<std::pair<std::string, std::string>> mounts;
  struct statfs* mnt = nullptr;
  int n = getmntinfo(&mnt, MNT_NOWAIT);
  for (int i = 0; i < n; i++) {
    std::string from = mnt[i].f_mntfromname;
    if (startsWith(from, "/dev/disk")) mounts.emplace_back(wholeDiskOf(from.substr(5)), mnt[i].f_mntonname);
  }

  DASessionRef session = DASessionCreate(kCFAllocatorDefault);
  CFMutableDictionaryRef match = IOServiceMatching(kIOMediaClass);
  CFDictionarySetValue(match, CFSTR(kIOMediaWholeKey), kCFBooleanTrue);
  io_iterator_t it = 0;
  if (IOServiceGetMatchingServices(kIOMainPortDefault, match, &it) != KERN_SUCCESS) {
    CFRelease(session);
    return out;
  }
  io_service_t media;
  while ((media = IOIteratorNext(it))) {
    bool synthesized = parentIsApfsContainer(media);
    DADiskRef disk = DADiskCreateFromIOMedia(kCFAllocatorDefault, session, media);
    IOObjectRelease(media);
    if (!disk) continue;
    CFDictionaryRef desc = DADiskCopyDescription(disk);
    CFRelease(disk);
    if (!desc) continue;

    Device d;
    d.id = cfStr(CFDictionaryGetValue(desc, kDADiskDescriptionMediaBSDNameKey));
    d.path = "/dev/" + d.id;
    d.rawPath = "/dev/r" + d.id;
    d.vendor = cfStr(CFDictionaryGetValue(desc, kDADiskDescriptionDeviceVendorKey));
    d.model = cfStr(CFDictionaryGetValue(desc, kDADiskDescriptionDeviceModelKey));
    if (d.model.empty()) d.model = cfStr(CFDictionaryGetValue(desc, kDADiskDescriptionMediaNameKey));
    d.bus = cfStr(CFDictionaryGetValue(desc, kDADiskDescriptionDeviceProtocolKey));
    d.size = cfU64(CFDictionaryGetValue(desc, kDADiskDescriptionMediaSizeKey));
    d.blockSize = (uint32_t)cfU64(CFDictionaryGetValue(desc, kDADiskDescriptionMediaBlockSizeKey));
    if (!d.blockSize) d.blockSize = 512;
    d.internal = cfBool(CFDictionaryGetValue(desc, kDADiskDescriptionDeviceInternalKey));
    d.removable = cfBool(CFDictionaryGetValue(desc, kDADiskDescriptionMediaRemovableKey)) ||
                  cfBool(CFDictionaryGetValue(desc, kDADiskDescriptionMediaEjectableKey));
    d.usb = d.bus == "USB";
    d.virt = d.bus == "Disk Image" || d.bus == "Virtual Interface" || d.model == "Disk Image";
    if (d.virt) d.internal = false;
    CFRelease(desc);

    if (d.id.empty() || synthesized) continue;  // APFS synthesized containers are views, not hardware
    d.system = sys.count(d.id) > 0;
    for (auto& m : mounts) if (m.first == d.id) d.mountpoints.push_back(m.second);

    bool candidate = !d.system && !d.internal && !d.virt && d.size > 0;
    if (all || candidate) out.push_back(d);
  }
  IOObjectRelease(it);
  CFRelease(session);
  std::sort(out.begin(), out.end(), [](const Device& a, const Device& b) {
    return a.id.size() != b.id.size() ? a.id.size() < b.id.size() : a.id < b.id;
  });
  return out;
}

void unmountDevice(const Device& d, const Reporter& r) {
  r.info("Bağlı birimler ayrılıyor: " + d.path);
  std::string out;
  int rc = runCommand({"/usr/sbin/diskutil", "unmountDisk", "force", d.path}, &out);
  if (rc != 0) throw Error("Disk ayrılamadı: " + trim(out));
}

int openDevice(const Device& d, bool write) {
  int fd = open(d.rawPath.c_str(), (write ? O_RDWR : O_RDONLY) | O_CLOEXEC);
  if (fd < 0) {
    int e = errno;
    std::string msg = "Aygıt açılamadı: " + d.rawPath + ": " + strerror(e);
    if (e == EACCES || e == EPERM) msg += " (yönetici yetkisi gerekli: sudo)";
    throw Error(msg);
  }
  return fd;
}

void closeDevice(int fd) {
  if (fd < 0) return;
  ioctl(fd, DKIOCSYNCHRONIZE);
  fsync(fd);
  close(fd);
}

std::string partitionPath(const Device& d, int n) { return d.path + "s" + std::to_string(n); }
std::string rawPartitionPath(const Device& d, int n) { return d.rawPath + "s" + std::to_string(n); }

void rereadPartitions(const Device& d, int count, const Reporter& r) {
  r.info("Bölüm tablosu yeniden okunuyor");
  // Closing a written raw device makes IOKit re-probe. Give DiskArbitration time,
  // then make sure nothing got auto-mounted.
  for (int i = 0; i < 100; i++) {
    bool ok = true;
    for (int p = 1; p <= count; p++) if (!fileExists(partitionPath(d, p))) ok = false;
    if (ok) break;
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
  for (int p = 1; p <= count; p++)
    if (!fileExists(partitionPath(d, p))) throw Error("Bölüm aygıtı oluşmadı: " + partitionPath(d, p));
  std::this_thread::sleep_for(std::chrono::milliseconds(500));
  runCommand({"/usr/sbin/diskutil", "unmountDisk", "force", d.path});
}

std::string mountPartition(const std::string& part, const std::string& /*fs*/, const Reporter& r) {
  char tmpl[] = "/tmp/usbix-mnt-XXXXXX";
  if (!mkdtemp(tmpl)) throw Error(std::string("Geçici dizin oluşturulamadı: ") + strerror(errno));
  r.info("Bağlanıyor: " + part + " -> " + tmpl);
  std::string out;
  if (runCommand({"/usr/sbin/diskutil", "mount", "-mountPoint", tmpl, part}, &out) != 0) {
    rmdir(tmpl);
    throw Error("Bölüm bağlanamadı: " + part + ": " + trim(out));
  }
  return tmpl;
}

void unmountPath(const std::string& mp, const Reporter& r) {
  r.info("Ayrılıyor: " + mp);
  sync();
  std::string out;
  if (runCommand({"/usr/sbin/diskutil", "unmount", mp}, &out) != 0 &&
      runCommand({"/usr/sbin/diskutil", "unmount", "force", mp}, &out) != 0)
    throw Error("Birim ayrılamadı: " + mp + ": " + trim(out));
  rmdir(mp.c_str());
}

void ejectDevice(const Device& d, const Reporter& r) {
  r.info("Çıkarılıyor: " + d.path);
  runCommand({"/usr/sbin/diskutil", "eject", d.path});
}

std::string mountImageReadOnly(const std::string& image, const Reporter& r) {
  r.info("İmaj salt-okunur bağlanıyor: " + image);
  std::string out = runChecked({"/usr/bin/hdiutil", "attach", "-readonly", "-nobrowse", "-noverify",
                                "-noautofsck", "-mountrandom", "/tmp", image});
  // Last tab-separated column of a line holding a mount point
  std::string mp;
  size_t pos = 0;
  while (pos < out.size()) {
    size_t e = out.find('\n', pos);
    std::string line = out.substr(pos, e == std::string::npos ? std::string::npos : e - pos);
    size_t t = line.rfind('\t');
    if (t != std::string::npos && line.find("/tmp/") != std::string::npos) mp = trim(line.substr(t + 1));
    if (e == std::string::npos) break;
    pos = e + 1;
  }
  if (mp.empty()) throw Error("İmaj bağlanamadı: " + trim(out));
  return mp;
}

void unmountImage(const std::string& mp, const Reporter& r) {
  r.info("İmaj ayrılıyor: " + mp);
  if (runCommand({"/usr/bin/hdiutil", "detach", mp}) != 0) runCommand({"/usr/bin/hdiutil", "detach", "-force", mp});
}

}  // namespace usbix
