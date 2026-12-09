# Usbix

macOS ve Linux için önyüklenebilir USB oluşturucu. [Rufus](https://rufus.ie)'tan türetilmiştir (GPLv3).

- Windows ISO → USB: UEFI + BIOS, 4 GB'tan büyük `install.wim` için otomatik bölme (FAT32) veya NTFS + UEFI:NTFS,
  Windows 11 TPM / Secure Boot / RAM ve Microsoft hesabı atlatma, yerel hesap, BitLocker ve veri toplama seçenekleri
- Linux ISO → USB: ISOHybrid için DD modu; dosya kopyalama modunda UEFI ve GRUB2 ile BIOS
- DD imaj yazma: `.img .iso .gz .xz .bz2 .zst .zip .7z`, yazınca doğrulama
- Biçimlendirme: FAT32, exFAT, NTFS, ext2/3/4 · MBR / GPT · hatalı blok ve sahte kapasite testi
- MD5 / SHA-1 / SHA-256 / SHA-512

## Derleme

```bash
# macOS
brew install cmake pkg-config libcdio wimlib libarchive openssl@3 qtbase
# isteğe bağlı: brew install e2fsprogs (ext4), gromgit/fuse/ntfs-3g-mac (NTFS)
cmake -S usbix -B usbix/build -DCMAKE_PREFIX_PATH="$(brew --prefix qtbase)"
cmake --build usbix/build -j
open usbix/build/src/gui/Usbix.app
```

```bash
# Debian / Ubuntu
sudo apt install build-essential cmake pkg-config libcdio-dev libiso9660-dev libudf-dev \
  libarchive-dev libwim-dev libssl-dev qt6-base-dev dosfstools exfatprogs ntfs-3g e2fsprogs
cmake -S usbix -B usbix/build && cmake --build usbix/build -j && sudo cmake --install usbix/build
```

## Komut satırı

```bash
usbix-cli list
usbix-cli info Win11.iso
sudo usbix-cli iso Win11.iso /dev/disk4 --win-bypass-hw --win-no-online
sudo usbix-cli write ubuntu.iso /dev/sdb
sudo usbix-cli format /dev/sdb --fs exfat --scheme gpt --label VERI
```

Sistem diski hiçbir zaman yazılmaz; dahili diskler `--allow-internal`, disk imajları ve loop aygıtları `--allow-virtual` ister.
Arayüz yazma işlemlerinde `usbix-cli`'yi yönetici yetkisiyle çalıştırır (macOS parola penceresi / Linux `pkexec`).

## Testler

`usbix/tests/run-tests.sh usbix/build/usbix-cli` — RAM disk (macOS) veya loop aygıtı (Linux, sudo) üzerinde uçtan uca testler.

## Bilinen sınırlar

- syslinux kurulumu yok: ISOHybrid olmayan syslinux ISO'ları BIOS'ta açılmaz (UEFI çalışır).
- BIOS için GRUB2, Rufus'un GRUB 2.16 `core.img`'sini kullanır; farklı GRUB sürümlü ISO'larda BIOS açılışı başarısız olabilir.
- Windows To Go, VHD oluşturma ve dil/bölge kopyalama yok.

## Lisans

GPLv3 veya üstü. Önyükleme kodları ms-sys (GPLv2+), GRUB2 ve UEFI:NTFS kaynakları Rufus'tan gelir.
