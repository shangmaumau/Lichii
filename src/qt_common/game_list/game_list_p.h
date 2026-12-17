// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: 2015 Citra Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <algorithm>
#include <array>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <utility>

#include <QCoreApplication>
#include <QFileInfo>
#include <QImage>
#include <QObject>
#include <QPainter>
#include <QBuffer>
#include <QImageReader>
#include <QPainterPath>
#include <QStandardItem>
#include <QString>
#include <QtMath>

#include "common/common_types.h"
#include "common/logging.h"
#include "common/string_util.h"
#include "frontend_common/play_time_manager.h"
#include "qt_common/config/uisettings.h"
#include "qt_common/qt_common.h"
#include "qt_common/util/mod.h"

enum class GameListItemType {
    Game = QStandardItem::UserType + 1,
    CustomDir = QStandardItem::UserType + 2,
    SdmcDir = QStandardItem::UserType + 3,
    UserNandDir = QStandardItem::UserType + 4,
    SysNandDir = QStandardItem::UserType + 5,
    AddDir = QStandardItem::UserType + 6,
    Favorites = QStandardItem::UserType + 7,
};

Q_DECLARE_METATYPE(GameListItemType);

/**
 * Gets the default icon (for games without valid title metadata)
 * @param size The desired width and height of the default icon.
 * @return QPixmap default icon
 */
inline constexpr qreal GameIconDpr = 2.0;
inline constexpr qreal GameIconCornerRatio = 0.055;
inline constexpr u32 HomeCoverSize = 160;

static bool IsLichiiTheme() {
    return UISettings::IsLichiiTheme();
}

static QPixmap GetDefaultIcon(u32 size, bool show_glyph = IsLichiiTheme()) {
    // `size` stays the logical tile size; only the backing bitmap is rendered at 2×.
    const int side = static_cast<int>(qRound(size * GameIconDpr));
    if (size == 0 || !show_glyph) {
        QPixmap icon(side, side);
        icon.fill(Qt::transparent);
        icon.setDevicePixelRatio(GameIconDpr);
        return icon;
    }
    // Lichii Dark draws a game without art as a tile with a controller glyph.
    QImage icon(side, side, QImage::Format_ARGB32_Premultiplied);
    icon.fill(Qt::transparent);
    QPainter painter(&icon);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(0x23, 0x24, 0x2a));
    const qreal radius = side * GameIconCornerRatio;
    painter.drawRoundedRect(QRectF(0, 0, side, side), radius, radius);
    const int glyph = side * 3 / 8;
    // This 256 px file is only a high-resolution source glyph; it is scaled to the tile below.
    QImage glyph_image(QStringLiteral(":/lichii/icons/menu_gamepad_256.png"));
    if (glyph_image.isNull()) {
        glyph_image = QImage(QStringLiteral(":/lichii/icons/menu_gamepad@2x.png"));
    }
    painter.drawImage(QRect((side - glyph) / 2, (side - glyph) / 2, glyph, glyph), glyph_image);
    painter.end();
    icon.setDevicePixelRatio(GameIconDpr);
    QPixmap result = QPixmap::fromImage(icon);
    result.setDevicePixelRatio(GameIconDpr);
    return result;
}

static QPixmap RoundedIcon(const QPixmap& picture) {
    if (picture.isNull()) {
        return picture;
    }
    const qreal dpr = picture.devicePixelRatio() > 0.0 ? picture.devicePixelRatio() : 1.0;
    QImage icon(picture.size(), QImage::Format_ARGB32_Premultiplied);
    icon.fill(Qt::transparent);
    QPainter painter(&icon);
    painter.setRenderHint(QPainter::Antialiasing);
    QPainterPath path;
    const qreal radius = picture.width() * GameIconCornerRatio;
    path.addRoundedRect(QRectF(icon.rect()), radius, radius);
    painter.setClipPath(path);
    painter.drawPixmap(QRect(QPoint(0, 0), picture.size()), picture);
    painter.end();
    icon.setDevicePixelRatio(dpr);
    QPixmap result = QPixmap::fromImage(icon);
    result.setDevicePixelRatio(dpr);
    return result;
}

static QPixmap ThemeIcon(const char* name) {
    // Spotlight keeps folder rows compact with the 16 px line icons from its set.
    const std::string_view icon{name};
    const char* lichii_name = icon == "sd_card"    ? "sd"
                              : icon == "chip"     ? "cpu"
                              : icon == "list-add" ? "plus"
                              : icon == "star"     ? "star"
                                                   : "folder";
    QPixmap pixmap(
        QStringLiteral(":/lichii/icons/menu_%1@2x.png").arg(QLatin1String(lichii_name)));
    pixmap.setDevicePixelRatio(2.0);
    return pixmap;
}

class GameListItem : public QStandardItem {

public:
    // used to access type from item index
    static constexpr int TypeRole = Qt::UserRole + 1;
    static constexpr int SortRole = Qt::UserRole + 2;
    GameListItem() = default;
    explicit GameListItem(const QString& string) : QStandardItem(string) {
        setData(string, SortRole);
    }
};

/**
 * A specialization of GameListItem for path values.
 * This class ensures that for every full path value it holds, a correct string representation
 * of just the filename (with no extension) will be displayed to the user.
 * If this class receives valid title metadata, it will also display game icons and titles.
 */
class GameListItemPath : public GameListItem {
public:
    static constexpr int TitleRole = SortRole + 1;
    static constexpr int FullPathRole = SortRole + 2;
    static constexpr int ProgramIdRole = SortRole + 3;
    static constexpr int FileTypeRole = SortRole + 4;
    /// True when the picture comes from the game or its custom artwork, not the default art.
    static constexpr int HasIconRole = SortRole + 5;
    static constexpr int PublisherRole = SortRole + 6;
    static constexpr int DirectoryRole = SortRole + 7;
    static constexpr int SuspendedRole = SortRole + 8;
    static constexpr int PackagedCoverSizeRole = SortRole + 9;
    static constexpr int CustomCoverRole = SortRole + 10;
    static constexpr int LastPlayedRole = SortRole + 11;
    static constexpr int LibraryFolderRole = SortRole + 12;
    static constexpr int LibraryFolderNameRole = SortRole + 13;
    static constexpr int Switch2Role = SortRole + 14;
    static constexpr int VersionRole = SortRole + 15;
    static constexpr int PackagedCoverRole = SortRole + 16;

    static bool CanUseStoreArtwork(u64 program_id, const QString& file_type) {
        const auto generation = program_id >> 56;
        return (generation == 1 || generation == 4) &&
               file_type.compare(QStringLiteral("NRO"), Qt::CaseInsensitive) != 0 &&
               file_type.compare(QStringLiteral("NSO"), Qt::CaseInsensitive) != 0;
    }

    GameListItemPath() = default;
    GameListItemPath(const QString& game_path, const std::vector<u8>& picture_data,
                     const QString& game_name, const QString& game_type, u64 program_id,
                     u64 play_time, const QString& version) {
        setData(type(), TypeRole);
        setData(game_path, FullPathRole);
        setData(game_name, TitleRole);
        setData(qulonglong(program_id), ProgramIdRole);
        setData(game_type, FileTypeRole);

        setData(version, VersionRole);
        SetPlayTimeTooltip(this, play_time);

        SetPicture(this, picture_data);
    }

    static void SetPlayTimeTooltip(QStandardItem* item, u64 seconds) {
        const auto version = item->data(VersionRole).toString();
        const auto play_time =
            seconds > 0 ? QObject::tr("Play Time: %1")
                              .arg(QString::fromStdString(
                                  PlayTime::PlayTimeManager::GetReadablePlayTime(seconds)))
                        : QObject::tr("Never Played");
        item->setToolTip(version.isEmpty()
                             ? play_time
                             : QStringLiteral("%1\n%2").arg(
                                   play_time, QObject::tr("Version: %1").arg(version)));
    }

    /// Shows an image file as a game's picture, or the default art when it is not an image.
    static void SetPicture(QStandardItem* item, const std::vector<u8>& picture_data) {
        QPixmap picture;
        if (!picture_data.empty()) {
            constexpr QSize max_size{768, 768};
            QBuffer source;
            source.setData(QByteArray::fromRawData(reinterpret_cast<const char*>(picture_data.data()),
                                                   static_cast<qsizetype>(picture_data.size())));
            QImageReader reader(&source);
            const QSize size = reader.size();
            if (size.width() > max_size.width() || size.height() > max_size.height()) {
                reader.setScaledSize(size.scaled(max_size, Qt::KeepAspectRatio).expandedTo({1, 1}));
            }
            picture = QPixmap::fromImage(reader.read());
            if (picture.isNull()) {
                // Once per game: every library refresh makes its items again.
                static std::mutex logged_mutex;
                static std::set<u64> logged;
                const u64 program_id = item->data(ProgramIdRole).toULongLong();
                std::scoped_lock lock{logged_mutex};
                if (logged.insert(program_id).second) {
                    LOG_WARNING(Frontend, "The picture for {:016X} ({} bytes) can't be decoded: {}",
                                program_id, picture_data.size(),
                                reader.errorString().toStdString());
                }
            }
        }
        const bool has_icon = !picture.isNull();
        const auto detail_size =
            static_cast<u32>(std::min(256, qFloor(std::min(picture.width(), picture.height()) /
                                                 GameIconDpr)));
        const u32 size = std::max({HomeCoverSize, detail_size,
                                   UISettings::values.game_cover_size.GetValue(),
                                   UISettings::values.game_icon_size.GetValue()});
        if (has_icon) {
            picture = QtCommon::ScalePixmapForDpr(
                picture, QSize(static_cast<int>(size), static_cast<int>(size)), GameIconDpr);
        } else {
            picture = GetDefaultIcon(size);
        }

        item->setData(has_icon ? RoundedIcon(picture) : picture, Qt::DecorationRole);
        item->setData(has_icon, HasIconRole);
    }

    int type() const override {
        return static_cast<int>(GameListItemType::Game);
    }

    QVariant data(int role) const override {
        if (role == Qt::DisplayRole || role == SortRole) {
            std::string filename;
            Common::SplitPath(data(FullPathRole).toString().toStdString(), nullptr, &filename,
                              nullptr);

            const std::array<QString, 4> row_data{{
                QString::fromStdString(filename),
                data(FileTypeRole).toString(),
                QString::fromStdString(fmt::format("{:016X}", data(ProgramIdRole).toULongLong())),
                data(TitleRole).toString(),
            }};

            const auto& row1 = row_data.at(UISettings::values.row_1_text_id.GetValue());
            // don't show row 2 on grid view
            switch (UISettings::values.game_list_mode.GetValue()) {

            case Settings::GameListMode::TreeView: {
                const int row2_id = UISettings::values.row_2_text_id.GetValue();

                if (role == SortRole) {
                    return row1.toLower();
                }

                // None
                if (row2_id == 4) {
                    return row1;
                }

                const auto& row2 = row_data.at(row2_id);

                if (row1 == row2) {
                    return row1;
                }

                return QStringLiteral("%1\n    %2").arg(row1, row2);
            }
            case Settings::GameListMode::HomeView:
            case Settings::GameListMode::ShowcaseView:
            case Settings::GameListMode::SpotlightView:
                return row1;
            default:
                break;
            }
        }

        return GameListItem::data(role);
    }
};

class GameListItemCompat : public GameListItem {
    Q_DECLARE_TR_FUNCTIONS(GameListItemCompat)
public:
    static constexpr int CompatNumberRole = SortRole;
    GameListItemCompat() = default;
    explicit GameListItemCompat(const QString& compatibility) {
        setData(type(), TypeRole);

        struct CompatStatus {
            QString color;
            const char* text;
            const char* tooltip;
        };
        // clang-format off
        const auto ingame_status =
                       CompatStatus{QStringLiteral("#f2d624"), QT_TR_NOOP("Ingame"),     QT_TR_NOOP("Game starts, but crashes or major glitches prevent it from being completed.")};
        static const std::map<QString, CompatStatus> status_data = {
            {QStringLiteral("0"),  {QStringLiteral("#5c93ed"), QT_TR_NOOP("Perfect"),    QT_TR_NOOP("Game can be played without issues.")}},
            {QStringLiteral("1"),  {QStringLiteral("#47d35c"), QT_TR_NOOP("Playable"),   QT_TR_NOOP("Game functions with minor graphical or audio glitches and is playable from start to finish.")}},
            {QStringLiteral("2"),  ingame_status},
            {QStringLiteral("3"),  ingame_status}, // Fallback for the removed "Okay" category
            {QStringLiteral("4"),  {QStringLiteral("#FF0000"), QT_TR_NOOP("Intro/Menu"), QT_TR_NOOP("Game loads, but is unable to progress past the Start Screen.")}},
            {QStringLiteral("5"),  {QStringLiteral("#828282"), QT_TR_NOOP("Won't Boot"), QT_TR_NOOP("The game crashes when attempting to startup.")}},
            {QStringLiteral("99"), {QStringLiteral("#000000"), QT_TR_NOOP("Not Tested"), QT_TR_NOOP("The game has not yet been tested.")}},
        };
        // clang-format on

        auto iterator = status_data.find(compatibility);
        if (iterator == status_data.end()) {
            LOG_WARNING(Frontend, "Invalid compatibility number {}", compatibility.toStdString());
            return;
        }
        const CompatStatus& status = iterator->second;
        setData(compatibility, CompatNumberRole);
        setText(tr(status.text));
        setToolTip(tr(status.tooltip));
        setData(QtCommon::CreateCirclePixmapFromColor(status.color), Qt::DecorationRole);
    }

    int type() const override {
        return static_cast<int>(GameListItemType::Game);
    }

    bool operator<(const QStandardItem& other) const override {
        return data(CompatNumberRole).value<QString>() <
               other.data(CompatNumberRole).value<QString>();
    }
};

/**
 * A specialization of GameListItem for size values.
 * This class ensures that for every numerical size value it holds (in bytes), a correct
 * human-readable string representation will be displayed to the user.
 */
class GameListItemSize : public GameListItem {
public:
    static constexpr int SizeRole = SortRole;

    GameListItemSize() = default;
    explicit GameListItemSize(const qulonglong size_bytes) {
        setData(type(), TypeRole);
        setData(size_bytes, SizeRole);
    }

    void setData(const QVariant& value, int role) override {
        // By specializing setData for SizeRole, we can ensure that the numerical and string
        // representations of the data are always accurate and in the correct format.
        if (role == SizeRole) {
            qulonglong size_bytes = value.toULongLong();
            GameListItem::setData(QtCommon::ReadableByteSize(size_bytes), Qt::DisplayRole);
            GameListItem::setData(value, SizeRole);
        } else {
            GameListItem::setData(value, role);
        }
    }

    int type() const override {
        return static_cast<int>(GameListItemType::Game);
    }

    /**
     * This operator is, in practice, only used by the TreeView sorting systems.
     * Override it so that it will correctly sort by numerical value instead of by string
     * representation.
     */
    bool operator<(const QStandardItem& other) const override {
        return data(SizeRole).toULongLong() < other.data(SizeRole).toULongLong();
    }
};

/**
 * GameListItem for Play Time values.
 * This object stores the play time of a game in seconds, and its readable
 * representation in minutes/hours
 */
class GameListItemPlayTime : public GameListItem {
public:
    static constexpr int PlayTimeRole = SortRole;

    GameListItemPlayTime() = default;
    explicit GameListItemPlayTime(const qulonglong time_seconds) {
        setData(time_seconds, PlayTimeRole);
    }

    void setData(const QVariant& value, int role) override {
        qulonglong time_seconds = value.toULongLong();
        GameListItem::setData(
            QString::fromStdString(PlayTime::PlayTimeManager::GetReadablePlayTime(time_seconds)),
            Qt::DisplayRole);
        GameListItem::setData(value, PlayTimeRole);
    }

    bool operator<(const QStandardItem& other) const override {
        return data(PlayTimeRole).toULongLong() < other.data(PlayTimeRole).toULongLong();
    }
};

class GameListDir : public GameListItem {
public:
    static constexpr int GameDirRole = Qt::UserRole + 2;

    explicit GameListDir(const UISettings::GameDir& directory, qsizetype directory_index,
                         bool folder_exists,
                         GameListItemType dir_type_ = GameListItemType::CustomDir)
        : dir_type{dir_type_} {
        setData(type(), TypeRole);
        setData(QVariant(directory_index), GameDirRole);

        const char* icon_name = nullptr;

        switch (dir_type) {
        case GameListItemType::SdmcDir:
            icon_name = "sd_card";
            setData(QObject::tr("Installed SD Titles"), Qt::DisplayRole);
            break;
        case GameListItemType::UserNandDir:
            icon_name = "chip";
            setData(QObject::tr("Installed NAND Titles"), Qt::DisplayRole);
            break;
        case GameListItemType::SysNandDir:
            icon_name = "chip";
            setData(QObject::tr("System Titles"), Qt::DisplayRole);
            break;
        case GameListItemType::CustomDir: {
            const QString path = QString::fromStdString(directory.path);
            icon_name = folder_exists ? "folder" : "bad_folder";
            setData(path, Qt::DisplayRole);
            break;
        }
        default:
            break;
        }

        if (icon_name != nullptr)
            setData(ThemeIcon(icon_name), Qt::DecorationRole);
    }

    int type() const override {
        return static_cast<int>(dir_type);
    }

    /**
     * Override to prevent automatic sorting between folders and the addDir button.
     */
    bool operator<(const QStandardItem& other) const override {
        return false;
    }

private:
    GameListItemType dir_type;
};

class GameListAddDir : public GameListItem {
public:
    explicit GameListAddDir() {
        setData(type(), TypeRole);

        setData(ThemeIcon("list-add"), Qt::DecorationRole);
        setData(QObject::tr("Add New Game Directory"), Qt::DisplayRole);
    }

    int type() const override {
        return static_cast<int>(GameListItemType::AddDir);
    }

    bool operator<(const QStandardItem& other) const override {
        return false;
    }
};

class GameListFavorites : public GameListItem {
public:
    explicit GameListFavorites() {
        setData(type(), TypeRole);

        setData(ThemeIcon("star"), Qt::DecorationRole);
        setData(QObject::tr("Favorites"), Qt::DisplayRole);
    }

    int type() const override {
        return static_cast<int>(GameListItemType::Favorites);
    }

    bool operator<(const QStandardItem& other) const override {
        return false;
    }
};
