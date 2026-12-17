// SPDX-FileCopyrightText: Copyright 2026 Lichii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <cstdlib>
#include <tuple>

#include <QFileInfo>
#include <QFutureWatcher>
#include <QGridLayout>
#include <QHeaderView>
#include <QMenu>
#include <QPainter>
#include <QPixmapCache>
#include <QResizeEvent>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>
#include <QtMath>

#include "lichii/game/artwork_image.h"
#include "lichii/game/game_grid.h"
#include "lichii/game/game_list.h"
#include "lichii/game/game_tree.h"
#include "lichii/spotlight/search_field.h"
#include "lichii/spotlight/dither.h"
#include "lichii/spotlight/hero.h"
#include "lichii/spotlight/hero_art.h"
#include "lichii/spotlight/launcher.h"
#include "lichii/spotlight/library_header.h"
#include "lichii/spotlight/menu.h"
#include "lichii/spotlight/nextendo_live.h"
#include "lichii/spotlight/theme.h"
#include "lichii/spotlight/top_bar.h"
#include "lichii/spotlight/widgets.h"
#include "lichii/util/controller_focus.h"

namespace Spotlight {
namespace {

namespace Focus = Lichii::ControllerFocus;

QRect ScreenRect(const QWidget& control) {
    const auto rect = Focus::ControlRect(control);
    return {control.mapToGlobal(rect.topLeft()), rect.size()};
}

QWidget* ClosestControl(const QWidget& row, const QRect& origin, bool aligned = false,
                        Qt::Key vertical = Qt::Key_unknown) {
    QWidget* nearest = nullptr;
    std::tuple<int, int> distance;
    for (auto* candidate : Focus::Controls(row)) {
        if (candidate->parentWidget() && qobject_cast<QLineEdit*>(candidate->parentWidget())) {
            continue; // Enter a search field before its clear button.
        }
        const auto rect = ScreenRect(*candidate);
        if ((vertical == Qt::Key_Up && rect.bottom() >= origin.top()) ||
            (vertical == Qt::Key_Down && rect.top() <= origin.bottom())) {
            continue;
        }
        const int gap = std::max({0, rect.left() - origin.right(), origin.left() - rect.right()});
        const auto score = std::tuple{gap, std::abs(rect.center().x() - origin.center().x())};
        if ((!aligned || gap == 0) && (!nearest || score < distance)) {
            nearest = candidate;
            distance = score;
        }
    }
    return nearest;
}

} // namespace

// Everything a backdrop shows, captured on the GUI thread so it can be painted on another.
struct Launcher::BackdropScene {
    QSize pixels;
    qreal ratio;
    QImage art;
    QColor tint;
    QImage icon;
    QRectF icon_target;
    QRect hero;
    bool light;
    QColor window;
    QColor window_bottom;
    QColor scrim;
};

Launcher::Launcher(GameList* games_, const PlayTime::PlayTimeManager& playtime_,
                   LauncherActions actions, QWidget* parent)
    : QWidget(parent), games(games_), playtime(playtime_), hero(new Hero(this)),
      library(new LibraryHeader(actions.grid, actions.list, actions.artwork_size, this)) {
    setObjectName(QStringLiteral("spotlightLauncher"));
    setAttribute(Qt::WA_OpaquePaintEvent);
    backdrop_pool.setMaxThreadCount(1);
    QPixmapCache::setCacheLimit(std::max(QPixmapCache::cacheLimit(), 64 * 1024));
    auto* add = new Menu(this);
    add->addAction(Icon(u"folder-open", Color::MenuInk, 16), tr("Add game folder…"), games,
                   &GameList::AddDirectory);
    const auto mirror = [add](QAction* source, QStringView icon, const QString& label) {
        auto* entry = add->addAction(Icon(icon, Color::MenuInk, 16), label);
        const auto sync = [entry, source, label] {
            const QString keys = source->shortcut().toString(QKeySequence::NativeText);
            entry->setText(keys.isEmpty() ? label : label + QLatin1Char('\t') + keys);
            entry->setEnabled(source->isEnabled());
            entry->setVisible(source->isVisible());
        };
        sync();
        connect(source, &QAction::changed, entry, sync);
        connect(entry, &QAction::triggered, source, &QAction::trigger);
    };
    mirror(actions.load_file, u"file", tr("Load file…"));
    mirror(actions.load_folder, u"folder", tr("Load folder…"));
    mirror(actions.install, u"download-simple", tr("Install files to NAND…"));
    add->addSeparator();
    add->addAction(Icon(u"arrow-clockwise", Color::MenuInk, 16), tr("Rescan library"), this,
                   &Launcher::RescanRequested);

    auto* more = new Menu(this);
    more->AddSharedMenu(actions.views, Icon(u"grid-four", Color::MenuInk, 16));
    more->AddSharedMenu(actions.tools, Icon(u"wrench", Color::MenuInk, 16));
    more->AddSharedMenu(actions.help, Icon(u"question", Color::MenuInk, 16));
    if (actions.pin_menu) {
        more->addSeparator();
        more->addAction(actions.pin_menu);
    }

    search = new SpotlightSearchField(this);
    games->SetSpotlightSearch(search);
    connect(search, &SpotlightSearchField::Submitted, games, &GameList::PlaySingleResult);
    connect(actions.search, &QAction::changed, search, [action = actions.search, editor = search] {
        editor->SetShortcutLabel(action->shortcut()
                                     .toString(QKeySequence::NativeText)
                                     .replace(QLatin1Char('+'), QLatin1Char(' ')));
    });
    top = new TopBar(search, actions.multiplayer, add, actions.settings, more, this);
    top_bar = top;
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);
    column->addWidget(top);
    column->addWidget(hero, 1);
    library_body = new QVBoxLayout;
    const auto layout_library = [this](bool list) {
        library_body->setContentsMargins(0, library->height() - (list ? 0 : GameGrid::HeaderOverlap),
                                         0, 0);
    };
    layout_library(actions.list->isChecked());
    connect(actions.list, &QAction::toggled, this, layout_library);
    auto* library_area = new QGridLayout;
    library_area->addLayout(library_body, 0, 0);
    library_area->addWidget(library, 0, 0, Qt::AlignTop);
    column->addLayout(library_area, 1);
    column->addWidget(new NextendoBar(games, this));

    connect(top, &TopBar::PlatformChanged, games, &GameList::SetPlatform);
    connect(hero, &Hero::PlayRequested, games, &GameList::PlaySelected);
    connect(hero, &Hero::MenuRequested, games, &GameList::ShowSelectedGameMenu);
    connect(hero, &Hero::AddDirectoryRequested, games, &GameList::AddDirectory);
    connect(hero, &Hero::HeightDragged, this, &Launcher::SetBannerHeight);
    connect(hero, &Hero::HeightReset, this, [this] { SetBannerHeight(0); });
    connect(library, &LibraryHeader::SortChanged, games, &GameList::SetLibrarySort);
    connect(games, &GameList::LibraryChanged, this, &Launcher::UpdateSelection);
    connect(games, &GameList::LibrarySortChanged, library, &LibraryHeader::SetSortLabel);
    connect(games, &GameList::LibraryEnabledChanged, hero, &QWidget::setEnabled);
    connect(games, &GameList::LibraryEnabledChanged, library, &QWidget::setEnabled);
    connect(games, &GameList::LibraryEnabledChanged, search, &QWidget::setEnabled);

    fade.setStartValue(0.0);
    fade.setEndValue(1.0);
    fade.setDuration(150);
    connect(&fade, &QVariantAnimation::valueChanged, this, qOverload<>(&QWidget::update));
    connect(&HeroArt::Instance(), &HeroArt::Ready, this, [this](u64 program_id) {
        if (program_id == art_id && UISettings::values.show_library_banner.GetValue()) {
            ShowArt(HeroArt::Instance().Image(program_id), tint);
        }
    });
}

void Launcher::MountLibrary(QWidget& content) {
    library_body->addWidget(&content);
    library->raise();
}

void Launcher::SetLibraryAvailable(bool available) {
    library_available = available;
    if (!available) {
        UpdateSelection({}, 0);
    }
}

void Launcher::SetActive(bool active) {
    spotlight_active = active;
    LayoutHero();
    if (active) {
        games->UpdateSpotlightSelection();
        RequestBackdrop();
    }
}

void Launcher::SetHeaderVisible(bool visible) {
    top_bar->setVisible(visible);
}

bool Launcher::IsEditingSearch(const QWidget* widget) const {
    return widget == search && !search->text().isEmpty();
}

bool Launcher::HasControllerPlatformFilter() const {
    const auto& filter = top->PlatformSelector();
    return spotlight_active && filter.isVisible() && filter.isEnabled();
}

bool Launcher::HandleControllerNavigation(const QWidget& focus, Qt::Key key, bool repeated) {
    if (!spotlight_active || !isVisible()) {
        return false;
    }
    auto& platforms = top->PlatformSelector();
    if (key == Qt::Key_Tab || key == Qt::Key_Backtab) {
        return HasControllerPlatformFilter() &&
               platforms.Step(key == Qt::Key_Tab ? 1 : -1);
    }
    const bool horizontal = key == Qt::Key_Left || key == Qt::Key_Right;
    const int step = key == Qt::Key_Right ? 1 : -1;
    const bool up = key == Qt::Key_Up;
    if (!horizontal && !up && key != Qt::Key_Down) {
        return false;
    }

    const bool in_top = top->isAncestorOf(&focus);
    if (in_top && horizontal) {
        auto controls = Focus::Controls(*top);
        const auto order = [&](const QWidget* control) {
            // Search leads the directional row even when the header wraps.
            const int group = control == search || search->isAncestorOf(control) ? 0 : 1;
            return std::tuple{group, ScreenRect(*control).center().x()};
        };
        std::stable_sort(controls.begin(), controls.end(), [&](const auto* left, const auto* right) {
            return order(left) < order(right);
        });
        const auto current = std::find(controls.cbegin(), controls.cend(), &focus);
        const auto index = current - controls.cbegin();
        const auto next = index + step;
        if (current != controls.cend() && next >= 0 && next < controls.size()) {
            Focus::Focus(*controls[next]);
            return true;
        }
        return true;
    }

    const bool in_hero = hero->isAncestorOf(&focus);
    const bool in_tools = library->isAncestorOf(&focus);
    if (horizontal && (in_hero || in_tools)) {
        auto* sort_control = library->SortControl();
        auto* play_control = hero->PlayControl();
        auto* menu_control = hero->MenuControl();
        QWidget* shortcut = nullptr;
        if (key == Qt::Key_Left && (&focus == sort_control || &focus == menu_control)) {
            shortcut = play_control;
        } else if (&focus == play_control) {
            shortcut = menu_control;
        } else if (&focus == menu_control) {
            shortcut = sort_control;
        }
        if (shortcut && Focus::IsControl(*shortcut)) {
            Focus::Focus(*shortcut);
            return true;
        }
        const auto& row = in_hero ? static_cast<const QWidget&>(*hero) : *library;
        if (auto* next = Focus::DirectionalTarget(row, focus, key, true)) {
            Focus::Focus(*next);
        }
        return true;
    }

    QRect origin = ScreenRect(focus);
    QWidget* next = nullptr;
    const auto* tree = qobject_cast<const GameTree*>(games->NavigationTarget());
    const bool tree_header = tree && &focus == tree->header();
    if (&focus == games->NavigationTarget() || tree_header) {
        using Navigation = GameList::ControllerNavigation;
        switch (games->HandleControllerNavigation(focus, key, repeated)) {
        case Navigation::FocusAbove: {
            const auto* view = qobject_cast<const QAbstractItemView*>(&focus);
            const auto cell = tree_header ? tree->SortSectionRect(tree->FocusedSortSection())
                                          : view->visualRect(view->currentIndex());
            if (!cell.isEmpty()) {
                origin = {view->viewport()->mapToGlobal(cell.topLeft()), cell.size()};
            }
            next = ClosestControl(*library, origin);
            if (!next) {
                next = ClosestControl(*hero, origin);
            }
            if (!next) {
                next = ClosestControl(*top, origin);
            }
            break;
        }
        case Navigation::FocusBelow:
            next = Focus::DirectionalTarget(*window(), focus, key);
            break;
        case Navigation::Handled:
            return true;
        default:
            return false;
        }
    } else if (in_top || in_hero || in_tools) {
        if (in_top) {
            next = ClosestControl(*top, origin, false, key);
        }
        if (!next && (up ? in_tools : in_top)) {
            next = ClosestControl(*hero, origin, true);
        }
        if (!next && !in_top && up) {
            next = ClosestControl(*top, origin);
        }
        if (!next && !up && !in_tools) {
            next = ClosestControl(*library, origin);
            if (!next && in_top) {
                next = ClosestControl(*hero, origin);
            }
        }
        if (!next && !up) {
            games->RestoreFocus();
        }
    } else {
        return false;
    }
    if (next) {
        Focus::Focus(*next, up ? Qt::BacktabFocusReason : Qt::TabFocusReason);
    }
    return next || !up;
}

void Launcher::UpdateSelection(const QModelIndex& game, int count) {
    if (!spotlight_active || (!game.isValid() && showing_game && games->IsPopulating())) {
        return;
    }
    showing_game = game.isValid();
    library_count = count;
    library->SetCount(count);
    QString title = game.data(GameListItemPath::TitleRole).toString();
    if (title.isEmpty()) {
        title = QFileInfo(game.data(GameListItemPath::FullPathRole).toString()).completeBaseName();
    }
    const u64 id = game.data(GameListItemPath::ProgramIdRole).toULongLong();
    if (game.isValid()) {
        hero->SetGame(title, Lichii::PlatformOf(game), playtime.GetPlayTime(id), id,
                      game.data(GameListItemPath::VersionRole).toString());
    } else {
        hero->SetEmpty(library_available, count == 0 && !games->IsPopulating());
    }

    if (!UISettings::values.show_library_banner.GetValue()) {
        if (art_id != 0 || art_key != 0 || !art.isNull() || tint.isValid() ||
            !fallback_art.isNull()) {
            art_id = 0;
            art_key = 0;
            fallback_art = {};
            ShowArt({}, {});
        }
        return;
    }

    const QPixmap icon = game.data(GameListItemPath::HasIconRole).toBool()
                             ? game.data(Qt::DecorationRole).value<QPixmap>()
                             : QPixmap{};
    if (id != art_id || icon.cacheKey() != art_key) {
        art_id = id;
        art_key = icon.cacheKey();
        fallback_art = icon;
        HeroArt::Instance().Request(id, title);
        ShowArt(HeroArt::Instance().Image(id), HeroArt::Tint(fallback_art));
    }
}

void Launcher::ShowArt(const QImage& image, const QColor& color) {
    art = image;
    tint = color;
    hero->ShowCover(art.isNull() && !fallback_art.isNull());
    ++scene;
    // A hidden launcher renders when it paints again, with the hero laid out.
    if (!backdrop.isNull() && isVisible()) {
        RequestBackdrop();
    }
}

QRect Launcher::HeroArea() const {
    return hero->isVisibleTo(this) ? hero->geometry() : QRect{};
}

Launcher::BackdropScene Launcher::Scene(QSize pixels, qreal ratio) const {
    const bool show_banner = UISettings::values.show_library_banner.GetValue();
    BackdropScene out{
        .pixels = pixels,
        .ratio = ratio,
        .art = show_banner ? art : QImage{},
        .tint = show_banner ? tint : QColor{},
        .hero = HeroArea(),
        .light = IsLight(),
        .window = Color::Window(),
        .window_bottom = Color::WindowBottom(),
        .scrim = Color::Scrim(),
    };
    const auto cover = hero->CoverRect();
    if (show_banner && !out.hero.isNull() && !cover.isEmpty()) {
        out.icon = fallback_art.toImage();
        out.icon_target = cover.translated(out.hero.topLeft());
    }
    return out;
}

void Launcher::RequestBackdrop() {
    if (rendering) {
        // The render in flight asks for the newest scene and size when it lands.
        return;
    }
    rendering = true;
    const qreal ratio = devicePixelRatioF();
    const QSize pixels(qCeil(width() * ratio), qCeil(height() * ratio));
    BackdropScene next = Scene(pixels, ratio);
    auto* watcher = new QFutureWatcher<QImage>(this);
    connect(watcher, &QFutureWatcherBase::finished, this,
            [this, watcher, rendered = scene, ratio, area = next.hero] {
                watcher->deleteLater();
                rendering = false;
                QImage image = watcher->result();
                if (image.isNull()) {
                    return;
                }
                if (rendered < backdrop_scene) {
                    update();
                    return;
                }
                if (rendered != backdrop_scene) {
                    previous_backdrop = backdrop;
                    fade.stop();
                    fade.start();
                }
                backdrop = std::move(image);
                backdrop_scene = rendered;
                backdrop_ratio = ratio;
                backdrop_hero = area;
                update();
            });
    watcher->setFuture(QtConcurrent::run(
        &backdrop_pool, [scene = std::move(next)] { return RenderBackdrop(scene); }));
}

QImage Launcher::RenderBackdrop(const BackdropScene& scene) {
    QImage composite(scene.pixels, QImage::Format_RGBX64);
    if (composite.isNull()) {
        return {};
    }
    composite.setDevicePixelRatio(scene.ratio);
    composite.fill(scene.window);
    QPainter painter(&composite);
    const QRectF surface(QPointF{}, composite.deviceIndependentSize());
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    const qreal left = surface.width() * 0.14;
    const qreal art_height =
        std::min(surface.height(),
                 (scene.hero.isNull() ? 0.0 : scene.hero.bottom() + 1.0) + surface.height() * 0.32);
    const QRectF bounds(left, 0, surface.width() - left, art_height);
    if (!scene.art.isNull()) {
        painter.setOpacity(scene.light ? 0.45 : 0.9);
        HeroArt::Paint(painter, bounds, scene.art, scene.window);
        painter.setOpacity(1.0);
    } else if (scene.tint.isValid()) {
        painter.setOpacity(scene.light ? 0.23 : 1.0);
        painter.fillRect(bounds, scene.tint);
        painter.setOpacity(1.0);
    }
    const QRectF edge(bounds.topLeft(), QSizeF(surface.width() * 0.25, bounds.height()));
    QLinearGradient edge_fade(edge.topLeft(), edge.topRight());
    auto clear = scene.window;
    clear.setAlpha(0);
    edge_fade.setColorAt(0, scene.window);
    edge_fade.setColorAt(1, clear);
    painter.fillRect(edge, edge_fade);

    const auto scrim = [&scene](int opacity) {
        QColor shade = scene.scrim;
        shade.setAlpha(opacity);
        return shade;
    };
    QLinearGradient horizontal(0, 0, surface.width(), 0);
    horizontal.setStops(
        {{0.0, scrim(0xf7)}, {0.28, scrim(0xd9)}, {0.60, scrim(0x40)}, {1.0, scrim(0x33)}});
    painter.fillRect(surface, horizontal);
    QLinearGradient vertical(0, 0, 0, art_height);
    vertical.setStops({{0.0, scrim(0x99)},
                       {0.14, scrim(0)},
                       {0.49, scrim(0)},
                       {0.70, scrim(0xed)},
                       {1.0, scene.window_bottom}});
    painter.fillRect(surface, vertical);
    if (!scene.icon.isNull()) {
        painter.setOpacity(scene.light ? 0.76 : 0.88);
        ArtworkImage::PaintIcon(painter, scene.icon_target, scene.icon, Radius::Tile);
    }
    painter.end();
    return Dither(composite);
}

void Launcher::changeEvent(QEvent* event) {
    if (event->type() == QEvent::StyleChange) {
        fade.stop();
        backdrop_scene = ++scene;
        backdrop = {};
        previous_backdrop = {};
        setAttribute(Qt::WA_OpaquePaintEvent);
        update();
    }
    QWidget::changeEvent(event);
}

bool Launcher::event(QEvent* event) {
    const bool result = QWidget::event(event);
    if (event->type() == QEvent::Polish) {
        // The style sheet's transparent background clears this, but the backdrop covers every
        // pixel, so nothing behind the launcher needs painting.
        setAttribute(Qt::WA_OpaquePaintEvent);
    }
    return result;
}

void Launcher::resizeEvent(QResizeEvent* event) {
    LayoutHero();
    QWidget::resizeEvent(event);
}

// A dragged banner keeps its height up to two fifths of the launcher, so the library keeps room.
int Launcher::BannerLimit() const {
    return std::clamp(height() * 2 / 5, Hero::MinimumHeight, Hero::MaximumHeight);
}

void Launcher::SetBannerHeight(int height) {
    UISettings::values.banner_height =
        height == 0 ? u16{0}
                    : static_cast<u16>(std::clamp(height, Hero::MinimumHeight, BannerLimit()));
    LayoutHero();
}

void Launcher::UpdateBannerVisibility() {
    LayoutHero();
    fade.stop();
    backdrop = {};
    previous_backdrop = {};
    UpdateSelection(games->SelectedGame(), library_count);
    backdrop_scene = ++scene;
    update();
}

void Launcher::LayoutHero() {
    hero->setVisible(spotlight_active && UISettings::values.show_library_banner.GetValue() &&
                     height() >= 560);
    const int chosen = UISettings::values.banner_height.GetValue();
    if (chosen != 0) {
        hero->setFixedHeight(std::clamp(chosen, Hero::MinimumHeight, BannerLimit()));
        return;
    }
    const int height_budget = 186 + (height() - 800) * 45 / 100;
    hero->setMinimumHeight(0);
    hero->setMaximumHeight(std::clamp(std::min(width() / 4, height_budget), 180, 260));
}

void Launcher::paintEvent(QPaintEvent*) {
    if (!spotlight_active) {
        return;
    }
    const qreal ratio = devicePixelRatioF();
    const QSize pixels(qCeil(width() * ratio), qCeil(height() * ratio));
    if (backdrop.isNull()) {
        backdrop = RenderBackdrop(Scene(pixels, ratio));
        backdrop_scene = scene;
        backdrop_ratio = ratio;
        backdrop_hero = HeroArea();
    } else if (backdrop_scene != scene || backdrop.size() != pixels || backdrop_ratio != ratio ||
               backdrop_hero != HeroArea()) {
        // Until the new one lands, a resize stretches the old backdrop.
        RequestBackdrop();
    }
    QPainter painter(this);
    // Paint in device pixels, so a fractional scale copies the backdrop instead of resampling it.
    painter.setTransform(QTransform::fromScale(1 / ratio, 1 / ratio));
    const auto draw = [&](const QImage& image) {
        if (image.size() == pixels) {
            painter.drawImage(0, 0, image);
        } else {
            painter.drawImage(QRect(QPoint{}, pixels), image);
        }
    };
    if (fade.state() == QAbstractAnimation::Running && !previous_backdrop.isNull()) {
        draw(previous_backdrop);
        painter.setOpacity(fade.currentValue().toReal());
    } else {
        previous_backdrop = {};
    }
    draw(backdrop);
}

} // namespace Spotlight
