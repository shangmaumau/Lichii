// SPDX-FileCopyrightText: Copyright 2026 Lichii contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QActionGroup>
#include <QKeySequence>
#include <QMenu>
#include <QVBoxLayout>

#include "core/core.h"
#include "core/loader/loader.h"
#include "frontend_common/play_time_manager.h"
#include <QPushButton>
#include <QStatusBar>
#include "lichii/bootmanager.h"
#include "lichii/loading_screen.h"
#include "lichii/main_window.h"
#include "lichii/pc_trial.h"
#include "lichii/spotlight/ingame_bar.h"
#include "lichii/spotlight/ingame_menu.h"
#include "lichii/spotlight/menu.h"
#include "lichii/spotlight/top_bar.h"
#include "qt_common/config/shared_translation.h"
#include "qt_common/qt_common.h"
#include "qt_common/render/emu_thread.h"
#include "qt_common/util/game.h"
#include "ui_main.h"

void MainWindow::InitializeGameRuntimeUi() {
    running_title_bar = new Spotlight::RunningTitleBar(centralWidget());
    static_cast<QVBoxLayout*>(centralWidget()->layout())->insertWidget(0, running_title_bar);
    ingame_bar = new Spotlight::InGameBar(centralWidget());
    centralWidget()->layout()->addWidget(ingame_bar);
    ingame_bar->hide();
    connect(ingame_bar, &Spotlight::InGameBar::ExpandRequested, this, [this] {
        ui->action_Show_Status_Bar->setChecked(true);
        UpdateGameRuntimeUi();
    });

    ingame_menu_action =
        ui->menu_Emulation->addAction(tr("In-game Menu"), this, &MainWindow::ToggleInGameMenu);
    ingame_menu_action->setShortcut(QKeySequence(QStringLiteral("Ctrl+G")));
    ingame_menu_action->setShortcutContext(Qt::ApplicationShortcut);
    ingame_menu_action->setEnabled(false);
    addAction(ingame_menu_action);

    auto* graphics = new Spotlight::Menu(this);
    auto* audio = new Spotlight::Menu(this);
    auto* session = new Spotlight::Menu(this);
    auto* view = new Spotlight::Menu(this);
    const auto add_choices = [this](QMenu* menu, const auto& labels, auto& setting, auto update) {
        auto* group = new QActionGroup(menu);
        for (const auto& [value, label] : labels) {
            auto* action = menu->addAction(ConfigurationShared::TranslateMapText(translator, label));
            action->setCheckable(true);
            group->addAction(action);
            connect(menu, &QMenu::aboutToShow, action,
                    [action, &setting, value] { action->setChecked(setting.GetValue() == value); });
            connect(action, &QAction::triggered, this, [update, &setting, value] {
                setting.SetValue(value);
                update();
            });
        }
    };
    auto* renderer = graphics->addMenu(tr("Renderer"));
    renderer->addAction(renderer_status_button->text(), renderer_status_button, &QPushButton::click)
        ->setEnabled(false);
    auto* filter = graphics->addMenu(tr("Scaling filter"));
    add_choices(filter, ConfigurationShared::scaling_filter_texts_map, Settings::values.scaling_filter,
                [this] { UpdateFilterText(); });
    auto* accuracy = graphics->addMenu(tr("GPU accuracy"));
    add_choices(accuracy, ConfigurationShared::gpu_accuracy_texts_map, Settings::values.gpu_accuracy,
                [this] { UpdateGPUAccuracyButton(); });
    auto* antialiasing = graphics->addMenu(tr("Anti-aliasing"));
    add_choices(antialiasing, ConfigurationShared::anti_aliasing_texts_map,
                Settings::values.anti_aliasing, [this] { UpdateAAText(); });
    auto* frame_gen = graphics->addMenu(tr("Frame generation"));
    auto* frame_gen_action = frame_gen->addAction(tr("Enable frame generation"), this, [this] {
        frame_gen_status_button->click();
        UpdateFrameGenButton();
    });
    frame_gen_action->setCheckable(true);
    connect(frame_gen, &QMenu::aboutToShow, frame_gen_action, [frame_gen_action] {
        frame_gen_action->setChecked(Settings::values.frame_gen.GetValue());
    });
    QMenu* effects = nullptr;
#ifdef HAS_RESHADE
    effects = graphics->addMenu(tr("Post-processing"));
    effects->addAction(ui->action_Post_Processing_Shaders);
#endif
    session->addActions({ui->action_Pause, ui->action_Restart, ui->action_Stop, ingame_menu_action});
    auto* speed = session->addMenu(tr("Speed"));
    const auto add_speed = [this, speed](const QString& title, auto toggle) {
        auto* action = speed->addAction(title, this, [this, toggle] {
            if (!Settings::OnlineSpeedLocked() && !PcTrial::SettingsLocked()) {
                RememberSpeedLimitBeforeHotkey();
                toggle();
                SetFPSSuffix();
            }
        });
        connect(speed, &QMenu::aboutToShow, action, [action] {
            action->setEnabled(!Settings::OnlineSpeedLocked() && !PcTrial::SettingsLocked());
        });
        return action;
    };
    add_speed(tr("Standard"), Settings::ToggleStandardMode);
    auto* turbo = add_speed(tr("Turbo"), Settings::ToggleTurboMode);
    add_speed(tr("Slow"), Settings::ToggleSlowMode);
    auto* decrease = audio->addAction(tr("Volume down"), this, &MainWindow::OnDecreaseVolume);
    auto* increase = audio->addAction(tr("Volume up"), this, &MainWindow::OnIncreaseVolume);
    auto* mute = audio->addAction(tr("Mute"), this, &MainWindow::OnMute);
    auto* reset = audio->addAction(tr("Reset Volume"), this, [this] {
        Settings::values.volume.SetValue(Settings::values.volume.GetDefault());
        UpdateVolumeUI();
    });
    for (auto* menu : {renderer, filter, accuracy, antialiasing, frame_gen, effects, speed,
                       static_cast<QMenu*>(audio)}) {
        if (menu) {
            PcTrial::LockSettingsMenu(*menu);
        }
    }
    auto* rescan = view->addAction(tr("Rescan library"), this, &MainWindow::OnGameListRefresh);
    view->addActions({ui->action_Show_Performance_Overlay, ui->action_Show_Status_Bar,
                      ui->action_Fullscreen});
    running_title_bar->AddMenu(tr("Emulation"), session);
    running_title_bar->AddMenu(tr("Graphics"), graphics);
    running_title_bar->AddMenu(tr("Audio"), audio);
    running_title_bar->AddMenu(tr("View"), view);

    const Spotlight::InGameControls controls{
        .renderer = renderer,
        .filter = filter,
        .frame_gen = frame_gen,
        .accuracy = accuracy,
        .anti_aliasing = antialiasing,
        .effects = effects,
        .settings = ui->action_Configure_Current_Game,
        .decrease_volume = decrease,
        .increase_volume = increase,
        .mute = mute,
        .reset_volume = reset,
        .audio = audio,
        .speed = speed,
        .session = session,
        .rescan = rescan,
        .performance_overlay = ui->action_Show_Performance_Overlay,
    };
    ingame_menu = new Spotlight::InGameMenu(
        {.pause = ui->action_Pause,
         .restart = ui->action_Restart,
         .stop = ui->action_Stop,
         .capture = ui->action_Capture_Screenshot,
         .fullscreen = ui->action_Fullscreen,
         .frame_gen = frame_gen_action,
         .turbo = turbo,
         .effects = effects ? effects->menuAction() : nullptr,
         .controls = controls},
        this);
    connect(ingame_menu, &Spotlight::InGameMenu::DockedChanged, this, [this](bool docked) {
        if (docked != Settings::IsDockedMode()) {
            OnToggleDockedMode();
        }
    });
    connect(ingame_menu, &Spotlight::InGameMenu::VolumeChanged, this, [this](int volume) {
        if (PcTrial::SettingsLocked()) {
            return;
        }
        Settings::values.audio_muted = false;
        Settings::values.volume.SetValue(static_cast<u8>(volume));
        UpdateVolumeUI();
    });
    UpdateGameRuntimeUi();
}

void MainWindow::UpdateGameRuntimeUi() {
    const bool running = emulation_running && !game_suspended_to_library &&
                         render_window && render_window->isVisible() && !loading_screen->isVisible();
    const bool fullscreen = inline_fullscreen || isFullScreen() ||
                            (render_window && render_window->isFullScreen());
    const bool embedded = running && ui->action_Single_Window_Mode->isChecked() && !fullscreen;
    if (ingame_menu_action) {
        ingame_menu_action->setEnabled(running);
    }
    if (ingame_bar) {
        ingame_bar->setVisible(embedded);
        ingame_bar->SetCollapsed(!ui->action_Show_Status_Bar->isChecked());
    }
    if (running_title_bar) {
        if (embedded) {
            running_title_bar->SetGameTitle(current_game_title);
        }
        running_title_bar->setVisible(Spotlight::HiddenMenuBar && embedded);
    }
    UpdateWindowChrome();
    statusBar()->setVisible(!embedded && !fullscreen && ui->action_Show_Status_Bar->isChecked());
    if (!running && ingame_menu) {
        ingame_menu->hide();
    }
}

void MainWindow::ToggleInGameMenu() {
    if (ingame_menu->isVisible()) {
        ingame_menu->hide();
        return;
    }
    if (!emulation_running || !QtCommon::system->IsPoweredOn() ||
        QtCommon::system->IsShuttingDown() || !render_window->isVisible()) {
        return;
    }
    const auto program = QtCommon::system->GetApplicationProcessProgramID();
    auto bytes = QtCommon::Game::ReadCustomArtwork(program);
    if (bytes.empty()) {
        QtCommon::system->GetAppLoader().ReadIcon(bytes);
    }
    QPixmap cover;
    if (!bytes.empty()) {
        cover.loadFromData(bytes.data(), static_cast<uint>(bytes.size()));
    }
    const auto& settings = Settings::values;
    const auto label = [this](const auto& labels, auto value) {
        const auto it = labels.find(value);
        return it == labels.end() ? QString{} :
                                    ConfigurationShared::TranslateMapText(translator, it->second);
    };
    ingame_menu->SetSummary(
        {.renderer = renderer_status_button->text(),
         .resolution = tr("%1×").arg(settings.resolution_info.up_factor),
         .filter = label(ConfigurationShared::scaling_filter_texts_map, settings.scaling_filter.GetValue()),
         .frame_gen = settings.frame_gen.GetValue() ? tr("On") : tr("Off"),
         .accuracy = label(ConfigurationShared::gpu_accuracy_texts_map, settings.gpu_accuracy.GetValue()),
         .anti_aliasing = label(ConfigurationShared::anti_aliasing_texts_map, settings.anti_aliasing.GetValue()),
         .effects = settings.post_shader_enabled.GetValue() ? tr("On") : tr("Off")});
    ingame_menu->SetConsoleMode(Settings::IsDockedMode());
    ingame_menu->SetVolume(settings.volume.GetValue(), settings.audio_muted.GetValue());
    const auto minutes = play_time_manager->GetPlayTime(program) / 60;
    const QString played = minutes >= 60 ? tr("%1h %2m played").arg(minutes / 60).arg(minutes % 60)
                                         : tr("%1m played").arg(minutes);
    ingame_menu->Open(render_window, ingame_menu_action->shortcut(), cover, current_game_title,
                      played, QtCommon::emu_thread && !QtCommon::emu_thread->IsRunning());
}
