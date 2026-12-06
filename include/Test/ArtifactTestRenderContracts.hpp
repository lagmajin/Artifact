#pragma once

namespace Artifact::TestRenderContracts {
int runTextLayerAnimatorTests();
int runOfflineRenderTests();
int runGpuBlendTests();
int runCpuRenderContracts();
int runAIToolBridgeTests();
int runAdjustmentLayerTests();
int runLayerGroupTests();
int runPreComposeTests();
int runEditSequenceFuzzTests();
int runPropertyKeyframeTests();
int runShapePathTests();
int runSolidLayerTests();
int runCommandLineTests();
void runTimingEventViewTests();
} // namespace Artifact::TestRenderContracts
