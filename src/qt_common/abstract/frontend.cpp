// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "frontend.h"
#include "qt_common/abstract/file_browser.h"

namespace QtCommon::Frontend {

const QString GetOpenFileName(const QString& title, const QString& dir, const QString& filter,
                              QString* selectedFilter) {
    return QtCommon::FileBrowser::ChooseFile(rootObject, title, dir, filter, selectedFilter);
}

const QStringList GetOpenFileNames(const QString& title, const QString& dir, const QString& filter,
                                   QString* selectedFilter) {
    return QtCommon::FileBrowser::ChooseFiles(rootObject, title, dir, filter, selectedFilter);
}

const QString GetSaveFileName(const QString& title, const QString& dir, const QString& filter,
                              QString* selectedFilter) {
    return QtCommon::FileBrowser::ChooseSaveFile(rootObject, title, dir, filter, selectedFilter);
}

const QString GetExistingDirectory(const QString& caption, const QString& dir) {
    return QtCommon::FileBrowser::ChooseFolder(rootObject, caption, dir);
}

} // namespace QtCommon::Frontend
