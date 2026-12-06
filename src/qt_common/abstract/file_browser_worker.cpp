// SPDX-FileCopyrightText: Copyright 2026 Lichii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cstdio>
#include <utility>

#include <QBuffer>
#include <QCoreApplication>
#include <QDirIterator>
#include <QFileInfo>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include "qt_common/abstract/file_browser_worker.h"

namespace QtCommon {
namespace {
void WriteMessage(const QJsonObject& object) {
    auto bytes = QJsonDocument(object).toJson(QJsonDocument::Compact);
    bytes.append('\n');
    std::fwrite(bytes.constData(), 1, bytes.size(), stdout);
    std::fflush(stdout);
}

int Scan(const QStringList& args) {
    QString path = args.value(3);
    QString name;
    if (args.value(4) == QStringLiteral("initial")) {
        if (!QFileInfo(path).isDir() && args.value(5) != QStringLiteral("folder")) {
            name = QFileInfo(path).fileName();
        }
        while (!QFileInfo(path).isDir()) {
            const auto parent = QFileInfo(path).path();
            if (parent == path || parent.isEmpty()) {
                path = QDir::homePath();
                break;
            }
            path = parent;
        }
    }
    const QFileInfo directory(path);
    if (!directory.isDir() || !directory.isReadable()) {
        WriteMessage({{QStringLiteral("error"), true}});
        return 1;
    }
    WriteMessage({{QStringLiteral("directory"), QDir::cleanPath(directory.absoluteFilePath())},
                  {QStringLiteral("name"), name}});
    QDir::Filters kinds = QDir::Dirs | QDir::NoDotAndDotDot;
    if (args.value(5) != QStringLiteral("folder")) {
        kinds |= QDir::Files;
    }
    QDirIterator entries(path, args.mid(6), kinds | QDir::AllDirs);
    QJsonArray batch;
    int next_batch = 32;
    while (entries.hasNext()) {
        entries.next();
        const auto info = entries.fileInfo();
        batch.append(QJsonArray{info.fileName(), info.isDir()});
        if (batch.size() == next_batch) {
            WriteMessage({{QStringLiteral("rows"), std::exchange(batch, QJsonArray{})}});
            next_batch = 128;
        }
    }
    if (!batch.isEmpty()) {
        WriteMessage({{QStringLiteral("rows"), batch}});
    }
    return 0;
}

void Inspect(QString name, const QString& extension) {
    QFileInfo candidate(name);
    if (!extension.isEmpty() && !candidate.isDir()) {
        name += extension;
        candidate.setFile(name);
    }
    WriteMessage({{QStringLiteral("directory"), candidate.isDir()},
                  {QStringLiteral("file"), candidate.isFile()},
                  {QStringLiteral("exists"), candidate.exists()},
                  {QStringLiteral("parent"), QFileInfo(candidate.absolutePath()).isDir()},
                  {QStringLiteral("path"), name}});
}

void Preview(const QString& path) {
    constexpr QSize bounds(400, 400);
    QImageReader reader(path);
    reader.setAutoTransform(true);
    const auto size = reader.size();
    if (size.width() > bounds.width() || size.height() > bounds.height()) {
        reader.setScaledSize(size.scaled(bounds, Qt::KeepAspectRatio).expandedTo(QSize(1, 1)));
    }
    const auto image = reader.read();
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    if (!image.isNull() && image.save(&buffer, "PNG")) {
        WriteMessage({{QStringLiteral("preview"), QString::fromLatin1(bytes.toBase64())}});
    }
}

} // namespace

int RunFileBrowserWorker(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    const auto args = QCoreApplication::arguments();
    if (args.value(2) == QStringLiteral("scan")) {
        return Scan(args);
    }
    if (args.value(2) == QStringLiteral("inspect")) {
        Inspect(args.value(3), args.value(4));
        return 0;
    }
    if (args.value(2) == QStringLiteral("preview")) {
        Preview(args.value(3));
        return 0;
    }
    return 1;
}


} // namespace QtCommon

#ifdef LICHII_STANDALONE_FILE_WORKER
int main(int argc, char* argv[]) {
    return QtCommon::RunFileBrowserWorker(argc, argv);
}
#endif
