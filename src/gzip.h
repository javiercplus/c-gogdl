#pragma once
#include <QByteArray>
#include <QString>

// gzip (RFC 1952) compression, level 6, mtime=0 (deterministic; matches GOG Galaxy).
QByteArray gzipCompress(const QByteArray &data, QString *error = nullptr);

// gzip decompression; returns false on invalid input.
bool gzipDecompress(const QByteArray &data, QByteArray &output, QString *error = nullptr);
