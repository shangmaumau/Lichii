// SPDX-FileCopyrightText: Copyright 2026 Lichii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <functional>
#include <utility>

#include <QComboBox>
#include <QCoreApplication>
#include <QDir>

#include <QFileInfo>
#include <QHBoxLayout>
#include <QFutureWatcher>
#include <QItemSelectionModel>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QMessageBox>

#include <QProcess>
#include <QPromise>
#include <QPushButton>
#include <QQueue>
#include <QRegularExpression>
#include <QSortFilterProxyModel>
#include <QStandardItemModel>
#include <QStyle>
#include <QTimer>
#include <QThreadPool>
#include <QtConcurrentRun>
#include <QVBoxLayout>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

#include "qt_common/abstract/file_browser.h"
#include "qt_common/abstract/file_browser_worker.h"

namespace QtCommon {
namespace {

constexpr auto DirectoryRole = Qt::UserRole + 1;
constexpr auto PathRole = Qt::UserRole + 2;

QString& LastDirectory() {
    static QString directory;
    return directory;
}

QString CleanPath(const QString& path, const QString& relative_to) {
    const auto normalized = QDir::fromNativeSeparators(path.trimmed());
    return QDir::cleanPath(QDir(relative_to).absoluteFilePath(normalized));
}

QStringList Patterns(const QString& filter) {
    const qsizetype first = filter.lastIndexOf(u'(');
    const qsizetype last = filter.lastIndexOf(u')');
    const QString patterns = first >= 0 && last > first
                                 ? filter.mid(first + 1, last - first - 1)
                                 : filter.section(u';', 1);
    const auto names = patterns.split(
        QRegularExpression(QStringLiteral("[;\\s]+")), Qt::SkipEmptyParts);
    return names.isEmpty() ? QStringList{QStringLiteral("*")} : names;
}

QStringList Places() {
    QStringList paths{QDir::homePath()};
#ifdef Q_OS_WIN
    const DWORD drives = GetLogicalDrives();
    for (unsigned index = 0; index < 26; ++index) {
        if (drives & (1UL << index)) {
            paths.append(QString(QChar(u'A' + index)) + QStringLiteral(":/"));
        }
    }
#else
    paths.append(QDir::rootPath());
#endif
    paths.removeDuplicates();
    return paths;
}

QThreadPool& JobPool() {
    static QThreadPool pool;
    return pool;
}

void RunJob(QPromise<QJsonObject>& output, QString executable, const QStringList& args) {
    if (output.isCanceled()) {
        return;
    }
    QProcess process;
#ifdef Q_OS_WIN
    const auto helper = QFileInfo(executable).path() + QStringLiteral("/lichii-file-worker.exe");
    if (QFileInfo::exists(helper)) {
        executable = helper;
    }
    process.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* options) {
        options->flags |= CREATE_NO_WINDOW;
    });
#endif
    process.start(executable, args, QIODevice::ReadOnly);
    const auto publish = [&] {
        while (process.canReadLine() && !output.isCanceled()) {
            const auto row = QJsonDocument::fromJson(process.readLine()).object();
            if (!row.isEmpty()) {
                output.addResult(row);
            }
        }
    };
    if (!process.waitForStarted(5000)) {
        output.addResult(QJsonObject{{QStringLiteral("completed"), false}});
        return;
    }
    while (process.state() != QProcess::NotRunning && !output.isCanceled()) {
        process.waitForReadyRead(25);
        publish();
    }
    if (output.isCanceled()) {
        process.kill();
        return;
    }
    publish();
    output.addResult(QJsonObject{{QStringLiteral("completed"),
                                  process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0}});
}

QFuture<QJsonObject> StartWorker(QStringList args) {
    args.prepend(QString::fromLatin1(FileBrowserWorkerOption));
    return QtConcurrent::run(&JobPool(), RunJob, QCoreApplication::applicationFilePath(), args);
}

void AddControllerHint(QHBoxLayout& legend, const QString& key, const QString& caption) {
    auto* hint = new QHBoxLayout;
    hint->setSpacing(5);
    auto* cap = new QLabel(key);
    cap->setObjectName(QStringLiteral("fileBrowserKeyCap"));
    cap->setAlignment(Qt::AlignCenter);
    cap->setFixedSize(20, 20);
    hint->addWidget(cap);
    hint->addWidget(new QLabel(caption));
    legend.addLayout(hint);
}

class FileOrder final : public QSortFilterProxyModel {
    bool lessThan(const QModelIndex& left, const QModelIndex& right) const override {
        const bool left_directory = left.data(DirectoryRole).toBool();
        const bool right_directory = right.data(DirectoryRole).toBool();
        if (left_directory != right_directory) {
            return left_directory;
        }
        return QSortFilterProxyModel::lessThan(left, right);
    }
};

class FileRows final : public QAbstractListModel {
public:
    explicit FileRows(QListView& list)
        : QAbstractListModel(&list), folder_icon(list.style()->standardIcon(QStyle::SP_DirIcon)),
          file_icon(list.style()->standardIcon(QStyle::SP_FileIcon)) {}

    int rowCount(const QModelIndex& parent = {}) const override {
        return parent.isValid() ? 0 : static_cast<int>(entries.size());
    }

    QVariant data(const QModelIndex& index, int role) const override {
        if (!index.isValid() || index.row() >= rowCount()) {
            return {};
        }
        const auto& entry = entries[index.row()];
        switch (role) {
        case Qt::DisplayRole:
            return entry.name;
        case Qt::DecorationRole:
            return entry.folder ? folder_icon : file_icon;
        case DirectoryRole:
            return entry.folder;
        default:
            return {};
        }
    }

    QModelIndex Append(const QJsonArray& rows, const QString& restore) {
        if (rows.isEmpty()) {
            return {};
        }
        const auto first = rowCount();
        beginInsertRows({}, first, first + static_cast<int>(rows.size()) - 1);
        int found = -1;
        for (const auto& value : rows) {
            const auto row = value.toArray();
            QString name = row.at(0).toString();
            if (restore == name) {
                found = static_cast<int>(entries.size());
            }
            entries.append({std::move(name), row.at(1).toBool()});
        }
        endInsertRows();
        return index(found, 0);
    }

    void Reset() {
        beginResetModel();
        entries.clear();
        endResetModel();
    }

private:
    struct Entry {
        QString name;
        bool folder;
    };
    QList<Entry> entries;
    QIcon folder_icon;
    QIcon file_icon;
};

} // namespace

struct FileBrowser::Private {
    FileBrowser& owner;
    Mode mode;
    QListView* listing{};
    QListView* places{};
    QLineEdit* address{};
    QLineEdit* filename{};
    QComboBox* filters{};
    QLabel* status{};
    QPushButton* choose{};
    QPushButton* up{};
    FileRows* items{};
    FileOrder* order{};
    QFutureWatcher<QJsonObject>* job{};
    QLabel* preview{};
    QFutureWatcher<QJsonObject>* preview_job{};
    QTimer preview_timer;
    QTimer rows_timer;
    QQueue<QJsonArray> pending_rows;
    QString directory;
    QString restore_name;
    QPersistentModelIndex automatic_index;
    QStringList result;
    bool loading{};
    bool available{};
    bool inspecting{};
    bool scan_finished{};
    bool scan_succeeded{};

    Private(FileBrowser& dialog, Mode kind) : owner(dialog), mode(kind) {
        rows_timer.setSingleShot(true);
        QObject::connect(&rows_timer, &QTimer::timeout, &owner, [this]{ FlushRows(); });
        preview_timer.setSingleShot(true);
        preview_timer.setInterval(100);
        QObject::connect(&preview_timer, &QTimer::timeout, &owner, [this] { LoadPreview(); });
    }
    ~Private() {
        CancelJob();
        CancelPreview();
    }

    void CancelPreview() {
        preview_timer.stop();
        if (auto* previous = std::exchange(preview_job, nullptr)) {
            previous->cancel();
        }
    }

    void UpdatePreview() {
        if (!preview) {
            return;
        }
        CancelPreview();
        const auto index = listing->currentIndex();
        if (index.isValid() && !index.data(DirectoryRole).toBool()) {
            preview->setText(tr("Loading image…"));
            preview_timer.start();
        } else {
            preview->setText(tr("Select an image to preview it."));
        }
    }

    void LoadPreview() {
        auto* watcher = new QFutureWatcher<QJsonObject>(&owner);
        preview_job = watcher;
        QObject::connect(watcher, &QFutureWatcher<QJsonObject>::resultReadyAt, &owner,
                         [this, watcher](int index) {
            if (preview_job != watcher) {
                return;
            }
            const auto message = watcher->resultAt(index);
            const auto bytes = message.value(QStringLiteral("preview")).toString().toLatin1();
            if (!bytes.isEmpty()) {
                const auto image = QImage::fromData(QByteArray::fromBase64(bytes));
                const auto dpr = preview->devicePixelRatioF();
                auto pixmap = QPixmap::fromImage(image.scaled(QSize(196, 196) * dpr,
                    Qt::KeepAspectRatio, Qt::SmoothTransformation));
                pixmap.setDevicePixelRatio(dpr);
                preview->setPixmap(pixmap);
            }
        });
        QObject::connect(watcher, &QFutureWatcher<QJsonObject>::finished, &owner, [this, watcher] {
            if (preview_job == watcher) {
                preview_job = nullptr;
                if (preview->pixmap().isNull()) {
                    preview->setText(tr("No preview available."));
                }
            }
            watcher->deleteLater();
        });
        watcher->setFuture(StartWorker({QStringLiteral("preview"), PathFor(listing->currentIndex())}));
    }

    void CancelJob() {
        rows_timer.stop();
        pending_rows.clear();
        if (auto* previous = std::exchange(job, nullptr)) {
            previous->cancel();
        }
    }

    void StartJob(QStringList args, std::function<void(const QJsonObject&)> receive,
                  std::function<void(bool)> completed) {
        CancelJob();
        auto* watcher = new QFutureWatcher<QJsonObject>(&owner);
        job = watcher;
        QObject::connect(watcher, &QFutureWatcher<QJsonObject>::resultsReadyAt, &owner,
                         [this, watcher, on_result = std::move(receive),
                          on_complete = std::move(completed)](int begin, int end) {
            for (int i = begin; i < end && job == watcher; ++i) {
                const auto message = watcher->resultAt(i);
                const auto done = message.value(QStringLiteral("completed"));
                if (done.isBool()) {
                    job = nullptr;
                    on_complete(done.toBool());
                } else {
                    on_result(message);
                }
            }
        });
        QObject::connect(watcher, &QFutureWatcher<QJsonObject>::finished,
                         watcher, &QObject::deleteLater);
        watcher->setFuture(StartWorker(std::move(args)));
    }
    QString PathFor(const QModelIndex& index) const {
        return QDir(directory).absoluteFilePath(index.data(Qt::DisplayRole).toString());
    }

    QStringList SelectedFiles() const {
        QStringList files;
        for (const auto& index : listing->selectionModel()->selectedRows()) {
            if (!index.data(DirectoryRole).toBool()) {
                files.append(PathFor(index));
            }
        }
        return files;
    }

    void UpdateActions() {
        up->setEnabled(!directory.isEmpty() && QFileInfo(directory).path() != directory);
        const bool ready = available && !inspecting;
        if (mode == Mode::Multiple) {
            const qsizetype count = SelectedFiles().size();
            choose->setText(count ? tr("Open selected (%1)").arg(count) : tr("Open"));
            choose->setEnabled(ready && count > 0);
        } else {
            choose->setEnabled(ready && (!filename || !filename->text().trimmed().isEmpty()));
        }
    }

    void FlushRows() {
        if (!pending_rows.isEmpty()) {
            auto* selection = listing->selectionModel();
            const auto current = selection->currentIndex();
            const bool follow_first = !current.isValid() || current == automatic_index;
            const auto restored = order->mapFromSource(
                items->Append(pending_rows.dequeue(), follow_first ? restore_name : QString{}));
            if (!follow_first) {
                restore_name.clear();
            }
            if (restored.isValid()) {
                restore_name.clear();
                automatic_index = QModelIndex{};
                selection->setCurrentIndex(restored, QItemSelectionModel::NoUpdate);
                listing->scrollTo(restored);
            } else if (follow_first && order->rowCount()) {
                const auto first = order->index(0, 0);
                if (selection->currentIndex() != first) {
                    selection->setCurrentIndex(first, QItemSelectionModel::NoUpdate);
                    listing->scrollTo(first);
                }
                automatic_index = first;
            }
        }
        if (!pending_rows.isEmpty()) {
            rows_timer.start();
        } else if (scan_finished) {
            loading = false;
            status->setText(!scan_succeeded ? tr("Could not read this folder.")
                            : items->rowCount() ? QString{}
                                                : tr("This folder has no matching items."));
            UpdateActions();
        }
    }

    void Browse(const QString& path, bool initial = false, const QString& restore = {}) {
        directory = path;
        restore_name = restore;
        loading = true;
        available = false;
        inspecting = false;
        scan_finished = false;
        automatic_index = QModelIndex{};
        items->Reset();
        UpdatePreview();
        if (filename && mode != Mode::Save) {
            filename->clear();
        }
        address->setText(QDir::toNativeSeparators(directory));
        status->setText(tr("Reading folder…"));
        UpdateActions();
        QStringList args{QStringLiteral("scan"), path,
                         initial ? QStringLiteral("initial") : QStringLiteral("browse"),
                         mode == Mode::Folder ? QStringLiteral("folder") : QStringLiteral("files")};
        args.append(Patterns(filters->currentText()));
        StartJob(args, [this](const QJsonObject& message) {
            if (message.contains(QStringLiteral("directory"))) {
                directory = message.value(QStringLiteral("directory")).toString();
                address->setText(QDir::toNativeSeparators(directory));
                if (filename && !message.value(QStringLiteral("name")).toString().isEmpty()) {
                    filename->setText(message.value(QStringLiteral("name")).toString());
                }
                available = true;
                UpdateActions();
            }
            if (message.contains(QStringLiteral("rows"))) {
                pending_rows.enqueue(message.value(QStringLiteral("rows")).toArray());
                if (!rows_timer.isActive()) {
                    rows_timer.start();
                }
            }
        }, [this](bool success) {
            scan_finished = true;
            scan_succeeded = success;
            if (!rows_timer.isActive()) {
                rows_timer.start();
            }
        });
    }

    bool Up() {
        const QString parent = QFileInfo(directory).path();
        if (directory.isEmpty() || parent == directory) {
            return false;
        }
        Browse(parent, false, QFileInfo(directory).fileName());
        listing->setFocus();
        return true;
    }

    void Accept(QStringList paths) {
        result = std::move(paths);
        LastDirectory() = directory;
        owner.accept();
    }

    void Submit() {
        if (!choose->isEnabled()) {
            return;
        }
        if (mode == Mode::Folder) {
            Accept({directory});
            return;
        }
        if (mode == Mode::Multiple) {
            Accept(SelectedFiles());
            return;
        }
        const QString requested_path = CleanPath(filename->text(), directory);
        const auto patterns = Patterns(filters->currentText());
        const auto suffix = patterns.value(0);
        QString extension;
        if (mode == Mode::Save && QFileInfo(requested_path).suffix().isEmpty() &&
            suffix.startsWith(QStringLiteral("*.")) &&
            !suffix.mid(2).contains(u'*') && !suffix.mid(2).contains(u'?')) {
            extension = suffix.mid(1);
        }
        loading = false;
        inspecting = true;
        UpdateActions();
        StartJob({QStringLiteral("inspect"), requested_path, extension}, [this](const QJsonObject& info) {
            const QString path = info.value(QStringLiteral("path")).toString();
            if (info.value(QStringLiteral("directory")).toBool()) {
                Browse(path);
            } else if (mode == Mode::Save && info.value(QStringLiteral("parent")).toBool()) {
                if (!info.value(QStringLiteral("exists")).toBool() ||
                    QMessageBox::question(&owner, tr("Replace file?"),
                                          tr("“%1” already exists. Replace it?").arg(QFileInfo(path).fileName()),
                                          QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes) {
                    Accept({path});
                }
            } else if (mode == Mode::Open && info.value(QStringLiteral("file")).toBool()) {
                Accept({path});
            } else {
                status->setText(tr("Check the file name and try again."));
            }
        }, [this](bool success) {
            inspecting = false;
            if (!success) {
                status->setText(tr("Could not check this file."));
            }
            UpdateActions();
        });
    }

    void Activate(const QModelIndex& index) {
        if (!index.isValid()) {
            return;
        }
        if (index.data(DirectoryRole).toBool()) {
            Browse(PathFor(index));
        } else if (mode == Mode::Open) {
            Accept({PathFor(index)});
        } else if (mode == Mode::Save) {
            filename->setText(index.data().toString());
            filename->setFocus();
        }
    }
};

FileBrowser::FileBrowser(QWidget* parent, const QString& title, Mode mode, const QString& path,
                         const QString& filter_text, const QString* selected_filter,
                         bool image_preview)
    : QDialog(parent), state(std::make_unique<Private>(*this, mode)) {
    auto& p = *state;
    setObjectName(QStringLiteral("lichiiFileBrowser"));
    setWindowTitle(title);
    resize(820, 510);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(16, 16, 16, 16);
    layout->setSpacing(10);

    auto* toolbar = new QHBoxLayout;
    p.up = new QPushButton(tr("Up one level"), this);
    p.up->setAutoDefault(false);
    p.address = new QLineEdit(this);
    p.address->setAccessibleName(tr("Folder path"));
    toolbar->addWidget(p.up);
    toolbar->addWidget(p.address, 1);
    layout->addLayout(toolbar);

    auto* content = new QHBoxLayout;
    p.places = new QListView(this);
    p.places->setAccessibleName(tr("Places"));
    p.places->setFixedWidth(150);
    auto* locations = new QStandardItemModel(p.places);
    for (const auto& place : Places()) {
        auto* item = new QStandardItem(place == QDir::homePath() ? tr("Home") : QDir::toNativeSeparators(place));
        item->setEditable(false);
        item->setData(place, PathRole);
        locations->appendRow(item);
    }
    p.places->setModel(locations);
    content->addWidget(p.places);
    p.listing = new QListView(this);
    p.listing->setObjectName(QStringLiteral("lichiiFileBrowserList"));
    p.listing->setAccessibleName(tr("Folder contents"));
    p.listing->setEditTriggers(QAbstractItemView::NoEditTriggers);
    p.listing->setUniformItemSizes(true);
    p.listing->setTextElideMode(Qt::ElideMiddle);
    p.listing->setSelectionMode(mode == Mode::Multiple ? QAbstractItemView::ExtendedSelection
                                                       : QAbstractItemView::SingleSelection);
    p.items = new FileRows(*p.listing);
    p.order = new FileOrder;
    p.order->setParent(p.listing);
    p.order->setSortCaseSensitivity(Qt::CaseInsensitive);
    p.order->setSourceModel(p.items);
    p.order->sort(0);
    p.listing->setModel(p.order);
    content->addWidget(p.listing, 1);
    if (image_preview) {
        auto* panel = new QVBoxLayout;
        panel->addWidget(new QLabel(tr("Image preview"), this));
        p.preview = new QLabel(tr("Select an image to preview it."), this);
        p.preview->setObjectName(QStringLiteral("fileBrowserPreview"));
        p.preview->setAccessibleName(tr("Image preview"));
        p.preview->setAlignment(Qt::AlignCenter);
        p.preview->setWordWrap(true);
        p.preview->setFixedWidth(216);
        p.preview->setMinimumHeight(216);
        panel->addWidget(p.preview, 1);
        content->addLayout(panel);
        connect(p.listing->selectionModel(), &QItemSelectionModel::currentChanged, this,
                [&p] { p.UpdatePreview(); });
    }
    layout->addLayout(content, 1);

    p.status = new QLabel(this);
    p.status->setWordWrap(true);
    p.status->setMinimumHeight(p.status->fontMetrics().height());
    layout->addWidget(p.status);

    auto* footer = new QHBoxLayout;
    if (mode == Mode::Open || mode == Mode::Save) {
        p.filename = new QLineEdit(this);
        p.filename->setPlaceholderText(tr("File name"));
        p.filename->setAccessibleName(tr("File name"));
        footer->addWidget(p.filename, 1);
        connect(p.filename, &QLineEdit::textChanged, this, [&p] { p.UpdateActions(); });
        connect(p.filename, &QLineEdit::returnPressed, this, [&p] { p.Submit(); });
    } else {
        footer->addStretch(1);
    }
    p.filters = new QComboBox(this);
    p.filters->setAccessibleName(tr("File type"));
    p.filters->addItems(filter_text.isEmpty() ? QStringList{tr("All files (*)")}
                                              : filter_text.split(QStringLiteral(";;")));
    if (selected_filter && !selected_filter->isEmpty()) {
        p.filters->setCurrentText(*selected_filter);
    }
    if (mode != Mode::Folder && p.filters->count() > 1) {
        footer->addWidget(p.filters);
    } else {
        p.filters->hide();
    }
    p.choose = new QPushButton(mode == Mode::Folder ? tr("Use this folder")
                               : mode == Mode::Save ? tr("Save")
                                                    : tr("Open"), this);
    auto* cancel = new QPushButton(tr("Cancel"), this);
    p.choose->setProperty("kind", QStringLiteral("primary"));
    p.choose->setAutoDefault(false);
    cancel->setAutoDefault(false);
    footer->addWidget(p.choose);
    footer->addWidget(cancel);
    layout->addLayout(footer);

    auto* legend = new QHBoxLayout;
    legend->setSpacing(14);
    legend->addStretch();
    AddControllerHint(*legend, QStringLiteral("A"), tr("Confirm"));
    AddControllerHint(*legend, QStringLiteral("B"), tr("Up one level"));
    if (mode == Mode::Multiple) {
        AddControllerHint(*legend, QStringLiteral("Y"), tr("Mark or unmark file"));
    }
    AddControllerHint(*legend, QStringLiteral("X"), tr("Close"));
    layout->addLayout(legend);

    connect(p.up, &QPushButton::clicked, this, [&p] { p.Up(); });
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(p.choose, &QPushButton::clicked, this, [&p] { p.Submit(); });
    connect(p.address, &QLineEdit::returnPressed, this, [&p] {
        p.Browse(CleanPath(p.address->text(), p.directory));
        p.listing->setFocus();
    });
    connect(p.places, &QListView::activated, this, [&p](const QModelIndex& index) {
        p.Browse(index.data(PathRole).toString());
        p.listing->setFocus();
    });
    connect(p.listing, &QListView::activated, this, [&p](const QModelIndex& index) { p.Activate(index); });
    connect(p.listing->selectionModel(), &QItemSelectionModel::selectionChanged, this, [&p] {
        if (p.filename) {
            const auto files = p.SelectedFiles();
            if (!files.isEmpty() && !p.filename->hasFocus()) {
                p.filename->setText(QFileInfo(files.front()).fileName());
            }
        }
        p.UpdateActions();
    });
    connect(p.filters, &QComboBox::currentIndexChanged, this, [&p] { p.Browse(p.directory); });
    connect(this, &QDialog::finished, this, [&p] {
        p.CancelJob();
        p.CancelPreview();
    });

    p.UpdateActions();
    const auto initial = path.isEmpty() ? LastDirectory() : path;
    QTimer::singleShot(0, this, [&p, initial] {
        if (p.directory.isEmpty()) {
            p.listing->setFocus();
            p.Browse(CleanPath(initial, QDir::homePath()), true);
        }
    });
}

FileBrowser::~FileBrowser() = default;

bool FileBrowser::IsListing(const QWidget* widget) const {
    return widget == state->listing;
}

bool FileBrowser::IsMultiFileListing(const QWidget* widget) const {
    return state->mode == Mode::Multiple && IsListing(widget);
}

FileBrowser::ControllerAction FileBrowser::HandleController(Qt::Key key) {
    auto& p = *state;
    auto* focus = focusWidget();
    if (key == Qt::Key_Menu || key == Qt::Key_Cancel) {
        reject();
        return ControllerAction::Back;
    }
    if (key == Qt::Key_Escape) {
        return p.Up() ? ControllerAction::Back : ControllerAction::Handled;
    }
    if (key == Qt::Key_Enter && focus == p.places) {
        const auto index = p.places->currentIndex();
        if (index.isValid()) {
            p.Browse(index.data(PathRole).toString());
            p.listing->setFocus();
            return ControllerAction::Confirm;
        }
        return ControllerAction::Handled;
    }
    if (focus != p.listing) {
        return ControllerAction::Ignored;
    }
    const auto index = p.listing->currentIndex();
    if ((key == Qt::Key_Down || key == Qt::Key_Up) && p.loading && !index.isValid()) {
        return ControllerAction::Handled;
    }
    if (key == Qt::Key_Space || key == Qt::Key_Enter) {
        if (!index.isValid()) {
            return ControllerAction::Handled;
        }
        if (p.mode == Mode::Multiple && !index.data(DirectoryRole).toBool()) {
            auto* selection = p.listing->selectionModel();
            selection->select(index, QItemSelectionModel::Toggle);
            return selection->isSelected(index) ? ControllerAction::Mark : ControllerAction::Unmark;
        }
        if (key == Qt::Key_Enter) {
            p.Activate(index);
            return ControllerAction::Confirm;
        }
    }
    return ControllerAction::Ignored;
}

QStringList FileBrowser::Choose(QWidget* parent, const QString& title, Mode mode, const QString& path,
                                const QString& filters, QString* selected_filter,
                                bool image_preview) {
    FileBrowser dialog(parent, title, mode, path, filters, selected_filter, image_preview);
    if (dialog.exec() != QDialog::Accepted) {
        return {};
    }
    if (selected_filter) {
        *selected_filter = dialog.state->filters->currentText();
    }
    return dialog.state->result;
}

QString FileBrowser::ChooseFolder(QWidget* parent, const QString& title, const QString& path) {
    return Choose(parent, title, Mode::Folder, path, {}, nullptr).value(0);
}

QString FileBrowser::ChooseFile(QWidget* parent, const QString& title, const QString& path,
                                     const QString& filters, QString* selected_filter) {
    return Choose(parent, title, Mode::Open, path, filters, selected_filter).value(0);
}

QString FileBrowser::ChooseImage(QWidget* parent, const QString& title, const QString& filters) {
    return Choose(parent, title, Mode::Open, {}, filters, nullptr, true).value(0);
}

QStringList FileBrowser::ChooseFiles(QWidget* parent, const QString& title, const QString& path,
                                          const QString& filters, QString* selected_filter) {
    return Choose(parent, title, Mode::Multiple, path, filters, selected_filter);
}

QString FileBrowser::ChooseSaveFile(QWidget* parent, const QString& title, const QString& path,
                                     const QString& filters, QString* selected_filter) {
    return Choose(parent, title, Mode::Save, path, filters, selected_filter).value(0);
}

} // namespace QtCommon
