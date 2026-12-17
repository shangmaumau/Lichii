// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QListView>
#include <QPersistentModelIndex>
#include "lichii/game/common.h"

class SpotlightCard;
class GameListModel;
class LibraryLoading;

class GameGrid : public QListView {
    Q_OBJECT

public:
    explicit GameGrid(QWidget* parent = nullptr);

    /// How far the viewport reaches up under the library header, so the focus outline of the
    /// first row is not cut off.
    static constexpr int HeaderOverlap = 36;

    void SetModel(GameListModel* model);
    int ApplyFilter(const QString& text, GameListModel* model,
                    Lichii::LibraryPlatform platform = Lichii::LibraryPlatform::All);
    QModelIndex ControllerNeighbor(Qt::Key key);
    QRect CoverFocusRect(const QModelIndex& index, qreal& radius) const;
    void UpdateIconSize();
    void SetLoading(bool loading);
    /// Keeps a row under small tiles for the library folder badge. Call UpdateIconSize after.
    void SetFolderRow(bool shown);

    QModelIndex indexAt(const QPoint& point) const override;
    void scrollTo(const QModelIndex& index, ScrollHint hint = EnsureVisible) override;

signals:
    void PlayRequested(const QModelIndex& game);

protected:
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    bool viewportEvent(QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void updateGeometries() override;
    void scrollContentsBy(int dx, int dy) override;
    void setSelection(const QRect& rect, QItemSelectionModel::SelectionFlags command) override;
    void dataChanged(const QModelIndex& top_left, const QModelIndex& bottom_right,
                     const QList<int>& roles = QList<int>()) override;

private:
    void UpdateHover(const QModelIndex& index);
    void UpdateEffects(const QModelIndex& index);
    void ClipUnderHeader();
    void UpdateLoadingLayout();

    SpotlightCard* m_gameCard = nullptr;
    LibraryLoading* loading_panel = nullptr;
    QPersistentModelIndex pointer_press;
    QPoint pointer_press_position;
    bool pending_play = false;
    QPersistentModelIndex hovered;
};
