// Usbix GUI - main window
// Copyright (C) 2026 Usbix contributors. Derived from Rufus (C) Pete Batard. GPLv3.
#include "mainwindow.h"

#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QStandardPaths>
#include <QThread>
#include <QVBoxLayout>
#include <fcntl.h>
#include <unistd.h>

#include "format.h"
#include "hash.h"
#include "runner.h"

using namespace usbix;

static QString qs(const std::string& s) { return QString::fromStdString(s); }
static QString hsize(uint64_t b) { return qs(humanSize(b)); }

// Runs fn on a worker thread and then done() on the GUI thread.
template <typename Fn, typename Done>
static void async(QObject* ctx, Fn fn, Done done) {
  QThread* t = QThread::create([fn, done, ctx]() mutable {
    fn();
    QMetaObject::invokeMethod(ctx, done, Qt::QueuedConnection);
  });
  QObject::connect(t, &QThread::finished, t, &QObject::deleteLater);
  t->start();
}

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent), runner_(new Runner(this)) {
  setWindowTitle("Usbix " USBIX_VERSION);
  setCentralWidget(buildUi());
  resize(560, 820);

  connect(runner_, &Runner::progress, this, [this](const QString& stage, qulonglong done, qulonglong total) {
    if (stage != lastStage_) { lastStage_ = stage; appendLog("▸ " + stage); }
    if (total > 1) {
      progress_->setRange(0, 1000);
      progress_->setValue((int)(1000.0 * (double)done / (double)total));
      double secs = elapsed_.elapsed() / 1000.0;
      status_->setText(QString("%1 — %2 / %3   (%4 sn)").arg(stage, hsize(done), hsize(total)).arg((int)secs));
    } else {
      progress_->setRange(0, 0);
      status_->setText(stage);
    }
  });
  connect(runner_, &Runner::log, this, &MainWindow::appendLog);
  connect(runner_, &Runner::finished, this, [this](bool ok, const QString& err) {
    setBusy(false);
    progress_->setRange(0, 1000);
    progress_->setValue(ok ? 1000 : 0);
    int secs = (int)(elapsed_.elapsed() / 1000);
    if (ok) {
      status_->setText(QString("HAZIR — %1 dk %2 sn").arg(secs / 60).arg(secs % 60));
      appendLog("✔ Tamamlandı");
      QMessageBox::information(this, "Usbix", "İşlem başarıyla tamamlandı. Sürücüyü çıkarabilirsiniz.");
    } else {
      status_->setText("Başarısız");
      appendLog("✘ " + err);
      QMessageBox::critical(this, "Usbix", err);
    }
    refreshDevices(true);
  });

  hotplug_.setInterval(2000);
  connect(&hotplug_, &QTimer::timeout, this, [this] { if (!busy_) refreshDevices(); });
  hotplug_.start();
  refreshDevices(true);
  updateOptions();
}

MainWindow::~MainWindow() = default;

QWidget* MainWindow::buildUi() {
  auto* root = new QWidget;
  auto* v = new QVBoxLayout(root);
  v->setSpacing(6);

  // Header
  auto* head = new QHBoxLayout;
  auto* logo = new QLabel;
  QPixmap pm(USBIX_ICON_PNG);
  if (pm.isNull()) pm = QPixmap(QApplication::applicationDirPath() + "/../Resources/usbix.png");
  logo->setPixmap(pm.scaled(44, 44, Qt::KeepAspectRatio, Qt::SmoothTransformation));
  auto* title = new QLabel("<b style='font-size:20px'>Usbix</b><br><span style='color:gray'>Önyüklenebilir USB oluşturucu</span>");
  head->addWidget(logo);
  head->addWidget(title, 1);
  v->addLayout(head);

  // Drive properties
  auto* drive = new QGroupBox("Sürücü Özellikleri");
  auto* df = new QFormLayout(drive);
  df->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  deviceCombo_ = new QComboBox;
  deviceCombo_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  deviceCombo_->setMinimumContentsLength(24);
  deviceCombo_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  showAll_ = new QCheckBox("Tüm diskleri göster (dahili / sanal)");
  connect(showAll_, &QCheckBox::toggled, this, [this] { refreshDevices(true); });
  df->addRow("Aygıt", deviceCombo_);
  df->addRow("", showAll_);

  bootCombo_ = new QComboBox;
  bootCombo_->addItems({"Disk veya ISO imajı", "Önyüklenemez (yalnızca biçimlendir)"});
  connect(bootCombo_, &QComboBox::currentIndexChanged, this, [this] { updateOptions(); });
  df->addRow("Önyükleme seçimi", bootCombo_);

  auto* imgRow = new QHBoxLayout;
  imageEdit_ = new QLineEdit;
  imageEdit_->setReadOnly(true);
  imageEdit_->setPlaceholderText("ISO / IMG seçin…");
  selectBtn_ = new QPushButton("SEÇ");
  hashBtn_ = new QPushButton("✓");
  hashBtn_->setToolTip("MD5 / SHA-1 / SHA-256 özetlerini hesapla");
  hashBtn_->setFixedWidth(36);
  connect(selectBtn_, &QPushButton::clicked, this, &MainWindow::selectImage);
  connect(hashBtn_, &QPushButton::clicked, this, &MainWindow::computeHashes);
  imgRow->addWidget(imageEdit_, 1);
  imgRow->addWidget(hashBtn_);
  imgRow->addWidget(selectBtn_);
  df->addRow("İmaj", imgRow);
  imageInfo_ = new QLabel;
  imageInfo_->setWordWrap(true);
  imageInfo_->setStyleSheet("color: palette(placeholder-text)");
  df->addRow("", imageInfo_);

  modeCombo_ = new QComboBox;
  modeCombo_->addItems({"Otomatik", "ISO dosya kopyalama", "DD imajı (birebir)"});
  connect(modeCombo_, &QComboBox::currentIndexChanged, this, [this] { updateOptions(); });
  df->addRow("Yazma modu", modeCombo_);
  schemeCombo_ = new QComboBox;
  schemeCombo_->addItems({"Otomatik", "MBR", "GPT"});
  targetCombo_ = new QComboBox;
  targetCombo_->addItems({"Otomatik", "UEFI", "BIOS + UEFI"});
  auto* stRow = new QHBoxLayout;
  stRow->addWidget(schemeCombo_, 1);
  stRow->addWidget(new QLabel("Hedef"));
  stRow->addWidget(targetCombo_, 1);
  df->addRow("Bölüm şeması", stRow);
  v->addWidget(drive);

  // Windows options
  winGroup_ = new QGroupBox("Windows Kurulum Seçenekleri");
  auto* wv = new QVBoxLayout(winGroup_);
  winHw_ = new QCheckBox("4 GB+ RAM, Secure Boot ve TPM 2.0 gereksinimini kaldır");
  winOnline_ = new QCheckBox("Çevrimiçi Microsoft hesabı gereksinimini kaldır");
  auto* userRow = new QHBoxLayout;
  winUser_ = new QCheckBox("Yerel hesap oluştur:");
  winUserName_ = new QLineEdit(qEnvironmentVariable("USER"));
  winUserName_->setMaxLength(20);
  userRow->addWidget(winUser_);
  userRow->addWidget(winUserName_, 1);
  winTelemetry_ = new QCheckBox("Veri toplama sorularını otomatik reddet");
  winBitlocker_ = new QCheckBox("Otomatik BitLocker şifrelemesini kapat");
  wv->addWidget(winHw_);
  wv->addWidget(winOnline_);
  wv->addLayout(userRow);
  wv->addWidget(winTelemetry_);
  wv->addWidget(winBitlocker_);
  v->addWidget(winGroup_);

  // Format options
  auto* fmt = new QGroupBox("Biçimlendirme Seçenekleri");
  auto* ff = new QFormLayout(fmt);
  ff->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  labelEdit_ = new QLineEdit("USBIX");
  ff->addRow("Birim etiketi", labelEdit_);
  fsCombo_ = new QComboBox;
  clusterCombo_ = new QComboBox;
  clusterCombo_->addItem("Varsayılan küme", 0);
  for (int k : {4, 8, 16, 32, 64}) clusterCombo_->addItem(QString("%1 KB küme").arg(k), k * 1024);
  auto* fsRow = new QHBoxLayout;
  fsRow->addWidget(fsCombo_, 1);
  fsRow->addWidget(clusterCombo_, 1);
  ff->addRow("Dosya sistemi", fsRow);
  auto* bbRow = new QHBoxLayout;
  badBlocks_ = new QCheckBox("Hatalı blok testi");
  passesCombo_ = new QComboBox;
  passesCombo_->addItems({"1 geçiş", "2 geçiş", "3 geçiş", "4 geçiş"});
  bbRow->addWidget(badBlocks_);
  bbRow->addWidget(passesCombo_);
  bbRow->addSpacing(12);
  verify_ = new QCheckBox("Yazınca doğrula (DD)");
  verify_->setChecked(true);
  bbRow->addWidget(verify_);
  bbRow->addStretch();
  ff->addRow("", bbRow);
  v->addWidget(fmt);

  // Status
  auto* st = new QGroupBox("Durum");
  auto* sv = new QVBoxLayout(st);
  progress_ = new QProgressBar;
  progress_->setRange(0, 1000);
  progress_->setValue(0);
  progress_->setTextVisible(false);
  status_ = new QLabel("HAZIR");
  status_->setAlignment(Qt::AlignCenter);
  sv->addWidget(progress_);
  sv->addWidget(status_);
  logView_ = new QPlainTextEdit;
  logView_->setReadOnly(true);
  logView_->setMaximumBlockCount(5000);
  logView_->setVisible(false);
  logView_->setMinimumHeight(140);
  sv->addWidget(logView_);
  v->addWidget(st);

  auto* btns = new QHBoxLayout;
  logBtn_ = new QPushButton("Günlük");
  logBtn_->setCheckable(true);
  connect(logBtn_, &QPushButton::toggled, logView_, &QWidget::setVisible);
  auto* about = new QPushButton("Hakkında");
  connect(about, &QPushButton::clicked, this, &MainWindow::showAbout);
  startBtn_ = new QPushButton("BAŞLAT");
  startBtn_->setDefault(true);
  startBtn_->setMinimumWidth(110);
  closeBtn_ = new QPushButton("KAPAT");
  connect(startBtn_, &QPushButton::clicked, this, &MainWindow::start);
  connect(closeBtn_, &QPushButton::clicked, this, [this] {
    if (busy_) runner_->cancel();
    else close();
  });
  btns->addWidget(logBtn_);
  btns->addWidget(about);
  btns->addStretch();
  btns->addWidget(startBtn_);
  btns->addWidget(closeBtn_);
  v->addLayout(btns);
  v->addStretch();

  auto* scroll = new QScrollArea;
  scroll->setWidget(root);
  scroll->setWidgetResizable(true);
  scroll->setFrameShape(QFrame::NoFrame);
  return scroll;
}

void MainWindow::appendLog(const QString& s) { logView_->appendPlainText(s); }

const Device* MainWindow::currentDevice() const {
  int i = deviceCombo_->currentIndex();
  if (i < 0 || i >= (int)devices_.size()) return nullptr;
  return &devices_[i];
}

void MainWindow::refreshDevices(bool force) {
  std::vector<Device> list;
  try {
    list = listDevices(showAll_->isChecked());
  } catch (const std::exception& e) {
    appendLog(QString("Aygıtlar okunamadı: ") + e.what());
  }
  QString key;
  for (auto& d : list) key += qs(d.id) + ":" + QString::number(d.size) + ";";
  if (!force && key == devicesKey_) return;
  devicesKey_ = key;
  QString prev = currentDevice() ? qs(currentDevice()->id) : QString();
  devices_ = list;
  deviceCombo_->blockSignals(true);
  deviceCombo_->clear();
  int sel = -1;
  for (size_t i = 0; i < devices_.size(); i++) {
    const Device& d = devices_[i];
    QString name = qs(d.displayName());
    if (d.system) name += "  [SİSTEM]";
    else if (d.virt) name += "  [sanal]";
    else if (d.internal) name += "  [dahili]";
    deviceCombo_->addItem(name);
    if (qs(d.id) == prev) sel = (int)i;
  }
  if (devices_.empty()) deviceCombo_->addItem("USB sürücü bulunamadı — takın");
  deviceCombo_->setCurrentIndex(sel >= 0 ? sel : 0);
  deviceCombo_->blockSignals(false);
  if (!busy_) startBtn_->setEnabled(!devices_.empty());
}

void MainWindow::selectImage() {
  QString dir = imagePath_.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::DownloadLocation)
                                     : QFileInfo(imagePath_).absolutePath();
  QString f = QFileDialog::getOpenFileName(
      this, "İmaj seç", dir,
      "Disk imajları (*.iso *.img *.bin *.raw *.dmg *.gz *.xz *.bz2 *.zst *.zip *.7z *.vhd);;Tüm dosyalar (*)");
  if (f.isEmpty()) return;
  bootCombo_->setCurrentIndex(0);
  analyzeImage(f);
}

void MainWindow::analyzeImage(const QString& path) {
  imagePath_ = path;
  imageEdit_->setText(QFileInfo(path).fileName());
  imageInfo_->setText("Analiz ediliyor…");
  analyzing_ = true;
  kind_ = ImageKind::None;
  updateOptions();
  auto info = std::make_shared<ImageInfo>();
  auto plan = std::make_shared<IsoPlan>();
  auto err = std::make_shared<std::string>();
  auto isIso = std::make_shared<bool>(false);
  std::string p = path.toStdString();
  async(this, [=] {
    try {
      *info = inspectImage(p);
      *isIso = info->compression == "none" && (info->isIso9660 || usbix::endsWith(usbix::lower(p), ".iso"));
      if (*isIso) {
        IsoJob j;
        j.image = p;
        *plan = planIso(j, Reporter{});
      }
    } catch (const std::exception& e) {
      *err = e.what();
    }
  }, [=] {
    analyzing_ = false;
    info_ = *info;
    if (!err->empty() && !*isIso) {
      kind_ = ImageKind::None;
      imageInfo_->setText("<span style='color:#c0392b'>" + qs(*err).toHtmlEscaped() + "</span>");
    } else if (*isIso) {
      kind_ = ImageKind::Iso;
      plan_ = *plan;
      if (!err->empty()) {
        // Not bootable as files, but may still be written raw
        plan_.dd = true;
        appendLog("Not: " + qs(*err));
      }
    } else {
      kind_ = ImageKind::Raw;
    }
    applyAnalysis();
    updateOptions();
  });
}

void MainWindow::applyAnalysis() {
  if (kind_ == ImageKind::Iso) {
    const IsoReport& r = plan_.report;
    QStringList parts;
    parts << (r.isWindows ? "Windows kurulumu" : "Linux / diğer");
    parts << (r.udf ? "UDF" : "ISO9660");
    parts << hsize(r.totalSize);
    QStringList boot;
    if (r.hasEfi) boot << "UEFI (" + qs(r.efiArch) + ")";
    if (r.hasBootmgr) boot << "bootmgr";
    if (r.hasGrub2) boot << "GRUB2";
    if (r.hasSyslinux) boot << "syslinux";
    if (r.isoHybrid) boot << "ISOHybrid";
    if (!boot.isEmpty()) parts << boot.join(", ");
    QString t = parts.join(" • ");
    if (r.needsFat32Split()) t += "<br>4 GB'tan büyük dosya: " + qs(r.largestPath).toHtmlEscaped();
    imageInfo_->setText(t);
    if (!r.label.empty()) labelEdit_->setText(qs(r.label));
    appendLog("İmaj: " + imagePath_ + " — " + parts.join(", "));
  } else if (kind_ == ImageKind::Raw) {
    QString t = "Disk imajı • " + hsize(info_.fileSize);
    if (info_.compression != "none") t += " • sıkıştırılmış (" + qs(info_.compression) + ")";
    if (info_.dataSize && info_.compression != "none") t += " → " + hsize(info_.dataSize);
    imageInfo_->setText(t + " • DD modunda yazılır");
  }
}

void MainWindow::updateOptions() {
  const bool bootable = bootCombo_->currentIndex() == 0;
  const bool iso = bootable && kind_ == ImageKind::Iso;
  const bool raw = bootable && kind_ == ImageKind::Raw;
  int mode = modeCombo_->currentIndex();
  bool dd = raw || (iso && (mode == 2 || (mode == 0 && plan_.dd)));

  imageEdit_->setEnabled(bootable);
  selectBtn_->setEnabled(bootable && !busy_);
  hashBtn_->setEnabled(bootable && kind_ != ImageKind::None && !busy_);
  imageInfo_->setVisible(bootable && !imagePath_.isEmpty());
  modeCombo_->setEnabled(iso);
  schemeCombo_->setEnabled(!dd);
  targetCombo_->setEnabled(iso && !dd);
  labelEdit_->setEnabled(!dd);
  fsCombo_->setEnabled(!dd);
  clusterCombo_->setEnabled(!bootable);
  badBlocks_->setEnabled(!bootable);
  passesCombo_->setEnabled(!bootable);
  verify_->setEnabled(dd);
  winGroup_->setVisible(iso && !dd && plan_.report.isWindows);

  // File systems valid for this mode
  QString prev = fsCombo_->currentData().toString();
  fsCombo_->blockSignals(true);
  fsCombo_->clear();
  if (bootable) fsCombo_->addItem("Otomatik", "");
  for (auto& s : filesystemSupport()) {
    if (bootable && s.fs != "fat32" && s.fs != "ntfs" && s.fs != "exfat") continue;
    QString name = qs(s.fs).toUpper();
    if (s.fs == "exfat") name = "exFAT";
    fsCombo_->addItem(s.tool.empty() ? name + " (araç yok)" : name, qs(s.fs));
    if (s.tool.empty()) {
      int i = fsCombo_->count() - 1;
      fsCombo_->setItemData(i, false, Qt::UserRole - 1);  // disabled
      fsCombo_->setItemData(i, qs("Kurulum: " + s.hint), Qt::ToolTipRole);
    }
  }
  int i = fsCombo_->findData(prev);
  fsCombo_->setCurrentIndex(i >= 0 ? i : 0);
  fsCombo_->blockSignals(false);
  if (!bootable && labelEdit_->text().isEmpty()) labelEdit_->setText("USBIX");
}

void MainWindow::computeHashes() {
  if (imagePath_.isEmpty()) return;
  setBusy(true);
  status_->setText("Özetler hesaplanıyor…");
  progress_->setRange(0, 1000);
  auto out = std::make_shared<QStringList>();
  auto err = std::make_shared<QString>();
  auto prog = std::make_shared<std::atomic<int>>(0);
  QTimer* t = new QTimer(this);
  connect(t, &QTimer::timeout, this, [this, prog] { progress_->setValue(prog->load()); });
  t->start(100);
  std::string p = imagePath_.toStdString();
  async(this, [=] {
    try {
      Hasher md5(HashAlgo::MD5), sha1(HashAlgo::SHA1), sha256(HashAlgo::SHA256);
      int fd = open(p.c_str(), O_RDONLY | O_CLOEXEC);
      if (fd < 0) throw Error("Dosya açılamadı");
      uint64_t total = fileSize(p), done = 0;
      std::vector<uint8_t> buf(4 << 20);
      ssize_t n;
      while ((n = read(fd, buf.data(), buf.size())) > 0) {
        md5.update(buf.data(), (size_t)n);
        sha1.update(buf.data(), (size_t)n);
        sha256.update(buf.data(), (size_t)n);
        done += (uint64_t)n;
        prog->store(total ? (int)(1000.0 * (double)done / (double)total) : 0);
      }
      ::close(fd);
      *out << "MD5:     " + qs(md5.hex()) << "SHA-1:   " + qs(sha1.hex()) << "SHA-256: " + qs(sha256.hex());
    } catch (const std::exception& e) {
      *err = e.what();
    }
  }, [=] {
    t->deleteLater();
    setBusy(false);
    status_->setText("HAZIR");
    progress_->setValue(0);
    if (!err->isEmpty()) { QMessageBox::critical(this, "Usbix", *err); return; }
    for (auto& l : *out) appendLog(l);
    QMessageBox box(this);
    box.setWindowTitle("Özetler");
    box.setText(QFileInfo(imagePath_).fileName());
    box.setInformativeText("<pre>" + out->join("\n") + "</pre>");
    box.setTextInteractionFlags(Qt::TextSelectableByMouse);
    box.exec();
  });
}

QStringList MainWindow::buildArgs(QString* summary) {
  const Device* d = currentDevice();
  QStringList a;
  const bool bootable = bootCombo_->currentIndex() == 0;
  const QString dev = qs(d->path);
  QString fs = fsCombo_->currentData().toString();
  if (!bootable) {
    a << "format" << dev << "--fs" << (fs.isEmpty() ? "fat32" : fs) << "--label" << labelEdit_->text();
    a << "--scheme" << (schemeCombo_->currentIndex() == 2 ? "gpt" : "mbr");
    if (int c = clusterCombo_->currentData().toInt()) a << "--cluster" << QString::number(c);
    if (badBlocks_->isChecked()) a << "--badblocks" << QString::number(passesCombo_->currentIndex() + 1);
    *summary = "biçimlendirilecek (" + (fs.isEmpty() ? QString("FAT32") : fs.toUpper()) + ")";
  } else if (kind_ == ImageKind::Raw) {
    a << "write" << imagePath_ << dev;
    if (!verify_->isChecked()) a << "--no-verify";
    *summary = QFileInfo(imagePath_).fileName() + " birebir yazılacak";
  } else {
    a << "iso" << imagePath_ << dev;
    static const char* modes[] = {"auto", "extract", "dd"};
    a << "--mode" << modes[modeCombo_->currentIndex()];
    if (schemeCombo_->currentIndex() > 0) a << "--scheme" << (schemeCombo_->currentIndex() == 1 ? "mbr" : "gpt");
    static const char* targets[] = {"auto", "uefi", "bios+uefi"};
    a << "--target" << targets[targetCombo_->currentIndex()];
    if (!fs.isEmpty()) a << "--fs" << fs;
    if (!labelEdit_->text().isEmpty()) a << "--label" << labelEdit_->text();
    if (!verify_->isChecked()) a << "--no-verify";
    if (winGroup_->isVisible()) {
      if (winHw_->isChecked()) a << "--win-bypass-hw";
      if (winOnline_->isChecked()) a << "--win-no-online";
      if (winUser_->isChecked() && !winUserName_->text().trimmed().isEmpty())
        a << "--win-user" << winUserName_->text().trimmed();
      if (winTelemetry_->isChecked()) a << "--win-no-telemetry";
      if (winBitlocker_->isChecked()) a << "--win-no-bitlocker";
    }
    *summary = QFileInfo(imagePath_).fileName() + " ile önyüklenebilir USB oluşturulacak";
  }
  if (d->virt) a << "--allow-virtual";
  if (d->internal && !d->usb && !d->removable) a << "--allow-internal";
  a << "--yes";
  return a;
}

void MainWindow::start() {
  const Device* d = currentDevice();
  if (!d) return;
  if (analyzing_) { QMessageBox::information(this, "Usbix", "İmaj analizi sürüyor, lütfen bekleyin."); return; }
  if (bootCombo_->currentIndex() == 0 && kind_ == ImageKind::None) {
    QMessageBox::warning(this, "Usbix", "Önce bir ISO veya disk imajı seçin.");
    return;
  }
  if (d->system) {
    QMessageBox::critical(this, "Usbix", "Bu disk işletim sistemini barındırıyor; yazılamaz.");
    return;
  }
  QString summary;
  QStringList args = buildArgs(&summary);
  QString warn = QString("<b>%1</b> üzerindeki <b>TÜM VERİLER SİLİNECEK</b>.<br><br>%2.")
                     .arg(qs(d->displayName()).toHtmlEscaped(), summary.toHtmlEscaped());
  if (d->internal && !d->usb && !d->removable)
    warn += "<br><br><span style='color:#c0392b'><b>DİKKAT: bu bir DAHİLİ disk!</b></span>";
  QMessageBox box(QMessageBox::Warning, "Usbix", warn, QMessageBox::Ok | QMessageBox::Cancel, this);
  box.button(QMessageBox::Ok)->setText("Sil ve devam et");
  box.setDefaultButton(QMessageBox::Cancel);
  if (box.exec() != QMessageBox::Ok) return;

  appendLog("$ usbix-cli " + args.join(' '));
  lastStage_.clear();
  elapsed_.start();
  setBusy(true);
  progress_->setRange(0, 0);
  status_->setText("Yönetici yetkisi bekleniyor…");
  // No password prompt when the user can already write the device (disk images, udev rules)
  bool elevate = access(d->rawPath.c_str(), R_OK | W_OK) != 0;
#ifdef __linux__
  elevate = elevate || bootCombo_->currentIndex() == 1 || kind_ == ImageKind::Iso;  // mkfs/mount need root
#endif
  appendLog(elevate ? "Yönetici yetkisiyle çalıştırılıyor" : "Aygıt yazılabilir; yetki yükseltmeden çalıştırılıyor");
  runner_->start(args, elevate);
}

void MainWindow::setBusy(bool b) {
  busy_ = b;
  startBtn_->setEnabled(!b);
  closeBtn_->setText(b ? "İPTAL" : "KAPAT");
  for (QWidget* w : std::initializer_list<QWidget*>{deviceCombo_, showAll_, bootCombo_, selectBtn_, hashBtn_,
                                                    modeCombo_, schemeCombo_, targetCombo_, labelEdit_, fsCombo_,
                                                    clusterCombo_, badBlocks_, passesCombo_, verify_, winGroup_})
    w->setEnabled(!b);
  if (!b) updateOptions();
}

void MainWindow::showAbout() {
  QMessageBox::about(this, "Usbix hakkında",
                     "<h3>Usbix " USBIX_VERSION "</h3>"
                     "<p>macOS ve Linux için önyüklenebilir USB oluşturucu.</p>"
                     "<p>Pete Batard'ın <a href='https://rufus.ie'>Rufus</a> projesinden türetilmiştir; "
                     "ms-sys önyükleme kodları, GRUB2 ve UEFI:NTFS kaynakları Rufus'tan gelir.</p>"
                     "<p>Lisans: GNU GPL v3 veya üstü.<br>libcdio, wimlib, libarchive, OpenSSL ve Qt kullanır.</p>");
}

void MainWindow::closeEvent(QCloseEvent* e) {
  if (busy_) {
    if (QMessageBox::question(this, "Usbix", "İşlem sürüyor. İptal edip çıkılsın mı?") != QMessageBox::Yes) {
      e->ignore();
      return;
    }
    runner_->cancel();
  }
  e->accept();
}
