// Usbix - file system creation (wraps the OS' mkfs tools)
// Copyright (C) 2026 Usbix contributors. Derived from Rufus (C) Pete Batard. GPLv3.
#include "format.h"

#include <cctype>
#include <cstring>

namespace usbix {

static const char* kFs[] = {"fat32", "exfat", "ntfs", "ext2", "ext3", "ext4"};

std::string normalizeFs(const std::string& fs) {
  std::string l = lower(fs);
  if (l == "fat") l = "fat32";
  for (auto f : kFs) if (l == f) return l;
  throw Error("Desteklenmeyen dosya sistemi: " + fs + " (fat32, exfat, ntfs, ext2, ext3, ext4)");
}

static std::string toolFor(const std::string& fs, std::string* hint) {
#ifdef __APPLE__
  if (fs == "fat32") { *hint = "macOS ile gelir"; return findTool("newfs_msdos"); }
  if (fs == "exfat") { *hint = "macOS ile gelir"; return findTool("newfs_exfat"); }
  if (fs == "ntfs") {
    *hint = "brew install gromgit/fuse/ntfs-3g-mac (mkntfs)";
    std::string t = findTool("mkntfs");
    return t.empty() ? findTool("mkfs.ntfs") : t;
  }
  // Only Homebrew's e2fsprogs: other mke2fs builds on macOS (e.g. Android SDK) can't size raw disks
  *hint = "brew install e2fsprogs";
  for (const char* p : {"/opt/homebrew/opt/e2fsprogs/sbin/mke2fs", "/usr/local/opt/e2fsprogs/sbin/mke2fs"})
    if (isExecutable(p)) return p;
  return "";
#else
  if (fs == "fat32") { *hint = "dosfstools paketi"; std::string t = findTool("mkfs.fat"); return t.empty() ? findTool("mkfs.vfat") : t; }
  if (fs == "exfat") { *hint = "exfatprogs paketi"; return findTool("mkfs.exfat"); }
  if (fs == "ntfs") { *hint = "ntfs-3g paketi (mkntfs)"; std::string t = findTool("mkntfs"); return t.empty() ? findTool("mkfs.ntfs") : t; }
  *hint = "e2fsprogs paketi";
  return findTool("mke2fs");
#endif
}

std::vector<FsSupport> filesystemSupport() {
  std::vector<FsSupport> v;
  for (auto f : kFs) {
    FsSupport s;
    s.fs = f;
    s.tool = toolFor(f, &s.hint);
    v.push_back(s);
  }
  return v;
}

bool fsAvailable(const std::string& fs) {
  std::string h;
  return !toolFor(normalizeFs(fs), &h).empty();
}

std::string sanitizeLabel(const std::string& fs, const std::string& label) {
  std::string out;
  size_t max = fs == "ntfs" ? 32 : (startsWith(fs, "ext") ? 16 : 11);  // FAT and exFAT: 11
  for (unsigned char c : label) {
    if (fs == "fat32") {
      // FAT: upper-case ASCII, no special characters
      if (c >= 0x80) c = '_';
      if (strchr("\"*+,./:;<=>?[\\]|", c)) c = '_';
      c = (unsigned char)toupper(c);
    } else if (c < 0x20) {
      continue;
    }
    out += (char)c;
    if (out.size() >= max) break;
  }
  out = trim(out);
  return out.empty() ? "USBIX" : out;
}

void formatPartition(const Device& d, int partNo, uint64_t partOffset, const FormatOptions& o, const Reporter& r) {
  std::string fs = normalizeFs(o.fs);
  std::string hint;
  std::string tool = toolFor(fs, &hint);
  if (tool.empty()) throw Error(fs + " biçimlendirme aracı bulunamadı. Kurulum: " + hint);
  std::string label = sanitizeLabel(fs, o.label);
  std::string part = rawPartitionPath(d, partNo);
  std::string hidden = std::to_string(partOffset / 512);
  std::vector<std::string> cmd;
  r.stage("Biçimlendiriliyor (" + fs + ")", 0, 0);
  r.info("Biçimlendiriliyor: " + part + " -> " + fs + " \"" + label + "\"");

  if (fs == "fat32") {
#ifdef __APPLE__
    cmd = {tool, "-F", "32", "-v", label, "-o", hidden};
    if (o.clusterSize) cmd.insert(cmd.end(), {"-c", std::to_string(o.clusterSize / 512)});
#else
    cmd = {tool, "-F", "32", "-n", label, "-h", hidden, "-I"};
    if (o.clusterSize) cmd.insert(cmd.end(), {"-s", std::to_string(o.clusterSize / 512)});
#endif
  } else if (fs == "exfat") {
#ifdef __APPLE__
    cmd = {tool, "-v", label};
    if (o.clusterSize) cmd.insert(cmd.end(), {"-b", std::to_string(o.clusterSize)});
#else
    std::string ver;
    runCommand({tool, "-V"}, &ver);
    bool progs = ver.find("exfatprogs") != std::string::npos;
    cmd = {tool, progs ? "-L" : "-n", label};
    if (o.clusterSize) cmd.insert(cmd.end(), {progs ? "-c" : "-s", progs ? std::to_string(o.clusterSize) : std::to_string(o.clusterSize / 512)});
#endif
  } else if (fs == "ntfs") {
    cmd = {tool, "-Q", "-F", "-L", label, "-p", hidden, "-H", "255", "-S", "63"};
    if (o.clusterSize) cmd.insert(cmd.end(), {"-c", std::to_string(o.clusterSize)});
  } else {
    cmd = {tool, "-t", fs, "-F", "-L", label};
    if (o.clusterSize) cmd.insert(cmd.end(), {"-b", std::to_string(o.clusterSize)});
  }
  cmd.push_back(part);
  std::string out = runChecked(cmd);
  r.info(trim(out));
}

}  // namespace usbix
