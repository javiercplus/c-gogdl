#pragma once
#include "auth.h"
#include "content.h"

// GOG native Linux installers (offline installer download).
bool linuxInfo(const InfoOptions &opts, Auth &auth, QJsonObject *out, QString *error = nullptr);
bool linuxDownload(const DownloadOptions &opts, Auth &auth, QString *error = nullptr);
