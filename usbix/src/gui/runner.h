// Usbix GUI - runs usbix-cli with administrator rights and streams its JSON events
// Copyright (C) 2026 Usbix contributors. Derived from Rufus (C) Pete Batard. GPLv3.
#pragma once
#include <QFile>
#include <QObject>
#include <QProcess>
#include <QStringList>
#include <QTimer>

class Runner : public QObject {
  Q_OBJECT
 public:
  explicit Runner(QObject* parent = nullptr);
  ~Runner() override;

  // args: usbix-cli arguments without --json / --cancel-file (added here).
  // elevate=false runs as the current user (device already writable, e.g. a disk image).
  void start(const QStringList& args, bool elevate = true);
  void cancel();
  bool running() const { return proc_ && proc_->state() != QProcess::NotRunning; }
  static QString cliPath();

 signals:
  void progress(const QString& stage, qulonglong done, qulonglong total);
  void log(const QString& message);
  void finished(bool ok, const QString& error);

 private:
  void handleLine(const QByteArray& line);
  void readNew();
  void onExit(int code, QProcess::ExitStatus st);

  QProcess* proc_ = nullptr;
  QString logPath_, cancelPath_;
  QFile logFile_;
  QTimer poll_;
  QByteArray pending_;
  bool gotResult_ = false;
  QString error_;
};
