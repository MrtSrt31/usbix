// Usbix - ISO image analysis and extraction (libcdio: UDF + ISO9660/Joliet/Rock Ridge)
// Copyright (C) 2026 Usbix contributors. Derived from Rufus (C) Pete Batard. GPLv3.
#include "iso.h"

#include <cdio/cdio.h>
#include <cdio/iso9660.h>
#include <cdio/udf.h>
#include <algorithm>
#include <cerrno>
#include <memory>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

#include "imagewriter.h"

namespace usbix {

namespace {

static const size_t kBuf = 1 << 20;  // multiple of 2048

// A file visitor: read(buf, n) returns bytes read (n is a multiple of 2048).
using Reader = std::function<int64_t(uint8_t*, size_t)>;
using Visitor = std::function<void(const std::string& path, bool dir, uint64_t size, const Reader& read)>;

// libcdio >= 2.2 has a multi-extent aware total_size; older releases (Ubuntu 24.04 ships 2.1)
// only the first extent's size.
template <typename T>
auto statSize(const T* st, int) -> decltype(st->total_size, uint64_t()) { return st->total_size; }
template <typename T>
uint64_t statSize(const T* st, long) { return st->size; }

std::string cleanName(std::string n) {
  size_t semi = n.find(';');
  if (semi != std::string::npos) n = n.substr(0, semi);
  if (!n.empty() && n.back() == '.') n.pop_back();
  return n;
}

bool walkUdf(const std::string& iso, const Visitor& v, std::string* label) {
  udf_t* udf = udf_open(iso.c_str());
  if (!udf) return false;
  udf_dirent_t* root = udf_get_root(udf, true, 0);
  if (!root) { udf_close(udf); return false; }
  char vol[64] = {};
  if (label && udf_get_volume_id(udf, vol, sizeof vol) > 0) *label = trim(vol);
  std::function<void(udf_dirent_t*, const std::string&)> rec = [&](udf_dirent_t* d, const std::string& base) {
    while ((d = udf_readdir(d)) != nullptr) {
      const char* name = udf_get_filename(d);
      if (!name || !*name) continue;
      std::string p = base + "/" + name;
      if (udf_is_dir(d)) {
        v(p, true, 0, nullptr);
        udf_dirent_t* sub = udf_opendir(d);
        if (sub) rec(sub, p);
      } else {
        uint64_t len = udf_get_file_length(d);
        Reader rd = [d](uint8_t* buf, size_t n) -> int64_t {
          return (int64_t)udf_read_block(d, buf, n / UDF_BLOCKSIZE);
        };
        v(p, false, len, rd);
      }
    }
  };
  rec(root, "");
  udf_close(udf);
  return true;
}

void walkIso9660(const std::string& iso, const Visitor& v, std::string* label) {
  iso9660_t* p = iso9660_open_ext(iso.c_str(), ISO_EXTENSION_ALL);
  if (!p) throw Error("ISO açılamadı (UDF/ISO9660 değil): " + iso);
  char* vol = nullptr;
  if (label && iso9660_ifs_get_volume_id(p, &vol) && vol) { *label = trim(vol); free(vol); }
  std::function<void(const std::string&)> rec = [&](const std::string& dir) {
    CdioISO9660FileList_t* list = iso9660_ifs_readdir(p, (dir.empty() ? "/" : dir).c_str());
    if (!list) return;
    CdioListNode_t* node;
    _CDIO_LIST_FOREACH(node, list) {
      iso9660_stat_t* st = (iso9660_stat_t*)_cdio_list_node_data(node);
      std::string name = cleanName(st->filename);
      if (name.empty() || name == "." || name == "..") continue;
      if (st->rr.b3_rock == yep && st->rr.psz_symlink) continue;  // FAT can't hold symlinks
      std::string path = dir + "/" + name;
      if (st->type == iso9660_stat_s::_STAT_DIR) {
        v(path, true, 0, nullptr);
        rec(path);
      } else {
        lsn_t lsn = st->lsn;
        uint64_t size = statSize(st, 0);
        auto pos = std::make_shared<uint64_t>(0);
        Reader rd = [p, lsn, pos](uint8_t* buf, size_t n) -> int64_t {
          long r = iso9660_iso_seek_read(p, buf, lsn + (lsn_t)(*pos / ISO_BLOCKSIZE), (long)(n / ISO_BLOCKSIZE));
          if (r > 0) *pos += (uint64_t)r;
          return r;
        };
        v(path, false, size, rd);
      }
    }
    iso9660_filelist_free(list);
  };
  rec("");
  iso9660_close(p);
}

void walk(const std::string& iso, const Visitor& v, bool* udf, std::string* label) {
  // Windows images are UDF with an ISO9660 bridge whose >4 GB files can be truncated:
  // prefer UDF like Rufus does.
  bool u = walkUdf(iso, v, label);
  if (!u) walkIso9660(iso, v, label);
  if (udf) *udf = u;
}

}  // namespace

IsoReport scanIso(const std::string& path, const Reporter& r) {
  IsoReport rep;
  rep.path = path;
  r.stage("ISO taranıyor", 0, 0);
  ImageInfo info = inspectImage(path);
  rep.isoHybrid = info.isoHybrid;
  walk(path, [&](const std::string& p, bool dir, uint64_t size, const Reader&) {
    std::string l = lower(p);
    if (dir) {
      if (l == "/boot/grub" || l == "/boot/grub2") rep.hasGrub2 = true;
      return;
    }
    rep.fileCount++;
    rep.totalSize += size;
    if (size > rep.largestSize) { rep.largestSize = size; rep.largestPath = p; }
    if (l == "/bootmgr") rep.hasBootmgr = true;
    if (startsWith(l, "/efi/boot/boot") && endsWith(l, ".efi")) {
      rep.hasEfi = true;
      std::string a = l.substr(14, l.size() - 18);
      if (rep.efiArch.empty() || a == "x64") rep.efiArch = a;
    }
    if (l == "/isolinux/isolinux.cfg" || l == "/syslinux/syslinux.cfg" || l == "/boot/isolinux/isolinux.cfg" ||
        l == "/boot/syslinux/syslinux.cfg" || l == "/syslinux.cfg" || l == "/isolinux.cfg")
      rep.hasSyslinux = true;
    if (l == "/sources/install.wim" || l == "/sources/install.esd") {
      rep.isWindows = true;
      rep.installImage = p;
      rep.installImageSize = size;
    }
    if (l == "/sources/boot.wim") rep.isWindows = true;
  }, &rep.udf, &rep.label);
  return rep;
}

void extractIso(const std::string& path, const std::string& dest, const std::set<std::string>& skip,
                const Reporter& r) {
  uint64_t total = 0, done = 0;
  walk(path, [&](const std::string& p, bool dir, uint64_t size, const Reader&) {
    if (!dir && !skip.count(lower(p))) total += size;
  }, nullptr, nullptr);

  AlignedBuffer buf(kBuf);
  walk(path, [&](const std::string& p, bool dir, uint64_t size, const Reader& read) {
    r.checkCancel();
    std::string out = dest + p;
    if (dir) {
      if (mkdir(out.c_str(), 0755) != 0 && errno != EEXIST)
        throw Error("Dizin oluşturulamadı: " + out + ": " + strerror(errno));
      return;
    }
    if (skip.count(lower(p))) return;
    int fd = open(out.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) throw Error("Dosya oluşturulamadı: " + out + ": " + strerror(errno));
    uint64_t left = size;
    try {
      while (left > 0) {
        r.checkCancel();
        size_t want = (size_t)std::min<uint64_t>(kBuf, (left + 2047) / 2048 * 2048);
        int64_t got = read(buf.data(), want);
        if (got <= 0) throw Error("ISO okuma hatası: " + p);
        size_t n = (size_t)std::min<uint64_t>((uint64_t)got, left);
        ssize_t w = write(fd, buf.data(), n);
        if (w != (ssize_t)n) {
          throw Error("Yazma hatası: " + out + ": " + (w < 0 ? strerror(errno) : "disk dolu"));
        }
        left -= n;
        done += n;
        r.stage("Dosyalar kopyalanıyor", done, total);
      }
    } catch (...) { close(fd); throw; }
    if (close(fd) != 0) throw Error("Dosya kapatılamadı: " + out + ": " + strerror(errno));
  }, nullptr, nullptr);
}

}  // namespace usbix
