#include "sync.h"

#include <cstdio>

static int failures = 0;

static void check(bool cond, const char *what)
{
	if (!cond)
	{
		std::printf("FAIL: %s\n", what);
		++failures;
	}
}

static const char *actionName(SyncAction a)
{
	switch (a)
	{
	case SyncAction::Upload: return "Upload";
	case SyncAction::Download: return "Download";
	case SyncAction::Conflict: return "Conflict";
	case SyncAction::None: return "None";
	}
	return "?";
}

static SyncFile f(const char *path, const char *md5, double ts)
{
	SyncFile x;
	x.path = QString::fromLatin1(path);
	x.md5 = QString::fromLatin1(md5);
	x.updateTs = ts;
	return x;
}

static const char kMarker[] = "aadd86936a80ee8a369579c3926f1b3c";

int main()
{
	// isNoSyncMarker
	check(isNoSyncMarker(QString::fromLatin1(kMarker)), "isNoSyncMarker true");
	check(!isNoSyncMarker(QString::fromLatin1("deadbeef")), "isNoSyncMarker false");

	// 1. Upload: local newer, nothing changed remotely.
	{
		Classification c = classify({f("a", "m1", 100)}, {}, 0);
		check(c.action == SyncAction::Upload, "case1 action Upload");
		check(c.upload.size() == 1 && c.upload[0].path == "a", "case1 upload a");
		check(c.download.isEmpty() && c.deleteCloud.isEmpty() && c.deleteLocal.isEmpty(), "case1 no other lists");
	}

	// 2. Download: only cloud has newer data.
	{
		Classification c = classify({}, {f("a", "m1", 100)}, 0);
		check(c.action == SyncAction::Download, "case2 action Download");
		check(c.download.size() == 1 && c.download[0].path == "a", "case2 download a");
	}

	// 3. None: both sides in sync, nothing newer than lastSync.
	{
		Classification c = classify({f("a", "m1", 100)}, {f("a", "m1", 100)}, 200);
		check(c.action == SyncAction::None, "case3 action None");
	}

	// 4. Conflict: both sides updated the same path.
	{
		Classification c = classify({f("a", "m1", 100)}, {f("a", "m2", 100)}, 0);
		check(c.action == SyncAction::Conflict, "case4 action Conflict");
	}

	// 5. No-sync marker is ignored (not downloaded).
	{
		Classification c = classify({}, {f("a", kMarker, 100)}, 0);
		check(c.action == SyncAction::None, "case5 marker ignored");
		check(c.download.isEmpty(), "case5 no download");
	}

	// 6. Local wins: new local file + stale cloud-only file -> Upload + delete in cloud.
	{
		Classification c = classify({f("new", "m1", 2000)}, {f("old", "m0", 500)}, 1000);
		check(c.action == SyncAction::Upload, "case6 action Upload");
		check(c.upload.size() == 1 && c.upload[0].path == "new", "case6 upload new");
		check(c.deleteCloud.size() == 1 && c.deleteCloud[0].path == "old", "case6 delete old from cloud");
	}

	// 7. Cloud wins: newer cloud file + stale local-only file -> Download + delete locally.
	{
		Classification c = classify({f("old", "m0", 500)}, {f("new", "m1", 2000)}, 1000);
		check(c.action == SyncAction::Download, "case7 action Download");
		check(c.download.size() == 1 && c.download[0].path == "new", "case7 download new");
		check(c.deleteLocal.size() == 1 && c.deleteLocal[0].path == "old", "case7 delete old locally");
	}

	// applyPrefer: forceupload overrides a Download classification.
	{
		Classification c = classify({}, {f("a", "m1", 100)}, 0); // Download
		QString err;
		QList<SyncFile> allLocal{f("x", "m", 999)};
		bool ok = applyPrefer(QString::fromLatin1("forceupload"), allLocal, {}, c, &err);
		check(ok, "forceupload ok");
		check(c.action == SyncAction::Upload, "forceupload action Upload");
		check(c.upload.size() == 1 && c.upload[0].path == "x", "forceupload uploads all local");
	}

	// applyPrefer: forcedownload overrides an Upload classification.
	{
		Classification c = classify({f("a", "m1", 100)}, {}, 0); // Upload
		QString err;
		QList<SyncFile> cloud{f("y", "m", 999)};
		bool ok = applyPrefer(QString::fromLatin1("forcedownload"), {}, cloud, c, &err);
		check(ok, "forcedownload ok");
		check(c.action == SyncAction::Download, "forcedownload action Download");
		check(c.download.size() == 1 && c.download[0].path == "y", "forcedownload downloads cloud");
	}

	// applyPrefer: "upload" refuses when the classified action would download (newer cloud).
	{
		Classification c = classify({}, {f("a", "m1", 100)}, 0); // Download
		QString err;
		bool ok = applyPrefer(QString::fromLatin1("upload"), {}, {}, c, &err);
		check(!ok, "prefer upload refuses on Download");
		check(!err.isEmpty(), "prefer upload sets error");
	}

	// applyPrefer: "download" refuses when the classified action would upload (newer local).
	{
		Classification c = classify({f("a", "m1", 100)}, {}, 0); // Upload
		QString err;
		bool ok = applyPrefer(QString::fromLatin1("download"), {}, {}, c, &err);
		check(!ok, "prefer download refuses on Upload");
	}

	// applyPrefer: "upload" is accepted when the action is already Upload.
	{
		Classification c = classify({f("a", "m1", 100)}, {}, 0); // Upload
		QString err;
		bool ok = applyPrefer(QString::fromLatin1("upload"), {}, {}, c, &err);
		check(ok, "prefer upload accepted on Upload");
	}

	if (failures == 0)
	{
		std::printf("sync classifier tests passed\n");
		return 0;
	}
	std::printf("%d sync test(s) failed\n", failures);
	return 1;
}
