#include "v1.h"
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
#include <QSaveFile>
#include <QSet>

namespace
{
const QString kContentSystem = "https://content-system.gog.com";
const QString kCdn = "https://gog-cdn.gcdn.co";

bool fail(QString *error, const QString &message)
{
	if (error) *error = message;
	return false;
}

QString md5Hex(const QByteArray &data)
{
	return QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Md5).toHex());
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

struct V1Ctx
{
	QString token;
	QJsonObject builds, build, meta;
};

bool loadV1(const InfoOptions &opts, Auth &auth, V1Ctx &ctx, QString *error)
{
	AuthCredentials creds;
	QString authError;
	if (!auth.credentials(&creds, &authError)) return fail(error, authError);
	ctx.token = creds.accessToken;

	QString url = kContentSystem + "/products/" + opts.gameId + "/os/" + opts.platform + "/builds?generation=2";
	if (!opts.password.isEmpty())
	{
		url += "&password=" + QString::fromLatin1(QUrl::toPercentEncoding(opts.password));
	}
	const HttpResponse r = httpGet(QUrl(url), apiHeaders(ctx.token));
	if (!r.ok()) return fail(error, httpError(r, "Could not load builds for " + opts.platform));
	bool ok = false;
	ctx.builds = parseJson(r.body, &ok);
	if (!ok || ctx.builds["items"].toArray().isEmpty())
	{
		return fail(error, "No builds found for platform " + opts.platform);
	}

	ctx.build = ctx.builds["items"].toArray().first().toObject();
	for (const auto &v : ctx.builds["items"].toArray())
	{
		const auto b = v.toObject();
		if (b["branch"].isNull()) { ctx.build = b; break; }
	}

	const QString link = ctx.build["link"].toString();
	const HttpResponse metaR = httpGet(QUrl(link), apiHeaders(ctx.token));
	if (!metaR.ok()) return fail(error, httpError(metaR, "Could not load game metadata"));
	ctx.meta = parseZlibJson(metaR.body, &ok);
	return ok ? true : fail(error, "Invalid metadata response");
}

struct V1File
{
	QString path;
	QString hash;
	QString url;
	qint64 offset = -1;
	qint64 size = 0;
	bool support = false;
	bool executable = false;
};

struct V1Manifest
{
	QString productId;
	QString timestamp;
	QString installDirectory;
	QStringList dependencies;
	QList<V1File> files;
	QStringList dirs;
};

bool fetchV1Manifest(const V1Ctx &ctx, const QJsonObject &depot, V1Manifest &out, QString *error)
{
	const QString manifestId = depot["manifest"].toString();
	const QString gameId = depot["gameIDs"].toArray().first().toString();
	const QString url = kCdn + "/content-system/v1/manifests/" + gameId + "/" + ctx.meta["product"].toObject()["timestamp"].toString() + "/" + manifestId;
	const HttpResponse r = httpGet(QUrl(url), apiHeaders(ctx.token));
	if (!r.ok()) return fail(error, httpError(r, "Could not load v1 depot manifest"));
	bool ok = false;
	const QJsonObject m = parseJson(r.body, &ok);
	if (!ok) return fail(error, "Invalid v1 depot manifest");

	for (const auto &v : m["depot"].toObject()["files"].toArray())
	{
		const QJsonObject item = v.toObject();
		if (item.contains("directory"))
		{
			out.dirs << item["directory"].toString();
			continue;
		}
		V1File f;
		f.path = item["path"].toString().remove(0, item["path"].toString().startsWith('/') ? 1 : 0);
		f.hash = item["hash"].toString();
		f.url = item["url"].toString();
		f.offset = item["offset"].toVariant().toLongLong();
		f.size = item["size"].toVariant().toLongLong();
		if (item["support"].toBool()) f.support = true;
		if (item["executable"].toBool()) f.executable = true;
		out.files << f;
	}
	return true;
}

QString normalizeLang(const QString &lang)
{
	return lang.trimmed().toLower().replace('_', '-');
}
} // namespace

bool v1Info(const InfoOptions &opts, Auth &auth, QJsonObject *out, QString *error)
{
	if (error) error->clear();
	V1Ctx ctx;
	if (!loadV1(opts, auth, ctx, error)) return false;

	const QJsonObject product = ctx.meta["product"].toObject();
	const QString rootId = product["rootGameID"].toString();
	const QString lang = normalizeLang(opts.language);

	QMap<QString, QPair<qint64, qint64>> sizes;
	QSet<QString> languages;
	for (const auto &v : product["depots"].toArray())
	{
		const auto d = v.toObject();
		const qint64 size = d["size"].toVariant().toLongLong();
		bool langOk = false;
		for (const auto &lv : d["languages"].toArray())
		{
			const QString l = lv.toString();
			if (l == "Neutral" || normalizeLang(l) == lang) { langOk = true; break; }
		}
		if (!langOk) continue;
		for (const auto &lv : d["languages"].toArray())
		{
			const QString l = lv.toString();
			const QString key = (l == "Neutral") ? "*" : l;
			sizes[key].first += size;
			sizes[key].second += size;
			if (l != "Neutral") languages.insert(l);
		}
	}

	QJsonObject productSize;
	for (auto i = sizes.begin(); i != sizes.end(); ++i)
	{
		productSize[i.key()] = QJsonObject{
			{"download_size", double(i.value().first)},
			{"disk_size", double(i.value().second)},
		};
	}

	QStringList branches;
	for (const auto &v : ctx.builds["items"].toArray())
	{
		const QString b = v.toObject()["branch"].toString();
		if (!b.isEmpty() && !branches.contains(b)) branches << b;
	}
	branches.sort();
	QJsonArray branchesArray;
	branchesArray.append(QJsonValue::Null);
	for (const QString &b : branches) branchesArray.append(b);

	QStringList languageList = languages.values();
	languageList.sort();

	QStringList deps;
	for (const auto &v : product["depots"].toArray())
	{
		const QString redist = v.toObject()["redist"].toString();
		if (!redist.isEmpty()) deps << redist;
	}

	if (out)
	{
		*out = QJsonObject{
			{"size", QJsonObject{{rootId, productSize}}},
			{"dlcs", QJsonArray()},
			{"buildId", ctx.build["legacy_build_id"].toString()},
			{"languages", QJsonArray::fromStringList(languageList)},
			{"folder_name", product["installDirectory"].toString()},
			{"dependencies", QJsonArray::fromStringList(deps)},
			{"versionName", ctx.build["version_name"].toString()},
			{"available_branches", branchesArray},
			{"builds", ctx.builds},
		};
	}
	return true;
}

bool v1Download(const DownloadOptions &opts, Auth &auth, QString *error)
{
	if (error) error->clear();
	if (opts.path.isEmpty()) return fail(error, "Missing --path");

	V1Ctx ctx;
	if (!loadV1(opts, auth, ctx, error)) return false;

	const QJsonObject product = ctx.meta["product"].toObject();
	const QString rootId = product["rootGameID"].toString();
	const QString lang = normalizeLang(opts.language);

	V1Manifest manifest;
	manifest.productId = rootId;
	manifest.timestamp = product["timestamp"].toString();
	manifest.installDirectory = product["installDirectory"].toString();
	for (const auto &v : product["depots"].toArray())
	{
		const QString redist = v.toObject()["redist"].toString();
		if (!redist.isEmpty()) manifest.dependencies << redist;
	}

	const QString installRoot = QDir(opts.path).filePath(manifest.installDirectory);
	QDir().mkpath(installRoot);

	for (const auto &v : product["depots"].toArray())
	{
		const auto d = v.toObject();
		bool langOk = false;
		for (const auto &lv : d["languages"].toArray())
		{
			const QString l = lv.toString();
			if (l == "Neutral" || normalizeLang(l) == lang) { langOk = true; break; }
		}
		if (!langOk) continue;
		if (!fetchV1Manifest(ctx, d, manifest, error)) return false;
	}

	for (const auto &d : manifest.dirs)
	{
		QDir().mkpath(QDir(installRoot).filePath(d));
	}

	for (const auto &f : manifest.files)
	{
		const QString full = QDir(installRoot).filePath(f.path);
		QDir().mkpath(QFileInfo(full).absolutePath());

		QFile file(full);
		if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
		{
			return fail(error, "Could not open " + full + " for writing");
		}

		QMap<QString, QString> headers = apiHeaders(ctx.token);
		QString url = f.url;
		if (f.offset >= 0)
		{
			headers["Range"] = QStringLiteral("bytes=%1-%2").arg(f.offset).arg(f.offset + f.size - 1);
		}
		const HttpResponse r = httpGet(QUrl(url), headers);
		if (!r.ok() && !(f.offset >= 0 && r.status == 206))
		{
			return fail(error, httpError(r, "Could not download " + f.path));
		}
		if (file.write(r.body) != r.body.size()) return fail(error, "Could not write " + f.path);
		file.close();
	}
	if (!manifest.dependencies.isEmpty()
		&& !downloadGameDependencies(manifest.dependencies, installRoot, ctx.token, opts.workers, error))
	{
		return false;
	}
	return true;
}
