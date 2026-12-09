// Usbix CLI - bootable USB creator for macOS and Linux
// Copyright (C) 2026 Usbix contributors. Derived from Rufus (C) Pete Batard. GPLv3.
//
// The GUI runs this tool (elevated) with --json and reads one JSON event per line:
//   {"event":"progress","stage":"...","done":N,"total":N}
//   {"event":"log","message":"..."}
//   {"event":"result", ...}   {"event":"error","message":"..."}
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <map>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

#include "badblocks.h"
#include "hash.h"
#include "imagewriter.h"
#include "job.h"

using namespace usbix;

static std::atomic<bool> g_cancel{false};
static bool g_json = false;

static std::string js(const std::string& s) {
  std::string o = "\"";
  for (unsigned char c : s) {
    switch (c) {
      case '"': o += "\\\""; break;
      case '\\': o += "\\\\"; break;
      case '\n': o += "\\n"; break;
      case '\r': o += "\\r"; break;
      case '\t': o += "\\t"; break;
      default:
        if (c < 0x20) { char b[8]; snprintf(b, sizeof b, "\\u%04x", c); o += b; }
        else o += (char)c;
    }
  }
  return o + "\"";
}

static void emit(const std::string& line) {
  fputs(line.c_str(), stdout);
  fputc('\n', stdout);
  fflush(stdout);
}

struct Args {
  std::string cmd;
  std::vector<std::string> pos;
  std::map<std::string, std::string> opt;
  bool has(const std::string& k) const { return opt.count(k) > 0; }
  std::string get(const std::string& k, const std::string& def = "") const {
    auto it = opt.find(k);
    return it == opt.end() ? def : it->second;
  }
};

static const char* kFlags[] = {"--json", "--yes", "--all", "--allow-virtual", "--allow-internal", "--no-verify",
                               "--no-eject", "--win-bypass-hw", "--win-no-online", "--win-no-telemetry",
                               "--win-no-bitlocker", "--help", "-h", "-y"};

static Args parse(int argc, char** argv) {
  Args a;
  for (int i = 1; i < argc; i++) {
    std::string s = argv[i];
    if (startsWith(s, "-")) {
      bool flag = false;
      for (auto f : kFlags) if (s == f) flag = true;
      size_t eq = s.find('=');
      if (flag) a.opt[s] = "1";
      else if (eq != std::string::npos) a.opt[s.substr(0, eq)] = s.substr(eq + 1);
      else if (i + 1 < argc) a.opt[s] = argv[++i];
      else throw Error("Değer eksik: " + s);
    } else if (a.cmd.empty()) {
      a.cmd = s;
    } else {
      a.pos.push_back(s);
    }
  }
  if (a.has("-y")) a.opt["--yes"] = "1";
  if (a.has("-h")) a.opt["--help"] = "1";
  return a;
}

static void usage() {
  printf(
      "Usbix %s - macOS ve Linux için önyüklenebilir USB oluşturucu (Rufus tabanlı)\n\n"
      "Kullanım: usbix-cli <komut> [seçenekler]\n\n"
      "Komutlar:\n"
      "  list [--all]                       USB/çıkarılabilir sürücüleri listeler\n"
      "  info <imaj>                        ISO/IMG analizi ve yazma planı\n"
      "  hash <dosya> [--algo sha256]       md5 | sha1 | sha256 | sha512\n"
      "  write <imaj> <aygıt>               İmajı birebir (DD) yazar; .gz .xz .bz2 .zst .zip desteklenir\n"
      "  iso <iso> <aygıt>                  Önyüklenebilir USB oluşturur (Windows / Linux)\n"
      "  format <aygıt>                     Bölümler ve biçimlendirir\n"
      "  badblocks <aygıt> [--passes 1-4]   Hatalı blok / sahte kapasite testi (veriyi siler)\n"
      "  fs                                 Kullanılabilir dosya sistemleri\n\n"
      "iso seçenekleri:\n"
      "  --mode auto|extract|dd   --scheme mbr|gpt   --target auto|uefi|bios+uefi\n"
      "  --fs fat32|ntfs|exfat    --label AD         --no-verify  --no-eject\n"
      "  Windows: --win-bypass-hw (TPM/SecureBoot/RAM)  --win-no-online (Microsoft hesabı yok)\n"
      "           --win-user AD (yerel hesap)  --win-no-telemetry  --win-no-bitlocker\n"
      "format seçenekleri:\n"
      "  --fs fat32|exfat|ntfs|ext2|ext3|ext4  --scheme mbr|gpt  --label AD  --cluster BAYT  --badblocks N\n"
      "Genel:\n"
      "  --yes        onay sormadan çalıştır      --json   makine-okur çıktı\n"
      "  --allow-virtual   disk imajı/loop aygıtlarına yazmaya izin ver (test)\n"
      "  --allow-internal  dahili disklere yazmaya izin ver (TEHLİKELİ)\n",
      USBIX_VERSION);
}

// ---------------------------------------------------------------------------

struct TextProgress {
  std::string lastStage;
  std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now(), last;
  uint64_t startDone = 0;
  void operator()(const std::string& stage, uint64_t done, uint64_t total) {
    auto now = std::chrono::steady_clock::now();
    if (stage != lastStage) {
      if (!lastStage.empty()) fputc('\n', stderr);
      lastStage = stage;
      start = now;
      startDone = done;
    } else if (now - last < std::chrono::milliseconds(200) && done != total) {
      return;
    }
    last = now;
    if (total > 1) {
      double secs = std::chrono::duration<double>(now - start).count();
      double rate = secs > 0.5 ? (double)(done - startDone) / secs : 0;
      fprintf(stderr, "\r%-36s %5.1f%%  %s / %s  %s/s   ", stage.c_str(), 100.0 * (double)done / (double)total,
              humanSize(done).c_str(), humanSize(total).c_str(), humanSize((uint64_t)rate).c_str());
    } else {
      fprintf(stderr, "\r%-36s", stage.c_str());
    }
    fflush(stderr);
  }
};

static Reporter makeReporter() {
  Reporter r;
  r.cancel = &g_cancel;
  if (g_json) {
    auto last = std::make_shared<std::chrono::steady_clock::time_point>();
    auto lastStage = std::make_shared<std::string>();
    r.progress = [last, lastStage](const std::string& s, uint64_t d, uint64_t t) {
      auto now = std::chrono::steady_clock::now();
      if (s == *lastStage && now - *last < std::chrono::milliseconds(100) && d != t) return;
      *last = now;
      *lastStage = s;
      emit("{\"event\":\"progress\",\"stage\":" + js(s) + ",\"done\":" + std::to_string(d) +
           ",\"total\":" + std::to_string(t) + "}");
    };
    r.log = [](const std::string& m) { emit("{\"event\":\"log\",\"message\":" + js(m) + "}"); };
  } else {
    auto tp = std::make_shared<TextProgress>();
    r.progress = [tp](const std::string& s, uint64_t d, uint64_t t) { (*tp)(s, d, t); };
    r.log = [tp](const std::string& m) {
      if (!tp->lastStage.empty()) { fputc('\n', stderr); tp->lastStage.clear(); }
      fprintf(stderr, "• %s\n", m.c_str());
    };
  }
  return r;
}

static std::string deviceJson(const Device& d) {
  std::string mps = "[";
  for (size_t i = 0; i < d.mountpoints.size(); i++) mps += (i ? "," : "") + js(d.mountpoints[i]);
  mps += "]";
  return "{\"id\":" + js(d.id) + ",\"path\":" + js(d.path) + ",\"vendor\":" + js(d.vendor) +
         ",\"model\":" + js(d.model) + ",\"bus\":" + js(d.bus) + ",\"size\":" + std::to_string(d.size) +
         ",\"blockSize\":" + std::to_string(d.blockSize) + ",\"removable\":" + (d.removable ? "true" : "false") +
         ",\"usb\":" + (d.usb ? "true" : "false") + ",\"internal\":" + (d.internal ? "true" : "false") +
         ",\"virtual\":" + (d.virt ? "true" : "false") + ",\"system\":" + (d.system ? "true" : "false") +
         ",\"name\":" + js(d.displayName()) + ",\"mountpoints\":" + mps + "}";
}

static WritePolicy policyFrom(const Args& a) {
  WritePolicy p;
  p.allowVirtual = a.has("--allow-virtual");
  p.allowInternal = a.has("--allow-internal");
  return p;
}

static Device targetDevice(const Args& a, size_t idx) {
  if (a.pos.size() <= idx) throw Error("Hedef aygıt belirtilmedi (ör. /dev/disk4 veya /dev/sdb)");
  Device d = findDevice(a.pos[idx]);
  checkWritable(d, policyFrom(a));
  return d;
}

static void confirm(const Args& a, const Device& d, const std::string& what) {
  if (a.has("--yes")) return;
  if (g_json) throw Error("--json modunda --yes gerekli");
  fprintf(stderr, "\nUYARI: %s\n  Hedef: %s %s\n  Bu sürücüdeki TÜM VERİLER SİLİNECEK.\n", what.c_str(),
          d.path.c_str(), d.displayName().c_str());
  for (auto& m : d.mountpoints) fprintf(stderr, "  Bağlı birim: %s\n", m.c_str());
  fprintf(stderr, "Devam etmek için EVET yazın: ");
  std::string line;
  std::getline(std::cin, line);
  if (trim(line) != "EVET" && trim(line) != "YES") throw Error("İptal edildi");
}

static void needRoot() {
#ifdef __linux__
  if (!isRoot()) throw Error("Bu işlem için root gerekli (sudo usbix-cli ...)");
#endif
}

// ---------------------------------------------------------------------------

static int cmdList(const Args& a) {
  auto devs = listDevices(a.has("--all"));
  if (g_json) {
    std::string s = "{\"event\":\"result\",\"devices\":[";
    for (size_t i = 0; i < devs.size(); i++) s += (i ? "," : "") + deviceJson(devs[i]);
    emit(s + "]}");
    return 0;
  }
  if (devs.empty()) {
    printf("USB/çıkarılabilir sürücü bulunamadı. (Tümü için: usbix-cli list --all)\n");
    return 0;
  }
  printf("%-14s %-10s %-10s %s\n", "AYGIT", "BOYUT", "VERİYOLU", "AD");
  for (auto& d : devs) {
    std::string flags;
    if (d.system) flags += " [SİSTEM]";
    else if (d.internal) flags += " [dahili]";
    if (d.virt) flags += " [sanal]";
    printf("%-14s %-10s %-10s %s%s\n", d.path.c_str(), humanSize(d.size).c_str(), d.bus.c_str(),
           trim(d.vendor + " " + d.model).c_str(), flags.c_str());
  }
  return 0;
}

static int cmdHash(const Args& a) {
  if (a.pos.empty()) throw Error("Dosya belirtilmedi");
  HashAlgo algo = parseHashAlgo(a.get("--algo", "sha256"));
  Reporter r = makeReporter();
  std::string h = hashFile(a.pos[0], algo, r);
  if (g_json) emit("{\"event\":\"result\",\"algo\":" + js(hashAlgoName(algo)) + ",\"hash\":" + js(h) + "}");
  else { fprintf(stderr, "\n"); printf("%s  %s\n", h.c_str(), a.pos[0].c_str()); }
  return 0;
}

static IsoJob isoJobFrom(const Args& a) {
  IsoJob j;
  j.image = a.pos.at(0);
  std::string mode = lower(a.get("--mode", "auto"));
  j.mode = mode == "dd" ? IsoMode::DD : mode == "extract" ? IsoMode::Extract : IsoMode::Auto;
  if (mode != "dd" && mode != "extract" && mode != "auto") throw Error("--mode: auto, extract veya dd");
  if (a.has("--scheme")) { j.scheme = parseScheme(a.get("--scheme")); j.schemeSet = true; }
  std::string t = lower(a.get("--target", "auto"));
  j.target = t == "uefi" ? Target::UEFI : (t == "bios+uefi" || t == "bios") ? Target::BIOSUEFI : Target::Auto;
  j.fs = a.get("--fs");
  j.label = a.get("--label");
  j.win.bypassHardware = a.has("--win-bypass-hw");
  j.win.bypassOnlineAccount = a.has("--win-no-online");
  j.win.localAccount = a.get("--win-user");
  j.win.noDataCollection = a.has("--win-no-telemetry");
  j.win.noBitlocker = a.has("--win-no-bitlocker");
  j.policy = policyFrom(a);
  j.verify = !a.has("--no-verify");
  j.eject = !a.has("--no-eject");
  return j;
}

static std::string planJson(const IsoPlan& p) {
  const IsoReport& r = p.report;
  std::string notes = "[";
  for (size_t i = 0; i < p.notes.size(); i++) notes += (i ? "," : "") + js(p.notes[i]);
  notes += "]";
  return "{\"label\":" + js(r.label) + ",\"udf\":" + (r.udf ? "true" : "false") +
         ",\"totalSize\":" + std::to_string(r.totalSize) + ",\"fileCount\":" + std::to_string(r.fileCount) +
         ",\"largestPath\":" + js(r.largestPath) + ",\"largestSize\":" + std::to_string(r.largestSize) +
         ",\"isoHybrid\":" + (r.isoHybrid ? "true" : "false") + ",\"windows\":" + (r.isWindows ? "true" : "false") +
         ",\"bootmgr\":" + (r.hasBootmgr ? "true" : "false") + ",\"efi\":" + (r.hasEfi ? "true" : "false") +
         ",\"efiArch\":" + js(r.efiArch) + ",\"grub2\":" + (r.hasGrub2 ? "true" : "false") +
         ",\"syslinux\":" + (r.hasSyslinux ? "true" : "false") + ",\"dd\":" + (p.dd ? "true" : "false") +
         ",\"scheme\":" + js(schemeName(p.scheme)) + ",\"bios\":" + (p.bios ? "true" : "false") +
         ",\"fs\":" + js(p.fs) + ",\"splitWim\":" + (p.splitWim ? "true" : "false") +
         ",\"uefiNtfs\":" + (p.uefiNtfs ? "true" : "false") + ",\"bootloader\":" + js(p.bootloader) +
         ",\"notes\":" + notes + "}";
}

static int cmdInfo(const Args& a) {
  if (a.pos.empty()) throw Error("İmaj belirtilmedi");
  Reporter r = makeReporter();
  ImageInfo ii = inspectImage(a.pos[0]);
  bool iso = ii.isIso9660 || endsWith(lower(a.pos[0]), ".iso");
  if (!iso || ii.compression != "none") {
    if (g_json)
      emit("{\"event\":\"result\",\"kind\":\"image\",\"compression\":" + js(ii.compression) +
           ",\"fileSize\":" + std::to_string(ii.fileSize) + ",\"dataSize\":" + std::to_string(ii.dataSize) +
           ",\"bootable\":" + (ii.isoHybrid ? "true" : "false") + "}");
    else
      printf("Disk imajı: %s, sıkıştırma: %s, veri: %s\nDD modunda yazılır: usbix-cli write <imaj> <aygıt>\n",
             humanSize(ii.fileSize).c_str(), ii.compression.c_str(),
             ii.dataSize ? humanSize(ii.dataSize).c_str() : "bilinmiyor (sıkıştırılmış)");
    return 0;
  }
  IsoJob j = isoJobFrom(a);
  IsoPlan p = planIso(j, r);
  if (g_json) { emit("{\"event\":\"result\",\"kind\":\"iso\",\"plan\":" + planJson(p) + "}"); return 0; }
  const IsoReport& rep = p.report;
  fprintf(stderr, "\n");
  printf("Etiket       : %s (%s)\n", rep.label.c_str(), rep.udf ? "UDF" : "ISO9660");
  printf("İçerik       : %llu dosya, %s\n", (unsigned long long)rep.fileCount, humanSize(rep.totalSize).c_str());
  printf("En büyük     : %s (%s)\n", rep.largestPath.c_str(), humanSize(rep.largestSize).c_str());
  printf("Tür          : %s%s\n", rep.isWindows ? "Windows kurulumu" : "Linux/diğer",
         rep.isoHybrid ? ", ISOHybrid" : "");
  printf("Önyükleyici  : %s%s%s%s\n", rep.hasEfi ? ("EFI(" + rep.efiArch + ") ").c_str() : "",
         rep.hasBootmgr ? "bootmgr " : "", rep.hasGrub2 ? "GRUB2 " : "", rep.hasSyslinux ? "syslinux" : "");
  printf("\nPlan         : %s\n", p.dd ? "DD (birebir yazma)" : "Dosyaları çıkar");
  if (!p.dd) {
    printf("Bölümleme    : %s, %s\n", schemeName(p.scheme), p.bios ? "BIOS + UEFI" : "yalnızca UEFI");
    printf("Dosya sistemi: %s%s%s\n", p.fs.c_str(), p.splitWim ? ", install.wim bölünecek" : "",
           p.uefiNtfs ? ", + UEFI:NTFS" : "");
  }
  for (auto& n : p.notes) printf("Not: %s\n", n.c_str());
  return 0;
}

static int cmdWrite(const Args& a) {
  if (a.pos.size() < 2) throw Error("Kullanım: write <imaj> <aygıt>");
  needRoot();
  Device d = targetDevice(a, 1);
  confirm(a, d, a.pos[0] + " birebir yazılacak");
  Reporter r = makeReporter();
  WriteOptions o;
  o.verify = !a.has("--no-verify");
  o.policy = policyFrom(a);
  std::string sum = writeImage(a.pos[0], d, o, r);
  if (!a.has("--no-eject")) ejectDevice(d, r);
  if (g_json) emit("{\"event\":\"result\",\"sha256\":" + js(sum) + "}");
  else fprintf(stderr, "\nTamamlandı. SHA256 %s\n", sum.c_str());
  return 0;
}

static int cmdIso(const Args& a) {
  if (a.pos.size() < 2) throw Error("Kullanım: iso <iso> <aygıt>");
  needRoot();
  Device d = targetDevice(a, 1);
  IsoJob j = isoJobFrom(a);
  confirm(a, d, a.pos[0] + " ile önyüklenebilir USB oluşturulacak");
  Reporter r = makeReporter();
  runIso(d, j, r);
  if (g_json) emit("{\"event\":\"result\",\"ok\":true}");
  else fprintf(stderr, "\nTamamlandı. USB hazır.\n");
  return 0;
}

static int cmdFormat(const Args& a) {
  needRoot();
  Device d = targetDevice(a, 0);
  FormatJob j;
  j.scheme = parseScheme(a.get("--scheme", "mbr"));
  j.fs.fs = a.get("--fs", "fat32");
  j.fs.label = a.get("--label", "USBIX");
  j.fs.clusterSize = (uint32_t)std::stoul(a.get("--cluster", "0"));
  j.badBlockPasses = std::stoi(a.get("--badblocks", "0"));
  j.policy = policyFrom(a);
  confirm(a, d, "Sürücü " + normalizeFs(j.fs.fs) + " olarak biçimlendirilecek");
  Reporter r = makeReporter();
  runFormat(d, j, r);
  if (g_json) emit("{\"event\":\"result\",\"ok\":true}");
  else fprintf(stderr, "\nTamamlandı.\n");
  return 0;
}

static int cmdBadblocks(const Args& a) {
  needRoot();
  Device d = targetDevice(a, 0);
  int passes = std::stoi(a.get("--passes", "1"));
  confirm(a, d, "Hatalı blok testi (" + std::to_string(passes) + " geçiş) yapılacak");
  Reporter r = makeReporter();
  BadBlocksResult b = checkBadBlocks(d, passes, policyFrom(a), r);
  if (g_json) {
    emit("{\"event\":\"result\",\"badBlocks\":" + std::to_string(b.badBlocks) +
         ",\"fakeCapacity\":" + (b.fakeCapacity ? "true" : "false") + "}");
  } else {
    fprintf(stderr, "\n");
    printf("Hatalı blok: %llu%s\n", (unsigned long long)b.badBlocks,
           b.fakeCapacity ? "  — SAHTE KAPASİTE tespit edildi!" : "");
    for (auto off : b.firstBad) printf("  ofset %llu\n", (unsigned long long)off);
  }
  return b.badBlocks || b.fakeCapacity ? 3 : 0;
}

static int cmdFs(const Args&) {
  auto v = filesystemSupport();
  if (g_json) {
    std::string s = "{\"event\":\"result\",\"filesystems\":[";
    for (size_t i = 0; i < v.size(); i++)
      s += std::string(i ? "," : "") + "{\"fs\":" + js(v[i].fs) + ",\"available\":" + (v[i].tool.empty() ? "false" : "true") +
           ",\"tool\":" + js(v[i].tool) + ",\"hint\":" + js(v[i].hint) + "}";
    emit(s + "]}");
  } else {
    for (auto& f : v) printf("%-6s %s\n", f.fs.c_str(), f.tool.empty() ? ("yok — " + f.hint).c_str() : f.tool.c_str());
  }
  return 0;
}

int main(int argc, char** argv) {
  signal(SIGINT, [](int) { g_cancel = true; });
  signal(SIGTERM, [](int) { g_cancel = true; });
  signal(SIGPIPE, SIG_IGN);
  try {
    Args a = parse(argc, argv);
    g_json = a.has("--json");
    // The GUI cannot signal a root process it started through osascript/pkexec, so it asks
    // for cancellation by creating this file.
    if (a.has("--cancel-file")) {
      std::string cf = a.get("--cancel-file");
      std::thread([cf] {
        while (!g_cancel) {
          if (fileExists(cf)) g_cancel = true;
          std::this_thread::sleep_for(std::chrono::milliseconds(300));
        }
      }).detach();
    }
    if (a.cmd.empty() || a.has("--help") || a.cmd == "help") { usage(); return a.cmd.empty() ? 1 : 0; }
    if (a.cmd == "version" || a.cmd == "--version") { printf("Usbix %s\n", USBIX_VERSION); return 0; }
    if (a.cmd == "list") return cmdList(a);
    if (a.cmd == "hash") return cmdHash(a);
    if (a.cmd == "info") return cmdInfo(a);
    if (a.cmd == "write") return cmdWrite(a);
    if (a.cmd == "iso") return cmdIso(a);
    if (a.cmd == "format") return cmdFormat(a);
    if (a.cmd == "badblocks") return cmdBadblocks(a);
    if (a.cmd == "fs") return cmdFs(a);
    throw Error("Bilinmeyen komut: " + a.cmd + " (usbix-cli --help)");
  } catch (const std::exception& e) {
    if (g_json) emit("{\"event\":\"error\",\"message\":" + js(e.what()) + "}");
    else fprintf(stderr, "\nHATA: %s\n", e.what());
    return 2;
  }
}
