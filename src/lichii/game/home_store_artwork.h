// SPDX-FileCopyrightText: Copyright 2026 Lichii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QImage>
#include <QWidget>

#include "common/common_types.h"

class LibraryArtwork;

class HomeStoreArtwork final : public QWidget {
public:
    explicit HomeStoreArtwork(LibraryArtwork& artwork, QWidget* parent);

    void Select(u64 title_id, int language);
    void EnableShowcaseShades();

protected:
    void paintEvent(QPaintEvent*) override;

private:
    LibraryArtwork& artwork;
    QImage image;
    u64 selection = 0;
    int selection_language = 0;
    bool showcase_shades = false;
};
