// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <algorithm>
#include <optional>

#include <QConicalGradient>
#include <QPainter>
#include <QPointer>
#include <QVariantAnimation>
#include <QWidget>

class FocusHalo final : public QWidget {
public:
    static constexpr qreal Pill = -1.0;
    static constexpr qreal DefaultGap = 2.0;
    static constexpr qreal StrokeWidth = 3.5;
    // Leave a pixel for antialiasing when the viewport snaps to a fractional scale.
    static constexpr int Outset = static_cast<int>(DefaultGap + StrokeWidth / 2) + 2;
    static constexpr auto RadiusProperty = "focusHaloRadius";
    static constexpr auto RevealProperty = "focusHaloReveal";
    static constexpr auto OccludesProperty = "focusHaloOccludes";
    static constexpr auto TargetProperty = "focusHaloTarget";
    static constexpr auto GapProperty = "focusHaloGap";

    static void SetRadius(QWidget& widget, qreal radius) {
        widget.setProperty(RadiusProperty, radius);
    }

    explicit FocusHalo(QWidget* parent) : QWidget(parent) {
        setObjectName(QStringLiteral("focusHalo"));
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
        rotation.setStartValue(0.0);
        rotation.setEndValue(360.0);
        rotation.setDuration(2600);
        rotation.setLoopCount(-1);
        connect(&rotation, &QVariantAnimation::valueChanged, this, qOverload<>(&QWidget::update));
        hide();
    }

    void ShowAround(const QRect& target, qreal radius,
                    std::optional<QRect> clip = std::nullopt, qreal gap = DefaultGap) {
        if (target.isEmpty() || !parentWidget()->isVisible()) {
            hide();
            return;
        }
        const qreal limit = std::min(target.width(), target.height()) / 2.0;
        corner_radius = radius == Pill ? limit : std::clamp(radius, 0.0, limit);
        outline_gap = gap;
        visible_area = clip;
        setGeometry(target.adjusted(-Margin, -Margin, Margin, Margin));
        if (visible_halo != this) {
            if (visible_halo) {
                visible_halo->hide();
            }
            visible_halo = this;
        }
        if (isHidden()) {
            show();
        }
        raise();
        update();
    }

protected:
    void showEvent(QShowEvent*) override {
        rotation.start();
    }

    void hideEvent(QHideEvent*) override {
        if (visible_halo == this) {
            visible_halo.clear();
        }
        rotation.stop();
    }

    void paintEvent(QPaintEvent*) override {
        if (visible_halo != this) {
            return;
        }
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setBrush(Qt::NoBrush);
        if (visible_area) {
            painter.setClipRect(visible_area->translated(-pos()));
        }
        const qreal inset = Margin - outline_gap;
        const QRectF outline = QRectF(rect()).adjusted(inset, inset, -inset, -inset);
        static const QGradientStops stops{{0.00, QColor(85, 225, 255)},
                                          {0.17, QColor(123, 151, 255)},
                                          {0.34, QColor(195, 126, 255)},
                                          {0.51, QColor(255, 106, 173)},
                                          {0.68, QColor(255, 202, 121)},
                                          {0.84, QColor(123, 247, 209)},
                                          {1.00, QColor(85, 225, 255)}};
        QConicalGradient colors(QPointF{}, rotation.currentValue().toReal());
        colors.setStops(stops);
        QBrush gradient(colors);
        gradient.setTransform(QTransform::fromTranslate(outline.center().x(), outline.center().y())
                                  .scale(outline.width() / 2, outline.height() / 2));
        const qreal radius = corner_radius + outline_gap;
        painter.setPen(QPen(gradient, StrokeWidth));
        painter.drawRoundedRect(outline, radius, radius);
    }

private:
    inline static QPointer<FocusHalo> visible_halo;
    static constexpr int Margin = 9;
    qreal corner_radius = 0;
    qreal outline_gap = DefaultGap;
    std::optional<QRect> visible_area;
    QVariantAnimation rotation;
};
