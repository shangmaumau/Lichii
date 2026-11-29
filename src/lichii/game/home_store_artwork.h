// SPDX-FileCopyrightText: Copyright 2026 Lichii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <atomic>
#include <memory>

#include <QCache>
#include <QFutureWatcher>
#include <QList>
#include <QSet>
#include <QTimer>
#include <QWidget>

#include "lichii/util/icon_search.h"

class HomeStoreArtwork final : public QWidget {
public:
    explicit HomeStoreArtwork(QWidget* parent);
    ~HomeStoreArtwork() override;

    void Select(u64 title_id, int language, std::array<u64, 2> neighbors = {});

protected:
    void paintEvent(QPaintEvent*) override;

private:
    struct Request {
        u64 title_id = 0;
        int language = 0;

        bool operator==(const Request&) const = default;
        QString Key() const;
    };

    void StartDiskRead();
    void DiskReadFinished();
    void StartStoreLookup();
    void StoreLookupFinished();
    void Cache(const Request& request, const QImage& banner);

    QTimer debounce;
    QFutureWatcher<QImage> disk_read;
    QFutureWatcher<ArtworkLookupResult> store_lookup;
    std::shared_ptr<std::atomic_bool> cancel;
    QCache<QString, QImage> memory{96};
    QSet<QString> disk_misses;
    QSet<QString> missing;
    QImage image;
    Request selection;
    std::array<Request, 2> neighbors;
    QList<Request> disk_queue;
    Request disk_request;
    Request store_request;
};
