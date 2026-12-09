// Usbix - Linux disk enumeration and operations (sysfs / ioctl / mount)
// Copyright (C) 2026 Usbix contributors. Derived from Rufus (C) Pete Batard. GPLv3.
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <climits>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <mntent.h>
#include <set>
#include <sys/ioctl.h>
#include <sys/mount.h>  // also BLKRRPART / BLKFLSBUF (glibc); <linux/fs.h> clashes with it
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <thread>
#include <unistd.h>

#include "device.h"

namespace usbix {

static std::string sysRead(const std::string& p) { return trim(readTextFile(p)); }

static std::vector<std::string> listDir(const std::string& p) {
  std::vector<std::string> r;
  if (DIR* d = opendir(p.c_str())) {
    while (dirent* e = readdir(d))
      if (e->d_name[0] != '.') r.push_back(e->d_name);
    closedir(d);
  }
  return r;
}

static std::string realPath(const std::string& p) {
  char buf[PATH_MAX];
  return realpath(p.c_str(), buf) ? std::string(buf) : std::string();
}

// Resolves a block device (major:minor) to the whole disks it lives on,
// following partitions and dm/md slaves (LVM, LUKS, RAID).
static void wholeDisksOf(const std::string& sysPath, std::set<std::string>& out, int depth = 0) {
  if (sysPath.empty() || depth > 8) return;
  std::string name = sysPath.substr(sysPath.find_last_of('/') + 1);
  if (fileExists(sysPath + "/partition")) {
    std::string parent = sysPath.substr(0, sysPath.find_last_of('/'));
    wholeDisksOf(parent, out, depth + 1);
    return;
  }
  auto slaves = listDir(sysPath + "/slaves");
  if (!slaves.empty()) {
    for (auto& s : slaves) wholeDisksOf(realPath(sysPath + "/slaves/" + s), out, depth + 1);
    return;
  }
  out.insert(name);
}

static std::set<std::string> systemDisks() {
  std::set<std::string> res;
  for (const char* mp : {"/", "/boot", "/boot/efi", "/usr", "/var", "/home"}) {
    struct stat st;
    if (stat(mp, &st) != 0) continue;
    std::string link = "/sys/dev/block/" + std::to_string(major(st.st_dev)) + ":" + std::to_string(minor(st.st_dev));
    wholeDisksOf(realPath(link), res);
  }
  // Active swap partitions
  std::string swaps = readTextFile("/proc/swaps");
  size_t pos = 0;
  while ((pos = swaps.find("/dev/", pos)) != std::string::npos) {
    size_t end = swaps.find_first_of(" \t", pos);
    std::string dev = swaps.substr(pos, end - pos);
    struct stat st;
    if (stat(dev.c_str(), &st) == 0 && S_ISBLK(st.st_mode)) {
      std::string link = "/sys/dev/block/" + std::to_string(major(st.st_rdev)) + ":" + std::to_string(minor(st.st_rdev));
      wholeDisksOf(realPath(link), res);
    }
    pos = end;
  }
  return res;
}

static bool needsPSuffix(const std::string& id) { return !id.empty() && isdigit((unsigned char)id.back()); }

std::string partitionPath(const Device& d, int n) {
  return d.path + (needsPSuffix(d.id) ? "p" : "") + std::to_string(n);
}
std::string rawPartitionPath(const Device& d, int n) { return partitionPath(d, n); }

std::vector<Device> listDevices(bool all) {
  std::vector<Device> out;
  std::set<std::string> sys = systemDisks();

  std::vector<std::pair<std::string, std::string>> mounts;  // device path, mount point
  if (FILE* f = setmntent("/proc/mounts", "r")) {
    while (mntent* m = getmntent(f)) mounts.emplace_back(m->mnt_fsname, m->mnt_dir);
    endmntent(f);
  }

  for (auto& id : listDir("/sys/block")) {
    for (const char* skip : {"ram", "zram", "dm-", "md", "sr", "fd", "nbd", "mtdblock"})
      if (startsWith(id, skip)) goto next;
    {
      std::string sp = "/sys/block/" + id;
      Device d;
      d.id = id;
      d.path = d.rawPath = "/dev/" + id;
      d.size = strtoull(sysRead(sp + "/size").c_str(), nullptr, 10) * 512ULL;
      d.blockSize = (uint32_t)strtoul(sysRead(sp + "/queue/logical_block_size").c_str(), nullptr, 10);
      if (!d.blockSize) d.blockSize = 512;
      d.vendor = sysRead(sp + "/device/vendor");
      d.model = sysRead(sp + "/device/model");
      if (d.model.empty()) d.model = sysRead(sp + "/device/name");  // mmc
      d.removable = sysRead(sp + "/removable") == "1";
      std::string real = realPath(sp);
      d.usb = real.find("/usb") != std::string::npos;
      d.virt = startsWith(id, "loop");
      if (startsWith(id, "mmcblk") && sysRead(sp + "/device/type") == "SD") d.removable = true;
      d.bus = d.virt ? "loop" : d.usb ? "USB" : startsWith(id, "nvme") ? "NVMe" : startsWith(id, "mmcblk") ? "MMC" : "ATA/SCSI";
      if (d.virt) {
        std::string back = sysRead(sp + "/loop/backing_file");
        if (!back.empty()) d.model = "loop: " + back;
      }
      d.internal = !d.usb && !d.removable && !d.virt;
      d.system = sys.count(id) > 0;
      for (auto& m : mounts) {
        const std::string& fs = m.first;
        if (fs == d.path || (startsWith(fs, d.path) && fs.size() > d.path.size() &&
                             (isdigit((unsigned char)fs[d.path.size()]) || fs[d.path.size()] == 'p')))
          d.mountpoints.push_back(m.second);
      }
      bool candidate = !d.system && !d.internal && !d.virt && d.size > 0;
      if (d.virt && d.size == 0) goto next;
      if (all || candidate) out.push_back(d);
    }
  next:;
  }
  std::sort(out.begin(), out.end(), [](const Device& a, const Device& b) { return a.id < b.id; });
  return out;
}

void unmountDevice(const Device& d, const Reporter& r) {
  Device cur = findDevice(d.id);
  // Deepest mounts first
  std::sort(cur.mountpoints.begin(), cur.mountpoints.end(),
            [](const std::string& a, const std::string& b) { return a.size() > b.size(); });
  for (auto& mp : cur.mountpoints) {
    r.info("Ayrılıyor: " + mp);
    if (umount2(mp.c_str(), 0) != 0 && umount2(mp.c_str(), MNT_DETACH) != 0)
      throw Error("Birim ayrılamadı: " + mp + ": " + strerror(errno));
  }
}

int openDevice(const Device& d, bool write) {
  int fd = open(d.path.c_str(), (write ? O_RDWR | O_EXCL : O_RDONLY) | O_CLOEXEC);
  if (fd < 0) {
    int e = errno;
    std::string msg = "Aygıt açılamadı: " + d.path + ": " + strerror(e);
    if (e == EACCES || e == EPERM) msg += " (yönetici yetkisi gerekli: sudo)";
    if (e == EBUSY) msg += " (aygıt kullanımda)";
    throw Error(msg);
  }
  return fd;
}

void closeDevice(int fd) {
  if (fd < 0) return;
  fsync(fd);
  ioctl(fd, BLKFLSBUF, 0);
  close(fd);
}

void rereadPartitions(const Device& d, int count, const Reporter& r) {
  r.info("Bölüm tablosu yeniden okunuyor");
  int fd = open(d.path.c_str(), O_RDONLY | O_CLOEXEC);
  if (fd >= 0) {
    for (int i = 0; i < 20; i++) {
      if (ioctl(fd, BLKRRPART) == 0) break;
      std::this_thread::sleep_for(std::chrono::milliseconds(250));
    }
    close(fd);
  }
  std::string udevadm = findTool("udevadm");
  if (!udevadm.empty()) runCommand({udevadm, "settle", "--timeout=10"});
  for (int i = 0; i < 100; i++) {
    bool ok = true;
    for (int p = 1; p <= count; p++) if (!fileExists(partitionPath(d, p))) ok = false;
    if (ok) return;
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
  throw Error("Bölüm aygıtları oluşmadı (" + partitionPath(d, 1) + ")");
}

std::string mountPartition(const std::string& part, const std::string& fs, const Reporter& r) {
  char tmpl[] = "/tmp/usbix-mnt-XXXXXX";
  if (!mkdtemp(tmpl)) throw Error(std::string("Geçici dizin oluşturulamadı: ") + strerror(errno));
  r.info("Bağlanıyor: " + part + " -> " + tmpl);
  std::vector<std::string> cmd = {"mount"};
  if (fs == "ntfs" && !findTool("ntfs-3g").empty()) cmd = {"mount", "-t", "ntfs-3g"};
  cmd.push_back(part);
  cmd.push_back(tmpl);
  std::string out;
  if (runCommand(cmd, &out) != 0) {
    rmdir(tmpl);
    throw Error("Bölüm bağlanamadı: " + part + ": " + trim(out));
  }
  return tmpl;
}

void unmountPath(const std::string& mp, const Reporter& r) {
  r.info("Ayrılıyor: " + mp);
  sync();
  if (umount2(mp.c_str(), 0) != 0) {
    std::this_thread::sleep_for(std::chrono::seconds(1));
    if (umount2(mp.c_str(), 0) != 0) throw Error("Birim ayrılamadı: " + mp + ": " + strerror(errno));
  }
  rmdir(mp.c_str());
}

void ejectDevice(const Device& d, const Reporter& r) {
  r.info("Çıkarılıyor: " + d.path);
  sync();
  std::string eject = findTool("eject");
  if (!eject.empty() && !d.virt) runCommand({eject, d.path});
}

std::string mountImageReadOnly(const std::string& image, const Reporter& r) {
  char tmpl[] = "/tmp/usbix-iso-XXXXXX";
  if (!mkdtemp(tmpl)) throw Error(std::string("Geçici dizin oluşturulamadı: ") + strerror(errno));
  r.info("İmaj salt-okunur bağlanıyor: " + image);
  std::string out;
  if (runCommand({"mount", "-o", "loop,ro", image, tmpl}, &out) != 0) {
    rmdir(tmpl);
    throw Error("İmaj bağlanamadı: " + trim(out));
  }
  return tmpl;
}

void unmountImage(const std::string& mp, const Reporter& r) {
  r.info("İmaj ayrılıyor: " + mp);
  if (umount2(mp.c_str(), 0) != 0) umount2(mp.c_str(), MNT_DETACH);
  rmdir(mp.c_str());
}

}  // namespace usbix
