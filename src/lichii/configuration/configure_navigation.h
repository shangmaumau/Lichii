// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <algorithm>
#include <QApplication>
#include <QDialogButtonBox>
#include <QListWidget>
#include <QScrollArea>
#include <QTabBar>
#include <QTabWidget>
#include <QTreeView>

#include "lichii/util/controller_focus.h"
#include "lichii/util/interaction_feedback.h"

namespace ConfigurationShared {

inline bool NavigateSettings(Qt::Key key, QTabWidget& pages, QDialogButtonBox& buttons,
                             QListWidget* categories = nullptr) {
    namespace Focus = Lichii::ControllerFocus;
    auto* focus = QApplication::focusWidget();
    auto* tabs = pages.tabBar();
    const bool confirm = key == Qt::Key_Enter || key == Qt::Key_Return;
    if (categories && key == Qt::Key_Escape && focus != categories) {
        categories->setFocus();
        return true;
    }

    auto* focused_tabs = qobject_cast<QTabBar*>(focus);
    if (focused_tabs && (key == Qt::Key_Left || key == Qt::Key_Right)) {
        if (Focus::StepTab(*focused_tabs, key == Qt::Key_Left ? -1 : 1)) {
            Lichii::UiFeedback::Play(Lichii::UiFeedback::Cue::Tab);
        }
        return true;
    }

    if (categories && focus == categories) {
        if (key == Qt::Key_Right || confirm) {
            tabs->setFocus();
            return true;
        }
        return false;
    }
    if (focus == tabs && key == Qt::Key_Up) {
        if (categories) {
            categories->setFocus();
        }
        return categories != nullptr;
    }
    if (key != Qt::Key_Up && key != Qt::Key_Down && !(focused_tabs && confirm)) {
        return false;
    }

    const bool forward = key != Qt::Key_Up;
    if (auto* list = qobject_cast<QAbstractItemView*>(focus); list && list->model()) {
        const auto index = list->currentIndex();
        const auto* tree = qobject_cast<QTreeView*>(list);
        const auto next = tree ? (forward ? tree->indexBelow(index) : tree->indexAbove(index))
                               : index.siblingAtRow(index.row() + (forward ? 1 : -1));
        if (next.isValid() || (!index.isValid() && list->model()->rowCount(list->rootIndex()) > 0)) {
            return false;
        }
    }

    auto* inner_tabs = Focus::ShoulderTabBar(*pages.window(), true);
    auto* page = pages.currentWidget();
    if (inner_tabs) {
        if (auto* inner_pages = qobject_cast<QTabWidget*>(inner_tabs->parentWidget())) {
            page = inner_pages->currentWidget();
        }
    }
    if (auto* scroll = qobject_cast<QScrollArea*>(page)) {
        page = scroll->widget();
    }
    if (focus == tabs && inner_tabs && forward) {
        Focus::Focus(*inner_tabs);
        return true;
    }
    if (focus && focus == inner_tabs && !forward) {
        Focus::Focus(*tabs);
        return true;
    }
    if (!focus || !page || (!focused_tabs && !page->isAncestorOf(focus) &&
                            !buttons.isAncestorOf(focus))) {
        return false;
    }
    if (auto* next = Focus::DirectionalTarget(*page, *focus, forward ? Qt::Key_Down : Qt::Key_Up)) {
        Focus::Focus(*next);
    } else if (!forward) {
        Focus::Focus(*(inner_tabs ? inner_tabs : tabs));
    } else if (auto* next = Focus::DirectionalTarget(buttons, *focus, Qt::Key_Down)) {
        Focus::Focus(*next);
    }
    return true;
}

} // namespace ConfigurationShared
