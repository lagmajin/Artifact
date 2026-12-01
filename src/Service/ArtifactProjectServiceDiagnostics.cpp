module;
#include <algorithm>
#include <functional>
#include <vector>
#include <QString>

module Artifact.Service.Project;
import Artifact.Audio.ScrubController;
import Artifact.Composition.Abstract;
import Artifact.Composition.Result;
import Artifact.Diagnostics.AppValidationRules;
import Artifact.Project;
import Artifact.Project.Health;
import Artifact.Project.Items;
import Core.Diagnostics.DiagnosticEngine;
import Core.Diagnostics.ProjectDiagnostic;

namespace Artifact {
namespace {

auto mapHealthSeverityToDiagnostic(HealthIssueSeverity severity)
    -> ArtifactCore::DiagnosticSeverity {
  switch (severity) {
  case HealthIssueSeverity::Error:
    return ArtifactCore::DiagnosticSeverity::Error;
  case HealthIssueSeverity::Warning:
    return ArtifactCore::DiagnosticSeverity::Warning;
  case HealthIssueSeverity::Info:
  default:
    return ArtifactCore::DiagnosticSeverity::Info;
  }
}

auto mapHealthCategoryToDiagnostic(const QString &category)
    -> ArtifactCore::DiagnosticCategory {
  if (category == QStringLiteral("CircularReference")) {
    return ArtifactCore::DiagnosticCategory::CircularDep;
  }
  if (category == QStringLiteral("MissingAsset") ||
      category == QStringLiteral("AssetPathMissing")) {
    return ArtifactCore::DiagnosticCategory::File;
  }
  if (category == QStringLiteral("AssetOrphan") ||
      category == QStringLiteral("AssetDuplicateDecode") ||
      category == QStringLiteral("AssetPayloadLeak")) {
    return ArtifactCore::DiagnosticCategory::Performance;
  }
  if (category == QStringLiteral("AssetVersion")) {
    return ArtifactCore::DiagnosticCategory::Configuration;
  }
  if (category == QStringLiteral("FrameRange")) {
    return ArtifactCore::DiagnosticCategory::Configuration;
  }
  if (category == QStringLiteral("BrokenReference")) {
    return ArtifactCore::DiagnosticCategory::Reference;
  }
  return ArtifactCore::DiagnosticCategory::Custom;
}

auto convertProjectHealthReportToDiagnosticsImpl(const ProjectHealthReport &report)
    -> std::vector<ArtifactCore::ProjectDiagnostic> {
  std::vector<ArtifactCore::ProjectDiagnostic> diagnostics;
  diagnostics.reserve(static_cast<size_t>(report.issues.size()));

  const auto fixActionForCategory = [](const QString &category) {
    if (category == QStringLiteral("MissingAsset") ||
        category == QStringLiteral("AssetPathMissing")) {
      return QStringLiteral("Relink the missing asset or remove the footage entry");
    }
    if (category == QStringLiteral("AssetOrphan")) {
      return QStringLiteral("Remove the unused source entry or relink a layer to it");
    }
    if (category == QStringLiteral("AssetDuplicateDecode")) {
      return QStringLiteral("Relink duplicate source identities to one canonical asset entry");
    }
    if (category == QStringLiteral("AssetPayloadLeak")) {
      return QStringLiteral("Release the stale source payload or reload the source");
    }
    if (category == QStringLiteral("AssetVersion")) {
      return QStringLiteral("Reload the source to rebuild its cache version");
    }
    if (category == QStringLiteral("BrokenReference")) {
      return QStringLiteral("Open the composition and replace or remove the broken reference");
    }
    if (category == QStringLiteral("CircularReference")) {
      return QStringLiteral("Break the composition nesting cycle");
    }
    if (category == QStringLiteral("FrameRange")) {
      return QStringLiteral("Normalize the composition or layer frame range");
    }
    if (category == QStringLiteral("Naming")) {
      return QStringLiteral("Rename the item to a production-safe label");
    }
    if (category == QStringLiteral("Spelling")) {
      return QStringLiteral("Review the suggested spelling correction");
    }
    return QStringLiteral("Inspect the reported issue");
  };

  for (const auto &issue : report.issues) {
    ArtifactCore::ProjectDiagnostic diagnostic(
        mapHealthSeverityToDiagnostic(issue.severity),
        mapHealthCategoryToDiagnostic(issue.category), issue.message);
    diagnostic.setDescription(issue.message);
    diagnostic.setSourceCompId(issue.targetName);
    diagnostic.setFixAction(fixActionForCategory(issue.category));
    diagnostics.push_back(diagnostic);
  }

  return diagnostics;
}

auto appValidationEngine() -> ArtifactCore::DiagnosticEngine&
{
  static ArtifactCore::DiagnosticEngine engine;
  static const bool initialized = []() {
    engine.ruleRegistry().clearRules();
    engine.ruleRegistry().registerRule(std::make_unique<ArtifactMissingFileRule>());
    engine.ruleRegistry().registerRule(std::make_unique<ArtifactPerformanceRule>());
    engine.ruleRegistry().registerRule(std::make_unique<ArtifactMatteReferenceRule>());
    return true;
  }();
  (void)initialized;
  return engine;
}

auto convertDiagnosticResultToDiagnostics(const ArtifactCore::DiagnosticResult& result)
    -> std::vector<ArtifactCore::ProjectDiagnostic> {
  return result.getDiagnostics();
}

QString projectHealthSummaryFromDiagnostics(const std::vector<ArtifactCore::ProjectDiagnostic>& diagnostics)
{
  const int errorCount = static_cast<int>(std::count_if(
      diagnostics.begin(), diagnostics.end(),
      [](const auto& diagnostic) { return diagnostic.isError(); }));
  const int warningCount = static_cast<int>(std::count_if(
      diagnostics.begin(), diagnostics.end(),
      [](const auto& diagnostic) { return diagnostic.isWarning(); }));
  const int infoCount = static_cast<int>(diagnostics.size()) - errorCount - warningCount;
  const QString warningText =
      errorCount > 0 ? QStringLiteral("%1 critical").arg(errorCount)
                     : (warningCount > 0 ? QStringLiteral("%1 warnings").arg(warningCount)
                                         : QStringLiteral("none"));
  const QString nextText =
      errorCount > 0 ? QStringLiteral("open items")
                     : (warningCount > 0 ? QStringLiteral("review items")
                                         : QStringLiteral("continue editing"));
  const QString nowText = QStringLiteral("%1 items e%2 w%3 i%4")
                              .arg(static_cast<int>(diagnostics.size()))
                              .arg(errorCount)
                              .arg(warningCount)
                              .arg(std::max(0, infoCount));
  return QStringLiteral("goal: keep the project healthy | now: %1 | warning: %2 | next: %3")
      .arg(nowText)
      .arg(warningText)
      .arg(nextText);
}

void appendAppValidationDiagnostics(
    const ArtifactProjectPtr& project,
    std::vector<ArtifactCore::ProjectDiagnostic>& diagnostics)
{
  if (!project) {
    return;
  }

  const auto items = project->projectItems();
  for (auto* root : items) {
    std::function<void(ProjectItem*)> walk = [&](ProjectItem* item) {
      if (!item) {
        return;
      }

      if (item->type() == eProjectItemType::Composition) {
        auto* compItem = static_cast<CompositionItem*>(item);
        const auto found = project->findComposition(compItem->compositionId);
        if (found.success) {
          if (auto comp = found.ptr.lock()) {
            const auto result = appValidationEngine().validateAll(comp.get());
            const auto validationDiagnostics = convertDiagnosticResultToDiagnostics(result);
            diagnostics.insert(diagnostics.end(),
                               validationDiagnostics.begin(),
                               validationDiagnostics.end());
          }
        }
      }

      for (auto* child : item->children) {
        walk(child);
      }
    };

    walk(root);
  }
}

void appendUniqueDiagnostic(
    std::vector<ArtifactCore::ProjectDiagnostic>& diagnostics,
    const ArtifactCore::ProjectDiagnostic& diagnostic)
{
  const auto signature = [&diagnostic]() {
    return QStringLiteral("%1|%2|%3|%4|%5")
        .arg(static_cast<int>(diagnostic.getSeverity()))
        .arg(static_cast<int>(diagnostic.getCategory()))
        .arg(diagnostic.getMessage())
        .arg(diagnostic.getSourceCompId())
        .arg(diagnostic.getSourceLayerId());
  }();

  const bool alreadyPresent = std::any_of(
      diagnostics.begin(), diagnostics.end(),
      [&signature](const ArtifactCore::ProjectDiagnostic& existing) {
        return QStringLiteral("%1|%2|%3|%4|%5")
            .arg(static_cast<int>(existing.getSeverity()))
            .arg(static_cast<int>(existing.getCategory()))
            .arg(existing.getMessage())
            .arg(existing.getSourceCompId())
            .arg(existing.getSourceLayerId()) == signature;
      });

  if (!alreadyPresent) {
    diagnostics.push_back(diagnostic);
  }
}

} // namespace

std::vector<ArtifactCore::ProjectDiagnostic>
convertProjectHealthReportToDiagnostics(const ProjectHealthReport &report)
{
  return convertProjectHealthReportToDiagnosticsImpl(report);
}

ProjectHealthReport ArtifactProjectService::currentProjectHealthReport() const {
  auto project = getCurrentProjectSharedPtr();
  if (!project) {
    return {};
  }
  return ArtifactProjectHealthChecker::check(project.get());
}

std::vector<ArtifactCore::ProjectDiagnostic>
ArtifactProjectService::currentProjectDiagnostics() const {
  std::vector<ArtifactCore::ProjectDiagnostic> diagnostics =
      Artifact::convertProjectHealthReportToDiagnostics(currentProjectHealthReport());

  const auto project = getCurrentProjectSharedPtr();
  if (project) {
    std::vector<ArtifactCore::ProjectDiagnostic> appDiagnostics;
    appendAppValidationDiagnostics(project, appDiagnostics);
    for (const auto& diagnostic : appDiagnostics) {
      appendUniqueDiagnostic(diagnostics, diagnostic);
    }

    // Audio scrub runtime diagnostics
    const auto scrubDiagnostics =
        ArtifactAudioScrubController::instance().gatherDiagnostics();
    for (const auto& diag : scrubDiagnostics) {
      appendUniqueDiagnostic(diagnostics, diag);
    }
  }

  return diagnostics;
}

QString ArtifactProjectService::currentProjectHealthSummaryText() const
{
  const auto project = getCurrentProjectSharedPtr();
  if (!project) {
    return QStringLiteral("Status: Open a project to inspect details");
  }
  return projectHealthSummaryFromDiagnostics(currentProjectDiagnostics());
}

QString ArtifactProjectService::currentProjectHealthStateToken() const
{
  const auto project = getCurrentProjectSharedPtr();
  if (!project) {
    return QStringLiteral("none");
  }

  const auto diagnostics = currentProjectDiagnostics();
  const bool hasErrors = std::any_of(
      diagnostics.begin(), diagnostics.end(),
      [](const auto& diagnostic) { return diagnostic.isError(); });
  if (hasErrors) {
    return QStringLiteral("error");
  }

  const bool hasWarnings = std::any_of(
      diagnostics.begin(), diagnostics.end(),
      [](const auto& diagnostic) { return diagnostic.isWarning(); });
  if (hasWarnings) {
    return QStringLiteral("warning");
  }

  return QStringLiteral("healthy");
}

} // namespace Artifact
