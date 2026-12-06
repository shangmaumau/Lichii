// SPDX-FileCopyrightText: Copyright 2026 Lichii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QList>
#include <QPersistentModelIndex>
#include <QPoint>
#include <QPointer>
#include <QRect>
#include <Qt>

class QWidget;
class QTabBar;
class QSlider;
class QAction;
class QMenuBar;
class QMenu;

namespace Lichii::ControllerFocus {

inline constexpr auto ControllerInputProperty = "lichiiControllerInput";
inline constexpr auto PointerControlProperty = "lichiiPointerControl";
inline constexpr auto ItemColumnNavigationProperty = "lichiiItemColumnNavigation";
bool IsControllerMode();

struct NavigationState {
    explicit NavigationState(QWidget* widget = nullptr);

    QPointer<QWidget> widget;
    QPersistentModelIndex item;
    QPoint scroll;
    int tab = -1;
    int value = 0;
    bool expanded = false;

    bool operator==(const NavigationState&) const = default;
};

struct RowStep {
    int index;
    bool wrapped = false;
};

RowStep StepAcrossRow(int current, int count, int step, bool repeated);

QWidget* ResolveWindow(QWidget* active, QWidget* modal, QWidget* popup);
QMenuBar* MenuBarForPopup(const QWidget* popup, QAction** root = nullptr);
QList<QMenu*> MenuChain(QMenu* popup);
bool IsControl(const QWidget& widget);
bool IsPointerControl(const QWidget& widget);
QWidget* ClosestDirectionalControl(const QWidget& pointer_control);
QList<QWidget*> Controls(const QWidget& scope);
QRect ControlRect(const QWidget& widget);
QWidget* DirectionalTarget(const QWidget& scope, const QWidget& current, Qt::Key key,
                           bool aligned_only = false);
QTabBar* ShoulderTabBar(QWidget& window, bool secondary);
bool StepTab(QTabBar& tabs, int step);
void StepSlider(QSlider& slider, bool increase);
void Focus(QWidget& widget, Qt::FocusReason reason = Qt::OtherFocusReason);
bool Move(QWidget& window, QWidget* current, Qt::Key key);
bool MoveInControl(QWidget& widget, Qt::Key key, bool repeated);
bool SendKey(QWidget* target, Qt::Key key, bool repeated = false,
             Qt::KeyboardModifiers modifiers = Qt::NoModifier);

} // namespace Lichii::ControllerFocus
