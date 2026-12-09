// Usbix - file hashing via OpenSSL EVP
// Copyright (C) 2026 Usbix contributors. Derived from Rufus (C) Pete Batard. GPLv3.
#include "hash.h"

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <openssl/evp.h>
#include <unistd.h>
#include <vector>

namespace usbix {

HashAlgo parseHashAlgo(const std::string& n) {
  std::string s = lower(n);
  if (s == "md5") return HashAlgo::MD5;
  if (s == "sha1" || s == "sha-1") return HashAlgo::SHA1;
  if (s == "sha256" || s == "sha-256") return HashAlgo::SHA256;
  if (s == "sha512" || s == "sha-512") return HashAlgo::SHA512;
  throw Error("Bilinmeyen özet algoritması: " + n + " (md5, sha1, sha256, sha512)");
}

const char* hashAlgoName(HashAlgo a) {
  switch (a) {
    case HashAlgo::MD5: return "MD5";
    case HashAlgo::SHA1: return "SHA1";
    case HashAlgo::SHA256: return "SHA256";
    case HashAlgo::SHA512: return "SHA512";
  }
  return "?";
}

struct Hasher::Impl {
  EVP_MD_CTX* ctx = nullptr;
};

Hasher::Hasher(HashAlgo a) : p_(new Impl) {
  const EVP_MD* md = a == HashAlgo::MD5 ? EVP_md5() : a == HashAlgo::SHA1 ? EVP_sha1()
                   : a == HashAlgo::SHA256 ? EVP_sha256() : EVP_sha512();
  p_->ctx = EVP_MD_CTX_new();
  if (!p_->ctx || EVP_DigestInit_ex(p_->ctx, md, nullptr) != 1) throw Error("Özet başlatılamadı");
}

Hasher::~Hasher() { EVP_MD_CTX_free(p_->ctx); }

void Hasher::update(const void* d, size_t n) { EVP_DigestUpdate(p_->ctx, d, n); }

std::string Hasher::hex() {
  unsigned char md[EVP_MAX_MD_SIZE];
  unsigned int n = 0;
  EVP_DigestFinal_ex(p_->ctx, md, &n);
  static const char* h = "0123456789abcdef";
  std::string s;
  for (unsigned i = 0; i < n; i++) { s += h[md[i] >> 4]; s += h[md[i] & 15]; }
  return s;
}

std::string hashFile(const std::string& path, HashAlgo a, const Reporter& r) {
  int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
  if (fd < 0) throw Error("Dosya açılamadı: " + path + ": " + strerror(errno));
  uint64_t total = fileSize(path), done = 0;
  Hasher h(a);
  std::vector<uint8_t> buf(4 << 20);
  std::string stage = std::string(hashAlgoName(a)) + " hesaplanıyor";
  for (;;) {
    r.checkCancel();
    ssize_t n = read(fd, buf.data(), buf.size());
    if (n < 0) {
      if (errno == EINTR) continue;
      close(fd);
      throw Error("Okuma hatası: " + path + ": " + strerror(errno));
    }
    if (n == 0) break;
    h.update(buf.data(), (size_t)n);
    done += (uint64_t)n;
    r.stage(stage, done, total);
  }
  close(fd);
  return h.hex();
}

}  // namespace usbix
