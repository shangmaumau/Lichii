// SPDX-FileCopyrightText: Copyright 2026 Lichii contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QAbstractItemView>
#include <QLineEdit>
#include <QTreeView>

#include "lichii/game/game_home.h"
#include "lichii/game/game_list.h"
#include "lichii/game/search_field.h"
#include "qt_common/config/uisettings.h"
#include "qt_common/game_list/game_list_p.h"
#include "qt_common/game_list/model.h"

void GameList::SetSpotlightSearch(QLineEdit* editor) {
    spotlight_search = editor;
    connect(editor, &QLineEdit::textChanged, this, [this](const QString& text) {
        if (spotlight_active) {
            OnTextChanged(text);
        }
    });
}

void GameList::SetSpotlightTreeLayout(bool enabled) {
    spotlight_tree_layout = enabled;
    if (spotlight_active) {
        ResetViewMode();
        RestoreFocus();
    }
}

QString GameList::FilterText() const {
    return spotlight_active && spotlight_search ? spotlight_search->text()
                                                : search_field->filterText();
}

bool GameList::UsesTreeLayout() const {
    return m_isTreeMode;
}

void GameList::SetPlatform(Lichii::LibraryPlatform platform) {
    spotlight_platform = platform;
    OnTextChanged(FilterText());
}

void GameList::SetLibrarySort(Lichii::LibrarySort sort) {
    spotlight_sort = sort;
    using Model = GameListModel;
    using Lichii::LibrarySort;
    int column = Model::COLUMN_NAME;
    Qt::SortOrder order = Qt::AscendingOrder;
    const auto original_role = item_model->sortRole();
    switch (sort) {
    case LibrarySort::Recent: {
        const auto annotate = [&](const auto& self, QStandardItem* parent) -> void {
            for (int row = 0; row < parent->rowCount(); ++row) {
                if (auto* item = parent->child(row)) {
                    auto id = item->data(GameListItemPath::ProgramIdRole).toULongLong();
                    item->setData(UISettings::values.last_played.value(id),
                                  GameListItemPath::LastPlayedRole);
                    self(self, item);
                }
            }
        };
        annotate(annotate, item_model->invisibleRootItem());
        item_model->setSortRole(GameListItemPath::LastPlayedRole);
        order = Qt::DescendingOrder;
        break;
    }
    case LibrarySort::Name:
        break;
    case LibrarySort::PlayTime:
        column = Model::COLUMN_PLAY_TIME;
        order = Qt::DescendingOrder;
        break;
    case LibrarySort::Size:
        column = Model::COLUMN_SIZE;
        order = Qt::DescendingOrder;
        break;
    }
    item_model->sort(column, order);
    item_model->setSortRole(original_role);
    emit LibrarySortChanged(sort == LibrarySort::Recent
                                ? QString{}
                                : item_model->headerData(column, Qt::Horizontal).toString());
    OnTextChanged(FilterText());
}

void GameList::PlaySelected() {
    if (spotlight_active && !library_loading && m_currentView) {
        ValidateEntry(SpotlightSelection());
    }
}

void GameList::PlaySingleResult() {
    if (spotlight_active && !library_loading && spotlight_count == 1) {
        ValidateEntry(GetFilterResult());
    }
}

void GameList::SelectProgram(u64 program_id) {
    if (!spotlight_active || library_loading || !m_currentView) {
        return;
    }
    const auto find = [&](const auto& self, const QModelIndex& parent) -> QModelIndex {
        for (int row = 0; row < item_model->rowCount(parent); ++row) {
            const auto index = item_model->index(row, 0, parent);
            if (index.data(GameListItemPath::ProgramIdRole).toULongLong() == program_id) {
                return index;
            }
            if (const auto found = self(self, index); found.isValid()) {
                return found;
            }
        }
        return {};
    };
    if (const auto index = find(find, {}); index.isValid() && !IsEntryHidden(index)) {
        m_currentView->setCurrentIndex(index);
        m_currentView->scrollTo(index);
        m_currentView->setFocus(Qt::ShortcutFocusReason);
    }
}

void GameList::ShowSelectedGameMenu(const QPoint& position) {
    if (spotlight_active && !library_loading && !IsVerifyingVisibleRows() && m_currentView) {
        ShowContextMenu(SpotlightSelection(), position);
    }
}

void GameList::UpdateSpotlightSelection() {
    if (!spotlight_active || !m_currentView) {
        return;
    }
    emit LibraryChanged(SpotlightSelection(), spotlight_count);
}

QModelIndex GameList::SpotlightSelection() {
    const auto selected = m_currentView->currentIndex().siblingAtColumn(0);
    if (!selected.isValid() || IsEntryHidden(selected) ||
        selected.data(GameListItem::TypeRole).value<GameListItemType>() != GameListItemType::Game) {
        return spotlight_count == 1 ? GetFilterResult() : QModelIndex{};
    }
    return selected;
}

QModelIndex GameList::SelectedGame() const {
    if (!m_currentView) {
        return {};
    }
    const auto index = m_currentView->currentIndex().siblingAtColumn(0);
    if (current_page == home_view && index.isValid()) {
        return home_view->SourceIndex(index);
    }
    return index.data(GameListItem::TypeRole).value<GameListItemType>() == GameListItemType::Game
               ? index
               : QModelIndex{};
}
