module;

#include <QString>
#include <QSize>
#include <algorithm>
#include <cstdint>

module Artifact.Widget.Dialog.RenderOutputSetting;

import Artifact.Service.Project;
import Artifact.Composition.Abstract;
import Frame.Range;
import Frame.Rate;
import Utils.Id;

namespace Artifact {

bool resolveRenderMatrixComposition(
    ArtifactCore::CompositionID& compositionId,
    QString& compositionName,
    bool& projectServiceAvailable,
    QSize* compositionSize,
    double* durationSeconds)
{
    auto* service = ArtifactProjectService::instance();
    projectServiceAvailable = service != nullptr;
    if (!service) {
        return false;
    }
    const auto composition = service->currentComposition().lock();
    if (!composition) {
        return false;
    }
    if (compositionSize) {
        *compositionSize = composition->effectiveCompositionSize();
    }
    if (durationSeconds) {
        const auto range = composition->frameRange();
        const double fps = composition->frameRate().framerate();
        const auto start = std::max<std::int64_t>(0, range.start());
        const auto end = std::max<std::int64_t>(start + 1, range.end());
        *durationSeconds = fps > 0 && range.duration() > 0 ? (end - start) / fps : 0.0;
    }
    compositionId = composition->id();
    compositionName = composition->settings().compositionName().toQString();
    return true;
}

} // namespace Artifact
