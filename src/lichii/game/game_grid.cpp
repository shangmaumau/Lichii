// SPDX-FileCopyrightText: Copyright 2026 Lichii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <QMouseEvent>
#include <QToolTip>

#include "lichii/game/spotlight_card.h"
#include "lichii/game/game_grid.h"
#include "lichii/spotlight/nextendo_live.h"
#include "qt_common/game_list/model.h"

GameGrid::GameGrid(QWidget* parent, Mode mode_)
    : QListView(parent), m_gameCard(new SpotlightCard(this)), mode(mode_) {
    setItemDelegate(m_gameCard);
    setViewMode(QListView::IconMode);
    setMovement(QListView::Static);
    setResizeMode(QListView::Adjust);
    setUniformItemSizes(true);
    setSelectionMode(QAbstractItemView::SingleSelection);
    setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    if (mode == Mode::Grid) {
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    }
    setEditTriggers(QAbstractItemView::NoEditTriggers);
    setContextMenuPolicy(Qt::CustomContextMenu);
    setFlow(QListView::LeftToRight);
    setWrapping(mode == Mode::Grid);
    setViewportMargins(0, 0, 32, 0);
    setObjectName(mode == Mode::Grid ? QStringLiteral("spotlightGrid")
                                     : QStringLiteral("spotlightCarousel"));
    UpdateIconSize();
    connect(&Spotlight::NextendoLive::Instance(), &Spotlight::NextendoLive::Changed, viewport(),
            qOverload<>(&QWidget::update));
}

void GameGrid::SetModel(GameListModel* model) {
    QListView::setModel(model);
    UpdateIconSize();
}

int GameGrid::ApplyFilter(const QString& edit_filter_text, GameListModel* model,
                          Lichii::LibraryPlatform platform) {
    int row_count = model->rowCount();
    int shown = 0;

    for (int i = 0; i < row_count; ++i) {
        QStandardItem* item = model->item(i, 0);
        if (!item)
            continue;

        const bool matches = Lichii::FilterMatches(edit_filter_text, item, platform);
        setRowHidden(i, !matches);
        shown += matches ? 1 : 0;
    }

    // Return activates the current game, so don't leave it on one the search hid.
    if (currentIndex().isValid() && isRowHidden(currentIndex().row())) {
        QModelIndex first_shown;
        for (int i = 0; i < row_count && !first_shown.isValid(); ++i) {
            if (!isRowHidden(i)) {
                first_shown = model->index(i, 0);
            }
        }
        setCurrentIndex(first_shown);
    }
    return shown;
}

QModelIndex GameGrid::ControllerRow(bool forward) {
    return moveCursor(forward ? MoveDown : MoveUp, Qt::NoModifier);
}

void GameGrid::SetHeaderOverlap(bool enabled) {
    header_overlap = enabled;
    ClipUnderHeader();
}

void GameGrid::UpdateIconSize() {
    const QSize cell = m_gameCard->UpdateSize(viewport()->size(), mode == Mode::Carousel);
    if (gridSize() != cell) {
        setGridSize(cell);
    }
    viewport()->update();
}

void GameGrid::SetFolderRow(bool shown) {
    m_gameCard->SetFolderRow(shown);
}

QModelIndex GameGrid::indexAt(const QPoint& point) const {
    const QModelIndex index =
        QListView::indexAt(point - QPoint(SpotlightCard::HitShift, SpotlightCard::HitShift));
    return index.isValid() && m_gameCard->HitTest(point, visualRect(index)) ? index : QModelIndex{};
}

void GameGrid::setSelection(const QRect& rect, QItemSelectionModel::SelectionFlags command) {
    const QModelIndex index = indexAt(rect.center());
    if (index.isValid()) {
        QListView::setSelection(QRect(visualRect(index).center(), QSize(1, 1)), command);
    }
}

void GameGrid::UpdateEffects(const QModelIndex& index) {
    if (index.isValid()) {
        constexpr int margin = SpotlightCard::EffectMargin;
        viewport()->update(visualRect(index).adjusted(-margin, -margin, margin, margin));
    }
}

void GameGrid::dataChanged(const QModelIndex& top_left, const QModelIndex& bottom_right,
                           const QList<int>& roles) {
    QListView::dataChanged(top_left, bottom_right, roles);
    viewport()->update();
}

void GameGrid::currentChanged(const QModelIndex& current, const QModelIndex& previous) {
    QListView::currentChanged(current, previous);
    UpdateEffects(previous);
    UpdateEffects(current);
}

bool GameGrid::viewportEvent(QEvent* event) {
    switch (event->type()) {
    case QEvent::ToolTip: {
        const auto* help = static_cast<QHelpEvent*>(event);
        const QModelIndex index = indexAt(help->pos());
        const QString tip = index.isValid()
                                ? m_gameCard->ToolTip(help->pos(), visualRect(index), index)
                                : QString{};
        if (tip.isEmpty()) {
            QToolTip::hideText();
        } else {
            QToolTip::showText(help->globalPos(), tip, viewport());
        }
        return true;
    }
    case QEvent::HoverEnter:
    case QEvent::HoverMove:
    case QEvent::HoverLeave:
    case QEvent::Leave: {
        const QModelIndex index =
            event->type() == QEvent::HoverEnter || event->type() == QEvent::HoverMove
                ? indexAt(static_cast<QHoverEvent*>(event)->position().toPoint())
                : QModelIndex{};
        if (index != hovered) {
            UpdateEffects(hovered);
            UpdateEffects(index);
            hovered = index;
        }
        break;
    }
    default:
        break;
    }
    return QListView::viewportEvent(event);
}

void GameGrid::paintEvent(QPaintEvent* event) {
    QPaintEvent reach(event->rect().adjusted(-SpotlightCard::HitShift, -SpotlightCard::HitShift, 0, 0));
    QListView::paintEvent(&reach);
}

void GameGrid::resizeEvent(QResizeEvent* event) {
    QListView::resizeEvent(event);
    UpdateIconSize();
    ClipUnderHeader();
}

void GameGrid::scrollContentsBy(int dx, int dy) {
    QListView::scrollContentsBy(dx, dy);
    ClipUnderHeader();
}

// Once scrolled, tiles stop at the header's bottom edge instead of sliding under its text; at the
// top the first row's glow still reaches up under the header.
void GameGrid::ClipUnderHeader() {
    if (mode != Mode::Grid) {
        return;
    }
    const int top = header_overlap ? std::min(verticalOffset(), HeaderOverlap) : 0;
    viewport()->setMask(QRegion(0, top, viewport()->width(), viewport()->height() - top));
}

void GameGrid::mousePressEvent(QMouseEvent* event) {
    const auto index = indexAt(event->pos());
    if (event->button() == Qt::LeftButton && index.isValid() &&
        m_gameCard->PlayRect(visualRect(index)).contains(event->pos())) {
        pending_play = index;
    }
    QListView::mousePressEvent(event);
}

void GameGrid::mouseReleaseEvent(QMouseEvent* event) {
    const QModelIndex index = pending_play;
    pending_play = QModelIndex{};
    QListView::mouseReleaseEvent(event);
    if (event->button() == Qt::LeftButton && index.isValid() && index == indexAt(event->pos()) &&
        m_gameCard->PlayRect(visualRect(index)).contains(event->pos())) {
        emit PlayRequested(index);
    }
}
