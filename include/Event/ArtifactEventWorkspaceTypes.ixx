module;
#include <QString>
#include <QStringList>
#include <QObject>
#include <QVariant>

export module Artifact.Event.Workspace.Types;


export namespace Artifact {

// Detached Task notifications.  The authoritative task state lives in
// ArtifactDetachedTaskService; these events carry only what a non-modal
// surface needs to render.  kind/state are stable strings so this module does
// not depend on the service.
struct DetachedTaskAddedEvent {
    QString taskId;
    QString label;
    QString kind;
    QString state;
};

struct DetachedTaskChangedEvent {
    QString taskId;
    QString state;
    int progressPercent = 0;
    QString statusText;
};

struct DetachedTaskFinishedEvent {
    QString taskId;
    QString state;
    QString summary;
    QString errorCode;
    QString undoLabel;
    QString producedCompositionId;
};

struct ModelViewerDisplayModeChangedEvent {
    QObject* source = nullptr;
    int mode = 0;
};

struct ToolOptionChangedEvent {
    QString toolName;
    QString optionName;
    QVariant value;
};

struct WorkspaceModeChangedEvent {
    int mode = 0;
};

enum class CompositionViewCommandKind {
    Reset,
    ZoomIn,
    ZoomOut,
    ZoomFit,
    Zoom100,
    SetGridVisible,
    SetGuidesVisible,
};

struct CompositionViewCommandRequestedEvent {
    CompositionViewCommandKind kind = CompositionViewCommandKind::Reset;
    bool visible = false;
};

struct AssetBrowserSelectionChangedEvent {
    QStringList selectedFiles;
};

struct AssetBrowserItemDoubleClickedEvent {
    QString itemPath;
};

enum class ProjectItemActivationKind {
    Unknown,
    Composition,
    Footage,
};

struct ProjectItemActivatedEvent {
    ProjectItemActivationKind kind = ProjectItemActivationKind::Unknown;
    QString itemId;
    QString compositionId;
    QString filePath;
};

enum class AIClientChangeKind {
    MessageReceived,
    PartialMessageReceived,
    ErrorOccurred,
    InitializationFinished,
    MessageCancelled
};

struct AIClientChangedEvent {
    AIClientChangeKind kind = AIClientChangeKind::MessageReceived;
    QString text;
    bool success = false;
    QString modelPath;
};

struct ClipCopiedEvent {
    QString compositionId;
    QString layerId;
    QString layerName;
    qint64 frame = 0;
    QVariant data;
};

struct ClipCutEvent {
    QString compositionId;
    QString layerId;
    QString layerName;
    qint64 frame = 0;
    QVariant data;
};

struct ClipPasteRequestedEvent {
    QVariant data;
};

} // namespace Artifact
