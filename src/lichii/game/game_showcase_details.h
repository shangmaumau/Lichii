// SPDX-FileCopyrightText: Copyright 2026 Lichii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QWidget>

class QBoxLayout;
class QLabel;
class QPushButton;

class GameShowcaseDetails final : public QWidget {
    Q_OBJECT

public:
    explicit GameShowcaseDetails(QWidget* parent);
    void SetGame(const QString& name, bool has_game, bool suspended, qint64 last_played,
                 quint64 seconds);
    int FitWidth(int width, int title_pixel_size);
    QPushButton* PlayButton() const;
    QPushButton* MoreButton() const;

private:
    QBoxLayout* row;
    QWidget* stats;
    QWidget* actions;
    QLabel* title;
    QLabel* last_caption;
    QLabel* last_value;
    QLabel* total_caption;
    QLabel* total_value;
    QPushButton* play_button;
    QPushButton* more_button;
};
