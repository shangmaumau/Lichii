// SPDX-FileCopyrightText: Copyright 2026 Lichii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "lichii/util/pointer_feedback.h"

#include <QAbstractButton>
#include <QAbstractItemView>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QGroupBox>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QRadioButton>
#include <QScopedValueRollback>
#include <QSlider>
#include <QStyleOptionButton>
#include <QTabBar>
#include <QTextEdit>

#include "lichii/util/controller_focus.h"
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
            return {FocusCue(widget)};
        }
        return {FocusCue(widget), ButtonDecisionCue(*button)};
    }
    if (auto* group = qobject_cast<QGroupBox*>(&widget)) {
        return group->isCheckable() && ControllerFocus::ControlRect(*group).contains(point)
                   ? PointerHit{Cue::SelectionFocus}
                   : PointerHit{};
    }
    if (auto* menu = qobject_cast<QMenu*>(&widget)) {
        auto* action = menu->actionAt(point);
        if (!action || !action->isEnabled() || action->isSeparator()) {
            return {};
        }
        return {Cue::Move, action->menu() ? std::nullopt : std::optional{Cue::Confirm}, action};
    }
    if (auto* menu_bar = qobject_cast<QMenuBar*>(&widget)) {
        const auto* action = menu_bar->actionAt(point);
        return action && action->isEnabled() ? PointerHit{Cue::Move} : PointerHit{};
    }
    if (auto* tabs = qobject_cast<QTabBar*>(&widget)) {
        const int index = tabs->tabAt(point);
        return index >= 0 && tabs->isTabEnabled(index) ? PointerHit{Cue::Move} : PointerHit{};
    }
    if (auto* view = qobject_cast<QAbstractItemView*>(widget.parentWidget());
        view && view->viewport() == &widget) {
        const auto index = view->indexAt(point);
        if (!index.isValid() || !index.flags().testFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable)) {
            return {};
        }
        const auto popup_confirm = view->window()->windowType() == Qt::Popup
                                       ? std::optional{Cue::Confirm}
                                       : std::nullopt;
        return {FocusCue(*view), popup_confirm, nullptr, index};
    }
    if (qobject_cast<QSlider*>(&widget) || qobject_cast<QComboBox*>(&widget)) {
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
    if (type != QEvent::MouseButtonPress && type != QEvent::MouseButtonDblClick &&
        type != QEvent::MouseButtonRelease) {
        return QApplication::notify(receiver, event);
    }
    const auto& mouse = *static_cast<QMouseEvent*>(event);
    if (auto* popup = activePopupWidget(); !dispatching_popup_dismissal && popup &&
        !HitsPopup(popup, mouse.globalPosition().toPoint())) {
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

    auto* widget = qobject_cast<QWidget*>(receiver);
    if (!widget || mouse.button() != Qt::LeftButton) {
        return QApplication::notify(receiver, event);
    }

    const auto hit = HitAt(*widget, mouse.position().toPoint());
    if (type != QEvent::MouseButtonRelease) {
        pressed_widget = hit.focus ? widget : nullptr;
        pressed_action = hit.action;
        pressed_item = hit.item;
        if (hit.focus) {
            Play(*hit.focus);
        }
        return QApplication::notify(receiver, event);
    }

    const auto* button = qobject_cast<QAbstractButton*>(widget);
    const bool clicked = widget == pressed_widget && hit.action == pressed_action &&
                         hit.item == pressed_item && (!button || button->isDown());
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
