module;
#include <QEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QStringList>
#include <QTextEdit>
#include <QVariantList>
#include <QVariantMap>
#include <QVBoxLayout>
#include <algorithm>
#include <wobjectimpl.h>

module Artifact.Widgets.AI.ArtifactAIAssistantWidget;

import Artifact.AI.WorkspaceAutomation;

namespace Artifact {

W_OBJECT_IMPL(ArtifactAIAssistantWidget)

namespace {

class AssistantChatBubble : public QFrame {
public:
  enum class Role { User, Assistant, System };

  AssistantChatBubble(Role role, const QString &text, QWidget *parent = nullptr)
      : QFrame(parent) {
    setFrameShape(QFrame::NoFrame);
    setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Maximum);
    setAutoFillBackground(true);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(12, 8, 12, 8);
    layout->setSpacing(0);
    auto *label = new QLabel(text, this);
    label->setWordWrap(true);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(label);

    const QPalette basePalette = palette();
    QPalette framePalette = basePalette;
    QPalette labelPalette = label->palette();
    switch (role) {
    case Role::User:
      framePalette.setColor(QPalette::Window,
                            basePalette.color(QPalette::Highlight));
      labelPalette.setColor(QPalette::WindowText,
                            basePalette.color(QPalette::HighlightedText));
      break;
    case Role::System:
      framePalette.setColor(QPalette::Window,
                            basePalette.color(QPalette::AlternateBase));
      labelPalette.setColor(
          QPalette::WindowText, basePalette.color(QPalette::PlaceholderText));
      break;
    case Role::Assistant:
      framePalette.setColor(QPalette::Window,
                            basePalette.color(QPalette::Base));
      labelPalette.setColor(QPalette::WindowText,
                            basePalette.color(QPalette::WindowText));
      break;
    }
    setPalette(framePalette);
    label->setPalette(labelPalette);
  }
};

} // namespace

ArtifactAIAssistantWidget::ArtifactAIAssistantWidget(QWidget *parent)
    : QWidget(parent) {
  setObjectName(QStringLiteral("aiAssistantWidget"));
  setAccessibleName(QStringLiteral("AI Assistant"));
  setAccessibleDescription(
      QStringLiteral("Floating AI assistant window. Mock replies propose "
                     "actions, which run only after approval."));
  setMinimumSize(320, 420);

  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(10, 10, 10, 10);
  layout->setSpacing(8);

  auto *headerLayout = new QHBoxLayout();
  headerLayout->setContentsMargins(0, 0, 0, 0);
  headerLayout->setSpacing(8);
  auto *titleLabel = new QLabel(QStringLiteral("AI Assistant"), this);
  QFont titleFont = titleLabel->font();
  titleFont.setBold(true);
  if (titleFont.pointSize() > 0) {
    titleFont.setPointSize(titleFont.pointSize() + 2);
  }
  titleLabel->setFont(titleFont);
  headerLayout->addWidget(titleLabel);
  auto *statusLabel =
      new QLabel(QStringLiteral("モック応答モード"), this);
  statusLabel->setObjectName(QStringLiteral("aiAssistantStatusLabel"));
  headerLayout->addWidget(statusLabel);
  headerLayout->addStretch(1);
  auto *newChatButton =
      new QPushButton(QStringLiteral("新規チャット"), this);
  newChatButton->setObjectName(QStringLiteral("aiAssistantNewChatButton"));
  newChatButton->setAccessibleName(QStringLiteral("Start a new chat"));
  headerLayout->addWidget(newChatButton);
  layout->addLayout(headerLayout);
  connect(newChatButton, &QPushButton::clicked, this,
          &ArtifactAIAssistantWidget::onNewChatClicked);

  transcriptScrollArea_ = new QScrollArea(this);
  transcriptScrollArea_->setObjectName(
      QStringLiteral("aiAssistantTranscriptScrollArea"));
  transcriptScrollArea_->setFrameShape(QFrame::StyledPanel);
  transcriptScrollArea_->setWidgetResizable(true);
  transcriptContent_ = new QWidget(transcriptScrollArea_);
  transcriptContent_->setObjectName(
      QStringLiteral("aiAssistantTranscriptContent"));
  transcriptLayout_ = new QVBoxLayout(transcriptContent_);
  transcriptLayout_->setContentsMargins(6, 6, 6, 6);
  transcriptLayout_->setSpacing(6);
  transcriptLayout_->addStretch(1);
  transcriptScrollArea_->setWidget(transcriptContent_);
  layout->addWidget(transcriptScrollArea_, 1);

  proposalCard_ = new QFrame(this);
  proposalCard_->setObjectName(QStringLiteral("aiAssistantProposalCard"));
  proposalCard_->setFrameShape(QFrame::StyledPanel);
  proposalCard_->setVisible(false);
  auto *proposalLayout = new QVBoxLayout(proposalCard_);
  proposalLayout->setContentsMargins(10, 8, 10, 8);
  proposalLayout->setSpacing(6);
  auto *proposalTitle = new QLabel(QStringLiteral("実行提案"), proposalCard_);
  QFont proposalTitleFont = proposalTitle->font();
  proposalTitleFont.setBold(true);
  proposalTitle->setFont(proposalTitleFont);
  proposalLayout->addWidget(proposalTitle);
  proposalDescriptionLabel_ = new QLabel(proposalCard_);
  proposalDescriptionLabel_->setWordWrap(true);
  proposalDescriptionLabel_->setTextInteractionFlags(
      Qt::TextSelectableByMouse);
  proposalLayout->addWidget(proposalDescriptionLabel_);
  auto *proposalButtonRow = new QHBoxLayout();
  proposalButtonRow->addStretch(1);
  auto *rejectButton = new QPushButton(QStringLiteral("却下"), proposalCard_);
  rejectButton->setObjectName(QStringLiteral("aiAssistantRejectButton"));
  proposalButtonRow->addWidget(rejectButton);
  auto *approveButton =
      new QPushButton(QStringLiteral("承認して実行"), proposalCard_);
  approveButton->setObjectName(QStringLiteral("aiAssistantApproveButton"));
  proposalButtonRow->addWidget(approveButton);
  proposalLayout->addLayout(proposalButtonRow);
  layout->addWidget(proposalCard_);
  connect(approveButton, &QPushButton::clicked, this,
          &ArtifactAIAssistantWidget::onApproveClicked);
  connect(rejectButton, &QPushButton::clicked, this,
          &ArtifactAIAssistantWidget::onRejectClicked);

  suggestionRow_ = new QWidget(this);
  suggestionRow_->setObjectName(QStringLiteral("aiAssistantSuggestions"));
  auto *suggestionLayout = new QHBoxLayout(suggestionRow_);
  suggestionLayout->setContentsMargins(0, 0, 0, 0);
  suggestionLayout->setSpacing(6);
  const QStringList suggestions{
      QStringLiteral("テキストレイヤーを追加して"),
      QStringLiteral("選択レイヤーの不透明度を50%に"),
      QStringLiteral("できることを教えて"),
  };
  for (const QString &suggestion : suggestions) {
    auto *chip = new QPushButton(suggestion, suggestionRow_);
    suggestionLayout->addWidget(chip);
    connect(chip, &QPushButton::clicked, this,
            [this, suggestion]() { sendPrompt(suggestion); });
  }
  layout->addWidget(suggestionRow_);

  auto *composerRow = new QHBoxLayout();
  composerRow->setContentsMargins(0, 0, 0, 0);
  composerRow->setSpacing(6);
  composerEdit_ = new QTextEdit(this);
  composerEdit_->setObjectName(QStringLiteral("aiAssistantComposerEdit"));
  composerEdit_->setAccessibleName(QStringLiteral("AI prompt"));
  composerEdit_->setPlaceholderText(
      QStringLiteral("AIに指示を入力… Enterで送信、Shift+Enterで改行"));
  composerEdit_->setMinimumHeight(56);
  composerEdit_->setMaximumHeight(96);
  composerEdit_->installEventFilter(this);
  composerRow->addWidget(composerEdit_, 1);
  sendButton_ = new QPushButton(QStringLiteral("送信"), this);
  sendButton_->setObjectName(QStringLiteral("aiAssistantSendButton"));
  sendButton_->setAccessibleName(QStringLiteral("Send prompt to AI"));
  composerRow->addWidget(sendButton_, 0, Qt::AlignBottom);
  layout->addLayout(composerRow);
  connect(sendButton_, &QPushButton::clicked, this,
          &ArtifactAIAssistantWidget::onSendClicked);

  appendMessage(QStringLiteral("system"),
                QStringLiteral("AI Assistant です。モック応答モードのため、"
                               "提案の文面は定型ですが、承認後の実行は"
                               "実際の Undo 可能なコマンドとして動きます。"));
}

bool ArtifactAIAssistantWidget::eventFilter(QObject *watched, QEvent *event) {
  // Enter-to-send inside the composer only; not an app-wide shortcut.
  if (watched == composerEdit_ && event &&
      event->type() == QEvent::KeyPress) {
    auto *keyEvent = static_cast<QKeyEvent *>(event);
    const bool isEnter = keyEvent->key() == Qt::Key_Return ||
                         keyEvent->key() == Qt::Key_Enter;
    const bool shiftHeld =
        (keyEvent->modifiers() & Qt::ShiftModifier) != Qt::NoModifier;
    if (isEnter && !shiftHeld) {
      onSendClicked();
      return true;
    }
  }
  return QWidget::eventFilter(watched, event);
}

void ArtifactAIAssistantWidget::onSendClicked() {
  if (!composerEdit_) {
    return;
  }
  sendPrompt(composerEdit_->toPlainText());
}

void ArtifactAIAssistantWidget::onNewChatClicked() {
  for (QWidget *row : transcriptRows_) {
    delete row;
  }
  transcriptRows_.clear();
  hideProposal();
  if (suggestionRow_) {
    suggestionRow_->setVisible(true);
  }
  if (composerEdit_) {
    composerEdit_->clear();
    composerEdit_->setFocus();
  }
  appendMessage(QStringLiteral("system"),
                QStringLiteral("新しいチャットを開始しました。"));
}

void ArtifactAIAssistantWidget::onApproveClicked() {
  executePendingProposal();
}

void ArtifactAIAssistantWidget::onRejectClicked() {
  appendMessage(QStringLiteral("assistant"),
                QStringLiteral("提案「%1」を取り消しました。コンポジションは"
                               "変更していません。")
                    .arg(pendingDescription_));
  hideProposal();
}

void ArtifactAIAssistantWidget::appendMessage(const QString &role,
                                               const QString &text) {
  if (!transcriptLayout_ || !transcriptContent_) {
    return;
  }

  auto *row = new QWidget(transcriptContent_);
  row->setObjectName(QStringLiteral("aiAssistantTranscriptRow"));
  auto *rowLayout = new QHBoxLayout(row);
  rowLayout->setContentsMargins(0, 0, 0, 0);
  rowLayout->setSpacing(0);

  const QString normalizedRole = role.trimmed().toLower();
  AssistantChatBubble::Role bubbleRole = AssistantChatBubble::Role::Assistant;
  if (normalizedRole == QStringLiteral("user")) {
    bubbleRole = AssistantChatBubble::Role::User;
  } else if (normalizedRole == QStringLiteral("system")) {
    bubbleRole = AssistantChatBubble::Role::System;
  }

  auto *bubble = new AssistantChatBubble(bubbleRole, text, row);
  if (normalizedRole == QStringLiteral("user")) {
    rowLayout->addStretch(1);
    rowLayout->addWidget(bubble, 0, Qt::AlignRight);
  } else if (normalizedRole == QStringLiteral("system")) {
    rowLayout->addStretch(1);
    rowLayout->addWidget(bubble, 0, Qt::AlignHCenter);
    rowLayout->addStretch(1);
  } else {
    rowLayout->addWidget(bubble, 0, Qt::AlignLeft);
    rowLayout->addStretch(1);
  }

  const int insertIndex = std::max(0, transcriptLayout_->count() - 1);
  transcriptLayout_->insertWidget(insertIndex, row);
  transcriptRows_.push_back(row);

  if (auto *scrollBar = transcriptScrollArea_
                            ? transcriptScrollArea_->verticalScrollBar()
                            : nullptr) {
    scrollBar->setValue(scrollBar->maximum());
  }
}

void ArtifactAIAssistantWidget::sendPrompt(const QString &prompt) {
  const QString trimmed = prompt.trimmed();
  if (trimmed.isEmpty()) {
    return;
  }
  if (suggestionRow_) {
    suggestionRow_->setVisible(false);
  }
  appendMessage(QStringLiteral("user"), trimmed);
  if (composerEdit_) {
    composerEdit_->clear();
  }
  handlePrompt(trimmed);
  if (composerEdit_) {
    composerEdit_->setFocus();
  }
}

void ArtifactAIAssistantWidget::handlePrompt(const QString &prompt) {
  const QString lower = prompt.toLower();
  WorkspaceAutomation::ensureRegistered();

  if (lower.contains(QStringLiteral("テキスト")) ||
      lower.contains(QStringLiteral("文字")) ||
      lower.contains(QStringLiteral("text"))) {
    appendMessage(
        QStringLiteral("assistant"),
        QStringLiteral("現在のコンポジションにテキストレイヤーを追加する提案"
                       "を用意しました。下の「承認して実行」を押すまで、"
                       "コンポジションは変更されません。"));
    presentProposal(
        QStringLiteral("現在のコンポジションにテキストレイヤー「AIテキスト」"
                       "を追加"),
        QStringLiteral("addTextLayerToCurrentComposition"),
        QVariantList{QStringLiteral("AIテキスト")});
    return;
  }

  if (lower.contains(QStringLiteral("不透明")) ||
      lower.contains(QStringLiteral("opacity")) ||
      lower.contains(QStringLiteral("透過"))) {
    const QString layerId = resolveCurrentLayerId();
    if (layerId.isEmpty()) {
      appendMessage(
          QStringLiteral("assistant"),
          QStringLiteral("選択中のレイヤーが見つかりませんでした。タイム"
                         "ラインで対象レイヤーを選択してから、もう一度指示"
                         "してください。"));
      return;
    }
    appendMessage(
        QStringLiteral("assistant"),
        QStringLiteral("選択中レイヤーの不透明度を50%に変更する提案を用意"
                       "しました。承認すると Undo 可能なコマンドとして実行"
                       "します。"));
    presentProposal(QStringLiteral("選択中レイヤーの不透明度を50%に設定"),
                    QStringLiteral("setLayerOpacity"),
                    QVariantList{layerId, 50.0});
    return;
  }

  if (lower.contains(QStringLiteral("できること")) ||
      lower.contains(QStringLiteral("使い方")) ||
      lower.contains(QStringLiteral("help"))) {
    appendMessage(
        QStringLiteral("assistant"),
        QStringLiteral("この窓から指示できます（モック応答モード）:\n"
                       "・「テキストレイヤーを追加して」→ 追加提案を表示\n"
                       "・「選択レイヤーの不透明度を50%に」→ 選択中レイヤー"
                       "への変更提案を表示\n"
                       "提案は「承認して実行」を押すまで実行されず、実行後"
                       "は Undo で取り消せます。本物の LLM への接続は "
                       "AI Cloud 窓で設定できます。"));
    return;
  }

  const QString echo =
      prompt.size() > 80 ? prompt.left(80) + QStringLiteral("…") : prompt;
  appendMessage(
      QStringLiteral("assistant"),
      QStringLiteral("「%1」を受け付けました（モック応答）。この窓の応答"
                     "は定型文ですが、上の2種類の指示は実際のコンポジション"
                     "へ提案→承認→実行できます。自由な会話は AI Cloud 窓"
                     "でプロバイダと API キーを設定してください。")
          .arg(echo));
}

void ArtifactAIAssistantWidget::presentProposal(
    const QString &description, const QString &methodName,
    const QVariantList &args) {
  pendingDescription_ = description;
  pendingMethodName_ = methodName;
  pendingArgs_ = args;
  if (proposalDescriptionLabel_) {
    proposalDescriptionLabel_->setText(description);
  }
  if (proposalCard_) {
    proposalCard_->setVisible(true);
  }
}

void ArtifactAIAssistantWidget::executePendingProposal() {
  if (pendingMethodName_.isEmpty()) {
    return;
  }
  const QString description = pendingDescription_;
  WorkspaceAutomation::ensureRegistered();
  const QVariant result = WorkspaceAutomation::instance().invokeMethod(
      pendingMethodName_, pendingArgs_);

  bool succeeded = false;
  if (result.canConvert<QVariantMap>()) {
    const QVariantMap resultMap = result.toMap();
    succeeded =
        resultMap.value(QStringLiteral("success"),
                        resultMap.value(QStringLiteral("ok"), false))
            .toBool();
  } else {
    succeeded = result.toBool();
  }

  hideProposal();
  if (succeeded) {
    appendMessage(
        QStringLiteral("assistant"),
        QStringLiteral("実行しました: %1\n（取り消す場合は元に戻す "
                       "Ctrl+Z を使ってください）")
            .arg(description));
  } else {
    appendMessage(
        QStringLiteral("assistant"),
        QStringLiteral("実行に失敗しました: %1\nコンポジションを開いて"
                       "いるか、対象レイヤーが選択されているか確認して"
                       "ください。")
            .arg(description));
  }
}

void ArtifactAIAssistantWidget::hideProposal() {
  pendingMethodName_.clear();
  pendingArgs_.clear();
  pendingDescription_.clear();
  if (proposalCard_) {
    proposalCard_->setVisible(false);
  }
}

QString ArtifactAIAssistantWidget::resolveCurrentLayerId() {
  WorkspaceAutomation::ensureRegistered();
  const QVariant snapshot = WorkspaceAutomation::instance().invokeMethod(
      QStringLiteral("selectionSnapshot"), QVariantList{});
  const QVariantMap snapshotMap = snapshot.toMap();
  if (!snapshotMap.value(QStringLiteral("available"), false).toBool()) {
    return QString();
  }
  const QString currentLayerId =
      snapshotMap.value(QStringLiteral("currentLayerId")).toString();
  if (!currentLayerId.isEmpty()) {
    return currentLayerId;
  }
  const QVariantList selectedLayers =
      snapshotMap.value(QStringLiteral("selectedLayers")).toList();
  for (const QVariant &layer : selectedLayers) {
    const QString layerId = layer.toMap().value(QStringLiteral("id")).toString();
    if (!layerId.isEmpty()) {
      return layerId;
    }
  }
  return QString();
}

} // namespace Artifact
