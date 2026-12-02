// SPDX-FileCopyrightText: Copyright 2026 Lichii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "lichii/util/pointer_feedback.h"

#include <QAbstractButton>
#include <QAbstractItemView>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QRadioButton>
#include <QScopedValueRollback>
#include <QStyleOptionButton>
#include <QTextEdit>

#include "lichii/util/interaction_feedback.h"

namespace Lichii::UiFeedback {
namespace {

struct PointerHit {
    std::optional<Cue> focus;
    std::optional<Cue> decide;
    QAction* action = nullptr;
    QModelIndex item;
};

bool HitsPopup(const QWidget* popup, QPoint global_position) {
    while (popup && popup->windowType() == Qt::Popup) {
        if (popup->rect().contains(popup->mapFromGlobal(global_position))) {
            return true;
        }
        const auto* parent = popup->parentWidget();
        popup = parent ? parent->window() : nullptr;
    }
    return false;
}

QMenuBar* MenuBarForPopup(QWidget* popup) {
    for (auto* parent = popup->parentWidget(); parent; parent = parent->parentWidget()) {
        if (auto* bar = qobject_cast<QMenuBar*>(parent)) {
            return bar;
        }
    }
    return nullptr;
}

bool HitsButton(QAbstractButton& button, QPoint point) {
    const auto element = qobject_cast<QCheckBox*>(&button)      ? QStyle::SE_CheckBoxClickRect
                         : qobject_cast<QRadioButton*>(&button) ? QStyle::SE_RadioButtonClickRect
                                                                : QStyle::SE_CustomBase;
    if (element == QStyle::SE_CustomBase) {
        return button.rect().contains(point);
    }
    QStyleOptionButton option;
    option.initFrom(&button);
    option.text = button.text();
    option.icon = button.icon();
    option.iconSize = button.iconSize();
    return button.style()->subElementRect(element, &option, &button).contains(point);
}

PointerHit HitAt(QWidget& widget, QPoint point) {
    if (!widget.isEnabled() || !widget.rect().contains(point)) {
        return {};
    }
    for (auto* ancestor = &widget; ancestor; ancestor = ancestor->parentWidget()) {
        if (ancestor->property(PointerFeedbackManagedProperty).toBool()) {
            return {};
        }
        if (ancestor->isWindow()) {
            break;
        }
    }

    if (auto* button = qobject_cast<QAbstractButton*>(&widget)) {
        if (!HitsButton(*button, point)) {
            return {};
        }
        if (qobject_cast<QCheckBox*>(button) || qobject_cast<QRadioButton*>(button)) {
            return {};
        }
        return {std::nullopt, ButtonDecisionCue(*button)};
    }
    if (auto* menu = qobject_cast<QMenu*>(&widget)) {
        auto* action = menu->actionAt(point);
        if (!action || !action->isEnabled() || action->isSeparator()) {
            return {};
        }
        return {std::nullopt, action->menu() ? std::nullopt : std::optional{Cue::Confirm}, action};
    }
    if (auto* view = qobject_cast<QAbstractItemView*>(widget.parentWidget());
        view && view->viewport() == &widget) {
        const auto index = view->indexAt(point);
        if (!index.isValid() || !index.flags().testFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable)) {
            return {};
        }
        const auto cue =
            view->window()->windowType() == Qt::Popup ? Cue::Confirm : FocusCue(*view);
        return {std::nullopt, cue, nullptr, index};
    }
    if (qobject_cast<QComboBox*>(&widget)) {
        return {Cue::SelectionFocus};
    }
    if (const auto* line = qobject_cast<QLineEdit*>(&widget); line && !line->isReadOnly()) {
        return {Cue::CursorTouch};
    }
    if (auto* text = qobject_cast<QTextEdit*>(widget.parentWidget());
        text && text->viewport() == &widget && !text->isReadOnly()) {
        return {Cue::CursorTouch};
    }
    if (auto* text = qobject_cast<QPlainTextEdit*>(widget.parentWidget());
        text && text->viewport() == &widget && !text->isReadOnly()) {
        return {Cue::CursorTouch};
    }
    return {};
}

} // namespace

bool PointerFeedbackApplication::notify(QObject* receiver, QEvent* event) {
    if (event->type() == QEvent::Show && receiver->isWidgetType()) {
        if (auto* dialog = qobject_cast<QDialog*>(receiver);
            dialog && dialog->isWindow() && pointer_release) {
            pointer_release->FlushFallback();
        }
    }

    const auto type = event->type();
    if (type != QEvent::MouseMove && type != QEvent::MouseButtonPress &&
        type != QEvent::MouseButtonDblClick &&
        type != QEvent::MouseButtonRelease) {
        return QApplication::notify(receiver, event);
    }
    const auto& mouse = *static_cast<QMouseEvent*>(event);
    if (menu_bar_press && type == QEvent::MouseButtonRelease && mouse.button() == Qt::LeftButton) {
        menu_bar_press = false;
        return true;
    }
    if (type == QEvent::MouseButtonPress && mouse.button() == Qt::LeftButton) {
        menu_bar_press = false;
    }
    if (auto* popup = activePopupWidget(); !dispatching_popup_dismissal && popup &&
        !HitsPopup(popup, mouse.globalPosition().toPoint())) {
        if (auto* bar = MenuBarForPopup(popup); bar && bar->isVisible()) {
            const auto point = bar->mapFromGlobal(mouse.globalPosition().toPoint());
            auto* action = bar->rect().contains(point) ? bar->actionAt(point) : nullptr;
            if (action && action->isEnabled() && action->menu()) {
                if (type == QEvent::MouseMove) {
                    return true;
                }
                if (type != QEvent::MouseButtonRelease && mouse.button() == Qt::LeftButton) {
                    menu_bar_press = true;
                    const QPointer<QMenu> next(action->menu());
                    const bool close = next == popup || next->isAncestorOf(popup);
                    for (auto* active = activePopupWidget();
                         active && MenuBarForPopup(active) == bar && active->isVisible();
                         active = activePopupWidget()) {
                        if (!active->close() || activePopupWidget() == active) {
                            break;
                        }
                    }
                    bar->setActiveAction(close ? nullptr : action);
                    if (close) {
                        Play(Cue::Back);
                    } else if (next && !next->isVisible()) {
                        next->popup(bar->mapToGlobal(bar->actionGeometry(action).bottomLeft() +
                                                    QPoint(0, 1)));
                    }
                    return true;
                }
            }
        }
        if (type == QEvent::MouseMove) {
            return QApplication::notify(receiver, event);
        }
        const QPointer<QWidget> pending_popup(popup);
        const QScopedValueRollback dispatching(dispatching_popup_dismissal, true);
        pressed_widget.clear();
        pressed_action.clear();
        pressed_item = QModelIndex{};
        ActionScope scope;
        const bool handled = QApplication::notify(receiver, event);
        if ((!pending_popup || !pending_popup->isVisible()) && !activePopupWidget()) {
            scope.Fallback(Cue::Back);
        }
        return handled;
    }
    if (type == QEvent::MouseMove) {
        return QApplication::notify(receiver, event);
    }

    auto* widget = qobject_cast<QWidget*>(receiver);
    if (!widget || mouse.button() != Qt::LeftButton) {
        return QApplication::notify(receiver, event);
    }

    const auto hit = HitAt(*widget, mouse.position().toPoint());
    if (type != QEvent::MouseButtonRelease) {
        pressed_widget = hit.decide ? widget : nullptr;
        pressed_action = hit.action;
        pressed_item = hit.item;
        ActionScope scope;
        if (hit.focus) {
            scope.Fallback(*hit.focus);
        }
        const bool handled = QApplication::notify(receiver, event);
        scope.FlushFallback();
        pressed_played = scope.Played();
        return handled;
    }

    const auto* button = qobject_cast<QAbstractButton*>(widget);
    const bool clicked = !pressed_played && widget == pressed_widget &&
                         hit.action == pressed_action && hit.item == pressed_item &&
                         (!button || button->isDown());
    pressed_played = false;
    pressed_widget.clear();
    pressed_action.clear();
    pressed_item = QModelIndex{};
    if (!clicked || !hit.decide) {
        return QApplication::notify(receiver, event);
    }
    ActionScope scope;
    const QScopedValueRollback release_scope(pointer_release, &scope);
    scope.Fallback(*hit.decide);
    return QApplication::notify(receiver, event);
}

} // namespace Lichii::UiFeedback
