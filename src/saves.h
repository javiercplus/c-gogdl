#pragma once
#include "auth.h"

#include <QString>

struct SaveOptions
{
	QString gameId;
	QString platform = "windows";
	QString path;         // local save directory (save-sync)
	QString dirname;      // cloud dir name (defaults to the game's clientId)
	QString timestamp;    // last-sync unix timestamp (save-sync)
	QString preferAction; // "", "forceupload", "forcedownload", "upload", "download"
};

// Synchronizes a local save directory with GOG cloud saves.
bool saveSync(const SaveOptions &opts, Auth &auth, QString *error = nullptr);

// Deletes all cloud saves for the game.
bool saveClear(const SaveOptions &opts, Auth &auth, QString *error = nullptr);
