// SPDX-FileCopyrightText: Copyright 2026 Lichii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "lichii/game/home_store_artwork.h"

#include <utility>

#include <QDir>
#include <QFile>
#include <QPainter>
#include <QSaveFile>
#include <QThreadPool>
#include <QtConcurrent/QtConcurrentRun>

#include "common/fs/fs.h"
#include "common/fs/path_util.h"
#include "lichii/game/artwork_image.h"

namespace {

QDir BannerDirectory() {
    const auto root = Common::FS::GetEdenPath(Common::FS::EdenPath::CacheDir) / "store-banners";
    return QDir(QString::fromStdString(Common::FS::PathToUTF8String(root)));
}

QImage ReadCachedBanner(const QString& key) {
    QFile file(BannerDirectory().filePath(key + QStringLiteral(".jpg")));
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    return ArtworkImage::Decode(file.read(ArtworkImage::MaxBytes + 1));
}

QThreadPool& BannerReaders() {
    static QThreadPool readers;
    return readers;
}

ArtworkLookupResult DownloadBanner(u64 title_id, int language, const QString& key,
                                   const std::atomic_bool& cancel) {
    auto result = LookUpNintendoStoreBanner(title_id, language, cancel);
    if (result.status == ArtworkLookupStatus::Found) {
        const auto folder = BannerDirectory();
        if (folder.mkpath(QStringLiteral("."))) {
            QSaveFile file(folder.filePath(key + QStringLiteral(".jpg")));
            if (file.open(QIODevice::WriteOnly) && result.image.save(&file, "JPEG", 91)) {
                file.commit();
            }
        }
    }
    return result;
}

} // namespace

HomeStoreArtwork::HomeStoreArtwork(QWidget* parent) : QWidget(parent) {
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_OpaquePaintEvent);
    debounce.setSingleShot(true);
    debounce.setInterval(160);
    connect(&debounce, &QTimer::timeout, this, &HomeStoreArtwork::StartStoreLookup);
    connect(&disk_read, &QFutureWatcher<QImage>::finished, this, &HomeStoreArtwork::DiskReadFinished);
    connect(&store_lookup, &QFutureWatcher<ArtworkLookupResult>::finished, this,
            &HomeStoreArtwork::StoreLookupFinished);
}

HomeStoreArtwork::~HomeStoreArtwork() {
    if (cancel) {
        cancel->store(true);
    }
}

QString HomeStoreArtwork::Request::Key() const {
    return QStringLiteral("%1.%2.v1").arg(title_id, 16, 16, QLatin1Char('0')).arg(language);
}

void HomeStoreArtwork::Select(u64 id, int language, std::array<u64, 2> nearby) {
    const Request next{id, id ? language : 0};
    const std::array<Request, 2> next_neighbors{{{nearby[0], nearby[0] ? language : 0},
                                                 {nearby[1], nearby[1] ? language : 0}}};
    if (next == selection && next_neighbors == neighbors) {
        return;
    }

    if (next != selection) {
        selection = next;
        if (cancel) {
            cancel->store(true);
        }
        const auto key = selection.Key();
        const auto* cached = memory.object(key);
        if (!image.isNull() || cached) {
            image = cached ? *cached : QImage{};
            update();
        }
        if (id && !cached && !missing.contains(key)) {
            debounce.start();
        } else {
            debounce.stop();
        }
    }

    neighbors = next_neighbors;
    disk_queue = {selection, neighbors[0], neighbors[1]};
    StartDiskRead();
}

void HomeStoreArtwork::StartDiskRead() {
    if (disk_request.title_id) {
        return;
    }
    while (!disk_queue.isEmpty()) {
        const auto request = disk_queue.takeFirst();
        if (!request.title_id || (request == selection && !image.isNull())) {
            continue;
        }
        const auto key = request.Key();
        if (memory.contains(key) || disk_misses.contains(key)) {
            continue;
        }
        disk_request = request;
        disk_read.setFuture(
            QtConcurrent::run(&BannerReaders(), [key] { return ReadCachedBanner(key); }));
        return;
    }
}

void HomeStoreArtwork::DiskReadFinished() {
    const auto request = std::exchange(disk_request, Request{});
    const auto cached = disk_read.result();
    if (ArtworkImage::IsStoreBanner(cached)) {
        Cache(request, cached);
    } else {
        disk_misses.insert(request.Key());
        if (request == selection) {
            StartStoreLookup();
        }
    }
    StartDiskRead();
}

void HomeStoreArtwork::StartStoreLookup() {
    if (cancel || !selection.title_id || !image.isNull() || debounce.isActive()) {
        return;
    }
    const auto key = selection.Key();
    if (!disk_misses.contains(key) || missing.contains(key)) {
        return;
    }

    store_request = selection;
    cancel = std::make_shared<std::atomic_bool>(false);
    store_lookup.setFuture(QtConcurrent::run([request = store_request, key, cancelled = cancel] {
        return DownloadBanner(request.title_id, request.language, key, *cancelled);
    }));
}

void HomeStoreArtwork::StoreLookupFinished() {
    const bool superseded = cancel->load();
    cancel.reset();
    const auto result = store_lookup.result();
    if (ArtworkImage::IsStoreBanner(result.image)) {
        disk_misses.remove(store_request.Key());
        Cache(store_request, result.image);
    } else if (result.status == ArtworkLookupStatus::NotFound) {
        missing.insert(store_request.Key());
    }
    if (superseded) {
        StartStoreLookup();
    }
}

void HomeStoreArtwork::Cache(const Request& request, const QImage& banner) {
    constexpr qsizetype MiB = 1024 * 1024;
    const auto cost = (banner.sizeInBytes() + MiB - 1) / MiB;
    const auto key = request.Key();
    if (request == selection) {
        debounce.stop();
        image = banner;
        update();
    }
    memory.insert(key, new QImage(banner), cost);
}

void HomeStoreArtwork::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.fillRect(rect(), Qt::black);
    if (!image.isNull()) {
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawImage(QRectF(rect()), image, ArtworkImage::AspectFillSource(image.size(), size()));
    }
}
