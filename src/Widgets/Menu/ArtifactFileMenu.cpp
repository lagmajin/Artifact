module;
#include <utility>
#include <QObject>
#include <QMenu>
#include <QAction>
#include <QFileDialog>
#include <QDialog>
#include <QApplication>
#include <QDebug>
#include <QDesktopServices>
#include <QUrl>
#include <QInputDialog>
#include <QLineEdit>
#include <QFileInfo>
#include <QDir>
#include <QSet>
#include <QMessageBox>
#include <QPushButton>
#include <QProcess>
#include <QCoreApplication>
#include <QTimer>
#include <QPointer>
#include <QRegularExpression>
#include <QVector>
#include <QSettings>
#include <wobjectimpl.h>
#include <algorithm>

module Artifact.Menu.File;

import File.TypeDetector;
import Artifact.Project.Manager;
import Event.Bus;
import Artifact.Event.Project.State.Types;
import Artifact.Project.Packager;
import Artifact.Project.Statistics;
import Artifact.Composition.InitParams;
import Artifact.Service.Project;
import Artifact.Widgets.ImportAssetsDialog;
import Artifact.Widgets.ImportPsdDialog;
import Artifact.Export.Dialog;
import Application.AppSettings;
import Utils.Path;
import Artifact.Widgets.AppDialogs;
import Undo.UndoManager;
import Artifact.Layer.NLETransitionBridge;
import NLE.Core;
import NLE.OTIO;
import Artifact.Composition.Abstract;
import Artifact.Composition.InitParams;
import Artifact.Layer.Factory;
import Artifact.Layer.InitParams;
import Artifact.Render.Queue.Service;
import Artifact.Render.Queue.Presets;
import Translation.Manager;

namespace Artifact {
using namespace ArtifactCore;
namespace {
constexpr int kMaxRecentProjects = 5;

QString normalizedProjectPath(const QString& path)
{
    const QString trimmed = path.trimmed();
    return trimmed.isEmpty()
        ? QString()
        : QDir::cleanPath(QFileInfo(trimmed).absoluteFilePath());
}

QString menuText(const QString& key, const QString& fallback)
{
    return TranslationManager::instance().tr(key, fallback);
}

// Qt の保存ダイアログは拡張子を補わないことがあるため、書き出し形式に合わせて付与する。
QString pathWithExportSuffix(const QString& path, const QString& format)
{
    const QString suffix = format == QStringLiteral("mp4") ? QStringLiteral("mp4")
        : ArtifactCore::FileTypeDetector::supports(
              format, ArtifactCore::FileCapability::ImageExport)
            ? format
            : QStringLiteral("png");
    const QFileInfo info(path);
    if (info.suffix().compare(suffix, Qt::CaseInsensitive) == 0) {
        return path;
    }
    return info.absolutePath() + QLatin1Char('/') + info.completeBaseName() +
           QLatin1Char('.') + suffix;
}

void addRecentProject(const QString& path)
{
    const QString normalizedPath = normalizedProjectPath(path);
    if (normalizedPath.isEmpty()) {
        return;
    }
    auto* settings = ArtifactAppSettings::instance();
    if (!settings) {
        return;
    }
    auto recent = settings->recentProjectPaths();
    recent.removeAll(normalizedPath);
    recent.prepend(normalizedPath);
    while (recent.size() > kMaxRecentProjects) {
        recent.removeLast();
    }
    settings->setRecentProjectPaths(recent);
}

QStringList pruneMissingRecentProjects(const QStringList& paths)
{
    QStringList pruned;
    QSet<QString> seen;
    pruned.reserve(paths.size());
    for (const QString& path : paths) {
        const QString normalizedPath = normalizedProjectPath(path);
        if (normalizedPath.isEmpty() || seen.contains(normalizedPath)) {
            continue;
        }
        seen.insert(normalizedPath);
        if (QFileInfo(normalizedPath).exists()) {
            pruned.push_back(normalizedPath);
        }
    }
    return pruned;
}

bool confirmPotentiallyDestructiveAction(QWidget* parent, const QString& title, const QString& text)
{
    QMessageBox box(parent);
    box.setWindowTitle(title);
    box.setIcon(QMessageBox::Warning);
    box.setText(text);
    box.setMinimumWidth(760);
    box.setTextInteractionFlags(Qt::TextSelectableByMouse);

    auto* yesButton = box.addButton(menuText(QStringLiteral("dialog.button.yes"), QStringLiteral("はい")), QMessageBox::AcceptRole);
    auto* noButton = box.addButton(menuText(QStringLiteral("dialog.button.no"), QStringLiteral("いいえ")), QMessageBox::RejectRole);
    box.setDefaultButton(noButton);
    box.exec();
    return box.clickedButton() == yesButton;
}

// P0-2: 保存確認付き終了/プロジェクトクローズ
bool confirmUnsavedChanges(QWidget* parent, const QString& actionName)
{
    auto* svc = ArtifactProjectService::instance();
    if (!svc || !svc->hasProject()) return true;

    auto project = svc->getCurrentProjectSharedPtr();
    if (!project) return true;

    // Check if project is dirty
    bool hasUnsaved = project->isDirty();
    if (!hasUnsaved) {
        if (auto* undoMgr = UndoManager::instance()) {
            hasUnsaved = undoMgr->hasUnsavedChanges();
        }
    }

    if (!hasUnsaved) return true;

    QMessageBox box(parent);
    box.setWindowTitle(menuText(QStringLiteral("dialog.save.confirm_title"), QStringLiteral("保存の確認")));
    box.setIcon(QMessageBox::Warning);
    box.setText(menuText(QStringLiteral("dialog.save.changes"), QStringLiteral("プロジェクトに変更があります。%1 前に保存しますか？")).arg(actionName));
    box.setInformativeText(menuText(QStringLiteral("dialog.save.unsaved_warning"), QStringLiteral("未保存の変更は失われる可能性があります。")));

    auto* saveButton = box.addButton(menuText(QStringLiteral("dialog.button.save"), QStringLiteral("保存")), QMessageBox::AcceptRole);
    auto* discardButton = box.addButton(menuText(QStringLiteral("dialog.button.discard"), QStringLiteral("破棄")), QMessageBox::DestructiveRole);
    auto* cancelButton = box.addButton(menuText(QStringLiteral("dialog.button.cancel"), QStringLiteral("キャンセル")), QMessageBox::RejectRole);
    box.setDefaultButton(saveButton);

    box.exec();

    if (box.clickedButton() == cancelButton) return false;
    if (box.clickedButton() == discardButton) return true;

    // Save
    auto& manager = ArtifactProjectManager::getInstance();
    QString path = manager.currentProjectPath();
    if (path.isEmpty()) {
        path = QFileDialog::getSaveFileName(parent, menuText(QStringLiteral("dialog.save.project_title"), QStringLiteral("プロジェクトを保存")), QString(),
            "Artifact Project (*.artifact *.json);;All Files (*.*)");
        if (path.isEmpty()) return false;
    }
    auto result = manager.saveToFile(path);
    if (result.success) {
        return true;
    }

    const QString error = result.errorMessage.trimmed();
    QMessageBox::warning(
        parent, menuText(QStringLiteral("dialog.save.error"), QStringLiteral("保存できませんでした")),
        error.isEmpty()
            ? menuText(QStringLiteral("dialog.save.error_detail"), QStringLiteral("変更を保存できませんでした。保存先とプロジェクトの状態を確認してください。"))
            : menuText(QStringLiteral("dialog.save.error_with_detail"), QStringLiteral("変更を保存できませんでした。\n%1")).arg(error));
    return false;
}
}

class ArtifactFileMenu::Impl {
public:
    Impl(ArtifactFileMenu* menu);
    ~Impl() = default;

    QAction* createProjectAction = nullptr;
    QAction* openProjectAction = nullptr;
    QAction* saveProjectAction = nullptr;
    QAction* saveProjectAsAction = nullptr;
    QAction* saveNumberedCopyAction = nullptr;
    QAction* restoreLatestBackupAction = nullptr;
    QAction* closeProjectAction = nullptr;
    QAction* newCompositionAction = nullptr;
    QAction* importAssetsAction = nullptr;
    QAction* importOtioAction = nullptr;
    QAction* importPsdAction = nullptr;
    QAction* revealProjectFolderAction = nullptr;
    QAction* exportFontUsageAction = nullptr;
    QAction* restartAction = nullptr;
    QAction* quitAction = nullptr;
    QMenu* exportMenu = nullptr;
    QAction* exportCurrentFrameAction = nullptr;
    QAction* exportWorkAreaAction = nullptr;
    QAction* exportProjectPackageAction = nullptr;
    QAction* exportExternalManifestAction = nullptr;
    QAction* exportCompositionAction = nullptr;
    QAction* exportOtioAction = nullptr;
    QMenu* recentProjectsMenu = nullptr;
    QStringList cachedRecentProjects_; // 変更がない場合にメニューを再構築しないためのキャッシュ
    ArtifactFileMenu* menu_ = nullptr;

    void rebuildMenu();
    void handleCreateProject();
    void handleOpenProject();
    void handleSaveProject();
    void handleSaveProjectAs();
    void handleSaveNumberedCopy();
    void handleRestoreLatestBackup();
    void handleNewComposition();
    void handleImportAssets();
    void handleImportOtio();
    void handleImportPsd();
    void handleRevealProjectFolder();
    void handleExportCurrentFrame();
    void handleExportWorkArea();
    void handleExportProjectPackage();
    void handleExportExternalManifest();
    void handleExportComposition();
    void handleExportOtio();
    void handleExportFontUsage();
    void openProjectPath(const QString& path, bool addToRecent);
};

ArtifactFileMenu::Impl::Impl(ArtifactFileMenu* menu)
    : menu_(menu)
{
    createProjectAction = new QAction(menuText(QStringLiteral("menu.file.new_project"), QStringLiteral("新規プロジェクト(&N)...")));
    createProjectAction->setShortcut(QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_N));
    createProjectAction->setIcon(QIcon(resolveIconPath("Studio/filemenu_new_project.svg")));

    openProjectAction = new QAction(menuText(QStringLiteral("menu.file.open_project"), QStringLiteral("プロジェクトを開く(&O)...")));
    openProjectAction->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_O));
    openProjectAction->setIcon(QIcon(resolveIconPath("Studio/filemenu_open_project.svg")));

    saveProjectAction = new QAction(menuText(QStringLiteral("menu.file.save_project"), QStringLiteral("保存(&S)")));
    saveProjectAction->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_S));
    saveProjectAction->setIcon(QIcon(resolveIconPath("Studio/filemenu_save_project.svg")));

    saveProjectAsAction = new QAction(menuText(QStringLiteral("menu.file.save_as"), QStringLiteral("名前を付けて保存(&A)...")));
    saveProjectAsAction->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_S));
    saveProjectAsAction->setIcon(QIcon(resolveIconPath("Studio/filemenu_save_project_as.svg")));

    saveNumberedCopyAction = new QAction(menuText(QStringLiteral("menu.file.save_numbered_accel"), QStringLiteral("番号をつけて保存(&V)")), menu_);
    saveNumberedCopyAction->setToolTip(menuText(QStringLiteral("menu.file.save_numbered.tooltip"), QStringLiteral("現在のプロジェクトを番号付きコピーとして保存します。現在のプロジェクトは切り替わりません。")));
    restoreLatestBackupAction = new QAction(menuText(QStringLiteral("menu.file.restore_backup"), QStringLiteral("最新バックアップから復元")), menu_);

    closeProjectAction = new QAction(menuText(QStringLiteral("menu.file.close_project"), QStringLiteral("プロジェクトを閉じる")));
    closeProjectAction->setIcon(QIcon(resolveIconPath("Studio/filemenu_close_project.svg")));

    newCompositionAction = new QAction(menuText(QStringLiteral("menu.composition.new_composition"), QStringLiteral("新規コンポジション(&C)...")));
    newCompositionAction->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_N));
    newCompositionAction->setIcon(QIcon(resolveIconPath("Studio/filemenu_new_composition.svg")));

    importAssetsAction = new QAction(menuText(QStringLiteral("menu.file.import"), QStringLiteral("アセットを読み込み(&I)...")));
    importAssetsAction->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_I));
    importAssetsAction->setIcon(QIcon(resolveIconPath("Studio/filemenu_import_assets.svg")));
    importOtioAction = new QAction(menuText(QStringLiteral("menu.file.import_otio"), QStringLiteral("OpenTimelineIOを読み込む...")), menu);
    importPsdAction = new QAction(menuText(QStringLiteral("menu.file.import_psd"), QStringLiteral("PSD レイヤーを読み込む...")), menu);

    revealProjectFolderAction = new QAction(menuText(QStringLiteral("menu.file.reveal_folder"), QStringLiteral("プロジェクトフォルダを開く")));
    revealProjectFolderAction->setIcon(QIcon(resolveIconPath("Studio/filemenu_reveal_folder.svg")));

    exportFontUsageAction = new QAction(menuText(QStringLiteral("menu.file.export_fonts"), QStringLiteral("使用フォントレポートを書き出す...")));

    exportCompositionAction = new QAction(menuText(QStringLiteral("menu.file.export_game_ui"), QStringLiteral("CompositionをゲームUI形式で書き出す...")), menu);
    exportOtioAction = new QAction(menuText(QStringLiteral("menu.file.export_otio"), QStringLiteral("OpenTimelineIOを書き出す...")), menu);
    exportCurrentFrameAction = new QAction(menuText(QStringLiteral("menu.file.export_current_frame"), QStringLiteral("現在のフレームを書き出す...")), menu);
    exportWorkAreaAction = new QAction(menuText(QStringLiteral("menu.file.export_work_area"), QStringLiteral("ワークエリアを書き出す...")), menu);
    exportProjectPackageAction = new QAction(menuText(QStringLiteral("menu.file.export_package"), QStringLiteral("プロジェクトをパッケージ化...")), menu);
    exportExternalManifestAction = new QAction(menuText(QStringLiteral("menu.file.export_manifest"), QStringLiteral("外部ファイル依存マニフェストを書き出す...")), menu);

    restartAction = new QAction(menuText(QStringLiteral("menu.file.restart"), QStringLiteral("再起動")));
    restartAction->setIcon(QIcon(resolveIconPath("Studio/filemenu_restart.svg")));
    
    quitAction = new QAction(menuText(QStringLiteral("menu.file.quit"), QStringLiteral("終了(&Q)")));
    quitAction->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Q));
    quitAction->setIcon(QIcon(resolveIconPath("Studio/filemenu_quit.svg")));

    menu->addAction(createProjectAction);
    menu->addAction(openProjectAction);
    menu->addSeparator();
    menu->addAction(saveProjectAction);
    menu->addAction(saveProjectAsAction);
    menu->addAction(saveNumberedCopyAction);
    menu->addAction(restoreLatestBackupAction);
    menu->addSeparator();
    menu->addAction(newCompositionAction);
    menu->addAction(importAssetsAction);
    menu->addAction(importOtioAction);
    menu->addAction(importPsdAction);
    menu->addSeparator();
    menu->addAction(closeProjectAction);
    menu->addAction(revealProjectFolderAction);
    menu->addAction(exportFontUsageAction);
    exportMenu = menu->addMenu(menuText(QStringLiteral("menu.file.export_title"), QStringLiteral("エクスポート")));
    exportMenu->addAction(exportCompositionAction);
    exportMenu->addAction(exportOtioAction);
    exportMenu->addSeparator();
    exportMenu->addAction(exportCurrentFrameAction);
    exportMenu->addAction(exportWorkAreaAction);
    exportMenu->addSeparator();
    exportMenu->addAction(exportProjectPackageAction);
    exportMenu->addAction(exportExternalManifestAction);
    recentProjectsMenu = menu->addMenu(menuText(QStringLiteral("menu.file.recent_projects"), QStringLiteral("最近使ったプロジェクト")));
    recentProjectsMenu->setIcon(QIcon(resolveIconPath("Studio/filemenu_recent_projects.svg")));
    menu->addSeparator();
    menu->addAction(restartAction);
    menu->addAction(quitAction);

    QObject::connect(createProjectAction, &QAction::triggered, menu, [this]() { handleCreateProject(); });
    QObject::connect(openProjectAction, &QAction::triggered, menu, [this]() { handleOpenProject(); });
    QObject::connect(saveProjectAction, &QAction::triggered, menu, [this]() { handleSaveProject(); });
    QObject::connect(saveProjectAsAction, &QAction::triggered, menu, [this]() { handleSaveProjectAs(); });
    QObject::connect(saveNumberedCopyAction, &QAction::triggered, menu, [this]() { handleSaveNumberedCopy(); });
    QObject::connect(restoreLatestBackupAction, &QAction::triggered, menu, [this]() { handleRestoreLatestBackup(); });
    QObject::connect(newCompositionAction, &QAction::triggered, menu, [this]() { handleNewComposition(); });
    QObject::connect(importAssetsAction, &QAction::triggered, menu, [this]() { handleImportAssets(); });
    QObject::connect(importOtioAction, &QAction::triggered, menu, [this]() { handleImportOtio(); });
    QObject::connect(importPsdAction, &QAction::triggered, menu, [this]() { handleImportPsd(); });
    QObject::connect(revealProjectFolderAction, &QAction::triggered, menu, [this]() { handleRevealProjectFolder(); });
    QObject::connect(exportFontUsageAction, &QAction::triggered, menu,
                     [this]() { handleExportFontUsage(); });
    QObject::connect(exportCompositionAction, &QAction::triggered, menu,
                     [this]() { handleExportComposition(); });
    QObject::connect(exportOtioAction, &QAction::triggered, menu,
                     [this]() { handleExportOtio(); });
    QObject::connect(exportCurrentFrameAction, &QAction::triggered, menu,
                     [this]() { handleExportCurrentFrame(); });
    QObject::connect(exportWorkAreaAction, &QAction::triggered, menu,
                     [this]() { handleExportWorkArea(); });
    QObject::connect(exportProjectPackageAction, &QAction::triggered, menu,
                     [this]() { handleExportProjectPackage(); });
    QObject::connect(exportExternalManifestAction, &QAction::triggered, menu,
                     [this]() { handleExportExternalManifest(); });
    QObject::connect(closeProjectAction, &QAction::triggered, menu, &ArtifactFileMenu::projectClosed);
    QObject::connect(restartAction, &QAction::triggered, menu, &ArtifactFileMenu::restartApplication);
    QObject::connect(quitAction, &QAction::triggered, menu, &ArtifactFileMenu::quitApplication);
}

void ArtifactFileMenu::Impl::handleCreateProject()
{
    if (!menu_) return;
    if (!confirmUnsavedChanges(menu_, menuText(QStringLiteral("dialog.new_project.title"), QStringLiteral("新規プロジェクトを作成")))) {
        return;
    }

    const QStringList starterChoices = {
        QStringLiteral("Blank Project"),
        menuText(QStringLiteral("dialog.new_project.standard_template"), QStringLiteral("標準テンプレート（プロジェクト設定）")),
        QStringLiteral("Starter: Full HD Composition"),
        QStringLiteral("Starter: Vertical Ad Composition"),
        QStringLiteral("Starter: Square Social Composition")
    };
    bool starterOk = false;
    const QString starterChoice = QInputDialog::getItem(
        menu_, menuText(QStringLiteral("dialog.new_project.simple"), QStringLiteral("新規プロジェクト")),
        menuText(QStringLiteral("dialog.new_project.starter"), QStringLiteral("スターター:")), starterChoices, 0, false, &starterOk);
    if (!starterOk || starterChoice.trimmed().isEmpty()) {
        return;
    }

    bool ok = false;
    const QString name = QInputDialog::getText(
        menu_, menuText(QStringLiteral("dialog.new_project.simple"), QStringLiteral("新規プロジェクト")),
        menuText(QStringLiteral("dialog.new_project.name"), QStringLiteral("プロジェクト名:")),
        QLineEdit::Normal, QStringLiteral("UntitledProject"), &ok);
    if (!ok || name.trimmed().isEmpty()) {
        return;
    }
    auto& manager = ArtifactProjectManager::getInstance();
    auto result = manager.createProject(UniString(name.trimmed()), true);
    if (!result.isSuccess) {
        QMessageBox::warning(menu_, menuText(QStringLiteral("dialog.new_project.simple"), QStringLiteral("新規プロジェクト")),
                             menuText(QStringLiteral("dialog.new_project.failed"), QStringLiteral("プロジェクトを作成できませんでした。")));
        return;
    }
    const QString projectPath = manager.currentProjectPath();
    addRecentProject(projectPath);

    auto* svc = ArtifactProjectService::instance();
    if (!svc || starterChoice == starterChoices.front()) {
        return;
    }

    if (starterChoice == starterChoices.at(1)) {
        // ArtifactProjectManager resolves project defaults, last-used defaults,
        // and global defaults in the same order used by normal composition creation.
        manager.createComposition();
        return;
    }

    ArtifactCompositionInitParams starterParams = ArtifactCompositionInitParams::hdPreset();
    QString compName = QStringLiteral("Main");
    if (starterChoice == starterChoices.at(2)) {
        starterParams = ArtifactCompositionInitParams::hdPreset();
        compName = QStringLiteral("Main");
    } else if (starterChoice == starterChoices.at(3)) {
        starterParams = ArtifactCompositionInitParams::verticalPreset();
        compName = QStringLiteral("Vertical Ad");
    } else if (starterChoice == starterChoices.at(4)) {
        starterParams = ArtifactCompositionInitParams::squarePreset();
        compName = QStringLiteral("Square Social");
    }

    starterParams.setCompositionName(UniString(compName));
    svc->createComposition(starterParams);
}

void ArtifactFileMenu::Impl::handleOpenProject()
{
    if (!menu_) return;
    if (!confirmUnsavedChanges(menu_, menuText(QStringLiteral("dialog.open.confirm"), QStringLiteral("別のプロジェクトを開く")))) {
        return;
    }
    auto* settings = ArtifactAppSettings::instance();
    ArtifactProjectOpenPickerDialog picker(
        settings ? settings->recentProjectPaths() : QStringList{}, menu_);
    if (picker.exec() != QDialog::Accepted) return;
    const QString filePath = picker.selectedPath();
    if (filePath.isEmpty()) return;
    openProjectPath(filePath, true);
}

void ArtifactFileMenu::Impl::handleSaveProject()
{
    if (!menu_) return;
    auto& manager = ArtifactProjectManager::getInstance();
    QString path = manager.currentProjectPath();
    if (path.isEmpty()) {
        path = QFileDialog::getSaveFileName(menu_, menuText(QStringLiteral("dialog.save.project_title"), QStringLiteral("プロジェクトを保存")), QString(), "Artifact Project (*.artifact *.json);;All Files (*.*)");
        if (path.isEmpty()) return;
    }
    const QPointer<ArtifactFileMenu> menuGuard(menu_);
    manager.saveToFileAsync(
        path,
        [menuGuard, path](const ArtifactProjectExporterResult& result) {
            if (result.success) {
                addRecentProject(path);
                return;
            }
            qWarning() << "Save project failed" << result.errorMessage;
            if (menuGuard) {
                QMessageBox::warning(menuGuard, menuText(QStringLiteral("dialog.save.project_title"), QStringLiteral("プロジェクトを保存")),
                                     menuText(QStringLiteral("dialog.save.failed"), QStringLiteral("プロジェクトを保存できませんでした。\n%1"))
                                         .arg(result.errorMessage));
            }
        });
}

void ArtifactFileMenu::Impl::handleSaveProjectAs()
{
    if (!menu_) return;
    const QString path = QFileDialog::getSaveFileName(menu_, menuText(QStringLiteral("dialog.save_as.title"), QStringLiteral("名前を付けて保存")), QString(), "Artifact Project (*.artifact *.json);;All Files (*.*)");
    if (path.isEmpty()) return;
    const QPointer<ArtifactFileMenu> menuGuard(menu_);
    ArtifactProjectManager::getInstance().saveToFileAsync(
        path,
        [menuGuard, path](const ArtifactProjectExporterResult& result) {
            if (result.success) {
                addRecentProject(path);
                return;
            }
            qWarning() << "Save project as failed" << result.errorMessage;
            if (menuGuard) {
                QMessageBox::warning(menuGuard, menuText(QStringLiteral("dialog.save.project_title"), QStringLiteral("プロジェクトを保存")),
                                     menuText(QStringLiteral("dialog.save.failed"), QStringLiteral("プロジェクトを保存できませんでした。\n%1"))
                                         .arg(result.errorMessage));
            }
        });
}

void ArtifactFileMenu::Impl::handleSaveNumberedCopy()
{
    if (!menu_) return;
    const auto result = ArtifactProjectManager::getInstance().saveNumberedCopy();
    if (!result.success) {
        QMessageBox::warning(
            menu_, menuText(QStringLiteral("dialog.save_numbered.simple"), QStringLiteral("番号をつけて保存")),
            result.errorMessage.isEmpty()
                ? menuText(QStringLiteral("dialog.save_numbered.failed"), QStringLiteral("番号付きコピーを保存できませんでした。"))
                : result.errorMessage);
        return;
    }
    QMessageBox::information(
        menu_, menuText(QStringLiteral("dialog.save_numbered.simple"), QStringLiteral("番号をつけて保存")),
        menuText(QStringLiteral("dialog.save_numbered.success"), QStringLiteral("番号付きコピーを保存しました。現在のプロジェクトは変更されていません。")));
}

void ArtifactFileMenu::Impl::handleRestoreLatestBackup()
{
    if (!menu_) return;
    auto& manager = ArtifactProjectManager::getInstance();
    const QStringList backupPaths = manager.backupProjectPaths();
    if (backupPaths.isEmpty()) {
        QMessageBox::information(menu_, menuText(QStringLiteral("dialog.backup_restore.title"), QStringLiteral("バックアップ復元")),
                                 menuText(QStringLiteral("dialog.backup_restore.no_backup"), QStringLiteral("利用可能なバックアップがありません。")));
        return;
    }
    if (!confirmUnsavedChanges(menu_, menuText(QStringLiteral("dialog.backup_restore.confirm"), QStringLiteral("バックアップを復元する")))) return;
    QStringList choices;
    for (int index = 0; index < backupPaths.size(); ++index) {
        choices.append(menuText(QStringLiteral("dialog.backup_restore.generation"), QStringLiteral("世代 %1 — %2"))
                          .arg(index + 1)
                          .arg(QFileInfo(backupPaths.at(index)).lastModified().toString(
                              QStringLiteral("yyyy-MM-dd HH:mm:ss"))));
    }
    bool accepted = false;
    const QString choice = QInputDialog::getItem(
        menu_, menuText(QStringLiteral("dialog.backup_restore.title"), QStringLiteral("バックアップ復元")), menuText(QStringLiteral("dialog.backup_restore.select"), QStringLiteral("復元する世代:")),
        choices, 0, false, &accepted);
    if (!accepted || choice.isEmpty()) return;
    const int selectedIndex = choices.indexOf(choice);
    if (selectedIndex < 0 || !manager.restoreBackup(selectedIndex + 1)) {
        QMessageBox::warning(menu_, menuText(QStringLiteral("dialog.backup_restore.title"), QStringLiteral("バックアップ復元")),
                             menuText(QStringLiteral("dialog.backup_restore.failed"), QStringLiteral("選択したバックアップを復元できませんでした。")));
        return;
    }
    QMessageBox::information(menu_, menuText(QStringLiteral("dialog.backup_restore.title"), QStringLiteral("バックアップ復元")),
                             menuText(QStringLiteral("dialog.backup_restore.success"), QStringLiteral("選択したバックアップを復元しました。")));
}

void ArtifactFileMenu::Impl::handleNewComposition()
{
    if (!menu_) return;

    // Preset selection
    struct PresetEntry {
        QString label;
        ArtifactCompositionInitParams params;
    };
    ArtifactCompositionInitParams hd720Preset = ArtifactCompositionInitParams::hdPreset();
    hd720Preset.setResolution(1280, 720);
    hd720Preset.setFrameRate(30.0);
    ArtifactCompositionInitParams vertical60Preset = ArtifactCompositionInitParams::verticalPreset();
    vertical60Preset.setFrameRate(60.0);
    const QVector<PresetEntry> presets = {
        {QStringLiteral("1920 x 1080  @ 30fps (Full HD)"), ArtifactCompositionInitParams::hdPreset()},
        {QStringLiteral("2048 x 858   @ 24fps (Cinema)"), ArtifactCompositionInitParams::cinemaPreset()},
        {QStringLiteral("3840 x 2160  @ 30fps (4K UHD)"), ArtifactCompositionInitParams::fourKPreset()},
        {QStringLiteral("1280 x 720   @ 30fps (HD)"), hd720Preset},
        {QStringLiteral("1080 x 1920  @ 30fps (Vertical HD)"), ArtifactCompositionInitParams::verticalPreset()},
        {QStringLiteral("1080 x 1920  @ 60fps (Vertical 60)"), vertical60Preset},
        {QStringLiteral("1080 x 1080  @ 30fps (Square)"), ArtifactCompositionInitParams::squarePreset()},
        {QStringLiteral("1920 x 1080  @ 60fps (Full HD 60)"), ArtifactCompositionInitParams::fullHd60Preset()}
    };

    bool ok = false;
    QStringList presetLabels;
    presetLabels.reserve(presets.size() + 1);
    QSettings settings(QStringLiteral("ArtifactStudio"), QStringLiteral("Artifact"));
    const QString recentPreset = settings.value(QStringLiteral("recentCompositionPresetLabel")).toString();
    int recentIndex = -1;
    for (int i = 0; i < presets.size(); ++i) {
        if (presets.at(i).label == recentPreset) { recentIndex = i; break; }
    }
    if (recentIndex >= 0) presetLabels.push_back(QStringLiteral("★ %1").arg(recentPreset));
    for (const auto& preset : presets) presetLabels.push_back(preset.label);
    const QString selected = QInputDialog::getItem(menu_, menuText(QStringLiteral("dialog.new_composition.title"), QStringLiteral("新規コンポジション")), menuText(QStringLiteral("dialog.export.preset"), QStringLiteral("プリセット:")), presetLabels, 0, false, &ok);
    if (!ok) return;
    const QString preset = selected.startsWith(QStringLiteral("★ ")) ? selected.mid(2) : selected;

    ArtifactCompositionInitParams params = ArtifactCompositionInitParams::hdPreset();
    for (const auto& entry : presets) {
        if (entry.label == preset) { params = entry.params; break; }
    }

    const QString name = QInputDialog::getText(menu_, menuText(QStringLiteral("dialog.export.composition_name"), QStringLiteral("コンポジション名")), "名前:", QLineEdit::Normal, "Composition", &ok);
    if (!ok || name.trimmed().isEmpty()) return;

    settings.setValue(QStringLiteral("recentCompositionPresetLabel"), preset);
    params.setCompositionName(UniString(name.trimmed()));
    if (auto* svc = ArtifactProjectService::instance()) {
        svc->createComposition(params);
    }
}

void ArtifactFileMenu::Impl::handleImportAssets()
{
    if (!menu_) return;
    auto* svc = ArtifactProjectService::instance();
    if (!svc || !svc->hasProject()) {
        QMessageBox::warning(menu_, menuText(QStringLiteral("menu.file.import_title"), QStringLiteral("アセットを読み込み")),
                             menuText(QStringLiteral("dialog.import.no_project"), QStringLiteral("先にプロジェクトを開いてください。")));
        return;
    }
    ArtifactMediaImportPickerDialog picker(menu_);
    if (picker.exec() != QDialog::Accepted) return;
    const QStringList files = picker.selectedPaths();
    if (files.isEmpty()) return;
    ArtifactImportAssetsDialog dialog(files, menu_);
    if (dialog.exec() != QDialog::Accepted) return;
    const QStringList filtered = dialog.selectedPaths();
    if (filtered.isEmpty()) {
      return;
    }
    const QPointer<ArtifactFileMenu> menuGuard(menu_);
    svc->importAssetsFromPathsAsync(
        filtered,
        [menuGuard](const QStringList& imported) {
            if (!menuGuard || !imported.isEmpty()) {
                return;
            }
            QMessageBox::warning(menuGuard, menuText(QStringLiteral("menu.file.import_title"), QStringLiteral("アセットを読み込み")),
                                 menuText(QStringLiteral("dialog.import.no_assets"), QStringLiteral("読み込めるアセットがありませんでした。")));
        });
}

void ArtifactFileMenu::Impl::handleRevealProjectFolder()
{
    const QString path = ArtifactProjectManager::getInstance().currentProjectPath();
    if (path.isEmpty()) return;
    QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()));
}

void ArtifactFileMenu::Impl::handleImportPsd()
{
    if (!menu_) return;
    auto* svc = ArtifactProjectService::instance();
    if (!svc || !svc->hasProject()) {
        QMessageBox::warning(menu_, menuText(QStringLiteral("menu.file.import_psd"), QStringLiteral("PSD レイヤーを読み込む")),
                             menuText(QStringLiteral("dialog.import.no_project"), QStringLiteral("先にプロジェクトを開いてください。")));
        return;
    }
    const QString filePath = QFileDialog::getOpenFileName(
        menu_, menuText(QStringLiteral("menu.file.import_psd"), QStringLiteral("PSD レイヤーを読み込む")), QString(),
        QStringLiteral("Photoshop (*.psd *.psb);;All Files (*.*)"));
    if (filePath.isEmpty()) return;

    ArtifactImportPsdDialog dialog(filePath, menu_);
    if (!dialog.documentOpened()) {
        QMessageBox::warning(menu_, menuText(QStringLiteral("menu.file.import_psd"), QStringLiteral("PSD レイヤーを読み込む")),
                             menuText(QStringLiteral("dialog.import_psd.open_failed"),
                                      QStringLiteral("PSD を解析できませんでした。")));
        return;
    }
    if (dialog.exec() != QDialog::Accepted) return;
    const auto selections = dialog.selectedLayers();
    if (selections.isEmpty()) return;

    // The PSD file itself becomes the project asset once; every selected layer
    // then references that single asset through its own subimage index.
    const QPointer<ArtifactFileMenu> menuGuard(menu_);
    svc->importAssetsFromPathsAsync(
        QStringList{filePath},
        [menuGuard, svc, selections](const QStringList& imported) {
            if (!menuGuard || !svc) return;
            if (imported.isEmpty()) {
                QMessageBox::warning(menuGuard,
                                     menuText(QStringLiteral("menu.file.import_psd"), QStringLiteral("PSD レイヤーを読み込む")),
                                     menuText(QStringLiteral("dialog.import.no_assets"),
                                              QStringLiteral("PSD をアセットとして登録できませんでした。")));
                return;
            }
            const QString assetPath = imported.first();
            for (const auto& selection : selections) {
                ArtifactImageInitParams params(selection.name.trimmed().isEmpty()
                                                  ? QStringLiteral("PSD Layer")
                                                  : selection.name.trimmed());
                params.setImagePath(assetPath);
                // OIIO exposes the flattened PSD as subimage 0, so layer 0 of the
                // parsed list is subimage 1. PsdLayerInfo::subimageIndex already
                // stores that +1 value; the dialog keeps the parsed list index.
                params.setPsdSubimageIndex(selection.layerIndex + 1);
                svc->addLayerToCurrentComposition(params);
            }
        });
}

void ArtifactFileMenu::Impl::handleImportOtio()
{
    if (!menu_) return;
    const QString filePath = QFileDialog::getOpenFileName(
        menu_, menuText(QStringLiteral("menu.file.import_otio_title"), QStringLiteral("OpenTimelineIOを読み込む")), QString(),
        QStringLiteral("OpenTimelineIO (*.otio);;All Files (*.*)"));
    if (filePath.isEmpty()) return;

    ArtifactCore::NLE::NLEProjectStore store;
    ArtifactCore::NLE::SequenceId sequenceId;
    QVector<QString> warnings;
    if (!ArtifactCore::NLE::OtioAdapter::importTimelineFile(
            store, filePath, &sequenceId, &warnings)) {
        QMessageBox::warning(menu_, QStringLiteral("OpenTimelineIO"),
                             menuText(QStringLiteral("dialog.import_otio.failed"), QStringLiteral("OTIOを読み込めませんでした。\n%1"))
                                 .arg(warnings.join(QStringLiteral("\n"))));
        return;
    }

    const auto* sequence = store.sequence(sequenceId);
    const int trackCount = sequence ? sequence->trackOrder.size() : 0;
    const int clipCount = sequence ? store.clipIdsInSequence(sequenceId).size() : 0;
    qint64 importedDuration = sequence ? sequence->duration.duration() : 0;
    int transitionCount = 0;
    int unsupportedTransitionCount = 0;
    if (sequence) {
        for (const auto& trackId : sequence->trackOrder) {
            const auto* track = store.track(trackId);
            if (!track) continue;
            transitionCount += track->transitions.size();
            for (const auto& transitionId : track->transitions) {
                const auto* transition = store.transition(transitionId);
                if (transition && transition->kind != ArtifactCore::NLE::TransitionKind::Cut &&
                    transition->kind != ArtifactCore::NLE::TransitionKind::Crossfade &&
                    transition->kind != ArtifactCore::NLE::TransitionKind::Dissolve) {
                    ++unsupportedTransitionCount;
                }
            }
            for (const auto& clipId : track->clipOrder) {
                if (const auto* clip = store.clip(clipId)) {
                    importedDuration = qMax(importedDuration, clip->timelineRange.end());
                }
            }
        }
    }
    if (transitionCount > 0 && unsupportedTransitionCount > 0) {
        warnings.push_back(QStringLiteral(
                               "%1 transition(s) are preserved as timeline metadata; %2 complex transition(s) still await dedicated render application")
                               .arg(transitionCount)
                               .arg(unsupportedTransitionCount));
    }
    QString message = menuText(QStringLiteral("dialog.import_otio.success"), QStringLiteral("OTIOを読み込みました。\n\nシーケンス: %1\nトラック: %2\nクリップ: %3"))
        .arg(sequence ? sequence->name : QStringLiteral("(unknown)"))
        .arg(trackCount)
        .arg(clipCount);
    if (!warnings.isEmpty()) {
        message += menuText(QStringLiteral("dialog.warning.prefix"), QStringLiteral("\n\n警告:\n")) + warnings.join(QStringLiteral("\n"));
    }
    const auto choice = QMessageBox::question(
        menu_, QStringLiteral("OpenTimelineIO"),
        message + menuText(QStringLiteral("dialog.new_composition.confirm"), QStringLiteral("\n\n新しいCompositionを作成しますか？\n既存Compositionは変更されません。")),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
    if (choice != QMessageBox::Yes || !sequence) return;

    ArtifactCompositionInitParams params;
    params.setCompositionName(UniString(sequence->name.isEmpty()
        ? QStringLiteral("OTIO Import") : sequence->name));
    params.setFrameRate(sequence->timeBase.fps());
    params.setDurationFrames(qMax<qint64>(1, importedDuration));
    auto* service = ArtifactProjectService::instance();
    if (!service) return;
    service->createComposition(params);
    const auto composition = service->currentComposition().lock();
    if (!composition) {
        QMessageBox::warning(menu_, QStringLiteral("OpenTimelineIO"),
                             menuText(QStringLiteral("dialog.export.no_composition"), QStringLiteral("Import用Compositionを作成できませんでした。")));
        return;
    }

    int importedCount = 0;
    ArtifactLayerFactory layerFactory;
    for (const auto& trackId : sequence->trackOrder) {
        const auto* track = store.track(trackId);
        if (!track) continue;
        for (const auto& clipId : track->clipOrder) {
            const auto* clip = store.clip(clipId);
            const auto* source = clip ? store.source(clip->sourceId) : nullptr;
            if (!clip || !source) continue;
            const QString uri = source->uri;
            const QString path = uri.startsWith(QStringLiteral("file:///"))
                ? QUrl(uri).toLocalFile() : uri;
            const QString name = clip->name.isEmpty() ? source->displayName : clip->name;
            ArtifactAbstractLayerPtr layer;
            const QString suffix = QFileInfo(path).suffix().toLower();
            const bool isPlaceholder = uri.startsWith(QStringLiteral("artifact://"));
            if (isPlaceholder) {
                ArtifactNullLayerInitParams layerParams(name);
                layer = layerFactory.createNewLayer(layerParams);
                warnings.push_back(QStringLiteral("Created placeholder layer for unavailable source: %1")
                                       .arg(name));
            } else if (track->kind == ArtifactCore::NLE::TrackKind::Audio) {
                ArtifactAudioInitParams layerParams(name);
                layerParams.setAudioPath(path);
                layer = layerFactory.createNewLayer(layerParams);
            } else if (suffix == QStringLiteral("svg")) {
                ArtifactSvgInitParams layerParams(name);
                layerParams.setSvgPath(path);
                layer = layerFactory.createNewLayer(layerParams);
            } else if (QStringList{QStringLiteral("png"), QStringLiteral("jpg"), QStringLiteral("jpeg"),
                                  QStringLiteral("exr"), QStringLiteral("tif"), QStringLiteral("tiff"),
                                  QStringLiteral("webp")}.contains(suffix)) {
                ArtifactImageInitParams layerParams(name);
                layerParams.setImagePath(path);
                layer = layerFactory.createNewLayer(layerParams);
            } else {
                ArtifactVideoInitParams layerParams(name);
                layerParams.setVideoPath(path);
                layer = layerFactory.createNewLayer(layerParams);
            }
            if (!layer) {
                warnings.push_back(QStringLiteral("Failed to create imported layer: %1").arg(name));
                continue;
            }
            layer->setInPoint(FramePosition(clip->timelineRange.start()));
            layer->setOutPoint(FramePosition(clip->timelineRange.end()));
            layer->setVisible(clip->enabled);
            composition->appendLayerTop(layer);
            ++importedCount;
        }
    }
    for (const auto& trackId : sequence->trackOrder) {
        const auto* track = store.track(trackId);
        if (!track) continue;
        for (const auto& transitionId : track->transitions) {
            const auto* transition = store.transition(transitionId);
            const auto* leftClip = transition ? store.clip(transition->leftClipId) : nullptr;
            const auto* rightClip = transition ? store.clip(transition->rightClipId) : nullptr;
            if (!transition || !leftClip || !rightClip) continue;
            CompositionTimelineTransition importedTransition;
            switch (transition->kind) {
            case ArtifactCore::NLE::TransitionKind::Cut: importedTransition.kind = QStringLiteral("Cut"); break;
            case ArtifactCore::NLE::TransitionKind::Crossfade: importedTransition.kind = QStringLiteral("Crossfade"); break;
            case ArtifactCore::NLE::TransitionKind::Dissolve: importedTransition.kind = QStringLiteral("Dissolve"); break;
            case ArtifactCore::NLE::TransitionKind::Wipe: importedTransition.kind = QStringLiteral("Wipe"); break;
            case ArtifactCore::NLE::TransitionKind::Slide: importedTransition.kind = QStringLiteral("Slide"); break;
            case ArtifactCore::NLE::TransitionKind::Zoom: importedTransition.kind = QStringLiteral("Zoom"); break;
            case ArtifactCore::NLE::TransitionKind::GlitchDisplace: importedTransition.kind = QStringLiteral("GlitchDisplace"); break;
            case ArtifactCore::NLE::TransitionKind::Spin: importedTransition.kind = QStringLiteral("Spin"); break;
            case ArtifactCore::NLE::TransitionKind::LinearWipe: importedTransition.kind = QStringLiteral("LinearWipe"); break;
            case ArtifactCore::NLE::TransitionKind::RadialWipe: importedTransition.kind = QStringLiteral("RadialWipe"); break;
            case ArtifactCore::NLE::TransitionKind::Flip: importedTransition.kind = QStringLiteral("Flip"); break;
            case ArtifactCore::NLE::TransitionKind::Cube: importedTransition.kind = QStringLiteral("Cube"); break;
            case ArtifactCore::NLE::TransitionKind::Doors: importedTransition.kind = QStringLiteral("Doors"); break;
            case ArtifactCore::NLE::TransitionKind::LightLeak: importedTransition.kind = QStringLiteral("LightLeak"); break;
            case ArtifactCore::NLE::TransitionKind::GradientWipe: importedTransition.kind = QStringLiteral("GradientWipe"); break;
            case ArtifactCore::NLE::TransitionKind::IrisWipe: importedTransition.kind = QStringLiteral("IrisWipe"); break;
            case ArtifactCore::NLE::TransitionKind::BlockDissolve: importedTransition.kind = QStringLiteral("BlockDissolve"); break;
            }
            importedTransition.leftClipName = leftClip->name;
            importedTransition.rightClipName = rightClip->name;
            importedTransition.range = transition->range;
            importedTransition.enabled = transition->enabled;
            composition->addTimelineTransition(importedTransition);
        }
    }
    message += menuText(QStringLiteral("dialog.new_composition.success"), QStringLiteral("\n\n新規Compositionを作成しました。レイヤー: %1")).arg(importedCount);
    if (!warnings.isEmpty()) message += menuText(QStringLiteral("dialog.warning.prefix"), QStringLiteral("\n\n警告:\n")) + warnings.join(QStringLiteral("\n"));
    QMessageBox::information(menu_, QStringLiteral("OpenTimelineIO"), message);
}

void ArtifactFileMenu::Impl::openProjectPath(const QString& path, bool addToRecent)
{
    if (!menu_ || path.isEmpty()) {
        return;
    }
    if (!QFileInfo(path).exists()) {
        QMessageBox::warning(menu_, menuText(QStringLiteral("dialog.open.simple"), QStringLiteral("プロジェクトを開く")),
                             menuText(QStringLiteral("dialog.open.not_found"), QStringLiteral("ファイルが見つかりません。\n%1")).arg(path));
        auto* settings = ArtifactAppSettings::instance();
        if (!settings) {
            return;
        }
        auto recent = settings->recentProjectPaths();
        recent.removeAll(path);
        settings->setRecentProjectPaths(recent);
        cachedRecentProjects_.clear();
        return;
    }

    const QPointer<ArtifactFileMenu> menuGuard(menu_);
    ArtifactProjectManager::getInstance().loadFromFileAsync(
        path,
        [menuGuard, path, addToRecent](const ArtifactProjectImporterResult& result) {
            if (!menuGuard) {
                return;
            }
            if (!result.success) {
                const QString error = result.errorMessage.toQString();
                QMessageBox::warning(
                    menuGuard, menuText(QStringLiteral("dialog.open.simple"), QStringLiteral("プロジェクトを開く")),
                    error.isEmpty()
                        ? menuText(QStringLiteral("dialog.open.failed"), QStringLiteral("プロジェクトを開けませんでした。\n%1")).arg(path)
                        : menuText(QStringLiteral("dialog.open.failed"), QStringLiteral("プロジェクトを開けませんでした。\n%1")).arg(error));
                return;
            }
            if (addToRecent) {
                addRecentProject(path);
            }
        });
}

void ArtifactFileMenu::Impl::handleExportCurrentFrame()
{
    if (!menu_) return;
    auto* svc = ArtifactProjectService::instance();
    if (!svc || !svc->hasProject()) {
        QMessageBox::warning(menu_, menuText(QStringLiteral("menu.file.export_title"), QStringLiteral("エクスポート")), menuText(QStringLiteral("dialog.export.no_project_open"), QStringLiteral("プロジェクトが開かれていません。")));
        return;
    }
    
    auto comp = svc->currentComposition().lock();
    if (!comp) {
        QMessageBox::warning(menu_, menuText(QStringLiteral("menu.file.export_title"), QStringLiteral("エクスポート")), menuText(QStringLiteral("dialog.export.no_composition_selected"), QStringLiteral("コンポジションが選択されていません。")));
        return;
    }

const QString imagePatterns = ArtifactCore::FileTypeDetector::suffixPatterns(
        ArtifactCore::FileCapability::ImageExport);
    const QString filePath = QFileDialog::getSaveFileName(menu_, menuText(QStringLiteral("menu.file.export_current_frame_title"), QStringLiteral("現在のフレームを書き出し")),
        QString(), QStringLiteral("Images (%1);;All Files (*.*)").arg(imagePatterns));
    if (filePath.isEmpty()) return;

    // 現在フレームの書き出しはスクショ経路（GPU readback + ImageExporter）に統一する。
    // QPainter による CPU 再合成は GPU レンダリング・エフェクト・カラーグレードを
    // 全てバイパスし 8bit に落としていたため使用しない。
    const QString suffix = QFileInfo(filePath).suffix().toLower();
    // 未知の拡張子は PNG に差し替えず、能力表で受理された形式だけを使う。
    const QString format = ArtifactCore::FileTypeDetector::supports(
        suffix, ArtifactCore::FileCapability::ImageExport)
            ? suffix
            : QStringLiteral("png");
    const QString presetId = format == QStringLiteral("jpg") ||
            format == QStringLiteral("jpeg")
        ? QStringLiteral("jpeg_sequence")
        : format == QStringLiteral("exr")
            ? QStringLiteral("exr_sequence")
            : format == QStringLiteral("tiff") || format == QStringLiteral("tif")
                ? QStringLiteral("tiff_sequence")
                : format == QStringLiteral("bmp")
                    ? QStringLiteral("bmp_sequence")
                    : QStringLiteral("png_sequence");

    // Composition の最終フレームをレンダーキューに 1 フレームだけ投入して書き出す。
    // これによりワークエリア書き出しと同一の GPU 経路・AOV・final effects が通る。
    auto* queue = ArtifactRenderQueueService::instance();
    if (!queue) {
        QMessageBox::warning(menu_, menuText(QStringLiteral("menu.file.export_title"), QStringLiteral("エクスポート")),
            QStringLiteral("レンダリングキューを取得できませんでした。"));
        return;
    }

    const int beforeCount = queue->jobCount();
    queue->addRenderQueueWithPreset(comp->id(),
        comp->settings().compositionName().toQString(), presetId);
    if (queue->jobCount() <= beforeCount) {
        QMessageBox::warning(menu_, menuText(QStringLiteral("menu.file.export_title"), QStringLiteral("エクスポート")),
            QStringLiteral("レンダリングジョブを作成できませんでした。"));
        return;
    }
    const int jobIndex = queue->jobCount() - 1;

    const int64_t currentFrame = static_cast<int64_t>(comp->framePosition().framePosition());
    const QString outPath = pathWithExportSuffix(filePath, format);
    queue->setJobOutputPathAt(jobIndex, outPath);
    queue->setJobFrameRangeAt(jobIndex, static_cast<int>(currentFrame), static_cast<int>(currentFrame));
    queue->startRenderQueueAt(jobIndex);

    QMessageBox::information(menu_, menuText(QStringLiteral("menu.file.export_title"), QStringLiteral("エクスポート")),
        QString(menuText(QStringLiteral("dialog.export_frame.started"),
                         QStringLiteral("現在のフレームをレンダリングキューに追加しました:\n%1"))).arg(outPath));
}

void ArtifactFileMenu::Impl::handleExportWorkArea()
{
    if (!menu_) return;
    auto* svc = ArtifactProjectService::instance();
    if (!svc || !svc->hasProject()) {
        QMessageBox::warning(menu_, menuText(QStringLiteral("menu.file.export_title"), QStringLiteral("エクスポート")), menuText(QStringLiteral("dialog.export.no_project_open"), QStringLiteral("プロジェクトが開かれていません。")));
        return;
    }

    auto comp = svc->currentComposition().lock();
    if (!comp) {
        QMessageBox::warning(menu_, menuText(QStringLiteral("menu.file.export_title"), QStringLiteral("エクスポート")), menuText(QStringLiteral("dialog.export.no_composition_selected"), QStringLiteral("コンポジションが選択されていません。")));
        return;
    }

    // 書き出し形式を先に確定させる（プリセット選択に使うため拡張子ベースで選ぶ）。
    const QString workAreaImages = ArtifactCore::FileTypeDetector::suffixPatterns(
        ArtifactCore::FileCapability::ImageExport);
    const QString proposed = QFileDialog::getSaveFileName(menu_, menuText(QStringLiteral("dialog.render.work_area"), QStringLiteral("ワークエリアをレンダリング")),
        QString(), QStringLiteral("H.264 MP4 (*.mp4);;Images (%1);;All Files (*.*)").arg(workAreaImages));
    if (proposed.isEmpty()) return;

    const QString proposedSuffix = QFileInfo(proposed).suffix().toLower();
    const QString workAreaFormat = proposedSuffix == QStringLiteral("mp4") ? QStringLiteral("mp4")
        : ArtifactCore::FileTypeDetector::supports(
              proposedSuffix, ArtifactCore::FileCapability::ImageExport)
            ? proposedSuffix
            : QStringLiteral("png");

    const QString filePath = pathWithExportSuffix(proposed,
        workAreaFormat == QStringLiteral("mp4") ? QStringLiteral("mp4") : workAreaFormat);

    // ワークエリア書き出しはレンダーキューに委譲する。FFmpegEncoder / ImageExporter が
    // 既に正しく実装されており、CPU 再合成すると GPU パスと AOV を失うため。
    auto* queue = ArtifactRenderQueueService::instance();
    if (!queue) {
        QMessageBox::warning(menu_, menuText(QStringLiteral("menu.file.export_title"), QStringLiteral("エクスポート")),
            QStringLiteral("レンダリングキューを取得できませんでした。"));
        return;
    }

    const QString presetId = workAreaFormat == QStringLiteral("mp4")
        ? QStringLiteral("h264_mp4_standard")
        : workAreaFormat == QStringLiteral("jpg") || workAreaFormat == QStringLiteral("jpeg")
            ? QStringLiteral("jpeg_sequence")
            : workAreaFormat == QStringLiteral("exr")
                ? QStringLiteral("exr_sequence")
                : workAreaFormat == QStringLiteral("tiff") || workAreaFormat == QStringLiteral("tif")
                    ? QStringLiteral("tiff_sequence")
                    : workAreaFormat == QStringLiteral("bmp")
                        ? QStringLiteral("bmp_sequence")
                        : QStringLiteral("png_sequence");

    const int beforeCount = queue->jobCount();
    queue->addRenderQueueWithPreset(comp->id(),
        comp->settings().compositionName().toQString(), presetId);
    if (queue->jobCount() <= beforeCount) {
        QMessageBox::warning(menu_, menuText(QStringLiteral("menu.file.export_title"), QStringLiteral("エクスポート")),
            QStringLiteral("レンダリングジョブを作成できませんでした。"));
        return;
    }
    const int jobIndex = queue->jobCount() - 1;

    // ワークエリア範囲を job に設定し、指定パスへ書き出す。
    const FrameRange workArea = comp->workAreaRange();
    queue->setJobFrameRangeAt(jobIndex, static_cast<int>(workArea.start()), static_cast<int>(workArea.end()));
    queue->setJobOutputPathAt(jobIndex, filePath);
    if (workAreaFormat == QStringLiteral("exr")) {
        queue->setJobBitDepthAt(jobIndex, 16);
    }
    queue->startRenderQueueAt(jobIndex);

    QMessageBox::information(menu_, menuText(QStringLiteral("menu.file.export_title"), QStringLiteral("エクスポート")),
        QString(menuText(QStringLiteral("dialog.export_frames.queued"),
                         QStringLiteral("ワークエリアをレンダリングキューに追加しました:\n%1\n(%2 フレーム)"))).arg(filePath).arg(workArea.end() - workArea.start()));
}

void ArtifactFileMenu::Impl::handleExportProjectPackage()
{
    if (!menu_) return;
    auto* svc = ArtifactProjectService::instance();
    if (!svc || !svc->hasProject()) {
        QMessageBox::warning(menu_, menuText(QStringLiteral("menu.file.export_title"), QStringLiteral("エクスポート")), menuText(QStringLiteral("dialog.export.no_project_open"), QStringLiteral("プロジェクトが開かれていません。")));
        return;
    }
    
    const QString dirPath = QFileDialog::getExistingDirectory(menu_, menuText(QStringLiteral("dialog.export_package.title"), QStringLiteral("プロジェクトをパッケージ化")), 
        QString(), QFileDialog::ShowDirsOnly);
    if (dirPath.isEmpty()) return;

    auto project = svc->getCurrentProjectSharedPtr();
    if (!project) {
        QMessageBox::warning(menu_, menuText(QStringLiteral("menu.file.export_title"), QStringLiteral("エクスポート")),
                             menuText(QStringLiteral("dialog.export.no_project"), QStringLiteral("プロジェクトデータを取得できませんでした。")));
        return;
    }

    const PackageSettings settings{dirPath, false, false};
    if (!ArtifactProjectPackager::collectAndPackage(project.get(), settings)) {
        QMessageBox::warning(menu_, menuText(QStringLiteral("menu.file.export_title"), QStringLiteral("エクスポート")),
                             menuText(QStringLiteral("dialog.export_package.failed"), QStringLiteral("プロジェクトのパッケージ化に失敗しました。")));
        return;
    }
    QMessageBox::information(menu_, menuText(QStringLiteral("menu.file.export_title"), QStringLiteral("エクスポート")),
                             menuText(QStringLiteral("dialog.export_package.success"), QStringLiteral("プロジェクトをパッケージ化しました。\n%1")).arg(dirPath));
}

void ArtifactFileMenu::Impl::handleExportExternalManifest()
{
    if (!menu_) return;
    auto* service = ArtifactProjectService::instance();
    if (!service || !service->hasProject()) return;
    const QString path = QFileDialog::getSaveFileName(
        menu_, menuText(QStringLiteral("dialog.export_manifest.title"), QStringLiteral("外部ファイル依存マニフェスト")),
        QStringLiteral("external-files.json"), QStringLiteral("JSON (*.json)"));
    if (path.isEmpty()) return;
    const auto project = service->getCurrentProjectSharedPtr();
    if (!project || !ArtifactProjectStatistics::writeExternalFileManifest(project.get(), path)) {
        QMessageBox::warning(menu_, menuText(QStringLiteral("dialog.export_manifest.title_short"), QStringLiteral("依存マニフェスト")),
                             menuText(QStringLiteral("dialog.export_manifest.failed"), QStringLiteral("外部ファイル依存マニフェストの出力に失敗しました。")));
        return;
    }
    QMessageBox::information(menu_, menuText(QStringLiteral("dialog.export_manifest.title_short"), QStringLiteral("依存マニフェスト")),
                             menuText(QStringLiteral("dialog.export_manifest.success"), QStringLiteral("外部ファイル依存マニフェストを書き出しました。\n%1")).arg(path));
}

void ArtifactFileMenu::Impl::handleExportComposition()
{
    if (!menu_) return;
    auto* service = ArtifactProjectService::instance();
    if (!service || !service->hasProject()) {
        QMessageBox::warning(menu_, QStringLiteral("Composition Export"),
                             menuText(QStringLiteral("dialog.export.no_project_open"), QStringLiteral("プロジェクトが開かれていません。")));
        return;
    }
    const auto composition = service->currentComposition().lock();
    if (!composition) {
        QMessageBox::warning(menu_, QStringLiteral("Composition Export"),
                             menuText(QStringLiteral("dialog.export.no_composition_selected"), QStringLiteral("コンポジションが選択されていません。")));
        return;
    }
    QString errorMessage;
    if (ArtifactExportDialog::run(menu_, composition, &errorMessage)) {
        QMessageBox::information(menu_, QStringLiteral("Composition Export"),
                                 menuText(QStringLiteral("dialog.export.composition_success"), QStringLiteral("コンポジションを書き出しました。")));
    }
}

void ArtifactFileMenu::Impl::handleExportOtio()
{
    if (!menu_) return;
    auto* service = ArtifactProjectService::instance();
    if (!service || !service->hasProject()) {
        QMessageBox::warning(menu_, QStringLiteral("OpenTimelineIO"), menuText(QStringLiteral("dialog.export.no_project_open"), QStringLiteral("プロジェクトが開かれていません。")));
        return;
    }
    const auto composition = service->currentComposition().lock();
    if (!composition) {
        QMessageBox::warning(menu_, QStringLiteral("OpenTimelineIO"), menuText(QStringLiteral("dialog.export.no_composition_selected"), QStringLiteral("コンポジションが選択されていません。")));
        return;
    }
    const QString filePath = QFileDialog::getSaveFileName(
        menu_, menuText(QStringLiteral("menu.file.export_otio_title"), QStringLiteral("OpenTimelineIOを書き出す")), QStringLiteral("composition.otio"),
        QStringLiteral("OpenTimelineIO (*.otio);;All Files (*.*)"));
    if (filePath.isEmpty()) return;
    QVector<QString> warnings;
    if (!exportCompositionToOtioFile(*composition, filePath, &warnings)) {
        QMessageBox::warning(menu_, QStringLiteral("OpenTimelineIO"),
                             menuText(QStringLiteral("dialog.export_otio.failed"), QStringLiteral("OTIOを書き出せませんでした。\n%1")).arg(warnings.join(QStringLiteral("\n"))));
        return;
    }
    QString message = menuText(QStringLiteral("dialog.export_otio.success"), QStringLiteral("OTIOを書き出しました。\n%1")).arg(filePath);
    if (!warnings.isEmpty()) message += menuText(QStringLiteral("dialog.warning.prefix"), QStringLiteral("\n\n警告:\n")) + warnings.join(QStringLiteral("\n"));
    QMessageBox::information(menu_, QStringLiteral("OpenTimelineIO"), message);
}

void ArtifactFileMenu::Impl::handleExportFontUsage()
{
    if (!menu_) return;
    auto* service = ArtifactProjectService::instance();
    if (!service || !service->hasProject()) {
        QMessageBox::warning(menu_, menuText(QStringLiteral("dialog.export_fonts.title"), QStringLiteral("フォントレポート")),
                             menuText(QStringLiteral("dialog.export.no_project_open"), QStringLiteral("プロジェクトが開かれていません。")));
        return;
    }
    const QString directory = QFileDialog::getExistingDirectory(
        menu_, menuText(QStringLiteral("dialog.export_fonts.output"), QStringLiteral("使用フォントレポートの出力先")),
        QString(), QFileDialog::ShowDirsOnly);
    if (directory.isEmpty()) return;
    auto project = service->getCurrentProjectSharedPtr();
    if (!project || !ArtifactProjectStatistics::exportFontUsagePackage(
                        project.get(), directory)) {
        QMessageBox::warning(menu_, menuText(QStringLiteral("dialog.export_fonts.title"), QStringLiteral("フォントレポート")),
                             menuText(QStringLiteral("dialog.export_fonts.failed"), QStringLiteral("フォントレポートの出力に失敗しました。")));
        return;
    }
    QMessageBox::information(
        menu_, menuText(QStringLiteral("dialog.export_fonts.title"), QStringLiteral("フォントレポート")),
        menuText(QStringLiteral("dialog.export_fonts.success"), QStringLiteral("font-usage.json / font-usage.csv とフォント実体を出力しました。\n%1"))
            .arg(directory));
}

void ArtifactFileMenu::Impl::rebuildMenu()
{
    auto service = ArtifactProjectService::instance();
    bool hasProject = service && service->hasProject();
    saveProjectAction->setEnabled(hasProject);
    saveProjectAsAction->setEnabled(hasProject);
    saveNumberedCopyAction->setEnabled(hasProject &&
                                       !ArtifactProjectManager::getInstance()
                                            .currentProjectPath().trimmed().isEmpty());
    restoreLatestBackupAction->setEnabled(hasProject &&
                                          !ArtifactProjectManager::getInstance()
                                               .backupProjectPaths().isEmpty());
    closeProjectAction->setEnabled(hasProject);
    newCompositionAction->setEnabled(hasProject);
    importAssetsAction->setEnabled(hasProject);
    if (importOtioAction) importOtioAction->setEnabled(true);
    revealProjectFolderAction->setEnabled(hasProject);
    exportFontUsageAction->setEnabled(hasProject);
    const bool hasComposition = hasProject && service &&
                                 static_cast<bool>(service->currentComposition().lock());
    if (exportMenu) exportMenu->setEnabled(hasProject);
    if (exportCompositionAction) exportCompositionAction->setEnabled(hasComposition);
    if (exportOtioAction) exportOtioAction->setEnabled(hasComposition);
    if (exportCurrentFrameAction) exportCurrentFrameAction->setEnabled(hasComposition);
    if (exportWorkAreaAction) exportWorkAreaAction->setEnabled(hasComposition);
    if (exportProjectPackageAction) exportProjectPackageAction->setEnabled(hasProject);
    if (exportExternalManifestAction) exportExternalManifestAction->setEnabled(hasProject);

    // 最近使ったプロジェクトメニューを更新
    if (recentProjectsMenu) {
        auto* settings = ArtifactAppSettings::instance();
        const auto currentRecent = settings ? settings->recentProjectPaths() : QStringList{};
        auto recent = pruneMissingRecentProjects(currentRecent);
        if (settings && recent != currentRecent) {
            settings->setRecentProjectPaths(recent);
        }
        // リストが変わっていなければ再構築しない
        if (recent != cachedRecentProjects_) {
            cachedRecentProjects_ = recent;
            recentProjectsMenu->clear();
            if (recent.isEmpty()) {
                auto* noRecent = recentProjectsMenu->addAction(menuText(QStringLiteral("dialog.recent_projects.empty"), QStringLiteral("なし")));
                noRecent->setIcon(QIcon(resolveIconPath("Studio/filemenu_empty_recent.svg")));
                noRecent->setEnabled(false);
            } else {
                for (const auto& path : recent) {
                    QFileInfo fi(path);
                    QString displayName = fi.fileName();

                    auto* fileAction = recentProjectsMenu->addAction(displayName);
                    fileAction->setIcon(QIcon(resolveIconPath("Studio/filemenu_open_project.svg")));
                    fileAction->setData(path);
                    fileAction->setStatusTip(path);
                    fileAction->setToolTip(path);

                    QObject::connect(fileAction, &QAction::triggered, menu_, [this, path]() {
                        if (!confirmUnsavedChanges(menu_, menuText(QStringLiteral("dialog.recent_projects.open"), QStringLiteral("最近使ったプロジェクトを開く")))) {
                            return;
                        }
                        openProjectPath(path, true);
                    });
                }
            }
        }
    }
}

W_OBJECT_IMPL(ArtifactFileMenu)

ArtifactFileMenu::ArtifactFileMenu(QWidget* parent)
    : QMenu(parent), Impl_(new Impl(this))
{
    setTitle(menuText(QStringLiteral("menu.file.label"), QStringLiteral("ファイル(&F)")));
    setIcon(QIcon(resolveIconPath("Studio/menubar_file.svg")));
    connect(this, &QMenu::aboutToShow, this, &ArtifactFileMenu::rebuildMenu);
}

ArtifactFileMenu::~ArtifactFileMenu()
{
    delete Impl_;
}

void ArtifactFileMenu::rebuildMenu()
{
    Impl_->rebuildMenu();
}

void ArtifactFileMenu::projectCreateRequested()
{
    qDebug() << "Project create requested";
}

void ArtifactFileMenu::projectClosed()
{
    if (auto* svc = ArtifactProjectService::instance()) {
        if (!confirmUnsavedChanges(this, menuText(QStringLiteral("menu.file.close_project_title"), QStringLiteral("プロジェクトを閉じる")))) {
            return;
        }
    }
    ArtifactProjectManager::getInstance().closeCurrentProject();
    if (auto* svc = ArtifactProjectService::instance()) {
        ArtifactCore::globalEventBus().publish<ProjectChangedEvent>(
            ProjectChangedEvent{QString(), QString()});
    }
}

void ArtifactFileMenu::quitApplication()
{
    if (auto* svc = ArtifactProjectService::instance()) {
        if (!confirmUnsavedChanges(this, menuText(QStringLiteral("dialog.quit.title"), QStringLiteral("終了")))) {
            return;
        }
    }
    if (auto *owner = window()) {
        owner->setProperty("artifactUnsavedCloseGuardSatisfied", true);
    }
    QApplication::quit();
}

void ArtifactFileMenu::restartApplication()
{
    if (auto* svc = ArtifactProjectService::instance()) {
        if (!confirmUnsavedChanges(this, menuText(QStringLiteral("menu.file.restart_title"), QStringLiteral("再起動")))) {
            return;
        }
    }

    const QString program = QCoreApplication::applicationFilePath();
    QStringList args = QCoreApplication::arguments();
    if (!args.isEmpty()) {
        args.removeFirst();
    }
    const bool launched = QProcess::startDetached(program, args);
    if (!launched) {
        qWarning() << "Failed to restart application:" << program;
        return;
    }
    if (auto *owner = window()) {
        owner->setProperty("artifactUnsavedCloseGuardSatisfied", true);
    }
    QTimer::singleShot(0, []() {
        QApplication::quit();
    });
}

void ArtifactFileMenu::resetRecentFilesMenu()
{
    if (Impl_) {
        Impl_->cachedRecentProjects_.clear();
        if (Impl_->recentProjectsMenu) {
            Impl_->recentProjectsMenu->clear();
        }
    }
}

} // namespace Artifact
