// Usbix - MBR / GPT partition table creation
// Copyright (C) 2026 Usbix contributors. Derived from Rufus (C) Pete Batard. GPLv3.
#include "partition.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <random>
#include <unistd.h>

#include "imagewriter.h"

namespace usbix {

Scheme parseScheme(const std::string& s) {
  std::string l = lower(s);
  if (l == "mbr" || l == "msdos" || l == "dos") return Scheme::MBR;
  if (l == "gpt") return Scheme::GPT;
  throw Error("Bilinmeyen bölüm şeması: " + s + " (mbr, gpt)");
}
const char* schemeName(Scheme s) { return s == Scheme::MBR ? "MBR" : "GPT"; }

uint32_t crc32(const void* data, size_t len, uint32_t crc) {
  static uint32_t table[256];
  static bool init = false;
  if (!init) {
    for (uint32_t i = 0; i < 256; i++) {
      uint32_t c = i;
      for (int k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
      table[i] = c;
    }
    init = true;
  }
  crc = ~crc;
  const uint8_t* p = (const uint8_t*)data;
  while (len--) crc = table[(crc ^ *p++) & 0xFF] ^ (crc >> 8);
  return ~crc;
}

static void put16(uint8_t* p, uint16_t v) { p[0] = v; p[1] = v >> 8; }
static void put32(uint8_t* p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i)); }
static void put64(uint8_t* p, uint64_t v) { for (int i = 0; i < 8; i++) p[i] = (uint8_t)(v >> (8 * i)); }

// GUID string -> on-disk mixed-endian bytes
static void putGuid(uint8_t* p, const char* s) {
  unsigned a, b, c, d[8];
  sscanf(s, "%8x-%4x-%4x-%2x%2x-%2x%2x%2x%2x%2x%2x", &a, &b, &c, &d[0], &d[1], &d[2], &d[3], &d[4], &d[5], &d[6], &d[7]);
  put32(p, a); put16(p + 4, (uint16_t)b); put16(p + 6, (uint16_t)c);
  for (int i = 0; i < 8; i++) p[8 + i] = (uint8_t)d[i];
}
static void randomGuid(uint8_t* p) {
  std::random_device rd;
  for (int i = 0; i < 16; i++) p[i] = (uint8_t)rd();
  p[7] = (p[7] & 0x0F) | 0x40;  // version 4
  p[8] = (p[8] & 0x3F) | 0x80;
}

static uint8_t mbrType(const PartSpec& p) {
  if (p.kind == PartKind::ESP) return 0xEF;
  if (p.kind == PartKind::Linux || p.fs == "ext2" || p.fs == "ext3" || p.fs == "ext4") return 0x83;
  if (p.fs == "fat32") return 0x0C;
  if (p.fs == "fat16") return 0x0E;
  return 0x07;  // NTFS / exFAT
}
static const char* gptType(const PartSpec& p) {
  if (p.kind == PartKind::ESP) return "C12A7328-F81F-11D2-BA4B-00A0C93EC93B";
  if (p.kind == PartKind::Linux || p.fs == "ext2" || p.fs == "ext3" || p.fs == "ext4")
    return "0FC63DAF-8483-4772-8E79-3D69D8477DE4";
  return "EBD0A0A2-B9E5-4433-87C0-68B6B72699C7";  // Microsoft basic data
}

Layout planLayout(const Device& d, Scheme s, const std::string& fs,
                  const std::vector<std::pair<PartKind, uint64_t>>& tail) {
  Layout l;
  l.scheme = s;
  const uint64_t ss = d.blockSize;
  const uint64_t total = d.size / ss;
  const uint64_t align = (1 << 20) / ss;
  // GPT needs 33 sectors (at 512) at the end for the backup; keep 1 MiB free for simplicity
  uint64_t end = (s == Scheme::GPT ? total - align : total);
  end -= end % align;
  uint64_t tailSectors = 0;
  for (auto& t : tail) tailSectors += (t.second + ss - 1) / ss;
  if (tailSectors) tailSectors = (tailSectors + align - 1) / align * align;
  if (end <= align + tailSectors + align) throw Error("Sürücü bu düzen için çok küçük");

  PartSpec main;
  main.fs = fs;
  main.name = "Usbix";
  main.kind = PartKind::Data;
  main.startLba = align;
  main.sectors = end - tailSectors - align;
  main.active = true;
  l.parts.push_back(main);
  uint64_t pos = main.startLba + main.sectors;
  for (auto& t : tail) {
    PartSpec p;
    p.kind = t.first;
    p.fs = "fat16";
    p.name = t.first == PartKind::ESP ? "UEFI:NTFS" : "Extra";
    p.startLba = pos;
    p.sectors = (t.second + ss - 1) / ss;
    l.parts.push_back(p);
    pos += (p.sectors + align - 1) / align * align;
  }
  if (s == Scheme::MBR && l.parts.size() > 4) throw Error("MBR en fazla 4 birincil bölüm destekler");
  if (s == Scheme::MBR && total > 0xFFFFFFFFull) throw Error("MBR 2 TiB üstü diskleri desteklemez; GPT seçin");
  return l;
}

static void chs(uint8_t* p, uint64_t lba) {
  // LBA-only: use the conventional "max" CHS when outside the addressable range
  const uint64_t H = 255, S = 63;
  uint64_t c = lba / (H * S);
  if (c > 1023) { p[0] = 0xFE; p[1] = 0xFF; p[2] = 0xFF; return; }
  uint64_t h = (lba / S) % H, s = lba % S + 1;
  p[0] = (uint8_t)h;
  p[1] = (uint8_t)((s & 0x3F) | ((c >> 2) & 0xC0));
  p[2] = (uint8_t)(c & 0xFF);
}

static void mbrEntry(uint8_t* e, uint8_t status, uint8_t type, uint64_t start, uint64_t count) {
  e[0] = status;
  chs(e + 1, start);
  e[4] = type;
  chs(e + 5, start + count - 1);
  put32(e + 8, (uint32_t)std::min<uint64_t>(start, 0xFFFFFFFF));
  put32(e + 12, (uint32_t)std::min<uint64_t>(count, 0xFFFFFFFF));
}

void writeLayout(int fd, const Device& d, const Layout& l, const Reporter& r) {
  const uint64_t ss = d.blockSize;
  const uint64_t total = d.size / ss;
  r.info(std::string("Bölüm tablosu yazılıyor: ") + schemeName(l.scheme));
  wipeTables(fd, d);

  AlignedBuffer mbr(ss);
  uint8_t* m = mbr.data();
  std::random_device rd;
  put32(m + 440, (uint32_t)rd());  // disk signature
  if (l.scheme == Scheme::MBR) {
    for (size_t i = 0; i < l.parts.size(); i++) {
      auto& p = l.parts[i];
      mbrEntry(m + 446 + 16 * i, p.active ? 0x80 : 0x00, mbrType(p), p.startLba, p.sectors);
    }
  } else {
    mbrEntry(m + 446, 0x00, 0xEE, 1, std::min<uint64_t>(total - 1, 0xFFFFFFFF));
  }
  m[510] = 0x55; m[511] = 0xAA;
  writeAll(fd, m, ss, 0);
  if (l.scheme == Scheme::MBR) return;

  // GPT: 128 entries x 128 bytes
  const uint64_t entriesBytes = 128 * 128;
  const uint64_t entrySectors = (entriesBytes + ss - 1) / ss;
  AlignedBuffer entries(entrySectors * ss);
  uint8_t* e = entries.data();
  for (size_t i = 0; i < l.parts.size(); i++) {
    auto& p = l.parts[i];
    uint8_t* x = e + 128 * i;
    putGuid(x, gptType(p));
    randomGuid(x + 16);
    put64(x + 32, p.startLba);
    put64(x + 40, p.startLba + p.sectors - 1);
    put64(x + 48, p.kind == PartKind::ESP ? 0 : 0);
    for (size_t c = 0; c < p.name.size() && c < 36; c++) put16(x + 56 + 2 * c, (uint8_t)p.name[c]);
  }
  uint32_t entriesCrc = crc32(e, entriesBytes);
  const uint64_t lastUsable = total - 1 - entrySectors - 1;
  uint8_t diskGuid[16];
  randomGuid(diskGuid);

  auto header = [&](bool primary) {
    AlignedBuffer h(ss);
    uint8_t* p = h.data();
    memcpy(p, "EFI PART", 8);
    put32(p + 8, 0x00010000);
    put32(p + 12, 92);
    put64(p + 24, primary ? 1 : total - 1);
    put64(p + 32, primary ? total - 1 : 1);
    put64(p + 40, 2 + entrySectors);
    put64(p + 48, lastUsable);
    memcpy(p + 56, diskGuid, 16);
    put64(p + 72, primary ? 2 : total - 1 - entrySectors);
    put32(p + 80, 128);
    put32(p + 84, 128);
    put32(p + 88, entriesCrc);
    put32(p + 16, crc32(p, 92));
    writeAll(fd, p, ss, (primary ? 1 : total - 1) * ss);
  };
  writeAll(fd, e, entrySectors * ss, 2 * ss);
  writeAll(fd, e, entrySectors * ss, (total - 1 - entrySectors) * ss);
  header(true);
  header(false);
}

}  // namespace usbix
