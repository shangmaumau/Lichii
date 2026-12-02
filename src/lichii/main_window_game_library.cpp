// main_window_game_library.cpp
// Lichii
// Author: shangmaomao
// Created on 2026-11-26
// SPDX-FileCopyrightText: 2026 Lichii contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <array>
#include <atomic>
#include <memory>
#include <optional>
#include <utility>

#include <QActionGroup>
#include <QApplication>
#include <QElapsedTimer>
#include <QEvent>
#include <QImage>
#include <QLayout>
#include <QProgressDialog>
#include <QTimer>
#include <QWindow>

#ifdef _WIN32
#include <windows.h>
#include <dwmapi.h>
#endif

#include "common/logging.h"
#include "core/core.h"
#include "core/frontend/framebuffer_layout.h"
#include "core/hle/service/am/am_types.h"
#include "lichii/bootmanager.h"
#include "lichii/game/game_list.h"
#include "lichii/game/library_pages.h"
#include "lichii/loading_screen.h"
#include "lichii/main_window.h"
#include "lichii/spotlight/launcher.h"
#include "lichii/spotlight/top_bar.h"
#include "lichii/util/controller_ui_navigation.h"
#include "lichii/util/game_scene_transition.h"
#include "lichii/util/interaction_feedback.h"
#include "lichii/util/util.h"
#include "qt_common/config/uisettings.h"
#include "qt_common/qt_common.h"
#include "qt_common/render/emu_thread.h"
#include "ui_main.h"
#include "video_core/renderer_base.h"

namespace {

constexpr std::array<std::pair<u32, const char*>, 7> default_game_icon_sizes{
    std::make_pair(0, QT_TRANSLATE_NOOP("MainWindow", "None")),
    std::make_pair(32, QT_TRANSLATE_NOOP("MainWindow", "Small (32x32)")),
    std::make_pair(44, QT_TRANSLATE_NOOP("MainWindow", "Medium (44x44)")),
    std::make_pair(64, QT_TRANSLATE_NOOP("MainWindow", "Standard (64x64)")),
    std::make_pair(128, QT_TRANSLATE_NOOP("MainWindow", "Large (128x128)")),
    std::make_pair(160, QT_TRANSLATE_NOOP("MainWindow", "Cover (160x160)")),
    std::make_pair(256, QT_TRANSLATE_NOOP("MainWindow", "Full Size (256x256)")),
};

QString GetTranslatedGameIconSize(size_t index) {
    return QCoreApplication::translate("MainWindow", default_game_icon_sizes[index].second);
}

struct PausedFrameCapture {
    enum class Status { Pending, Ready, Inverted };

    QImage pixels;
    std::atomic<Status> status{Status::Pending};
};

#ifdef _WIN32
// The compositor can present the native render window's removal before Qt's backing store updates.
class NativeHandoffFrame final {
public:
    NativeHandoffFrame(const QWidget& outgoing, const QPixmap& frame) {
        const auto* top_level = outgoing.window();
        auto* handle = top_level->windowHandle();
        if (!handle || outgoing.size().isEmpty()) {
            return;
        }
        const auto scale = handle->devicePixelRatio();
        const QPoint offset = outgoing.mapTo(top_level, QPoint{}) * scale;
        const QSize extent = outgoing.size() * scale;
        POINT position{offset.x(), offset.y()};
        if (!ClientToScreen(reinterpret_cast<HWND>(handle->winId()), &position)) {
            return;
        }

        window = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW |
                                     WS_EX_NOACTIVATE | WS_EX_TRANSPARENT,
                                 L"STATIC", L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr,
                                 GetModuleHandleW(nullptr), nullptr);
        if (!window) {
            return;
        }
        const auto image =
            frame.toImage().scaled(extent, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        const HBITMAP bitmap = image.toHBITMAP();
        const HDC dc = CreateCompatibleDC(nullptr);
        if (bitmap && dc) {
            const HGDIOBJ previous = SelectObject(dc, bitmap);
            SIZE dimensions{extent.width(), extent.height()};
            POINT origin{};
            BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, 0};
            const bool painted = UpdateLayeredWindow(window, nullptr, &position, &dimensions, dc,
                                                     &origin, 0, &blend, ULW_ALPHA);
            SelectObject(dc, previous);
            if (painted) {
                shown = SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0,
                                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
                if (shown) {
                    DwmFlush();
                }
            }
        }
        if (dc) {
            DeleteDC(dc);
        }
        if (bitmap) {
            DeleteObject(bitmap);
        }
    }

    NativeHandoffFrame(const NativeHandoffFrame&) = delete;
    NativeHandoffFrame& operator=(const NativeHandoffFrame&) = delete;

    ~NativeHandoffFrame() {
        if (shown) {
            DwmFlush();
        }
        if (window) {
            DestroyWindow(window);
        }
    }

private:
    HWND window{};
    bool shown{};
};
#endif

} // namespace

void MainWindow::InitializeGameLibrary() {
    game_list = new GameList(QtCommon::vfs, QtCommon::provider.get(), *play_time_manager,
                             *QtCommon::system, this);
    game_list_placeholder = new GameListPlaceholder(this);
    library_pages = new GameLibraryPages(*game_list, *game_list_placeholder, this);
    ui->horizontalLayout->addWidget(library_pages);
    connect(game_list, &GameList::ProfileRequested, this, [this] { OpenConfiguration(true); });
    connect(game_list, &GameList::ResumeGameRequested, this, &MainWindow::ResumeSuspendedGame);
    connect(game_list, &GameList::StopGameRequested, this, [this] { StopGame(true); });
}

void MainWindow::InitializeSpotlightPage() {
    auto* grid = new QAction(tr("Grid View"), this);
    auto* list = new QAction(tr("List View"), this);
    grid->setCheckable(true);
    grid->setChecked(true);
    list->setCheckable(true);
    auto* layouts = new QActionGroup(this);
    layouts->addAction(grid);
    layouts->addAction(list);
    connect(grid, &QAction::triggered, this, [this] {
        game_list->SetSpotlightLayout(Settings::GameListMode::GridView);
        CheckIconSize();
    });
    connect(list, &QAction::triggered, this, [this] {
        game_list->SetSpotlightLayout(Settings::GameListMode::TreeView);
        CheckIconSize();
    });
    if constexpr (Spotlight::HiddenMenuBar) {
        pin_library_menu = new QAction(
            QCoreApplication::translate("Spotlight::Launcher", "Show menu bar\tAlt"), this);
        pin_library_menu->setCheckable(true);
        pin_library_menu->setChecked(UISettings::values.show_menu_bar.GetValue());
        ui->menu_View->addAction(pin_library_menu);
        connect(pin_library_menu, &QAction::toggled, this, [this](bool pinned) {
            UISettings::values.show_menu_bar = pinned;
            temporary_menu = false;
            UpdateWindowChrome();
        });
    }
    launcher = new Spotlight::Launcher(game_list, *play_time_manager,
                                       {.load_file = ui->action_Load_File,
                                        .load_folder = ui->action_Load_Folder,
                                        .install = ui->action_Install_File_NAND,
                                        .settings = ui->action_Configure,
                                        .search = ui->action_Show_Filter_Bar,
                                        .grid = grid,
                                        .list = list,
                                        .artwork_size = ui->menuGame_Icon_Size,
                                        .views = ui->menu_Game_List_Mode,
                                        .tools = ui->menu_Tools,
                                        .multiplayer = ui->menu_Multiplayer,
                                        .help = ui->menu_Help,
                                        .pin_menu = pin_library_menu}, this);
    library_pages->AddSpotlight(*launcher);
    connect(launcher, &Spotlight::Launcher::RescanRequested, this, &MainWindow::OnGameListRefresh);
}

void MainWindow::SetGameLibraryVisible(bool visible) {
    library_pages->setVisible(visible);
    temporary_menu = false;
    UpdateGameRuntimeUi();
    if (visible) {
        library_pages->SetLibraryAvailable(game_list->IsHomeShelfVisible() || !game_list->IsEmpty());
    }
}

void MainWindow::InitializeControllerUiNavigation() {
    controller_ui_navigation =
        new ControllerUiNavigation(
            *QtCommon::system, this, [this]() -> QWidget* {
                if (game_list->isVisible() && game_list->isEnabled()) {
                    return game_list->NavigationTarget();
                }
                return game_list_placeholder->isVisible() ? game_list_placeholder->focusProxy()
                                                          : nullptr;
            },
            [this] { return game_list->ReturnFromCollection(); },
            [this] { return game_list->OpenSelectedGameMenu(); },
            [this] {
                if (library_pages->IsSpotlight() && !library_pages->isHidden() &&
                    !inline_fullscreen) {
                    temporary_menu = true;
                    UpdateWindowChrome();
                }
            });
}

void MainWindow::ConnectGameLibraryViewActions() {
    using Settings::GameListMode;

    auto* view_menu = ui->menu_View;
    auto* mode_menu = ui->menu_Game_List_Mode;
    view_menu->removeAction(mode_menu->menuAction());
    auto* first_view_action = view_menu->actions().front();
    view_menu->insertAction(first_view_action, mode_menu->menuAction());
    view_menu->insertSeparator(first_view_action);

    auto* spotlight = new QAction(tr("New Design"), mode_menu);
    auto* switch_exp = new QAction(QStringLiteral("Switch Exp"), mode_menu);
    auto* ps_exp = new QAction(QStringLiteral("PS Exp"), mode_menu);
    mode_menu->insertActions(ui->action_Grid_View, {switch_exp, ps_exp, spotlight});
    mode_menu->insertSeparator(ui->action_Grid_View);

    game_list_mode_actions = new QActionGroup(mode_menu);
    const std::array<std::pair<QAction*, GameListMode>, 6> modes{{
        {ui->action_Tree_View, GameListMode::TreeView},
        {switch_exp, GameListMode::HomeView},
        {ps_exp, GameListMode::ShowcaseView},
        {spotlight, GameListMode::SpotlightView},
        {ui->action_Grid_View, GameListMode::GridView},
        {ui->action_Carousel_View, GameListMode::CarouselView},
    }};
    for (const auto& [action, mode] : modes) {
        action->setCheckable(true);
        action->setData(static_cast<int>(mode));
        game_list_mode_actions->addAction(action);
    }
    for (auto* action : {ui->action_Tree_View, ui->action_Grid_View, ui->action_Carousel_View}) {
        addAction(action);
        render_window->addAction(action);
    }
    connect(game_list_mode_actions, &QActionGroup::triggered, this, [this](QAction* action) {
        SetGameListMode(static_cast<GameListMode>(action->data().toInt()));
    });
    UpdateGameLibraryViewIcons();

    game_size_actions = new QActionGroup(this);
    game_size_actions->setExclusive(true);

    for (size_t i = 0; i < default_game_icon_sizes.size(); i++) {
        const auto size = default_game_icon_sizes[i].first;
        QAction* action = ui->menuGame_Icon_Size->addAction(GetTranslatedGameIconSize(i));
        action->setCheckable(true);
        game_size_actions->addAction(action);

        connect(action, &QAction::triggered, this, [this, size](bool checked) {
            if (checked) {
                auto& setting = game_list->UsesTreeLayout() ? UISettings::values.game_icon_size
                                                           : UISettings::values.game_cover_size;
                setting.SetValue(size);
                CheckIconSize();

                game_list->UpdateIconSizes();
                game_list->RefreshGameDirectory();
            }
        });
    }

    CheckIconSize();

    ui->action_Show_Game_Name->setChecked(UISettings::values.show_game_name.GetValue());
    connect(ui->action_Show_Game_Name, &QAction::triggered, this, &MainWindow::ToggleShowGameName);
}

void MainWindow::SetGameListMode(Settings::GameListMode mode) {
    using Settings::GameListMode;

    const bool was_home = game_list->IsHomeShelfVisible();
    for (auto* action : game_list_mode_actions->actions()) {
        if (action->data().toInt() == static_cast<int>(mode)) {
            action->setChecked(true);
            break;
        }
    }
    const bool home = mode == GameListMode::HomeView || mode == GameListMode::ShowcaseView;

    UISettings::values.game_list_mode = mode;
    if (!launcher && mode == GameListMode::SpotlightView) {
        InitializeSpotlightPage();
    }
    ui->action_Show_Game_Name->setEnabled(!home && mode != GameListMode::TreeView);
    ui->menuGame_Icon_Size->setEnabled(!home);

    library_pages->UseSpotlight(mode == GameListMode::SpotlightView);
    game_list->ResetViewMode();
    if (!home) {
        CheckIconSize();
    }
    temporary_menu = false;
    UpdateWindowChrome();
    if (home && isVisible() && !game_list->ReturnFromCollection() && !was_home &&
        game_list->IsHomeShelfVisible()) {
        Lichii::UiFeedback::Play(Lichii::UiFeedback::Cue::HomeReturn);
    }
}

void MainWindow::UpdateGameLibraryViewIcons() {
    using Settings::GameListMode;

    if (!game_list_mode_actions) {
        return;
    }
    const auto icon = MenuIcon("gamepad");
    for (auto* action : game_list_mode_actions->actions()) {
        const auto mode = static_cast<GameListMode>(action->data().toInt());
        if (mode == GameListMode::HomeView || mode == GameListMode::ShowcaseView) {
#ifdef Q_OS_MACOS
            action->setIconVisibleInMenu(!icon.isNull());
#endif
            action->setIcon(icon);
        }
    }
}

void MainWindow::RetranslateGameLibraryViewActions() {
    if (pin_library_menu) {
        pin_library_menu->setText(
            QCoreApplication::translate("Spotlight::Launcher", "Show menu bar\tAlt"));
    }
    // After the new translator is in: renamed before it, the sizes stayed in English.
    for (auto* mode_action : game_list_mode_actions->actions()) {
        if (mode_action->data().toInt() == static_cast<int>(Settings::GameListMode::SpotlightView)) {
            mode_action->setText(tr("New Design"));
        }
    }
    QList<QAction*> actions = game_size_actions->actions();
    for (size_t i = 0; i < default_game_icon_sizes.size(); i++) {
        actions.at(i)->setText(GetTranslatedGameIconSize(i));
    }
}

void MainWindow::CheckIconSize() {
    const bool tree = game_list->UsesTreeLayout();
    auto& setting = tree ? UISettings::values.game_icon_size : UISettings::values.game_cover_size;

    // When in grid/carousel view mode, with text off
    // there is no point in having icons turned off
    const bool icons_required =
        !tree && !UISettings::values.show_game_name.GetValue();
    if (icons_required && setting.GetValue() == 0) {
        setting.SetValue(setting.GetDefault());
    }

    auto actions = game_size_actions->actions();
    for (size_t i = 0; i < default_game_icon_sizes.size(); i++) {
        if (setting.GetValue() == default_game_icon_sizes[i].first)
            actions.at(i)->setChecked(true);
    }

    // Update this if you add anything before None.
    actions.at(0)->setEnabled(!icons_required);
}

void MainWindow::ToggleShowGameName() {
    auto& setting = UISettings::values.show_game_name;
    const bool newValue = !setting.GetValue();
    ui->action_Show_Game_Name->setChecked(newValue);
    setting.SetValue(newValue);

    CheckIconSize();

    game_list->UpdateIconSizes();
    game_list->RefreshGameDirectory();
}

bool MainWindow::eventFilter(QObject* watched, QEvent* event) {
    if (HandleWindowMenuKey(watched, event)) {
        return true;
    }
    switch (event->type()) {
    case QEvent::Show: {
        auto* panel = qobject_cast<QWidget*>(watched);
        if (!panel || !panel->isWindow() || panel == this || panel == render_window ||
            panel == boot_preparation_dialog || panel->testAttribute(Qt::WA_ShowWithoutActivating)) {
            break;
        }
        const auto type = panel->windowType();
        if (type != Qt::Dialog && type != Qt::Sheet && type != Qt::Window && type != Qt::Tool) {
            break;
        }
        for (auto* owner = panel->parentWidget(); owner; owner = owner->parentWidget()) {
            if (owner == this) {
                if (game_list->IsHomeShelfVisible() || !home_dialogs.isEmpty()) {
                    home_dialogs.insert(panel);
                }
                break;
            }
        }
        break;
    }
    case QEvent::Hide:
        if (!event->spontaneous() && home_dialogs.remove(watched) && home_dialogs.isEmpty() &&
            !close_pending && !isMinimized() && game_list->IsHomeShelfVisible()) {
            Lichii::UiFeedback::Play(Lichii::UiFeedback::Cue::HomeReturn);
        }
        break;
    case QEvent::Destroy:
        home_dialogs.remove(watched);
        break;
    default:
        break;
    }
    return QMainWindow::eventFilter(watched, event);
}

// Keep the loaded game in memory while the library takes over the main window.
void MainWindow::PauseToGameLibrary() {
    const auto* modal = QApplication::activeModalWidget();
    if (close_pending || shutdown_game_in_progress || shutdown_dialog ||
        QApplication::applicationState() != Qt::ApplicationActive ||
        (modal && modal != boot_preparation_dialog) || QApplication::activePopupWidget()) {
        return;
    }

    if ((game_scene_transition->IsExpanding() || game_scene_transition->IsShrinking()) &&
        game_scene_transition->Reverse()) {
        return;
    }

    if (boot_in_progress && !emulation_running) {
        return_to_library_during_boot = true;
        if (boot_preparation_dialog) {
            boot_preparation_dialog->hide();
        }
        game_scene_transition->Reverse();
        return;
    }

    if (!emulation_running || game_suspended_to_library || pause_capture_pending ||
        QtCommon::system->IsShuttingDown() || !QtCommon::emu_thread) {
        return;
    }
    if (awaiting_first_game_frame || loading_screen->isVisible()) {
        ReturnToLibraryWhileLoading();
        return;
    }
    if (!render_window->isVisible() || !render_window->IsLoadingComplete() ||
        QApplication::activeWindow() != render_window->window()) {
        return;
    }

    constexpr u64 switch2_home_program_id = 0x0400000000001000ULL;
    const u64 program_id = QtCommon::system->GetApplicationProcessProgramID();
    if (Service::AM::IsAppletProgramId(program_id) || program_id == switch2_home_program_id ||
        current_game_path.isEmpty()) {
        return;
    }

    const auto& viewport = render_window->GetFramebufferLayout();
    auto& renderer = QtCommon::system->Renderer();
    if (!QtCommon::emu_thread->IsRunning() || renderer.IsScreenshotPending() ||
        viewport.width == 0 || viewport.height == 0) {
        FinishPauseToGameLibrary(program_id, {});
        return;
    }

    const QSize extent = QSize(viewport.width, viewport.height).scaled(640, 640, Qt::KeepAspectRatio);
    if (extent.isEmpty()) {
        FinishPauseToGameLibrary(program_id, {});
        return;
    }
    const auto layout = Layout::DefaultFrameLayout(extent.width(), extent.height());
    auto capture = std::make_shared<PausedFrameCapture>();
    capture->pixels = QImage(extent, QImage::Format_RGB32);
    if (capture->pixels.isNull()) {
        FinishPauseToGameLibrary(program_id, {});
        return;
    }

    pause_capture_pending = true;
    const QPointer<EmuThread> session(QtCommon::emu_thread.get());
    renderer.RequestScreenshot(
        capture->pixels.bits(),
        [capture](bool inverted) {
            using Status = PausedFrameCapture::Status;
            capture->status.store(inverted ? Status::Inverted : Status::Ready,
                                  std::memory_order_release);
        },
        layout);

    auto* wait = new QTimer(this);
    wait->setTimerType(Qt::PreciseTimer);
    QElapsedTimer elapsed;
    elapsed.start();
    connect(wait, &QTimer::timeout, this, [this, wait, elapsed, capture, session, program_id] {
        using Status = PausedFrameCapture::Status;
        const bool current_session = session && session.data() == QtCommon::emu_thread.get();
        const auto status = capture->status.load(std::memory_order_acquire);
        if (current_session && !close_pending && !shutdown_game_in_progress && !shutdown_dialog &&
            status == Status::Pending && elapsed.elapsed() < 96) {
            return;
        }

        wait->stop();
        wait->deleteLater();
        pause_capture_pending = false;
        if (!current_session) {
            return;
        }
        QPixmap frame;
        if (status == Status::Ready) {
            frame = QPixmap::fromImage(capture->pixels);
        } else if (status == Status::Inverted) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
            frame = QPixmap::fromImage(capture->pixels.flipped(Qt::Vertical));
#else
            frame = QPixmap::fromImage(capture->pixels.mirrored(false, true));
#endif
        }
        FinishPauseToGameLibrary(program_id, std::move(frame));
    });
    wait->start(12);
}

void MainWindow::FinishPauseToGameLibrary(u64 program_id, QPixmap frame) {
    if (!emulation_running || game_suspended_to_library || boot_in_progress || close_pending ||
        shutdown_game_in_progress || shutdown_dialog || !QtCommon::emu_thread ||
        QtCommon::system->IsShuttingDown() || !render_window->isVisible() ||
        QtCommon::system->GetApplicationProcessProgramID() != program_id ||
        QApplication::activeWindow() != render_window->window() ||
        QApplication::activeModalWidget() || QApplication::activePopupWidget()) {
        return;
    }

    ShowSuspendedGameLibrary(program_id, std::move(frame));
}

void MainWindow::ReturnToLibraryWhileLoading() {
    if (!emulation_running || game_suspended_to_library || close_pending ||
        shutdown_game_in_progress || shutdown_dialog || !QtCommon::emu_thread ||
        QtCommon::system->IsShuttingDown()) {
        return;
    }
    constexpr u64 switch2_home_program_id = 0x0400000000001000ULL;
    const u64 program_id = QtCommon::system->GetApplicationProcessProgramID();
    if (Service::AM::IsAppletProgramId(program_id) || program_id == switch2_home_program_id ||
        current_game_path.isEmpty()) {
        return;
    }

    ShowSuspendedGameLibrary(program_id, {}, true);
}

void MainWindow::ShowSuspendedGameLibrary(u64 program_id, QPixmap frame, bool use_loading_frame) {
    game_suspended_to_library = true;
    auto_paused = false;
    auto* surface = centralWidget();
    if (use_loading_frame) {
        frame = loading_screen->isVisible() ? loading_screen->grab()
                                            : loading_screen->TransitionFrame(surface->size());
    }
    const bool already_shrinking = game_scene_transition->IsShrinking();
    const bool held = !already_shrinking && game_scene_transition->HoldFrame(frame);
#ifdef _WIN32
    std::optional<NativeHandoffFrame> native_frame;
    if (held && render_window->isVisible()) {
        native_frame.emplace(*render_window, frame);
    }
#endif
    if (!awaiting_first_game_frame && QtCommon::emu_thread->IsRunning()) {
        OnPauseGame();
    }

    const bool single_window = ui->action_Single_Window_Mode->isChecked();
    const bool leave_fullscreen = ui->action_Fullscreen->isChecked() &&
                                  (render_window->isVisible() ||
                                   (single_window && loading_screen->isVisible()));
    auto* layout = surface->layout();
    const bool pause_layout = single_window && layout && layout->isEnabled();
    if (pause_layout) {
        // Prepare the library without resizing the outgoing native render window.
        layout->setEnabled(false);
    }
    game_list->SetSuspendedGame(current_game_path, program_id, awaiting_first_game_frame);
    game_list->setEnabled(true);
    SetGameLibraryVisible(true);
    OnGameListShowList(true);
    controller_ui_navigation->SetGameLibraryActiveWhilePaused(true);
    render_window->hide();
    loading_screen->hide();
    if (leave_fullscreen) {
        HideFullscreen(true);
    }
    OnTogglePerfOverlay();
    if (pause_layout) {
        layout->setEnabled(true);
        layout->invalidate();
    }
    if (layout) {
        layout->activate();
    }
    if (held) {
        game_scene_transition->RefreshHeldFrame();
    }
    if (QApplication::activeWindow() != this) {
        raise();
        activateWindow();
    }

    game_list->FocusSuspendedGame();
    if (game_list->IsHomeShelfVisible()) {
        Lichii::UiFeedback::Play(Lichii::UiFeedback::Cue::HomeReturn);
    }
    auto [cover, artwork] =
        game_list->TransitionArtworkForGame(current_game_path, program_id, *surface);
    suspended_transition_frame = std::move(frame);
    if (cover.isEmpty()) {
        const QRect area = surface->rect();
        const int side = std::min({128, area.width() / 3, area.height() / 3});
        cover = QRect(0, 0, side, side);
        cover.moveCenter(area.center());
    }
#ifdef _WIN32
    native_frame.reset();
#endif
    if (!already_shrinking) {
        game_scene_transition->Shrink(cover, suspended_transition_frame, std::move(artwork));
    }

    LOG_INFO(Frontend, "Paused game {:016X} and returned to the game library", program_id);
}

// Restore the render window and continue the existing emulation thread from its pause point.
void MainWindow::ResumeSuspendedGame() {
    if (!game_suspended_to_library || !emulation_running || !QtCommon::emu_thread ||
        boot_in_progress || game_scene_transition->IsExpanding() || close_pending ||
        shutdown_game_in_progress || shutdown_dialog ||
        QtCommon::system->IsShuttingDown()) {
        return;
    }

    Lichii::UiFeedback::Play(Lichii::UiFeedback::Cue::Resume);
    const auto program_id = QtCommon::system->GetApplicationProcessProgramID();
    auto [cover, artwork] =
        game_list->TransitionArtworkForGame(current_game_path, program_id, *centralWidget());
    const auto after_zoom = [this] {
        if (QApplication::activeModalWidget()) {
            game_scene_transition->Clear();
            return;
        }
        FinishResumeSuspendedGame();
    };
    if (game_scene_transition->IsShrinking() && game_scene_transition->Reverse(after_zoom)) {
        return;
    }
    if (!game_scene_transition->Expand(cover, std::move(artwork), after_zoom,
                                      suspended_transition_frame)) {
        FinishResumeSuspendedGame();
    }
}

void MainWindow::FinishResumeSuspendedGame() {
    if (!game_suspended_to_library || !emulation_running || !QtCommon::emu_thread ||
        close_pending || shutdown_game_in_progress || shutdown_dialog ||
        QtCommon::system->IsShuttingDown()) {
        game_scene_transition->Clear();
        return;
    }
    suspended_transition_frame = {};
    game_suspended_to_library = false;
    controller_ui_navigation->SetGameLibraryActiveWhilePaused(false);
    game_list->setEnabled(false);
    game_list->SetSuspendedGame();

    if (ui->action_Single_Window_Mode->isChecked()) {
        SetGameLibraryVisible(false);
    } else {
        OnGameListShowList(!game_list->IsEmpty());
    }

    if (awaiting_first_game_frame) {
        loading_screen->show();
        if (ui->action_Fullscreen->isChecked() && ui->action_Single_Window_Mode->isChecked()) {
            ShowFullscreen();
        }
        game_scene_transition->Release();
        if (!QtCommon::emu_thread->IsRunning()) {
            OnStartGame();
        }
        return;
    }

    game_scene_transition->Clear();
    render_window->show();
    if (ui->action_Fullscreen->isChecked()) {
        ShowFullscreen();
    }
    render_window->window()->raise();
    render_window->window()->activateWindow();
    render_window->setFocus();
    OnTogglePerfOverlay();
    OnStartGame();

    LOG_INFO(Frontend, "Resumed game from the game library");
}
