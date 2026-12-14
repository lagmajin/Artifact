module;
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QString>
#include <QTextEdit>
#include <QVariantList>
#include <QVBoxLayout>
#include <QVector>
#include <QWidget>
#include <wobjectdefs.h>

export module Artifact.Widgets.AI.ArtifactAIAssistantWidget;

export namespace Artifact {

class ArtifactAIAssistantWidget : public QWidget {
  W_OBJECT(ArtifactAIAssistantWidget)
public:
  ArtifactAIAssistantWidget(QWidget *parent = nullptr);

private:
  void onSendClicked();
  void onApproveClicked();
  void onRejectClicked();
  void onNewChatClicked();
  bool eventFilter(QObject *watched, QEvent *event) override;

  void appendMessage(const QString &role, const QString &text);
  void sendPrompt(const QString &prompt);
  void handlePrompt(const QString &prompt);
  void presentProposal(const QString &description, const QString &methodName,
                       const QVariantList &args);
  void executePendingProposal();
  void hideProposal();
  QString resolveCurrentLayerId();

  QScrollArea *transcriptScrollArea_ = nullptr;
  QWidget *transcriptContent_ = nullptr;
  QVBoxLayout *transcriptLayout_ = nullptr;
  QVector<QWidget *> transcriptRows_;
  QWidget *suggestionRow_ = nullptr;
  QFrame *proposalCard_ = nullptr;
  QLabel *proposalDescriptionLabel_ = nullptr;
  QTextEdit *composerEdit_ = nullptr;
  QPushButton *sendButton_ = nullptr;
  QString pendingMethodName_;
  QVariantList pendingArgs_;
  QString pendingDescription_;
};

} // namespace Artifact
