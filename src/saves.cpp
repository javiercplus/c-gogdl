#include "saves.h"
#include "content.h"
#include "gzip.h"
#include "http.h"
#include "sync.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QTimeZone>
#include <QUrl>

#include <cstdio>

namespace
{
const QString kCloudStorage = "https://cloudstorage.gog.com";
const QString kUserAgent = "GOGGalaxyCommunicationService/2.0.13.27 (Windows_32bit) installation_source/gog";

bool fail(QString *error, const QString &message)
{
	if (error) *error = message;
	return false;
}

QString httpError(const HttpResponse &r, const QString &what)
{
	return r.status ? QStringLiteral("%1 (HTTP %2)").arg(what).arg(r.status)
		: QStringLiteral("%1: %2").arg(what, r.error);
}

QString md5Hex(const QByteArray &data)
{
	return QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Md5).toHex());
}

// Percent-encodes a path but keeps '/' as a separator (matches Python's quote()).
QString encodePath(const QString &path)
{
	return QString::fromLatin1(QUrl::toPercentEncoding(path, "/"));
}

QString isoTs(double unixSeconds)
{
	return QDateTime::fromSecsSinceEpoch(qint64(unixSeconds), QTimeZone::UTC).toString(Qt::ISODate);
}

double parseIso(const QString &s)
{
	const QDateTime withMs = QDateTime::fromString(s, Qt::ISODateWithMs);
	if (withMs.isValid()) return double(withMs.toSecsSinceEpoch());
	const QDateTime plain = QDateTime::fromString(s, Qt::ISODate);
	return plain.isValid() ? double(plain.toSecsSinceEpoch()) : 0.0;
}

QString gzipMd5(const QByteArray &plain)
{
	return md5Hex(gzipCompress(plain, nullptr));
}

QStringList collectFiles(const QString &root)
{
	QStringList out;
	const auto entries = QDir(root).entryInfoList(
		QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden);
	for (const QFileInfo &fi : entries)
	{
		if (fi.isDir()) out << collectFiles(fi.absoluteFilePath());
		else out << fi.absoluteFilePath();
	}
	return out;
}

QList<SyncFile> localFiles(const QString &syncPath)
{
	QList<SyncFile> out;
	for (const QString &abs : collectFiles(syncPath))
	{
		SyncFile f;
		f.absolutePath = abs;
		f.path = QDir(syncPath).relativeFilePath(abs);
		f.path.replace('\\', '/');
		QByteArray plain;
		QFile file(abs);
		if (file.open(QIODevice::ReadOnly)) plain = file.readAll();
		f.md5 = gzipMd5(plain);
		f.updateTs = double(QFileInfo(abs).lastModified().toSecsSinceEpoch());
		out << f;
	}
	return out;
}

// Cloud storage session (scoped token + routing info).
struct CloudCtx
{
	QString token, clientId, userId, dirname;

	QString base() const { return kCloudStorage + "/v1/" + userId + "/" + clientId; }
	QString fileUrl(const QString &relPath) const
	{
		return base() + "/" + dirname + "/" + encodePath(relPath);
	}
	QMap<QString, QString> headers() const
	{
		return {
			{"Authorization", "Bearer " + token},
			{"User-Agent", kUserAgent},
			{"X-Object-Meta-User-Agent", kUserAgent},
		};
	}
};

bool listCloud(const CloudCtx &c, const QString &syncPath, QList<SyncFile> *out, QString *error)
{
	QMap<QString, QString> h = c.headers();
	h["Accept"] = "application/json";
	const HttpResponse r = httpRequest(HttpMethod::Get, QUrl(c.base()), h);
	if (r.status == 404) return true; // no saves yet
	if (!r.ok()) return fail(error, httpError(r, "Could not list cloud saves"));

	const QString prefix = c.dirname + "/";
	const QJsonArray arr = QJsonDocument::fromJson(r.body).array();
	for (const auto &v : arr)
	{
		const QJsonObject o = v.toObject();
		const QString name = o["name"].toString();
		if (!name.startsWith(prefix)) continue;
		SyncFile f;
		f.path = name.mid(prefix.size());
		f.absolutePath = QDir(syncPath).filePath(f.path);
		f.md5 = o["hash"].toString();
		f.updateTs = parseIso(o["last_modified"].toString());
		out->append(f);
	}
	return true;
}

void printSaveProgress(const char *action, int done, int total, const QString &path)
{
	std::printf("%s (%d/%d): %s\n", action, done, total, path.toUtf8().constData());
	std::fflush(stdout);
}

void printSaveSummary(const char *msg)
{
	std::printf("%s\n", msg);
	std::fflush(stdout);
}

bool downloadCloud(const CloudCtx &c, const SyncFile &f, QString *error)
{
	const HttpResponse r = httpRequest(HttpMethod::Get, QUrl(c.fileUrl(f.path)), c.headers());
	if (!r.ok()) return fail(error, httpError(r, "Could not download " + f.path));

	// QNetworkAccessManager transparently decompresses "Content-Encoding: gzip", so
	// r.body is already the original (uncompressed) file content.
	const QByteArray &plain = r.body;
	QDir().mkpath(QFileInfo(f.absolutePath).absolutePath());
	QFile file(f.absolutePath);
	if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
	{
		return fail(error, "Could not write " + f.absolutePath);
	}
	if (file.write(plain) != plain.size()) return fail(error, "Could not write " + f.absolutePath);

	const double ts = parseIso(r.headers.value("x-object-meta-locallastmodified"));
	if (ts > 0)
	{
		file.setFileTime(QDateTime::fromSecsSinceEpoch(qint64(ts), QTimeZone::UTC),
			QFileDevice::FileModificationTime);
	}
	return true;
}

bool uploadCloud(const CloudCtx &c, const SyncFile &f, QString *error)
{
	QFile file(f.absolutePath);
	if (!file.open(QIODevice::ReadOnly)) return fail(error, "Could not read " + f.absolutePath);
	const QByteArray plain = file.readAll();
	const QByteArray gz = gzipCompress(plain, error);
	if (gz.isEmpty()) return false;

	QMap<QString, QString> h = c.headers();
	h["Content-Encoding"] = "gzip";
	h["Content-Type"] = "application/octet-stream";
	h["Etag"] = md5Hex(gz);
	h["X-Object-Meta-LocalLastModified"] = isoTs(f.updateTs);

	const HttpResponse r = httpRequest(HttpMethod::Put, QUrl(c.fileUrl(f.path)), h, gz);
	if (!r.ok()) return fail(error, httpError(r, "Could not upload " + f.path));
	return true;
}

bool deleteCloud(const CloudCtx &c, const SyncFile &f, QString *error)
{
	const HttpResponse r = httpRequest(HttpMethod::Delete, QUrl(c.fileUrl(f.path)), c.headers());
	if (!r.ok() && r.status != 404) return fail(error, httpError(r, "Could not delete " + f.path));
	return true;
}

bool commitCloud(const CloudCtx &c, QString *error)
{
	const HttpResponse r = httpRequest(HttpMethod::Post, QUrl(c.base()), c.headers());
	if (!r.ok()) return fail(error, httpError(r, "Could not commit cloud saves"));
	return true;
}
} // namespace

bool saveSync(const SaveOptions &opts, Auth &auth, QString *error)
{
	if (error) error->clear();
	if (opts.gameId.isEmpty()) return fail(error, QStringLiteral("save-sync: missing game id"));
	if (opts.path.isEmpty()) return fail(error, QStringLiteral("save-sync: missing --path"));

	CloudCredentials creds;
	if (!resolveCloudCredentials(opts.gameId, opts.platform, auth, &creds, error)) return false;

	CloudCtx c;
	c.token = creds.token;
	c.clientId = creds.clientId;
	c.userId = creds.userId;
	c.dirname = opts.dirname.isEmpty() ? creds.clientId : opts.dirname;

	QDir().mkpath(opts.path);
	const QList<SyncFile> local = localFiles(opts.path);
	QList<SyncFile> cloud;
	if (!listCloud(c, opts.path, &cloud, error)) return false;

	QList<SyncFile> downloadable;
	for (const auto &f : cloud)
	{
		if (!isNoSyncMarker(f.md5)) downloadable << f;
	}

	// Fast paths: one side is empty.
	if (!local.isEmpty() && cloud.isEmpty())
	{
		for (int i = 0; i < local.size(); ++i)
		{
			printSaveProgress("Uploading", i + 1, int(local.size()), local.at(i).path);
			if (!uploadCloud(c, local.at(i), error)) return false;
		}
		if (!commitCloud(c, error)) return false;
		std::printf("Uploaded %d file(s).\n", int(local.size()));
		std::fflush(stdout);
		return true;
	}
	if (local.isEmpty() && !cloud.isEmpty())
	{
		for (int i = 0; i < downloadable.size(); ++i)
		{
			printSaveProgress("Downloading", i + 1, int(downloadable.size()), downloadable.at(i).path);
			if (!downloadCloud(c, downloadable.at(i), error)) return false;
		}
		if (!commitCloud(c, error)) return false;
		std::printf("Downloaded %d file(s).\n", int(downloadable.size()));
		std::fflush(stdout);
		return true;
	}

	Classification cl = classify(local, cloud, opts.timestamp.toDouble());
	if (!applyPrefer(opts.preferAction, local, downloadable, cl, error)) return false;

	switch (cl.action)
	{
	case SyncAction::Upload:
		for (int i = 0; i < cl.upload.size(); ++i)
		{
			printSaveProgress("Uploading", i + 1, int(cl.upload.size()), cl.upload.at(i).path);
			if (!uploadCloud(c, cl.upload.at(i), error)) return false;
		}
		for (const auto &f : cl.deleteCloud) if (!deleteCloud(c, f, error)) return false;
		std::printf("Uploaded %d file(s).\n", int(cl.upload.size()));
		std::fflush(stdout);
		break;
	case SyncAction::Download:
		for (int i = 0; i < cl.download.size(); ++i)
		{
			printSaveProgress("Downloading", i + 1, int(cl.download.size()), cl.download.at(i).path);
			if (!downloadCloud(c, cl.download.at(i), error)) return false;
		}
		for (const auto &f : cl.deleteLocal) QFile::remove(f.absolutePath);
		std::printf("Downloaded %d file(s).\n", int(cl.download.size()));
		std::fflush(stdout);
		break;
	case SyncAction::Conflict:
		return fail(error, QStringLiteral("Files in conflict: use --prefer forceupload or forcedownload"));
	case SyncAction::None:
		printSaveSummary("Already up to date (nothing to upload or download).");
		return true;
	}
	return commitCloud(c, error);
}

bool saveClear(const SaveOptions &opts, Auth &auth, QString *error)
{
	if (error) error->clear();
	if (opts.gameId.isEmpty()) return fail(error, QStringLiteral("save-clear: missing game id"));

	CloudCredentials creds;
	if (!resolveCloudCredentials(opts.gameId, opts.platform, auth, &creds, error)) return false;

	CloudCtx c;
	c.token = creds.token;
	c.clientId = creds.clientId;
	c.userId = creds.userId;
	c.dirname = opts.dirname.isEmpty() ? creds.clientId : opts.dirname;

	QList<SyncFile> cloud;
	if (!listCloud(c, opts.path, &cloud, error)) return false;
	for (const auto &f : cloud)
	{
		if (!deleteCloud(c, f, error)) return false;
	}
	return commitCloud(c, error);
}
