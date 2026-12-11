module;
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QMap>
#include <QStringList>
#include <QDebug>
#include <QThread>
#include <iostream>
#include <vector>
#include <string>
#include <map>
#include <unordered_map>
#include <set>
#include <unordered_set>
#include <memory>
#include <algorithm>
#include <cmath>
#include <functional>
#include <optional>
#include <utility>
#include <array>
#include <mutex>
#include <thread>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <type_traits>
#include <variant>
#include <any>
#include <atomic>
#include <condition_variable>
#include <queue>
#include <deque>
#include <list>
#include <tuple>
#include <numeric>
#include <regex>
#include <random>
module Artifact.Project.Importer;

import Utils.String.UniString;
import Artifact.Project;
import Artifact.Layer.Abstract;
import Artifact.Project.CreationDefaults;
import Artifact.Composition.Abstract;
import Artifact.Composition.InitParams;
import Asset.Manager;
import Tracking.MotionTracker;
import Memory.SharedPtr;
import Artifact.Color.OCIOManager;
import Serialization.ProjectSerializer;
import EnvironmentVariable;
import Utils.Id;

namespace Artifact
{

 class ArtifactProjectImporter::Impl {
 private:
  QString inputPath_;

  QJsonDocument loadJsonDocument(const QString& path, UniString& errorMsg);

 public:
  struct SourceResolutionStats {
   int adoptedExisting = 0;
   int adoptedForEmptyOriginal = 0;
   int keptMissingCandidate = 0;
   int keptEmptyCandidate = 0;

   void reset() { *this = SourceResolutionStats{}; }

   void record(const ArtifactCore::SourceCandidateResolution& resolution) {
    switch (resolution.outcome) {
     case ArtifactCore::SourceCandidateOutcome::AdoptedExistingCandidate:
      ++adoptedExisting;
      break;
     case ArtifactCore::SourceCandidateOutcome::AdoptedCandidateForEmptyOriginal:
      ++adoptedForEmptyOriginal;
      break;
     case ArtifactCore::SourceCandidateOutcome::KeptOriginalMissingCandidate:
      ++keptMissingCandidate;
      break;
     case ArtifactCore::SourceCandidateOutcome::KeptOriginalEmptyCandidate:
      ++keptEmptyCandidate;
      break;
    }
   }
  };

  SourceResolutionStats sourceResolutionStats_;

  Impl();
  ~Impl();
  void setInputPath(const QString& path);
  ArtifactProjectImporterResult importProject();
  bool validateFile(const QString& path);
  UniString getFileFormatVersion(const QString& path);
 };

 ArtifactProjectImporter::Impl::Impl()
 {
 }

 ArtifactProjectImporter::Impl::~Impl()
 {
 }

 void ArtifactProjectImporter::Impl::setInputPath(const QString& path)
 {
  inputPath_ = path.trimmed();
 }

 QJsonDocument ArtifactProjectImporter::Impl::loadJsonDocument(const QString& path, UniString& errorMsg)
 {
  const QString normalizedPath = path.trimmed();
  if (normalizedPath.isEmpty() || !QFileInfo::exists(normalizedPath)) {
   errorMsg = UniString("Project file path is invalid");
   return QJsonDocument();
  }
  const QFileInfo pathInfo(normalizedPath);
  if (pathInfo.isDir()) {
   QJsonObject manifest;
   QMap<QString, QJsonObject> documents;
   if (!ArtifactCore::Serialization::ProjectSerializer::loadSplit(
           normalizedPath, manifest, documents)) {
    errorMsg = UniString("Failed to read split project documents");
    return QJsonDocument();
   }
   QString rootDocument = manifest.value(QStringLiteral("rootDocument")).toString();
   if (rootDocument.isEmpty()) {
    rootDocument = QStringLiteral("project");
   }
   if (!documents.contains(rootDocument)) {
    errorMsg = UniString("Split project root document is missing");
    return QJsonDocument();
   }
   QJsonObject root = documents.value(rootDocument);
   QJsonArray compositions = root.value(QStringLiteral("compositions")).toArray();
   for (int index = 0; index < compositions.size(); ++index) {
    const QJsonObject reference = compositions.at(index).toObject();
    const QString documentName = reference.value(QStringLiteral("$document")).toString();
    if (documentName.isEmpty()) {
     continue;
    }
    if (!documents.contains(documentName)) {
     errorMsg = UniString("Split project composition document is missing");
     return QJsonDocument();
    }
    compositions[index] = documents.value(documentName);
   }
   if (!compositions.isEmpty()) {
    root.insert(QStringLiteral("compositions"), compositions);
   }
   return QJsonDocument(root);
  }
  if (!pathInfo.isFile()) {
   errorMsg = UniString("Project file path is invalid");
   return QJsonDocument();
  }
  QFile file(normalizedPath);
  if (!file.open(QIODevice::ReadOnly)) {
   errorMsg = UniString("Failed to open file: " + file.errorString().toStdString());
   return QJsonDocument();
  }

  constexpr qint64 kMaxProjectFileBytes = 256LL * 1024LL * 1024LL;
  const qint64 projectFileBytes = file.size();
  if (projectFileBytes < 0 || projectFileBytes > kMaxProjectFileBytes) {
   file.close();
   errorMsg = UniString("Project file is too large");
   return QJsonDocument();
  }

  file.close();

  QJsonObject object;
  QString serializationError;
  if (!ArtifactCore::Serialization::ProjectSerializer::load(
          normalizedPath, object, &serializationError)) {
   errorMsg = UniString("Failed to read project document: " +
                        serializationError.toStdString());
   return QJsonDocument();
  }

  return QJsonDocument(object);
 }

 bool ArtifactProjectImporter::Impl::validateFile(const QString& path)
 {
  const QFileInfo fileInfo(path);
  if (path.trimmed().isEmpty() || !fileInfo.exists() || !fileInfo.isFile() ||
      !fileInfo.isReadable()) {
   qDebug() << "[Importer] Validation failed: input is missing or unreadable"
            << path;
   return false;
  }
  const QString extension = QFileInfo(path).suffix().toLower();
  if (extension == QStringLiteral("aep") ||
      extension == QStringLiteral("aepx") ||
      extension == QStringLiteral("mogrt")) {
    qWarning() << "[Importer] Unsupported interchange format:" << extension
              << "(AEP/MOGRT preflight is not implemented)";
   return false;
  }

  UniString errorMsg;
  QJsonDocument doc = loadJsonDocument(path, errorMsg);
  if (doc.isNull()) {
   qDebug() << "[Importer] Validation failed:" << errorMsg.toQString();
   return false;
  }
  if (!doc.isObject()) {
   qDebug() << "[Importer] Validation failed: root is not a JSON object";
   return false;
  }

  QJsonObject root = doc.object();
  if (!root.contains("name") || !root.value("name").isString() ||
      root.value("name").toString().trimmed().isEmpty()) {
   qDebug() << "[Importer] Validation failed: missing 'name' field";
   return false;
  }
  for (const QString& versionKey : {QStringLiteral("version"),
                                    QStringLiteral("minVersion")}) {
   if (!root.contains(versionKey)) {
    continue;
   }
   const QJsonValue versionValue = root.value(versionKey);
   bool ok = false;
   const float version = versionValue.isString()
       ? versionValue.toString().toFloat(&ok)
       : 0.0f;
   if (!versionValue.isString() || !ok || !std::isfinite(version) ||
       version < 0.0f) {
    qDebug() << "[Importer] Validation failed: invalid" << versionKey;
    return false;
   }
  }
  if (root.contains(QStringLiteral("version")) &&
      root.contains(QStringLiteral("minVersion"))) {
   bool versionOk = false;
   bool minVersionOk = false;
   const float version = root.value(QStringLiteral("version"))
       .toString().toFloat(&versionOk);
   const float minVersion = root.value(QStringLiteral("minVersion"))
       .toString().toFloat(&minVersionOk);
   if (versionOk && minVersionOk && minVersion > version) {
    qDebug() << "[Importer] Validation failed: minVersion exceeds version";
    return false;
   }
  }
  if (root.contains(QStringLiteral("compositions"))) {
   const QJsonValue compositionsValue = root.value(QStringLiteral("compositions"));
   if (!compositionsValue.isArray()) {
    qDebug() << "[Importer] Validation failed: 'compositions' is not an array";
    return false;
   }
   const QJsonArray compositions = compositionsValue.toArray();
   constexpr qsizetype kMaxPreflightCompositions = 10000;
   if (compositions.size() > kMaxPreflightCompositions) {
    qDebug() << "[Importer] Validation failed: too many compositions"
             << compositions.size();
    return false;
   }
   std::set<QString> compositionIds;
   for (int index = 0; index < compositions.size(); ++index) {
    if (!compositions.at(index).isObject()) {
     qDebug() << "[Importer] Validation failed: composition entry is not an object"
              << index;
     return false;
    }
    const QJsonObject composition = compositions.at(index).toObject();
    if (!composition.value(QStringLiteral("id")).isString() ||
        composition.value(QStringLiteral("id")).toString().trimmed().isEmpty()) {
     qDebug() << "[Importer] Validation failed: composition id is missing"
              << index;
     return false;
    }
    const QString compositionId = composition.value(QStringLiteral("id")).toString().trimmed();
    if (!compositionIds.insert(compositionId).second) {
     qDebug() << "[Importer] Validation failed: duplicate composition id"
              << compositionId;
     return false;
    }
    if (composition.contains(QStringLiteral("layers"))) {
     const QJsonValue layersValue = composition.value(QStringLiteral("layers"));
     if (!layersValue.isArray()) {
      qDebug() << "[Importer] Validation failed: composition layers is not an array"
               << compositionId;
      return false;
     }
     const QJsonArray layers = layersValue.toArray();
     constexpr qsizetype kMaxPreflightLayers = 100000;
     if (layers.size() > kMaxPreflightLayers) {
      qDebug() << "[Importer] Validation failed: too many layers"
               << compositionId << layers.size();
      return false;
     }
     std::set<QString> layerIds;
     std::vector<std::pair<QString, QString>> parentReferences;
     for (int layerIndex = 0; layerIndex < layers.size(); ++layerIndex) {
      if (!layers.at(layerIndex).isObject()) {
       qDebug() << "[Importer] Validation failed: layer entry is not an object"
                << compositionId << layerIndex;
       return false;
      }
      const QJsonObject layer = layers.at(layerIndex).toObject();
      if (layer.contains(QStringLiteral("id"))) {
       if (!layer.value(QStringLiteral("id")).isString() ||
           layer.value(QStringLiteral("id")).toString().trimmed().isEmpty()) {
        qDebug() << "[Importer] Validation failed: layer id is invalid"
                 << compositionId << layerIndex;
        return false;
       }
       const QString layerId = layer.value(QStringLiteral("id")).toString().trimmed();
       if (!layerIds.insert(layerId).second) {
        qDebug() << "[Importer] Validation failed: duplicate layer id"
                 << compositionId << layerId;
        return false;
       }
      }
      if (layer.contains(QStringLiteral("parentId")) &&
          !layer.value(QStringLiteral("parentId")).isString()) {
       qDebug() << "[Importer] Validation failed: layer parentId is not a string"
                << compositionId << layerIndex;
       return false;
      }
      const QString parentId = layer.value(QStringLiteral("parentId")).toString().trimmed();
      if (!parentId.isEmpty()) {
       const QString childId = layer.value(QStringLiteral("id")).toString().trimmed();
       parentReferences.emplace_back(childId, parentId);
      }
     }
     for (const auto& reference : parentReferences) {
      if (reference.first == reference.second ||
          !layerIds.contains(reference.second)) {
       qDebug() << "[Importer] Validation failed: unresolved layer parentId"
                << compositionId << reference.first << reference.second;
       return false;
      }
     }
     std::map<QString, QString> parentByLayer;
     for (const auto& reference : parentReferences) {
      if (!reference.first.isEmpty()) {
       parentByLayer[reference.first] = reference.second;
      }
     }
     for (const auto& entry : parentByLayer) {
      std::set<QString> visited;
      QString current = entry.first;
      while (parentByLayer.contains(current)) {
       if (!visited.insert(current).second) {
        qDebug() << "[Importer] Validation failed: cyclic layer parenting"
                 << compositionId << entry.first;
        return false;
       }
       current = parentByLayer.at(current);
      }
     }
    }
   }
  }

  qDebug() << "[Importer] File validated successfully";
  return true;
 }

 UniString ArtifactProjectImporter::Impl::getFileFormatVersion(const QString& path)
 {
  const QString extension = QFileInfo(path).suffix().toLower();
  if (extension == QStringLiteral("aep") ||
      extension == QStringLiteral("aepx") ||
      extension == QStringLiteral("mogrt")) {
   return UniString(QStringLiteral("unsupported.%1").arg(extension));
  }

  UniString errorMsg;
  QJsonDocument doc = loadJsonDocument(path, errorMsg);
  if (doc.isNull()) {
   return UniString("unknown");
  }

  QJsonObject root = doc.object();
  if (root.contains("version") && root["version"].isString()) {
   return UniString(root["version"].toString().toStdString());
  }

  return UniString("1.0");
 }

  ArtifactProjectImporterResult ArtifactProjectImporter::Impl::importProject()
  {
   ArtifactProjectImporterResult result;
   result.success = false;
   result.project = nullptr;
   result.compositionsLoaded = 0;
   result.layersLoaded = 0;
   sourceResolutionStats_.reset();

   if (inputPath_.isEmpty()) {
    result.errorMessage = UniString("Input path is empty");
    qDebug() << "[Importer] Error: Input path is empty";
    return result;
   }

   // プロジェクト変数を env マネージャへ登録 ($PROJECT_DIR / $PROJECT_NAME /
   // $PROJECT_FILE)。レイヤーのパステンプレート展開で使われる。
   {
    auto* envManager = ArtifactCore::EnvironmentVariableManager::instance();
    const QFileInfo projectInfo(inputPath_);
    envManager->setVariable(QStringLiteral("PROJECT_DIR"),
                            projectInfo.absolutePath());
    envManager->setVariable(QStringLiteral("PROJECT_NAME"),
                            projectInfo.completeBaseName());
    envManager->setVariable(QStringLiteral("PROJECT_FILE"),
                            projectInfo.absoluteFilePath());
   }

   const QString extension = QFileInfo(inputPath_).suffix().toLower();
   if (extension == QStringLiteral("aep") ||
       extension == QStringLiteral("aepx") ||
       extension == QStringLiteral("mogrt")) {
    result.errorMessage = UniString(
        "AEP/AEPX/MOGRT interchange import is not implemented");
    result.healthReport.isHealthy = false;
    result.healthReport.issues.push_back(HealthIssue{
        HealthIssueSeverity::Error,
        QStringLiteral("AEP/AEPX/MOGRT interchange import is not implemented"),
        QFileInfo(inputPath_).fileName(),
        QStringLiteral("UnsupportedInterchangeFormat")});
   qWarning() << "[Importer] Unsupported interchange format:" << extension
               << "(AEP/MOGRT preflight is not implemented)";
   return result;
   }

   if (!validateFile(inputPath_)) {
    result.errorMessage = UniString("Project preflight validation failed");
    result.healthReport.isHealthy = false;
    result.healthReport.issues.push_back(HealthIssue{
        HealthIssueSeverity::Error,
        QStringLiteral("Project preflight validation failed"),
        QFileInfo(inputPath_).fileName(),
        QStringLiteral("InvalidProjectPreflight")});
    qWarning() << "[Importer] Project preflight rejected input:" << inputPath_;
    return result;
   }

   // JSONドキュメントを読み込む
   UniString errorMsg;
   QJsonDocument doc = loadJsonDocument(inputPath_, errorMsg);
   if (doc.isNull()) {
    result.errorMessage = errorMsg;
    qDebug() << "[Importer] Error loading document:" << errorMsg.toQString();
    return result;
   }

   QJsonObject root = doc.object();

   // Version compatibility check
   QString fileVersion = root.contains("version") && root["version"].isString()
    ? root["version"].toString()
    : QStringLiteral("1.0");
   QString minVersion = root.contains("minVersion") && root["minVersion"].isString()
    ? root["minVersion"].toString()
    : fileVersion;

   // Current supported version
   static const QString kCurrentVersion = "1.1";
   static const QString kMinSupportedVersion = "1.0";

   // Check if file version is too new
   auto versionToFloat = [](const QString& v) -> float {
    bool ok = false;
    float val = v.toFloat(&ok);
    return ok ? val : 0.0f;
   };

   float fileVer = versionToFloat(fileVersion);
   float minSupportedVer = versionToFloat(kMinSupportedVersion);
   float currentVer = versionToFloat(kCurrentVersion);

   if (fileVer > currentVer) {
    qWarning() << "[Importer] File version" << fileVersion << "is newer than supported" << kCurrentVersion;
    result.errorMessage = UniString(QStringLiteral("Project file version %1 is newer than supported version %2. Please update the application.").arg(fileVersion, kCurrentVersion).toStdString());
    return result;
   }

   // Check if minVersion requirement is satisfied
   float minReqVer = versionToFloat(minVersion);
   if (minReqVer > currentVer) {
    qWarning() << "[Importer] File requires minimum version" << minVersion << "but current is" << kCurrentVersion;
    result.errorMessage = UniString(QStringLiteral("Project file requires minimum version %1 but current version is %2").arg(minVersion, kCurrentVersion).toStdString());
    return result;
   }

   qDebug() << "[Importer] Version check passed - file version:" << fileVersion << "min version:" << minVersion;
  const QJsonValue colorPipelineValue = root.value(QStringLiteral("colorPipelineVersion"));
  const double rawColorPipelineVersion = colorPipelineValue.isUndefined()
      ? static_cast<double>(ArtifactProject::LegacyColorPipelineVersion)
      : colorPipelineValue.toDouble();
  if ((!colorPipelineValue.isUndefined() && !colorPipelineValue.isDouble()) ||
      std::floor(rawColorPipelineVersion) != rawColorPipelineVersion) {
   result.errorMessage = UniString("Project colorPipelineVersion must be an integer");
   qWarning() << "[Importer] Invalid colorPipelineVersion" << colorPipelineValue;
   return result;
  }
  if (rawColorPipelineVersion < ArtifactProject::LegacyColorPipelineVersion ||
      rawColorPipelineVersion > ArtifactProject::CanonicalColorPipelineVersion) {
   result.errorMessage = UniString(
       QStringLiteral("Project color pipeline version %1 is not supported (supported: %2-%3)")
           .arg(rawColorPipelineVersion)
           .arg(ArtifactProject::LegacyColorPipelineVersion)
           .arg(ArtifactProject::CanonicalColorPipelineVersion)
           .toStdString());
   qWarning() << "[Importer] Unsupported colorPipelineVersion" << rawColorPipelineVersion;
   return result;
  }
  const int colorPipelineVersion = static_cast<int>(rawColorPipelineVersion);
  auto projectPtr = ArtifactCore::makeShared<ArtifactProject>();
  projectPtr->setColorPipelineVersion(colorPipelineVersion, false);

  // プロジェクト基本情報の読み込み
  if (root.contains("name") && root["name"].isString()) {
   projectPtr->setProjectName(root["name"].toString());
   qDebug() << "[Importer] Project name:" << root["name"].toString();
  }

  if (root.contains("author") && root["author"].isString()) {
   projectPtr->setAuthor(root["author"].toString());
   qDebug() << "[Importer] Author:" << root["author"].toString();
  }

  // AI向けメタデータの読み込み
  if (root.contains("ai_description") && root["ai_description"].isString()) {
   projectPtr->setAIDescription(root["ai_description"].toString());
   qDebug() << "[Importer] AI Description:" << root["ai_description"].toString();
  }

  if (root.contains("ai_tags") && root["ai_tags"].isArray()) {
   QStringList tags;
   QJsonArray tagsArray = root["ai_tags"].toArray();
   constexpr qsizetype kMaxImportedTags = 10000;
   qsizetype importedTags = 0;
   for (const auto& tagVal : tagsArray) {
    if (importedTags++ >= kMaxImportedTags) break;
    if (tagVal.isString()) {
     tags.append(tagVal.toString().trimmed().left(256));
    }
   }
   projectPtr->setAITags(tags);
   qDebug() << "[Importer] AI Tags:" << tags;
  }

  if (root.contains("ai_notes") && root["ai_notes"].isString()) {
   projectPtr->setAINotes(root["ai_notes"].toString());
   qDebug() << "[Importer] AI Notes:" << root["ai_notes"].toString();
  }

  if (root.contains("creationDefaults") && root["creationDefaults"].isObject()) {
   CreationDefaultsState state;
   state.fromJson(root["creationDefaults"].toObject());
   projectPtr->setCreationDefaultsState(state);
   qDebug() << "[Importer] Creation defaults restored";
  }

  if (root.contains("guideSet") && root["guideSet"].isObject()) {
   projectPtr->setGuideSet(GuideSet::fromJson(root["guideSet"].toObject()));
   qDebug() << "[Importer] Guide set restored";
  }

  // Restore source identities and versions before layer construction. Older
  // projects legitimately omit this section and rebuild it from source paths.
  // Reset only after the project metadata has passed the importer checks, so an
  // early parse failure does not discard the currently loaded project's leases.
  ArtifactCore::AssetManager::instance().resetSourceRegistry();
  if (root.contains("assets") && root["assets"].isObject()) {
   QJsonObject assets = root["assets"].toObject();
   // Preserve tracker payload in the import result. TrackerManager is global
   // mutable state and must only be replaced when ProjectManager commits the
   // imported project on the application thread.
   if (assets.contains("trackers") && assets["trackers"].isArray()) {
    result.trackerData = assets["trackers"].toArray();
   }
   if (assets.contains("sourceRegistry") && assets["sourceRegistry"].isObject()) {
    QJsonObject sourceRegistry = assets["sourceRegistry"].toObject();
    QJsonArray sources = sourceRegistry.value(QStringLiteral("sources")).toArray();
    const QString sourceProjectDirectory = QFileInfo(inputPath_).isDir()
        ? QFileInfo(inputPath_).absoluteFilePath()
        : QFileInfo(inputPath_).absolutePath();
    for (int i = 0; i < sources.size(); ++i) {
     if (!sources.at(i).isObject()) {
      continue;
     }
     QJsonObject source = sources.at(i).toObject();
     const QString relative = source.value(QStringLiteral("pathRelative"))
                                  .toString().trimmed();
     const QString original = source.value(QStringLiteral("path")).toString();
     const ArtifactCore::SourceCandidateResolution resolution =
         ArtifactCore::resolveProjectRelativeSource(
             sourceProjectDirectory,
             ArtifactCore::SourceResolutionCandidateKind::RegistryRelativePath,
             original,
             relative,
             true);
     sourceResolutionStats_.record(resolution);
     if (resolution.adopted) {
      source.insert(QStringLiteral("path"), resolution.resolvedPath);
     }
     sources[i] = source;
    }
    if (!sources.isEmpty()) {
     sourceRegistry.insert(QStringLiteral("sources"), sources);
     assets.insert(QStringLiteral("sourceRegistry"), sourceRegistry);
     root.insert(QStringLiteral("assets"), assets);
    }
    if (!ArtifactCore::AssetManager::instance().restoreSourceRegistrySnapshot(
            sourceRegistry)) {
     qWarning() << "[Importer] Source registry snapshot contained invalid entries";
    }
   }
  }

  // エクスポーターが追加したAIメタデータセクション
  if (root.contains("_ai_metadata") && root["_ai_metadata"].isObject()) {
   QJsonObject aiMeta = root["_ai_metadata"].toObject();
   if (aiMeta.contains("_ai_export_timestamp")) {
    qDebug() << "[Importer] Export Timestamp:" << aiMeta["_ai_export_timestamp"].toString();
   }
   if (aiMeta.contains("project_summary")) {
    QJsonObject summary = aiMeta["project_summary"].toObject();
    if (summary.contains("composition_count")) {
     qDebug() << "[Importer] AI Metadata - Composition Count:" << summary["composition_count"].toInt();
    }
   }
  }

  const QString layerSourceProjectDirectory = QFileInfo(inputPath_).isDir()
      ? QFileInfo(inputPath_).absoluteFilePath()
      : QFileInfo(inputPath_).absolutePath();
  std::function<void(QJsonObject&)> resolveLayerSourcePaths =
      [&](QJsonObject& object) {
       const QStringList keys = object.keys();
       for (const QString& key : keys) {
        const QJsonValue value = object.value(key);
        const bool isSourcePath =
            key == QStringLiteral("sourcePath") ||
            key.endsWith(QStringLiteral(".sourcePath")) ||
            key.endsWith(QStringLiteral(".depthMapPath"));
        const bool isSequencePaths =
            key == QStringLiteral("sequencePaths") ||
            key.endsWith(QStringLiteral(".sequencePaths"));
        if (isSourcePath && value.isString()) {
         const QString relative =
             object.value(key + QStringLiteral("Relative")).toString().trimmed();
         const ArtifactCore::SourceCandidateResolution resolution =
             ArtifactCore::resolveProjectRelativeSource(
                 layerSourceProjectDirectory,
                 ArtifactCore::SourceResolutionCandidateKind::ProjectRelativePath,
                 value.toString(),
                 relative,
                 true);
         sourceResolutionStats_.record(resolution);
         if (resolution.adopted) {
          object.insert(key, resolution.resolvedPath);
         }
        } else if (isSequencePaths && value.isArray()) {
         const QJsonArray relativePaths =
             object.value(key + QStringLiteral("Relative")).toArray();
         if (!relativePaths.isEmpty()) {
          QJsonArray resolvedPaths;
          const QJsonArray originalPaths = value.toArray();
          const qsizetype resolvedCount = std::max(
              originalPaths.size(), relativePaths.size());
          for (qsizetype i = 0; i < resolvedCount; ++i) {
           const QString original = i < originalPaths.size()
               ? originalPaths.at(i).toString()
               : QString();
           const QString relative = i < relativePaths.size()
               ? relativePaths.at(i).toString().trimmed()
               : QString();
           const ArtifactCore::SourceCandidateResolution resolution =
               ArtifactCore::resolveProjectRelativeSource(
                   layerSourceProjectDirectory,
                   ArtifactCore::SourceResolutionCandidateKind::ProjectRelativePath,
                   original,
                   relative,
                   false);
           sourceResolutionStats_.record(resolution);
           resolvedPaths.append(resolution.resolvedPath);
          }
          if (!resolvedPaths.isEmpty()) {
           object.insert(key, resolvedPaths);
          }
         }
        }

        if (value.isObject()) {
         QJsonObject child = value.toObject();
         resolveLayerSourcePaths(child);
         object.insert(key, child);
        } else if (value.isArray()) {
         QJsonArray children = value.toArray();
         for (int i = 0; i < children.size(); ++i) {
          if (!children.at(i).isObject()) {
           continue;
          }
          QJsonObject child = children.at(i).toObject();
          resolveLayerSourcePaths(child);
          children[i] = child;
         }
         object.insert(key, children);
        }
       }
      };

  // コンポジションの読み込み
  if (root.contains("compositions") && root["compositions"].isArray()) {
   QJsonArray compsArray = root["compositions"].toArray();
   constexpr qsizetype kMaxImportedCompositions = 10000;
   qsizetype importedCompositions = 0;
   for (const auto& compVal : compsArray) {
    if (importedCompositions++ >= kMaxImportedCompositions) break;
    if (!compVal.isObject()) continue;
    QJsonObject compObj = compVal.toObject();
    resolveLayerSourcePaths(compObj);
    if (!compObj.contains("id")) continue;

    QString idStr = compObj["id"].toString();
    QString compName = compObj.contains("name") && compObj["name"].isString()
     ? compObj["name"].toString()
     : QStringLiteral("Composition");

    // Use the canonical composition deserializer so dimensions, frame rate,
    // frame/work ranges, layer factory, IDs, parenting, and masks are restored
    // consistently with IPC and copy/paste import paths.
    auto compPtr = ArtifactAbstractComposition::fromJson(QJsonDocument(compObj));
    if (!compPtr) {
      qWarning() << "[Importer] Failed to deserialize composition:" << idStr;
      continue;
    }
    // Async project loading deserializes QObject-backed composition state on a
    // worker thread. Move the completed model to the application thread before
    // it is installed in the editor; PlaybackService queues frame changes to
    // the composition's affinity thread, which must remain alive and serviced.
    if (auto* application = QCoreApplication::instance()) {
      QThread* const applicationThread = application->thread();
      if (QThread::currentThread() != applicationThread) {
        for (const auto& layer : compPtr->allLayer()) {
          if (layer && layer->thread() == QThread::currentThread()) {
            layer->moveToThread(applicationThread);
          }
        }
        if (compPtr->thread() == QThread::currentThread()) {
          compPtr->moveToThread(applicationThread);
        }
      }
    }
    // The importer is also run on a worker thread. Defer UI-facing events until
    // ProjectManager installs the finished project on the application thread.
    projectPtr->addImportedComposition(compPtr, compName, false);
    result.compositionsLoaded++;
    result.layersLoaded += compPtr->allLayer().size();
    qDebug() << "[Importer] Loaded composition:" << compName
             << "with" << compPtr->allLayer().size() << "layers";
   }
  }

  // Project items (Footage, Folder, etc.) restoration
  if (root.contains("projectItems") && root["projectItems"].isArray()) {
   const QString projectDirectory = QFileInfo(inputPath_).isDir()
       ? QFileInfo(inputPath_).absoluteFilePath()
       : QFileInfo(inputPath_).absolutePath();
   const auto resolveRelativeIfPresent =
       [&](QJsonObject& item) {
        const QString absolutePath = item.value(QStringLiteral("filePath")).toString();
        const QString relativePath =
            item.value(QStringLiteral("filePathRelative")).toString().trimmed();
        const ArtifactCore::SourceCandidateResolution resolution =
            ArtifactCore::resolveProjectRelativeSource(
                projectDirectory,
                ArtifactCore::SourceResolutionCandidateKind::ProjectRelativePath,
                absolutePath,
                relativePath,
                true);
        sourceResolutionStats_.record(resolution);
        if (resolution.adopted) {
         item.insert(QStringLiteral("filePath"), resolution.resolvedPath);
        }
        const QJsonArray sequencePaths =
            item.value(QStringLiteral("sequencePaths")).toArray();
        const QJsonArray relativeSequencePaths =
            item.value(QStringLiteral("sequencePathsRelative")).toArray();
        if (!relativeSequencePaths.isEmpty()) {
         QJsonArray resolvedSequencePaths;
         const qsizetype resolvedCount = std::max(
             sequencePaths.size(), relativeSequencePaths.size());
         for (qsizetype i = 0; i < resolvedCount; ++i) {
          const QString original = i < sequencePaths.size()
              ? sequencePaths.at(i).toString()
              : QString();
          const QString relative = i < relativeSequencePaths.size()
              ? relativeSequencePaths.at(i).toString().trimmed()
              : QString();
          const ArtifactCore::SourceCandidateResolution entryResolution =
              ArtifactCore::resolveProjectRelativeSource(
                  projectDirectory,
                  ArtifactCore::SourceResolutionCandidateKind::ProjectRelativePath,
                  original,
                  relative,
                  false);
          sourceResolutionStats_.record(entryResolution);
          resolvedSequencePaths.append(entryResolution.resolvedPath);
         }
         if (!resolvedSequencePaths.isEmpty()) {
          item.insert(QStringLiteral("sequencePaths"), resolvedSequencePaths);
         }
        }
       };
   const QJsonArray sourceProjectItems = root["projectItems"].toArray();
   QJsonArray projectItemsArray;
   constexpr qsizetype kMaxImportedProjectItems = 100000;
   const qsizetype projectItemCount = std::min(
       sourceProjectItems.size(), kMaxImportedProjectItems);
   std::function<void(QJsonObject&)> resolveProjectItem =
       [&](QJsonObject& item) {
        if (item.value(QStringLiteral("type")).toString() ==
            QStringLiteral("footage")) {
         resolveRelativeIfPresent(item);
        }
        QJsonArray children = item.value(QStringLiteral("children")).toArray();
        for (int i = 0; i < children.size(); ++i) {
         if (!children.at(i).isObject()) {
          continue;
         }
         QJsonObject child = children.at(i).toObject();
         resolveProjectItem(child);
         children[i] = child;
        }
        if (!children.isEmpty()) {
         item.insert(QStringLiteral("children"), children);
        }
       };
   for (qsizetype i = 0; i < projectItemCount; ++i) {
    if (!sourceProjectItems.at(i).isObject()) {
     continue;
    }
    QJsonObject item = sourceProjectItems.at(i).toObject();
    resolveProjectItem(item);
    projectItemsArray.append(item);
   }
   projectPtr->restoreProjectItems(projectItemsArray);
   qDebug() << "[Importer] Project items restored:" << projectItemsArray.size() << "top-level items";
  }

  // 現在選択中のコンポジションを復元
  if (root.contains("currentCompositionId") && root["currentCompositionId"].isString()) {
   const QString currentCompositionIdStr = root["currentCompositionId"].toString().trimmed();
   if (!currentCompositionIdStr.isEmpty()) {
    projectPtr->setCurrentCompositionId(CompositionID(currentCompositionIdStr), false);
    qDebug() << "[Importer] Current composition restored:" << currentCompositionIdStr;
   }
  }

  // 拡張データ(コマンドパレット MRU 等)を復元
  if (root.contains("_extension_data") && root["_extension_data"].isObject()) {
   projectPtr->setExtensionData(root["_extension_data"].toObject());
  }

  // Restore project-scoped OCIO selection after the project data is parsed.
  // Missing or invalid external config files are handled by the manager's
  // existing fallback behavior and must not reject the project itself.
  if (root.contains(QStringLiteral("ocio")) && root[QStringLiteral("ocio")].isObject()) {
   if (auto* ocio = ArtifactOCIOManager::instance()) {
    ocio->fromJson(root[QStringLiteral("ocio")].toObject());
   }
  } else if (auto* ocio = ArtifactOCIOManager::instance()) {
   // Projects written before the OCIO root object stored generated UI colors
   // as renderer-ready encoded values. Preserve that appearance explicitly.
   ocio->setGeneratedColorPolicy(GeneratedColorPolicy::LegacyEncoded);
  }

  // 健康状態のチェックと自動修復の実行
  ArtifactProjectHealthChecker::checkAndRepair(projectPtr.get(), AutoRepairOptions{
      true, // repairFrameRanges
      false, // removeMissingAssets (アセットは後で再リンク可能にするため残すのが一般的)
      true, // normalizeCompositionRanges
      true  // removeBrokenReferences (存在しないコンポジションへの参照などは削除)
  });
  
  result.healthReport = ArtifactProjectHealthChecker::check(projectPtr.get());
  if (sourceResolutionStats_.adoptedExisting > 0 ||
      sourceResolutionStats_.adoptedForEmptyOriginal > 0 ||
      sourceResolutionStats_.keptEmptyCandidate > 0) {
      result.healthReport.issues.push_back(HealthIssue{
          HealthIssueSeverity::Info,
          QStringLiteral(
              "Source resolution: %1 existing candidate(s) adopted, %2 adopted for empty paths, %3 empty candidate(s) retained")
              .arg(sourceResolutionStats_.adoptedExisting)
              .arg(sourceResolutionStats_.adoptedForEmptyOriginal)
              .arg(sourceResolutionStats_.keptEmptyCandidate),
          QFileInfo(inputPath_).fileName(),
          QStringLiteral("SourceResolution")});
  }
  if (sourceResolutionStats_.keptMissingCandidate > 0) {
      result.healthReport.issues.push_back(HealthIssue{
          HealthIssueSeverity::Warning,
          QStringLiteral("%1 project-relative source candidate(s) were missing; stored paths were retained")
              .arg(sourceResolutionStats_.keptMissingCandidate),
          QFileInfo(inputPath_).fileName(),
          QStringLiteral("SourceResolution")});
  }
  if (!result.healthReport.isHealthy) {
      qWarning() << "[Importer] Project health check failed with issues:";
      for (const auto& issue : result.healthReport.issues) {
          qWarning() << "  [" << issue.category << "]" << issue.targetName << ":" << issue.message;
      }
  }

   result.project = projectPtr;
   result.success = true;
   if (sourceResolutionStats_.keptMissingCandidate > 0) {
    qWarning() << "[Importer][SourceResolution]"
               << sourceResolutionStats_.keptMissingCandidate
               << "project-relative candidate(s) missing; kept stored paths;"
               << sourceResolutionStats_.adoptedExisting << "adopted from existing candidates,"
               << sourceResolutionStats_.adoptedForEmptyOriginal
               << "adopted for empty stored paths";
   } else {
    qDebug() << "[Importer][SourceResolution]"
             << sourceResolutionStats_.adoptedExisting
             << "path(s) adopted from project-relative candidates,"
             << sourceResolutionStats_.keptEmptyCandidate
             << "empty candidate(s) kept as-is";
   }
   qDebug() << "[Importer] Project imported successfully - Compositions:"
            << result.compositionsLoaded << "Layers:" << result.layersLoaded;

   return result;
  }

 ArtifactProjectImporter::ArtifactProjectImporter() : impl_(new Impl())
 {
 }

 ArtifactProjectImporter::~ArtifactProjectImporter()
 {
  delete impl_;
 }

 void ArtifactProjectImporter::setInputPath(const QString& path)
 {
  impl_->setInputPath(path);
 }

 ArtifactProjectImporterResult ArtifactProjectImporter::importProject()
 {
  return impl_->importProject();
 }

 bool ArtifactProjectImporter::validateFile(const QString& path)
 {
  return impl_->validateFile(path);
 }

 UniString ArtifactProjectImporter::getFileFormatVersion(const QString& path)
 {
  return impl_->getFileFormatVersion(path);
 }

};
