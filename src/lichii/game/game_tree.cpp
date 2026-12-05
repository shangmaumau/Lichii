// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <utility>

#include <QAbstractItemModel>
#include <QApplication>
#include <QScopedValueRollback>
#include <QEasingCurve>
#include <QHeaderView>
#include <QImage>
#include <QPainter>
#include <QScrollBar>
#include <QScroller>
#include <QScrollerProperties>
#include <QStyledItemDelegate>
#include <QVariant>
#include <QVariantAnimation>
#include <QtMath>

#include "qt_common/config/uisettings.h"
#include "qt_common/game_list/game_list_p.h"
#include "qt_common/game_list/model.h"
#include "lichii/util/interaction_feedback.h"
#include "lichii/game/common.h"
#include "lichii/spotlight/theme.h"
#include "lichii/game/game_tree.h"
#include "lichii/util/util.h"
#include "lichii/game/artwork_image.h"

namespace {

int GameRowPadding(const QStyleOptionViewItem& item) {
    const int dpi = item.widget ? item.widget->logicalDpiY() : 96;
    return 2 * qRound(12.0 * dpi / 72.0);
}

bool IsFolder(const QModelIndex& index) {
    if (!index.isValid()) {
        return false;
    }
    const auto type = index.data(GameListItem::TypeRole).value<GameListItemType>();
    return type == GameListItemType::CustomDir || type == GameListItemType::SdmcDir ||
           type == GameListItemType::UserNandDir || type == GameListItemType::SysNandDir ||
           type == GameListItemType::Favorites;
}

// Draws the name column the way Lichii Dark lays it out: a game's title over a muted
// monospace second line with a star for favourites, and a folder's game count after its path.
class LichiiNameDelegate final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter* painter, const QStyleOptionViewItem& option,
               const QModelIndex& index) const override {
        const auto type = index.data(GameListItem::TypeRole).value<GameListItemType>();
        const bool lichii_theme = IsLichiiTheme();
        if ((!lichii_theme && type != GameListItemType::Game) || type == GameListItemType::AddDir) {
            QStyledItemDelegate::paint(painter, option, index);
            return;
        }

        QStyleOptionViewItem item = option;
        initStyleOption(&item, index);
        const QStringList lines =
            item.text.replace(QChar::LineSeparator, QLatin1Char('\n')).split(QLatin1Char('\n'));
        item.text.clear();

        const auto decoration_picture = type == GameListItemType::Game
                                            ? ArtworkImage::CompactGameCover(index)
                                            : index.data(Qt::DecorationRole).value<QPixmap>();
        if (type == GameListItemType::Game) {
            item.decorationSize = option.decorationSize;
        }
        const auto decoration_size = PrepareDecoration(item, decoration_picture, type);

        const QWidget* widget = item.widget;
        QStyle* style = widget != nullptr ? widget->style() : QApplication::style();
        style->drawControl(QStyle::CE_ItemViewItem, &item, painter, widget);

        const QRect target = DecorationRect(item, decoration_size, *style);
        if (!target.isEmpty()) {
            if (type == GameListItemType::Game) {
                const qreal radius = std::min(target.width(), target.height()) * GameIconCornerRatio;
                ArtworkImage::PaintIcon(*painter, target, decoration_picture, radius);
            } else {
                painter->drawPixmap(target, decoration_picture);
            }
        }

        const int text_left = target.isEmpty() ? item.rect.left() + 4 : target.right() + 9;
        int badge_width = 0;
        if (index.data(GameListItemPath::SuspendedRole).toBool()) {
            const auto badge_area = item.rect.adjusted((text_left - item.rect.left() + item.rect.width()) / 2,
                                                       1, 0, -1);
            badge_width = qCeil(Lichii::DrawSuspendedGameBadge(
                *painter, badge_area, item.palette, item.font,
                index.data(Qt::AccessibleDescriptionRole).toString()));
        }
        const QRect rect(text_left, item.rect.top(), item.rect.right() - text_left - badge_width - 4,
                         item.rect.height());

        QFont title_font = item.font;
        if (lichii_theme) {
            title_font.setWeight(QFont::DemiBold);
        }

        painter->save();
        painter->setClipRect(item.rect);
        painter->setFont(title_font);
        const QFontMetrics title_metrics = painter->fontMetrics();
        painter->setPen(Spotlight::Color::Text());

        if (type != GameListItemType::Game) {
            const QString title =
                title_metrics.elidedText(lines.value(0), Qt::ElideRight, rect.width());
            painter->drawText(rect, Qt::AlignVCenter | Qt::AlignLeft, title);
            const int games = index.model()->rowCount(index);
            const int x = rect.left() + title_metrics.horizontalAdvance(title) + 10;
            painter->setFont(item.font);
            painter->setPen(Spotlight::Color::TextSecondary());
            painter->drawText(QRect(x, rect.top(), std::max(0, rect.right() - x), rect.height()),
                              Qt::AlignVCenter | Qt::AlignLeft,
                              games == 1
                                  ? QCoreApplication::translate("GameList", "1 game")
                                  : QCoreApplication::translate("GameList", "%1 games").arg(games));
            painter->restore();
            return;
        }

        QFont id_font = GetMonospaceFont();
        if (item.font.pixelSize() > 0) {
            id_font.setPixelSize(std::max(1, item.font.pixelSize() * 17 / 20));
        } else {
            id_font.setPointSizeF(item.font.pointSizeF() * 0.85);
        }
        const QString subtitle = lines.value(1).trimmed();
        const QFontMetrics id_metrics(id_font);
        const int subtitle_height = subtitle.isEmpty() ? 0 : id_metrics.height() + 3;
        const u64 program_id = index.data(GameListItemPath::ProgramIdRole).toULongLong();
        const bool favorite = lichii_theme && program_id != 0 &&
                              UISettings::values.favorited_ids.contains(program_id);
        const int line_height = title_metrics.lineSpacing();
        const int max_lines = std::max(1, (rect.height() - subtitle_height - 8) / line_height);
        const int title_width = rect.width() - (favorite ? 22 : 0);
        const auto title_lines =
            Lichii::WrapGameTitle(lines.value(0), title_font, title_width, max_lines);
        const int title_height = static_cast<int>(title_lines.size()) * line_height;
        const int top = rect.top() + (rect.height() - title_height - subtitle_height) / 2;
        int y = top;
        for (const QString& line : title_lines) {
            painter->drawText(rect.left(), y + title_metrics.ascent(), line);
            y += line_height;
        }

        if (favorite && !title_lines.isEmpty()) {
            const int star_x = rect.left() + title_metrics.horizontalAdvance(title_lines.front()) + 8;
            if (star_x + 14 <= rect.right()) {
                QPixmap star(QStringLiteral(":/lichii/icons/star_accent@2x.png"));
                star.setDevicePixelRatio(2.0);
                painter->drawPixmap(QRect(star_x, top + (line_height - 14) / 2, 14, 14), star);
            }
        }

        if (!subtitle.isEmpty()) {
            painter->setFont(id_font);
            painter->setPen(Spotlight::Color::TextSecondary());
            painter->drawText(rect.left(), y + 3 + id_metrics.ascent(),
                              id_metrics.elidedText(subtitle, Qt::ElideRight, rect.width()));
        }
        painter->restore();
    }

    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        QSize size = QStyledItemDelegate::sizeHint(option, index);
        const auto type = index.data(GameListItem::TypeRole).value<GameListItemType>();
        if (type == GameListItemType::Game) {
            const int text_height = QFontMetrics(option.font).lineSpacing() * 2;
            size.setHeight(std::max(option.decorationSize.height(), text_height) +
                           GameRowPadding(option));
        } else if (IsLichiiTheme()) {
            size.setHeight(std::max(size.height(), 42));
        }
        return size;
    }

    QRect CoverRect(const QStyleOptionViewItem& option, const QModelIndex& index) const {
        const auto type = index.data(GameListItem::TypeRole).value<GameListItemType>();
        if (type != GameListItemType::Game || option.rect.isEmpty()) {
            return {};
        }
        QStyleOptionViewItem item = option;
        initStyleOption(&item, index);
        item.text.clear();
        const auto picture = index.data(Qt::DecorationRole).value<QPixmap>();
        item.decorationSize = option.decorationSize;
        const auto decoration_size = PrepareDecoration(item, picture, type);
        const QStyle* style = item.widget != nullptr ? item.widget->style() : QApplication::style();
        return DecorationRect(item, decoration_size, *style);
    }

private:
    static QSize PrepareDecoration(QStyleOptionViewItem& item, const QPixmap& picture,
                                   GameListItemType type) {
        if (picture.isNull()) {
            return {};
        }
        QSize size;
        if (type == GameListItemType::Game) {
            const int side = std::min({item.decorationSize.width(),
                                       item.rect.height() - GameRowPadding(item),
                                       item.rect.width() - 8});
            size = QSize(side, side);
        } else {
            const qreal dpr = picture.devicePixelRatio() > 0.0 ? picture.devicePixelRatio() : 1.0;
            size = QSize(qRound(picture.width() / dpr), qRound(picture.height() / dpr));
            const int max_side = std::clamp(item.rect.height() - 2, 0, 20);
            if (max_side > 0 && (size.width() > max_side || size.height() > max_side)) {
                size.scale(QSize(max_side, max_side), Qt::KeepAspectRatio);
            }
        }
        if (!size.isEmpty()) {
            // Keep the layout slot while drawing the original high-DPI bitmap ourselves.
            item.decorationSize = size;
            QPixmap placeholder(size);
            placeholder.fill(Qt::transparent);
            item.icon = QIcon(placeholder);
        }
        return size;
    }

    static QRect DecorationRect(const QStyleOptionViewItem& item, QSize size, const QStyle& style) {
        if (size.isEmpty()) {
            return {};
        }
        const auto slot = style.subElementRect(QStyle::SE_ItemViewItemDecoration, &item, item.widget);
        if (size.width() > slot.width() || size.height() > slot.height()) {
            size.scale(slot.size(), Qt::KeepAspectRatio);
        }
        if (size.isEmpty()) {
            return {};
        }
        return {slot.left() + (slot.width() - size.width()) / 2,
                slot.top() + (slot.height() - size.height()) / 2, size.width(), size.height()};
    }
};

class AddOnsDelegate final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        auto size = QStyledItemDelegate::sizeHint(option, index);
        size.setHeight(option.fontMetrics.height());
        return size;
    }

    void paint(QPainter* painter, const QStyleOptionViewItem& option,
               const QModelIndex& index) const override {
        auto item = option;
        initStyleOption(&item, index);
        item.text.replace(QLatin1Char('\n'), QChar::LineSeparator);
        const auto lines = item.text.split(QChar::LineSeparator);
        const int visible_lines = std::max(
            1, (item.rect.height() - 12) / item.fontMetrics.lineSpacing());
        if (lines.size() > visible_lines) {
            item.text = lines.first(visible_lines).join(QChar::LineSeparator);
            item.text += QChar(0x2026);
        }
        const auto* style = item.widget ? item.widget->style() : QApplication::style();
        style->drawControl(QStyle::CE_ItemViewItem, &item, painter, item.widget);
    }
};

} // namespace

GameTree::GameTree(QWidget* parent) : QTreeView{parent} {
    setItemDelegateForColumn(GameListModel::COLUMN_NAME, new LichiiNameDelegate(this));
    setItemDelegateForColumn(GameListModel::COLUMN_ADD_ONS, new AddOnsDelegate(this));
    setObjectName(QStringLiteral("spotlightTree"));
    setIndentation(28);
    setSelectionMode(QHeaderView::SingleSelection);
    setSelectionBehavior(QHeaderView::SelectRows);
    setProperty("controllerHighlightItem", true);
    setVerticalScrollMode(QHeaderView::ScrollPerPixel);
    setHorizontalScrollMode(QHeaderView::ScrollPerPixel);
    setSortingEnabled(true);
    setEditTriggers(QHeaderView::NoEditTriggers);
    setContextMenuPolicy(Qt::CustomContextMenu);
    setAttribute(Qt::WA_AcceptTouchEvents, true);

    connect(this, &QTreeView::expanded, this, &GameTree::OnItemExpanded);
    connect(this, &QTreeView::collapsed, this, &GameTree::OnItemExpanded);
    connect(verticalScrollBar(), &QScrollBar::valueChanged, this,
            [this] { folded_position.reset(); });
}

void GameTree::SetModel(GameListModel* model) {
    folded_position.reset();
    ClearArrowAnimations();
    QTreeView::setModel(model);
    if (model != nullptr) {
        connect(model, &QAbstractItemModel::modelReset, this, &GameTree::ClearArrowAnimations,
                Qt::UniqueConnection);
    }
    LoadInterfaceLayout();
    UpdateIconSize();
    UpdateColumnVisibility(model);
}

void GameTree::UpdateIconSize() {
    const int side = static_cast<int>(UISettings::values.game_icon_size.GetValue());
    setIconSize(QSize(side, side));
    if (side > 0) {
        const int width = side + 2 * indentation() + 100;
        if (header()->sectionSize(GameListModel::COLUMN_NAME) < width) {
            header()->resizeSection(GameListModel::COLUMN_NAME, width);
        }
    }
}

QModelIndex GameTree::ControllerRow(bool forward, bool from_edge) {
    const auto adjacent = [this, forward](const QModelIndex& index) {
        return forward ? indexBelow(index) : indexAbove(index);
    };
    const auto current = currentIndex().siblingAtColumn(0);
    auto next = from_edge || !current.isValid() || isIndexHidden(current)
                    ? moveCursor(forward ? MoveHome : MoveEnd, Qt::NoModifier).siblingAtColumn(0)
                    : adjacent(current);
    for (; next.isValid(); next = adjacent(next)) {
        if (next.flags().testFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable) &&
            next.data(GameListItem::TypeRole).value<GameListItemType>() != GameListItemType::AddDir) {
            return next;
        }
    }
    return {};
}

bool GameTree::HandleControllerFolder(Qt::Key key, bool repeated) {
    const bool left = key == Qt::Key_Left || key == Qt::Key_Backtab || key == Qt::Key_PageUp;
    const bool right = key == Qt::Key_Right || key == Qt::Key_Tab || key == Qt::Key_PageDown;
    const bool confirm = key == Qt::Key_Enter;
    if (!left && !right && !confirm && key != Qt::Key_Escape) {
        return false;
    }
    const auto current = currentIndex().siblingAtColumn(0);
    const auto folder = IsFolder(current) ? current : (left || right) ? current.parent()
                                                                     : QModelIndex{};
    if (!IsFolder(folder)) {
        return false;
    }
    if (confirm && repeated) {
        return true;
    }
    const bool expand = right || (confirm && !isExpanded(folder));
    if (isExpanded(folder) == expand) {
        if (!repeated && (left || right) && key != Qt::Key_Left && key != Qt::Key_Right) {
            Lichii::UiFeedback::Play(Lichii::UiFeedback::Cue::CursorError);
        }
        return true;
    }
    if (QScroller::hasScroller(viewport())) {
        QScroller::scroller(viewport())->stop();
    }
    auto* bar = verticalScrollBar();
    if (expand) {
        const auto saved = std::exchange(folded_position, std::nullopt);
        const int folder_top = visualRect(folder).top();
        setExpanded(folder, true);
        doItemsLayout();
        const bool restore = saved && saved->folder == folder && saved->row.isValid() &&
                             !isIndexHidden(saved->row);
        const QModelIndex row = restore ? QModelIndex(saved->row) : folder;
        const int top = restore ? saved->top : folder_top;
        setCurrentIndex(row);
        bar->setValue(bar->value() + visualRect(row).top() - top);
    } else {
        const FolderPosition saved{folder, current, visualRect(current).top()};
        const int scroll = bar->value();
        setCurrentIndex(folder);
        setExpanded(folder, false);
        doItemsLayout();
        bar->setValue(scroll);
        if (!viewport()->rect().intersects(visualRect(folder))) {
            scrollTo(folder, QAbstractItemView::PositionAtTop);
        }
        folded_position = saved;
    }
    using Lichii::UiFeedback::Cue;
    Lichii::UiFeedback::Play(expand ? Cue::Expand : Cue::Collapse);
    return true;
}

bool GameTree::viewportEvent(QEvent* event) {
    const auto type = event->type();
    if (type == QEvent::MouseButtonPress || type == QEvent::MouseButtonRelease ||
        type == QEvent::MouseButtonDblClick) {
        const QScopedValueRollback guard(pointer_folder_action, true);
        return QTreeView::viewportEvent(event);
    }
    return QTreeView::viewportEvent(event);
}

void GameTree::currentChanged(const QModelIndex& current, const QModelIndex& previous) {
    if (folded_position && folded_position->folder != current.siblingAtColumn(0)) {
        folded_position.reset();
    }
    QTreeView::currentChanged(current, previous);
}

QRect GameTree::CoverRect(const QModelIndex& index) const {
    if (!index.isValid() || index.model() != model()) {
        return {};
    }
    const auto name = index.siblingAtColumn(GameListModel::COLUMN_NAME);
    QStyleOptionViewItem option;
    initViewItemOption(&option);
    option.rect = visualRect(name);
    const auto* delegate =
        static_cast<const LichiiNameDelegate*>(itemDelegateForColumn(GameListModel::COLUMN_NAME));
    return delegate->CoverRect(option, name);
}

void GameTree::drawRow(QPainter* painter, const QStyleOptionViewItem& option,
                       const QModelIndex& index) const {
    const auto type = index.data(GameListItem::TypeRole).value<GameListItemType>();
    const bool selected = option.state.testFlag(QStyle::State_Selected) &&
                          (type != GameListItemType::Game || iconSize().isEmpty());
    const bool hovered = option.state.testFlag(QStyle::State_MouseOver);
    if (selected || hovered || type != GameListItemType::Game) {
        const auto fill = selected ? Spotlight::Color::AccentSoft()
                                   : hovered ? Spotlight::Color::RowHover()
                                             : Spotlight::Color::FillFaint();
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        painter->setPen(Qt::NoPen);
        painter->setBrush(fill);
        painter->drawRoundedRect(option.rect.adjusted(2, 2, -2, -2), 10, 10);
        painter->restore();
    }
    QTreeView::drawRow(painter, option, index);
    if (type == GameListItemType::Game) {
        const auto row = option.rect.adjusted(10, 0, -10, 0);
        painter->fillRect(row.left(), row.bottom(), row.width(), 1, Spotlight::Color::StrokeSubtle());
    }
}

void GameTree::drawBranches(QPainter* painter, const QRect& rect,
                            const QModelIndex& index) const {
    if (!IsLichiiTheme() || !index.isValid() || model() == nullptr ||
        !model()->hasChildren(index)) {
        return;
    }

    const auto arrow = Spotlight::IconPixmap(u"caret-right", 16,
                                             Spotlight::Color::TextSecondary(),
                                             devicePixelRatioF());

    const bool expanded = isExpanded(index);
    int depth = 0;
    for (QModelIndex parent = index.parent(); parent.isValid(); parent = parent.parent()) {
        ++depth;
    }
    const int indent = indentation();
    const QRect branch(rect.left() + depth * indent, rect.top(), indent, rect.height());

    qreal angle = expanded ? 90.0 : 0.0;
    if (!arrow_angles.isEmpty()) {
        const QPersistentModelIndex key(index);
        if (const auto it = arrow_angles.constFind(key); it != arrow_angles.constEnd()) {
            angle = it.value();
        }
    }

    const QSizeF arrow_size = arrow.deviceIndependentSize();
    const QPointF center = QRectF(branch).center();
    const QRectF target(center.x() - arrow_size.width() / 2.0,
                        center.y() - arrow_size.height() / 2.0,
                        arrow_size.width(), arrow_size.height());

    painter->save();
    painter->setRenderHint(QPainter::SmoothPixmapTransform);
    const QPointF pivot = target.center();
    painter->translate(pivot);
    painter->rotate(angle);
    painter->translate(-pivot.x(), -pivot.y());
    painter->drawPixmap(target.topLeft(), arrow);
    painter->restore();
}

void GameTree::AnimateArrow(const QModelIndex& index, bool expanded) {
    if (!IsLichiiTheme() || !index.isValid() || model() == nullptr ||
        !model()->hasChildren(index)) {
        return;
    }

    const QPersistentModelIndex key(index);
    const qreal end = expanded ? 90.0 : 0.0;
    const qreal start = arrow_angles.value(key, expanded ? 0.0 : 90.0);

    if (QVariantAnimation* old = arrow_animations.take(key)) {
        old->stop();
        old->deleteLater();
    }

    // Keep the first paint at the current angle; otherwise a new expansion would flash at 90°.
    arrow_angles[key] = start;

    auto* animation = new QVariantAnimation(this);
    animation->setStartValue(start);
    animation->setEndValue(end);
    animation->setDuration(160);
    animation->setEasingCurve(QEasingCurve::OutCubic);
    connect(animation, &QVariantAnimation::valueChanged, this,
            [this, key](const QVariant& value) {
                arrow_angles[key] = value.toReal();
                const QModelIndex current = static_cast<QModelIndex>(key);
                if (!current.isValid()) {
                    return;
                }
                const QRect row = visualRect(current);
                if (row.isValid()) {
                    viewport()->update(QRect(0, row.top(), viewport()->width(), row.height()));
                }
            });
    connect(animation, &QVariantAnimation::finished, this, [this, key, animation] {
        // A newer animation for this row may have replaced this one.
        if (arrow_animations.value(key) == animation) {
            arrow_animations.remove(key);
            arrow_angles.remove(key);
            const QModelIndex current = static_cast<QModelIndex>(key);
            if (current.isValid()) {
                const QRect row = visualRect(current);
                if (row.isValid()) {
                    viewport()->update(
                        QRect(0, row.top(), viewport()->width(), row.height()));
                }
            }
        }
        animation->deleteLater();
    });
    arrow_animations.insert(key, animation);
    animation->start();
}

void GameTree::ClearArrowAnimations() {
    for (auto* animation : std::as_const(arrow_animations)) {
        animation->stop();
        animation->deleteLater();
    }
    arrow_animations.clear();
    arrow_angles.clear();
}

void GameTree::OnItemExpanded(const QModelIndex& item) {
    const bool is_expanded = isExpanded(item);
    if (pointer_folder_action && IsFolder(item)) {
        using Lichii::UiFeedback::Cue;
        Lichii::UiFeedback::Play(is_expanded ? Cue::Expand : Cue::Collapse);
    }
    AnimateArrow(item, is_expanded);

    const auto type = item.data(GameListItem::TypeRole).value<GameListItemType>();
    const bool is_dir = type == GameListItemType::CustomDir || type == GameListItemType::SdmcDir ||
                        type == GameListItemType::UserNandDir ||
                        type == GameListItemType::SysNandDir;
    const bool is_fave = type == GameListItemType::Favorites;
    if (!is_dir && !is_fave) {
        return;
    }
    if (is_fave) {
        UISettings::values.favorites_expanded = is_expanded;
        return;
    }
    const int item_dir_index = item.data(GameListDir::GameDirRole).toInt();
    UISettings::values.game_dirs[item_dir_index].expanded = is_expanded;
}

void GameTree::SaveInterfaceLayout() {
    UISettings::values.gamelist_header_state = header()->saveState();
}

void GameTree::LoadInterfaceLayout() {
    auto* hdr = header();

    if (hdr->restoreState(UISettings::values.gamelist_header_state))
        return;

    hdr->resizeSection(GameListModel::COLUMN_NAME, 840);
}

void GameTree::UpdateColumnVisibility(GameListModel* model) {
    Q_UNUSED(model)
    setColumnHidden(GameListModel::COLUMN_ADD_ONS, !UISettings::values.show_add_ons);
    setColumnHidden(GameListModel::COLUMN_FILE_TYPE, !UISettings::values.show_types);
    setColumnHidden(GameListModel::COLUMN_SIZE, !UISettings::values.show_size);
    setColumnHidden(GameListModel::COLUMN_PLAY_TIME, !UISettings::values.show_play_time);
}

QModelIndex GameTree::GetFilterResult() const {
    QModelIndex result;

    auto* model = qobject_cast<GameListModel*>(QTreeView::model());
    if (!model)
        return {};

    for (int i = 1; i < model->rowCount() - 1; ++i) {
        const QStandardItem* folder = model->item(i, 0);
        const QModelIndex folder_index = folder->index();
        const int children_count = folder->rowCount();

        for (int j = 0; j < children_count; ++j) {
            if (isRowHidden(j, folder_index)) {
                continue;
            }
            if (result.isValid()) {
                return {};
            }
            result = folder->child(j, 0)->index();
        }
    }

    return result;
}

int GameTree::FilterClosedResultCount(GameListModel* model) {
    int children_total = 0;

    auto hide_favorites_row = UISettings::values.favorited_ids.size() == 0;
    setRowHidden(0, model->invisibleRootItem()->index(), hide_favorites_row);

    for (int i = 1; i < model->rowCount() - 1; ++i) {
        auto* folder = model->item(i, 0);
        const QModelIndex folder_index = folder->index();
        const int children_count = folder->rowCount();
        for (int j = 0; j < children_count; ++j) {
            ++children_total;
            setRowHidden(j, folder_index, false);
        }
    }

    return children_total;
}

void GameTree::ApplyFilter(const QString& edit_filter_text, GameListModel* model,
                           Lichii::LibraryPlatform platform) {
    int children_total = 0;
    int result_count = 0;

    if (edit_filter_text.isEmpty() && platform == Lichii::LibraryPlatform::All) {
        children_total = FilterClosedResultCount(model);
        emit FilterResultReady(children_total, children_total);
        return;
    }

    setRowHidden(0, model->invisibleRootItem()->index(), true);

    for (int i = 1; i < model->rowCount() - 1; ++i) {
        auto* folder = model->item(i, 0);
        const QModelIndex folder_index = folder->index();
        const int children_count = folder->rowCount();

        for (int j = 0; j < children_count; ++j) {
            ++children_total;

            const QStandardItem* child = folder->child(j, 0);

            if (Lichii::FilterMatches(edit_filter_text, child, platform)) {
                setRowHidden(j, folder_index, false);
                ++result_count;
            } else {
                setRowHidden(j, folder_index, true);
            }
        }
    }

    emit FilterResultReady(result_count, children_total);
}
