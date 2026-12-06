#pragma once

namespace Artifact::BuiltInTestEntryPoints {

int runTextLayerAnimatorTests();
int runAdjustmentLayerIntegrationTest();
int runLayerGroupIntegrationTest();
int runShapeLayerIntegrationTest();
int runSolidLayerIntegrationTest();
int runOfflineRenderTests();
int runEditSequenceFuzzOnly();
int runAllTests();
int runGpuBlendTests();

} // namespace Artifact::BuiltInTestEntryPoints
