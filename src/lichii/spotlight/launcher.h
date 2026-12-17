// SPDX-FileCopyrightText: Copyright 2026 Lichii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QImage>
#include <QPixmap>
#include <QThreadPool>
#include <QVariantAnimation>
#include <QWidget>

#include "common/common_types.h"

class QAction;
class GameList;
class QMenu;
class QModelIndex;
class QVBoxLayout;
class SpotlightSearchField;

namespace PlayTime {
class PlayTimeManager;
}

namespace Spotlight {

class Hero;
class LibraryHeader;
class TopBar;

struct LauncherActions {
    QAction* load_file;
    QAction* load_folder;
    QAction* install;
    QAction* settings;
    QAction* search;
    QAction* grid;
    QAction* list;
    QMenu* artwork_size;
    QMenu* views;
    QMenu* tools;
    QMenu* multiplayer;
    QMenu* help;
    QAction* pin_menu;
};

class Launcher final : public QWidget {
    Q_OBJECT

public:
    Launcher(GameList* games, const PlayTime::PlayTimeManager& playtime, LauncherActions actions,
             QWidget* parent);

    void MountLibrary(QWidget& content);
    void SetLibraryAvailable(bool available);
    void SetActive(bool active);
    void SetHeaderVisible(bool visible);
    bool IsEditingSearch(const QWidget* widget) const;
    bool HasControllerPlatformFilter() const;
    bool HandleControllerNavigation(const QWidget& focus, Qt::Key key, bool repeated);
    void UpdateBannerVisibility();

signals:
    void RescanRequested();

protected:
    void changeEvent(QEvent* event) override;
    bool event(QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    void LayoutHero();
    int BannerLimit() const;
    void SetBannerHeight(int height);
    void UpdateSelection(const QModelIndex& game, int count);
    void ShowArt(const QImage& image, const QColor& color);
    struct BackdropScene;
    QRect HeroArea() const;
    BackdropScene Scene(QSize pixels, qreal ratio) const;
    static QImage RenderBackdrop(const BackdropScene& scene);
    void RequestBackdrop();

    GameList* games;
    const PlayTime::PlayTimeManager& playtime;
    Hero* hero;
    LibraryHeader* library;
    QVBoxLayout* library_body = nullptr;
    SpotlightSearchField* search = nullptr;
    TopBar* top = nullptr;
    QWidget* top_bar = nullptr;
    bool spotlight_active = false;
    bool library_available = false;
    int library_count = 0;
    bool showing_game = false;

    QImage art;
    QPixmap fallback_art;
    QColor tint;
    // Rendered off the GUI thread in device pixels; scene counts art, tint and theme changes.
    QImage backdrop;
    QImage previous_backdrop;
    qreal backdrop_ratio = 0;
    QRect backdrop_hero;
    u64 scene = 0;
    u64 backdrop_scene = 0;
    bool rendering = false;
    QThreadPool backdrop_pool;
    u64 art_id = 0;
    qint64 art_key = 0;
    QVariantAnimation fade;
};

} // namespace Spotlight
