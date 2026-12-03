// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <utility>
#include <QAbstractButton>
#include <QAbstractItemView>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QCursor>
#include <QDialog>
#include <QGroupBox>
#include <QKeySequenceEdit>
#include <QLineEdit>
#include <QMainWindow>
#include <QMenu>
#include <QMenuBar>
#include <QMouseEvent>
#include <QRadioButton>
#include <QScopedValueRollback>
#include <QStyle>
#include <QSlider>
#include <QTabBar>
#include <QTreeView>

#include "common/scope_exit.h"
#include "common/settings.h"
#include "core/core.h"
#include "lichii/configuration/configure_dialog.h"
#include "lichii/configuration/configure_per_game.h"
#include "lichii/game/game_list.h"
#include "lichii/game/game_tree.h"
#include "lichii/util/controller_focus.h"
#include "lichii/util/controller_navigation.h"
#include "lichii/util/controller_ui_navigation.h"
#include "lichii/spotlight/launcher.h"
#include "lichii/spotlight/settings_page.h"
#include "lichii/spotlight/widgets.h"
#include "lichii/util/focus_halo.h"
#include "lichii/util/keyboard_controller.h"
#include "lichii/util/tab_bar_underline.h"
#include "lichii/util/interaction_feedback_audio.h"

namespace {

constexpr auto InputCaptureProperty = "lichiiControllerInputCapture";
namespace Feedback = Lichii::UiFeedback;
using Feedback::Cue;
namespace Focus = Lichii::ControllerFocus;
using Focus::SendKey;

struct NavigationFocus {
    explicit NavigationFocus(QWidget* widget = nullptr, QAction* menu_action = nullptr)
        : state(widget), action(menu_action) {}

    Focus::NavigationState state;
    QPointer<QAction> action{};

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
        QObject::connect(slider, &QSlider::actionTriggered, slider,
                         [slider, last_tick = QElapsedTimer{}]() mutable {
            constexpr int TickIntervalMs = 95;
            if (slider->sliderPosition() != slider->value() &&
                (!last_tick.isValid() || last_tick.elapsed() >= TickIntervalMs)) {
                last_tick.start();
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

bool IsShoulder(Qt::Key key) {
    return key == Qt::Key_Backtab || key == Qt::Key_Tab || key == Qt::Key_PageUp ||
           key == Qt::Key_PageDown;
}

bool IsPreviousShoulder(Qt::Key key) {
    return key == Qt::Key_Backtab || key == Qt::Key_PageUp;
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

void SelectFirstAction(QMenu* menu) {
    if (!menu || menu->activeAction()) {
        return;
    }
    for (auto* action : menu->actions()) {
        if (action->isVisible() && action->isEnabled() && !action->isSeparator()) {
            menu->setActiveAction(action);
            return;
        }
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
    focus_update.setSingleShot(true);
    connect(&focus_update, &QTimer::timeout, this, &ControllerUiNavigation::UpdateFocusHalo);
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget*, QWidget* current) {
        if (editing_slider && editing_slider.data() != current) {
            editing_slider.clear();
        }
        focus_update.start();
    });
    connect(qApp, &QApplication::applicationStateChanged, this, [this] { focus_update.start(); });
    repeat.setTimerType(Qt::PreciseTimer);
    connect(&repeat, &QTimer::timeout, this, [this] {
        auto* popup = QApplication::activePopupWidget();
        auto* target = popup && !IsTopMenuPopup(popup) ? popup : repeat_window.data();
        if (!repeat_window || !repeat_target || ActiveWindow() != repeat_window ||
            target != repeat_target ||
            keyboard->IsOpenFor(repeat_window) != repeat_keyboard) {
            repeat.stop();
            return;
        }
        int interval = repeat_keyboard ? 70 : 75;
        if (!repeat_keyboard && !popup) {
            if (const auto* slider = qobject_cast<QSlider*>(QApplication::focusWidget());
                slider && IsDirection(held_key) &&
                ((held_key == Qt::Key_Left || held_key == Qt::Key_Right) ==
                 (slider->orientation() == Qt::Horizontal))) {
                const auto elapsed = held_duration.elapsed();
                interval = elapsed >= 1200 ? 25 : elapsed >= 650 ? 45 : 75;
            }
        }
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

QWidget* ControllerUiNavigation::ActiveWindow() const {
    if (stopped || !Settings::values.controller_navigation ||
        QApplication::applicationState() != Qt::ApplicationActive || QWidget::keyboardGrabber()) {
        return nullptr;
    }
    auto* window = Focus::ResolveWindow(QApplication::activeWindow(), QApplication::activeModalWidget(),
                                        QApplication::activePopupWidget());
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

void ControllerUiNavigation::SetHeldNavigation(Qt::Key direction, Qt::Key shoulder,
                                               bool backspace) {
    auto* window = ActiveWindow();
    auto* popup = QApplication::activePopupWidget();
    const bool main_menu = window == main_window && menu_focus != MenuFocus::None &&
                           (IsTopMenuPopup(popup) ||
                            (!popup && QApplication::focusWidget() == main_window->menuBar()));
    auto* target = popup && !main_menu ? popup : window;
    const bool keyboard_open = !popup && keyboard->IsOpenFor(window);
    const bool repeat_shoulder =
        !keyboard_open && IsShoulder(shoulder) &&
        (main_menu || (!popup && window && window != main_window &&
                       Focus::ShoulderTabBar(*window, shoulder == Qt::Key_PageUp ||
                                                         shoulder == Qt::Key_PageDown)));
    const auto key =
        keyboard_open && backspace ? Qt::Key_Backspace : (repeat_shoulder ? shoulder : direction);
    if (key == held_key && window == repeat_window && target == repeat_target &&
        keyboard_open == repeat_keyboard) {
        return;
    }
    held_key = key;
    repeat.stop();
    repeat_window = window;
    repeat_target = target;
    repeat_keyboard = keyboard_open;
    if (window && key != Qt::Key_unknown) {
        held_duration.start();
        repeat.start(repeat_keyboard ? 400 : 325);
    }
}

bool ControllerUiNavigation::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::Show) {
        ObserveFeedbackControl(qobject_cast<QWidget*>(watched));
        if (qobject_cast<QMenu*>(watched) &&
            (watched != top_menu || menu_focus == MenuFocus::None)) {
            Feedback::Play(Cue::MenuOpen);
        }
        if (auto* tabs = qobject_cast<QTabBar*>(watched)) {
            TabBarUnderline::Attach(tabs);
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
    const bool moved_mouse = event->type() == QEvent::MouseMove &&
                             static_cast<QMouseEvent*>(event)->globalPosition().toPoint() !=
                                 controller_mouse_position;
    if (moved_mouse || event->type() == QEvent::MouseButtonPress || event->type() == QEvent::Wheel ||
        (event->type() == QEvent::KeyPress && event->spontaneous())) {
        if (controller_active) {
            controller_active = false;
            editing_slider.clear();
            if (const auto* widget = qobject_cast<QWidget*>(watched)) {
                keyboard->UseNonControllerInput(widget->window());
            }
            menu_focus = MenuFocus::None;
            repeat.stop();
            focus_update.start();
        }
    } else if (controller_active &&
               (event->type() == QEvent::Move || event->type() == QEvent::Resize ||
                event->type() == QEvent::Show || event->type() == QEvent::Hide)) {
        if (watched != halo.data()) {
            focus_update.start();
        }
    }
    return QObject::eventFilter(watched, event);
}

bool ControllerUiNavigation::IsTopMenuPopup(const QWidget* popup) const {
    if (!top_menu || menu_focus == MenuFocus::None) {
        return false;
    }
    for (auto* widget = popup; widget; widget = widget->parentWidget()) {
        if (widget == top_menu.data()) {
            return true;
        }
    }
    return false;
}

void ControllerUiNavigation::FocusMenuBar(int step, bool repeated) {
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
    const int index = Focus::StepAcrossRow(current, static_cast<int>(entries.size()), step,
                                           repeated).index;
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
        SelectFirstAction(top_menu);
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
    if (window != main_window) {
        return false;
    }
    auto* bar = main_window->menuBar();
    if (popup && !IsTopMenuPopup(popup)) {
        return false;
    }
    if (!popup && QApplication::focusWidget() != bar) {
        menu_focus = MenuFocus::None;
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
        if (!popup && key == Qt::Key_Up && target &&
            target->property("controllerMenuAbove").toBool()) {
            FocusMenuBar();
            return true;
        }
        return false;
    }
    if (IsShoulder(key)) {
        FocusMenuBar(IsPreviousShoulder(key) ? -1 : 1, repeated);
        return true;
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

void ControllerUiNavigation::UpdateFocusHalo() {
    auto* window = controller_active ? ActiveWindow() : nullptr;
    if (window != controller_tab_window) {
        if (controller_tab_window) {
            TabBarUnderline::SetControllerActive(controller_tab_window, false);
        }
        controller_tab_window = window;
        if (window) {
            TabBarUnderline::SetControllerActive(window, true);
        }
    }
    if (!window || keyboard->IsOpenFor(window)) {
        UpdateOutlinedMenus(nullptr);
        if (halo) {
            halo->hide();
        }
        return;
    }

    auto* popup = qobject_cast<QMenu*>(QApplication::activePopupWidget());
    UpdateOutlinedMenus(popup);

    QWidget* widget = QApplication::focusWidget();
    if (widget && widget->window() != window) {
        widget = nullptr;
    }
    QRect area;
    qreal radius = 6;
    if (popup && popup->activeAction() && popup->activeAction()->isEnabled() &&
        (popup != top_menu || menu_focus != MenuFocus::Preview)) {
        widget = popup;
        area = popup->actionGeometry(popup->activeAction()).adjusted(6, 4, -6, -4);
    } else if (window == main_window && menu_action &&
               (menu_focus == MenuFocus::Bar || menu_focus == MenuFocus::Preview)) {
        auto* bar = main_window->menuBar();
        widget = bar;
        area = bar->actionGeometry(menu_action).adjusted(4, 4, -4, -4);
    } else if (auto* tabs = qobject_cast<QTabBar*>(widget)) {
        area = tabs->tabRect(tabs->currentIndex()).adjusted(4, 3, -4, -3);
    } else if (auto* view = qobject_cast<QAbstractItemView*>(widget);
               view && (window != main_window || view->property("controllerHighlightItem").toBool())) {
        widget = view->viewport();
        area = view->visualRect(view->currentIndex()).adjusted(6, 3, -6, -3);
        if (auto* tree = qobject_cast<GameTree*>(view)) {
            const QRect cover = tree->CoverRect(tree->currentIndex());
            if (!cover.isEmpty()) {
                area = cover;
                radius = std::max<qreal>(6, cover.width() * 0.055);
            }
        }
    } else if (widget && !qobject_cast<QAbstractItemView*>(widget) && Focus::IsControl(*widget)) {
        area = Focus::ControlRect(*widget);
        if (qobject_cast<QCheckBox*>(widget) || qobject_cast<QRadioButton*>(widget)) {
            area.setWidth(std::min(area.width(), widget->sizeHint().width()));
        }
        if (const auto corner = widget->property("focusHaloRadius"); corner.isValid()) {
            radius = corner.toReal();
        }
    }
    if (area.isEmpty() || !widget->isVisible()) {
        if (halo) {
            halo->hide();
        }
        return;
    }
    auto* surface = widget->window();
    area.translate(widget->mapTo(surface, QPoint{}));
    for (auto* parent = widget; parent != surface; parent = parent->parentWidget()) {
        area &= QRect(parent->mapTo(surface, QPoint{}), parent->size());
    }
    if (!halo) {
        halo = new FocusHalo(surface);
    } else if (halo->parentWidget() != surface) {
        halo->setParent(surface);
    }
    halo->ShowAround(area, radius);
}

void ControllerUiNavigation::UpdateOutlinedMenus(QMenu* popup) {
    QList<QPointer<QMenu>> menus;
    for (auto* menu = popup; menu; menu = qobject_cast<QMenu*>(menu->parentWidget())) {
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
    auto* popup = QApplication::activePopupWidget();
    const bool keyboard_open = !popup && keyboard->IsOpenFor(window);
    const bool shoulder = IsShoulder(key);
    if (!keyboard_open && key == Qt::Key_Cancel) {
        key = Qt::Key_Menu;
    }
    if (!keyboard_open && (key == Qt::Key_Space || key == Qt::Key_Shift ||
                           key == Qt::Key_Backspace)) {
        return;
    }
    const auto activate_controller = [this] {
        controller_active = true;
        controller_mouse_position = QCursor::pos();
        focus_update.start();
    };
    if (!shoulder || keyboard_open) {
        activate_controller();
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
    if (key == Qt::Key_F10 && window == main_window && !popup && open_game_menu()) {
        SelectFirstAction(qobject_cast<QMenu*>(QApplication::activePopupWidget()));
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

    // File dialogs opened by a controller action need a Qt focus chain.
    const bool qt_dialogs = QApplication::testAttribute(Qt::AA_DontUseNativeDialogs);
    if (key == Qt::Key_Enter) {
        QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    }
    SCOPE_EXIT {
        if (key == Qt::Key_Enter) {
            QApplication::setAttribute(Qt::AA_DontUseNativeDialogs, qt_dialogs);
        }
    };

    if (NavigateMainMenu(key, window, popup, repeated)) {
        if (shoulder) {
            activate_controller();
        }
        if (key == Qt::Key_Enter || key == Qt::Key_Escape) {
            feedback.Fallback(key == Qt::Key_Enter ? Cue::Confirm : Cue::Back);
        }
        return;
    }
    if (shoulder) {
        if (!popup && window == main_window) {
            auto* focus = QApplication::focusWidget();
            if (auto* launcher = main_window->findChild<Spotlight::Launcher*>();
                launcher && launcher->HandleControllerNavigation(focus ? *focus : *window, key,
                                                                    repeated)) {
                activate_controller();
                return;
            }
            if (const auto* focus = QApplication::focusWidget(); focus && focus->window() == window) {
                for (auto* parent = focus->parentWidget(); parent; parent = parent->parentWidget()) {
                    if (auto* library = qobject_cast<GameList*>(parent)) {
                        if (library->HandleControllerNavigation(*focus, key, repeated) ==
                            GameList::ControllerNavigation::Handled) {
                            activate_controller();
                            return;
                        }
                        break;
                    }
                }
            }
        } else if (!popup) {
            if (key == Qt::Key_Tab || key == Qt::Key_Backtab) {
                if (auto* page = window->findChild<Spotlight::SettingsPage*>();
                    page && page->StepCategory(IsPreviousShoulder(key) ? -1 : 1)) {
                    activate_controller();
                    return;
                }
            }
            auto* tabs = Focus::ShoulderTabBar(*window, key == Qt::Key_PageUp ||
                                                           key == Qt::Key_PageDown);
            if (tabs && Focus::StepTab(*tabs, IsPreviousShoulder(key) ? -1 : 1)) {
                activate_controller();
                Feedback::Play(Cue::Tab);
                return;
            }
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
            if (auto* menu = qobject_cast<QMenu*>(popup); menu && key == Qt::Key_Right) {
                // Qt may open a submenu after dispatch returns.
                const auto* action = menu->activeAction();
                defer_boundary_feedback = action && action->isEnabled() && action->menu();
            }
            if (key == Qt::Key_Escape) {
                feedback.Fallback(Cue::Back);
            } else if (key == Qt::Key_Enter) {
                auto* menu = qobject_cast<QMenu*>(popup);
                if (!menu || (menu->activeAction() && menu->activeAction()->isEnabled())) {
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
            if (key == Qt::Key_Right || key == Qt::Key_Enter) {
                QTimer::singleShot(0, this, [] {
                    SelectFirstAction(qobject_cast<QMenu*>(QApplication::activePopupWidget()));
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
                    SelectFirstAction(menu);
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
        target = window == main_window ? default_focus() : nullptr;
        if (!target || !target->isVisible() || !target->isEnabled()) {
            target = window;
        } else {
            Focus::Focus(*target);
        }
    }

    if (window == main_window) {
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
                case GameList::ControllerNavigation::FocusMenu:
                    FocusMenuBar();
                    return;
                case GameList::ControllerNavigation::Handled:
                    return;
                case GameList::ControllerNavigation::Unhandled:
                    break;
                }
                break;
            }
        }
    }
    for (const auto* parent = target; parent; parent = parent->parentWidget()) {
        if (qobject_cast<const QKeySequenceEdit*>(parent)) {
            defer_boundary_feedback = true;
            if (key == Qt::Key_Escape) {
                SendKey(window, key);
            }
            return;
        }
    }

    auto* view = qobject_cast<QAbstractItemView*>(target);
    if (IsDirection(key)) {
        if (auto* slider = qobject_cast<QSlider*>(target); slider && slider->orientation() == Qt::Horizontal &&
            (key == Qt::Key_Left || key == Qt::Key_Right) && editing_slider != slider) {
            if (auto* next = Focus::DirectionalTarget(*window, *slider, key, true)) {
                Focus::Focus(*next);
                return;
            }
        }
        if (!Focus::MoveInControl(*target, key, repeated)) {
            Focus::Move(*window, target, key);
        }
    } else if (key == Qt::Key_Enter) {
        if (auto* group = qobject_cast<QGroupBox*>(target); group && group->isCheckable()) {
            group->setChecked(!group->isChecked());
            Feedback::Play(group->isChecked() ? Cue::ToggleOn : Cue::ToggleOff);
        } else if (auto* slider = qobject_cast<QSlider*>(target)) {
            editing_slider = editing_slider == slider ? nullptr : slider;
            feedback.Fallback(Cue::Confirm);
        } else if (auto* button = qobject_cast<QAbstractButton*>(target)) {
            feedback.Fallback(Feedback::ButtonDecisionCue(*button));
            SendKey(button, Qt::Key_Space);
        } else if (auto* combo = qobject_cast<QComboBox*>(target)) {
            feedback.Fallback(Cue::Confirm);
            combo->showPopup();
        } else if (auto* tree = qobject_cast<QTreeView*>(view);
                   tree && tree->currentIndex().isValid() &&
                   tree->model()->hasChildren(tree->currentIndex())) {
            const auto index = tree->currentIndex();
            feedback.Fallback(Cue::Confirm);
            tree->setExpanded(index, !tree->isExpanded(index));
        } else if (view && (view->currentIndex().flags() & Qt::ItemIsUserCheckable)) {
            feedback.Fallback(Cue::Confirm);
            SendKey(view, Qt::Key_Space);
        } else if (view && view->currentIndex().isValid()) {
            feedback.Fallback(Cue::Confirm);
            SendKey(view, key);
        } else if (Focus::IsControl(*target)) {
            if (SendKey(target, key)) {
                feedback.Fallback(Cue::Confirm);
            }
        }
    } else if (key == Qt::Key_Menu) {
        QPointer<QAbstractItemView> current_view(view);
        if (!SendKey(target, key) && current_view) {
            OpenContextMenu(current_view);
        }
        if (auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget())) {
            SelectFirstAction(menu);
            feedback.Fallback(Cue::Confirm);
        }
    } else {
        auto* receiver = key == Qt::Key_Escape && qobject_cast<QDialog*>(window) ? window : target;
        if (SendKey(receiver, key) && key == Qt::Key_Escape) {
            feedback.Fallback(Cue::Back);
        }
    }
}
