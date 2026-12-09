// Usbix - shared helpers
// Copyright (C) 2026 Usbix contributors. Derived from Rufus (C) Pete Batard. GPLv3.
#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>

namespace usbix {

struct Error : std::runtime_error {
  using std::runtime_error::runtime_error;
};

// Progress / log sink shared by every long-running operation.
struct Reporter {
  std::function<void(const std::string& stage, uint64_t done, uint64_t total)> progress;
  std::function<void(const std::string& msg)> log;
  std::atomic<bool>* cancel = nullptr;

  void stage(const std::string& s, uint64_t done = 0, uint64_t total = 0) const {
    if (progress) progress(s, done, total);
  }
  void info(const std::string& m) const {
    if (log) log(m);
  }
  void checkCancel() const {
    if (cancel && cancel->load()) throw Error("İşlem iptal edildi");
  }
};

std::string humanSize(uint64_t bytes);
std::string trim(const std::string& s);
std::string lower(std::string s);
bool endsWith(const std::string& s, const std::string& suffix);
bool startsWith(const std::string& s, const std::string& prefix);
std::string readTextFile(const std::string& path);
bool fileExists(const std::string& path);
bool isExecutable(const std::string& path);
uint64_t fileSize(const std::string& path);

// Runs argv[0] with argv, without a shell. Returns exit code; stdout+stderr in *out.
int runCommand(const std::vector<std::string>& argv, std::string* out = nullptr);
// Like runCommand but throws Error with output on non-zero exit.
std::string runChecked(const std::vector<std::string>& argv);
// Finds a tool in PATH and a few well-known sbin/brew folders. Empty if missing.
std::string findTool(const std::string& name);

// Full write that retries on EINTR / short writes.
void writeAll(int fd, const void* buf, size_t len, uint64_t offset);
void readAll(int fd, void* buf, size_t len, uint64_t offset);

// Page-aligned buffer suitable for O_DIRECT / raw devices.
struct AlignedBuffer {
  explicit AlignedBuffer(size_t n);
  ~AlignedBuffer();
  AlignedBuffer(const AlignedBuffer&) = delete;
  AlignedBuffer& operator=(const AlignedBuffer&) = delete;
  uint8_t* data() { return p_; }
  size_t size() const { return n_; }
 private:
  uint8_t* p_ = nullptr;
  size_t n_ = 0;
};

}  // namespace usbix
