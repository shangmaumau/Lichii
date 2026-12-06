// SPDX-FileCopyrightText: Copyright 2026 Lichii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <cmath>
#include <utility>

#include <QCoreApplication>
#include <QPainter>
#include <QStyle>
#include <QtMath>

#include "lichii/game/library_loading.h"
#include "lichii/spotlight/theme.h"
#include "qt_common/game_list/game_list_p.h"

namespace {

QString ScanMessage() {
    return QCoreApplication::translate("GameHome", "Scanning game library…");
}

} // namespace

LibraryLoading::LibraryLoading(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("gameLibraryLoading"));
    setAccessibleName(ScanMessage());
    setAttribute(Qt::WA_OpaquePaintEvent);
    sweep.setStartValue(0.0);
    sweep.setEndValue(1.0);
    sweep.setDuration(1600);
    sweep.setLoopCount(-1);
    connect(&sweep, &QVariantAnimation::valueChanged, this, qOverload<>(&QWidget::update));
}

void LibraryLoading::SetCovers(QList<Cover> layout) {
    covers = std::move(layout);
    use_cover_layout = true;
    update();
}

void LibraryLoading::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) {
        setAccessibleName(ScanMessage());
        update();
    }
    QWidget::changeEvent(event);
}

void LibraryLoading::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    if (style()->styleHint(QStyle::SH_Widget_Animation_Duration, nullptr, this) > 0) {
        sweep.start();
    }
}

void LibraryLoading::hideEvent(QHideEvent* event) {
    sweep.stop();
    QWidget::hideEvent(event);
}

void LibraryLoading::paintEvent(QPaintEvent*) {
    using namespace Spotlight;
    QPainter painter(this);
    painter.fillRect(rect(), Color::Window());
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setFont(Font(16, 600));

    constexpr int inset = 8;
    constexpr int gap = 12;
    const auto message = ScanMessage();
    const int label_height = painter.fontMetrics().boundingRect(
        rect().adjusted(inset, 0, -inset, 0), Qt::TextWordWrap, message).height();
    const int label_limit = std::max(0, height() - label_height - inset);
    QList<Cover> fallback;
    int label_top = height() / 2;
    if (!use_cover_layout) {
        constexpr int count = 5;
        const int cell = std::min({width() / count, 108, label_limit});
        if (cell > 2 * inset) {
            const int left = (width() - count * cell) / 2;
            const int top = (label_limit - cell) / 2;
            const int side = cell - 2 * inset;
            for (int i = 0; i < count; ++i) {
                fallback.append({QRect(left + i * cell + inset, top + inset, side, side),
                                 side * GameIconCornerRatio});
            }
            label_top = top + cell + gap;
        }
    }
    const auto base = Color::Ink(0x29, 0x23);
    const auto highlight = Color::Ink(0x58, 0x4a);
    const bool moving = sweep.state() == QAbstractAnimation::Running;
    const auto progress = sweep.currentValue().toReal();
    const QEasingCurve easing(QEasingCurve::InOutSine);
    const auto& layout = use_cover_layout ? covers : fallback;
    if (use_cover_layout && !layout.isEmpty()) {
        label_top = 0;
    }
    int covers_bottom = 0;
    int label_between_rows = -1;
    painter.setPen(Qt::NoPen);
    for (qsizetype i = 0; i < layout.size(); ++i) {
        const QRectF cover(layout[i].rect);
        if (!cover.intersects(rect())) {
            continue;
        }
        const int row_gap = qFloor(cover.top()) - covers_bottom;
        if (label_between_rows < 0 && covers_bottom > 0 && row_gap >= label_height + gap) {
            label_between_rows = covers_bottom + (row_gap - label_height) / 2;
        }
        covers_bottom = std::max(covers_bottom, qCeil(cover.bottom()));
        painter.setBrush(base);
        if (moving) {
            const auto offset = progress - 0.055 * i;
            const auto phase = easing.valueForProgress(offset - std::floor(offset));
            const auto x = cover.x() + cover.width() * std::lerp(-0.5, 1.5, phase);
            const auto span = cover.width() * 0.32;
            QLinearGradient glow(x - span, cover.center().y(), x + span, cover.top());
            glow.setColorAt(0, base);
            glow.setColorAt(0.5, highlight);
            glow.setColorAt(1, base);
            painter.setBrush(glow);
        }
        painter.drawRoundedRect(cover, layout[i].radius, layout[i].radius);
    }
    if (label_between_rows >= 0) {
        label_top = label_between_rows;
    } else if (covers_bottom > 0) {
        label_top = std::max(label_top, covers_bottom + gap);
    }
    const QRect label(inset, std::min(label_top, label_limit), std::max(0, width() - 2 * inset),
                      label_height);
    if (label_top > label_limit) {
        const int label_width =
            std::min(label.width(), painter.fontMetrics().horizontalAdvance(message));
        painter.setBrush(Color::Window());
        painter.drawRoundedRect(QRectF(label.center().x() - label_width / 2.0 - inset,
                                       label.top() - 4, label_width + 2 * inset, label.height() + 8),
                                8, 8);
    }
    painter.setPen(Color::Text());
    painter.drawText(label, Qt::AlignHCenter | Qt::TextWordWrap, message);
}
