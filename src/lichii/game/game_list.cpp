// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: 2015 Citra Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <array>
#include <filesystem>
#include <functional>
#include <utility>

#include <QLineEdit>
#include <QAbstractItemView>
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QList>
#include <QListView>
#include <QMenu>
#include <QMouseEvent>
#include <QPushButton>
#include <QScrollBar>
#include <QScroller>
#include <QScrollerProperties>
#include <QStyle>
#include <QToolButton>
#include <QFutureWatcher>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSortFilterProxyModel>
#include <QTimer>
#include <QVariantAnimation>
#include <QWheelEvent>
#include <QtConcurrent/QtConcurrentRun>
#include <qlayoutitem.h>

#include "common/common_types.h"
#include "common/fs/fs_util.h"
#include "common/logging.h"
#include "core/core.h"
#include "core/file_sys/control_metadata.h"
#include "core/file_sys/nup_writer.h"
#include "lichii/util/interaction_feedback.h"
#ifdef LICHII_NX_TOOLS
#include "lichii/nx_tools.h"
#endif
#include "core/file_sys/patch_manager.h"
#include "core/file_sys/registered_cache.h"
#include "frontend_common/content_manager.h"
#include "lichii/game/game_grid.h"
#include "lichii/game/game_list.h"
#include "lichii/game/game_tree.h"
#include "lichii/game/search_field.h"
#include "lichii/main_window.h"
#include "lichii/shader_warm_dialog.h"
#include "lichii/spotlight/hero_art.h"
#include "lichii/spotlight/menu.h"
#include "lichii/spotlight/theme.h"
#include "lichii/spotlight/widgets.h"
#include "lichii/util/controller_navigation.h"
#include "lichii/util/icon_search.h"
#include "lichii/util/steamgriddb.h"
#include "lichii/util/util.h"
#include "qt_common/config/uisettings.h"
#include "qt_common/game_list/game_list_p.h"
#include "qt_common/game_list/model.h"
#include "qt_common/qt_common.h"
#include "qt_common/util/game.h"
#include "lichii/game/game_home.h"
#include "lichii/game/library_artwork.h"
#include "lichii/game/library_loading.h"
#include "lichii/util/focus_halo.h"
#include "lichii/util/keyboard_overlay.h"

namespace {
// A few at a time keeps SteamGridDB happy and the scan of a large library short.
constexpr int MaxParallelLookups = 2;

void PrepareGameMenu(QMenu* menu) {
    if (!IsLichiiTheme()) {
        return;
    }
    menu->setWindowFlags(menu->windowFlags() | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint);
    menu->setAttribute(Qt::WA_TranslucentBackground);
    for (auto* action : menu->actions()) {
        if (auto* submenu = action->menu()) {
            PrepareGameMenu(submenu);
        }
    }
}

QModelIndex VisibleListBoundary(const QListView& view, bool from_start) {
    const auto root = view.rootIndex();
    const int rows = view.model()->rowCount(root);
    const int step = from_start ? 1 : -1;
    for (int row = from_start ? 0 : rows - 1; row >= 0 && row < rows; row += step) {
        const auto index = view.model()->index(row, view.modelColumn(), root);
        if (!view.isRowHidden(row) &&
            index.flags().testFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable)) {
            return index;
        }
    }
    return {};
}

QStringList LibraryPaths(const QStandardItem* root) {
    QStringList paths;
    const auto visit = [&](const auto& self, const QStandardItem* parent) -> void {
        for (int row = 0; row < parent->rowCount(); ++row) {
            const auto* item = parent->child(row);
            if (item->data(GameListItem::TypeRole).value<GameListItemType>() ==
                GameListItemType::Game) {
                const auto path = QtCommon::Game::LibraryPathKey(
                    item->data(GameListItemPath::FullPathRole).toString());
                if (!path.isEmpty()) {
                    paths.append(path);
                }
            } else {
                self(self, item);
            }
        }
    };
    visit(visit, root);
    paths.removeDuplicates();
    return paths;
}
} // namespace

GameList::GameList(FileSys::VirtualFilesystem vfs_, FileSys::ManualContentProvider* provider_,
                   PlayTime::PlayTimeManager& play_time_manager_, Core::System& system_,
                   MainWindow* parent)
    : QWidget{parent}, vfs{std::move(vfs_)}, provider{provider_},
      play_time_manager{play_time_manager_}, system{system_} {

    this->main_window = parent;
    artwork_pool.setMaxThreadCount(MaxParallelLookups);
    pan_surface = new QWidget(this);
    pan_surface->setProperty(Lichii::KeyboardOverlay::PanSurfaceProperty, true);
    pan_surface->setGeometry(rect());
    pan_surface->installEventFilter(this);
    pan_surface->show();
    layout = new QVBoxLayout(pan_surface);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    item_model = new GameListModel(vfs, provider, play_time_manager, system, this);
    library_artwork = new LibraryArtwork(this);
    connect(library_artwork, &LibraryArtwork::CoverReady, this, [this](u64 id, int language) {
        if (language == static_cast<int>(Settings::values.language_index.GetValue())) {
            ShowArtwork(id);
        }
        emit ArtworkUpdated(id);
    });
    connect(library_artwork, &LibraryArtwork::CoverUnavailable, this, [this](u64 id, int language) {
        if (language == static_cast<int>(Settings::values.language_index.GetValue())) {
            const auto title = GameTitle(id, true);
            if (!title.isEmpty()) {
                QueueArtworkLookup(id, title, false);
            }
        }
    });

    SetupViews();

    loading_panel = new LibraryLoading(pan_surface);
    layout->addWidget(loading_panel, 1);
    loading_panel->hide();

    search_field = new GameListSearchField(this);
    layout->addWidget(search_field);

    resume_unlisted_game = new QPushButton(tr("Resume Current Game"), this);
    layout->addWidget(resume_unlisted_game, 0, Qt::AlignHCenter);
    resume_unlisted_game->hide();
    connect(resume_unlisted_game, &QPushButton::clicked, this, &GameList::ResumeGameRequested);

    SetupScrollAnimation();

    connect(tree_view, &QTreeView::activated, this, &GameList::ValidateEntry);
    connect(tree_view, &QTreeView::clicked, this, [this](const QModelIndex& index) {
        if (!tree_view->style()->styleHint(QStyle::SH_ItemView_ActivateItemOnSingleClick, nullptr,
                                          tree_view) &&
            index.siblingAtColumn(0).data(GameListItem::TypeRole).value<GameListItemType>() ==
            GameListItemType::AddDir) {
            ValidateEntry(index);
        }
    });
    connect(tree_view, &QTreeView::customContextMenuRequested, this, &GameList::PopupContextMenu);

    connect(grid_view, &QListView::activated, this, &GameList::ValidateEntry);
    connect(grid_view, &QListView::customContextMenuRequested, this, &GameList::PopupContextMenu);

    for (auto* view : std::array<QAbstractItemView*, 2>{tree_view, grid_view}) {
        connect(view, &QAbstractItemView::clicked, this, [this](const QModelIndex& index) {
            const auto game = index.siblingAtColumn(0);
            if (isEnabled() && game.data(GameListItemPath::SuspendedRole).toBool()) {
                emit ResumeGameRequested();
            }
        });
    }
    for (auto* home : {classic_home, showcase_home}) {
        connect(home, &GameHome::GameActivated, this, &GameList::ValidateEntry);
        connect(home, &GameHome::GameMenuRequested, this, &GameList::ShowContextMenu);
        connect(home, &GameHome::ProfileRequested, this, &GameList::ProfileRequested);
        connect(home, &GameHome::SearchFocusRequested, this, &GameList::FocusFilterFromController);
        connect(home->View(), &QListView::customContextMenuRequested, this,
                &GameList::PopupContextMenu);
    }

    connect(item_model, &GameListModel::RowsReady, this, &GameList::OnRowsReady);
    connect(item_model, &GameListModel::RowsAdded, this, [this] {
        if (!std::exchange(library_update_pending, true)) {
            QTimer::singleShot(250, this, [this] {
                library_update_pending = false;
                if (!library_loading) {
                    RefreshLibraryView();
                }
            });
        }
    });
    connect(item_model, &GameListModel::PopulatingCompleted, this,
            &GameList::PopulatingCompleted);

    connect(item_model, &GameListModel::ShowList, this, &GameList::ShowList);
    connect(item_model, &GameListModel::SaveConfig, this, &GameList::SaveConfig);
    connect(item_model, &GameListModel::PopulatingStarted, this, &GameList::OnPopulate);
    connect(item_model, &GameListModel::RowsAboutToChange, this, [this] {
        const auto selection = m_currentView->currentIndex().siblingAtColumn(0);
        refreshing_game_path = selection.data(GameListItemPath::FullPathRole).toString();
        refreshing_game_id = selection.data(GameListItemPath::ProgramIdRole).toULongLong();
        refreshing_scroll = {m_currentView->horizontalScrollBar()->value(),
                             m_currentView->verticalScrollBar()->value()};
    });

    connect(tree_view, &GameTree::FilterResultReady, search_field,
            [this](int visible, int total) {
                spotlight_count = visible;
                search_field->setFilterResult(visible, total);
            });
    for (auto* home : {classic_home, showcase_home}) {
        connect(home, &GameHome::FilterResultReady, search_field,
                [this, home](int visible, int total) {
                    if (current_page == home) {
                        search_field->setFilterResult(visible, total);
                    }
                });
    }

    qRegisterMetaType<QList<QStandardItem*>>("QList<QStandardItem*>");

    ResetViewMode();
}

void GameList::SetNupConversionRunning(bool running) {
    nup_conversion_running = running;
}

void GameList::SetNxToolRunning(bool running) {
    nx_tool_running = running;
}

GameList::~GameList() {
    // Running lookups see the flag and stop; their results are dropped with this widget. Lookups
    // that have not started are dropped; the pool then waits for the running ones.
    artwork_cancel->store(true);
    artwork_pool.clear();
}

QSize GameList::sizeHint() const {
    return pan_surface->sizeHint();
}

QSize GameList::minimumSizeHint() const {
    return pan_surface->minimumSizeHint();
}

void GameList::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    pan_surface->resize(size());
}

void GameList::SetupViews() {
    tree_view = new GameTree(this);
    grid_view = new GameGrid(this);
    connect(grid_view, &GameGrid::PlayRequested, this, &GameList::ValidateEntry);
    classic_home = new GameHome(item_model, system, play_time_manager, *library_artwork, this);
    showcase_home = new GameHome(item_model, system, play_time_manager, *library_artwork, this,
                                 GameHome::Presentation::Showcase);
    home_view = classic_home;
    home_view->SetLoading(library_loading);

    tree_view->SetModel(item_model);
    grid_view->SetModel(item_model);
    for (auto* view : std::array<QAbstractItemView*, 2>{tree_view, grid_view}) {
        connect(view->selectionModel(), &QItemSelectionModel::currentChanged, this,
                &GameList::UpdateSpotlightSelection);
    }
    for (auto* page :
         std::array<QWidget*, 4>{tree_view, grid_view, classic_home, showcase_home}) {
        page->hide();
    }
}

QModelIndex GameList::GetFilterResult() {
    // The scanner replaces the live model and reapplies its filter on the GUI thread.
    if (library_loading || !isEnabled()) {
        return {};
    }
    if (current_page == home_view) {
        return home_view->GetFilterResult();
    }
    if (m_isTreeMode) {
        return tree_view->GetFilterResult();
    }
    // The flat views only launch a search with a single visible result.
    QModelIndex result;
    for (int row = 0; row < item_model->rowCount(); ++row) {
        const auto index = item_model->index(row, 0);
        if (!IsEntryHidden(index)) {
            if (result.isValid()) {
                return {};
            }
            result = index;
        }
    }
    return result;
}

bool GameList::IsEntryHidden(const QModelIndex& index) const {
    if (m_isTreeMode) {
        const auto parent = index.parent();
        return tree_view->isRowHidden(index.row(), parent) ||
               (parent.isValid() && tree_view->isRowHidden(parent.row(), parent.parent()));
    }
    return current_page == grid_view && grid_view->isRowHidden(index.row());
}

void GameList::ClearFilter() {
    if (spotlight_active && spotlight_search) {
        spotlight_search->clear();
    } else {
        search_field->clear();
    }
}

void GameList::SetFilterFocus() {
    if (spotlight_active && spotlight_search && spotlight_search->isVisible()) {
        spotlight_search->setFocus(Qt::ShortcutFocusReason);
        return;
    }
    if (item_model->rowCount() > 0) {
        search_field->setFocus();
    }
}

void GameList::FocusFilterFromController() {
    if (search_field->isHidden() && main_window) {
        main_window->filterBarSetChecked(true);
    } else {
        SetFilterFocus();
    }
}

void GameList::SetFilterVisible(bool visibility) {
    search_field->setVisible(visibility && !spotlight_active);
}

void GameList::RestoreFocus() {
    auto* target = NavigationTarget();
    if (!target || !target->isVisible() || !target->isEnabled()) {
        return;
    }
    if (target == m_currentView && current_page != home_view &&
        !m_currentView->currentIndex().isValid()) {
        const auto first = current_page == tree_view ? tree_view->ControllerRow(true, true)
                                                     : VisibleListBoundary(*grid_view, true);
        if (first.isValid()) {
            m_currentView->setCurrentIndex(first);
            m_currentView->scrollTo(first);
        }
    }
    target->setFocus(Qt::OtherFocusReason);
}

void GameList::RefreshHome() {
    if (home_view->isVisible()) {
        home_view->UpdateProfile();
        home_view->Refresh();
    }
}

bool GameList::IsEmpty() const {
    return item_model->IsEmpty();
}

bool GameList::IsPopulating() const {
    return m_populating || item_model->IsVerifying();
}

bool GameList::IsVerifyingVisibleRows() const {
    return !m_populating && item_model->IsVerifying() && !item_model->IsContentReady();
}

void GameList::OnPopulate() {
    m_populating = true;
    emit LibraryEnabledChanged(false);
    library_loading = !item_model->HasGames();
    UpdateLoadingPresentation();
    if (library_loading) {
        emit ShowList(true);
    }

    switch (game_list_mode) {
    case Settings::GameListMode::SpotlightView:
        if (m_isTreeMode) {
            tree_view->UpdateColumnVisibility(item_model);
        } else {
            grid_view->UpdateIconSize();
        }
        break;
    case Settings::GameListMode::TreeView:
        tree_view->UpdateColumnVisibility(item_model);
        break;
    case Settings::GameListMode::HomeView:
    case Settings::GameListMode::ShowcaseView:
        break;
    }
}

void GameList::UpdateLoadingPresentation() {
    if (!current_page) {
        return;
    }
    const bool is_home = current_page == home_view;
    const bool is_grid = current_page == grid_view;
    current_page->setVisible(is_home || is_grid || !library_loading);
    current_page->setEnabled(!library_loading);
    if (is_home) {
        home_view->SetLoading(library_loading);
    }
    grid_view->SetLoading(library_loading && is_grid);
    loading_panel->setVisible(library_loading && !is_home && !is_grid);
    search_field->SetInputEnabled(!library_loading);
}

void GameList::PopulateAsync(QVector<UISettings::GameDir>& game_dirs) {
    item_model->PopulateAsync(game_dirs);
}

bool GameList::IsScanEnabled() const {
    return item_model->IsScanEnabled();
}

void GameList::SetScanEnabled(bool enabled, bool stop_worker) {
    item_model->SetScanEnabled(enabled, stop_worker);
    if (!enabled && stop_worker && m_populating) {
        m_populating = false;
        emit LibraryEnabledChanged(true);
        library_loading = false;
        UpdateLoadingPresentation();
        if (current_page == home_view) {
            home_view->Refresh();
        }
    }
}

void GameList::SaveInterfaceLayout() {
    tree_view->SaveInterfaceLayout();
}

void GameList::LoadInterfaceLayout() {
    tree_view->LoadInterfaceLayout();
}

QStandardItemModel* GameList::GetModel() const {
    return item_model;
}

QWidget* GameList::NavigationTarget() const {
    if (resume_unlisted_game->isVisible()) {
        return resume_unlisted_game;
    }

    return current_page && current_page == home_view ? home_view->NavigationTarget() : m_currentView;
}

bool GameList::UsesFastDirectionalRepeat(const QWidget& focus) const {
    return &focus == m_currentView && focus.isVisible() && focus.isEnabled() &&
           (current_page != home_view || home_view->IsCollectionVisible());
}

GameList::ControllerNavigation GameList::HandleControllerNavigation(const QWidget& focus,
                                                                    Qt::Key key, bool repeated) {
    if (current_page == tree_view && &focus == tree_view->header()) {
        if (key == Qt::Key_Up) {
            if (repeated) {
                return ControllerNavigation::Handled;
            }
            return spotlight_active ? ControllerNavigation::FocusAbove
                                    : ControllerNavigation::FocusMenu;
        }
        return tree_view->HandleSortHeader(key) ? ControllerNavigation::Handled
                                               : ControllerNavigation::Unhandled;
    }
    if (key == Qt::Key_Menu && !suspended_game_path.isEmpty()) {
        if (&focus == resume_unlisted_game) {
            emit StopGameRequested();
            return ControllerNavigation::Handled;
        }
        if (&focus == m_currentView) {
            auto selected = m_currentView->currentIndex().siblingAtColumn(0);
            if (current_page == home_view) {
                selected = home_view->SourceIndex(selected);
            }
            if (selected.data(GameListItemPath::SuspendedRole).toBool()) {
                emit StopGameRequested();
                return ControllerNavigation::Handled;
            }
        }
    }
    if (search_field->isAncestorOf(&focus)) {
        if (key == Qt::Key_Up) {
            if (current_page == home_view) {
                home_view->FocusFromSearch();
                return ControllerNavigation::Handled;
            }
            if (!m_currentView || !m_currentView->isVisible() || !m_currentView->isEnabled()) {
                return ControllerNavigation::Unhandled;
            }
            const auto target = current_page == tree_view ? tree_view->ControllerRow(false, true)
                                                          : VisibleListBoundary(*grid_view, false);
            m_currentView->setFocus(Qt::BacktabFocusReason);
            if (target.isValid()) {
                m_currentView->setCurrentIndex(target);
                m_currentView->scrollTo(target);
            }
            return ControllerNavigation::Handled;
        }
        if (key == Qt::Key_Down && repeated) {
            return ControllerNavigation::Handled;
        }
    }
    if (&focus != m_currentView || current_page == home_view) {
        return ControllerNavigation::Unhandled;
    }
    if (current_page == tree_view && tree_view->HandleControllerFolder(key, repeated)) {
        vertical_scroll->stop();
        return ControllerNavigation::Handled;
    }
    const bool vertical = key == Qt::Key_Up || key == Qt::Key_Down;
    const bool grid_horizontal = current_page == grid_view &&
                                 (key == Qt::Key_Left || key == Qt::Key_Right);
    if (!vertical && !grid_horizontal) {
        return ControllerNavigation::Unhandled;
    }

    const bool forward = key == Qt::Key_Down || key == Qt::Key_Right;
    const auto current = m_currentView->currentIndex();
    QModelIndex next;
    if (current_page == tree_view) {
        next = tree_view->ControllerRow(forward);
    } else if (!current.isValid() || grid_view->isRowHidden(current.row())) {
        next = VisibleListBoundary(*grid_view, forward);
    } else {
        next = grid_view->ControllerNeighbor(key);
    }
    if (next.isValid() && next != current) {
        m_currentView->setCurrentIndex(next);
        m_currentView->scrollTo(next);
    } else if (!repeated && vertical) {
        if (!forward && current_page == tree_view && tree_view->FocusSortHeader()) {
            return ControllerNavigation::Handled;
        }
        if (spotlight_active) {
            return forward ? ControllerNavigation::FocusBelow : ControllerNavigation::FocusAbove;
        }
        if (!forward) {
            return ControllerNavigation::FocusMenu;
        }
        FocusFilterFromController();
    }
    return ControllerNavigation::Handled;
}

bool GameList::ReturnFromCollection() {
    return isVisible() && isEnabled() && current_page == home_view && home_view->ReturnToShelf();
}

bool GameList::IsHomeShelfVisible() const {
    return current_page == home_view && home_view->IsShelfVisible();
}

void GameList::PrioritizeShowcaseLaunch(const QString& filename, u64 program_id) {
    if (current_page == showcase_home && showcase_home->IsShelfVisible()) {
        showcase_home->PrioritizeLaunch(filename, program_id);
    }
}

bool GameList::OpenSelectedGameMenu() {
    if (spotlight_active && isVisible() && isEnabled() && m_currentView &&
        m_currentView->currentIndex().isValid()) {
        const auto bounds = m_currentView->visualRect(m_currentView->currentIndex());
        ShowSelectedGameMenu(m_currentView->viewport()->mapToGlobal(bounds.center()));
        return true;
    }
    return isVisible() && isEnabled() && current_page == home_view &&
           home_view->OpenSelectedGameMenu();
}

void GameList::ResetViewMode() {
    const auto mode = UISettings::values.game_list_mode.GetValue();
    spotlight_active = mode == Settings::GameListMode::SpotlightView;
    const bool is_home = mode == Settings::GameListMode::HomeView ||
                         mode == Settings::GameListMode::ShowcaseView;
    game_list_mode = mode;

    if (current_page) {
        layout->removeWidget(current_page);
        current_page->hide();
        current_page->setEnabled(false);
    }

    const bool is_tree = mode == Settings::GameListMode::TreeView ||
                         (spotlight_active && spotlight_tree_layout);

    switch (mode) {
    case Settings::GameListMode::TreeView:
        m_currentView = tree_view;
        break;
    case Settings::GameListMode::SpotlightView:
        m_currentView = spotlight_tree_layout ? static_cast<QAbstractItemView*>(tree_view)
                                             : grid_view;
        break;
    case Settings::GameListMode::HomeView:
    case Settings::GameListMode::ShowcaseView:
        home_view = mode == Settings::GameListMode::ShowcaseView ? showcase_home : classic_home;
        m_currentView = home_view->View();
        home_view->SetFilter(FilterText().toLower());
        break;
    default:
        UNREACHABLE();
    }

    current_page = is_home ? static_cast<QWidget*>(home_view) : m_currentView;
    layout->insertWidget(0, current_page);

    auto view = m_currentView->viewport();
    if (!is_home) {
        view->installEventFilter(this);
    }

    view->grabGesture(Qt::SwipeGesture);
    view->grabGesture(Qt::PanGesture);

    QScroller::grabGesture(view, is_home ? QScroller::TouchGesture
                                        : QScroller::LeftMouseButtonGesture);

    auto scroller = QScroller::scroller(view);
    QScrollerProperties props;
    props.setScrollMetric(QScrollerProperties::HorizontalOvershootPolicy,
                          QScrollerProperties::OvershootAlwaysOff);
    props.setScrollMetric(QScrollerProperties::VerticalOvershootPolicy,
                          QScrollerProperties::OvershootAlwaysOff);
    scroller->setScrollerProperties(props);

    m_isTreeMode = is_tree;
    item_model->SetFlat(!is_tree);
    UpdateLoadingPresentation();
    search_field->setVisible(!spotlight_active && UISettings::values.show_filter_bar.GetValue());
    RefreshLibraryView();
    UpdateSpotlightSelection();
    if (!suspended_game_path.isEmpty()) {
        FocusSuspendedGame();
        return;
    }
    if (!library_loading) {
        RestoreFocus();
    }
}

void GameList::OnTextChanged(const QString& new_text) {
    const QString edit_filter_text = new_text.toLower();
    const auto platform = spotlight_active ? spotlight_platform : Lichii::LibraryPlatform::All;

    if (current_page == home_view) {
        home_view->SetFilter(edit_filter_text);
    } else if (m_isTreeMode) {
        tree_view->ApplyFilter(edit_filter_text, item_model, platform);
    } else {
        const int shown = grid_view->ApplyFilter(edit_filter_text, item_model, platform);
        spotlight_count = shown;
        search_field->setFilterResult(shown, item_model->rowCount());
    }
    UpdateSpotlightSelection();
}

void GameList::OnFilterCloseClicked() {
    main_window->filterBarSetChecked(false);
}

void GameList::RefreshLibraryView() {
    emit ShowList(library_loading || !suspended_game_path.isEmpty() || !item_model->IsEmpty());

    if (!suspended_game_path.isEmpty()) {
        UpdateSuspendedGameRows();
    }
    if (current_page == grid_view) {
        grid_view->SetFolderRow(item_model->HasLibraryFolderNames());
        grid_view->UpdateIconSize();
    }

    int count = item_model->rowCount();
    if (m_isTreeMode && count > 0) {
        tree_view->UpdateColumnVisibility(item_model);
        tree_view->setRowHidden(0, {}, UISettings::values.favorited_ids.isEmpty());
        tree_view->setExpanded(item_model->index(0, 0),
                               UISettings::values.favorites_expanded.GetValue());
        const auto* root = item_model->invisibleRootItem();
        count = 0;
        for (int i = 1; i < root->rowCount() - 1; ++i) {
            const auto* dir_item = root->child(i);
            count += dir_item->rowCount();
            const int dir_index = dir_item->data(GameListDir::GameDirRole).toInt();
            if (dir_index >= 0 && dir_index < UISettings::values.game_dirs.size()) {
                tree_view->setExpanded(dir_item->index(),
                                       UISettings::values.game_dirs[dir_index].expanded);
            }
        }
    }
    search_field->setFilterResult(count, count);
    if (spotlight_active && spotlight_sort) {
        SetLibrarySort(*spotlight_sort);
    } else {
        item_model->sort(tree_view->header()->sortIndicatorSection(),
                         tree_view->header()->sortIndicatorOrder());
        OnTextChanged(FilterText());
    }
    if (current_page == home_view) {
        home_view->Refresh();
    }
}

void GameList::OnRowsReady() {
    UpdateIconSizes();
    const bool was_loading = std::exchange(library_loading, false);

    m_populating = false;
    emit LibraryEnabledChanged(true);
    UpdateLoadingPresentation();
    const bool cached_rows = item_model->IsVerifying();
    if (cached_rows && !UISettings::values.library_baseline_known) {
        RecordLibraryChanges();
    }
    const bool new_games = !cached_rows && RecordLibraryChanges();
    if (new_games) {
        classic_home->KeepNewestGamesVisible();
        showcase_home->KeepNewestGamesVisible();
    }
    RefreshLibraryView();
    if (new_games && current_page == home_view && home_view->isVisible() &&
        window()->isActiveWindow()) {
        Lichii::UiFeedback::Play(Lichii::UiFeedback::Cue::LibraryGamesAdded);
    }

    if (!was_loading && current_page != home_view && !refreshing_game_path.isEmpty()) {
        const auto matches =
            item_model->match(item_model->index(0, 0), GameListItemPath::FullPathRole,
                              refreshing_game_path, -1, Qt::MatchExactly | Qt::MatchRecursive);
        for (const auto& match : matches) {
            if (match.data(GameListItemPath::ProgramIdRole).toULongLong() == refreshing_game_id &&
                !IsEntryHidden(match)) {
                m_currentView->setCurrentIndex(match);
                break;
            }
        }
        m_currentView->horizontalScrollBar()->setValue(refreshing_scroll.x());
        m_currentView->verticalScrollBar()->setValue(refreshing_scroll.y());
    }
    if (was_loading && isVisible() && isEnabled()) {
        if (!FilterText().isEmpty()) {
            SetFilterFocus();
        } else {
            RestoreFocus();
            if (auto* target = NavigationTarget(); target && target->isVisible() && target->isEnabled()) {
                target->setProperty(FocusHalo::RevealProperty, true);
                target->setProperty(FocusHalo::RevealProperty, {});
            }
        }
    }

    // Artwork a lookup saved while this scan ran can be missing from rows added after the save.
    for (const u64 program_id : std::as_const(artwork_saved)) {
        ShowArtwork(program_id);
    }
    artwork_saved.clear();

    QueueArtworkLookups();
}

bool GameList::RecordLibraryChanges() {
    auto& settings = UISettings::values;
    auto paths = LibraryPaths(item_model->invisibleRootItem());
    const QSet<QString> current(paths.begin(), paths.end());
    const QSet<QString> previous(settings.known_library_paths.begin(),
                                 settings.known_library_paths.end());
    if (settings.library_baseline_known && previous == current) {
        return false;
    }
    QStringList added;
    if (settings.library_baseline_known) {
        for (const auto& path : std::as_const(paths)) {
            if (!previous.contains(path)) {
                added.append(path);
            }
        }
    }
    auto& pending = settings.new_library_paths;
    pending.removeIf([&](const QString& path) { return !current.contains(path); });
    pending = added + pending;
    settings.known_library_paths = std::move(paths);
    settings.library_baseline_known = true;
    emit SaveConfig();
    return !added.isEmpty();
}

QString GameList::GameTitle(u64 program_id, bool only_without_artwork) const {
    QString title;
    const std::function<void(const QStandardItem*)> visit = [&](const QStandardItem* parent) {
        for (int row = 0; row < parent->rowCount() && title.isEmpty(); ++row) {
            const QStandardItem* item = parent->child(row);
            if (item->data(GameListItem::TypeRole).value<GameListItemType>() ==
                    GameListItemType::Game &&
                item->data(GameListItemPath::ProgramIdRole).toULongLong() == program_id &&
                (!only_without_artwork || !item->data(GameListItemPath::HasIconRole).toBool())) {
                title = item->data(GameListItemPath::TitleRole).toString();
            }
            visit(item);
        }
    };
    visit(item_model->invisibleRootItem());
    return title;
}

void GameList::QueueArtworkLookups() {
    if (!UISettings::values.steamgriddb_auto_art.GetValue()) {
        // Automatic lookups are dropped, and running ones save nothing; lookups the user asked
        // for still run. Turning it back on looks the dropped games up again.
        artwork_queue.removeIf([this](const ArtworkLookup& queued) {
            if (queued.forced) {
                return false;
            }
            // A running forced lookup keeps the newest entry, which a rename looks for.
            if (artwork_newest.value(queued.program_id) == queued.serial &&
                !artwork_forced.contains(queued.program_id)) {
                artwork_newest.remove(queued.program_id);
            }
            artwork_attempted.remove(queued.program_id);
            return true;
        });
        QSet<u64> forced_ids = artwork_forced;
        for (const auto& queued : artwork_queue) {
            forced_ids.insert(queued.program_id);
        }
        for (const u64 program_id : artwork_newest.keys()) {
            if (!forced_ids.contains(program_id)) {
                artwork_newest.remove(program_id);
                artwork_attempted.remove(program_id);
            }
        }
        return;
    }
    const int language = static_cast<int>(Settings::values.language_index.GetValue());
    const auto language_tag = FileSys::GetConfiguredLanguageTag();
    bool has_homebrew = false;
    const std::function<void(const QStandardItem*)> visit = [&](const QStandardItem* parent) {
        for (int row = 0; row < parent->rowCount(); ++row) {
            const QStandardItem* item = parent->child(row);
            if (item->data(GameListItem::TypeRole).value<GameListItemType>() ==
                GameListItemType::Game) {
                const auto program_id = item->data(GameListItemPath::ProgramIdRole).toULongLong();
                if (GameListItemPath::CanUseStoreArtwork(
                        program_id, item->data(GameListItemPath::FileTypeRole).toString())) {
                    library_artwork->QueueGame(
                        program_id, language, language_tag,
                        item->data(GameListItemPath::PackagedCoverSizeRole).toInt(),
                        item->data(GameListItemPath::CustomCoverRole).toBool());
                } else {
                    has_homebrew = true;
                }
                const QString title = item->data(GameListItemPath::TitleRole).toString();
                if (!GameListItemPath::CanUseStoreArtwork(
                        program_id, item->data(GameListItemPath::FileTypeRole).toString()) &&
                    !item->data(GameListItemPath::HasIconRole).toBool()) {
                    QueueArtworkLookup(program_id, title, false);
                }
                Spotlight::HeroArt::Instance().Prefetch(program_id, title);
            } else {
                visit(item);
            }
        }
    };
    visit(item_model->invisibleRootItem());
    if (has_homebrew) {
        library_artwork->QueueFallbacks(language);
    }
}

void GameList::QueueArtworkLookup(u64 program_id, const QString& title, bool forced) {
    const std::string& key = UISettings::values.steamgriddb_api_key.GetValue();
    if (program_id == 0 || title.trimmed().isEmpty() ||
        (!forced && (!UISettings::values.steamgriddb_auto_art.GetValue() ||
                     SteamGridDb::ArtworkDeclined(program_id)))) {
        return;
    }
    // A new key gives the games looked up with the old one another try.
    if (key != artwork_key) {
        artwork_key = key;
        artwork_attempted.clear();
    }
    if (!forced && artwork_attempted.contains(program_id)) {
        return;
    }
    artwork_attempted.insert(program_id);
    const int language_index = static_cast<int>(Settings::values.language_index.GetValue());
    const std::string language_tag = FileSys::GetConfiguredLanguageTag();
    for (auto& queued : artwork_queue) {
        if (queued.program_id == program_id) {
            // A forced lookup takes over the waiting one, with the name the game has now.
            // A language change updates the queued lookup so it queries the new locale.
            queued.language_index = language_index;
            queued.language_tag = language_tag;
            if (forced) {
                queued.title = title.trimmed();
                queued.forced = true;
            }
            return;
        }
    }
    const u64 serial = ++artwork_serial;
    artwork_newest.insert(program_id, serial);
    ArtworkLookup lookup;
    lookup.program_id = program_id;
    lookup.title = title.trimmed();
    lookup.forced = forced;
    lookup.serial = serial;
    lookup.language_index = language_index;
    lookup.language_tag = language_tag;
    artwork_queue.append(std::move(lookup));
    StartArtworkLookups();
}

void GameList::StartArtworkLookups() {
    while (artwork_running < MaxParallelLookups && !artwork_queue.isEmpty()) {
        ArtworkLookup lookup = artwork_queue.takeFirst();
        lookup.key = UISettings::values.steamgriddb_api_key.GetValue();
        // A waiting lookup is always the newest one of its game.
        if (lookup.forced) {
            artwork_forced.insert(lookup.program_id);
        } else {
            artwork_forced.remove(lookup.program_id);
        }
        ++artwork_running;
        auto* const watcher = new QFutureWatcher<ArtworkLookupResult>(this);
        connect(watcher, &QFutureWatcher<ArtworkLookupResult>::finished, this, [this, watcher,
                                                                                 lookup] {
            watcher->deleteLater();
            --artwork_running;
            const ArtworkLookupResult result = watcher->result();
            // A newer lookup of the same game wins, whichever finishes first.
            const bool newest = artwork_newest.value(lookup.program_id) == lookup.serial;
            if (newest) {
                artwork_newest.remove(lookup.program_id);
                artwork_forced.remove(lookup.program_id);
            }
            // An automatic lookup only fills a game without artwork: artwork the user set while
            // it ran stays. Once automatic artwork was turned off it saves nothing, and the game
            // is looked up again when it is turned back on.
            const bool auto_off =
                !lookup.forced && !UISettings::values.steamgriddb_auto_art.GetValue();
            if (auto_off && newest) {
                artwork_attempted.remove(lookup.program_id);
            }
            std::error_code ec;
            const bool artwork_added =
                !lookup.forced &&
                (auto_off ||
                 std::filesystem::exists(QtCommon::Game::CustomArtworkPath(lookup.program_id), ec));
            // A lookup whose key was cleared or replaced while it ran saves nothing.
            const bool key_current =
                result.from_official_store ||
                lookup.key == UISettings::values.steamgriddb_api_key.GetValue();
            if (result.status == ArtworkLookupStatus::Found && newest && !artwork_added &&
                key_current) {
                // An automatic Nintendo store cover is cached separately and only used when the
                // game file has no icon. A forced lookup, like SteamGridDB, replaces the shown
                // artwork. Both stores persist across rescans.
                const bool save_as_custom = !result.from_official_store || lookup.forced;
                const bool saved =
                    save_as_custom
                        ? QtCommon::Game::SaveCustomArtwork(lookup.program_id, result.image)
                        : QtCommon::Game::SaveCachedCover(lookup.program_id, result.image,
                                                          lookup.language_tag);
                if (saved) {
                    LOG_INFO(Frontend, "Artwork saved for {:016X}", lookup.program_id);
                    if (lookup.forced) {
                        SteamGridDb::SetArtworkDeclined(lookup.program_id, false);
                    }
                    artwork_saved.insert(lookup.program_id);
                    ShowArtwork(lookup.program_id);
                    emit ArtworkUpdated(lookup.program_id);
                }
            } else if (newest && result.status != ArtworkLookupStatus::Found &&
                       result.status != ArtworkLookupStatus::Cancelled &&
                       result.status != ArtworkLookupStatus::ProxyUnavailable &&
                       !artwork_failure_logged) {
                // A found picture that was dropped is no failure, and neither is the result of a
                // lookup replaced by a newer one, so the one log stays free.
                // Logged once per session. The key itself is never logged.
                artwork_failure_logged = true;
                const char* reason = "it could not be reached";
                if (result.status == ArtworkLookupStatus::BadApiKey) {
                    reason = "the API key was rejected";
                } else if (result.status == ArtworkLookupStatus::NotFound) {
                    reason = "no match was found";
                }
                LOG_INFO(Frontend, "Artwork lookup for {:016X} failed: {} {}", lookup.program_id,
                         reason, result.detail);
            }
            // A bad SteamGridDB key does not stop the queue: Nintendo's store lookup is keyed by
            // title ID and still works for the remaining games.
            StartArtworkLookups();
        });
        // Switch 2 program IDs start with 04. Their titles are often remakes that share the name
        // of an older game, so the newest release of that name is the right one.
        const bool prefer_newest = (lookup.program_id >> 56) == 0x04;
        watcher->setFuture(QtConcurrent::run(
            &artwork_pool, [title = lookup.title.toStdString(), key = lookup.key,
                            program_id = lookup.program_id,
                            language_index = lookup.language_index, cancel = artwork_cancel,
                            forced = lookup.forced,
                            prefer_newest] {
                ArtworkLookupResult official;
                if (forced) {
                    official = LookUpNintendoStoreArtwork(program_id, language_index, *cancel);
                    if (official.status == ArtworkLookupStatus::Found ||
                        official.status == ArtworkLookupStatus::Cancelled) {
                        return official;
                    }
                }
                return LookUpSteamGridDbArtwork(title, key, *cancel, prefer_newest,
                                                SteamGridDbArt::Square,
                                                SteamGridDb::ChosenGame(program_id));
            }));
    }
}

void GameList::ShowArtwork(u64 program_id) {
    // Updates the shown pictures in place. A rescan here would stop and wait for a scan that is
    // still running on the UI thread, and rebuild the whole library for one picture.
    std::vector<u8> artwork = QtCommon::Game::ReadCustomArtwork(program_id);
    const bool is_custom = !artwork.empty();
    if (!is_custom) {
        artwork = QtCommon::Game::ReadCachedCover(program_id);
    }
    if (artwork.empty()) {
        return;
    }
    const int side = QtCommon::Game::CoverResolution(artwork);
    const std::function<void(QStandardItem*)> visit = [&](QStandardItem* parent) {
        for (int row = 0; row < parent->rowCount(); ++row) {
            QStandardItem* item = parent->child(row);
            if (item->data(GameListItem::TypeRole).value<GameListItemType>() ==
                GameListItemType::Game) {
                if (item->data(GameListItemPath::ProgramIdRole).toULongLong() == program_id) {
                    const auto packaged = item->data(GameListItemPath::PackagedCoverSizeRole);
                    if (is_custom || (packaged.isValid() ? side > packaged.toInt()
                                   : !item->data(GameListItemPath::HasIconRole).toBool())) {
                        GameListItemPath::SetPicture(item, artwork);
                        item->setData(is_custom, GameListItemPath::CustomCoverRole);
                    }
                }
            } else {
                visit(item);
            }
        }
    };
    visit(item_model->invisibleRootItem());
}

void GameList::SetGameTitle(u64 program_id, const QString& title) {
    if (program_id == 0 || title.isEmpty()) {
        return;
    }
    // Favorites are plain copies of a library entry that store their shown text, so they take it
    // from an updated library entry afterwards.
    QList<QStandardItem*> copies;
    QVariant display;
    QVariant sort;
    const std::function<void(QStandardItem*)> visit = [&](QStandardItem* parent) {
        for (int row = 0; row < parent->rowCount(); ++row) {
            QStandardItem* item = parent->child(row);
            if (item->data(GameListItem::TypeRole).value<GameListItemType>() ==
                GameListItemType::Game) {
                if (item->data(GameListItemPath::ProgramIdRole).toULongLong() == program_id) {
                    item->setData(title, GameListItemPath::TitleRole);
                    // A copy is a plain item: only library entries report the game type.
                    if (item->type() != static_cast<int>(GameListItemType::Game)) {
                        copies.append(item);
                    } else if (!display.isValid()) {
                        display = item->data(Qt::DisplayRole);
                        sort = item->data(GameListItem::SortRole);
                    }
                }
            } else {
                visit(item);
            }
        }
    };
    visit(item_model->invisibleRootItem());
    if (display.isValid()) {
        for (QStandardItem* copy : copies) {
            copy->setData(display, Qt::DisplayRole);
            copy->setData(sort, GameListItem::SortRole);
        }
    }
    // A list sorted by name puts the renamed game in its new place. This only reorders the rows
    // already shown: no rescan.
    if (display.isValid() || !copies.isEmpty()) {
        item_model->sort(tree_view->header()->sortIndicatorSection(),
                         tree_view->header()->sortIndicatorOrder());
    }
    // A new name can match the search text, or stop matching it.
    if (!FilterText().isEmpty()) {
        OnTextChanged(FilterText());
    }
    // A waiting artwork lookup searches the new name. A running one searched the old name, so
    // its result is dropped and the new name is looked up instead.
    const QString search_title = title.trimmed();
    for (auto& queued : artwork_queue) {
        if (queued.program_id == program_id) {
            if (!search_title.isEmpty()) {
                queued.title = search_title;
            }
            return;
        }
    }
    if (!artwork_newest.contains(program_id)) {
        return;
    }
    const bool forced = artwork_forced.contains(program_id);
    artwork_newest.remove(program_id);
    artwork_forced.remove(program_id);
    // An automatic lookup only fills a game that still has no artwork. One dropped because
    // automatic artwork is off runs again when it is turned back on.
    if (!forced && !UISettings::values.steamgriddb_auto_art.GetValue()) {
        artwork_attempted.remove(program_id);
        return;
    }
    std::error_code ec;
    if (search_title.isEmpty() ||
        (!forced && std::filesystem::exists(QtCommon::Game::CustomArtworkPath(program_id), ec))) {
        return;
    }
    const u64 serial = ++artwork_serial;
    artwork_newest.insert(program_id, serial);
    ArtworkLookup retry;
    retry.program_id = program_id;
    retry.title = search_title;
    retry.forced = forced;
    retry.serial = serial;
    retry.language_index = static_cast<int>(Settings::values.language_index.GetValue());
    retry.language_tag = FileSys::GetConfiguredLanguageTag();
    artwork_queue.append(std::move(retry));
    StartArtworkLookups();
}

void GameList::OnCustomArtworkChanged(u64 program_id) {
    // Artwork the user removed is not looked up again on its own.
    std::error_code ec;
    SteamGridDb::SetArtworkDeclined(
        program_id, !std::filesystem::exists(QtCommon::Game::CustomArtworkPath(program_id), ec));
    // A running lookup's result is dropped and a waiting one is not started.
    artwork_newest.remove(program_id);
    artwork_forced.remove(program_id);
    artwork_queue.removeIf(
        [program_id](const ArtworkLookup& queued) { return queued.program_id == program_id; });
}

void GameList::RefreshPresentation() {
    tree_view->UpdateColumnVisibility(item_model);
    UpdateIconSizes();
    OnTextChanged(FilterText());
    if (current_page == home_view) {
        home_view->Refresh();
    }
    m_currentView->viewport()->update();
    QueueArtworkLookups();
}

void GameList::RefreshContent(bool reload_keys) {
    item_model->RefreshContent(reload_keys);
}

void GameList::InvalidateCache() {
    item_model->InvalidateCache();
}

void GameList::RefreshPath(const QString& path) {
    item_model->QueuePathChange(path);
}

void GameList::UpdatePlayTime(u64 program_id) {
    item_model->UpdatePlayTime(program_id);
    if (spotlight_active && spotlight_sort == Lichii::LibrarySort::PlayTime) {
        SetLibrarySort(*spotlight_sort);
    } else if (tree_view->header()->sortIndicatorSection() == GameListModel::COLUMN_PLAY_TIME) {
        item_model->sort(GameListModel::COLUMN_PLAY_TIME, tree_view->header()->sortIndicatorOrder());
    }
}

void GameList::UpdateIconSizes() {
    if (current_page == grid_view) {
        grid_view->UpdateIconSize();
    } else if (current_page == tree_view) {
        tree_view->UpdateIconSize();
    }
}

void GameList::ValidateEntry(const QModelIndex& item) {
    if (!isEnabled() || !item.isValid() || IsEntryHidden(item)) {
        return;
    }

    const auto selected = item.siblingAtColumn(0);
    if (selected.data(GameListItemPath::SuspendedRole).toBool()) {
        emit ResumeGameRequested();
        return;
    }

    switch (selected.data(GameListItem::TypeRole).value<GameListItemType>()) {
    case GameListItemType::Game: {
        const QString file_path = selected.data(GameListItemPath::FullPathRole).toString();
        const auto title_id = selected.data(GameListItemPath::ProgramIdRole).toULongLong();
        if (file_path.isEmpty())
            return;
        const QFileInfo file_info(file_path);
        if (!file_info.exists())
            return;

        if (file_info.isDir()) {
            const QDir dir{file_path};
            const QStringList matching_main = dir.entryList({QStringLiteral("main")}, QDir::Files);
            if (matching_main.size() == 1) {
                emit GameChosen(dir.path() + QDir::separator() + matching_main[0], title_id);
            }
            return;
        }

        search_field->clear();
        emit GameChosen(file_path, title_id);
        break;
    }
    case GameListItemType::AddDir:
        emit AddDirectory();
        break;
    default:
        break;
    }
}

void GameList::ToggleFavorite(u64 program_id) {
    item_model->ToggleFavorite(program_id);

    const bool favorite = UISettings::values.favorited_ids.contains(program_id);
    using Lichii::UiFeedback::Cue;
    Lichii::UiFeedback::Play(favorite ? Cue::FavoriteOn : Cue::FavoriteOff);
    if (favorite) {
        tree_view->setRowHidden(0, item_model->invisibleRootItem()->index(),
                                !FilterText().isEmpty());
        item_model->sort(tree_view->header()->sortIndicatorSection(),
                         tree_view->header()->sortIndicatorOrder());
    } else {
        if (UISettings::values.favorited_ids.size() == 0) {
            tree_view->setRowHidden(0, item_model->invisibleRootItem()->index(), true);
        }
    }
}

void GameList::PopupContextMenu(const QPoint& menu_location) {
    const auto global_position = m_currentView->viewport()->mapToGlobal(menu_location);
    QModelIndex item = m_currentView->indexAt(menu_location);
    if (current_page == home_view && item.isValid()) {
        item = home_view->SourceIndex(item);
        if (!item.isValid()) {
            return;
        }
    }
    ShowContextMenu(item, global_position);
}

void GameList::ShowContextMenu(const QModelIndex& item, const QPoint& global_position) {
    if (!item.isValid()) {
        if (m_isTreeMode)
            return;

        auto* blank_menu = new QMenu(this);
        QAction* addGameDirAction = blank_menu->addAction(tr("&Add New Game Directory"));
        addGameDirAction->setIcon(MenuIcon("plus"));

        connect(addGameDirAction, &QAction::triggered, this, &GameList::AddDirectory);
        PrepareGameMenu(blank_menu);
        connect(blank_menu, &QMenu::aboutToHide, blank_menu, &QObject::deleteLater);
        blank_menu->popup(global_position);
        return;
    }

    QElapsedTimer timer;
    timer.start();
    const auto selected = item.sibling(item.row(), 0);
    auto* context_menu = new QMenu(this);
    switch (selected.data(GameListItem::TypeRole).value<GameListItemType>()) {
    case GameListItemType::Game:
        AddGamePopup(*context_menu, selected);
        break;
    case GameListItemType::CustomDir:
        AddPermDirPopup(*context_menu, selected);
        AddCustomDirPopup(*context_menu, selected);
        break;
    case GameListItemType::SdmcDir:
    case GameListItemType::UserNandDir:
    case GameListItemType::SysNandDir:
        AddPermDirPopup(*context_menu, selected);
        break;
    case GameListItemType::Favorites:
        AddFavoritesPopup(*context_menu);
        break;
    default:
        delete context_menu;
        return;
    }
    PrepareGameMenu(context_menu);
    connect(context_menu, &QMenu::aboutToHide, context_menu, &QObject::deleteLater);
    const auto prepare_ms = timer.elapsed();
    context_menu->popup(global_position);
    if (const auto elapsed = timer.elapsed(); elapsed >= 32) {
        LOG_INFO(Frontend, "Game context menu: prepare_ms={} popup_ms={}", prepare_ms,
                 elapsed - prepare_ms);
    }
}

void GameList::SetReportableProgramId(u64 program_id) {
    reportable_program_id = program_id;
}

void GameList::SetInstallAction(QAction* action) {
    install_action = action;
}

void GameList::AddGamePopup(QMenu& context_menu, const QModelIndex& game) {
    const auto program_id = game.data(GameListItemPath::ProgramIdRole).toULongLong();
    const auto game_path = game.data(GameListItemPath::FullPathRole).toString();
    const auto path = game_path.toStdString();
    // TODO(crueter): Refactor this and make it less bad
    QAction* favorite = context_menu.addAction(tr("Favorite"));
    context_menu.addSeparator();
    if (game.data(GameListItemPath::SuspendedRole).toBool()) {
        auto* stop_game = context_menu.addAction(MenuIcon("stop"), tr("End Game"));
        connect(stop_game, &QAction::triggered, this, [this, game_path, program_id] {
            if (IsSuspendedGame(game_path, program_id)) {
                emit StopGameRequested();
            }
        });
    } else {
        auto* start_game = context_menu.addAction(MenuIcon("play"), tr("Start Game"));
        auto* start_game_global = context_menu.addAction(
            MenuIcon("play"), tr("Start Game without Custom Configuration"));
        connect(start_game, &QAction::triggered, this, [this, game_path, program_id] {
            emit BootGame(game_path, program_id, StartGameType::Normal);
        });
        connect(start_game_global, &QAction::triggered, this, [this, game_path, program_id] {
            emit BootGame(game_path, program_id, StartGameType::Global);
        });
    }
    context_menu.addSeparator();
    QAction* open_save_location = context_menu.addAction(tr("Open Save Data Location"));
    QAction* open_mod_location = context_menu.addAction(tr("Open Mod Data Location"));
    QAction* open_transferable_shader_cache =
        context_menu.addAction(tr("Open Transferable Pipeline Cache"));
    const bool has_shader_warm = ShaderWarmFilesExist(program_id);
    QAction* prepare_shaders = context_menu.addAction(
        has_shader_warm ? tr("Rebuild Shader Precache") : tr("Build Shader Precache"));
    QAction* precompile_shaders = context_menu.addAction(tr("Precompile All Shaders"));
    precompile_shaders->setCheckable(true);
    precompile_shaders->setChecked(ShaderWarmRequested(program_id));
    QAction* delete_shader_warm = nullptr;
    if (has_shader_warm) {
        delete_shader_warm = context_menu.addAction(tr("Delete Shader Precache"));
    }
    QAction* ryujinx = context_menu.addAction(tr("Link to Ryujinx"));
    context_menu.addSeparator();
    QMenu* remove_menu = context_menu.addMenu(tr("Remove"));
    QMenu* updates = context_menu.addMenu(tr("Updates and DLC"));
    updates->menuAction()->setIcon(MenuIcon("download"));
    updates->menuAction()->setVisible(program_id != 0);
    QAction* install_content = updates->addAction(tr("Install update or DLC…"));
    updates->addSeparator();
    QAction* remove_update = updates->addAction(tr("Remove installed update"));
    QAction* remove_dlc = updates->addAction(tr("Remove all installed DLC"));
    // While an install writes the NAND, its contents can't be read or removed here.
    const bool installing = install_action != nullptr && !install_action->isEnabled();
    if (install_action != nullptr) {
        install_content->setEnabled(install_action->isEnabled());
        connect(install_action, &QAction::changed, install_content,
                [install_content, source = install_action] {
                    install_content->setEnabled(source->isEnabled());
                });
    }
    if (program_id != 0 && !installing) {
        remove_update->setEnabled(
            ContentManager::HasInstalledUpdate(system.GetFileSystemController(), program_id));
        remove_dlc->setEnabled(ContentManager::HasInstalledDLC(system, program_id));
    } else {
        remove_update->setEnabled(false);
        remove_dlc->setEnabled(false);
    }
    QAction* remove_custom_config = remove_menu->addAction(tr("Remove Custom Configuration"));
    QAction* remove_cache_storage = remove_menu->addAction(tr("Remove Cache Storage"));
    QAction* remove_gl_shader_cache = remove_menu->addAction(tr("Remove OpenGL Pipeline Cache"));
    QAction* remove_vk_shader_cache = remove_menu->addAction(tr("Remove Vulkan Pipeline Cache"));
    remove_menu->addSeparator();
    QAction* remove_shader_cache = remove_menu->addAction(tr("Remove All Pipeline Caches"));
    QAction* remove_all_content = remove_menu->addAction(tr("Remove All Installed Contents"));
    QMenu* play_time_menu = context_menu.addMenu(tr("Manage Play Time"));
    QAction* set_play_time = play_time_menu->addAction(tr("Edit Play Time Data"));
    QAction* remove_play_time_data = play_time_menu->addAction(tr("Remove Play Time Data"));
    const bool is_loose_dump =
        FileSys::Nup::DumpRootFromMain(std::filesystem::path{Common::FS::ToU8String(path)})
            .has_value();
    const bool is_nup_archive =
        !is_loose_dump &&
        QString::fromStdString(path).endsWith(QStringLiteral(".nup"), Qt::CaseInsensitive);
    QAction* extract_nup = nullptr;
    if (is_nup_archive) {
        extract_nup = context_menu.addAction(tr("Dump NUP..."));
        extract_nup->setEnabled(!nup_conversion_running);
    }
    QMenu* dump_romfs_menu = context_menu.addMenu(tr("Dump RomFS"));
    QAction* dump_romfs = dump_romfs_menu->addAction(tr("Dump RomFS"));
    QAction* dump_romfs_sdmc = dump_romfs_menu->addAction(tr("Dump RomFS to SDMC"));
    QAction* verify_integrity = context_menu.addAction(tr("Verify Integrity"));
    QAction* copy_tid = context_menu.addAction(tr("Copy Title ID to Clipboard"));
    QAction* convert_nup = nullptr;
    if (is_loose_dump) {
        convert_nup = context_menu.addAction(tr("Convert to NUP..."));
        convert_nup->setEnabled(!nup_conversion_running);
    }
    QAction* convert_nx = nullptr;
    QAction* add_to_nx = nullptr;
    QAction* remove_from_nx = nullptr;
    QAction* edit_nx_metadata = nullptr;
#ifdef LICHII_NX_TOOLS
    if (NxTools::CanConvert(path)) {
        convert_nx = context_menu.addAction(tr("Convert to NX..."));
        convert_nx->setEnabled(!nx_tool_running);
    }
    if (NxTools::IsNxArchive(path)) {
        QMenu* nx_menu = context_menu.addMenu(tr("Manage NX Archive"));
        add_to_nx = nx_menu->addAction(tr("Add Update or DLC..."));
        remove_from_nx = nx_menu->addAction(tr("Remove Update or DLC..."));
        nx_menu->addSeparator();
        edit_nx_metadata = nx_menu->addAction(tr("Edit Title and Icon..."));
        nx_menu->setEnabled(!nx_tool_running);
        nx_menu->menuAction()->setIcon(MenuIcon("archive"));
    }
#endif
#if !defined(__APPLE__)
    QMenu* shortcut_menu = context_menu.addMenu(tr("Create Shortcut"));
    shortcut_menu->menuAction()->setIcon(MenuIcon("share"));
    QAction* create_desktop_shortcut = shortcut_menu->addAction(tr("Add to Desktop"));
    QAction* create_applications_menu_shortcut =
        shortcut_menu->addAction(tr("Add to Applications Menu"));
#endif
    context_menu.addSeparator();
    QAction* edit_nup = nullptr;
    if (is_nup_archive) {
        edit_nup = context_menu.addAction(tr("Edit NUP Metadata..."));
        edit_nup->setEnabled(!nup_conversion_running);
    }
    QAction* lookup_artwork = context_menu.addAction(tr("Look up artwork"));
    lookup_artwork->setVisible(program_id != 0);
    lookup_artwork->setEnabled(program_id != 0);
    QAction* properties = context_menu.addAction(tr("Configure Game"));
    if (program_id != 0 && program_id == reportable_program_id) {
        auto* report = context_menu.addAction(tr("Submit compatibility report…"));
        connect(report, &QAction::triggered, this,
                [this, program_id] { emit ReportCompatibilityRequested(program_id); });
    }

    const std::array<std::pair<QAction*, const char*>, 19> icons{{
        {favorite, "star"},
        {open_save_location, "folder"},
        {open_mod_location, "puzzle"},
        {open_transferable_shader_cache, "layers"},
        {prepare_shaders, "cpu"},
        {precompile_shaders, "cpu"},
        {delete_shader_warm, "trash"},
        {ryujinx, "link"},
        {remove_menu->menuAction(), "trash"},
        {play_time_menu->menuAction(), "clock"},
        {extract_nup, "archive"},
        {dump_romfs_menu->menuAction(), "hdd"},
        {verify_integrity, "check"},
        {copy_tid, "copy"},
        {convert_nup, "archive"},
        {convert_nx, "archive"},
        {edit_nx_metadata, "edit"},
        {edit_nup, "edit"},
        {properties, "sliders"},
    }};
    for (const auto& [action, name] : icons) {
        if (action != nullptr) {
            action->setIcon(MenuIcon(name));
        }
    }

    favorite->setVisible(program_id != 0);
    favorite->setCheckable(true);
    favorite->setChecked(UISettings::values.favorited_ids.contains(program_id));
    open_save_location->setVisible(program_id != 0);
    open_mod_location->setVisible(program_id != 0);
    open_transferable_shader_cache->setVisible(program_id != 0);
    prepare_shaders->setVisible(program_id != 0);
    remove_update->setVisible(program_id != 0);
    remove_dlc->setVisible(program_id != 0);
    remove_gl_shader_cache->setVisible(program_id != 0);
    remove_vk_shader_cache->setVisible(program_id != 0);
    remove_shader_cache->setVisible(program_id != 0);
    remove_all_content->setVisible(program_id != 0);

    connect(favorite, &QAction::triggered, this,
            [this, program_id]() { ToggleFavorite(program_id); });
    connect(open_save_location, &QAction::triggered, this, [this, program_id, path]() {
        emit OpenFolderRequested(program_id, GameListOpenTarget::SaveData, path);
    });
    connect(open_mod_location, &QAction::triggered, this, [this, program_id, path]() {
        emit OpenFolderRequested(program_id, GameListOpenTarget::ModData, path);
    });
    connect(open_transferable_shader_cache, &QAction::triggered, this,
            [this, program_id]() { emit OpenTransferableShaderCacheRequested(program_id); });
    connect(prepare_shaders, &QAction::triggered, this,
            [this, program_id, path]() { emit PrepareShaderWarmRequested(program_id, path); });
    connect(precompile_shaders, &QAction::toggled, this, [this, program_id, path](bool checked) {
        emit PrecompileShadersRequested(program_id, path, checked);
    });
    if (delete_shader_warm) {
        connect(delete_shader_warm, &QAction::triggered, this,
                [this, program_id]() { emit DeleteShaderWarmRequested(program_id); });
    }
    connect(remove_all_content, &QAction::triggered, this, [this, program_id]() {
        emit RemoveInstalledEntryRequested(program_id, QtCommon::Game::InstalledEntryType::Game);
    });
    connect(install_content, &QAction::triggered, this,
            [this, program_id]() { emit InstallContentRequested(program_id); });
    connect(remove_update, &QAction::triggered, this, [this, program_id]() {
        emit RemoveInstalledEntryRequested(program_id, QtCommon::Game::InstalledEntryType::Update);
    });
    connect(remove_dlc, &QAction::triggered, this, [this, program_id]() {
        emit RemoveInstalledEntryRequested(program_id,
                                           QtCommon::Game::InstalledEntryType::AddOnContent);
    });
    connect(remove_gl_shader_cache, &QAction::triggered, this, [this, program_id, path]() {
        emit RemoveFileRequested(program_id, QtCommon::Game::GameListRemoveTarget::GlShaderCache,
                                 path);
    });
    connect(remove_vk_shader_cache, &QAction::triggered, this, [this, program_id, path]() {
        emit RemoveFileRequested(program_id, QtCommon::Game::GameListRemoveTarget::VkShaderCache,
                                 path);
    });
    connect(remove_shader_cache, &QAction::triggered, this, [this, program_id, path]() {
        emit RemoveFileRequested(program_id, QtCommon::Game::GameListRemoveTarget::AllShaderCache,
                                 path);
    });
    connect(remove_custom_config, &QAction::triggered, this, [this, program_id, path]() {
        emit RemoveFileRequested(program_id,
                                 QtCommon::Game::GameListRemoveTarget::CustomConfiguration, path);
    });
    connect(set_play_time, &QAction::triggered, this,
            [this, program_id]() { emit SetPlayTimeRequested(program_id); });
    connect(remove_play_time_data, &QAction::triggered, this,
            [this, program_id]() { emit RemovePlayTimeRequested(program_id); });
    connect(remove_cache_storage, &QAction::triggered, this, [this, program_id, path] {
        emit RemoveFileRequested(program_id, QtCommon::Game::GameListRemoveTarget::CacheStorage,
                                 path);
    });
    connect(dump_romfs, &QAction::triggered, this, [this, program_id, path]() {
        emit DumpRomFSRequested(program_id, path, DumpRomFSTarget::Normal);
    });
    connect(dump_romfs_sdmc, &QAction::triggered, this, [this, program_id, path]() {
        emit DumpRomFSRequested(program_id, path, DumpRomFSTarget::SDMC);
    });
    connect(verify_integrity, &QAction::triggered, this,
            [this, path]() { emit VerifyIntegrityRequested(path); });
    connect(copy_tid, &QAction::triggered, this,
            [this, program_id]() { emit CopyTIDRequested(program_id); });
    if (convert_nup) {
        connect(convert_nup, &QAction::triggered, this,
                [this, path]() { emit ConvertToNupRequested(path); });
    }
    if (convert_nx) {
        connect(convert_nx, &QAction::triggered, this,
                [this, path]() { emit ConvertToNxRequested(path); });
    }
    if (add_to_nx) {
        connect(add_to_nx, &QAction::triggered, this,
                [this, path]() { emit AddToNxRequested(path); });
        connect(remove_from_nx, &QAction::triggered, this,
                [this, path]() { emit RemoveFromNxRequested(path); });
        connect(edit_nx_metadata, &QAction::triggered, this,
                [this, path]() { emit EditNxMetadataRequested(path); });
    }
    if (extract_nup) {
        connect(extract_nup, &QAction::triggered, this,
                [this, path]() { emit ExtractNupRequested(path); });
    }
    if (edit_nup) {
        connect(edit_nup, &QAction::triggered, this,
                [this, path]() { emit EditNupMetadataRequested(path); });
    }
#if !defined(__APPLE__)
    connect(create_desktop_shortcut, &QAction::triggered, this, [this, program_id, path]() {
        emit CreateShortcut(program_id, path, QtCommon::Game::ShortcutTarget::Desktop);
    });
    connect(create_applications_menu_shortcut, &QAction::triggered, this,
            [this, program_id, path]() {
                emit CreateShortcut(program_id, path, QtCommon::Game::ShortcutTarget::Applications);
            });
#endif
    connect(properties, &QAction::triggered, this,
            [this, program_id, path]() { emit OpenPerGameGeneralRequested(program_id, path); });
    connect(lookup_artwork, &QAction::triggered, this, [this, program_id] {
        QueueArtworkLookup(program_id, GameTitle(program_id), true);
    });

    connect(ryujinx, &QAction::triggered, this,
            [this, program_id]() { emit LinkToRyujinxRequested(program_id); });
};

void GameList::AddCustomDirPopup(QMenu& context_menu, QModelIndex selected) {
    const auto index = selected.data(GameListDir::GameDirRole).toInt();
    if (index < 0 || index >= UISettings::values.game_dirs.size()) {
        return;
    }
    const auto game_dir = UISettings::values.game_dirs[index];

    QAction* deep_scan = context_menu.addAction(tr("Scan Subfolders"));
    QAction* delete_dir = context_menu.addAction(tr("Remove Game Directory"));
    delete_dir->setIcon(MenuIcon("x"));

    deep_scan->setCheckable(true);
    deep_scan->setChecked(game_dir.deep_scan);

    connect(deep_scan, &QAction::triggered, this, [this, game_dir](bool enabled) {
        auto& dirs = UISettings::values.game_dirs;
        if (auto dir = std::ranges::find(dirs, game_dir.path, &UISettings::GameDir::path);
            dir != dirs.end()) {
            dir->deep_scan = enabled;
            PopulateAsync(dirs);
        }
    });
    connect(delete_dir, &QAction::triggered, this, [this, game_dir] {
        auto& dirs = UISettings::values.game_dirs;
        if (dirs.removeOne(game_dir)) {
            PopulateAsync(dirs);
        }
    });
}

void GameList::AddPermDirPopup(QMenu& context_menu, QModelIndex selected) {
    const int game_dir_index = selected.data(GameListDir::GameDirRole).toInt();
    if (game_dir_index < 0 || game_dir_index >= UISettings::values.game_dirs.size()) {
        return;
    }

    QAction* move_up = context_menu.addAction(tr("\u25B2 Move Up"));
    QAction* move_down = context_menu.addAction(tr("\u25bc Move Down"));
    QAction* open_directory_location = context_menu.addAction(tr("Open Directory Location"));
    open_directory_location->setIcon(MenuIcon("folder"));

    const int row = selected.row();

    move_up->setEnabled(row > 1);
    move_down->setEnabled(row < item_model->rowCount() - 2);

    const auto move = [this, selected = QPersistentModelIndex(selected)](int step) {
        if (!selected.isValid()) {
            return;
        }
        const int from = selected.row();
        const int to = from + step;
        if (to < 1 || to >= item_model->rowCount() - 1) {
            return;
        }
        const auto other = item_model->index(to, 0);
        const int from_dir = selected.data(GameListDir::GameDirRole).toInt();
        const int to_dir = other.data(GameListDir::GameDirRole).toInt();
        auto& dirs = UISettings::values.game_dirs;
        if (from_dir < 0 || to_dir < 0 || from_dir >= dirs.size() || to_dir >= dirs.size()) {
            return;
        }
        std::swap(dirs[from_dir], dirs[to_dir]);
        item_model->setData(selected, to_dir, GameListDir::GameDirRole);
        item_model->setData(other, from_dir, GameListDir::GameDirRole);
        item_model->invisibleRootItem()->insertRow(to, item_model->takeRow(from));
        tree_view->setExpanded(item_model->index(to, 0), dirs[to_dir].expanded);
    };
    connect(move_up, &QAction::triggered, this, [move] { move(-1); });
    connect(move_down, &QAction::triggered, this, [move] { move(1); });

    connect(open_directory_location, &QAction::triggered, this,
            [this, path = QString::fromStdString(UISettings::values.game_dirs[game_dir_index].path)] {
                emit OpenDirectory(path);
    });
}

void GameList::AddFavoritesPopup(QMenu& context_menu) {
    QAction* clear = context_menu.addAction(tr("Clear"));

    connect(clear, &QAction::triggered, this, [this] {
        UISettings::values.favorited_ids.clear();
        item_model->invisibleRootItem()->child(0)->removeRows(
            0, item_model->invisibleRootItem()->child(0)->rowCount());
        tree_view->setRowHidden(0, item_model->invisibleRootItem()->index(), true);
    });
}

void GameList::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) {
        RetranslateUI();
    }

    QWidget::changeEvent(event);
}

void GameList::RetranslateUI() {
    resume_unlisted_game->setText(tr("Resume Current Game"));
    if (!suspended_game_path.isEmpty()) {
        UpdateSuspendedGameRows();
    }

    item_model->RetranslateUI();
}

void GameList::SetupScrollAnimation() {
    auto setup = [this](QVariantAnimation* anim, QScrollBar* bar) {
        anim->setEasingCurve(QEasingCurve::OutCubic);
        anim->setDuration(200);
        connect(anim, &QVariantAnimation::valueChanged, this,
                [bar](const QVariant& value) { bar->setValue(value.toInt()); });
    };

    vertical_scroll = new QVariantAnimation(this);
    horizontal_scroll = new QVariantAnimation(this);

    setup(vertical_scroll, tree_view->verticalScrollBar());
    setup(horizontal_scroll, tree_view->horizontalScrollBar());

    setup(vertical_scroll, grid_view->verticalScrollBar());
    setup(horizontal_scroll, grid_view->horizontalScrollBar());
}

bool GameList::eventFilter(QObject* obj, QEvent* event) {
    if (obj == pan_surface) {
        if (event->type() == QEvent::LayoutRequest) {
            updateGeometry();
        }
        return QWidget::eventFilter(obj, event);
    }
    if (obj == m_currentView->viewport() && event->type() == QEvent::Wheel) {
        QWheelEvent* wheelEvent = static_cast<QWheelEvent*>(event);

        bool horizontal = wheelEvent->modifiers() & Qt::ShiftModifier;

        int deltaX = wheelEvent->angleDelta().x();
        int deltaY = wheelEvent->angleDelta().y();

        if (horizontal && deltaY != 0 && deltaX == 0) {
            deltaX = deltaY;
            deltaY = 0;
        }

        if (deltaY != 0) {
            if (vertical_scroll->state() == QAbstractAnimation::Stopped)
                vertical_scroll_target = m_currentView->verticalScrollBar()->value();

            vertical_scroll_target -= deltaY;
            vertical_scroll_target =
                qBound(0, vertical_scroll_target, m_currentView->verticalScrollBar()->maximum());

            vertical_scroll->stop();
            vertical_scroll->setStartValue(m_currentView->verticalScrollBar()->value());
            vertical_scroll->setEndValue(vertical_scroll_target);
            vertical_scroll->start();
        }

        if (deltaX != 0) {
            if (horizontal_scroll->state() == QAbstractAnimation::Stopped)
                horizontal_scroll_target = m_currentView->horizontalScrollBar()->value();

            horizontal_scroll_target -= deltaX;
            horizontal_scroll_target = qBound(0, horizontal_scroll_target,
                                              m_currentView->horizontalScrollBar()->maximum());

            horizontal_scroll->stop();
            horizontal_scroll->setStartValue(m_currentView->horizontalScrollBar()->value());
            horizontal_scroll->setEndValue(horizontal_scroll_target);
            horizontal_scroll->start();
        }

        return true;
    }

    if (obj == m_currentView->viewport() && event->type() == QEvent::MouseButtonPress) {
        QMouseEvent* mouseEvent = static_cast<QMouseEvent*>(event);
        if (m_currentView == tree_view && tree_view->IsFolderBlankAt(mouseEvent->pos())) {
            return true;
        }

        QModelIndex index = m_currentView->indexAt(mouseEvent->pos());
        if (!index.isValid()) {
            m_currentView->selectionModel()->clearSelection();
            m_currentView->setCurrentIndex(QModelIndex());
        }
    }

    if (obj == grid_view->viewport() && event->type() == QEvent::Resize) {
        grid_view->UpdateIconSize();
        return true;
    }

    return QWidget::eventFilter(obj, event);
}
