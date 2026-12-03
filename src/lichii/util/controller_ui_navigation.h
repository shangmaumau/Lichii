// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <functional>
#include <memory>
#include <QElapsedTimer>
#include <QObject>
#include <QPoint>
#include <QPointer>
#include <QTimer>
#include "lichii/util/interaction_feedback.h"

class ControllerNavigation;
class FocusHalo;
class QAction;
class QDialog;
class QMainWindow;
class QMenu;
class QSlider;
class QWidget;

namespace Core {
class System;
}

namespace Lichii {
class KeyboardController;
namespace UiFeedback {
class Audio;
}
}

class ControllerUiNavigation final : public QObject {
public:
    ControllerUiNavigation(Core::System& system, QMainWindow* window,
                           std::function<QWidget*()> default_focus,
                           std::function<bool()> navigate_back,
                           std::function<bool()> open_game_menu,
                           std::function<void()> reveal_menu_bar);
    ~ControllerUiNavigation() override;

    void Stop();
    void SetGameLibraryActiveWhilePaused(bool active);
    static void SetInputCapture(QWidget* widget, bool capturing);

private:
    enum class MenuFocus { None, Bar, Preview, Items };

    bool eventFilter(QObject* watched, QEvent* event) override;
    QWidget* ActiveWindow() const;
    void Dispatch(Qt::Key key, bool repeated);
    void SetHeldNavigation(Qt::Key direction, Qt::Key shoulder, bool backspace);
    bool IsTopMenuPopup(const QWidget* popup) const;
    bool NavigateMainMenu(Qt::Key key, QWidget* window, QWidget* popup, bool repeated);
    void FocusMenuBar(int step = 0, bool repeated = false);
    void ShowMenu(MenuFocus focus);
    void LeaveMenu();
    void UpdateOutlinedMenus(QMenu* popup);
    void UpdateFocusHalo();

    Core::System& system;
    QMainWindow* main_window;
    std::function<QWidget*()> default_focus;
    std::function<bool()> navigate_back;
    std::function<bool()> open_game_menu;
    std::function<void()> reveal_menu_bar;
    std::unique_ptr<Lichii::UiFeedback::Audio> feedback_audio;
    ControllerNavigation* controller;
    Lichii::KeyboardController* keyboard;
    MenuFocus menu_focus = MenuFocus::None;
    QPointer<QAction> menu_action;
    QPointer<QMenu> top_menu;
    QPointer<QAction> opening_dialog_from;
    QPointer<QAction> opening_dialog_item;
    QPointer<QDialog> menu_dialog;
    QPointer<QAction> dialog_origin;
    QPointer<QAction> dialog_item;
    QPointer<FocusHalo> halo;
    QPointer<QSlider> editing_slider;
    QPointer<QWidget> controller_tab_window;
    QList<QPointer<QMenu>> outlined_menus;
    QTimer focus_update;
    QTimer repeat;
    QElapsedTimer held_duration;
    Lichii::UiFeedback::NavigationBoundary navigation_boundary;
    QPointer<QWidget> repeat_window;
    QPointer<QWidget> repeat_target;
    Qt::Key held_key = Qt::Key_unknown;
    bool repeat_keyboard = false;
    QPoint controller_mouse_position;
    bool stopped = false;
    bool game_library_active_while_paused = false;
    bool controller_active = false;
};
