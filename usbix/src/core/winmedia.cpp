// Usbix - Windows installation media helpers (WIM split, unattend.xml)
// Copyright (C) 2026 Usbix contributors. Derived from Rufus (C) Pete Batard. GPLv3.
// The unattend.xml content follows Rufus' wue.c (CreateUnattendXml).
#include "winmedia.h"

#include <cstring>
#include <sstream>
#include <vector>
#include <wimlib.h>

namespace usbix {

std::string efiArchToWin(const std::string& a) {
  if (a == "aa64") return "arm64";
  if (a == "ia32") return "x86";
  return "amd64";
}

static std::string xmlEscape(const std::string& s) {
  std::string o;
  for (char c : s) {
    switch (c) {
      case '&': o += "&amp;"; break;
      case '<': o += "&lt;"; break;
      case '>': o += "&gt;"; break;
      case '"': o += "&quot;"; break;
      default: o += c;
    }
  }
  return o;
}

static std::string sanitizeAccount(std::string n) {
  n = trim(n);
  std::string o;
  for (char c : n) o += strchr("/\\[]:;|=,+*?<>\"@%", c) ? '_' : c;
  if (o.size() > 20) o = o.substr(0, 20);
  for (const char* bad : {"administrator", "guest", "defaultaccount", "wdagutilityaccount", "system", "user", "users"})
    if (lower(o) == bad) throw Error("'" + o + "' yerel hesap adı olarak kullanılamaz");
  return o;
}

std::string unattendXml(const WinOptions& o) {
  const std::string comp = "processorArchitecture=\"" + o.arch +
      "\" language=\"neutral\" xmlns:wcm=\"http://schemas.microsoft.com/WMIConfig/2002/State\" "
      "xmlns:xsi=\"http://www.w3.org/2001/XMLSchema-instance\" publicKeyToken=\"31bf3856ad364e35\" versionScope=\"nonSxS\"";
  std::ostringstream x;
  x << "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n";
  x << "<unattend xmlns=\"urn:schemas-microsoft-com:unattend\">\n";

  if (o.bypassHardware) {
    x << "  <settings pass=\"windowsPE\">\n";
    x << "    <component name=\"Microsoft-Windows-Setup\" " << comp << ">\n";
    x << "      <UserData>\n        <ProductKey>\n          <Key />\n        </ProductKey>\n      </UserData>\n";
    x << "      <RunSynchronous>\n";
    int order = 1;
    for (const char* k : {"BypassTPMCheck", "BypassSecureBootCheck", "BypassRAMCheck"}) {
      x << "        <RunSynchronousCommand wcm:action=\"add\">\n";
      x << "          <Order>" << order++ << "</Order>\n";
      x << "          <Path>reg add HKLM\\SYSTEM\\Setup\\LabConfig /v " << k << " /t REG_DWORD /d 1 /f</Path>\n";
      x << "        </RunSynchronousCommand>\n";
    }
    x << "      </RunSynchronous>\n";
    x << "    </component>\n";
    x << "  </settings>\n";
  }

  std::vector<std::string> specialize;
  if (o.bypassOnlineAccount)
    specialize.push_back("reg add \"HKLM\\Software\\Microsoft\\Windows\\CurrentVersion\\OOBE\" /v BypassNRO /t REG_DWORD /d 1 /f");
  if (o.noBitlocker)
    specialize.push_back("reg add \"HKLM\\SYSTEM\\CurrentControlSet\\Control\\BitLocker\" /v PreventDeviceEncryption /t REG_DWORD /d 1 /f");
  if (!specialize.empty()) {
    x << "  <settings pass=\"specialize\">\n";
    x << "    <component name=\"Microsoft-Windows-Deployment\" " << comp << ">\n";
    x << "      <RunSynchronous>\n";
    int order = 1;
    for (auto& c : specialize) {
      x << "        <RunSynchronousCommand wcm:action=\"add\">\n";
      x << "          <Order>" << order++ << "</Order>\n";
      x << "          <Path>" << xmlEscape(c) << "</Path>\n";
      x << "        </RunSynchronousCommand>\n";
    }
    x << "      </RunSynchronous>\n";
    x << "    </component>\n";
    x << "  </settings>\n";
  }

  std::string user = o.localAccount.empty() ? "" : sanitizeAccount(o.localAccount);
  if (o.noDataCollection || !user.empty()) {
    x << "  <settings pass=\"oobeSystem\">\n";
    x << "    <component name=\"Microsoft-Windows-Shell-Setup\" " << comp << ">\n";
    if (o.noDataCollection) {
      x << "      <OOBE>\n        <HideEULAPage>true</HideEULAPage>\n        <ProtectYourPC>3</ProtectYourPC>\n      </OOBE>\n";
    }
    if (!user.empty()) {
      std::string u = xmlEscape(user);
      x << "      <UserAccounts>\n        <LocalAccounts>\n          <LocalAccount wcm:action=\"add\">\n";
      x << "            <Name>" << u << "</Name>\n            <DisplayName>" << u << "</DisplayName>\n";
      x << "            <Group>Administrators;Power Users</Group>\n";
      // Blank password (Base64 UTF-16 "Password" suffix convention), changed at first logon
      x << "            <Password>\n              <Value>UABhAHMAcwB3AG8AcgBkAA==</Value>\n"
           "              <PlainText>false</PlainText>\n            </Password>\n";
      x << "          </LocalAccount>\n        </LocalAccounts>\n      </UserAccounts>\n";
      x << "      <FirstLogonCommands>\n";
      x << "        <SynchronousCommand wcm:action=\"add\">\n          <Order>1</Order>\n"
        << "          <CommandLine>net user &quot;" << u << "&quot; /logonpasswordchg:yes</CommandLine>\n"
        << "        </SynchronousCommand>\n";
      x << "        <SynchronousCommand wcm:action=\"add\">\n          <Order>2</Order>\n"
        << "          <CommandLine>net accounts /maxpwage:unlimited</CommandLine>\n"
        << "        </SynchronousCommand>\n";
      x << "      </FirstLogonCommands>\n";
    }
    x << "    </component>\n";
    x << "  </settings>\n";
  }
  x << "</unattend>\n";
  return x.str();
}

namespace {
struct SplitCtx {
  const Reporter* r;
};
enum wimlib_progress_status splitProgress(enum wimlib_progress_msg msg, union wimlib_progress_info* info, void* ctx) {
  auto* c = (SplitCtx*)ctx;
  if (msg == WIMLIB_PROGRESS_MSG_SPLIT_BEGIN_PART || msg == WIMLIB_PROGRESS_MSG_SPLIT_END_PART) {
    c->r->stage("install.wim bölünüyor (" + std::to_string(info->split.cur_part_number) + "/" +
                    std::to_string(info->split.total_parts) + ")",
                info->split.completed_bytes, info->split.total_bytes);
  } else if (msg == WIMLIB_PROGRESS_MSG_WRITE_STREAMS) {
    c->r->stage("install.wim bölünüyor", info->write_streams.completed_compressed_bytes,
                info->write_streams.total_bytes);
  }
  if (c->r->cancel && c->r->cancel->load()) return WIMLIB_PROGRESS_STATUS_ABORT;
  return WIMLIB_PROGRESS_STATUS_CONTINUE;
}
}  // namespace

void splitWim(const std::string& wimPath, const std::string& destDir, const Reporter& r) {
  r.info("install.wim FAT32 için parçalanıyor: " + wimPath);
  WIMStruct* wim = nullptr;
  SplitCtx ctx{&r};
  int rc = wimlib_open_wim_with_progress(wimPath.c_str(), 0, &wim, splitProgress, &ctx);
  if (rc) throw Error(std::string("WIM açılamadı: ") + wimlib_get_error_string((enum wimlib_error_code)rc));
  std::string out = destDir + "/install.swm";
  // 4000 MiB parts, like Microsoft's own DISM /Split-Image recommendation
  uint64_t part = 4000ull * 1024 * 1024;
  if (const char* t = getenv("USBIX_TEST_SPLIT_MB")) part = std::stoull(t) * 1024 * 1024;  // tests only
  rc = wimlib_split(wim, out.c_str(), part, 0);
  wimlib_free(wim);
  if (rc) throw Error(std::string("WIM bölünemedi: ") + wimlib_get_error_string((enum wimlib_error_code)rc));
}

}  // namespace usbix
