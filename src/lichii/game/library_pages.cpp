// SPDX-FileCopyrightText: Copyright 2026 Lichii contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QVBoxLayout>

#include "lichii/game/library_pages.h"
#include "lichii/spotlight/launcher.h"

GameLibraryPages::GameLibraryPages(QWidget& library_, QWidget* parent)
    : QStackedWidget(parent), local_page(new QWidget(this)), library(library_) {
    auto* layout = new QVBoxLayout(local_page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(&library);
    addWidget(local_page);
}

void GameLibraryPages::AddSpotlight(Spotlight::Launcher& page) {
    spotlight_page = &page;
    addWidget(spotlight_page);
    spotlight_page->SetLibraryAvailable(library_available);
}

void GameLibraryPages::UseSpotlight(bool enabled) {
    if (!spotlight_page || enabled == IsSpotlight()) {
        return;
    }
    if (enabled) {
        spotlight_page->MountLibrary(library);
        setCurrentWidget(spotlight_page);
    } else {
        local_page->layout()->addWidget(&library);
        setCurrentWidget(local_page);
    }
    library.show();
    spotlight_page->SetActive(enabled);
}

void GameLibraryPages::SetLibraryAvailable(bool available) {
    library_available = available;
    if (spotlight_page) {
        spotlight_page->SetLibraryAvailable(available);
    }
}

bool GameLibraryPages::IsSpotlight() const {
    return spotlight_page && currentWidget() == spotlight_page;
}
