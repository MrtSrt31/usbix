// Usbix - shared helpers
// Copyright (C) 2026 Usbix contributors. Derived from Rufus (C) Pete Batard. GPLv3.
#include "util.h"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <sstream>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;

namespace usbix {

std::string humanSize(uint64_t b) {
  const char* units[] = {"B", "KB", "MB", "GB", "TB"};
  double v = (double)b;
  int u = 0;
  while (v >= 1000.0 && u < 4) { v /= 1000.0; u++; }
  char buf[32];
  snprintf(buf, sizeof buf, u == 0 ? "%.0f %s" : "%.1f %s", v, units[u]);
  return buf;
}

std::string trim(const std::string& s) {
  size_t a = s.find_first_not_of(" \t\r\n");
  if (a == std::string::npos) return "";
  size_t b = s.find_last_not_of(" \t\r\n");
  return s.substr(a, b - a + 1);
}

std::string lower(std::string s) {
  for (auto& c : s) c = (char)tolower((unsigned char)c);
  return s;
}

bool endsWith(const std::string& s, const std::string& x) {
  return s.size() >= x.size() && s.compare(s.size() - x.size(), x.size(), x) == 0;
}
bool startsWith(const std::string& s, const std::string& x) { return s.rfind(x, 0) == 0; }

std::string readTextFile(const std::string& path) {
  std::ifstream f(path);
  if (!f) return "";
  std::stringstream ss;
  ss << f.rdbuf();
  return ss.str();
}

bool fileExists(const std::string& p) {
  struct stat st;
  return stat(p.c_str(), &st) == 0;
}
bool isExecutable(const std::string& p) { return access(p.c_str(), X_OK) == 0; }

uint64_t fileSize(const std::string& p) {
  struct stat st;
  if (stat(p.c_str(), &st) != 0) throw Error("Dosya okunamadı: " + p + ": " + strerror(errno));
  return (uint64_t)st.st_size;
}

int runCommand(const std::vector<std::string>& argv, std::string* out) {
  if (argv.empty()) return -1;
  int pipefd[2];
  if (pipe(pipefd) != 0) return -1;
  posix_spawn_file_actions_t fa;
  posix_spawn_file_actions_init(&fa);
  posix_spawn_file_actions_adddup2(&fa, pipefd[1], 1);
  posix_spawn_file_actions_adddup2(&fa, pipefd[1], 2);
  posix_spawn_file_actions_addclose(&fa, pipefd[0]);
  std::vector<char*> args;
  for (auto& a : argv) args.push_back(const_cast<char*>(a.c_str()));
  args.push_back(nullptr);
  pid_t pid;
  int rc = posix_spawnp(&pid, args[0], &fa, nullptr, args.data(), environ);
  posix_spawn_file_actions_destroy(&fa);
  close(pipefd[1]);
  std::string buf;
  if (rc == 0) {
    char tmp[4096];
    ssize_t n;
    while ((n = read(pipefd[0], tmp, sizeof tmp)) > 0) buf.append(tmp, (size_t)n);
  }
  close(pipefd[0]);
  if (rc != 0) {
    if (out) *out = std::string("çalıştırılamadı: ") + strerror(rc);
    return -1;
  }
  int status = 0;
  while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
  if (out) *out = buf;
  return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

std::string runChecked(const std::vector<std::string>& argv) {
  std::string out;
  int rc = runCommand(argv, &out);
  if (rc != 0) {
    std::string cmd;
    for (auto& a : argv) cmd += a + " ";
    throw Error("Komut başarısız (" + std::to_string(rc) + "): " + trim(cmd) + "\n" + trim(out));
  }
  return out;
}

std::string findTool(const std::string& name) {
  // System and package-manager locations first: a random tool earlier in PATH (e.g. an
  // Android SDK mke2fs) must not win over the real one.
  std::vector<std::string> dirs = {"/usr/sbin", "/sbin", "/usr/bin", "/bin",
                                   "/opt/homebrew/opt/e2fsprogs/sbin", "/opt/homebrew/sbin", "/opt/homebrew/bin",
                                   "/usr/local/opt/e2fsprogs/sbin", "/usr/local/sbin", "/usr/local/bin"};
  if (const char* p = getenv("PATH")) {
    std::stringstream ss(p);
    std::string d;
    while (std::getline(ss, d, ':')) if (!d.empty()) dirs.push_back(d);
  }
  for (auto& d : dirs) {
    std::string p = d + "/" + name;
    if (isExecutable(p)) return p;
  }
  return "";
}

void writeAll(int fd, const void* buf, size_t len, uint64_t off) {
  const uint8_t* p = (const uint8_t*)buf;
  while (len > 0) {
    ssize_t n = pwrite(fd, p, len, (off_t)off);
    if (n < 0) {
      if (errno == EINTR) continue;
      throw Error(std::string("Yazma hatası (offset ") + std::to_string(off) + "): " + strerror(errno));
    }
    p += n; len -= (size_t)n; off += (uint64_t)n;
  }
}

void readAll(int fd, void* buf, size_t len, uint64_t off) {
  uint8_t* p = (uint8_t*)buf;
  while (len > 0) {
    ssize_t n = pread(fd, p, len, (off_t)off);
    if (n < 0) {
      if (errno == EINTR) continue;
      throw Error(std::string("Okuma hatası (offset ") + std::to_string(off) + "): " + strerror(errno));
    }
    if (n == 0) throw Error("Beklenmeyen dosya sonu (offset " + std::to_string(off) + ")");
    p += n; len -= (size_t)n; off += (uint64_t)n;
  }
}

AlignedBuffer::AlignedBuffer(size_t n) : n_(n) {
  void* p = nullptr;
  if (posix_memalign(&p, 4096, n) != 0) throw Error("Bellek ayrılamadı");
  memset(p, 0, n);
  p_ = (uint8_t*)p;
}
AlignedBuffer::~AlignedBuffer() { free(p_); }

}  // namespace usbix
