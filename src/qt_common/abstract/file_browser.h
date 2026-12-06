// SPDX-FileCopyrightText: Copyright 2026 Lichii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QDialog>
#include <QStringList>
#include <memory>

namespace QtCommon {

class FileBrowser final : public QDialog {
    Q_OBJECT

public:
    enum class ControllerAction { Ignored, Handled, Confirm, Back, Mark, Unmark };

    static QString ChooseFolder(QWidget* parent, const QString& title,
                                        const QString& path = {});
    static QString ChooseFile(QWidget* parent, const QString& title,
                                   const QString& path = {}, const QString& filters = {},
                                   QString* selected_filter = nullptr);
    static QString ChooseImage(QWidget* parent, const QString& title, const QString& filters);
    static QStringList ChooseFiles(QWidget* parent, const QString& title,
                                        const QString& path = {}, const QString& filters = {},
                                        QString* selected_filter = nullptr);
    static QString ChooseSaveFile(QWidget* parent, const QString& title,
                                   const QString& path = {}, const QString& filters = {},
                                   QString* selected_filter = nullptr);

    ~FileBrowser() override;
    ControllerAction HandleController(Qt::Key key);
    bool IsListing(const QWidget* widget) const;
    bool IsMultiFileListing(const QWidget* widget) const;

private:
    enum class Mode { Folder, Open, Multiple, Save };
    struct Private;

    FileBrowser(QWidget* parent, const QString& title, Mode mode, const QString& path,
                const QString& filters, const QString* selected_filter, bool image_preview);
    static QStringList Choose(QWidget* parent, const QString& title, Mode mode,
                              const QString& path, const QString& filters, QString* selected_filter,
                              bool image_preview = false);

    std::unique_ptr<Private> state;
};

} // namespace QtCommon
