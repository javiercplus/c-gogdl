#pragma once
#include "auth.h"

#include <QStringList>

struct DependencyOptions
{
	QStringList ids; // dependency ids to download
	QString path;    // destination directory
	int workers = 4;
};

// Downloads GOG redistributables / dependencies (e.g. DirectX, VC++ runtimes).
bool downloadDependencies(const DependencyOptions &opts, Auth &auth, QString *error = nullptr);

// Downloads only in-game dependencies (e.g. DOSBox, ScummVM) into `installRoot`,
// skipping shared `__redist` packages.
bool downloadGameDependencies(const QStringList &ids, const QString &installRoot,
	const QString &token, int workers = 4, QString *error = nullptr);
