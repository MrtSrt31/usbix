// Usbix - high level operations (what the CLI and the GUI run)
// Copyright (C) 2026 Usbix contributors. Derived from Rufus (C) Pete Batard. GPLv3.
#include "job.h"

#include <climits>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <unistd.h>
#include <vector>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

#include "badblocks.h"
#include "bootcode.h"
#include "imagewriter.h"

namespace usbix {

static std::string exeDir() {
  char buf[PATH_MAX] = {};
#ifdef __APPLE__
  uint32_t n = sizeof buf;
  if (_NSGetExecutablePath(buf, &n) != 0) return "";
  char real[PATH_MAX];
  if (realpath(buf, real)) strcpy(buf, real);
#else
  ssize_t n = readlink("/proc/self/exe", buf, sizeof buf - 1);
  if (n <= 0) return "";
  buf[n] = 0;
#endif
  std::string s = buf;
  return s.substr(0, s.find_last_of('/'));
}

std::string resourceDir() {
  std::vector<std::string> c;
  if (const char* e = getenv("USBIX_RES")) c.push_back(e);
  std::string d = exeDir();
  c.push_back(d + "/../Resources/res");        // macOS app bundle
  c.push_back(d + "/../share/usbix/res");      // Linux install prefix
  c.push_back(d + "/res");
#ifdef USBIX_SOURCE_RES
  c.push_back(USBIX_SOURCE_RES);               // source tree (Rufus' res/)
#endif
  for (auto& p : c)
    if (fileExists(p + "/grub2/core.img") && fileExists(p + "/uefi/uefi-ntfs.img")) return p;
  throw Error("Usbix kaynak dosyaları (res/grub2, res/uefi) bulunamadı; USBIX_RES ayarlayın");
}

// ---------------------------------------------------------------------------

void runFormat(const Device& d, const FormatJob& j, const Reporter& r) {
  checkWritable(d, j.policy);
  std::string fs = normalizeFs(j.fs.fs);
  if (!fsAvailable(fs)) {
    for (auto& s : filesystemSupport())
      if (s.fs == fs) throw Error(fs + " aracı yok. Kurulum: " + s.hint);
  }
  if (j.badBlockPasses > 0) {
    BadBlocksResult b = checkBadBlocks(d, j.badBlockPasses, j.policy, r);
    if (b.fakeCapacity) throw Error("SAHTE KAPASİTE: sürücü bildirdiğinden küçük (veri başa sarıyor)");
    if (b.badBlocks) throw Error(std::to_string(b.badBlocks) + " hatalı blok bulundu; sürücü güvenilir değil");
    r.info("Hatalı blok bulunmadı");
  }
  unmountDevice(d, r);
  Layout l = planLayout(d, j.scheme, fs);
  int fd = openDevice(d, true);
  try {
    writeLayout(fd, d, l, r);
  } catch (...) { closeDevice(fd); throw; }
  closeDevice(fd);
  rereadPartitions(d, (int)l.parts.size(), r);
  formatPartition(d, 1, l.parts[0].startLba * d.blockSize, j.fs, r);
  r.stage("Tamamlandı", 1, 1);
}

// ---------------------------------------------------------------------------

IsoPlan planIso(const IsoJob& j, const Reporter& r) {
  IsoPlan p;
  p.report = scanIso(j.image, r);
  const IsoReport& rep = p.report;

  bool extractable = rep.hasEfi || rep.hasBootmgr || rep.hasGrub2 || rep.hasSyslinux;
  if (j.mode == IsoMode::DD) p.dd = true;
  else if (j.mode == IsoMode::Auto) p.dd = rep.isoHybrid && !rep.isWindows;
  if (!p.dd && !extractable) {
    if (rep.isoHybrid) {
      p.dd = true;
      p.notes.push_back("ISO'da bilinen önyükleyici yok; DD modu kullanılacak");
    } else {
      throw Error("Bu ISO önyüklenebilir görünmüyor (EFI, bootmgr, GRUB veya syslinux yok, ISOHybrid değil)");
    }
  }
  if (p.dd) {
    p.bootloader = "dd";
    p.notes.push_back("İmaj sürücüye birebir (DD) yazılacak; sürücü ISO'nun kendi bölüm düzenini alır");
    return p;
  }

  p.fs = j.fs.empty() ? "fat32" : normalizeFs(j.fs);
  if (p.fs.rfind("ext", 0) == 0) throw Error("ISO dosyaları için FAT32, NTFS veya exFAT seçin");

  // Boot method for BIOS
  std::string biosLoader;
  if (rep.hasBootmgr) biosLoader = "bootmgr";
  else if (rep.hasGrub2) biosLoader = "grub2";

  bool wantBios = false;
  if (j.target == Target::BIOSUEFI) wantBios = true;
  else if (j.target == Target::UEFI) wantBios = false;
  else wantBios = !biosLoader.empty() && !(j.schemeSet && j.scheme == Scheme::GPT);

  if (wantBios && biosLoader.empty()) {
    p.notes.push_back("Bu ISO için BIOS önyükleyicisi kurulamıyor (syslinux henüz yok); yalnızca UEFI");
    wantBios = false;
  }
  if (wantBios && p.fs == "exfat") {
    p.notes.push_back("exFAT ile BIOS önyükleme desteklenmiyor; yalnızca UEFI");
    wantBios = false;
  }
  p.bios = wantBios;
  p.scheme = j.schemeSet ? j.scheme : (wantBios ? Scheme::MBR : Scheme::GPT);
  if (p.bios && p.scheme == Scheme::GPT) {
    p.notes.push_back("GPT ile BIOS önyükleme desteklenmiyor; MBR seçin. Yalnızca UEFI kurulacak");
    p.bios = false;
  }
  p.bootloader = p.bios ? biosLoader : "efi-only";
  if (!rep.hasEfi) p.notes.push_back("ISO'da EFI önyükleyicisi yok: UEFI ile açılmayabilir");
  if (p.bios && biosLoader == "grub2")
    p.notes.push_back("BIOS için Rufus'un GRUB 2.16 core.img'si kurulur; ISO'nun GRUB sürümü farklıysa BIOS'ta açılmayabilir");

  // Test hook: USBIX_TEST_SPLIT_MB forces a WIM split with tiny parts (see tests/).
  const char* testSplit = getenv("USBIX_TEST_SPLIT_MB");
  if (testSplit && rep.isWindows && endsWith(lower(rep.installImage), ".wim") && p.fs == "fat32") {
    p.splitWim = true;
    p.notes.push_back("TEST: install.wim bölünmeye zorlandı");
  } else if (p.fs == "fat32" && rep.needsFat32Split()) {
    if (rep.isWindows && lower(rep.largestPath) == lower(rep.installImage) && endsWith(lower(rep.installImage), ".wim")) {
      p.splitWim = true;
      p.notes.push_back("install.wim 4 GB'tan büyük: FAT32 için parçalara bölünecek (install.swm)");
    } else {
      throw Error(rep.largestPath + " 4 GB'tan büyük; FAT32'ye sığmaz. NTFS veya exFAT seçin");
    }
  }
  if ((p.fs == "ntfs" || p.fs == "exfat") && rep.hasEfi) {
    p.uefiNtfs = true;
    p.notes.push_back("UEFI önyükleme için küçük bir UEFI:NTFS bölümü eklenecek (Secure Boot kapalı olmalı)");
  }
  if (!fsAvailable(p.fs)) {
    for (auto& s : filesystemSupport())
      if (s.fs == p.fs) throw Error(p.fs + " aracı yok. Kurulum: " + s.hint);
  }
  return p;
}

namespace {
struct MountGuard {
  std::string mp;
  const Reporter& r;
  bool image = false;
  ~MountGuard() {
    if (mp.empty()) return;
    try { image ? unmountImage(mp, r) : unmountPath(mp, r); } catch (...) {}
  }
  void release() {
    if (mp.empty()) return;
    std::string m = mp;
    mp.clear();
    image ? unmountImage(m, r) : unmountPath(m, r);
  }
};
}  // namespace

void runIso(const Device& d, const IsoJob& j, const Reporter& r) {
  checkWritable(d, j.policy);
  IsoPlan p = planIso(j, r);
  for (auto& n : p.notes) r.info("Not: " + n);

  if (p.dd) {
    WriteOptions o;
    o.verify = j.verify;
    o.policy = j.policy;
    writeImage(j.image, d, o, r);
    if (j.eject) ejectDevice(d, r);
    r.stage("Tamamlandı", 1, 1);
    return;
  }

  const IsoReport& rep = p.report;
  if (rep.totalSize > d.size) throw Error("ISO içeriği (" + humanSize(rep.totalSize) + ") sürücüye sığmıyor");
  std::string res = (p.uefiNtfs || p.bootloader == "grub2") ? resourceDir() : "";
  std::string label = j.label.empty() ? (rep.label.empty() ? "USBIX" : rep.label) : j.label;

  unmountDevice(d, r);
  std::vector<std::pair<PartKind, uint64_t>> tail;
  if (p.uefiNtfs) tail.push_back({PartKind::ESP, 1 << 20});
  Layout l = planLayout(d, p.scheme, p.fs, tail);
  const uint64_t ss = d.blockSize;
  const uint64_t part1 = l.parts[0].startLba * ss;

  int fd = openDevice(d, true);
  try {
    writeLayout(fd, d, l, r);
    if (p.bios) {
      if (p.bootloader == "grub2") {
        r.info("GRUB2 MBR + core.img yazılıyor");
        installGrub2(fd, d, part1, res + "/grub2/core.img");
      } else {
        r.info("Rufus MBR önyükleme kodu yazılıyor");
        writeMbrBootcode(fd, d, MbrCode::Rufus);
      }
    }
    if (p.uefiNtfs) {
      r.info("UEFI:NTFS bölümü yazılıyor");
      std::ifstream f(res + "/uefi/uefi-ntfs.img", std::ios::binary);
      std::vector<uint8_t> img((std::istreambuf_iterator<char>(f)), {});
      if (img.empty()) throw Error("uefi-ntfs.img okunamadı");
      AlignedBuffer b((img.size() + ss - 1) / ss * ss);
      memcpy(b.data(), img.data(), img.size());
      writeAll(fd, b.data(), b.size(), l.parts[1].startLba * ss);
    }
  } catch (...) { closeDevice(fd); throw; }
  closeDevice(fd);

  rereadPartitions(d, (int)l.parts.size(), r);
  FormatOptions fo;
  fo.fs = p.fs;
  fo.label = label;
  formatPartition(d, 1, part1, fo, r);

  if (p.bios && p.bootloader == "bootmgr") {
    unmountDevice(d, r);
    int pfd = openDevice(d, true);
    try {
      r.info("Bölüm önyükleme kaydı (PBR) yazılıyor: BOOTMGR");
      if (p.fs == "fat32") writeFat32BootmgrPbr(pfd, d, part1);
      else if (p.fs == "ntfs") writeNtfsPbr(pfd, d, part1);
    } catch (...) { closeDevice(pfd); throw; }
    closeDevice(pfd);
#ifdef __APPLE__
    rereadPartitions(d, (int)l.parts.size(), r);
#endif
  }

  unmountDevice(d, r);
  MountGuard usb{mountPartition(partitionPath(d, 1), p.fs, r), r};

  std::set<std::string> skip;
  if (p.splitWim) skip.insert(lower(rep.installImage));
  extractIso(j.image, usb.mp, skip, r);

  if (p.splitWim) {
    MountGuard iso{mountImageReadOnly(j.image, r), r, true};
    splitWim(iso.mp + rep.installImage, usb.mp + "/sources", r);
    iso.release();
  }

  if (rep.isWindows && j.win.any()) {
    WinOptions w = j.win;
    w.arch = efiArchToWin(rep.efiArch);
    std::string xml = unattendXml(w);
    std::ofstream f(usb.mp + "/autounattend.xml", std::ios::binary);
    f << xml;
    if (!f) throw Error("autounattend.xml yazılamadı");
    r.info("autounattend.xml eklendi");
  }

  r.stage("Önbellek boşaltılıyor", 0, 0);
  usb.release();
  if (j.eject) ejectDevice(d, r);
  r.stage("Tamamlandı", 1, 1);
}

}  // namespace usbix
