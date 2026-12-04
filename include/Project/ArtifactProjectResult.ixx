module;
#include <utility>
#include <QString>

export module Artifact.Project.Result;

import Utils.Result;
import Utils.String.UniString;

export namespace Artifact {

enum eCreateProjectError {
  None = 0,
  Unknown,
  InvalidName,
  DuplicateName,
  NotFound,
  Failed
};

struct ArtifactProjectExporterResult {
  bool success = false;
  QString errorStage;
  QString errorMessage;
};
struct CreateProjectResult {
  bool isSuccess = false;
  ArtifactCore::Status status{};
  ArtifactCore::UniString message;
};

struct CloseProjectResult {
  bool isSuccess = false;
  ArtifactCore::Status status{};
  ArtifactCore::UniString message;
};

struct ProjectToJsonResult {
  bool isSuccess = false;
  ArtifactCore::Status status{};
  ArtifactCore::UniString message;
};

}
