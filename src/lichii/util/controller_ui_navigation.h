// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <QModelIndex>
#include <QObject>
#include <QPoint>
#include <QPointer>
#include <QRect>
#include <QTimer>
#include "lichii/util/interaction_feedback.h"

class ControllerNavigation;
class FocusHalo;
class QAbstractButton;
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
    void DismissMainMenu();
    void SetGameLibraryActiveWhilePaused(bool active);
    static void SetInputCapture(QWidget* widget, bool capturing);

private:
    enum class MenuFocus { None, Bar, Preview, Items };

    bool eventFilter(QObject* watched, QEvent* event) override;
    void FollowPointer(QWidget* widget, QPoint global, bool discrete);
    void SetControllerMode(bool active);
    void UpdatePointerCursor();
    QWidget* FrontWindow() const;
    QWidget* ActiveWindow() const;
    void Dispatch(Qt::Key key, bool repeated);
    void SetHeldNavigation(Qt::Key direction, Qt::Key shoulder, bool backspace, bool confirm);
    bool UsesFastDirectionalRepeat() const;
    bool IsTopMenuPopup(const QWidget* popup) const;
    bool NavigateMainMenu(Qt::Key key, QWidget* window, QWidget* popup, bool repeated);
    void FocusMenuBar(int step = 0, bool repeated = false, const QWidget* below = nullptr);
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
    QPointer<QWidget> halo_occluder;
    QPointer<QWidget> halo_anchor;
    QRect halo_area;
    qreal halo_radius = 0;
    QPersistentModelIndex halo_item;
    bool halo_tracks_item = false;
    bool halo_tracks_control = false;
    int halo_sort_section = -1;
    QPointer<QSlider> editing_slider;
    QPointer<QAbstractButton> held_step_button;
    QList<QPointer<QMenu>> outlined_menus;
    QTimer focus_update;
    QTimer repeat;
    QTimer cursor_restore;
    Lichii::UiFeedback::NavigationBoundary navigation_boundary;
    QPointer<QWidget> repeat_window;
    QPointer<QWidget> repeat_target;
    Qt::Key held_key = Qt::Key_unknown;
    bool repeat_keyboard = false;
    QPoint controller_mouse_position;
    std::optional<QPoint> last_pointer_position;
    QPointer<QWidget> last_pointer_window;
    QPointer<QWidget> revealed_focus;
    QPoint reveal_pointer_position;
    bool stopped = false;
    bool game_library_active_while_paused = false;
    bool controller_active = false;
    bool owns_blank_cursor = false;
};
