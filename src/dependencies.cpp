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

struct Chunk { QString md5; qint64 size = 0; };

struct DepFile
{
	QString path;
	QString md5;
	QStringList flags;
	QList<Chunk> chunks;
};

// Parses a v2 depot manifest into its DepotFile entries.
QList<DepFile> parseDepotFiles(const QJsonObject &manifest)
{
	QList<DepFile> out;
	for (const auto &v : manifest["depot"].toObject()["items"].toArray())
	{
		const QJsonObject item = v.toObject();
		if (item["type"].toString() != "DepotFile") continue;
		DepFile f;
		f.path = item["path"].toString();
		f.md5 = item["md5"].toString();
		for (const auto &flag : item["flags"].toArray()) f.flags << flag.toString();
		for (const auto &c : item["chunks"].toArray())
		{
			const QJsonObject co = c.toObject();
			f.chunks << Chunk{co["md5"].toString(), co["size"].toVariant().toLongLong()};
		}
		out << f;
	}
	return out;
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
	QJsonObject params = endpoint["parameters"].toObject();
	params["path"] = params["path"].toString() + "/" + galaxyPath(md5);
	QString url = endpoint["url_format"].toString();
	for (auto i = params.begin(); i != params.end(); ++i)
	{
		url.replace("{" + i.key() + "}", i.value().toVariant().toString());
	}
	return url;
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
					entry.chunks.at(idx).md5));
			}
			const auto responses = httpGetBatch(urls, apiHeaders(token), qMin(workers, int(urls.size())), 60000);
			QList<int> retry;
			for (int n = 0; n < pending.size(); ++n)
			{
				const int idx = pending.at(n);
				QByteArray plain;
				if (responses[n].ok() && inflateZlib(responses[n].body, plain)
					&& md5Hex(plain) == entry.chunks.at(idx).md5)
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
} // namespace

bool downloadDependencies(const DependencyOptions &opts, Auth &auth, QString *error)
{
	if (error) error->clear();
	if (opts.ids.isEmpty()) return fail(error, "No dependency ids given");
	if (opts.path.isEmpty()) return fail(error, "Missing --path");

	AuthCredentials creds;
	QString authError;
	if (!auth.credentials(&creds, &authError)) return fail(error, authError);
	const QString token = creds.accessToken;

	QJsonObject repo;
	if (!fetchRepo(token, &repo, error)) return false;
	const QString repoManifestUrl = repo["repository_manifest"].toString();
	if (repoManifestUrl.isEmpty()) return fail(error, "Repository has no manifest");

	QJsonObject repository;
	if (!fetchRepositoryManifest(token, repoManifestUrl, &repository, error)) return false;

	const QSet<QString> wanted(opts.ids.cbegin(), opts.ids.cend());

	QList<DepFile> files;
	for (const auto &v : repository["depots"].toArray())
	{
		const QJsonObject depot = v.toObject();
		if (!wanted.contains(depot["dependencyId"].toString())) continue;
		const QString manifestId = depot["manifest"].toString();
		const QString manifestUrl = kCdn + "/content-system/v2/dependencies/meta/" + galaxyPath(manifestId);
		QJsonObject manifest;
		if (!fetchRepositoryManifest(token, manifestUrl, &manifest, error)) return false;
		files << parseDepotFiles(manifest);
	}
	if (files.isEmpty()) return fail(error, "No matching dependencies found");

	QJsonArray endpoints;
	if (!fetchDependencyLink(token, &endpoints, error)) return false;

	for (const auto &f : files)
	{
		const QString full = QDir(opts.path).filePath(f.path);
		QDir().mkpath(QFileInfo(full).absolutePath());
		QFile file(full);
		if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
		{
			return fail(error, "Could not open " + full + " for writing");
		}
		if (!f.chunks.isEmpty() && !downloadFile(file, f, endpoints, token, opts.workers, error))
		{
			return false;
		}
		file.close();
	}
	return true;
}
