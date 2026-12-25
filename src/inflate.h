#pragma once
#include <QByteArray>
#include <QString>

// Raw DEFLATE.
bool inflateRaw(const QByteArray &input, QByteArray &output, QString *error = nullptr);

// zlib stream (RFC 1950): skips the 2-byte header and decodes raw DEFLATE.
bool inflateZlib(const QByteArray &input, QByteArray &output, QString *error = nullptr);
