// SPDX-FileCopyrightText: Copyright 2026 Lichii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QApplication>
#include <QPersistentModelIndex>
#include <QPointer>

class QAction;
class QMenuBar;

namespace Lichii::UiFeedback {

class ActionScope;

class PointerFeedbackApplication final : public QApplication {
    Q_OBJECT

public:
    using QApplication::QApplication;
    bool notify(QObject* receiver, QEvent* event) override;

signals:
    void MenuBarPointerActivity(QMenuBar* bar, QPoint global, bool clicked);

private:
    QPointer<QWidget> pressed_widget;
    QPointer<QAction> pressed_action;
    QPersistentModelIndex pressed_item;
    ActionScope* pointer_release = nullptr;
    bool pressed_played = false;
    bool menu_bar_press = false;
    bool dispatching_popup_dismissal = false;
};

} // namespace Lichii::UiFeedback
