// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: 2015 Citra Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "lichii/game/common.h"

#include <QLabel>
#include <QLineEdit>
#include <QHash>
#include <QList>
#include <QPair>
#include <QPixmap>
#include <QSet>
#include <QPushButton>
#include <QStandardItemModel>
#include <QString>
#include <QThreadPool>
#include <QVBoxLayout>
#include <QVector>
#include <atomic>
#include <memory>
#include <utility>
#include <QWidget>

#include "common/common_types.h"
#include "core/core.h"
#include "frontend_common/play_time_manager.h"
#include "qt_common/config/uisettings.h"
#include "qt_common/game_list/model.h"
#include "qt_common/util/game.h"

class QVariantAnimation;

class GameListModel;
class QLineEdit;
class GameTree;
class GameGrid;
class GameHome;
class LibraryArtwork;
class GameListSearchField;
class LibraryLoading;
class GameListWorker;
class GameListDir;
class MainWindow;
enum class AmLaunchType;
enum class StartGameType;


class QAbstractItemView;
namespace Core {
class System;
}

namespace FileSys {
class ManualContentProvider;
class VfsFilesystem;
} // namespace FileSys

enum class GameListOpenTarget {
    SaveData,
    ModData,
};

enum class DumpRomFSTarget {
    Normal,
    SDMC,
};

class GameList : public QWidget {
    Q_OBJECT

public:
    explicit GameList(std::shared_ptr<FileSys::VfsFilesystem> vfs_,
                      FileSys::ManualContentProvider* provider_,
                      PlayTime::PlayTimeManager& play_time_manager_, Core::System& system_,
                      MainWindow* parent = nullptr);
    ~GameList() override;

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;
    QModelIndex GetFilterResult();
    void ClearFilter();
    void SetFilterFocus();
    void RestoreFocus();
    void RefreshHome();
    void SetSuspendedGame(QString path = {}, u64 program_id = 0, bool loading = false);
    void SetSuspendedGameLoading(bool loading);
    void FocusSuspendedGame();
    QPair<QRect, QPixmap> TransitionArtworkForGame(const QString& filename, u64 program_id,
                                                  const QWidget& surface) const;
    void SetFilterVisible(bool visibility);
    bool IsEmpty() const;
    QModelIndex SelectedGame() const;
    bool IsPopulating() const;
    bool IsVerifyingVisibleRows() const;

    void PopulateAsync(QVector<UISettings::GameDir>& game_dirs);
    void SetScanEnabled(bool enabled, bool stop_worker = true);
    bool IsScanEnabled() const;
    void SetReportableProgramId(u64 program_id);
    /// The File menu's NAND install action: while it is disabled an install is running.
    void SetInstallAction(QAction* action);

    void SaveInterfaceLayout();
    void LoadInterfaceLayout();

    QStandardItemModel* GetModel() const;

    QWidget* NavigationTarget() const;
    bool UsesFastDirectionalRepeat(const QWidget& focus) const;
    enum class ControllerNavigation { Unhandled, Handled, FocusMenu, FocusAbove, FocusBelow };
    ControllerNavigation HandleControllerNavigation(const QWidget& focus, Qt::Key key,
                                                    bool repeated);
    bool ReturnFromCollection();
    bool IsHomeShelfVisible() const;
    void PrioritizeShowcaseLaunch(const QString& filename, u64 program_id);
    bool OpenSelectedGameMenu();
    bool IsSuspendedGame(const QString& path, u64 program_id = 0) const;

    void ResetViewMode();
    void SetSpotlightSearch(QLineEdit* editor);
    void SetSpotlightTreeLayout(bool enabled);
    bool UsesTreeLayout() const;
    void SetPlatform(Lichii::LibraryPlatform platform);
    void SetLibrarySort(Lichii::LibrarySort sort);
    void PlaySelected();
    void PlaySingleResult();
    void SelectProgram(u64 program_id);
    void ShowSelectedGameMenu(const QPoint& position);
    void UpdateSpotlightSelection();

public slots:
    void SetNupConversionRunning(bool running);
    void SetNxToolRunning(bool running);
    void RefreshPresentation();
    void RefreshContent(bool reload_keys = false);
    void InvalidateCache();
    void RefreshPath(const QString& path);
    void UpdatePlayTime(u64 program_id);
    /// Shows a new name for every library entry of the program, without a rescan.
    void SetGameTitle(u64 program_id, const QString& title);
    /// The user saved or removed the program's custom artwork: a lookup still running for it
    /// does not replace that choice.
    void OnCustomArtworkChanged(u64 program_id);
    void UpdateIconSizes();
    void OnPopulate();

signals:
    void LibraryChanged(const QModelIndex& game, int count);
    void LibrarySortChanged(const QString& column_name);
    void LibraryEnabledChanged(bool enabled);
    void ProfileRequested();
    void ArtworkUpdated(u64 program_id);
    void ResumeGameRequested();
    void StopGameRequested();
    void ReportCompatibilityRequested(u64 program_id);
    void BootGame(const QString& game_path, u64 program_id, StartGameType type);
    void GameChosen(const QString& game_path, u64 title_id = 0);
    void OpenFolderRequested(u64 program_id, GameListOpenTarget target,
                             const std::string& game_path);
    void OpenTransferableShaderCacheRequested(u64 program_id);
    void PrepareShaderWarmRequested(u64 program_id, const std::string& game_path);
    void DeleteShaderWarmRequested(u64 program_id);
    void PrecompileShadersRequested(u64 program_id, const std::string& game_path, bool on);
    void InstallContentRequested(u64 program_id);
    void RemoveInstalledEntryRequested(u64 program_id, QtCommon::Game::InstalledEntryType type);
    void RemoveFileRequested(u64 program_id, QtCommon::Game::GameListRemoveTarget target,
                             const std::string& game_path);
    void RemovePlayTimeRequested(u64 program_id);
    void SetPlayTimeRequested(u64 program_id);
    void DumpRomFSRequested(u64 program_id, const std::string& game_path, DumpRomFSTarget target);
    void VerifyIntegrityRequested(const std::string& game_path);
    void ConvertToNupRequested(const std::string& game_path);
    void ExtractNupRequested(const std::string& game_path);
    void EditNupMetadataRequested(const std::string& game_path);
    void ConvertToNxRequested(const std::string& game_path);
    void AddToNxRequested(const std::string& game_path);
    void RemoveFromNxRequested(const std::string& game_path);
    void EditNxMetadataRequested(const std::string& game_path);
    void CopyTIDRequested(u64 program_id);
    void CreateShortcut(u64 program_id, const std::string& game_path,
                        const QtCommon::Game::ShortcutTarget target);
    void OpenPerGameGeneralRequested(u64 program_id, const std::string& file);
    void LinkToRyujinxRequested(const u64& program_id);
    void OpenDirectory(const QString& directory);
    void AddDirectory();
    void ShowList(bool show);
    void PopulatingCompleted();
    void SaveConfig();

private slots:
    void OnTextChanged(const QString& new_text);
    void OnFilterCloseClicked();
    void OnRowsReady();

private:
    void SetupViews();
    void SetupScrollAnimation();
    void UpdateLoadingPresentation();
    void FocusFilterFromController();
    bool eventFilter(QObject* obj, QEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void changeEvent(QEvent*) override;

    bool IsEntryHidden(const QModelIndex& index) const;
    QString FilterText() const;
    QModelIndex SpotlightSelection();
    void ValidateEntry(const QModelIndex& item);

    void ToggleFavorite(u64 program_id);

    void PopupContextMenu(const QPoint& menu_location);
    void ShowContextMenu(const QModelIndex& item, const QPoint& global_position);
    void RefreshLibraryView();
    QModelIndex UpdateSuspendedGameRows();
    void AddGamePopup(QMenu& context_menu, const QModelIndex& game);
    void AddCustomDirPopup(QMenu& context_menu, QModelIndex selected);
    void AddPermDirPopup(QMenu& context_menu, QModelIndex selected);
    void AddFavoritesPopup(QMenu& context_menu);

    void RetranslateUI();

    /// Queues a SteamGridDB lookup for every game without artwork and a banner prefetch for every
    /// game, once per game per session, while automatic artwork is on.
    void QueueArtworkLookups();
    bool RecordLibraryChanges();
    /// Queues one game; forced lookups run again and replace existing custom artwork.
    void QueueArtworkLookup(u64 program_id, const QString& title, bool forced);
    void StartArtworkLookups();
    /// Shows the program's custom artwork, else its cached online cover, in every library entry
    /// of it, without a rescan.
    void ShowArtwork(u64 program_id);
    QString GameTitle(u64 program_id, bool only_without_artwork = false) const;

    friend class GameListSearchField;

    std::shared_ptr<FileSys::VfsFilesystem> vfs;
    FileSys::ManualContentProvider* provider;
    GameListSearchField* search_field = nullptr;
    LibraryLoading* loading_panel = nullptr;
    QPushButton* resume_unlisted_game = nullptr;

    // The live session identity survives model sorting and view changes.
    QString suspended_game_path;
    u64 suspended_program_id = 0;
    bool suspended_game_loading = false;
    MainWindow* main_window = nullptr;
    QWidget* pan_surface = nullptr;
    QVBoxLayout* layout = nullptr;

    GameTree* tree_view = nullptr;
    GameGrid* grid_view = nullptr;
    GameHome* home_view = nullptr;
    GameHome* classic_home = nullptr;
    GameHome* showcase_home = nullptr;
    GameListModel* item_model = nullptr;
    LibraryArtwork* library_artwork = nullptr;
    Settings::GameListMode game_list_mode;
    bool spotlight_tree_layout = false;
    std::optional<Lichii::LibrarySort> spotlight_sort;
    Lichii::LibraryPlatform spotlight_platform = Lichii::LibraryPlatform::All;
    QLineEdit* spotlight_search = nullptr;
    int spotlight_count = 0;
    bool spotlight_active = false;

    QVariantAnimation* vertical_scroll = nullptr;
    QVariantAnimation* horizontal_scroll = nullptr;
    int vertical_scroll_target = 0;
    int horizontal_scroll_target = 0;

    const PlayTime::PlayTimeManager& play_time_manager;
    Core::System& system;

    bool m_isTreeMode = true;
    bool m_populating = false;
    bool library_loading = true;
    bool library_update_pending = false;
    QString refreshing_game_path;
    u64 refreshing_game_id{};
    QPoint refreshing_scroll;
    bool nup_conversion_running{};
    bool nx_tool_running{};
    u64 reportable_program_id{};
    QAction* install_action{};
    QAbstractItemView* m_currentView = nullptr;
    QWidget* current_page = nullptr;

    struct ArtworkLookup {
        u64 program_id;
        QString title;
        bool forced{};
        /// Only the newest lookup of a program may save its result.
        u64 serial{};
        /// The API key the lookup ran with.
        std::string key;
        /// The language the lookup was queued for; the store query and cache path use it.
        int language_index{};
        std::string language_tag;
    };
    QList<ArtworkLookup> artwork_queue;
    QSet<u64> artwork_attempted;
    QHash<u64, u64> artwork_newest;
    /// Programs whose running newest lookup was asked for by the user.
    QSet<u64> artwork_forced;
    u64 artwork_serial = 0;
    /// The API key the attempted games were looked up with.
    std::string artwork_key;
    int artwork_running = 0;
    bool artwork_failure_logged = false;
    /// Programs whose looked up artwork was saved since the last scan finished. A scan can add
    /// their rows with the default picture after the save, so the artwork is shown again.
    QSet<u64> artwork_saved;
    std::shared_ptr<std::atomic_bool> artwork_cancel = std::make_shared<std::atomic_bool>(false);
    /// Lookups wait on the network: their own threads keep them from holding up a library scan
    /// on the global pool.
    QThreadPool artwork_pool;
};
