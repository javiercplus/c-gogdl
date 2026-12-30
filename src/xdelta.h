#pragma once
#include <QByteArray>
#include <QString>

// Applies a VCDIFF (xdelta3) patch in memory: source + patch -> target.
// This is a self-contained decoder (RFC 3284 / xdelta3 wire format), so no
// external xdelta3 library is required.
bool applyVcdiffPatch(const QByteArray &source, const QByteArray &patch,
	QByteArray &target, QString *error = nullptr);
