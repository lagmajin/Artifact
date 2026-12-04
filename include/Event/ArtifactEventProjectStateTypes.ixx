module;
#include <QString>
#include <QStringList>

export module Artifact.Event.Project.State.Types;

export namespace Artifact {

struct ProjectChangedEvent {
    QString projectId;
    QString projectName;
};
struct ProjectDirtyChangedEvent {
    bool dirty = false;
};
struct ProjectCreatedEvent {
    QString projectId;
    QString projectName;
};
struct OpenRecentProjectRequestedEvent {
    QString path;
};
struct OpenProjectRequestedEvent {};
struct ImportAssetsRequestedEvent {};
struct SelectionChangedEvent {
    QStringList selectedItemIds;
    QString currentItemId;
    int selectedCount = 0;
    // Project Manager selection consumers use stable values instead of
    // forwarding QModelIndex/model pointers across widget boundaries.
    QString currentCompositionId;
    QString currentFootagePath;
    QStringList selectedFootagePaths;
};

} // namespace Artifact
