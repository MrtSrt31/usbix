// Usbix - raw ("DD") image writing with on-the-fly decompression (libarchive)
// Copyright (C) 2026 Usbix contributors. Derived from Rufus (C) Pete Batard. GPLv3.
#include "imagewriter.h"

#include <algorithm>
#include <archive.h>
#include <archive_entry.h>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>
#include <vector>

#include "hash.h"

namespace usbix {

static const size_t kChunk = 4u << 20;  // 4 MiB

namespace {
// Opens an image for streaming: plain files, compressed streams (gz/xz/bz2/zst/lz4/lzma)
// and single-image zip archives.
struct ImageStream {
  archive* a = nullptr;
  std::string compression = "none";
  int64_t entrySize = -1;

  explicit ImageStream(const std::string& path) {
    a = archive_read_new();
    archive_read_support_filter_all(a);
    archive_read_support_format_zip(a);
    archive_read_support_format_7zip(a);
    archive_read_support_format_raw(a);
    if (archive_read_open_filename(a, path.c_str(), 1 << 20) != ARCHIVE_OK)
      fail("İmaj açılamadı: " + path);
    archive_entry* e = nullptr;
    if (archive_read_next_header(a, &e) != ARCHIVE_OK) fail("İmaj okunamadı: " + path);
    int fmt = archive_format(a);
    if (fmt == ARCHIVE_FORMAT_ZIP || fmt == ARCHIVE_FORMAT_7ZIP) {
      compression = fmt == ARCHIVE_FORMAT_ZIP ? "zip" : "7z";
      // Skip directories / tiny files: take the first entry larger than 1 MiB
      while (!(archive_entry_filetype(e) == AE_IFREG && archive_entry_size(e) > (1 << 20))) {
        if (archive_read_next_header(a, &e) != ARCHIVE_OK) fail("Arşivde imaj dosyası yok: " + path);
      }
      entrySize = archive_entry_size(e);
    } else {
      int nf = archive_filter_count(a);
      if (nf > 1) compression = archive_filter_name(a, 0);
    }
  }
  ~ImageStream() { if (a) archive_read_free(a); }
  [[noreturn]] void fail(const std::string& m) {
    std::string err = a && archive_error_string(a) ? archive_error_string(a) : "";
    throw Error(m + (err.empty() ? "" : ": " + err));
  }
  // Returns bytes read, 0 at end.
  size_t read(uint8_t* buf, size_t n) {
    size_t got = 0;
    while (got < n) {
      la_ssize_t r = archive_read_data(a, buf + got, n - got);
      if (r < 0) fail("Açma/okuma hatası");
      if (r == 0) break;
      got += (size_t)r;
    }
    return got;
  }
  uint64_t compressedPos() { return (uint64_t)archive_filter_bytes(a, -1); }
};
}  // namespace

ImageInfo inspectImage(const std::string& path) {
  ImageInfo info;
  info.path = path;
  info.fileSize = fileSize(path);
  ImageStream s(path);
  info.compression = s.compression;
  if (s.compression == "none") info.dataSize = info.fileSize;
  else if (s.entrySize > 0) info.dataSize = (uint64_t)s.entrySize;
  std::vector<uint8_t> head(64 * 1024);
  size_t n = s.read(head.data(), head.size());
  if (n >= 512 && head[510] == 0x55 && head[511] == 0xAA) {
    // A partition table / boot code: either a disk image or an ISOHybrid
    bool anyPart = false;
    for (int i = 0; i < 4; i++) if (head[446 + i * 16 + 4] != 0) anyPart = true;
    info.isoHybrid = anyPart;
  }
  if (n >= 0x8006 && memcmp(&head[0x8001], "CD001", 5) == 0) info.isIso9660 = true;
  return info;
}

void wipeTables(int fd, const Device& dev) {
  AlignedBuffer zero(1 << 20);
  writeAll(fd, zero.data(), zero.size(), 0);
  if (dev.size > 2 * zero.size()) writeAll(fd, zero.data(), zero.size(), dev.size - zero.size());
}

std::string writeImage(const std::string& image, const Device& dev, const WriteOptions& o, const Reporter& r) {
  checkWritable(dev, o.policy);
  ImageInfo info = inspectImage(image);
  if (info.dataSize && info.dataSize > dev.size)
    throw Error("İmaj (" + humanSize(info.dataSize) + ") sürücüden (" + humanSize(dev.size) + ") büyük");

  unmountDevice(dev, r);
  int fd = openDevice(dev, true);
  Hasher writtenHash(HashAlgo::SHA256);
  uint64_t written = 0;
  try {
    // Wipe a stale backup GPT at the end of the disk, which would confuse firmware.
    if (info.dataSize && info.dataSize + (2 << 20) < dev.size) {
      AlignedBuffer zero(1 << 20);
      writeAll(fd, zero.data(), zero.size(), dev.size - zero.size());
    }
    ImageStream s(image);
    AlignedBuffer buf(kChunk);
    uint64_t total = info.compression == "none" ? info.dataSize : info.fileSize;
    for (;;) {
      r.checkCancel();
      size_t n = s.read(buf.data(), kChunk);
      if (n == 0) break;
      writtenHash.update(buf.data(), n);
      size_t padded = n;
      if (n % dev.blockSize) {  // raw devices need whole sectors
        padded = (n / dev.blockSize + 1) * dev.blockSize;
        memset(buf.data() + n, 0, padded - n);
      }
      if (written + padded > dev.size) throw Error("İmaj sürücüye sığmıyor");
      writeAll(fd, buf.data(), padded, written);
      written += n;
      r.stage("Yazılıyor", info.compression == "none" ? written : s.compressedPos(), total);
    }
    r.stage("Önbellek boşaltılıyor", 0, 0);
  } catch (...) {
    closeDevice(fd);
    throw;
  }
  closeDevice(fd);
  std::string sum = writtenHash.hex();
  r.info("Yazıldı: " + humanSize(written) + ", SHA256 " + sum);

  if (o.verify) {
    int rfd = openDevice(dev, false);
#ifdef __linux__
    posix_fadvise(rfd, 0, 0, POSIX_FADV_DONTNEED);
#endif
    Hasher check(HashAlgo::SHA256);
    AlignedBuffer buf(kChunk);
    uint64_t pos = 0;
    try {
      while (pos < written) {
        r.checkCancel();
        size_t want = (size_t)std::min<uint64_t>(kChunk, written - pos);
        size_t aligned = (want + dev.blockSize - 1) / dev.blockSize * dev.blockSize;
        readAll(rfd, buf.data(), aligned, pos);
        check.update(buf.data(), want);
        pos += want;
        r.stage("Doğrulanıyor", pos, written);
      }
    } catch (...) {
      close(rfd);
      throw;
    }
    close(rfd);
    if (check.hex() != sum) throw Error("Doğrulama BAŞARISIZ: sürücüden okunan veri imajla eşleşmiyor");
    r.info("Doğrulama başarılı");
  }
  return sum;
}

}  // namespace usbix
