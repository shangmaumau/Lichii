// SPDX-FileCopyrightText: Copyright 2026 Lichii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QVariantAnimation>
#include <QWidget>

class LibraryLoading final : public QWidget {
public:
    explicit LibraryLoading(QWidget* parent);

    void SetShelfLayout(int cell, int center, int count);

protected:
    void changeEvent(QEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void paintEvent(QPaintEvent* event) override;

private:
    QVariantAnimation sweep;
    int shelf_cell = 0;
    int shelf_center = 0;
    int shelf_count = 0;
};
