// SPDX-FileCopyrightText: Copyright 2026 Lichii contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QStackedWidget>

namespace Spotlight {
class Launcher;
}

class GameLibraryPages final : public QStackedWidget {
public:
    explicit GameLibraryPages(QWidget& library, QWidget* parent = nullptr);
    void AddSpotlight(Spotlight::Launcher& page);
    void UseSpotlight(bool enabled);
    void SetLibraryAvailable(bool available);
    bool IsSpotlight() const;

private:
    QWidget* local_page;
    Spotlight::Launcher* spotlight_page = nullptr;
    QWidget& library;
    bool library_available = false;
};
