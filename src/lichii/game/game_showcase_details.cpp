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
#include <QStyleOptionButton>
#include "lichii/game/game_showcase_details.h"

namespace {

constexpr int ActionButtonHeight = 34;
constexpr int StatsColumnSpacing = 16;

class ShowcaseStatValue final : public QLabel {
public:
    explicit ShowcaseStatValue(QWidget* parent) : QLabel(parent) {
        setTextFormat(Qt::PlainText);
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        const QRect area = contentsRect();
        const QString displayed = fontMetrics().elidedText(text(), Qt::ElideRight, area.width());
        style()->drawItemText(&painter, area, QStyle::visualAlignment(layoutDirection(), alignment()),
                              palette(), isEnabled(), displayed, foregroundRole());
    }
};

class ShowcaseActionButton final : public QPushButton {
public:
    explicit ShowcaseActionButton(QWidget* parent) : QPushButton(parent) {
        setFixedHeight(ActionButtonHeight);
        setProperty("focusHaloRadius", ActionButtonHeight / 2.0);
        setAttribute(Qt::WA_Hover);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QStyleOptionButton option;
        initStyleOption(&option);
        const bool highlighted = option.state & (QStyle::State_MouseOver | QStyle::State_HasFocus);
        const QColor fill = isDown() ? QColor(19, 49, 54)
                                     : highlighted ? QColor(34, 68, 70, 240)
                                                   : QColor(13, 35, 38, 218);
        const QColor border = highlighted ? QColor(203, 236, 231) : QColor(220, 246, 241, 130);
        const QColor foreground(245, 247, 248);
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setBrush(fill);
        painter.setPen(QPen(border, 1));
        const auto outline = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        const auto radius = outline.height() / 2;
        painter.drawRoundedRect(outline, radius, radius);
        option.palette.setColor(QPalette::ButtonText, foreground);
        style()->drawControl(QStyle::CE_PushButtonLabel, &option, &painter, this);
    }
};

} // namespace

GameShowcaseDetails::GameShowcaseDetails(QWidget* parent)
    : QWidget(parent), row(new QBoxLayout(QBoxLayout::LeftToRight)),
      stats(new QWidget(this)), actions(new QWidget(this)), title(new QLabel(this)),
      last_caption(new QLabel(stats)),
      last_value(new ShowcaseStatValue(stats)), total_caption(new QLabel(stats)),
      total_value(new ShowcaseStatValue(stats)), play_button(new ShowcaseActionButton(actions)),
      more_button(new ShowcaseActionButton(actions)) {
    setObjectName(QStringLiteral("gameShowcaseDetails"));
    stats->setObjectName(QStringLiteral("gameShowcaseStats"));
    actions->setObjectName(QStringLiteral("gameShowcaseActions"));
    setStyleSheet(QStringLiteral(
        "#gameShowcaseDetails, #gameShowcaseStats, #gameShowcaseActions { background: transparent; }"
        "#gameShowcaseDetails QLabel { background: transparent; color: #f5f7f8; }"
        "#gameShowcaseDetails QLabel[statCaption=true] { color: #d5dde0; }"
        "#gameShowcaseDetails QPushButton { color: #f5f7f8; background: transparent; border: 0;"
        " min-height: %1px; max-height: %1px; }"
        "#gameShowcaseDetails QPushButton#gameShowcaseMore { padding: 0; }")
                      .arg(ActionButtonHeight));
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(12);
    layout->addLayout(row);
    layout->addWidget(actions, 0, Qt::AlignLeft);
    layout->addStretch();
    auto* buttons = new QHBoxLayout(actions);
    buttons->setContentsMargins(0, 0, 0, 0);
    buttons->setSpacing(8);
    buttons->addWidget(play_button);
    buttons->addWidget(more_button);
    play_button->setMinimumWidth(136);
    auto button_font = font();
    button_font.setPixelSize(15);
    button_font.setWeight(QFont::DemiBold);
    play_button->setFont(button_font);
    more_button->setObjectName(QStringLiteral("gameShowcaseMore"));
    more_button->setFixedWidth(ActionButtonHeight);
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
    stats_row->setSpacing(StatsColumnSpacing);
    for (const auto& [caption, value] :
         {std::pair{last_caption, last_value}, std::pair{total_caption, total_value}}) {
        auto* column = new QVBoxLayout;
        column->setSpacing(3);
        caption->setProperty("statCaption", true);
        caption->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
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
    title->setAlignment(Qt::AlignLeading | Qt::AlignTop);
    row->setContentsMargins(0, 0, 0, 0);
    row->addWidget(title, 1);
    row->addWidget(stats, 0, Qt::AlignTop);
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
    last_value->setToolTip(last_value->text());
    const auto hours = seconds / 3600;
    total_value->setText(hours > 0 ? tr("%1 h").arg(locale.toString(hours))
                                   : tr("%1 min").arg(locale.toString(seconds / 60)));
    total_value->setToolTip(total_value->text());
}

int GameShowcaseDetails::FitWidth(int width, int title_pixel_size) {
    const bool show_stats = !stats->isHidden();
    int stats_width = 0;
    if (show_stats) {
        const QLocale locale;
        const QDate sample_date(2088, 12, 28);
        const auto last_font = last_value->fontMetrics();
        const auto total_font = total_value->fontMetrics();
        const int last_width = std::max({last_caption->sizeHint().width(),
                                         last_font.horizontalAdvance(tr("No record")),
                                         last_font.horizontalAdvance(locale.toString(
                                             QDateTime(sample_date, QTime(11, 58)), QLocale::ShortFormat)),
                                         last_font.horizontalAdvance(locale.toString(
                                             QDateTime(sample_date, QTime(23, 58)), QLocale::ShortFormat))});
        const int total_width = std::max({total_caption->sizeHint().width(),
                                          total_font.horizontalAdvance(
                                              tr("%1 h").arg(locale.toString(99'999))),
                                          total_font.horizontalAdvance(
                                              tr("%1 min").arg(locale.toString(59)))});
        auto* stats_row = static_cast<QBoxLayout*>(stats->layout());
        stats_row->setStretch(0, last_width);
        stats_row->setStretch(1, total_width);
        stats_width = last_width + total_width + stats_row->spacing();
        stats->setFixedWidth(std::min(width, stats_width));
    }
    const bool narrow = show_stats && width < stats_width + 280;
    row->setDirection(narrow ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
    row->setAlignment(stats, narrow ? Qt::AlignLeft : Qt::AlignTop);
    row->setSpacing(narrow ? 12 : 40);
    auto title_font = font();
    title_font.setPixelSize(title_pixel_size);
    title_font.setWeight(QFont::Normal);
    title->setFont(title_font);
    const QFontMetrics title_metrics(title_font);
    const int available_title_width =
        width - (narrow || !show_stats ? 0 : stats_width + row->spacing());
    const int title_lines = title_metrics.horizontalAdvance(title->text()) > available_title_width
                                ? 2
                                : 1;
    const int line_height = title_metrics.lineSpacing();
    const int title_reserve = line_height * 2;
    title->setMinimumHeight(narrow ? title_reserve : line_height);
    title->setMaximumHeight(narrow ? title_reserve : line_height * title_lines);
    const int stats_height = show_stats ? stats->sizeHint().height() : 0;
    const int action_height =
        actions->isHidden() ? 0 : ActionButtonHeight + layout()->spacing();
    const int text_height = narrow ? title_reserve + stats_height + row->spacing()
                                   : std::max(title_reserve, stats_height);
    return text_height + action_height;
}

QPushButton* GameShowcaseDetails::PlayButton() const {
    return play_button;
}

QPushButton* GameShowcaseDetails::MoreButton() const {
    return more_button;
}
