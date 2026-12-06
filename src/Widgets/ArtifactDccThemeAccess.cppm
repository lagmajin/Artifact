module;
#include <QColor>

module Artifact.Widgets.DccThemeAccess;

import Widgets.Utils.CSS;

namespace Artifact {

QColor artifactDccThemeColor(ArtifactDccThemeColorRole role)
{
    const auto& theme = ArtifactCore::currentDCCTheme();
    switch (role) {
    case ArtifactDccThemeColorRole::Accent:
        return QColor(theme.accentColor);
    case ArtifactDccThemeColorRole::Text:
        return QColor(theme.textColor);
    case ArtifactDccThemeColorRole::Background:
        return QColor(theme.backgroundColor);
    case ArtifactDccThemeColorRole::SecondaryBackground:
        return QColor(theme.secondaryBackgroundColor);
    case ArtifactDccThemeColorRole::Border:
        return QColor(theme.borderColor);
    }
    return {};
}

}
