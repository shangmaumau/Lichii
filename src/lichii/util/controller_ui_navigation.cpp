// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <utility>
#include <QAbstractButton>
#include <QAbstractItemView>
#include <QAbstractSpinBox>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QCursor>
#include <QDialog>
#include <QGroupBox>
#include <QHeaderView>
#include <QHoverEvent>
#include <QKeySequenceEdit>
#include <QLayout>
#include <QLineEdit>
#include <QMainWindow>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPushButton>
#include <QRadioButton>
#include <QScopedValueRollback>
#include <QScrollArea>
#include <QScrollBar>
#include <QStyle>
#include <QStatusBar>
#include <QSlider>
#include <QTabBar>
#include <QTextEdit>
#include <QPlainTextEdit>
#include <QTreeView>
#include <QToolTip>

#include "common/scope_exit.h"
#include "common/settings.h"
#include "core/core.h"
#include "lichii/configuration/configure_dialog.h"
#include "lichii/configuration/configure_per_game.h"
#include "lichii/configuration/system/profile_avatar_dialog.h"
#include "lichii/game/game_grid.h"
#include "lichii/game/game_home.h"
#include "lichii/game/game_list.h"
#include "lichii/game/game_tree.h"
#include "lichii/multiplayer/lobby_room_view.h"
#include "lichii/util/controller_focus.h"
#include "lichii/util/controller_navigation.h"
#include "lichii/util/controller_ui_navigation.h"
#include "lichii/spotlight/launcher.h"
#include "lichii/spotlight/menu.h"
#include "lichii/spotlight/settings_page.h"
#include "lichii/spotlight/theme.h"
#include "lichii/spotlight/widgets.h"
#include "lichii/util/focus_halo.h"
#include "lichii/util/keyboard_controller.h"
#include "lichii/util/pointer_feedback.h"
#include "lichii/util/tab_bar_underline.h"
#include "lichii/util/interaction_feedback_audio.h"
#include "lichii/util/input_repeat.h"
#include "qt_common/abstract/file_browser.h"

namespace {

constexpr auto InputCaptureProperty = "lichiiControllerInputCapture";
namespace Feedback = Lichii::UiFeedback;
using Feedback::Cue;
namespace Focus = Lichii::ControllerFocus;
using Focus::SendKey;

struct NavigationFocus {
    explicit NavigationFocus(QWidget* widget = nullptr, QAction* menu_action = nullptr)
        : state(widget), action(menu_action) {
        if (const auto* segments = qobject_cast<Spotlight::SegmentedControl*>(widget)) {
            segment = segments->CurrentIndex();
        }
    }

    Focus::NavigationState state;
    QPointer<QAction> action{};
    int segment = -1;

    bool operator==(const NavigationFocus&) const = default;
};

void ObserveFeedbackControl(QWidget* widget) {
    if (!widget || widget->property("lichiiFeedbackObserved").toBool()) {
        return;
    }
    if (auto* check = qobject_cast<QCheckBox*>(widget)) {
        QObject::connect(check, &QCheckBox::clicked, check, [check](bool checked) {
            if (!check->property("spotlightBound").toBool()) {
                Feedback::Play(checked ? Cue::ToggleOn : Cue::ToggleOff);
            }
        });
    } else if (auto* group = qobject_cast<QGroupBox*>(widget)) {
        QObject::connect(group, &QGroupBox::clicked, group, [](bool checked) {
            Feedback::Play(checked ? Cue::ToggleOn : Cue::ToggleOff);
        });
    } else if (auto* radio = qobject_cast<QRadioButton*>(widget)) {
        QObject::connect(radio, &QRadioButton::pressed, radio, [radio] {
            radio->setProperty("lichiiRadioWasChecked", radio->isChecked());
        });
        QObject::connect(radio, &QRadioButton::clicked, radio, [radio](bool checked) {
            if (checked && !radio->property("lichiiRadioWasChecked").toBool()) {
                Feedback::Play(Cue::RadioSelect);
            }
        });
    } else if (auto* slider = qobject_cast<QSlider*>(widget)) {
        QObject::connect(slider, &QSlider::actionTriggered, slider, [slider] {
            if (slider->sliderPosition() != slider->value()) {
                Feedback::Play(Cue::SliderTick);
            }
        });
        QObject::connect(slider, &QSlider::sliderReleased, slider,
                         [] { Feedback::Play(Cue::SliderRelease); });
    } else if (auto* tabs = qobject_cast<QTabBar*>(widget)) {
        QObject::connect(tabs, &QTabBar::tabBarClicked, tabs, [tabs](int index) {
            if (index >= 0 && index != tabs->currentIndex() && tabs->isTabEnabled(index)) {
                Feedback::Play(Cue::Tab);
            }
        });
    } else {
        return;
    }
    widget->setProperty("lichiiFeedbackObserved", true);
}

bool IsDirection(Qt::Key key) {
    return key == Qt::Key_Left || key == Qt::Key_Right || key == Qt::Key_Up || key == Qt::Key_Down;
}

bool IsTriggerShoulder(Qt::Key key) {
    return key == Qt::Key_PageUp || key == Qt::Key_PageDown;
}

bool IsBumper(Qt::Key key) {
    return key == Qt::Key_Backtab || key == Qt::Key_Tab;
}

bool IsShoulder(Qt::Key key) {
    return IsBumper(key) || IsTriggerShoulder(key);
}

Spotlight::SettingsPage* ActiveSettingsPage(QWidget* window, QWidget* main_window,
                                           const QWidget* popup) {
    if (!window || window == main_window || popup) {
        return nullptr;
    }
    for (auto* page : window->findChildren<Spotlight::SettingsPage*>()) {
        if (page->window() == window && page->isVisible() && page->isEnabled()) {
            return page;
        }
    }
    return nullptr;
}

QAction* MenuBarActionAt(QMenuBar& bar, QPoint global) {
    if (!bar.isVisible()) {
        return nullptr;
    }
    auto* action = bar.actionAt(bar.mapFromGlobal(global));
    return action && action->isEnabled() && action->isVisible() && action->menu() ? action : nullptr;
}

void OpenContextMenu(QWidget* widget, bool require_selection = false) {
    auto* target = widget;
    QPoint at = widget->rect().center();
    if (auto* view = qobject_cast<QAbstractItemView*>(widget)) {
        target = view->viewport();
        const auto index = view->currentIndex();
        if (index.isValid()) {
            auto row = view->visualRect(index).intersected(target->rect());
            if (row.isEmpty()) {
                view->scrollTo(index);
                row = view->visualRect(index).intersected(target->rect());
            }
            if (row.isEmpty()) {
                return;
            }
            at = row.center();
        } else if (require_selection) {
            return;
        } else {
            at = target->rect().center();
        }
    }
    QContextMenuEvent event(QContextMenuEvent::Keyboard, at, target->mapToGlobal(at));
    QApplication::sendEvent(target, &event);
}

void SelectInitialAction(QMenu* menu) {
    if (menu && !menu->activeAction()) {
        if (auto* choice = Spotlight::SelectedMenuChoice(*menu)) {
            menu->setActiveAction(choice);
            return;
        }
        // QMenu::setActiveAction opens the action's submenu. Keyboard movement only highlights it.
        SendKey(menu, Qt::Key_Down);
    }
}

} // namespace

ControllerUiNavigation::ControllerUiNavigation(Core::System& system_, QMainWindow* window,
                                               std::function<QWidget*()> default_focus_,
                                               std::function<bool()> navigate_back_,
                                               std::function<bool()> open_game_menu_,
                                               std::function<void()> reveal_menu_bar_)
    : QObject(window), system(system_), main_window(window), default_focus(std::move(default_focus_)),
      navigate_back(std::move(navigate_back_)), open_game_menu(std::move(open_game_menu_)),
      reveal_menu_bar(std::move(reveal_menu_bar_)),
      feedback_audio(std::make_unique<Feedback::Audio>()),
      controller(new ControllerNavigation(system.HIDCore(), this)),
      keyboard(new Lichii::KeyboardController(this, [] {
          return Settings::values.language_index.GetValue();
      })) {
    connect(controller, &ControllerNavigation::TriggerKeyboardEvent, this,
            [this](Qt::Key key) { Dispatch(key, false); }, Qt::QueuedConnection);
    connect(controller, &ControllerNavigation::HeldNavigationChanged, this,
            &ControllerUiNavigation::SetHeldNavigation, Qt::QueuedConnection);
    qApp->installEventFilter(this);
    if (auto* app = qobject_cast<Feedback::PointerFeedbackApplication*>(qApp)) {
        connect(app, &Feedback::PointerFeedbackApplication::MenuBarPointerActivity, this,
                [this](QMenuBar* bar, QPoint global, bool clicked) {
                    if (clicked || !controller_active || global != controller_mouse_position) {
                        FollowPointer(bar, global, clicked);
                    }
                });
    }
    focus_update.setSingleShot(true);
    connect(&focus_update, &QTimer::timeout, this, &ControllerUiNavigation::UpdateFocusHalo);
    cursor_restore.setInterval(50);
    connect(&cursor_restore, &QTimer::timeout, this, &ControllerUiNavigation::UpdatePointerCursor);
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget*, QWidget* current) {
        if (editing_slider && editing_slider.data() != current) {
            editing_slider.clear();
        }
        if (held_step_button && held_step_button.data() != current) {
            held_step_button.clear();
        }
        focus_update.start();
    });
    connect(qApp, &QApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
        if (state != Qt::ApplicationActive) {
            SetControllerMode(false);
        }
        focus_update.start();
    });
    repeat.setTimerType(Qt::PreciseTimer);
    connect(&repeat, &QTimer::timeout, this, [this] {
        auto* popup = QApplication::activePopupWidget();
        auto* target = popup && !IsTopMenuPopup(popup) ? popup : repeat_window.data();
        if (!repeat_window || !repeat_target || ActiveWindow() != repeat_window ||
            target != repeat_target || keyboard->IsOpenFor(repeat_window) != repeat_keyboard ||
            (held_key == Qt::Key_Enter &&
             (!held_step_button || !Focus::IsControl(*held_step_button)))) {
            repeat.stop();
            return;
        }
        const int interval = UsesFastDirectionalRepeat() ? Lichii::UiRepeat::GameListIntervalMs
                                                         : Lichii::UiRepeat::IntervalMs;
        if (repeat.interval() != interval) {
            repeat.setInterval(interval);
        }
        Dispatch(held_key, true);
    });
}

ControllerUiNavigation::~ControllerUiNavigation() {
    Stop();
}

void ControllerUiNavigation::Stop() {
    stopped = true;
    SetControllerMode(false);
    repeat.stop();
    focus_update.stop();
    keyboard->Dismiss();
    UpdateOutlinedMenus(nullptr);
    if (halo) {
        halo->hide();
    }
    feedback_audio.reset();
    controller->UnloadController();
}

void ControllerUiNavigation::DismissMainMenu() {
    opening_dialog_from.clear();
    opening_dialog_item.clear();
    auto* bar = main_window->menuBar();
    if (menu_focus == MenuFocus::None && !bar->activeAction() &&
        QApplication::focusWidget() != bar) {
        return;
    }
    if (auto* action = bar->activeAction(); action && action->menu()) {
        action->menu()->close();
    }
    LeaveMenu();
    bar->setActiveAction(nullptr);
}

void ControllerUiNavigation::UpdatePointerCursor() {
    if (controller_active) {
        cursor_restore.stop();
        if (!owns_blank_cursor) {
            QApplication::setOverrideCursor(Qt::BlankCursor);
            owns_blank_cursor = true;
        }
    } else if (owns_blank_cursor) {
        const auto* cursor = QApplication::overrideCursor();
        if (cursor && cursor->shape() != Qt::BlankCursor) {
            // A nested operation owns the cursor at the top of Qt's stack.
            if (!cursor_restore.isActive()) {
                cursor_restore.start();
            }
            return;
        }
        if (cursor) {
            QApplication::restoreOverrideCursor();
        }
        owns_blank_cursor = false;
        cursor_restore.stop();
    }
}

void ControllerUiNavigation::SetControllerMode(bool active) {
    if (controller_active == active) {
        return;
    }
    controller_active = active;
    if (active) {
        controller_mouse_position = QCursor::pos();
    }
    qApp->setProperty(Focus::ControllerInputProperty, active);
    UpdatePointerCursor();
    if (active) {
        QToolTip::hideText();
    } else {
        editing_slider.clear();
        held_step_button.clear();
        menu_focus = MenuFocus::None;
        repeat.stop();
        held_key = Qt::Key_unknown;
        UpdateOutlinedMenus(nullptr);
    }
    for (auto* window : QApplication::topLevelWidgets()) {
        window->setProperty(Focus::ControllerInputProperty, active);
    }
    QList<QPointer<QWidget>> visible;
    for (auto* widget : QApplication::allWidgets()) {
        if (widget->isVisible()) {
            visible.append(widget);
        }
    }
    for (const auto& widget : visible) {
        if (widget && active && widget->underMouse()) {
            widget->setAttribute(Qt::WA_UnderMouse, false);
            QEvent leave(QEvent::Leave);
            QApplication::sendEvent(widget, &leave);
            if (widget && widget->testAttribute(Qt::WA_Hover)) {
                const auto global = QPointF(controller_mouse_position);
                QHoverEvent hover(QEvent::HoverLeave, {}, global, widget->mapFromGlobal(global));
                QApplication::sendEvent(widget, &hover);
            }
        }
        if (widget) {
            widget->update();
        }
    }
    focus_update.start();
}

void ControllerUiNavigation::SetGameLibraryActiveWhilePaused(bool active) {
    game_library_active_while_paused = active;
    if (!active) {
        repeat.stop();
    }
    focus_update.start();
}

void ControllerUiNavigation::SetInputCapture(QWidget* widget, bool capturing) {
    widget->window()->setProperty(InputCaptureProperty, capturing);
}

QWidget* ControllerUiNavigation::FrontWindow() const {
    if (stopped || QApplication::applicationState() != Qt::ApplicationActive) {
        return nullptr;
    }
    auto* popup = QApplication::activePopupWidget();
    const auto* bar = Focus::MenuBarForPopup(popup);
    auto* window = Focus::ResolveWindow(bar ? bar->window() : QApplication::activeWindow(),
                                       QApplication::activeModalWidget(), bar ? nullptr : popup);
    if (!window || !window->isVisible() || !window->isEnabled() ||
        window->property(InputCaptureProperty).toBool()) {
        return nullptr;
    }
    const bool library_active = game_library_active_while_paused && window == main_window;
    if (system.IsPoweredOn() && !library_active && !qobject_cast<QDialog*>(window)) {
        return nullptr;
    }
    return window;
}

QWidget* ControllerUiNavigation::ActiveWindow() const {
    return Settings::values.controller_navigation && !QWidget::keyboardGrabber() ? FrontWindow()
                                                                                 : nullptr;
}

void ControllerUiNavigation::SetHeldNavigation(Qt::Key direction, Qt::Key shoulder,
                                               bool backspace, bool confirm) {
    if (!confirm) {
        held_step_button.clear();
    }
    auto* window = ActiveWindow();
    auto* popup = QApplication::activePopupWidget();
    const bool main_menu = window == main_window && menu_focus != MenuFocus::None &&
                           (IsTopMenuPopup(popup) ||
                            (!popup && QApplication::focusWidget() == main_window->menuBar()));
    auto* target = popup && !main_menu ? popup : window;
    const bool keyboard_open = !popup && keyboard->IsOpenFor(window);
    const auto* settings_page = ActiveSettingsPage(window, main_window, popup);
    const bool settings_binding =
        settings_page && settings_page->HasShoulderTabRow(QApplication::focusWidget(),
                                                         IsTriggerShoulder(shoulder));
    const auto* launcher = !popup && !main_menu && window == main_window && IsBumper(shoulder)
                               ? main_window->findChild<Spotlight::Launcher*>()
                               : nullptr;
    const bool repeat_shoulder =
        IsShoulder(shoulder) &&
        (keyboard_open ||
         (direction == Qt::Key_unknown &&
          (settings_binding || (launcher && launcher->HasControllerPlatformFilter()))));
    auto key = repeat_shoulder ? shoulder : direction;
    if (keyboard_open && backspace) {
        key = Qt::Key_Backspace;
    } else if (!keyboard_open && !popup && confirm && held_step_button) {
        key = Qt::Key_Enter;
    }
    if (key == held_key && window == repeat_window && target == repeat_target &&
        keyboard_open == repeat_keyboard) {
        return;
    }
    held_key = key;
    repeat.stop();
    repeat_window = window;
    repeat_target = target;
    repeat_keyboard = keyboard_open;
    if (controller_active && window && key != Qt::Key_unknown) {
        repeat.start(UsesFastDirectionalRepeat() ? Lichii::UiRepeat::GameListDelayMs
                                                 : Lichii::UiRepeat::DelayMs);
    }
}

bool ControllerUiNavigation::UsesFastDirectionalRepeat() const {
    if (!IsDirection(held_key) || repeat_window != main_window || repeat_keyboard ||
        QApplication::activePopupWidget()) {
        return false;
    }
    const auto* focus = QApplication::focusWidget();
    for (auto* widget = focus; widget; widget = widget->parentWidget()) {
        if (const auto* list = qobject_cast<const GameList*>(widget)) {
            return list->UsesFastDirectionalRepeat(*focus);
        }
    }
    return false;
}

bool ControllerUiNavigation::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::Show) {
        auto* shown = qobject_cast<QWidget*>(watched);
        ObserveFeedbackControl(shown);
        if (shown && shown->property(FocusHalo::OccludesProperty).toBool()) {
            halo_occluder = shown;
            if (halo && halo->window() == shown->window()) {
                halo->hide();
            }
        }
        if (qobject_cast<QMenu*>(watched) &&
            (watched != top_menu || menu_focus == MenuFocus::None)) {
            Feedback::Play(Cue::MenuOpen);
        }
        if (auto* tabs = qobject_cast<QTabBar*>(watched)) {
            TabBarUnderline::Attach(tabs);
        }
        if (auto* segments = qobject_cast<Spotlight::SegmentedControl*>(watched)) {
            connect(segments, &Spotlight::SegmentedControl::CurrentChanged,
                    &focus_update, qOverload<>(&QTimer::start), Qt::UniqueConnection);
        }
        if (auto* area = qobject_cast<QAbstractScrollArea*>(watched)) {
            if (qobject_cast<QtCommon::FileBrowser*>(area->window())) {
                area->viewport()->setProperty(FocusHalo::GapProperty, 0.0);
                if (auto* view = qobject_cast<QAbstractItemView*>(area)) {
                    connect(view->selectionModel(), &QItemSelectionModel::currentChanged,
                            &focus_update, qOverload<>(&QTimer::start), Qt::UniqueConnection);
                    connect(view->model(), &QAbstractItemModel::modelReset,
                            &focus_update, qOverload<>(&QTimer::start), Qt::UniqueConnection);
                }
            }
            for (auto* bar : {area->horizontalScrollBar(), area->verticalScrollBar()}) {
                connect(bar, &QScrollBar::valueChanged,
                        &focus_update, qOverload<>(&QTimer::start), Qt::UniqueConnection);
            }
        }
        if (auto* home = qobject_cast<GameHome*>(watched)) {
            connect(home, &GameHome::CoverFocusGeometryChanged,
                    &focus_update, qOverload<>(&QTimer::start), Qt::UniqueConnection);
        }
        if (auto* header = qobject_cast<QHeaderView*>(watched)) {
            connect(header, &QHeaderView::geometriesChanged,
                    &focus_update, qOverload<>(&QTimer::start), Qt::UniqueConnection);
        }
    } else if (event->type() == QEvent::Enter) {
        if (auto* widget = qobject_cast<QWidget*>(watched)) {
            widget->setMouseTracking(true);
        }
    }
    if (event->type() == QEvent::Show && opening_dialog_from) {
        auto* dialog = qobject_cast<QDialog*>(watched);
        if (dialog && dialog->parentWidget() && dialog->parentWidget()->window() == main_window &&
            (!menu_dialog || !menu_dialog->isVisible())) {
            menu_dialog = dialog;
            dialog_origin = opening_dialog_from;
            dialog_item = opening_dialog_item;
        }
    }
    const auto type = event->type();
    auto* widget = qobject_cast<QWidget*>(watched);
    if (widget && type == QEvent::DynamicPropertyChange &&
        static_cast<QDynamicPropertyChangeEvent*>(event)->propertyName() == FocusHalo::RevealProperty &&
        widget->property(FocusHalo::RevealProperty).toBool()) {
        revealed_focus = widget;
        reveal_pointer_position = QCursor::pos();
        focus_update.start();
    }
    const bool non_client_move = type == QEvent::NonClientAreaMouseMove;
    const bool mouse_move = (widget && type == QEvent::MouseMove) || non_client_move;
    const bool hover_move = widget && (type == QEvent::HoverEnter || type == QEvent::HoverMove);
    const bool pointer_enter = widget && type == QEvent::Enter && !controller_active;
    const bool pointer_action =
        (widget && (type == QEvent::MouseButtonPress || type == QEvent::MouseButtonRelease ||
                    type == QEvent::MouseButtonDblClick || type == QEvent::Wheel)) ||
        type == QEvent::NonClientAreaMouseButtonPress ||
        type == QEvent::NonClientAreaMouseButtonRelease ||
        type == QEvent::NonClientAreaMouseButtonDblClick;
    std::optional<QPointF> pointer;
    if (mouse_move || pointer_action) {
        pointer = type == QEvent::Wheel ? static_cast<QWheelEvent*>(event)->globalPosition()
                                        : static_cast<QMouseEvent*>(event)->globalPosition();
    } else if (hover_move) {
        // Layout and focus changes can synthesize hover events under a stationary cursor.
        pointer = controller_active ? QPointF(QCursor::pos())
                                    : static_cast<QHoverEvent*>(event)->globalPosition();
    } else if (pointer_enter) {
        pointer = static_cast<QEnterEvent*>(event)->globalPosition();
    }
    const bool pointer_activity = pointer && (pointer_action || !controller_active ||
                                               pointer->toPoint() != controller_mouse_position);
    const bool keyboard_activity = type == QEvent::KeyPress && event->spontaneous();
    const bool was_controller = controller_active;
    if (pointer_activity) {
        FollowPointer(widget, pointer->toPoint(), pointer_action);
    } else if (keyboard_activity) {
        revealed_focus.clear();
        last_pointer_position.reset();
        focus_update.start();
    } else if (type == QEvent::Leave && widget && !controller_active) {
        focus_update.start();
    }
    if (widget && widget != halo &&
        (type == QEvent::Move || type == QEvent::Resize || type == QEvent::Show ||
         type == QEvent::Hide || type == QEvent::WindowActivate ||
         type == QEvent::WindowDeactivate)) {
        focus_update.start();
    }
    if (!was_controller) {
        return QObject::eventFilter(watched, event);
    }
    if (pointer_activity || keyboard_activity) {
        const QPointer<QWidget> receiver(widget);
        if (keyboard_activity) {
            SetControllerMode(false);
            if (receiver) {
                keyboard->UseNonControllerInput(receiver->window());
            }
        }
        if (pointer_activity && receiver) {
            const QPointF global = *pointer;
            for (QPointer<QWidget> target = receiver; target; target = target->parentWidget()) {
                const auto local = target->mapFromGlobal(global);
                if (!target->underMouse() && target->rect().contains(local.toPoint())) {
                    target->setAttribute(Qt::WA_UnderMouse, true);
                    QEnterEvent enter(local, target->window()->mapFromGlobal(global), global);
                    QApplication::sendEvent(target, &enter);
                }
                if (!target || target->isWindow()) {
                    break;
                }
            }
        }
    } else if (widget && (mouse_move || type == QEvent::Enter || type == QEvent::HoverEnter ||
                          type == QEvent::HoverMove || type == QEvent::ToolTip)) {
        widget->setAttribute(Qt::WA_UnderMouse, false);
        return true;
    }
    return QObject::eventFilter(watched, event);
}

void ControllerUiNavigation::FollowPointer(QWidget* widget, QPoint global, bool discrete) {
    last_pointer_position = global;
    last_pointer_window = widget ? widget->window() : nullptr;
    if (discrete || global != reveal_pointer_position) {
        revealed_focus.clear();
    }
    if (last_pointer_window) {
        last_pointer_window->setAttribute(Qt::WA_KeyboardFocusChange, false);
    }
    if (controller_active) {
        for (auto* window : QApplication::topLevelWidgets()) {
            window->setAttribute(Qt::WA_KeyboardFocusChange, false);
        }
        SetControllerMode(false);
        if (last_pointer_window) {
            keyboard->UseNonControllerInput(last_pointer_window);
        }
    }
    focus_update.start();
}

bool ControllerUiNavigation::IsTopMenuPopup(const QWidget* popup) const {
    return Focus::MenuBarForPopup(popup) == main_window->menuBar();
}

void ControllerUiNavigation::FocusMenuBar(int step, bool repeated, const QWidget* below) {
    reveal_menu_bar();
    auto* bar = main_window->menuBar();
    QList<QAction*> entries;
    for (auto* action : bar->actions()) {
        if (action->isVisible() && action->isEnabled() && action->menu()) {
            entries.append(action);
        }
    }
    if (entries.isEmpty() || !bar->isVisible()) {
        return;
    }
    const int current = static_cast<int>(entries.indexOf(menu_action.data()));
    const auto next = Focus::StepAcrossRow(current, static_cast<int>(entries.size()), step, repeated);
    int index = next.index;
    if (below) {
        main_window->layout()->activate();
        const int x = bar->mapFromGlobal(below->mapToGlobal(Focus::ControlRect(*below).center())).x();
        const auto distance = [bar, x](QAction* entry) {
            const QRect bounds = bar->actionGeometry(entry);
            return std::max({0, bounds.left() - x, x - bounds.right()});
        };
        const auto nearest = std::ranges::min_element(std::as_const(entries), {}, distance);
        index = static_cast<int>(nearest - entries.cbegin());
    }
    if (next.wrapped && step > 0 && menu_focus != MenuFocus::Items) {
        if (const auto* corner = bar->cornerWidget(Qt::TopRightCorner)) {
            const auto controls = Focus::Controls(*corner);
            if (!controls.isEmpty()) {
                LeaveMenu();
                Focus::Focus(*controls.front());
                return;
            }
        }
    }
    if (step != 0 && current == index) {
        return;
    }
    if (menu_focus == MenuFocus::None || current != index) {
        Feedback::Play(Cue::Move);
    }
    menu_action = entries.at(index);
    if (step != 0) {
        ShowMenu(MenuFocus::Preview);
    } else {
        menu_focus = MenuFocus::Bar;
        if (!main_window->isActiveWindow()) {
            main_window->activateWindow();
        }
        bar->setFocus(Qt::OtherFocusReason);
    }
}

void ControllerUiNavigation::ShowMenu(MenuFocus focus) {
    if (!menu_action || !menu_action->menu()) {
        return;
    }
    auto* bar = main_window->menuBar();
    if (top_menu && top_menu != menu_action->menu()) {
        top_menu->close();
    }
    menu_focus = focus;
    top_menu = menu_action->menu();
    if (!top_menu->isVisible()) {
        top_menu->popup(bar->mapToGlobal(bar->actionGeometry(menu_action).bottomLeft() + QPoint(0, 1)));
    }
    if (focus == MenuFocus::Items) {
        SelectInitialAction(top_menu);
    } else {
        top_menu->setActiveAction(nullptr);
    }
}

void ControllerUiNavigation::LeaveMenu() {
    if (top_menu) {
        top_menu->close();
    }
    menu_focus = MenuFocus::None;
    if (auto* target = default_focus(); target && target->isVisible() && target->isEnabled()) {
        if (!main_window->isActiveWindow()) {
            main_window->activateWindow();
        }
        target->setFocus(Qt::OtherFocusReason);
    }
}

bool ControllerUiNavigation::NavigateMainMenu(Qt::Key key, QWidget* window, QWidget* popup,
                                              bool repeated) {
    if (window != main_window || IsShoulder(key)) {
        return false;
    }
    auto* bar = main_window->menuBar();
    if (popup) {
        QAction* owner = nullptr;
        if (Focus::MenuBarForPopup(popup, &owner) != bar || !owner) {
            return false;
        }
        if (menu_focus == MenuFocus::None || top_menu != owner->menu()) {
            menu_action = owner;
            top_menu = owner->menu();
            menu_focus = MenuFocus::Items;
        }
    } else {
        if (QApplication::focusWidget() != bar) {
            menu_focus = MenuFocus::None;
        } else if (menu_focus == MenuFocus::None && key != Qt::Key_F10) {
            FocusMenuBar();
        }
    }
    if (key == Qt::Key_F10) {
        if (menu_focus == MenuFocus::None) {
            FocusMenuBar();
        } else {
            LeaveMenu();
        }
        return true;
    }
    if (menu_focus == MenuFocus::None) {
        auto* target = QApplication::focusWidget();
        const auto* corner = bar->cornerWidget(Qt::TopRightCorner);
        if (!popup && target && corner && corner->isAncestorOf(target)) {
            if (key == Qt::Key_Left || key == Qt::Key_Right) {
                if (auto* next = Focus::DirectionalTarget(*corner, *target, key, true)) {
                    Focus::Focus(*next);
                } else if (key == Qt::Key_Left && !repeated) {
                    const auto actions = bar->actions();
                    const auto last = std::find_if(actions.crbegin(), actions.crend(),
                                                   [](const auto* action) {
                        return action->isVisible() && action->isEnabled() && action->menu();
                    });
                    if (last != actions.crend()) {
                        menu_action = *last;
                        FocusMenuBar();
                    }
                }
                return true;
            }
            if (key == Qt::Key_Down) {
                LeaveMenu();
                return true;
            }
        }
        if (!popup && key == Qt::Key_Up && target &&
            target->property("controllerMenuAbove").toBool()) {
            FocusMenuBar(0, false, target);
            return true;
        }
        return false;
    }
    if (popup && popup != top_menu) {
        return false;
    }
    if (menu_focus == MenuFocus::Items && popup) {
        const auto* action = top_menu->activeAction();
        if (key == Qt::Key_Left || (key == Qt::Key_Right && (!action || !action->menu()))) {
            FocusMenuBar(key == Qt::Key_Left ? -1 : 1, repeated);
            return true;
        }
        if (key == Qt::Key_Escape) {
            top_menu->close();
            FocusMenuBar();
            return true;
        }
        return false;
    }

    switch (key) {
    case Qt::Key_Left:
    case Qt::Key_Right:
        FocusMenuBar(key == Qt::Key_Left ? -1 : 1, repeated);
        break;
    case Qt::Key_Down:
    case Qt::Key_Escape:
        LeaveMenu();
        break;
    case Qt::Key_Enter:
        Feedback::Play(Cue::MenuOpen);
        ShowMenu(MenuFocus::Items);
        break;
    default:
        break;
    }
    return true;
}

namespace {

const GameHome* HomeForView(const QAbstractItemView& view) {
    const auto* body = view.parentWidget();
    const auto* home = body ? qobject_cast<GameHome*>(body->parentWidget()) : nullptr;
    return home && home->View() == &view ? home : nullptr;
}

QRect ItemOutline(QAbstractItemView& view, const QModelIndex& index, qreal& radius) {
    if (!index.isValid() || !index.flags().testFlag(Qt::ItemIsEnabled)) {
        return {};
    }
    if (view.window()->inherits("QComboBoxPrivateContainer")) {
        radius = Spotlight::Radius::Small;
        constexpr int margin = Spotlight::ComboItemMargin;
        return view.visualRect(index).adjusted(margin, margin, -margin, -margin);
    }
    if (qobject_cast<QtCommon::FileBrowser*>(view.window())) {
        radius = Spotlight::Radius::Small;
        return view.visualRect(index).adjusted(2, 2, -2, -2);
    }
    if (const auto* rooms = qobject_cast<const LobbyRoomView*>(&view)) {
        radius = Spotlight::Radius::Small;
        return rooms->RowSurface(view.visualRect(index));
    }
    if (const auto* avatars = qobject_cast<ProfileAvatarDialog*>(view.window())) {
        if (const auto rect = avatars->AvatarRect(view, index); !rect.isEmpty()) {
            radius = 0;
            return rect;
        }
    }
    if (const auto* home = HomeForView(view)) {
        return home->CoverFocusRect(index, radius);
    }
    if (const auto* grid = qobject_cast<GameGrid*>(&view)) {
        return grid->CoverFocusRect(index, radius);
    }
    if (const auto* tree = qobject_cast<const GameTree*>(&view)) {
        if (const auto cover = tree->CoverRect(index); !cover.isEmpty()) {
            radius = std::min(cover.width(), cover.height()) * GameIconCornerRatio;
            return cover;
        }
        if (const auto folder = tree->FolderRect(index); !folder.isEmpty()) {
            radius = 10;
            return folder;
        }
        if (const auto add_directory = tree->AddDirectoryRect(index); !add_directory.isEmpty()) {
            radius = 10;
            return add_directory;
        }
    }
    return view.visualRect(index).adjusted(6, 3, -6, -3);
}

QRect ControlOutline(const QWidget& widget) {
    auto area = Focus::ControlRect(widget);
    if (qobject_cast<const QCheckBox*>(&widget) || qobject_cast<const QRadioButton*>(&widget)) {
        area.setWidth(std::min(area.width(), widget.sizeHint().width()));
    }
    return area;
}

} // namespace

void ControllerUiNavigation::UpdateFocusHalo() {
    auto* window = controller_active ? ActiveWindow() : FrontWindow();
    if (!window || keyboard->IsOpenFor(window) ||
        (halo_occluder && halo_occluder->isVisible() && halo_occluder->window() == window)) {
        UpdateOutlinedMenus(nullptr);
        if (halo && (window || QApplication::applicationState() == Qt::ApplicationActive)) {
            halo->hide();
        }
        return;
    }

    auto* popup_window = QApplication::activePopupWidget();
    auto* popup = qobject_cast<QMenu*>(popup_window);
    const auto menu_chain = Focus::MenuChain(popup);
    UpdateOutlinedMenus(controller_active ? popup : nullptr);

    const bool from_pointer = !controller_active && !revealed_focus && last_pointer_position.has_value();
    QWidget* widget = from_pointer ? QApplication::widgetAt(*last_pointer_position)
                      : revealed_focus && !controller_active ? revealed_focus.data()
                                                            : QApplication::focusWidget();
    auto* target_window = popup_window ? popup_window : window;
    const bool combo_popup = popup_window && popup_window->inherits("QComboBoxPrivateContainer");
    auto* bar = window == main_window && (!popup_window || popup)
                    ? main_window->menuBar()
                    : nullptr;
    auto* hovered_menu = from_pointer && bar
                             ? MenuBarActionAt(*bar, *last_pointer_position)
                             : nullptr;
    auto* pointer_menu = from_pointer && widget ? qobject_cast<QMenu*>(widget->window()) : nullptr;
    if (widget && widget->window() != target_window) {
        widget = controller_active && popup_window ? popup_window->focusWidget() : nullptr;
    }
    if (from_pointer && widget) {
        while (widget && !widget->isWindow()) {
            if (auto* area = qobject_cast<QAbstractItemView*>(widget->parentWidget());
                area && area->viewport() == widget) {
                widget = area;
                break;
            }
            if (Focus::IsPointerControl(*widget)) {
                break;
            }
            widget = widget->parentWidget();
        }
    }
    if (auto* editor = qobject_cast<QLineEdit*>(widget);
        editor && (qobject_cast<QAbstractSpinBox*>(editor->parentWidget()) ||
                   qobject_cast<QComboBox*>(editor->parentWidget()))) {
        widget = editor->parentWidget();
    }
    QRect area;
    qreal radius = Spotlight::Radius::Small;
    QPersistentModelIndex item;
    int sort_section = -1;
    bool use_item_hit_area = false;
    bool tracks_control = false;
    if (hovered_menu || (controller_active && bar && menu_action &&
                         (menu_focus == MenuFocus::Bar || menu_focus == MenuFocus::Preview))) {
        widget = bar;
        area = bar->actionGeometry(hovered_menu ? hovered_menu : menu_action.data())
                   .adjusted(2, 0, -2, 0);
        radius = 8;
    } else if (popup) {
        auto* menu = from_pointer ? pointer_menu : popup;
        auto* action = !menu_chain.contains(menu) ? nullptr
                      : from_pointer ? menu->actionAt(menu->mapFromGlobal(*last_pointer_position))
                                     : menu->activeAction();
        if (!menu && from_pointer && popup->property(Spotlight::ChoiceMenuProperty).toBool()) {
            menu = popup;
            action = popup->activeAction();
        }
        if (action && action->isEnabled() && !action->isSeparator() &&
            (!controller_active || menu != top_menu || menu_focus != MenuFocus::Preview)) {
            widget = menu;
            area = Spotlight::MenuItemSurface(menu->actionGeometry(action));
            use_item_hit_area = true;
        }
    } else if (combo_popup) {
        if (auto* view = popup_window->findChild<QAbstractItemView*>()) {
            const auto* hovered_view = widget;
            widget = view->viewport();
            const bool hover_row = from_pointer && hovered_view == view;
            item = hover_row ? view->indexAt(widget->mapFromGlobal(*last_pointer_position))
                             : view->currentIndex();
            area = ItemOutline(*view, item, radius);
            use_item_hit_area = true;
        }
    } else if (auto* tabs = qobject_cast<QTabBar*>(widget)) {
        const int index = from_pointer ? tabs->tabAt(tabs->mapFromGlobal(*last_pointer_position))
                                       : tabs->currentIndex();
        if (index >= 0 && tabs->isTabEnabled(index)) {
            area = tabs->tabRect(index).adjusted(4, 3, -4, -3);
            radius = FocusHalo::Pill;
        }
    } else if (auto* segments = qobject_cast<Spotlight::SegmentedControl*>(widget);
               segments && (from_pointer ? Focus::IsPointerControl(*segments)
                                         : Focus::IsControl(*segments))) {
        area = segments->FocusSegment(from_pointer
                                          ? std::optional{segments->mapFromGlobal(*last_pointer_position)}
                                          : std::nullopt);
        radius = FocusHalo::Pill;
    } else if (auto* header = qobject_cast<QHeaderView*>(widget)) {
        if (const auto* tree = qobject_cast<GameTree*>(header->parentWidget())) {
            widget = header->viewport();
            sort_section = from_pointer
                               ? header->logicalIndexAt(widget->mapFromGlobal(*last_pointer_position))
                               : tree->FocusedSortSection();
            area = tree->SortSectionRect(sort_section).adjusted(6, 4, -6, -4);
        }
    } else if (auto* view = qobject_cast<QAbstractItemView*>(widget)) {
        widget = view->viewport();
        item = from_pointer ? view->indexAt(widget->mapFromGlobal(*last_pointer_position))
                            : view->currentIndex();
        area = ItemOutline(*view, item, radius);
        use_item_hit_area = item.isValid() && qobject_cast<GameGrid*>(view);
    } else if (widget && (from_pointer ? Focus::IsPointerControl(*widget)
                                       : Focus::IsControl(*widget))) {
        tracks_control = true;
        area = ControlOutline(*widget);
        if (auto* visual = qobject_cast<QWidget*>(
                widget->property(FocusHalo::TargetProperty).value<QObject*>());
            visual && visual->isAncestorOf(widget)) {
            widget = visual;
            area = widget->rect();
        }
        if (const auto corner = widget->property(FocusHalo::RadiusProperty); corner.isValid()) {
            radius = corner.toReal();
        } else if (qobject_cast<QPushButton*>(widget)) {
            radius = qobject_cast<QMessageBox*>(window) ? Spotlight::Radius::Inset
                     : widget->property("compact").toBool() ? 17
                                                            : Spotlight::Radius::Card;
        } else if (qobject_cast<QLineEdit*>(widget) || qobject_cast<QAbstractSpinBox*>(widget) ||
                   qobject_cast<QComboBox*>(widget) || qobject_cast<QTextEdit*>(widget) ||
                   qobject_cast<QPlainTextEdit*>(widget)) {
            radius = Spotlight::Radius::Field;
        } else if (qobject_cast<QCheckBox*>(widget) || qobject_cast<QRadioButton*>(widget)) {
            radius = Spotlight::Radius::KeyCap;
        } else if (qobject_cast<QSlider*>(widget)) {
            radius = FocusHalo::Pill;
        }
    }
    if (area.isEmpty() || !widget || !widget->isVisible() ||
        (from_pointer && !hovered_menu && !use_item_hit_area &&
         !area.contains(widget->mapFromGlobal(*last_pointer_position)))) {
        if (!halo_anchor || !halo_anchor->isVisible() || !halo_anchor->isEnabled() ||
            (halo_anchor->window() != target_window && halo_anchor != bar &&
             (!from_pointer || !menu_chain.contains(qobject_cast<QMenu*>(halo_anchor.data()))))) {
            if (halo) {
                halo->hide();
            }
            return;
        }
        widget = halo_anchor;
        area = halo_area;
        radius = halo_radius;
        if (halo_tracks_item) {
            if (auto* view = qobject_cast<QAbstractItemView*>(widget->parentWidget())) {
                area = ItemOutline(*view, halo_item, radius);
            }
        } else if (halo_sort_section >= 0) {
            auto* header = qobject_cast<QHeaderView*>(widget->parentWidget());
            const auto* tree = header ? qobject_cast<GameTree*>(header->parentWidget()) : nullptr;
            area = tree ? tree->SortSectionRect(halo_sort_section).adjusted(6, 4, -6, -4)
                        : QRect{};
        } else if (halo_tracks_control) {
            area = ControlOutline(*widget);
            halo_area = area;
        }
    } else {
        halo_anchor = widget;
        halo_area = area;
        halo_radius = radius;
        halo_item = item;
        halo_tracks_item = item.isValid();
        halo_tracks_control = tracks_control;
        halo_sort_section = sort_section;
    }
    auto* surface = widget->window();
    area.translate(widget->mapTo(surface, QPoint{}));
    QRect clip = surface->rect();
    for (auto* parent = widget; parent != surface; parent = parent->parentWidget()) {
        if (auto* scroll = qobject_cast<QAbstractScrollArea*>(parent->parentWidget());
            scroll && scroll->viewport() == parent) {
            const auto mask = parent->mask();
            const auto bounds = mask.isEmpty() ? parent->rect() : mask.boundingRect();
            clip &= bounds.translated(parent->mapTo(surface, QPoint{}));
        }
    }
    if (!halo) {
        halo = new FocusHalo(surface);
    } else if (halo->parentWidget() != surface) {
        halo->setParent(surface);
    }
    const auto gap = widget->property(FocusHalo::GapProperty);
    halo->ShowAround(area.intersects(clip) ? area : QRect{}, radius, clip,
                     gap.isValid() ? gap.toReal() : FocusHalo::DefaultGap);
}

void ControllerUiNavigation::UpdateOutlinedMenus(QMenu* popup) {
    QList<QPointer<QMenu>> menus;
    for (auto* menu : Focus::MenuChain(popup)) {
        menus.append(menu);
    }
    const auto set_outline = [](QMenu* menu, bool enabled) {
        menu->setProperty("controllerMenuFocus", enabled);
        menu->style()->unpolish(menu);
        menu->style()->polish(menu);
        menu->update();
    };
    for (const auto& menu : outlined_menus) {
        if (menu && !menus.contains(menu)) {
            set_outline(menu, false);
        }
    }
    for (const auto& menu : menus) {
        if (!outlined_menus.contains(menu)) {
            set_outline(menu, true);
        }
    }
    outlined_menus = std::move(menus);
}

void ControllerUiNavigation::Dispatch(Qt::Key key, bool repeated) {
    auto* window = ActiveWindow();
    if (!window) {
        return;
    }
    focus_update.start();
    auto* popup = QApplication::activePopupWidget();
    auto* file_browser = qobject_cast<QtCommon::FileBrowser*>(window);
    if (!controller_active) {
        const auto pointer_position = last_pointer_position;
        const bool transfer_pointer_focus =
            (!file_browser || last_pointer_window == window) &&
            (!IsShoulder(key) || !ActiveSettingsPage(window, main_window, popup));
        const QPointer<QWidget> pointer_focus(
            transfer_pointer_focus && pointer_position && !popup &&
                    (!revealed_focus || revealed_focus != QApplication::focusWidget())
                ? QApplication::widgetAt(*pointer_position)
                : nullptr);
        SetControllerMode(true);
        auto* bar = window == main_window && !popup ? main_window->menuBar() : nullptr;
        auto* hovered = bar && last_pointer_position
                            ? MenuBarActionAt(*bar, *last_pointer_position)
                            : nullptr;
        if (hovered) {
            menu_action = hovered;
            menu_focus = MenuFocus::Bar;
            bar->setFocus(Qt::OtherFocusReason);
        } else {
            for (auto* control = pointer_focus.data(); control && control->window() == window;
                 control = control->parentWidget()) {
                if (!Focus::IsPointerControl(*control)) {
                    continue;
                }
                const bool pointer_only = !Focus::IsControl(*control);
                auto* target = pointer_only ? Focus::ClosestDirectionalControl(*control) : control;
                if (target) {
                    if (auto* page = ActiveSettingsPage(window, main_window, popup)) {
                        page->SelectControllerCategory(target);
                    }
                    Focus::Focus(*target);
                    if (file_browser && file_browser->IsListing(target) && pointer_position) {
                        auto* view = static_cast<QAbstractItemView*>(target);
                        const auto file_row =
                            view->indexAt(view->viewport()->mapFromGlobal(*pointer_position));
                        if (file_row.isValid()) {
                            view->selectionModel()->setCurrentIndex(file_row, QItemSelectionModel::NoUpdate);
                        }
                    }
                    if (pointer_only && IsDirection(key)) {
                        return;
                    }
                }
                break;
            }
        }
    }
    revealed_focus.clear();
    const bool keyboard_open = !popup && keyboard->IsOpenFor(window);
    const bool multi_file_list =
        !popup && file_browser && file_browser->IsMultiFileListing(QApplication::focusWidget());
    const bool shoulder = IsShoulder(key);
    if (!keyboard_open && key == Qt::Key_Cancel) {
        key = Qt::Key_Menu;
    }
    if (!keyboard_open && ((key == Qt::Key_Space && !multi_file_list) || key == Qt::Key_Shift ||
                           key == Qt::Key_Backspace)) {
        return;
    }
    Feedback::ActionScope feedback;
    if (!repeated) {
        navigation_boundary.Reset();
    }
    const bool main_menu_focused = window == main_window && menu_focus != MenuFocus::None &&
                                   QApplication::focusWidget() == main_window->menuBar();
    if (!popup && (!main_menu_focused || keyboard->IsOpenFor(window)) &&
        keyboard->HandleControllerKey(window, key, repeated)) {
        return;
    }
    if (file_browser && popup && key == Qt::Key_Menu) {
        popup->close();
        feedback.Fallback(Cue::Back);
        return;
    }
    if (file_browser && !popup) {
        using Action = QtCommon::FileBrowser::ControllerAction;
        switch (file_browser->HandleController(key)) {
        case Action::Ignored:
            break;
        case Action::Handled:
            return;
        case Action::Confirm:
            feedback.Fallback(Cue::Confirm);
            return;
        case Action::Back:
            feedback.Fallback(Cue::Back);
            return;
        case Action::Mark:
            feedback.Fallback(Cue::ToggleOn);
            return;
        case Action::Unmark:
            feedback.Fallback(Cue::ToggleOff);
            return;
        }
    }
    if (key == Qt::Key_F10 && window == main_window && !popup && open_game_menu()) {
        SelectInitialAction(qobject_cast<QMenu*>(QApplication::activePopupWidget()));
        feedback.Fallback(Cue::Confirm);
        return;
    }

    const bool navigation_key = IsDirection(key) || shoulder || key == Qt::Key_F10;
    const auto selection = [this, window] {
        if (window == main_window && menu_action &&
            (menu_focus == MenuFocus::Bar || menu_focus == MenuFocus::Preview)) {
            return NavigationFocus{main_window->menuBar(), menu_action};
        }
        if (auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget())) {
            return NavigationFocus{menu, menu->activeAction()};
        }

        return NavigationFocus{QApplication::focusWidget()};
    };
    const auto previous = navigation_key ? selection() : NavigationFocus{};
    bool defer_boundary_feedback = false;
    SCOPE_EXIT {
        if (navigation_key && controller_active && ActiveWindow()) {
            const auto current = selection();
            if (current.state.widget && current != previous) {
                navigation_boundary.Reset();
                const bool adjusted_slider =
                    current.state.widget == previous.state.widget &&
                    qobject_cast<QSlider*>(current.state.widget.data()) &&
                    current.state.value != previous.state.value;
                if (!adjusted_slider) {
                    feedback.Fallback(
                        current.state.tab >= 0 && current.state.tab != previous.state.tab
                            ? Cue::Tab
                            : Feedback::FocusCue(*current.state.widget));
                }
            } else if (!defer_boundary_feedback && (IsDirection(key) || shoulder) &&
                       current.state.widget && ActiveWindow() == window &&
                       (current.action || qobject_cast<QMenu*>(current.state.widget.data()) ||
                        Focus::IsControl(*current.state.widget)) && navigation_boundary.Arrive()) {
                feedback.Fallback(Cue::CursorError);
            }
        }
    };

    if (NavigateMainMenu(key, window, popup, repeated)) {
        if (key == Qt::Key_Enter || key == Qt::Key_Escape) {
            feedback.Fallback(key == Qt::Key_Enter ? Cue::Confirm : Cue::Back);
        }
        return;
    }
    auto* settings_page = ActiveSettingsPage(window, main_window, popup);
    if (settings_page && (shoulder || IsDirection(key) || key == Qt::Key_Enter) &&
        settings_page->HandleControllerNavigation(QApplication::focusWidget(), key)) {
        if (shoulder) {
            defer_boundary_feedback = true;
            navigation_boundary.Reset();
        }
        return;
    }
    if (shoulder) {
        if (!popup && window == main_window && !main_menu_focused && IsBumper(key)) {
            auto* focus = QApplication::focusWidget();
            if (auto* launcher = main_window->findChild<Spotlight::Launcher*>();
                launcher && launcher->HandleControllerNavigation(focus ? *focus : *window, key,
                                                                    repeated)) {
                defer_boundary_feedback = true;
                navigation_boundary.Reset();
                return;
            }
        }
        if (repeated) {
            repeat.stop();
        }
        defer_boundary_feedback = true;
        if (navigation_boundary.Arrive()) {
            Feedback::Play(Cue::CursorError);
        }
        return;
    }
    if (popup) {
        if (key == Qt::Key_F10) {
            popup->close();
        } else if (key != Qt::Key_Menu) {
            auto* focus = QApplication::focusWidget();
            const QPointer<QWidget> opened_popup(popup);
            const bool returning_from_submenu = key == Qt::Key_Left &&
                Focus::MenuChain(qobject_cast<QMenu*>(popup)).size() > 1;
            if (auto* menu = qobject_cast<QMenu*>(popup); menu && key == Qt::Key_Right) {
                // Qt may open a submenu after dispatch returns.
                const auto* action = menu->activeAction();
                defer_boundary_feedback = action && action->isEnabled() && action->menu();
            }
            if (key == Qt::Key_Escape) {
                feedback.Fallback(Cue::Back);
            } else if (key == Qt::Key_Enter) {
                const auto* menu = qobject_cast<QMenu*>(popup);
                const auto* action = menu ? menu->activeAction() : nullptr;
                if (!menu || (action && action->isEnabled() && !action->menu())) {
                    feedback.Fallback(Cue::Confirm);
                }
            }
            const auto origin = key == Qt::Key_Enter && window == main_window && top_menu &&
                                        top_menu->isVisible() && menu_focus == MenuFocus::Items
                                    ? menu_action
                                    : QPointer<QAction>{};
            QScopedValueRollback remember(opening_dialog_from, origin);
            QScopedValueRollback remember_item(opening_dialog_item,
                                               QPointer<QAction>(origin ? top_menu->activeAction()
                                                                        : nullptr));
            SendKey(focus && focus->window() == popup ? focus : popup, key);
            if (returning_from_submenu && (!opened_popup || !opened_popup->isVisible())) {
                feedback.Fallback(Cue::Move);
            }
            if (key == Qt::Key_Right || key == Qt::Key_Enter) {
                QTimer::singleShot(0, this, [] {
                    SelectInitialAction(qobject_cast<QMenu*>(QApplication::activePopupWidget()));
                });
            }
        }
        return;
    }
    if ((key == Qt::Key_F10 || key == Qt::Key_Menu) && window != main_window) {
        auto* focus = QApplication::focusWidget();
        if (focus && focus->window() == window && focus->isEnabled() &&
            focus->contextMenuPolicy() == Qt::CustomContextMenu) {
            QTimer::singleShot(0, this, [] {
                if (auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget())) {
                    SelectInitialAction(menu);
                }
            });
            OpenContextMenu(focus, true);
            return;
        }
    }
    if (key == Qt::Key_F10) {
        return;
    }
    if (key == Qt::Key_Escape && editing_slider) {
        editing_slider.clear();
        feedback.Fallback(Cue::Back);
        return;
    }
    if (key == Qt::Key_Escape && settings_page &&
        settings_page->HandleControllerNavigation(QApplication::focusWidget(), key)) {
        feedback.Fallback(Cue::Back);
        return;
    }
    if (key == Qt::Key_Escape && window == main_window && navigate_back && navigate_back()) {
        feedback.Fallback(Cue::Back);
        return;
    }
    if (key == Qt::Key_Escape && menu_dialog && window == menu_dialog) {
        const auto dialog = menu_dialog;
        const auto origin = dialog_origin;
        const auto item = dialog_item;
        if (SendKey(dialog, key)) {
            feedback.Fallback(Cue::Back);
        }
        if (!dialog || !dialog->isVisible()) {
            menu_dialog.clear();
            dialog_origin.clear();
            dialog_item.clear();
            QTimer::singleShot(0, this, [this, origin, item] {
                if (origin && !stopped && main_window->isVisible() && main_window->isEnabled() &&
                    QApplication::applicationState() == Qt::ApplicationActive &&
                    !QApplication::activeModalWidget() && !QApplication::activePopupWidget()) {
                    menu_action = origin;
                    FocusMenuBar();
                    ShowMenu(MenuFocus::Items);
                    if (item && item->isVisible() && item->isEnabled() && top_menu &&
                        top_menu->actions().contains(item)) {
                        top_menu->setActiveAction(item);
                    }
                }
            });
        }
        return;
    }

    auto* target = QApplication::focusWidget();
    if (!target || !target->isVisible() || !target->isEnabled() || target->window() != window ||
        target == window) {
        target = window == main_window ? default_focus() : Focus::Controls(*window).value(0);
        if (!target || !target->isVisible() || !target->isEnabled()) {
            target = window;
        } else {
            Focus::Focus(*target);
            if (window != main_window && (IsDirection(key) || key == Qt::Key_Enter)) {
                return;
            }
        }
    }

    if (window == main_window) {
        if ((key == Qt::Key_Left || key == Qt::Key_Right) &&
            main_window->statusBar()->isAncestorOf(target)) {
            Focus::Move(*main_window->statusBar(), target, key);
            return;
        }
        if (auto* launcher = main_window->findChild<Spotlight::Launcher*>();
            launcher && launcher->HandleControllerNavigation(*target, key, repeated)) {
            return;
        }
    }
    if (window == main_window &&
        (navigation_key || key == Qt::Key_Enter || key == Qt::Key_Menu || key == Qt::Key_Escape)) {
        for (auto* parent = target; parent; parent = parent->parentWidget()) {
            if (auto* library = qobject_cast<GameList*>(parent)) {
                switch (library->HandleControllerNavigation(*target, key, repeated)) {
                case GameList::ControllerNavigation::FocusAbove:
                case GameList::ControllerNavigation::FocusMenu:
                    FocusMenuBar();
                    return;
                case GameList::ControllerNavigation::Handled:
                    return;
                case GameList::ControllerNavigation::FocusBelow:
                case GameList::ControllerNavigation::Unhandled:
                    break;
                }
                break;
            }
        }
    }
    if (!IsDirection(key)) {
        for (const auto* parent = target; parent; parent = parent->parentWidget()) {
            if (qobject_cast<const QKeySequenceEdit*>(parent)) {
                if (key == Qt::Key_Escape) {
                    SendKey(window, key);
                }
                return;
            }
        }
    }

    auto* view = qobject_cast<QAbstractItemView*>(target);
    if (IsDirection(key)) {
        auto* settings_scope = settings_page ? settings_page->ControllerScope(*target) : nullptr;
        auto& scope = settings_scope ? *settings_scope : *window;
        if (auto* slider = qobject_cast<QSlider*>(target); slider && slider->orientation() == Qt::Horizontal &&
            (key == Qt::Key_Left || key == Qt::Key_Right) && editing_slider != slider) {
            if (auto* next = Focus::DirectionalTarget(scope, *slider, key, true)) {
                Focus::Focus(*next);
                return;
            }
        }
        bool moved;
        if (view && multi_file_list) {
            SendKey(view, key, repeated, Qt::ControlModifier);
            moved = repeated || NavigationFocus{view} != previous;
        } else {
            moved = Focus::MoveInControl(*target, key, repeated);
        }
        if (!moved) {
            if (key == Qt::Key_Left && settings_scope) {
                if (auto* next = Focus::DirectionalTarget(scope, *target, key, true)) {
                    Focus::Focus(*next);
                } else if (!repeated && settings_page->BackFromControllerContent(target)) {
                    feedback.Fallback(Cue::Move);
                }
            } else {
                Focus::Move(scope, target, key);
            }
        }
    } else if (key == Qt::Key_Enter) {
        if (auto* group = qobject_cast<QGroupBox*>(target); group && group->isCheckable()) {
            group->setChecked(!group->isChecked());
            Feedback::Play(group->isChecked() ? Cue::ToggleOn : Cue::ToggleOff);
        } else if (auto* slider = qobject_cast<QSlider*>(target)) {
            editing_slider = editing_slider == slider ? nullptr : slider;
            feedback.Fallback(Cue::Confirm);
        } else if (auto* button = qobject_cast<QAbstractButton*>(target)) {
            if (button->autoRepeat() ||
                button->property(Lichii::UiRepeat::ConfirmRepeatProperty).toBool()) {
                held_step_button = button;
            }
            if (const auto cue = Feedback::ButtonDecisionCue(*button)) {
                feedback.Fallback(*cue);
            }
            SendKey(button, Qt::Key_Space);
            SelectInitialAction(qobject_cast<QMenu*>(QApplication::activePopupWidget()));
        } else if (auto* combo = qobject_cast<QComboBox*>(target)) {
            feedback.Fallback(Cue::Confirm);
            combo->showPopup();
        } else if (auto* tree = qobject_cast<QTreeView*>(view);
                   tree && tree->expandsOnDoubleClick() && tree->currentIndex().isValid() &&
                   tree->model()->hasChildren(tree->currentIndex())) {
            const auto index = tree->currentIndex();
            feedback.Fallback(Cue::Confirm);
            tree->setExpanded(index, !tree->isExpanded(index));
        } else if (view && (view->currentIndex().flags() & Qt::ItemIsUserCheckable) &&
                   view->currentIndex().data(Qt::CheckStateRole).isValid()) {
            feedback.Fallback(Cue::Confirm);
            SendKey(view, Qt::Key_Space);
        } else if (view && view->property(Focus::ItemColumnNavigationProperty).toBool() &&
                   view->currentIndex().flags().testFlag(Qt::ItemIsEditable)) {
            feedback.Fallback(Cue::Confirm);
            view->edit(view->currentIndex());
            keyboard->HandleControllerKey(window, key, repeated);
        } else if (view && view->currentIndex().isValid()) {
            feedback.Fallback(Cue::Confirm);
            SendKey(view, key);
        } else if (Focus::IsControl(*target)) {
            if (SendKey(target, key)) {
                feedback.Fallback(Cue::Confirm);
            }
        }
    } else if (key == Qt::Key_Menu) {
        const QPointer<QWidget> context_target(target);
        if (!SendKey(target, key) && context_target &&
            (view || context_target->contextMenuPolicy() == Qt::CustomContextMenu)) {
            OpenContextMenu(context_target);
        }
        if (auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget())) {
            SelectInitialAction(menu);
            feedback.Fallback(Cue::Confirm);
        }
    } else {
        auto* receiver = key == Qt::Key_Escape && qobject_cast<QDialog*>(window) ? window : target;
        if (SendKey(receiver, key) && key == Qt::Key_Escape) {
            feedback.Fallback(Cue::Back);
        }
    }
}
