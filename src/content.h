#pragma once
#include "auth.h"

#include <QJsonObject>
#include <QString>
#include <QStringList>

struct InfoOptions
{
	QString gameId;
	QString platform = "windows";
	QString language = "en-US";
	QString branch;
	QString build;
	QString password;
	QString dlcsList;
	bool dlcs = false;
	bool dlcOnly = false;
};

struct DownloadOptions : InfoOptions
{
	QString path;
	QString support;
	int workers = 4;
};

QString defaultConfigDir();

// Builds the same JSON shape as `gogdl info`.
bool getInfo(const InfoOptions &opts, Auth &auth, QJsonObject *out, QString *error = nullptr);

// Downloads/updates a game using the GOG content system v2.
bool downloadGame(const DownloadOptions &opts, Auth &auth, QString *error = nullptr);
