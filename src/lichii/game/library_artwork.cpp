// SPDX-FileCopyrightText: Copyright 2026 Lichii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "lichii/game/library_artwork.h"

#include <algorithm>
#include <array>
#include <utility>

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QSaveFile>
#include <QtConcurrent/QtConcurrentRun>

#include "common/fs/fs.h"
#include "common/fs/path_util.h"
#include "lichii/game/artwork_image.h"
#include "lichii/util/icon_search.h"
#include "qt_common/util/game.h"

namespace {

constexpr int ParallelLookups = 4;
constexpr int BackgroundLookups = 2;
constexpr std::array<u64, 4> FallbackBanners{
    0x0100C2500FC20000, 0x0100F2C0115B6000, 0x0400C3F00006E000, 0x0400486024DEC000,
};

QDir BannerDirectory() {
    const auto root = Common::FS::GetEdenPath(Common::FS::EdenPath::CacheDir) / "store-banners";
    return QDir(QString::fromStdString(Common::FS::PathToUTF8String(root)));
}

bool RecentlyMissing(const QString& path) {
    const auto modified = QFileInfo(path).lastModified();
    return modified.isValid() && modified.addDays(14) > QDateTime::currentDateTime();
}

void RecordMissing(const QString& path) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile marker(path);
    if (marker.open(QIODevice::WriteOnly) && marker.write("missing\n") > 0) {
        marker.commit();
    }
}

} // namespace

LibraryArtwork::LibraryArtwork(QObject* parent) : QObject(parent) {
    pool.setMaxThreadCount(ParallelLookups);
    idle.setSingleShot(true);
    idle.setInterval(650);
    connect(&idle, &QTimer::timeout, this, &LibraryArtwork::Pump);
}

LibraryArtwork::~LibraryArtwork() {
    stopping->store(true);
    pool.clear();
    pool.waitForDone();
}

QString LibraryArtwork::Work::Key() const {
    const auto key =
        QStringLiteral("%1.%2.v1").arg(id, 16, 16, QLatin1Char('0')).arg(language);
    return kind == Kind::Banner ? key : key + QStringLiteral(".cover");
}

u64 LibraryArtwork::FallbackBanner(QStringView path, u64 id) {
    const std::size_t group = (id >> 56) == 4 ? 2 : 0;
    return FallbackBanners[group + (qHash(path, 0) % 2)];
}

void LibraryArtwork::QueueGame(u64 id, int language, const std::string& language_tag,
                               int packaged_side, bool custom_cover) {
    Enqueue({id, language, Kind::Banner});
    if (!custom_cover && packaged_side < 1024) {
        Enqueue({id, language, Kind::Cover, language_tag, packaged_side});
    }
}

void LibraryArtwork::QueueFallbacks(int language) {
    for (const auto id : FallbackBanners) {
        Enqueue({id, language, Kind::Banner});
    }
}

void LibraryArtwork::SelectBanner(const QObject* view, u64 id, int language) {
    if (!id && selected_view != view) {
        return;
    }
    const Work work{id, language, Kind::Banner};
    const auto key = id ? work.Key() : QString{};
    if (selected_view == view && key == selected_banner) {
        return;
    }
    selected_view = id ? view : nullptr;
    selected_banner = key;
    idle.start();
    if (id) {
        Enqueue(work, true);
    }
    Pump();
}

QImage LibraryArtwork::Banner(u64 id, int language) {
    const auto* image = banners.object(Work{id, language, Kind::Banner}.Key());
    return image ? *image : QImage{};
}

void LibraryArtwork::Enqueue(Work work, bool foreground) {
    const auto key = work.Key();
    if (active.contains(key) || pending.contains(key) || missing.contains(key) ||
        (!foreground && completed.contains(key)) || banners.contains(key)) {
        return;
    }
    pending.insert(key, std::move(work));
    if (!foreground && !idle.isActive()) {
        idle.start();
    }
}

void LibraryArtwork::Pump() {
    if (active.size() < ParallelLookups && pending.contains(selected_banner)) {
        Start(selected_banner, pending.take(selected_banner));
    }
    while (!idle.isActive() && active.size() < BackgroundLookups && !pending.isEmpty()) {
        auto it = pending.begin();
        const auto key = it.key();
        Work work = std::move(it.value());
        pending.erase(it);
        Start(key, std::move(work));
    }
}

void LibraryArtwork::Start(const QString& key, Work work) {
    active.insert(key);
    auto* watcher = new QFutureWatcher<ArtworkLookupResult>(this);
    connect(watcher, &QFutureWatcher<ArtworkLookupResult>::finished, this,
            [this, watcher, key, work] {
                const auto result = watcher->result();
                watcher->deleteLater();
                active.remove(key);
                completed.insert(key);
                if (result.status == ArtworkLookupStatus::NotFound) {
                    missing.insert(key);
                    if (work.kind == Kind::Cover) {
                        emit CoverUnavailable(work.id, work.language);
                    }
                } else if (result.status == ArtworkLookupStatus::Found) {
                    if (work.kind == Kind::Banner) {
                        constexpr qsizetype MiB = 1024 * 1024;
                        const auto cost = (result.image.sizeInBytes() + MiB - 1) / MiB;
                        banners.insert(key, new QImage(result.image), cost);
                        emit BannerReady(work.id, work.language);
                    } else {
                        emit CoverReady(work.id, work.language);
                    }
                }
                Pump();
            });
    watcher->setFuture(QtConcurrent::run(&pool, [work, key, stop = stopping] {
        const auto dir = BannerDirectory();
        const bool banner = work.kind == Kind::Banner;
        const auto path = dir.filePath(key + (banner ? QStringLiteral(".jpg") : QString{}));
        const auto missing_path = dir.filePath(key + QStringLiteral(".missing"));
        if (banner) {
            QFile file(path);
            if (file.open(QIODevice::ReadOnly)) {
                auto image = ArtworkImage::Decode(file.read(ArtworkImage::MaxBytes + 1));
                if (ArtworkImage::IsStoreBanner(image)) {
                    return ArtworkLookupResult{ArtworkLookupStatus::Found, std::move(image)};
                }
            }
        } else {
            const auto cover = QtCommon::Game::ReadCachedCover(work.id, work.language_tag);
            if (QtCommon::Game::CoverResolution(cover) >= 1024) {
                return ArtworkLookupResult{ArtworkLookupStatus::Found};
            }
        }
        if (RecentlyMissing(missing_path)) {
            return ArtworkLookupResult{ArtworkLookupStatus::NotFound};
        }
        auto result = banner ? LookUpNintendoStoreBanner(work.id, work.language, *stop)
                             : LookUpNintendoStoreArtwork(work.id, work.language, *stop,
                                                           work.packaged_side);
        if (result.status == ArtworkLookupStatus::NotFound) {
            RecordMissing(missing_path);
        } else if (result.status == ArtworkLookupStatus::Found) {
            if (banner && dir.mkpath(QStringLiteral("."))) {
                QSaveFile file(path);
                if (file.open(QIODevice::WriteOnly) && result.image.save(&file, "JPEG", 91)) {
                    file.commit();
                }
            } else if (!banner) {
                const auto cover = QtCommon::Game::ReadCachedCover(work.id, work.language_tag);
                const auto previous_side = QtCommon::Game::CoverResolution(cover);
                if (result.image.width() > std::max(previous_side, work.packaged_side) &&
                    !QtCommon::Game::SaveCachedCover(work.id, result.image, work.language_tag)) {
                    result.status = ArtworkLookupStatus::NetworkError;
                }
            }
        }
        return result;
    }));
}
