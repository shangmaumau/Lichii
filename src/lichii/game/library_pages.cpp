// SPDX-FileCopyrightText: Copyright 2026 Lichii contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QVBoxLayout>

#include "lichii/game/library_pages.h"
#include "lichii/spotlight/launcher.h"

GameLibraryPages::GameLibraryPages(QWidget& library, QWidget& placeholder, QWidget* parent)
    : QStackedWidget(parent), local_page(new QWidget(this)), content(new QStackedWidget(local_page)) {
    auto* layout = new QVBoxLayout(local_page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(content);
    content->addWidget(&placeholder);
    content->addWidget(&library);
    addWidget(local_page);
}

void GameLibraryPages::AddSpotlight(Spotlight::Launcher& page) {
    spotlight_page = &page;
    addWidget(spotlight_page);
    spotlight_page->SetLibraryAvailable(content->currentIndex() == 1);
}

void GameLibraryPages::UseSpotlight(bool enabled) {
    if (!spotlight_page || enabled == IsSpotlight()) {
        return;
    }
    if (enabled) {
        spotlight_page->MountLibrary(*content);
        setCurrentWidget(spotlight_page);
    } else {
        local_page->layout()->addWidget(content);
        setCurrentWidget(local_page);
    }
    content->show();
    spotlight_page->SetActive(enabled);
}

void GameLibraryPages::SetLibraryAvailable(bool available) {
    content->setCurrentIndex(available ? 1 : 0);
    if (spotlight_page) {
        spotlight_page->SetLibraryAvailable(available);
    }
}

bool GameLibraryPages::IsSpotlight() const {
    return spotlight_page && currentWidget() == spotlight_page;
}
