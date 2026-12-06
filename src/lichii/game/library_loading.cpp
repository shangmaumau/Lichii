// SPDX-FileCopyrightText: Copyright 2026 Lichii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <cmath>

#include <QCoreApplication>
#include <QPainter>
#include <QStyle>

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

void LibraryLoading::SetShelfLayout(int cell, int center, int count) {
    shelf_cell = cell;
    shelf_center = center;
    shelf_count = count;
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
    const int count = shelf_count > 0 ? shelf_count : 5;
    const int preferred = shelf_count > 0 ? shelf_cell : std::min(width() / count, 108);
    const int cell = std::clamp(preferred, 0, std::max(0, height() - label_height - gap));
    const int center = shelf_count > 0 ? shelf_center : (height() - label_height - gap) / 2;
    const int covers_height = cell > 2 * inset ? cell : 0;
    const int top = std::clamp(center - covers_height / 2, 0,
                               std::max(0, height() - label_height - gap - covers_height));
    const auto base = Color::Ink(0x29, 0x23);
    const auto highlight = Color::Ink(0x58, 0x4a);
    const bool moving = sweep.state() == QAbstractAnimation::Running;
    const auto progress = sweep.currentValue().toReal();
    const QEasingCurve easing(QEasingCurve::InOutSine);
    if (covers_height > 0) {
        const int columns = std::min(count, width() / cell);
        const int left = (width() - columns * cell) / 2;
        painter.setPen(QPen(Color::Stroke(), 1));
        for (int i = 0; i < columns; ++i) {
            const QRectF cover(left + i * cell + inset, top + inset, cell - 2 * inset,
                               cell - 2 * inset);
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
            const auto radius = cover.width() * GameIconCornerRatio;
            painter.drawRoundedRect(cover, radius, radius);
        }
    }
    painter.setPen(Color::Text());
    painter.drawText(QRect(inset, top + covers_height + gap, std::max(0, width() - 2 * inset),
                           label_height), Qt::AlignHCenter | Qt::TextWordWrap, message);
}
