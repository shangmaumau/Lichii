// SPDX-FileCopyrightText: Copyright 2026 Lichii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QList>
#include <QVariantAnimation>
#include <QWidget>

class LibraryLoading final : public QWidget {
public:
    explicit LibraryLoading(QWidget* parent);

    struct Cover {
        QRect rect;
        qreal radius;
    };

    void SetCovers(QList<Cover> covers);

protected:
    void changeEvent(QEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void paintEvent(QPaintEvent* event) override;

private:
    QVariantAnimation sweep;
    QList<Cover> covers;
    bool use_cover_layout = false;
};
