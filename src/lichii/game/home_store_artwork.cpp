// SPDX-FileCopyrightText: Copyright 2026 Lichii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "lichii/game/home_store_artwork.h"

#include <QPainter>

#include "lichii/game/artwork_image.h"
#include "lichii/game/library_artwork.h"

HomeStoreArtwork::HomeStoreArtwork(LibraryArtwork& artwork_, QWidget* parent)
    : QWidget(parent), artwork(artwork_) {
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_OpaquePaintEvent);
    connect(&artwork, &LibraryArtwork::BannerReady, this, [this](u64 id, int language) {
        if (id == selection && language == selection_language) {
            image = artwork.Banner(id, language);
            update();
        }
    });
}

void HomeStoreArtwork::Select(u64 id, int language) {
    if (id != selection || language != selection_language) {
        selection = id;
        selection_language = language;
        image = id ? artwork.Banner(id, language) : QImage{};
        update();
    }
    artwork.SelectBanner(this, id, language);
}

void HomeStoreArtwork::EnableShowcaseShades() {
    showcase_shades = true;
    update();
}

void HomeStoreArtwork::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.fillRect(rect(), Qt::black);
    if (!image.isNull()) {
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawImage(QRectF(rect()), image, ArtworkImage::AspectFillSource(image.size(), size()));
        if (showcase_shades) {
            QLinearGradient shade(0, 0, 0, height());
            shade.setColorAt(0, QColor(9, 13, 19, 174));
            shade.setColorAt(0.25, QColor(9, 13, 19, 18));
            shade.setColorAt(0.45, QColor(9, 13, 19, 0));
            shade.setColorAt(0.73, QColor(9, 13, 19, 148));
            shade.setColorAt(1, QColor(9, 13, 19, 184));
            painter.fillRect(rect(), shade);
        }
    }
}
