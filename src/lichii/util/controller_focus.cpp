// SPDX-FileCopyrightText: Copyright 2026 Lichii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <cstdlib>
#include <optional>
#include <tuple>

#include <QAbstractItemView>
#include <QAbstractSlider>
#include <QApplication>
#include <QGroupBox>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QPersistentModelIndex>
#include <QPointer>
#include <QScrollArea>
#include <QScrollBar>
#include <QSet>
#include <QSlider>
#include <QStyleOptionGroupBox>
#include <QTabBar>
#include <QTabWidget>
#include <QTreeView>
#include <QVariant>

#include "lichii/util/controller_focus.h"

namespace Lichii::ControllerFocus {
namespace {

QRect InScope(const QWidget& widget, const QWidget& scope) {
    return ControlRect(widget).translated(widget.mapToGlobal(QPoint{}) - scope.mapToGlobal(QPoint{}));
}

} // namespace

bool IsControllerMode() {
    return qApp && qApp->property(ControllerInputProperty).toBool();
}

RowStep StepAcrossRow(int current, int count, int step, bool repeated) {
    if (count == 0) {
        return {-1};
    }
    if (current < 0) {
        return {0};
    }
    const int next = current + step;
    if (next >= 0 && next < count) {
        return {next};
    }
    return repeated || count == 1 ? RowStep{current}
                                   : RowStep{next < 0 ? count - 1 : 0, true};
}

NavigationState::NavigationState(QWidget* target) : widget(target) {
    if (auto* area = qobject_cast<QAbstractScrollArea*>(target)) {
        scroll = {area->horizontalScrollBar()->value(), area->verticalScrollBar()->value()};
    }
    if (auto* view = qobject_cast<QAbstractItemView*>(target)) {
        item = view->currentIndex();
        const auto* tree = qobject_cast<const QTreeView*>(view);
        expanded = tree && tree->isExpanded(item);
    } else if (auto* tabs = qobject_cast<QTabBar*>(target)) {
        tab = tabs->currentIndex();
    } else if (auto* slider = qobject_cast<QAbstractSlider*>(target)) {
        value = slider->value();
    }
}

QWidget* ResolveWindow(QWidget* active, QWidget* modal, QWidget* popup) {
    auto* owner = popup;
    while (owner && owner->windowType() == Qt::Popup) {
        owner = owner->parentWidget() ? owner->parentWidget()->window() : nullptr;
    }
    auto* front = owner ? owner : active;
    if (!front || !front->isVisible() || !front->isEnabled()) {
        return modal;
    }
    if (modal) {
        for (auto* ancestor = front; ancestor; ancestor = ancestor->parentWidget()) {
            if (ancestor == modal) {
                return front;
            }
        }
        return modal;
    }
    return front;
}

QMenuBar* MenuBarForPopup(const QWidget* popup, QAction** root) {
    const auto* menu = qobject_cast<const QMenu*>(popup);
    QSet<const QMenu*> visited;
    while (menu && !visited.contains(menu)) {
        visited.insert(menu);
        auto* action = menu->menuAction();
        const auto owners = action->associatedObjects();
        const QMenu* parent_menu = nullptr;
        for (auto* owner : owners) {
            if (auto* bar = qobject_cast<QMenuBar*>(owner); bar && bar->isVisible()) {
                if (root) {
                    *root = action;
                }
                return bar;
            }
            if (auto* parent = qobject_cast<QMenu*>(owner); parent && parent != menu) {
                parent_menu = parent;
            }
        }
        menu = parent_menu ? parent_menu : qobject_cast<const QMenu*>(menu->parentWidget());
    }
    return nullptr;
}

bool IsControl(const QWidget& widget) {
    if (widget.isWindow() || !widget.isVisible() || !widget.isEnabled() ||
        widget.focusPolicy() == Qt::NoFocus || widget.focusProxy() ||
        qobject_cast<const QScrollArea*>(&widget)) {
        return false;
    }
    if (const auto* group = qobject_cast<const QGroupBox*>(&widget)) {
        return group->isCheckable();
    }
    const auto* line = qobject_cast<const QLineEdit*>(&widget);
    return !line || !line->isReadOnly();
}

bool IsPointerControl(const QWidget& widget) {
    return IsControl(widget) || (widget.isVisible() && widget.isEnabled() &&
                                 widget.property(PointerControlProperty).toBool());
}

QList<QMenu*> MenuChain(QMenu* popup) {
    QList<QMenu*> chain;
    while (popup && popup->isVisible() && !chain.contains(popup)) {
        chain.append(popup);
        auto* parent = qobject_cast<QMenu*>(popup->parentWidget());
        for (auto* owner : popup->menuAction()->associatedObjects()) {
            if (auto* menu = qobject_cast<QMenu*>(owner);
                menu && menu != popup && menu->isVisible() &&
                menu->activeAction() == popup->menuAction()) {
                parent = menu;
                break;
            }
        }
        popup = parent;
    }
    return chain;
}

QRect ControlRect(const QWidget& widget) {
    const auto* group = qobject_cast<const QGroupBox*>(&widget);
    if (!group || !group->isCheckable()) {
        return widget.rect();
    }
    QStyleOptionGroupBox option;
    option.initFrom(group);
    option.text = group->title();
    option.textAlignment = group->alignment();
    option.subControls = QStyle::SC_GroupBoxCheckBox | QStyle::SC_GroupBoxLabel |
                         QStyle::SC_GroupBoxContents | QStyle::SC_GroupBoxFrame;
    option.state |= group->isChecked() ? QStyle::State_On : QStyle::State_Off;
    if (group->isFlat()) {
        option.features |= QStyleOptionFrame::Flat;
    }
    const auto indicator = group->style()->subControlRect(QStyle::CC_GroupBox, &option,
                                                           QStyle::SC_GroupBoxCheckBox, group);
    const auto title = group->style()->subControlRect(QStyle::CC_GroupBox, &option,
                                                       QStyle::SC_GroupBoxLabel, group);
    return indicator.united(title).adjusted(-2, -2, 2, 2).intersected(widget.rect());
}

QTabBar* ShoulderTabBar(QWidget& window, bool secondary) {
    QTabBar* primary = nullptr;
    int shallowest = 0;
    for (auto* tabs : window.findChildren<QTabBar*>()) {
        if (tabs->window() != &window || !tabs->isVisible() || !tabs->isEnabled()) {
            continue;
        }
        int depth = 0;
        for (auto* ancestor = tabs->parentWidget(); ancestor != &window;
             ancestor = ancestor->parentWidget()) {
            ++depth;
        }
        if (!primary || depth < shallowest) {
            primary = tabs;
            shallowest = depth;
        }
    }
    if (!secondary || !primary) {
        return primary;
    }
    auto* pages = qobject_cast<QTabWidget*>(primary->parentWidget());
    auto* page = pages ? pages->currentWidget() : nullptr;
    if (page) {
        for (auto* tabs : page->findChildren<QTabBar*>()) {
            if (tabs->window() == &window && tabs->isVisible() && tabs->isEnabled()) {
                return tabs;
            }
        }
    }
    return nullptr;
}

bool StepTab(QTabBar& tabs, int step) {
    const int count = tabs.count();
    const int current = tabs.currentIndex();
    for (int offset = 1; offset < count; ++offset) {
        const int next = (current + step * offset + count) % count;
        if (tabs.isTabVisible(next) && tabs.isTabEnabled(next)) {
            tabs.setCurrentIndex(next);
            Focus(tabs);
            return true;
        }
    }
    return false;
}

QList<QWidget*> Controls(const QWidget& scope) {
    QList<QWidget*> controls;
    for (auto* widget = scope.nextInFocusChain(); widget != &scope;
         widget = widget->nextInFocusChain()) {
        if (widget->window() == scope.window() && scope.isAncestorOf(widget) && IsControl(*widget)) {
            controls.append(widget);
        }
    }
    return controls;
}

QWidget* ClosestDirectionalControl(const QWidget& pointer_control) {
    for (auto* scope = pointer_control.parentWidget(); scope; scope = scope->parentWidget()) {
        const auto origin = InScope(pointer_control, *scope);
        const auto controls = Controls(*scope);
        const auto distance = [&](const QWidget* widget) {
            const auto target = InScope(*widget, *scope);
            const int dx = std::max({0, target.left() - origin.right(), origin.left() - target.right()});
            const int dy = std::max({0, target.top() - origin.bottom(), origin.top() - target.bottom()});
            return std::tuple{qint64{dx} * dx + qint64{dy} * dy,
                              (target.center() - origin.center()).manhattanLength()};
        };
        const auto closest = std::min_element(controls.begin(), controls.end(),
                                              [&](auto* a, auto* b) { return distance(a) < distance(b); });
        if (closest != controls.end()) {
            return *closest;
        }
        if (scope->isWindow()) {
            break;
        }
    }
    return nullptr;
}

void Focus(QWidget& widget, Qt::FocusReason reason) {
    const QPointer<QWidget> focused(&widget);
    widget.setFocus(reason);
    for (auto* parent = focused ? focused->parentWidget() : nullptr; parent && focused;
         parent = parent->parentWidget()) {
        if (auto* scroller = qobject_cast<QScrollArea*>(parent)) {
            scroller->ensureWidgetVisible(focused);
        }
        if (parent->isWindow()) {
            break;
        }
    }
}

bool Move(QWidget& scope, QWidget* current, Qt::Key key) {
    const auto controls = Controls(scope);
    if (controls.isEmpty()) {
        return false;
    }
    const bool in_scope = current && current->window() == scope.window() &&
                          (current == &scope || scope.isAncestorOf(current));
    if (key == Qt::Key_Tab || key == Qt::Key_Backtab) {
        const bool forward = key == Qt::Key_Tab;
        auto* next = in_scope ? current : &scope;
        do {
            next = forward ? next->nextInFocusChain() : next->previousInFocusChain();
            if (controls.contains(next)) {
                Focus(*next, forward ? Qt::TabFocusReason : Qt::BacktabFocusReason);
                return true;
            }
        } while (next != current && next != &scope);
        Focus(*(forward ? controls.front() : controls.back()));
        return true;
    }
    if (!in_scope || current == &scope) {
        Focus(*controls.front());
        return true;
    }
    if (auto* best = DirectionalTarget(scope, *current, key)) {
        Focus(*best);
        return true;
    }
    return false;
}

QWidget* DirectionalTarget(const QWidget& scope, const QWidget& current, Qt::Key key,
                           bool aligned_only) {
    const bool horizontal = key == Qt::Key_Left || key == Qt::Key_Right;
    const int direction = key == Qt::Key_Left || key == Qt::Key_Up ? -1 : 1;
    const QRect origin = InScope(current, scope);
    QWidget* best = nullptr;
    std::optional<std::tuple<bool, int, int, int>> best_score;
    for (auto* candidate : Controls(scope)) {
        if (candidate == &current || (candidate->isAncestorOf(&current) &&
                                      !qobject_cast<const QGroupBox*>(candidate))) {
            continue;
        }
        const QRect target = InScope(*candidate, scope);
        const QPoint delta = target.center() - origin.center();
        const int forward = direction * (horizontal ? delta.x() : delta.y());
        if (forward <= 0) {
            continue;
        }
        const int cross_gap =
            horizontal ? std::max({0, target.top() - origin.bottom(), origin.top() - target.bottom()})
                       : std::max({0, target.left() - origin.right(), origin.left() - target.right()});
        const int across = std::abs(horizontal ? delta.y() : delta.x());
        const int row_tolerance = std::clamp(std::max(origin.height(), target.height()) * 3 / 4,
                                             10, 32);
        const bool off_row = horizontal && across > row_tolerance;
        if (aligned_only && off_row) {
            continue;
        }
        const int distance = horizontal && !off_row ? forward + 2 * across
                                                    : forward + 3 * cross_gap;
        const auto score = std::tuple{off_row, distance, across, forward};
        if (!best_score || score < *best_score) {
            best = candidate;
            best_score = score;
        }
    }
    return best;
}

void StepSlider(QSlider& slider, bool increase) {
    const int value = slider.value();
    if (value == (increase ? slider.maximum() : slider.minimum())) {
        return;
    }
    const bool tracking = slider.hasTracking();
    slider.setTracking(false);
    slider.setSliderPosition(value + (increase ? 1 : -1));
    slider.setTracking(tracking);
    slider.triggerAction(QAbstractSlider::SliderMove);
}

bool MoveInControl(QWidget& widget, Qt::Key key, bool repeated) {
    const bool horizontal = key == Qt::Key_Left || key == Qt::Key_Right;
    if (auto* tree = qobject_cast<QTreeView*>(&widget);
        horizontal && tree && tree->property(ItemColumnNavigationProperty).toBool()) {
        const auto current = tree->currentIndex();
        if (current.isValid() && !tree->model()->hasChildren(current)) {
            const bool forward = (key == Qt::Key_Right) != tree->isRightToLeft();
            const auto next = current.siblingAtColumn(current.column() + (forward ? 1 : -1));
            if (!next.isValid() || tree->isColumnHidden(next.column()) ||
                !next.flags().testFlag(Qt::ItemIsEnabled)) {
                return repeated;
            }
            tree->setCurrentIndex(next);
            return true;
        }
    }
    if (widget.property("controllerNativeDirection").toBool() ||
        (horizontal && widget.property("controllerHorizontalDirection").toBool())) {
        return SendKey(&widget, key, repeated);
    }
    if (auto* tabs = qobject_cast<QTabBar*>(&widget)) {
        if (!horizontal) {
            return false;
        }
        const NavigationState previous(tabs);
        const QPointer<QTabBar> guard(tabs);
        SendKey(tabs, key, repeated);
        return !guard || NavigationState(guard) != previous;
    }
    if (auto* slider = qobject_cast<QSlider*>(&widget)) {
        if (horizontal != (slider->orientation() == Qt::Horizontal)) {
            return false;
        }
        bool increase = key == Qt::Key_Right || key == Qt::Key_Up;
        if (horizontal && slider->isRightToLeft()) {
            increase = !increase;
        }
        StepSlider(*slider, increase != slider->invertedControls());
        return true;
    }
    if (auto* slider = qobject_cast<QAbstractSlider*>(&widget)) {
        return horizontal == (slider->orientation() == Qt::Horizontal) &&
               SendKey(slider, key, repeated);
    }
    auto* area = qobject_cast<QAbstractScrollArea*>(&widget);
    if (!area || qobject_cast<QScrollArea*>(area)) {
        return false;
    }
    const NavigationState previous(area);
    const QPointer<QAbstractScrollArea> guard(area);
    auto* focus = QApplication::focusWidget();
    if (!SendKey(area, key, repeated)) {
        return repeated && qobject_cast<QAbstractItemView*>(guard.data());
    }
    return !guard || QApplication::focusWidget() != focus || repeated ||
           NavigationState(guard) != previous;
}

bool SendKey(QWidget* target, Qt::Key key, bool repeated, Qt::KeyboardModifiers modifiers) {
    const QPointer<QWidget> guard(target);
    QKeyEvent press(QEvent::KeyPress, key, modifiers, {}, repeated);
    QApplication::sendEvent(target, &press);
    if (guard) {
        QKeyEvent release(QEvent::KeyRelease, key, modifiers, {}, repeated);
        QApplication::sendEvent(guard, &release);
    }
    return press.isAccepted();
}

} // namespace Lichii::ControllerFocus
