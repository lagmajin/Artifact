module;
#include <QColor>

export module Artifact.Widgets.DccThemeAccess;

export namespace Artifact {

enum class ArtifactDccThemeColorRole {
    Accent,
    Text,
    Background,
    SecondaryBackground,
    Border
};

QColor artifactDccThemeColor(ArtifactDccThemeColorRole role);

}
