#pragma once

class QWidget;

namespace Artifact {

bool applicationStartupScreenshotEnabledForWindow();
void applicationCaptureStartupScreenshotForWindow(QWidget* window);

} // namespace Artifact
