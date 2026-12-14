module;
#include "../../../include/Application/ArtifactStartupWidgetFactories.hpp"
#include <wobjectimpl.h>
#include <QWidget>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QFrame>
#include <QSizePolicy>
#include <QFont>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QPalette>
#include <QColor>
#include <QPushButton>
#include <QToolButton>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QSlider>
#include <QSpinBox>
#include <QFrame>
#include <QFontMetrics>
#include <QComboBox>
#include <QStandardItemModel>
#include <QAbstractItemView>
#include <QAbstractScrollArea>
#include <QDoubleSpinBox>
#include <QSignalBlocker>
#include <QCheckBox>
#include <QMenu>
#include <QAction>
#include <QWidgetAction>
#include <QList>
#include <QKeyEvent>
#include <QStyleFactory>
#include <QEvent>
#include <QPainter>
#include <QLinearGradient>
#include <QPen>
#include <QPaintEvent>
#include <QShowEvent>
#include <QStyle>
#include <QIcon>
#include <QFileInfo>
#include <QElapsedTimer>
#include <QDebug>
#include <QKeySequence>
#include <QStringList>
#include <QTimer>

#include <iostream>
#include <vector>
#include <string>
#include <map>
#include <unordered_map>
#include <set>
#include <unordered_set>
#include <memory>
#include <algorithm>
#include <cmath>
#include <functional>
#include <optional>
#include <utility>
#include <array>
#include <mutex>
#include <thread>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <type_traits>
#include <variant>
#include <any>
#include <atomic>
#include <condition_variable>
#include <queue>
#include <deque>
#include <list>
#include <tuple>
#include <numeric>
#include <regex>
#include <random>

module Artifact.Widgets.PlaybackControlWidget;

import Utils.Path;

import Application.AppSettings;
import Icon.SvgToIcon;
import Frame.Range;
import Frame.Rate;
import Frame.Position;
import Playback.State;
import Event.Bus;
import Artifact.Event.Playback.Types;
import Widgets.StyleSurface;
import Widgets.Utils.CSS;
import Settings.Accessibility;
import Artifact.Application.Manager;
import Artifact.Service.ActiveContext;
import Artifact.Service.Playback;
import Artifact.Service.ActiveContext;
import Artifact.Composition.PlaybackController;

namespace {

float safePlaybackFrameRate(const float rawFps)
{
    if (!std::isfinite(rawFps) || rawFps <= 0.0f) {
        return 30.0f;
    }
    return std::clamp(rawFps, 1.0f, 10000.0f);
}

// Local transport face: retain QToolButton input, shortcuts and existing event routes.
class PlaybackTransportButton final : public QToolButton {
public:
    explicit PlaybackTransportButton(QWidget* parent = nullptr) : QToolButton(parent) {
        setAttribute(Qt::WA_Hover);
        setFocusPolicy(Qt::StrongFocus);
    }
protected:
    void paintEvent(QPaintEvent*) override {
        const auto& theme = ArtifactCore::currentDCCTheme();
        const bool primary = property("studioPrimaryTransport").toBool();
        const bool active = isChecked();
        const QColor accent(58, 126, 238);
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setOpacity(isEnabled() ? 1.0 : 0.4);
        const QRectF body = QRectF(rect()).adjusted(1, 1, -1, -1);
        if (primary || active || (underMouse() && isEnabled()) || isDown()) {
            QColor face = primary ? accent : QColor(theme.secondaryBackgroundColor).lighter(125);
            if (isDown()) face = face.darker(118);
            painter.setPen(Qt::NoPen);
            painter.setBrush(face);
            painter.drawRoundedRect(body, 4, 4);
        }
        if (active && !primary) {
            painter.setPen(QPen(accent, 2));
            painter.drawLine(QPointF(body.left() + 6, body.bottom() - 2),
                             QPointF(body.right() - 6, body.bottom() - 2));
        }
        const QSize size = iconSize();
        const bool withText = toolButtonStyle() == Qt::ToolButtonTextBesideIcon;
        const QPoint center = withText ? QPoint(12, height()/2) : body.center().toPoint();
        if (withText) {
            painter.setPen(QColor(theme.textColor));
            painter.drawText(rect().adjusted(26, 0, -4, 0), Qt::AlignVCenter | Qt::AlignLeft, text());
        }
        icon().paint(&painter, QRect(center - QPoint(size.width()/2, size.height()/2), size),
                     Qt::AlignCenter, isEnabled() ? QIcon::Normal : QIcon::Disabled,
                     active ? QIcon::On : QIcon::Off);
        if (hasFocus()) {
            painter.setBrush(Qt::NoBrush);
            painter.setPen(QPen(QColor(theme.textColor), 1, Qt::DotLine));
            painter.drawRoundedRect(body.adjusted(3, 3, -3, -3), 3, 3);
        }
    }
};

// Local callback button: no additional signal/slot wiring for view-only menus.
class PlaybackMenuButton final : public QToolButton {
public:
    using QToolButton::QToolButton;
    std::function<void()> openMenu;
protected:
    void mousePressEvent(QMouseEvent* event) override {
        if (event->button() == Qt::LeftButton && openMenu) {
            openMenu();
            event->accept();
            return;
        }
        QToolButton::mousePressEvent(event);
    }
    void keyPressEvent(QKeyEvent* event) override {
        if ((event->key() == Qt::Key_Space || event->key() == Qt::Key_Return ||
             event->key() == Qt::Key_Down) && openMenu) {
            openMenu();
            event->accept();
            return;
        }
        QToolButton::keyPressEvent(event);
    }
};

class PlaybackTimecodeFrame final : public QFrame
{
public:
    explicit PlaybackTimecodeFrame(QWidget* parent = nullptr)
        : QFrame(parent)
    {
        setAccessibleName(QStringLiteral("Playback timecode"));
        setAccessibleDescription(
            QStringLiteral("Shows the current frame, duration, and In/Out range."));
        setFrameShape(QFrame::StyledPanel);
        setFrameShadow(QFrame::Plain);
        setLineWidth(1);
        setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        setAttribute(Qt::WA_StyledBackground, true);
        setAutoFillBackground(false);
    }

    void setCurrentFrameText(const QString& text)
    {
        if (currentText_ == text) {
            return;
        }
        currentText_ = text;
        updateGeometry();
        update();
    }

    void setEndFrameText(const QString& text)
    {
        if (endText_ == text) {
            return;
        }
        endText_ = text;
        updateGeometry();
        update();
    }

    void setRangeTexts(const QString& inText, const QString& outText)
    {
        if (inText_ == inText && outText_ == outText) {
            return;
        }
        inText_ = inText;
        outText_ = outText;
        updateGeometry();
        update();
    }

    QSize sizeHint() const override
    {
        QFont currentFont = font();
        currentFont.setPointSize(14);
        currentFont.setStyleHint(QFont::Monospace);
        currentFont = QFontDatabase::systemFont(QFontDatabase::FixedFont);
        currentFont.setPointSize(14);
        currentFont.setWeight(QFont::DemiBold);
        QFont labelFont = font();
        labelFont.setPointSize(8);
        labelFont.setWeight(QFont::DemiBold);
        QFont valueFont = font();
        valueFont.setPointSize(9);
        valueFont.setWeight(QFont::DemiBold);

        const QFontMetrics currentMetrics(currentFont);
        const QFontMetrics labelMetrics(labelFont);
        const QFontMetrics valueMetrics(valueFont);
        const QString currentLine = currentText_.isEmpty()
            ? QStringLiteral("00:00:00:00")
            : currentText_;
        const QString endLine = endText_.isEmpty()
            ? QStringLiteral("00:00:00:00")
            : endText_;
        const QString inLabel = QStringLiteral("In");
        const QString outLabel = QStringLiteral("Out");
        const QString inValue = inText_.isEmpty() ? QStringLiteral("--:--:--:--") : inText_;
        const QString outValue = outText_.isEmpty() ? QStringLiteral("--:--:--:--") : outText_;

        const int mainWidth = currentMetrics.horizontalAdvance(currentLine) +
                              currentMetrics.horizontalAdvance(endLine) +
                              currentMetrics.horizontalAdvance(QStringLiteral(" / ")) + 18;
        const int labelValueGap = 6;
        const int inWidth =
            labelMetrics.horizontalAdvance(inLabel) + labelValueGap +
            valueMetrics.horizontalAdvance(inValue);
        const int outWidth =
            labelMetrics.horizontalAdvance(outLabel) + labelValueGap +
            valueMetrics.horizontalAdvance(outValue);
        const int rangeWidth = std::max(64, std::max(inWidth, outWidth));
        const int width = mainWidth + 20;
        const int height = std::max(currentMetrics.lineSpacing() + 18,
                                    labelMetrics.lineSpacing() * 2 + 14);
        return QSize(mainWidth + 16, height);
    }

    QSize minimumSizeHint() const override
    {
        return sizeHint();
    }

protected:
    void paintEvent(QPaintEvent* event) override
    {
        Q_UNUSED(event);

        const auto& theme = ArtifactCore::currentDCCTheme();
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        const QColor frameBg(QColor(theme.secondaryBackgroundColor).darker(108));
        painter.fillRect(rect(), QColor(theme.backgroundColor));
        painter.setPen(QPen(QColor(theme.borderColor).darker(115), 1));


        const QRect content = rect().adjusted(8, 5, -8, -5);
        QFont currentFont = font();
        currentFont.setPointSize(14);
        currentFont.setStyleHint(QFont::Monospace);
        currentFont = QFontDatabase::systemFont(QFontDatabase::FixedFont);
        currentFont.setPointSize(14);
        currentFont.setWeight(QFont::DemiBold);
        QFont labelFont = font();
        labelFont.setPointSize(8);
        labelFont.setWeight(QFont::DemiBold);
        QFont valueFont = font();
        valueFont.setPointSize(9);
        valueFont.setWeight(QFont::DemiBold);

        const QColor currentTimeText(246, 198, 111);
        const QColor endTimeText(QColor(theme.textColor).darker(145));
        const QColor mutedText(QColor(theme.textColor).darker(125));
        const QString currentLine = currentText_.isEmpty()
            ? QStringLiteral("00:00:00:00")
            : currentText_;
        const QString endLine = endText_.isEmpty()
            ? QStringLiteral("00:00:00:00")
            : endText_;
        const QString inLabel = QStringLiteral("In");
        const QString outLabel = QStringLiteral("Out");
        const QString inValue = inText_.isEmpty() ? QStringLiteral("--:--:--:--") : inText_;
        const QString outValue = outText_.isEmpty() ? QStringLiteral("--:--:--:--") : outText_;
        const QFontMetrics labelMetrics(labelFont);
        const QFontMetrics valueMetrics(valueFont);

        const int labelValueGap = 6;
        const int inWidth =
            labelMetrics.horizontalAdvance(inLabel) + labelValueGap +
            valueMetrics.horizontalAdvance(inValue);
        const int outWidth =
            labelMetrics.horizontalAdvance(outLabel) + labelValueGap +
            valueMetrics.horizontalAdvance(outValue);
        const QRect mainRect = content;


        painter.setPen(QPen(QColor(theme.borderColor).darker(125), 1));


        painter.setFont(currentFont);
        const QFontMetrics currentMetrics(currentFont);
        const int baseline =
            mainRect.center().y() + (currentMetrics.ascent() - currentMetrics.descent()) / 2;
        int x = mainRect.left() + 9;
        painter.setPen(currentTimeText);
        painter.drawText(x, baseline, currentLine);
        x += currentMetrics.horizontalAdvance(currentLine);
        painter.setPen(mutedText);
        painter.drawText(x + 5, baseline, QStringLiteral("/"));
        x += currentMetrics.horizontalAdvance(QStringLiteral(" / "));
        painter.setPen(endTimeText);
        painter.drawText(x, baseline, endLine);


    }

    void mousePressEvent(QMouseEvent* event) override
    {
        if (event->button() != Qt::LeftButton) {
            QFrame::mousePressEvent(event);
            return;
        }
        const QRect mainRect = mainTextRect();
        if (!mainRect.contains(event->pos())) {
            QFrame::mousePressEvent(event);
            return;
        }
        auto* editor = new QLineEdit(this);
        const QString seed = currentText_.isEmpty() ? QStringLiteral("00:00:00:00") : currentText_;
        editor->setText(seed);
        editor->selectAll();
        QFont editFont = font();
        editFont.setPointSize(12);
        editFont.setWeight(QFont::DemiBold);
        editor->setFont(editFont);
        editor->setFrame(false);
        editor->setAlignment(Qt::AlignCenter);
        editor->setGeometry(mainRect.adjusted(2, 3, -2, -3));
        editor->show();
        editor->setFocus();
        editField_ = editor;
        QObject::connect(editor, &QLineEdit::returnPressed, this, [this, editor]() {
            if (timecodeCallback_) {
                timecodeCallback_(editor->text());
            }
            editor->deleteLater();
        });
    }

    QRect mainTextRect() const
    {
        return rect().adjusted(8, 5, -8, -5);
    }

private:
    QString currentText_;
    QString endText_;
    QString inText_;
    QString outText_;
    QLineEdit* editField_ = nullptr;
    std::function<void(const QString&)> timecodeCallback_;

public:
    void setTimecodeCallback(std::function<void(const QString&)> cb)
    {
        timecodeCallback_ = std::move(cb);
    }
};

void applyThemeTextPalette(QWidget* widget, const QColor& color, int shade = 100)
{
    if (!widget) {
        return;
    }
    QPalette pal = widget->palette();
    pal.setColor(QPalette::WindowText, color.darker(shade));
    pal.setColor(QPalette::Text, color.darker(shade));
    widget->setPalette(pal);
}

void applyPlaybackSurfacePalette(QWidget* root, const QPalette& palette)
{
    if (!root) {
        return;
    }
    root->setAutoFillBackground(true);
    root->setAttribute(Qt::WA_StyledBackground, true);
    root->setPalette(palette);
    for (auto* child : root->findChildren<QWidget*>()) {
        if (!child || child->testAttribute(Qt::WA_PaintOnScreen)) {
            continue;
        }
        QPalette childPalette = palette;
        if (child->property("studioNumericAccent").toBool()) {
            childPalette.setColor(QPalette::WindowText, QColor(246, 198, 111));
            childPalette.setColor(QPalette::Text, QColor(246, 198, 111));
            childPalette.setColor(QPalette::ButtonText, QColor(246, 198, 111));
        }
        child->setPalette(childPalette);
        if (auto* scroll = qobject_cast<QAbstractScrollArea*>(child)) {
            if (auto* viewport = scroll->viewport()) {
                viewport->setAutoFillBackground(true);
                viewport->setAttribute(Qt::WA_StyledBackground, true);
                viewport->setPalette(palette);
            }
        }
    }
}

QPalette playbackSurfacePaletteForTheme(const QPalette& base)
{
    const auto& theme = ArtifactCore::currentDCCTheme();
    QPalette palette = base;
    palette.setColor(QPalette::Window, QColor(theme.backgroundColor));
    palette.setColor(QPalette::Base, QColor(theme.secondaryBackgroundColor));
    palette.setColor(QPalette::Text, QColor(theme.textColor));
    palette.setColor(QPalette::WindowText, QColor(theme.textColor));
    palette.setColor(QPalette::Button, QColor(theme.secondaryBackgroundColor));
    palette.setColor(QPalette::ButtonText, QColor(theme.textColor));
    return palette;
}

QIcon loadIconWithFallback(const QString& fileName)
{
  const QString resourcePath = ArtifactCore::resolveIconResourcePath(fileName);
  {
    const QIcon icon = ArtifactCore::svgToQIcon(resourcePath, QSize(24, 24));
    if (!icon.isNull()) {
      return icon;
    }
  }

  const QString filePath = ArtifactCore::resolveIconPath(fileName);
  {
    const QIcon fileIcon = ArtifactCore::svgToQIcon(filePath, QSize(24, 24));
    if (!fileIcon.isNull()) {
      return fileIcon;
    }
  }

  qWarning().noquote() << "[ArtifactPlaybackControlWidget] icon load failed:"
                       << "resource=" << resourcePath
                       << "exists=" << QFileInfo::exists(resourcePath)
                       << "file=" << filePath
                       << "exists=" << QFileInfo::exists(filePath);
  return QIcon();
}

QIcon loadIconWithFallback(const QStringList& fileNames)
{
  for (const auto& fileName : fileNames) {
    const QIcon icon = loadIconWithFallback(fileName);
    if (!icon.isNull()) {
      return icon;
    }
  }
  return QIcon();
}

QString formatFrameCount(qint64 frame)
{
    return QStringLiteral("F%1").arg(frame);
}

QString formatTimecode(qint64 frame, float fps)
{
    const int safeFps = std::max(1, static_cast<int>(std::lround(std::max(0.001f, fps))));
    const qint64 totalSeconds = frame / safeFps;
    const int ff = static_cast<int>(frame % safeFps);
    const int ss = static_cast<int>(totalSeconds % 60);
    const int mm = static_cast<int>((totalSeconds / 60) % 60);
    const int hh = static_cast<int>(totalSeconds / 3600);
    return QStringLiteral("%1:%2:%3:%4")
        .arg(hh, 2, 10, QChar('0'))
        .arg(mm, 2, 10, QChar('0'))
        .arg(ss, 2, 10, QChar('0'))
        .arg(ff, 2, 10, QChar('0'));
}

QString formatSpeedLabel(float speed)
{
    return QStringLiteral("x%1").arg(speed >= 0.0f ? speed : -speed, 0, 'f', speed >= 1.0f ? 1 : 2);
}
}

namespace Artifact
{
using namespace ArtifactCore;

using PlaybackState = ::ArtifactCore::PlaybackState;

// ============================================================================
// ArtifactPlaybackControlWidget::Impl
// ============================================================================

class ArtifactPlaybackControlWidget::Impl {
public:
    ArtifactPlaybackControlWidget* owner_;
    
    // Buttons
    QToolButton* playButton_ = nullptr;
    QToolButton* pauseButton_ = nullptr;
    QToolButton* stopButton_ = nullptr;
    QToolButton* stepBackwardButton_ = nullptr;
    QToolButton* stepForwardButton_ = nullptr;
    QToolButton* seekStartButton_ = nullptr;
    QToolButton* seekEndButton_ = nullptr;
    QToolButton* seekPreviousButton_ = nullptr;
    QToolButton* seekNextButton_ = nullptr;
    QToolButton* loopButton_ = nullptr;
    QToolButton* inButton_ = nullptr;
    QToolButton* outButton_ = nullptr;
    QToolButton* clearInOutButton_ = nullptr;
    QLabel* inTimecodeLabel_ = nullptr;
    QLabel* outTimecodeLabel_ = nullptr;
    PlaybackMenuButton* speedMenuButton_ = nullptr;
    QToolButton* speedQuarterButton_ = nullptr;
    QToolButton* speedHalfButton_ = nullptr;
    QToolButton* speedOneButton_ = nullptr;
    QCheckBox* ramCacheCheckbox_ = nullptr;
    QToolButton* previewWorkAreaButton_ = nullptr;
    QCheckBox* autoKeyCheckbox_ = nullptr;
    QComboBox* autoKeyScopeCombo_ = nullptr;
    QCheckBox* ghostingCheckbox_ = nullptr;
    QSpinBox* ghostingFrameCountSpin_ = nullptr;
    QSpinBox* ghostingOpacitySpin_ = nullptr;
    QComboBox* keyingSetCombo_ = nullptr;
    QLineEdit* keyingSetPathsEdit_ = nullptr;
    QCheckBox* mutePreviewCheckbox_ = nullptr;
    QToolButton* clearRamPreviewButton_ = nullptr;
    QComboBox* playbackRangeCombo_ = nullptr;
    QComboBox* playbackSkipCombo_ = nullptr;
    QSlider* scrubSlider_ = nullptr;
    std::array<QLabel*, 6> scrubRulerLabels_{};
    class PlaybackTimecodeFrame* timecodeFrame_ = nullptr;
    
    // State
    bool isPlaying_ = false;
    bool isPaused_ = false;
    bool isStopped_ = true;
    bool isLooping_ = false;
    int loopMode_ = 0;
    float playbackSpeed_ = 1.0f;
    ArtifactCore::EventBus eventBus_ = ArtifactCore::globalEventBus();
    std::vector<ArtifactCore::EventBus::Subscription> eventBusSubscriptions_;
    QElapsedTimer frameWidgetUpdateTimer_;
    qint64 lastDisplayedFrame_ = std::numeric_limits<qint64>::min();
    Impl(ArtifactPlaybackControlWidget* owner)
        : owner_(owner)
    {}
    
    ~Impl() = default;
    
    void setupUI()
    {
        auto* mainLayout = new QVBoxLayout(owner_);
        mainLayout->setSpacing(4);
        mainLayout->setContentsMargins(10, 8, 10, 8);
        mainLayout->setAlignment(Qt::AlignTop);

        const auto configureSurface = [](QFrame* surface) {
            surface->setFrameShape(QFrame::NoFrame);
            surface->setFrameShadow(QFrame::Plain);
            surface->setAutoFillBackground(true);
            QPalette palette = surface->palette();
            const auto& theme = ArtifactCore::currentDCCTheme();
            palette.setColor(QPalette::Window, QColor(theme.secondaryBackgroundColor));
            surface->setPalette(palette);
            surface->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
        };

        auto* transportSurface = new QFrame(owner_);
        configureSurface(transportSurface);
        
        auto* transportRow = new QHBoxLayout(transportSurface);
        transportRow->setContentsMargins(8, 6, 8, 6);
        transportRow->setSpacing(6);
        
        seekStartButton_ = createToolButton(QStringList{
            QStringLiteral("Studio/playback_start.svg")
        }, "先頭へ (Home)", Qt::Key_Home);
        
        stepBackwardButton_ = createToolButton(QStringList{
            QStringLiteral("Studio/playback_previous.svg")
        }, "1フレーム戻る (←)", Qt::Key_Left);

        playButton_ = createToolButton(QStringList{
            QStringLiteral("Studio/playback_play.svg")
        }, "再生/一時停止 (Space)", Qt::Key_Space);
        playButton_->setProperty("artifactPlayButton", false);
        playButton_->setProperty("studioPrimaryTransport", true);
        playButton_->setFixedSize(Accessibility::scaledSize(36), Accessibility::scaledSize(34));
        playButton_->setIconSize(QSize(26, 26));

        stopButton_ = createToolButton(QStringList{
            QStringLiteral("Studio/playback_stop.svg"),
            QStringLiteral("Studio/playback_stop.svg")
        }, "停止", 0);

        stepForwardButton_ = createToolButton(QStringList{
            QStringLiteral("Studio/playback_next.svg")
        }, "1フレーム進む (→)", Qt::Key_Right);

        seekEndButton_ = createToolButton(QStringList{
            QStringLiteral("Studio/playback_end.svg")
        }, "末尾へ (End)", Qt::Key_End);
        
        inButton_ = createToolButton(QStringList{
            QStringLiteral("Studio/playback_in.svg")
        }, "In 点設定 (I)", Qt::Key_I);
        
        outButton_ = createToolButton(QStringList{
            QStringLiteral("Studio/playback_out.svg")
        }, "Out 点設定 (O)", Qt::Key_O);
        clearInOutButton_ = createToolButton(QStringList{
            QStringLiteral("Studio/playback_clear.svg"),
            QStringLiteral("Studio/playback_clear.svg")
        }, "In/Out クリア", 0);

        loopButton_ = createToolButton(QStringList{
            QStringLiteral("Studio/playback_loop.svg")
        }, "ループ再生 (L)", Qt::Key_L);
        loopButton_->setCheckable(true);
        loopButton_->setContextMenuPolicy(Qt::CustomContextMenu);
        QObject::connect(loopButton_, &QToolButton::customContextMenuRequested, owner_, [this](const QPoint&) {
            QMenu menu;
            QAction* off = menu.addAction(QStringLiteral("Off"));
            off->setCheckable(true);
            off->setChecked(!isLooping_);
            QAction* normal = menu.addAction(QStringLiteral("Normal Loop"));
            normal->setCheckable(true);
            normal->setChecked(isLooping_ && loopMode_ == 0);
            QAction* pingpong = menu.addAction(QStringLiteral("Ping-Pong"));
            pingpong->setCheckable(true);
            pingpong->setChecked(isLooping_ && loopMode_ == 1);
            QPoint menuOrigin = QCursor::pos();
            int menuX = menuOrigin.x();
            int menuY = menuOrigin.y();
            Accessibility::adjustContextMenuPosition(
                menuX, menuY, menu.sizeHint().width());
            QAction* chosen = menu.exec(QPoint(menuX, menuY));
            if (chosen == off) {
                isLooping_ = false;
                loopMode_ = 0;
                loopButton_->setChecked(false);
                if (auto* svc = ArtifactPlaybackService::instance()) {
                    svc->setLooping(false);
                    svc->setPingPong(false);
                }
            } else if (chosen == normal) {
                isLooping_ = true;
                loopMode_ = 0;
                loopButton_->setChecked(true);
                if (auto* svc = ArtifactPlaybackService::instance()) {
                    svc->setLooping(true);
                    svc->setPingPong(false);
                }
            } else if (chosen == pingpong) {
                isLooping_ = true;
                loopMode_ = 1;
                loopButton_->setChecked(true);
                if (auto* svc = ArtifactPlaybackService::instance()) {
                    svc->setLooping(true);
                    svc->setPingPong(true);
                }
            }
        });
        timecodeFrame_ = new PlaybackTimecodeFrame(owner_);
        timecodeFrame_->setTimecodeCallback([this](const QString& tc) {
          if (auto* svc = ArtifactPlaybackService::instance()) {
            const float fps = safePlaybackFrameRate(svc->frameRate().framerate());
            const QString input = tc.trimmed();
            bool ok = false;
            qint64 frame = 0;
            if (input.startsWith(QLatin1Char('F'), Qt::CaseInsensitive)) {
              frame = input.mid(1).toLongLong(&ok);
            } else if (!input.contains(QLatin1Char(':'))) {
              frame = input.toLongLong(&ok);
            } else {
              const QStringList parts = input.split(QLatin1Char(':'));
              if (parts.size() == 4) {
                bool hoursOk = false;
                bool minutesOk = false;
                bool secondsOk = false;
                bool framesOk = false;
                const int hh = parts[0].toInt(&hoursOk);
                const int mm = parts[1].toInt(&minutesOk);
                const int ss = parts[2].toInt(&secondsOk);
                const int ff = parts[3].toInt(&framesOk);
                if (hoursOk && minutesOk && secondsOk && framesOk &&
                    hh >= 0 && mm >= 0 && mm < 60 && ss >= 0 && ss < 60 &&
                    ff >= 0 && ff < static_cast<int>(std::ceil(fps))) {
                  const qint64 totalSeconds = hh * 3600LL + mm * 60LL + ss;
                  frame = totalSeconds * static_cast<qint64>(fps) + ff;
                  ok = true;
                }
              }
            }
            if (ok) {
              svc->goToFrame(FramePosition(frame));
            }
          }
        });

        transportRow->addWidget(seekStartButton_);
        transportRow->addWidget(stepBackwardButton_);
        transportRow->addWidget(playButton_);
        transportRow->addWidget(stopButton_);
        transportRow->addWidget(stepForwardButton_);
        transportRow->addWidget(seekEndButton_);
        transportRow->addSpacing(8);
        
        auto* inWidget = new QWidget(owner_);
        auto* inLayout = new QVBoxLayout(inWidget);
        inLayout->setContentsMargins(0, 0, 0, 0);
        inLayout->setSpacing(2);
        inLayout->addWidget(inButton_);
        inTimecodeLabel_ = new QLabel(QStringLiteral("--:--:--:--"), owner_);
        inTimecodeLabel_->setProperty("studioNumericAccent", true);
        inTimecodeLabel_->setAccessibleName(QStringLiteral("In point timecode"));
        inTimecodeLabel_->setAccessibleDescription(
            QStringLiteral("Current In point frame timecode."));
        {
            QFont labelFont = inTimecodeLabel_->font();
            labelFont.setPointSize(7);
            inTimecodeLabel_->setFont(labelFont);
            QPalette labelPal = inTimecodeLabel_->palette();
            labelPal.setColor(QPalette::WindowText, QColor(150, 150, 150));
            inTimecodeLabel_->setPalette(labelPal);
            inTimecodeLabel_->setAlignment(Qt::AlignCenter);
        }
        inLayout->addWidget(inTimecodeLabel_);
        inTimecodeLabel_->setVisible(false);
        
        auto* outWidget = new QWidget(owner_);
        auto* outLayout = new QVBoxLayout(outWidget);
        outLayout->setContentsMargins(0, 0, 0, 0);
        outLayout->setSpacing(2);
        outLayout->addWidget(outButton_);
        outTimecodeLabel_ = new QLabel(QStringLiteral("--:--:--:--"), owner_);
        outTimecodeLabel_->setProperty("studioNumericAccent", true);
        outTimecodeLabel_->setAccessibleName(QStringLiteral("Out point timecode"));
        outTimecodeLabel_->setAccessibleDescription(
            QStringLiteral("Current Out point frame timecode."));
        {
            QFont labelFont = outTimecodeLabel_->font();
            labelFont.setPointSize(7);
            outTimecodeLabel_->setFont(labelFont);
            QPalette labelPal = outTimecodeLabel_->palette();
            labelPal.setColor(QPalette::WindowText, QColor(150, 150, 150));
            outTimecodeLabel_->setPalette(labelPal);
            outTimecodeLabel_->setAlignment(Qt::AlignCenter);
        }
        outLayout->addWidget(outTimecodeLabel_);
        outTimecodeLabel_->setVisible(false);
        

        transportRow->addWidget(timecodeFrame_);
        transportRow->addSpacing(8);
        transportRow->addWidget(loopButton_);
        transportRow->addStretch(1);

        mainLayout->addWidget(transportSurface);

        auto* scrubRuler = new QFrame(owner_);
        configureSurface(scrubRuler);
        scrubRuler->setMinimumHeight(68);
        scrubRuler->setMaximumHeight(68);
        auto* scrubRulerLayout = new QVBoxLayout(scrubRuler);
        scrubRulerLayout->setContentsMargins(12, 6, 12, 6);
        scrubRulerLayout->setSpacing(2);

        auto* scrubLabelRow = new QHBoxLayout();
        scrubLabelRow->setContentsMargins(5, 0, 5, 0);
        scrubLabelRow->setSpacing(0);
        for (std::size_t i = 0; i < scrubRulerLabels_.size(); ++i) {
            auto* label = new QLabel(QStringLiteral("00:00:00:00"), scrubRuler);
            QFont labelFont = label->font();
            labelFont.setPointSize(8);
            label->setFont(labelFont);
            label->setAlignment(i == 0 ? Qt::AlignLeft
                                       : (i + 1 == scrubRulerLabels_.size()
                                              ? Qt::AlignRight
                                              : Qt::AlignHCenter));
            QPalette labelPalette = label->palette();
            labelPalette.setColor(QPalette::WindowText,
                                  QColor(ArtifactCore::currentDCCTheme().textColor).darker(135));
            label->setPalette(labelPalette);
            scrubRulerLabels_[i] = label;
            scrubLabelRow->addWidget(label, 1);
        }
        scrubRulerLayout->addLayout(scrubLabelRow);

        scrubSlider_ = new QSlider(Qt::Horizontal, scrubRuler);
        scrubSlider_->setRange(0, 300);
        scrubSlider_->setTracking(true);
        scrubSlider_->setTickPosition(QSlider::TicksAbove);
        scrubSlider_->setTickInterval(60);
        scrubSlider_->setFixedHeight(32);
        auto* scrubStyle = QStyleFactory::create(QStringLiteral("Fusion"));
        if (scrubStyle) { scrubStyle->setParent(scrubSlider_); scrubSlider_->setStyle(scrubStyle); }
        scrubSlider_->setToolTip(QStringLiteral("Drag the playhead to seek"));
        scrubSlider_->setAccessibleName(QStringLiteral("Playback position"));
        scrubSlider_->setAccessibleDescription(
            QStringLiteral("Drag the playhead to seek through the current composition"));
        {
            QPalette scrubPalette = scrubSlider_->palette();
            const QColor accent(ArtifactCore::currentDCCTheme().accentColor);
            scrubPalette.setColor(QPalette::Highlight, accent);
            scrubPalette.setColor(QPalette::Button, accent);
            scrubSlider_->setPalette(scrubPalette);
        }
        scrubRulerLayout->addWidget(scrubSlider_);
        mainLayout->addWidget(scrubRuler);

        auto* speedLayout = new QHBoxLayout();
        speedLayout->setSpacing(4);
        auto* speedLabel = createLabel(QStringLiteral("Speed"), QStringLiteral("再生速度"));
        {
            QFont font = speedLabel->font();
            font.setPointSize(11);
            font.setWeight(QFont::DemiBold);
            speedLabel->setFont(font);
        }
        speedLayout->addWidget(speedLabel);
        speedQuarterButton_ = createTextToolButton(QStringLiteral("x0.25"), "再生速度 0.25x", true);
        speedHalfButton_ = createTextToolButton(QStringLiteral("x0.5"), "再生速度 0.5x", true);
        speedOneButton_ = createTextToolButton(QStringLiteral("x1.0"), "再生速度 1.0x", true);
        speedQuarterButton_->setProperty("artifactSpeedPresetButton", true);
        speedHalfButton_->setProperty("artifactSpeedPresetButton", true);
        speedOneButton_->setProperty("artifactSpeedPresetButton", true);
        {
            const auto& theme = ArtifactCore::currentDCCTheme();
            auto applySpeedPalette = [&theme](QToolButton* button) {
                if (!button) {
                    return;
                }
                QPalette pal = button->palette();
                const QColor accent(theme.accentColor);
                pal.setColor(QPalette::WindowText, accent);
                pal.setColor(QPalette::Text, accent);
                pal.setColor(QPalette::ButtonText, accent);
                button->setPalette(pal);
            };
            applySpeedPalette(speedQuarterButton_);
            applySpeedPalette(speedHalfButton_);
            applySpeedPalette(speedOneButton_);
        }
        speedQuarterButton_->setParent(owner_);
        speedHalfButton_->setParent(owner_);
        speedOneButton_->setParent(owner_);
        speedQuarterButton_->hide();
        speedHalfButton_->hide();
        speedOneButton_->hide();
        speedMenuButton_ = new PlaybackMenuButton(owner_);
        speedMenuButton_->setProperty("studioNumericAccent", true);
        speedMenuButton_->setText(QStringLiteral("1.0x ▾"));
        speedMenuButton_->setAccessibleName(QStringLiteral("Playback speed"));
        speedMenuButton_->setMinimumSize(72, 30);
        speedMenuButton_->openMenu = [this]() {
            QMenu menu(owner_);
            auto* quarter = menu.addAction(QStringLiteral("0.25x"));
            auto* half = menu.addAction(QStringLiteral("0.5x"));
            auto* normal = menu.addAction(QStringLiteral("1.0x"));
            for (auto* action : {quarter, half, normal}) action->setCheckable(true);
            quarter->setChecked(speedQuarterButton_->isChecked());
            half->setChecked(speedHalfButton_->isChecked());
            normal->setChecked(speedOneButton_->isChecked());
            auto* chosen = menu.exec(speedMenuButton_->mapToGlobal(QPoint(0, speedMenuButton_->height())));
            if (chosen == quarter) speedQuarterButton_->click();
            else if (chosen == half) speedHalfButton_->click();
            else if (chosen == normal) speedOneButton_->click();
        };
        speedLayout->addWidget(speedMenuButton_);
        transportRow->addLayout(speedLayout);

        auto* optionsSurface = new QFrame(owner_);
        configureSurface(optionsSurface);
        auto* optionsSurfaceLayout = new QVBoxLayout(optionsSurface);
        optionsSurfaceLayout->setContentsMargins(8, 6, 8, 6);
        optionsSurfaceLayout->setSpacing(8);

        auto* optionsRow = new QHBoxLayout();
        optionsRow->setContentsMargins(0, 0, 0, 0);
        optionsRow->setSpacing(10);

        ramCacheCheckbox_ = new QCheckBox(QStringLiteral("RAM Preview"), owner_);
        ramCacheCheckbox_->setAccessibleName(QStringLiteral("RAM Preview"));
        ramCacheCheckbox_->setAccessibleDescription(
            QStringLiteral("Enable RAM preview caching during playback"));
        {
            QFont font = ramCacheCheckbox_->font();
            font.setPointSize(9);
            ramCacheCheckbox_->setFont(font);
            QPalette pal = ramCacheCheckbox_->palette();
            pal.setColor(QPalette::WindowText, QColor(ArtifactCore::currentDCCTheme().textColor));
            ramCacheCheckbox_->setPalette(pal);
            ramCacheCheckbox_->setFixedHeight(24);
        }
        optionsRow->addWidget(ramCacheCheckbox_);

        previewWorkAreaButton_ = createToolButton(QStringList{
            QStringLiteral("Studio/playback_workarea.svg")
        }, QStringLiteral("ワークエリアを RAM preview"), 0);
        previewWorkAreaButton_->setText(QStringLiteral("Preview Work Area"));
        previewWorkAreaButton_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        previewWorkAreaButton_->setFixedSize(148, 24);
        previewWorkAreaButton_->setIconSize(QSize(16, 16));

        clearRamPreviewButton_ = createToolButton(QStringList{
            QStringLiteral("Studio/playback_trash.svg")
        }, QStringLiteral("RAM preview キャッシュをクリア"), 0);
        clearRamPreviewButton_->setText(QStringLiteral("Clear Cache"));
        clearRamPreviewButton_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        clearRamPreviewButton_->setFixedSize(112, 24);

        autoKeyCheckbox_ = new QCheckBox(QStringLiteral("Auto-Key"), owner_);
        autoKeyCheckbox_->setAccessibleName(QStringLiteral("Auto-Key"));
        {
            QFont font = autoKeyCheckbox_->font();
            font.setPointSize(9);
            autoKeyCheckbox_->setFont(font);
        QPalette pal = autoKeyCheckbox_->palette();
        pal.setColor(QPalette::WindowText, QColor(ArtifactCore::currentDCCTheme().textColor));
        autoKeyCheckbox_->setPalette(pal);
        autoKeyCheckbox_->setFixedHeight(24);
        autoKeyCheckbox_->setToolTip(QStringLiteral("ON: property changes auto-create keyframes"));
        }
        if (auto* settings = ArtifactCore::ArtifactAppSettings::instance()) {
            autoKeyCheckbox_->setChecked(settings->timelineAutoKeyEnabled());
        }
        optionsRow->addWidget(autoKeyCheckbox_);

        autoKeyScopeCombo_ = new QComboBox(owner_);
        autoKeyScopeCombo_->setFixedSize(132, 24);
        autoKeyScopeCombo_->addItem(QStringLiteral("Global"));
        autoKeyScopeCombo_->addItem(QStringLiteral("Current Layer"));
        autoKeyScopeCombo_->addItem(QStringLiteral("Selected Layers"));
        {
            QPalette pal = autoKeyScopeCombo_->palette();
            pal.setColor(QPalette::Window, QColor(ArtifactCore::currentDCCTheme().secondaryBackgroundColor));
            pal.setColor(QPalette::Base, QColor(ArtifactCore::currentDCCTheme().backgroundColor));
            pal.setColor(QPalette::Button, QColor(ArtifactCore::currentDCCTheme().secondaryBackgroundColor));
            pal.setColor(QPalette::ButtonText, QColor(ArtifactCore::currentDCCTheme().textColor));
            pal.setColor(QPalette::WindowText, QColor(ArtifactCore::currentDCCTheme().textColor));
            pal.setColor(QPalette::Text, QColor(ArtifactCore::currentDCCTheme().textColor));
            pal.setColor(QPalette::Highlight, QColor(ArtifactCore::currentDCCTheme().selectionColor));
            pal.setColor(QPalette::HighlightedText, QColor(ArtifactCore::currentDCCTheme().backgroundColor));
            autoKeyScopeCombo_->setPalette(pal);
            autoKeyScopeCombo_->setAutoFillBackground(true);
            if (auto* view = autoKeyScopeCombo_->view()) {
                view->setPalette(pal);
                if (auto* viewport = view->viewport()) {
                    viewport->setPalette(pal);
                }
            }
        }
        if (auto* settings = ArtifactCore::ArtifactAppSettings::instance()) {
            const QString scope = settings->timelineAutoKeyScopeText();
            const int scopeIndex =
                scope.compare(QStringLiteral("Current Layer"), Qt::CaseInsensitive) == 0 ? 1 :
                scope.compare(QStringLiteral("Selected Layers"), Qt::CaseInsensitive) == 0 ? 2 : 0;
            autoKeyScopeCombo_->setCurrentIndex(scopeIndex);
        }
        autoKeyScopeCombo_->setToolTip(
            QStringLiteral("Scope auto-key to the current layer or selected layers (per-layer override)."));
        autoKeyScopeCombo_->setAccessibleName(QStringLiteral("Auto-Key scope"));
        autoKeyScopeCombo_->setAccessibleDescription(
            QStringLiteral("Choose which layers receive automatically created keyframes"));
        optionsRow->addWidget(autoKeyScopeCombo_);

        ghostingCheckbox_ = new QCheckBox(QStringLiteral("Ghosting"), owner_);
        ghostingCheckbox_->setAccessibleName(QStringLiteral("Timeline ghosting"));
        ghostingCheckbox_->setAccessibleDescription(
            QStringLiteral("Show nearby keyframes as faint ghost markers"));
        {
            QFont font = ghostingCheckbox_->font();
            font.setPointSize(9);
            ghostingCheckbox_->setFont(font);
            QPalette pal = ghostingCheckbox_->palette();
            pal.setColor(QPalette::WindowText, QColor(ArtifactCore::currentDCCTheme().textColor));
            ghostingCheckbox_->setPalette(pal);
            ghostingCheckbox_->setFixedHeight(24);
            ghostingCheckbox_->setToolTip(QStringLiteral("Show faint nearby timeline keyframes"));
        }
        if (auto* settings = ArtifactCore::ArtifactAppSettings::instance()) {
            ghostingCheckbox_->setChecked(settings->timelineGhostingEnabled());
        }
        optionsRow->addWidget(ghostingCheckbox_);

        auto* ghostingFrameLabel = new QLabel(QStringLiteral("Frames"), owner_);
        {
            QFont font = ghostingFrameLabel->font();
            font.setPointSize(9);
            ghostingFrameLabel->setFont(font);
            ghostingFrameLabel->setFixedHeight(24);
            applyThemeTextPalette(ghostingFrameLabel, QColor(ArtifactCore::currentDCCTheme().textColor));
        }
        optionsRow->addWidget(ghostingFrameLabel);

        ghostingFrameCountSpin_ = new QSpinBox(owner_);
        ghostingFrameCountSpin_->setRange(1, 5);
        ghostingFrameCountSpin_->setFixedWidth(56);
        ghostingFrameCountSpin_->setToolTip(QStringLiteral("Nearby keyframe count"));
        ghostingFrameCountSpin_->setAccessibleName(QStringLiteral("Ghost frame count"));
        ghostingFrameCountSpin_->setAccessibleDescription(
            QStringLiteral("Set how many nearby keyframes are shown as ghosts"));
        if (auto* settings = ArtifactCore::ArtifactAppSettings::instance()) {
            ghostingFrameCountSpin_->setValue(settings->timelineGhostingFrameCount());
        } else {
            ghostingFrameCountSpin_->setValue(3);
        }
        ghostingFrameCountSpin_->setEnabled(ghostingCheckbox_->isChecked());
        optionsRow->addWidget(ghostingFrameCountSpin_);

        auto* ghostingOpacityLabel = new QLabel(QStringLiteral("Opacity"), owner_);
        {
            QFont font = ghostingOpacityLabel->font();
            font.setPointSize(9);
            ghostingOpacityLabel->setFont(font);
            ghostingOpacityLabel->setFixedHeight(24);
            applyThemeTextPalette(ghostingOpacityLabel, QColor(ArtifactCore::currentDCCTheme().textColor));
        }
        optionsRow->addWidget(ghostingOpacityLabel);

        ghostingOpacitySpin_ = new QSpinBox(owner_);
        ghostingOpacitySpin_->setRange(4, 40);
        ghostingOpacitySpin_->setFixedWidth(56);
        ghostingOpacitySpin_->setToolTip(QStringLiteral("Ghost marker opacity percent"));
        ghostingOpacitySpin_->setAccessibleName(QStringLiteral("Ghost marker opacity"));
        ghostingOpacitySpin_->setAccessibleDescription(
            QStringLiteral("Set the opacity of nearby keyframe ghost markers"));
        if (auto* settings = ArtifactCore::ArtifactAppSettings::instance()) {
            ghostingOpacitySpin_->setValue(settings->timelineGhostingOpacity());
        } else {
            ghostingOpacitySpin_->setValue(18);
        }
        ghostingOpacitySpin_->setEnabled(ghostingCheckbox_->isChecked());
        optionsRow->addWidget(ghostingOpacitySpin_);

        auto* keyingSetLabel = new QLabel(QStringLiteral("Keying Set"), owner_);
        {
            QFont font = keyingSetLabel->font();
            font.setPointSize(9);
            keyingSetLabel->setFont(font);
            keyingSetLabel->setFixedHeight(24);
            applyThemeTextPalette(keyingSetLabel, QColor(ArtifactCore::currentDCCTheme().textColor));
        }
        optionsRow->addWidget(keyingSetLabel);

        keyingSetCombo_ = new QComboBox(owner_);
        keyingSetCombo_->setAccessibleName(QStringLiteral("Keying Set"));
        keyingSetCombo_->setAccessibleDescription(
            QStringLiteral("Choose which property set is used for automatic keyframes"));
        keyingSetCombo_->setFixedSize(132, 24);
        keyingSetCombo_->addItem(QStringLiteral("All Keyable"));
        keyingSetCombo_->addItem(QStringLiteral("Transform Only"));
        keyingSetCombo_->addItem(QStringLiteral("Custom"));
        {
            QPalette pal = keyingSetCombo_->palette();
            pal.setColor(QPalette::Window, QColor(ArtifactCore::currentDCCTheme().secondaryBackgroundColor));
            pal.setColor(QPalette::Base, QColor(ArtifactCore::currentDCCTheme().backgroundColor));
            pal.setColor(QPalette::Button, QColor(ArtifactCore::currentDCCTheme().secondaryBackgroundColor));
            pal.setColor(QPalette::ButtonText, QColor(ArtifactCore::currentDCCTheme().textColor));
            pal.setColor(QPalette::WindowText, QColor(ArtifactCore::currentDCCTheme().textColor));
            pal.setColor(QPalette::Text, QColor(ArtifactCore::currentDCCTheme().textColor));
            pal.setColor(QPalette::Highlight, QColor(ArtifactCore::currentDCCTheme().selectionColor));
            pal.setColor(QPalette::HighlightedText, QColor(ArtifactCore::currentDCCTheme().backgroundColor));
            keyingSetCombo_->setPalette(pal);
            keyingSetCombo_->setAutoFillBackground(true);
            if (auto* view = keyingSetCombo_->view()) {
                view->setPalette(pal);
                if (auto* viewport = view->viewport()) {
                    viewport->setPalette(pal);
                }
            }
        }
        if (auto* settings = ArtifactCore::ArtifactAppSettings::instance()) {
            const QString mode = settings->timelineKeyingSetModeText();
            const int modeIndex =
                mode.compare(QStringLiteral("Transform Only"), Qt::CaseInsensitive) == 0 ? 1 :
                mode.compare(QStringLiteral("Custom"), Qt::CaseInsensitive) == 0 ? 2 : 0;
            keyingSetCombo_->setCurrentIndex(modeIndex);
        }
        optionsRow->addWidget(keyingSetCombo_);

        keyingSetPathsEdit_ = new QLineEdit(owner_);
        keyingSetPathsEdit_->setPlaceholderText(QStringLiteral("Custom paths, comma-separated"));
        keyingSetPathsEdit_->setFixedSize(220, 24);
        keyingSetPathsEdit_->setToolTip(QStringLiteral("Only used when Keying Set is Custom"));
        keyingSetPathsEdit_->setAccessibleName(QStringLiteral("Custom Keying Set paths"));
        keyingSetPathsEdit_->setAccessibleDescription(
            QStringLiteral("Enter comma-separated property paths for the custom Keying Set"));
        {
            QPalette pal = keyingSetPathsEdit_->palette();
            pal.setColor(QPalette::Window, QColor(ArtifactCore::currentDCCTheme().backgroundColor));
            pal.setColor(QPalette::Base, QColor(ArtifactCore::currentDCCTheme().backgroundColor));
            pal.setColor(QPalette::Text, QColor(ArtifactCore::currentDCCTheme().textColor));
            pal.setColor(QPalette::WindowText, QColor(ArtifactCore::currentDCCTheme().textColor));
            pal.setColor(QPalette::Highlight, QColor(ArtifactCore::currentDCCTheme().selectionColor));
            pal.setColor(QPalette::HighlightedText, QColor(ArtifactCore::currentDCCTheme().backgroundColor));
            keyingSetPathsEdit_->setPalette(pal);
        }
        if (auto* settings = ArtifactCore::ArtifactAppSettings::instance()) {
            keyingSetPathsEdit_->setText(settings->timelineCustomKeyingSetPropertyPaths().join(QStringLiteral(", ")));
        }
        keyingSetPathsEdit_->setEnabled(keyingSetCombo_->currentIndex() == 2);
        keyingSetPathsEdit_->setVisible(keyingSetCombo_->currentIndex() == 2);
        optionsRow->addWidget(keyingSetPathsEdit_);

        mutePreviewCheckbox_ = new QCheckBox(QStringLiteral("Mute Preview"), owner_);
        mutePreviewCheckbox_->setAccessibleName(QStringLiteral("Mute preview audio"));
        mutePreviewCheckbox_->setAccessibleDescription(
            QStringLiteral("Mute audio during playback preview"));
        {
            QFont font = mutePreviewCheckbox_->font();
            font.setPointSize(9);
            mutePreviewCheckbox_->setFont(font);
        QPalette pal = mutePreviewCheckbox_->palette();
        pal.setColor(QPalette::WindowText, QColor(ArtifactCore::currentDCCTheme().textColor));
        mutePreviewCheckbox_->setPalette(pal);
        mutePreviewCheckbox_->setFixedHeight(24);
        mutePreviewCheckbox_->setToolTip(QStringLiteral("Mute audio during playback preview"));
    }
    optionsRow->addWidget(mutePreviewCheckbox_);
        clearRamPreviewButton_->setIconSize(QSize(16, 16));
        optionsRow->addStretch(1);
        optionsSurfaceLayout->addLayout(optionsRow);

        auto* actionsRow = new QHBoxLayout();
        actionsRow->setContentsMargins(0, 0, 0, 0);
        actionsRow->setSpacing(10);
        actionsRow->addWidget(previewWorkAreaButton_);
        actionsRow->addWidget(clearRamPreviewButton_);
        actionsRow->addSpacing(8);

        auto* rangeLabel = new QLabel(QStringLiteral("再生範囲:"), owner_);
        {
            QFont font = rangeLabel->font();
            font.setPointSize(9);
            rangeLabel->setFont(font);
            rangeLabel->setFixedHeight(24);
            applyThemeTextPalette(rangeLabel, QColor(ArtifactCore::currentDCCTheme().textColor));
        }
        actionsRow->addWidget(rangeLabel);

        playbackRangeCombo_ = new QComboBox(owner_);
        playbackRangeCombo_->setFixedSize(140, 24);
        playbackRangeCombo_->addItem(QStringLiteral("コンポジション全体"), QVariant::fromValue(PlaybackRangeMode::All));
        playbackRangeCombo_->addItem(QStringLiteral("ワークエリア"), QVariant::fromValue(PlaybackRangeMode::WorkArea));
        playbackRangeCombo_->addItem(QStringLiteral("選択範囲（未実装）"), QVariant::fromValue(PlaybackRangeMode::Selection));
        // Selection range is not implemented in the playback service yet;
        // disable the choice with the reason visible instead of leaving a
        // dead option that silently behaves like the full composition.
        if (auto *rangeModel = qobject_cast<QStandardItemModel *>(
                playbackRangeCombo_->model())) {
            if (auto *selectionItem = rangeModel->item(playbackRangeCombo_->count() - 1)) {
                selectionItem->setEnabled(false);
            }
        }
        {
            QPalette pal = playbackRangeCombo_->palette();
            pal.setColor(QPalette::Window, QColor(ArtifactCore::currentDCCTheme().secondaryBackgroundColor));
            pal.setColor(QPalette::Base, QColor(ArtifactCore::currentDCCTheme().backgroundColor));
            pal.setColor(QPalette::Button, QColor(ArtifactCore::currentDCCTheme().secondaryBackgroundColor));
            pal.setColor(QPalette::ButtonText, QColor(ArtifactCore::currentDCCTheme().textColor));
            pal.setColor(QPalette::WindowText, QColor(ArtifactCore::currentDCCTheme().textColor));
            pal.setColor(QPalette::Text, QColor(ArtifactCore::currentDCCTheme().textColor));
            pal.setColor(QPalette::Highlight, QColor(ArtifactCore::currentDCCTheme().selectionColor));
            pal.setColor(QPalette::HighlightedText, QColor(ArtifactCore::currentDCCTheme().backgroundColor));
            playbackRangeCombo_->setPalette(pal);
            playbackRangeCombo_->setAutoFillBackground(true);
            if (auto* view = playbackRangeCombo_->view()) {
                view->setPalette(pal);
                if (auto* viewport = view->viewport()) {
                    viewport->setPalette(pal);
                }
            }
        }
        actionsRow->addWidget(playbackRangeCombo_);
        actionsRow->addStretch(1);
        optionsSurfaceLayout->addLayout(actionsRow);

        auto* skipRow = new QHBoxLayout();
        skipRow->setContentsMargins(0, 0, 0, 0);
        skipRow->setSpacing(8);

        auto* skipLabel = new QLabel(QStringLiteral("再生モード:"), owner_);
        {
            QFont font = skipLabel->font();
            font.setPointSize(9);
            skipLabel->setFont(font);
            skipLabel->setFixedHeight(24);
            applyThemeTextPalette(skipLabel, QColor(ArtifactCore::currentDCCTheme().textColor));
        }
        skipRow->addWidget(skipLabel);

        playbackSkipCombo_ = new QComboBox(owner_);
        playbackSkipCombo_->setFixedSize(140, 24);
        playbackSkipCombo_->addItem(QStringLiteral("全フレーム"), QVariant::fromValue(PlaybackSkipMode::None));
        playbackSkipCombo_->addItem(QStringLiteral("1/2 スキップ"), QVariant::fromValue(PlaybackSkipMode::Skip1));
        playbackSkipCombo_->addItem(QStringLiteral("1/4 スキップ"), QVariant::fromValue(PlaybackSkipMode::Skip3));
        {
            QPalette pal = playbackSkipCombo_->palette();
            pal.setColor(QPalette::Window, QColor(ArtifactCore::currentDCCTheme().secondaryBackgroundColor));
            pal.setColor(QPalette::Base, QColor(ArtifactCore::currentDCCTheme().backgroundColor));
            pal.setColor(QPalette::Button, QColor(ArtifactCore::currentDCCTheme().secondaryBackgroundColor));
            pal.setColor(QPalette::ButtonText, QColor(ArtifactCore::currentDCCTheme().textColor));
            pal.setColor(QPalette::WindowText, QColor(ArtifactCore::currentDCCTheme().textColor));
            pal.setColor(QPalette::Text, QColor(ArtifactCore::currentDCCTheme().textColor));
            pal.setColor(QPalette::Highlight, QColor(ArtifactCore::currentDCCTheme().selectionColor));
            pal.setColor(QPalette::HighlightedText, QColor(ArtifactCore::currentDCCTheme().backgroundColor));
            playbackSkipCombo_->setPalette(pal);
            playbackSkipCombo_->setAutoFillBackground(true);
            if (auto* view = playbackSkipCombo_->view()) {
                view->setPalette(pal);
                if (auto* viewport = view->viewport()) {
                    viewport->setPalette(pal);
                }
            }
        }
        skipRow->addWidget(playbackSkipCombo_);
        skipRow->addStretch(1);
        optionsSurfaceLayout->addLayout(skipRow);
        mainLayout->addWidget(optionsSurface);

        // Compact range row directly beneath the scrubber.
        actionsRow->removeWidget(previewWorkAreaButton_);
        actionsRow->removeWidget(clearRamPreviewButton_);
        actionsRow->insertWidget(2, inWidget);
        actionsRow->insertWidget(3, outWidget);
        actionsRow->insertWidget(4, clearInOutButton_);
        actionsRow->addWidget(previewWorkAreaButton_);
        optionsSurfaceLayout->removeItem(actionsRow);
        optionsSurfaceLayout->insertLayout(0, actionsRow);
        inButton_->setText(QStringLiteral("Set In"));
        outButton_->setText(QStringLiteral("Set Out"));
        for (auto* button : {inButton_, outButton_}) {
            button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
            button->setFixedSize(78, 28);
            button->setIconSize(QSize(16, 16));
        }
        inTimecodeLabel_->show();
        outTimecodeLabel_->show();
        optionsRow->removeWidget(mutePreviewCheckbox_);
        transportRow->addWidget(mutePreviewCheckbox_);
        skipRow->removeWidget(skipLabel);
        skipRow->removeWidget(playbackSkipCombo_);
        optionsRow->insertWidget(1, skipLabel);
        optionsRow->insertWidget(2, playbackSkipCombo_);
        skipRow->addWidget(clearRamPreviewButton_);

        const auto addSettingsMenu = [&](const QString& title,
                                          const QList<QWidget*>& controls) {
            auto* button = new QToolButton(optionsSurface);
            button->setText(title + QStringLiteral(" ▾"));
            button->setAccessibleName(title);
            button->setPopupMode(QToolButton::InstantPopup);
            auto* menu = new QMenu(button);
            auto* action = new QWidgetAction(menu);
            auto* content = new QWidget(menu);
            auto* form = new QVBoxLayout(content);
            form->setContentsMargins(12, 10, 12, 10);
            form->setSpacing(8);
            for (auto* control : controls) {
                optionsRow->removeWidget(control);
                form->addWidget(control);
            }
            action->setDefaultWidget(content);
            menu->addAction(action);
            button->setMenu(menu);
            optionsRow->insertWidget(optionsRow->count() - 1, button);
        };
        addSettingsMenu(QStringLiteral("Auto-Key settings"),
            {autoKeyScopeCombo_, keyingSetLabel, keyingSetCombo_, keyingSetPathsEdit_});
        addSettingsMenu(QStringLiteral("Ghosting settings"),
            {ghostingFrameLabel, ghostingFrameCountSpin_, ghostingOpacityLabel, ghostingOpacitySpin_});

        connectSignals();
    }
    
    QToolButton* createToolButton(const QStringList& iconNames, const QString& tooltip, int shortcut)
    {
        auto* button = new PlaybackTransportButton();
        button->setIcon(loadIconWithFallback(iconNames));
        button->setIconSize(QSize(22, 22));
        button->setToolTip(tooltip);
        button->setAccessibleName(tooltip);
        button->setAccessibleDescription(
            QStringLiteral("Playback control: %1").arg(tooltip));
        const int targetSize = Accessibility::scaledSize(32);
        button->setFixedSize(targetSize, targetSize);
        button->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        applyThemeTextPalette(button, QColor(ArtifactCore::currentDCCTheme().textColor));
        
        if (shortcut != 0) {
            button->setShortcut(QKeySequence(shortcut));
        }
        
        return button;
    }

    ArtifactToneLabel* createToneLabel(const QString& text, const QString& tooltip, ArtifactTextTone tone)
    {
        auto* label = new ArtifactToneLabel(owner_);
        label->setText(text);
        label->setTone(tone);
        label->setToolTip(tooltip);
        label->setAlignment(Qt::AlignVCenter | Qt::AlignLeft);
        return label;
    }

    QToolButton* createTextToolButton(const QString& text, const QString& tooltip, bool checkable)
    {
        auto* button = createToolButton(QStringList{}, tooltip, 0);
        button->setText(text);
        button->setCheckable(checkable);
        button->setFixedSize(56, 32);
        button->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        button->setIcon(QIcon());
        button->setToolButtonStyle(Qt::ToolButtonTextOnly);
        QFont font = button->font();
        font.setPointSize(11);
        font.setWeight(QFont::DemiBold);
        button->setFont(font);
        applyThemeTextPalette(button, QColor(ArtifactCore::currentDCCTheme().textColor));
        return button;
    }

    QLabel* createLabel(const QString& text, const QString& tooltip)
    {
        auto* label = new QLabel(text, owner_);
        label->setToolTip(tooltip);
        label->setAlignment(Qt::AlignVCenter | Qt::AlignLeft);
        QFont font = label->font();
        font.setPointSize(12);
        font.setWeight(QFont::DemiBold);
        label->setFont(font);
        applyThemeTextPalette(label, QColor(ArtifactCore::currentDCCTheme().textColor));
        return label;
    }

    void updateSpeedPresetButtons(float speed)
    {
        const auto setChecked = [](QToolButton* button, bool checked) {
            if (!button) return;
            button->blockSignals(true);
            button->setChecked(checked);
            button->blockSignals(false);
        };
        setChecked(speedQuarterButton_, std::abs(speed - 0.25f) < 0.001f);
        setChecked(speedHalfButton_, std::abs(speed - 0.5f) < 0.001f);
        setChecked(speedOneButton_, std::abs(speed - 1.0f) < 0.001f);
        playbackSpeed_ = speed;
        if (speedMenuButton_) speedMenuButton_->setText(formatSpeedLabel(speed) + QStringLiteral(" ▾"));
        if (timecodeFrame_) {
            timecodeFrame_->setToolTip(QStringLiteral("Playback speed: %1").arg(formatSpeedLabel(speed)));
        }
    }

    void updateFrameWidgets()
    {
        if (!owner_) {
            return;
        }
        const auto* service = ArtifactPlaybackService::instance();
        const FrameRate fpsRate = service ? service->frameRate() : FrameRate(30.0f);
        const float fps = safePlaybackFrameRate(fpsRate.framerate());
        const FrameRange range = service ? service->frameRange() : FrameRange(FramePosition(0), FramePosition(300));
        const FramePosition current = service ? service->currentFrame() : FramePosition(0);
        const FramePosition playableEnd = service ? service->playableEndFrame() : FramePosition(299);

        const qint64 startFrame = std::min(range.start(), range.end());
        const qint64 endFrame = playableEnd.framePosition();
        const qint64 clampedCurrent = std::clamp(current.framePosition(), startFrame, endFrame);

        if (scrubSlider_) {
            QSignalBlocker blocker(scrubSlider_);
            scrubSlider_->setRange(static_cast<int>(startFrame), static_cast<int>(std::max(startFrame, endFrame)));
            scrubSlider_->setValue(static_cast<int>(clampedCurrent));
            const qint64 frameSpan = std::max<qint64>(1, endFrame - startFrame);
            scrubSlider_->setTickInterval(
                static_cast<int>(std::max<qint64>(1, frameSpan / 5)));
        }

        for (std::size_t i = 0; i < scrubRulerLabels_.size(); ++i) {
            if (!scrubRulerLabels_[i]) {
                continue;
            }
            const qint64 frameSpan = std::max<qint64>(0, endFrame - startFrame);
            const qint64 frame = startFrame +
                static_cast<qint64>(std::llround(
                    static_cast<double>(frameSpan) * static_cast<double>(i) /
                    static_cast<double>(scrubRulerLabels_.size() - 1)));
            scrubRulerLabels_[i]->setText(formatTimecode(frame, fps));
        }

        if (timecodeFrame_) {
            QString inText = formatTimecode(startFrame, fps);
            QString outText = formatTimecode(endFrame, fps);
            QString currentText = QStringLiteral("00:00:00:00");
            QString endText = QStringLiteral("00:00:00:00");
            if (const auto inPoint =
                    service ? service->inPoint() : std::optional<FramePosition>{}) {
                inText = formatTimecode(inPoint->framePosition(), fps);
            }
            if (const auto outPoint =
                    service ? service->outPoint() : std::optional<FramePosition>{}) {
                outText = formatTimecode(outPoint->framePosition(), fps);
            }
            currentText = formatTimecode(clampedCurrent, fps);
            endText = formatTimecode(endFrame, fps);
            timecodeFrame_->setCurrentFrameText(currentText);
            timecodeFrame_->setEndFrameText(endText);
            timecodeFrame_->setRangeTexts(inText, outText);
            
            if (inTimecodeLabel_) {
                inTimecodeLabel_->setText(inText);
            }
            if (outTimecodeLabel_) {
                outTimecodeLabel_->setText(outText);
            }
        }
    }

    void updateFrameWidgetsCoalesced(bool force = false)
    {
        const auto* service = ArtifactPlaybackService::instance();
        const FramePosition current = service ? service->currentFrame() : FramePosition(0);
        const bool playing = service && service->isPlaying();
        constexpr qint64 kPlaybackUiUpdateIntervalMs = 16;

        if (!force && current.framePosition() == lastDisplayedFrame_) {
            return;
        }
        if (!force && playing && frameWidgetUpdateTimer_.isValid() &&
            frameWidgetUpdateTimer_.elapsed() < kPlaybackUiUpdateIntervalMs) {
            return;
        }

        if (frameWidgetUpdateTimer_.isValid()) {
            frameWidgetUpdateTimer_.restart();
        } else {
            frameWidgetUpdateTimer_.start();
        }
        lastDisplayedFrame_ = current.framePosition();
        updateFrameWidgets();
    }

    void connectSignals()
    {
        // 再生制御
        QObject::connect(playButton_, &QToolButton::clicked, owner_, [this]() {
            handlePlayButtonClicked();
        });

        QObject::connect(stopButton_, &QToolButton::clicked, owner_, [this]() {
            handleStopButtonClicked();
        });
        
        // シーク操作
        QObject::connect(seekStartButton_, &QToolButton::clicked, owner_, [this]() {
            handleSeekStartClicked();
        });
        
        QObject::connect(seekEndButton_, &QToolButton::clicked, owner_, [this]() {
            handleSeekEndClicked();
        });
        
        // フレーム操作
        QObject::connect(stepBackwardButton_, &QToolButton::clicked, owner_, [this]() {
            handleStepBackwardClicked();
        });
        
        QObject::connect(stepForwardButton_, &QToolButton::clicked, owner_, [this]() {
            handleStepForwardClicked();
        });
        
        // オプション
        QObject::connect(loopButton_, &QToolButton::toggled, owner_, [this](bool checked) {
            handleLoopToggled(checked);
        });
        
        QObject::connect(inButton_, &QToolButton::clicked, owner_, [this]() {
            handleInButtonClicked();
        });
        
        QObject::connect(outButton_, &QToolButton::clicked, owner_, [this]() {
            handleOutButtonClicked();
        });

        QObject::connect(clearInOutButton_, &QToolButton::clicked, owner_, [this]() {
            handleClearInOutClicked();
        });

        QObject::connect(mutePreviewCheckbox_, &QCheckBox::toggled, owner_, [this](bool checked) {
            if (auto* svc = ArtifactPlaybackService::instance()) {
                svc->setAudioMasterMuted(checked);
            }
        });

        QObject::connect(autoKeyCheckbox_, &QCheckBox::toggled, owner_, [this](bool checked) {
            if (auto* settings = ArtifactCore::ArtifactAppSettings::instance()) {
                settings->setTimelineAutoKeyEnabled(checked);
            }
        });

        QObject::connect(autoKeyScopeCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), owner_,
                         [this](int index) {
                             if (auto* settings = ArtifactCore::ArtifactAppSettings::instance()) {
                                 const QString scope =
                                     index == 1 ? QStringLiteral("Current Layer") :
                                     index == 2 ? QStringLiteral("Selected Layers") :
                                                  QStringLiteral("Global");
                                 settings->setTimelineAutoKeyScopeText(scope);
                             }
                         });

        QObject::connect(ghostingCheckbox_, &QCheckBox::toggled, owner_, [this](bool checked) {
            if (auto* settings = ArtifactCore::ArtifactAppSettings::instance()) {
                settings->setTimelineGhostingEnabled(checked);
            }
            if (ghostingFrameCountSpin_) {
                ghostingFrameCountSpin_->setEnabled(checked);
            }
            if (ghostingOpacitySpin_) {
                ghostingOpacitySpin_->setEnabled(checked);
            }
        });

        QObject::connect(ghostingFrameCountSpin_, QOverload<int>::of(&QSpinBox::valueChanged), owner_,
                         [this](int value) {
                             if (auto* settings = ArtifactCore::ArtifactAppSettings::instance()) {
                                 settings->setTimelineGhostingFrameCount(value);
                             }
                         });

        QObject::connect(ghostingOpacitySpin_, QOverload<int>::of(&QSpinBox::valueChanged), owner_,
                         [this](int value) {
                             if (auto* settings = ArtifactCore::ArtifactAppSettings::instance()) {
                                 settings->setTimelineGhostingOpacity(value);
                             }
                         });

        QObject::connect(keyingSetCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), owner_,
                         [this](int index) {
                             if (auto* settings = ArtifactCore::ArtifactAppSettings::instance()) {
                                 const QString mode =
                                     index == 1 ? QStringLiteral("Transform Only") :
                                     index == 2 ? QStringLiteral("Custom") :
                                                  QStringLiteral("All Keyable");
                                 settings->setTimelineKeyingSetModeText(mode);
                             }
                             if (keyingSetPathsEdit_) {
                                 keyingSetPathsEdit_->setEnabled(index == 2);
                                 keyingSetPathsEdit_->setVisible(index == 2);
                             }
                         });

        QObject::connect(keyingSetPathsEdit_, &QLineEdit::editingFinished, owner_, [this]() {
            if (auto* settings = ArtifactCore::ArtifactAppSettings::instance()) {
                const QStringList paths =
                    keyingSetPathsEdit_->text().split(QStringLiteral(","), Qt::SkipEmptyParts);
                QStringList normalized;
                normalized.reserve(paths.size());
                for (const auto& path : paths) {
                    const QString trimmed = path.trimmed();
                    if (!trimmed.isEmpty()) {
                        normalized.push_back(trimmed);
                    }
                }
                settings->setTimelineCustomKeyingSetPropertyPaths(normalized);
                if (keyingSetCombo_ && keyingSetCombo_->currentIndex() != 2) {
                    const QSignalBlocker blocker(keyingSetCombo_);
                    keyingSetCombo_->setCurrentIndex(2);
                    settings->setTimelineKeyingSetModeText(QStringLiteral("Custom"));
                }
                if (keyingSetPathsEdit_) {
                    keyingSetPathsEdit_->setEnabled(true);
                }
                if (keyingSetPathsEdit_) {
                    const QSignalBlocker blocker(keyingSetPathsEdit_);
                    keyingSetPathsEdit_->setText(normalized.join(QStringLiteral(", ")));
                }
            }
        });

        QObject::connect(speedQuarterButton_, &QToolButton::clicked, owner_, [this]() {
            handleSpeedPresetClicked(0.25f);
        });
        QObject::connect(speedHalfButton_, &QToolButton::clicked, owner_, [this]() {
            handleSpeedPresetClicked(0.5f);
        });
        QObject::connect(speedOneButton_, &QToolButton::clicked, owner_, [this]() {
            handleSpeedPresetClicked(1.0f);
        });

        QObject::connect(ramCacheCheckbox_, &QCheckBox::toggled, owner_, [](bool checked) {
            if (auto* service = ArtifactPlaybackService::instance()) {
                service->setRamPreviewEnabled(checked);
            }
        });

        QObject::connect(previewWorkAreaButton_, &QToolButton::clicked, owner_, [this]() {
            if (auto* service = ArtifactPlaybackService::instance()) {
                service->setRamPreviewEnabled(true);
                if (auto composition = service->currentComposition()) {
                    service->setRamPreviewRange(composition->workAreaRange());
                } else {
                    service->prewarmRamPreviewAroundCurrentFrame();
                }
                service->play();
            }
        });

        QObject::connect(clearRamPreviewButton_, &QToolButton::clicked, owner_, [this]() {
            if (auto* service = ArtifactPlaybackService::instance()) {
                service->clearRamPreviewCache();
            }
        });

        QObject::connect(playbackRangeCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), owner_, [this](int index) {
            if (auto* service = ArtifactPlaybackService::instance()) {
                PlaybackRangeMode mode = playbackRangeCombo_->itemData(index).value<PlaybackRangeMode>();
                service->setPlaybackRangeMode(mode);
            }
        });

        QObject::connect(playbackSkipCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), owner_, [this](int index) {
            if (auto* service = ArtifactPlaybackService::instance()) {
                PlaybackSkipMode mode = playbackSkipCombo_->itemData(index).value<PlaybackSkipMode>();
                service->setPlaybackSkipMode(mode);
            }
        });

        if (keyingSetPathsEdit_) {
            keyingSetPathsEdit_->setEnabled(keyingSetCombo_ && keyingSetCombo_->currentIndex() == 2);
        }

        QObject::connect(scrubSlider_, &QSlider::valueChanged, owner_, [this](int value) {
            if (auto* service = ArtifactPlaybackService::instance()) {
                service->goToFrame(FramePosition(value));
            }
            updateFrameWidgets();
        });
        
        // サービスからの状態更新は internal event bus に集約する
        eventBusSubscriptions_.push_back(eventBus_.subscribe<PlaybackStateChangedEvent>(
            [this](const PlaybackStateChangedEvent& event) {
                updatePlaybackState(event.state);
            }));
        eventBusSubscriptions_.push_back(eventBus_.subscribe<FrameChangedEvent>(
            [this](const FrameChangedEvent&) {
                updateFrameWidgetsCoalesced(false);
            }));
        eventBusSubscriptions_.push_back(eventBus_.subscribe<PlaybackFrameRangeChangedEvent>(
            [this](const PlaybackFrameRangeChangedEvent&) {
                updateFrameWidgetsCoalesced(true);
            }));
        eventBusSubscriptions_.push_back(eventBus_.subscribe<PlaybackSpeedChangedEvent>(
            [this](const PlaybackSpeedChangedEvent& event) {
                updateSpeedPresetButtons(event.speed);
            }));
        eventBusSubscriptions_.push_back(eventBus_.subscribe<PlaybackLoopingChangedEvent>(
            [this](const PlaybackLoopingChangedEvent& event) {
                isLooping_ = event.loop;
                if (loopButton_) {
                    loopButton_->blockSignals(true);
                    loopButton_->setChecked(event.loop);
                    loopButton_->blockSignals(false);
                }
            }));
        eventBusSubscriptions_.push_back(eventBus_.subscribe<PlaybackCompositionChangedEvent>(
            [this](const PlaybackCompositionChangedEvent&) {
                syncFromService();
            }));
        eventBusSubscriptions_.push_back(eventBus_.subscribe<PlaybackInOutPointsChangedEvent>(
            [this](const PlaybackInOutPointsChangedEvent&) {
                updateFrameWidgetsCoalesced(true);
            }));

        eventBusSubscriptions_.push_back(
            eventBus_.subscribe<PlaybackRamPreviewStateChangedEvent>(
                [this](const PlaybackRamPreviewStateChangedEvent& event) {
                    if (ramCacheCheckbox_) {
                        QSignalBlocker blocker(ramCacheCheckbox_);
                        ramCacheCheckbox_->setChecked(event.enabled);
                    }
                }));
    }
    
    void handlePlayButtonClicked()
    {
        if (auto* active = ArtifactActiveContextService::instance()) {
            active->togglePlayPause();
        } else if (auto* service = ArtifactPlaybackService::instance()) {
            if (service->isPlaying()) {
                service->pause();
            } else {
                service->play();
            }
        }
    }
    
    void handlePauseButtonClicked()
    {
        if (auto* active = ArtifactActiveContextService::instance()) {
            active->pause();
        } else if (auto* service = ArtifactPlaybackService::instance()) {
            service->pause();
        }
    }
    
    void handleStopButtonClicked()
    {
        if (auto* active = ArtifactActiveContextService::instance()) {
            active->stop();
        } else if (auto* service = ArtifactPlaybackService::instance()) {
            service->stop();
        }
    }
    
    void handleSeekStartClicked()
    {
        if (auto* service = ArtifactPlaybackService::instance()) {
            service->goToStartFrame();
        }
    }
    
    void handleSeekEndClicked()
    {
        if (auto* service = ArtifactPlaybackService::instance()) {
            service->goToEndFrame();
        }
    }
    
    void handleSeekPreviousClicked()
    {
        if (auto* service = ArtifactPlaybackService::instance()) {
            service->goToPreviousMarker();
        }
    }
    
    void handleSeekNextClicked()
    {
        if (auto* service = ArtifactPlaybackService::instance()) {
            service->goToNextMarker();
        }
    }
    
    void handleStepBackwardClicked()
    {
        if (auto* service = ArtifactPlaybackService::instance()) {
            const bool shift = QGuiApplication::keyboardModifiers() & Qt::ShiftModifier;
            const int steps = shift ? 5 : 1;
            for (int i = 0; i < steps; ++i) service->goToPreviousFrame();
        }
    }
    
    void handleStepForwardClicked()
    {
        if (auto* service = ArtifactPlaybackService::instance()) {
            const bool shift = QGuiApplication::keyboardModifiers() & Qt::ShiftModifier;
            const int steps = shift ? 5 : 1;
            for (int i = 0; i < steps; ++i) service->goToNextFrame();
        }
    }
    
    void handleLoopToggled(bool enabled)
    {
        if (auto* service = ArtifactPlaybackService::instance()) {
            service->setLooping(enabled);
        }
        isLooping_ = enabled;
    }
    
    void handleInButtonClicked()
    {
        if (auto* service = ArtifactPlaybackService::instance()) {
            service->setInPointAtCurrentFrame();
        }
    }
    
    void handleOutButtonClicked()
    {
        if (auto* service = ArtifactPlaybackService::instance()) {
            service->setOutPointAtCurrentFrame();
        }
    }
    
    void handleClearInOutClicked()
    {
        if (auto* service = ArtifactPlaybackService::instance()) {
            service->clearInOutPoints();
        }
    }

    void handleSpeedPresetClicked(float speed)
    {
        if (auto* service = ArtifactPlaybackService::instance()) {
            service->setPlaybackSpeed(speed);
        }
        updateSpeedPresetButtons(speed);
    }
    
    void updatePlaybackState(PlaybackState state)
    {
        isPlaying_ = (state == PlaybackState::Playing);
        isPaused_ = (state == PlaybackState::Paused);
        isStopped_ = (state == PlaybackState::Stopped);
        
        // ボタンの状態と外観を更新
        if (playButton_) {
            playButton_->setChecked(isPlaying_);
            playButton_->setIcon(loadIconWithFallback(isPlaying_
                ? QStringList{QStringLiteral("Studio/playback_pause.svg"),
                              QStringLiteral("Studio/playback_pause.svg")}
                : QStringList{QStringLiteral("Studio/playback_play.svg"),
                              QStringLiteral("Studio/playback_play.svg")}));
            playButton_->setToolTip(isPlaying_ ? QStringLiteral("一時停止 (Space)") : QStringLiteral("再生 (Space)"));
        }
        if (pauseButton_) {
            pauseButton_->setEnabled(isPlaying_);
        }
        if (stopButton_) {
            stopButton_->setEnabled(isPlaying_ || isPaused_);
        }
        updateFrameWidgets();
    }
    
    void syncFromService()
    {
        if (auto* service = ArtifactPlaybackService::instance()) {
            updatePlaybackState(service->state());
            isLooping_ = service->isLooping();
            playbackSpeed_ = service->playbackSpeed();
            updateSpeedPresetButtons(playbackSpeed_);
            updateFrameWidgets();
            if (loopButton_) {
                loopButton_->setChecked(isLooping_);
            }
            if (scrubSlider_) {
                QSignalBlocker blocker(scrubSlider_);
                const FrameRange range = service->frameRange();
                const qint64 start = std::min(range.start(), range.end());
                const qint64 end = service->playableEndFrame().framePosition();
                scrubSlider_->setRange(static_cast<int>(start),
                                       static_cast<int>(end));
                scrubSlider_->setValue(static_cast<int>(service->currentFrame().framePosition()));
            }
            if (ramCacheCheckbox_) {
                QSignalBlocker blocker(ramCacheCheckbox_);
                ramCacheCheckbox_->setChecked(service->isRamPreviewEnabled());
            }
            if (previewWorkAreaButton_) {
                previewWorkAreaButton_->setEnabled(service->currentComposition() != nullptr);
            }
            if (clearRamPreviewButton_) {
                clearRamPreviewButton_->setEnabled(service->currentComposition() != nullptr);
            }
            if (playbackRangeCombo_) {
                QSignalBlocker blocker(playbackRangeCombo_);
                int index = playbackRangeCombo_->findData(QVariant::fromValue(service->playbackRangeMode()));
                if (index >= 0) {
                    playbackRangeCombo_->setCurrentIndex(index);
                }
            }
            if (playbackSkipCombo_) {
                QSignalBlocker blocker(playbackSkipCombo_);
                int index = playbackSkipCombo_->findData(QVariant::fromValue(service->playbackSkipMode()));
                if (index >= 0) {
                    playbackSkipCombo_->setCurrentIndex(index);
                }
            }
        }
    }
};

// ============================================================================
// ArtifactPlaybackControlWidget Implementation
// ============================================================================

W_OBJECT_IMPL(ArtifactPlaybackControlWidget)

ArtifactPlaybackControlWidget::ArtifactPlaybackControlWidget(QWidget* parent)
    : QWidget(parent), impl_(new Impl(this))
{
    setAccessibleName(QStringLiteral("Playback Control"));
    setAccessibleDescription(
        QStringLiteral("Control playback, frame navigation, loop range, and speed."));
    setWindowTitle("Playback Control");
    setMinimumHeight(145);
    setAutoFillBackground(true);
    setAttribute(Qt::WA_StyledBackground, true);
    applyPlaybackSurfacePalette(this, playbackSurfacePaletteForTheme(palette()));
    
    impl_->setupUI();
    refreshSurfaceAfterDockLifecycle();
    ensurePolished();
    if (auto* layout = this->layout()) {
        layout->activate();
    }
    impl_->syncFromService();
    updateGeometry();
    update();
}

ArtifactPlaybackControlWidget::~ArtifactPlaybackControlWidget()
{
    delete impl_;
}

bool ArtifactPlaybackControlWidget::event(QEvent* event)
{
    const bool handled = QWidget::event(event);
    if (!event) {
        return handled;
    }

    switch (event->type()) {
    case QEvent::ParentChange:
    case QEvent::Polish:
    case QEvent::PolishRequest:
    case QEvent::Show:
    case QEvent::WinIdChange:
        refreshSurfaceAfterDockLifecycle();
        break;
    default:
        break;
    }

    return handled;
}

void ArtifactPlaybackControlWidget::paintEvent(QPaintEvent* event)
{
    Q_UNUSED(event);
    QPainter painter(this);
    const auto& theme = ArtifactCore::currentDCCTheme();
    painter.fillRect(rect(), QColor(theme.backgroundColor));
}

void ArtifactPlaybackControlWidget::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    refreshSurfaceAfterDockLifecycle();
    QTimer::singleShot(0, this, [this]() {
        refreshSurfaceAfterDockLifecycle();
        update();
    });
}

void ArtifactPlaybackControlWidget::refreshSurfaceAfterDockLifecycle()
{
    setAutoFillBackground(true);
    setAttribute(Qt::WA_StyledBackground, true);
    applyPlaybackSurfacePalette(this, playbackSurfacePaletteForTheme(palette()));
    if (auto* layout = this->layout()) {
        layout->activate();
    }
    for (auto* child : findChildren<QWidget*>()) {
        if (child) {
            child->updateGeometry();
            child->update();
        }
    }
    updateGeometry();
    update();
}

void ArtifactPlaybackControlWidget::play()
{
    impl_->handlePlayButtonClicked();
}

void ArtifactPlaybackControlWidget::pause()
{
    impl_->handlePauseButtonClicked();
}

void ArtifactPlaybackControlWidget::stop()
{
    impl_->handleStopButtonClicked();
}

void ArtifactPlaybackControlWidget::togglePlayPause()
{
    if (impl_->isPlaying_ || impl_->isPaused_) {
        pause();
    } else {
        play();
    }
}

void ArtifactPlaybackControlWidget::seekStart()
{
    impl_->handleSeekStartClicked();
}

void ArtifactPlaybackControlWidget::seekEnd()
{
    impl_->handleSeekEndClicked();
}

void ArtifactPlaybackControlWidget::seekPrevious()
{
    impl_->handleSeekPreviousClicked();
}

void ArtifactPlaybackControlWidget::seekNext()
{
    impl_->handleSeekNextClicked();
}

void ArtifactPlaybackControlWidget::stepForward()
{
    impl_->handleStepForwardClicked();
}

void ArtifactPlaybackControlWidget::stepBackward()
{
    impl_->handleStepBackwardClicked();
}

void ArtifactPlaybackControlWidget::setLoopEnabled(bool enabled)
{
    if (impl_->loopButton_) {
        impl_->loopButton_->setChecked(enabled);
    }
    impl_->handleLoopToggled(enabled);
}

bool ArtifactPlaybackControlWidget::isLoopEnabled() const
{
    return impl_->isLooping_;
}

void ArtifactPlaybackControlWidget::setPlaybackSpeed(float speed)
{
    impl_->playbackSpeed_ = speed;
}

void ArtifactPlaybackControlWidget::setAutoKeyEnabled(bool enabled)
{
  if (impl_->autoKeyCheckbox_) {
    const QSignalBlocker blocker(impl_->autoKeyCheckbox_);
    impl_->autoKeyCheckbox_->setChecked(enabled);
  }
  if (auto* settings = ArtifactCore::ArtifactAppSettings::instance()) {
    settings->setTimelineAutoKeyEnabled(enabled);
  }
}

bool ArtifactPlaybackControlWidget::isAutoKeyEnabled() const
{
  return impl_->autoKeyCheckbox_ && impl_->autoKeyCheckbox_->isChecked();
}

float ArtifactPlaybackControlWidget::playbackSpeed() const
{
    return impl_->playbackSpeed_;
}

bool ArtifactPlaybackControlWidget::isPlaying() const
{
    return impl_->isPlaying_;
}

bool ArtifactPlaybackControlWidget::isPaused() const
{
    return impl_->isPaused_;
}

bool ArtifactPlaybackControlWidget::isStopped() const
{
    return impl_->isStopped_;
}

void ArtifactPlaybackControlWidget::setInPoint()
{
    impl_->handleInButtonClicked();
}

void ArtifactPlaybackControlWidget::setOutPoint()
{
    impl_->handleOutButtonClicked();
}

void ArtifactPlaybackControlWidget::clearInOutPoints()
{
    impl_->handleClearInOutClicked();
}

// ============================================================================
// ArtifactPlaybackInfoWidget::Impl
// ============================================================================

class ArtifactPlaybackInfoWidget::Impl {
public:
    ArtifactPlaybackInfoWidget* owner_;
    
    QLabel* frameLabel_ = nullptr;
    QLabel* speedLabel_ = nullptr;
    QLabel* droppedLabel_ = nullptr;
    
    int64_t currentFrame_ = 0;
    int64_t totalFrames_ = 300;
    float speed_ = 1.0f;
    int64_t droppedFrames_ = 0;
    
    Impl(ArtifactPlaybackInfoWidget* owner)
        : owner_(owner)
    {}
    
    void setupUI()
    {
        auto* layout = new QHBoxLayout(owner_);
        layout->setSpacing(16);
        layout->setContentsMargins(8, 4, 8, 4);
        
        // フレーム表示
        frameLabel_ = createLabel("0 / 300", "現在のフレーム / 総フレーム数");
        frameLabel_->setAccessibleName(QStringLiteral("Current frame"));
        frameLabel_->setAccessibleDescription(
            QStringLiteral("Current frame and total frame count."));
        layout->addWidget(frameLabel_);
        layout->addSpacing(24);
        
        // 速度表示
        speedLabel_ = createLabel("1.00x", "再生速度");
        speedLabel_->setAccessibleName(QStringLiteral("Playback speed status"));
        speedLabel_->setAccessibleDescription(
            QStringLiteral("Current playback speed."));
        layout->addWidget(speedLabel_);
        
        // ドロップフレーム表示
        droppedLabel_ = createLabel("Dropped: 0", "ドロップフレーム数");
        droppedLabel_->setAccessibleName(QStringLiteral("Dropped frames"));
        droppedLabel_->setAccessibleDescription(
            QStringLiteral("Number of dropped playback frames."));
        applyThemeTextPalette(droppedLabel_, QColor(ArtifactCore::currentDCCTheme().textColor), 90);
        layout->addWidget(droppedLabel_);
        
        layout->addStretch();
    }
    
    QLabel* createLabel(const QString& text, const QString& tooltip)
    {
        auto* label = new QLabel(text);
        label->setToolTip(tooltip);
        label->setAlignment(Qt::AlignVCenter | Qt::AlignLeft);
        QFont font = label->font();
        font.setPointSize(12);
        label->setFont(font);
        applyThemeTextPalette(label, QColor(ArtifactCore::currentDCCTheme().textColor));
        return label;
    }
};

// ============================================================================
// ArtifactPlaybackInfoWidget Implementation
// ============================================================================

W_OBJECT_IMPL(ArtifactPlaybackInfoWidget)

ArtifactPlaybackInfoWidget::ArtifactPlaybackInfoWidget(QWidget* parent)
    : QWidget(parent), impl_(new Impl(this))
{
    setAccessibleName(QStringLiteral("Playback information"));
    setAccessibleDescription(
        QStringLiteral("Shows current frame, playback speed, and dropped frames."));
    setMinimumHeight(Accessibility::scaledSize(32));
    impl_->setupUI();
    setAutoFillBackground(false);
}

ArtifactPlaybackInfoWidget::~ArtifactPlaybackInfoWidget()
{
    delete impl_;
}

void ArtifactPlaybackInfoWidget::paintEvent(QPaintEvent* event)
{
    Q_UNUSED(event);
    QPainter painter(this);
    const auto& theme = ArtifactCore::currentDCCTheme();
    painter.fillRect(rect(), QColor(theme.secondaryBackgroundColor));
}

void ArtifactPlaybackInfoWidget::setCurrentFrame(int64_t frame)
{
    impl_->currentFrame_ = frame;
    
    if (impl_->frameLabel_) {
        impl_->frameLabel_->setText(QString("%1 / %2").arg(frame).arg(impl_->totalFrames_));
    }
    
    Q_EMIT frameChanged(frame);
}

void ArtifactPlaybackInfoWidget::setTotalFrames(int64_t frames)
{
    impl_->totalFrames_ = frames;
    setCurrentFrame(impl_->currentFrame_);
}

void ArtifactPlaybackInfoWidget::setFrameRate(float fps)
{
    Q_UNUSED(fps);
}

void ArtifactPlaybackInfoWidget::setPlaybackSpeed(float speed)
{
    impl_->speed_ = speed;
    if (impl_->speedLabel_) {
        QString speedText = speed >= 0 ? QString("%1x").arg(speed, 0, 'f', 2)
                                        : QString("%1x (REV)").arg(std::abs(speed), 0, 'f', 2);
        impl_->speedLabel_->setText(speedText);
    }
}

void ArtifactPlaybackInfoWidget::setDroppedFrames(int64_t count)
{
    impl_->droppedFrames_ = count;
    if (impl_->droppedLabel_) {
        impl_->droppedLabel_->setText(QString("Dropped: %1").arg(count));
    }
}

void ArtifactPlaybackInfoWidget::setEditable(bool editable)
{
    // 将来的にはスピンボックスなどで直接入力可能に
    Q_UNUSED(editable);
}

// ============================================================================
// ArtifactPlaybackSpeedWidget::Impl
// ============================================================================

class ArtifactPlaybackSpeedWidget::Impl {
public:
    ArtifactPlaybackSpeedWidget* owner_;
    
    QSlider* speedSlider_ = nullptr;
    QDoubleSpinBox* speedSpin_ = nullptr;
    QComboBox* presetCombo_ = nullptr;
    
    float currentSpeed_ = 1.0f;
    
    Impl(ArtifactPlaybackSpeedWidget* owner)
        : owner_(owner)
    {}
    
    void setupUI()
    {
        auto* layout = new QHBoxLayout(owner_);
        layout->setSpacing(8);
        layout->setContentsMargins(8, 4, 8, 4);
        
        // プリセットコンボボックス
        presetCombo_ = new QComboBox();
        presetCombo_->addItem("0.25x", 0.25);
        presetCombo_->addItem("0.5x", 0.5);
        presetCombo_->addItem("1.0x", 1.0);
        presetCombo_->addItem("2.0x", 2.0);
        presetCombo_->addItem("-1.0x (REV)", -1.0);
        presetCombo_->setCurrentIndex(2);  // 1.0x
        presetCombo_->setAccessibleName(QStringLiteral("Playback speed preset"));
        presetCombo_->setAccessibleDescription(
            QStringLiteral("Choose a playback speed preset."));
        presetCombo_->setFixedWidth(80);
        layout->addWidget(new QLabel("Speed:"));
        layout->addWidget(presetCombo_);
        
        // スライダー
        speedSlider_ = new QSlider(Qt::Horizontal);
        speedSlider_->setRange(-20, 20);  // -2.0x to 2.0x
        speedSlider_->setValue(10);       // 1.0x
        speedSlider_->setAccessibleName(QStringLiteral("Playback speed slider"));
        speedSlider_->setAccessibleDescription(
            QStringLiteral("Adjust playback speed from reverse to double speed."));
        speedSlider_->setFixedWidth(150);
        layout->addWidget(speedSlider_);
        
        // スピンボックス
        speedSpin_ = new QDoubleSpinBox();
        speedSpin_->setRange(-2.0, 2.0);
        speedSpin_->setSingleStep(0.25);
        speedSpin_->setValue(1.0);
        speedSpin_->setSuffix("x");
        speedSpin_->setAccessibleName(QStringLiteral("Playback speed value"));
        speedSpin_->setAccessibleDescription(
            QStringLiteral("Enter playback speed from negative two to positive two."));
        speedSpin_->setFixedWidth(70);
        layout->addWidget(speedSpin_);
        
        // シグナル接続
        QObject::connect(presetCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            owner_, [this](int index) {
                float speed = presetCombo_->itemData(index).toFloat();
                setPlaybackSpeed(speed);
            });
        
        QObject::connect(speedSlider_, &QSlider::valueChanged,
            owner_, [this](int value) {
                float speed = value / 10.0f;
                if (speedSpin_) {
                    speedSpin_->blockSignals(true);
                    speedSpin_->setValue(speed);
                    speedSpin_->blockSignals(false);
                }
                setPlaybackSpeed(speed);
            });
        
        QObject::connect(speedSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
            owner_, [this](double value) {
                if (speedSlider_) {
                    speedSlider_->blockSignals(true);
                    speedSlider_->setValue(static_cast<int>(value * 10));
                    speedSlider_->blockSignals(false);
                }
                setPlaybackSpeed(static_cast<float>(value));
            });
    }
    
    void setPlaybackSpeed(float speed)
    {
        currentSpeed_ = speed;
        Q_EMIT owner_->speedChanged(speed);
    }
};

// ============================================================================
// ArtifactPlaybackSpeedWidget Implementation
// ============================================================================

W_OBJECT_IMPL(ArtifactPlaybackSpeedWidget)

ArtifactPlaybackSpeedWidget::ArtifactPlaybackSpeedWidget(QWidget* parent)
    : QWidget(parent), impl_(new Impl(this))
{
    setAccessibleName(QStringLiteral("Playback speed"));
    setAccessibleDescription(
        QStringLiteral("Choose and adjust the active playback speed."));
    setMinimumHeight(Accessibility::scaledSize(32));
    impl_->setupUI();
    setAutoFillBackground(false);
}

ArtifactPlaybackSpeedWidget::~ArtifactPlaybackSpeedWidget()
{
    delete impl_;
}

void ArtifactPlaybackSpeedWidget::paintEvent(QPaintEvent* event)
{
    Q_UNUSED(event);
    QPainter painter(this);
    const auto& theme = ArtifactCore::currentDCCTheme();
    painter.fillRect(rect(), QColor(theme.secondaryBackgroundColor));
}

float ArtifactPlaybackSpeedWidget::playbackSpeed() const
{
    return impl_->currentSpeed_;
}

void ArtifactPlaybackSpeedWidget::setPlaybackSpeed(float speed)
{
    impl_->setPlaybackSpeed(speed);
}

void ArtifactPlaybackSpeedWidget::setSpeedPreset(float speed)
{
    if (impl_->presetCombo_) {
        int index = impl_->presetCombo_->findData(speed);
        if (index >= 0) {
            impl_->presetCombo_->setCurrentIndex(index);
        }
    }
    setPlaybackSpeed(speed);
}

} // namespace Artifact

extern "C++" QWidget* Artifact::StartupWidgetFactories::createPlaybackControlWidget(QWidget* parent)
{
  return new Artifact::ArtifactPlaybackControlWidget(parent);
}
