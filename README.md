<p align="center">
  <img src="usbix/assets/usbix-256.png" width="128" alt="Usbix logosu">
</p>

<h1 align="center">Usbix</h1>

<p align="center">
  <b>macOS ve Linux için önyüklenebilir USB oluşturucu</b><br>
  Windows ve Linux ISO'larından, disk imajlarından tek tıkla önyüklenebilir USB bellek hazırlar.
</p>

<p align="center">
  <a href="https://github.com/MrtSrt31/usbix/actions/workflows/usbix.yml"><img src="https://img.shields.io/github/actions/workflow/status/MrtSrt31/usbix/usbix.yml?branch=master&style=flat-square&label=build" alt="Build"></a>
  <img src="https://img.shields.io/badge/platform-macOS%20%7C%20Linux-informational?style=flat-square" alt="Platform">
  <a href="LICENSE.txt"><img src="https://img.shields.io/badge/license-GPLv3-blue.svg?style=flat-square" alt="Lisans"></a>
</p>

<p align="center">
  <img src="usbix/assets/screenshot-macos.png" width="440" alt="Usbix ekran görüntüsü">
</p>

## Özellikler

- **Windows ISO → USB**
  - UEFI ve BIOS ile açılış
  - 4 GB'tan büyük `install.wim` FAT32 için otomatik bölünür, istenirse NTFS + UEFI:NTFS
  - Windows 11 TPM 2.0 / Secure Boot / RAM gereksinimini ve Microsoft hesabı zorunluluğunu kaldırma
  - Yerel hesap oluşturma, veri toplama sorularını reddetme, otomatik BitLocker'ı kapatma
- **Linux ISO → USB**: ISOHybrid imajlar için birebir (DD) yazma; dosya kopyalama modunda UEFI ve GRUB2 ile BIOS
- **Disk imajı yazma**: `.img .iso .gz .xz .bz2 .zst .zip .7z`, yazdıktan sonra geri okuyarak doğrulama
- **Biçimlendirme**: FAT32, exFAT, NTFS, ext2/3/4 · MBR veya GPT · küme boyutu
- **Hatalı blok ve sahte kapasite testi**
- **MD5 / SHA-1 / SHA-256 / SHA-512** özetleri
- **Güvenlik**: işletim sisteminin bulunduğu disk asla yazılmaz; dahili diskler ayrıca açık onay ister

## Kurulum

Hazır paketler her derlemede [Actions](https://github.com/MrtSrt31/usbix/actions/workflows/usbix.yml) sayfasında üretilir:
macOS için `Usbix-macos-arm64.dmg`, Linux için `usbix-linux-x86_64.tar.gz`.

### Kaynaktan derleme

**macOS**

```bash
brew install cmake pkg-config libcdio wimlib libarchive openssl@3 qtbase
# isteğe bağlı: brew install e2fsprogs   (ext4 için)
cmake -S usbix -B usbix/build -DCMAKE_PREFIX_PATH="$(brew --prefix qtbase)"
cmake --build usbix/build -j
open usbix/build/src/gui/Usbix.app
```

**Debian / Ubuntu**

```bash
sudo apt install build-essential cmake pkg-config libcdio-dev libiso9660-dev libudf-dev \
  libarchive-dev libwim-dev ntfs-3g-dev libfuse-dev libssl-dev qt6-base-dev dosfstools exfatprogs ntfs-3g e2fsprogs
cmake -S usbix -B usbix/build
cmake --build usbix/build -j
sudo cmake --install usbix/build
```

## Kullanım

Arayüzde sürücüyü ve imajı seçip **BAŞLAT**'a basın. Usbix yazma işlemi için yönetici yetkisi ister:
macOS'ta sistem parola penceresi, Linux'ta `pkexec` açılır.

Komut satırından:

```bash
usbix-cli list                                   # USB sürücüleri listele
usbix-cli info Win11.iso                         # ISO'yu analiz et, yazma planını göster
sudo usbix-cli iso Win11.iso /dev/disk4 --win-bypass-hw --win-no-online
sudo usbix-cli write ubuntu.iso /dev/sdb         # birebir (DD) yazma
sudo usbix-cli format /dev/sdb --fs exfat --scheme gpt --label VERI
usbix-cli --help                                 # tüm seçenekler
```

## Testler

```bash
usbix/tests/run-tests.sh usbix/build/usbix-cli
```

Testler gerçek bir USB'ye dokunmaz: macOS'ta RAM disk, Linux'ta loop aygıtı üzerinde çalışır. Her push'ta CI iki
platformda da derler ve testleri koşar.

## Bilinen sınırlar

- syslinux kurulumu henüz yok: ISOHybrid olmayan syslinux tabanlı ISO'lar BIOS'ta açılmaz (UEFI çalışır).
- BIOS için GRUB2, GRUB 2.16 `core.img` kullanır; çok farklı GRUB sürümlü ISO'larda BIOS açılışı başarısız olabilir.
- Windows To Go, VHD oluşturma ve kalıcı Linux bölümü yok.
- macOS'ta NTFS biçimlendirme için `mkntfs` gerekir.

## Teşekkür ve lisans

Usbix, Pete Batard'ın [Rufus](https://github.com/pbatard/rufus) projesinden türetilmiştir. MBR/PBR önyükleme
kodları (ms-sys), GRUB2 ve UEFI:NTFS kaynakları Rufus'tan gelir; Rufus'un Windows kaynak kodu da depoda
başvuru olarak durur (`src/`, `res/`). Usbix ayrıca libcdio, wimlib, libarchive, OpenSSL ve Qt kullanır.

Usbix [GNU GPL v3](LICENSE.txt) veya üstü sürümle lisanslanmıştır.
