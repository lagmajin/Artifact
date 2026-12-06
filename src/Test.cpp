module;
#include "../include/Test/ArtifactBuiltInTestEntryPoints.hpp"
#include "../include/Test/ArtifactTestRenderContracts.hpp"
#include <QDebug>
#include <QFile>
#include <QString>

export module Artifact.TestRunner;


export namespace Artifact {

int runTextLayerAnimatorTests()
{
    return TestRenderContracts::runTextLayerAnimatorTests();
}

int runAdjustmentLayerIntegrationTest()
{
    return TestRenderContracts::runAdjustmentLayerTests();
}

int runLayerGroupIntegrationTest()
{
    return TestRenderContracts::runLayerGroupTests();
}

int runShapeLayerIntegrationTest()
{
    return TestRenderContracts::runShapePathTests();
}

int runSolidLayerIntegrationTest()
{
    return TestRenderContracts::runSolidLayerTests();
}

int runOfflineRenderTests()
{
    return TestRenderContracts::runOfflineRenderTests();
}

int runEditSequenceFuzzOnly()
{
    qInfo().noquote() << "[EditSequenceFuzz] Running isolated edit-sequence fuzz tests";
    const int failures = TestRenderContracts::runEditSequenceFuzzTests();
    const QString traceFilePath = qEnvironmentVariable(
        "ARTIFACT_EDIT_SEQUENCE_FUZZ_TRACE_FILE").trimmed();
    if (!traceFilePath.isEmpty()) {
        QFile traceFile(traceFilePath);
        if (traceFile.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) {
            traceFile.write("runner-test-wrapper-returned\n");
            traceFile.flush();
        }
    }
    return failures;
}

int runAllTests()
{
    int failures = 0;

    qInfo().noquote() << "[Test] Running built-in tests";

    failures += TestRenderContracts::runAIToolBridgeTests();
    failures += TestRenderContracts::runAdjustmentLayerTests();
    failures += TestRenderContracts::runLayerGroupTests();
    failures += TestRenderContracts::runPreComposeTests();
    failures += TestRenderContracts::runPropertyKeyframeTests();
    failures += TestRenderContracts::runShapePathTests();
    failures += TestRenderContracts::runSolidLayerTests();
    failures += TestRenderContracts::runCommandLineTests();
    failures += runTextLayerAnimatorTests();
    failures += TestRenderContracts::runCpuRenderContracts();

    TestRenderContracts::runTimingEventViewTests();

    if (failures == 0) {
        qInfo().noquote() << "[Test] All built-in tests passed";
    } else {
        qWarning().noquote() << "[Test] Built-in tests finished with failures:" << failures;
    }

    return failures;
}

int runGpuBlendTests()
{
    return TestRenderContracts::runGpuBlendTests();
}

} // namespace Artifact

extern "C++" int Artifact::BuiltInTestEntryPoints::runTextLayerAnimatorTests()
{
    return Artifact::runTextLayerAnimatorTests();
}

extern "C++" int Artifact::BuiltInTestEntryPoints::runAdjustmentLayerIntegrationTest()
{
    return Artifact::runAdjustmentLayerIntegrationTest();
}

extern "C++" int Artifact::BuiltInTestEntryPoints::runLayerGroupIntegrationTest()
{
    return Artifact::runLayerGroupIntegrationTest();
}

extern "C++" int Artifact::BuiltInTestEntryPoints::runShapeLayerIntegrationTest()
{
    return Artifact::runShapeLayerIntegrationTest();
}

extern "C++" int Artifact::BuiltInTestEntryPoints::runSolidLayerIntegrationTest()
{
    return Artifact::runSolidLayerIntegrationTest();
}

extern "C++" int Artifact::BuiltInTestEntryPoints::runOfflineRenderTests()
{
    return Artifact::runOfflineRenderTests();
}

extern "C++" int Artifact::BuiltInTestEntryPoints::runEditSequenceFuzzOnly()
{
    return Artifact::runEditSequenceFuzzOnly();
}

extern "C++" int Artifact::BuiltInTestEntryPoints::runAllTests()
{
    return Artifact::runAllTests();
}

extern "C++" int Artifact::BuiltInTestEntryPoints::runGpuBlendTests()
{
    return Artifact::runGpuBlendTests();
}
