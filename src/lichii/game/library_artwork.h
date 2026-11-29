// SPDX-FileCopyrightText: Copyright 2026 Lichii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <memory>
#include <string>

#include <QCache>
#include <QHash>
#include <QImage>
#include <QObject>
#include <QSet>
#include <QThreadPool>
#include <QTimer>

#include "common/common_types.h"

class LibraryArtwork final : public QObject {
    Q_OBJECT

public:
    explicit LibraryArtwork(QObject* parent);
    ~LibraryArtwork() override;

    void QueueGame(u64 id, int language, const std::string& language_tag, int packaged_side,
                   bool custom_cover);
    void QueueFallbacks(int language);
    void SelectBanner(const QObject* view, u64 id, int language);
    QImage Banner(u64 id, int language);
    static u64 FallbackBanner(QStringView path, u64 id);

signals:
    void BannerReady(u64 id, int language);
    void CoverReady(u64 id, int language);
    void CoverUnavailable(u64 id, int language);

private:
    enum class Kind { Banner, Cover };
    struct Work {
        u64 id;
        int language;
        Kind kind;
        std::string language_tag{};
        int packaged_side = 0;
        QString Key() const;
    };

    void Enqueue(Work work, bool foreground = false);
    void Pump();
    void Start(const QString& key, Work work);

    QThreadPool pool;
    QTimer idle;
    QHash<QString, Work> pending;
    QSet<QString> active;
    QSet<QString> completed;
    QSet<QString> missing;
    QCache<QString, QImage> banners{112};
    std::shared_ptr<std::atomic_bool> stopping = std::make_shared<std::atomic_bool>(false);
    const QObject* selected_view = nullptr;
    QString selected_banner;
};
