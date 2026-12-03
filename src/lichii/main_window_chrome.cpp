// SPDX-FileCopyrightText: Copyright 2026 Lichii contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QMenu>
#include <QMenuBar>

#include "lichii/game/library_pages.h"
#include "lichii/main_window.h"
#include "lichii/spotlight/dialog.h"
#include "lichii/spotlight/launcher.h"
#include "lichii/spotlight/menu.h"
#include "lichii/spotlight/top_bar.h"
#include "qt_common/config/uisettings.h"

void MainWindow::InitializeWindowChrome() {
    Spotlight::InstallMenuStyle(*qApp);
    if (Spotlight::ClientFrame()) {
        auto* controls = new Spotlight::WindowDragBar(menuBar());
        auto* row = new QHBoxLayout(controls);
        row->setContentsMargins(7, 0, 10, 0);
        controls->AddWindowControls(row);
        menuBar()->setCornerWidget(controls);
    }
    if (Spotlight::ClientFrame() &&
        (!Spotlight::NativeMainWindowFrame || !Spotlight::SystemRoundsWindows())) {
        window_edges = new Spotlight::FrameEdges(this);
        if (Spotlight::NativeMainWindowFrame) {
            window_edges->setAttribute(Qt::WA_TransparentForMouseEvents);
        }
    }
    connect(menuBar(), &QMenuBar::triggered, this, [this] {
        if (temporary_menu) {
            temporary_menu = false;
            UpdateWindowChrome();
        }
    });
    UpdateWindowChrome();
}

void MainWindow::UpdateWindowChrome() {
    if (!library_pages) {
        return;
    }
    const bool fullscreen = inline_fullscreen || isFullScreen();
    const bool spotlight = library_pages->IsSpotlight() && !library_pages->isHidden();
    const bool show_menu = !fullscreen &&
                           (!Spotlight::HiddenMenuBar ||
                            ((!running_title_bar || running_title_bar->isHidden()) &&
                             (!spotlight || UISettings::values.show_menu_bar.GetValue() ||
                              temporary_menu)));
    menuBar()->setVisible(show_menu);
    if (launcher) {
        launcher->SetHeaderVisible(!Spotlight::HiddenMenuBar || !show_menu);
    }
    if (pin_library_menu) {
        pin_library_menu->setVisible(spotlight);
    }
    if (window_edges) {
        window_edges->setGeometry(rect());
        window_edges->setVisible(!fullscreen && !isMaximized());
        window_edges->raise();
    }
}

bool MainWindow::HandleWindowMenuKey(QObject* watched, QEvent* event) {
    if (watched == this) {
        switch (event->type()) {
        case QEvent::Resize:
        case QEvent::WindowStateChange:
            UpdateWindowChrome();
            break;
        case QEvent::WindowDeactivate:
            alt_menu_pressed = false;
            break;
        default:
            break;
        }
    }
    if (!Spotlight::HiddenMenuBar || !library_pages || !library_pages->IsSpotlight() ||
        library_pages->isHidden() || inline_fullscreen ||
        (event->type() != QEvent::KeyPress && event->type() != QEvent::KeyRelease &&
         event->type() != QEvent::ShortcutOverride)) {
        return false;
    }
    auto* widget = qobject_cast<QWidget*>(watched);
    auto* context = widget ? widget->window() : nullptr;
    while (qobject_cast<QMenu*>(context)) {
        auto* parent = context->parentWidget();
        context = parent ? parent->window() : nullptr;
    }
    if (context != this) {
        return false;
    }
    auto* key = static_cast<QKeyEvent*>(event);
    const bool pinned = UISettings::values.show_menu_bar.GetValue();
    const bool close_menu =
        key->key() == Qt::Key_Escape && temporary_menu && !pinned &&
        !launcher->IsEditingSearch(widget);
    if (event->type() == QEvent::ShortcutOverride && close_menu) {
        event->accept();
        return true;
    }
    if (event->type() == QEvent::KeyPress) {
        if (!key->isAutoRepeat()) {
            alt_menu_pressed = key->key() == Qt::Key_Alt &&
                               (key->modifiers() & ~Qt::AltModifier) == Qt::NoModifier;
        }
        if (close_menu) {
            if (auto* popup = QApplication::activePopupWidget()) {
                popup->close();
            }
            temporary_menu = false;
            UpdateWindowChrome();
            return true;
        }
    } else if (event->type() == QEvent::KeyRelease && key->key() == Qt::Key_Alt &&
               alt_menu_pressed && !key->isAutoRepeat()) {
        alt_menu_pressed = false;
        if (!pinned) {
            temporary_menu = !temporary_menu;
            UpdateWindowChrome();
            return true;
        }
    }
    return false;
}
