#pragma once
#include <QJsonObject>
#include <QString>

// Reads a locally installed game (goggame-*.info / gameinfo) and returns the same
// JSON shape as `gogdl import`.
bool importInfo(const QString &path, QJsonObject *out, QString *error = nullptr);
