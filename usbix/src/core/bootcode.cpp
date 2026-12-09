// Usbix - BIOS boot records (MBR / partition boot records) from ms-sys and Rufus
// Copyright (C) 2026 Usbix contributors. Derived from Rufus (C) Pete Batard. GPLv3.
// Boot code byte arrays come from ms-sys (GPLv2+) as bundled in Rufus' src/ms-sys/inc.
#include "bootcode.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <vector>

namespace usbix {

namespace ms {
#include "mbr_rufus.h"
#include "mbr_win7.h"
#include "mbr_syslinux.h"
#include "mbr_grub2.h"
#include "br_fat32_0x0.h"
#include "br_fat32_0x52.h"
#include "br_fat32_0x3f0.h"
#include "br_fat32pe_0x52.h"
#include "br_fat32pe_0x3f0.h"
#include "br_fat32pe_0x1800.h"
#include "br_ntfs_0x0.h"
#include "br_ntfs_0x54.h"
}  // namespace ms

static void put32(uint8_t* p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i)); }

// Read-modify-write of a sector-aligned region of the device.
struct Region {
  int fd;
  uint64_t off;
  AlignedBuffer buf;
  Region(int f, uint64_t o, size_t n) : fd(f), off(o), buf(n) { readAll(fd, buf.data(), n, off); }
  void put(size_t at, const void* d, size_t n) {
    if (at + n > buf.size()) throw Error("Önyükleme kodu bölgesi taştı");
    memcpy(buf.data() + at, d, n);
  }
  uint8_t* at(size_t i) { return buf.data() + i; }
  void commit() { writeAll(fd, buf.data(), buf.size(), off); }
};

static void needs512(const Device& d) {
  if (d.blockSize != 512) throw Error("BIOS önyükleme kodu yalnızca 512 bayt sektörlü sürücülerde desteklenir");
}

void writeMbrBootcode(int fd, const Device& d, MbrCode code) {
  Region r(fd, 0, d.blockSize);
  switch (code) {
    // Only the 440 bytes of code: keep the disk signature and partition table.
    case MbrCode::Rufus: r.put(0, ms::mbr_rufus_0x0, std::min<size_t>(440, sizeof ms::mbr_rufus_0x0)); break;
    case MbrCode::Windows7: r.put(0, ms::mbr_win7_0x0, std::min<size_t>(440, sizeof ms::mbr_win7_0x0)); break;
    case MbrCode::Syslinux: r.put(0, ms::mbr_syslinux_0x0, std::min<size_t>(440, sizeof ms::mbr_syslinux_0x0)); break;
  }
  *r.at(510) = 0x55; *r.at(511) = 0xAA;
  r.commit();
}

void installGrub2(int fd, const Device& d, uint64_t firstPartOffset, const std::string& corePath) {
  needs512(d);
  std::ifstream f(corePath, std::ios::binary);
  if (!f) throw Error("GRUB2 core.img bulunamadı: " + corePath);
  std::vector<uint8_t> core((std::istreambuf_iterator<char>(f)), {});
  if (512 + core.size() > firstPartOffset) throw Error("core.img ilk bölümden önceki alana sığmıyor");
  size_t n = (512 + core.size() + 4095) / 4096 * 4096;
  Region r(fd, 0, n);
  r.put(0, ms::mbr_grub2_0x0, sizeof ms::mbr_grub2_0x0);
  *r.at(510) = 0x55; *r.at(511) = 0xAA;
  r.put(512, core.data(), core.size());
  r.commit();
}

static void fat32Pbr(int fd, const Device& d, uint64_t partOffset, bool bootmgr) {
  needs512(d);
  Region r(fd, partOffset, 16 * 1024);
  uint8_t* bs = r.at(0);
  if (memcmp(bs + 0x52, "FAT32   ", 8) != 0) throw Error("Bölümde FAT32 önyükleme sektörü yok");
  uint16_t bps = (uint16_t)(bs[11] | bs[12] << 8);
  uint16_t backup = (uint16_t)(bs[0x32] | bs[0x33] << 8);
  if (bps != 512) throw Error("FAT32 sektör boyutu 512 değil");
  for (uint64_t base : {(uint64_t)0, (uint64_t)backup * 512}) {
    if (base && (backup == 0 || backup == 0xFFFF || base + 0x1800 + 1024 > r.buf.size())) continue;
    r.put(base + 0x0, ms::br_fat32_0x0, sizeof ms::br_fat32_0x0);
    if (bootmgr) {
      r.put(base + 0x52, ms::br_fat32pe_0x52, sizeof ms::br_fat32pe_0x52);
      r.put(base + 0x3f0, ms::br_fat32pe_0x3f0, sizeof ms::br_fat32pe_0x3f0);
      r.put(base + 0x1800, ms::br_fat32pe_0x1800, sizeof ms::br_fat32pe_0x1800);
    } else {
      r.put(base + 0x52, ms::br_fat32_0x52, sizeof ms::br_fat32_0x52);
      r.put(base + 0x3f0, ms::br_fat32_0x3f0, sizeof ms::br_fat32_0x3f0);
    }
    put32(r.at(base + 0x1C), (uint32_t)(partOffset / 512));  // hidden sectors
    *r.at(base + 0x40) = 0x80;                                // BIOS drive number
  }
  r.commit();
}

void writeFat32BootmgrPbr(int fd, const Device& d, uint64_t off) { fat32Pbr(fd, d, off, true); }
void writeFat32GenericPbr(int fd, const Device& d, uint64_t off) { fat32Pbr(fd, d, off, false); }

void writeNtfsPbr(int fd, const Device& d, uint64_t partOffset) {
  needs512(d);
  Region r(fd, partOffset, 16 * 1024);
  if (memcmp(r.at(3), "NTFS    ", 8) != 0) throw Error("Bölümde NTFS önyükleme sektörü yok");
  r.put(0x0, ms::br_ntfs_0x0, sizeof ms::br_ntfs_0x0);
  r.put(0x54, ms::br_ntfs_0x54, sizeof ms::br_ntfs_0x54);
  put32(r.at(0x1C), (uint32_t)(partOffset / 512));
  r.commit();
}

}  // namespace usbix
