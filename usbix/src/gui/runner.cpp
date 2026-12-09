// Usbix GUI - runs usbix-cli with administrator rights and streams its JSON events
// Copyright (C) 2026 Usbix contributors. Derived from Rufus (C) Pete Batard. GPLv3.
//
// macOS: `osascript ... do shell script ... with administrator privileges` shows the system
// password dialog. It only returns at the end, so the CLI writes its JSON events to a log
// file that we tail. Linux: `pkexec usbix-cli ...` streams stdout directly.
// Cancellation: the root process can't be signalled by us, so we create a cancel file.
#include "runner.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRandomGenerator>
#include <QStandardPaths>
#include <unistd.h>

Runner::Runner(QObject* parent) : QObject(parent) {
  poll_.setInterval(150);
  connect(&poll_, &QTimer::timeout, this, &Runner::readNew);
}

Runner::~Runner() {
  if (running()) cancel();
  if (!logPath_.isEmpty()) QFile::remove(logPath_);
  if (!cancelPath_.isEmpty()) QFile::remove(cancelPath_);
}

QString Runner::cliPath() {
  const QString dir = QCoreApplication::applicationDirPath();
  for (const QString& c : {dir + "/usbix-cli", dir + "/../../usbix-cli", dir + "/../usbix-cli",
                           dir + "/../../../../usbix-cli"}) {
    if (QFileInfo(c).isExecutable()) return QFileInfo(c).canonicalFilePath();
  }
  return QStandardPaths::findExecutable("usbix-cli");
}

static QString shQuote(const QString& s) {
  QString o = s;
  o.replace("'", "'\\''");
  return "'" + o + "'";
}

void Runner::start(const QStringList& args, bool elevate) {
  const QString cli = cliPath();
  if (cli.isEmpty()) { emit finished(false, "usbix-cli bulunamadı"); return; }
  gotResult_ = false;
  error_.clear();
  pending_.clear();

  const QString base = QDir::tempPath() + QString("/usbix-%1-%2").arg(getpid()).arg(QRandomGenerator::global()->generate(), 0, 16);
  cancelPath_ = base + ".cancel";
  QFile::remove(cancelPath_);
  QStringList full = args;
  full << "--json" << "--cancel-file" << cancelPath_;

  delete proc_;
  proc_ = new QProcess(this);
  connect(proc_, &QProcess::finished, this, &Runner::onExit);

  const bool root = geteuid() == 0 || !elevate;
#ifdef __APPLE__
  if (!root) {
    logPath_ = base + ".log";
    logFile_.close();
    logFile_.setFileName(logPath_);
    {
      QFile f(logPath_);
      if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) { emit finished(false, "Geçici günlük dosyası oluşturulamadı"); return; }
    }
    if (!logFile_.open(QIODevice::ReadOnly)) { emit finished(false, "Geçici günlük dosyası açılamadı"); return; }
    QString cmd = shQuote(cli);
    for (const QString& a : full) cmd += " " + shQuote(a);
    cmd += " >> " + shQuote(logPath_) + " 2>&1";
    QString esc = cmd;
    esc.replace("\\", "\\\\").replace("\"", "\\\"");
    const QString script = "do shell script \"" + esc +
        "\" with prompt \"Usbix, USB sürücüye yazmak için yönetici parolanızı istiyor.\" with administrator privileges";
    proc_->start("/usr/bin/osascript", {"-e", script});
    poll_.start();
    return;
  }
#endif
  proc_->setProcessChannelMode(QProcess::MergedChannels);
  connect(proc_, &QProcess::readyReadStandardOutput, this, [this] {
    pending_ += proc_->readAllStandardOutput();
    int nl;
    while ((nl = pending_.indexOf('\n')) >= 0) {
      handleLine(pending_.left(nl));
      pending_.remove(0, nl + 1);
    }
  });
  if (root) proc_->start(cli, full);
  else proc_->start("pkexec", QStringList{cli} + full);
}

void Runner::cancel() {
  if (cancelPath_.isEmpty()) return;
  QFile f(cancelPath_);
  if (f.open(QIODevice::WriteOnly)) emit log("İptal isteniyor…");
  else emit log("İptal dosyası oluşturulamadı: " + cancelPath_);
}

void Runner::readNew() {
  if (!logFile_.isOpen()) return;
  pending_ += logFile_.readAll();
  int nl;
  while ((nl = pending_.indexOf('\n')) >= 0) {
    handleLine(pending_.left(nl));
    pending_.remove(0, nl + 1);
  }
}

void Runner::handleLine(const QByteArray& raw) {
  const QByteArray line = raw.trimmed();
  if (line.isEmpty()) return;
  QJsonParseError pe;
  QJsonDocument doc = QJsonDocument::fromJson(line, &pe);
  if (pe.error != QJsonParseError::NoError || !doc.isObject()) {
    emit log(QString::fromUtf8(line));
    return;
  }
  QJsonObject o = doc.object();
  const QString ev = o.value("event").toString();
  if (ev == "progress") {
    emit progress(o.value("stage").toString(), (qulonglong)o.value("done").toDouble(),
                  (qulonglong)o.value("total").toDouble());
  } else if (ev == "log") {
    emit log(o.value("message").toString());
  } else if (ev == "error") {
    error_ = o.value("message").toString();
    emit log("HATA: " + error_);
  } else if (ev == "result") {
    gotResult_ = true;
  }
}

void Runner::onExit(int code, QProcess::ExitStatus st) {
  poll_.stop();
  readNew();
  if (proc_) {
    pending_ += proc_->readAll();
    if (!pending_.isEmpty()) { handleLine(pending_); pending_.clear(); }
  }
  logFile_.close();
  if (!logPath_.isEmpty()) { QFile::remove(logPath_); logPath_.clear(); }
  QFile::remove(cancelPath_);

  if (gotResult_ && code == 0 && st == QProcess::NormalExit) { emit finished(true, {}); return; }
  if (error_.isEmpty()) {
    const QString out = proc_ ? QString::fromUtf8(proc_->readAllStandardError()) : QString();
    if (out.contains("-128") || code == 126 || code == 127)
      error_ = "Yönetici yetkisi verilmedi.";
    else
      error_ = QString("İşlem beklenmedik şekilde bitti (kod %1). %2").arg(code).arg(out.trimmed());
  }
  emit finished(false, error_);
}
