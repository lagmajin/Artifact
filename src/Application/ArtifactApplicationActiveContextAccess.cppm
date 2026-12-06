module Artifact.Application.ActiveContextAccess;

import Artifact.Application.Manager;

namespace Artifact {
ArtifactActiveContextService* applicationActiveContextService() {
    auto* application = ArtifactApplicationManager::instance();
    return application ? application->activeContextService() : nullptr;
}
} // namespace Artifact
