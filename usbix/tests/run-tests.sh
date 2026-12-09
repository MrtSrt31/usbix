#!/usr/bin/env bash
# Usbix end-to-end tests on a throw-away block device.
#   macOS: a RAM disk (hdiutil ram://), owned by the current user - no root needed.
#   Linux: a loop device with partition scanning - needs sudo.
# Usage: tests/run-tests.sh path/to/usbix-cli
set -uo pipefail

CLI="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"
HERE="$(cd "$(dirname "$0")" && pwd)"
RES="$HERE/../../res"
OS="$(uname -s)"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/usbix-test.XXXXXX")"
PASS=0; FAIL=0; FAILED=()
DEV=""; LOOPFILE=""

log()  { printf '\n\033[1;34m== %s\033[0m\n' "$*"; }
ok()   { PASS=$((PASS+1)); printf '  \033[32mPASS\033[0m %s\n' "$*"; }
bad()  { FAIL=$((FAIL+1)); FAILED+=("$*"); printf '  \033[31mFAIL\033[0m %s\n' "$*"; }
check(){ local name="$1"; shift; if "$@" >"$WORK/last.log" 2>&1; then ok "$name"; else bad "$name"; sed 's/^/    | /' "$WORK/last.log" | tail -25; fi; }

if [ "$OS" = "Linux" ]; then SUDO="sudo env USBIX_RES=$RES ${USBIX_TEST_SPLIT_MB:+USBIX_TEST_SPLIT_MB=$USBIX_TEST_SPLIT_MB}"; else SUDO="env USBIX_RES=$RES"; fi
run()  { $SUDO "$CLI" "$@" --allow-virtual --yes --no-eject; }
run_split() { if [ "$OS" = "Linux" ]; then sudo env USBIX_RES="$RES" USBIX_TEST_SPLIT_MB=10 "$CLI" "$@" --allow-virtual --yes --no-eject; else USBIX_RES="$RES" USBIX_TEST_SPLIT_MB=10 "$CLI" "$@" --allow-virtual --yes --no-eject; fi; }

part() { # partition node N
  if [ "$OS" = "Darwin" ]; then echo "${DEV}s$1"; else echo "${DEV}p$1"; fi
}
sha() { if command -v sha256sum >/dev/null; then sha256sum "$@"; else shasum -a 256 "$@"; fi; }
fsize() { if [ "$OS" = "Darwin" ]; then stat -f%z "$1"; else stat -c%s "$1"; fi; }
devread() { $([ "$OS" = Linux ] && echo sudo) dd if="$DEV" bs=512 skip="$1" count="$2" 2>/dev/null; }

MNT="$WORK/mnt"; mkdir -p "$MNT"
mount_p() { # mount partition N read-only-ish at $MNT
  if [ "$OS" = "Darwin" ]; then diskutil mount -mountPoint "$MNT" "$(part "$1")" >/dev/null
  else sudo mount "$(part "$1")" "$MNT"; fi
}
umount_p() { if [ "$OS" = "Darwin" ]; then diskutil unmount "$MNT" >/dev/null 2>&1 || diskutil unmount force "$MNT" >/dev/null; else sudo umount "$MNT"; fi; }

cleanup() {
  mountpoint -q "$MNT" 2>/dev/null && umount_p
  if [ "$OS" = "Darwin" ]; then [ -n "$DEV" ] && hdiutil detach "$DEV" >/dev/null 2>&1
  else [ -n "$DEV" ] && sudo losetup -d "$DEV"; fi
  rm -rf "$WORK"
}
trap cleanup EXIT

# ---------------------------------------------------------------- device
log "Test aygıtı"
if [ "$OS" = "Darwin" ]; then
  DEV=$(hdiutil attach -nomount ram://524288 | awk '{print $1}')   # 256 MiB
else
  LOOPFILE="$WORK/disk.img"; truncate -s 256M "$LOOPFILE"
  DEV=$(sudo losetup -fP --show "$LOOPFILE")
fi
echo "  aygıt: $DEV"
[ -n "$DEV" ] || { echo "aygıt oluşturulamadı"; exit 1; }
ID=$(basename "$DEV")
export OS DEV MNT CLI
export -f part sha devread mount_p umount_p

# ---------------------------------------------------------------- fixtures
log "Test ISO'ları"
mkdir -p "$WORK/win/efi/boot" "$WORK/win/sources" "$WORK/win/boot" "$WORK/cap" "$WORK/lin/EFI/BOOT" "$WORK/lin/boot/grub/i386-pc" "$WORK/lin/isolinux"
for i in 1 2 3 4; do head -c 6000000 /dev/urandom > "$WORK/cap/blob$i.bin"; done
wimlib-imagex capture "$WORK/cap" "$WORK/win/sources/install.wim" Test --compress=none >/dev/null 2>&1
printf BOOTMGR > "$WORK/win/bootmgr"; printf EFI > "$WORK/win/efi/boot/bootx64.efi"; printf WIM > "$WORK/win/sources/boot.wim"; echo bcd > "$WORK/win/boot/bcd"
printf EFI > "$WORK/lin/EFI/BOOT/BOOTX64.EFI"; echo 'menuentry x {}' > "$WORK/lin/boot/grub/grub.cfg"; echo mod > "$WORK/lin/boot/grub/i386-pc/normal.mod"
echo 'default x' > "$WORK/lin/isolinux/isolinux.cfg"; head -c 3000000 /dev/urandom > "$WORK/lin/vmlinuz"
if [ "$OS" = "Darwin" ]; then
  hdiutil makehybrid -quiet -o "$WORK/win.iso" "$WORK/win" -iso -joliet -udf -udf-volume-name CCCOMA_X64FRE -default-volume-name CCCOMA_X64FRE
  hdiutil makehybrid -quiet -o "$WORK/lin.iso" "$WORK/lin" -iso -joliet -default-volume-name TESTLINUX
else
  xorriso -as mkisofs -quiet -iso-level 3 -J -R -V CCCOMA_X64FRE -o "$WORK/win.iso" "$WORK/win"
  xorriso -as mkisofs -quiet -iso-level 3 -J -R -V TESTLINUX -o "$WORK/lin.iso" "$WORK/lin"
fi
# Make lin.iso ISOHybrid-like: an MBR with one partition entry in the system area
python3 - "$WORK/lin.iso" <<'EOF'
import struct, sys
with open(sys.argv[1], 'r+b') as f:
    f.seek(446); f.write(bytes([0x80,0,1,0,0x17,0xfe,0xff,0xff]) + struct.pack('<II', 0, 6000))
    f.seek(510); f.write(b'\x55\xaa')
EOF
ls -la "$WORK"/*.iso

# ---------------------------------------------------------------- tests
log "Listeleme ve analiz"
check "list --all aygıtı gösteriyor"  bash -c "'$CLI' list --all --json | grep -q '\"id\":\"$ID\"'"
check "list (varsayılan) sanal aygıtı gizliyor" bash -c "! '$CLI' list --json | grep -q '\"id\":\"$ID\"'"
check "korumasız yazma reddediliyor" bash -c "! $SUDO '$CLI' format $DEV --yes 2>&1 | grep -q Tamamlandı"
check "info: Windows ISO" bash -c "'$CLI' info '$WORK/win.iso' --json | grep -q '\"windows\":true.*\"bootloader\":\"bootmgr\"'"
check "info: Linux ISO -> DD" bash -c "'$CLI' info '$WORK/lin.iso' --json | grep -q '\"dd\":true'"
head -c 1048576 /dev/urandom > "$WORK/h.bin"
check "hash sha256" bash -c "[ \"\$('$CLI' hash '$WORK/h.bin' | cut -d' ' -f1)\" = \"\$(sha '$WORK/h.bin' | cut -d' ' -f1)\" ]"

log "DD yazma"
head -c 40000000 /dev/urandom > "$WORK/img.bin"; gzip -kf "$WORK/img.bin"; xz -kf -T0 "$WORK/img.bin" 2>/dev/null || true
for img in img.bin img.bin.gz img.bin.xz; do
  [ -f "$WORK/$img" ] || continue
  check "write $img + doğrulama" run write "$WORK/$img" "$DEV"
  check "write $img: içerik birebir" bash -c "[ \"\$(devread 0 78125 | sha | cut -c1-64)\" = \"\$(sha '$WORK/img.bin' | cut -c1-64)\" ]"
done

log "Biçimlendirme"
check "format fat32/mbr" run format "$DEV" --fs fat32 --scheme mbr --label TESTFAT
check "fat32 bağlanıyor ve yazılabilir" bash -c "$(declare -f mount_p umount_p part); OS=$OS DEV=$DEV MNT=$MNT; mount_p 1 && $([ "$OS" = Linux ] && echo sudo) sh -c 'echo merhaba > $MNT/t.txt' && umount_p"
check "format exfat/gpt" run format "$DEV" --fs exfat --scheme gpt --label TESTEX
if "$CLI" fs | grep -qE '^ntfs +/'; then check "format ntfs/mbr" run format "$DEV" --fs ntfs --scheme mbr --label TESTNTFS; else echo "  atlandı: ntfs aracı yok"; fi
if "$CLI" fs | grep -qE '^ext4 +/'; then check "format ext4/gpt" run format "$DEV" --fs ext4 --scheme gpt --label TESTEXT; else echo "  atlandı: ext4 aracı yok"; fi
check "badblocks 1 geçiş" run badblocks "$DEV" --passes 1

log "Windows ISO -> USB (FAT32, WIM bölme, unattend)"
check "iso win.iso" run_split iso "$WORK/win.iso" "$DEV" --win-bypass-hw --win-no-online --win-user Test --win-no-telemetry --win-no-bitlocker
check "Rufus MBR (AKEO)" bash -c "devread 0 1 | head -c 4 | grep -q AKEO"
check "BOOTMGR PBR (FAT32 + hidden=2048)" bash -c "devread 2048 1 | od -An -tx1 -j28 -N4 | tr -d ' \n' | grep -q 00080000"
if mount_p 1; then
  check "swm parçaları"      bash -c "ls '$MNT/sources/' | grep -c 'install.*swm' | grep -qv '^[01]$'"
  check "install.wim kopyalanmadı" bash -c "[ ! -e '$MNT/sources/install.wim' ]"
  check "split WIM doğrulama" bash -c "cd '$MNT/sources' && wimlib-imagex verify install.swm --ref='install*.swm'"
  check "autounattend.xml geçerli" xmllint --noout "$MNT/autounattend.xml"
  check "bootmgr + efi kopyalandı" test -f "$MNT/bootmgr" -a -f "$MNT/efi/boot/bootx64.efi"
  umount_p
else bad "win USB bağlanamadı"; fi

if "$CLI" fs | grep -qE '^ntfs +/'; then
  log "Windows ISO -> USB (NTFS + UEFI:NTFS)"
  check "iso win.iso --fs ntfs" run iso "$WORK/win.iso" "$DEV" --fs ntfs
  check "NTFS PBR" bash -c "devread 2048 1 | head -c 11 | tail -c 8 | grep -q NTFS"
  check "UEFI:NTFS bölümü birebir" bash -c "cmp <($([ "$OS" = Linux ] && echo sudo) dd if=$(part 2) bs=1048576 count=1 2>/dev/null) '$RES/uefi/uefi-ntfs.img'"
fi

log "Linux ISO -> USB"
check "iso lin.iso (DD)" run iso "$WORK/lin.iso" "$DEV"
check "DD birebir" bash -c "cmp -n $(fsize "$WORK/lin.iso") '$WORK/lin.iso' <(devread 0 $(( ($(fsize "$WORK/lin.iso") + 511) / 512 )))"
check "iso lin.iso extract bios+uefi (GRUB2)" run iso "$WORK/lin.iso" "$DEV" --mode extract --target bios+uefi
check "GRUB2 core.img yerinde" bash -c "cmp -n $(fsize "$RES/grub2/core.img") '$RES/grub2/core.img' <(devread 1 100)"
check "iso lin.iso extract uefi (GPT)" run iso "$WORK/lin.iso" "$DEV" --mode extract --target uefi
check "GPT imzası" bash -c "devread 1 1 | head -c 8 | grep -q 'EFI PART'"
if mount_p 1; then
  check "Linux dosyaları kopyalandı" test -f "$MNT/vmlinuz" -a -f "$MNT/boot/grub/grub.cfg"
  check "vmlinuz içeriği doğru" cmp "$MNT/vmlinuz" "$WORK/lin/vmlinuz"
  umount_p
else bad "lin USB bağlanamadı"; fi

# ---------------------------------------------------------------- summary
printf '\n\033[1m%d geçti, %d başarısız\033[0m\n' "$PASS" "$FAIL"
for f in "${FAILED[@]+"${FAILED[@]}"}"; do echo "  - $f"; done
[ "$FAIL" -eq 0 ]
