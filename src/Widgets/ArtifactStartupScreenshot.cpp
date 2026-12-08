module;

#include <QByteArray>
#include <QDateTime>
#include <QDir>
#include <QDebug>
#include <QFile>
#include <QFileInfo>
#include <QPixmap>
#include <QScreen>
#include <QSettings>
#include <QStandardPaths>
#include <QWidget>

export module Artifact.Widgets.StartupScreenshot;

namespace Artifact {

namespace {
constexpr auto kStartupScreenshotEnabledKey =
    "UI/Diagnostics/CaptureStartupScreenshot";
}

} // namespace Artifact

export namespace Artifact {

bool startupScreenshotEnabled() {
  const QByteArray environmentValue =
      qgetenv("ARTIFACT_STARTUP_SCREENSHOT").trimmed().toLower();
  if (!environmentValue.isEmpty()) {
    return environmentValue != QByteArrayLiteral("0") &&
           environmentValue != QByteArrayLiteral("false") &&
           environmentValue != QByteArrayLiteral("off");
  }
  return QSettings().value(QString::fromLatin1(kStartupScreenshotEnabledKey),
                           true).toBool();
}

void captureStartupScreenshot(QWidget *window) {
  if (!window || !window->isVisible() || window->isMinimized()) {
    return;
  }

  const QString outputPathOverride =
      qEnvironmentVariable("ARTIFACT_STARTUP_SCREENSHOT_PATH");
  QDir outputDir;
  if (outputPathOverride.isEmpty()) {
    QString appData =
        QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (appData.isEmpty()) {
      appData = QDir::homePath();
    }
    outputDir.setPath(QDir(appData).filePath(
        QStringLiteral("StartupScreenshots")));
    if (!outputDir.mkpath(QStringLiteral("."))) {
      qWarning() << "[StartupScreenshot] failed to create directory"
                 << outputDir.absolutePath();
      return;
    }
  } else {
    const QFileInfo outputFileInfo(outputPathOverride);
    outputDir.setPath(outputFileInfo.absolutePath());
    if (!outputDir.mkpath(QStringLiteral("."))) {
      qWarning() << "[StartupScreenshot] failed to create directory"
                 << outputDir.absolutePath();
      return;
    }
  }

  QWidget *captureTarget = window;
  const QString widgetObjectName =
      qEnvironmentVariable("ARTIFACT_STARTUP_SCREENSHOT_WIDGET").trimmed();
  if (!widgetObjectName.isEmpty()) {
    captureTarget = window->findChild<QWidget *>(widgetObjectName);
    if (!captureTarget) {
      qWarning() << "[StartupScreenshot] requested widget was not found"
                 << widgetObjectName;
      return;
    }
  }
  QPixmap screenshot;
  if (qEnvironmentVariableIsSet(
          "ARTIFACT_STARTUP_SCREENSHOT_NATIVE_WINDOW")) {
    QScreen *screen = window->screen();
    if (screen) {
      screenshot = screen->grabWindow(window->winId());
    }
  } else {
    screenshot = captureTarget->grab();
  }
  if (screenshot.isNull()) {
    qWarning() << "[StartupScreenshot] window capture returned an empty pixmap";
    return;
  }

  const QString filePath = outputPathOverride.isEmpty()
      ? outputDir.filePath(
            QStringLiteral("startup_%1.png")
                .arg(QDateTime::currentDateTime().toString(
                    QStringLiteral("yyyyMMdd_HHmmss_zzz"))))
      : QFileInfo(outputPathOverride).absoluteFilePath();
  if (!screenshot.save(filePath, "PNG")) {
    qWarning() << "[StartupScreenshot] failed to save" << filePath;
    return;
  }

  if (outputPathOverride.isEmpty()) {
    const QFileInfoList captures = outputDir.entryInfoList(
        {QStringLiteral("startup_*.png")}, QDir::Files, QDir::Time);
    for (int index = 10; index < captures.size(); ++index) {
      QFile::remove(captures[index].absoluteFilePath());
    }
  }
  qInfo() << "[StartupScreenshot] saved" << filePath
          << "size=" << screenshot.size();
}

bool applicationStartupScreenshotEnabledForWindow() {
  return startupScreenshotEnabled();
}

void applicationCaptureStartupScreenshotForWindow(QWidget* window) {
  captureStartupScreenshot(window);
}

} // namespace Artifact
