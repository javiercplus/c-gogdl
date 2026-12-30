#pragma once
#include "auth.h"
#include "content.h"

// GOG content system v1 (legacy depots) — offset-based, no per-chunk compression.
bool v1Info(const InfoOptions &opts, Auth &auth, QJsonObject *out, QString *error = nullptr);
bool v1Download(const DownloadOptions &opts, Auth &auth, QString *error = nullptr);
