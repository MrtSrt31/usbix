// Usbix GUI - main window
// Copyright (C) 2026 Usbix contributors. Derived from Rufus (C) Pete Batard. GPLv3.
#pragma once
#include <QElapsedTimer>
#include <QMainWindow>
#include <QTimer>
#include <atomic>
#include <vector>

#include "device.h"
#include "imagewriter.h"
#include "job.h"

#include <QComboBox>
class QCheckBox;
class QGroupBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class Runner;

class MainWindow : public QMainWindow {
  Q_OBJECT
 public:
  explicit MainWindow(QWidget* parent = nullptr);
  ~MainWindow() override;
  void openImage(const QString& path) { bootCombo_->setCurrentIndex(0); analyzeImage(path); }

 protected:
  void closeEvent(QCloseEvent* e) override;

 private:
  enum class ImageKind { None, Iso, Raw };

  QWidget* buildUi();
  void refreshDevices(bool force = false);
  void selectImage();
  void analyzeImage(const QString& path);
  void applyAnalysis();
  void updateOptions();
  void computeHashes();
  void start();
  void setBusy(bool busy);
  void appendLog(const QString& s);
  void showAbout();
  QStringList buildArgs(QString* summary);
  const usbix::Device* currentDevice() const;

  // widgets
  QComboBox* deviceCombo_;
  QCheckBox* showAll_;
  QComboBox* bootCombo_;
  QLineEdit* imageEdit_;
  QPushButton* selectBtn_;
  QPushButton* hashBtn_;
  QLabel* imageInfo_;
  QComboBox* modeCombo_;
  QComboBox* schemeCombo_;
  QComboBox* targetCombo_;
  QLineEdit* labelEdit_;
  QComboBox* fsCombo_;
  QComboBox* clusterCombo_;
  QCheckBox* badBlocks_;
  QComboBox* passesCombo_;
  QCheckBox* verify_;
  QGroupBox* winGroup_;
  QCheckBox* winHw_;
  QCheckBox* winOnline_;
  QCheckBox* winUser_;
  QLineEdit* winUserName_;
  QCheckBox* winTelemetry_;
  QCheckBox* winBitlocker_;
  QProgressBar* progress_;
  QLabel* status_;
  QPlainTextEdit* logView_;
  QPushButton* logBtn_;
  QPushButton* startBtn_;
  QPushButton* closeBtn_;

  // state
  std::vector<usbix::Device> devices_;
  QString devicesKey_;
  QTimer hotplug_;
  ImageKind kind_ = ImageKind::None;
  QString imagePath_;
  usbix::ImageInfo info_;
  usbix::IsoPlan plan_;
  bool analyzing_ = false;
  Runner* runner_;
  bool busy_ = false;
  QElapsedTimer elapsed_;
  QString lastStage_;
};
