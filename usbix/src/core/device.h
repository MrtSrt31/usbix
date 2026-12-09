// Usbix - storage device enumeration and platform disk operations
// Copyright (C) 2026 Usbix contributors. Derived from Rufus (C) Pete Batard. GPLv3.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "util.h"

namespace usbix {

struct Device {
  std::string id;        // disk4 / sdb
  std::string path;      // /dev/disk4 / /dev/sdb
  std::string rawPath;   // /dev/rdisk4 (macOS raw node) / /dev/sdb
  std::string vendor;
  std::string model;
  std::string bus;       // USB, SATA, NVMe, Disk Image, loop ...
  uint64_t size = 0;
  uint32_t blockSize = 512;
  bool removable = false;
  bool usb = false;
  bool internal = false;
  bool virt = false;     // disk image / loop device
  bool system = false;   // holds the running OS - never writable
  std::vector<std::string> mountpoints;

  std::string displayName() const;  // "SanDisk Ultra (disk4) 32.0 GB"
};

// Lists whole disks. By default only external/removable USB-style drives;
// with all=true also internal and virtual ones (system disk still flagged).
std::vector<Device> listDevices(bool all = false);

// Accepts "/dev/disk4", "disk4", "/dev/sdb", "sdb".
Device findDevice(const std::string& pathOrId);

struct WritePolicy {
  bool allowInternal = false;  // fixed disks (never the system disk)
  bool allowVirtual = false;   // disk images / loop devices (for testing)
};
// Throws Error if the device may not be overwritten under the policy.
void checkWritable(const Device& d, const WritePolicy& p);

// ---- platform operations (platform_macos.cpp / platform_linux.cpp) ----
void unmountDevice(const Device& d, const Reporter& r);
// Opens the (raw) whole-disk node. Throws on failure.
int openDevice(const Device& d, bool write);
void closeDevice(int fd);
// Ask the kernel to re-read the partition table and wait for partition nodes.
void rereadPartitions(const Device& d, int partitionCount, const Reporter& r);
std::string partitionPath(const Device& d, int n);       // 1-based
std::string rawPartitionPath(const Device& d, int n);    // macOS rdiskNsM
// Mounts a partition in a private temp dir (root needed on Linux). Returns mount point.
std::string mountPartition(const std::string& partPath, const std::string& fs, const Reporter& r);
void unmountPath(const std::string& mountpoint, const Reporter& r);
void ejectDevice(const Device& d, const Reporter& r);
bool isRoot();
// Read-only mount of a disk/ISO image file. Returns mount point; unmountImage() undoes it.
std::string mountImageReadOnly(const std::string& image, const Reporter& r);
void unmountImage(const std::string& mountpoint, const Reporter& r);

}  // namespace usbix
