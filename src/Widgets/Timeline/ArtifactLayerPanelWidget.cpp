module;
#include <wobjectimpl.h>
#include <QApplication>
#include <QCoreApplication>
#include <QAction>
#include <QActionGroup>
#include <QPainter>
#include <QColor>
#include <QFontMetrics>
#include <QFont>
#include <QPalette>
#include <QWidget>
#include <QString>
#include <QVector>
#include <QPair>
#include <QMetaType>
#include <QBoxLayout>
#include <QPushButton>
#include <QContextMenuEvent>
#include <QMouseEvent>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QDragLeaveEvent>
#include <QMimeData>
#include <QUrl>
#include <QDebug>
#include <QFileInfo>
#include <QHash>
#include <QSet>
#include <QStringList>
#include <QPolygon>
#include <QIcon>
#include <QtSVG/QSvgRenderer>
#include <QComboBox>
#include <QCheckBox>
#include <QAbstractItemView>
#include <QDesktopServices>
#include <QMessageBox>
#include <QPointer>
#include <QRegularExpression>
#include <QLineEdit>
#include <QKeyEvent>
#include <QFocusEvent>
#include <QWheelEvent>
#include <QInputDialog>
#include <QDialog>
#include <QFormLayout>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QLabel>
#include <QFrame>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QEvent>
#include <QVariant>
#include <QFileDialog>
#include <QDockWidget>
#include <QWidget>
#include <QMetaObject>
#include <QToolTip>
#include <QTimer>
#include <QThread>
#include <QElapsedTimer>
#include <QDrag>
#include <QMenu>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QClipboard>
#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <functional>
#include <limits>
#include <vector>
#include "TimelinePlayheadDraw.hpp"
module Artifact.Widgets.LayerPanelWidget;

import ArtifactCore.Utils.PerformanceProfiler;

import Utils.Path;
import Artifact.Service.Project;
import Artifact.Service.Effect;
import Artifact.Project.Manager;
import Artifact.Application.Manager;
import Artifact.Layers.Selection.Manager;
import Artifact.Widgets.ProjectManagerWidget;
import Artifact.Widgets.AppDialogs;
import Artifact.Widgets.PrecomposeDialog;
import Artifact.Composition.Abstract;
import Artifact.Composition.Nodes;
import Translation.Manager;
import Artifact.Layer.Abstract;
import Artifact.Layer.Abstract.Utilities;
import UI.ShortcutBindings;
import NLE.Core;
import Artifact.Layer.Image;
import Artifact.Layer.Text;
import Artifact.Layer.Shape;
import Artifact.Mask.LayerMask;
import Artifact.Mask.Path;
import Artifact.Layer.Svg;
import Artifact.Layer.Video;
import Artifact.Layer.Audio;
import Artifact.Layer.Camera;
import Artifact.Layer.Light;
import Artifact.Layer.Particle;
import Artifact.Layer.FormParticle;
import Artifact.Layer.Composition;
import Artifact.Layers.SolidImage;
import Artifact.Layers.GaussianSplat;
import Artifact.Layers.Noise;
import Artifact.Layer.Construction;
import Artifact.Layer.Clone;
import Artifact.Layer.Group;
import Layer.Matte;
import Layer.BlendModeInfo;
import Material.Material;
import Artifact.Widgets.LayerAlignmentPresets;
import Artifact.Timeline.KeyframeModel;
import Undo.UndoManager;
import Artifact.Service.Playback;
import Layer.Blend;
import Artifact.Layer.InitParams;
import File.TypeDetector;
import Frame.Rate;
import Artifact.Effect.Abstract;
import Artifact.Layer.Matte;
import Core.ArtifactString;
import Frame.Position;
import Frame.Range;
import Time.Rational;
import Utils.String.UniString;
import Event.Bus;
import Artifact.Event.Layer.Selection.Types;
import Artifact.Event.Layer.Change.Types;
import Artifact.Event.Playback.Types;
import Artifact.Event.Project.State.Types;
import Artifact.Event.Project.Composition.Types;
import Artifact.Event.Timeline.View.Types;
import Artifact.Event.Timeline.Selection.Types;
import Math.Interpolate;
import Artifact.Event.Undo.Types;
import Input.Operator;
import Widgets.Utils.CSS;
import Memory.SharedPtr;

namespace Artifact
{
 using namespace ArtifactCore;

QMessageBox::StandardButton centeredQuestion(QWidget* parent,
                                             const QString& title,
                                             const QString& text);

namespace {
constexpr auto kLayerPanelContext = "Panel.LayerTree";

class TimelineTransitionSnapshotUndoCommand final : public UndoCommand {
public:
  TimelineTransitionSnapshotUndoCommand(
      const ArtifactCompositionPtr& composition,
      QVector<CompositionTimelineTransition> before,
      QVector<CompositionTimelineTransition> after,
      QString label)
      : composition_(composition), before_(std::move(before)),
        after_(std::move(after)), label_(std::move(label)) {}

  void undo() override { apply(before_); }
  void redo() override { apply(after_); }
  bool lastOperationSucceeded() const override { return lastOperationSucceeded_; }
  QString label() const override { return label_; }
  QStringList collaborationTargetLayerIds() const override {
    QStringList ids;
    const auto appendSources = [&ids](
        const QVector<CompositionTimelineTransition>& snapshot) {
      for (const auto& transition : snapshot) {
        const QString left = transition.leftLayerId.toString();
        const QString right = transition.rightLayerId.toString();
        if (!left.isEmpty() && !ids.contains(left)) ids.append(left);
        if (!right.isEmpty() && !ids.contains(right)) ids.append(right);
      }
    };
    appendSources(before_);
    appendSources(after_);
    return ids;
  }
  bool collaborationTargetScopeResolved() const override {
    return !collaborationTargetLayerIds().isEmpty();
  }
  size_t estimatedMemoryBytes() const override {
    size_t bytes = sizeof(*this);
    const auto accountSnapshot = [&bytes](
        const QVector<CompositionTimelineTransition>& snapshot) {
      bytes += static_cast<size_t>(snapshot.capacity()) *
               sizeof(CompositionTimelineTransition);
      for (const auto& transition : snapshot) {
        const auto textUnits = transition.id.size() + transition.name.size() +
                               transition.kind.size() + transition.easing.size() +
                               transition.leftClipName.size() +
                               transition.rightClipName.size();
        bytes += static_cast<size_t>(textUnits) * sizeof(QChar);
        bytes += 2 * sizeof(void*);  // PImpl-backed LayerID storage estimate.
      }
    };
    accountSnapshot(before_);
    accountSnapshot(after_);
    bytes += static_cast<size_t>(label_.size()) * sizeof(QChar);
    return bytes;
  }

private:
  void apply(const QVector<CompositionTimelineTransition>& snapshot) {
    if (auto composition = composition_.lock()) {
      composition->setTimelineTransitions(snapshot);
      lastOperationSucceeded_ =
          composition->timelineTransitionCount() == snapshot.size();
    } else {
      lastOperationSucceeded_ = false;
    }
  }

  ArtifactCompositionWeakPtr composition_;
  QVector<CompositionTimelineTransition> before_;
  QVector<CompositionTimelineTransition> after_;
  QString label_;
  bool lastOperationSucceeded_ = true;
};

FramePosition timelineFramePosition(qint64 frame) {
  FramePosition position;
  position = frame;
  return position;
}

bool pushTimelineTransitionSnapshot(
    const ArtifactCompositionPtr& composition,
    const QVector<CompositionTimelineTransition>& after,
    const QString& label) {
  if (!composition) return false;
  const auto before = composition->timelineTransitions();
  if (before.size() == after.size()) {
    bool same = true;
    for (qsizetype i = 0; i < before.size(); ++i) {
      if (before[i].id != after[i].id || before[i].name != after[i].name ||
          before[i].kind != after[i].kind || before[i].easing != after[i].easing ||
          before[i].leftClipName != after[i].leftClipName ||
          before[i].rightClipName != after[i].rightClipName ||
          before[i].leftLayerId != after[i].leftLayerId ||
          before[i].rightLayerId != after[i].rightLayerId ||
          before[i].stackPosition != after[i].stackPosition ||
          before[i].range.start() != after[i].range.start() ||
          before[i].range.end() != after[i].range.end() ||
          before[i].enabled != after[i].enabled) {
        same = false;
        break;
      }
    }
    if (same) return true;
  }

  auto command = std::make_unique<TimelineTransitionSnapshotUndoCommand>(
      composition, before, after, label);
  if (auto* undo = UndoManager::instance()) {
    return undo->push(std::move(command));
  }
  command->redo();
  return command->lastOperationSucceeded();
}

template <typename Edit>
bool editTimelineTransition(const ArtifactCompositionPtr& composition,
                            const QString& transitionId,
                            const QString& label,
                            Edit&& edit) {
  if (!composition) return false;
  auto after = composition->timelineTransitions();
  const auto it = std::find_if(after.begin(), after.end(),
      [&transitionId](const CompositionTimelineTransition& transition) {
        return transition.id == transitionId;
      });
  if (it == after.end()) return false;
  edit(*it);
  return pushTimelineTransitionSnapshot(composition, after, label);
}

bool duplicateTimelineTransitionWithUndo(
    const ArtifactCompositionPtr& composition, const QString& transitionId) {
  if (!composition) return false;
  auto after = composition->timelineTransitions();
  const auto it = std::find_if(after.begin(), after.end(),
      [&transitionId](const CompositionTimelineTransition& value) {
        return value.id == transitionId;
      });
  if (it == after.end()) return false;
  auto duplicate = *it;
  duplicate.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
  duplicate.name += QStringLiteral(" Copy");
  const qint64 offset = std::max<qint64>(1, duplicate.range.frameCount());
  duplicate.range = FrameRange(duplicate.range.start() + offset,
                               duplicate.range.end() + offset);
  after.append(duplicate);
  return pushTimelineTransitionSnapshot(
      composition, after, QStringLiteral("Duplicate Timeline Transition"));
}

class ValueEditButton final : public QPushButton {
public:
  explicit ValueEditButton(const QString& text, QWidget* parent) : QPushButton(text, parent) {}
  std::function<void()> action;
protected:
  void nextCheckState() override {
    QPushButton::nextCheckState();
    if (action) action();
  }
};

// Minimal numeric expression evaluator for value-edit fields:
// numbers, + - * / and parentheses (unary +/- supported).
bool evaluateTimelineNumericExpression(const QString& text, double& outValue)
{
  struct Token {
    enum class Kind { Number, Operator, LeftParen, RightParen };
    Kind kind = Kind::Number;
    double number = 0.0;
    QChar op = QLatin1Char('+');
  };
  QVector<Token> tokens;
  int i = 0;
  while (i < text.size()) {
    const QChar ch = text.at(i);
    if (ch.isSpace()) { ++i; continue; }
    if (ch.isDigit() || ch == QLatin1Char('.')) {
      int j = i;
      bool seenDot = false;
      bool seenDigit = false;
      while (j < text.size()) {
        const QChar c = text.at(j);
        if (c.isDigit()) { seenDigit = true; ++j; }
        else if (c == QLatin1Char('.') && !seenDot) { seenDot = true; ++j; }
        else break;
      }
      if (!seenDigit) return false;
      bool ok = false;
      const double number = text.mid(i, j - i).toDouble(&ok);
      if (!ok || !std::isfinite(number)) return false;
      tokens.push_back(Token{Token::Kind::Number, number, QLatin1Char('+')});
      i = j;
      continue;
    }
    if (ch == QLatin1Char('+') || ch == QLatin1Char('-') ||
        ch == QLatin1Char('*') || ch == QLatin1Char('/')) {
      tokens.push_back(Token{Token::Kind::Operator, 0.0, ch});
      ++i;
      continue;
    }
    if (ch == QLatin1Char('(')) {
      tokens.push_back(Token{Token::Kind::LeftParen, 0.0, ch});
      ++i;
      continue;
    }
    if (ch == QLatin1Char(')')) {
      tokens.push_back(Token{Token::Kind::RightParen, 0.0, ch});
      ++i;
      continue;
    }
    return false;
  }
  if (tokens.isEmpty()) return false;
  QVector<Token> expanded;
  for (int t = 0; t < tokens.size(); ++t) {
    const bool unary = tokens[t].kind == Token::Kind::Operator &&
        (tokens[t].op == QLatin1Char('+') || tokens[t].op == QLatin1Char('-')) &&
        (t == 0 || tokens[t - 1].kind == Token::Kind::Operator ||
         tokens[t - 1].kind == Token::Kind::LeftParen);
    if (unary && t + 1 < tokens.size() &&
        tokens[t + 1].kind == Token::Kind::Number) {
      Token number = tokens[t + 1];
      if (tokens[t].op == QLatin1Char('-')) {
        number.number = -number.number;
      }
      expanded.push_back(number);
      ++t;
      continue;
    }
    if (unary) {
      expanded.push_back(Token{Token::Kind::Number, 0.0, QLatin1Char('+')});
    }
    expanded.push_back(tokens[t]);
  }
  const auto precedence = [](QChar op) {
    return (op == QLatin1Char('*') || op == QLatin1Char('/')) ? 2 : 1;
  };
  QVector<Token> output;
  QVector<Token> operators;
  for (const Token& token : expanded) {
    if (token.kind == Token::Kind::Number) {
      output.push_back(token);
    } else if (token.kind == Token::Kind::Operator) {
      while (!operators.isEmpty() &&
             operators.back().kind == Token::Kind::Operator &&
             precedence(operators.back().op) >= precedence(token.op)) {
        output.push_back(operators.back());
        operators.pop_back();
      }
      operators.push_back(token);
    } else if (token.kind == Token::Kind::LeftParen) {
      operators.push_back(token);
    } else {
      bool found = false;
      while (!operators.isEmpty()) {
        if (operators.back().kind == Token::Kind::LeftParen) {
          found = true;
          operators.pop_back();
          break;
        }
        output.push_back(operators.back());
        operators.pop_back();
      }
      if (!found) return false;
    }
  }
  while (!operators.isEmpty()) {
    if (operators.back().kind == Token::Kind::LeftParen) return false;
    output.push_back(operators.back());
    operators.pop_back();
  }
  QVector<double> stack;
  for (const Token& token : output) {
    if (token.kind == Token::Kind::Number) {
      stack.push_back(token.number);
      continue;
    }
    if (stack.size() < 2) return false;
    const double rhs = stack.back();
    stack.pop_back();
    const double lhs = stack.back();
    stack.pop_back();
    double value = 0.0;
    if (token.op == QLatin1Char('+')) value = lhs + rhs;
    else if (token.op == QLatin1Char('-')) value = lhs - rhs;
    else if (token.op == QLatin1Char('*')) value = lhs * rhs;
    else {
      if (rhs == 0.0) return false;
      value = lhs / rhs;
    }
    if (!std::isfinite(value)) return false;
    stack.push_back(value);
  }
  if (stack.size() != 1) return false;
  outValue = stack.back();
  return std::isfinite(outValue);
}

class TimelineValueEditDialog final : public QDialog {
public:
  TimelineValueEditDialog(QWidget* parent, const QString& label,
                          const QString& layerName, const QString& context,
                          const QString& detail, const QVariant& value,
                          const QString& unit)
      : QDialog(parent), originalType_(value.metaType()), boolean_(value.metaType().id() == QMetaType::Bool), unit_(unit) {
    bool originalOk = false;
    originalNumber_ = value.toDouble(&originalOk);
    hasOriginalNumber_ = originalOk && std::isfinite(originalNumber_);
    setWindowTitle(tr("Edit %1").arg(label));
    setModal(true);
    setMinimumWidth(400);
    setSizeGripEnabled(false);
    const auto& theme = ArtifactCore::currentDCCTheme();
    const QColor background(theme.backgroundColor);
    const QColor secondary(theme.secondaryBackgroundColor);
    const QColor text(theme.textColor);
    QPalette colors = palette();
    colors.setColor(QPalette::Window, background);
    colors.setColor(QPalette::Base, secondary.darker(112));
    colors.setColor(QPalette::Text, text);
    colors.setColor(QPalette::WindowText, text);
    colors.setColor(QPalette::Button, secondary.lighter(106));
    colors.setColor(QPalette::ButtonText, text);
    colors.setColor(QPalette::Highlight, QColor(theme.accentColor));
    colors.setColor(QPalette::HighlightedText, Qt::white);
    setPalette(colors);
    setAutoFillBackground(true);
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(24, 20, 24, 20);
    root->setSpacing(10);
    auto* title = new QLabel(windowTitle(), this);
    QFont titleFont = title->font();
    titleFont.setPointSize(titleFont.pointSize() + 2);
    titleFont.setBold(true);
    title->setFont(titleFont);
    root->addWidget(title);
    auto* contextLabel = new QLabel(layerName + QStringLiteral(" / ") + context, this);
    QPalette muted = contextLabel->palette();
    muted.setColor(QPalette::WindowText, text.darker(135));
    contextLabel->setPalette(muted);
    root->addWidget(contextLabel);
    root->addSpacing(8);
    auto* valueLabel = new QLabel(tr("Value"), this);
    root->addWidget(valueLabel);
    if (boolean_) {
      choice_ = new QComboBox(this);
      choice_->addItems({tr("Off"), tr("On")});
      choice_->setCurrentIndex(value.toBool() ? 1 : 0);
      choice_->setMinimumHeight(36);
      valueLabel->setBuddy(choice_);
      root->addWidget(choice_);
    } else {
      auto* fieldRow = new QHBoxLayout();
      edit_ = new QLineEdit(value.toString(), this);
      edit_->setMinimumHeight(36);
      edit_->setAccessibleName(tr("%1 value").arg(label));
      valueLabel->setBuddy(edit_);
      fieldRow->addWidget(edit_);
      if (!unit.isEmpty()) {
        auto* unitLabel = new QLabel(unit, this);
        unitLabel->setPalette(muted);
        fieldRow->addWidget(unitLabel);
      }
      root->addLayout(fieldRow);
    }
    auto* detailLabel = new QLabel(detail, this);
    detailLabel->setPalette(muted);
    root->addWidget(detailLabel);
    root->addSpacing(10);
    auto* separator = new QFrame(this);
    separator->setFrameShape(QFrame::HLine);
    root->addWidget(separator);
    auto* actions = new QHBoxLayout();
    actions->addStretch();
    auto* cancel = new ValueEditButton(tr("Cancel"), this);
    auto* apply = new ValueEditButton(tr("Apply"), this);
    cancel->setMinimumSize(100, 34);
    apply->setMinimumSize(100, 34);
    apply->setDefault(true);
#ifdef _WIN32
    actions->addWidget(apply);
    actions->addWidget(cancel);
    QWidget::setTabOrder(apply, cancel);
#else
    actions->addWidget(cancel);
    actions->addWidget(apply);
#endif
    root->addLayout(actions);
    cancel->action = [this] { reject(); };
    apply->action = [this] {
      QVariant parsed;
      if (!readValue(parsed)) return;
      acceptedValue_ = parsed;
      accept();
    };
    if (edit_) { edit_->setFocus(Qt::TabFocusReason); edit_->selectAll(); }
  }

  QVariant selectedValue() const { return acceptedValue_; }

private:
  bool readValue(QVariant& result) {
    if (boolean_) { result = choice_->currentIndex() == 1; return true; }
    QString text = edit_->text().trimmed();
    const bool frameUnit =
        unit_.compare(QStringLiteral("frames"), Qt::CaseInsensitive) == 0 ||
        unit_.contains(QStringLiteral("frame"), Qt::CaseInsensitive);
    double fps = 30.0;
    if (frameUnit) {
      if (auto* svc = ArtifactProjectService::instance()) {
        if (auto comp = svc->currentComposition().lock()) {
          const double rate = comp->frameRate().framerate();
          if (std::isfinite(rate) && rate > 0.0) {
            fps = std::clamp(rate, 1.0, 10000.0);
          }
        }
      }
      if (text.contains(QLatin1Char(':')) || text.contains(QLatin1Char(';'))) {
        ArtifactCore::NLE::TimeBase timeBase;
        timeBase.numerator =
            static_cast<int32_t>(std::llround(fps * 1000.0));
        timeBase.denominator = 1000;
        bool timecodeOk = false;
        const qint64 frames = timeBase.frameFromTimecode(text, &timecodeOk);
        if (timecodeOk) {
          result = static_cast<double>(frames);
          return result.convert(originalType_);
        }
        edit_->setFocus(); edit_->selectAll(); return false;
      }
    }
    double multiplier = 1.0;
    if (frameUnit && text.endsWith(QLatin1Char('f'), Qt::CaseInsensitive)) {
      text = text.left(text.size() - 1).trimmed();
    } else if (frameUnit &&
               text.endsWith(QLatin1Char('s'), Qt::CaseInsensitive)) {
      text = text.left(text.size() - 1).trimmed();
      multiplier = fps;
    }
    bool relative = false;
    if (text.startsWith(QLatin1Char('+'))) {
      relative = true;
      text = text.mid(1).trimmed();
    }
    double number = 0.0;
    if (!evaluateTimelineNumericExpression(text, number)) {
      edit_->setFocus(); edit_->selectAll(); return false;
    }
    number *= multiplier;
    if (relative && hasOriginalNumber_) {
      number += originalNumber_;
    }
    if (!std::isfinite(number)) { edit_->setFocus(); edit_->selectAll(); return false; }
    result = number;
    return result.convert(originalType_);
  }
  QMetaType originalType_;
  bool boolean_ = false;
  QString unit_;
  double originalNumber_ = 0.0;
  bool hasOriginalNumber_ = false;
  QLineEdit* edit_ = nullptr;
  QComboBox* choice_ = nullptr;
  QVariant acceptedValue_;
};

QString tt(const char* key, const char* fallback)
{
  return Artifact::TranslationManager::instance().tr(QString::fromUtf8(key), QString::fromUtf8(fallback));
}

class DirectActionButton final : public QPushButton {
public:
  using QPushButton::QPushButton;
  std::function<void()> action;

protected:
  void mouseReleaseEvent(QMouseEvent* event) override {
    const bool activate = isDown() && rect().contains(event->pos());
    QPushButton::mouseReleaseEvent(event);
    if (activate && action) action();
  }
  void keyPressEvent(QKeyEvent* event) override {
    if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter ||
         event->key() == Qt::Key_Space) && action) {
      action();
      event->accept();
      return;
    }
    QPushButton::keyPressEvent(event);
  }
};

class TimelineTransitionStackPreview final : public QWidget {
public:
  TimelineTransitionStackPreview(
      const ArtifactCompositionPtr& composition,
      const CompositionTimelineTransition& transition,
      QWidget* parent = nullptr)
      : QWidget(parent), transition_(transition) {
    const auto sourceA = composition
                             ? composition->resolveTimelineTransitionSource(
                                   transition, true)
                             : ArtifactAbstractLayerPtr{};
    const auto sourceB = composition
                             ? composition->resolveTimelineTransitionSource(
                                   transition, false)
                             : ArtifactAbstractLayerPtr{};
    sourceAName_ = sourceA ? sourceA->layerName() : transition.leftClipName;
    sourceBName_ = sourceB ? sourceB->layerName() : transition.rightClipName;
    setMinimumHeight(142);
    setAccessibleName(tt("layer_panel.menu_trans_stack_editor_title",
                          "Transition Stack Editor"));
    setAccessibleDescription(
        QStringLiteral("%1: %2 to %3, %4 frames")
            .arg(transition.kind, sourceAName_, sourceBName_)
            .arg(transition.range.frameCount()));
  }

protected:
  void paintEvent(QPaintEvent*) override {
    const auto& theme = ArtifactCore::currentDCCTheme();
    const QColor background(theme.secondaryBackgroundColor);
    const QColor foreground(theme.textColor);
    const QColor muted(theme.textMutedColor);
    const QColor accent(theme.accentColor);
    const QColor edge(theme.borderColor);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.fillRect(rect(), palette().color(QPalette::Window));

    const QRect panel = rect().adjusted(1, 1, -1, -1);
    QPen outline(edge);
    outline.setWidthF(1.0);
    painter.setPen(outline);
    painter.setBrush(background);
    painter.drawRoundedRect(panel, 8.0, 8.0);

    const int cardWidth = std::min(142, std::max(104, (width() - 170) / 2));
    const int cardHeight = 46;
    const int top = 45;
    const int leftX = 18;
    const int rightX = width() - cardWidth - 18;
    QFont headerFont = font();
    headerFont.setBold(true);
    painter.setFont(headerFont);
    painter.setPen(foreground);
    painter.drawText(QRect(18, 9, width() - 36, 24),
                     Qt::AlignVCenter | Qt::AlignLeft,
                     QStringLiteral("%1  ·  %2")
                         .arg(transition_.name, transition_.kind));

    const auto drawLayerCard = [&](int x, const QString& tag,
                                   const QString& layerName, QColor faceColor) {
      const QRect face(x, top, cardWidth, cardHeight);
      QPolygon topFace{{x, top}, {x + 10, top - 8},
                       {x + cardWidth + 10, top - 8},
                       {x + cardWidth, top}};
      QPolygon sideFace{{x + cardWidth, top},
                        {x + cardWidth + 10, top - 8},
                        {x + cardWidth + 10, top + cardHeight - 8},
                        {x + cardWidth, top + cardHeight}};
      painter.setPen(Qt::NoPen);
      painter.setBrush(faceColor.lighter(116));
      painter.drawPolygon(topFace);
      painter.setBrush(faceColor.darker(125));
      painter.drawPolygon(sideFace);
      painter.setPen(outline);
      painter.setBrush(faceColor);
      painter.drawRoundedRect(face, 5.0, 5.0);
      QRect tagRect(x + 8, top + 9, 26, 26);
      painter.setPen(Qt::NoPen);
      painter.setBrush(accent);
      painter.drawRoundedRect(tagRect, 4.0, 4.0);
      painter.setPen(Qt::white);
      painter.drawText(tagRect, Qt::AlignCenter, tag);
      painter.setPen(foreground);
      const QRect nameRect(x + 41, top + 5, cardWidth - 48, cardHeight - 10);
      const QString elided = fontMetrics().elidedText(
          layerName, Qt::ElideRight, nameRect.width());
      painter.drawText(nameRect, Qt::AlignVCenter | Qt::AlignLeft, elided);
    };

    drawLayerCard(leftX, QStringLiteral("A"), sourceAName_,
                  background.lighter(110));
    drawLayerCard(rightX, QStringLiteral("B"), sourceBName_,
                  background.darker(108));

    const int arrowStart = leftX + cardWidth + 16;
    const int arrowEnd = rightX - 16;
    const int centerY = top + cardHeight / 2;
    QPen transitionPen(accent, 2.0);
    painter.setPen(transitionPen);
    painter.drawLine(arrowStart, centerY, arrowEnd, centerY);
    painter.drawLine(arrowStart, centerY, arrowStart + 7, centerY - 5);
    painter.drawLine(arrowStart, centerY, arrowStart + 7, centerY + 5);
    painter.drawLine(arrowEnd, centerY, arrowEnd - 7, centerY - 5);
    painter.drawLine(arrowEnd, centerY, arrowEnd - 7, centerY + 5);

    painter.setPen(muted);
    const QString position = transition_.stackPosition < 0
                                 ? tt("layer_panel.menu_trans_stack_source_a_position",
                                      "Source A position")
                                 : QString::number(transition_.stackPosition);
    const QString detail = QStringLiteral("%1  ·  %2 frames  ·  %3")
                               .arg(position)
                               .arg(transition_.range.frameCount())
                               .arg(transition_.easing);
    painter.drawText(QRect(18, top + cardHeight + 17, width() - 36, 22),
                     Qt::AlignVCenter | Qt::AlignLeft, detail);
  }

private:
  CompositionTimelineTransition transition_;
  QString sourceAName_;
  QString sourceBName_;
};

bool showTimelineTransitionEditor(
    QWidget* parent, const ArtifactCompositionPtr& composition,
    const CompositionTimelineTransition& transition) {
  if (!composition) return false;
  QDialog dialog(parent);
  dialog.setWindowTitle(tt("layer_panel.menu_trans_stack_editor_title",
                           "Transition Stack Editor"));
  dialog.setModal(true);
  dialog.setMinimumWidth(440);
  const auto& theme = ArtifactCore::currentDCCTheme();
  const QColor background(theme.backgroundColor);
  const QColor secondary(theme.secondaryBackgroundColor);
  const QColor foreground(theme.textColor);
  QPalette dialogPalette = dialog.palette();
  dialogPalette.setColor(QPalette::Window, background);
  dialogPalette.setColor(QPalette::Base, secondary.darker(112));
  dialogPalette.setColor(QPalette::Text, foreground);
  dialogPalette.setColor(QPalette::WindowText, foreground);
  dialogPalette.setColor(QPalette::Button, secondary.lighter(106));
  dialogPalette.setColor(QPalette::ButtonText, foreground);
  dialogPalette.setColor(QPalette::Highlight, QColor(theme.accentColor));
  dialogPalette.setColor(QPalette::HighlightedText, Qt::white);
  dialog.setPalette(dialogPalette);
  dialog.setAutoFillBackground(true);
  auto* root = new QVBoxLayout(&dialog);
  root->setContentsMargins(20, 18, 20, 18);
  root->setSpacing(12);
  root->addWidget(new TimelineTransitionStackPreview(
      composition, transition, &dialog));
  auto* form = new QFormLayout();
  form->setHorizontalSpacing(14);
  form->setVerticalSpacing(9);
  root->addLayout(form);

  auto* name = new QLineEdit(transition.name, &dialog);
  auto* sourceA = new QComboBox(&dialog);
  auto* sourceB = new QComboBox(&dialog);
  const auto layers = composition->allLayer();
  for (const auto& layer : layers) {
    if (!layer) continue;
    const QString label = QStringLiteral("%1  [%2]")
                              .arg(layer->layerName(), layer->id().toString().left(8));
    const QString id = layer->id().toString();
    sourceA->addItem(label, id);
    sourceB->addItem(label, id);
  }
  const auto resolvedA = composition->resolveTimelineTransitionSource(transition, true);
  const auto resolvedB = composition->resolveTimelineTransitionSource(transition, false);
  if (resolvedA) {
    sourceA->setCurrentIndex(sourceA->findData(resolvedA->id().toString()));
  } else {
    const QString missing = !transition.leftClipName.trimmed().isEmpty()
                                ? transition.leftClipName
                                : transition.leftLayerId.toString();
    sourceA->insertItem(0, tt("layer_panel.menu_trans_editor_missing_layer",
                              "Missing source: %1").arg(missing), QString{});
    sourceA->setCurrentIndex(0);
  }
  if (resolvedB) {
    sourceB->setCurrentIndex(sourceB->findData(resolvedB->id().toString()));
  } else {
    const QString missing = !transition.rightClipName.trimmed().isEmpty()
                                ? transition.rightClipName
                                : transition.rightLayerId.toString();
    sourceB->insertItem(0, tt("layer_panel.menu_trans_editor_missing_layer",
                              "Missing source: %1").arg(missing), QString{});
    sourceB->setCurrentIndex(0);
  }

  auto* kind = new QComboBox(&dialog);
  for (const QString& supportedKind :
       {QStringLiteral("Crossfade"), QStringLiteral("Dissolve")}) {
    kind->addItem(supportedKind, supportedKind);
  }
  int kindIndex = kind->findData(transition.kind);
  if (kindIndex < 0) {
    kind->addItem(transition.kind, transition.kind);
    kindIndex = kind->count() - 1;
    if (auto* model = qobject_cast<QStandardItemModel*>(kind->model())) {
      if (auto* item = model->item(kindIndex)) {
        item->setFlags(item->flags() & ~Qt::ItemIsEnabled);
      }
    }
  }
  kind->setCurrentIndex(kindIndex);
  auto* easing = new QComboBox(&dialog);
  for (const QString& supportedEasing :
       {QStringLiteral("Linear"), QStringLiteral("Ease In"),
        QStringLiteral("Ease Out"), QStringLiteral("Ease In-Out")}) {
    easing->addItem(supportedEasing, supportedEasing);
  }
  int easingIndex = easing->findData(transition.easing);
  if (easingIndex < 0) {
    easing->addItem(transition.easing, transition.easing);
    easingIndex = easing->count() - 1;
    if (auto* model = qobject_cast<QStandardItemModel*>(easing->model())) {
      if (auto* item = model->item(easingIndex)) {
        item->setFlags(item->flags() & ~Qt::ItemIsEnabled);
      }
    }
  }
  easing->setCurrentIndex(easingIndex);
  auto* start = new QLineEdit(QString::number(transition.range.start()), &dialog);
  auto* end = new QLineEdit(QString::number(transition.range.end()), &dialog);
  auto* stackPosition = new QSpinBox(&dialog);
  stackPosition->setRange(
      -1, std::max(transition.stackPosition,
                   std::max(0, static_cast<int>(layers.size()) - 1)));
  stackPosition->setSpecialValueText(tt(
      "layer_panel.menu_trans_stack_source_a_position", "Source A position"));
  stackPosition->setValue(transition.stackPosition);
  auto* enabled = new QCheckBox(&dialog);
  enabled->setChecked(transition.enabled);

  form->addRow(tt("layer_panel.menu_trans_editor_name", "Name"), name);
  form->addRow(tt("layer_panel.menu_trans_source_a", "Source A"), sourceA);
  form->addRow(tt("layer_panel.menu_trans_source_b", "Source B"), sourceB);
  form->addRow(tt("layer_panel.menu_trans_editor_type", "Type"), kind);
  form->addRow(tt("layer_panel.menu_trans_editor_easing", "Easing"), easing);
  form->addRow(tt("layer_panel.menu_trans_start_frame", "Start Frame"), start);
  form->addRow(tt("layer_panel.menu_trans_end_frame", "End Frame"), end);
  form->addRow(tt("layer_panel.menu_trans_editor_stack_position", "Stack Position"), stackPosition);
  form->addRow(tt("layer_panel.menu_trans_enabled", "Enabled"), enabled);

  auto* error = new QLabel(&dialog);
  error->setWordWrap(true);
  QPalette errorPalette = error->palette();
  errorPalette.setColor(QPalette::WindowText, foreground);
  error->setPalette(errorPalette);
  root->addWidget(error);
  auto* buttons = new QHBoxLayout();
  buttons->addStretch(1);
  auto* cancel = new DirectActionButton(
      tt("layer_panel.menu_trans_editor_cancel", "Cancel"), &dialog);
  auto* apply = new DirectActionButton(
      tt("layer_panel.menu_trans_editor_apply", "Apply"), &dialog);
  cancel->action = [&dialog]() { dialog.reject(); };
  apply->action = [composition, &dialog, transition, name, sourceA, sourceB,
                   kind, easing, start, end, stackPosition, enabled, error]() {
    bool validStart = false;
    bool validEnd = false;
    const qint64 startFrame = start->text().trimmed().toLongLong(&validStart);
    const qint64 endFrame = end->text().trimmed().toLongLong(&validEnd);
    const QString leftId = sourceA->currentData().toString();
    const QString rightId = sourceB->currentData().toString();
    if (!validStart || !validEnd || endFrame <= startFrame ||
        leftId.isEmpty() || rightId.isEmpty() ||
        leftId == rightId) {
      error->setText(tt("layer_panel.menu_trans_editor_invalid",
                        "Choose two different sources and an end frame after the start frame."));
      return;
    }
    const LayerID leftLayerId(leftId);
    const LayerID rightLayerId(rightId);
    const auto leftLayer = composition->layerById(leftLayerId);
    const auto rightLayer = composition->layerById(rightLayerId);
    if (!leftLayer || !rightLayer) {
      error->setText(tt("layer_panel.menu_trans_editor_missing_source",
                        "Both transition sources must exist in this composition."));
      return;
    }
    const QString transitionId = transition.id;
    const bool applied = editTimelineTransition(
        composition, transitionId, QStringLiteral("Edit Transition Stack"),
        [name, leftLayerId, rightLayerId, leftLayer, rightLayer, kind, easing,
         startFrame, endFrame, stackPosition, enabled](
            CompositionTimelineTransition& value) {
          value.name = name->text().trimmed();
          value.leftLayerId = leftLayerId;
          value.rightLayerId = rightLayerId;
          value.leftClipName = leftLayer->layerName();
          value.rightClipName = rightLayer->layerName();
          value.kind = kind->currentData().toString();
          value.easing = easing->currentData().toString();
          value.range = FrameRange(timelineFramePosition(startFrame),
                                   timelineFramePosition(endFrame));
          value.stackPosition = stackPosition->value();
          value.enabled = enabled->isChecked();
        });
    if (!applied) {
      error->setText(tt("layer_panel.menu_trans_editor_rejected",
                        "The edit was not applied. Check the values, source overlap, and editing permissions."));
      return;
    }
    dialog.accept();
  };
  buttons->addWidget(cancel);
  buttons->addWidget(apply);
  root->addLayout(buttons);
  apply->setDefault(false);
  name->setFocus();
  return dialog.exec() == QDialog::Accepted;
}

enum class MultiEditCycleMode {
  None,
  Align,
  Distribute,
  Shuffle
};

constexpr int kMultiEditCycleWindowMs = 4500;

class SetLayerLabelColorCommand final : public UndoCommand {
public:
  SetLayerLabelColorCommand(ArtifactAbstractLayerPtr layer, int before, int after)
      : layer_(std::move(layer)), before_(before), after_(after) {}

  void undo() override { lastOperationSucceeded_ = apply(before_); }
  void redo() override { lastOperationSucceeded_ = apply(after_); }
  bool lastOperationSucceeded() const override { return lastOperationSucceeded_; }
  QString label() const override { return QStringLiteral("Set Layer Label Color"); }

private:
  bool apply(int value) {
    const auto layer = layer_.lock();
    if (!layer) {
      return false;
    }
    layer->setLabelColorIndex(value);
    return layer->labelColorIndex() == value;
  }

  ArtifactAbstractLayerWeak layer_;
  int before_ = 0;
  int after_ = 0;
  bool lastOperationSucceeded_ = true;
};

bool applyLayerPanelCommand(std::unique_ptr<UndoCommand> command)
{
  if (!command) {
    return false;
  }
  if (auto* undo = UndoManager::instance()) {
    return undo->push(std::move(command));
  }
  command->redo();
  return command->lastOperationSucceeded();
}

bool applyLayerPropertyValues(
    const ArtifactAbstractLayerPtr& layer, const QString& label,
    const QVector<QPair<QString, QVariant>>& values)
{
  if (!layer || values.isEmpty()) {
    return false;
  }
  auto macro = std::make_unique<MacroUndoCommand>(label);
  for (const auto& [path, value] : values) {
    const auto property = layer->getProperty(path);
    if (!property) {
      return false;
    }
    const QVariant beforeValue = property->getValue();
    QVariant afterValue = value;
    if (beforeValue.isValid() &&
        afterValue.metaType() != beforeValue.metaType() &&
        !afterValue.convert(beforeValue.metaType())) {
      return false;
    }
    macro->addChild(std::make_unique<SetLayerPropertyValueCommand>(
        layer, path, beforeValue, afterValue, label));
  }
  return applyLayerPanelCommand(std::move(macro));
}

bool applyTextAnimatorStackMutationWithUndo(
    const ArtifactAbstractLayerPtr& layer, const QString& commandLabel,
    const std::function<bool(ArtifactTextLayer&)>& mutation)
{
  const auto textLayer = ArtifactCore::dynamicPointerCast<ArtifactTextLayer>(layer);
  if (!textLayer || !mutation) {
    return false;
  }

  auto* manager = UndoManager::instance();
  if (manager && !manager->areLayerMutationsAllowed(
                     QStringList{textLayer->id().toQString()})) {
    return false;
  }

  const auto beforeStack = textLayer->textAnimatorStackSnapshot();
  if (!mutation(*textLayer)) {
    return false;
  }
  const auto afterStack = textLayer->textAnimatorStackSnapshot();
  if (afterStack == beforeStack) {
    return false;
  }

  if (manager &&
      !manager->push(std::make_unique<SetTextAnimatorStackCommand>(
          textLayer, beforeStack, afterStack, commandLabel))) {
    textLayer->restoreTextAnimatorStack(beforeStack);
    return false;
  }

  textLayer->setDirty(LayerDirtyFlag::Property);
  textLayer->changed();
  auto* composition = static_cast<ArtifactAbstractComposition*>(
      textLayer->composition());
  ArtifactCore::globalEventBus().publish<LayerChangedEvent>(
      LayerChangedEvent{composition ? composition->id().toString() : QString{},
                        textLayer->id().toString(),
                        LayerChangedEvent::ChangeType::Modified});
  return true;
}

void commitTimelinePropertyValue(const ArtifactAbstractLayerPtr& layer,
                                 const QString& path, const QString& label,
                                 const ArtifactCompositionPtr& comp,
                                 const RationalTime& time, const QVariant& value,
                                 const QVariant& next)
{
  if (!layer || !comp || !next.isValid() || next == value) return;
  const auto property = layer->getProperty(path);
  if (!property) return;
  const auto before = property->getKeyFrames();
  if (before.empty()) {
    applyLayerPropertyValues(layer, QObject::tr("Edit %1").arg(label), {{path, next}});
    return;
  }
  auto after = before;
  for (auto& key : after) {
    if (key.time == time) {
      key.value = next;
      applyLayerPanelCommand(std::make_unique<SetLayerPropertyKeyframesCommand>(
          layer, path, before, after, QObject::tr("Edit %1 keyframe").arg(label)));
      return;
    }
  }
  ArtifactTimelineKeyframeModel model;
  model.addKeyframe(comp->id(), layer->id(), path, time, next);
}

double safeLayerPanelFrameRate(const double rawFps)
{
  if (!std::isfinite(rawFps) || rawFps <= 0.0) {
    return 30.0;
  }
  return std::clamp(rawFps, 1.0, 10000.0);
}

template <typename Handler>
QAction* addIconAction(QMenu* menu, const QString& text, const QString& iconPath, Handler&& handler)
{
  QAction* action = menu->addAction(text, std::forward<Handler>(handler));
  action->setIcon(QIcon(resolveIconPath(iconPath)));
  return action;
}

inline QMenu* addIconMenu(QMenu* menu, const QString& text, const QString& iconPath)
{
  QMenu* subMenu = menu->addMenu(text);
  subMenu->setIcon(QIcon(resolveIconPath(iconPath)));
  return subMenu;
}

QDockWidget* findDockByTitle(QWidget* window, const QString& title)
{
  if (!window) {
    return nullptr;
  }
  const auto docks = window->findChildren<QDockWidget*>();
  for (QDockWidget* dock : docks) {
    if (dock && dock->windowTitle() == title) {
      return dock;
    }
  }
  return nullptr;
}

void setDockVisible(QWidget* window, const QString& title, bool visible)
{
  auto* dock = findDockByTitle(window, title);
  if (!dock) {
    return;
  }
  dock->setVisible(visible);
  if (visible) {
    dock->raise();
  }
}

void activateDock(QWidget* window, const QString& title)
{
  auto* dock = findDockByTitle(window, title);
  if (!dock) {
    return;
  }
  dock->setVisible(true);
  dock->raise();
  dock->activateWindow();
}

  QColor themeColor(const QString& value, const QColor& fallback)
  {
    const QColor color(value);
    return color.isValid() ? color : fallback;
  }

  QColor mixColor(const QColor& a, const QColor& b, qreal t)
  {
    const qreal clamped = std::clamp(t, 0.0, 1.0);
    return QColor::fromRgbF(a.redF() * (1.0 - clamped) + b.redF() * clamped,
                            a.greenF() * (1.0 - clamped) + b.greenF() * clamped,
                            a.blueF() * (1.0 - clamped) + b.blueF() * clamped,
                            a.alphaF() * (1.0 - clamped) + b.alphaF() * clamped);
  }

  QColor toneBadgeFill(LayerPresentationBadgeTone tone,
                       const QColor& background,
                       const QColor& surface,
                       const QColor& accent)
  {
    switch (tone) {
    case LayerPresentationBadgeTone::Container:
      return mixColor(background, accent, 0.22);
    case LayerPresentationBadgeTone::Media:
      return mixColor(background, surface, 0.34);
    case LayerPresentationBadgeTone::Motion:
      return mixColor(background, accent, 0.16);
    case LayerPresentationBadgeTone::Special:
      return mixColor(background, accent, 0.30);
    case LayerPresentationBadgeTone::Neutral:
    default:
      return mixColor(background, surface, 0.28);
    }
  }

  QColor toneBadgeText(LayerPresentationBadgeTone tone,
                       const QColor& text,
                       const QColor& accent)
  {
    switch (tone) {
    case LayerPresentationBadgeTone::Container:
      return mixColor(text, accent, 0.28);
    case LayerPresentationBadgeTone::Media:
      return text.darker(115);
    case LayerPresentationBadgeTone::Motion:
      return mixColor(text, accent, 0.34);
    case LayerPresentationBadgeTone::Special:
      return mixColor(text, accent, 0.22);
    case LayerPresentationBadgeTone::Neutral:
    default:
      return text.darker(120);
    }
  }

constexpr int kVariantChipWidth = 72;
constexpr int kVariantChipHeight = 16;
constexpr int kLayerTypeIconSize = 14;
constexpr int kLayerTypeIconGap = 5;

enum class TimelineLayerIconKind {
  Generic,
  Solid,
  Noise,
  Image,
  Svg,
  Video,
  Audio,
  Text,
  Shape,
  Precomp,
  Camera,
  Light,
  Group,
  Null,
  Adjustment,
  Particle,
  Clone,
  Model3D,
  Construction
};

// NodeStore kindを正とし、未登録時のみvirtualへフォールバックする。
// composition取得済みの箇所はcomp->isGroupLayerResolved()を直接使うこと。
bool timelineIsGroupLayerResolved(const ArtifactAbstractLayerPtr& layer)
{
  if (!layer) return false;
  const auto* composition =
      dynamic_cast<const ArtifactAbstractComposition*>(layer->compositionObject());
  return composition ? composition->isGroupLayerResolved(layer)
                     : layer->isGroupLayer();
}

TimelineLayerIconKind layerIconKindForLayer(const ArtifactAbstractLayerPtr& layer)
{
  if (!layer) return TimelineLayerIconKind::Generic;
  if (layer->isAdjustmentLayer()) return TimelineLayerIconKind::Adjustment;
  if (timelineIsGroupLayerResolved(layer)) return TimelineLayerIconKind::Group;
  if (layer->isCloneLayer()) return TimelineLayerIconKind::Clone;
  if (layer->isConstructionLayer()) return TimelineLayerIconKind::Construction;
  if (layer->is3D()) return TimelineLayerIconKind::Model3D;
  if (dynamic_cast<ArtifactCompositionLayer*>(layer.get())) return TimelineLayerIconKind::Precomp;
  if (ArtifactCore::dynamicPointerCast<ArtifactTextLayer>(layer)) return TimelineLayerIconKind::Text;
  if (ArtifactCore::dynamicPointerCast<ArtifactShapeLayer>(layer)) return TimelineLayerIconKind::Shape;
  if (ArtifactCore::dynamicPointerCast<ArtifactSvgLayer>(layer)) return TimelineLayerIconKind::Svg;
  if (ArtifactCore::dynamicPointerCast<ArtifactImageLayer>(layer)) return TimelineLayerIconKind::Image;
  if (ArtifactCore::dynamicPointerCast<ArtifactAudioLayer>(layer)) return TimelineLayerIconKind::Audio;
  if (ArtifactCore::dynamicPointerCast<ArtifactVideoLayer>(layer)) {
    if (layer->hasAudio() && !layer->hasVideo()) return TimelineLayerIconKind::Audio;
    return TimelineLayerIconKind::Video;
  }
  if (ArtifactCore::dynamicPointerCast<ArtifactCameraLayer>(layer)) return TimelineLayerIconKind::Camera;
  if (ArtifactCore::dynamicPointerCast<ArtifactLightLayer>(layer)) return TimelineLayerIconKind::Light;
  if (ArtifactCore::dynamicPointerCast<ArtifactParticleLayer>(layer)) return TimelineLayerIconKind::Particle;
  if (ArtifactCore::dynamicPointerCast<ArtifactFormParticleLayer>(layer)) return TimelineLayerIconKind::Particle;
  if (ArtifactCore::dynamicPointerCast<ArtifactGaussianSplatLayer>(layer)) return TimelineLayerIconKind::Noise;
  if (ArtifactCore::dynamicPointerCast<ArtifactNoiseLayer>(layer)) return TimelineLayerIconKind::Noise;
  if (ArtifactCore::dynamicPointerCast<ArtifactSolidImageLayer>(layer)) return TimelineLayerIconKind::Solid;
  if (layer->isNullLayer()) return TimelineLayerIconKind::Null;
  if (layer->hasAudio() && !layer->hasVideo()) return TimelineLayerIconKind::Audio;
  return TimelineLayerIconKind::Solid;
}

  QString variantNameForIndex(int index)
  {
    if (index < 0) {
      return QStringLiteral("A");
    }

    QString name;
    int value = index + 1;
    while (value > 0) {
      --value;
      name.prepend(QChar(static_cast<ushort>('A' + (value % 26))));
      value /= 26;
    }
    return name;
  }

  QString variantDisplayName(const ArtifactAbstractLayerPtr& layer, int index)
  {
    if (!layer) {
      return variantNameForIndex(index);
    }
    const auto variants = layer->getVariants();
    if (index >= 0 && index < variants.size() && variants[index]) {
      const QString name = QString::fromStdString(ArtifactCore::toStdString(variants[index]->GetName())).trimmed();
      if (!name.isEmpty()) {
        return name;
      }
    }
    return variantNameForIndex(index);
  }

  QString nextVariantName(const ArtifactAbstractLayerPtr& layer)
  {
    QSet<QString> used;
    if (layer) {
      const auto variants = layer->getVariants();
      for (int i = 0; i < variants.size(); ++i) {
        used.insert(variantDisplayName(layer, i));
      }
    }

    for (int i = 0; i < 1024; ++i) {
      const QString candidate = variantNameForIndex(i);
      if (!used.contains(candidate)) {
        return candidate;
      }
    }

    return QStringLiteral("Variant %1").arg(used.size() + 1);
  }

  QString variantChipText(const ArtifactAbstractLayerPtr& layer)
  {
    if (!layer) {
      return QStringLiteral("Variant");
    }

    const auto variants = layer->getVariants();
    const int activeIdx = static_cast<int>(layer->getActiveVariantIndex());
    if (activeIdx >= 0 && activeIdx < variants.size()) {
      return variantDisplayName(layer, activeIdx);
    }
    return QStringLiteral("Variant");
  }

  QRect variantChipRect(const QRect& rowRect,
                        const ArtifactAbstractLayerPtr& layer,
                        const bool showInlineCombos,
                        const int rowH)
  {
    if (!layer || layer->getVariants().size() <= 1) {
      return {};
    }
    constexpr int kInlineComboReserveProxy = 286;
    const int chipX = rowRect.right() - (showInlineCombos ? kInlineComboReserveProxy : 0) -
                      kVariantChipWidth - 6;
    return QRect(chipX, rowRect.top() + (rowH - kVariantChipHeight) / 2,
                 kVariantChipWidth, kVariantChipHeight);
  }

  void showVariantPickerMenu(QWidget* parent,
                             const ArtifactAbstractLayerPtr& layer,
                             const QPoint& globalPos)
  {
    if (!parent || !layer) {
      return;
    }

    QMenu menu(parent);
    const auto variants = layer->getVariants();
    const int activeIdx = static_cast<int>(layer->getActiveVariantIndex());

    for (int i = 0; i < variants.size(); ++i) {
      const QString label = variantDisplayName(layer, i);
      QAction* action = menu.addAction(label, [parent, layer, i]() {
        auto cmd = std::make_unique<ChangeActiveVariantCommand>(
            layer, layer->getActiveVariantIndex(), static_cast<size_t>(i));
        auto *undo = UndoManager::instance();
        if (undo) {
          if (undo->push(std::move(cmd))) {
            parent->update();
          }
        } else {
          cmd->redo();
          parent->update();
        }
      });
      action->setCheckable(true);
      action->setChecked(i == activeIdx);
    }

    if (!variants.empty()) {
      menu.addSeparator();
    }

    const QString newVariantName = nextVariantName(layer);
    menu.addAction(tt("layer_panel.menu_variant_new", "New Variant (%1)").arg(newVariantName), [parent, layer, newVariantName]() {
      auto cmd = std::make_unique<CreateVariantCommand>(
          layer, newVariantName.toStdString());
      auto *undo = UndoManager::instance();
      if (undo) {
        if (undo->push(std::move(cmd))) {
          parent->update();
        }
      } else {
        cmd->redo();
        parent->update();
      }
    });

    menu.exec(globalPos);
  }

  void buildSelectedLayerMenu(
      QMenu* menu,
      const ArtifactAbstractLayerPtr& layer,
      const std::function<void()>& openInspector,
      const std::function<void()>& openProperties,
      const std::function<void(bool)>& toggleVisibility,
      const std::function<void(bool)>& toggleLock,
      const std::function<void(bool)>& toggleSolo,
      const std::function<void(bool)>& toggleShy,
      const std::function<void()>& selectParent,
      const std::function<void()>& clearParent,
      const std::function<void()>& renameLayer,
      const std::function<void()>& duplicateLayer,
      const std::function<void()>& deleteLayer,
      const std::function<void()>& precomposeSelectedLayers)
  {
    if (!menu || !layer) {
      return;
    }

    auto* inspectorAction = menu->addAction(tt("layer_panel.menu_open_inspector", "Open Inspector"), [openInspector]() { openInspector(); });
    inspectorAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_settings.svg")));
    auto* propertiesAction = menu->addAction(tt("layer_panel.menu_open_properties", "Open Properties"), [openProperties]() { openProperties(); });
    propertiesAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_settings.svg")));
    menu->addSeparator();
    QMenu* switchMenu = addIconMenu(menu, tt("layer_panel.menu_switches", "Switches"), QStringLiteral("Studio/layermenu_settings.svg"));
    auto* visibilityAction = addIconAction(switchMenu, tt("layer_panel.menu_toggle_visibility_full", "Toggle Visibility"), QStringLiteral("Studio/timeline_visibility.svg"),
                                          [toggleVisibility, layer]() { toggleVisibility(!layer->isVisible()); });
    visibilityAction->setCheckable(true);
    visibilityAction->setChecked(layer->isVisible());
    auto* lockAction = addIconAction(switchMenu, tt("layer_panel.menu_toggle_lock", "Toggle Lock"), QStringLiteral("Studio/timeline_lock.svg"),
                                     [toggleLock, layer]() { toggleLock(!layer->isLocked()); });
    lockAction->setCheckable(true);
    lockAction->setChecked(layer->isLocked());
    auto* soloAction = addIconAction(switchMenu, tt("layer_panel.menu_toggle_solo", "Toggle Solo"), QStringLiteral("Studio/timeline_solo.svg"),
                                     [toggleSolo, layer]() { toggleSolo(!layer->isSolo()); });
    soloAction->setCheckable(true);
    soloAction->setChecked(layer->isSolo());
    auto* shyAction = addIconAction(switchMenu, tt("layer_panel.menu_toggle_shy", "Toggle Shy"), QStringLiteral("Studio/timeline_shy.svg"),
                                    [toggleShy, layer]() { toggleShy(!layer->isShy()); });
    shyAction->setCheckable(true);
    shyAction->setChecked(layer->isShy());
    menu->addSeparator();
    QMenu* organizeMenu = addIconMenu(menu, tt("layer_panel.menu_organize", "Organize"), QStringLiteral("Studio/layermenu_group.svg"));
    addIconAction(organizeMenu, tt("layer_panel.select_parent", "Select Parent"), QStringLiteral("Studio/layermenu_parent_select.svg"),
                  [selectParent]() { selectParent(); });
    addIconAction(organizeMenu, tt("layer_panel.clear_parent", "Clear Parent"), QStringLiteral("Studio/layermenu_parent_clear.svg"),
                  [clearParent]() { clearParent(); });
    addIconAction(organizeMenu, tt("layer_panel.rename", "Rename Layer..."), QStringLiteral("Studio/layermenu_rename.svg"),
                  [renameLayer]() { renameLayer(); });
    addIconAction(organizeMenu, tt("layer_panel.duplicate", "Duplicate Layer"), QStringLiteral("Studio/layermenu_content_copy.svg"),
                  [duplicateLayer]() { duplicateLayer(); });
    addIconAction(organizeMenu, tt("layer_panel.delete", "Delete Layer"), QStringLiteral("Studio/layermenu_delete.svg"),
                  [deleteLayer]() { deleteLayer(); });
    addIconAction(organizeMenu, tt("layer_panel.menu_precompose_selected", "Precompose Selected Layers"), QStringLiteral("Studio/layermenu_group.svg"),
                  [precomposeSelectedLayers]() { precomposeSelectedLayers(); });
  }

  void applyLayerPanelButtonPalette(QPushButton* button, bool accent = false)
  {
    if (!button) {
      return;
    }
    const auto& theme = ArtifactCore::currentDCCTheme();
    const QColor background = themeColor(theme.secondaryBackgroundColor, QColor(QStringLiteral("#2D2D30")));
    const QColor surface = themeColor(theme.backgroundColor, QColor(QStringLiteral("#24272D")));
    const QColor text = themeColor(theme.textColor, QColor(QStringLiteral("#CCC")));
    const QColor border = themeColor(theme.borderColor, QColor(QStringLiteral("#1A1A1A")));
    const QColor selection = themeColor(theme.selectionColor, QColor(QStringLiteral("#3B3BEF")));
    const QColor buttonFill = accent ? themeColor(theme.accentColor, QColor(QStringLiteral("#3B3BEF"))) : background;

    button->setAutoFillBackground(true);
    button->setAttribute(Qt::WA_StyledBackground, true);
    QPalette pal = button->palette();
    pal.setColor(QPalette::Window, buttonFill);
    pal.setColor(QPalette::Button, buttonFill);
    pal.setColor(QPalette::ButtonText, text);
    pal.setColor(QPalette::WindowText, text);
    pal.setColor(QPalette::Text, text);
    pal.setColor(QPalette::Disabled, QPalette::ButtonText, text);
    pal.setColor(QPalette::Disabled, QPalette::WindowText, text);
    pal.setColor(QPalette::Disabled, QPalette::Text, text);
    pal.setColor(QPalette::Disabled, QPalette::Button, buttonFill);
    pal.setColor(QPalette::Disabled, QPalette::Window, buttonFill);
    pal.setColor(QPalette::Base, surface);
    pal.setColor(QPalette::Mid, border);
    pal.setColor(QPalette::Highlight, selection);
    pal.setColor(QPalette::HighlightedText, surface);
    button->setPalette(pal);
  }

  void applyLayerPanelComboPalette(QComboBox* combo)
  {
    if (!combo) {
      return;
    }
    const auto& theme = ArtifactCore::currentDCCTheme();
    const QColor background = themeColor(theme.secondaryBackgroundColor, QColor(QStringLiteral("#2D2D30")));
    const QColor surface = themeColor(theme.backgroundColor, QColor(QStringLiteral("#24272D")));
    const QColor text = themeColor(theme.textColor, QColor(QStringLiteral("#DDD")));
    const QColor border = themeColor(theme.borderColor, QColor(QStringLiteral("#4A4A4F")));
    const QColor selection = themeColor(theme.selectionColor, QColor(QStringLiteral("#3B3BEF")));

    combo->setAutoFillBackground(true);
    QPalette pal = combo->palette();
    pal.setColor(QPalette::Window, background);
    pal.setColor(QPalette::Button, background);
    pal.setColor(QPalette::Base, surface);
    pal.setColor(QPalette::ButtonText, text);
    pal.setColor(QPalette::WindowText, text);
    pal.setColor(QPalette::Text, text);
    pal.setColor(QPalette::Mid, border);
    pal.setColor(QPalette::Highlight, selection);
    pal.setColor(QPalette::HighlightedText, surface);
    combo->setPalette(pal);
    if (auto* view = combo->view()) {
      view->setPalette(pal);
      if (auto* viewport = view->viewport()) {
        viewport->setPalette(pal);
      }
    }
  }

  void applyLayerPanelLineEditPalette(QLineEdit* editor)
  {
    if (!editor) {
      return;
    }
    const auto& theme = ArtifactCore::currentDCCTheme();
    const QColor background = themeColor(theme.secondaryBackgroundColor, QColor(QStringLiteral("#2D2D30")));
    const QColor surface = themeColor(theme.backgroundColor, QColor(QStringLiteral("#24272D")));
    const QColor text = themeColor(theme.textColor, QColor(QStringLiteral("#F0F0F0")));
    const QColor border = themeColor(theme.accentColor, QColor(QStringLiteral("#4A8BC2")));

    editor->setAutoFillBackground(true);
    QPalette pal = editor->palette();
    pal.setColor(QPalette::Window, background);
    pal.setColor(QPalette::Base, surface);
    pal.setColor(QPalette::Button, background);
    pal.setColor(QPalette::Text, text);
    pal.setColor(QPalette::WindowText, text);
    pal.setColor(QPalette::ButtonText, text);
    pal.setColor(QPalette::Highlight, border);
    pal.setColor(QPalette::HighlightedText, surface);
    editor->setPalette(pal);
  }

  constexpr int kLayerRowHeight = 36;
  constexpr int kLayerHeaderHeight = 26;
  constexpr int kLayerHeaderButtonSize = 24;
  constexpr int kLayerColumnWidth = 24;
  constexpr int kLayerPropertyColumnCount = 6;
  constexpr int kColumnDividerDragMargin = 4;
  constexpr int kInlineComboHeight = 24;
  constexpr int kInlineBlendWidth = 120;
  constexpr int kInlineParentWidth = 150;
  constexpr int kInlineComboGap = 6;
  constexpr int kInlineComboMarginY = 2;
  constexpr int kInlineComboReserve = kInlineParentWidth + kInlineBlendWidth + kInlineComboGap + 10;
  constexpr int kLayerNameMinWidth = 120;
  constexpr char kLayerReorderMimeType[] = "application/x-artifact-layer-reorder";
  constexpr char kLayerMatteLinkMimeType[] = "application/x-artifact-layer-matte-link";

  bool showLayerMetadata(int width) {
    return width >= kLayerColumnWidth * kLayerPropertyColumnCount +
        kInlineComboReserve + kLayerNameMinWidth + 144;
  }

  int layerContentRight(int width) {
    return width - (showLayerMetadata(width) ? kInlineComboReserve : 8);
  }

  QRect propertyValueRect(int width, int y, int height) {
    const int right = layerContentRight(width);
    return QRect(std::max(100, right - 144), y + 2, 100, height - 4);
  }

  int layerSwitchStart(int width, int switchWidth) {
    return std::max(0, propertyValueRect(width, 0, kLayerRowHeight).left() - switchWidth);
  }

  // Header controls share the same column geometry as the owner-drawn rows.
  class LayerHeaderGeometry final : public QObject {
   public:
    LayerHeaderGeometry(QWidget* host, const QVector<QWidget*>& states,
                        QWidget* name, QWidget* value, QWidget* actions,
                        QWidget* parent, QWidget* blend)
        : QObject(host), host_(host), states_(states), name_(name), value_(value),
          actions_(actions), parent_(parent), blend_(blend) {
      host->installEventFilter(this);
      sync();
    }
   protected:
    bool eventFilter(QObject* object, QEvent* event) override {
      if (event->type() == QEvent::Resize || event->type() == QEvent::Show ||
          event->type() == QEvent::DynamicPropertyChange)
        sync();
      return QObject::eventFilter(object, event);
    }
   private:
    void sync() {
      const int w = host_->width();
      const QVariantList widths = host_->property("timelineStatusWidths").toList();
      int switchWidth = 0;
      for (int i = 0; i < kLayerPropertyColumnCount; ++i)
        switchWidth += i < widths.size() ? widths[i].toInt() : kLayerColumnWidth;
      int start = layerSwitchStart(w, switchWidth);
      const int nameWidth = start;
      for (int i = 0; i < kLayerPropertyColumnCount; ++i) {
        const int columnWidth = i < widths.size() ? widths[i].toInt() : kLayerColumnWidth;
        if (i < states_.size()) {
          states_[i]->setVisible(columnWidth > 0);
          states_[i]->setFixedWidth(columnWidth);
          states_[i]->setGeometry(start, 0, columnWidth, 24);
        }
        start += columnWidth;
      }
      const QRect value = propertyValueRect(w, 0, 24);
      name_->setGeometry(0, 0, nameWidth, 24);
      value_->setGeometry(value);
      value_->setVisible(value.width() >= 50);
      actions_->setGeometry(layerContentRight(w) - 28, 0, 28, 24);
      const bool metadata = showLayerMetadata(w);
      parent_->setVisible(metadata);
      blend_->setVisible(metadata);
      parent_->setGeometry(w - kInlineComboReserve, 0, kInlineParentWidth, 24);
      blend_->setGeometry(w - kInlineComboReserve + kInlineParentWidth + kInlineComboGap - 1,
                          0, kInlineBlendWidth, 24);
    }
    QWidget* host_;
    QVector<QWidget*> states_;
    QWidget *name_, *value_, *actions_, *parent_, *blend_;
  };

 QIcon loadSvgAsIcon(const QString& path, int size = 16)
 {
  if (path.isEmpty()) {
   return QIcon();
  }
  if (path.endsWith(QStringLiteral(".svg"), Qt::CaseInsensitive)) {
   QSvgRenderer renderer(path);
   if (renderer.isValid()) {
    QPixmap pixmap(size, size);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    renderer.render(&painter);
    painter.end();
    if (!pixmap.isNull()) {
     return QIcon(pixmap);
    }
   }
   return QIcon();
  }
  return QIcon(path);
 }

 QIcon loadLayerPanelIcon(const QString& resourceRelativePath, const QString& fallbackFileName = {})
 {
  QIcon icon = loadSvgAsIcon(resolveIconResourcePath(resourceRelativePath));
  if (!icon.isNull()) {
   return icon;
  }
  if (!fallbackFileName.isEmpty()) {
   icon = loadSvgAsIcon(resolveIconPath(fallbackFileName));
  }
  return icon;
 }

 QPixmap loadLayerPanelPixmap(const QString& resourceRelativePath, const QString& fallbackFileName = {})
 {
  QIcon icon = loadLayerPanelIcon(resourceRelativePath, fallbackFileName);
  if (icon.isNull()) {
   return QPixmap();
  }
  // Increase pixmap resolution for High DPI displays
  QPixmap pix = icon.pixmap(32, 32);
  if (pix.isNull()) {
   pix = icon.pixmap(48, 48);
  }
  return pix;
 }
 }

namespace {
  class LayerPanelWheelFilter final : public QObject
  {
  public:
   explicit LayerPanelWheelFilter(QWidget* target, QObject* parent = nullptr)
    : QObject(parent), target_(target)
   {
   }

  protected:
   bool eventFilter(QObject* watched, QEvent* event) override
   {
    Q_UNUSED(watched);
    if (!target_ || event->type() != QEvent::Wheel) {
     return QObject::eventFilter(watched, event);
    }

    auto* wheelEvent = static_cast<QWheelEvent*>(event);
    auto* sourceWidget = qobject_cast<QWidget*>(watched);
    if (!sourceWidget) {
      return QObject::eventFilter(watched, event);
    }

    const QPoint targetPos = target_->mapFromGlobal(sourceWidget->mapToGlobal(wheelEvent->position().toPoint()));
    QWheelEvent forwardedEvent(
        QPointF(targetPos),
        QPointF(sourceWidget->mapToGlobal(wheelEvent->position().toPoint())),
        wheelEvent->pixelDelta(),
        wheelEvent->angleDelta(),
        wheelEvent->buttons(),
        wheelEvent->modifiers(),
        wheelEvent->phase(),
        wheelEvent->inverted(),
        wheelEvent->source());
    QCoreApplication::sendEvent(target_, &forwardedEvent);
    if (forwardedEvent.isAccepted()) {
      wheelEvent->accept();
      return true;
    }
    return QObject::eventFilter(watched, event);
   }

  private:
   QWidget* target_ = nullptr;
  };

  ArtifactCompositionPtr safeCompositionLookup(const CompositionID& id)
  {
    auto* service = ArtifactProjectService::instance();
    if (!service) return nullptr;

    if (!id.isNil()) {
      auto result = service->findComposition(id);
      if (result.success) {
        if (auto comp = result.ptr.lock()) {
          return comp;
        }
      }
    }

    return service->currentComposition().lock();
  }

  LayerType inferLayerTypeFromFile(const QString& filePath)
  {
    if (filePath.endsWith(QStringLiteral(".svg"), Qt::CaseInsensitive)) {
      return LayerType::Shape;
    }
    ArtifactCore::FileTypeDetector detector;
    const auto type = detector.detectByExtension(filePath);
    switch (type) {
    case ArtifactCore::FileType::Image:
      return LayerType::Image;
    case ArtifactCore::FileType::Video:
      return LayerType::Video;
    case ArtifactCore::FileType::Audio:
      return LayerType::Audio;
    default:
      return LayerType::Unknown;
    }
  }

  QStringList collectTimelineDroppedPaths(const QMimeData* mime)
  {
    QStringList validPaths;
    if (!mime) {
      return validPaths;
    }

    if (mime->hasUrls()) {
      for (const auto& url : mime->urls()) {
        if (!url.isLocalFile()) {
          continue;
        }
        const QString filePath = url.toLocalFile();
        const QFileInfo info(filePath);
        if (!info.exists() || info.isDir()) {
          continue;
        }
        const LayerType type = inferLayerTypeFromFile(filePath);
        if (type == LayerType::Image || type == LayerType::Video ||
            type == LayerType::Audio || type == LayerType::Shape) {
          validPaths.append(filePath);
        }
      }
    }

    if (!validPaths.isEmpty() || !mime->hasText()) {
      return validPaths;
    }

    const QStringList paths =
        mime->text().split(QStringLiteral("\n"), Qt::SkipEmptyParts);
    for (const QString& path : paths) {
      const QString trimmed = path.trimmed();
      if (trimmed.isEmpty()) {
        continue;
      }
      const QFileInfo info(trimmed);
      if (!info.exists() || info.isDir()) {
        continue;
      }
      const LayerType type = inferLayerTypeFromFile(trimmed);
      if (type == LayerType::Image || type == LayerType::Video ||
          type == LayerType::Audio || type == LayerType::Shape) {
        validPaths.append(trimmed);
      }
    }

    return validPaths;
  }

  void importTimelineDroppedPaths(const QStringList& validPaths)
  {
    auto* svc = ArtifactProjectService::instance();
    if (!svc || validPaths.isEmpty()) {
      return;
    }

    svc->importAssetsFromPathsAsync(validPaths, [svc](QStringList imported) {
      if (!svc || imported.isEmpty()) {
        return;
      }

      for (const auto& path : imported) {
        const LayerType type = inferLayerTypeFromFile(path);
        if (type == LayerType::Image) {
          ArtifactImageInitParams params(QFileInfo(path).baseName());
          params.setImagePath(path);
          svc->addLayerToCurrentComposition(params);
        } else if (type == LayerType::Shape) {
          ArtifactSvgInitParams params(QFileInfo(path).baseName());
          params.setSvgPath(path);
          svc->addLayerToCurrentComposition(params);
        } else if (type == LayerType::Audio) {
          ArtifactAudioInitParams params(QFileInfo(path).baseName());
          params.setAudioPath(path);
          svc->addLayerToCurrentComposition(params);
        } else if (type == LayerType::Video) {
          ArtifactVideoInitParams params(QFileInfo(path).baseName());
          params.setVideoPath(path);
          svc->addLayerToCurrentComposition(params);
        } else {
          ArtifactLayerInitParams params(QFileInfo(path).baseName(), type);
          svc->addLayerToCurrentComposition(params);
        }
      }
    });
  }

  QString blendModeToText(const LAYER_BLEND_TYPE mode)
  {
    return blendModeDisplayName(toBlendMode(mode));
  }

  std::vector<std::pair<QString, LAYER_BLEND_TYPE>> blendModeItems(const QSet<int>& favorites = {})
  {
    std::vector<std::pair<QString, LAYER_BLEND_TYPE>> items;
    items.reserve(blendModeCount);
    if (!favorites.isEmpty()) {
      for (const int fav : favorites) {
        if (fav >= 0 && fav < static_cast<int>(blendModeCount)) {
          const auto mode = static_cast<BlendMode>(fav);
          items.emplace_back(blendModeDisplayName(mode), toLegacyBlendType(mode));
        }
      }
      items.emplace_back(QString(), LAYER_BLEND_TYPE::BLEND_NORMAL);
    }
    for (std::size_t i = 0; i < blendModeCount; ++i) {
      const auto mode = static_cast<BlendMode>(i);
      const int idx = static_cast<int>(i);
      if (!favorites.contains(idx)) {
        items.emplace_back(blendModeDisplayName(mode), toLegacyBlendType(mode));
      }
    }
    return items;
  }

  QString humanizeTimelinePropertyLabel(QString name)
  {
   static const QHash<QString, QString> explicitLabels = {
    { QStringLiteral("transform.position.x"), QStringLiteral("Position X") },
    { QStringLiteral("transform.position.y"), QStringLiteral("Position Y") },
    { QStringLiteral("transform.scale.x"),    QStringLiteral("Scale X") },
    { QStringLiteral("transform.scale.y"),    QStringLiteral("Scale Y") },
    { QStringLiteral("transform.rotation"),   QStringLiteral("Rotation") },
    { QStringLiteral("transform.anchor.x"),   QStringLiteral("Anchor X") },
    { QStringLiteral("transform.anchor.y"),   QStringLiteral("Anchor Y") },
    { QStringLiteral("layer.opacity"),        QStringLiteral("Opacity") },
    { QStringLiteral("time.inPoint"),         QStringLiteral("In Point") },
    { QStringLiteral("time.outPoint"),        QStringLiteral("Out Point") },
    { QStringLiteral("time.startTime"),       QStringLiteral("Start Time") }
   };
   if (const auto it = explicitLabels.constFind(name); it != explicitLabels.constEnd()) {
    return it.value();
   }

   const int dot = name.lastIndexOf('.');
   if (dot >= 0 && dot + 1 < name.size()) {
    name = name.mid(dot + 1);
   }

   QString out;
   out.reserve(name.size() * 2);
   for (int i = 0; i < name.size(); ++i) {
    const QChar ch = name.at(i);
    if (ch == '_' || ch == '-') {
     out += ' ';
     continue;
    }
    if (i > 0 && ch.isUpper() && name.at(i - 1).isLetterOrNumber()) {
     out += ' ';
    }
    out += ch;
   }

   bool cap = true;
   for (int i = 0; i < out.size(); ++i) {
    if (out.at(i).isSpace()) {
     cap = true;
     continue;
    }
    if (cap) {
     out[i] = out.at(i).toUpper();
     cap = false;
    }
   }
   return out;
  }

  QVector<QString> layerPanelGroupLabels(const ArtifactAbstractLayerPtr& layer)
  {
   QVector<QString> labels;
   if (!layer) {
    return labels;
   }
   QSet<QString> seenPropertyNames;

   for (const auto& group : layer->getLayerPropertyGroups()) {
    if (ArtifactTimelineKeyframeModel::shouldHideTimelinePropertyGroup(group)) {
     continue;
    }
    for (const auto& property : group.sortedProperties()) {
     if (!property || !property->isAnimatable()) {
      continue;
     }
     const QString propertyName = property->getName();
     if (propertyName.isEmpty()) {
      continue;
     }
     if (seenPropertyNames.contains(propertyName)) {
      continue;
     }
     seenPropertyNames.insert(propertyName);
     const QString label = humanizeTimelinePropertyLabel(propertyName);
     labels.push_back(label);
    }
   }

   return labels;
  }

  std::vector<ArtifactCore::PropertyGroup> layerPanelPropertyGroups(
      const ArtifactAbstractLayerPtr& layer,
      const bool includeAudioAutomation)
  {
   if (!layer) {
    return {};
   }
   auto groups = layer->getLayerPropertyGroups();
   std::vector<ArtifactCore::PropertyGroup> result;
   result.reserve(groups.size());
   for (const auto& group : groups) {
    if (ArtifactTimelineKeyframeModel::shouldHideTimelinePropertyGroup(group)) {
     continue;
    }
    if (group.propertyCount() == 0) {
     continue;
    }
    result.push_back(group);
   }
   if (includeAudioAutomation &&
       ArtifactCore::dynamicPointerCast<ArtifactAudioLayer>(layer)) {
    ArtifactCore::PropertyGroup automationGroup(
        QStringLiteral("Audio Automation"));
    for (const auto& group : groups) {
     for (const auto& property : group.sortedProperties()) {
      if (!property || !property->isAnimatable()) {
       continue;
      }
      const QString path = property->getName();
      if (path == QStringLiteral("audio.volume") ||
          path == QStringLiteral("audio.pan") ||
          path == QStringLiteral("audio.clipGainDb")) {
       automationGroup.addProperty(property);
      }
     }
    }
    if (automationGroup.propertyCount() > 0) {
     result.push_back(std::move(automationGroup));
    }
   }
   return result;
  }

  bool timelineGroupExpandedByDefault(const QString& groupName)
  {
   return ArtifactTimelineKeyframeModel::isTimelinePropertyGroupExpandedByDefault(
       groupName);
  }

  QString compactPropertyRowLabel(const QString& propertyPath)
  {
   const QString fullLabel =
       ArtifactTimelineKeyframeModel::displayLabelForPropertyPath(propertyPath);
   const QString prefix = QStringLiteral("Transform / ");
   if (fullLabel.startsWith(prefix, Qt::CaseInsensitive)) {
    return fullLabel.mid(prefix.size());
   }
   return fullLabel;
  }

  QString maskSelectionPropertyPath(const int maskIndex)
  {
   if (maskIndex < 0) {
    return QString();
   }
   return QStringLiteral("mask.%1.enabled").arg(maskIndex);
  }

  // Text Animator グループ行の identity。表示名ではなくプロパティパス
  // ("text.animators.<index>") で識別する。AGENTS.md の例外条件に合わせ、
  // Property 行と同じ名前空間を使うことで選択・削除の両方を解決できる。
  QString textAnimatorGroupPath(const int animatorIndex)
  {
   if (animatorIndex < 0) {
    return QString();
   }
   return QStringLiteral("text.animators.%1").arg(animatorIndex);
  }

  // グループ行が Text Animator なのか、どのアニメーターなのかを返す。
  bool textAnimatorGroupPathParts(const QString& path, int* animatorIndex)
  {
   if (!animatorIndex) {
    return false;
   }
   const QString trimmed = path.trimmed();
   if (!trimmed.startsWith(QStringLiteral("text.animators."), Qt::CaseInsensitive)) {
    return false;
   }
   const QString indexPart =
       trimmed.mid(QStringLiteral("text.animators.").size());
   if (indexPart.isEmpty() || indexPart.contains(QLatin1Char('.'))) {
    return false;
   }
   bool isNumeric = false;
   const int index = indexPart.toInt(&isNumeric);
   if (!isNumeric || index < 0) {
    return false;
   }
   *animatorIndex = index;
   return true;
  }

  QRect propertyKeyframeMarkerRect(const int widgetWidth, const int rowY, const int rowH)
  {
   const int markerX = layerContentRight(widgetWidth) - 20;
   return QRect(std::max(0, markerX), rowY + (rowH - 14) / 2, 14, 14);
  }

bool togglePropertyKeyframeAtCurrentTime(const ArtifactCompositionPtr& composition,
                                           const ArtifactAbstractLayerPtr& layer,
                                           const QString& propertyPath,
                                           const RationalTime& currentTime)
  {
   const QString trimmedPropertyPath = propertyPath.trimmed();
   if (!composition || !layer || trimmedPropertyPath.isEmpty()) {
    return false;
   }

   ArtifactTimelineKeyframeModel model;
   auto property = layer->getProperty(trimmedPropertyPath);
   if (!property && trimmedPropertyPath.startsWith(
                        QStringLiteral("deformation2D."))) {
    const QJsonObject state = layer->deformation2DData();
    const QString controlsKey =
        LayerAbstractUtilities::deformationControlsKey(
            state.value(QStringLiteral("mode")).toString());
    const QStringList parts = trimmedPropertyPath.split(QLatin1Char('.'));
    if (parts.size() == 3) {
     for (const QJsonValue& value : state.value(controlsKey).toArray()) {
      const QJsonObject control = value.toObject();
      if (control.value(QStringLiteral("id")).toString() != parts[1]) continue;
      property = layer->persistentLayerProperty(
          trimmedPropertyPath, ArtifactCore::PropertyType::Float,
          control.value(parts[2]).toDouble(), 100);
      break;
     }
    }
   }
   if (!property || !property->isAnimatable()) {
    return false;
   }

   // Shape path keyframes are stored as a JSON document on a String
   // property. Capture the current shape path at the playhead rather than
   // writing a generic KeyFrame whose value would be the whole document.
   if (trimmedPropertyPath == QStringLiteral("shape.path.keyframes")) {
    auto* shape = dynamic_cast<ArtifactShapeLayer*>(layer.get());
    if (!shape) {
     return false;
    }
    const double fpsValue = composition->frameRate().framerate();
    const int64_t fps =
        std::max<int64_t>(1, static_cast<int64_t>(std::lround(fpsValue)));
    const int64_t frame = currentTime.toFrameCount(fps);
    const auto frames = shape->pathKeyframeFrames();
    const bool exists =
        std::find(frames.begin(), frames.end(), frame) != frames.end();
    const QString before = property->getValue().toString();
    const QString after =
        exists ? shape->pathKeyframeDocumentWithout(frame)
               : shape->pathKeyframeDocumentWith(frame,
                                                 shape->customPathVertices());
    if (before == after) {
     return false;
    }
    if (auto* mgr = UndoManager::instance()) {
     return mgr->push(std::make_unique<SetLayerPropertyValueCommand>(
         layer, trimmedPropertyPath, before, after,
         QStringLiteral("Toggle Path Keyframe")));
    }
    return false;
   }

   if (trimmedPropertyPath.startsWith(QStringLiteral("deformation2D."))) {
    const auto keyframes = model.getKeyframesFor(
        composition->id(), layer->id(), trimmedPropertyPath);
    const auto existing = std::find_if(
        keyframes.begin(), keyframes.end(), [&currentTime](const auto& key) {
         return key.time == currentTime;
        });
    if (existing != keyframes.end()) {
     return model.removeKeyframe(composition->id(), layer->id(),
                                trimmedPropertyPath, currentTime);
    }
    const QVariant value = property->interpolateValue(currentTime);
    return model.addKeyframe(composition->id(), layer->id(), trimmedPropertyPath,
                             currentTime,
                             value.isValid() ? value : property->getValue());
   }

   if (property->hasKeyFrameAt(currentTime)) {
    return model.removeKeyframe(composition->id(), layer->id(),
                                trimmedPropertyPath, currentTime);
   }
   const QVariant value = property->interpolateValue(currentTime);
   return model.addKeyframe(composition->id(), layer->id(), trimmedPropertyPath,
                            currentTime, value.isValid() ? value : property->getValue());
  }
 }

}

namespace Artifact {

 // ============================================================================
 // ArtifactLayerPanelHeaderWidget Implementation
 // ============================================================================

 class ArtifactLayerPanelHeaderWidget::Impl
 {
 public:
  Impl()
  {
    visibilityIcon = loadLayerPanelPixmap(QStringLiteral("Studio/timeline_visibility.svg"), QStringLiteral("visibility.svg"));
    lockIcon = loadLayerPanelPixmap(QStringLiteral("Studio/timeline_lock.svg"), QStringLiteral("lock.svg"));
    if (lockIcon.isNull()) lockIcon = loadLayerPanelPixmap(QStringLiteral("Studio/lock_open.svg"), QStringLiteral("unlock.png"));
    soloIcon = loadLayerPanelPixmap(QStringLiteral("Studio/timeline_solo.svg"), QStringLiteral("solo_only.svg"));
    shyIcon = loadLayerPanelPixmap(QStringLiteral("Studio/timeline_shy.svg"), QStringLiteral("shy.svg"));
  }
  ~Impl() = default;

  QPixmap visibilityIcon;
  QPixmap lockIcon;
  QPixmap soloIcon;
  QPixmap audioIcon;
  QPixmap shyIcon;
  QPixmap parentWhipIcon;
  QIcon parentIcon;
  QIcon blendIcon;
  
  QPushButton* visibilityButton = nullptr;
  QPushButton* lockButton = nullptr;
  QPushButton* soloButton = nullptr;
  QPushButton* audioButton = nullptr;
  QPushButton* layerNameButton = nullptr;
  QPushButton* selectionMenuButton = nullptr;
  QPushButton* shyButton = nullptr;
  QPushButton* parentHeaderButton = nullptr;
  QPushButton* blendHeaderButton = nullptr;
  int columnWidths[kLayerPropertyColumnCount] = {};
  int dragColIndex = -1;
  int dragStartX = 0;
  QVector<int> dragStartWidths;
 };

 W_OBJECT_IMPL(ArtifactLayerPanelHeaderWidget)

ArtifactLayerPanelHeaderWidget::ArtifactLayerPanelHeaderWidget(QWidget* parent)
 : QWidget(parent), impl_(new Impl())
{
  setAcceptDrops(true);
  for (int i = 0; i < kLayerPropertyColumnCount; ++i) {
    impl_->columnWidths[i] = kLayerColumnWidth;
  }
  impl_->visibilityIcon = loadLayerPanelPixmap(QStringLiteral("Studio/timeline_visibility.svg"), QStringLiteral("visibility.svg"));
  impl_->lockIcon = loadLayerPanelPixmap(QStringLiteral("Studio/timeline_lock.svg"), QStringLiteral("lock.svg"));
  if (impl_->lockIcon.isNull()) impl_->lockIcon = loadLayerPanelPixmap(QStringLiteral("Studio/lock_open.svg"), QStringLiteral("unlock.png"));
  impl_->soloIcon = loadLayerPanelPixmap(QStringLiteral("Studio/timeline_solo.svg"), QStringLiteral("solo_only.svg"));
  impl_->audioIcon = loadLayerPanelPixmap(QStringLiteral("Studio/timeline_audio.svg"), QStringLiteral("audiotrack.svg"));
  impl_->shyIcon = loadLayerPanelPixmap(QStringLiteral("Studio/timeline_shy.svg"), QStringLiteral("shy.svg"));
  impl_->parentIcon = loadLayerPanelIcon(QStringLiteral("Studio/layermenu_parent_select.svg"));
  impl_->blendIcon = loadLayerPanelIcon(QStringLiteral("Studio/merge_type.svg"));
  impl_->parentWhipIcon = loadLayerPanelPixmap(QStringLiteral("Studio/pick_whip_parent.svg"), QStringLiteral("pick_whip_parent.svg"));

  auto visButton = impl_->visibilityButton = new QPushButton();
  visButton->setFixedSize(QSize(kLayerColumnWidth, kLayerHeaderButtonSize));
  visButton->setIcon(impl_->visibilityIcon);
  visButton->setIconSize(QSize(15, 15));
  visButton->setFocusPolicy(Qt::NoFocus);
  applyLayerPanelButtonPalette(visButton);

  auto lockButton = impl_->lockButton = new QPushButton();
  lockButton->setFixedSize(QSize(kLayerColumnWidth, kLayerHeaderButtonSize));
  if (!impl_->lockIcon.isNull()) lockButton->setIcon(impl_->lockIcon);
  lockButton->setIconSize(QSize(15, 15));
  lockButton->setFocusPolicy(Qt::NoFocus);
  applyLayerPanelButtonPalette(lockButton);

  auto soloButton = impl_->soloButton = new QPushButton();
  soloButton->setFixedSize(QSize(kLayerColumnWidth, kLayerHeaderButtonSize));
  if (!impl_->soloIcon.isNull()) soloButton->setIcon(impl_->soloIcon);
  soloButton->setIconSize(QSize(15, 15));
  soloButton->setFocusPolicy(Qt::NoFocus);
  applyLayerPanelButtonPalette(soloButton);

  auto audioButton = impl_->audioButton = new QPushButton();
  audioButton->setFixedSize(QSize(kLayerColumnWidth, kLayerHeaderButtonSize));
  if (!impl_->audioIcon.isNull()) audioButton->setIcon(impl_->audioIcon);
  audioButton->setIconSize(QSize(15, 15));
  audioButton->setFocusPolicy(Qt::NoFocus);
  applyLayerPanelButtonPalette(audioButton);

  auto shyButton = impl_->shyButton = new QPushButton;
  shyButton->setFixedSize(QSize(kLayerColumnWidth, kLayerHeaderButtonSize));
  shyButton->setCheckable(true);
  if (!impl_->shyIcon.isNull()) shyButton->setIcon(impl_->shyIcon);
  shyButton->setToolTip("Master Shy Switch");
  applyLayerPanelButtonPalette(shyButton);

  auto layerNameButton = impl_->layerNameButton =
      new QPushButton(tt("layer_panel.header_layer_property", "Layer / Property"));
  layerNameButton->setFocusPolicy(Qt::NoFocus);
  layerNameButton->setAttribute(Qt::WA_TransparentForMouseEvents, true);
  applyLayerPanelButtonPalette(layerNameButton);

  auto selectionMenuButton = impl_->selectionMenuButton = new QPushButton();
  selectionMenuButton->setFocusPolicy(Qt::NoFocus);
  selectionMenuButton->setFlat(true);
  selectionMenuButton->setIcon(QIcon(resolveIconPath("Studio/timeline_actions.svg")));
  selectionMenuButton->setToolTip(tt("layer_panel.menu_selection_tip", "Operations for selected layers"));
  applyLayerPanelButtonPalette(selectionMenuButton);
  
  auto parentHeader = impl_->parentHeaderButton = new QPushButton("Parent");
  parentHeader->setFixedWidth(kInlineParentWidth);
  parentHeader->setToolTip(QString());
  parentHeader->setFocusPolicy(Qt::NoFocus);
  parentHeader->setAttribute(Qt::WA_TransparentForMouseEvents, true);
  applyLayerPanelButtonPalette(parentHeader);
  
  auto blendHeader = impl_->blendHeaderButton = new QPushButton("Blend");
  blendHeader->setFixedWidth(kInlineBlendWidth);
  blendHeader->setToolTip(QString());
  blendHeader->setFocusPolicy(Qt::NoFocus);
  blendHeader->setAttribute(Qt::WA_TransparentForMouseEvents, true);
  applyLayerPanelButtonPalette(blendHeader);

  auto* valueHeader = new QPushButton(QStringLiteral("Value"), this);
  valueHeader->setAttribute(Qt::WA_TransparentForMouseEvents, true);
  valueHeader->setFocusPolicy(Qt::NoFocus);
  applyLayerPanelButtonPalette(valueHeader);
  valueHeader->setFlat(true);
  const QVector<QWidget*> states{visButton, lockButton, soloButton, audioButton, shyButton};
  for (auto* control : states) {
    control->setParent(this);
    if (auto* button = qobject_cast<QPushButton*>(control)) button->setFlat(true);
    control->show();
  }
  for (auto* control : {layerNameButton, selectionMenuButton, parentHeader, blendHeader}) {
    control->setParent(this);
    control->setFlat(true);
    control->show();
  }
  new LayerHeaderGeometry(this, states, layerNameButton, valueHeader,
                          selectionMenuButton, parentHeader, blendHeader);

  // A continuous column surface, with interactive feedback supplied by the
  // existing button style. Do not fill every flat button as a separate tile.
  QPalette headerPalette = palette();
  headerPalette.setColor(QPalette::Window, QColor(35, 39, 43));
  setPalette(headerPalette);
  setAutoFillBackground(true);
  for (auto* control : {visButton, lockButton, soloButton, audioButton, shyButton,
                        layerNameButton, valueHeader, selectionMenuButton,
                        parentHeader, blendHeader}) {
    control->setFlat(true);
    control->setAutoFillBackground(false);
    control->setAttribute(Qt::WA_StyledBackground, false);
    QPalette palette = control->palette();
    for (const auto group : {QPalette::Active, QPalette::Inactive,
                             QPalette::Disabled}) {
      palette.setColor(group, QPalette::Button,
                       headerPalette.color(QPalette::Window));
      palette.setColor(group, QPalette::Window,
                       headerPalette.color(QPalette::Window));
    }
    control->setPalette(palette);
    QFont labelFont = control->font();
    labelFont.setPointSizeF(std::max(10.0, labelFont.pointSizeF()));
    control->setFont(labelFont);
    control->setIconSize(QSize(18, 18));
  }

  QObject::connect(shyButton, &QPushButton::toggled, this, [this](bool checked) {
    Q_EMIT shyToggled(checked);
  });
  QObject::connect(visButton, &QPushButton::clicked, this, [this]() {
    auto* service = ArtifactProjectService::instance();
    auto comp = service ? service->currentComposition().lock() : ArtifactCompositionPtr{};
    if (!service || !comp) {
      return;
    }
    auto* panel = qobject_cast<ArtifactLayerPanelWidget*>(parentWidget());
    const LayerID selectedId = panel ? panel->selectedLayerId() : LayerID{};
    auto layer = selectedId.isNil() ? ArtifactAbstractLayerPtr{} : comp->layerById(selectedId);
    if (!layer) {
      return;
    }
    if (applyLayerPanelCommand(std::make_unique<SetLayerVisibilityCommand>(
            layer, !layer->isVisible())) && panel) {
      panel->updateLayout();
    }
  });
  QObject::connect(lockButton, &QPushButton::clicked, this, [this]() {
    auto* service = ArtifactProjectService::instance();
    auto comp = service ? service->currentComposition().lock() : ArtifactCompositionPtr{};
    if (!service || !comp) {
      return;
    }
    auto* panel = qobject_cast<ArtifactLayerPanelWidget*>(parentWidget());
    const LayerID selectedId = panel ? panel->selectedLayerId() : LayerID{};
    auto layer = selectedId.isNil() ? ArtifactAbstractLayerPtr{} : comp->layerById(selectedId);
    if (!layer) {
      return;
    }
    if (applyLayerPanelCommand(std::make_unique<SetLayerLockCommand>(
            layer, !layer->isLocked())) && panel) {
      panel->updateLayout();
    }
  });
  QObject::connect(soloButton, &QPushButton::clicked, this, [this]() {
    auto* service = ArtifactProjectService::instance();
    auto comp = service ? service->currentComposition().lock() : ArtifactCompositionPtr{};
    if (!service || !comp) {
      return;
    }
    auto* panel = qobject_cast<ArtifactLayerPanelWidget*>(parentWidget());
    const LayerID selectedId = panel ? panel->selectedLayerId() : LayerID{};
    auto layer = selectedId.isNil() ? ArtifactAbstractLayerPtr{} : comp->layerById(selectedId);
    if (!layer) {
      return;
    }
    if (applyLayerPanelCommand(std::make_unique<SetLayerSoloCommand>(
            layer, !layer->isSolo())) && panel) {
      panel->updateLayout();
    }
  });
  QObject::connect(audioButton, &QPushButton::clicked, this, [this]() {
    auto* service = ArtifactProjectService::instance();
    auto comp = service ? service->currentComposition().lock() : ArtifactCompositionPtr{};
    if (!service || !comp) {
      return;
    }
    auto* panel = qobject_cast<ArtifactLayerPanelWidget*>(parentWidget());
    const LayerID selectedId = panel ? panel->selectedLayerId() : LayerID{};
    auto layer = selectedId.isNil() ? ArtifactAbstractLayerPtr{} : comp->layerById(selectedId);
    if (!layer) {
      return;
    }
    if (auto videoLayer = ArtifactCore::dynamicPointerCast<ArtifactVideoLayer>(layer)) {
      if (applyLayerPropertyValues(
              videoLayer, QStringLiteral("Toggle Video Audio Mute"),
              {{QStringLiteral("video.audioMuted"),
                QVariant(!videoLayer->isAudioMuted())}}) && panel) {
        panel->updateLayout();
      }
      return;
    }
    if (auto audioLayer = ArtifactCore::dynamicPointerCast<ArtifactAudioLayer>(layer)) {
      if (applyLayerPropertyValues(
              audioLayer, QStringLiteral("Toggle Audio Mute"),
              {{QStringLiteral("audio.muted"), QVariant(!audioLayer->isMuted())}}) && panel) {
        panel->updateLayout();
      }
    }
  });

  setAutoFillBackground(true);
  {
    const auto& theme = ArtifactCore::currentDCCTheme();
    QPalette pal = palette();
    pal.setColor(QPalette::Window, QColor(35, 39, 43));
    pal.setColor(QPalette::WindowText, themeColor(theme.textColor, QColor(QStringLiteral("#CCC"))));
    setPalette(pal);
  }
  setFixedHeight(kLayerHeaderHeight);
  // Column controls share the header surface; retain standard button input
  // and hover handling without a separate raised box around every title.
  for (auto *button : findChildren<QPushButton *>()) {
    button->setFlat(true);
    button->setAutoFillBackground(false);
    QPalette headerPalette = button->palette();
    headerPalette.setColor(QPalette::Button, QColor(35, 39, 43));
    headerPalette.setColor(QPalette::Window, QColor(35, 39, 43));
    button->setPalette(headerPalette);
  }
}

 ArtifactLayerPanelHeaderWidget::~ArtifactLayerPanelHeaderWidget()
 {
  delete impl_;
 }

int ArtifactLayerPanelHeaderWidget::buttonSize() const { return kLayerHeaderButtonSize; }
int ArtifactLayerPanelHeaderWidget::iconSize() const { return 18; }
QPushButton* ArtifactLayerPanelHeaderWidget::selectionMenuButton() const { return impl_ ? impl_->selectionMenuButton : nullptr; }
int ArtifactLayerPanelHeaderWidget::totalHeaderHeight() const
{
 return minimumHeight() > 0 ? minimumHeight() : sizeHint().height();
}

void ArtifactLayerPanelHeaderWidget::mousePressEvent(QMouseEvent* event)
{
 QWidget::mousePressEvent(event);
}

void ArtifactLayerPanelHeaderWidget::mouseMoveEvent(QMouseEvent* event)
{
 QWidget::mouseMoveEvent(event);
}

void ArtifactLayerPanelHeaderWidget::mouseReleaseEvent(QMouseEvent* event)
{
 QWidget::mouseReleaseEvent(event);
}

void ArtifactLayerPanelHeaderWidget::leaveEvent(QEvent* event)
{
 QWidget::leaveEvent(event);
}

void ArtifactLayerPanelHeaderWidget::dragEnterEvent(QDragEnterEvent* event)
{
  const QStringList validPaths = collectTimelineDroppedPaths(event->mimeData());
  if (!validPaths.isEmpty()) {
    event->acceptProposedAction();
    return;
  }
  event->ignore();
}

void ArtifactLayerPanelHeaderWidget::dragMoveEvent(QDragMoveEvent* event)
{
  const QStringList validPaths = collectTimelineDroppedPaths(event->mimeData());
  if (!validPaths.isEmpty()) {
    event->acceptProposedAction();
    return;
  }
  event->ignore();
}

void ArtifactLayerPanelHeaderWidget::dropEvent(QDropEvent* event)
{
  const QStringList validPaths = collectTimelineDroppedPaths(event->mimeData());
  if (validPaths.isEmpty()) {
    event->ignore();
    return;
  }
  importTimelineDroppedPaths(validPaths);
  event->acceptProposedAction();
}

// ============================================================================
// ArtifactLayerPanelWidget Implementation
// ============================================================================

using RowKind = TimelineRowKind;

struct VisibleRow {
 ArtifactAbstractLayerPtr layer;
 int depth = 0;
 bool hasChildren = false;
 bool expanded = true;
 RowKind kind = RowKind::Layer;
 QString label;
 QString propertyPath;
 QString groupKey;
 QString auxiliaryText;
 LayerPresentationBadgeTone auxiliaryTone = LayerPresentationBadgeTone::Neutral;
 QString stateText;
 LayerPresentationBadgeTone stateTone = LayerPresentationBadgeTone::Neutral;
 QString transitionId;
 QString nodeId;
};

class RenameGroupContainerCommand final : public UndoCommand {
public:
 RenameGroupContainerCommand(ArtifactCompositionPtr composition, QString containerId,
                             QString beforeName, QString afterName)
     : composition_(std::move(composition)), containerId_(std::move(containerId)),
       beforeName_(std::move(beforeName)), afterName_(std::move(afterName)) {}

 void redo() override { lastOperationSucceeded_ = apply(afterName_); }
 void undo() override { lastOperationSucceeded_ = apply(beforeName_); }
 QString label() const override { return QStringLiteral("Rename Group Container"); }
 bool lastOperationSucceeded() const override { return lastOperationSucceeded_; }

private:
 bool apply(const QString& name) {
  if (!composition_) return false;
  const bool changed = composition_->setGroupContainerDisplayName(containerId_, name);
  if (changed) {
   if (auto* manager = UndoManager::instance()) manager->notifyAnythingChanged();
  }
  return changed;
 }

 ArtifactCompositionPtr composition_;
 QString containerId_;
 QString beforeName_;
 QString afterName_;
 bool lastOperationSucceeded_ = true;
};

class SetLayerNodeParentCommand final : public UndoCommand {
public:
 SetLayerNodeParentCommand(ArtifactCompositionPtr composition, LayerID layerId,
                           QString beforeParentId, QString afterParentId)
     : composition_(std::move(composition)), layerId_(std::move(layerId)),
       beforeParentId_(std::move(beforeParentId)),
       afterParentId_(std::move(afterParentId)) {}

 void redo() override { lastOperationSucceeded_ = apply(afterParentId_); }
 void undo() override { lastOperationSucceeded_ = apply(beforeParentId_); }
 QString label() const override { return QStringLiteral("Move Layer to Group Container"); }
 bool lastOperationSucceeded() const override { return lastOperationSucceeded_; }

private:
 bool apply(const QString& parentId) {
  if (!composition_) return false;
  const bool changed = composition_->setLayerNodeParent(layerId_, parentId);
  if (changed) {
   if (auto* manager = UndoManager::instance()) manager->notifyAnythingChanged();
  }
  return changed;
 }

 ArtifactCompositionPtr composition_;
 LayerID layerId_;
 QString beforeParentId_;
 QString afterParentId_;
 bool lastOperationSucceeded_ = true;
};

class RemoveGroupContainerCommand final : public UndoCommand {
public:
 RemoveGroupContainerCommand(ArtifactCompositionPtr composition, QString containerId,
                             QString displayName, QVector<LayerID> childIds,
                             bool expanded = true)
     : composition_(std::move(composition)), containerId_(std::move(containerId)),
       displayName_(std::move(displayName)), childIds_(std::move(childIds)),
       expanded_(expanded) {}

 void redo() override {
  lastOperationSucceeded_ = composition_ && composition_->removeGroupContainer(containerId_);
  if (lastOperationSucceeded_) {
   if (auto* manager = UndoManager::instance()) manager->notifyAnythingChanged();
  }
 }
 void undo() override {
  if (!composition_) {
   lastOperationSucceeded_ = false;
   return;
  }
  lastOperationSucceeded_ = !composition_->createGroupContainer(
      displayName_, childIds_, containerId_).isEmpty();
  if (lastOperationSucceeded_) {
   // createGroupContainer seeds expanded=true; restore what the node had so an
   // ungroup/redo round-trip does not silently reopen the group.
   composition_->setGroupContainerExpanded(containerId_, expanded_);
   if (auto* manager = UndoManager::instance()) manager->notifyAnythingChanged();
  }
 }
 QString label() const override { return QStringLiteral("Ungroup Container"); }
 bool lastOperationSucceeded() const override { return lastOperationSucceeded_; }

private:
 ArtifactCompositionPtr composition_;
 QString containerId_;
 QString displayName_;
 QVector<LayerID> childIds_;
 bool expanded_ = true;
 bool lastOperationSucceeded_ = true;
};

// Column index -> container switch. Audio (3) and Pick Whip (5) have no
// container-level meaning and are reported as no switch.
std::optional<GroupContainerSwitch> groupContainerSwitchForColumn(int column)
{
 switch (column) {
 case 0: return GroupContainerSwitch::Visible;
 case 1: return GroupContainerSwitch::Locked;
 case 2: return GroupContainerSwitch::Solo;
 case 4: return GroupContainerSwitch::Shy;
 default: return std::nullopt;
 }
}

// Applies one switch to every child of a standalone container as a single undo
// step. Children that are already locked are skipped for the non-lock switches,
// mirroring the per-layer rule so a locked child never changes implicitly.
bool applyGroupContainerSwitchToChildren(
 const ArtifactCompositionPtr& composition, const QString& containerId,
 const GroupContainerSwitch which, const bool target)
{
 if (!composition) return false;
 const auto childIds = composition->groupContainerChildLayerIds(containerId);
 if (childIds.isEmpty()) return false;
 QVector<ArtifactAbstractLayerPtr> targets;
 targets.reserve(childIds.size());
 for (const auto& childId : childIds) {
  auto child = composition->layerById(childId);
  if (!child) continue;
  if (which != GroupContainerSwitch::Locked && child->isLocked()) continue;
  targets.push_back(std::move(child));
 }
 if (targets.isEmpty()) return false;
 const auto makeCommand = [&](const ArtifactAbstractLayerPtr& layer)
     -> std::unique_ptr<UndoCommand> {
  switch (which) {
  case GroupContainerSwitch::Visible:
   return std::make_unique<SetLayerVisibilityCommand>(layer, target);
  case GroupContainerSwitch::Locked:
   return std::make_unique<SetLayerLockCommand>(layer, target);
  case GroupContainerSwitch::Solo:
   return std::make_unique<SetLayerSoloCommand>(layer, target);
  case GroupContainerSwitch::Shy:
   return std::make_unique<SetLayerShyCommand>(layer, target);
  }
  return std::unique_ptr<UndoCommand>{};
 };
 if (auto* undo = UndoManager::instance()) {
  // One macro so a container switch is a single undo step for the whole group.
  auto macro = std::make_unique<MacroUndoCommand>(
   QStringLiteral("Set Group Container Switch"));
  for (const auto& layer : targets) {
   if (auto child = makeCommand(layer)) macro->addChild(std::move(child));
  }
  return undo->push(std::move(macro));
 }
 bool applied = false;
 for (const auto& layer : targets) {
  auto command = makeCommand(layer);
  if (!command) continue;
  command->redo();
  applied = applied || command->lastOperationSucceeded();
 }
 return applied;
}

class SetGroupContainerExpandedCommand final : public UndoCommand {
public:
  SetGroupContainerExpandedCommand(ArtifactCompositionPtr composition,
                                   QString containerId, bool beforeExpanded,
                                   bool afterExpanded)
      : composition_(std::move(composition)), containerId_(std::move(containerId)),
        beforeExpanded_(beforeExpanded), afterExpanded_(afterExpanded) {}

  void redo() override { lastOperationSucceeded_ = apply(afterExpanded_); }
  void undo() override { lastOperationSucceeded_ = apply(beforeExpanded_); }
  QString label() const override { return QStringLiteral("Expand/Collapse Group Container"); }
  bool lastOperationSucceeded() const override { return lastOperationSucceeded_; }

private:
  bool apply(const bool expanded) {
   if (!composition_) return false;
   const bool changed = composition_->setGroupContainerExpanded(containerId_, expanded);
   if (changed) {
    if (auto* manager = UndoManager::instance()) manager->notifyAnythingChanged();
   }
   return changed;
  }

  ArtifactCompositionPtr composition_;
  QString containerId_;
  bool beforeExpanded_ = true;
  bool afterExpanded_ = true;
  bool lastOperationSucceeded_ = true;
};

QString groupLayerSummaryText(const ArtifactAbstractLayerPtr& layer)
{
  if (!timelineIsGroupLayerResolved(layer)) {
   return {};
  }
 auto* groupLayer = dynamic_cast<ArtifactGroupLayer*>(layer.get());
 if (!groupLayer) {
  return QStringLiteral("Group");
 }
 const int childCount = static_cast<int>(groupLayer->children().size());
 if (childCount <= 0) {
  return QStringLiteral("Empty Group");
 }
 return QStringLiteral("%1 items").arg(childCount);
}

QString summarizeLayerState(const ArtifactAbstractLayerPtr& layer)
{
 if (!layer) {
  return {};
 }
 if (!layer->isVisible()) {
  return QStringLiteral("Hidden");
 }
 if (layer->isLocked()) {
  return QStringLiteral("Locked");
 }
 if (layer->isSolo()) {
  return QStringLiteral("Solo");
 }
 if (layer->isShy()) {
  return QStringLiteral("Shy");
 }
 const bool hasMasks = layer->hasMasks();
 const auto layerId = layer->id();
 bool hasMattes = false;
 for (const auto& ref : layer->matteReferences()) {
  if (ref.enabled && !ref.sourceLayerId.isNil() && ref.sourceLayerId != layerId) {
   hasMattes = true;
   break;
  }
 }
 if (hasMasks && hasMattes) {
  return QStringLiteral("Mask + Matte");
 }
 if (hasMasks) {
  return QStringLiteral("Masked");
 }
 if (hasMattes) {
  return QStringLiteral("Matted");
 }
 if (layer->hasParent()) {
  return QStringLiteral("Child");
 }
 return {};
}

QString appendMotionDynamicsState(const ArtifactAbstractLayerPtr& layer,
                                  const QString& state)
{
 if (!layer) {
  return state;
 }
 const auto enabled = layer->getProperty(QStringLiteral("motion.enabled"));
 if (!enabled || !enabled->getValue().toBool()) {
  return state;
 }
 return state.isEmpty() ? QStringLiteral("Dynamics")
                        : state + QStringLiteral(" · Dynamics");
}

LayerPresentationBadgeTone summarizeLayerStateTone(const ArtifactAbstractLayerPtr& layer)
{
 if (!layer) {
  return LayerPresentationBadgeTone::Neutral;
 }
 if (!layer->isVisible()) {
  return LayerPresentationBadgeTone::Neutral;
 }
 if (layer->isLocked() || layer->isShy()) {
  return LayerPresentationBadgeTone::Special;
 }
 if (layer->isSolo()) {
  return LayerPresentationBadgeTone::Motion;
 }
  bool hasMattes = false;
  const auto layerId = layer->id();
  for (const auto& ref : layer->matteReferences()) {
   if (ref.enabled && !ref.sourceLayerId.isNil() && ref.sourceLayerId != layerId) {
    hasMattes = true;
    break;
   }
  }
  if (layer->hasMasks() || hasMattes) {
  return LayerPresentationBadgeTone::Special;
 }
 if (layer->hasParent()) {
  return LayerPresentationBadgeTone::Container;
 }
 return LayerPresentationBadgeTone::Neutral;
}

bool layerMatchesDisplayMode(const ArtifactAbstractLayerPtr& layer,
                             const TimelineLayerDisplayMode mode,
                             const LayerID& selectedLayerId)
{
 if (!layer) {
  return false;
 }
 switch (mode) {
 case TimelineLayerDisplayMode::AudioOnly:
  return layer->hasAudio();
 case TimelineLayerDisplayMode::VideoOnly:
  return layer->hasVideo();
 case TimelineLayerDisplayMode::SelectedOnly:
  return !selectedLayerId.isNil() && layer->id() == selectedLayerId;
 case TimelineLayerDisplayMode::AllLayers:
 case TimelineLayerDisplayMode::AnimatedOnly:
 case TimelineLayerDisplayMode::ImportantAndKeyframed:
 default:
  return true;
 }
}

bool propertyMatchesDisplayMode(const ArtifactCore::AbstractPropertyPtr& property,
                                const TimelineLayerDisplayMode mode)
{
 if (!property) {
  return false;
 }
 switch (mode) {
 case TimelineLayerDisplayMode::AnimatedOnly:
 case TimelineLayerDisplayMode::ImportantAndKeyframed:
 case TimelineLayerDisplayMode::KeyframesOnly:
  return property->isAnimatable() && property->hasKeyFrames();
 case TimelineLayerDisplayMode::AudioOnly:
 case TimelineLayerDisplayMode::VideoOnly:
 case TimelineLayerDisplayMode::SelectedOnly:
 case TimelineLayerDisplayMode::AllLayers:
 default:
  return true;
 }
}

bool propertyMatchesChannelFilter(const ArtifactCore::AbstractPropertyPtr& property,
                                  const ArtifactLayerPanelWidget::PropertyChannelFilter filter)
{
 if (!property || filter == ArtifactLayerPanelWidget::PropertyChannelFilter::All) return true;
 const QString path = property->getName().toLower();
 const bool transform = path.startsWith(QStringLiteral("transform."));
 const bool audioAutomation =
     path == QStringLiteral("audio.volume") ||
     path == QStringLiteral("audio.pan") ||
     path == QStringLiteral("audio.clipgaindb");
 const bool effect = path.startsWith(QStringLiteral("effect.")) || path.startsWith(QStringLiteral("effects."));
 if (filter == ArtifactLayerPanelWidget::PropertyChannelFilter::Transform) return transform;
 if (filter == ArtifactLayerPanelWidget::PropertyChannelFilter::Audio) return audioAutomation;
 return filter == ArtifactLayerPanelWidget::PropertyChannelFilter::Effect ? effect : true;
}

bool groupHasVisibleProperties(const ArtifactCore::PropertyGroup& group,
                               const TimelineLayerDisplayMode mode,
                               const ArtifactLayerPanelWidget::PropertyChannelFilter filter)
{
 for (const auto& property : group.sortedProperties()) {
  if (propertyMatchesDisplayMode(property, mode) && propertyMatchesChannelFilter(property, filter)) {
   return true;
  }
 }
 return false;
}

ArtifactLayerSelectionManager* currentLayerSelectionManager()
{
 auto* app = ArtifactApplicationManager::instance();
 return app ? app->layerSelectionManager() : nullptr;
}

QVector<LayerID> selectedLayerIdsSnapshot()
{
 QVector<LayerID> ids;
 auto* selectionManager = currentLayerSelectionManager();
 if (!selectionManager) {
  return ids;
 }

 const auto selected = selectionManager->selectedLayersInOrder();
 ids.reserve(static_cast<int>(selected.size()));
 for (const auto& layer : selected) {
  if (layer) {
   ids.push_back(layer->id());
  }
 }
 return ids;
}

bool isLayerSelectedInSelectionManager(const LayerID& id)
{
 if (id.isNil()) {
  return false;
 }
 auto* selectionManager = currentLayerSelectionManager();
 if (!selectionManager) {
  return false;
 }
 const auto selected = selectionManager->selectedLayers();
 for (const auto& layer : selected) {
  if (layer && layer->id() == id) {
   return true;
  }
 }
 return false;
}

QVector<LayerID> selectedLayerIdsInVisibleOrder(const QVector<VisibleRow>& rows)
{
  QVector<LayerID> ids;
  for (const auto& row : rows) {
  if (row.kind != RowKind::Layer || !row.layer) {
   continue;
  }
  if (isLayerSelectedInSelectionManager(row.layer->id())) {
   ids.push_back(row.layer->id());
  }
  }
  return ids;
}

QVector<LayerID> selectedLayerIdsInCompositionOrder(const ArtifactCompositionPtr& comp,
                                                   const QVector<LayerID>& selectedIds)
{
  QVector<LayerID> ordered;
  if (!comp || selectedIds.isEmpty()) {
    return ordered;
  }
  QSet<QString> wanted;
  for (const auto& id : selectedIds) {
    if (!id.isNil()) {
      wanted.insert(id.toString());
    }
  }
  for (const auto& layer : comp->allLayer()) {
    if (layer && wanted.contains(layer->id().toString())) {
      ordered.push_back(layer->id());
    }
  }
  return ordered;
}

QVector<LayerID> layerIdsWithStride(const QVector<LayerID>& orderedIds, int stride, int offset)
{
  QVector<LayerID> ids;
  if (stride <= 0) {
    return ids;
  }
  for (int i = offset; i < orderedIds.size(); i += stride) {
    ids.push_back(orderedIds[i]);
  }
  return ids;
}

QVector<LayerID> layerIdsWithSameName(const ArtifactCompositionPtr& comp, const QVector<LayerID>& selectedIds)
{
  QVector<LayerID> ids;
  if (!comp || selectedIds.isEmpty()) {
    return ids;
  }

  QSet<QString> names;
  for (const auto& id : selectedIds) {
    auto layer = comp->layerById(id);
    if (!layer) {
      continue;
    }
    const QString name = layer->layerName().trimmed();
    if (!name.isEmpty()) {
      names.insert(name);
    }
  }
  if (names.isEmpty()) {
    return ids;
  }

  for (const auto& layer : comp->allLayer()) {
    if (!layer) {
      continue;
    }
    if (names.contains(layer->layerName().trimmed())) {
      ids.push_back(layer->id());
    }
  }
  return ids;
}

void replaceSelectionWithIds(const ArtifactCompositionPtr& comp, const QVector<LayerID>& ids)
{
  auto* selectionManager = currentLayerSelectionManager();
  if (!selectionManager) {
    return;
  }

  selectionManager->setActiveComposition(comp);
  selectionManager->clearSelection();
  for (const auto& id : ids) {
    if (comp) {
      selectionManager->addToSelection(comp->layerById(id));
    }
  }
}

bool shuffleSelectedLayers(const ArtifactCompositionPtr& comp,
                           const QVector<LayerID>& selectedIds, int presetIndex)
{
  if (!comp || selectedIds.size() < 2) {
    return false;
  }

  auto orderedIds = selectedLayerIdsInCompositionOrder(comp, selectedIds);
  if (orderedIds.size() < 2) {
    return false;
  }

  switch (presetIndex % 4) {
  case 0:
    std::reverse(orderedIds.begin(), orderedIds.end());
    break;
  case 1:
    if (orderedIds.size() > 2) {
      QVector<LayerID> mixed;
      mixed.reserve(orderedIds.size());
      int left = 0;
      int right = orderedIds.size() - 1;
      while (left <= right) {
        mixed.push_back(orderedIds[left++]);
        if (left <= right) {
          mixed.push_back(orderedIds[right--]);
        }
      }
      orderedIds = mixed;
    }
    break;
  case 2:
    if (orderedIds.size() > 2) {
      QVector<LayerID> shifted;
      shifted.reserve(orderedIds.size());
      for (int i = 1; i < orderedIds.size(); ++i) {
        shifted.push_back(orderedIds[i]);
      }
      shifted.push_back(orderedIds.front());
      orderedIds = shifted;
    }
    break;
  default:
    if (orderedIds.size() > 3) {
      QVector<LayerID> spaced;
      spaced.reserve(orderedIds.size());
      for (int i = 0; i < orderedIds.size(); i += 2) {
        spaced.push_back(orderedIds[i]);
      }
      for (int i = 1; i < orderedIds.size(); i += 2) {
        spaced.push_back(orderedIds[i]);
      }
      orderedIds = spaced;
    }
    break;
  }

  const auto layers = comp->allLayer();
  QVector<LayerID> untouched;
  untouched.reserve(layers.size() - orderedIds.size());
  QSet<QString> moved;
  for (const auto& id : orderedIds) {
    moved.insert(id.toString());
  }
  for (const auto& layer : layers) {
    if (!layer || moved.contains(layer->id().toString())) {
      continue;
    }
    untouched.push_back(layer->id());
  }

  int insertIndex = 0;
  for (const auto& layerId : untouched) {
    if (comp->layerById(layerId)) {
      comp->moveLayerToIndex(layerId, insertIndex++);
    }
  }
  for (const auto& layerId : orderedIds) {
    if (comp->layerById(layerId)) {
      comp->moveLayerToIndex(layerId, insertIndex++);
    }
  }
  return true;
}

void nudgeSelectedLayerSpacing(const ArtifactCompositionPtr& comp,
                               const QVector<LayerID>& selectedIds,
                               Qt::Key key)
{
  if (!comp || selectedIds.size() < 2) {
    return;
  }
  const int step = 8;
  const int delta = (key == Qt::Key_Left || key == Qt::Key_Up) ? -step : step;
  for (const auto& id : selectedIds) {
    auto layer = comp->layerById(id);
    if (!layer) {
      continue;
    }
    const ArtifactCore::RationalTime time(0, 30000);
    const float x = layer->transform3D().positionX();
    const float y = layer->transform3D().positionY();
    if (key == Qt::Key_Left || key == Qt::Key_Right) {
      layer->transform3D().setPosition(time, x + delta, y);
    } else {
      layer->transform3D().setPosition(time, x, y + delta);
    }
    layer->changed();
  }
}

QVector<LayerID> visibleLayerIdsInRange(const QVector<VisibleRow>& rows,
                                        const LayerID& from,
                                        const LayerID& to)
{
 if (from.isNil() || to.isNil()) {
  return {};
 }

 int fromIndex = -1;
 int toIndex = -1;
 for (int i = 0; i < rows.size(); ++i) {
  const auto& row = rows[i];
  if (row.kind != RowKind::Layer || !row.layer) {
   continue;
  }
  if (fromIndex < 0 && row.layer->id() == from) {
   fromIndex = i;
  }
  if (toIndex < 0 && row.layer->id() == to) {
   toIndex = i;
  }
  if (fromIndex >= 0 && toIndex >= 0) {
   break;
  }
 }

 if (fromIndex < 0 || toIndex < 0) {
  return {};
 }

 const int begin = std::min(fromIndex, toIndex);
 const int end = std::max(fromIndex, toIndex);
 QVector<LayerID> ids;
 for (int i = begin; i <= end; ++i) {
  const auto& row = rows[i];
  if (row.kind == RowKind::Layer && row.layer) {
   ids.push_back(row.layer->id());
  }
 }
 return ids;
}

QString matteTypeToText(MatteType type)
{
 switch (type) {
 case MatteType::Alpha:
  return QStringLiteral("Alpha");
 case MatteType::Luma:
  return QStringLiteral("Luma");
 case MatteType::InverseAlpha:
  return QStringLiteral("Inv Alpha");
 case MatteType::InverseLuma:
  return QStringLiteral("Inv Luma");
 }
 return QStringLiteral("Matte");
}

QString matteBlendModeToText(MatteBlendMode mode)
{
 switch (mode) {
 case MatteBlendMode::Add:
  return QStringLiteral("Add");
 case MatteBlendMode::Subtract:
  return QStringLiteral("Sub");
 case MatteBlendMode::Intersect:
  return QStringLiteral("Int");
 case MatteBlendMode::Difference:
  return QStringLiteral("Diff");
 }
 return QStringLiteral("Blend");
}

QString maskModeToText(MaskMode mode)
{
 switch (mode) {
 case MaskMode::Add:
  return QStringLiteral("Add");
 case MaskMode::Subtract:
  return QStringLiteral("Sub");
 case MaskMode::Intersect:
  return QStringLiteral("Int");
 case MaskMode::Difference:
  return QStringLiteral("Diff");
 }
 return QStringLiteral("Mask");
}

QString matteSummaryLabel(const ArtifactCompositionPtr& comp,
                          const LayerMatteReference& ref, int index)
{
 const QString base = QStringLiteral("Matte %1").arg(index + 1);
 QString sourceName = QStringLiteral("<missing source>");
 if (comp && !ref.sourceLayerId.isNil()) {
  if (const auto source = comp->layerById(ref.sourceLayerId)) {
   sourceName = source->layerName().trimmed();
   if (sourceName.isEmpty()) {
    sourceName = ref.sourceLayerId.toString();
   }
  }
 }
 if (sourceName == QStringLiteral("<missing source>") &&
     !ref.sourceAssetPath.isEmpty()) {
  sourceName = QFileInfo(ref.sourceAssetPath).fileName();
 }
 QStringList tags;
 tags << QStringLiteral("Source: %1").arg(sourceName);
 tags << matteTypeToText(ref.type);
 tags << QStringLiteral("Blend %1").arg(matteBlendModeToText(ref.blendMode));
  if (ref.invert) {
  tags << QStringLiteral("Inverted");
 }
 if (!ref.enabled) {
  tags << QStringLiteral("Off");
 }
 if (ref.opacity < 0.999f) {
  tags << QStringLiteral("Opacity %1").arg(QString::number(ref.opacity, 'f', 2));
 }
 return tags.isEmpty() ? base : base + QStringLiteral("  ") + tags.join(QStringLiteral(" / "));
}

QString matteSourceBadgeLabel(const ArtifactCompositionPtr& comp, const ArtifactAbstractLayerPtr& layer)
{
 if (!layer) {
  return QStringLiteral("Matte");
 }

 const auto matteRefs = layer->matteReferences();
 if (matteRefs.empty()) {
  return QStringLiteral("Matte");
 }

 const auto resolveSourceName = [&](const LayerMatteReference& ref) -> QString {
  if (!comp || ref.sourceLayerId.isNil()) {
   return QStringLiteral("<missing>");
  }
  auto source = comp->layerById(ref.sourceLayerId);
  if (!source) {
   return ref.sourceAssetPath.isEmpty()
       ? QStringLiteral("<missing>")
       : QFileInfo(ref.sourceAssetPath).fileName();
  }
  const QString name = source->layerName().trimmed();
  return name.isEmpty() ? ref.sourceLayerId.toString() : name;
 };

 const QString sourceName = resolveSourceName(matteRefs.front());
 const QString matteType = matteTypeToText(matteRefs.front().type);
 if (matteRefs.size() == 1) {
  return QStringLiteral("Matte: %1 (%2)").arg(sourceName, matteType);
 }
 return QStringLiteral("Matte: %1 (%2) +%3").arg(sourceName, matteType).arg(matteRefs.size() - 1);
}

LayerMatteReference makeDefaultMatteReference(const LayerID& sourceLayerId)
{
 LayerMatteReference ref;
 ref.sourceLayerId = sourceLayerId;
 ref.enabled = true;
 ref.type = MatteType::Alpha;
 ref.blendMode = MatteBlendMode::Add;
 ref.fitMode = MatteFitMode::Stretch;
 ref.opacity = 1.0f;
 ref.invert = false;
 return ref;
}

bool matteDropWouldCreateCycle(const ArtifactCompositionPtr& comp,
                               const ArtifactAbstractLayerPtr& targetLayer,
                               const LayerID& sourceLayerId)
{
 if (!comp || !targetLayer || sourceLayerId.isNil()) {
  return true;
 }

 const LayerID targetLayerId = targetLayer->id();
 if (targetLayerId == sourceLayerId) {
  return true;
 }

 QSet<QString> visited;
 QVector<LayerID> pending;
 pending.push_back(sourceLayerId);

 while (!pending.isEmpty()) {
  const LayerID currentId = pending.back();
  pending.pop_back();
  if (currentId.isNil()) {
   continue;
  }

  const QString key = currentId.toString();
  if (visited.contains(key)) {
   continue;
  }
  visited.insert(key);

  if (currentId == targetLayerId) {
   return true;
  }

  auto currentLayer = comp->layerById(currentId);
  if (!currentLayer) {
   continue;
  }

  for (const auto& ref : currentLayer->matteReferences()) {
   if (!ref.enabled || ref.sourceLayerId.isNil()) {
    continue;
   }
   pending.push_back(ref.sourceLayerId);
  }
 }

 return false;
}

bool applyMatteTypeToLayer(const ArtifactCompositionPtr& comp,
                           const ArtifactAbstractLayerPtr& layer,
                           int matteIndex,
                           MatteType matteType)
{
 if (!comp || !layer || matteIndex < 0) {
  return false;
 }
 auto beforeRefs = layer->matteReferences();
 if (matteIndex >= static_cast<int>(beforeRefs.size())) {
  return false;
 }

 auto afterRefs = beforeRefs;
 auto& ref = afterRefs[matteIndex];
 const MatteType previousType = ref.type;
 const bool previousInvert = ref.invert;
 ref.type = matteType;
 ref.invert = false;
 if (ref.type == previousType && ref.invert == previousInvert) {
  return false;
 }

  auto cmd = std::make_unique<ChangeLayerMatteReferencesCommand>(layer,
                                                   std::move(beforeRefs),
                                                   std::move(afterRefs));
  auto *undo = UndoManager::instance();
  if (undo) {
    return undo->push(std::move(cmd));
  }
  cmd->redo();
  return cmd->lastOperationSucceeded();
}

bool toggleMatteEnabled(const ArtifactCompositionPtr& comp,
                        const ArtifactAbstractLayerPtr& layer,
                        int matteIndex)
{
 if (!comp || !layer || matteIndex < 0) {
  return false;
 }
 auto beforeRefs = layer->matteReferences();
 if (matteIndex >= static_cast<int>(beforeRefs.size())) {
  return false;
 }
 auto afterRefs = beforeRefs;
 afterRefs[matteIndex].enabled = !afterRefs[matteIndex].enabled;
  auto cmd = std::make_unique<ChangeLayerMatteReferencesCommand>(layer,
                                                   std::move(beforeRefs),
                                                   std::move(afterRefs));
  auto *undo = UndoManager::instance();
  if (undo) {
    return undo->push(std::move(cmd));
  }
  cmd->redo();
  return cmd->lastOperationSucceeded();
}

bool setMatteOpacity(const ArtifactCompositionPtr& comp,
                     const ArtifactAbstractLayerPtr& layer,
                     int matteIndex, float opacity)
{
 if (!comp || !layer || matteIndex < 0 || !std::isfinite(opacity)) {
  return false;
 }
 auto beforeRefs = layer->matteReferences();
 if (matteIndex >= static_cast<int>(beforeRefs.size())) {
  return false;
 }
 auto afterRefs = beforeRefs;
 afterRefs[matteIndex].opacity = std::clamp(opacity, 0.0f, 1.0f);
 if (std::abs(afterRefs[matteIndex].opacity - beforeRefs[matteIndex].opacity) < 0.0001f) {
  return false;
 }
  auto cmd = std::make_unique<ChangeLayerMatteReferencesCommand>(layer,
                                                   std::move(beforeRefs),
                                                   std::move(afterRefs));
  auto *undo = UndoManager::instance();
  if (undo) {
    return undo->push(std::move(cmd));
  }
  cmd->redo();
  return cmd->lastOperationSucceeded();
}

bool setMatteBlendMode(const ArtifactCompositionPtr& comp,
                       const ArtifactAbstractLayerPtr& layer,
                       int matteIndex, MatteBlendMode blendMode)
{
 if (!comp || !layer || matteIndex < 0) {
  return false;
 }
 auto beforeRefs = layer->matteReferences();
 if (matteIndex >= static_cast<int>(beforeRefs.size())) {
  return false;
 }
 auto afterRefs = beforeRefs;
 if (afterRefs[matteIndex].blendMode == blendMode) {
  return false;
 }
 afterRefs[matteIndex].blendMode = blendMode;
  auto cmd = std::make_unique<ChangeLayerMatteReferencesCommand>(layer,
                                                   std::move(beforeRefs),
                                                   std::move(afterRefs));
  auto *undo = UndoManager::instance();
  if (undo) {
    return undo->push(std::move(cmd));
  }
  cmd->redo();
  return cmd->lastOperationSucceeded();
}

bool setMatteFitMode(const ArtifactCompositionPtr& comp,
                     const ArtifactAbstractLayerPtr& layer,
                     int matteIndex, MatteFitMode fitMode)
{
 if (!comp || !layer || matteIndex < 0) {
  return false;
 }
 auto beforeRefs = layer->matteReferences();
 if (matteIndex >= static_cast<int>(beforeRefs.size())) {
  return false;
 }
 auto afterRefs = beforeRefs;
 if (afterRefs[matteIndex].fitMode == fitMode) {
  return false;
 }
 afterRefs[matteIndex].fitMode = fitMode;
  auto cmd = std::make_unique<ChangeLayerMatteReferencesCommand>(layer,
                                                   std::move(beforeRefs),
                                                   std::move(afterRefs));
  auto *undo = UndoManager::instance();
  if (undo) {
    return undo->push(std::move(cmd));
  }
  cmd->redo();
  return cmd->lastOperationSucceeded();
}

QString maskSummaryLabel(const LayerMask& mask, int index)
{
 const QString base = QStringLiteral("Mask %1").arg(index + 1);
 QStringList tags;
 const int pathCount = mask.maskPathCount();
 tags << QStringLiteral("%1 path%2").arg(pathCount).arg(pathCount == 1 ? QString() : QStringLiteral("s"));
 QStringList modeTags;
 const int limit = std::min(pathCount, 3);
 for (int i = 0; i < limit; ++i) {
  modeTags << maskModeToText(mask.maskPath(i).mode());
 }
 if (!modeTags.isEmpty()) {
  tags << QStringLiteral("Modes %1").arg(modeTags.join(QStringLiteral(",")));
 }
 if (pathCount > 3) {
  tags << QStringLiteral("+%1 more").arg(pathCount - 3);
 }
 if (!mask.isEnabled()) {
  tags << QStringLiteral("Off");
 }
 return base + QStringLiteral("  ") + tags.join(QStringLiteral(" / "));
}

class ArtifactLayerPanelWidget::Impl
{
public:
 Impl()
  {
  animationIcon = loadLayerPanelPixmap(QStringLiteral("Studio/timeline_animation.svg"));
  visibilityIcon    = loadLayerPanelPixmap(QStringLiteral("Studio/timeline_visibility.svg"));
  lockIcon          = loadLayerPanelPixmap(QStringLiteral("Studio/timeline_lock.svg"));
  soloIcon          = loadLayerPanelPixmap(QStringLiteral("Studio/timeline_solo.svg"));
  audioIcon         = loadLayerPanelPixmap(QStringLiteral("Studio/timeline_audio.svg"));
  shyIcon           = loadLayerPanelPixmap(QStringLiteral("Studio/timeline_shy.svg"));
  parentWhipIcon    = loadLayerPanelPixmap(QStringLiteral("Studio/pick_whip_parent.svg"), QStringLiteral("pick_whip_parent.svg"));
    // [Fix B] 右クリックメニュー用アイコンを構築時にキャッシュ（毎回 SVG パースを防ぐ）
    iconRename        = loadLayerPanelIcon(QStringLiteral("Studio/edit.svg"));
    iconCopy          = loadLayerPanelIcon(QStringLiteral("Studio/content_copy.svg"));
    iconDelete        = loadLayerPanelIcon(QStringLiteral("Studio/delete.svg"));
    iconFileOpen      = loadLayerPanelIcon(QStringLiteral("Studio/file_open.svg"));
    iconVisOn         = loadLayerPanelIcon(QStringLiteral("Studio/timeline_visibility.svg"));
    iconVisOff        = loadLayerPanelIcon(QStringLiteral("Studio/layermenu_visibility_off.svg"), QStringLiteral("visibility_off.svg"));
    iconLock          = loadLayerPanelIcon(QStringLiteral("Studio/timeline_lock.svg"));
    iconUnlock        = loadLayerPanelIcon(QStringLiteral("Studio/lock_open.svg"));
    iconSolo          = loadLayerPanelIcon(QStringLiteral("Studio/timeline_solo.svg"));
    iconShy           = loadLayerPanelIcon(QStringLiteral("Studio/timeline_shy.svg"));
    iconLink          = loadLayerPanelIcon(QStringLiteral("Studio/layermenu_parent_select.svg"));
    iconLinkOff       = loadLayerPanelIcon(QStringLiteral("Studio/layermenu_parent_clear.svg"));
    iconCreateSolid   = loadLayerPanelIcon(QStringLiteral("Studio/palette.svg"));
    iconCreateNull    = loadLayerPanelIcon(QStringLiteral("Studio/transform.svg"));
    iconCreateAdjust  = loadLayerPanelIcon(QStringLiteral("Studio/tune.svg"));
    iconCreateText    = loadLayerPanelIcon(QStringLiteral("Studio/title.svg"));
    iconCreateModel3D = loadLayerPanelIcon(QStringLiteral("Studio/model3d.svg"));
    iconLayerGeneric      = loadLayerPanelIcon(QStringLiteral("Studio/timeline_layer.svg"));
    iconLayerSolid        = loadLayerPanelIcon(QStringLiteral("Studio/layer_composite.svg"));
    iconLayerNoise        = loadLayerPanelIcon(QStringLiteral("Studio/noise_layer.svg"));
    iconLayerImage        = loadLayerPanelIcon(QStringLiteral("Studio/photo_filter.svg"));
    iconLayerSvg          = loadLayerPanelIcon(QStringLiteral("Studio/svg_layer.svg"));
    iconLayerVideo        = loadLayerPanelIcon(QStringLiteral("Studio/videocam.svg"));
    iconLayerAudio        = loadLayerPanelIcon(QStringLiteral("Studio/timeline_audio.svg"));
    iconLayerText         = loadLayerPanelIcon(QStringLiteral("Studio/text_fields.svg"));
    iconLayerShape        = loadLayerPanelIcon(QStringLiteral("Studio/shape_rect.svg"));
    iconLayerPrecomp      = loadLayerPanelIcon(QStringLiteral("Studio/composition.svg"));
    iconLayerCamera       = loadLayerPanelIcon(QStringLiteral("Studio/camera_alt.svg"));
    iconLayerLight        = loadLayerPanelIcon(QStringLiteral("Studio/wb_sunny.svg"));
    iconLayerGroup        = loadLayerPanelIcon(QStringLiteral("Studio/group.svg"));
    iconLayerNull         = loadLayerPanelIcon(QStringLiteral("Studio/transform.svg"));
    iconLayerAdjustment   = loadLayerPanelIcon(QStringLiteral("Studio/tune.svg"));
    iconLayerParticle     = loadLayerPanelIcon(QStringLiteral("Studio/particle.svg"));
    iconLayerClone        = loadLayerPanelIcon(QStringLiteral("Studio/content_copy.svg"));
    iconLayerModel3D      = loadLayerPanelIcon(QStringLiteral("Studio/model3d.svg"));
    iconLayerConstruction = loadLayerPanelIcon(QStringLiteral("Studio/draw.svg"));
  }
  ~Impl() = default;

  CompositionID compositionId;
  ArtifactTimelineKeyframeModel* keyframeModel = nullptr;
  RationalTime currentTime{};
  QString currentPropertyPath;
  int valueEditRow = -1;
  QPoint valueEditStart;
  QVariant valueEditOriginal;
  QVariant valueEditPreview;
  bool valueEditDragging = false;
  AbstractPropertyPtr valueEditAnimatorProperty;
  ArtifactAbstractLayerWeak valueEditAnimatorLayer;
  QVariant valueEditPreviousOverride;
  bool valueEditHadOverride = false;

  void clearAnimatorValuePreview(bool notify = true) {
    if (!valueEditAnimatorProperty) return;
    if (valueEditHadOverride) {
      valueEditAnimatorProperty->setExternalOverride(valueEditPreviousOverride);
    } else {
      valueEditAnimatorProperty->clearExternalOverride();
    }
    const auto layer = valueEditAnimatorLayer.lock();
    valueEditAnimatorProperty.reset();
    valueEditAnimatorLayer.reset();
    valueEditPreviousOverride.clear();
    valueEditHadOverride = false;
    if (layer) {
      layer->setDirty(LayerDirtyFlag::Effect);
      if (notify) layer->changed();
    }
  }
  double valueEditStep = 1.0;
  double valueEditMin = -std::numeric_limits<double>::infinity();
  double valueEditMax = std::numeric_limits<double>::infinity();

  QPixmap visibilityIcon;
  QPixmap lockIcon;
  QPixmap soloIcon;
  QPixmap audioIcon;
  QPixmap shyIcon;
  QPixmap parentWhipIcon;
  // [Fix B] 右クリックメニュー用アイコンキャッシュ
  QIcon iconRename, iconCopy, iconDelete, iconFileOpen;
  QPixmap animationIcon;
  QIcon iconVisOn, iconVisOff, iconLock, iconUnlock, iconSolo, iconShy;
  QIcon iconLink, iconLinkOff;
  QIcon iconCreateSolid, iconCreateNull, iconCreateAdjust, iconCreateText, iconCreateModel3D;
  QIcon iconLayerGeneric, iconLayerSolid, iconLayerNoise, iconLayerImage, iconLayerSvg, iconLayerVideo, iconLayerAudio;
  QIcon iconLayerText, iconLayerShape, iconLayerPrecomp, iconLayerCamera, iconLayerLight, iconLayerGroup;
  QIcon iconLayerNull, iconLayerAdjustment, iconLayerParticle, iconLayerClone, iconLayerModel3D;
  QIcon iconLayerConstruction;
  bool shyHidden = false;
  QString filterText;
  QHash<QString, QStringList> propertyGroupSearchCache;
  SearchMatchMode searchMatchMode = SearchMatchMode::AllVisible;
  TimelineLayerDisplayMode displayMode = TimelineLayerDisplayMode::AllLayers;
  TimelineLayerHierarchyFilter hierarchyFilter = TimelineLayerHierarchyFilter::AllLayers;
  ArtifactLayerPanelWidget::PropertyChannelFilter propertyChannelFilter = ArtifactLayerPanelWidget::PropertyChannelFilter::All;
  int rowHeight = kLayerRowHeight;
  int propertyColumnWidth = kLayerColumnWidth * kLayerPropertyColumnCount;
  double verticalOffset = 0.0;
  int contentHeight = kLayerRowHeight;
  int hoveredLayerIndex = -1;
  LayerID selectedLayerId;
  QSet<LayerID> collaborationLockedLayerIds;
  QString selectedContainerId;
  LayerID selectionAnchorLayerId;
  LayerID selectedMaskLayerId;
  int selectedMaskIndex = -1;
  QVector<VisibleRow> visibleRows;
  QHash<QString, bool> expandedByLayerId;
  QHash<QString, bool> expandedByGroupKey;
  QPointer<QComboBox> inlineParentEditor;
  QPointer<QComboBox> inlineBlendEditor;
  QPointer<QLineEdit> inlineNameEditor;
  LayerID editingLayerId;
  bool layerNameEditable = true;
  QHash<int, LayerID> layerBookmarks;
  int columnWidths_[kLayerPropertyColumnCount];
  bool columnVisible_[kLayerPropertyColumnCount] = {true, true, true, true, true, true};
  int switchStart(int width) const {
    int switchWidth = 0;
    for (int i = 0; i < kLayerPropertyColumnCount; ++i)
      if (columnVisible_[i]) switchWidth += columnWidths_[i];
    return layerSwitchStart(width, switchWidth);
  }
  int dragCol_ = -1;
  int dragStartX_ = 0;
  QVector<int> dragStartWidths_;
  QPoint dragStartPos;
  LayerID dragCandidateLayerId;
  LayerID draggedLayerId;
  int dragInsertVisibleRow = -1;
  int dragContainerHoverVisibleRow = -1;
  int dragMatteHoverVisibleRow = -1;
  bool dragMatteLinkMode = false;
  LayerID pickWhipSourceLayerId_;
  bool pickWhipDragging_ = false;
  int pickWhipHoverRow_ = -1;
  MultiEditCycleMode multiEditMode = MultiEditCycleMode::None;
  int multiEditPresetIndex = 0;
  std::chrono::steady_clock::time_point multiEditStartedAt{};
  bool dragStarted_ = false;
  QSet<int> blendModeFavorites;
  bool updatingLayout = false;  // 再帰呼び出し防止フラグ
  QTimer* layoutDebounceTimer = nullptr;
  int lastContentHeight = -1;
  // E: Lock click flash
  mutable QElapsedTimer lockFlashTimer_;
  int lockFlashRowY_ = -1;
  // F: Incremental search
  QString incrementalSearchBuffer_;
  QTimer* incrementalSearchTimer_ = nullptr;
  // H: Mask filter toggle
  bool maskFilterEnabled_ = false;
  // Q: Undo/redo highlight flash
  mutable QElapsedTimer undoFlashTimer_;
  QVector<LayerID> undoFlashLayerIds_;
  // R: プロパティ値も含めた検索
  bool searchInProperties_ = false;
  // V: テンプレート保存
  QJsonObject layerTemplate_;
  // EventBus 購読リスト
  ArtifactCore::EventBus eventBus_ = ArtifactCore::globalEventBus();
  std::vector<ArtifactCore::EventBus::Subscription> eventBusSubscriptions_;
  
  void clearInlineEditors()
  {
   auto* parentEditor = inlineParentEditor.data();
   auto* blendEditor = inlineBlendEditor.data();
   auto* nameEditor = inlineNameEditor.data();

   inlineParentEditor = nullptr;
   inlineBlendEditor = nullptr;
   inlineNameEditor = nullptr;

   if (parentEditor) {
    parentEditor->hide();
    parentEditor->deleteLater();
   }

   if (blendEditor) {
    blendEditor->hide();
    blendEditor->deleteLater();
   }

   if (nameEditor) {
    nameEditor->hide();
    nameEditor->deleteLater();
   }

   editingLayerId = LayerID();
  }

  const QIcon& iconForLayerKind(TimelineLayerIconKind kind) const
  {
    switch (kind) {
    case TimelineLayerIconKind::Solid: return iconLayerSolid;
    case TimelineLayerIconKind::Noise: return iconLayerNoise;
    case TimelineLayerIconKind::Image: return iconLayerImage;
    case TimelineLayerIconKind::Svg: return iconLayerSvg;
    case TimelineLayerIconKind::Video: return iconLayerVideo;
    case TimelineLayerIconKind::Audio: return iconLayerAudio;
    case TimelineLayerIconKind::Text: return iconLayerText;
    case TimelineLayerIconKind::Shape: return iconLayerShape;
    case TimelineLayerIconKind::Precomp: return iconLayerPrecomp;
    case TimelineLayerIconKind::Camera: return iconLayerCamera;
    case TimelineLayerIconKind::Light: return iconLayerLight;
    case TimelineLayerIconKind::Group: return iconLayerGroup;
    case TimelineLayerIconKind::Null: return iconLayerNull;
    case TimelineLayerIconKind::Adjustment: return iconLayerAdjustment;
    case TimelineLayerIconKind::Particle: return iconLayerParticle;
    case TimelineLayerIconKind::Clone: return iconLayerClone;
    case TimelineLayerIconKind::Model3D: return iconLayerModel3D;
    case TimelineLayerIconKind::Construction: return iconLayerConstruction;
    case TimelineLayerIconKind::Generic:
    default: return iconLayerGeneric;
    }
  }

  void clearMaskSelection()
  {
   selectedMaskLayerId = LayerID();
   selectedMaskIndex = -1;
  }

  void focusMaskSelection(const ArtifactAbstractLayerPtr& layer, const int maskIndex)
  {
   if (!layer) {
    clearMaskSelection();
    currentPropertyPath.clear();
    return;
   }

   if (maskIndex < 0 || maskIndex >= layer->maskCount()) {
    clearMaskSelection();
    currentPropertyPath.clear();
    return;
   }

   selectedLayerId = layer->id();
   selectedMaskLayerId = layer->id();
   selectedMaskIndex = maskIndex;
   currentPropertyPath = maskSelectionPropertyPath(maskIndex);
  }

  int maxVerticalOffset(const ArtifactLayerPanelWidget* owner) const
  {
   if (!owner) {
    return 0;
   }
   return std::max(0, contentHeight - owner->height());
  }

  int rowIndexFromViewportY(const int viewportY) const
  {
   if (rowHeight <= 0) {
    return -1;
   }
   return static_cast<int>(std::floor((static_cast<double>(viewportY) + verticalOffset) /
                                      static_cast<double>(rowHeight)));
  }

  int rowViewportY(const int rowIndex) const
  {
   return static_cast<int>(std::floor(static_cast<double>(rowIndex * rowHeight) - verticalOffset));
  }

  QRect rowViewportRect(const int rowIndex, const int height, const int width) const
  {
   return QRect(0, rowViewportY(rowIndex), width, height);
  }

  void setVerticalOffset(const double offset, ArtifactLayerPanelWidget* owner, const bool emitSignal = true)
  {
   const double clamped = std::max(0.0, std::min(offset, static_cast<double>(maxVerticalOffset(owner))));
   if (std::abs(verticalOffset - clamped) < 0.0001) {
    return;
   }
   verticalOffset = clamped;
   if (owner) {
    owner->update();
   }
   if (emitSignal) {
    ArtifactCore::globalEventBus().publish<TimelineVerticalScrollEvent>({verticalOffset, "ArtifactLayerPanelWidget"});
   }
  }

  void setLayerNameEditable(bool enabled, ArtifactLayerPanelWidget* owner)
  {
   if (layerNameEditable == enabled) {
    return;
   }
   layerNameEditable = enabled;
   if (!layerNameEditable) {
    clearInlineEditors();
    if (owner) {
     owner->update();
    }
   }
  }

  void clearDragState()
  {
   dragCandidateLayerId = LayerID();
   draggedLayerId = LayerID();
   dragInsertVisibleRow = -1;
   dragContainerHoverVisibleRow = -1;
   dragMatteHoverVisibleRow = -1;
   dragMatteLinkMode = false;
   dragStarted_ = false;
  }

  int insertionVisibleRowForY(const int y) const
  {
   if (visibleRows.isEmpty()) {
    return 0;
   }
   return std::clamp<int>(
    (y + (rowHeight / 2)) / rowHeight,
    0,
    static_cast<int>(visibleRows.size()));
  }

  int layerCountBeforeVisibleRow(const int visibleRowIndex) const
  {
   int count = 0;
   const int limit = std::clamp<int>(visibleRowIndex, 0, static_cast<int>(visibleRows.size()));
   for (int i = 0; i < limit; ++i) {
    const auto& row = visibleRows[i];
    if (row.kind == RowKind::Layer && row.layer) {
     ++count;
    }
   }
   return count;
  }

  int layerCountBeforeVisibleRowExcluding(const int visibleRowIndex, const LayerID& excludedLayerId) const
  {
   int count = 0;
   const int limit = std::clamp<int>(visibleRowIndex, 0, static_cast<int>(visibleRows.size()));
   for (int i = 0; i < limit; ++i) {
    const auto& row = visibleRows[i];
    if (row.kind != RowKind::Layer || !row.layer) {
     continue;
    }
    if (!excludedLayerId.isNil() && row.layer->id() == excludedLayerId) {
     continue;
    }
    ++count;
   }
   return count;
  }

  void rebuildVisibleRows()
  {
   visibleRows.clear();

   auto comp = safeCompositionLookup(compositionId);
   if (!comp) {
    return;
   }

   QSet<QString> parentLayerIds;
   for (const auto& candidate : comp->allLayer()) {
     if (candidate && !candidate->parentLayerId().isNil()) {
       parentLayerIds.insert(candidate->parentLayerId().toString());
     }
   }

   QVector<ArtifactAbstractLayerPtr> layers;
    const QString needle = filterText.trimmed();
   const bool regexQuery = needle.size() >= 2 && needle.startsWith(QLatin1Char('/')) &&
                           needle.endsWith(QLatin1Char('/'));
   const QRegularExpression searchRegex(
       regexQuery ? needle.mid(1, needle.size() - 2) : QString());
   const auto matchesSearch = [&](const QString& value) {
     if (regexQuery) {
       return searchRegex.isValid() && searchRegex.match(value).hasMatch();
     }
     return value.contains(needle, Qt::CaseInsensitive);
   };
   for (auto& l : comp->allLayer()) {
     if (!l) continue;
     if (shyHidden && l->isShy()) continue;
     if (maskFilterEnabled_ && !l->hasMasks()) continue;
     const bool hasParent = !l->parentLayerId().isNil();
     const bool hasChildren = parentLayerIds.contains(l->id().toString());
     if ((hierarchyFilter == TimelineLayerHierarchyFilter::ParentLayers && !hasChildren) ||
         (hierarchyFilter == TimelineLayerHierarchyFilter::ChildLayers && !hasParent) ||
         (hierarchyFilter == TimelineLayerHierarchyFilter::RootLayers && hasParent)) {
       continue;
     }
     if (!needle.isEmpty()) {
       bool nameMatch = matchesSearch(l->layerName());
       bool propMatch = false;
       if (searchInProperties_ && !nameMatch) {
         const QString layerKey = l->id().toString();
         QStringList groupNames;
         if (propertyGroupSearchCache.contains(layerKey)) {
           groupNames = propertyGroupSearchCache.value(layerKey);
         } else {
           const auto groups = l->getLayerPropertyGroups();
           for (const auto& group : groups) {
             if (ArtifactTimelineKeyframeModel::shouldHideTimelinePropertyGroup(group)) {
               continue;
             }
             groupNames.push_back(group.name());
             for (const auto& property : group.sortedProperties()) {
               if (property) {
                 groupNames.push_back(property->getName());
                 if (!property->metadata().displayLabel.isEmpty()) {
                   groupNames.push_back(property->metadata().displayLabel);
                 }
               }
             }
           }
           propertyGroupSearchCache.insert(layerKey, groupNames);
         }
         for (const QString& groupName : groupNames) {
         if (matchesSearch(groupName)) {
            propMatch = true;
            break;
           }
         }
       }
       if (!nameMatch && !propMatch) continue;
     }
     layers.push_back(l);
    }
   std::reverse(layers.begin(), layers.end());
   if (layers.isEmpty()) {
    return;
   }

   QSet<QString> emitted;
   std::function<void(const ArtifactAbstractLayerPtr&, int, QSet<QString>&)> appendNode =
    [&](const ArtifactAbstractLayerPtr& node, int depth, QSet<QString>& stack) {
     if (!node) return;
     const QString nodeId = node->id().toString();
     if (stack.contains(nodeId)) return; // cycle guard
     if (emitted.contains(nodeId)) return;

   const auto panelGroups = layerPanelPropertyGroups(
       node, propertyChannelFilter ==
                 ArtifactLayerPanelWidget::PropertyChannelFilter::Audio);
   const auto matteRefs = node->matteReferences();
   const bool hasMaskStack = node->hasMasks();
   const bool hasMatteStack = !matteRefs.empty();
   const QJsonObject deformationState = node->deformation2DData();
   const QString deformationMode = deformationState.value(
       QStringLiteral("mode")).toString();
   const QString deformationControlsKey =
       LayerAbstractUtilities::deformationControlsKey(deformationMode);
   const QJsonArray deformationControls = deformationState.value(
       deformationControlsKey).toArray();
   const bool hasDeformationControls = !deformationControls.isEmpty();
   const bool hasChildren = !panelGroups.empty() || hasMaskStack ||
                            hasMatteStack || hasDeformationControls;
   const bool expanded = expandedByLayerId.value(nodeId, true);
   if (!layerMatchesDisplayMode(node, displayMode, selectedLayerId)) {
    return;
   }
   const auto presentation = describeLayerPresentation(node);
   visibleRows.push_back(VisibleRow{
    node,
    depth,
    hasChildren,
    expanded,
    RowKind::Layer,
    QString(),
    QString(),
    QString(),
     comp->isGroupLayerResolved(node) ? groupLayerSummaryText(node)
                          : presentation.timelineBadgeText,
    presentation.badgeTone,
    appendMotionDynamicsState(node, summarizeLayerState(node)),
    node->getProperty(QStringLiteral("motion.enabled")) &&
            node->getProperty(QStringLiteral("motion.enabled"))->getValue().toBool()
        ? LayerPresentationBadgeTone::Motion
        : summarizeLayerStateTone(node)
   });
   emitted.insert(nodeId);

   if (!hasChildren || !expanded) return;

   for (const auto& groupDef : panelGroups) {
     const QString groupName = groupDef.name().trimmed().isEmpty()
                                   ? QStringLiteral("Layer")
                                   : groupDef.name().trimmed();
     const QString groupKey = nodeId + QStringLiteral("::") + groupName.toLower();
      const bool groupExpanded = expandedByGroupKey.value(
          groupKey, groupName == QStringLiteral("Audio Automation") ||
                        timelineGroupExpandedByDefault(groupName));
      const bool hasVisibleProperties = groupHasVisibleProperties(groupDef, displayMode, propertyChannelFilter);
      if (!hasVisibleProperties) {
       continue;
      }
      const auto groupProperties = groupDef.sortedProperties();
      const bool textAnimatorGroup = std::any_of(
          groupProperties.cbegin(), groupProperties.cend(),
          [](const auto& property) {
            return property && property->getName().startsWith(
                QStringLiteral("text.animators."), Qt::CaseInsensitive);
          });
      // Text Animator グループ行は、その行が指すアニメーターを
      // propertyPath に持たせる。空だと行の identity が失われ、
      // 選択・削除がどちらも親レイヤーにフォールバックしてしまう。
      QString textAnimatorIndex;
      if (textAnimatorGroup) {
        for (const auto& property : groupProperties) {
          int animatorIndex = -1;
          if (property &&
              textAnimatorGroupPathParts(property->getName(), &animatorIndex)) {
            textAnimatorIndex = textAnimatorGroupPath(animatorIndex);
            break;
          }
        }
      }
      visibleRows.push_back(VisibleRow{
       node,
       depth + 1,
       true,
       groupExpanded,
       RowKind::Group,
       groupName,
       textAnimatorIndex,
       groupKey,
       textAnimatorGroup ? QStringLiteral("Anim") : QStringLiteral("Grp"),
       textAnimatorGroup ? LayerPresentationBadgeTone::Motion
                         : LayerPresentationBadgeTone::Container
      });

      if (groupExpanded) {
       for (const auto& property : groupDef.sortedProperties()) {
        if (!property) {
         continue;
        }
        if (!propertyMatchesDisplayMode(property, displayMode) ||
            !propertyMatchesChannelFilter(property, propertyChannelFilter)) {
         continue;
        }
        if (searchInProperties_ && !needle.isEmpty() &&
            !matchesSearch(property->getName()) &&
            !matchesSearch(property->metadata().displayLabel) &&
            !matchesSearch(groupName)) {
         continue;
        }
        visibleRows.push_back(VisibleRow{
         node,
         depth + 2,
         false,
         false,
         RowKind::Property,
         compactPropertyRowLabel(property->getName()),
         property->getName(),
         QString(),
         QStringLiteral("Prp"),
         LayerPresentationBadgeTone::Neutral
        });
      }
      }
    }

    if (hasDeformationControls &&
        propertyChannelFilter == ArtifactLayerPanelWidget::PropertyChannelFilter::All &&
        displayMode != TimelineLayerDisplayMode::AudioOnly &&
        displayMode != TimelineLayerDisplayMode::VideoOnly &&
        (displayMode != TimelineLayerDisplayMode::SelectedOnly ||
         node->id() == selectedLayerId)) {
      const QString deformerGroupKey = nodeId + QStringLiteral("::deformation2d");
      const bool deformerExpanded = expandedByGroupKey.value(
          deformerGroupKey, false);
      visibleRows.push_back(VisibleRow{
          node, depth + 1, true, deformerExpanded, RowKind::Group,
          QStringLiteral("2D Deformer"), QString(), deformerGroupKey,
          QStringLiteral("Def"), LayerPresentationBadgeTone::Special});
      if (deformerExpanded) {
        int controlIndex = 0;
        for (const QJsonValue& controlValue : deformationControls) {
          if (!controlValue.isObject()) continue;
          const QJsonObject control = controlValue.toObject();
          const QString id = control.value(QStringLiteral("id")).toString();
          if (id.isEmpty()) continue;
          ++controlIndex;
          const bool grid = deformationMode == QStringLiteral("grid");
          const QString name = grid
              ? QStringLiteral("Grid %1").arg(controlIndex)
              : QStringLiteral("Pin %1").arg(controlIndex);
          QStringList fields{QStringLiteral("x"), QStringLiteral("y")};
          if (!grid) {
            fields.append(QStringLiteral("rotation"));
            fields.append(QStringLiteral("weight"));
          }
          for (const QString& axis : fields) {
            const QString path = QStringLiteral("deformation2D.%1.%2")
                                     .arg(id, axis);
            const auto property = node->persistentLayerProperty(
                path, ArtifactCore::PropertyType::Float,
                control.value(axis).toDouble(), 100);
            property->setAnimatable(true);
            const QJsonArray savedKeys = control.value(
                axis + QStringLiteral("Keys")).toArray();
            if (!property->hasKeyFrames() && !savedKeys.isEmpty()) {
              property->setAnimatable(true);
              for (const QJsonValue& keyValue : savedKeys) {
                if (!keyValue.isObject()) continue;
                const QJsonObject key = keyValue.toObject();
                const qint64 frame = key.value(QStringLiteral("frame"))
                                         .toVariant().toLongLong();
                const double value = key.value(QStringLiteral("value"))
                                         .toDouble();
                if (!std::isfinite(value)) continue;
                const RationalTime time(
                    frame, node->keyframeTimeScale());
                property->addKeyFrame(
                    time, value,
                    static_cast<ArtifactCore::InterpolationType>(std::clamp(
                        key.value(QStringLiteral("interpolation")).toInt(),
                        0, 32)),
                    static_cast<float>(key.value(QStringLiteral("cp1_x"))
                                           .toDouble(0.42)),
                    static_cast<float>(key.value(QStringLiteral("cp1_y"))
                                           .toDouble()),
                    static_cast<float>(key.value(QStringLiteral("cp2_x"))
                                           .toDouble(0.58)),
                    static_cast<float>(key.value(QStringLiteral("cp2_y"))
                                           .toDouble(1.0)),
                    key.value(QStringLiteral("roving")).toBool());
                property->setKeyFrameAnchorAt(
                    time, static_cast<ArtifactCore::KeyFrame::Anchor>(
                        std::clamp(key.value(QStringLiteral("anchor"))
                                       .toInt(), 0, 3)));
                property->setKeyFrameColorLabelAt(
                    time, static_cast<ArtifactCore::KeyFrame::ColorLabel>(
                        std::clamp(key.value(QStringLiteral("colorLabel"))
                                       .toInt(), 0, 6)));
                property->setKeyFrameSoftAt(time, key.value(QStringLiteral("soft")).toBool(false));
              }
            }
            const bool hasKeys = !savedKeys.isEmpty();
            if (displayMode == TimelineLayerDisplayMode::AnimatedOnly ||
                displayMode == TimelineLayerDisplayMode::ImportantAndKeyframed ||
                displayMode == TimelineLayerDisplayMode::KeyframesOnly) {
              if (!hasKeys) continue;
            }
            const QString label = QStringLiteral("%1 / %2")
                                      .arg(name, axis.toUpper());
            visibleRows.push_back(VisibleRow{
                node, depth + 2, false, false, RowKind::Property, label,
                path, QString(), QStringLiteral("Prp"),
                LayerPresentationBadgeTone::Neutral});
          }
        }
      }
    }

    // Shape path keyframes are not a standard animatable group: the standard
    // policy keeps only Transform visible in the left pane. Expose them as a
    // dedicated synthetic row so the keyframe diamond can capture the path.
    if (ArtifactCore::dynamicPointerCast<ArtifactShapeLayer>(node) &&
        propertyChannelFilter == ArtifactLayerPanelWidget::PropertyChannelFilter::All &&
        displayMode != TimelineLayerDisplayMode::AudioOnly &&
        displayMode != TimelineLayerDisplayMode::VideoOnly &&
        (displayMode != TimelineLayerDisplayMode::SelectedOnly ||
         node->id() == selectedLayerId)) {
     const QString pathGroupKey = nodeId + QStringLiteral("::shapePath");
     const bool pathExpanded = expandedByGroupKey.value(pathGroupKey, false);
     visibleRows.push_back(VisibleRow{
         node, depth + 1, true, pathExpanded, RowKind::Group,
         QStringLiteral("Path"), QString(), pathGroupKey,
         QStringLiteral("Pth"), LayerPresentationBadgeTone::Special});
     if (pathExpanded) {
      visibleRows.push_back(VisibleRow{
          node, depth + 2, false, false, RowKind::Property,
          QStringLiteral("Path Keyframes"),
          QStringLiteral("shape.path.keyframes"), QString(),
          QStringLiteral("Prp"), LayerPresentationBadgeTone::Neutral});
     }
    }

    if (hasMaskStack) {
      const QString maskGroupKey = nodeId + QStringLiteral("::masks");
      const bool maskExpanded = expandedByGroupKey.value(maskGroupKey, false);
      visibleRows.push_back(VisibleRow{
       node,
       depth + 1,
       node->maskCount() > 0,
       maskExpanded,
       RowKind::MaskStack,
       QStringLiteral("Masks"),
       QString(),
       maskGroupKey,
       QStringLiteral("Msk"),
       LayerPresentationBadgeTone::Special
      });
      if (maskExpanded) {
       for (int maskIndex = 0; maskIndex < node->maskCount(); ++maskIndex) {
        const LayerMask mask = node->mask(maskIndex);
        visibleRows.push_back(VisibleRow{
         node,
         depth + 2,
         false,
         false,
         RowKind::Mask,
         maskSummaryLabel(mask, maskIndex),
         QString::number(maskIndex),
         QString(),
         QStringLiteral("Msk"),
         LayerPresentationBadgeTone::Special
        });
       }
      }
    }

    if (hasMatteStack) {
      const QString matteGroupKey = nodeId + QStringLiteral("::mattes");
      const bool matteExpanded = expandedByGroupKey.value(matteGroupKey, false);
      visibleRows.push_back(VisibleRow{
       node,
       depth + 1,
       !matteRefs.empty(),
       matteExpanded,
       RowKind::MatteStack,
       QStringLiteral("Track Mattes"),
       QString(),
       matteGroupKey,
       QStringLiteral("Mat"),
       LayerPresentationBadgeTone::Special
      });
      if (matteExpanded) {
       for (size_t matteIndex = 0; matteIndex < matteRefs.size(); ++matteIndex) {
        const LayerMatteReference& ref = matteRefs[matteIndex];
        visibleRows.push_back(VisibleRow{
         node,
         depth + 2,
         false,
         false,
         RowKind::Matte,
         matteSummaryLabel(comp, ref, static_cast<int>(matteIndex)),
         QString::number(static_cast<int>(matteIndex)),
         QString(),
         QStringLiteral("Mat"),
         LayerPresentationBadgeTone::Special
        });
       }
      }
    }

   };

   QSet<QString> visibleLayerIds;
   for (const auto& layer : layers) {
    if (layer) visibleLayerIds.insert(layer->id().toString());
   }

   std::vector<CompositionNode> roots;
   for (const auto& node : comp->nodeStore().nodes()) {
    if (node.parentId.trimmed().isEmpty()) roots.push_back(node);
   }
   std::sort(roots.begin(), roots.end(),
             [](const CompositionNode& left, const CompositionNode& right) {
               return left.order > right.order;
             });
   for (const auto& root : roots) {
    const bool standaloneContainer =
        root.kind == CompositionNodeKind::GroupContainer &&
        !comp->layerById(LayerID(root.id));
    if (standaloneContainer) {
      const QString groupKey = QStringLiteral("container::") + root.id;
      // Persisted disclosure state; the in-session override wins so a toggle
      // stays responsive until the row list is rebuilt from the node.
      const bool expanded = expandedByGroupKey.value(
          groupKey, comp->groupContainerExpanded(root.id, true));
      const auto childIds = comp->nodeStore().childrenOf(root.id);
      const QString label = root.properties.value(QStringLiteral("displayName"))
                                .toString(QStringLiteral("Group"));
      VisibleRow containerRow;
      containerRow.nodeId = root.id;
      containerRow.hasChildren = !childIds.empty();
      containerRow.expanded = expanded;
      containerRow.kind = RowKind::Container;
      containerRow.label = label;
      containerRow.groupKey = groupKey;
      containerRow.auxiliaryText = childIds.empty()
          ? QStringLiteral("Empty Group")
          : QStringLiteral("%1 items").arg(childIds.size());
      containerRow.auxiliaryTone = LayerPresentationBadgeTone::Container;
      visibleRows.push_back(std::move(containerRow));
      if (expanded) {
        for (const auto& childId : childIds) {
          if (!visibleLayerIds.contains(childId)) continue;
          QSet<QString> stack;
          appendNode(comp->layerById(LayerID(childId)), 1, stack);
        }
      } else {
        for (const auto& childId : childIds) emitted.insert(childId);
      }
      continue;
    }
    if (root.kind == CompositionNodeKind::Layer &&
        visibleLayerIds.contains(root.id)) {
      QSet<QString> stack;
      appendNode(comp->layerById(LayerID(root.id)), 0, stack);
    }
   }

   // Compatibility fallback for legacy or partially repaired node stores.
   for (const auto& layer : layers) {
    QSet<QString> stack;
    appendNode(layer, 0, stack);
   }
  }
 };

 W_OBJECT_IMPL(ArtifactLayerPanelWidget)

void ArtifactLayerPanelWidget::propertyFocusChanged(
    const LayerID& layerId, const QString& propertyPath) {
  ArtifactCore::globalEventBus().publish<TimelinePropertyFocusChangedEvent>(
      TimelinePropertyFocusChangedEvent{impl_->compositionId.toString(),
                                        layerId.toString(), propertyPath});
}

ArtifactLayerPanelWidget::ArtifactLayerPanelWidget(QWidget* parent)
 : QWidget(parent), impl_(new Impl())
{
  impl_->keyframeModel = new ArtifactTimelineKeyframeModel(this);
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
  setMouseTracking(true);
  setAcceptDrops(true);
  setFocusPolicy(Qt::StrongFocus);
  setAccessibleName(QStringLiteral("Timeline Layer Panel"));
  setAccessibleDescription(QStringLiteral("Select and manage composition layers"));
  for (int i = 0; i < kLayerPropertyColumnCount; ++i) {
    impl_->columnWidths_[i] = kLayerColumnWidth;
  }

  impl_->incrementalSearchTimer_ = new QTimer(this);
  impl_->incrementalSearchTimer_->setSingleShot(true);
  impl_->incrementalSearchTimer_->setInterval(1500);
  QObject::connect(impl_->incrementalSearchTimer_, &QTimer::timeout, this, [this]() {
    impl_->incrementalSearchBuffer_.clear();
  });

 impl_->eventBusSubscriptions_.push_back(
  impl_->eventBus_.subscribe<UndoManagerChangedEvent>(
   [this](const UndoManagerChangedEvent& event) {
    if (event.kind != UndoManagerChangeKind::HistoryChanged) return;
    const auto refresh = [this]() {
     if (!impl_) return;
     impl_->undoFlashTimer_.start();
     impl_->undoFlashLayerIds_ = selectedLayerIdsSnapshot();
     updateLayout();
    };
    if (QThread::currentThread() == thread()) {
     refresh();
    } else {
     QMetaObject::invokeMethod(this, refresh, Qt::QueuedConnection);
    }
   }));

 impl_->eventBusSubscriptions_.push_back(
  impl_->eventBus_.subscribe<FrameChangedEvent>([this](const FrameChangedEvent& event) {
    if (!impl_->compositionId.isNil() &&
        event.compositionId != impl_->compositionId.toString()) {
      return;
    }
    if (auto* playback = ArtifactPlaybackService::instance()) {
      const auto scale = FrameRate::storageScaleForFps(
          safeLayerPanelFrameRate(playback->frameRate().framerate()));
      impl_->currentTime = RationalTime(event.frame, scale);
      update();
    }
  }));

 impl_->eventBusSubscriptions_.push_back(
  impl_->eventBus_.subscribe<LayerChangedEvent>([this](const LayerChangedEvent& event) {
            if (event.changeType == LayerChangedEvent::ChangeType::FrameReady) return;
      const QString compositionId = event.compositionId;
      const LayerID layerId(event.layerId);
      const auto changeType = event.changeType;
      const bool allowInteractiveCreatedHandling =
          QCoreApplication::instance() &&
          QThread::currentThread() == QCoreApplication::instance()->thread();
      QMetaObject::invokeMethod(
          this,
          [this, compositionId, layerId, changeType,
           allowInteractiveCreatedHandling]() {
            if (!impl_) {
              return;
            }
            const bool targetsPanel =
                impl_->compositionId.isNil() ||
                compositionId == impl_->compositionId.toString();
            if (!targetsPanel) {
              return;
            }

            impl_->propertyGroupSearchCache.remove(layerId.toString());
            updateLayout();
            if (changeType != LayerChangedEvent::ChangeType::Created ||
                !allowInteractiveCreatedHandling) {
              return;
            }

            const auto widgets = QApplication::allWidgets();
            for (QWidget* w : widgets) {
              if (!w) continue;
              const QString className =
                  QString::fromLatin1(w->metaObject()->className());
              if (className.contains("ArtifactInspectorWidget",
                                     Qt::CaseInsensitive)) {
                w->show();
                w->raise();
                w->activateWindow();
                break;
              }
            }
            if (impl_->layerNameEditable) {
              editLayerName(layerId);
            }
            ArtifactCore::globalEventBus().publish<TimelineVisibleRowsChangedEvent>({});
          },
          Qt::QueuedConnection);
    }));
  impl_->eventBusSubscriptions_.push_back(
    impl_->eventBus_.subscribe<LayerSelectionChangedEvent>(
        [this](const LayerSelectionChangedEvent& event) {
          const LayerID layerId(event.layerId);
          // Guard: ignore spurious nil events when we already have a selection.
          // This prevents property-edit notifications from clearing the timeline
          // selection via the EventBus path.
          if (layerId.isNil() && !impl_->selectedLayerId.isNil()) {
            auto *app = ArtifactApplicationManager::instance();
            auto *sel = app ? app->layerSelectionManager() : nullptr;
            if (sel && sel->currentLayer()) {
              return;
            }
          }
          if (impl_->selectedLayerId != layerId) {
            const bool layerActuallyChanged = impl_->selectedLayerId != layerId;
            impl_->selectedLayerId = layerId;
            impl_->selectionAnchorLayerId = layerId.isNil() ? LayerID() : layerId;
            if (layerActuallyChanged) {
              impl_->currentPropertyPath.clear();
              this->propertyFocusChanged(impl_->selectedLayerId,
                                         impl_->currentPropertyPath);
            }
            update();
          }
        }));
  impl_->eventBusSubscriptions_.push_back(
    impl_->eventBus_.subscribe<CompositionCreatedEvent>(
        [this](const CompositionCreatedEvent& event) {
          if (impl_->compositionId.isNil()) {
            impl_->compositionId = CompositionID(event.compositionId);
          }
          updateLayout();
        }));
  impl_->eventBusSubscriptions_.push_back(
    impl_->eventBus_.subscribe<ProjectChangedEvent>(
        [this](const ProjectChangedEvent&) {
          impl_->propertyGroupSearchCache.clear();
          updateLayout();
        }));
 }

ArtifactLayerPanelWidget::~ArtifactLayerPanelWidget()
{
  impl_->clearAnimatorValuePreview(false);
  delete impl_;
}

void ArtifactLayerPanelWidget::setComposition(const CompositionID& id)
{
  impl_->valueEditRow = -1;
  impl_->valueEditDragging = false;
  impl_->clearAnimatorValuePreview();
  impl_->compositionId = id;
  impl_->propertyGroupSearchCache.clear();
  impl_->selectedLayerId = LayerID();
  impl_->selectionAnchorLayerId = LayerID();
  impl_->currentPropertyPath.clear();
  propertyFocusChanged(impl_->selectedLayerId, impl_->currentPropertyPath);
  updateLayout();
}

void ArtifactLayerPanelWidget::setCollaborationLockedLayers(
    const QVector<LayerID>& layerIds)
{
  impl_->collaborationLockedLayerIds.clear();
  for (const LayerID& layerId : layerIds) {
    if (!layerId.isNil()) impl_->collaborationLockedLayerIds.insert(layerId);
  }
  update();
}

void ArtifactLayerPanelWidget::setShyHidden(bool hidden)
{
  impl_->shyHidden = hidden;
  updateLayout();
}

void ArtifactLayerPanelWidget::setFilterText(const QString& text)
{
  if (impl_->filterText == text) {
    return;
 }
 impl_->filterText = text;
 impl_->searchInProperties_ = !text.trimmed().isEmpty();
 updateLayout();
}

void ArtifactLayerPanelWidget::setPropertyChannelFilter(
    const PropertyChannelFilter filter)
{
 if (impl_->propertyChannelFilter == filter) return;
 impl_->propertyChannelFilter = filter;
 updateLayout();
}

void ArtifactLayerPanelWidget::setSearchMatchMode(SearchMatchMode mode)
{
  if (impl_->searchMatchMode == mode) {
    return;
  }
  impl_->searchMatchMode = mode;
  updateLayout();
}

SearchMatchMode ArtifactLayerPanelWidget::searchMatchMode() const
{
  return impl_->searchMatchMode;
}

void ArtifactLayerPanelWidget::setDisplayMode(TimelineLayerDisplayMode mode)
{
  if (impl_->displayMode == mode) {
    return;
  }
  impl_->displayMode = mode;
  updateLayout();
}

TimelineLayerDisplayMode ArtifactLayerPanelWidget::displayMode() const
{
  return impl_->displayMode;
}

void ArtifactLayerPanelWidget::setHierarchyFilter(
    const TimelineLayerHierarchyFilter filter)
{
  if (impl_->hierarchyFilter == filter) {
    return;
  }
  impl_->hierarchyFilter = filter;
  updateLayout();
}

TimelineLayerHierarchyFilter ArtifactLayerPanelWidget::hierarchyFilter() const
{
  return impl_->hierarchyFilter;
}

void ArtifactLayerPanelWidget::setRowHeight(int rowHeight)
{
  if (rowHeight <= 0 || impl_->rowHeight == rowHeight) {
    return;
  }
  impl_->rowHeight = rowHeight;
  updateLayout();
}

int ArtifactLayerPanelWidget::rowHeight() const
{
  return impl_->rowHeight;
}

void ArtifactLayerPanelWidget::setPropertyColumnWidth(int width)
{
  if (width <= 0 || impl_->propertyColumnWidth == width) {
    return;
  }
  impl_->propertyColumnWidth = width;
  updateLayout();
}

int ArtifactLayerPanelWidget::propertyColumnWidth() const
{
  return impl_->propertyColumnWidth;
}

void ArtifactLayerPanelWidget::setVerticalOffset(const double offset)
{
  impl_->setVerticalOffset(offset, this);
}

double ArtifactLayerPanelWidget::verticalOffset() const
{
  return impl_->verticalOffset;
}

void ArtifactLayerPanelWidget::updateLayout()
{
  impl_->clearDragState();
  unsetCursor();
  if (!impl_->layoutDebounceTimer) {
    performUpdateLayout();
    return;
  }
  impl_->layoutDebounceTimer->start();
}

void ArtifactLayerPanelWidget::performUpdateLayout()
{
  // 再帰呼び出しを防止
  if (impl_->updatingLayout) return;
  impl_->updatingLayout = true;

  const auto rowsEqual = [](const QVector<VisibleRow>& lhs,
                            const QVector<VisibleRow>& rhs) -> bool {
    if (lhs.size() != rhs.size()) {
      return false;
    }
    for (int i = 0; i < lhs.size(); ++i) {
      const auto& a = lhs[i];
      const auto& b = rhs[i];
      const QString aId = a.layer ? a.layer->id().toString() : QString();
      const QString bId = b.layer ? b.layer->id().toString() : QString();
      if (aId != bId ||
          a.nodeId != b.nodeId ||
          a.depth != b.depth ||
          a.hasChildren != b.hasChildren ||
          a.expanded != b.expanded ||
          a.kind != b.kind ||
          a.label != b.label ||
          a.propertyPath != b.propertyPath ||
          a.groupKey != b.groupKey ||
          a.auxiliaryText != b.auxiliaryText ||
          a.auxiliaryTone != b.auxiliaryTone ||
          a.stateText != b.stateText ||
          a.stateTone != b.stateTone) {
        return false;
      }
    }
    return true;
  };

  const QVector<VisibleRow> oldRows = impl_->visibleRows;
  
  impl_->clearInlineEditors();
  impl_->rebuildVisibleRows();
  const bool structureChanged = !rowsEqual(oldRows, impl_->visibleRows);
  const int count = impl_->visibleRows.size();
  const int contentHeight = std::max(impl_->rowHeight, count * impl_->rowHeight);
  impl_->contentHeight = contentHeight;
  if (contentHeight != impl_->lastContentHeight) {
    updateGeometry();
    impl_->lastContentHeight = contentHeight;
  }

  if (!impl_->selectedMaskLayerId.isNil() &&
      impl_->selectedMaskLayerId == impl_->selectedLayerId) {
    auto currentComp = safeCompositionLookup(impl_->compositionId);
    auto layer = currentComp ? currentComp->layerById(impl_->selectedMaskLayerId)
                      : ArtifactAbstractLayerPtr{};
    if (!layer || layer->maskCount() <= 0) {
      if (impl_->selectedMaskIndex >= 0 ||
          !impl_->currentPropertyPath.isEmpty()) {
        impl_->clearMaskSelection();
        impl_->currentPropertyPath.clear();
        propertyFocusChanged(impl_->selectedLayerId, impl_->currentPropertyPath);
      }
    } else if (impl_->selectedMaskIndex >= layer->maskCount()) {
      const int clampedIndex = layer->maskCount() - 1;
      impl_->focusMaskSelection(layer, clampedIndex);
      propertyFocusChanged(impl_->selectedLayerId, impl_->currentPropertyPath);
    }
  }

  impl_->setVerticalOffset(impl_->verticalOffset, this);
  update();
  if (structureChanged) {
    ArtifactCore::globalEventBus().publish<TimelineVisibleRowsChangedEvent>({});
  }
  
  impl_->updatingLayout = false;
 }

QVector<LayerID> ArtifactLayerPanelWidget::visibleTimelineRows() const
{
  QVector<LayerID> rows;
  const auto descriptors = visibleTimelineRowDescriptors();
  rows.reserve(descriptors.size());
  for (const auto& row : descriptors) {
   if (row.kind == TimelineRowKind::Layer && !row.layerId.isNil()) {
    rows.append(row.layerId);
   } else {
    rows.append(LayerID::Nil());
   }
  }
  return rows;
}

QVector<TimelineRowDescriptor>
ArtifactLayerPanelWidget::visibleTimelineRowDescriptors() const
{
  QVector<TimelineRowDescriptor> rows;
  rows.reserve(impl_->visibleRows.size());
  for (const auto& row : impl_->visibleRows) {
   TimelineRowDescriptor descriptor;
   descriptor.layerId = row.layer ? row.layer->id() : LayerID::Nil();
   descriptor.nodeId = row.nodeId;
   descriptor.kind = row.kind;
   descriptor.label = row.label;
   descriptor.propertyPath = row.propertyPath;
   descriptor.auxiliaryText = row.auxiliaryText;
   descriptor.auxiliaryTone = row.auxiliaryTone;
   descriptor.stateText = row.stateText;
   descriptor.stateTone = row.stateTone;
   descriptor.transitionId = row.transitionId;
   if (descriptor.auxiliaryText.isEmpty() &&
       (row.kind == RowKind::Mask || row.kind == RowKind::Matte)) {
    descriptor.auxiliaryText = row.label;
   } else if (descriptor.auxiliaryText.isEmpty() &&
              (row.kind == RowKind::MaskStack || row.kind == RowKind::MatteStack)) {
    descriptor.auxiliaryText = row.label;
   }
   rows.push_back(std::move(descriptor));
  }
  return rows;
}

QVector<LayerID> ArtifactLayerPanelWidget::matchingTimelineRows() const
{
  QVector<LayerID> rows;
  rows.reserve(impl_->visibleRows.size());
  for (const auto& row : impl_->visibleRows) {
    if (row.kind == RowKind::Layer && row.layer) {
      rows.append(row.layer->id());
    }
  }
  return rows;
}

 int ArtifactLayerPanelWidget::layerRowIndex(const LayerID& id) const
 {
  for (int i = 0; i < impl_->visibleRows.size(); ++i) {
   if (impl_->visibleRows[i].layer && impl_->visibleRows[i].layer->id() == id) {
    return i;
   }
  }
  return -1;
 }

void ArtifactLayerPanelWidget::editLayerName(const LayerID& id)
 {
  if (!impl_->layerNameEditable) {
   return;
  }
  int idx = layerRowIndex(id);
  if (idx >= 0) {
   impl_->selectedLayerId = id;
   update();

   // Fire a dummy F2 event or replicate F2 logic
   if (!impl_->inlineNameEditor) {
    auto comp = safeCompositionLookup(impl_->compositionId);
    if (!comp) return;
    auto l = comp->layerById(id);
    if (!l) return;

   impl_->inlineNameEditor = new QLineEdit(this);
   impl_->inlineNameEditor->setAccessibleName(QStringLiteral("Layer name editor"));
   impl_->inlineNameEditor->setAccessibleDescription(
       QStringLiteral("Edit the selected layer name; press Enter to commit or Escape to cancel."));
   impl_->inlineNameEditor->setText(l->layerName());
    impl_->inlineNameEditor->selectAll();
    applyLayerPanelLineEditPalette(impl_->inlineNameEditor);

    // Position it
    const int rowIndent = impl_->visibleRows[idx].depth * 14;
    const int editNameStartX = 0;
    const int layerIconAdvance = kLayerTypeIconSize + kLayerTypeIconGap;
    const int textX = editNameStartX + rowIndent +
                      (impl_->visibleRows[idx].hasChildren ? 16 : 4) +
                      layerIconAdvance;
    const int editorWidth = std::max(20, impl_->switchStart(width()) - textX - 8);
    impl_->inlineNameEditor->setGeometry(textX, impl_->rowViewportY(idx) + 2, editorWidth, impl_->rowHeight - 4);

    QObject::connect(impl_->inlineNameEditor, &QLineEdit::editingFinished, this, [this, l, id]() {
     if (!impl_->inlineNameEditor) return;
     QString newName = impl_->inlineNameEditor->text();
     impl_->inlineNameEditor->deleteLater();
     impl_->inlineNameEditor = nullptr;
     if (newName != l->layerName()) {
       const QString oldName = l->layerName();
       auto cmd = std::make_unique<RenameLayerCommand>(l, oldName, newName);
       bool applied = false;
       if (auto *undo = UndoManager::instance()) {
        applied = undo->push(std::move(cmd));
       } else {
        cmd->redo();
        applied = cmd->lastOperationSucceeded();
       }
       if (!applied) return;
     }
     setFocus();
    });

    impl_->inlineNameEditor->show();
    impl_->inlineNameEditor->setFocus();
   }
  }
 }

void ArtifactLayerPanelWidget::scrollToLayer(const LayerID& id)
{
  const int idx = layerRowIndex(id);
  if (idx < 0) {
    return;
  }
  impl_->selectedLayerId = id;
  const int rowTop = idx * impl_->rowHeight;
  const int rowBottom = rowTop + impl_->rowHeight;
  const int visibleTop = static_cast<int>(std::floor(impl_->verticalOffset));
  const int visibleBottom = visibleTop + std::max(1, height());
  const int comfort = std::max(impl_->rowHeight, height() / 8);
  if (rowTop >= visibleTop + comfort &&
      rowBottom <= visibleBottom - comfort) {
    update();
    return;
  }
  const int desiredTop = std::max(0, rowTop - (height() / 3));
  impl_->setVerticalOffset(static_cast<double>(desiredTop), this);
  update();
}

LayerID ArtifactLayerPanelWidget::selectedLayerId() const {
  return impl_ ? impl_->selectedLayerId : LayerID{};
}

QString ArtifactLayerPanelWidget::currentPropertyPath() const {
  return impl_ ? impl_->currentPropertyPath : QString{};
}

 void ArtifactLayerPanelWidget::setLayerNameEditable(bool enabled)
 {
  impl_->setLayerNameEditable(enabled, this);
 }

 bool ArtifactLayerPanelWidget::isLayerNameEditable() const
 {
  return impl_->layerNameEditable;
 }


void ArtifactLayerPanelWidget::mousePressEvent(QMouseEvent* event)
{
  setFocus();
  impl_->clearAnimatorValuePreview();
  impl_->valueEditRow = -1;
  impl_->valueEditDragging = false;
  const int rowH = impl_->rowHeight;
  int idx = impl_->rowIndexFromViewportY(event->pos().y());
  int clickX = event->pos().x();

  if (idx < 0 || idx >= impl_->visibleRows.size()) {
    impl_->clearDragState();
    return;
  }
  const auto row = impl_->visibleRows[idx];
  auto layer = row.layer;
  if (row.kind == RowKind::Container) {
    impl_->clearMaskSelection();
    impl_->selectedContainerId = row.nodeId;
    const int rowY = impl_->rowViewportY(idx);
    if (event->button() == Qt::LeftButton) {
      // Switch columns come first: a container has no state of its own, so a
      // click writes through to every child as one undo step.
      int cumX = impl_->switchStart(width());
      for (int ci = 0; ci < kLayerPropertyColumnCount; ++ci) {
        if (!impl_->columnVisible_[ci]) continue;
        const int nextCumX = cumX + impl_->columnWidths_[ci];
        if (clickX < cumX || clickX >= nextCumX) {
          cumX = nextCumX;
          continue;
        }
        const auto which = groupContainerSwitchForColumn(ci);
        if (!which) {
          break;
        }
        auto comp = safeCompositionLookup(impl_->compositionId);
        if (comp) {
          // Aggregate toggle: fully off turns the whole container on, anything
          // else turns it off.
          const auto states = comp->groupContainerSwitchStates(row.nodeId);
          const auto stateFor = [&states](const GroupContainerSwitch target) {
            switch (target) {
            case GroupContainerSwitch::Visible: return states.visible;
            case GroupContainerSwitch::Locked: return states.locked;
            case GroupContainerSwitch::Solo: return states.solo;
            case GroupContainerSwitch::Shy: return states.shy;
            }
            return GroupContainerSwitchState::Off;
          };
          if (applyGroupContainerSwitchToChildren(
                  comp, row.nodeId, *which,
                  stateFor(*which) == GroupContainerSwitchState::Off)) {
            updateLayout();
            event->accept();
            return;
          }
          // Nothing changed, so every child was locked. Mirror the layer row
          // feedback instead of silently doing nothing.
          if (*which != GroupContainerSwitch::Locked &&
              stateFor(GroupContainerSwitch::Locked) ==
                  GroupContainerSwitchState::On) {
            impl_->lockFlashTimer_.start();
            impl_->lockFlashRowY_ = rowY;
            update(0, rowY, width(), rowH);
            QToolTip::showText(
                event->globalPos(),
                QStringLiteral("このグループ内のレイヤーはロックされています"), this);
          }
        }
        event->accept();
        return;
      }
      // Disclosure owns its own hit area, matching the layer rows. Toggling on
      // any click made selecting a container impossible without collapsing it.
      if (!row.groupKey.trimmed().isEmpty() && row.hasChildren) {
        const int nameStartX = 0;
        const int indent = 14;
        const int toggleSize = 10;
        const int toggleX = nameStartX + row.depth * indent + 2;
        const QRect disclosureRect(toggleX, rowY, toggleSize, rowH);
        if (disclosureRect.contains(event->pos())) {
          const bool nextExpanded = !row.expanded;
          impl_->expandedByGroupKey[row.groupKey] = nextExpanded;
          auto comp = safeCompositionLookup(impl_->compositionId);
          auto command = std::make_unique<SetGroupContainerExpandedCommand>(
              comp, row.nodeId, row.expanded, nextExpanded);
          if (auto* undo = UndoManager::instance()) {
            undo->push(std::move(command));
          } else {
            command->redo();
          }
          updateLayout();
        }
      }
    } else if (event->button() == Qt::RightButton) {
      auto comp = safeCompositionLookup(impl_->compositionId);
      const auto* node = comp ? comp->nodeStore().node(row.nodeId) : nullptr;
      if (!comp || !node || node->kind != CompositionNodeKind::GroupContainer) {
        event->ignore();
        return;
      }
      const QString displayName = node->properties
          .value(QStringLiteral("displayName")).toString(QStringLiteral("Group"));
      QMenu menu(this);
      QAction* renameAction = menu.addAction(tt("layer_panel.menu_rename_group", "Rename Group..."));
      QAction* selectChildrenAction = menu.addAction(tt("layer_panel.menu_select_children", "Select Child Layers"));
      QAction* ungroupAction = menu.addAction(tt("layer_panel.menu_ungroup", "Ungroup"));
      QAction* chosen = menu.exec(event->globalPos());
      if (chosen == renameAction) {
        bool accepted = false;
        const QString nextName = QInputDialog::getText(
            this, QStringLiteral("グループ名を変更"), QStringLiteral("名前"),
            QLineEdit::Normal, displayName, &accepted).trimmed();
        if (accepted && !nextName.isEmpty() && nextName != displayName) {
          auto command = std::make_unique<RenameGroupContainerCommand>(
              comp, row.nodeId, displayName, nextName);
          bool applied = false;
          if (auto* undo = UndoManager::instance()) {
            applied = undo->push(std::move(command));
          } else {
            command->redo();
            applied = command->lastOperationSucceeded();
          }
          if (applied) updateLayout();
        }
      } else if (chosen == selectChildrenAction) {
        if (auto* service = ArtifactProjectService::instance()) {
          bool first = true;
          for (const auto& childId : comp->groupContainerChildLayerIds(row.nodeId)) {
            if (first) {
              service->selectLayer(childId);
              first = false;
            } else if (auto* selection = ArtifactLayerSelectionManager::instance()) {
              if (const auto child = comp->layerById(childId)) {
                selection->addToSelection(child);
              }
            }
          }
        }
      } else if (chosen == ungroupAction) {
        const auto childIds = comp->groupContainerChildLayerIds(row.nodeId);
        auto command = std::make_unique<RemoveGroupContainerCommand>(
            comp, row.nodeId, displayName, childIds, row.expanded);
        bool applied = false;
        if (auto* undo = UndoManager::instance()) {
          applied = undo->push(std::move(command));
        } else {
          command->redo();
          applied = command->lastOperationSucceeded();
        }
        if (applied) {
          impl_->selectedContainerId.clear();
          updateLayout();
        }
      }
    }
    event->accept();
    return;
  }
  if (event->button() == Qt::LeftButton) {
    impl_->selectedContainerId.clear();
  }
  if (!layer) {
    impl_->clearDragState();
    return;
  }
  if (row.kind == RowKind::Group ||
      row.kind == RowKind::MaskStack ||
      row.kind == RowKind::MatteStack) {
   impl_->clearMaskSelection();
   if (event->button() == Qt::LeftButton) {
    if (!row.groupKey.trimmed().isEmpty()) {
      impl_->expandedByGroupKey[row.groupKey] = !row.expanded;
      updateLayout();
    }
    // グループ行は展開トグルであると同時に選択対象でもある。
    // Text Animator グループは propertyPath がアニメーター identity を
    // 持つため、ここを空にしておくと選択が失われる。
    // 他のグループ（Transform 等）は構成要素ではないため選択を触らない。
    int animatorIndex = -1;
    if (textAnimatorGroupPathParts(row.propertyPath, &animatorIndex)) {
     if (auto* service = ArtifactProjectService::instance()) {
      service->selectLayer(layer->id());
     }
     impl_->selectedLayerId = layer->id();
     impl_->currentPropertyPath = row.propertyPath.trimmed();
     propertyFocusChanged(impl_->selectedLayerId, impl_->currentPropertyPath);
     update();
    }
   }
   event->accept();
   return;
  }
  if (row.kind == RowKind::Property) {
   impl_->clearMaskSelection();
   if (event->button() == Qt::LeftButton) {
    RationalTime currentTime = impl_->currentTime;
    if (auto comp = safeCompositionLookup(impl_->compositionId)) {
     const auto scale = FrameRate::storageScaleForFps(
         safeLayerPanelFrameRate(comp->frameRate().framerate()));
     currentTime = RationalTime(comp->framePosition().framePosition(), scale);
    }
    const QRect keyframeRect =
        propertyKeyframeMarkerRect(width(), impl_->rowViewportY(idx), rowH);
    if (keyframeRect.contains(event->pos())) {
     if (auto comp = safeCompositionLookup(impl_->compositionId)) {
      const QString propertyPath = row.propertyPath.trimmed();
      togglePropertyKeyframeAtCurrentTime(comp, layer, propertyPath, currentTime);
      auto* service = ArtifactProjectService::instance();
      if (service) {
       service->selectLayer(layer->id());
      }
      impl_->selectedLayerId = layer->id();
      impl_->currentPropertyPath = propertyPath;
      propertyFocusChanged(impl_->selectedLayerId, impl_->currentPropertyPath);
      update();
     }
     event->accept();
     return;
    }
    auto* service = ArtifactProjectService::instance();
    if (service) {
     service->selectLayer(layer->id());
    }
    impl_->selectedLayerId = layer->id();
    impl_->currentPropertyPath = row.propertyPath.trimmed();
    propertyFocusChanged(impl_->selectedLayerId, impl_->currentPropertyPath);
    if (propertyValueRect(width(), impl_->rowViewportY(idx), rowH).contains(event->pos()) &&
        !layer->isLocked()) {
      const auto property = layer->getProperty(row.propertyPath);
      if (property) {
        impl_->valueEditRow = idx;
        impl_->valueEditStart = event->pos();
        impl_->valueEditOriginal = property->interpolateValue(currentTime);
        if (!impl_->valueEditOriginal.isValid()) impl_->valueEditOriginal = property->getValue();
        impl_->valueEditPreview = impl_->valueEditOriginal;
        impl_->valueEditDragging = false;
        const auto metadata = property->metadata();
        bool valid = false;
        impl_->valueEditStep = metadata.step.toDouble(&valid);
        if (!valid || !std::isfinite(impl_->valueEditStep) || impl_->valueEditStep <= 0.0)
          impl_->valueEditStep = 1.0;
        impl_->valueEditMin = metadata.hardMin.toDouble(&valid);
        if (!valid) impl_->valueEditMin = -std::numeric_limits<double>::infinity();
        impl_->valueEditMax = metadata.hardMax.toDouble(&valid);
        if (!valid) impl_->valueEditMax = std::numeric_limits<double>::infinity();
        if (impl_->valueEditMin > impl_->valueEditMax) {
          impl_->valueEditMin = -std::numeric_limits<double>::infinity();
          impl_->valueEditMax = std::numeric_limits<double>::infinity();
        }
      }
    }
    update();
   }
   event->accept();
   return;
  }
  if (row.kind == RowKind::Mask) {
    impl_->clearDragState();
    if (event->button() == Qt::LeftButton) {
      auto* service = ArtifactProjectService::instance();
      if (service) {
        service->selectLayer(layer->id());
      }
      impl_->selectedLayerId = layer->id();
      impl_->selectedMaskLayerId = layer->id();
      impl_->selectedMaskIndex = row.propertyPath.trimmed().toInt();
      impl_->currentPropertyPath = maskSelectionPropertyPath(impl_->selectedMaskIndex);
      propertyFocusChanged(impl_->selectedLayerId, impl_->currentPropertyPath);
      update();
    }
    event->accept();
    return;
  }
  if (row.kind == RowKind::Matte) {
    impl_->clearDragState();
    impl_->clearMaskSelection();
    if (event->button() == Qt::LeftButton) {
      auto* service = ArtifactProjectService::instance();
      if (service) {
        service->selectLayer(layer->id());
      }
      impl_->selectedLayerId = layer->id();
      impl_->currentPropertyPath.clear();
      propertyFocusChanged(impl_->selectedLayerId, impl_->currentPropertyPath);
      update();
    } else if (event->button() == Qt::RightButton) {
      auto comp = safeCompositionLookup(impl_->compositionId);
      if (comp && layer) {
        bool ok = false;
        const int matteIndex = row.propertyPath.trimmed().toInt(&ok);
        if (ok && matteIndex >= 0) {
          const auto matteRefs = layer->matteReferences();
          if (matteIndex < static_cast<int>(matteRefs.size())) {
            QMenu menu(this);
            QAction *focusAction = menu.addAction(tt("layer_panel.focus_source", "Focus source"));
            focusAction->setData(QVariantMap{{QStringLiteral("kind"), QStringLiteral("matte_focus")},
                                             {QStringLiteral("index"), matteIndex}});

            QAction *toggleAction = menu.addAction(
                matteRefs[matteIndex].enabled
                    ? tt("layer_panel.disable_matte", "Disable matte")
                    : tt("layer_panel.enable_matte", "Enable matte"));
            toggleAction->setData(QVariantMap{{QStringLiteral("kind"), QStringLiteral("matte_toggle")},
                                              {QStringLiteral("index"), matteIndex}});

            QMenu *opacityMenu = menu.addMenu(tt("layer_panel.matte_opacity", "Matte opacity"));
            for (const int percent : {25, 50, 75, 100}) {
              QAction *opacityAction = opacityMenu->addAction(
                  QStringLiteral("%1%%").arg(percent));
              opacityAction->setData(QVariantMap{
                  {QStringLiteral("kind"), QStringLiteral("matte_opacity")},
                  {QStringLiteral("index"), matteIndex},
                  {QStringLiteral("opacity"), percent / 100.0}});
              opacityAction->setCheckable(true);
              opacityAction->setChecked(
                  std::abs(matteRefs[matteIndex].opacity - percent / 100.0f) < 0.005f);
            }

            QMenu *blendMenu = menu.addMenu(tt("layer_panel.matte_blend", "Matte blend"));
            const std::array<std::pair<MatteBlendMode, const char *>, 4> blendItems{{
                {MatteBlendMode::Add, "Add"},
                {MatteBlendMode::Subtract, "Subtract"},
                {MatteBlendMode::Intersect, "Intersect"},
                {MatteBlendMode::Difference, "Difference"}}};
            for (const auto &[mode, label] : blendItems) {
              QAction *blendAction = blendMenu->addAction(QString::fromUtf8(label));
              blendAction->setData(QVariantMap{
                  {QStringLiteral("kind"), QStringLiteral("matte_blend")},
                  {QStringLiteral("index"), matteIndex},
                  {QStringLiteral("blend"), static_cast<int>(mode)}});
              blendAction->setCheckable(true);
              blendAction->setChecked(matteRefs[matteIndex].blendMode == mode);
            }

            QMenu *fitMenu = menu.addMenu(tt("layer_panel.matte_fit", "Matte fit"));
            const std::array<std::pair<MatteFitMode, const char *>, 4> fitItems{{
                {MatteFitMode::Stretch, "Stretch"},
                {MatteFitMode::Fit, "Fit"},
                {MatteFitMode::Fill, "Fill"},
                {MatteFitMode::Original, "Original"}}};
            for (const auto &[mode, label] : fitItems) {
              QAction *fitAction = fitMenu->addAction(QString::fromUtf8(label));
              fitAction->setData(QVariantMap{
                  {QStringLiteral("kind"), QStringLiteral("matte_fit")},
                  {QStringLiteral("index"), matteIndex},
                  {QStringLiteral("fit"), static_cast<int>(mode)}});
              fitAction->setCheckable(true);
              fitAction->setChecked(matteRefs[matteIndex].fitMode == mode);
            }

            QMenu *typeMenu = menu.addMenu(tt("layer_panel.set_matte_type", "Set matte type"));
            const QStringList typeLabels = {
                tt("layer_panel.alpha", "Alpha"),
                tt("layer_panel.luma", "Luma"),
                tt("layer_panel.inverted_alpha", "Inverted Alpha"),
                tt("layer_panel.inverted_luma", "Inverted Luma")};
            for (int typeIndex = 0; typeIndex < typeLabels.size(); ++typeIndex) {
              QAction *typeAction = typeMenu->addAction(typeLabels[typeIndex]);
              typeAction->setData(QVariantMap{{QStringLiteral("kind"), QStringLiteral("matte_type")},
                                              {QStringLiteral("index"), matteIndex},
                                              {QStringLiteral("type"), typeIndex}});
            }

            if (QAction *chosenAction = menu.exec(event->globalPos())) {
              const QVariantMap data = chosenAction->data().toMap();
              const QString kind = data.value(QStringLiteral("kind")).toString();
              bool indexOk = false;
              const int index = data.value(QStringLiteral("index")).toInt(&indexOk);
              if (!indexOk) {
                return;
              }
              if (kind == QStringLiteral("matte_focus") && index >= 0 && index < static_cast<int>(matteRefs.size())) {
                const auto &chosenRef = matteRefs[index];
                if (!chosenRef.sourceLayerId.isNil()) {
                  if (auto *service = ArtifactProjectService::instance()) {
                    service->selectLayer(chosenRef.sourceLayerId);
                  }
                }
              } else if (kind == QStringLiteral("matte_toggle")) {
                if (toggleMatteEnabled(comp, layer, index)) {
                  updateLayout();
                }
              } else if (kind == QStringLiteral("matte_opacity")) {
                bool opacityOk = false;
                const float opacity = static_cast<float>(
                    data.value(QStringLiteral("opacity")).toDouble(&opacityOk));
                if (opacityOk && setMatteOpacity(comp, layer, index, opacity)) {
                  updateLayout();
                }
              } else if (kind == QStringLiteral("matte_blend")) {
                bool blendOk = false;
                const int blendIndex = data.value(QStringLiteral("blend")).toInt(&blendOk);
                if (blendOk && blendIndex >= static_cast<int>(MatteBlendMode::Add) &&
                    blendIndex <= static_cast<int>(MatteBlendMode::Difference) &&
                    setMatteBlendMode(comp, layer, index,
                                      static_cast<MatteBlendMode>(blendIndex))) {
                  updateLayout();
                }
              } else if (kind == QStringLiteral("matte_fit")) {
                bool fitOk = false;
                const int fitIndex = data.value(QStringLiteral("fit")).toInt(&fitOk);
                if (fitOk && fitIndex >= static_cast<int>(MatteFitMode::Stretch) &&
                    fitIndex <= static_cast<int>(MatteFitMode::Original) &&
                    setMatteFitMode(comp, layer, index,
                                    static_cast<MatteFitMode>(fitIndex))) {
                  updateLayout();
                }
              } else if (kind == QStringLiteral("matte_type")) {
                bool typeOk = false;
                const int typeIndex = data.value(QStringLiteral("type")).toInt(&typeOk);
                if (!typeOk) {
                  return;
                }
                if (typeIndex >= 0 && typeIndex <= static_cast<int>(MatteType::InverseLuma)) {
                  if (applyMatteTypeToLayer(comp, layer, matteIndex,
                                            static_cast<MatteType>(typeIndex))) {
                    updateLayout();
                  }
                }
              }
            }
          }
        }
      }
    }
    event->accept();
    return;
  }
  auto* service = ArtifactProjectService::instance();
  const bool contextMenuRequest =
      (event->button() == Qt::RightButton) ||
      (event->button() == Qt::LeftButton &&
       (event->modifiers() & Qt::ControlModifier) &&
       !(event->modifiers() & (Qt::ShiftModifier | Qt::AltModifier | Qt::MetaModifier)));
  if (row.kind != RowKind::Layer) {
    impl_->clearDragState();
    impl_->clearMaskSelection();
    if (event->button() == Qt::LeftButton) {
      if (service) {
       service->selectLayer(layer->id());
      }
      impl_->selectedLayerId = layer->id();
      impl_->currentPropertyPath.clear();
      propertyFocusChanged(impl_->selectedLayerId, impl_->currentPropertyPath);
      update();
    }
    event->accept();
    return;
  }
  
  //名前エリアまたはスイッチ列でドラッグを開始可能にするための準備
  if (event->button() == Qt::LeftButton && !contextMenuRequest) {
    impl_->dragStartPos = event->pos();
    impl_->dragCandidateLayerId = LayerID();
  } else {
    impl_->clearDragState();
  }

  const int y = impl_->rowViewportY(idx);
  const int mouseNameStartX = 0;
  const int nameX = mouseNameStartX + row.depth * 14;
  // Disclosure owns its hit area before selection, parent-link and dividers.
  if (event->button() == Qt::LeftButton && row.kind == RowKind::Layer && row.hasChildren) {
    const QRect disclosureRect(nameX, y, 16, rowH);
    if (disclosureRect.contains(event->pos())) {
      impl_->expandedByLayerId[layer->id().toString()] = !row.expanded;
      impl_->clearDragState();
      updateLayout();
      event->accept();
      return;
    }
  }
  const bool showInlineCombos =
      row.kind == RowKind::Layer &&
      showLayerMetadata(width());
  const int parentRectX = width() - kInlineComboReserve;
  const QRect parentRect(parentRectX, y + kInlineComboMarginY, kInlineParentWidth, kInlineComboHeight);
  const QRect blendRect(parentRect.right() + kInlineComboGap, y + kInlineComboMarginY, kInlineBlendWidth, kInlineComboHeight);
  const bool clickInInlineCombo = showInlineCombos &&
                                  (parentRect.contains(event->pos()) || blendRect.contains(event->pos()));

  if (event->button() == Qt::LeftButton) {
    auto* selectionManager = currentLayerSelectionManager();
    auto comp = safeCompositionLookup(impl_->compositionId);
    const bool rangeSelection = (event->modifiers() & Qt::ShiftModifier) &&
                                !(event->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier));
    const bool toggleSelection = (event->modifiers() & Qt::ControlModifier) &&
                                 !(event->modifiers() & (Qt::AltModifier | Qt::ShiftModifier | Qt::MetaModifier));
    if (rangeSelection) {
      if (selectionManager) {
        selectionManager->setActiveComposition(comp);
        LayerID anchor = impl_->selectionAnchorLayerId;
        if (anchor.isNil()) {
          anchor = impl_->selectedLayerId.isNil() ? layer->id() : impl_->selectedLayerId;
        }
        const auto ids = visibleLayerIdsInRange(impl_->visibleRows, anchor, layer->id());
        if (!ids.isEmpty()) {
          selectionManager->clearSelection();
          for (const auto& id : ids) {
            if (comp) {
              selectionManager->addToSelection(comp->layerById(id));
            }
          }
          impl_->selectedLayerId = layer->id();
          impl_->selectionAnchorLayerId = anchor;
        } else {
          impl_->selectedLayerId = layer->id();
          impl_->selectionAnchorLayerId = layer->id();
          selectionManager->selectLayer(comp ? comp->layerById(layer->id()) : ArtifactAbstractLayerPtr{});
        }
      } else {
        impl_->selectedLayerId = layer->id();
        impl_->selectionAnchorLayerId = layer->id();
      }
      impl_->clearMaskSelection();
      impl_->currentPropertyPath.clear();
      propertyFocusChanged(impl_->selectedLayerId, impl_->currentPropertyPath);
      if (!clickInInlineCombo) {
        impl_->clearInlineEditors();
      }
      update();
      event->accept();
      return;
    }
    if (toggleSelection) {
      if (selectionManager) {
        selectionManager->setActiveComposition(comp);
        const auto selectedLayer = comp ? comp->layerById(layer->id()) : ArtifactAbstractLayerPtr{};
        if (selectionManager->isSelected(selectedLayer)) {
          selectionManager->removeFromSelection(selectedLayer);
        } else {
          selectionManager->addToSelection(selectedLayer);
        }
        const auto current = selectionManager->currentLayer();
        impl_->selectedLayerId = current ? current->id() : LayerID();
        impl_->selectionAnchorLayerId = current ? current->id() : LayerID();
      } else {
        impl_->selectedLayerId = layer->id();
        impl_->selectionAnchorLayerId = layer->id();
      }
      impl_->clearMaskSelection();
      impl_->currentPropertyPath.clear();
      propertyFocusChanged(impl_->selectedLayerId, impl_->currentPropertyPath);
      if (!clickInInlineCombo) {
        impl_->clearInlineEditors();
      }
      update();
      event->accept();
      return;
    }

    impl_->selectedLayerId = layer->id();
    impl_->selectionAnchorLayerId = layer->id();
    impl_->clearMaskSelection();
    impl_->currentPropertyPath.clear();
    propertyFocusChanged(impl_->selectedLayerId, impl_->currentPropertyPath);
    if (!clickInInlineCombo) {
      impl_->clearInlineEditors();
    }
    if (showInlineCombos && parentRect.contains(event->pos())) {
      impl_->clearInlineEditors();
      auto* combo = new QComboBox(this);
      combo->setAccessibleName(QStringLiteral("Layer parent editor"));
      combo->setAccessibleDescription(
          QStringLiteral("Choose the selected layer's parent layer."));
      combo->setGeometry(parentRect);
      applyLayerPanelComboPalette(combo);
      combo->addItem(QStringLiteral("None"), QString());
      if (auto comp = safeCompositionLookup(impl_->compositionId)) {
        for (const auto& candidate : comp->allLayer()) {
          if (!candidate) continue;
          if (candidate->id() == layer->id()) continue;
          combo->addItem(candidate->layerName(), candidate->id().toString());
        }
      }
      const QString currentParentId = layer->parentLayerId().toString();
      for (int i = 0; i < combo->count(); ++i) {
        if (combo->itemData(i).toString() == currentParentId) {
          combo->setCurrentIndex(i);
          break;
        }
      }
      QObject::connect(combo, QOverload<int>::of(&QComboBox::activated), this, [this, service, layer, combo](int i) {
        const QString parentId = combo->itemData(i).toString();
        if (service) {
          if (parentId.isEmpty()) {
            service->clearLayerParentInCurrentComposition(layer->id());
          } else {
            service->setLayerParentInCurrentComposition(layer->id(), LayerID(parentId));
          }
        }
        combo->deleteLater();
        updateLayout();
      });
      impl_->inlineParentEditor = combo;
      combo->show();
      combo->setFocus();
      combo->showPopup();
      event->accept();
      return;
    }
    if (showInlineCombos && blendRect.contains(event->pos())) {
      impl_->clearInlineEditors();
      auto* combo = new QComboBox(this);
      combo->setAccessibleName(QStringLiteral("Layer blend mode editor"));
      combo->setAccessibleDescription(
          QStringLiteral("Choose the selected layer's blend mode."));
      combo->setGeometry(blendRect);
      applyLayerPanelComboPalette(combo);
      const auto items = blendModeItems(impl_->blendModeFavorites);
      for (const auto& [name, mode] : items) {
        if (name.isEmpty()) {
          combo->insertSeparator(combo->count());
          continue;
        }
        combo->addItem(name, static_cast<int>(mode));
      }
      const int currentMode = static_cast<int>(layer->layerBlendType());
      for (int i = 0; i < combo->count(); ++i) {
        if (combo->itemData(i).toInt() == currentMode) {
          combo->setCurrentIndex(i);
          break;
        }
      }
      QObject::connect(combo, QOverload<int>::of(&QComboBox::activated), this, [this, layer, combo](int i) {
        const auto mode = static_cast<LAYER_BLEND_TYPE>(combo->itemData(i).toInt());
        auto *undo = UndoManager::instance();
        auto cmd = std::make_unique<ChangeLayerBlendModeCommand>(layer, mode);
        bool applied = false;
        if (undo) {
          applied = undo->push(std::move(cmd));
        } else {
          cmd->redo();
          applied = cmd->lastOperationSucceeded();
        }
        if (!applied) {
          return;
        }
        combo->deleteLater();
        update();
      });
      impl_->inlineBlendEditor = combo;
      combo->show();
      combo->setFocus();
      combo->showPopup();
      event->accept();
      return;
    }
    // Pick Whip: 親レイヤードラッグ
    if (showInlineCombos && row.kind == RowKind::Layer && event->button() == Qt::LeftButton) {
      int whipCumX = impl_->switchStart(width());
      for (int ci = 0; ci < kLayerPropertyColumnCount; ++ci) {
        if (!impl_->columnVisible_[ci]) continue;
        if (ci == 5) {
          const QRect whipColRect(whipCumX, impl_->rowViewportY(idx), impl_->columnWidths_[ci], impl_->rowHeight);
          if (whipColRect.contains(event->pos())) {
            impl_->pickWhipSourceLayerId_ = layer->id();
            impl_->pickWhipDragging_ = true;
            QDrag* drag = new QDrag(this);
            QMimeData* mime = new QMimeData();
            mime->setData(QStringLiteral("application/x-artifact-parent-link"), layer->id().toString().toUtf8());
            drag->setMimeData(mime);
            auto* pix = new QPixmap(impl_->parentWhipIcon);
            if (!pix->isNull()) drag->setPixmap(pix->scaled(20, 20, Qt::KeepAspectRatio, Qt::SmoothTransformation));
            drag->exec(Qt::LinkAction);
            impl_->pickWhipDragging_ = false;
            event->accept();
            return;
          }
        }
        whipCumX += impl_->columnWidths_[ci];
      }
    }
    // M: 列の区切り線ドラッグ開始チェック（非表示列をスキップ）
    if (row.kind == RowKind::Layer && event->button() == Qt::LeftButton) {
      int cumX = impl_->switchStart(width());
      for (int ci = 0; ci < kLayerPropertyColumnCount - 1; ++ci) {
        if (!impl_->columnVisible_[ci]) continue;
        cumX += impl_->columnWidths_[ci];
        if (std::abs(clickX - cumX) <= kColumnDividerDragMargin) {
          impl_->dragCol_ = ci;
          impl_->dragStartX_ = clickX;
          impl_->dragStartWidths_.resize(kLayerPropertyColumnCount);
          for (int dci = 0; dci < kLayerPropertyColumnCount; ++dci) {
            impl_->dragStartWidths_[dci] = impl_->columnWidths_[dci];
          }
          event->accept();
          return;
        }
      }
    }
    bool handledLayerSwitch = false;
    {
      int cumX = impl_->switchStart(width());
      for (int ci = 0; ci < kLayerPropertyColumnCount; ++ci) {
        if (!impl_->columnVisible_[ci]) {
          continue;
        }
        const int nextCumX = cumX + impl_->columnWidths_[ci];
        if (clickX >= cumX && clickX < nextCumX) {
          // E: Lock feedback - block toggles on locked layers (except lock column)
          if (layer && layer->isLocked() && ci != 1) {
            impl_->lockFlashTimer_.start();
            impl_->lockFlashRowY_ = impl_->rowViewportY(idx);
            update(0, impl_->lockFlashRowY_, width(), impl_->rowHeight);
            QToolTip::showText(event->globalPos(),
              QStringLiteral("このレイヤーはロックされています"), this);
            event->accept();
            return;
          }
          switch (ci) {
          case 0: if (layer) { auto cmd = std::make_unique<SetLayerVisibilityCommand>(layer, !layer->isVisible()); if (auto *undo = UndoManager::instance()) handledLayerSwitch = undo->push(std::move(cmd)); else { cmd->redo(); handledLayerSwitch = cmd->lastOperationSucceeded(); } } break;
          case 1: if (layer) { auto cmd = std::make_unique<SetLayerLockCommand>(layer, !layer->isLocked()); if (auto *undo = UndoManager::instance()) handledLayerSwitch = undo->push(std::move(cmd)); else { cmd->redo(); handledLayerSwitch = cmd->lastOperationSucceeded(); } } break;
          case 2: if (layer) { auto cmd = std::make_unique<SetLayerSoloCommand>(layer, !layer->isSolo()); if (auto *undo = UndoManager::instance()) handledLayerSwitch = undo->push(std::move(cmd)); else { cmd->redo(); handledLayerSwitch = cmd->lastOperationSucceeded(); } } break;
          case 3: break; // Audio column - no toggle
          case 4: if (layer) { auto cmd = std::make_unique<SetLayerShyCommand>(layer, !layer->isShy()); if (auto *undo = UndoManager::instance()) handledLayerSwitch = undo->push(std::move(cmd)); else { cmd->redo(); handledLayerSwitch = cmd->lastOperationSucceeded(); } } break;
          default: break;
          }
          break;
        }
        cumX = nextCumX;
      }
    }
    if (!handledLayerSwitch) {
      const int toggleSize = 10;
      const int toggleX = nameX + 2;
      const QRect toggleRect(toggleX, impl_->rowViewportY(idx) + (rowH - toggleSize) / 2, toggleSize, toggleSize);
      if (row.hasChildren && toggleRect.contains(event->pos())) {
        const QString idStr = layer->id().toString();
        impl_->expandedByLayerId[idStr] = !impl_->expandedByLayerId.value(idStr, true);
        updateLayout();
        event->accept();
        return;
      }
      
      const QRect chipRect = variantChipRect(QRect(0, impl_->rowViewportY(idx), width(), rowH),
                                             layer, showInlineCombos, rowH);
      if (chipRect.contains(event->pos())) {
          showVariantPickerMenu(this, layer, event->globalPos());
          event->accept();
          return;
      }
    }
    if (handledLayerSwitch) {
      if (service) {
        service->selectLayer(layer->id());
      }
      impl_->clearDragState();
      update();
      event->accept();
      return;
    }

    // K: Ctrl+Alt+Click → 選択レイヤーのみ表示（他を非表示）
    if ((event->modifiers() & (Qt::ControlModifier | Qt::AltModifier)) == (Qt::ControlModifier | Qt::AltModifier) &&
        !(event->modifiers() & (Qt::ShiftModifier | Qt::MetaModifier)) && layer) {
      auto comp = safeCompositionLookup(impl_->compositionId);
      if (comp) {
        auto macro = std::make_unique<MacroUndoCommand>(
            QStringLiteral("Solo Selected Layer"));
        for (const auto& l : comp->allLayer()) {
          if (l) {
            macro->addChild(std::make_unique<SetLayerVisibilityCommand>(
                l, l->id() == layer->id()));
          }
        }
        if (applyLayerPanelCommand(std::move(macro))) {
          if (service) {
            service->selectLayer(layer->id());
          }
          impl_->selectedLayerId = layer->id();
          impl_->clearDragState();
          updateLayout();
          event->accept();
          return;
        }
        event->accept();
        return;
      }
    }

    // 名前エリアだけをドラッグ開始候補にする。スイッチ操作の微小移動で
    // レイヤー順序変更が走るのを避ける。
    if (service) {
      service->selectLayer(layer->id());
      impl_->dragStartPos = event->pos();
      impl_->dragCandidateLayerId = layer->id();
    }
    update();
  } else if (contextMenuRequest) {
    if (service && !isLayerSelectedInSelectionManager(layer->id())) {
      service->selectLayer(layer->id());
    }

    auto triggerDeleteLayer = [this, layer]() {
      if (!layer) {
        return;
      }
      const auto response = centeredQuestion(
          this, tt("layer_panel.delete_layer_title", "Delete Layer"),
          tt("layer_panel.delete_layer_message", "Delete layer \"%1\"?").arg(layer->layerName()));
      if (response != QMessageBox::Yes) {
        return;
      }
      if (auto *svc = ArtifactProjectService::instance()) {
        auto comp = safeCompositionLookup(impl_->compositionId);
        const CompositionID compId = comp ? comp->id() : impl_->compositionId;
        if (!compId.isNil()) {
          svc->removeLayerFromComposition(compId, layer->id());
          impl_->selectedLayerId = LayerID();
          impl_->currentPropertyPath.clear();
          impl_->clearDragState();
          updateLayout();
        }
      }
    };

    const QVector<LayerID> selectedIds = selectedLayerIdsSnapshot();
    const QVector<LayerID> selectedVisibleIds = selectedLayerIdsInVisibleOrder(impl_->visibleRows);
    auto currentComp = safeCompositionLookup(impl_->compositionId);
    auto triggerDeleteSelectedLayers = [this, selectedIds]() {
      if (selectedIds.size() <= 1) {
        return;
      }
      const auto response = centeredQuestion(
          this, tt("layer_panel.delete_layers_title", "Delete Layers"),
          tt("layer_panel.delete_layers_message", "Delete %1 selected layers?").arg(selectedIds.size()));
      if (response != QMessageBox::Yes) {
        return;
      }
      if (auto* svc = ArtifactProjectService::instance()) {
        auto comp = safeCompositionLookup(impl_->compositionId);
        const CompositionID compId = comp ? comp->id() : impl_->compositionId;
        if (!compId.isNil()) {
          if (auto* selectionManager = currentLayerSelectionManager()) {
            selectionManager->clearSelection();
          }
          impl_->clearDragState();
          for (const auto& layerId : selectedIds) {
            svc->removeLayerFromComposition(compId, layerId);
          }
  impl_->selectedLayerId = LayerID();
  impl_->selectionAnchorLayerId = LayerID();
  impl_->currentPropertyPath.clear();
  propertyFocusChanged(impl_->selectedLayerId, impl_->currentPropertyPath);
  updateLayout();
        }
      }
    };

    auto triggerDuplicateLayer = [this, layer]() {
      if (!layer) {
        return;
      }
      if (auto *svc = ArtifactProjectService::instance()) {
        if (svc->duplicateLayerInCurrentComposition(layer->id())) {
          updateLayout();
        }
      }
    };

    auto triggerDuplicateSelectedLayers = [this, selectedVisibleIds]() {
      if (selectedVisibleIds.size() <= 1) {
        return;
      }
      if (auto* svc = ArtifactProjectService::instance()) {
        auto comp = safeCompositionLookup(impl_->compositionId);
        const CompositionID compId = comp ? comp->id() : impl_->compositionId;
        if (!compId.isNil()) {
          for (const auto& layerId : selectedVisibleIds) {
            svc->duplicateLayerInCurrentComposition(layerId);
          }
          updateLayout();
        }
      }
    };

    auto triggerGroupSelectedLayers = [this, selectedVisibleIds]() {
      if (selectedVisibleIds.size() <= 1) {
        return;
      }
      if (auto* svc = ArtifactProjectService::instance()) {
        bool ok = false;
        const QString groupName = QInputDialog::getText(
            this,
            QStringLiteral("グループ化"),
            QStringLiteral("グループ名:"),
            QLineEdit::Normal,
            QStringLiteral("Group 1"),
            &ok);
        if (!ok) {
          return;
        }
        if (svc->groupSelectedLayersInCurrentComposition(UniString(groupName))) {
          updateLayout();
        }
      }
    };

    auto triggerPrecomposeSelectedLayers = [this, selectedVisibleIds]() {
      if (selectedVisibleIds.isEmpty()) {
        return;
      }
      auto* svc = ArtifactProjectService::instance();
      if (!svc) {
        return;
      }
      auto comp = svc->currentComposition().lock();
      if (!comp) {
        return;
      }

      // Resolve selection into ordered layer ids + names, mirroring the
      // Layer menu path so both entry points behave identically.
      QStringList selectedNames;
      QVector<LayerID> orderedIds;
      orderedIds.reserve(selectedVisibleIds.size());
      QSet<QString> wanted;
      for (const auto& id : selectedVisibleIds) {
        wanted.insert(id.toString());
      }
      for (const auto& layer : comp->allLayer()) {
        if (!layer) {
          continue;
        }
        if (!wanted.contains(layer->id().toString())) {
          continue;
        }
        orderedIds.push_back(layer->id());
        selectedNames.push_back(layer->layerName());
      }
      if (orderedIds.isEmpty()) {
        return;
      }

      PrecomposeDialog dialog(window());
      dialog.setSelectedLayerNames(selectedNames);
      dialog.setTotalLayerCount(comp->layerCount());
      if (dialog.exec() != QDialog::Accepted) {
        return;
      }

      const PrecomposeMode mode = dialog.moveSelectedOnly()
                                      ? PrecomposeMode::MoveSelected
                                      : PrecomposeMode::MoveAllAttributes;
      if (svc->precomposeLayersWithUndo(
              orderedIds, UniString(dialog.newCompositionName()),
              dialog.openNewComposition(), dialog.matchWorkspaceDuration(),
              mode)) {
        updateLayout();
      }
    };

    auto triggerSelectedVisibility = [this, currentComp, selectedVisibleIds](bool visible) {
      if (selectedVisibleIds.isEmpty() || !currentComp) {
        return;
      }
      auto macro = std::make_unique<MacroUndoCommand>(
          visible ? QStringLiteral("Show Layers") : QStringLiteral("Hide Layers"));
      for (const auto& layerId : selectedVisibleIds) {
        if (auto layer = currentComp->layerById(layerId)) {
          macro->addChild(std::make_unique<SetLayerVisibilityCommand>(layer, visible));
        }
      }
      bool applied = false;
      if (auto *undo = UndoManager::instance()) {
        applied = undo->push(std::move(macro));
      } else {
        macro->redo();
        applied = macro->lastOperationSucceeded();
      }
      if (applied) {
        updateLayout();
      }
    };

    auto triggerSelectedLock = [this, currentComp, selectedVisibleIds](bool locked) {
      if (selectedVisibleIds.isEmpty() || !currentComp) {
        return;
      }
      auto macro = std::make_unique<MacroUndoCommand>(
          locked ? QStringLiteral("Lock Layers") : QStringLiteral("Unlock Layers"));
      for (const auto& layerId : selectedVisibleIds) {
        if (auto layer = currentComp->layerById(layerId)) {
          macro->addChild(std::make_unique<SetLayerLockCommand>(layer, locked));
        }
      }
      bool applied = false;
      if (auto *undo = UndoManager::instance()) {
        applied = undo->push(std::move(macro));
      } else {
        macro->redo();
        applied = macro->lastOperationSucceeded();
      }
      if (applied) {
        updateLayout();
      }
    };

    auto triggerSelectedSolo = [this, currentComp, selectedVisibleIds](bool solo) {
      if (selectedVisibleIds.isEmpty() || !currentComp) {
        return;
      }
      auto macro = std::make_unique<MacroUndoCommand>(
          solo ? QStringLiteral("Solo Layers") : QStringLiteral("Unsolo Layers"));
      for (const auto& layerId : selectedVisibleIds) {
        if (auto layer = currentComp->layerById(layerId)) {
          macro->addChild(std::make_unique<SetLayerSoloCommand>(layer, solo));
        }
      }
      bool applied = false;
      if (auto *undo = UndoManager::instance()) {
        applied = undo->push(std::move(macro));
      } else {
        macro->redo();
        applied = macro->lastOperationSucceeded();
      }
      if (applied) {
        updateLayout();
      }
    };

    auto triggerSelectedShy = [this, currentComp, selectedVisibleIds](bool shy) {
      if (selectedVisibleIds.isEmpty() || !currentComp) {
        return;
      }
      auto macro = std::make_unique<MacroUndoCommand>(
          shy ? QStringLiteral("Shy Layers") : QStringLiteral("Unshy Layers"));
      for (const auto& layerId : selectedVisibleIds) {
        if (auto layer = currentComp->layerById(layerId)) {
          macro->addChild(std::make_unique<SetLayerShyCommand>(layer, shy));
        }
      }
      bool applied = false;
      if (auto *undo = UndoManager::instance()) {
        applied = undo->push(std::move(macro));
      } else {
        macro->redo();
        applied = macro->lastOperationSucceeded();
      }
      if (applied) {
        updateLayout();
      }
    };

    auto triggerReplaceLayerSource = [this, layer]() {
      if (!layer) {
        return;
      }
      const auto sourceFilter = QStringLiteral(
          "Image Files (*.png *.jpg *.jpeg *.bmp *.tif *.tiff *.exr *.hdr *.webp);;All Files (*.*)");
      const QString currentPath = [&]() -> QString {
        if (auto imageLayer = ArtifactCore::dynamicPointerCast<ArtifactImageLayer>(layer)) {
          return imageLayer->sourcePath();
        }
        return {};
      }();
      const QString selectedPath = QFileDialog::getOpenFileName(
          this, QStringLiteral("Replace Image Source"),
          currentPath.isEmpty() ? QString() : QFileInfo(currentPath).absolutePath(),
          sourceFilter);
      if (selectedPath.isEmpty()) {
        return;
      }
      if (auto *svc = ArtifactProjectService::instance()) {
        if (svc->replaceLayerSourceInCurrentComposition(layer->id(), selectedPath)) {
          updateLayout();
        }
      }
    };

    auto videoSourcePath = [layer]() -> QString {
      if (auto videoLayer = ArtifactCore::dynamicPointerCast<ArtifactVideoLayer>(layer)) {
        return videoLayer->sourcePath();
      }
      return {};
    };

    auto triggerReplaceVideoSource = [this, layer, videoSourcePath]() {
      if (!layer) {
        return;
      }
      const QString currentPath = videoSourcePath();
      const QString selectedPath = QFileDialog::getOpenFileName(
          this, QStringLiteral("Replace Video Source"),
          currentPath.isEmpty() ? QString() : QFileInfo(currentPath).absolutePath(),
          QStringLiteral("Video Files (*.mp4 *.mov *.mkv *.avi *.webm *.m4v *.mpg *.mpeg *.mxf *.wmv *.flv *.3gp *.ts *.gif);;All Files (*.*)"));
      if (selectedPath.isEmpty()) {
        return;
      }
      if (auto *svc = ArtifactProjectService::instance()) {
        if (svc->replaceLayerSourceInCurrentComposition(layer->id(), selectedPath)) {
          updateLayout();
        }
      }
    };

    auto triggerReloadVideoSource = [this, layer, videoSourcePath]() {
      if (!layer) {
        return;
      }
      const QString currentPath = videoSourcePath();
      if (currentPath.trimmed().isEmpty()) {
        return;
      }
      if (auto *svc = ArtifactProjectService::instance()) {
        if (svc->replaceLayerSourceInCurrentComposition(layer->id(), currentPath)) {
          updateLayout();
        }
      }
    };

    auto triggerRevealVideoSource = [layer, videoSourcePath]() {
      const QString currentPath = videoSourcePath();
      if (currentPath.trimmed().isEmpty()) {
        return;
      }
      const QFileInfo info(currentPath);
      const QString folder = info.absolutePath();
      if (!folder.isEmpty()) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
      }
    };

    auto triggerOpenComposition = [this, layer]() {
      if (!layer) {
        return;
      }
      auto *compLayer = dynamic_cast<ArtifactCompositionLayer *>(layer.get());
      if (!compLayer) {
        return;
      }
      const CompositionID sourceCompId = compLayer->sourceCompositionId();
      if (sourceCompId.isNil()) {
        return;
      }
      if (auto *svc = ArtifactProjectService::instance()) {
        svc->changeCurrentComposition(sourceCompId);
      }
    };

    auto triggerRenameComposition = [this, layer]() {
      if (!layer) {
        return;
      }
      auto *compLayer = dynamic_cast<ArtifactCompositionLayer *>(layer.get());
      if (!compLayer) {
        return;
      }
      const CompositionID sourceCompId = compLayer->sourceCompositionId();
      if (sourceCompId.isNil()) {
        return;
      }
      auto *svc = ArtifactProjectService::instance();
      if (!svc) {
        return;
      }
      auto found = svc->findComposition(sourceCompId);
      auto comp = found.ptr.lock();
      const QString currentName = comp
                                      ? comp->settings().compositionName().toQString()
                                      : layer->layerName();
      bool ok = false;
      const QString newName = ArtifactRenameDialog::getName(
          this, ArtifactRenameTarget::Composition, currentName,
          QStringLiteral("Timeline / Nested Composition"), {}, {}, &ok);
      if (!ok || newName.trimmed().isEmpty()) {
        return;
      }
      if (svc->renameComposition(sourceCompId, UniString(newName))) {
        updateLayout();
      }
    };

    auto triggerDuplicateComposition = [this, layer]() {
      if (!layer) {
        return;
      }
      auto *compLayer = dynamic_cast<ArtifactCompositionLayer *>(layer.get());
      if (!compLayer) {
        return;
      }
      const CompositionID sourceCompId = compLayer->sourceCompositionId();
      if (sourceCompId.isNil()) {
        return;
      }
      auto *svc = ArtifactProjectService::instance();
      if (!svc) {
        return;
      }
      if (svc->duplicateComposition(sourceCompId)) {
        updateLayout();
      }
    };

    auto triggerRenameLayer = [this, layer]() {
      if (!layer) {
        return;
      }
      if (auto* svc = ArtifactProjectService::instance()) {
        bool ok = false;
        const QString newName = ArtifactRenameDialog::getName(
            this, ArtifactRenameTarget::Layer, layer->layerName(),
            QStringLiteral("Timeline / Selected Layer"), {}, {}, &ok);
        if (!ok || newName.trimmed().isEmpty()) {
          return;
        }
        if (svc->renameLayerInCurrentComposition(layer->id(), newName)) {
          updateLayout();
        }
      }
    };

    auto triggerOpenInspector = [this]() {
      auto* mainWindow = qobject_cast<QWidget*>(this->window());
      if (!mainWindow) {
        return;
      }
      setDockVisible(mainWindow, QStringLiteral("Inspector"), true);
      activateDock(mainWindow, QStringLiteral("Inspector"));
    };

    auto triggerOpenProperties = [this]() {
      auto* mainWindow = qobject_cast<QWidget*>(this->window());
      if (!mainWindow) {
        return;
      }
      setDockVisible(mainWindow, QStringLiteral("Properties"), true);
      activateDock(mainWindow, QStringLiteral("Properties"));
    };

    auto triggerSelectParent = [this, layer]() {
      if (!layer) {
        return;
      }
      if (auto* svc = ArtifactProjectService::instance()) {
        const LayerID parentId = svc->layerParentIdInCurrentComposition(layer->id());
        if (!parentId.isNil()) {
          svc->selectLayer(parentId);
        }
      }
    };

    auto triggerClearParent = [this, layer]() {
      if (!layer) {
        return;
      }
      if (auto* svc = ArtifactProjectService::instance()) {
        if (svc->clearLayerParentInCurrentComposition(layer->id())) {
          updateLayout();
        }
      }
    };

    auto triggerSetProxyQuality = [this, layer](ProxyQuality quality) {
      if (!layer) {
        return;
      }
      auto videoLayer = ArtifactCore::dynamicPointerCast<ArtifactVideoLayer>(layer);
      if (!videoLayer || videoLayer->proxyQuality() == quality) {
        return;
      }
      const int beforeQuality = static_cast<int>(videoLayer->proxyQuality());
      const int afterQuality = static_cast<int>(quality);
      if (!applyLayerPanelCommand(std::make_unique<SetLayerPropertyValueCommand>(
              layer, QStringLiteral("video.proxyQuality"),
              QVariant(beforeQuality), QVariant(afterQuality),
              QStringLiteral("Change Proxy Quality")))) {
        return;
      }
      if (auto comp = safeCompositionLookup(impl_->compositionId)) {
        ArtifactCore::globalEventBus().publish<LayerChangedEvent>(
            LayerChangedEvent{comp->id().toString(), videoLayer->id().toString(),
                              LayerChangedEvent::ChangeType::Modified});
      }
    };

    auto triggerGenerateProxy = [this, layer]() {
      if (!layer) {
        return;
      }
      auto videoLayer = ArtifactCore::dynamicPointerCast<ArtifactVideoLayer>(layer);
      if (!videoLayer) {
        return;
      }
      const QString sourcePath = videoLayer->sourcePath().trimmed();
      if (sourcePath.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("Proxy"),
                                 QStringLiteral("Source file が見つかりません。"));
        return;
      }

      auto* window = qobject_cast<QWidget*>(this->window());
      if (!window) {
        return;
      }
      setDockVisible(window, QStringLiteral("Project"), true);
      activateDock(window, QStringLiteral("Project"));

      auto* projectDock = window->findChild<ArtifactProjectManagerWidget*>(
          QStringLiteral("artifactProjectManagerWidget"));
      if (!projectDock) {
        const auto docks = window->findChildren<ArtifactProjectManagerWidget*>();
        if (!docks.isEmpty()) {
          projectDock = docks.first();
        }
      }
      if (!projectDock) {
        QMessageBox::information(this, QStringLiteral("Proxy"),
                                 QStringLiteral("Project dock が見つかりません。"));
        return;
      }

      if (!projectDock->selectItemsByFilePaths(QStringList{sourcePath})) {
        QMessageBox::information(this, QStringLiteral("Proxy"),
                                 QStringLiteral("Source file を Project で選択できませんでした。"));
        return;
      }
      projectDock->generateProxyForSelection();
    };

    auto triggerRevealProxy = [this, layer]() {
      if (!layer) {
        return;
      }
      auto videoLayer = ArtifactCore::dynamicPointerCast<ArtifactVideoLayer>(layer);
      if (!videoLayer) {
        return;
      }
      const QString proxyPath = videoLayer->proxyPath().trimmed();
      if (proxyPath.isEmpty() || !QFileInfo::exists(proxyPath)) {
        QMessageBox::information(this, QStringLiteral("Proxy"),
                                 QStringLiteral("表示できるプロキシがありません。"));
        return;
      }
      const QString folder = QFileInfo(proxyPath).absolutePath();
      if (!QDesktopServices::openUrl(QUrl::fromLocalFile(folder))) {
        QMessageBox::warning(this, QStringLiteral("Proxy"),
                             QStringLiteral("プロキシフォルダを開けませんでした。"));
      }
    };

    auto triggerClearProxy = [this, layer]() {
      if (!layer) {
        return;
      }
      auto videoLayer = ArtifactCore::dynamicPointerCast<ArtifactVideoLayer>(layer);
      if (!videoLayer) {
        return;
      }
      const QString proxyPath = videoLayer->proxyPath();
      if (proxyPath.isEmpty()) {
        return;
      }

      auto* window = qobject_cast<QWidget*>(this->window());
      auto* projectDock = window
                              ? window->findChild<ArtifactProjectManagerWidget*>(
                                    QStringLiteral("artifactProjectManagerWidget"))
                              : nullptr;
      if (!projectDock && window) {
        const auto docks = window->findChildren<ArtifactProjectManagerWidget*>();
        if (!docks.isEmpty()) {
          projectDock = docks.first();
        }
      }
      if (projectDock) {
        if (!projectDock->clearProxyForFilePath(videoLayer->sourcePath())) {
          QMessageBox::warning(this, QStringLiteral("Proxy"),
                               QStringLiteral("プロキシファイルを削除できませんでした。"));
        }
        return;
      }

      videoLayer->clearProxy();
      videoLayer->changed();
      if (auto comp = safeCompositionLookup(impl_->compositionId)) {
        ArtifactCore::globalEventBus().publish<LayerChangedEvent>(
            LayerChangedEvent{comp->id().toString(), videoLayer->id().toString(),
                              LayerChangedEvent::ChangeType::Modified});
      }
    };

    const int ctxNameStartX = 0;
    const int nameX = ctxNameStartX + row.depth * 14;
    const bool showInlineCombos = showLayerMetadata(width());
    const auto variants = layer->getVariants();
    const QRect chipRect = variantChipRect(QRect(0, impl_->rowViewportY(idx), width(), rowH),
                                           layer, showInlineCombos, rowH);
    if (chipRect.contains(event->pos())) {
      showVariantPickerMenu(this, layer, event->globalPos());
      event->accept();
      return;
    }

    auto comp = safeCompositionLookup(impl_->compositionId);
    QMenu menu(this);
    menu.setObjectName(QStringLiteral("timelineLayerContextMenu"));
    if (auto* lightLayer = dynamic_cast<ArtifactLightLayer*>(layer.get())) {
      QMenu* lightLinkMenu = menu.addMenu(tt("layer_panel.menu_light_linking", "Light Linking"));
      const auto selectedIds = selectedLayerIdsSnapshot();
      QStringList targetIds;
      for (const auto& selectedId : selectedIds) {
        if (!selectedId.isNil() && selectedId != lightLayer->id()) {
          targetIds.push_back(selectedId.toString());
        }
      }
      const QString targets = targetIds.join(QStringLiteral(","));
      const auto publishLightChange = [this, lightLayer]() {
        if (auto current = safeCompositionLookup(impl_->compositionId)) {
          ArtifactCore::globalEventBus().publish<LayerChangedEvent>(
              LayerChangedEvent{current->id().toString(), lightLayer->id().toString(),
                                LayerChangedEvent::ChangeType::Modified});
        }
        updateLayout();
      };
      const auto applyLightLinking = [lightLayer, layer](LightLinkMode mode,
                                                   const QString& includeIds,
                                                   const QString& excludeIds) {
        const QVector<QPair<QString, QVariant>> values = {
            {QStringLiteral("Light Linking/Link Mode"),
             QVariant(static_cast<int>(mode))},
            {QStringLiteral("Light Linking/Include Layer IDs"), includeIds},
            {QStringLiteral("Light Linking/Exclude Layer IDs"), excludeIds}};
        auto macro = std::make_unique<MacroUndoCommand>(
            QStringLiteral("Change Light Linking"));
        for (const auto& [path, value] : values) {
          const auto property = lightLayer->getProperty(path);
          if (!property) {
            return false;
          }
          macro->addChild(std::make_unique<SetLayerPropertyValueCommand>(
              layer, path, property->getValue(), value,
              QStringLiteral("Change Light Linking")));
        }
        return applyLayerPanelCommand(std::move(macro));
      };
      QAction* allLightsAction = lightLinkMenu->addAction(tt("layer_panel.menu_light_all", "All Layers"));
      allLightsAction->setCheckable(true);
      allLightsAction->setChecked(lightLayer->lightLinkMode() == LightLinkMode::All);
      QObject::connect(allLightsAction, &QAction::triggered, this,
                       [applyLightLinking, publishLightChange]() {
        if (applyLightLinking(LightLinkMode::All, QString(), QString())) {
          publishLightChange();
        }
      });
      QAction* includeSelectedAction = lightLinkMenu->addAction(
          tt("layer_panel.menu_light_include", "Include Selected Layers"));
      includeSelectedAction->setEnabled(!targets.isEmpty());
      QObject::connect(includeSelectedAction, &QAction::triggered, this,
                       [applyLightLinking, targets, publishLightChange]() {
        if (applyLightLinking(LightLinkMode::IncludeOnly, targets, QString())) {
          publishLightChange();
        }
      });
      QAction* excludeSelectedAction = lightLinkMenu->addAction(
          tt("layer_panel.menu_light_exclude", "Exclude Selected Layers"));
      excludeSelectedAction->setEnabled(!targets.isEmpty());
      QObject::connect(excludeSelectedAction, &QAction::triggered, this,
                       [applyLightLinking, targets, publishLightChange]() {
        if (applyLightLinking(LightLinkMode::ExcludeList, QString(), targets)) {
          publishLightChange();
        }
      });
    }
    if (layer->is3D()) {
      QMenu* materialMenu = menu.addMenu(tt("layer_panel.menu_material", "3D Material"));
      const auto applyMaterialPreset = [this, layer](
          const ArtifactCore::Material& preset) {
        if (!applyLayerPropertyValues(
                layer, QStringLiteral("Apply 3D Material Preset"),
                {{QStringLiteral("material.base.color"), preset.baseColor()},
                 {QStringLiteral("material.metallic"), preset.metallic()},
                 {QStringLiteral("material.roughness"), preset.roughness()},
                 {QStringLiteral("material.specular"), preset.specular()},
                 {QStringLiteral("material.transmission"), preset.transmission()},
                 {QStringLiteral("material.ior"), preset.ior()}})) {
          return;
        }
        if (auto current = safeCompositionLookup(impl_->compositionId)) {
          ArtifactCore::globalEventBus().publish<LayerChangedEvent>(
              LayerChangedEvent{current->id().toString(), layer->id().toString(),
                                LayerChangedEvent::ChangeType::Modified});
        }
        updateLayout();
      };
      materialMenu->addAction(tt("layer_panel.menu_mat_matte", "Matte"), [applyMaterialPreset]() {
        applyMaterialPreset(ArtifactCore::Material::makeStudioPreset(
            ArtifactCore::MaterialPresetKind::Matte));
      });
      materialMenu->addAction(tt("layer_panel.menu_mat_metal", "Metal"), [applyMaterialPreset]() {
        applyMaterialPreset(ArtifactCore::Material::makeStudioPreset(
            ArtifactCore::MaterialPresetKind::Metal));
      });
      materialMenu->addAction(tt("layer_panel.menu_mat_plastic", "Plastic"), [applyMaterialPreset]() {
        applyMaterialPreset(ArtifactCore::Material::makeStudioPreset(
            ArtifactCore::MaterialPresetKind::Plastic));
      });
      materialMenu->addAction(tt("layer_panel.menu_mat_glass", "Glass"), [applyMaterialPreset]() {
        applyMaterialPreset(ArtifactCore::Material::makeStudioPreset(
            ArtifactCore::MaterialPresetKind::Glass));
      });
      materialMenu->addSeparator();
      QAction* browseMaterialPresetsAction = materialMenu->addAction(
          tt("layer_panel.menu_material_browse", "Browse Material Presets..."));
      browseMaterialPresetsAction->setData(QVariantMap{
          {QStringLiteral("kind"), QStringLiteral("material_preset_browser")}});
    }
    if (dynamic_cast<ArtifactTextLayer*>(layer.get())) {
      QMenu* textAnimatorMenu = menu.addMenu(tt("layer_panel.menu_text_animator", "Text Animator"));
      textAnimatorMenu->addAction(
          tt("property.animator.default", "Default Animator"),
          [this, layer]() {
            if (applyTextAnimatorStackMutationWithUndo(
                    layer, QStringLiteral("Add Text Animator"),
                    [](ArtifactTextLayer& textLayer) {
                      textLayer.addAnimator();
                      return true;
                    })) {
              updateLayout();
            }
          });
      QMenu* animateMenu = textAnimatorMenu->addMenu(
          tt("property.animator.animate", "Animate"));
      struct AnimatorPropertyMenuEntry {
        const char* translationKey;
        const char* fallbackLabel;
        const char* propertyId;
      };
      const AnimatorPropertyMenuEntry animatorProperties[] = {
          {"property.animator.position", "Position", "position"},
          {"property.animator.baseline_shift", "Baseline Shift", "baselineShift"},
          {"property.animator.anchor_point", "Anchor Point", "anchorPoint"},
          {"property.animator.scale", "Scale", "scale"},
          {"property.animator.rotation", "Rotation", "rotation"},
          {"property.animator.opacity", "Opacity", "opacity"},
          {"property.animator.fill_color", "Fill Color", "fillColor"},
          {"property.animator.stroke_color", "Stroke Color", "strokeColor"},
          {"property.animator.stroke_width", "Stroke Width", "strokeWidth"},
          {"property.animator.tracking", "Tracking", "tracking"},
          {"property.animator.skew", "Skew", "skew"},
          {"property.animator.blur", "Blur", "blur"},
          {"property.animator.z", "Z", "z"}};
      for (const auto& property : animatorProperties) {
        const QString propertyLabel =
            tt(property.translationKey, property.fallbackLabel);
        const QString propertyId = QString::fromLatin1(property.propertyId);
        animateMenu->addAction(
            propertyLabel,
            [this, layer, propertyId, propertyLabel]() {
              if (applyTextAnimatorStackMutationWithUndo(
                      layer,
                      QStringLiteral("Add Text Animator %1")
                          .arg(propertyLabel),
                      [propertyId](ArtifactTextLayer& textLayer) {
                        return textLayer.addAnimatorProperty(propertyId);
                      })) {
                updateLayout();
              }
            });
      }
      textAnimatorMenu->addSeparator();
      QMenu* presetsMenu = textAnimatorMenu->addMenu(
          tt("property.animator.presets", "Presets"));
      struct AnimatorPresetMenuEntry {
        const char* label;
        int presetId;
      };
      const AnimatorPresetMenuEntry presets[] = {
          {"Typewriter", 1}, {"Slide Up", 2}, {"Scale In", 3},
          {"Rotation In", 4}, {"Tracking Fade", 5},
          {"Wiggly Position", 6}, {"Blur Reveal", 7}};
      for (const auto& preset : presets) {
        presetsMenu->addAction(
            QString::fromLatin1(preset.label),
            [this, layer, presetId = preset.presetId]() {
              if (!applyTextAnimatorStackMutationWithUndo(
                      layer, QStringLiteral("Add Text Animator Preset"),
                      [presetId](ArtifactTextLayer& textLayer) {
                        return textLayer.addAnimatorPreset(presetId);
                      })) {
                return;
              }
              updateLayout();
            });
      }
      textAnimatorMenu->addSeparator();
      textAnimatorMenu->addAction(tt("layer_panel.menu_animator_clear", "Clear Animators"), [this, layer]() {
        if (applyTextAnimatorStackMutationWithUndo(
                layer, QStringLiteral("Clear Text Animators"),
                [](ArtifactTextLayer& textLayer) {
                  return textLayer.setLayerPropertyValue(
                      QStringLiteral("text.animatorPreset"), 0);
                })) {
          updateLayout();
        }
      });
    }
    if (auto *compLayer = dynamic_cast<ArtifactCompositionLayer *>(layer.get())) {
      QMenu *precompMenu = menu.addMenu(tt("layer_panel.menu_precomp", "Precomp"));
      precompMenu->addAction(tt("layer_panel.menu_precomp_open", "Open Composition"),
                             [triggerOpenComposition]() {
                               triggerOpenComposition();
                             });
      precompMenu->addAction(tt("layer_panel.menu_precomp_rename", "Rename Composition..."),
                             [triggerRenameComposition]() {
                               triggerRenameComposition();
                             });
      precompMenu->addAction(tt("layer_panel.menu_precomp_duplicate", "Duplicate Composition"),
                             [triggerDuplicateComposition]() {
                               triggerDuplicateComposition();
                             });
      if (compLayer->sourceCompositionId().isNil()) {
        precompMenu->setEnabled(false);
      }
    }
    if (auto *groupLayer = dynamic_cast<ArtifactGroupLayer *>(layer.get())) {
      QMenu *groupMenu = menu.addMenu(tt("layer_panel.menu_group", "Group"));
      groupMenu->setIcon(QIcon(resolveIconPath("Studio/layermenu_group.svg")));
      const bool collapsed = groupLayer->isCollapsed();
      QAction *toggleCollapseAct = groupMenu->addAction(
          collapsed ? tt("layer_panel.menu_expand", "Expand") : tt("layer_panel.menu_collapse", "Collapse"));
      toggleCollapseAct->setIcon(QIcon(resolveIconPath(collapsed ? "Studio/arrow_drop_down.svg"
                                                               : "Studio/arrow_right.svg")));
      QAction *selectChildrenAct = groupMenu->addAction(tt("layer_panel.menu_select_children", "Select Child Layers"));
      selectChildrenAct->setIcon(QIcon(resolveIconPath("Studio/select_all.svg")));
      QAction *showChildCountAct = groupMenu->addAction(
          tt("layer_panel.menu_child_count", "Child Layers: %1").arg(static_cast<int>(groupLayer->children().size())));
      showChildCountAct->setEnabled(false);
      groupMenu->addSeparator();
      QMenu *outputModeMenu = groupMenu->addMenu(tt("layer_panel.menu_output_mode", "Output Mode"));
      const auto addOutputModeAction = [this, layer, groupLayer, outputModeMenu](
                                           const QString& label, GroupOutputMode mode) {
        QAction *action = outputModeMenu->addAction(label, [this, layer, mode]() {
          auto *group = dynamic_cast<ArtifactGroupLayer *>(layer.get());
          if (!group) {
            return;
          }
          if (!applyLayerPropertyValues(
                   layer, QStringLiteral("Change Group Output Mode"),
                  {{QStringLiteral("group.outputMode"),
                    QVariant(static_cast<int>(mode))}})) {
            return;
          }
          if (auto comp = safeCompositionLookup(impl_->compositionId)) {
            ArtifactCore::globalEventBus().publish<LayerChangedEvent>(
                LayerChangedEvent{comp->id().toString(), group->id().toString(),
                                  LayerChangedEvent::ChangeType::Modified});
          }
          updateLayout();
        });
        action->setCheckable(true);
        action->setChecked(groupLayer->outputMode() == mode);
      };
      addOutputModeAction(tt("layer_panel.menu_output_all", "Show All (100% each)"), GroupOutputMode::All);
      addOutputModeAction(tt("layer_panel.menu_output_single", "Selected Child Only (100%)"), GroupOutputMode::Single);
      addOutputModeAction(tt("layer_panel.menu_output_share", "Share 100% Among Children"), GroupOutputMode::Share);
      groupMenu->addSeparator();
      QMenu *activeChildMenu = groupMenu->addMenu(tt("layer_panel.menu_single_target", "Single Output Target"));
      const auto children = groupLayer->children();
      if (children.empty()) {
        QAction *emptyAction = activeChildMenu->addAction(tt("layer_panel.menu_no_children", "No Child Layers"));
        emptyAction->setEnabled(false);
      } else {
        for (const auto& child : children) {
          if (!child) {
            continue;
          }
          const LayerID childId = child->id();
          QAction *childAction = activeChildMenu->addAction(child->layerName(),
              [this, layer, childId]() {
                auto *group = dynamic_cast<ArtifactGroupLayer *>(layer.get());
                if (!group) {
                  return;
                }
                const auto children = group->children();
                int childIndex = -1;
                for (int index = 0; index < static_cast<int>(children.size()); ++index) {
                  if (children[static_cast<size_t>(index)] &&
                      children[static_cast<size_t>(index)]->id() == childId) {
                    childIndex = index;
                    break;
                  }
                }
                if (childIndex < 0 ||
                    !applyLayerPropertyValues(
                         layer, QStringLiteral("Set Group Active Child"),
                        {{QStringLiteral("group.activeChildIndex"),
                          QVariant(childIndex)}})) {
                  return;
                }
                if (auto comp = safeCompositionLookup(impl_->compositionId)) {
                  ArtifactCore::globalEventBus().publish<LayerChangedEvent>(
                      LayerChangedEvent{comp->id().toString(), group->id().toString(),
                                        LayerChangedEvent::ChangeType::Modified});
                }
                updateLayout();
              });
          childAction->setCheckable(true);
          childAction->setChecked(groupLayer->activeChildId() == childId);
          childAction->setEnabled(child->isVisible());
        }
      }
      groupMenu->addSeparator();
      groupMenu->addAction(tt("layer_panel.menu_rename_group", "Rename Group..."), [triggerRenameLayer]() {
        triggerRenameLayer();
      });
      groupMenu->addAction(tt("layer_panel.menu_ungroup", "Ungroup"), [this]() {
        if (auto *svc = ArtifactProjectService::instance()) {
          if (svc->ungroupSelectedGroupWithUndo()) {
            updateLayout();
          }
        }
      });

      QObject::connect(toggleCollapseAct, &QAction::triggered, groupMenu, [this, layer](bool) {
        auto *group = dynamic_cast<ArtifactGroupLayer *>(layer.get());
        if (!group) {
          return;
        }
        group->setCollapsed(!group->isCollapsed());
        if (auto comp = safeCompositionLookup(impl_->compositionId)) {
          ArtifactCore::globalEventBus().publish<LayerChangedEvent>(
              LayerChangedEvent{comp->id().toString(), group->id().toString(),
                                LayerChangedEvent::ChangeType::Modified});
        }
        updateLayout();
      });
      QObject::connect(selectChildrenAct, &QAction::triggered, groupMenu, [this, layer](bool) {
        auto *group = dynamic_cast<ArtifactGroupLayer *>(layer.get());
        if (!group) {
          return;
        }
        auto *svc = ArtifactProjectService::instance();
        if (!svc) {
          return;
        }
        bool first = true;
        for (const auto& child : group->children()) {
          if (!child) {
            continue;
          }
          if (first) {
            svc->selectLayer(child->id());
            first = false;
          } else if (auto *selection = ArtifactLayerSelectionManager::instance()) {
            selection->addToSelection(child);
          }
        }
      });
    }
    const bool isImageLayer = ArtifactCore::dynamicPointerCast<ArtifactImageLayer>(layer) != nullptr;
    if (isImageLayer) {
      menu.addAction(tt("layer_panel.replace_image", "Replace Image..."), [triggerReplaceLayerSource]() {
        triggerReplaceLayerSource();
      });
    }
    const bool isVideoLayer = ArtifactCore::dynamicPointerCast<ArtifactVideoLayer>(layer) != nullptr;
    if (isVideoLayer) {
      QMenu* videoMenu = menu.addMenu(tt("layer_panel.menu_video", "Video"));
      videoMenu->setIcon(QIcon(resolveIconPath("Studio/videocam.svg")));
      QAction* replaceVideoAct = videoMenu->addAction(QIcon(resolveIconPath("Studio/file_open.svg")),
                                                      tt("layer_panel.menu_video_replace", "Replace Source..."));
      QAction* reloadVideoAct = videoMenu->addAction(QIcon(resolveIconPath("Studio/replay.svg")),
                                                    tt("layer_panel.menu_video_reload", "Reload Source"));
      QAction* revealVideoAct = videoMenu->addAction(QIcon(resolveIconPath("Studio/folder_open.svg")),
                                                    tt("layer_panel.menu_video_reveal", "Reveal Source"));
      videoMenu->addSeparator();
      QAction* muteAudioAct = videoMenu->addAction(QIcon(resolveIconPath("Studio/settings.svg")),
                                                   tt("layer_panel.menu_video_mute", "Toggle Audio Mute"));
      QAction* toggleVideoAct = videoMenu->addAction(QIcon(resolveIconPath("Studio/visibility.svg")),
                                                     tt("layer_panel.menu_video_enabled", "Toggle Video Enabled"));

      const QString currentVideoPath = videoSourcePath();
      reloadVideoAct->setEnabled(!currentVideoPath.trimmed().isEmpty());
      revealVideoAct->setEnabled(!currentVideoPath.trimmed().isEmpty());
      muteAudioAct->setEnabled(true);
      toggleVideoAct->setEnabled(true);

      QObject::connect(replaceVideoAct, &QAction::triggered, videoMenu, [triggerReplaceVideoSource](bool) {
        triggerReplaceVideoSource();
      });
      QObject::connect(reloadVideoAct, &QAction::triggered, videoMenu, [triggerReloadVideoSource](bool) {
        triggerReloadVideoSource();
      });
      QObject::connect(revealVideoAct, &QAction::triggered, videoMenu, [triggerRevealVideoSource](bool) {
        triggerRevealVideoSource();
      });
      QObject::connect(muteAudioAct, &QAction::triggered, videoMenu, [this, layer](bool) {
        auto videoLayer = ArtifactCore::dynamicPointerCast<ArtifactVideoLayer>(layer);
        if (!videoLayer) {
          return;
        }
        const bool muted = !videoLayer->isAudioMuted();
        if (applyLayerPropertyValues(
                videoLayer, QStringLiteral("Toggle Video Audio Mute"),
                {{QStringLiteral("video.audioMuted"), QVariant(muted)}})) {
          updateLayout();
        }
      });
      QObject::connect(toggleVideoAct, &QAction::triggered, videoMenu, [this, layer](bool) {
        auto videoLayer = ArtifactCore::dynamicPointerCast<ArtifactVideoLayer>(layer);
        if (!videoLayer) {
          return;
        }
        const bool enabled = !videoLayer->hasVideo();
        if (applyLayerPropertyValues(
                videoLayer, QStringLiteral("Toggle Video Enabled"),
                {{QStringLiteral("video.videoEnabled"), QVariant(enabled)}})) {
          updateLayout();
        }
      });
      videoMenu->addSeparator();
      QMenu* proxyMenu = videoMenu->addMenu(tt("layer_panel.menu_proxy", "Proxy"));
      proxyMenu->setIcon(QIcon(resolveIconPath("Studio/resolution_half.svg")));
      QAction* proxyNoneAct = proxyMenu->addAction(tt("layer_panel.menu_proxy_off", "Disabled"));
      proxyNoneAct->setIcon(QIcon(resolveIconPath("Studio/resolution_full.svg")));
      QAction* proxyQuarterAct = proxyMenu->addAction(tt("layer_panel.menu_proxy_quarter", "1/4 Quality"));
      proxyQuarterAct->setIcon(QIcon(resolveIconPath("Studio/resolution_quarter.svg")));
      QAction* proxyEighthAct = proxyMenu->addAction(tt("layer_panel.menu_proxy_eighth", "1/8 Quality"));
      proxyEighthAct->setIcon(QIcon(resolveIconPath("Studio/resolution_eighth.svg")));
      QAction* proxyHalfAct = proxyMenu->addAction(tt("layer_panel.menu_proxy_half", "1/2 Quality"));
      proxyHalfAct->setIcon(QIcon(resolveIconPath("Studio/resolution_half.svg")));
      QAction* proxyFullAct = proxyMenu->addAction(tt("layer_panel.menu_proxy_full", "Full Quality"));
      proxyFullAct->setIcon(QIcon(resolveIconPath("Studio/resolution_full.svg")));
      QActionGroup* proxyQualityGroup = new QActionGroup(proxyMenu);
      proxyQualityGroup->setExclusive(true);
      proxyMenu->addSeparator();
      QAction* generateProxyAct = proxyMenu->addAction(tt("layer_panel.menu_proxy_generate", "Generate Proxy"));
      generateProxyAct->setIcon(QIcon(resolveIconPath("Studio/replay.svg")));
      QAction* revealProxyAct = proxyMenu->addAction(tt("layer_panel.menu_proxy_reveal", "Reveal Proxy"));
      revealProxyAct->setIcon(QIcon(resolveIconPath("Studio/folder_open.svg")));
      QAction* clearProxyAct = proxyMenu->addAction(tt("layer_panel.menu_proxy_clear", "Clear Proxy"));
      clearProxyAct->setIcon(QIcon(resolveIconPath("Studio/delete.svg")));
      QObject::connect(proxyNoneAct, &QAction::triggered, proxyMenu,
                       [triggerSetProxyQuality](bool) { triggerSetProxyQuality(ProxyQuality::None); });
      QObject::connect(proxyQuarterAct, &QAction::triggered, proxyMenu,
                       [triggerSetProxyQuality](bool) { triggerSetProxyQuality(ProxyQuality::Quarter); });
      QObject::connect(proxyEighthAct, &QAction::triggered, proxyMenu,
                       [triggerSetProxyQuality](bool) { triggerSetProxyQuality(ProxyQuality::Eighth); });
      QObject::connect(proxyHalfAct, &QAction::triggered, proxyMenu,
                       [triggerSetProxyQuality](bool) { triggerSetProxyQuality(ProxyQuality::Half); });
      QObject::connect(proxyFullAct, &QAction::triggered, proxyMenu,
                       [triggerSetProxyQuality](bool) { triggerSetProxyQuality(ProxyQuality::Full); });
      QObject::connect(generateProxyAct, &QAction::triggered, proxyMenu,
                       [triggerGenerateProxy](bool) { triggerGenerateProxy(); });
      QObject::connect(revealProxyAct, &QAction::triggered, proxyMenu,
                       [triggerRevealProxy](bool) { triggerRevealProxy(); });
      QObject::connect(clearProxyAct, &QAction::triggered, proxyMenu,
                       [triggerClearProxy](bool) { triggerClearProxy(); });
      const auto videoLayer = ArtifactCore::dynamicPointerCast<ArtifactVideoLayer>(layer);
      const bool hasProxy = videoLayer && !videoLayer->proxyPath().trimmed().isEmpty();
      const ProxyQuality currentProxyQuality = videoLayer ? videoLayer->proxyQuality() : ProxyQuality::None;
      proxyNoneAct->setCheckable(true);
      proxyQuarterAct->setCheckable(true);
      proxyEighthAct->setCheckable(true);
      proxyHalfAct->setCheckable(true);
      proxyFullAct->setCheckable(true);
      proxyQualityGroup->addAction(proxyNoneAct);
      proxyQualityGroup->addAction(proxyQuarterAct);
      proxyQualityGroup->addAction(proxyEighthAct);
      proxyQualityGroup->addAction(proxyHalfAct);
      proxyQualityGroup->addAction(proxyFullAct);
      proxyNoneAct->setChecked(currentProxyQuality == ProxyQuality::None);
      proxyQuarterAct->setChecked(currentProxyQuality == ProxyQuality::Quarter);
      proxyEighthAct->setChecked(currentProxyQuality == ProxyQuality::Eighth);
      proxyHalfAct->setChecked(currentProxyQuality == ProxyQuality::Half);
      proxyFullAct->setChecked(currentProxyQuality == ProxyQuality::Full);
      generateProxyAct->setEnabled(!videoSourcePath().trimmed().isEmpty());
      revealProxyAct->setEnabled(hasProxy);
      clearProxyAct->setEnabled(hasProxy);
    }
    if (!variants.empty()) {
      menu.addAction(tt("layer_panel.menu_variant_pick", "Select Variant..."), [this, layer]() {
        showVariantPickerMenu(this, layer, QCursor::pos());
      });
    }
    const auto matteRefs = layer->matteReferences();
    const auto selectedLayer =
        ArtifactLayerSelectionManager::instance()
            ? ArtifactLayerSelectionManager::instance()->currentLayer()
            : ArtifactAbstractLayerPtr{};
    const bool canUseSelectedMatteSource =
        selectedLayer && selectedLayer->id() != layer->id() && comp &&
        comp->containsLayerById(selectedLayer->id());
    if (canUseSelectedMatteSource || !matteRefs.empty()) {
      QMenu *matteMenu = menu.addMenu(tt("layer_panel.menu_matte", "Track Matte"));
      if (canUseSelectedMatteSource) {
        QAction *addAction =
            matteMenu->addAction(tt("layer_panel.menu_matte_use_selected", "Use Selected Layer as Source"));
        addAction->setData(QVariantMap{{QStringLiteral("kind"), QStringLiteral("matte_add_selected")},
                                       {QStringLiteral("selectedLayerId"), selectedLayer->id().toString()}});
      }
      if (!matteRefs.empty()) {
        const QStringList typeLabels = {
            tt("layer_panel.alpha", "Alpha"),
            tt("layer_panel.luma", "Luma"),
            tt("layer_panel.inverted_alpha", "Inverted Alpha"),
            tt("layer_panel.inverted_luma", "Inverted Luma")};
        for (int matteIndex = 0; matteIndex < static_cast<int>(matteRefs.size()); ++matteIndex) {
          const auto &ref = matteRefs[matteIndex];
          QString sourceName = tt("layer_panel.menu_matte_missing", "<missing>");
          if (comp && !ref.sourceLayerId.isNil()) {
            if (auto source = comp->layerById(ref.sourceLayerId)) {
              const QString name = source->layerName().trimmed();
              sourceName = name.isEmpty() ? ref.sourceLayerId.toString() : name;
            }
          }
          QMenu *refMenu = matteMenu->addMenu(
              tt("layer_panel.menu_matte_ref", "Matte %1: %2").arg(matteIndex + 1).arg(sourceName));
          QAction *focusAction = refMenu->addAction(tt("layer_panel.focus_source", "Focus source"));
          focusAction->setData(QVariantMap{{QStringLiteral("kind"), QStringLiteral("matte_focus")},
                                           {QStringLiteral("index"), matteIndex}});

          QMenu *typeMenu = refMenu->addMenu(tt("layer_panel.set_matte_type", "Set matte type"));
          for (int typeIndex = 0; typeIndex < typeLabels.size(); ++typeIndex) {
            QAction *typeAction = typeMenu->addAction(typeLabels[typeIndex]);
            typeAction->setData(QVariantMap{{QStringLiteral("kind"), QStringLiteral("matte_type")},
                                            {QStringLiteral("index"), matteIndex},
                                            {QStringLiteral("type"), typeIndex}});
          }
        }
      }
    }
    // Composition-level transitions are authored from the two selected layers,
    // so they remain timeline metadata rather than introducing another layer.
    // The current frame is the cut center and the default span is one second.
    if (comp) {
      const auto addStackPositionEditor = [this](
          QMenu* itemMenu, const CompositionTimelineTransition& existing) {
        QAction* sourceAction = itemMenu->addAction(
            tt("layer_panel.menu_trans_sources", "Change Sources..."));
        sourceAction->setData(QVariantMap{
            {QStringLiteral("kind"), QStringLiteral("transition_sources")},
            {QStringLiteral("transitionId"), existing.id}});
        QAction* action = itemMenu->addAction(
            tt("layer_panel.menu_trans_stack_position",
               "Change Compositing Position..."));
        action->setData(QVariantMap{
            {QStringLiteral("kind"), QStringLiteral("transition_stack_position")},
            {QStringLiteral("transitionId"), existing.id}});
      };
      const auto selectedForTransition = currentLayerSelectionManager()
          ? currentLayerSelectionManager()->selectedLayersInOrder()
          : QVector<ArtifactAbstractLayerPtr>{};
      if (selectedForTransition.size() >= 2) {
        QMenu* transitionMenu = menu.addMenu(tt("layer_panel.menu_trans_add", "Add Transition"));
        const qint64 centerFrame = comp->framePosition().framePosition();
         const qint64 halfSpan = std::max<qint64>(1, static_cast<qint64>(comp->frameRate().framerate() / 2.0));
         const qint64 startFrame = std::max<qint64>(comp->frameRange().start(), centerFrame - halfSpan);
         const qint64 endFrame = std::min<qint64>(comp->frameRange().end(), centerFrame + halfSpan);
        const QString leftName = selectedForTransition[0]->layerName();
        const QString rightName = selectedForTransition[1]->layerName();
        const LayerID leftLayerId = selectedForTransition[0]->id();
        const LayerID rightLayerId = selectedForTransition[1]->id();
        const auto addTransition = [comp, leftName, rightName, leftLayerId,
                                    rightLayerId, startFrame, endFrame](
                                       const QString& kind) {
          CompositionTimelineTransition transition;
          transition.kind = kind;
          transition.leftClipName = leftName;
          transition.rightClipName = rightName;
          transition.leftLayerId = leftLayerId;
          transition.rightLayerId = rightLayerId;
        transition.range = FrameRange(timelineFramePosition(startFrame),
                                     timelineFramePosition(endFrame));
          auto after = comp->timelineTransitions();
          after.append(transition);
          pushTimelineTransitionSnapshot(
              comp, after, QStringLiteral("Add Timeline Transition"));
        };
        transitionMenu->addAction(tt("layer_panel.menu_trans_crossfade", "Crossfade (1s)"), [addTransition]() {
          addTransition(QStringLiteral("Crossfade"));
        });
        QAction* dissolveAction = transitionMenu->addAction(
            tt("layer_panel.menu_trans_dissolve", "Dissolve (1s)"));
        dissolveAction->setData(QVariantMap{
            {QStringLiteral("kind"), QStringLiteral("transition_add")},
            {QStringLiteral("transitionKind"), QStringLiteral("Dissolve")},
            {QStringLiteral("leftName"), leftName},
            {QStringLiteral("rightName"), rightName},
            {QStringLiteral("leftLayerId"), leftLayerId.toString()},
            {QStringLiteral("rightLayerId"), rightLayerId.toString()},
            {QStringLiteral("startFrame"), startFrame},
            {QStringLiteral("endFrame"), endFrame}});
        const auto existingTransitions = comp->timelineTransitions();
        if (!existingTransitions.isEmpty()) {
          transitionMenu->addSeparator();
          QMenu* manageMenu = transitionMenu->addMenu(
              tt("layer_panel.menu_trans_stack_editor", "Transition Stack"));
          for (const auto& existing : existingTransitions) {
            const auto sourceA = comp->resolveTimelineTransitionSource(existing, true);
            const auto sourceB = comp->resolveTimelineTransitionSource(existing, false);
            QMenu* itemMenu = manageMenu->addMenu(
                QStringLiteral("%1 — %2  [%3-%4]  A: %5 → B: %6")
                    .arg(existing.name)
                    .arg(existing.kind)
                     .arg(existing.range.start())
                     .arg(existing.range.end())
                     .arg(sourceA ? sourceA->layerName() : existing.leftClipName)
                     .arg(sourceB ? sourceB->layerName() : existing.rightClipName));
            QAction* editInStackAction = itemMenu->addAction(
                tt("layer_panel.menu_trans_editor_open", "Edit in Transition Stack..."));
            editInStackAction->setData(QVariantMap{
                {QStringLiteral("kind"), QStringLiteral("transition_stack_edit")},
                {QStringLiteral("transitionId"), existing.id}});
            itemMenu->addAction(
                existing.enabled ? tt("layer_panel.menu_disable", "Disable") : tt("layer_panel.menu_enable", "Enable"),
                [comp, id = existing.id, enabled = existing.enabled]() {
                  editTimelineTransition(comp, id,
                      QStringLiteral("Toggle Timeline Transition"),
                      [enabled](CompositionTimelineTransition& value) {
                        value.enabled = !enabled;
                      });
                });
            itemMenu->addAction(tt("layer_panel.menu_trans_rename", "Rename..."), [this, comp, existing]() {
              bool accepted = false;
              const QString name = QInputDialog::getText(
                  this, QStringLiteral("トランジション名"), QStringLiteral("名前"),
                  QLineEdit::Normal, existing.name, &accepted);
              if (accepted) editTimelineTransition(comp, existing.id,
                  QStringLiteral("Rename Timeline Transition"),
                  [&name](CompositionTimelineTransition& value) {
                    value.name = name.trimmed();
                  });
            });
            itemMenu->addAction(tt("layer_panel.menu_trans_kind", "Change Type..."), [this, comp, existing]() {
              const QStringList kinds = {QStringLiteral("Crossfade"),
                                         QStringLiteral("Dissolve")};
              bool accepted = false;
              const QString kind = QInputDialog::getItem(
                  this, QStringLiteral("トランジション種類"), QStringLiteral("種類"), kinds,
                  qMax(0, static_cast<int>(kinds.indexOf(existing.kind))), false, &accepted);
              if (accepted && !kind.isEmpty()) {
                editTimelineTransition(comp, existing.id,
                    QStringLiteral("Change Timeline Transition Type"),
                    [&kind](CompositionTimelineTransition& value) {
                      value.kind = kind;
                    });
              }
            });
            itemMenu->addAction(tt("layer_panel.menu_trans_easing", "Change Easing..."), [this, comp, existing]() {
              const QStringList easings = {QStringLiteral("Linear"), QStringLiteral("Ease In"),
                                           QStringLiteral("Ease Out"), QStringLiteral("Ease In-Out")};
              bool accepted = false;
              const QString easing = QInputDialog::getItem(
                  this, QStringLiteral("イージング"), QStringLiteral("カーブ"), easings,
                  qMax(0, static_cast<int>(easings.indexOf(existing.easing))), false, &accepted);
              if (accepted) editTimelineTransition(comp, existing.id,
                  QStringLiteral("Change Timeline Transition Easing"),
                  [&easing](CompositionTimelineTransition& value) {
                    value.easing = easing;
                  });
            });
            addStackPositionEditor(itemMenu, existing);
            itemMenu->addAction(tt("layer_panel.menu_trans_range", "Edit Range..."), [this, comp, existing]() {
              bool accepted = false;
              const int start = QInputDialog::getInt(
                  this, QStringLiteral("トランジション範囲"), QStringLiteral("開始フレーム"),
                 static_cast<int>(existing.range.start()), -1000000, 1000000, 1, &accepted);
              if (!accepted) return;
              const int end = QInputDialog::getInt(
                  this, QStringLiteral("トランジション範囲"), QStringLiteral("終了フレーム"),
                 static_cast<int>(existing.range.end()), start + 1, 1000000, 1, &accepted);
              if (accepted) editTimelineTransition(comp, existing.id,
                  QStringLiteral("Change Timeline Transition Range"),
                  [start, end](CompositionTimelineTransition& value) {
                    value.range = FrameRange(FramePosition(start), FramePosition(end));
                  });
            });
            itemMenu->addAction(tt("layer_panel.menu_delete", "Delete"), [comp, id = existing.id]() {
              auto after = comp->timelineTransitions();
              after.erase(std::remove_if(after.begin(), after.end(),
                  [&id](const CompositionTimelineTransition& value) {
                    return value.id == id;
                  }), after.end());
              pushTimelineTransitionSnapshot(
                  comp, after, QStringLiteral("Delete Timeline Transition"));
            });
            itemMenu->addAction(tt("layer_panel.menu_duplicate", "Duplicate"), [comp, id = existing.id]() {
              duplicateTimelineTransitionWithUndo(comp, id);
            });
          }
          manageMenu->addSeparator();
          manageMenu->addAction(tt("layer_panel.menu_delete_all", "Delete All"), [comp]() {
            pushTimelineTransitionSnapshot(
                comp, {}, QStringLiteral("Clear Timeline Transitions"));
          });
        }
      }
      if (selectedForTransition.size() < 2 && !comp->timelineTransitions().isEmpty()) {
        QMenu* manageMenu = menu.addMenu(
            tt("layer_panel.menu_trans_stack_editor", "Transition Stack"));
        for (const auto& existing : comp->timelineTransitions()) {
          const auto sourceA = comp->resolveTimelineTransitionSource(existing, true);
          const auto sourceB = comp->resolveTimelineTransitionSource(existing, false);
          QMenu* itemMenu = manageMenu->addMenu(
              QStringLiteral("%1 — %2  [%3-%4]  A: %5 → B: %6")
                  .arg(existing.name)
                  .arg(existing.kind)
                   .arg(existing.range.start())
                   .arg(existing.range.end())
                   .arg(sourceA ? sourceA->layerName() : existing.leftClipName)
                   .arg(sourceB ? sourceB->layerName() : existing.rightClipName));
          QAction* editInStackAction = itemMenu->addAction(
              tt("layer_panel.menu_trans_editor_open", "Edit in Transition Stack..."));
          editInStackAction->setData(QVariantMap{
              {QStringLiteral("kind"), QStringLiteral("transition_stack_edit")},
              {QStringLiteral("transitionId"), existing.id}});
          itemMenu->addAction(
              existing.enabled ? tt("layer_panel.menu_disable", "Disable") : tt("layer_panel.menu_enable", "Enable"),
              [comp, id = existing.id, enabled = existing.enabled]() {
                editTimelineTransition(comp, id,
                    QStringLiteral("Toggle Timeline Transition"),
                    [enabled](CompositionTimelineTransition& value) {
                      value.enabled = !enabled;
                    });
              });
          itemMenu->addAction(tt("layer_panel.menu_trans_rename", "Rename..."), [this, comp, existing]() {
            bool accepted = false;
            const QString name = QInputDialog::getText(
                this, QStringLiteral("トランジション名"), QStringLiteral("名前"),
                QLineEdit::Normal, existing.name, &accepted);
            if (accepted) editTimelineTransition(comp, existing.id,
                QStringLiteral("Rename Timeline Transition"),
                [&name](CompositionTimelineTransition& value) {
                  value.name = name.trimmed();
                });
          });
          itemMenu->addAction(tt("layer_panel.menu_trans_kind", "Change Type..."), [this, comp, existing]() {
            const QStringList kinds = {QStringLiteral("Crossfade"),
                                       QStringLiteral("Dissolve")};
            bool accepted = false;
            const QString kind = QInputDialog::getItem(
                this, QStringLiteral("トランジション種類"), QStringLiteral("種類"), kinds,
                qMax(0, static_cast<int>(kinds.indexOf(existing.kind))), false, &accepted);
            if (accepted && !kind.isEmpty()) {
              editTimelineTransition(comp, existing.id,
                  QStringLiteral("Change Timeline Transition Type"),
                  [&kind](CompositionTimelineTransition& value) {
                    value.kind = kind;
                  });
            }
          });
          itemMenu->addAction(tt("layer_panel.menu_trans_easing", "Change Easing..."), [this, comp, existing]() {
            const QStringList easings = {QStringLiteral("Linear"), QStringLiteral("Ease In"),
                                         QStringLiteral("Ease Out"), QStringLiteral("Ease In-Out")};
            bool accepted = false;
            const QString easing = QInputDialog::getItem(
                this, QStringLiteral("イージング"), QStringLiteral("カーブ"), easings,
                qMax(0, static_cast<int>(easings.indexOf(existing.easing))), false, &accepted);
            if (accepted) editTimelineTransition(comp, existing.id,
                QStringLiteral("Change Timeline Transition Easing"),
                [&easing](CompositionTimelineTransition& value) {
                  value.easing = easing;
                });
          });
          addStackPositionEditor(itemMenu, existing);
          itemMenu->addAction(tt("layer_panel.menu_trans_range", "Edit Range..."), [this, comp, existing]() {
            bool accepted = false;
            const int start = QInputDialog::getInt(
                this, QStringLiteral("トランジション範囲"), QStringLiteral("開始フレーム"),
                 static_cast<int>(existing.range.start()), -1000000, 1000000, 1, &accepted);
            if (!accepted) return;
            const int end = QInputDialog::getInt(
                this, QStringLiteral("トランジション範囲"), QStringLiteral("終了フレーム"),
                 static_cast<int>(existing.range.end()), start + 1, 1000000, 1, &accepted);
            if (accepted) editTimelineTransition(comp, existing.id,
                QStringLiteral("Change Timeline Transition Range"),
                [start, end](CompositionTimelineTransition& value) {
                  value.range = FrameRange(FramePosition(start), FramePosition(end));
                });
          });
          itemMenu->addAction(tt("layer_panel.menu_delete", "Delete"), [comp, id = existing.id]() {
            auto after = comp->timelineTransitions();
            after.erase(std::remove_if(after.begin(), after.end(),
                [&id](const CompositionTimelineTransition& value) {
                  return value.id == id;
                }), after.end());
            pushTimelineTransitionSnapshot(
                comp, after, QStringLiteral("Delete Timeline Transition"));
          });
          itemMenu->addAction(tt("layer_panel.menu_duplicate", "Duplicate"), [comp, id = existing.id]() {
            duplicateTimelineTransitionWithUndo(comp, id);
          });
        }
        manageMenu->addSeparator();
        manageMenu->addAction(tt("layer_panel.menu_delete_all", "Delete All"), [comp]() {
          pushTimelineTransitionSnapshot(
              comp, {}, QStringLiteral("Clear Timeline Transitions"));
        });
      }
    }
    QMenu* stateMenu = menu.addMenu(tt("layer_panel.menu_state", "State"));
    stateMenu->addAction(tt("layer_panel.menu_toggle_visibility", "Toggle Visibility"), [this, layer]() {
      if (!layer) return;
      auto cmd = std::make_unique<SetLayerVisibilityCommand>(
          layer, !layer->isVisible());
      bool applied = false;
      if (auto *undo = UndoManager::instance()) {
        applied = undo->push(std::move(cmd));
      } else {
        cmd->redo();
        applied = cmd->lastOperationSucceeded();
      }
      if (applied) {
        updateLayout();
      }
    });
    stateMenu->addAction(tt("layer_panel.menu_toggle_lock", "Toggle Lock"), [this, layer]() {
      if (!layer) return;
      auto cmd = std::make_unique<SetLayerLockCommand>(
          layer, !layer->isLocked());
      bool applied = false;
      if (auto *undo = UndoManager::instance()) {
        applied = undo->push(std::move(cmd));
      } else {
        cmd->redo();
        applied = cmd->lastOperationSucceeded();
      }
      if (applied) {
        updateLayout();
      }
    });
    stateMenu->addAction(tt("layer_panel.menu_toggle_solo", "Toggle Solo"), [this, layer]() {
      if (!layer) return;
      auto cmd = std::make_unique<SetLayerSoloCommand>(
          layer, !layer->isSolo());
      bool applied = false;
      if (auto *undo = UndoManager::instance()) {
        applied = undo->push(std::move(cmd));
      } else {
        cmd->redo();
        applied = cmd->lastOperationSucceeded();
      }
      if (applied) {
        updateLayout();
      }
    });
    stateMenu->addAction(tt("layer_panel.menu_toggle_shy", "Toggle Shy"), [this, layer]() {
      if (!layer) return;
      auto cmd = std::make_unique<SetLayerShyCommand>(
          layer, !layer->isShy());
      bool applied = false;
      if (auto *undo = UndoManager::instance()) {
        applied = undo->push(std::move(cmd));
      } else {
        cmd->redo();
        applied = cmd->lastOperationSucceeded();
      }
      if (applied) {
        updateLayout();
      }
    });
    stateMenu->addSeparator();
    stateMenu->addAction(tt("layer_panel.menu_smart_solo", "Smart Solo"), [this, layer]() {
      if (!layer) {
        return;
      }
      if (auto* svc = ArtifactProjectService::instance()) {
        svc->smartSoloOnlyLayerInCurrentComposition(layer->id());
        updateLayout();
      }
    });

    QMenu* dynamicsMenu = menu.addMenu(tt("layer_panel.menu_dynamics", "Motion Dynamics"));
    const auto applyDynamicsPreset = [this, layer](const QString& label,
                                               bool enabled,
                                               int mode,
                                               double stiffness,
                                               double damping,
                                               double mass,
                                               double lagTau,
                                               bool clampOvershoot,
                                               double overshootLimit) {
      if (!layer) {
        return;
      }
      const QVector<QPair<QString, QVariant>> values = {
          {QStringLiteral("motion.enabled"), QVariant(enabled)},
          {QStringLiteral("motion.mode"), QVariant(mode)},
          {QStringLiteral("motion.stiffness"), QVariant(stiffness)},
          {QStringLiteral("motion.damping"), QVariant(damping)},
          {QStringLiteral("motion.mass"), QVariant(mass)},
          {QStringLiteral("motion.lagTau"), QVariant(lagTau)},
          {QStringLiteral("motion.clampOvershoot"), QVariant(clampOvershoot)},
          {QStringLiteral("motion.overshootLimit"), QVariant(overshootLimit)}};
      auto macro = std::make_unique<MacroUndoCommand>(label);
      for (const auto& [path, value] : values) {
        const auto property = layer->getProperty(path);
        if (!property) {
          return;
        }
        const QVariant beforeValue = property->getValue();
        QVariant afterValue = value;
        if (beforeValue.isValid() &&
            afterValue.metaType() != beforeValue.metaType() &&
            !afterValue.convert(beforeValue.metaType())) {
          return;
        }
        macro->addChild(std::make_unique<SetLayerPropertyValueCommand>(
            layer, path, beforeValue, afterValue, label));
      }
      bool applied = false;
      if (auto* undo = UndoManager::instance()) {
        applied = undo->push(std::move(macro));
      } else {
        macro->redo();
        applied = macro->lastOperationSucceeded();
      }
      if (applied) {
        updateLayout();
      }
    };
    dynamicsMenu->addAction(tt("layer_panel.menu_dyn_smooth", "Smooth"), [applyDynamicsPreset]() {
      applyDynamicsPreset(QStringLiteral("Motion Dynamics: Smooth"),
                          true, 1,
                          70.0, 20.0, 1.0, 0.12, true, 0.15);
    });
    dynamicsMenu->addAction(tt("layer_panel.menu_dyn_bouncy", "Bouncy"), [applyDynamicsPreset]() {
      applyDynamicsPreset(QStringLiteral("Motion Dynamics: Bouncy"),
                          true, 1,
                          95.0, 7.0, 1.0, 0.08, false, 0.5);
    });
    dynamicsMenu->addAction(tt("layer_panel.menu_dyn_heavy", "Heavy"), [applyDynamicsPreset]() {
      applyDynamicsPreset(QStringLiteral("Motion Dynamics: Heavy"),
                          true, 1,
                          120.0, 32.0, 2.5, 0.2, true, 0.1);
    });
    dynamicsMenu->addAction(tt("layer_panel.menu_dyn_floaty", "Floaty"), [applyDynamicsPreset]() {
      applyDynamicsPreset(QStringLiteral("Motion Dynamics: Floaty"),
                          true, 1,
                          35.0, 8.0, 1.4, 0.28, false, 0.6);
    });
    dynamicsMenu->addAction(tt("layer_panel.menu_dyn_rigid", "Rigid"), [applyDynamicsPreset]() {
      applyDynamicsPreset(QStringLiteral("Motion Dynamics: Rigid"),
                          true, 1,
                          220.0, 55.0, 0.8, 0.04, true, 0.05);
    });
    dynamicsMenu->addSeparator();
    dynamicsMenu->addAction(tt("layer_panel.menu_dyn_reset", "Reset"), [applyDynamicsPreset]() {
      applyDynamicsPreset(QStringLiteral("Reset Motion Dynamics"),
                          false, 0,
                          80.0, 16.0, 1.0, 0.1, false, 0.3);
    });

    menu.addSeparator();
    // カラーラベル
    {
      QMenu* colorMenu = menu.addMenu(tt("layer_panel.menu_label_color", "Label Color"));
      struct LabelColorEntry { const char* key; const char* fallback; QColor color; };
      static const LabelColorEntry kLabelColors[] = {
        {"layer_panel.menu_color_none",    "None",    QColor()},
        {"layer_panel.menu_color_red",     "Red",     QColor(231, 76, 60)},
        {"layer_panel.menu_color_orange",  "Orange",  QColor(230, 126, 34)},
        {"layer_panel.menu_color_yellow",  "Yellow",  QColor(241, 196, 15)},
        {"layer_panel.menu_color_green",   "Green",   QColor(46, 204, 113)},
        {"layer_panel.menu_color_cyan",    "Cyan",    QColor(26, 188, 156)},
        {"layer_panel.menu_color_blue",    "Blue",    QColor(52, 152, 219)},
        {"layer_panel.menu_color_magenta", "Magenta", QColor(155, 89, 182)}
      };
      const int currentColor = layer->labelColorIndex();
      for (int ci = 0; ci < 8; ++ci) {
        QAction* ca = colorMenu->addAction(
            tt(kLabelColors[ci].key, kLabelColors[ci].fallback), [this, layer, ci]() {
          if (!layer) return;
          auto command = std::make_unique<SetLayerLabelColorCommand>(
              layer, layer->labelColorIndex(), ci);
          bool applied = false;
          if (auto* undo = UndoManager::instance()) {
            applied = undo->push(std::move(command));
          } else {
            command->redo();
            applied = command->lastOperationSucceeded();
          }
          if (applied) update();
        });
        if (!kLabelColors[ci].color.isValid()) {
          ca->setIcon(QIcon());
        } else {
          QPixmap cp(12, 12);
          cp.fill(kLabelColors[ci].color);
          ca->setIcon(QIcon(cp));
        }
        if (ci == currentColor) {
          ca->setCheckable(true);
          ca->setChecked(true);
        }
      }
    }

    // 全レイヤー表示/ロック一括切替と一括グループ操作
    {
      QMenu* batchAllMenu = menu.addMenu(tt("layer_panel.menu_all_ops", "All Layer Operations"));
      const auto applyAllVisibility = [this](bool visible) {
        auto comp = safeCompositionLookup(impl_->compositionId);
        if (!comp) return;
        auto macro = std::make_unique<MacroUndoCommand>(
            visible ? QStringLiteral("Show All Layers")
                    : QStringLiteral("Hide All Layers"));
        for (const auto& l : comp->allLayer()) {
          if (l) {
            macro->addChild(std::make_unique<SetLayerVisibilityCommand>(l, visible));
          }
        }
        if (comp->allLayer().isEmpty()) return;
        bool applied = false;
        if (auto* undo = UndoManager::instance()) {
          applied = undo->push(std::move(macro));
        } else {
          macro->redo();
          applied = macro->lastOperationSucceeded();
        }
        if (applied) updateLayout();
      };
      batchAllMenu->addAction(tt("layer_panel.menu_show_all", "Show All"), [applyAllVisibility]() {
        applyAllVisibility(true);
      });
      batchAllMenu->addAction(tt("layer_panel.menu_hide_all", "Hide All"), [applyAllVisibility]() {
        applyAllVisibility(false);
      });
      batchAllMenu->addSeparator();
      const auto applyAllLock = [this](bool locked) {
        auto comp = safeCompositionLookup(impl_->compositionId);
        if (!comp) return;
        auto macro = std::make_unique<MacroUndoCommand>(
            locked ? QStringLiteral("Lock All Layers")
                   : QStringLiteral("Unlock All Layers"));
        for (const auto& l : comp->allLayer()) {
          if (l) {
            macro->addChild(std::make_unique<SetLayerLockCommand>(l, locked));
          }
        }
        if (comp->allLayer().isEmpty()) return;
        bool applied = false;
        if (auto* undo = UndoManager::instance()) {
          applied = undo->push(std::move(macro));
        } else {
          macro->redo();
          applied = macro->lastOperationSucceeded();
        }
        if (applied) updateLayout();
      };
      batchAllMenu->addAction(tt("layer_panel.menu_lock_all", "Lock All"), [applyAllLock]() {
        applyAllLock(true);
      });
      batchAllMenu->addAction(tt("layer_panel.menu_unlock_all", "Unlock All"), [applyAllLock]() {
        applyAllLock(false);
      });
      batchAllMenu->addSeparator();
       batchAllMenu->addAction(tt("layer_panel.menu_collapse_groups", "Collapse All Groups"), [this]() {
        auto comp = safeCompositionLookup(impl_->compositionId);
        if (!comp) return;
        for (const auto& l : comp->allLayer()) {
          if (l && comp->isGroupLayerResolved(l)) {
            const QString idStr = l->id().toString();
            impl_->expandedByLayerId[idStr] = false;
          }
        }
        updateLayout();
      });
      batchAllMenu->addAction(tt("layer_panel.menu_expand_groups", "Expand All Groups"), [this]() {
        auto comp = safeCompositionLookup(impl_->compositionId);
        if (!comp) return;
        for (const auto& l : comp->allLayer()) {
          if (l && comp->isGroupLayerResolved(l)) {
            const QString idStr = l->id().toString();
            impl_->expandedByLayerId[idStr] = true;
          }
        }
        updateLayout();
      });
    }

    menu.addSeparator();
    // M: カラム表示切替
    {
      QMenu* colMenu = menu.addMenu(tt("layer_panel.menu_columns", "Columns"));
      // Index 5 is the Pick Whip (parent link) column. Keep all six entries
      // in sync with kLayerPropertyColumnCount.
      static const char* kColKeys[] = {
          "layer_panel.menu_col_visible",  "layer_panel.menu_col_lock",
          "layer_panel.menu_col_solo",     "layer_panel.menu_col_audio",
          "layer_panel.menu_col_shy",      "layer_panel.menu_col_pickwhip"};
      static const char* kColFallbacks[] = {
          "Visibility", "Lock", "Solo", "Audio", "Shy", "Parent Link"};
      for (int ci = 0; ci < kLayerPropertyColumnCount; ++ci) {
        QAction* ca = colMenu->addAction(tt(kColKeys[ci], kColFallbacks[ci]), [this, ci]() {
          impl_->columnVisible_[ci] = !impl_->columnVisible_[ci];
          updateLayout();
        });
        ca->setCheckable(true);
        ca->setChecked(impl_->columnVisible_[ci]);
      }
    }

    // H: マスクありのみ表示トグル
    auto* maskFilterAction = menu.addAction(tt("layer_panel.menu_mask_filter", "Show Only Layers with Masks"), [this]() {
      impl_->maskFilterEnabled_ = !impl_->maskFilterEnabled_;
      updateLayout();
    });
    maskFilterAction->setCheckable(true);
    maskFilterAction->setChecked(impl_->maskFilterEnabled_);

    // O: プロパティをクリップボードにコピー
    if (layer) {
      QMenu* copyMenu = menu.addMenu(tt("layer_panel.menu_copy_props", "Copy Properties"));
      copyMenu->addAction(QStringLiteral("JSON"), [this, layer]() {
        QJsonObject obj;
        obj[QStringLiteral("name")] = layer->layerName();
        obj[QStringLiteral("id")] = layer->id().toString();
        obj[QStringLiteral("type")] = describeLayerType(layer);
        obj[QStringLiteral("visible")] = layer->isVisible();
        obj[QStringLiteral("locked")] = layer->isLocked();
        obj[QStringLiteral("solo")] = layer->isSolo();
        obj[QStringLiteral("labelColor")] = layer->labelColorIndex();
        obj[QStringLiteral("opacity")] = layer->opacity();
        QApplication::clipboard()->setText(
          QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Indented)));
      });
      copyMenu->addAction(QStringLiteral("CSV"), [this, layer]() {
        QString csv = QStringLiteral("name,id,type,visible,locked,solo,labelColor,opacity\n");
        csv += QStringLiteral("\"%1\",\"%2\",\"%3\",%4,%5,%6,%7,%8\n")
                 .arg(layer->layerName(), layer->id().toString(),
                      describeLayerType(layer))
                 .arg(layer->isVisible())
                 .arg(layer->isLocked())
                 .arg(layer->isSolo())
                 .arg(layer->labelColorIndex())
                 .arg(layer->opacity());
        QApplication::clipboard()->setText(csv);
      });
    }

    // U: 新規レイヤー即作成
    {
      QMenu* newSubMenu = menu.addMenu(tt("layer_panel.menu_new", "New"));
      newSubMenu->addAction(tt("layer_panel.menu_new_null", "Null"), [this]() {
        if (auto* svc = ArtifactProjectService::instance()) {
          ArtifactLayerInitParams params(QStringLiteral("Null Layer"), LayerType::Null);
          svc->addLayerToCurrentComposition(params, true, false);
          updateLayout();
        }
      });
      newSubMenu->addAction(tt("layer_panel.menu_new_solid", "Solid"), [this]() {
        if (auto* svc = ArtifactProjectService::instance()) {
          ArtifactLayerInitParams params(QStringLiteral("Solid"), LayerType::Solid);
          svc->addLayerToCurrentComposition(params, true, false);
          updateLayout();
        }
      });
      newSubMenu->addAction(tt("layer_panel.menu_new_text", "Text"), [this]() {
        if (auto* svc = ArtifactProjectService::instance()) {
          ArtifactLayerInitParams params(QStringLiteral("Text"), LayerType::Text);
          svc->addLayerToCurrentComposition(params, true, false);
          updateLayout();
        }
      });
      newSubMenu->addAction(tt("layer_panel.menu_new_group", "Empty Group"), [this]() {
        if (auto* svc = ArtifactProjectService::instance()) {
          ArtifactLayerInitParams params(QStringLiteral("Group"), LayerType::Group);
          svc->addLayerToCurrentComposition(params, true, false);
          updateLayout();
        }
      });
      newSubMenu->addAction(tt("layer_panel.menu_new_mux", "Multiplexer Group"), [this]() {
        if (auto* svc = ArtifactProjectService::instance()) {
          ArtifactLayerInitParams params(QStringLiteral("Multiplexer Group"), LayerType::Group);
          svc->addLayerToCurrentComposition(params, true, false);
          if (auto* selection = ArtifactLayerSelectionManager::instance()) {
            if (auto created = selection->currentLayer()) {
              if (auto* group = dynamic_cast<ArtifactGroupLayer*>(created.get())) {
                group->setOutputMode(GroupOutputMode::Single);
              }
            }
          }
          updateLayout();
        }
      });
    }

    // V: テンプレート保存
    if (layer) {
      menu.addAction(tt("layer_panel.menu_tpl_save", "Save as Template"), [this, layer]() {
        QJsonObject tmpl;
        tmpl[QStringLiteral("name")] = layer->layerName();
        tmpl[QStringLiteral("type")] = describeLayerType(layer);
        tmpl[QStringLiteral("visible")] = layer->isVisible();
        tmpl[QStringLiteral("locked")] = layer->isLocked();
        tmpl[QStringLiteral("solo")] = layer->isSolo();
        tmpl[QStringLiteral("labelColor")] = layer->labelColorIndex();
        tmpl[QStringLiteral("opacity")] = layer->opacity();
        impl_->layerTemplate_ = tmpl;
      });
      if (!impl_->layerTemplate_.isEmpty()) {
        menu.addAction(tt("layer_panel.menu_tpl_create", "Create from Template"), [this]() {
          const QString typeName = impl_->layerTemplate_.value(QStringLiteral("type")).toString();
          LayerType lt = LayerType::Null;
          if (typeName == "Null") lt = LayerType::Null;
          else if (typeName == "Solid") lt = LayerType::Solid;
          else if (typeName == "Text") lt = LayerType::Text;
          else if (typeName == "Group") lt = LayerType::Group;
          ArtifactLayerInitParams params(
            impl_->layerTemplate_.value(QStringLiteral("name")).toString(), lt);
          if (auto* svc = ArtifactProjectService::instance()) {
            svc->addLayerToCurrentComposition(params, true, false);
            updateLayout();
          }
        });
      }
    }

    // T: 整理メニュー
    {
      QMenu* cleanMenu = menu.addMenu(tt("layer_panel.menu_cleanup", "Cleanup"));
      cleanMenu->addAction(tt("layer_panel.menu_cleanup_unused", "Delete Unused Layers"), [this]() {
        auto comp = safeCompositionLookup(impl_->compositionId);
        if (!comp) return;
        auto* svc = ArtifactProjectService::instance();
        if (!svc) return;
        QVector<LayerID> toRemove;
        for (const auto& l : comp->allLayer()) {
          if (!l) continue;
          if (auto video = ArtifactCore::dynamicPointerCast<ArtifactVideoLayer>(l)) {
            if (video->sourcePath().trimmed().isEmpty()) toRemove.push_back(l->id());
          } else if (auto img = ArtifactCore::dynamicPointerCast<ArtifactImageLayer>(l)) {
            if (img->sourcePath().trimmed().isEmpty()) toRemove.push_back(l->id());
          }
        }
        for (const auto& id : toRemove) {
          svc->removeLayerFromComposition(comp->id(), id);
        }
        if (!toRemove.isEmpty()) updateLayout();
      });
      cleanMenu->addAction(tt("layer_panel.menu_cleanup_masks", "Delete Empty Masks"), [this]() {
        auto comp = safeCompositionLookup(impl_->compositionId);
        if (!comp) return;
        for (const auto& l : comp->allLayer()) {
          if (!l) continue;
          for (int mi = l->maskCount() - 1; mi >= 0; --mi) {
            if (l->mask(mi).maskPathCount() == 0) l->removeMask(mi);
          }
        }
        updateLayout();
      });
    }

    // ブレンドモードお気に入り管理
    {
      QMenu* bfMenu = menu.addMenu(tt("layer_panel.menu_blend_fav", "Blend Mode Favorites"));
      for (std::size_t bi = 0; bi < blendModeCount; ++bi) {
        const auto mode = static_cast<BlendMode>(bi);
        QAction* bfa = bfMenu->addAction(blendModeDisplayName(mode), [this, bi]() {
          if (impl_->blendModeFavorites.contains(static_cast<int>(bi))) {
            impl_->blendModeFavorites.remove(static_cast<int>(bi));
          } else {
            impl_->blendModeFavorites.insert(static_cast<int>(bi));
          }
        });
        bfa->setCheckable(true);
        bfa->setChecked(impl_->blendModeFavorites.contains(static_cast<int>(bi)));
      }
    }

    menu.addSeparator();
    QMenu* selectedLayerMenu = menu.addMenu(tt("layer_panel.menu_selected", "Selected Layers"));
    selectedLayerMenu->setIcon(QIcon(resolveIconPath("Studio/layermenu_select_all.svg")));
    buildSelectedLayerMenu(selectedLayerMenu, layer, triggerOpenInspector, triggerOpenProperties,
                           triggerSelectedVisibility, triggerSelectedLock, triggerSelectedSolo,
                           triggerSelectedShy, triggerSelectParent, triggerClearParent,
                           triggerRenameLayer, triggerDuplicateLayer, triggerDeleteLayer,
                           triggerPrecomposeSelectedLayers);

    if (selectedIds.size() > 1) {
      QMenu* selectedBatchMenu = addIconMenu(selectedLayerMenu, tt("layer_panel.menu_batch", "Batch Operations"), QStringLiteral("Studio/layermenu_group.svg"));
      addIconAction(selectedBatchMenu, tt("layer_panel.menu_duplicate", "Duplicate"), QStringLiteral("Studio/layermenu_content_copy.svg"), [triggerDuplicateSelectedLayers]() {
        triggerDuplicateSelectedLayers();
      });
      addIconAction(selectedBatchMenu, tt("layer_panel.menu_group_layers", "Group..."), QStringLiteral("Studio/layermenu_group.svg"), [triggerGroupSelectedLayers]() {
        triggerGroupSelectedLayers();
      });
      selectedBatchMenu->addSeparator();
      addIconAction(selectedBatchMenu, tt("layer_panel.menu_show", "Show"), QStringLiteral("Studio/timeline_visibility.svg"), [triggerSelectedVisibility]() {
        triggerSelectedVisibility(true);
      });
      addIconAction(selectedBatchMenu, tt("layer_panel.menu_hide", "Hide"), QStringLiteral("Studio/visibility_off.svg"), [triggerSelectedVisibility]() {
        triggerSelectedVisibility(false);
      });
      addIconAction(selectedBatchMenu, tt("layer_panel.menu_lock", "Lock"), QStringLiteral("Studio/timeline_lock.svg"), [triggerSelectedLock]() {
        triggerSelectedLock(true);
      });
      addIconAction(selectedBatchMenu, tt("layer_panel.menu_unlock", "Unlock"), QStringLiteral("Studio/lock_open.svg"), [triggerSelectedLock]() {
        triggerSelectedLock(false);
      });
      addIconAction(selectedBatchMenu, tt("layer_panel.menu_solo", "Solo"), QStringLiteral("Studio/timeline_solo.svg"), [triggerSelectedSolo]() {
        triggerSelectedSolo(true);
      });
      addIconAction(selectedBatchMenu, tt("layer_panel.menu_unsolo", "Unsolo"), QStringLiteral("Studio/timeline_solo.svg"), [triggerSelectedSolo]() {
        triggerSelectedSolo(false);
      });
      addIconAction(selectedBatchMenu, tt("layer_panel.menu_shy", "Shy"), QStringLiteral("Studio/timeline_shy.svg"), [triggerSelectedShy]() {
        triggerSelectedShy(true);
      });
      addIconAction(selectedBatchMenu, tt("layer_panel.menu_unshy", "Unshy"), QStringLiteral("Studio/timeline_switch_shy.svg"), [triggerSelectedShy]() {
        triggerSelectedShy(false);
      });
    }

    QMenu* selectionStateMenu = addIconMenu(selectedLayerMenu, tt("layer_panel.menu_selection", "Selection"), QStringLiteral("Studio/editmenu_select_all.svg"));
    addIconAction(selectionStateMenu, tt("layer_panel.menu_select_all", "Select All"), QStringLiteral("Studio/editmenu_select_all.svg"), [this]() {
      auto comp = safeCompositionLookup(impl_->compositionId);
      if (!comp) {
        return;
      }
      QVector<LayerID> allIds;
      allIds.reserve(comp->allLayer().size());
      for (const auto& l : comp->allLayer()) {
        if (l) {
          allIds.push_back(l->id());
        }
      }
      replaceSelectionWithIds(comp, allIds);
    });
    addIconAction(selectionStateMenu, tt("layer_panel.menu_select_invert", "Invert Selection"), QStringLiteral("Studio/editmenu_select_invert.svg"), [this, selectedIds]() {
      auto comp = safeCompositionLookup(impl_->compositionId);
      if (!comp) {
        return;
      }
      QSet<LayerID> selectedSet;
      for (const auto& id : selectedIds) {
        selectedSet.insert(id);
      }
      QVector<LayerID> inverted;
      for (const auto& l : comp->allLayer()) {
        if (l && !selectedSet.contains(l->id())) {
          inverted.push_back(l->id());
        }
      }
      replaceSelectionWithIds(comp, inverted);
    });
    addIconAction(selectionStateMenu, tt("layer_panel.menu_select_none", "Deselect All"), QStringLiteral("Studio/editmenu_select_none.svg"), [this]() {
      replaceSelectionWithIds(safeCompositionLookup(impl_->compositionId), {});
    });
    selectedLayerMenu->addSeparator();
    QMenu* selectPatternMenu = addIconMenu(selectedLayerMenu, tt("layer_panel.menu_select_helpers", "Selection Helpers"), QStringLiteral("Studio/timemenu_step_forward.svg"));
    addIconAction(selectPatternMenu, tt("layer_panel.menu_every_2nd", "Every 2nd"), QStringLiteral("Studio/timemenu_step_forward.svg"), [this, selectedVisibleIds]() {
      replaceSelectionWithIds(safeCompositionLookup(impl_->compositionId),
                              layerIdsWithStride(selectedVisibleIds, 2, 0));
    });
    addIconAction(selectPatternMenu, tt("layer_panel.menu_every_3rd", "Every 3rd"), QStringLiteral("Studio/timemenu_step_backward.svg"), [this, selectedVisibleIds]() {
      replaceSelectionWithIds(safeCompositionLookup(impl_->compositionId),
                              layerIdsWithStride(selectedVisibleIds, 3, 0));
    });
    selectPatternMenu->addSeparator();
    addIconAction(selectPatternMenu, tt("layer_panel.menu_even", "Even"), QStringLiteral("Studio/viewmenu_grid_on.svg"), [this, selectedVisibleIds]() {
      replaceSelectionWithIds(safeCompositionLookup(impl_->compositionId),
                              layerIdsWithStride(selectedVisibleIds, 2, 1));
    });
    addIconAction(selectPatternMenu, tt("layer_panel.menu_odd", "Odd"), QStringLiteral("Studio/viewmenu_grid_view.svg"), [this, selectedVisibleIds]() {
      replaceSelectionWithIds(safeCompositionLookup(impl_->compositionId),
                              layerIdsWithStride(selectedVisibleIds, 2, 0));
    });
    selectPatternMenu->addSeparator();
    addIconAction(selectPatternMenu, tt("layer_panel.menu_same_name", "Same Name Only"), QStringLiteral("Studio/layermenu_content_copy.svg"), [this, selectedIds]() {
      auto comp = safeCompositionLookup(impl_->compositionId);
      replaceSelectionWithIds(comp, layerIdsWithSameName(comp, selectedIds));
    });
    addIconAction(selectPatternMenu, tt("layer_panel.menu_same_type", "Same Type Only"), QStringLiteral("Studio/select_same_type.svg"), [this, selectedVisibleIds]() {
      auto comp = safeCompositionLookup(impl_->compositionId);
      if (!comp || selectedVisibleIds.isEmpty()) return;
      const auto kind = layerIconKindForLayer(comp->layerById(selectedVisibleIds.first()));
      QVector<LayerID> matching;
      for (const auto& l : comp->allLayer()) {
        if (l && layerIconKindForLayer(l) == kind) {
          matching.push_back(l->id());
        }
      }
      replaceSelectionWithIds(comp, matching);
    });
    QAction *chosenAction = menu.exec(event->globalPos());
    if (chosenAction) {
      const QVariantMap data = chosenAction->data().toMap();
      const QString kind = data.value(QStringLiteral("kind")).toString();
      if (kind == QStringLiteral("transition_add")) {
        if (!comp) return;
        CompositionTimelineTransition transition;
        transition.kind = data.value(QStringLiteral("transitionKind")).toString();
        transition.leftClipName = data.value(QStringLiteral("leftName")).toString();
        transition.rightClipName = data.value(QStringLiteral("rightName")).toString();
        transition.leftLayerId = LayerID(data.value(QStringLiteral("leftLayerId")).toString());
        transition.rightLayerId = LayerID(data.value(QStringLiteral("rightLayerId")).toString());
        transition.range = FrameRange(
            timelineFramePosition(
                data.value(QStringLiteral("startFrame")).toLongLong()),
            timelineFramePosition(
                data.value(QStringLiteral("endFrame")).toLongLong()));
        auto after = comp->timelineTransitions();
        after.append(transition);
        pushTimelineTransitionSnapshot(
            comp, after, QStringLiteral("Add Timeline Transition"));
        return;
      }
      if (kind == QStringLiteral("transition_stack_edit")) {
        if (!comp) return;
        const QString transitionId =
            data.value(QStringLiteral("transitionId")).toString();
        const auto existing = comp->timelineTransitionById(transitionId);
        if (existing) showTimelineTransitionEditor(this, comp, *existing);
        return;
      }
      if (kind == QStringLiteral("transition_sources")) {
        if (!comp) return;
        const QString transitionId =
            data.value(QStringLiteral("transitionId")).toString();
        const auto existing = comp->timelineTransitionById(transitionId);
        if (!existing) return;
        const auto layers = comp->allLayer();
        QStringList choices;
        QVector<LayerID> choiceLayerIds;
        choices.reserve(layers.size());
        choiceLayerIds.reserve(layers.size());
        int currentLeftIndex = -1;
        int currentRightIndex = -1;
        const auto currentLeft =
            comp->resolveTimelineTransitionSource(*existing, true);
        const auto currentRight =
            comp->resolveTimelineTransitionSource(*existing, false);
        for (const auto& candidate : layers) {
          if (!candidate) continue;
          const int choiceIndex = choices.size();
          choices.push_back(QStringLiteral("%1  [%2]")
                                .arg(candidate->layerName(),
                                     candidate->id().toString().left(8)));
          choiceLayerIds.push_back(candidate->id());
          if (currentLeft && candidate->id() == currentLeft->id()) {
            currentLeftIndex = choiceIndex;
          }
          if (currentRight && candidate->id() == currentRight->id()) {
            currentRightIndex = choiceIndex;
          }
        }
        if (choices.size() < 2) return;
        bool accepted = false;
        const QString selectedLeft = QInputDialog::getItem(
            this,
            tt("layer_panel.menu_trans_sources_title", "Transition Sources"),
            tt("layer_panel.menu_trans_source_a", "Source A"), choices,
            std::max(0, currentLeftIndex), false, &accepted);
        if (!accepted) return;
        const int leftIndex = choices.indexOf(selectedLeft);
        if (leftIndex < 0) return;
        const QString selectedRight = QInputDialog::getItem(
            this,
            tt("layer_panel.menu_trans_sources_title", "Transition Sources"),
            tt("layer_panel.menu_trans_source_b", "Source B"), choices,
            std::max(0, currentRightIndex), false, &accepted);
        if (!accepted) return;
        const int rightIndex = choices.indexOf(selectedRight);
        if (rightIndex < 0 || leftIndex == rightIndex) return;
        const LayerID leftLayerId = choiceLayerIds.at(leftIndex);
        const LayerID rightLayerId = choiceLayerIds.at(rightIndex);
        const auto leftLayer = comp->layerById(leftLayerId);
        const auto rightLayer = comp->layerById(rightLayerId);
        if (!leftLayer || !rightLayer) return;
        const QString leftLayerName = leftLayer->layerName();
        const QString rightLayerName = rightLayer->layerName();
        editTimelineTransition(comp, transitionId,
            QStringLiteral("Change Timeline Transition Sources"),
            [leftLayerId, rightLayerId, leftLayerName, rightLayerName](
                CompositionTimelineTransition& value) {
              value.leftLayerId = leftLayerId;
              value.rightLayerId = rightLayerId;
              value.leftClipName = leftLayerName;
              value.rightClipName = rightLayerName;
            });
        return;
      }
      if (kind == QStringLiteral("transition_stack_position")) {
        if (!comp) return;
        const QString transitionId =
            data.value(QStringLiteral("transitionId")).toString();
        const auto existing = comp->timelineTransitionById(transitionId);
        if (!existing) return;
        const int maximumPosition = std::max(
            0, static_cast<int>(comp->allLayer().size()) - 1);
        bool accepted = false;
        const int position = QInputDialog::getInt(
            this,
            tt("layer_panel.menu_trans_stack_position_title", "Transition Stack"),
            tt("layer_panel.menu_trans_stack_position_prompt",
               "Layer position (-1 uses source A position)"),
            std::clamp(existing->stackPosition, -1, maximumPosition),
            -1, maximumPosition, 1, &accepted);
        if (accepted) {
          editTimelineTransition(comp, transitionId,
              QStringLiteral("Change Timeline Transition Stack Position"),
              [position](CompositionTimelineTransition& value) {
                value.stackPosition = position;
              });
        }
        return;
      }
      if (kind == QStringLiteral("material_preset_browser")) {
        const QStringList presetNames = {
            QStringLiteral("Matte"), QStringLiteral("Metal"),
            QStringLiteral("Plastic"), QStringLiteral("Glass")};
        const QVector<ArtifactCore::MaterialPresetKind> presetKinds = {
            ArtifactCore::MaterialPresetKind::Matte,
            ArtifactCore::MaterialPresetKind::Metal,
            ArtifactCore::MaterialPresetKind::Plastic,
            ArtifactCore::MaterialPresetKind::Glass};
        QStringList presetChoices;
        for (int i = 0; i < presetKinds.size(); ++i) {
          const auto preset =
              ArtifactCore::Material::makeStudioPreset(presetKinds.at(i));
          presetChoices.append(
              QStringLiteral("%1 — Roughness %2%, Metallic %3%, Transmission %4%, IOR %5")
                  .arg(presetNames.at(i))
                  .arg(qRound(preset.roughness() * 100.0f))
                  .arg(qRound(preset.metallic() * 100.0f))
                  .arg(qRound(preset.transmission() * 100.0f))
                  .arg(preset.ior(), 0, 'f', 2));
        }
        bool accepted = false;
        const QString selectedPreset = QInputDialog::getItem(
            this, tt("layer_panel.material_preset_browser_title", "3D Material Presets"),
            tt("layer_panel.material_preset_browser_prompt",
               "Choose a preset. Values come from the shared Studio preset definition."),
            presetChoices, 0, false, &accepted);
        if (!accepted) return;
        const int presetIndex = presetChoices.indexOf(selectedPreset);
        if (!layer || presetIndex < 0 || presetIndex >= presetKinds.size()) return;
        const auto preset = ArtifactCore::Material::makeStudioPreset(
            presetKinds.at(presetIndex));
        if (!applyLayerPropertyValues(
                layer, QStringLiteral("Apply 3D Material Preset"),
                {{QStringLiteral("material.base.color"), preset.baseColor()},
                 {QStringLiteral("material.metallic"), preset.metallic()},
                 {QStringLiteral("material.roughness"), preset.roughness()},
                 {QStringLiteral("material.specular"), preset.specular()},
                 {QStringLiteral("material.transmission"), preset.transmission()},
                 {QStringLiteral("material.ior"), preset.ior()}})) {
          return;
        }
        if (auto current = safeCompositionLookup(impl_->compositionId)) {
          ArtifactCore::globalEventBus().publish<LayerChangedEvent>(
              LayerChangedEvent{current->id().toString(), layer->id().toString(),
                                LayerChangedEvent::ChangeType::Modified});
        }
        updateLayout();
        return;
      }
      bool matteIndexOk = false;
      const int matteIndex = data.value(QStringLiteral("index")).toInt(&matteIndexOk);
      if (!matteIndexOk) {
        return;
      }
      if (kind == QStringLiteral("matte_add_selected")) {
        const auto selectedLayerId =
            LayerID(data.value(QStringLiteral("selectedLayerId")).toString());
        if (selectedLayerId.isNil()) {
          return;
        }
        if (!comp || matteDropWouldCreateCycle(comp, layer, selectedLayerId)) {
          return;
        }
        auto beforeRefs = matteRefs;
        auto afterRefs = beforeRefs;
        afterRefs.push_back(makeDefaultMatteReference(selectedLayerId));
        auto cmd = std::make_unique<ChangeLayerMatteReferencesCommand>(layer,
                                                          std::move(beforeRefs),
                                                          std::move(afterRefs));
        bool applied = false;
        if (auto *undo = UndoManager::instance()) {
          applied = undo->push(std::move(cmd));
        } else {
          cmd->redo();
          applied = cmd->lastOperationSucceeded();
        }
        if (applied) {
          updateLayout();
        }
      } else if (kind == QStringLiteral("matte_focus")) {
        if (matteIndex >= 0 && matteIndex < static_cast<int>(matteRefs.size())) {
          const auto &ref = matteRefs[matteIndex];
          if (!ref.sourceLayerId.isNil()) {
            if (auto *svc = ArtifactProjectService::instance()) {
              svc->selectLayer(ref.sourceLayerId);
            }
          }
        }
      } else if (kind == QStringLiteral("matte_type")) {
        bool matteTypeOk = false;
        const int matteTypeIndex = data.value(QStringLiteral("type")).toInt(&matteTypeOk);
        if (!matteTypeOk) {
          return;
        }
        if (comp && matteIndex >= 0 && matteIndex < static_cast<int>(matteRefs.size()) &&
            matteTypeIndex >= 0 && matteTypeIndex <= static_cast<int>(MatteType::InverseLuma)) {
          if (applyMatteTypeToLayer(comp, layer, matteIndex,
                                    static_cast<MatteType>(matteTypeIndex))) {
            updateLayout();
          }
        }
      }
    }

    event->accept();
    return;
  }
  event->accept();
 }

void ArtifactLayerPanelWidget::mouseDoubleClickEvent(QMouseEvent* event)
{
   if (event->button() != Qt::LeftButton) {
    QWidget::mouseDoubleClickEvent(event);
    return;
  }
  const int rowH = impl_->rowHeight;
  const int nameStartX = 0;
  const int idx = impl_->rowIndexFromViewportY(event->pos().y());
  if (idx < 0 || idx >= impl_->visibleRows.size()) {
   QWidget::mouseDoubleClickEvent(event);
   return;
  }
  const auto& row = impl_->visibleRows[idx];
  auto layer = row.layer;
  if (!layer) {
   QWidget::mouseDoubleClickEvent(event);
   return;
  }
  if (row.kind == RowKind::Property &&
      propertyValueRect(width(), impl_->rowViewportY(idx), rowH).contains(event->pos())) {
    event->accept();
    return;
  }
  if (row.kind == RowKind::Matte) {
   // Inline TrkMat edit: double-click cycles the matte type
   // (Alpha -> Luma -> Inv Alpha -> Inv Luma), recorded as one undo step
   // through the existing applyMatteTypeToLayer path.
   bool indexOk = false;
   const int matteIndex = row.propertyPath.toInt(&indexOk);
   ArtifactCompositionPtr composition;
   if (auto *svc = ArtifactProjectService::instance()) {
     composition = svc->currentComposition().lock();
   }
   const auto matteRefs = layer->matteReferences();
   if (indexOk && composition && matteIndex >= 0 &&
       matteIndex < static_cast<int>(matteRefs.size())) {
     const int nextType =
         (static_cast<int>(matteRefs[matteIndex].type) + 1) % 4;
     if (applyMatteTypeToLayer(composition, layer, matteIndex,
                               static_cast<MatteType>(nextType))) {
       updateLayout();
     }
   }
   event->accept();
   return;
  }
   if (row.kind != RowKind::Layer) {
   QWidget::mouseDoubleClickEvent(event);
   return;
  }

  if (row.hasChildren) {
    const int nameX = nameStartX + row.depth * 14;
    const QRect treeHitRect(nameX, impl_->rowViewportY(idx), std::max(0, impl_->switchStart(width()) - nameX), rowH);
    if (treeHitRect.contains(event->pos())) {
    const QString idStr = layer->id().toString();
    impl_->expandedByLayerId[idStr] = !impl_->expandedByLayerId.value(idStr, true);
    updateLayout();
    event->accept();
    return;
    }
   }

  const bool showInlineCombos = showLayerMetadata(width());
  const int parentRectX = width() - kInlineComboReserve;
  const int nameX = nameStartX + row.depth * 14 + (row.hasChildren ? 16 : 4);
  const int nameWidth = std::max(20, impl_->switchStart(width()) - nameX - 8);
  const QRect editRect(nameX + 2, impl_->rowViewportY(idx) + 2, nameWidth, rowH - 4);

  if (auto *compLayer = dynamic_cast<ArtifactCompositionLayer *>(layer.get())) {
    const CompositionID sourceCompId = compLayer->sourceCompositionId();
    if (!sourceCompId.isNil()) {
      if (auto *svc = ArtifactProjectService::instance()) {
        if (svc->changeCurrentComposition(sourceCompId).success) {
          event->accept();
          return;
        }
      }
    }
  }

   if (!impl_->layerNameEditable) {
    event->accept();
    return;
   }

  if (!editRect.contains(event->pos())) {
   QWidget::mouseDoubleClickEvent(event);
   return;
  }

  impl_->clearInlineEditors();
  auto* editor = new QLineEdit(layer->layerName(), this);
  editor->setGeometry(editRect);
  applyLayerPanelLineEditPalette(editor);
  impl_->inlineNameEditor = editor;
  impl_->editingLayerId = layer->id();
  editor->show();
  editor->setFocus();
  editor->selectAll();

  QObject::connect(editor, &QLineEdit::editingFinished, this, [this, editor]() {
   if (!editor || !editor->isVisible()) return;
   const QString newName = editor->text().trimmed();
   if (!newName.isEmpty()) {
    if (auto* service = ArtifactProjectService::instance()) {
     service->renameLayerInCurrentComposition(impl_->editingLayerId, newName);
    }
   }
   impl_->clearInlineEditors();
   update();
  });
  QObject::connect(editor, &QLineEdit::returnPressed, this, [editor]() {
   if (editor) editor->clearFocus();
  });
  event->accept();
 }

void ArtifactLayerPanelWidget::mouseMoveEvent(QMouseEvent* event)
{
  if (impl_->valueEditRow >= 0 && impl_->valueEditRow < impl_->visibleRows.size() &&
      (event->buttons() & Qt::LeftButton)) {
    bool numeric = false;
    const double original = impl_->valueEditOriginal.toDouble(&numeric);
    if (numeric && impl_->valueEditOriginal.metaType().id() != QMetaType::Bool) {
      const int distance = event->pos().x() - impl_->valueEditStart.x();
      if (!impl_->valueEditDragging && std::abs(distance) >= QApplication::startDragDistance()) {
        impl_->valueEditDragging = true;
        setCursor(Qt::SizeHorCursor);
      }
      if (impl_->valueEditDragging) {
        const double number = std::clamp(
            original + static_cast<double>(distance) * impl_->valueEditStep,
            impl_->valueEditMin, impl_->valueEditMax);
        QVariant preview = number;
        if (preview.convert(impl_->valueEditOriginal.metaType())) {
          impl_->valueEditPreview = preview;
          const auto row = impl_->visibleRows[impl_->valueEditRow];
          const auto layer = row.layer;
          // Live preview via external override for every numeric property
          // (previously Text Animator paths only); the commit on release
          // clears the override and applies one undo step as before.
          if (layer && !layer->isLocked() &&
              !impl_->collaborationLockedLayerIds.contains(layer->id())) {
            const auto property = layer->getProperty(row.propertyPath);
            if (property) {
              if (impl_->valueEditAnimatorProperty &&
                  impl_->valueEditAnimatorProperty != property) {
                impl_->clearAnimatorValuePreview();
              }
              if (!impl_->valueEditAnimatorProperty) {
                impl_->valueEditAnimatorProperty = property;
                impl_->valueEditAnimatorLayer = layer;
                impl_->valueEditHadOverride = property->hasExternalOverride();
                if (impl_->valueEditHadOverride) {
                  impl_->valueEditPreviousOverride = property->evaluateValue(impl_->currentTime);
                }
              }
              property->setExternalOverride(preview);
              layer->setDirty(LayerDirtyFlag::All);
              layer->changed();
            }
          }
          update(0, impl_->rowViewportY(impl_->valueEditRow), width(), impl_->rowHeight);
        }
      }
    }
    event->accept();
    return;
  }
  // 列幅ドラッグ中
  if (impl_->dragCol_ >= 0 && (event->buttons() & Qt::LeftButton)) {
    const int delta = event->pos().x() - impl_->dragStartX_;
    const int newColW = std::max(16, impl_->dragStartWidths_[impl_->dragCol_] + delta);
    const int nextIdx = impl_->dragCol_ + 1;
    if (nextIdx < kLayerPropertyColumnCount) {
      const int nextNewW = std::max(16, impl_->dragStartWidths_[nextIdx] - delta);
      impl_->columnWidths_[impl_->dragCol_] = newColW;
      impl_->columnWidths_[nextIdx] = nextNewW;
    }
    update();
    event->accept();
    return;
  }

  if ((event->buttons() & Qt::LeftButton) && !impl_->dragCandidateLayerId.isNil()) {
    const int dragDistance = (event->pos() - impl_->dragStartPos).manhattanLength();
    if (!impl_->dragStarted_ && dragDistance >= QApplication::startDragDistance()) {
      impl_->dragStarted_ = true;
      impl_->draggedLayerId = impl_->dragCandidateLayerId;
      impl_->dragMatteLinkMode = (event->modifiers() & Qt::AltModifier) &&
                                 !(event->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier | Qt::MetaModifier));
    }
    if (impl_->dragStarted_) {
      if (impl_->dragMatteLinkMode) {
        auto comp = safeCompositionLookup(impl_->compositionId);
        const auto sourceLayer = comp ? comp->layerById(impl_->draggedLayerId) : ArtifactAbstractLayerPtr{};
        impl_->dragMatteHoverVisibleRow = impl_->rowIndexFromViewportY(event->pos().y());
        impl_->dragInsertVisibleRow = -1;
        const bool validDropTarget =
            impl_->dragMatteHoverVisibleRow >= 0 &&
            impl_->dragMatteHoverVisibleRow < impl_->visibleRows.size() &&
            impl_->visibleRows[impl_->dragMatteHoverVisibleRow].layer &&
            !matteDropWouldCreateCycle(comp,
                                       impl_->visibleRows[impl_->dragMatteHoverVisibleRow].layer,
                                       sourceLayer ? sourceLayer->id() : LayerID());
        setCursor(validDropTarget ? Qt::CrossCursor : Qt::ForbiddenCursor);
      } else {
        const int hoverRow = impl_->rowIndexFromViewportY(event->pos().y());
        if (hoverRow >= 0 && hoverRow < impl_->visibleRows.size() &&
            impl_->visibleRows[hoverRow].kind == RowKind::Container) {
          impl_->dragContainerHoverVisibleRow = hoverRow;
          impl_->dragInsertVisibleRow = -1;
        } else {
          impl_->dragContainerHoverVisibleRow = -1;
          impl_->dragInsertVisibleRow = impl_->insertionVisibleRowForY(
              static_cast<int>(event->pos().y() + impl_->verticalOffset));
        }
        impl_->dragMatteHoverVisibleRow = -1;
        setCursor(Qt::DragMoveCursor);
      }
      update();
      event->accept();
      return;
    }
  }

  int idx = impl_->rowIndexFromViewportY(event->pos().y());
  if (idx != impl_->hoveredLayerIndex) {
    const int previousHoveredIndex = impl_->hoveredLayerIndex;
    impl_->hoveredLayerIndex = idx;
    if (previousHoveredIndex >= 0 && previousHoveredIndex < impl_->visibleRows.size()) {
      update(0, impl_->rowViewportY(previousHoveredIndex), width(), impl_->rowHeight);
    }
    if (idx >= 0 && idx < impl_->visibleRows.size()) {
      update(0, impl_->rowViewportY(idx), width(), impl_->rowHeight);
    }
  }
  // M: 列区切り線ホバー（非表示列をスキップ）
  if (impl_->dragCol_ < 0 && idx >= 0 && idx < impl_->visibleRows.size()) {
    const auto& hoverRow = impl_->visibleRows[idx];
    if (hoverRow.kind == RowKind::Layer) {
      int cumCX = impl_->switchStart(width());
      for (int ci = 0; ci < kLayerPropertyColumnCount - 1; ++ci) {
        if (!impl_->columnVisible_[ci]) continue;
        cumCX += impl_->columnWidths_[ci];
        if (std::abs(event->pos().x() - cumCX) <= kColumnDividerDragMargin) {
          setCursor(Qt::SplitHCursor);
          event->accept();
          return;
        }
      }
    }
  }

  bool pointer = event->pos().x() >= impl_->switchStart(width()) &&
      event->pos().x() < propertyValueRect(width(), 0, impl_->rowHeight).left();
  const int colNameStartX = 0;
  if (!pointer && idx >= 0 && idx < impl_->visibleRows.size()) {
    const auto& row = impl_->visibleRows[idx];
    if (row.hasChildren) {
      const int nameStartX = colNameStartX;
      const int indent = 14;
      const int toggleSize = 10;
      const int toggleX = nameStartX + row.depth * indent + 2;
      const QRect toggleRect(toggleX, impl_->rowViewportY(idx) + (impl_->rowHeight - toggleSize) / 2, toggleSize, toggleSize);
      pointer = toggleRect.contains(event->pos());
    }
    if (!pointer && row.kind == RowKind::Property) {
      const QRect keyframeRect =
          propertyKeyframeMarkerRect(width(), impl_->rowViewportY(idx), impl_->rowHeight);
      pointer = keyframeRect.contains(event->pos()) ||
          propertyValueRect(width(), impl_->rowViewportY(idx), impl_->rowHeight).contains(event->pos());
    }
  }

  QString toolTipText;
  if (idx >= 0 && idx < impl_->visibleRows.size() &&
      impl_->visibleRows[idx].kind == RowKind::Property) {
    toolTipText = tt("layer_panel.keyframe_value_hint", "Click the value to edit, or drag left and right to adjust it. The clock indicates animation; the diamond toggles a key at the current frame.");
  }
  if (idx >= 0 && idx < impl_->visibleRows.size()) {
    const auto& row = impl_->visibleRows[idx];
    if (row.layer && row.kind == RowKind::Layer) {
      const auto comp = safeCompositionLookup(impl_->compositionId);
      const auto mattes = row.layer->matteReferences();
      if (!mattes.empty()) {
        QStringList parts;
        parts.reserve(static_cast<int>(mattes.size()));
        for (size_t i = 0; i < mattes.size(); ++i) {
          parts << matteSummaryLabel(comp, mattes[i], static_cast<int>(i));
        }
        toolTipText = tt("layer_panel.matte_list_hint", "Track Mattes: %1").arg(parts.join(QStringLiteral(" | ")));
      } else if (!impl_->dragStarted_) {
        const qint64 inFrame = row.layer->inPoint().framePosition();
        const qint64 outFrame = row.layer->outPoint().framePosition();
        toolTipText = QStringLiteral("%1\nFrames: %2 - %3\nOpacity: %4%\nBlend: %5\nEffects: %6\n\nAlt-drag a layer here to create a Track Matte link")
          .arg(row.layer->layerName().isEmpty() ? QStringLiteral("Layer")
                                                : row.layer->layerName())
          .arg(inFrame)
          .arg(outFrame)
          .arg(row.layer->opacity(), 0, 'f', 1)
          .arg(blendModeToText(row.layer->layerBlendType()))
          .arg(row.layer->effectCount());
      }
    } else if (impl_->dragStarted_ && impl_->dragMatteLinkMode &&
               row.kind == RowKind::MatteStack) {
      toolTipText = QStringLiteral("Drop here to set the Track Matte source");
    }
    if (impl_->dragStarted_ && impl_->dragMatteLinkMode && row.layer) {
      auto comp = safeCompositionLookup(impl_->compositionId);
      const auto sourceLayer = comp ? comp->layerById(impl_->draggedLayerId) : ArtifactAbstractLayerPtr{};
      const QString sourceName = sourceLayer ? sourceLayer->layerName() : QStringLiteral("<unknown>");
      const QString targetName = row.layer ? row.layer->layerName() : QStringLiteral("<unknown>");
      if (matteDropWouldCreateCycle(comp, row.layer, sourceLayer ? sourceLayer->id() : LayerID())) {
        toolTipText = QStringLiteral("Track Matte drop blocked: cycle would be created\nSource: %1\nTarget: %2")
                          .arg(sourceName, targetName);
      } else {
        toolTipText = QStringLiteral("Track Matte link\nSource: %1\nTarget: %2")
                          .arg(sourceName, targetName);
      }
    }
  }
  setToolTip(toolTipText);
  setCursor(pointer ? Qt::PointingHandCursor : Qt::ArrowCursor);
 }

 void ArtifactLayerPanelWidget::mouseReleaseEvent(QMouseEvent* event)
 {
  if (event->button() == Qt::LeftButton && impl_->valueEditRow >= 0) {
    const int rowIndex = impl_->valueEditRow;
    const bool dragged = impl_->valueEditDragging;
    const QVariant original = impl_->valueEditOriginal;
    const QVariant preview = impl_->valueEditPreview;
    impl_->valueEditRow = -1;
    impl_->valueEditDragging = false;
    impl_->clearAnimatorValuePreview();
    unsetCursor();
    if (rowIndex < impl_->visibleRows.size()) {
      const auto row = impl_->visibleRows[rowIndex];
      const auto layer = row.layer;
      const auto comp = safeCompositionLookup(impl_->compositionId);
      const auto property = layer ? layer->getProperty(row.propertyPath) : nullptr;
      if (layer && !layer->isLocked() && comp && property) {
        const auto scale = FrameRate::storageScaleForFps(
            safeLayerPanelFrameRate(comp->frameRate().framerate()));
        const RationalTime time(comp->framePosition().framePosition(), scale);
        if (dragged) {
          commitTimelinePropertyValue(layer, row.propertyPath, row.label, comp, time,
                                      original, preview);
        } else if (propertyValueRect(width(), impl_->rowViewportY(rowIndex), impl_->rowHeight)
                       .contains(event->pos())) {
          const QString context = row.propertyPath.section(QLatin1Char('.'), 0, 0);
          const QString detail = tr("Frame %1").arg(comp->framePosition().framePosition());
          TimelineValueEditDialog dialog(this, row.label, layer->layerName(), context,
                                         detail, original, property->metadata().unit);
          if (dialog.exec() == QDialog::Accepted) {
            commitTimelinePropertyValue(layer, row.propertyPath, row.label, comp, time,
                                        original, dialog.selectedValue());
          }
        }
      }
    }
    update();
    event->accept();
    return;
  }
  if (impl_->dragCol_ >= 0) {
    impl_->dragCol_ = -1;
    impl_->dragStartWidths_.clear();
    unsetCursor();
    event->accept();
    return;
  }
  if (event->button() == Qt::LeftButton) {
    if (impl_->dragStarted_ && !impl_->draggedLayerId.isNil()) {
      auto* svc = ArtifactProjectService::instance();
      auto comp = safeCompositionLookup(impl_->compositionId);
      const LayerID dragLayerId = impl_->draggedLayerId;
      if (svc && comp && !dragLayerId.isNil()) {
        if (impl_->dragMatteLinkMode) {
          const int targetVisibleRow = impl_->dragMatteHoverVisibleRow;
          if (targetVisibleRow >= 0 && targetVisibleRow < impl_->visibleRows.size()) {
            const auto& targetRow = impl_->visibleRows[targetVisibleRow];
            auto targetLayer = targetRow.layer;
            auto sourceLayer = comp->layerById(dragLayerId);
            if (targetLayer && sourceLayer && !matteDropWouldCreateCycle(comp, targetLayer, dragLayerId)) {
              auto beforeRefs = targetLayer->matteReferences();
              auto afterRefs = beforeRefs;

              const auto replaceSource = [dragLayerId](LayerMatteReference ref) {
                ref.sourceLayerId = dragLayerId;
                ref.enabled = true;
                return ref;
              };

              bool changed = false;
              if (targetRow.kind == RowKind::Matte) {
                bool ok = false;
                const int matteIndex = targetRow.propertyPath.trimmed().toInt(&ok);
                if (ok && matteIndex >= 0 && matteIndex < static_cast<int>(afterRefs.size())) {
                  auto updated = afterRefs[matteIndex];
                  updated = replaceSource(updated);
                  if (updated.sourceLayerId != beforeRefs[matteIndex].sourceLayerId ||
                      updated.enabled != beforeRefs[matteIndex].enabled) {
                    afterRefs[matteIndex] = updated;
                    changed = true;
                  }
                }
              } else if (targetRow.kind == RowKind::Layer || targetRow.kind == RowKind::MatteStack) {
                if (afterRefs.empty()) {
                  afterRefs.push_back(makeDefaultMatteReference(dragLayerId));
                  changed = true;
                } else {
                  auto updated = replaceSource(afterRefs.front());
                  if (updated.sourceLayerId != beforeRefs.front().sourceLayerId ||
                      updated.enabled != beforeRefs.front().enabled) {
                    afterRefs.front() = updated;
                    changed = true;
                  }
                }
              }

              if (changed) {
                auto cmd = std::make_unique<ChangeLayerMatteReferencesCommand>(targetLayer, std::move(beforeRefs), std::move(afterRefs));
                bool applied = false;
                if (auto *undo = UndoManager::instance()) {
                  applied = undo->push(std::move(cmd));
                } else {
                  cmd->redo();
                  applied = cmd->lastOperationSucceeded();
                }
                if (applied) {
                  updateLayout();
                }
              }
            }
          }
        } else {
          const int containerTargetRow =
              impl_->dragContainerHoverVisibleRow;
          if (containerTargetRow >= 0 &&
              containerTargetRow < impl_->visibleRows.size() &&
              impl_->visibleRows[containerTargetRow].kind == RowKind::Container) {
            const auto* sourceNode =
                comp->nodeStore().node(dragLayerId.toString());
            const QString previousParentId =
                sourceNode ? sourceNode->parentId : QString{};
            const QString targetParentId =
                impl_->visibleRows[containerTargetRow].nodeId;
            if (sourceNode && previousParentId != targetParentId &&
                applyLayerPanelCommand(
                    std::make_unique<SetLayerNodeParentCommand>(
                        comp, dragLayerId, previousParentId, targetParentId))) {
              updateLayout();
            }
          } else {
            QVector<LayerID> visibleLayerIds;
            visibleLayerIds.reserve(impl_->visibleRows.size());
            for (const auto& row : impl_->visibleRows) {
              if (row.kind == RowKind::Layer && row.layer) {
                visibleLayerIds.push_back(row.layer->id());
              }
            }
            const auto allLayers = comp->allLayer();
            int oldIndex = -1;
            for (int i = 0; i < allLayers.size(); ++i) {
              if (allLayers[i] && allLayers[i]->id() == dragLayerId) {
                oldIndex = i;
                break;
              }
            }
            if (oldIndex >= 0 && !visibleLayerIds.isEmpty()) {
              QVector<LayerID> remainingVisibleLayerIds;
              remainingVisibleLayerIds.reserve(visibleLayerIds.size());
              for (const auto& layerId : visibleLayerIds) {
                if (layerId != dragLayerId) {
                  remainingVisibleLayerIds.push_back(layerId);
                }
              }
              const int targetVisibleIndex = std::clamp(
                impl_->layerCountBeforeVisibleRowExcluding(impl_->dragInsertVisibleRow, dragLayerId),
                0,
                static_cast<int>(remainingVisibleLayerIds.size()));
              int newIndex = static_cast<int>(remainingVisibleLayerIds.size()) -
                             targetVisibleIndex;
              newIndex = std::clamp(newIndex, 0, std::max(0, static_cast<int>(allLayers.size()) - 1));
              if (newIndex != oldIndex) {
                auto layer = comp->layerById(dragLayerId);
                auto cmd = std::make_unique<MoveLayerIndexCommand>(
                    comp, layer, oldIndex, newIndex);
                bool applied = false;
                if (auto *undo = UndoManager::instance()) {
                  applied = undo->push(std::move(cmd));
                } else {
                  cmd->redo();
                  applied = cmd->lastOperationSucceeded();
                }
                if (applied) {
                  updateLayout();
                }
              }
            }
          }
          }
        }
      }
      impl_->clearDragState();
      unsetCursor();
      update();
      event->accept();
      return;
  }

  impl_->clearDragState();
  unsetCursor();
  setToolTip(QString());
  QWidget::mouseReleaseEvent(event);
 }

void ArtifactLayerPanelWidget::focusInEvent(QFocusEvent* event)
{
  if (auto* input = InputOperator::instance()) {
    input->setActiveContext(QString::fromLatin1(kLayerPanelContext));
  }
  QWidget::focusInEvent(event);
}

void ArtifactLayerPanelWidget::focusOutEvent(QFocusEvent* event)
{
  if (impl_->valueEditAnimatorProperty) {
    impl_->valueEditRow = -1;
    impl_->valueEditDragging = false;
    impl_->clearAnimatorValuePreview();
    unsetCursor();
    update();
  }
  if (auto* input = InputOperator::instance()) {
    if (input->activeContext() == QString::fromLatin1(kLayerPanelContext)) {
      input->setActiveContext(QStringLiteral("Global"));
    }
  }
  QWidget::focusOutEvent(event);
}

bool ArtifactLayerPanelWidget::deleteSelectedMask()
{
  if (impl_->selectedMaskLayerId.isNil() ||
      impl_->selectedMaskIndex < 0 ||
      impl_->selectedMaskLayerId != impl_->selectedLayerId) return false;
  auto comp = safeCompositionLookup(impl_->compositionId);
  auto layer = comp ? comp->layerById(impl_->selectedLayerId)
                    : ArtifactAbstractLayerPtr{};
  if (!layer || impl_->selectedMaskIndex >= layer->maskCount()) return false;
  std::vector<LayerMask> beforeMasks;
  beforeMasks.reserve(static_cast<size_t>(layer->maskCount()));
  for (int i = 0; i < layer->maskCount(); ++i) beforeMasks.push_back(layer->mask(i));
  layer->removeMask(impl_->selectedMaskIndex);
  std::vector<LayerMask> afterMasks;
  afterMasks.reserve(static_cast<size_t>(layer->maskCount()));
  for (int i = 0; i < layer->maskCount(); ++i) afterMasks.push_back(layer->mask(i));
  const auto restoreMasks = beforeMasks;
  if (auto *undo = UndoManager::instance();
      undo && !undo->push(std::make_unique<MaskEditCommand>(
          layer, std::move(beforeMasks), std::move(afterMasks)))) {
    layer->clearMasks();
    for (const auto &mask : restoreMasks) layer->addMask(mask);
    // The mask row owned this key even when its undo transaction failed.
    // Do not let the same key delete its parent layer as a fallback.
    return true;
  }
  const int nextMaskCount = layer->maskCount();
  if (nextMaskCount > 0) {
    impl_->focusMaskSelection(layer, std::min(impl_->selectedMaskIndex, nextMaskCount - 1));
  } else {
    impl_->clearMaskSelection();
    impl_->currentPropertyPath.clear();
  }
  propertyFocusChanged(impl_->selectedLayerId, impl_->currentPropertyPath);
  updateLayout();
  return true;
 }

// 選択中の構成要素（Mask / Text Animator など）を、選択行そのものだけ削除する。
// レイヤー本体の削除とは別の操作として扱い、選択行が構成要素である限り
// 親レイヤーへのフォールバックを禁止する。返り値は「このキーが構成要素の
// 削除として処理されたか」で、false のときだけ呼び出し元がレイヤー削除へ進む。
bool ArtifactLayerPanelWidget::deleteSelectedComponent()
{
  if (deleteSelectedMask()) {
    return true;
  }

  int animatorIndex = -1;
  if (!textAnimatorGroupPathParts(impl_->currentPropertyPath, &animatorIndex)) {
    return false;
  }
  // ここから先は「Text Animator グループ行が選択されている」ことが確定。
  // レイヤー解決や Push に失敗しても、このキーの所有者はアニメーター行であり、
  // 親レイヤーの削除へフォールバックさせてはならない。
  auto comp = safeCompositionLookup(impl_->compositionId);
  auto layer = comp ? comp->layerById(impl_->selectedLayerId)
                    : ArtifactAbstractLayerPtr{};
  const auto textLayer = ArtifactCore::dynamicPointerCast<ArtifactTextLayer>(layer);
  if (!textLayer) {
    return true;
  }
  if (!applyTextAnimatorStackMutationWithUndo(
          layer,
          QStringLiteral("Delete Text Animator %1").arg(animatorIndex + 1),
          [animatorIndex](ArtifactTextLayer& target) {
            if (animatorIndex < 0 ||
                animatorIndex >= target.animatorCount()) {
              return false;
            }
            target.removeAnimator(animatorIndex);
            return true;
          })) {
    // 取り消し出来なかった場合も、このキーはアニメーター行が所有している。
    // 親レイヤーの削除へフォールバックさせない。
    return true;
  }

  // 削除によりスタックが詰まるため、同じ index が次のアニメーターを指す。
  // 末尾を消してアニメーターが無くなったら選択を落とす。
  impl_->currentPropertyPath =
      animatorIndex < textLayer->animatorCount()
          ? textAnimatorGroupPath(animatorIndex)
          : QString();
  propertyFocusChanged(impl_->selectedLayerId, impl_->currentPropertyPath);
  updateLayout();
  return true;
}

void ArtifactLayerPanelWidget::keyPressEvent(QKeyEvent* event)
{
  if (event && event->key() == Qt::Key_Escape && impl_->valueEditRow >= 0) {
    impl_->valueEditRow = -1;
    impl_->valueEditDragging = false;
    impl_->clearAnimatorValuePreview();
    unsetCursor();
    update();
    event->accept();
    return;
  }
  if (auto* input = InputOperator::instance()) {
    input->setActiveContext(QString::fromLatin1(kLayerPanelContext));
    if (event && input->processKeyPress(this, event->key(), event->modifiers())) {
      event->accept();
      return;
    }
  }

  if ((event->modifiers() & Qt::ControlModifier) &&
      !(event->modifiers() & (Qt::ShiftModifier | Qt::AltModifier | Qt::MetaModifier))) {
    if (event->key() == Qt::Key_Z) {
      if (auto *mgr = UndoManager::instance()) {
        mgr->undo();
        event->accept();
        return;
      }
    } else if (event->key() == Qt::Key_Y) {
      if (auto *mgr = UndoManager::instance()) {
        mgr->redo();
        event->accept();
        return;
      }
    } else if (event->key() == Qt::Key_D) {
      if (auto* svc = ArtifactProjectService::instance()) {
        auto comp = safeCompositionLookup(impl_->compositionId);
        const CompositionID compId = comp ? comp->id() : impl_->compositionId;
        if (!compId.isNil()) {
          const QVector<LayerID> selectedIds =
              selectedLayerIdsInVisibleOrder(impl_->visibleRows);
          if (!selectedIds.isEmpty()) {
            for (const auto& layerId : selectedIds) {
              svc->duplicateLayerInCurrentComposition(layerId);
            }
            updateLayout();
            event->accept();
            return;
          }
        }
      }
    } else if (event->key() == Qt::Key_G) {
      if (auto* svc = ArtifactProjectService::instance()) {
        if (svc->groupSelectedLayersWithUndo()) {
          updateLayout();
          event->accept();
          return;
        }
      }
    } else if (event->key() == Qt::Key_I) {
      auto comp = safeCompositionLookup(impl_->compositionId);
      auto* sel = currentLayerSelectionManager();
      if (comp && sel) {
        sel->clearSelection();
        for (const auto& row : impl_->visibleRows) {
          if (row.kind == RowKind::Layer && row.layer) {
            const bool currentlySelected = isLayerSelectedInSelectionManager(row.layer->id());
            if (!currentlySelected) {
              sel->addToSelection(comp->layerById(row.layer->id()));
            }
          }
        }
        update();
        event->accept();
        return;
      }
    } else if (event->key() >= Qt::Key_1 && event->key() <= Qt::Key_9) {
      const int bookmark = event->key() - Qt::Key_1 + 1;
      if (!impl_->selectedLayerId.isNil()) {
        impl_->layerBookmarks[bookmark] = impl_->selectedLayerId;
      }
      event->accept();
      return;
    } else if (event->key() == Qt::Key_F) {
      bool ok = false;
      const QString term = QInputDialog::getText(this,
          QStringLiteral("レイヤー検索"),
          QStringLiteral("名前またはプロパティ値を入力:"),
          QLineEdit::Normal, impl_->filterText, &ok);
      if (ok && !term.trimmed().isEmpty()) {
        impl_->searchInProperties_ = true;
        setFilterText(term.trimmed());
      } else if (ok) {
        impl_->searchInProperties_ = false;
        setFilterText(QString());
      }
      event->accept();
      return;
    }
  }

  auto moveSelectedLayerBy = [this](int delta) -> bool {
    if (impl_->selectedLayerId.isNil()) {
      return false;
    }

    auto* service = ArtifactProjectService::instance();
    auto comp = service ? service->currentComposition().lock() : nullptr;
    if (!service || !comp) {
      return false;
    }

    const auto layers = comp->allLayer();
    int currentLayerIndex = -1;
    for (int i = 0; i < layers.size(); ++i) {
      if (layers[i] && layers[i]->id() == impl_->selectedLayerId) {
        currentLayerIndex = i;
        break;
      }
    }
    if (currentLayerIndex < 0) {
      return false;
    }

    const int newIndex = std::clamp(currentLayerIndex + delta, 0, static_cast<int>(layers.size()) - 1);
    if (newIndex == currentLayerIndex) {
      return true;
    }

    if (!service->moveLayerInCurrentComposition(impl_->selectedLayerId, newIndex)) {
      return false;
    }

    updateLayout();
    if (auto* svc = ArtifactProjectService::instance()) {
      svc->selectLayer(impl_->selectedLayerId);
    }
    return true;
  };

  // W: Ctrl+Shift+↑↓ 複製＋移動
  if ((event->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier)) == (Qt::ControlModifier | Qt::ShiftModifier) &&
      !(event->modifiers() & (Qt::AltModifier | Qt::MetaModifier))) {
    if ((event->key() == Qt::Key_Up || event->key() == Qt::Key_Down) && !impl_->selectedLayerId.isNil()) {
      if (auto* svc = ArtifactProjectService::instance()) {
        if (svc->duplicateLayerInCurrentComposition(impl_->selectedLayerId)) {
          // Composition indices grow toward the front, while timeline rows
          // are displayed top-to-bottom in reverse composition order.
          const int dir = (event->key() == Qt::Key_Up) ? +1 : -1;
          moveSelectedLayerBy(dir);
          updateLayout();
          event->accept();
          return;
        }
      }
    }
  }

  if (event->matches(QKeySequence::SelectAll)) {
    auto* selectionManager = currentLayerSelectionManager();
    auto comp = safeCompositionLookup(impl_->compositionId);
    if (selectionManager && comp) {
      QVector<LayerID> visibleLayerIds;
      visibleLayerIds.reserve(impl_->visibleRows.size());
      for (const auto& row : impl_->visibleRows) {
        if (row.kind == RowKind::Layer && row.layer) {
          visibleLayerIds.push_back(row.layer->id());
        }
      }

      if (!visibleLayerIds.isEmpty()) {
        selectionManager->clearSelection();
        for (const auto& layerId : visibleLayerIds) {
          selectionManager->addToSelection(comp->layerById(layerId));
        }
        impl_->selectedMaskLayerId = LayerID();
        impl_->selectedMaskIndex = -1;
        impl_->selectedLayerId = visibleLayerIds.last();
        impl_->selectionAnchorLayerId = visibleLayerIds.first();
        impl_->currentPropertyPath.clear();
        propertyFocusChanged(impl_->selectedLayerId, impl_->currentPropertyPath);
        update();
        event->accept();
        return;
      }
    }
  }

  auto toggleSelectedSolo = [this]() {
    if (impl_->selectedLayerId.isNil()) return;
    auto comp = safeCompositionLookup(impl_->compositionId);
    if (!comp) return;
    auto layer = comp->layerById(impl_->selectedLayerId);
    if (!layer) return;
    auto cmd = std::make_unique<SetLayerSoloCommand>(layer, !layer->isSolo());
    bool applied = false;
    if (auto *undo = UndoManager::instance()) {
      applied = undo->push(std::move(cmd));
    } else {
      cmd->redo();
      applied = cmd->lastOperationSucceeded();
    }
    if (applied) {
      updateLayout();
    }
  };
  auto toggleSelectedLock = [this]() {
    if (impl_->selectedLayerId.isNil()) return;
    auto comp = safeCompositionLookup(impl_->compositionId);
    if (!comp) return;
    auto layer = comp->layerById(impl_->selectedLayerId);
    if (!layer) return;
    auto cmd = std::make_unique<SetLayerLockCommand>(layer, !layer->isLocked());
    bool applied = false;
    if (auto *undo = UndoManager::instance()) {
      applied = undo->push(std::move(cmd));
    } else {
      cmd->redo();
      applied = cmd->lastOperationSucceeded();
    }
    if (applied) {
      updateLayout();
    }
  };
  auto toggleSelectedShy = [this]() {
    if (impl_->selectedLayerId.isNil()) return;
    auto comp = safeCompositionLookup(impl_->compositionId);
    if (!comp) return;
    auto layer = comp->layerById(impl_->selectedLayerId);
    if (!layer) return;
    auto cmd = std::make_unique<SetLayerShyCommand>(layer, !layer->isShy());
    bool applied = false;
    if (auto *undo = UndoManager::instance()) {
      applied = undo->push(std::move(cmd));
    } else {
      cmd->redo();
      applied = cmd->lastOperationSucceeded();
    }
    if (applied) {
      updateLayout();
    }
  };

  if (!(event->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::ShiftModifier | Qt::MetaModifier))) {
    if (event->key() == Qt::Key_S) {
      toggleSelectedSolo();
      event->accept();
      return;
    }
    if (event->key() == Qt::Key_L) {
      toggleSelectedLock();
      event->accept();
      return;
    }
    if (event->key() == Qt::Key_P) {
      toggleSelectedShy();
      event->accept();
      return;
    }
  }

  if (event->key() == Qt::Key_U &&
      !(event->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::ShiftModifier | Qt::MetaModifier))) {
    const auto nextMode =
        impl_->displayMode == TimelineLayerDisplayMode::KeyframesOnly
            ? TimelineLayerDisplayMode::AllLayers
            : TimelineLayerDisplayMode::KeyframesOnly;
    setDisplayMode(nextMode);
    event->accept();
    return;
  }

  if (ArtifactCore::ShortcutBindings::instance().matchesInContext(event, ArtifactCore::ShortcutId::LayerDeleteSelected, QStringLiteral("Panel.LayerTree")) ||
      ArtifactCore::ShortcutBindings::instance().matchesInContext(event, ArtifactCore::ShortcutId::LayerDeleteSelectedBackspace, QStringLiteral("Panel.LayerTree"))) {
    // 構成要素（Mask / Text Animator）が選択されているときは、その要素だけを
    // 削除する。レイヤー行のときだけ親レイヤーの削除へ進む。
    if (deleteSelectedComponent()) {
      event->accept();
      return;
    }
    QVector<LayerID> selectedIds = selectedLayerIdsSnapshot();
    if (selectedIds.isEmpty() && !impl_->selectedLayerId.isNil()) {
      selectedIds.push_back(impl_->selectedLayerId);
    }
    if (!selectedIds.isEmpty()) {
      if (auto* service = ArtifactProjectService::instance()) {
        auto comp = safeCompositionLookup(impl_->compositionId);
        const CompositionID compId = comp ? comp->id() : impl_->compositionId;
        if (!compId.isNil()) {
          if (auto* selectionManager = currentLayerSelectionManager()) {
            selectionManager->clearSelection();
          }
          impl_->clearMaskSelection();
          impl_->selectedLayerId = LayerID();
          impl_->currentPropertyPath.clear();
          propertyFocusChanged(impl_->selectedLayerId, impl_->currentPropertyPath);
          impl_->clearDragState();
          for (const auto& layerId : selectedIds) {
            service->removeLayerFromComposition(compId, layerId);
          }
          updateLayout();
          event->accept();
          return;
        }
      }
    }
  }

  const QVector<LayerID> selectedIds = selectedLayerIdsSnapshot();
  auto* service = ArtifactProjectService::instance();
  auto comp = service ? service->currentComposition().lock() : ArtifactCompositionPtr{};

  auto armMultiEditCycle = [this](MultiEditCycleMode mode, int presetCount) -> int {
    const auto now = std::chrono::steady_clock::now();
    const bool sameMode = impl_->multiEditMode == mode &&
        impl_->multiEditStartedAt.time_since_epoch().count() > 0 &&
        now - impl_->multiEditStartedAt <= std::chrono::milliseconds(kMultiEditCycleWindowMs);
    if (!sameMode) {
      impl_->multiEditMode = mode;
      impl_->multiEditPresetIndex = 0;
    } else {
      impl_->multiEditPresetIndex = (impl_->multiEditPresetIndex + 1) % presetCount;
    }
    impl_->multiEditStartedAt = now;
    return impl_->multiEditPresetIndex;
  };

  auto applyMultiEditPreset = [this, &comp, &service, &selectedIds](MultiEditCycleMode mode,
                                                                   int presetIndex) -> bool {
    bool changed = false;
    switch (mode) {
    case MultiEditCycleMode::Align:
      changed = applyAlignPreset(comp, selectedIds, presetIndex);
      break;
    case MultiEditCycleMode::Distribute:
      changed = applyDistributePreset(comp, selectedIds, presetIndex);
      break;
    case MultiEditCycleMode::Shuffle:
      changed = shuffleSelectedLayers(comp, selectedIds, presetIndex);
      break;
    case MultiEditCycleMode::None:
      break;
    }
    if (changed) {
      if (service) {
        service->selectLayer(selectedIds.isEmpty() ? LayerID() : selectedIds.last());
      }
      updateLayout();
    }
    return changed;
  };

  if ((event->modifiers() & Qt::AltModifier) &&
      !(event->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier | Qt::MetaModifier))) {
    if (event->key() == Qt::Key_Up) {
      if (moveSelectedLayerBy(+1)) {
        event->accept();
        return;
      }
    } else if (event->key() == Qt::Key_Down) {
      if (moveSelectedLayerBy(-1)) {
        event->accept();
        return;
      }
    }
  }

  // J: Shift+↑↓ 範囲選択拡張
  if ((event->modifiers() & Qt::ShiftModifier) &&
      !(event->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier))) {
    if (event->key() == Qt::Key_Up || event->key() == Qt::Key_Down) {
      const bool forward = (event->key() == Qt::Key_Down);
      int selIdx = -1;
      for (int i = 0; i < impl_->visibleRows.size(); ++i) {
        if (impl_->visibleRows[i].layer && impl_->visibleRows[i].layer->id() == impl_->selectedLayerId) {
          selIdx = i;
          break;
        }
      }
      if (selIdx < 0) { event->accept(); return; }
      int targetIdx = -1;
      const int start = forward ? selIdx + 1 : 0;
      const int end = forward ? impl_->visibleRows.size() : selIdx;
      for (int i = start; i < end; ++i) {
        const int actualIdx = forward ? i : (end - 1 - (i - start));
        if (impl_->visibleRows[actualIdx].layer && impl_->visibleRows[actualIdx].kind == RowKind::Layer) {
          targetIdx = actualIdx;
          break;
        }
      }
      if (targetIdx < 0) { event->accept(); return; }
      auto comp = safeCompositionLookup(impl_->compositionId);
      auto* sel = currentLayerSelectionManager();
      if (comp && sel) {
        LayerID anchor = impl_->selectionAnchorLayerId;
        if (anchor.isNil()) anchor = impl_->selectedLayerId;
        const auto ids = visibleLayerIdsInRange(impl_->visibleRows, anchor,
                          impl_->visibleRows[targetIdx].layer->id());
        if (!ids.isEmpty()) {
          sel->clearSelection();
          for (const auto& id : ids) {
            sel->addToSelection(comp->layerById(id));
          }
          impl_->selectedLayerId = impl_->visibleRows[targetIdx].layer->id();
          update();
          event->accept();
          return;
        }
      }
    }
  }

  if (!(event->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::ShiftModifier | Qt::MetaModifier))) {
    if (event->key() == Qt::Key_Up) {
      int selIdx = -1;
      for (int i = 0; i < impl_->visibleRows.size(); ++i) {
        if (impl_->visibleRows[i].layer && impl_->visibleRows[i].layer->id() == impl_->selectedLayerId) {
          selIdx = i;
          break;
        }
      }
      if (selIdx > 0) {
        for (int i = selIdx - 1; i >= 0; --i) {
          if (impl_->visibleRows[i].layer && impl_->visibleRows[i].kind == RowKind::Layer) {
            if (auto* svc = ArtifactProjectService::instance()) {
              svc->selectLayer(impl_->visibleRows[i].layer->id());
              impl_->selectedLayerId = impl_->visibleRows[i].layer->id();
              update();
              event->accept();
              return;
            }
          }
        }
      }
    } else if (event->key() == Qt::Key_Down) {
      int selIdx = -1;
      for (int i = 0; i < impl_->visibleRows.size(); ++i) {
        if (impl_->visibleRows[i].layer && impl_->visibleRows[i].layer->id() == impl_->selectedLayerId) {
          selIdx = i;
          break;
        }
      }
      if (selIdx >= 0 && selIdx + 1 < impl_->visibleRows.size()) {
        for (int i = selIdx + 1; i < impl_->visibleRows.size(); ++i) {
          if (impl_->visibleRows[i].layer && impl_->visibleRows[i].kind == RowKind::Layer) {
            if (auto* svc = ArtifactProjectService::instance()) {
              svc->selectLayer(impl_->visibleRows[i].layer->id());
              impl_->selectedLayerId = impl_->visibleRows[i].layer->id();
              update();
              event->accept();
              return;
            }
          }
        }
      }
    } else if (event->key() == Qt::Key_I) {
      if (!impl_->selectedLayerId.isNil()) {
        auto comp = safeCompositionLookup(impl_->compositionId);
        if (comp) {
          auto layer = comp->layerById(impl_->selectedLayerId);
          if (layer) {
            if (auto* playback = ArtifactPlaybackService::instance()) {
              playback->goToFrame(layer->inPoint());
              event->accept();
              return;
            }
          }
        }
      }
    } else if (event->key() == Qt::Key_O) {
      if (!impl_->selectedLayerId.isNil()) {
        auto comp = safeCompositionLookup(impl_->compositionId);
        if (comp) {
          auto layer = comp->layerById(impl_->selectedLayerId);
          if (layer) {
            if (auto* playback = ArtifactPlaybackService::instance()) {
              playback->goToFrame(layer->outPoint());
              event->accept();
              return;
            }
          }
        }
      }
    } else if (event->key() >= Qt::Key_1 && event->key() <= Qt::Key_9) {
      const int bookmark = event->key() - Qt::Key_1 + 1;
      auto it = impl_->layerBookmarks.constFind(bookmark);
      if (it != impl_->layerBookmarks.constEnd() && !it->isNil()) {
        auto comp = safeCompositionLookup(impl_->compositionId);
        if (comp && comp->layerById(*it)) {
          if (auto* svc = ArtifactProjectService::instance()) {
            svc->selectLayer(*it);
            impl_->selectedLayerId = *it;
            update();
            event->accept();
            return;
          }
        }
      }
    } else if (event->key() == Qt::Key_A && selectedIds.size() >= 2) {
      const int presetIndex = armMultiEditCycle(MultiEditCycleMode::Align, 6);
      if (applyMultiEditPreset(MultiEditCycleMode::Align, presetIndex)) {
        event->accept();
        return;
      }
    }
    if (event->key() == Qt::Key_D && selectedIds.size() >= 3) {
      const int presetIndex = armMultiEditCycle(MultiEditCycleMode::Distribute, 6);
      if (applyMultiEditPreset(MultiEditCycleMode::Distribute, presetIndex)) {
        event->accept();
        return;
      }
    }
    if (event->key() == Qt::Key_R && selectedIds.size() >= 2) {
      const int presetIndex = armMultiEditCycle(MultiEditCycleMode::Shuffle, 4);
      if (applyMultiEditPreset(MultiEditCycleMode::Shuffle, presetIndex)) {
        event->accept();
        return;
      }
    }
  }

  // Ctrl + [ / ] でレイヤー順序を移動
  if (event->modifiers() & Qt::ControlModifier) {
    if (event->key() == Qt::Key_BracketLeft || event->key() == Qt::Key_BracketRight) {
      if (moveSelectedLayerBy(event->key() == Qt::Key_BracketLeft ? -1 : +1)) {
        event->accept();
        return;
      }
    }
  }

  // Shift + P で親レイヤーを選択
  if ((event->modifiers() & Qt::ShiftModifier) &&
      !(event->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier))) {
    if (event->key() == Qt::Key_P) {
      if (!impl_->selectedLayerId.isNil()) {
        auto comp = safeCompositionLookup(impl_->compositionId);
        if (comp) {
          auto layer = comp->layerById(impl_->selectedLayerId);
          if (layer) {
            const QString parentId = layer->parentLayerId().toString();
            if (!parentId.isEmpty()) {
              auto parentLayer = comp->layerById(LayerID(parentId));
              if (parentLayer) {
                if (auto* svc = ArtifactProjectService::instance()) {
                  svc->selectLayer(parentLayer->id());
                  impl_->selectedLayerId = parentLayer->id();
                  update();
                  event->accept();
                  return;
                }
              }
            }
          }
        }
      }
    }
  }

  if (event->key() == Qt::Key_Left || event->key() == Qt::Key_Right) {
   if ((impl_->multiEditMode == MultiEditCycleMode::Align ||
        impl_->multiEditMode == MultiEditCycleMode::Distribute) &&
       impl_->multiEditStartedAt.time_since_epoch().count() > 0 &&
       std::chrono::steady_clock::now() - impl_->multiEditStartedAt <=
           std::chrono::milliseconds(kMultiEditCycleWindowMs) &&
       selectedIds.size() >= 2) {
    nudgeSelectedLayerSpacing(comp, selectedIds, static_cast<Qt::Key>(event->key()));
    updateLayout();
    event->accept();
    return;
   }
   int selectedIdx = -1;
   for (int i = 0; i < impl_->visibleRows.size(); ++i) {
    if (impl_->visibleRows[i].layer && impl_->visibleRows[i].layer->id() == impl_->selectedLayerId) {
     selectedIdx = i;
     break;
    }
   }
   if (selectedIdx >= 0) {
    const auto& row = impl_->visibleRows[selectedIdx];
    if (row.layer && row.hasChildren) {
     const QString idStr = row.layer->id().toString();
     const bool current = impl_->expandedByLayerId.value(idStr, true);
     const bool next = (event->key() == Qt::Key_Right) ? true : false;
     if (current != next) {
      impl_->expandedByLayerId[idStr] = next;
      updateLayout();
     }
     event->accept();
     return;
    }
   }
  }

  if (impl_->layerNameEditable && event->key() == Qt::Key_F2 && !impl_->inlineNameEditor) {
   int selectedIdx = -1;
   for (int i = 0; i < impl_->visibleRows.size(); ++i) {
    if (impl_->visibleRows[i].layer && impl_->visibleRows[i].layer->id() == impl_->selectedLayerId) {
     selectedIdx = i;
     break;
    }
   }
   if (selectedIdx >= 0) {
      const int y = impl_->rowViewportY(selectedIdx) + impl_->rowHeight / 2;
      const int x = 20;
    QMouseEvent fakeEvent(QEvent::MouseButtonDblClick, QPointF(x, y), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    mouseDoubleClickEvent(&fakeEvent);
    event->accept();
    return;
   }
  } else if (event->key() == Qt::Key_Escape && impl_->inlineNameEditor) {
   impl_->clearInlineEditors();
   update();
   event->accept();
   return;
  } else if (event->key() == Qt::Key_Escape) {
   if (auto* selectionManager = currentLayerSelectionManager()) {
    selectionManager->clearSelection();
   }
   impl_->selectedMaskLayerId = LayerID();
   impl_->selectedMaskIndex = -1;
   impl_->selectedLayerId = LayerID();
   impl_->currentPropertyPath.clear();
   propertyFocusChanged(impl_->selectedLayerId, impl_->currentPropertyPath);
   update();
   event->accept();
   return;
  }

  // Tab/Shift+Tab selection jump (outside modifier guard)
  if (event->key() == Qt::Key_Tab || event->key() == Qt::Key_Backtab) {
    const bool forward = (event->key() == Qt::Key_Tab);
    if (impl_->selectedLayerId.isNil()) {
      if (!impl_->visibleRows.isEmpty()) {
        for (const auto& r : impl_->visibleRows) {
          if (r.kind == RowKind::Layer && r.layer) {
            if (auto* svc = ArtifactProjectService::instance()) {
              svc->selectLayer(r.layer->id());
              impl_->selectedLayerId = r.layer->id();
              update();
              event->accept();
              return;
            }
          }
        }
      }
    } else {
      int curIdx = -1;
      for (int i = 0; i < impl_->visibleRows.size(); ++i) {
        if (impl_->visibleRows[i].layer && impl_->visibleRows[i].layer->id() == impl_->selectedLayerId) {
          curIdx = i;
          break;
        }
      }
      if (curIdx >= 0) {
        const int start = forward ? curIdx + 1 : 0;
        const int end = forward ? impl_->visibleRows.size() : curIdx;
        const int step = forward ? 1 : 1;
        for (int i = start; i < end; ++i) {
          if (impl_->visibleRows[i].kind == RowKind::Layer && impl_->visibleRows[i].layer) {
            if (auto* svc = ArtifactProjectService::instance()) {
              svc->selectLayer(impl_->visibleRows[i].layer->id());
              impl_->selectedLayerId = impl_->visibleRows[i].layer->id();
              update();
              event->accept();
              return;
            }
          }
        }
      }
    }
  }

  // S: / キーでフィルタ欄呼出
  if (!event->modifiers() && event->key() == Qt::Key_Slash) {
    bool ok = false;
    const QString term = QInputDialog::getText(this,
        QStringLiteral("レイヤーフィルタ"),
        QStringLiteral("フィルタ文字列:"),
        QLineEdit::Normal, impl_->filterText, &ok);
    if (ok) {
      impl_->searchInProperties_ = false;
      setFilterText(term.trimmed());
    }
    event->accept();
    return;
  }

  // F: Incremental search on printable chars
  if (!event->modifiers() && event->text().length() == 1 && event->text().at(0).isPrint()) {
    const QChar ch = event->text().at(0);
    impl_->incrementalSearchBuffer_.append(ch);
    impl_->incrementalSearchTimer_->start();
    setFilterText(impl_->incrementalSearchBuffer_);
    event->accept();
    return;
  }

  QWidget::keyPressEvent(event);
  }

void ArtifactLayerPanelWidget::wheelEvent(QWheelEvent* event)
{
   if (impl_->visibleRows.isEmpty()) {
    QWidget::wheelEvent(event);
    return;
   }

   int delta = 0;
   if (!event->pixelDelta().isNull()) {
    delta = event->pixelDelta().y();
   } else {
    delta = (event->angleDelta().y() / 120) * impl_->rowHeight;
    if (delta == 0) {
     delta = event->angleDelta().y() / 6;
    }
   }
   if (delta == 0) {
    QWidget::wheelEvent(event);
    return;
   }

   impl_->setVerticalOffset(impl_->verticalOffset - static_cast<double>(delta), this);
   event->accept();
}

void ArtifactLayerPanelWidget::leaveEvent(QEvent*)
{
  const int previousHoveredIndex = impl_->hoveredLayerIndex;
  impl_->hoveredLayerIndex = -1;
  if (previousHoveredIndex >= 0 && previousHoveredIndex < impl_->visibleRows.size()) {
    update(0, impl_->rowViewportY(previousHoveredIndex), width(), impl_->rowHeight);
  }
}

void ArtifactLayerPanelWidget::paintEvent(QPaintEvent* event)
{
  ArtifactCore::ProfileTimer _profTimer("LayerPanelPaint",
                                        ArtifactCore::ProfileCategory::UI);
  QPainter p(this);
  TimelinePlayheadDraw::enableTimelinePainterHints(p);
  const int rowH = impl_->rowHeight;
  const int iconSize = 16;
  const int offset = (kLayerColumnWidth - iconSize) / 2;
  const int indent = 14;
  const int toggleSize = 10;
  
  const QRect dirtyRect = event->rect();
  const auto& theme = ArtifactCore::currentDCCTheme();
  const QColor surface = themeColor(theme.backgroundColor, QColor(QStringLiteral("#25272D")));
  const QColor background(35, 39, 43);
  const QColor text = themeColor(theme.textColor, QColor(QStringLiteral("#DADADA")));
  const QColor accent(61, 184, 234);
  const QColor selection = themeColor(theme.selectionColor, QColor(QStringLiteral("#4A515C")));
  const QColor border = themeColor(theme.borderColor, QColor(QStringLiteral("#1A1A1A")));

  p.fillRect(dirtyRect, background);

  RationalTime currentTime = impl_->currentTime;
  if (auto comp = safeCompositionLookup(impl_->compositionId)) {
    const auto scale = FrameRate::storageScaleForFps(
        safeLayerPanelFrameRate(comp->frameRate().framerate()));
    currentTime = RationalTime(comp->framePosition().framePosition(), scale);
  }

  if (impl_->visibleRows.isEmpty()) {
    auto comp = safeCompositionLookup(impl_->compositionId);
    const QRect messageRect = rect().adjusted(0, rowH * 2, 0, 0);
    if (!comp) {
      p.setPen(text.darker(120));
      p.drawText(messageRect, Qt::AlignHCenter | Qt::AlignTop,
                 "Open a composition to view layers");
      return;
    }
    p.setPen(text.darker(120));
    p.drawText(messageRect, Qt::AlignHCenter | Qt::AlignTop,
               "Add a layer to begin");
    return;
  }

  // Keep the header aligned after local column resizing / visibility changes.
  if (auto* wrapper = parentWidget()) {
    QVariantList widths;
    for (int column = 0; column < kLayerPropertyColumnCount; ++column)
      widths.append(impl_->columnVisible_[column] ? impl_->columnWidths_[column] : 0);
    for (auto* child : wrapper->children()) {
      if (auto* header = dynamic_cast<ArtifactLayerPanelHeaderWidget*>(child)) {
        if (header->property("timelineStatusWidths").toList() != widths)
          header->setProperty("timelineStatusWidths", widths);
        break;
      }
    }
  }

  const int nameStartX = 0;

  p.save();
  p.translate(0.0, -impl_->verticalOffset);

  // 可視範囲のみループを回す（仮想化）
  const int startRow = std::max(0, static_cast<int>(std::floor((dirtyRect.top() + impl_->verticalOffset) / rowH)));
  const int endRow = std::min(static_cast<int>(impl_->visibleRows.size() - 1),
                              static_cast<int>(std::floor((dirtyRect.bottom() + impl_->verticalOffset) / rowH)));

  // Hoisted out of the row loop: the container switch aggregate needs the
  // composition, and a lookup per visible row would repeat it for every layer.
  auto containerComp = safeCompositionLookup(impl_->compositionId);

  for (int i = startRow; i <= endRow; ++i) {
    int y = i * rowH;
    const auto& row = impl_->visibleRows[i];
    auto l = row.layer;
    if (row.kind == RowKind::Container) {
      const QFont previousFont = p.font();
      const int toggleX = nameStartX + row.depth * indent + 2;
      const int toggleY = y + (rowH - toggleSize) / 2;
      const bool selectedContainer = row.nodeId == impl_->selectedContainerId;
      const bool containerDropTarget =
          i == impl_->dragContainerHoverVisibleRow;
      p.fillRect(0, y, width(), rowH, selectedContainer
          ? mixColor(background, selection, 0.44)
          : mixColor(background, surface, 0.55));
      p.fillRect(0, y, 4, rowH,
                 mixColor(background, accent,
                          containerDropTarget ? 1.0 : 0.85));
      if (containerDropTarget) {
        p.setPen(QPen(mixColor(background, accent, 0.82), 1));
        p.setBrush(Qt::NoBrush);
        p.drawRect(QRect(4, y, std::max(0, width() - 5), rowH - 1));
      }
      if (row.hasChildren) {
        QPolygonF tri;
        if (row.expanded) {
          tri << QPointF(toggleX + 0.5, toggleY + 2.0)
              << QPointF(toggleX + toggleSize - 0.5, toggleY + 2.0)
              << QPointF(toggleX + toggleSize / 2.0, toggleY + toggleSize - 1.0);
        } else {
          tri << QPointF(toggleX + 2.0, toggleY + 0.5)
              << QPointF(toggleX + 2.0, toggleY + toggleSize - 0.5)
              << QPointF(toggleX + toggleSize - 1.0, toggleY + toggleSize / 2.0);
        }
        p.setPen(Qt::NoPen);
        p.setBrush(text.darker(25));
        p.drawPolygon(tri);
      }
      // The switch block is shared with the layer rows so the columns line up.
      // A container owns no state, so each cell renders the aggregate of its
      // children and stays read-only; writing happens on click. The aggregate
      // is resolved once per row instead of once per cell.
      const int switchStartX = impl_->switchStart(width());
      const GroupContainerSwitchStates states =
          containerComp ? containerComp->groupContainerSwitchStates(row.nodeId)
                        : GroupContainerSwitchStates{};
      const QPixmap* colIcons[kLayerPropertyColumnCount] = {
          &impl_->visibilityIcon, &impl_->lockIcon, &impl_->soloIcon,
          &impl_->audioIcon, &impl_->shyIcon, &impl_->parentWhipIcon};
      int curX = switchStartX;
      for (int ci = 0; ci < kLayerPropertyColumnCount; ++ci) {
        if (!impl_->columnVisible_[ci]) continue;
        const int cw = impl_->columnWidths_[ci];
        // Audio (3) and Pick Whip (5) have no container-level meaning.
        GroupContainerSwitchState state = GroupContainerSwitchState::Off;
        switch (ci) {
        case 0: state = states.visible; break;
        case 1: state = states.locked; break;
        case 2: state = states.solo; break;
        case 4: state = states.shy; break;
        default: break;
        }
        p.setOpacity(state == GroupContainerSwitchState::On
                         ? 1.0
                         : (state == GroupContainerSwitchState::Mixed ? 0.55 : 0.15));
        if (!colIcons[ci]->isNull()) {
          p.drawPixmap(QRect(curX + offset, y + offset, iconSize, iconSize),
                       *colIcons[ci]);
        }
        curX += cw;
        p.setOpacity(1.0);
        p.drawLine(curX - 1, y, curX - 1, y + rowH);
      }
      // Reserve the switch block so the label and the item count cannot run
      // underneath it.
      const int labelRight = switchStartX - 8;
      const int auxWidth = 78;
      QFont containerFont = p.font();
      containerFont.setBold(true);
      p.setFont(containerFont);
      const QFontMetrics containerMetrics(containerFont);
      p.setPen(mixColor(text, accent, 0.28));
      const int textX = toggleX + toggleSize + 6;
      const int labelWidth = std::max(20, labelRight - textX - auxWidth);
      p.drawText(textX, y, labelWidth, rowH, Qt::AlignVCenter | Qt::AlignLeft,
                 containerMetrics.elidedText(row.label, Qt::ElideRight, labelWidth));
      p.setPen(mixColor(text, surface, 0.38));
      p.drawText(labelRight - auxWidth, y, auxWidth, rowH,
                 Qt::AlignVCenter | Qt::AlignRight,
                 containerMetrics.elidedText(row.auxiliaryText, Qt::ElideRight,
                                            auxWidth - 4));
      p.setFont(previousFont);
      p.setPen(border.darker(120));
      p.drawLine(0, y + rowH, width(), y + rowH);
      continue;
    }
    if (row.kind == RowKind::Transition) {
      const bool hovered = i == impl_->hoveredLayerIndex;
      const QColor barFill = hovered ? mixColor(surface, accent, 0.30)
                                     : mixColor(surface, accent, 0.20);
      const QRect barRect(nameStartX + row.depth * indent + 4, y + 5,
                          std::max(42, width() - nameStartX - row.depth * indent - 12),
                          std::max(12, rowH - 10));
      p.fillRect(0, y, width(), rowH, background);
      p.setPen(QPen(mixColor(border, accent, 0.58), 1.0));
      p.setBrush(barFill);
      p.drawRoundedRect(barRect, 3, 3);
      p.setPen(mixColor(text, accent, 0.42));
      const QFontMetrics fm(p.font());
      p.drawText(barRect.adjusted(8, 0, -8, 0), Qt::AlignVCenter | Qt::AlignLeft,
                 fm.elidedText(row.label, Qt::ElideRight, barRect.width() - 16));
      p.setPen(border.darker(120));
      p.drawLine(0, y + rowH, width(), y + rowH);
      continue;
    }
    if (!l) continue;
    const bool isGroupRow = (row.kind == RowKind::Group ||
                            row.kind == RowKind::MaskStack ||
                            row.kind == RowKind::MatteStack);
    const bool isPropertyRow = (row.kind == RowKind::Property);
    const bool isDisplayLeafRow = (row.kind == RowKind::Mask || row.kind == RowKind::Matte);
    const bool sel = isLayerSelectedInSelectionManager(l->id());
    const bool layerSelected = sel && row.kind == RowKind::Layer;
    const bool selectionAnchor =
        layerSelected && !impl_->selectionAnchorLayerId.isNil() &&
        l->id() == impl_->selectionAnchorLayerId;
    const bool maskSelected = sel && row.kind == RowKind::Mask &&
                              impl_->selectedMaskLayerId == l->id() &&
                              impl_->selectedMaskIndex == row.propertyPath.trimmed().toInt();
    const QString propertyPath =
        (isPropertyRow && !row.propertyPath.trimmed().isEmpty())
            ? row.propertyPath
            : impl_->currentPropertyPath;
    const bool propertyFocused =
        isPropertyRow && l->id() == impl_->selectedLayerId &&
        propertyPath.compare(impl_->currentPropertyPath, Qt::CaseInsensitive) == 0;
    // Text Animator グループ行は構成要素そのものなので、レイヤー行と
    // プロパティ行の中間として同じ選択色でハイライトする。
    const bool textAnimatorGroupSelected =
        row.kind == RowKind::Group && l->id() == impl_->selectedLayerId &&
        !row.propertyPath.trimmed().isEmpty() &&
        row.propertyPath.trimmed().compare(impl_->currentPropertyPath,
                                          Qt::CaseInsensitive) == 0;
    const auto property = isPropertyRow ? l->getProperty(row.propertyPath) : nullptr;
    const bool propertyAnimatable = property && property->isAnimatable();
    bool propertyKeyframed = propertyAnimatable && property->hasKeyFrameAt(currentTime);
    // Path keyframes live in a JSON document, not in AbstractProperty keys.
    // The panel constructs currentTime with the frame number as its value.
    if (isPropertyRow &&
        row.propertyPath == QStringLiteral("shape.path.keyframes")) {
     if (auto* shape = dynamic_cast<ArtifactShapeLayer*>(l.get())) {
      const auto frames = shape->pathKeyframeFrames();
      propertyKeyframed =
          std::find(frames.begin(), frames.end(), currentTime.value()) !=
          frames.end();
     }
    }

    const QColor rowBase = background;
    const QColor rowHover = mixColor(background, text, 0.08);
    // Keep layer selection a muted blue-grey band.  It distinguishes the
    // selected layer from the warmer work-area/range colors without turning
    // the compact property table into a bright accent block.
    const QColor rowSelected(35, 62, 85);
    if (propertyFocused || textAnimatorGroupSelected) {
      p.fillRect(0, y, width(), rowH, mixColor(background, selection, 0.32));
    } else if (maskSelected) {
      p.fillRect(0, y, width(), rowH, mixColor(background, accent, 0.30));
    } else if (layerSelected) {
      QColor selectedEdge(61, 184, 234);
      selectedEdge.setAlpha(220);
      p.fillRect(0, y, width(), rowH, rowSelected);
      p.fillRect(0, y, 4, rowH, selectedEdge);

    }
    else if (i == impl_->hoveredLayerIndex) p.fillRect(0, y, width(), rowH, rowHover); // Subtle grey hover
    else p.fillRect(0, y, width(), rowH, rowBase);

    // N: ラベル色を行背景に薄く反映
    if (!isPropertyRow && !isDisplayLeafRow) {
      const int colorIdx = l->labelColorIndex();
      if (colorIdx > 0 && colorIdx < 8) {
        static const QColor kRowTintColors[] = {
          QColor(), QColor(231, 76, 60), QColor(230, 126, 34),
          QColor(241, 196, 15), QColor(46, 204, 113),
          QColor(26, 188, 156), QColor(52, 152, 219), QColor(155, 89, 182)
        };
        QColor tint = kRowTintColors[colorIdx];
        tint.setAlpha(layerSelected ? 22 : 36);
        p.fillRect(0, y, width(), rowH, tint);
      }
    }

    // E: Lock flash overlay (red tint, 300ms)
    if (impl_->lockFlashTimer_.isValid() && !impl_->lockFlashTimer_.hasExpired(300) &&
        impl_->rowViewportY(i) == impl_->lockFlashRowY_) {
      QColor flashColor(220, 60, 60, 80);
      p.fillRect(0, y, width(), rowH, flashColor);
    }

    if (impl_->dragMatteLinkMode && i == impl_->dragMatteHoverVisibleRow) {
      const bool validMatteTarget =
          (row.kind == RowKind::Layer || row.kind == RowKind::MatteStack || row.kind == RowKind::Matte);
      if (validMatteTarget) {
        p.fillRect(0, y, width(), rowH, mixColor(background, accent, 0.22));
        p.fillRect(0, y, 4, rowH, accent);
        auto comp = safeCompositionLookup(impl_->compositionId);
        const auto sourceLayer = comp ? comp->layerById(impl_->draggedLayerId) : ArtifactAbstractLayerPtr{};
        const bool blocked = !row.layer || matteDropWouldCreateCycle(comp, row.layer,
                                                                      sourceLayer ? sourceLayer->id()
                                                                                  : LayerID());
        const QString badgeText = blocked ? QStringLiteral("MATTE BLOCKED")
                                          : (row.kind == RowKind::MatteStack
                                                 ? QStringLiteral("ADD MATTE")
                                                 : QStringLiteral("MATTE LINK"));
        QFont badgeFont = p.font();
        badgeFont.setBold(true);
        badgeFont.setPointSizeF(std::max<qreal>(7.0, badgeFont.pointSizeF() - 1.0));
        p.setFont(badgeFont);
        const QFontMetrics fm(badgeFont);
        const int badgeW = fm.horizontalAdvance(badgeText) + 18;
        const QRect badgeRect(width() - badgeW - 10, y + 5, badgeW, rowH - 10);
        QColor badgeFill = blocked ? QColor(160, 76, 76) : accent;
        badgeFill.setAlpha(220);
        p.setPen(blocked ? QColor(95, 38, 38) : accent.darker(180));
        p.setBrush(badgeFill);
        p.drawRoundedRect(badgeRect, 4, 4);
        p.setPen(blocked ? QColor(255, 236, 236) : mixColor(background, text, 0.95));
        p.drawText(badgeRect.adjusted(8, 0, -8, 0), Qt::AlignVCenter | Qt::AlignLeft, badgeText);
      }
    }
    if (impl_->dragMatteLinkMode) {
      auto comp = safeCompositionLookup(impl_->compositionId);
      const auto sourceLayer =
          comp ? comp->layerById(impl_->draggedLayerId) : ArtifactAbstractLayerPtr{};
      if (sourceLayer && row.layer && row.layer->id() == sourceLayer->id()) {
        QColor sourceTint = mixColor(background, accent, 0.16);
        sourceTint.setAlpha(96);
        p.fillRect(0, y, width(), rowH, sourceTint);
        p.fillRect(0, y, 4, rowH, accent.lighter(120));

        QFont badgeFont = p.font();
        badgeFont.setBold(true);
        badgeFont.setPointSizeF(std::max<qreal>(7.0, badgeFont.pointSizeF() - 1.0));
        p.setFont(badgeFont);
        const QFontMetrics fm(badgeFont);
        const QString badgeText = QStringLiteral("MATTE SOURCE");
        const int badgeW = fm.horizontalAdvance(badgeText) + 18;
        const QRect badgeRect(width() - badgeW - 10, y + 5, badgeW, rowH - 10);
        QColor badgeFill = accent.darker(150);
        badgeFill.setAlpha(210);
        p.setPen(accent.darker(180));
        p.setBrush(badgeFill);
        p.drawRoundedRect(badgeRect, 4, 4);
        p.setPen(mixColor(background, text, 0.96));
        p.drawText(badgeRect.adjusted(8, 0, -8, 0), Qt::AlignVCenter | Qt::AlignLeft,
                   badgeText);
      }
    }

    if (isPropertyRow) {
      if (propertyFocused) {
        QColor focusStrip = accent;
        focusStrip.setAlpha(propertyKeyframed ? 180 : 110);
        p.fillRect(0, y, 3, rowH, focusStrip);
      } else if (propertyKeyframed) {
        QColor keyStrip = accent.lighter(120);
        keyStrip.setAlpha(96);
        p.fillRect(0, y, 2, rowH, keyStrip);
      }
    }

    if (maskSelected) {
      p.fillRect(0, y, 4, rowH, accent);
    } else if (selectionAnchor) {
      QColor anchorColor = mixColor(background, accent, 0.90);
      anchorColor.setAlpha(230);
      p.fillRect(0, y, 3, rowH, anchorColor);
    }

    // Q: Undo/redo flash overlay
    if (impl_->undoFlashTimer_.isValid() && !impl_->undoFlashTimer_.hasExpired(400)) {
      if (impl_->undoFlashLayerIds_.contains(l->id())) {
        QColor flashColor = accent;
        flashColor.setAlpha(60);
        p.fillRect(0, y, 4, rowH, flashColor);
      }
    }

    p.setPen(border.darker(120));
    p.drawLine(0, y + rowH, width(), y + rowH);

    if (isGroupRow) {
      const int toggleX = nameStartX + row.depth * indent + 2;
      const int textX = row.hasChildren ? (toggleX + toggleSize + 6) : (nameStartX + row.depth * indent + 4);
      if (timelineIsGroupLayerResolved(row.layer)) {
        p.fillRect(0, y, 4, rowH, mixColor(background, accent, 0.85));
        p.fillRect(4, y + 1, 2, rowH - 2, mixColor(background, accent, 0.45));
      }
      if (row.hasChildren) {
        const int toggleY = y + (rowH - toggleSize) / 2;
        QPolygonF tri;
        if (row.expanded) {
          tri << QPointF(toggleX + 0.5, toggleY + 2.0)
              << QPointF(toggleX + toggleSize - 0.5, toggleY + 2.0)
              << QPointF(toggleX + toggleSize / 2.0, toggleY + toggleSize - 1.0);
        } else {
          tri << QPointF(toggleX + 2.0, toggleY + 0.5)
              << QPointF(toggleX + 2.0, toggleY + toggleSize - 0.5)
              << QPointF(toggleX + toggleSize - 1.0, toggleY + toggleSize / 2.0);
        }
        p.setPen(Qt::NoPen);
        p.setBrush(text.darker(25));
        p.drawPolygon(tri);
      }
      const QString groupAux = row.kind == RowKind::Group ? QString() : row.auxiliaryText.trimmed();
      if (!groupAux.isEmpty()) {
        const QFontMetrics fm(p.font());
        const int badgeW = std::min(96, std::max(54, fm.horizontalAdvance(groupAux) + 16));
        const QRect badgeRect(width() - badgeW - 8, y + 5, badgeW, rowH - 10);
        p.setPen(layerSelected ? accent.darker(180) : border);
        p.setBrush(toneBadgeFill(row.auxiliaryTone, background, surface, accent));
        p.drawRoundedRect(badgeRect, 4, 4);
        p.setPen(toneBadgeText(row.auxiliaryTone, text, accent));
        p.drawText(badgeRect.adjusted(8, 0, -8, 0), Qt::AlignVCenter | Qt::AlignLeft,
                   fm.elidedText(groupAux, Qt::ElideRight, badgeRect.width() - 16));
      }
      const QColor groupText = maskSelected ? accent.lighter(135)
                                             : (timelineIsGroupLayerResolved(row.layer)
                                                   ? mixColor(text, accent, 0.28)
                                                   : (row.auxiliaryTone == LayerPresentationBadgeTone::Neutral
                                                   ? text
                                                   : mixColor(text, accent, 0.18)));
      p.setPen(groupText);
      const int groupTextWidth = std::max(20, width() - textX - 8 - (groupAux.isEmpty() ? 0 : 100));
      p.drawText(textX, y, groupTextWidth, rowH, Qt::AlignVCenter | Qt::AlignLeft, row.label);
      continue;
    }

    int curX = impl_->switchStart(width());
    if (!isPropertyRow && !isDisplayLeafRow) {
      const int colCount = kLayerPropertyColumnCount;
      const QPixmap* colIcons[colCount] = {&impl_->visibilityIcon, &impl_->lockIcon, &impl_->soloIcon, &impl_->audioIcon, &impl_->shyIcon, &impl_->parentWhipIcon};
      const auto colOpacity = [&](int ci) -> double {
        if (ci == 0) return l->isVisible() ? 1.0 : 0.3;
        if (ci == 1) return l->isLocked() ? 1.0 : 0.15;
        if (ci == 2) return l->isSolo() ? 1.0 : 0.15;
        if (ci == 3) return 0.15;
        if (ci == 4) return l->isShy() ? 1.0 : 0.15;
        if (ci == 5) return l->hasParent() ? 1.0 : 0.35;
        return 1.0;
      };
      for (int ci = 0; ci < colCount; ++ci) {
        if (!impl_->columnVisible_[ci]) continue;
        const int cw = impl_->columnWidths_[ci];
        p.setOpacity(colOpacity(ci));
        if (!colIcons[ci]->isNull()) {
          p.drawPixmap(QRect(curX + offset, y + offset, iconSize, iconSize), *colIcons[ci]);
        }
        // Pick Whip hover highlight
        if (ci == 5 && i == impl_->pickWhipHoverRow_) {
          auto comp = safeCompositionLookup(impl_->compositionId);
          const auto sourceLayer =
              comp ? comp->layerById(impl_->pickWhipSourceLayerId_) : ArtifactAbstractLayerPtr{};
          const bool blocked =
              !row.layer || !sourceLayer ||
              wouldCreateCycle(sourceLayer->id(), row.layer->id());
          const QString badgeText = blocked ? QStringLiteral("PARENT BLOCKED")
                                            : QStringLiteral("PARENT LINK");
          p.fillRect(curX, y, cw, rowH, QColor(255, 255, 255, 25));
          p.setPen(QPen(QColor(255, 255, 255, 80), 1));
          p.drawRect(curX + 2, y + 2, cw - 4, rowH - 4);

          QFont badgeFont = p.font();
          badgeFont.setBold(true);
          badgeFont.setPointSizeF(std::max<qreal>(7.0, badgeFont.pointSizeF() - 1.0));
          p.setFont(badgeFont);
          const QFontMetrics fm(badgeFont);
          const int badgeW = fm.horizontalAdvance(badgeText) + 18;
          const QRect badgeRect(width() - badgeW - 10, y + 5, badgeW, rowH - 10);
          QColor badgeFill = blocked ? QColor(160, 76, 76) : accent;
          badgeFill.setAlpha(220);
          p.setPen(blocked ? QColor(95, 38, 38) : accent.darker(180));
          p.setBrush(badgeFill);
          p.drawRoundedRect(badgeRect, 4, 4);
          p.setPen(blocked ? QColor(255, 236, 236) : mixColor(background, text, 0.95));
          p.drawText(badgeRect.adjusted(8, 0, -8, 0), Qt::AlignVCenter | Qt::AlignLeft, badgeText);
          p.setFont(font());
        }
        curX += cw;
        p.setOpacity(1.0);
        p.drawLine(curX - 1, y, curX - 1, y + rowH);
      }
    } else {
      curX = nameStartX;
    }

    curX = nameStartX;
    // カラーラベルインジケータ
    if (!isPropertyRow && !isDisplayLeafRow) {
      const int colorIdx = l->labelColorIndex();
      if (colorIdx > 0 && colorIdx < 8) {
        static const QColor kLabelDotColors[] = {
          QColor(),
          QColor(231, 76, 60),
          QColor(230, 126, 34),
          QColor(241, 196, 15),
          QColor(46, 204, 113),
          QColor(26, 188, 156),
          QColor(52, 152, 219),
          QColor(155, 89, 182)
        };
        p.setPen(Qt::NoPen);
        p.setBrush(kLabelDotColors[colorIdx]);
        const int dotSize = 6;
        const int dotX = curX + 3;
        const int dotY = y + (rowH - dotSize) / 2;
        p.drawEllipse(dotX, dotY, dotSize, dotSize);
      }
    }

    // ブックマークバッジ
    if (!isPropertyRow && !isDisplayLeafRow) {
      for (auto it = impl_->layerBookmarks.constBegin(); it != impl_->layerBookmarks.constEnd(); ++it) {
        if (it.value() == l->id()) {
          const int badgeX = curX + 2;
          const int badgeSize = 14;
          const QRect badgeRect(badgeX, y + (rowH - badgeSize) / 2, badgeSize, badgeSize);
          p.setPen(Qt::NoPen);
          p.setBrush(mixColor(background, accent, 0.55));
          p.drawRoundedRect(badgeRect, 3, 3);
          p.setPen(mixColor(background, text, 0.90));
          QFont bf = p.font();
          bf.setPointSizeF(std::max<qreal>(7.0, bf.pointSizeF() - 2.0));
          bf.setBold(true);
          p.setFont(bf);
          p.drawText(badgeRect, Qt::AlignCenter, QString::number(it.key()));
          break;
        }
      }
    }

    // Name
    const int nameX = nameStartX + row.depth * indent;
    if ((row.kind == RowKind::Layer || isGroupRow) && row.hasChildren) {
      const int tx = nameX + 2;
      const int ty = y + (rowH - toggleSize) / 2;
      QPolygonF tri;
      if (row.expanded) {
        tri << QPointF(tx + 0.5, ty + 2.0)
            << QPointF(tx + toggleSize - 0.5, ty + 2.0)
            << QPointF(tx + toggleSize / 2.0, ty + toggleSize - 1.0);
      } else {
        tri << QPointF(tx + 2.0, ty + 0.5)
            << QPointF(tx + 2.0, ty + toggleSize - 0.5)
            << QPointF(tx + toggleSize - 1.0, ty + toggleSize / 2.0);
      }
      p.setPen(Qt::NoPen);
      p.setBrush(text.darker(28));
      p.drawPolygon(tri);
    }

    p.setPen(text);
    int textX = nameX + ((row.hasChildren && (row.kind == RowKind::Layer || isGroupRow)) ? 16 : 4);
    if (row.kind == RowKind::Layer) {
      const QRect layerTypeIconRect(textX, y + (rowH - kLayerTypeIconSize) / 2,
                                    kLayerTypeIconSize, kLayerTypeIconSize);
      const QIcon& layerTypeIcon = impl_->iconForLayerKind(layerIconKindForLayer(l));
      if (!layerTypeIcon.isNull()) {
        p.setOpacity(layerSelected ? 1.0 : 0.90);
        p.drawPixmap(layerTypeIconRect, layerTypeIcon.pixmap(layerTypeIconRect.size()));
        p.setOpacity(1.0);
      } else {
        p.setPen(QPen(layerSelected ? accent.darker(180) : border, 1.0));
        p.setBrush(mixColor(background, accent, 0.24));
        p.drawRoundedRect(layerTypeIconRect.adjusted(1, 1, -1, -1), 2, 2);
      }
      textX += kLayerTypeIconSize + kLayerTypeIconGap;
      p.setPen(text);
      if (impl_->collaborationLockedLayerIds.contains(l->id())) {
        const int iconX = textX;
        const int iconY = y + (rowH - 12) / 2;
        const QColor collaborationLockColor = QColor(235, 170, 78);
        p.setPen(QPen(collaborationLockColor, 1.5));
        p.setBrush(Qt::NoBrush);
        p.drawArc(QRect(iconX + 3, iconY, 8, 8), 0, 180 * 16);
        p.drawRoundedRect(QRect(iconX + 1, iconY + 5, 12, 8), 1.5, 1.5);
        p.setPen(text);
        textX += 16;
      }
    }
    const bool showInlineCombos = row.kind == RowKind::Layer &&
                                  showLayerMetadata(width());
    const int parentRectX = width() - kInlineComboReserve;
    const QRect parentRect(parentRectX, y + kInlineComboMarginY, kInlineParentWidth, kInlineComboHeight);
    const QRect blendRect(parentRect.right() + kInlineComboGap, y + kInlineComboMarginY, kInlineBlendWidth, kInlineComboHeight);

    auto drawInlineCombo = [&](const QRect& r, const QString& label) {
     p.setPen(layerSelected ? accent.darker(180) : border);
     p.setBrush(layerSelected ? mixColor(background, accent, 0.22) : mixColor(background, surface, 0.28));
     p.drawRoundedRect(r, 3, 3);
     p.setPen(layerSelected ? mixColor(text, accent, 0.48) : mixColor(text, accent, 0.16));
     p.drawText(r.adjusted(6, 0, -16, 0), Qt::AlignVCenter | Qt::AlignLeft, p.fontMetrics().elidedText(label, Qt::ElideRight, r.width() - 20));
    };

    if (showInlineCombos) {
     const QString parentId = l->parentLayerId().toString();
     QString parentName = QStringLiteral("None");
     if (!parentId.isEmpty()) {
      if (auto comp = safeCompositionLookup(impl_->compositionId)) {
       for (const auto& candidate : comp->allLayer()) {
        if (candidate && candidate->id().toString() == parentId) {
         parentName = candidate->layerName();
         break;
        }
       }
      }
     }
     drawInlineCombo(parentRect, parentName);
     drawInlineCombo(blendRect, blendModeToText(l->layerBlendType()));
    }
    if (isPropertyRow) {
     const QRect keyframeRect = propertyKeyframeMarkerRect(width(), y, rowH);
     const QRect valueRect = propertyValueRect(width(), y, rowH);
     const int labelX = std::min(textX + 4, std::max(12, valueRect.left() - 100));
     const int textWidth = std::max(0, valueRect.left() - labelX - 8);
     p.setPen(propertyFocused ? accent.lighter(130) : text);
     p.drawText(QRect(labelX, y, textWidth, rowH), Qt::AlignVCenter | Qt::AlignLeft,
                p.fontMetrics().elidedText(row.label, Qt::ElideRight, textWidth));
     if (property) {
      QVariant value = property->interpolateValue(currentTime);
      if (!value.isValid()) value = property->getValue();
      if (impl_->valueEditDragging && impl_->valueEditRow == i) {
        value = impl_->valueEditPreview;
      }
      QString valueText;
      if (value.metaType().id() == QMetaType::Bool) {
       valueText = value.toBool() ? QStringLiteral("On") : QStringLiteral("Off");
      } else {
       bool numeric = false;
       const double number = value.toDouble(&numeric);
       valueText = numeric ? QString::number(number, 'g', 6) : value.toString();
      }
      p.setPen(l->isLocked() ? text.darker(150) : accent.lighter(125));
      p.drawText(valueRect.adjusted(4, 0, -4, 0), Qt::AlignVCenter | Qt::AlignRight,
                 p.fontMetrics().elidedText(valueText, Qt::ElideRight, valueRect.width() - 8));
      if (propertyAnimatable) {
       const QRect clockRect(keyframeRect.left() - 21, y + (rowH - 14) / 2, 14, 14);
       const bool animated = property->hasKeyFrames();
       p.setOpacity(animated ? 1.0 : 0.35);
       p.drawPixmap(clockRect, impl_->animationIcon);
       p.setOpacity(1.0);
      }
     }
     if (propertyAnimatable) {
      const QRectF marker = QRectF(keyframeRect).adjusted(2.0, 2.0, -2.0, -2.0);
      QPolygonF diamond;
      diamond << QPointF(marker.center().x(), marker.top())
              << QPointF(marker.right(), marker.center().y())
              << QPointF(marker.center().x(), marker.bottom())
              << QPointF(marker.left(), marker.center().y());
      p.setPen(QPen(propertyKeyframed ? QColor("#F5BC55") : text.darker(145), 1.4));
      p.setBrush(propertyKeyframed ? QColor("#F5BC55") : Qt::NoBrush);
      p.drawPolygon(diamond);
     }
    } else if (isDisplayLeafRow) {
     const int leafBadgeW = 84;
     const QRect badgeRect(width() - leafBadgeW - 8, y + 5, leafBadgeW, rowH - 10);
     p.setPen(layerSelected ? accent.darker(180) : border);
     p.setBrush(mixColor(background, surface, 0.30));
     p.drawRoundedRect(badgeRect, 4, 4);
     p.setPen(mixColor(text.darker(120), accent, 0.22));
     p.drawText(badgeRect.adjusted(8, 0, -8, 0), Qt::AlignVCenter | Qt::AlignLeft,
                row.auxiliaryText.isEmpty()
                    ? (row.kind == RowKind::Mask ? QStringLiteral("Mask")
                                                 : QStringLiteral("Matte"))
                    : row.auxiliaryText);
      const int labelWidth = std::max(20, badgeRect.left() - textX - 10);
      p.setPen(mixColor(text, accent, 0.10));
      p.drawText(textX + 4, y, labelWidth, rowH, Qt::AlignVCenter | Qt::AlignLeft, row.label);
    } else {
     const auto matteRefs = l->matteReferences();
     const bool hasMatteRefs = !matteRefs.empty();
     bool matteBroken = false;
     if (hasMatteRefs) {
      auto comp = safeCompositionLookup(impl_->compositionId);
      for (const auto& ref : matteRefs) {
       if (!ref.enabled) {
        continue;
       }
       if (ref.sourceLayerId.isNil() || ref.sourceLayerId == l->id()) {
        matteBroken = true;
        break;
       }
       auto sourceLayer = comp ? comp->layerById(ref.sourceLayerId) : ArtifactAbstractLayerPtr{};
       if (!sourceLayer || matteDropWouldCreateCycle(comp, sourceLayer, l->id())) {
        matteBroken = true;
        break;
       }
      }
     }
     const auto variants = l->getVariants();
     const int variantChipW = variants.size() > 1 ? kVariantChipWidth : 0;
     const QFontMetrics fm(p.font());
     const int iconGap = hasMatteRefs ? 18 : 0;
     const QString layerName = l->layerName();
     const QString matteBadgeText = hasMatteRefs ? matteSourceBadgeLabel(safeCompositionLookup(impl_->compositionId), l)
                                                 : QString();
     const int matteBadgeW = hasMatteRefs
                                 ? std::min(160, std::max(66, fm.horizontalAdvance(matteBadgeText) + 16))
                                 : 0;
     const int matteBadgeX = textX + 4 + 18;
     const QRect matteBadgeRect(matteBadgeX, y + 5, matteBadgeW, rowH - 10);
     const int layerTextX = hasMatteRefs ? (matteBadgeRect.right() + 8) : (textX + 4 + iconGap);
     if (hasMatteRefs) {
      const QRect iconRect(textX + 4, y + 6, 14, 14);
      const QIcon& matteIcon = matteBroken ? impl_->iconLinkOff : impl_->iconLink;
      if (!matteIcon.isNull()) {
        p.setOpacity(matteBroken ? 0.95 : 1.0);
        p.drawPixmap(iconRect, matteIcon.pixmap(iconRect.size()));
        p.setOpacity(1.0);
      } else {
        p.setPen(QPen(matteBroken ? accent.darker(120) : border, 1.2));
        p.setBrush(mixColor(background, accent, matteBroken ? 0.18 : 0.10));
        p.drawEllipse(iconRect);
      }
      p.setPen(matteBroken ? accent.darker(130) : text.darker(118));
      p.setBrush(matteBroken ? mixColor(background, accent, 0.20) : mixColor(background, surface, 0.26));
      p.drawRoundedRect(matteBadgeRect, 4, 4);
      p.setPen(matteBroken ? accent.lighter(120) : text);
      p.drawText(matteBadgeRect.adjusted(8, 0, -8, 0), Qt::AlignVCenter | Qt::AlignLeft,
                 fm.elidedText(matteBadgeText, Qt::ElideRight, matteBadgeRect.width() - 16));
     }
     p.setPen(layerSelected ? text.lighter(110) : text);
     const int nameWidth = std::max(0, impl_->switchStart(width()) - layerTextX - variantChipW - 10);
     p.drawText(layerTextX, y, nameWidth, rowH, Qt::AlignVCenter | Qt::AlignLeft,
                fm.elidedText(layerName, Qt::ElideRight, nameWidth));

     const QRect chipRect = variantChipRect(QRect(0, y, width(), rowH), l,
                                            showInlineCombos, rowH);
     if (!chipRect.isEmpty()) {
     const QString chipText = QStringLiteral("%1 ▾").arg(variantChipText(l));
     p.save();
     p.setFont(QFont("Inter", 8, QFont::Bold));
     p.setBrush(surface);
     p.setPen(layerSelected ? accent.darker(180) : border);
     p.drawRoundedRect(chipRect, 4, 4);
     p.setPen(text);
     const QFontMetrics chipFm(p.font());
     const QString elidedChip = chipFm.elidedText(chipText, Qt::ElideRight, chipRect.width() - 8);
     p.drawText(chipRect.adjusted(6, 0, -6, 0), Qt::AlignVCenter | Qt::AlignLeft, elidedChip);
     p.restore();
     }
    }
   }

   if (!impl_->draggedLayerId.isNil() && impl_->dragInsertVisibleRow >= 0) {
     const int lineY = std::clamp(static_cast<int>(std::floor(impl_->dragInsertVisibleRow * rowH - impl_->verticalOffset)), 1, std::max(1, height() - 2));
    QPen pen(accent, 2);
    p.setPen(pen);
    p.drawLine(0, lineY, width(), lineY);

    p.setPen(Qt::NoPen);
    p.setBrush(accent);
    const int markerSize = 6;
    p.drawEllipse(QPoint(markerSize, lineY), markerSize / 2, markerSize / 2);
    p.drawEllipse(QPoint(std::max(markerSize, width() - markerSize), lineY), markerSize / 2, markerSize / 2);
  }

  p.restore();

   // Composition/frame status belongs to the timeline footer. Do not paint
   // a status overlay here: it obscures editable rows without reserving space.

 }

void ArtifactLayerPanelWidget::dragEnterEvent(QDragEnterEvent* e)
  {
  const QMimeData* mime = e->mimeData();
  if (mime && mime->hasFormat(kLayerReorderMimeType)) {
    e->acceptProposedAction();
    update();
    return;
  }
  if (mime && mime->hasFormat(QStringLiteral("application/x-artifact-parent-link"))) {
    e->acceptProposedAction();
    update();
    return;
  }
  if (mime->hasUrls()) {
    for (const auto& url : mime->urls()) {
        if (url.isLocalFile()) {
         const QString filePath = url.toLocalFile();
         const LayerType type = inferLayerTypeFromFile(filePath);
         if (type == LayerType::Image || type == LayerType::Video || type == LayerType::Audio || type == LayerType::Shape) {
           e->acceptProposedAction();
           update();
           return;
         }
       }
     }
   }
   if (mime->hasText()) {
     const QStringList paths = mime->text().split(QStringLiteral("\n"), Qt::SkipEmptyParts);
     for (const QString& path : paths) {
       const QString trimmed = path.trimmed();
       if (!trimmed.isEmpty()) {
         const LayerType type = inferLayerTypeFromFile(trimmed);
         if (type == LayerType::Image || type == LayerType::Video || type == LayerType::Audio || type == LayerType::Shape) {
           e->acceptProposedAction();
           update();
           return;
         }
       }
     }
   }
   e->ignore();
 }

 void ArtifactLayerPanelWidget::dragMoveEvent(QDragMoveEvent* e)
 {
 const QMimeData* mime = e->mimeData();
  if (mime && mime->hasFormat(kLayerReorderMimeType)) {
    const int hoverRow = impl_->rowIndexFromViewportY(
        static_cast<int>(e->position().y()));
    if (hoverRow >= 0 && hoverRow < impl_->visibleRows.size() &&
        impl_->visibleRows[hoverRow].kind == RowKind::Container) {
      impl_->dragContainerHoverVisibleRow = hoverRow;
      impl_->dragInsertVisibleRow = -1;
    } else {
      impl_->dragContainerHoverVisibleRow = -1;
      impl_->dragInsertVisibleRow = impl_->insertionVisibleRowForY(
          static_cast<int>(e->position().y() + impl_->verticalOffset));
    }
    e->acceptProposedAction();
    update();
    return;
  }
  if (mime && mime->hasFormat(QStringLiteral("application/x-artifact-parent-link"))) {
    const int idx = impl_->rowIndexFromViewportY(static_cast<int>(e->position().y()));
    impl_->pickWhipHoverRow_ = idx;
    if (idx >= 0 && idx < impl_->visibleRows.size()) {
      const LayerID sourceId(QString::fromUtf8(mime->data(QStringLiteral("application/x-artifact-parent-link"))));
      auto target = impl_->visibleRows[idx].layer;
      if (target && target->id() != sourceId && !wouldCreateCycle(sourceId, target->id())) {
        e->acceptProposedAction();
        update();
        return;
      }
    }
    e->ignore();
    update();
    return;
  }
  if (mime && (mime->hasUrls() || mime->hasText())) {
    e->acceptProposedAction();
  } else {
     e->ignore();
   }
 }

 void ArtifactLayerPanelWidget::dragLeaveEvent(QDragLeaveEvent* e)
 {
  e->accept();
  impl_->dragInsertVisibleRow = -1;
  impl_->dragContainerHoverVisibleRow = -1;
  impl_->dragMatteHoverVisibleRow = -1;
  impl_->pickWhipHoverRow_ = -1;
  setToolTip(QString());
  update();  // ビジュアルフィードバック解除
 }

 void ArtifactLayerPanelWidget::dropEvent(QDropEvent* event)
 {
  const QMimeData* mime = event->mimeData();
  if (!mime) {
    event->ignore();
    return;
  }

 if (mime->hasFormat(kLayerReorderMimeType)) {
    auto* svc = ArtifactProjectService::instance();
    auto comp = safeCompositionLookup(impl_->compositionId);

    // MIME からドラッグ中のレイヤーIDを取得（impl_->draggedLayerId は別インスタンスでは無効）
    const LayerID dragLayerId = LayerID(QString::fromUtf8(mime->data(kLayerReorderMimeType)));
    const int dropRow = impl_->rowIndexFromViewportY(
        static_cast<int>(event->position().y()));
    if (comp && !dragLayerId.isNil() && dropRow >= 0 &&
        dropRow < impl_->visibleRows.size() &&
        impl_->visibleRows[dropRow].kind == RowKind::Container) {
      const auto* sourceNode =
          comp->nodeStore().node(dragLayerId.toString());
      const QString previousParentId = sourceNode ? sourceNode->parentId : QString{};
      const QString targetParentId = impl_->visibleRows[dropRow].nodeId;
      if (sourceNode && previousParentId != targetParentId &&
          applyLayerPanelCommand(std::make_unique<SetLayerNodeParentCommand>(
              comp, dragLayerId, previousParentId, targetParentId))) {
        updateLayout();
      }
      impl_->clearDragState();
      event->acceptProposedAction();
      update();
      return;
    }

    if (svc && comp && !dragLayerId.isNil()) {
      QVector<LayerID> visibleLayerIds;
      visibleLayerIds.reserve(impl_->visibleRows.size());
      for (const auto& row : impl_->visibleRows) {
        if (row.kind == RowKind::Layer && row.layer) {
          visibleLayerIds.push_back(row.layer->id());
        }
      }

      const auto allLayers = comp->allLayer();
      int oldIndex = -1;
      for (int i = 0; i < allLayers.size(); ++i) {
        if (allLayers[i] && allLayers[i]->id() == dragLayerId) {
          oldIndex = i;
          break;
        }
      }

      if (oldIndex >= 0 && !visibleLayerIds.isEmpty()) {
        // ドラッグ中のレイヤーを除いた可視レイヤーリスト
        QVector<LayerID> remainingVisibleLayerIds;
        remainingVisibleLayerIds.reserve(visibleLayerIds.size());
        for (const auto& layerId : visibleLayerIds) {
          if (layerId != dragLayerId) {
            remainingVisibleLayerIds.push_back(layerId);
          }
        }

        // ドラッグ中のレイヤーを除いた中での挿入位置
        const int targetVisibleIndex = std::clamp(
          impl_->layerCountBeforeVisibleRowExcluding(impl_->dragInsertVisibleRow, dragLayerId),
          0,
          static_cast<int>(remainingVisibleLayerIds.size()));

        int newIndex = static_cast<int>(remainingVisibleLayerIds.size()) -
                       targetVisibleIndex;

        newIndex = std::clamp(newIndex, 0, std::max(0, static_cast<int>(allLayers.size()) - 1));
         if (newIndex != oldIndex) {
          auto layer = comp->layerById(dragLayerId);
          auto cmd = std::make_unique<MoveLayerIndexCommand>(
              comp, layer, oldIndex, newIndex);
          if (auto *undo = UndoManager::instance();
              undo && undo->push(std::move(cmd))) {
            updateLayout();
          }
         }
      }
    }
    impl_->clearDragState();
    event->acceptProposedAction();
    update();
    return;
  }

  // Pick Whip parent-link drop
  if (mime->hasFormat("application/x-artifact-parent-link")) {
    const int dropIdx = impl_->rowIndexFromViewportY(static_cast<int>(event->position().y()));
    if (dropIdx >= 0 && dropIdx < impl_->visibleRows.size()) {
      LayerID sourceId(QString::fromUtf8(mime->data(QStringLiteral("application/x-artifact-parent-link"))));
      auto target = impl_->visibleRows[dropIdx].layer;
      if (target && target->id() != sourceId && !wouldCreateCycle(sourceId, target->id())) {
        auto* svc = ArtifactProjectService::instance();
        if (svc) {
          svc->clearLayerParentInCurrentComposition(sourceId);
          svc->setLayerParentInCurrentComposition(sourceId, target->id());
        }
      }
    }
    impl_->pickWhipHoverRow_ = -1;
    event->acceptProposedAction();
    update();
    return;
  }

  QStringList validPaths = collectTimelineDroppedPaths(mime);

  if (validPaths.isEmpty()) {
    event->ignore();
    return;
  }

  importTimelineDroppedPaths(validPaths);

  event->acceptProposedAction();

  if (mime->hasFormat(QStringLiteral("application/x-artifact-effect-add"))) {
    const int row = impl_->rowIndexFromViewportY(static_cast<int>(event->position().y()));
    if (row >= 0 && row < impl_->visibleRows.size() &&
        impl_->visibleRows[row].kind == RowKind::Layer && impl_->visibleRows[row].layer) {
      auto* service = ArtifactEffectService::instance();
      if (service) {
        const EffectID effectId(QString::fromUtf8(mime->data(QStringLiteral("application/x-artifact-effect-add"))));
        const auto result = service->addEffectToLayer(impl_->visibleRows[row].layer->id(), effectId);
        if (result.success) {
          event->acceptProposedAction();
          update();
          return;
        }
      }
    }
    event->ignore();
    return;
  }

}

bool ArtifactLayerPanelWidget::wouldCreateCycle(const LayerID& childId, const LayerID& parentId) const {
  auto comp = safeCompositionLookup(impl_->compositionId);
  if (!comp) return true;
  LayerID cursor = parentId;
  int guard = 0;
  while (!cursor.isNil() && guard++ < 1024) {
    if (cursor == childId) return true;
    auto layer = comp->layerById(cursor);
    cursor = layer ? layer->parentLayerId() : LayerID();
  }
  return false;
}

 // ============================================================================
 // ArtifactLayerTimelinePanelWrapper Implementation
 // ============================================================================

class ArtifactLayerTimelinePanelWrapper::Impl
{
public:
  ArtifactLayerPanelHeaderWidget* header = nullptr;
  ArtifactLayerPanelWidget* panel = nullptr;
  CompositionID id;
};

 W_OBJECT_IMPL(ArtifactLayerTimelinePanelWrapper)

 ArtifactLayerTimelinePanelWrapper::ArtifactLayerTimelinePanelWrapper(QWidget* parent)
  : QWidget(parent), impl_(new Impl)
 {
  setAcceptDrops(true);
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0,0,0,0);
  layout->setSpacing(0);

 impl_->header = new ArtifactLayerPanelHeaderWidget();
 impl_->panel = new ArtifactLayerPanelWidget();
  impl_->panel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

  auto* wheelFilter = new LayerPanelWheelFilter(impl_->panel, this);
  this->installEventFilter(wheelFilter);
  impl_->header->installEventFilter(wheelFilter);

  layout->addWidget(impl_->header);
  layout->addWidget(impl_->panel, 1);

  QObject::connect(impl_->header, &ArtifactLayerPanelHeaderWidget::shyToggled,
                   impl_->panel, &ArtifactLayerPanelWidget::setShyHidden);
  if (auto* selectionButton = impl_->header->selectionMenuButton()) {
    QObject::connect(selectionButton, &QPushButton::clicked, this, [this, selectionButton]() {
      auto* svc = ArtifactProjectService::instance();
      auto comp = svc ? svc->currentComposition().lock() : ArtifactCompositionPtr{};
      if (!svc || !comp) {
        return;
      }

      QMenu menu(impl_->panel);
      QMenu* hierarchyMenu = menu.addMenu(tt("layer_panel.menu_scope", "Hierarchy Scope"));
      QAction* allLayersAction = hierarchyMenu->addAction(tt("layer_panel.menu_scope_all", "All Layers"));
      QAction* parentLayersAction = hierarchyMenu->addAction(tt("layer_panel.menu_scope_parents", "Parent Layers"));
      QAction* childLayersAction = hierarchyMenu->addAction(tt("layer_panel.menu_scope_children", "Child Layers"));
      QAction* rootLayersAction = hierarchyMenu->addAction(tt("layer_panel.menu_scope_roots", "Root Layers"));
      const auto hierarchyFilter = impl_->panel->hierarchyFilter();
      const auto configureHierarchyAction = [hierarchyFilter](QAction* action,
                                                               TimelineLayerHierarchyFilter filter) {
        action->setCheckable(true);
        action->setChecked(hierarchyFilter == filter);
      };
      configureHierarchyAction(allLayersAction, TimelineLayerHierarchyFilter::AllLayers);
      configureHierarchyAction(parentLayersAction, TimelineLayerHierarchyFilter::ParentLayers);
      configureHierarchyAction(childLayersAction, TimelineLayerHierarchyFilter::ChildLayers);
      configureHierarchyAction(rootLayersAction, TimelineLayerHierarchyFilter::RootLayers);

      const LayerID selectedId = impl_->panel->selectedLayerId();
      auto layer = selectedId.isNil() ? ArtifactAbstractLayerPtr{} : comp->layerById(selectedId);
      if (layer) {
        menu.addSeparator();
        buildSelectedLayerMenu(
          &menu, layer,
          [this]() { impl_->panel->setFocus(Qt::OtherFocusReason); },
          [this]() { impl_->panel->setFocus(Qt::OtherFocusReason); },
          [this](bool visible) {
            if (auto* service = ArtifactProjectService::instance()) {
              auto comp = service->currentComposition().lock();
              if (comp) {
                if (auto l = comp->layerById(impl_->panel->selectedLayerId())) {
                  if (applyLayerPanelCommand(
                          std::make_unique<SetLayerVisibilityCommand>(l, visible))) {
                    impl_->panel->updateLayout();
                  }
                }
              }
            }
          },
          [this](bool locked) {
            if (auto* service = ArtifactProjectService::instance()) {
              auto comp = service->currentComposition().lock();
              if (comp) {
                if (auto l = comp->layerById(impl_->panel->selectedLayerId())) {
                  if (applyLayerPanelCommand(
                          std::make_unique<SetLayerLockCommand>(l, locked))) {
                    impl_->panel->updateLayout();
                  }
                }
              }
            }
          },
          [this](bool solo) {
            if (auto* service = ArtifactProjectService::instance()) {
              auto comp = service->currentComposition().lock();
              if (comp) {
                if (auto l = comp->layerById(impl_->panel->selectedLayerId())) {
                  if (applyLayerPanelCommand(
                          std::make_unique<SetLayerSoloCommand>(l, solo))) {
                    impl_->panel->updateLayout();
                  }
                }
              }
            }
          },
          [this](bool shy) {
            if (auto* service = ArtifactProjectService::instance()) {
              auto comp = service->currentComposition().lock();
              if (comp) {
                if (auto l = comp->layerById(impl_->panel->selectedLayerId())) {
                  if (applyLayerPanelCommand(
                          std::make_unique<SetLayerShyCommand>(l, shy))) {
                    impl_->panel->updateLayout();
                  }
                }
              }
            }
          },
          [this]() { /* parent selection handled from layer menu */ },
          [this]() { /* parent clear handled from layer menu */ },
          [this, selectionButton]() {
            if (auto* service = ArtifactProjectService::instance()) {
              if (auto comp = service->currentComposition().lock()) {
                if (auto l = comp->layerById(impl_->panel->selectedLayerId())) {
                  impl_->panel->editLayerName(l->id());
                }
              }
            }
          },
          [this]() {
            if (auto* service = ArtifactProjectService::instance()) {
              if (auto comp = service->currentComposition().lock()) {
                if (auto l = comp->layerById(impl_->panel->selectedLayerId())) {
                  service->duplicateLayerInCurrentComposition(l->id());
                }
              }
            }
          },
          [this]() {
            if (auto* service = ArtifactProjectService::instance()) {
              if (auto comp = service->currentComposition().lock()) {
                if (auto l = comp->layerById(impl_->panel->selectedLayerId())) {
                  service->removeLayerFromComposition(comp->id(), l->id());
                }
              }
            }
          },
          [this]() {
            if (auto* service = ArtifactProjectService::instance()) {
              if (auto comp = service->currentComposition().lock()) {
                if (auto l = comp->layerById(impl_->panel->selectedLayerId())) {
                  impl_->panel->setComposition(comp->id());
                  impl_->panel->scrollToLayer(l->id());
                }
              }
            }
          });
      }
      QAction* triggered = menu.exec(
          selectionButton->mapToGlobal(QPoint(0, selectionButton->height())));
      if (triggered == allLayersAction) {
        impl_->panel->setHierarchyFilter(TimelineLayerHierarchyFilter::AllLayers);
      } else if (triggered == parentLayersAction) {
        impl_->panel->setHierarchyFilter(TimelineLayerHierarchyFilter::ParentLayers);
      } else if (triggered == childLayersAction) {
        impl_->panel->setHierarchyFilter(TimelineLayerHierarchyFilter::ChildLayers);
      } else if (triggered == rootLayersAction) {
        impl_->panel->setHierarchyFilter(TimelineLayerHierarchyFilter::RootLayers);
      }
    });
  }
}

void ArtifactLayerTimelinePanelWrapper::dragEnterEvent(QDragEnterEvent* event)
{
  const QStringList validPaths = collectTimelineDroppedPaths(event->mimeData());
  if (!validPaths.isEmpty()) {
    event->acceptProposedAction();
    return;
  }
  event->ignore();
}

void ArtifactLayerTimelinePanelWrapper::dragMoveEvent(QDragMoveEvent* event)
{
  const QStringList validPaths = collectTimelineDroppedPaths(event->mimeData());
  if (!validPaths.isEmpty()) {
    event->acceptProposedAction();
    return;
  }
  event->ignore();
}

void ArtifactLayerTimelinePanelWrapper::dropEvent(QDropEvent* event)
{
  const QStringList validPaths = collectTimelineDroppedPaths(event->mimeData());
  if (validPaths.isEmpty()) {
    event->ignore();
    return;
  }
  importTimelineDroppedPaths(validPaths);
  event->acceptProposedAction();
}

 ArtifactLayerTimelinePanelWrapper::ArtifactLayerTimelinePanelWrapper(const CompositionID& id, QWidget* parent)
  : ArtifactLayerTimelinePanelWrapper(parent)
 {
  setComposition(id);
 }

 ArtifactLayerTimelinePanelWrapper::~ArtifactLayerTimelinePanelWrapper()
  {
   delete impl_;
  }

  void ArtifactLayerTimelinePanelWrapper::setComposition(const CompositionID& id)
  {
   impl_->id = id;
   impl_->panel->setComposition(id);
   impl_->panel->updateLayout();
  }

  void ArtifactLayerTimelinePanelWrapper::setCollaborationLockedLayers(
      const QVector<LayerID>& layerIds)
  {
   if (impl_ && impl_->panel) impl_->panel->setCollaborationLockedLayers(layerIds);
  }

void ArtifactLayerTimelinePanelWrapper::setFilterText(const QString& text)
{
  if (impl_ && impl_->panel) {
    impl_->panel->setFilterText(text);
  }
}

void ArtifactLayerTimelinePanelWrapper::setPropertyChannelFilter(
    const ArtifactLayerPanelWidget::PropertyChannelFilter filter)
{
 if (impl_ && impl_->panel) impl_->panel->setPropertyChannelFilter(filter);
}

  void ArtifactLayerTimelinePanelWrapper::setSearchMatchMode(SearchMatchMode mode)
  {
   if (impl_ && impl_->panel) {
    impl_->panel->setSearchMatchMode(mode);
   }
  }

  SearchMatchMode ArtifactLayerTimelinePanelWrapper::searchMatchMode() const
  {
   return impl_ && impl_->panel ? impl_->panel->searchMatchMode() : SearchMatchMode::AllVisible;
  }

  void ArtifactLayerTimelinePanelWrapper::setDisplayMode(TimelineLayerDisplayMode mode)
  {
   if (impl_ && impl_->panel) {
    impl_->panel->setDisplayMode(mode);
   }
  }

  TimelineLayerDisplayMode ArtifactLayerTimelinePanelWrapper::displayMode() const
  {
   return impl_ && impl_->panel ? impl_->panel->displayMode() : TimelineLayerDisplayMode::AllLayers;
  }

  void ArtifactLayerTimelinePanelWrapper::setRowHeight(int rowHeight)
  {
   if (impl_ && impl_->panel) {
    impl_->panel->setRowHeight(rowHeight);
   }
  }

  int ArtifactLayerTimelinePanelWrapper::rowHeight() const
  {
   return impl_ && impl_->panel ? impl_->panel->rowHeight() : 0;
  }

  void ArtifactLayerTimelinePanelWrapper::setPropertyColumnWidth(int width)
  {
   if (impl_ && impl_->panel) {
    impl_->panel->setPropertyColumnWidth(width);
   }
  }

  int ArtifactLayerTimelinePanelWrapper::propertyColumnWidth() const
  {
   return impl_ && impl_->panel ? impl_->panel->propertyColumnWidth() : 0;
  }

  void ArtifactLayerTimelinePanelWrapper::setVerticalOffset(double offset)
  {
   if (impl_ && impl_->panel) {
    impl_->panel->setVerticalOffset(offset);
   }
  }

  double ArtifactLayerTimelinePanelWrapper::verticalOffset() const
  {
   return impl_ && impl_->panel ? impl_->panel->verticalOffset() : 0.0;
  }

  void ArtifactLayerTimelinePanelWrapper::setLayerNameEditable(bool enabled)
  {
    if (impl_ && impl_->panel) {
     impl_->panel->setLayerNameEditable(enabled);
   }
  }

  bool ArtifactLayerTimelinePanelWrapper::isLayerNameEditable() const
  {
   return impl_ && impl_->panel ? impl_->panel->isLayerNameEditable() : false;
  }

 QVector<LayerID> ArtifactLayerTimelinePanelWrapper::visibleTimelineRows() const
 {
  if (!impl_ || !impl_->panel) {
   return {};
  }
  return impl_->panel->visibleTimelineRows();
 }

 QVector<TimelineRowDescriptor>
 ArtifactLayerTimelinePanelWrapper::visibleTimelineRowDescriptors() const
 {
  if (!impl_ || !impl_->panel) {
   return {};
  }
  return impl_->panel->visibleTimelineRowDescriptors();
 }

 QVector<LayerID> ArtifactLayerTimelinePanelWrapper::matchingTimelineRows() const
 {
  if (!impl_ || !impl_->panel) {
   return {};
  }
  return impl_->panel->matchingTimelineRows();
 }

  void ArtifactLayerTimelinePanelWrapper::scrollToLayer(const LayerID& id)
  {
   if (impl_ && impl_->panel) {
    impl_->panel->scrollToLayer(id);
   }
  }

  LayerID ArtifactLayerTimelinePanelWrapper::selectedLayerId() const
  {
   return impl_ && impl_->panel ? impl_->panel->selectedLayerId() : LayerID{};
  }

  QString ArtifactLayerTimelinePanelWrapper::currentPropertyPath() const
  {
   return impl_ && impl_->panel ? impl_->panel->currentPropertyPath() : QString{};
  }

  bool ArtifactLayerTimelinePanelWrapper::deleteSelectedMask()
  {
   return impl_ && impl_->panel && impl_->panel->deleteSelectedMask();
  }

  bool ArtifactLayerTimelinePanelWrapper::deleteSelectedComponent()
  {
   return impl_ && impl_->panel && impl_->panel->deleteSelectedComponent();
  }

} // namespace Artifact
