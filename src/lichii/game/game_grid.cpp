// SPDX-FileCopyrightText: Copyright 2026 Lichii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <cstdlib>
#include <utility>
#include <QApplication>
#include <QMouseEvent>
#include <QStyle>
#include <QScrollBar>
#include <QToolTip>

#include "lichii/game/game_grid.h"
#include "lichii/game/library_loading.h"
#include "lichii/game/spotlight_card.h"
#include "lichii/spotlight/nextendo_live.h"
#include "lichii/util/controller_focus.h"
#include "qt_common/game_list/model.h"

GameGrid::GameGrid(QWidget* parent) : QListView(parent), m_gameCard(new SpotlightCard(this)) {
    setItemDelegate(m_gameCard);
    setViewMode(QListView::IconMode);
    setMovement(QListView::Static);
    setResizeMode(QListView::Adjust);
    setUniformItemSizes(true);
    setSelectionMode(QAbstractItemView::SingleSelection);
    setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setEditTriggers(QAbstractItemView::NoEditTriggers);
    setContextMenuPolicy(Qt::CustomContextMenu);
    setFlow(QListView::LeftToRight);
    setWrapping(true);
    setViewportMargins(0, 0, 32, 0);
    setMouseTracking(true);
    viewport()->setAttribute(Qt::WA_Hover);
    setObjectName(QStringLiteral("spotlightGrid"));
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
    const auto current = currentIndex();
    const int origin = std::max(0, current.row());
    int nearest = -1;

    for (int i = 0; i < row_count; ++i) {
        QStandardItem* item = model->item(i, 0);
        if (!item)
            continue;

        const bool matches = Lichii::FilterMatches(edit_filter_text, item, platform);
        setRowHidden(i, !matches);
        shown += matches ? 1 : 0;
        if (matches && (nearest < 0 || std::abs(i - origin) <= std::abs(nearest - origin))) {
            nearest = i;
        }
    }

    // Return activates the current game, so don't leave it on one the search hid.
    if (current.isValid() ? isRowHidden(current.row()) : hasFocus()) {
        const auto replacement = nearest >= 0 ? model->index(nearest, 0) : QModelIndex{};
        setCurrentIndex(replacement);
        if (hasFocus() && replacement.isValid()) {
            scrollTo(replacement);
        }
    }
    return shown;
}

QModelIndex GameGrid::ControllerNeighbor(Qt::Key key) {
    const bool horizontal = key == Qt::Key_Left || key == Qt::Key_Right;
    const bool forward = key == Qt::Key_Right || key == Qt::Key_Down;
    const auto next = moveCursor(horizontal ? (forward ? MoveRight : MoveLeft)
                                            : (forward ? MoveDown : MoveUp),
                                 Qt::NoModifier);
    const auto current = currentIndex();
    if (!next.isValid() || next == current || !current.isValid()) {
        return {};
    }
    const auto delta = visualRect(next).center() - visualRect(current).center();
    const int distance = horizontal ? delta.x() : delta.y();
    if ((forward ? distance <= 0 : distance >= 0) || (horizontal && delta.y() != 0)) {
        return {};
    }
    return next;
}

QRect GameGrid::CoverFocusRect(const QModelIndex& index, qreal& radius) const {
    return isRowHidden(index.row()) ? QRect{} : m_gameCard->ArtworkRect(visualRect(index), radius);
}

void GameGrid::UpdateIconSize() {
    const QSize cell = m_gameCard->UpdateSize(viewport()->size());
    if (gridSize() != cell) {
        setGridSize(cell);
    }
    UpdateLoadingLayout();
    viewport()->update();
}

void GameGrid::SetLoading(bool loading) {
    if (loading && !loading_panel) {
        loading_panel = new LibraryLoading(viewport());
    }
    if (loading_panel) {
        loading_panel->setVisible(loading);
        if (loading) {
            UpdateIconSize();
        }
    }
}

void GameGrid::UpdateLoadingLayout() {
    if (!loading_panel || loading_panel->isHidden()) {
        return;
    }
    const auto bounds = viewport()->rect();
    loading_panel->setGeometry(bounds);
    const auto cell = gridSize();
    QList<LibraryLoading::Cover> covers;
    if (!cell.isEmpty()) {
        // Icon mode wraps before a cell whose right edge reaches the viewport boundary.
        const int columns = std::max(1, (bounds.width() - 1) / cell.width());
        for (int y = 0; y < bounds.height(); y += cell.height()) {
            for (int column = 0; column < columns; ++column) {
                const QRect tile(QPoint(column * cell.width(), y), cell);
                qreal radius = 0;
                const auto cover = m_gameCard->ArtworkRect(tile, radius);
                if (bounds.intersects(cover)) {
                    covers.append({cover, radius});
                }
            }
        }
    }
    loading_panel->SetCovers(std::move(covers));
}

void GameGrid::SetFolderRow(bool shown) {
    m_gameCard->SetFolderRow(shown);
}

QModelIndex GameGrid::indexAt(const QPoint& point) const {
    const QModelIndex index =
        QListView::indexAt(point - QPoint(SpotlightCard::HitShift, SpotlightCard::HitShift));
    return index.isValid() && m_gameCard->HitTest(point, visualRect(index)) ? index : QModelIndex{};
}

// A tile reaches HitShift past the bottom of its cell, so the view scrolls to the tile instead of
// the cell, and lines rows up with the top edge so the row above is not cut off.
void GameGrid::scrollTo(const QModelIndex& index, ScrollHint hint) {
    const int row = gridSize().height();
    if (hint != EnsureVisible || !index.isValid() || row <= 0) {
        QListView::scrollTo(index, hint);
        return;
    }
    const QRect cell = rectForIndex(index);
    const int first = rectForIndex(model()->index(0, modelColumn(), rootIndex())).top();
    const int bottom = cell.bottom() + 1 + SpotlightCard::HitShift;
    int offset = verticalOffset();
    if (cell.top() < offset) {
        offset = cell.top();
    } else if (bottom > offset + viewport()->height()) {
        const int needed = bottom - viewport()->height() - first;
        offset = std::min(first + (needed + row - 1) / row * row, cell.top());
    }
    verticalScrollBar()->setValue(offset);
}

void GameGrid::updateGeometries() {
    QListView::updateGeometries();
    const int reach = contentsSize().height() + SpotlightCard::HitShift - viewport()->height();
    verticalScrollBar()->setRange(0, std::max(0, reach));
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

void GameGrid::UpdateHover(const QModelIndex& index) {
    if (index != hovered) {
        UpdateEffects(hovered);
        hovered = index;
        UpdateEffects(hovered);
    }
}

void GameGrid::dataChanged(const QModelIndex& top_left, const QModelIndex& bottom_right,
                           const QList<int>& roles) {
    QListView::dataChanged(top_left, bottom_right, roles);
    viewport()->update();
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
        UpdateHover(index);
        break;
    }
    case QEvent::Scroll:
    case QEvent::UngrabMouse:
    case QEvent::Hide:
        pointer_press = QPersistentModelIndex{};
        break;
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
    if (!Lichii::ControllerFocus::IsControllerMode() && viewport()->underMouse()) {
        UpdateHover(indexAt(viewport()->mapFromGlobal(QCursor::pos())));
    }
}

// Once scrolled, tiles stop at the header's bottom edge instead of sliding under its text; at the
// top the first row's outline still reaches up under the header.
void GameGrid::ClipUnderHeader() {
    const int top = std::min(verticalOffset(), HeaderOverlap);
    viewport()->setMask(QRegion(0, top, viewport()->width(), viewport()->height() - top));
}

void GameGrid::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) {
        QListView::mousePressEvent(event);
        return;
    }
    pointer_press_position = event->position().toPoint();
    pointer_press = indexAt(pointer_press_position);
    UpdateHover(pointer_press);
    pending_play = pointer_press.isValid() &&
                   m_gameCard->PlayRect(visualRect(pointer_press)).contains(pointer_press_position);
    event->accept();
}

void GameGrid::mouseMoveEvent(QMouseEvent* event) {
    const auto point = event->position().toPoint();
    if (event->buttons().testFlag(Qt::LeftButton)) {
        if ((point - pointer_press_position).manhattanLength() >= QApplication::startDragDistance()) {
            pointer_press = QPersistentModelIndex{};
        }
        return;
    }
    UpdateHover(indexAt(point));
    QListView::mouseMoveEvent(event);
}

void GameGrid::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) {
        QListView::mouseReleaseEvent(event);
        return;
    }
    const QModelIndex pressed = std::exchange(pointer_press, QPersistentModelIndex{});
    const bool play = std::exchange(pending_play, false);
    const auto point = event->position().toPoint();
    if (pressed.isValid() && pressed == indexAt(point) && pressed.flags().testFlag(Qt::ItemIsEnabled)) {
        setCurrentIndex(pressed);
        setFocus(Qt::MouseFocusReason);
        UpdateHover(pressed);
        if (play && m_gameCard->PlayRect(visualRect(pressed)).contains(point)) {
            emit PlayRequested(pressed);
        } else {
            emit clicked(pressed);
            if (style()->styleHint(QStyle::SH_ItemView_ActivateItemOnSingleClick, nullptr, this) &&
                !pressed.data(GameListItemPath::SuspendedRole).toBool()) {
                emit activated(pressed);
            }
        }
    }
    event->accept();
}

void GameGrid::mouseDoubleClickEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) {
        QListView::mouseDoubleClickEvent(event);
        return;
    }
    const auto index = indexAt(event->position().toPoint());
    if (index.isValid() && index == currentIndex() && index.flags().testFlag(Qt::ItemIsEnabled) &&
        !style()->styleHint(QStyle::SH_ItemView_ActivateItemOnSingleClick, nullptr, this)) {
        emit doubleClicked(index);
        emit activated(index);
    }
    event->accept();
}
