// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <bitset>
#include <cmath>
#include <limits>
#include <utility>
#include <vector>

#include <QActionGroup>
#include <QApplication>
#include <QCollator>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QFontMetrics>
#include <QHash>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QListView>
#include <QLocale>
#include <QMenu>
#include <QMouseEvent>
#include <QNetworkInformation>
#include <QPaintEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPixmapCache>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QScrollBar>
#include <QScroller>
#include <QSet>
#include <QStyledItemDelegate>
#include <QStyle>
#include <QTime>
#include <QTimer>
#include <QToolButton>
#include <QtMath>
#include <QVariantAnimation>
#include <QVBoxLayout>
#include <QWheelEvent>

#include "common/settings.h"
#include "common/string_util.h"
#include "core/core.h"
#include "core/hle/service/acc/profile_manager.h"
#include "frontend_common/play_time_manager.h"
#include "lichii/configuration/system/new_user_dialog.h"
#include "lichii/game/common.h"
#include "lichii/game/game_home.h"
#include "lichii/game/game_showcase_details.h"
#include "lichii/game/home_store_artwork.h"
#include "lichii/game/library_artwork.h"
#include "lichii/util/controller_focus.h"
#include "lichii/util/focus_halo.h"
#include "lichii/util/interaction_feedback.h"
#include "lichii/util/keyboard_overlay.h"
#include "lichii/util/util.h"
#include "qt_common/game_list/model.h"
#include "qt_common/util/game.h"

namespace {

constexpr int SourceIndexRole = Qt::UserRole + 1;
constexpr int TileInset = 8;
constexpr int ShelfLimit = 12;
constexpr int ShowcaseShelfCoverSide = 256;
constexpr qreal ShowcaseSelectedScale = 1.6;
constexpr qreal ShowcaseTileGap = 0.10;
constexpr qreal ShowcaseCornerRatio = 0.12;
constexpr int ShowcaseFocusMargin = 9;
constexpr int ShowcaseStatusGap = 5;
constexpr int WrapScrollCueCount = 5;
constexpr int AvatarSide = 42;
constexpr int LibraryButtonIconSize = 16;

QRect TileCoverRect(const QRect& cell, const QPixmap& cover) {
    const QRect tile = cell.adjusted(TileInset, TileInset, -TileInset, -TileInset);
    if (tile.isEmpty() || cover.isNull()) {
        return tile;
    }
    const QSize size = cover.size().scaled(tile.size(), Qt::KeepAspectRatio);
    return {tile.x() + (tile.width() - size.width()) / 2,
            tile.y() + (tile.height() - size.height()) / 2, size.width(), size.height()};
}

qreal TileCornerRadius(const QRectF& cover, bool showcase) {
    return std::min(cover.width(), cover.height()) *
           (showcase ? ShowcaseCornerRatio : GameIconCornerRatio);
}

QFont ShowcaseStatusFont(QFont font) {
    font.setPixelSize(12);
    return font;
}

void DrawRunningGameStatus(QPainter& painter, const QRectF& cover, const QPixmap& avatar,
                           const QPalette& palette, QFont font, const QString& status) {
    const qreal short_side = std::min(cover.width(), cover.height());
    const int inset = std::clamp(qRound(short_side * 0.035), 3, 8);
    const QRectF area = cover.adjusted(inset, inset, -inset, -inset);
    const qreal preferred_height = std::clamp(short_side * 0.18, 18.0, 40.0);
    if (area.width() < preferred_height || area.height() < preferred_height) {
        return;
    }

    const int gap = std::clamp(qRound(short_side * 0.026), 3, 6);
    const int text_padding = std::clamp(qRound(short_side * 0.05), 5, 11);
    const auto badge_height = [preferred_height](const QFontMetrics& metrics) {
        return std::max(preferred_height, metrics.height() + 6.0);
    };
    font.setPixelSize(std::clamp(qRound(short_side * 0.095), 12, 22));
    font.setWeight(QFont::DemiBold);
    QFontMetrics metrics(font);
    while (font.pixelSize() > 12 &&
           (badge_height(metrics) > area.height() ||
            badge_height(metrics) + gap + 2 * text_padding + metrics.horizontalAdvance(status) >
                area.width())) {
        font.setPixelSize(font.pixelSize() - 1);
        metrics = QFontMetrics(font);
    }

    const qreal height = std::min({badge_height(metrics), area.width(), area.height()});
    const qreal pill_space = area.width() - height - gap;
    const int text_width = qFloor(pill_space) - 2 * text_padding;
    const QString label = pill_space >= height && text_width >= 32 && height >= metrics.height() + 6
                              ? metrics.elidedText(status, Qt::ElideRight, text_width)
                              : QString{};
    const qreal pill_width = label.isEmpty()
                                 ? 0
                                 : std::max(height, metrics.horizontalAdvance(label) + 2.0 * text_padding);
    const qreal group_width = height + (label.isEmpty() ? 0 : gap + pill_width);
    const QRectF image(area.center().x() - group_width / 2, area.bottom() - height, height, height);
    const qreal border_width = std::clamp(height * 0.048, 1.0, 2.0);
    const qreal border_inset = border_width / 2;

    painter.save();
    painter.setClipRect(cover, Qt::IntersectClip);
    QPainterPath image_mask;
    image_mask.addEllipse(image);
    painter.save();
    painter.setClipPath(image_mask, Qt::IntersectClip);
    painter.fillRect(image, palette.alternateBase());
    if (!avatar.isNull()) {
        const qreal side = std::min(avatar.width(), avatar.height());
        QRectF source(0, 0, side, side);
        source.moveCenter(QRectF(avatar.rect()).center());
        painter.drawPixmap(image, avatar, source);
    }
    painter.restore();

    painter.setPen(QPen(Qt::white, border_width));
    painter.setBrush(Qt::NoBrush);
    painter.drawEllipse(image.adjusted(border_inset, border_inset, -border_inset, -border_inset));

    if (!label.isEmpty()) {
        const QRectF pill(image.right() + gap, image.top(), pill_width, height);
        const QRectF outline = pill.adjusted(border_inset, border_inset, -border_inset, -border_inset);
        const qreal radius = outline.height() / 2;
        QColor background = palette.color(QPalette::Window);
        if (background.lightness() > 64) {
            background = QColor(23, 23, 27);
        }
        background.setAlpha(242);
        painter.setBrush(background);
        painter.drawRoundedRect(outline, radius, radius);
        painter.setFont(font);
        painter.drawText(pill, Qt::AlignCenter, label);
    }
    painter.restore();
}

class LibraryLoadingCovers final : public QWidget {
public:
    explicit LibraryLoadingCovers(QWidget* parent) : QWidget(parent) {
        sweep.setStartValue(0.0);
        sweep.setEndValue(1.0);
        sweep.setDuration(1600);
        sweep.setLoopCount(-1);
        connect(&sweep, &QVariantAnimation::valueChanged, this, qOverload<>(&QWidget::update));
    }

protected:
    void showEvent(QShowEvent* event) override {
        QWidget::showEvent(event);
        if (style()->styleHint(QStyle::SH_Widget_Animation_Duration, nullptr, this) > 0) {
            sweep.start();
        }
    }

    void hideEvent(QHideEvent* event) override {
        sweep.stop();
        QWidget::hideEvent(event);
    }

    void paintEvent(QPaintEvent*) override {
        const int cell = height();
        if (cell <= 2 * TileInset) {
            return;
        }
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        QColor base = palette().color(QPalette::Active, QPalette::WindowText);
        QColor highlight = base;
        base.setAlpha(15);
        highlight.setAlpha(30);
        const bool moving = sweep.state() == QAbstractAnimation::Running;
        const qreal progress = sweep.currentValue().toReal();
        const QEasingCurve easing(QEasingCurve::InOutSine);
        for (int x = 0; x < width(); x += cell) {
            const QRectF cover = TileCoverRect(QRect(x, 0, cell, cell), {});
            const qreal radius = cover.width() * GameIconCornerRatio;
            painter.setBrush(base);
            if (moving) {
                const qreal offset = progress - 0.055 * (x / cell);
                const qreal phase = easing.valueForProgress(offset - std::floor(offset));
                const qreal center = cover.x() + cover.width() * std::lerp(-0.5, 1.5, phase);
                const qreal span = cover.width() * 0.32;
                QLinearGradient glow(center - span, cover.center().y(),
                                     center + span, cover.top());
                glow.setColorAt(0, base);
                glow.setColorAt(0.5, highlight);
                glow.setColorAt(1, base);
                painter.setBrush(glow);
            }
            painter.drawRoundedRect(cover, radius, radius);
        }
    }

private:
    QVariantAnimation sweep;
};

class ShelfView final : public QListView {
  public:
    explicit ShelfView(QWidget* parent, bool showcase) : QListView(parent), showcase(showcase) {
        setObjectName(QStringLiteral("gameHomeShelf"));
        viewport()->setObjectName(QStringLiteral("gameHomeShelfViewport"));
        setStyleSheet(QStringLiteral(
            "QListView#gameHomeShelf { background: transparent; border: none; padding: 0; }"
            "QWidget#gameHomeShelfViewport { background: transparent; }"));
        viewport()->setAutoFillBackground(false);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        scroll_timer.setInterval(16);
        scroll_timer.setTimerType(Qt::PreciseTimer);
        connect(&scroll_timer, &QTimer::timeout, this, &ShelfView::AdvanceScroll);
        ribbon_motion.setDuration(170);
        ribbon_motion.setStartValue(0.0);
        ribbon_motion.setEndValue(1.0);
        ribbon_motion.setEasingCurve(QEasingCurve::OutCubic);
        connect(&ribbon_motion, &QVariantAnimation::valueChanged, this, [this] {
            viewport()->update();
            if (ribbon_scroll_audible) {
                const auto visible = VisibleShelfRows();
                PlayNewlyVisibleCover(ribbon_visible, visible);
                ribbon_visible = visible;
            }
        });
        for (auto* bar : {horizontalScrollBar(), verticalScrollBar()}) {
            connect(bar, &QScrollBar::sliderPressed, &scroll_timer, &QTimer::stop);
        }
        connect(QScroller::scroller(viewport()), &QScroller::stateChanged, this,
                [this](QScroller::State state) {
                    if (state != QScroller::Inactive) {
                        scroll_timer.stop();
                    }
                });
    }

    bool IsShowcaseRibbon() const {
        return showcase && !isWrapping();
    }

    void UpdateRibbonSelection(bool animate, bool align_selection) {
        if (!IsShowcaseRibbon()) {
            ribbon_motion.stop();
            ribbon_target.clear();
            return;
        }
        const int count = model()->rowCount();
        const int selected = currentIndex().row();
        if (align_selection || ribbon_anchor >= count) {
            ribbon_anchor = std::max(0, selected);
        }
        QList<QRectF> target;
        target.reserve(count);
        qreal x = 0;
        for (int row = 0; row < count; ++row) {
            const qreal side = row == selected ? ShowcaseSelectedScale : 1.0;
            target.emplaceBack(x, 0, side, side);
            x += side + ShowcaseTileGap;
        }
        if (count > 0) {
            if (selected >= 0 && selected < count) {
                const qreal cell = gridSize().width();
                const qreal left = ribbon_inset +
                                   (target[selected].left() - target[ribbon_anchor].left()) * cell;
                const qreal right = left + target[selected].width() * cell;
                if (left < ShowcaseFocusMargin || right > width() - ShowcaseFocusMargin) {
                    ribbon_anchor = selected;
                }
            }
            const qreal offset = target[ribbon_anchor].x();
            for (auto& rect : target) {
                rect.translate(-offset, 0);
            }
        }
        if (target == ribbon_target) {
            return;
        }
        QList<QRectF> start;
        if (animate && isVisible() && ribbon_target.size() == count &&
            style()->styleHint(QStyle::SH_Widget_Animation_Duration, nullptr, this) > 0) {
            start.reserve(count);
            for (int row = 0; row < count; ++row) {
                start.append(RibbonRect(row));
            }
        }
        ribbon_scroll_audible = !start.isEmpty() && align_selection && navigating;
        if (ribbon_scroll_audible) {
            ribbon_visible = VisibleShelfRows();
        }
        ribbon_motion.stop();
        ribbon_start = std::move(start);
        ribbon_target = std::move(target);
        if (!ribbon_start.isEmpty()) {
            ribbon_motion.start();
        }
        viewport()->update();
    }

    QVariantAnimation& RibbonMotion() {
        return ribbon_motion;
    }

    void SetRibbonInset(int inset) {
        ribbon_inset = inset;
        viewport()->update();
    }

    QRect visualRect(const QModelIndex& index) const override {
        if (!IsShowcaseRibbon()) {
            return QListView::visualRect(index);
        }
        if (index.model() != model() || index.row() < 0 || index.row() >= ribbon_target.size()) {
            return {};
        }
        const QRectF rect = RibbonRect(index.row());
        const int side = gridSize().width();
        const int cover_side = qRound(rect.width() * side);
        const QRect cover(qRound(rect.x() * side) + ribbon_inset, ShowcaseFocusMargin, cover_side,
                          cover_side);
        return cover.adjusted(-TileInset, -TileInset, TileInset, TileInset);
    }

    QModelIndex indexAt(const QPoint& position) const override {
        if (!IsShowcaseRibbon()) {
            return QListView::indexAt(position);
        }
        for (int row = 0; row < ribbon_target.size(); ++row) {
            const auto index = model()->index(row, 0);
            const auto cell = visualRect(index);
            if (RibbonOpacity(cell) >= 0.5 &&
                cell.adjusted(TileInset, TileInset, -TileInset, -TileInset).contains(position)) {
                return index;
            }
        }
        return {};
    }

    void RestoreScroll(const QPoint& position) {
        scroll_timer.stop();
        QScroller::scroller(viewport())->stop();
        horizontalScrollBar()->setValue(position.x());
        verticalScrollBar()->setValue(position.y());
    }

    void NavigateTo(const QModelIndex& index) {
        const QScopedValueRollback user_scroll(navigating, true);
        setCurrentIndex(index);
    }

    bool SelectUnderPointer(const QModelIndex& index) {
        if (index == currentIndex() && hasFocus()) {
            return false;
        }
        const QScopedValueRollback keep_scroll_position(selecting_under_pointer, true);
        setCurrentIndex(index);
        setFocus(Qt::MouseFocusReason);
        return true;
    }

    void WrapTo(const QModelIndex& index, int position) {
        scroll_timer.stop();
        QScroller::scroller(viewport())->stop();
        setCurrentIndex(index);
        AnimateTo(position, true, true);
    }

    void scrollTo(const QModelIndex& index, ScrollHint hint) override {
        if (selecting_under_pointer) {
            return;
        }
        if (IsShowcaseRibbon()) {
            return;
        }
        const QRect tile = visualRect(index);
        if (hint != EnsureVisible || tile.isEmpty()) {
            scroll_timer.stop();
            QListView::scrollTo(index, hint);
            return;
        }
        const bool vertical = isWrapping();
        const int start = vertical ? tile.y() : tile.x();
        const int end = vertical ? tile.y() + tile.height() : tile.x() + tile.width();
        const int extent = vertical ? viewport()->height() : viewport()->width();
        const int delta = std::min(0, start) + std::max(0, end - extent);
        AnimateTo(ScrollBar()->value() + delta, navigating);
    }

  protected:
    void paintEvent(QPaintEvent* event) override {
        if (!IsShowcaseRibbon()) {
            QListView::paintEvent(event);
            return;
        }
        QPainter painter(viewport());
        QStyleOptionViewItem option;
        initViewItemOption(&option);
        const int status_space =
            ShowcaseStatusGap + QFontMetrics(ShowcaseStatusFont(option.font)).height();
        for (int row = 0; row < ribbon_target.size(); ++row) {
            const auto index = model()->index(row, 0);
            option.rect = visualRect(index);
            const qreal opacity = RibbonOpacity(option.rect);
            if (opacity > 0 && option.rect.adjusted(0, 0, 0, status_space).intersects(event->rect())) {
                painter.setOpacity(opacity);
                itemDelegateForIndex(index)->paint(&painter, option, index);
            }
        }
    }

    void wheelEvent(QWheelEvent* event) override {
        if (IsShowcaseRibbon() && !(event->modifiers() & Qt::ControlModifier)) {
            if (event->phase() == Qt::ScrollBegin || event->phase() == Qt::ScrollEnd) {
                ribbon_wheel = 0;
            }
            const auto along_axis = [](const QPoint& delta) {
                return delta.x() == 0 ? delta.y() : delta.x();
            };
            const bool pixel_scroll = !event->pixelDelta().isNull();
            const int step = pixel_scroll ? std::max(1, gridSize().width()) : 120;
            const int delta = along_axis(pixel_scroll ? event->pixelDelta() : event->angleDelta());
            ribbon_wheel = std::clamp(ribbon_wheel + delta, -step, step);
            if (std::abs(ribbon_wheel) == step) {
                QKeyEvent key(QEvent::KeyPress,
                              ribbon_wheel > 0 ? Qt::Key_Left : Qt::Key_Right, Qt::NoModifier);
                ribbon_wheel = 0;
                QApplication::sendEvent(this, &key);
            }
            event->accept();
            return;
        }
        auto* bar = ScrollBar();
        if (event->modifiers() & Qt::ControlModifier || bar->minimum() == bar->maximum()) {
            QListView::wheelEvent(event);
            return;
        }
        const auto along_axis = [this](const QPoint& point) {
            return isWrapping() || point.x() == 0 ? point.y() : point.x();
        };
        QScroller::scroller(viewport())->stop();
        if (!event->pixelDelta().isNull()) {
            scroll_timer.stop();
            SetScrollValue(bar->value() - along_axis(event->pixelDelta()), true);
        } else if (const int delta = along_axis(event->angleDelta()); delta != 0) {
            const int step = isWrapping() ? 20 * QApplication::wheelScrollLines()
                                          : std::clamp(gridSize().width() / 2, 48, 104);
            const qreal base = scroll_timer.isActive() ? scroll_target : bar->value();
            AnimateTo(base - delta * step / 120.0, true);
        }
        event->accept();
    }

    void mousePressEvent(QMouseEvent* event) override {
        scroll_timer.stop();
        QListView::mousePressEvent(event);
    }

    void hideEvent(QHideEvent* event) override {
        scroll_timer.stop();
        QListView::hideEvent(event);
    }

  private:
    using ShelfRows = std::bitset<ShelfLimit + 1>;

    QRectF RibbonRect(int row) const {
        const auto& target = ribbon_target[row];
        if (ribbon_motion.state() != QAbstractAnimation::Running) {
            return target;
        }
        const auto& start = ribbon_start[row];
        const qreal progress = ribbon_motion.currentValue().toReal();
        const qreal side = std::lerp(start.width(), target.width(), progress);
        return {std::lerp(start.x(), target.x(), progress), 0, side, side};
    }

    qreal RibbonOpacity(const QRect& cell) const {
        const auto cover = cell.adjusted(TileInset, TileInset, -TileInset, -TileInset);
        if (cover.isEmpty()) {
            return 0;
        }
        const auto bounds = viewport()->rect();
        if (cover.right() <= bounds.right()) {
            return cover.right() >= bounds.left() ? 1 : 0;
        }
        if (ribbon_motion.state() != QAbstractAnimation::Running) {
            return 0;
        }
        const qreal visible = cover.intersected(bounds).width() / qreal(cover.width());
        return std::clamp((visible - 0.65) / 0.35, 0.0, 1.0);
    }

    QScrollBar* ScrollBar() const {
        return isWrapping() ? verticalScrollBar() : horizontalScrollBar();
    }

    ShelfRows VisibleShelfRows() const {
        ShelfRows visible;
        const QRect bounds = viewport()->rect();
        const int rows = std::min(model()->rowCount(), ShelfLimit + 1);
        for (int row = 0; row < rows; ++row) {
            const auto tile = visualRect(model()->index(row, 0));
            visible.set(row, bounds.intersects(tile.adjusted(TileInset, 0, -TileInset, 0)) &&
                                 (!IsShowcaseRibbon() || RibbonOpacity(tile) >= 0.5));
        }
        return visible;
    }

    static void PlayNewlyVisibleCover(ShelfRows before, ShelfRows after) {
        const auto revealed = after & ~before;
        for (int row = 0; row <= ShelfLimit; ++row) {
            if (revealed.test(row)) {
                Lichii::UiFeedback::PlayGameScroll(row);
                break;
            }
        }
    }

    void SetScrollValue(int value, bool audible) {
        auto* bar = ScrollBar();
        if (isWrapping() || !audible || !model() || bar->value() == value) {
            bar->setValue(value);
            return;
        }

        const auto before = VisibleShelfRows();
        bar->setValue(value);
        PlayNewlyVisibleCover(before, VisibleShelfRows());
    }

    void AnimateTo(qreal target, bool audible, bool fast_wrap = false) {
        auto* bar = ScrollBar();
        scroll_target = std::clamp(target, qreal(bar->minimum()), qreal(bar->maximum()));
        scroll_audible = audible;
        wrap_start = bar->value();
        wrap_step = 0;
        const auto cells = std::abs(scroll_target - wrap_start) / std::max(1, gridSize().width());
        wrap_steps = fast_wrap ? std::max(WrapScrollCueCount, qCeil(cells)) : 0;
        const int interval = fast_wrap ? 10 : 16;
        if (scroll_timer.interval() != interval) {
            scroll_timer.setInterval(interval);
        }
        if (!scroll_timer.isActive() && qRound(scroll_target) != bar->value()) {
            scroll_position = bar->value();
            frame_time.start();
            scroll_timer.start();
        }
    }

    void AdvanceScroll() {
        const qreal elapsed = frame_time.restart();
        auto* bar = ScrollBar();
        scroll_target = std::clamp(scroll_target, qreal(bar->minimum()), qreal(bar->maximum()));
        if (wrap_steps) {
            const int previous_cues = wrap_step * WrapScrollCueCount / wrap_steps;
            ++wrap_step;
            scroll_position = std::lerp(wrap_start, scroll_target, qreal(wrap_step) / wrap_steps);
            bar->setValue(qRound(scroll_position));
            if (wrap_step * WrapScrollCueCount / wrap_steps != previous_cues && model() &&
                model()->rowCount() > 0) {
                const int edge = scroll_target > wrap_start ? viewport()->width() - 1 : 0;
                const int row = (bar->value() + edge) / std::max(1, gridSize().width());
                Lichii::UiFeedback::PlayGameScroll(std::clamp(row, 0, model()->rowCount() - 1));
            }
            if (wrap_step == wrap_steps) {
                scroll_timer.stop();
            }
            return;
        }
        const qreal remaining = scroll_target - scroll_position;
        scroll_position += remaining * (1.0 - std::exp(-elapsed / 48.0));
        if (std::abs(scroll_target - scroll_position) <= 0.5) {
            scroll_position = scroll_target;
            scroll_timer.stop();
        }
        SetScrollValue(qRound(scroll_position), scroll_audible);
    }

    QTimer scroll_timer;
    QElapsedTimer frame_time;
    qreal scroll_position = 0;
    qreal scroll_target = 0;
    qreal wrap_start = 0;
    int wrap_step = 0;
    int wrap_steps = 0;
    bool navigating = false;
    bool selecting_under_pointer = false;
    bool scroll_audible = false;
    const bool showcase;
    QVariantAnimation ribbon_motion;
    QList<QRectF> ribbon_start;
    QList<QRectF> ribbon_target;
    ShelfRows ribbon_visible;
    int ribbon_anchor = 0;
    int ribbon_inset = ShowcaseFocusMargin;
    int ribbon_wheel = 0;
    bool ribbon_scroll_audible = false;
};

class TileDelegate final : public QStyledItemDelegate {
  public:
    explicit TileDelegate(QListView* view, bool show_library_label)
        : QStyledItemDelegate(view), show_library_label(show_library_label) {}

    void SetProfileAvatar(QPixmap avatar) {
        profile_avatar = std::move(avatar);
    }

    QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex&) const override {
        return static_cast<const QListView*>(parent())->gridSize();
    }

    void paint(QPainter* painter, const QStyleOptionViewItem& option,
               const QModelIndex& index) const override {
        const auto cover = index.data(Qt::DecorationRole).value<QPixmap>();
        const QRectF tile = TileCoverRect(option.rect, cover);
        const qreal radius = TileCornerRadius(tile, show_library_label);
        const auto foreground = option.palette.color(QPalette::Text);

        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        painter->setRenderHint(QPainter::SmoothPixmapTransform);
        painter->setBrush(Qt::NoBrush);

        if (!cover.isNull()) {
            if (show_library_label) {
                painter->save();
                QPainterPath outline;
                outline.addRoundedRect(tile, radius, radius);
                painter->setClipPath(outline, Qt::IntersectClip);
            }
            painter->drawPixmap(tile, cover, QRectF(cover.rect()));
            if (show_library_label) {
                painter->restore();
            }
        } else {
            painter->setPen(QPen(show_library_label ? QColor(106, 150, 145)
                                                  : option.palette.color(QPalette::Mid),
                                 1.0));
            painter->setBrush(show_library_label ? QBrush(QColor(23, 37, 44))
                                                 : option.palette.alternateBase());
            painter->drawRoundedRect(tile, radius, radius);
            const QColor icon_color = show_library_label ? QColor(224, 245, 239) : foreground;
            painter->setPen(QPen(icon_color, 1.7));
            painter->setBrush(Qt::NoBrush);
            const QPointF center = tile.center() - QPointF(0, show_library_label ? 8 : 0);
            const qreal side = tile.width() * 0.115;
            for (const int x : {-1, 0}) {
                for (const int y : {-1, 0}) {
                    painter->drawRoundedRect(QRectF(center.x() + x * (side + 3) + 1.5,
                                                    center.y() + y * (side + 3) + 1.5, side, side),
                                             2, 2);
                }
            }
            if (show_library_label && tile.height() >= 50) {
                QFont font = option.font;
                font.setPixelSize(std::clamp(qRound(tile.width() * 0.12), 10, 15));
                font.setWeight(QFont::DemiBold);
                painter->setFont(font);
                const QRectF label = tile.adjusted(5, tile.height() * 0.66, -5, -3);
                const auto text = QFontMetrics(font).elidedText(
                    index.data(Qt::DisplayRole).toString(), Qt::ElideRight, qFloor(label.width()));
                painter->drawText(label, Qt::AlignCenter, text);
            }
        }
        const auto source = index.data(SourceIndexRole).value<QPersistentModelIndex>();
        if (source.data(GameListItemPath::SuspendedRole).toBool()) {
            const auto status = source.data(Qt::AccessibleDescriptionRole).toString();
            const auto* view = static_cast<const ShelfView*>(parent());
            if (view->IsShowcaseRibbon()) {
                const auto font = ShowcaseStatusFont(option.font);
                const QFontMetrics metrics(font);
                const auto label = metrics.elidedText(status, Qt::ElideRight, qFloor(tile.width()));
                const QRectF bounds(tile.left(), tile.bottom() + ShowcaseStatusGap, tile.width(),
                                    metrics.height());
                painter->setFont(font);
                painter->setPen(QColor(245, 247, 248));
                painter->drawText(bounds, Qt::AlignCenter | Qt::TextSingleLine, label);
            } else if (view->isWrapping()) {
                Lichii::DrawSuspendedGameBadge(*painter, tile, option.palette, option.font, status);
            } else {
                DrawRunningGameStatus(*painter, tile, profile_avatar, option.palette, option.font,
                                      status);
            }
        }

        painter->restore();
    }

  private:
    QPixmap profile_avatar;
    bool show_library_label;
};

using QtCommon::Game::LibraryPathKey;

} // namespace

class LibraryPageTransition final : public QWidget {
public:
    explicit LibraryPageTransition(QWidget* parent) : QWidget(parent) {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
        hide();
    }

    void SetFrame(QPixmap frame) {
        previous_page = std::move(frame);
        opacity = 1;
        setGeometry(parentWidget()->rect());
        raise();
        show();
    }

    void SetOpacity(qreal value) {
        opacity = value;
        update();
    }

    void Clear() {
        hide();
        previous_page = {};
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        painter.setOpacity(opacity);
        painter.drawPixmap(QPoint{}, previous_page);
    }

private:
    QPixmap previous_page;
    qreal opacity = 1;
};

class CoverTitleBubble final : public QWidget {
public:
    explicit CoverTitleBubble(QWidget* parent) : QWidget(parent) {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
        hide();
    }

    void ShowTitle(const QString& title, const QRect& cover, bool prefer_below, int top_inset) {
        const QRect bounds = parentWidget()->rect().adjusted(8, top_inset, -8, -4);
        const int center = cover.x() + cover.width() / 2;
        const int width = 2 * std::min({cover.width(), center - bounds.left(),
                                        bounds.right() + 1 - center});
        const int text_width = width - 2 * PadX - 2;
        if (title.isEmpty() || text_width <= 0) {
            hide();
            return;
        }
        const auto metrics = fontMetrics();
        if (title != wrapped_title || text_width != wrapped_width || font() != wrapped_font) {
            wrapped_title = title;
            wrapped_width = text_width;
            wrapped_font = font();
            lines = Lichii::WrapGameTitle(title, wrapped_font, text_width, 3);
            widest_line = 0;
            for (const auto& line : lines) {
                widest_line = std::max(widest_line, metrics.horizontalAdvance(line));
            }
        }
        const int w = std::min(width, std::max(48, widest_line + 2 * PadX + 2));
        const int h = static_cast<int>(lines.size()) * metrics.lineSpacing() + 2 * PadY + Arrow;
        above = !prefer_below && (cover.top() - Gap - h >= bounds.top() ||
                                  cover.bottom() + Gap + h > bounds.bottom());
        const int y = std::clamp(above ? cover.top() - Gap - h : cover.bottom() + Gap,
                                 bounds.top(), std::max(bounds.top(), bounds.bottom() - h + 1));
        setGeometry(center - w / 2, y, w, h);
        if (isHidden()) {
            show();
        }
        raise();
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QRectF box = QRectF(rect()).adjusted(1, above ? 1 : Arrow, -1, above ? -Arrow : -1);
        const qreal edge = above ? box.bottom() : box.top();
        QPainterPath shape;
        shape.addRoundedRect(box, 7, 7);
        QPainterPath pointer;
        const int direction = above ? 1 : -1;
        const int tip = width() / 2;
        pointer.moveTo(tip - 7, edge - direction);
        pointer.lineTo(tip, edge + direction * (Arrow - 1));
        pointer.lineTo(tip + 7, edge - direction);
        pointer.closeSubpath();
        painter.setPen(QPen(QColor(162, 185, 218), 1));
        painter.setBrush(QColor(219, 233, 252));
        painter.drawPath(shape.united(pointer));
        painter.setPen(QColor(24, 39, 59));
        const int line_height = fontMetrics().lineSpacing();
        qreal top = box.top() + PadY - 1;
        for (const auto& line : lines) {
            painter.drawText(QRectF(box.left() + PadX, top, box.width() - 2 * PadX, line_height),
                             Qt::AlignCenter, line);
            top += line_height;
        }
    }

private:
    static constexpr int PadX = 13;
    static constexpr int PadY = 7;
    static constexpr int Arrow = 8;
    static constexpr int Gap = 8;
    QString wrapped_title;
    int wrapped_width = 0;
    QFont wrapped_font;
    QStringList lines;
    int widest_line = 0;
    bool above = true;
};

GameHome::GameHome(GameListModel* library_, Core::System& system_,
                   const PlayTime::PlayTimeManager& play_time_, LibraryArtwork& artwork,
                   QWidget* parent,
                   Presentation presentation)
    : QWidget(parent), library(library_), system(system_), play_time(play_time_),
      store_artwork(new HomeStoreArtwork(artwork, this)),
      library_body(new QWidget(this)),
      view(new ShelfView(library_body, presentation == Presentation::Showcase)),
      tiles(new QStandardItemModel(this)),
      library_row(new QHBoxLayout(library_body)), status_bar(new QWidget(this)),
      collection_bar(new QWidget(this)), collection_header(new QHBoxLayout(collection_bar)),
      sort_rail(new QWidget(library_body)), heading(new QLabel(this)),
      profile_picture(new QToolButton(this)), profile_name(new QLabel(this)), clock(new QLabel(this)),
      network_icon(new QLabel(this)), sort_label(new QLabel(collection_bar)),
      empty_message(new QLabel(library_body)), loading_panel(new QWidget(library_body)),
      loading_covers(new LibraryLoadingCovers(loading_panel)),
      loading_message(new QLabel(loading_panel)), tile_halo(new FocusHalo(view->viewport())),
      profile_hover_halo(new FocusHalo(this)),
      title_bubble(new CoverTitleBubble(this)), transition_overlay(new LibraryPageTransition(this)),
      sort_button(new QPushButton(sort_rail)),
      back_button(new QPushButton(collection_bar)), sort_menu(new QMenu(sort_button)),
      sort_actions(new QActionGroup(sort_menu)), clock_timer(new QTimer(this)),
      refresh_timer(new QTimer(this)), page_transition(new QVariantAnimation(this)) {
    window()->installEventFilter(this);
    status_bar->setObjectName(QStringLiteral("gameHomeStatus"));
    library_body->setObjectName(QStringLiteral("gameHomeBody"));
    loading_panel->setObjectName(QStringLiteral("gameHomeLoadingPanel"));
    loading_covers->setObjectName(QStringLiteral("gameHomeLoadingCovers"));
    setStyleSheet(QStringLiteral(
        "QWidget#gameHomeStatus, QWidget#gameHomeBody, QWidget#gameHomeLoadingPanel, "
        "QWidget#gameHomeLoadingCovers, QWidget#gameHomeStatus QLabel, QWidget#gameHomeBody QLabel "
        "{ background-color: transparent; }"));
    store_artwork->lower();
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(24, 16, 24, 12);
    layout->setSpacing(10);
    if (presentation == Presentation::Showcase) {
        setObjectName(QStringLiteral("gameShowcaseHome"));
        layout->setContentsMargins(34, 20, 34, 12);
        showcase_details = new GameShowcaseDetails(library_body);
        showcase_details->hide();
        auto* play = showcase_details->PlayButton();
        auto* more = showcase_details->MoreButton();
        for (auto* action : {play, more}) {
            action->setProperty("controllerNativeDirection", true);
            action->installEventFilter(this);
        }
        connect(play, &QPushButton::clicked, this, [this] {
            if (IsShelfVisible() && SourceIndex(view->currentIndex()).isValid()) {
                Activate(view->currentIndex());
            }
        });
        connect(more, &QPushButton::clicked, this, [this, more] {
            if (const auto source = SourceIndex(view->currentIndex());
                IsShelfVisible() && source.isValid()) {
                emit GameMenuRequested(source, more->mapToGlobal(more->rect().bottomLeft()));
            }
        });
        store_artwork->EnableShowcaseShades();
        status_bar->setStyleSheet(QStringLiteral(
            "QWidget#gameHomeStatus QLabel { color: #f5faf8; background: transparent; }"));
    }

    auto* status = new QHBoxLayout(status_bar);
    status->setContentsMargins(0, 0, 0, 0);
    status->addWidget(profile_picture, 0, Qt::AlignVCenter);
    status->addWidget(profile_name, 0, Qt::AlignVCenter);
    status->addStretch();
    status->addWidget(clock, 0, Qt::AlignVCenter);
    status->addWidget(network_icon, 0, Qt::AlignVCenter);
    layout->addWidget(status_bar);
    profile_picture->setFixedSize(AvatarSide, AvatarSide);
    profile_picture->setIconSize(QSize(AvatarSide, AvatarSide));
    profile_picture->setFocusPolicy(Qt::StrongFocus);
    profile_picture->setMouseTracking(true);
    Lichii::UiFeedback::SetFocusCue(*profile_picture, Lichii::UiFeedback::Cue::ProfileFocus);
    profile_picture->setStyleSheet(QStringLiteral("QToolButton { border: 0; padding: 0; background: transparent; }"));
    profile_picture->setProperty("focusHaloRadius", AvatarSide / 2.0);
    profile_picture->setProperty("controllerMenuAbove", true);
    profile_picture->installEventFilter(this);
    connect(profile_picture, &QToolButton::clicked, this, &GameHome::ProfileRequested);
    network_icon->setFixedSize(24, 22);
    network_icon->setAlignment(Qt::AlignCenter);

    QFont heading_font = font();
    heading_font.setBold(true);
    if (heading_font.pixelSize() > 0) {
        heading_font.setPixelSize(qRound(heading_font.pixelSize() * 1.22));
    } else {
        heading_font.setPointSizeF(heading_font.pointSizeF() * 1.22);
    }
    heading->setFont(heading_font);
    clock->setFont(heading_font);
    collection_header->setContentsMargins(0, 0, 0, 0);
    collection_header->addWidget(back_button);
    collection_header->addWidget(heading);
    collection_header->addStretch();
    collection_header->addWidget(sort_label);
    layout->addWidget(collection_bar);

    library_row->setContentsMargins(0, 0, 0, 0);
    auto* rail = new QVBoxLayout(sort_rail);
    rail->setContentsMargins(0, TileInset, 0, 0);
    rail->addWidget(sort_button);
    rail->addStretch();
    library_row->addWidget(sort_rail);
    layout->addWidget(library_body, 1);
    library_body->installEventFilter(this);
    empty_message->setAlignment(Qt::AlignCenter);
    empty_message->setAttribute(Qt::WA_TransparentForMouseEvents);
    empty_message->hide();
    loading_message->setObjectName(QStringLiteral("gameLibraryLoading"));
    loading_message->setAlignment(Qt::AlignCenter);
    loading_message->setWordWrap(true);
    loading_panel->hide();

    view->setModel(tiles);
    page_transition->setStartValue(1.0);
    page_transition->setEndValue(0.0);
    page_transition->setDuration(230);
    page_transition->setEasingCurve(QEasingCurve::InOutSine);
    connect(page_transition, &QVariantAnimation::valueChanged, transition_overlay,
            [this](const QVariant& value) { transition_overlay->SetOpacity(value.toReal()); });
    connect(page_transition, &QVariantAnimation::finished, this, [this] {
        transition_overlay->Clear();
        UpdateTileFocus();
    });
    view->setItemDelegate(new TileDelegate(view, showcase_details != nullptr));
    view->setViewMode(QListView::IconMode);
    view->setMovement(QListView::Static);
    view->setResizeMode(QListView::Adjust);
    view->setUniformItemSizes(true);
    view->setEditTriggers(QAbstractItemView::NoEditTriggers);
    view->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    view->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    view->setMouseTracking(true);
    view->setFrameShape(QFrame::NoFrame);
    view->setContextMenuPolicy(Qt::CustomContextMenu);
    view->installEventFilter(this);
    view->viewport()->installEventFilter(this);
    view->viewport()->setProperty(Lichii::UiFeedback::PointerFeedbackManagedProperty, true);
    sort_button->installEventFilter(this);
    back_button->installEventFilter(this);
    setFocusProxy(view);
    view->setProperty("controllerNativeDirection", true);

    for (const Sort order :
         {Sort::Recent, Sort::Longest, Sort::Shortest, Sort::Name, Sort::Publisher}) {
        auto* action = sort_menu->addAction(SortName(order));
        sort_actions->addAction(action);
        action->setCheckable(true);
        action->setChecked(order == sort);
        action->setData(static_cast<int>(order));
    }
    connect(sort_actions, &QActionGroup::triggered, this, [this](QAction* action) {
        const auto order = static_cast<Sort>(action->data().toInt());
        if (order == sort) {
            return;
        }
        sort = order;
        collection_selection = {};
        Refresh(true);
        Retranslate();
        QTimer::singleShot(0, this, [this] {
            if (collection && !loading && isVisible()) {
                FocusLibrary();
            }
        });
    });
    connect(sort_button, &QPushButton::clicked, this, [this] {
        sort_button->setFocus();
        sort_menu->popup(sort_button->mapToGlobal(QPoint(0, sort_button->height())));
        sort_menu->setActiveAction(sort_actions->checkedAction());
    });
    connect(back_button, &QPushButton::clicked, this, [this] { ReturnToShelf(); });
    back_button->setProperty("controllerMenuAbove", true);
    back_button->setProperty("controllerBackButton", true);
    connect(view, &QListView::clicked, this, [this](const QModelIndex& index) {
        const auto source = SourceIndex(index);
        if (source.data(GameListItemPath::SuspendedRole).toBool() || (!collection && !source.isValid())) {
            Activate(index);
        }
    });
    connect(view, &QListView::doubleClicked, this, [this](const QModelIndex& index) {
        if (const auto source = SourceIndex(index); source.isValid()) {
            emit GameActivated(source);
        }
    });
    connect(view->selectionModel(), &QItemSelectionModel::currentChanged, this,
            [this](const QModelIndex& current) {
                if (current.isValid()) {
                    GameKey key{current.data(GameListItemPath::FullPathRole).toString(),
                                current.data(GameListItemPath::ProgramIdRole).toULongLong()};
                    if (collection) {
                        collection_selection = key;
                    } else {
                        shelf_selection = key;
                        shelf_all_games = key.first.isEmpty();
                    }
                }
                if (view->updatesEnabled()) {
                    static_cast<ShelfView*>(view)->UpdateRibbonSelection(true, !mouse_navigation);
                    UpdateStoreArtwork();
                    UpdateShowcaseDetails();
                }
                UpdateTileFocus();
            });
    connect(view->horizontalScrollBar(), &QScrollBar::valueChanged, this, &GameHome::UpdateTileFocus);
    connect(view->verticalScrollBar(), &QScrollBar::valueChanged, this, &GameHome::UpdateTileFocus);
    connect(&static_cast<ShelfView*>(view)->RibbonMotion(), &QVariantAnimation::valueChanged, this,
            &GameHome::UpdateTileFocus);
    connect(&static_cast<ShelfView*>(view)->RibbonMotion(), &QVariantAnimation::finished, this,
            &GameHome::UpdateTileFocus);

    clock_timer->setInterval(5000);
    connect(clock_timer, &QTimer::timeout, this, &GameHome::UpdateStatus);
    refresh_timer->setSingleShot(true);
    connect(refresh_timer, &QTimer::timeout, this, [this] { Refresh(); });
    connect(library, &QAbstractItemModel::dataChanged, this,
            [this](const QModelIndex& first, const QModelIndex& last, const QList<int>& roles) {
                const auto art_role = [](int role) {
                    return role == Qt::DecorationRole || role == GameListItemPath::HasIconRole ||
                           role == GameListItemPath::CustomCoverRole;
                };
                if (roles.isEmpty() || !std::ranges::all_of(roles, art_role)) {
                    QueueRefresh();
                } else if (roles.contains(Qt::DecorationRole)) {
                    UpdateTileArtwork(first, last);
                }
            });
    ShowCollection(false);
}

QListView* GameHome::View() const {
    return view;
}

QWidget* GameHome::NavigationTarget() const {
    return collection ? static_cast<QWidget*>(back_button) : profile_picture;
}

bool GameHome::ReturnToShelf(bool animate) {
    if (!collection) {
        return false;
    }
    mouse_navigation = false;
    ShowCollection(false, animate);
    if (animate && IsShelfVisible()) {
        Lichii::UiFeedback::Play(Lichii::UiFeedback::Cue::HomeReturn);
    }
    return true;
}

bool GameHome::IsShelfVisible() const {
    return isVisible() && !collection && !loading;
}

bool GameHome::OpenSelectedGameMenu() {
    if (loading || !view->hasFocus()) {
        return false;
    }
    const auto tile = view->currentIndex();
    const auto source = SourceIndex(tile);
    if (!source.isValid()) {
        return false;
    }

    mouse_navigation = false;
    hover_position.reset();
    auto* viewport = view->viewport();
    const QRect area = viewport->rect();
    const QRect visible = area.intersected(view->visualRect(tile));
    const QPoint anchor = visible.isEmpty() ? area.center() : visible.center();
    emit GameMenuRequested(source, viewport->mapToGlobal(anchor));
    UpdateTileFocus();
    return true;
}

QModelIndex GameHome::SourceIndex(const QModelIndex& index) const {
    if (index.model() != tiles) {
        return {};
    }
    return index.data(SourceIndexRole).value<QPersistentModelIndex>();
}

QModelIndex GameHome::GetFilterResult() {
    if (refresh_timer->isActive()) {
        Refresh();
    }
    // The All Games tile has no source row and does not count as a search result.
    if (SourceIndex(tiles->index(1, 0)).isValid()) {
        return {};
    }
    return SourceIndex(tiles->index(0, 0));
}

QPair<QRect, QPixmap> GameHome::CoverForGame(const QString& filename, qulonglong program_id,
                                          const QWidget& surface) const {
    if (!isVisible() || !view->isVisible() || filename.isEmpty()) {
        return {};
    }

    const QFileInfo file(filename);
    const auto game_path = LibraryPathKey(file.absoluteFilePath());
    const auto loose_path = LibraryPathKey(file.fileName()) == QStringLiteral("main")
                                ? LibraryPathKey(file.absolutePath())
                                : QString{};
    const auto cover_for = [&](const QModelIndex& index) -> QPair<QRect, QPixmap> {
        const auto source = SourceIndex(index);
        if (!source.isValid() ||
            (program_id != 0 &&
             source.data(GameListItemPath::ProgramIdRole).toULongLong() != program_id)) {
            return {};
        }
        const auto path = source.data(GameListItemPath::FullPathRole).toString();
        if (path.isEmpty()) {
            return {};
        }
        const auto entry = LibraryPathKey(QFileInfo(path).absoluteFilePath());
        if (entry != game_path && entry != loose_path) {
            return {};
        }

        auto cover = index.data(Qt::DecorationRole).value<QPixmap>();
        const auto bounds = TileCoverRect(view->visualRect(index), cover);
        const auto visible = bounds.intersected(view->viewport()->rect());
        if (cover.isNull() || visible.isEmpty()) {
            return {};
        }
        if (visible != bounds) {
            const qreal x_scale = qreal(cover.width()) / bounds.width();
            const qreal y_scale = qreal(cover.height()) / bounds.height();
            const QRectF crop((visible.x() - bounds.x()) * x_scale,
                              (visible.y() - bounds.y()) * y_scale, visible.width() * x_scale,
                              visible.height() * y_scale);
            cover = cover.copy(crop.toAlignedRect().intersected(cover.rect()));
        }
        return {QRect(view->viewport()->mapTo(&surface, visible.topLeft()), visible.size()),
                std::move(cover)};
    };

    if (auto cover = cover_for(view->currentIndex()); !cover.first.isEmpty()) {
        return cover;
    }
    for (int row = 0; row < tiles->rowCount(); ++row) {
        if (auto cover = cover_for(tiles->index(row, 0)); !cover.first.isEmpty()) {
            return cover;
        }
    }
    return {};
}

void GameHome::FocusLibrary() {
    view->setFocus();
}

void GameHome::FocusSuspendedGame() {
    const auto matches = tiles->match(tiles->index(0, 0), GameListItemPath::SuspendedRole, true,
                                      1, Qt::MatchExactly);
    if (!matches.isEmpty()) {
        view->setCurrentIndex(matches.front());
        view->doItemsLayout();
        view->scrollTo(matches.front());
    }

    FocusLibrary();
}

void GameHome::QueueRefresh() {
    if (isVisible() && isEnabled() && !loading) {
        refresh_timer->start();
    }
}

QPixmap GameHome::TileArtwork(const QModelIndex& source) const {
    const auto cover = source.data(Qt::DecorationRole).value<QPixmap>();
    if (!showcase_details || collection ||
        std::max(cover.width(), cover.height()) <= ShowcaseShelfCoverSide) {
        return cover;
    }

    // Downsample once before the animated shelf draws the icon at smaller sizes.
    const auto key = QStringLiteral("Lichii/ShowcaseShelfCover/%1").arg(cover.cacheKey());
    QPixmap scaled;
    if (!QPixmapCache::find(key, &scaled)) {
        scaled = cover.scaled(ShowcaseShelfCoverSide, ShowcaseShelfCoverSide, Qt::KeepAspectRatio,
                              Qt::SmoothTransformation);
        QPixmapCache::insert(key, scaled);
    }
    return scaled;
}

void GameHome::UpdateTileArtwork(const QModelIndex& first, const QModelIndex& last) {
    for (int row = 0; row < tiles->rowCount(); ++row) {
        auto* tile = tiles->item(row);
        const auto source = SourceIndex(tile->index());
        if (source.isValid() && source.parent() == first.parent() &&
            source.row() >= first.row() && source.row() <= last.row()) {
            tile->setData(TileArtwork(source), Qt::DecorationRole);
        }
    }
    UpdateTileFocus();
}

void GameHome::KeepNewestGamesVisible() {
    if (filter.isEmpty() && view->currentIndex().row() <= 0) {
        if (!collection) {
            shelf_selection = {};
            shelf_all_games = false;
        } else if (sort == Sort::Recent) {
            collection_selection = {};
        }
    }
}

void GameHome::Refresh(bool reset_position) {
    refresh_timer->stop();
    if (!isEnabled() || loading) {
        return;
    }

    const auto selection = collection ? collection_selection : shelf_selection;
    const bool restore_all_games = shelf_all_games;
    const QPoint scroll_position(view->horizontalScrollBar()->value(),
                                 view->verticalScrollBar()->value());

    struct Entry {
        QPersistentModelIndex source;
        GameKey key;
        QString title;
        QString publisher;
        qulonglong time;
        qsizetype recent;
    };
    QHash<QString, qsizetype> recent_ranks;
    const auto& new_games = UISettings::values.new_library_paths;
    const auto& recent_files = UISettings::values.recent_files;
    for (qsizetype i = recent_files.size(); i > 0; --i) {
        recent_ranks.insert(LibraryPathKey(recent_files.at(i - 1)), new_games.size() + i - 1);
    }
    for (qsizetype i = 0; i < new_games.size(); ++i) {
        recent_ranks.insert(new_games.at(i), i);
    }

    std::vector<Entry> entries;
    QSet<GameKey> seen;
    constexpr auto unplayed = std::numeric_limits<qsizetype>::max();
    int total = 0;
    for (int row = 0; row < library->rowCount(); ++row) {
        const auto* item = library->item(row);
        if (item->data(GameListItem::TypeRole).value<GameListItemType>() !=
            GameListItemType::Game) {
            continue;
        }
        const QString path = item->data(GameListItemPath::FullPathRole).toString();
        const QString key = LibraryPathKey(path);
        const auto program_id = item->data(GameListItemPath::ProgramIdRole).toULongLong();
        if (seen.contains({key, program_id})) {
            continue;
        }
        seen.insert({key, program_id});
        ++total;
        if (!Lichii::FilterMatches(filter, item)) {
            continue;
        }
        const auto time = item->index().siblingAtColumn(GameListModel::COLUMN_PLAY_TIME);
        QString title = item->data(GameListItemPath::TitleRole).toString().simplified();
        if (title.isEmpty()) {
            title = QFileInfo(path).completeBaseName();
        }
        const auto recent =
            recent_ranks.value(key, recent_ranks.value(key + QStringLiteral("/main"), unplayed));
        entries.push_back({QPersistentModelIndex(item->index()),
                           {path, program_id},
                           title,
                           item->data(GameListItemPath::PublisherRole).toString(),
                           time.data(GameListItemPlayTime::PlayTimeRole).toULongLong(),
                           recent});
    }

    const Sort order = collection ? sort : Sort::Recent;
    const auto& language = UISettings::values.language.GetValue();
    QCollator collator(language.empty() ? QLocale{} : QLocale(QString::fromStdString(language)));
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    collator.setNumericMode(true);
    std::ranges::sort(entries, [&](const Entry& lhs, const Entry& rhs) {
        if (order == Sort::Recent && lhs.recent != rhs.recent) {
            return lhs.recent < rhs.recent;
        }
        if (lhs.time != rhs.time) {
            if (order == Sort::Longest) {
                return lhs.time > rhs.time;
            }
            if (order == Sort::Shortest) {
                return lhs.time < rhs.time;
            }
        }
        if (order == Sort::Publisher) {
            if (lhs.publisher.isEmpty() != rhs.publisher.isEmpty()) {
                return !lhs.publisher.isEmpty();
            }
            if (const int compare = collator.compare(lhs.publisher, rhs.publisher); compare != 0) {
                return compare < 0;
            }
        }
        if (const int compare = collator.compare(lhs.title, rhs.title); compare != 0) {
            return compare < 0;
        }
        return lhs.key < rhs.key;
    });

    int restore = 0;
    const int count = static_cast<int>(entries.size());
    const int shown = collection ? count : std::min(count, ShelfLimit);
    // Keep a game in progress on the shelf even when it was launched outside the shelf.
    if (!collection) {
        const auto suspended = std::ranges::find_if(entries, [](const Entry& entry) {
            return entry.source.data(GameListItemPath::SuspendedRole).toBool();
        });
        if (suspended != entries.end() && std::distance(entries.begin(), suspended) >= shown) {
            std::rotate(entries.begin(), suspended, std::next(suspended));
        }
    }

    QPixmap placeholder;
    QList<QStandardItem*> next_tiles;
    next_tiles.reserve(shown + 1);
    for (int i = 0; i < shown; ++i) {
        const auto& entry = entries[i];
        auto* tile = new QStandardItem(entry.title);
        QPixmap art = TileArtwork(entry.source);
        if (art.isNull() || !entry.source.data(GameListItemPath::HasIconRole).toBool()) {
            if (placeholder.isNull()) {
                placeholder = GetDefaultIcon(HomeCoverSize, true);
            }
            art = placeholder;
        }
        tile->setData(art, Qt::DecorationRole);
        tile->setData(QVariant::fromValue(entry.source), SourceIndexRole);
        tile->setData(entry.key.first, GameListItemPath::FullPathRole);
        tile->setData(entry.key.second, GameListItemPath::ProgramIdRole);
        if (entry.source.data(GameListItemPath::SuspendedRole).toBool()) {
            tile->setData(true, GameListItemPath::SuspendedRole);
            tile->setAccessibleDescription(entry.source.data(Qt::AccessibleDescriptionRole).toString());
        }
        if (entry.key == selection) {
            restore = i;
        }
        next_tiles.append(tile);
    }
    if (!collection && total > 0) {
        auto* all_games = new QStandardItem(tr("All Games"));
        next_tiles.append(all_games);
        if (restore_all_games) {
            restore = shown;
        }
    }
    // A stacked parent can suspend updates while showing this page. Only resume updates
    // that this refresh suspended itself.
    const bool suspend_updates = view->updatesEnabled();
    if (suspend_updates) {
        view->setUpdatesEnabled(false);
    }
    tiles->clear();
    tiles->invisibleRootItem()->appendRows(next_tiles);
    UpdateTileSizes();
    view->doItemsLayout();
    const auto next = tiles->index(restore, 0);
    view->setCurrentIndex(next);
    static_cast<ShelfView*>(view)->RestoreScroll(reset_position ? QPoint{} : scroll_position);
    static_cast<ShelfView*>(view)->UpdateRibbonSelection(false, reset_position || !mouse_navigation);
    empty_message->setVisible(!next.isValid());
    empty_message->raise();
    if (suspend_updates) {
        view->setUpdatesEnabled(true);
    }
    UpdateStoreArtwork();
    UpdateShowcaseDetails();
    UpdateTileFocus();
    emit FilterResultReady(count, total);
}

void GameHome::SetFilter(const QString& text) {
    if (filter != text) {
        filter = text;
        QueueRefresh();
    }
}

void GameHome::SetLoading(bool show) {
    if (loading == show) {
        return;
    }
    loading = show;
    if (loading) {
        StopPageTransition();
        empty_message->hide();
        title_bubble->hide();
        tile_halo->hide();
        UpdateTileSizes();
        loading_panel->raise();
    }
    view->setVisible(!loading);
    sort_rail->setVisible(collection && !loading);
    loading_panel->setVisible(loading);
    UpdateStoreArtwork();
    UpdateShowcaseDetails();
}

QString GameHome::SortName(Sort order) const {
    switch (order) {
    case Sort::Recent:
        return tr("Recently Played");
    case Sort::Longest:
        return tr("Play Time (Longest First)");
    case Sort::Shortest:
        return tr("Play Time (Shortest First)");
    case Sort::Name:
        return tr("Software Name");
    case Sort::Publisher:
        return tr("Publisher");
    }
    return {};
}

void GameHome::Retranslate() {
    heading->setText(collection ? tr("All Games") : tr("Game Library"));
    view->setAccessibleName(heading->text());
    profile_picture->setAccessibleName(tr("User profile"));
    empty_message->setText(tr("No matching games"));
    loading_message->setText(tr("Scanning game library…"));
    back_button->setText(tr("Back"));
    sort_button->setText(tr("Sort"));
    UpdateCollectionButtons();
    sort_label->setText(SortName(sort));
    for (auto* action : sort_actions->actions()) {
        action->setText(SortName(static_cast<Sort>(action->data().toInt())));
    }
}

void GameHome::ShowCollection(bool show, bool animate) {
    QPixmap outgoing = animate && collection != show && isVisible() && !loading ? grab() : QPixmap{};
    StopPageTransition();
    collection = show;
    store_artwork->setVisible(!show);
    if (show) {
        collection_selection = {};
    } else {
        shelf_selection = {};
        shelf_all_games = false;
    }
    hover_position.reset();
    view->setCurrentIndex({});
    UpdateStoreArtwork();
    UpdateShowcaseDetails();
    status_bar->setVisible(!show);
    collection_bar->setVisible(show);
    sort_rail->setVisible(show && !loading);
    if (show) {
        clock_timer->stop();
    } else if (isVisible()) {
        UpdateStatus();
        clock_timer->start();
    }
    view->setFlow(QListView::LeftToRight);
    view->setWrapping(show);
    static_cast<ShelfView*>(view)->UpdateRibbonSelection(false, true);
    view->setVerticalScrollBarPolicy(show ? Qt::ScrollBarAlwaysOn : Qt::ScrollBarAlwaysOff);
    if (show) {
        library_row->addWidget(view, 1);
    } else {
        library_row->removeWidget(view);
    }
    Retranslate();
    UpdateTileSizes();
    if (isVisible() && !loading) {
        Refresh(true);
        FocusLibrary();
        if (!outgoing.isNull()) {
            transition_overlay->SetFrame(std::move(outgoing));
            page_transition->start();
            UpdateTileFocus();
        }
    }
}

void GameHome::Activate(const QModelIndex& index) {
    if (const auto source = SourceIndex(index); source.isValid()) {
        emit GameActivated(source);
    } else if (!collection && index.isValid()) {
        Lichii::UiFeedback::Play(Lichii::UiFeedback::Cue::AllGamesOpen);
        ShowCollection(true);
    }
}

void GameHome::FocusFromSearch() {
    if (loading) {
        return;
    }
    auto target = view->currentIndex();
    if (collection || !target.isValid()) {
        target = tiles->index(collection ? tiles->rowCount() - 1 : 0, 0);
    }
    if (target.isValid()) {
        FocusLibrary();
        view->setCurrentIndex(target);
        view->scrollTo(target);
    }
}

bool GameHome::HandleKey(Qt::Key key, bool repeated) {
    if (!repeated || key != boundary_direction) {
        navigation_boundary.Reset();
    }
    boundary_direction = key;
    const auto blocked = [this] {
        if (navigation_boundary.Arrive()) {
            Lichii::UiFeedback::Play(Lichii::UiFeedback::Cue::CursorError);
        }
    };
    if (mouse_navigation) {
        mouse_navigation = false;
        hover_position.reset();
        profile_hover_halo->hide();
        UpdateTileFocus();
    }
    if (key == Qt::Key_Escape && ReturnToShelf()) {
        return true;
    }
    if (collection && key == Qt::Key_F) {
        sort_button->click();
        return true;
    }
    if (profile_picture->hasFocus()) {
        if (key == Qt::Key_Down) {
            const auto first = tiles->index(0, 0);
            view->setCurrentIndex(first);
            if (first.isValid()) {
                view->scrollTo(first);
            }
            FocusLibrary();
            return true;
        }
        if (key == Qt::Key_Enter || key == Qt::Key_Return) {
            profile_picture->click();
            return true;
        }
        return false;
    }
    if (sort_button->hasFocus() || back_button->hasFocus()) {
        if (sort_button->hasFocus() && (key == Qt::Key_Up || key == Qt::Key_Left)) {
            back_button->setFocus();
            return true;
        }
        if (back_button->hasFocus() && key == Qt::Key_Down) {
            sort_button->setFocus();
            return true;
        }
        if (key == Qt::Key_Right) {
            FocusLibrary();
            return true;
        }
        if (key == Qt::Key_Enter || key == Qt::Key_Return) {
            (sort_button->hasFocus() ? sort_button : back_button)->click();
            return true;
        }
        return false;
    }

    if (showcase_details && showcase_details->PlayButton()->isVisible()) {
        auto* play = showcase_details->PlayButton();
        auto* more = showcase_details->MoreButton();
        if (play->hasFocus() || more->hasFocus()) {
            switch (key) {
            case Qt::Key_Left:
                play->setFocus();
                return true;
            case Qt::Key_Right:
                more->setFocus();
                return true;
            case Qt::Key_Up:
            case Qt::Key_Escape:
                FocusLibrary();
                return true;
            case Qt::Key_Down:
                if (!repeated) {
                    emit SearchFocusRequested();
                }
                return true;
            case Qt::Key_Enter:
            case Qt::Key_Return:
                if (!repeated) {
                    (play->hasFocus() ? play : more)->click();
                }
                return true;
            default:
                return false;
            }
        }
        if (key == Qt::Key_Down && view->hasFocus()) {
            if (!repeated) {
                play->setFocus();
            }
            return true;
        }
    }

    if (!collection && (key == Qt::Key_Up || key == Qt::Key_Escape)) {
        profile_picture->setFocus();
        return true;
    }
    if (!collection && key == Qt::Key_Down) {
        emit SearchFocusRequested();
        return true;
    }

    const int row = view->currentIndex().row();
    if (key == Qt::Key_Menu && view->hasFocus()) {
        OpenSelectedGameMenu();
        return true;
    }
    if (key == Qt::Key_Enter || key == Qt::Key_Return) {
        const auto tile = view->currentIndex();
        if (tile.isValid()) {
            Activate(tile);
            return true;
        }
        return false;
    }
    if (collection && key == Qt::Key_Left && (row < 0 || row % columns == 0)) {
        if (!repeated) {
            sort_button->setFocus();
        } else {
            blocked();
        }
        return true;
    }
    const int last = tiles->rowCount() - 1;
    int next = std::max(0, row);
    bool wrapped = false;
    if (!collection && !showcase_details && (key == Qt::Key_Left || key == Qt::Key_Right)) {
        const auto step = Lichii::ControllerFocus::StepAcrossRow(
            row, last + 1, key == Qt::Key_Left ? -1 : 1, repeated);
        next = step.index;
        wrapped = step.wrapped;
    } else if (key == Qt::Key_Left) {
        next = std::max(0, row - 1);
    } else if (key == Qt::Key_Right) {
        next = collection && row >= 0 && (row + 1) % columns == 0 ? row : row + 1;
    } else if (collection && key == Qt::Key_Up) {
        if (row < columns) {
            if (!repeated) {
                back_button->setFocus();
            } else {
                blocked();
            }
            return true;
        }
        next = row - columns;
    } else if (collection && key == Qt::Key_Down) {
        if (row >= 0 && row / columns == last / columns) {
            if (!repeated) {
                emit SearchFocusRequested();
            } else {
                blocked();
            }
            return true;
        }
        next = row < 0 ? 0 : row + columns;
    } else {
        return false;
    }
    if (last >= 0) {
        const auto target = tiles->index(std::clamp(next, 0, last), 0);
        if (target != view->currentIndex()) {
            navigation_boundary.Reset();
            using Lichii::UiFeedback::Cue;
            auto* shelf = static_cast<ShelfView*>(view);
            if (wrapped) {
                auto* bar = view->horizontalScrollBar();
                const int scroll = next == 0 ? bar->minimum() : bar->maximum();
                shelf->WrapTo(target, scroll);
            } else {
                shelf->NavigateTo(target);
            }
            Lichii::UiFeedback::Play(SourceIndex(target).isValid() ? Cue::GameFocus
                                                                 : Cue::AllGamesFocus);
        } else {
            blocked();
        }
    } else {
        blocked();
    }
    return true;
}

QModelIndex GameHome::TileAt(QPoint position) const {
    const auto index = view->indexAt(position);
    if (index.isValid() &&
        TileCoverRect(view->visualRect(index), index.data(Qt::DecorationRole).value<QPixmap>())
            .contains(position)) {
        return index;
    }
    return {};
}

bool GameHome::CanHoverSelect() const {
    return isActiveWindow() && !QApplication::activePopupWidget() &&
           page_transition->state() != QAbstractAnimation::Running &&
           !window()->property(Lichii::KeyboardOverlay::VisibleProperty).toBool();
}

bool GameHome::eventFilter(QObject* watched, QEvent* event) {
    if (watched == window() && event->type() == QEvent::DynamicPropertyChange &&
        static_cast<QDynamicPropertyChangeEvent*>(event)->propertyName() ==
            Lichii::KeyboardOverlay::VisibleProperty) {
        hover_position.reset();
        profile_hover_halo->hide();
        UpdateTileFocus();
    }
    if (event->type() == QEvent::KeyPress && isVisible() && isEnabled()) {
        auto* key = static_cast<QKeyEvent*>(event);
        if (key->modifiers() == Qt::NoModifier &&
            HandleKey(static_cast<Qt::Key>(key->key()), key->isAutoRepeat())) {
            return true;
        }
    }
    if (watched == view) {
        if (event->type() == QEvent::FocusIn || event->type() == QEvent::FocusOut) {
            UpdateTileFocus();
        }
    } else if (watched == view->viewport()) {
        switch (event->type()) {
        case QEvent::Resize:
            if (collection) {
                UpdateTileSizes();
            }
            QTimer::singleShot(0, this, &GameHome::UpdateTileFocus);
            break;
        case QEvent::MouseButtonPress: {
            const auto* mouse = static_cast<QMouseEvent*>(event);
            mouse_navigation = true;
            hover_position = mouse->position().toPoint();
            const auto index = TileAt(*hover_position);
            if (mouse->button() == Qt::LeftButton && view->isEnabled() && index.isValid()) {
                using Lichii::UiFeedback::Cue;
                Lichii::UiFeedback::Play(SourceIndex(index).isValid() ? Cue::GameFocus
                                                                     : Cue::AllGamesFocus);
            }
            UpdateTileFocus();
            break;
        }
        case QEvent::MouseMove: {
            const auto* mouse = static_cast<QMouseEvent*>(event);
            mouse_navigation = true;
            hover_position = mouse->position().toPoint();
            if (!collection && !loading && view->isEnabled() && mouse->buttons() == Qt::NoButton &&
                CanHoverSelect()) {
                const auto index = TileAt(*hover_position);
                if (index.isValid() && static_cast<ShelfView*>(view)->SelectUnderPointer(index)) {
                    using Lichii::UiFeedback::Cue;
                    Lichii::UiFeedback::Play(SourceIndex(index).isValid() ? Cue::GameFocus
                                                                         : Cue::AllGamesFocus);
                }
            }
            UpdateTileFocus();
            break;
        }
        case QEvent::Wheel:
            mouse_navigation = true;
            hover_position = static_cast<QWheelEvent*>(event)->position().toPoint();
            UpdateTileFocus();
            break;
        case QEvent::Leave:
            hover_position.reset();
            UpdateTileFocus();
            break;
        default:
            break;
        }
    } else if (watched == profile_picture && event->type() == QEvent::MouseMove &&
               profile_picture->isEnabled() && CanHoverSelect() &&
               static_cast<QMouseEvent*>(event)->buttons() == Qt::NoButton) {
        mouse_navigation = true;
        hover_position.reset();
        if (!profile_picture->hasFocus()) {
            profile_picture->setFocus(Qt::MouseFocusReason);
            Lichii::UiFeedback::Play(Lichii::UiFeedback::FocusCue(*profile_picture));
        }
        if (profile_hover_halo->isHidden()) {
            const QRect area(profile_picture->mapTo(this, QPoint{}), profile_picture->size());
            profile_hover_halo->ShowAround(area, AvatarSide / 2.0, FocusHalo::Weight::Thin);
        }
        UpdateTileFocus();
    } else if (watched == profile_picture &&
               (event->type() == QEvent::Leave || event->type() == QEvent::FocusOut)) {
        profile_hover_halo->hide();
    } else if ((watched == back_button || watched == sort_button || watched == profile_picture) &&
               event->type() == QEvent::MouseButtonPress) {
        mouse_navigation = true;
        hover_position.reset();
        UpdateTileFocus();
    } else if (watched == library_body &&
               (event->type() == QEvent::Resize || event->type() == QEvent::Move)) {
        UpdateTileSizes();
        QTimer::singleShot(0, this, &GameHome::UpdateTileFocus);
    }
    return QWidget::eventFilter(watched, event);
}

void GameHome::UpdateTileSizes() {
    empty_message->setGeometry(library_body->rect());
    loading_panel->setGeometry(library_body->rect());
    const int available_height = library_body->height();
    const int available_width = library_body->width();
    const int showcase_inset = showcase_details ? ShowcaseLeftInset() : 0;
    if (showcase_details) {
        const int gutter = collection ? std::min(showcase_inset, 28) : 0;
        if (library_row->contentsMargins().right() != gutter) {
            library_row->setContentsMargins(0, 0, gutter, 0);
        }
    }
    int shelf_cell = std::min({std::clamp(available_width / 5, 82, 230), available_width,
                               available_height});
    int status_space = 0;
    if (showcase_details && !collection) {
        const QFontMetrics status_font(ShowcaseStatusFont(view->font()));
        status_space = ShowcaseStatusGap + status_font.height();
        const int label_width = std::max(
            status_font.horizontalAdvance(QCoreApplication::translate("GameList", "Playing")),
            status_font.horizontalAdvance(QCoreApplication::translate("LoadingScreen", "Loading...")));
        const int preferred_min = std::clamp(label_width, 44, 130);
        const int height_limit = std::max(
            0, qFloor((available_height - status_space - 2 * ShowcaseFocusMargin) /
                      ShowcaseSelectedScale));
        shelf_cell = std::min({std::clamp(qRound(height() * 0.10), preferred_min, 130),
                               std::max(preferred_min, available_width / 5), available_height / 4,
                               height_limit});
    }
    const int showcase_top = std::max(0, qRound(height() * 0.115) - library_body->y());
    const int center = showcase_details && !collection
                           ? showcase_top + shelf_cell / 2
                           : height() / (collection ? 2 : 4) - library_body->y();
    if (loading) {
        const int label_height =
            std::min(available_height, std::max(loading_message->sizeHint().height(),
                                                loading_message->heightForWidth(available_width)));
        const int height_for_covers = std::max(0, available_height - label_height - TileInset);
        const int cell = std::clamp(shelf_cell, 0, height_for_covers);
        const int width = std::min(available_width, (ShelfLimit + 1) * cell);
        const int gap = cell > 2 * TileInset ? TileInset : 0;
        const int top = std::clamp(center - cell / 2, 0, available_height - label_height - gap - cell);
        loading_covers->setGeometry((available_width - width) / 2, top, width, cell);
        loading_message->setGeometry(0, top + cell + gap, available_width, label_height);
    }
    if (collection) {
        // QListView wraps cells that touch the viewport edge, including an exact-fit last cell.
        const int available = std::max(1, view->viewport()->width() - 2);
        columns = showcase_details ? std::clamp((available + 70) / 140, 1, 5)
                                   : std::clamp((available + 64) / 128, 1, 8);
        const int cell = std::max(TileInset * 2 + 1, available / columns);
        if (view->gridSize() != QSize(cell, cell)) {
            view->setGridSize(QSize(cell, cell));
        }
        const int grid_left = view->viewport()->mapTo(library_body, QPoint{}).x();
        const int grid_right = grid_left + columns * cell - TileInset;
        const int right_margin = std::max(0, library_body->width() - grid_right);
        if (collection_header->contentsMargins().right() != right_margin) {
            collection_header->setContentsMargins(0, 0, right_margin, 0);
        }
    } else if (showcase_details) {
        const int ribbon_height =
            qCeil(shelf_cell * ShowcaseSelectedScale) + 2 * ShowcaseFocusMargin + status_space;
        const int top = std::clamp(showcase_top - ShowcaseFocusMargin, 0,
                                   std::max(0, available_height - ribbon_height));
        static_cast<ShelfView*>(view)->SetRibbonInset(showcase_inset);
        view->setGridSize(QSize(shelf_cell, ribbon_height));
        view->setGeometry(0, top, available_width, std::min(available_height, ribbon_height));
        static_cast<ShelfView*>(view)->UpdateRibbonSelection(false, false);
        PositionShowcaseDetails();
    } else {
        const int cell = shelf_cell;
        if (cell <= 2 * TileInset) {
            view->setGeometry(library_body->rect());
            return;
        }
        view->setGridSize(QSize(cell, cell));
        const int shelf_width = std::min(available_width, std::max(1, tiles->rowCount()) * cell);
        const int y = std::clamp(center - cell / 2, 0, available_height - cell);
        view->setGeometry((available_width - shelf_width) / 2, y, shelf_width, cell);
    }
}

void GameHome::UpdateTileFocus() {
    if (loading || !view->isVisible() || !view->updatesEnabled() ||
        window()->property(Lichii::KeyboardOverlay::VisibleProperty).toBool() ||
        QApplication::activePopupWidget() ||
        page_transition->state() == QAbstractAnimation::Running) {
        tile_halo->hide();
        title_bubble->hide();
        return;
    }
    auto* viewport = view->viewport();
    const auto index = mouse_navigation && collection
                           ? (hover_position ? TileAt(*hover_position) : QModelIndex{})
                           : (view->hasFocus() ? view->currentIndex() : QModelIndex{});
    const auto tile = index.isValid() ? view->visualRect(index) : QRect{};
    const auto cover = TileCoverRect(tile, index.data(Qt::DecorationRole).value<QPixmap>());
    const auto visible = cover.intersected(viewport->rect());
    if (visible.isEmpty() ||
        (mouse_navigation && (!hover_position || !visible.contains(*hover_position)))) {
        tile_halo->hide();
        title_bubble->hide();
        return;
    }

    const qreal radius = TileCornerRadius(cover, showcase_details != nullptr);
    tile_halo->ShowAround(cover, radius, mouse_navigation ? FocusHalo::Weight::Thin
                                                         : FocusHalo::Weight::Standard);
    if (!showcase_details || collection) {
        const auto origin = viewport->mapTo(this, QPoint{});
        const bool first_row = collection && tile.top() <= TileInset;
        const int title_top = collection ? 4 : status_bar->geometry().bottom() + 1;
        title_bubble->ShowTitle(index.data().toString(), visible.translated(origin), first_row,
                               title_top);
    }
}

void GameHome::UpdateShowcaseDetails() {
    if (!showcase_details) {
        return;
    }
    const auto current = view->currentIndex();
    const bool show = !collection && !loading && current.isValid();
    showcase_details->setVisible(show);
    if (show) {
        const auto id = current.data(GameListItemPath::ProgramIdRole).toULongLong();
        const auto seconds = id == 0 ? 0 : play_time.GetPlayTime(id);
        const auto source = SourceIndex(current);
        showcase_details->SetGame(current.data().toString(), source.isValid(),
                                  source.data(GameListItemPath::SuspendedRole).toBool(),
                                  UISettings::values.last_played.value(id), seconds);
        PositionShowcaseDetails();
    }
}

int GameHome::ShowcaseLeftInset() const {
    return std::max(ShowcaseFocusMargin, qRound(width() * 0.0875) - library_body->x());
}

void GameHome::PositionShowcaseDetails() {
    if (!showcase_details || collection) {
        return;
    }
    const int available_height = library_body->height();
    const int left = ShowcaseLeftInset();
    const int right = std::max(left, library_body->width() - left);
    const int content_width = right - left;
    const int title_size = std::clamp(qRound(height() * 0.046), 24, 56);
    const int details_height = showcase_details->FitWidth(content_width, title_size);
    const int earliest = std::min(view->geometry().bottom() + 16, available_height);
    const int latest = std::max(earliest, available_height - details_height - TileInset);
    const int top = std::clamp(qRound(height() * 0.73) - library_body->y(), earliest, latest);
    showcase_details->setGeometry(left, top, content_width,
                                  std::min(details_height, available_height - top));
}

void GameHome::UpdateStoreArtwork() {
    const auto language = static_cast<int>(Settings::values.language_index.GetValue());
    const auto current = view->currentIndex();
    if (collection || loading || !isVisible() || !current.isValid()) {
        store_artwork->Select(0, language);
        return;
    }

    const auto source = SourceIndex(current);
    u64 id = source.data(GameListItemPath::ProgramIdRole).toULongLong();
    if (source.isValid() &&
        !GameListItemPath::CanUseStoreArtwork(id, source.data(GameListItemPath::FileTypeRole).toString())) {
        id = LibraryArtwork::FallbackBanner(source.data(GameListItemPath::FullPathRole).toString(),
                                            id);
    }
    store_artwork->Select(id, language);
}

void GameHome::StopPageTransition() {
    page_transition->stop();
    transition_overlay->Clear();
}

void GameHome::UpdateCollectionButtons() {
    const QSize icon_size(LibraryButtonIconSize, LibraryButtonIconSize);
    const auto arrow = ThemePixmap("chevron_left", icon_size, devicePixelRatioF());
    back_button->setIcon(arrow.isNull() ? style()->standardIcon(QStyle::SP_ArrowBack) : QIcon(arrow));
    sort_button->setIcon(WidgetIcon("sliders"));
    for (auto* button : {back_button, sort_button}) {
        button->setIconSize(icon_size);
    }
    const QSize size = back_button->sizeHint().expandedTo(sort_button->sizeHint());
    back_button->setFixedSize(size);
    sort_button->setFixedSize(size);
}

void GameHome::UpdateProfile() {
    auto& profiles = system.GetProfileManager();
    const auto id = profiles.GetUser(Settings::values.current_user.GetValue());
    Service::Account::ProfileBase profile{};
    QString name;
    if (id && profiles.GetProfileBase(*id, profile)) {
        name = QString::fromStdString(Common::StringFromFixedZeroTerminatedBuffer(
            reinterpret_cast<const char*>(profile.username.data()), profile.username.size()));
    }
    const QPixmap avatar = id ? NewUserDialog::GetIcon(*id) : NewUserDialog::DefaultAvatar();
    QPixmap circle(AvatarSide * 2, AvatarSide * 2);
    circle.setDevicePixelRatio(2.0);
    circle.fill(Qt::transparent);
    QPainter painter(&circle);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    QPainterPath mask;
    mask.addEllipse(QRectF(0, 0, AvatarSide, AvatarSide));
    painter.setClipPath(mask);
    painter.fillRect(QRect(0, 0, AvatarSide, AvatarSide), palette().alternateBase());
    painter.drawPixmap(QRect(0, 0, AvatarSide, AvatarSide), avatar);
    painter.end();
    profile_picture->setIcon(QIcon(circle));
    static_cast<TileDelegate*>(view->itemDelegate())->SetProfileAvatar(avatar);
    view->viewport()->update();
    profile_name->setTextFormat(Qt::PlainText);
    profile_name->setText(name);
}

void GameHome::UpdateStatus() {
    clock->setText(QLocale().toString(QTime::currentTime(), QLocale::ShortFormat));
    const auto* network = QNetworkInformation::instance();
    const auto medium =
        network ? network->transportMedium() : QNetworkInformation::TransportMedium::Unknown;
    const auto reachability =
        network ? network->reachability() : QNetworkInformation::Reachability::Unknown;
    const bool disconnected = reachability == QNetworkInformation::Reachability::Disconnected;
    const bool wifi = !disconnected && medium == QNetworkInformation::TransportMedium::WiFi;
    auto color = showcase_details ? QColor(245, 250, 248) : palette().color(QPalette::WindowText);
    if (!wifi) {
        color.setAlpha(115);
    }
    network_icon->setToolTip(wifi           ? tr("Wi-Fi connected")
                             : disconnected ? tr("Network disconnected")
                             : medium == QNetworkInformation::TransportMedium::Ethernet
                                 ? tr("Connected via Ethernet")
                                 : tr("Wi-Fi status unavailable"));

    QPixmap icon(48, 44);
    icon.setDevicePixelRatio(2.0);
    icon.fill(Qt::transparent);
    QPainter painter(&icon);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(color, 1.6, Qt::SolidLine, Qt::RoundCap));
    constexpr int center_y = 17;
    for (const int radius : {5, 9, 13}) {
        painter.drawArc(QRectF(12 - radius, center_y - radius, 2 * radius, 2 * radius),
                        52 * 16, 76 * 16);
    }
    painter.setPen(Qt::NoPen);
    painter.setBrush(color);
    painter.drawEllipse(QPointF(12, center_y), 1.25, 1.25);
    painter.end();
    network_icon->setPixmap(icon);
}

void GameHome::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) {
        Retranslate();
        UpdateShowcaseDetails();
        UpdateStatus();
        QueueRefresh();
    } else if (event->type() == QEvent::StyleChange) {
        UpdateCollectionButtons();
        UpdateStatus();
    } else if (event->type() == QEvent::FontChange) {
        UpdateCollectionButtons();
    }
    if (loading && (event->type() == QEvent::LanguageChange ||
                    event->type() == QEvent::StyleChange || event->type() == QEvent::FontChange)) {
        UpdateTileSizes();
    }
    QWidget::changeEvent(event);
}

void GameHome::hideEvent(QHideEvent* event) {
    clock_timer->stop();
    store_artwork->Select(0, static_cast<int>(Settings::values.language_index.GetValue()));
    StopPageTransition();
    hover_position.reset();
    title_bubble->hide();
    tile_halo->hide();
    profile_hover_halo->hide();
    QWidget::hideEvent(event);
}

void GameHome::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    store_artwork->setGeometry(rect());
    StopPageTransition();
    UpdateTileSizes();
}

void GameHome::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    if (!QNetworkInformation::instance()) {
        QNetworkInformation::loadDefaultBackend();
    }
    UpdateProfile();
    if (!collection) {
        UpdateStatus();
        clock_timer->start();
    }
    Refresh();
}
