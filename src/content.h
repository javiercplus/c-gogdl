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
	bool verify = false; // re-check files on disk and re-download corrupt/missing ones
};

QString defaultConfigDir();

struct CloudCredentials
{
	QString token; // scoped access token for cloud storage
	QString clientId;
	QString clientSecret;
	QString userId;
};

// Resolves the game's cloud-save credentials (scoped token + user id) from its
// build metadata, reusing the download/info fetch path.
bool resolveCloudCredentials(const QString &gameId, const QString &platform, Auth &auth,
	CloudCredentials *out, QString *error = nullptr);

// Builds the same JSON shape as `gogdl info`.
bool getInfo(const InfoOptions &opts, Auth &auth, QJsonObject *out, QString *error = nullptr);

// Downloads/updates a game using the GOG content system v2.
bool downloadGame(const DownloadOptions &opts, Auth &auth, QString *error = nullptr);
