// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <optional>

#include <QModelIndex>
#include <QPair>
#include <QPixmap>
#include <QWidget>

#include "lichii/util/interaction_feedback.h"

class QActionGroup;
class CoverTitleBubble;
class GameShowcaseDetails;
class HomeStoreArtwork;
class LibraryPageTransition;
class LibraryArtwork;
class QHBoxLayout;
class QLabel;
class QListView;
class QMenu;
class QPushButton;
class QStandardItemModel;
class QTimer;
class QToolButton;
class QVariantAnimation;
class GameListModel;

namespace Core {
class System;
}
namespace PlayTime {
class PlayTimeManager;
}

class GameHome final : public QWidget {
    Q_OBJECT

  public:
    enum class Presentation { Classic, Showcase };

    GameHome(GameListModel* library, Core::System& system,
             const PlayTime::PlayTimeManager& play_time, LibraryArtwork& artwork, QWidget* parent,
             Presentation presentation = Presentation::Classic);

    QListView* View() const;
    QRect CoverFocusRect(const QModelIndex& index, qreal& radius) const;
    QWidget* NavigationTarget() const;
    bool ReturnToShelf(bool animate = true);
    bool IsShelfVisible() const;
    void PrioritizeLaunch(const QString& filename, qulonglong program_id);
    bool IsCollectionVisible() const;
    bool OpenSelectedGameMenu();
    QModelIndex SourceIndex(const QModelIndex& index) const;
    QModelIndex GetFilterResult();
    QPair<QRect, QPixmap> CoverForGame(const QString& filename, qulonglong program_id,
                                     const QWidget& surface) const;
    void FocusLibrary();
    void FocusSuspendedGame();
    void FocusFromSearch();
    void Refresh(bool reset_position = false);
    void KeepNewestGamesVisible();
    void UpdateProfile();
    void SetFilter(const QString& text);
    void SetLoading(bool loading);

  signals:
    void GameActivated(const QModelIndex& source_index);
    void GameMenuRequested(const QModelIndex& source_index, const QPoint& global_position);
    void FilterResultReady(int visible, int total);
    void ProfileRequested();
    void SearchFocusRequested();
    void CoverFocusGeometryChanged();

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void changeEvent(QEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void showEvent(QShowEvent* event) override;

  private:
    using GameKey = QPair<QString, qulonglong>;
    enum class Sort { Recent, Longest, Shortest, Name, Publisher };

    void QueueRefresh();
    QPixmap TileArtwork(const QModelIndex& source) const;
    void UpdateTileArtwork(const QModelIndex& first, const QModelIndex& last);
    QModelIndex TileAt(QPoint position) const;
    bool CanHoverSelect() const;
    void UpdateTileSizes();
    void UpdateTileFocus();
    void UpdateStoreArtwork();
    void UpdateShowcaseDetails();
    int ShowcaseLeftInset() const;
    void PositionShowcaseDetails();
    void UpdateStatus();
    void UpdateCollectionButtons();
    void StopPageTransition();
    void Retranslate();
    QString SortName(Sort order) const;
    void ShowCollection(bool show, bool animate = true);
    void Activate(const QModelIndex& index);
    bool HandleKey(Qt::Key key, bool repeated);

    GameListModel* library;
    Core::System& system;
    const PlayTime::PlayTimeManager& play_time;
    HomeStoreArtwork* store_artwork;
    GameShowcaseDetails* showcase_details = nullptr;
    QWidget* library_body;
    QListView* view;
    QStandardItemModel* tiles;
    QHBoxLayout* library_row;
    QWidget* status_bar;
    QWidget* collection_bar;
    QHBoxLayout* collection_header;
    QWidget* sort_rail;
    QLabel* heading;
    QToolButton* profile_picture;
    QLabel* profile_name;
    QLabel* clock;
    QLabel* network_icon;
    QLabel* sort_label;
    QLabel* empty_message;
    QWidget* loading_panel;
    QWidget* loading_covers;
    QLabel* loading_message;
    CoverTitleBubble* title_bubble;
    LibraryPageTransition* transition_overlay;
    QPushButton* sort_button;
    QPushButton* back_button;
    QMenu* sort_menu;
    QActionGroup* sort_actions;
    QTimer* clock_timer;
    QTimer* refresh_timer;
    QVariantAnimation* page_transition;

    Sort sort = Sort::Recent;
    QString filter;
    GameKey shelf_selection;
    GameKey shelf_launch;
    GameKey collection_selection;
    std::optional<QPoint> hover_position;
    Lichii::UiFeedback::NavigationBoundary navigation_boundary;
    Qt::Key boundary_direction = Qt::Key_unknown;
    int columns = 1;
    bool collection = false;
    bool loading = false;
    bool mouse_navigation = false;
    bool shelf_all_games = false;
};
