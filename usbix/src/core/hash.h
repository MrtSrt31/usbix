// Usbix - file hashing (MD5 / SHA-1 / SHA-256 / SHA-512)
// Copyright (C) 2026 Usbix contributors. Derived from Rufus (C) Pete Batard. GPLv3.
#pragma once
#include <memory>
#include <string>

#include "util.h"

namespace usbix {

enum class HashAlgo { MD5, SHA1, SHA256, SHA512 };

HashAlgo parseHashAlgo(const std::string& name);  // "md5", "sha1", "sha256", "sha512"
const char* hashAlgoName(HashAlgo a);

class Hasher {
 public:
  explicit Hasher(HashAlgo a);
  ~Hasher();
  Hasher(const Hasher&) = delete;
  Hasher& operator=(const Hasher&) = delete;
  void update(const void* data, size_t len);
  std::string hex();  // finalizes
 private:
  struct Impl;
  std::unique_ptr<Impl> p_;
};

std::string hashFile(const std::string& path, HashAlgo a, const Reporter& r);

}  // namespace usbix
