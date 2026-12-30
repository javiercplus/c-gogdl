#include "sync.h"

#include <QHash>
#include <QSet>

namespace
{
const QString kNoSyncMarker = "aadd86936a80ee8a369579c3926f1b3c";

// Prefer-action -> forced action (overrides the classified result).
const QHash<QString, SyncAction> &forceTable()
{
	static const QHash<QString, SyncAction> t{
		{"forceupload", SyncAction::Upload},
		{"forcedownload", SyncAction::Download},
	};
	return t;
}

// Prefer-action -> the classified action it refuses against (data is newer elsewhere).
const QHash<QString, SyncAction> &refuseTable()
{
	static const QHash<QString, SyncAction> t{
		{"upload", SyncAction::Download},
		{"download", SyncAction::Upload},
	};
	return t;
}
} // namespace

bool isNoSyncMarker(const QString &md5)
{
	return md5 == kNoSyncMarker;
}

Classification classify(const QList<SyncFile> &local, const QList<SyncFile> &cloud, double lastSync)
{
	QSet<QString> localPaths, cloudPaths;
	for (const auto &f : local) localPaths.insert(f.path);
	for (const auto &f : cloud) cloudPaths.insert(f.path);

	QList<SyncFile> updatedLocal, updatedCloud, notLocal, notRemote;
	for (const auto &f : local)
	{
		if (!cloudPaths.contains(f.path)) notRemote << f;
		if (f.updateTs > lastSync) updatedLocal << f;
	}
	for (const auto &f : cloud)
	{
		if (isNoSyncMarker(f.md5)) continue;
		if (!localPaths.contains(f.path)) notLocal << f;
		if (f.updateTs > lastSync) updatedCloud << f;
	}

	Classification c;
	if (updatedLocal.isEmpty() && !updatedCloud.isEmpty()) c.action = SyncAction::Download;
	else if (!updatedLocal.isEmpty() && updatedCloud.isEmpty()) c.action = SyncAction::Upload;
	else if (updatedLocal.isEmpty() && updatedCloud.isEmpty()) c.action = SyncAction::None;
	else c.action = SyncAction::Conflict;

	switch (c.action)
	{
	case SyncAction::Upload:
		c.upload = updatedLocal;
		c.deleteCloud = notLocal;
		break;
	case SyncAction::Download:
		c.download = updatedCloud;
		c.deleteLocal = notRemote;
		break;
	default:
		break;
	}
	return c;
}

bool applyPrefer(const QString &prefer, const QList<SyncFile> &allLocal,
	const QList<SyncFile> &downloadableCloud, Classification &c, QString *error)
{
	if (prefer.isEmpty()) return true;

	const auto force = forceTable().constFind(prefer);
	if (force != forceTable().constEnd())
	{
		if (*force == SyncAction::Upload)
		{
			c.action = SyncAction::Upload;
			c.upload = allLocal;
			c.download.clear();
			c.deleteCloud.clear();
			c.deleteLocal.clear();
		}
		else
		{
			c.action = SyncAction::Download;
			c.download = downloadableCloud;
			c.upload.clear();
			c.deleteCloud.clear();
			c.deleteLocal.clear();
		}
		return true;
	}

	const auto refuse = refuseTable().constFind(prefer);
	if (refuse != refuseTable().constEnd() && c.action == *refuse)
	{
		if (error) *error = prefer == "upload"
			? QStringLiteral("Refused to upload: newer files in the cloud")
			: QStringLiteral("Refused to download: newer files locally");
		return false;
	}
	return true;
}
