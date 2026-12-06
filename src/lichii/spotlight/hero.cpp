// SPDX-FileCopyrightText: Copyright 2026 Lichii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>

#include <QHBoxLayout>
#include <QLabel>
#include <QTextLayout>
#include <QVBoxLayout>
#include <QtMath>

#include "lichii/spotlight/hero.h"
#include "lichii/spotlight/nextendo_live.h"
#include "lichii/spotlight/theme.h"
#include "lichii/spotlight/widgets.h"

namespace Spotlight {

Hero::Hero(QWidget* parent)
    : QWidget(parent), platform(new QLabel(this)), playtime(new QLabel(this)),
      online(new NextendoGameLine(this)), title(new QLabel(this)),
      play(new PillButton(tr("Play"), QStringLiteral("play-fill"), PillButton::Kind::Accent, 44,
                          this)),
      menu(new CircleButton(QStringLiteral("dots-three"), 44, this)),
      add(new PillButton(tr("Add game folder"), QStringLiteral("folder-open"),
                         PillButton::Kind::Accent, 44, this)) {
    setObjectName(QStringLiteral("spotlightHero"));
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Ignored);
    setMaximumHeight(290);
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(40, 12, 40, 0);
    column->setSpacing(12);

    auto* metadata = new QHBoxLayout;
    metadata->setSpacing(12);
    platform->setFont(Font(12, 600));
    platform->setAlignment(Qt::AlignCenter);
    platform->setFixedHeight(24);
    platform->setProperty("spotlightPlatform", true);
    metadata->addWidget(platform);
    playtime->setFont(Font(14));
    playtime->setProperty("spotlightInk", QStringLiteral("soft"));
    metadata->addWidget(playtime);
    metadata->addStretch();
    column->addLayout(metadata);

    title->setFont(DisplayFont(42));
    title->setObjectName(QStringLiteral("spotlightHeroTitle"));
    title->setFixedHeight(50);
    title->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    title->setTextFormat(Qt::PlainText);
    column->addWidget(title, 0, Qt::AlignLeft);
    column->addWidget(online);
    column->addSpacing(8);

    auto* buttons = new QHBoxLayout;
    buttons->setSpacing(10);
    play->setFixedWidth(play->fontMetrics().horizontalAdvance(play->text()) + 67);
    buttons->addWidget(play);
    buttons->addWidget(menu);
    buttons->addWidget(add);
    buttons->addStretch();
    column->addLayout(buttons);
    column->addStretch();

    menu->setAccessibleName(tr("Selected game actions"));
    menu->setToolTip(tr("Selected game actions"));
    connect(play, &QAbstractButton::clicked, this, &Hero::PlayRequested);
    connect(menu, &QAbstractButton::clicked, this,
            [this] { emit MenuRequested(menu->mapToGlobal(QPoint(0, menu->height() + 5))); });
    connect(add, &QAbstractButton::clicked, this, &Hero::AddDirectoryRequested);
    SetEmpty(false, false);
}

void Hero::SetGame(const QString& name, Lichii::LibraryPlatform console, u64 seconds,
                   u64 program_id) {
    online->SetProgramId(program_id);
    using enum Lichii::LibraryPlatform;
    platform->setText(console == Switch2 ? tr("Switch 2") : tr("Switch 1"));
    platform->setVisible(console != All);
    if (seconds == 0) {
        playtime->setText(tr("Not played yet"));
    } else if (seconds >= 3600) {
        playtime->setText(tr("%1h %2m played").arg(seconds / 3600).arg(seconds / 60 % 60));
    } else {
        playtime->setText(tr("%1m played").arg(std::max<u64>(1, seconds / 60)));
    }
    playtime->show();
    play->show();
    menu->show();
    add->hide();
    SetTitle(name);
}

void Hero::SetEmpty(bool has_library, bool filtered) {
    online->SetProgramId(0);
    platform->hide();
    playtime->hide();
    play->hide();
    menu->hide();
    add->setVisible(!has_library);
    SetTitle(!has_library ? tr("Add your games")
             : filtered   ? tr("No games found")
                          : tr("Select a game"));
}

void Hero::SetTitle(const QString& text) {
    title_text = text;
    UpdateTitle();
}

void Hero::ShowCover(bool visible) {
    if (cover_visible != visible) {
        cover_visible = visible;
        UpdateTitle();
    }
}

QWidget* Hero::PlayControl() const {
    return play;
}

QWidget* Hero::MenuControl() const {
    return menu;
}

QRectF Hero::CoverRect() const {
    if (!cover_visible || width() < 720) {
        return {};
    }
    const qreal side = std::min(height() * 0.76, width() * 0.27);
    return {width() * 0.94 - side, (height() - side) / 2, side, side};
}

void Hero::UpdateTitle() {
    const auto margins = layout()->contentsMargins();
    const auto cover = CoverRect();
    const int right = cover.isEmpty() ? width() - margins.right() : qFloor(cover.left()) - 24;
    const int available = std::max(0, right - margins.left());
    title->setMaximumWidth(available);

    const auto metrics = title->fontMetrics();
    const QString text = title_text.simplified();
    const int one_line = std::max(50, metrics.height());
    const int two_lines = std::max(one_line, metrics.height() + metrics.lineSpacing());
    const int other_rows = layout()->minimumSize().height() - title->minimumHeight();
    QString shown = metrics.elidedText(text, Qt::ElideRight, available);
    bool elided = shown != text;
    int title_height = one_line;
    if (elided && available > 0 && height() >= other_rows + two_lines) {
        QTextLayout wrapping(text, title->font());
        QTextOption option;
        option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
        wrapping.setTextOption(option);
        wrapping.beginLayout();
        auto line = wrapping.createLine();
        line.setLineWidth(available);
        wrapping.endLayout();
        const int split = line.textLength();
        const QString tail = text.mid(split).trimmed();
        if (!tail.isEmpty() && split > 0) {
            const QString second = metrics.elidedText(tail, Qt::ElideRight, available);
            shown = text.left(split).trimmed() + QLatin1Char('\n') + second;
            elided = second != tail;
            title_height = two_lines;
        }
    }
    title->setFixedHeight(title_height);
    title->setText(shown);
    title->setToolTip(elided ? title_text.toHtmlEscaped() : QString{});
}

void Hero::resizeEvent(QResizeEvent* event) {
    const int top_margin = std::clamp((height() - 180) / 3, 12, 60);
    layout()->setContentsMargins(40, top_margin, 40, 0);
    QWidget::resizeEvent(event);
    UpdateTitle();
}

} // namespace Spotlight
