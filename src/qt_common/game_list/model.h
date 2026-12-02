// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <memory>
#include <vector>
#include <QFileSystemWatcher>
#include <QStandardItemModel>
#include <QStringList>
#include <QThreadPool>
#include <QTimer>
#include <QVector>

#include "common/common_types.h"
#include "frontend_common/play_time_manager.h"
#include "qt_common/config/uisettings.h"

namespace Core {
class System;
}

class GameListDir;
class GameListWorker;
class QStandardItem;

namespace FileSys {
class ManualContentProvider;
class VfsFilesystem;
} // namespace FileSys

class GameListModel : public QStandardItemModel {
    Q_OBJECT

public:
    enum Column {
        COLUMN_NAME,
        COLUMN_FILE_TYPE,
        COLUMN_SIZE,
        COLUMN_PLAY_TIME,
        COLUMN_ADD_ONS,
        COLUMN_COUNT,
    };

    explicit GameListModel(std::shared_ptr<FileSys::VfsFilesystem> vfs_,
                           FileSys::ManualContentProvider* provider_,
                           const PlayTime::PlayTimeManager& play_time_manager_,
                           Core::System& system_, QObject* parent = nullptr);
    ~GameListModel() override;

    void AddDirEntry(GameListDir* entry_items);
    void AddEntry(const QList<QStandardItem*>& entry_items, GameListDir* parent);
    void DonePopulating(const QStringList& watch_list);
    /// Shows the size of a loose dump's folder in every row of that game (favorites included).
    void SetFolderSize(const QString& game_path, u64 size_bytes);

    void PopulateAsync(QVector<UISettings::GameDir>& game_dirs);
    void WorkerEvent();
    void SetScanEnabled(bool enabled, bool stop_worker = true);

    bool IsEmpty() const;
    bool HasGames() const;

    void ToggleFavorite(u64 program_id);

    void RefreshGameDirectory();
    void RefreshExternalContent();
    void ResetExternalWatcher();

    void RetranslateUI();

    QFileSystemWatcher* GetWatcher() const;

    void SetFlat(bool flat);

signals:
    void ShowList(bool show);
    void PopulatingCompleted(const QStringList& watch_list);
    void PopulatingStarted();
    void SnapshotRestored();
    void ScanResultsReady();
    void SaveConfig();

private:
    friend class GameListWorker;

    void AddFavorite(u64 program_id);
    void RemoveFavorite(u64 program_id);
    void Repopulate();
    void StopWorker();
    void RestoreSnapshot(QVector<UISettings::GameDir>& game_dirs);
    void SaveSnapshot();
    void ShowDirectories(std::vector<std::unique_ptr<GameListDir>> directories);
    void NameSharedLibraryFolders();

    bool m_flat = false;
    bool scan_enabled = true;
    bool snapshot_attempted = false;
    QString snapshot_context;
    QString scanning_context;
    QTimer snapshot_timer;
    QThreadPool snapshot_writer;
    std::vector<std::unique_ptr<GameListDir>> scanned_directories;
    std::vector<std::unique_ptr<GameListDir>> flat_directories;

    std::shared_ptr<FileSys::VfsFilesystem> vfs;
    FileSys::ManualContentProvider* provider;
    const PlayTime::PlayTimeManager& play_time_manager;
    Core::System& system;

    std::unique_ptr<GameListWorker> current_worker;
    QFileSystemWatcher* watcher = nullptr;
    QFileSystemWatcher* external_watcher = nullptr;
};
