#include "dependencies.h"
#include "http.h"
#include "inflate.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>

namespace
{
const QString kContentSystem = "https://content-system.gog.com";
const QString kCdn = "https://gog-cdn.gcdn.co";
const QString kRepoUrl = kContentSystem + "/dependencies/repository?generation=2";

bool fail(QString *error, const QString &message)
{
	if (error) *error = message;
	return false;
}

QString md5Hex(const QByteArray &data)
{
	return QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Md5).toHex());
}

QString galaxyPath(const QString &md5)
{
	if (md5.contains('/') || md5.size() < 4) return md5;
	return md5.mid(0, 2) + "/" + md5.mid(2, 2) + "/" + md5;
}

QMap<QString, QString> apiHeaders(const QString &token)
{
	QMap<QString, QString> h{{"Accept", "application/json"}};
	if (!token.isEmpty()) h["Authorization"] = "Bearer " + token;
	return h;
}

QString httpError(const HttpResponse &r, const QString &what)
{
	return r.status ? QStringLiteral("%1 (HTTP %2)").arg(what).arg(r.status)
		: QStringLiteral("%1: %2").arg(what, r.error);
}

QJsonObject parseJson(const QByteArray &data, bool *ok = nullptr)
{
	QJsonParseError err;
	const QJsonDocument doc = QJsonDocument::fromJson(data, &err);
	if (ok) *ok = err.error == QJsonParseError::NoError && doc.isObject();
	return doc.object();
}

QJsonObject parseZlibJson(const QByteArray &data, bool *ok = nullptr)
{
	QByteArray out;
	return inflateZlib(data, out) ? parseJson(out, ok) : QJsonObject();
}

QString jsonValueToString(const QJsonValue &v)
{
	if (v.isString()) return v.toString();
	if (v.isBool()) return v.toBool() ? "true" : "false";
	if (!v.isDouble()) return {};
	const double d = v.toDouble();
	return d == double(qint64(d)) ? QString::number(qint64(d)) : QString::number(d, 'g', 15);
}

struct Chunk { QString compressedMd5, md5; qint64 size = 0, compressedSize = 0; };

struct DepFile
{
	QString path;
	QString md5;
	QStringList flags;
	QList<Chunk> chunks;
	bool executable() const { return flags.contains("executable"); }
};

// Parses a v2 depot manifest into its DepotFile entries and directory entries.
void parseDepotFiles(const QJsonObject &manifest, QList<DepFile> &out, QStringList &dirs)
{
	for (const auto &v : manifest["depot"].toObject()["items"].toArray())
	{
		const QJsonObject item = v.toObject();
		QString path = item["path"].toString();
		path.replace('\\', '/');
		while (path.startsWith('/')) path.remove(0, 1);

		const QString type = item["type"].toString();
		if (type == "DepotDirectory")
		{
			if (!path.isEmpty()) dirs << path;
			continue;
		}
		if (type != "DepotFile") continue;

		DepFile f;
		f.path = path;
		f.md5 = item["md5"].toString();
		for (const auto &flag : item["flags"].toArray()) f.flags << flag.toString();
		for (const auto &c : item["chunks"].toArray())
		{
			const QJsonObject co = c.toObject();
			const QString md5 = co["md5"].toString();
			const QString compressedMd5 = co["compressedMd5"].toString();
			f.chunks << Chunk{
				compressedMd5.isEmpty() ? md5 : compressedMd5,
				md5,
				co["size"].toVariant().toLongLong(),
				co["compressedSize"].toVariant().toLongLong(),
			};
		}
		out << f;
	}
}

bool fetchRepo(const QString &token, QJsonObject *out, QString *error)
{
	const HttpResponse r = httpGet(QUrl(kRepoUrl), apiHeaders(token));
	if (!r.ok()) return fail(error, httpError(r, "Could not load dependencies repository"));
	bool ok = false;
	*out = parseJson(r.body, &ok);
	return ok ? true : fail(error, "Invalid dependencies repository response");
}

bool fetchRepositoryManifest(const QString &token, const QString &url, QJsonObject *out, QString *error)
{
	const HttpResponse r = httpGet(QUrl(url), apiHeaders(token));
	if (!r.ok()) return fail(error, httpError(r, "Could not load dependencies manifest"));
	bool ok = false;
	*out = parseZlibJson(r.body, &ok);
	return ok ? true : fail(error, "Invalid dependencies manifest response");
}

QString makeChunkUrl(const QJsonObject &endpoint, const QString &md5)
{
	QString url = endpoint["url_format"].toString();
	if (url.isEmpty()) url = endpoint["url"].toString();
	if (!url.contains("{path}"))
	{
		if (url.endsWith('/')) url.chop(1);
		return url + "/" + galaxyPath(md5);
	}
	QJsonObject params = endpoint["parameters"].toObject();
	QString basePath = params["path"].toString();
	if (basePath.endsWith('/')) basePath.chop(1);
	params["path"] = basePath + "/" + galaxyPath(md5);
	for (auto i = params.begin(); i != params.end(); ++i)
	{
		url.replace("{" + i.key() + "}", jsonValueToString(i.value()));
	}
	return url;
}

bool validChunk(const QByteArray &body, const Chunk &chunk, QByteArray &plain)
{
	if (!chunk.compressedMd5.isEmpty()
		&& md5Hex(body).compare(chunk.compressedMd5, Qt::CaseInsensitive) != 0)
	{
		return false;
	}
	if (!inflateZlib(body, plain)) return false;
	if (!chunk.md5.isEmpty()
		&& md5Hex(plain).compare(chunk.md5, Qt::CaseInsensitive) != 0)
	{
		return false;
	}
	return chunk.size <= 0 || plain.size() == chunk.size;
}

bool depFileMatchesDisk(const QString &full, const DepFile &entry)
{
	QFile file(full);
	if (!file.open(QIODevice::ReadOnly)) return false;

	if (!entry.md5.isEmpty())
	{
		return md5Hex(file.readAll()).compare(entry.md5, Qt::CaseInsensitive) == 0;
	}
	for (const auto &c : entry.chunks)
	{
		const QByteArray data = file.read(c.size);
		if (data.size() != c.size
			|| (!c.md5.isEmpty() && md5Hex(data).compare(c.md5, Qt::CaseInsensitive) != 0))
		{
			return false;
		}
	}
	return file.read(1).isEmpty();
}

bool fetchDependencyLink(const QString &token, QJsonArray *endpoints, QString *error)
{
	const QString url = kContentSystem + "/open_link?generation=2&_version=2&path=/dependencies/store/";
	const HttpResponse r = httpGet(QUrl(url), apiHeaders(token));
	if (!r.ok()) return fail(error, httpError(r, "Could not get dependency download links"));
	bool ok = false;
	*endpoints = parseJson(r.body, &ok)["urls"].toArray();
	return ok && !endpoints->isEmpty() ? true : fail(error, "No dependency download links returned");
}

bool downloadFile(QFile &file, const DepFile &entry, const QJsonArray &endpoints,
	const QString &token, int workers, QString *error)
{
	const int batch = qMax(1, workers);
	for (int start = 0; start < entry.chunks.size(); start += batch)
	{
		const int end = qMin(start + batch, int(entry.chunks.size()));
		QMap<int, QByteArray> data;
		QList<int> pending;
		for (int i = start; i < end; ++i) pending << i;

		for (int attempt = 0; attempt < 4 && !pending.isEmpty(); ++attempt)
		{
			QList<QUrl> urls;
			for (int idx : pending)
			{
				urls << QUrl(makeChunkUrl(endpoints.at(attempt % endpoints.size()).toObject(),
					entry.chunks.at(idx).compressedMd5));
			}
			const auto responses = httpGetBatch(urls, apiHeaders(token), qMin(workers, int(urls.size())), 60000);
			QList<int> retry;
			for (int n = 0; n < pending.size(); ++n)
			{
				const int idx = pending.at(n);
				QByteArray plain;
				if (responses[n].ok() && validChunk(responses[n].body, entry.chunks.at(idx), plain))
				{
					data[idx] = plain;
				}
				else
				{
					retry << idx;
				}
			}
			pending = retry;
		}
		if (!pending.isEmpty()) return fail(error, "Failed to download " + entry.path);

		for (int i = start; i < end; ++i)
		{
			if (file.write(data[i]) != data[i].size()) return fail(error, "Could not write " + entry.path);
		}
	}
	return true;
}

void makeExecutable(const QString &path)
{
#ifdef Q_OS_UNIX
	const QFileInfo info(path);
	if (!info.exists() || !info.isFile() || info.isExecutable()) return;
	QFile::setPermissions(path, info.permissions()
		| QFileDevice::ExeOwner | QFileDevice::ExeGroup | QFileDevice::ExeOther);
#endif
}

// Core downloader: resolves the dependency repository and downloads the matching
// redistributables into `path`. When `gameDepsOnly` is true, only redists that live
// inside the game directory (e.g. DOSBox) are downloaded; `__redist` (shared) ones
// are skipped.
bool downloadDependencyFiles(const QStringList &ids, const QString &path, const QString &token,
	int workers, bool gameDepsOnly, QString *error)
{
	if (ids.isEmpty()) return true;

	QJsonObject repo;
	if (!fetchRepo(token, &repo, error)) return false;
	const QString repoManifestUrl = repo["repository_manifest"].toString();
	if (repoManifestUrl.isEmpty()) return fail(error, "Repository has no manifest");

	QJsonObject repository;
	if (!fetchRepositoryManifest(token, repoManifestUrl, &repository, error)) return false;

	const QSet<QString> wanted(ids.cbegin(), ids.cend());

	QList<DepFile> files;
	QStringList dirs;
	for (const auto &v : repository["depots"].toArray())
	{
		const QJsonObject depot = v.toObject();
		if (!wanted.contains(depot["dependencyId"].toString())) continue;
		QString exePath = depot["executable"].toObject()["path"].toString();
		exePath.replace('\\', '/');
		const bool isRedistDir = exePath.startsWith("__redist", Qt::CaseInsensitive);
		if (gameDepsOnly && isRedistDir) continue;
		const QString manifestId = depot["manifest"].toString();
		const QString manifestUrl = kCdn + "/content-system/v2/dependencies/meta/" + galaxyPath(manifestId);
		QJsonObject manifest;
		if (!fetchRepositoryManifest(token, manifestUrl, &manifest, error)) return false;
		parseDepotFiles(manifest, files, dirs);
	}
	if (files.isEmpty() && dirs.isEmpty()) return true; // no matching redistributables to download

	for (const QString &d : dirs)
	{
		QDir().mkpath(QDir(path).filePath(d));
	}
	if (files.isEmpty()) return true;

	QList<DepFile> pending;
	for (const auto &f : files)
	{
		const QString full = QDir(path).filePath(f.path);
		if (QFileInfo::exists(full) && depFileMatchesDisk(full, f))
		{
			if (f.executable()) makeExecutable(full);
			continue;
		}
		pending << f;
	}
	if (pending.isEmpty()) return true;

	QJsonArray endpoints;
	if (!fetchDependencyLink(token, &endpoints, error)) return false;

	for (const auto &f : pending)
	{
		const QString full = QDir(path).filePath(f.path);
		QDir().mkpath(QFileInfo(full).absolutePath());
		QFile file(full);
		if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
		{
			return fail(error, "Could not open " + full + " for writing");
		}
		if (!f.chunks.isEmpty() && !downloadFile(file, f, endpoints, token, workers, error))
		{
			return false;
		}
		file.close();
		if (f.executable()) makeExecutable(full);
	}
	return true;
}
} // namespace

bool downloadDependencies(const DependencyOptions &opts, Auth &auth, QString *error)
{
	if (error) error->clear();
	if (opts.ids.isEmpty()) return fail(error, "No dependency ids given");
	if (opts.path.isEmpty()) return fail(error, "Missing --path");

	AuthCredentials creds;
	QString authError;
	if (!auth.credentials(&creds, &authError)) return fail(error, authError);

	return downloadDependencyFiles(opts.ids, opts.path, creds.accessToken, opts.workers, false, error);
}

bool downloadGameDependencies(const QStringList &ids, const QString &installRoot,
	const QString &token, int workers, QString *error)
{
	if (error) error->clear();
	return downloadDependencyFiles(ids, installRoot, token, workers, true, error);
}
