#pragma once
#include <QList>
#include <QString>

enum class SyncAction { Upload, Download, Conflict, None };

// A single save file (local or cloud). `absolutePath` is only used for file I/O by
// the caller and is ignored by the classifier.
struct SyncFile
{
	QString path;        // '/'-separated path relative to the sync dir
	QString absolutePath;
	QString md5;         // md5 of the gzip content (matches the cloud "hash")
	double updateTs = 0; // unix seconds
};

struct Classification
{
	SyncAction action = SyncAction::None;
	QList<SyncFile> upload;      // local files to upload
	QList<SyncFile> download;    // cloud files to download
	QList<SyncFile> deleteCloud; // cloud-only files to remove
	QList<SyncFile> deleteLocal; // local-only files to remove
};

// The magic "hash" that marks a cloud file as "do not sync".
bool isNoSyncMarker(const QString &md5);

// Classifies local vs. cloud save files using a three-way merge against the
// last-sync timestamp (files newer than it are "updated" on their side).
Classification classify(const QList<SyncFile> &local, const QList<SyncFile> &cloud,
	double lastSync);

// Applies a preferred action ("forceupload", "forcedownload", "upload", "download").
// Returns false (with an error) when the preferred action would overwrite newer data.
bool applyPrefer(const QString &prefer, const QList<SyncFile> &allLocal,
	const QList<SyncFile> &downloadableCloud, Classification &c, QString *error);
