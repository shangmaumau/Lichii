// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <optional>

#include <QHash>
#include <QPersistentModelIndex>
#include <QPixmap>
#include <QTreeView>
#include "lichii/game/common.h"

class QPainter;
class QVariantAnimation;
class GameListModel;

class GameTree : public QTreeView {
    Q_OBJECT

public:
    explicit GameTree(QWidget* parent = nullptr);

    void SetModel(GameListModel* model);
    void UpdateIconSize();
    QModelIndex ControllerRow(bool forward, bool from_edge = false);
    bool HandleControllerFolder(Qt::Key key, bool repeated);
    bool FocusSortHeader();
    bool HandleSortHeader(Qt::Key key);
    QRect SortSectionRect(int section) const;
    int FocusedSortSection() const;
    QModelIndex indexAt(const QPoint& point) const override;
    bool IsFolderBlankAt(const QPoint& point) const;
    QRect CoverRect(const QModelIndex& index) const;
    QRect FolderRect(const QModelIndex& index) const;
    QRect AddDirectoryRect(const QModelIndex& index) const;

    QModelIndex GetFilterResult() const;
    int FilterClosedResultCount(GameListModel* model);
    void ApplyFilter(const QString& edit_filter_text, GameListModel* model,
                     Lichii::LibraryPlatform platform = Lichii::LibraryPlatform::All);

    void SaveInterfaceLayout();
    void LoadInterfaceLayout();

    void UpdateColumnVisibility(GameListModel* model);

protected:
    bool viewportEvent(QEvent* event) override;
    void drawRow(QPainter* painter, const QStyleOptionViewItem& option,
                 const QModelIndex& index) const override;
    void drawBranches(QPainter* painter, const QRect& rect,
                      const QModelIndex& index) const override;
    void currentChanged(const QModelIndex& current, const QModelIndex& previous) override;

private:
    struct FolderPosition {
        QPersistentModelIndex folder;
        QPersistentModelIndex row;
        int top;
    };

    void AnimateArrow(const QModelIndex& index, bool expanded);
    void ClearArrowAnimations();
    void RevealSortSection();

    QHash<QPersistentModelIndex, qreal> arrow_angles;
    QHash<QPersistentModelIndex, QVariantAnimation*> arrow_animations;
    std::optional<FolderPosition> folded_position;
    int sort_section = -1;
    bool pointer_folder_action = false;

signals:
    void ItemExpandedChanged(const QModelIndex& item);
    void FilterResultReady(int visible, int total);

private slots:
    void OnItemExpanded(const QModelIndex& item);
};
