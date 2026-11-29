// SPDX-FileCopyrightText: Copyright 2026 Lichii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <utility>
#include <QBoxLayout>
#include <QDateTime>
#include <QFontMetrics>
#include <QLabel>
#include <QLocale>
#include <QPainter>
#include <QPushButton>
#include "lichii/game/game_showcase_details.h"

GameShowcaseDetails::GameShowcaseDetails(QWidget* parent)
    : QWidget(parent), row(new QBoxLayout(QBoxLayout::LeftToRight)),
      stats(new QWidget(this)), actions(new QWidget(this)), title(new QLabel(this)),
      last_caption(new QLabel(stats)),
      last_value(new QLabel(stats)), total_caption(new QLabel(stats)),
      total_value(new QLabel(stats)), play_button(new QPushButton(actions)),
      more_button(new QPushButton(actions)) {
    setObjectName(QStringLiteral("gameShowcaseDetails"));
    stats->setObjectName(QStringLiteral("gameShowcaseStats"));
    actions->setObjectName(QStringLiteral("gameShowcaseActions"));
    setStyleSheet(QStringLiteral(
        "#gameShowcaseDetails, #gameShowcaseStats, #gameShowcaseActions { background: transparent; }"
        "#gameShowcaseDetails QLabel { background: transparent; color: #f5f7f8; }"
        "#gameShowcaseDetails QLabel[statCaption=true] { color: #d5dde0; }"
        "#gameShowcaseDetails QPushButton { color: #f5f7f8; background: rgba(13, 35, 38, 218); "
        "border: 1px solid rgba(220, 246, 241, 130); border-radius: 10px; padding: 0 12px; }"
        "#gameShowcaseDetails QPushButton:hover, #gameShowcaseDetails QPushButton:focus { "
        "background: rgba(34, 68, 70, 240); border-color: #cbece7; }"
        "#gameShowcaseDetails QPushButton:pressed { background: #133136; }"));
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(12);
    layout->addLayout(row);
    layout->addWidget(actions, 0, Qt::AlignLeft);
    auto* buttons = new QHBoxLayout(actions);
    buttons->setContentsMargins(0, 0, 0, 0);
    buttons->setSpacing(8);
    buttons->addWidget(play_button);
    buttons->addWidget(more_button);
    play_button->setMinimumWidth(136);
    for (auto* button : {play_button, more_button}) {
        button->setMinimumHeight(38);
        button->setProperty("focusHaloRadius", 10.0);
    }
    auto button_font = font();
    button_font.setPixelSize(15);
    button_font.setWeight(QFont::DemiBold);
    play_button->setFont(button_font);
    more_button->setFixedWidth(46);
    QPixmap more_icon(48, 48);
    more_icon.fill(Qt::transparent);
    {
        QPainter painter(&more_icon);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(245, 247, 248));
        for (const int x : {12, 24, 36}) {
            painter.drawEllipse(QPoint(x, 24), 4, 4);
        }
    }
    more_button->setIcon(QIcon(more_icon));
    more_button->setIconSize({20, 20});
    auto* stats_row = new QHBoxLayout(stats);
    stats_row->setContentsMargins(0, 0, 0, 0);
    stats_row->setSpacing(32);
    for (const auto& [caption, value] :
         {std::pair{last_caption, last_value}, std::pair{total_caption, total_value}}) {
        auto* column = new QVBoxLayout;
        column->setSpacing(3);
        caption->setProperty("statCaption", true);
        auto caption_font = caption->font();
        caption_font.setPixelSize(14);
        caption->setFont(caption_font);
        auto value_font = value->font();
        value_font.setPixelSize(18);
        value_font.setWeight(QFont::Medium);
        value->setFont(value_font);
        column->addWidget(caption);
        column->addWidget(value);
        stats_row->addLayout(column);
    }
    title->setTextFormat(Qt::PlainText);
    title->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    title->setWordWrap(true);
    row->setContentsMargins(0, 0, 0, 0);
    row->addWidget(title, 1);
    row->addWidget(stats, 0, Qt::AlignVCenter);
}

void GameShowcaseDetails::SetGame(const QString& name, bool has_game, bool suspended,
                                 qint64 last_played, quint64 seconds) {
    title->setText(name);
    title->setToolTip(name);
    title->setAccessibleName(name);
    stats->setVisible(has_game);
    actions->setVisible(has_game);
    if (!has_game) {
        return;
    }
    last_caption->setText(tr("Last played"));
    total_caption->setText(tr("Total play time"));
    play_button->setText(suspended ? tr("Resume Game") : tr("Play Game"));
    more_button->setAccessibleName(tr("Game Options"));
    more_button->setToolTip(more_button->accessibleName());
    const QLocale locale;
    last_value->setText(last_played > 0 ? locale.toString(
                                            QDateTime::fromSecsSinceEpoch(last_played),
                                            QLocale::ShortFormat)
                                      : tr("No record"));
    if (seconds >= 3600) {
        total_value->setText(tr("%1 h %2 min")
                                 .arg(locale.toString(seconds / 3600),
                                      locale.toString((seconds / 60) % 60)));
    } else if (seconds >= 60) {
        total_value->setText(tr("%1 min").arg(locale.toString(seconds / 60)));
    } else {
        total_value->setText(tr("%1 s").arg(locale.toString(seconds)));
    }
}

int GameShowcaseDetails::FitWidth(int width, int title_pixel_size) {
    const bool narrow = !stats->isHidden() && width < stats->sizeHint().width() + 280;
    row->setDirection(narrow ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
    row->setAlignment(stats, narrow ? Qt::AlignLeft : Qt::AlignVCenter);
    row->setSpacing(narrow ? 12 : 40);
    auto title_font = font();
    title_font.setPixelSize(title_pixel_size);
    title_font.setWeight(QFont::Normal);
    title->setFont(title_font);
    const QFontMetrics title_metrics(title_font);
    const int available_title_width =
        width - (narrow || stats->isHidden() ? 0 : stats->sizeHint().width() + row->spacing());
    const int title_lines = title_metrics.horizontalAdvance(title->text()) > available_title_width
                                ? 2
                                : 1;
    const int line_height = title_metrics.lineSpacing();
    title->setMinimumHeight(line_height);
    title->setMaximumHeight(line_height * title_lines);
    auto* details_layout = layout();
    details_layout->activate();
    int height = details_layout->sizeHint().height();
    if (details_layout->hasHeightForWidth()) {
        height = std::max(height, details_layout->heightForWidth(width));
    }
    const int action_height =
        actions->isHidden() ? 0 : actions->sizeHint().height() + details_layout->spacing();
    const int text_height = narrow ? line_height * title_lines + stats->sizeHint().height() +
                                         row->spacing()
                                   : std::max(line_height * title_lines,
                                              stats->isHidden() ? 0 : stats->sizeHint().height());
    return std::min(height, text_height + action_height);
}

QPushButton* GameShowcaseDetails::PlayButton() const {
    return play_button;
}

QPushButton* GameShowcaseDetails::MoreButton() const {
    return more_button;
}
