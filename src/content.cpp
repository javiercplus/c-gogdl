#include "content.h"
#include "dependencies.h"
#include "http.h"
#include "inflate.h"
#include "linux.h"
#include "v1.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QThread>

#include <cstdio>

namespace
{
const QString kContentSystem = "https://content-system.gog.com";
const QString kCdn = "https://gog-cdn.gcdn.co";

bool fail(QString *error, const QString &message)
{
	if (error) *error = message;
	return false;
}

QString configDir()
{
	const QString env = qEnvironmentVariable("CGOGDL_CONFIG_DIR");
	return env.isEmpty()
		? QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/c-gogdl"
		: env;
}

QString galaxyPath(const QString &md5)
{
	if (md5.contains('/') || md5.size() < 4) return md5;
	return md5.mid(0, 2) + "/" + md5.mid(2, 2) + "/" + md5;
}

QString md5Hex(const QByteArray &data)
{
	return QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Md5).toHex());
}

QByteArray decodeMaybeZlib(const QByteArray &data)
{
	QByteArray out;
	return inflateZlib(data, out) ? out : data;
}

QMap<QString, QString> apiHeaders(const QString &token)
{
	QMap<QString, QString> h{{"Accept", "application/json"}};
	if (!token.isEmpty()) h["Authorization"] = "Bearer " + token;
	return h;
}

QJsonObject parseJson(const QByteArray &data, bool *ok = nullptr)
{
	QJsonParseError err;
	const QJsonDocument doc = QJsonDocument::fromJson(data, &err);
	if (ok) *ok = err.error == QJsonParseError::NoError && doc.isObject();
	return doc.object();
}

QString httpError(const HttpResponse &r, const QString &what)
{
	return r.status ? QStringLiteral("%1 (HTTP %2)").arg(what).arg(r.status)
		: QStringLiteral("%1: %2").arg(what, r.error);
}

QString jsonValueToString(const QJsonValue &v)
{
	if (v.isString()) return v.toString();
	if (v.isBool()) return v.toBool() ? "true" : "false";
	if (!v.isDouble()) return {};
	const double d = v.toDouble();
	return d == double(qint64(d)) ? QString::number(qint64(d)) : QString::number(d, 'g', 15);
}

QStringList strings(const QJsonArray &array)
{
	QStringList out;
	for (const auto &v : array) out << v.toString();
	return out;
}

QString normalizeLang(const QString &lang)
{
	QString s = lang.trimmed().toLower();
	return s.replace('_', '-');
}

QString safeJoin(const QString &root, const QString &relative)
{
	QString rel = relative;
	rel.replace('\\', '/');
	rel = QDir::cleanPath(rel);
	if (rel.isEmpty() || rel == "." || rel == ".." || rel.startsWith("../") || QDir::isAbsolutePath(rel))
	{
		return {};
	}
	return QDir(root).filePath(rel);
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

struct Chunk
{
	QString compressedMd5, md5;
	qint64 size = 0, compressedSize = 0;
};

struct FileEntry
{
	QString path, md5, sha256;
	QStringList flags;
	QList<Chunk> chunks;

	bool support() const { return flags.contains("support"); }
	bool executable() const { return flags.contains("executable"); }
};

struct DirEntry { QString path; };
struct LinkEntry { QString path, target; };

struct Manifest
{
	QString gameId, baseProductId, buildId, versionName, installDirectory;
	QStringList dependencies;
	QList<FileEntry> files;
	QList<DirEntry> dirs;
	QList<LinkEntry> links;
};

struct GameCtx
{
	QString token;
	QJsonObject builds, build, meta;
	QString etag;
};

Chunk chunkFromJson(const QJsonObject &o)
{
	return {
		o["compressedMd5"].toString(),
		o["md5"].toString(),
		o["size"].toVariant().toLongLong(),
		o["compressedSize"].toVariant().toLongLong(),
	};
}

QJsonObject chunkToJson(const Chunk &c)
{
	return {
		{"compressedMd5", c.compressedMd5},
		{"md5", c.md5},
		{"size", double(c.size)},
		{"compressedSize", double(c.compressedSize)},
	};
}

FileEntry parseFile(const QJsonObject &o)
{
	FileEntry f;
	f.path = o["path"].toString();
	f.md5 = o["md5"].toString();
	f.sha256 = o["sha256"].toString();
	f.flags = strings(o["flags"].toArray());
	for (const auto &v : o["chunks"].toArray()) f.chunks << chunkFromJson(v.toObject());
	return f;
}

QJsonObject fileToJson(const FileEntry &f)
{
	QJsonArray chunks;
	for (const auto &c : f.chunks) chunks.append(chunkToJson(c));
	return {
		{"path", f.path},
		{"md5", f.md5},
		{"sha256", f.sha256},
		{"flags", QJsonArray::fromStringList(f.flags)},
		{"chunks", chunks},
	};
}

QJsonObject manifestToJson(const Manifest &m)
{
	QJsonArray files, dirs, links;
	for (const auto &f : m.files) files.append(fileToJson(f));
	for (const auto &d : m.dirs) dirs.append(QJsonObject{{"path", d.path}});
	for (const auto &l : m.links) links.append(QJsonObject{{"path", l.path}, {"target", l.target}});
	return {
		{"version", 2},
		{"gameId", m.gameId},
		{"baseProductId", m.baseProductId},
		{"buildId", m.buildId},
		{"versionName", m.versionName},
		{"installDirectory", m.installDirectory},
		{"dependencies", QJsonArray::fromStringList(m.dependencies)},
		{"files", files},
		{"dirs", dirs},
		{"links", links},
	};
}

bool manifestFromJson(const QJsonObject &o, Manifest &m)
{
	if (o["version"].toInt() != 2) return false;
	m = Manifest{};
	m.gameId = o["gameId"].toString();
	m.baseProductId = o["baseProductId"].toString();
	m.buildId = o["buildId"].toString();
	m.versionName = o["versionName"].toString();
	m.installDirectory = o["installDirectory"].toString();
	m.dependencies = strings(o["dependencies"].toArray());
	for (const auto &v : o["files"].toArray()) m.files << parseFile(v.toObject());
	for (const auto &v : o["dirs"].toArray()) m.dirs << DirEntry{v.toObject()["path"].toString()};
	for (const auto &v : o["links"].toArray())
	{
		const auto l = v.toObject();
		m.links << LinkEntry{l["path"].toString(), l["target"].toString()};
	}
	return true;
}

bool sameFile(const FileEntry &a, const FileEntry &b)
{
	if (a.path != b.path) return false;
	if (!b.md5.isEmpty() && a.md5 != b.md5) return false;
	if (!b.sha256.isEmpty() && a.sha256 != b.sha256) return false;
	if (a.chunks.size() != b.chunks.size()) return false;
	for (int i = 0; i < a.chunks.size(); ++i)
	{
		if (a.chunks[i].md5 != b.chunks[i].md5 || a.chunks[i].size != b.chunks[i].size) return false;
	}
	return true;
}

// Checks that the file actually on disk matches the manifest entry (whole-file
// md5 or per-chunk md5). Used by the `repair` / verify path.
bool fileMatchesDisk(const QString &full, const FileEntry &f)
{
	QFile file(full);
	if (!file.open(QIODevice::ReadOnly)) return false;

	if (!f.md5.isEmpty())
	{
		return md5Hex(file.readAll()) == f.md5;
	}
	for (const auto &c : f.chunks)
	{
		const QByteArray data = file.read(c.size);
		if (data.size() != c.size || md5Hex(data) != c.md5) return false;
	}
	return file.read(1).isEmpty(); // no trailing bytes
}

bool fetchBuilds(const InfoOptions &opts, const QString &token, QJsonObject &builds, QString *error)
{
	QString url = kContentSystem + "/products/" + opts.gameId + "/os/" + opts.platform + "/builds?generation=2";
	if (!opts.password.isEmpty())
	{
		url += "&password=" + QString::fromLatin1(QUrl::toPercentEncoding(opts.password));
	}
	const HttpResponse r = httpGet(QUrl(url), apiHeaders(token));
	if (!r.ok()) return fail(error, httpError(r, "Could not load builds for " + opts.platform));
	bool ok = false;
	builds = parseJson(r.body, &ok);
	if (!ok) return fail(error, QStringLiteral("Invalid builds response"));
	if (builds["items"].toArray().isEmpty())
	{
		return fail(error, QStringLiteral("No builds found for platform %1").arg(opts.platform));
	}
	return true;
}

QJsonObject selectBuild(const QJsonObject &builds, const InfoOptions &opts)
{
	const QJsonArray items = builds["items"].toArray();
	QJsonObject target = items.first().toObject();
	for (const auto &v : items)
	{
		const auto b = v.toObject();
		if (b["branch"].isNull()) { target = b; break; }
	}
	auto match = [&](const QString &key, const QString &value)
	{
		if (value.isEmpty()) return;
		for (const auto &v : items)
		{
			if (v.toObject()[key].toString() == value) target = v.toObject();
		}
	};
	match("branch", opts.branch);
	match("build_id", opts.build);
	return target;
}

bool fetchMeta(const QJsonObject &build, const QString &token, QJsonObject &meta,
	QString &etag, QString *error)
{
	const QString link = build["link"].toString();
	if (link.isEmpty()) return fail(error, QStringLiteral("Build has no metadata link"));
	const HttpResponse r = httpGet(QUrl(link), apiHeaders(token));
	if (!r.ok()) return fail(error, httpError(r, "Could not load game metadata"));
	etag = r.headers.value("etag");
	bool ok = false;
	meta = parseJson(decodeMaybeZlib(r.body), &ok);
	return ok ? true : fail(error, QStringLiteral("Invalid metadata response"));
}

bool loadGame(const InfoOptions &opts, Auth &auth, GameCtx &ctx, QString *error)
{
	if (opts.gameId.isEmpty()) return fail(error, QStringLiteral("Missing game id"));
	if (opts.platform == "linux")
	{
		return fail(error, QStringLiteral("Linux native installer downloads are not implemented yet"));
	}

	AuthCredentials creds;
	QString authError;
	if (!auth.credentials(&creds, &authError)) return fail(error, authError);
	ctx.token = creds.accessToken;

	if (!fetchBuilds(opts, ctx.token, ctx.builds, error)) return false;
	ctx.build = selectBuild(ctx.builds, opts);
	return fetchMeta(ctx.build, ctx.token, ctx.meta, ctx.etag, error);
}

bool depotMatches(const QJsonObject &depot, const InfoOptions &opts, const QString &productId)
{
	if (depot["productId"].toString() != productId) return false;

	bool langOk = false;
	for (const QString &lang : strings(depot["languages"].toArray()))
	{
		if (lang == "*" || normalizeLang(lang) == normalizeLang(opts.language))
		{
			langOk = true;
			break;
		}
	}
	if (!langOk) return false;

	const QJsonArray bitness = depot["osBitness"].toArray();
	if (bitness.isEmpty()) return true;
	for (const auto &v : bitness)
	{
		if (v.toVariant().toString() == QString::number(int(sizeof(void *) * 8))) return true;
	}
	return false;
}

QString makeChunkUrl(const QJsonObject &endpoint, const QString &compressedMd5)
{
	QJsonObject params = endpoint["parameters"].toObject();
	params["path"] = params["path"].toString() + "/" + galaxyPath(compressedMd5);
	QString url = endpoint["url_format"].toString();
	for (auto i = params.begin(); i != params.end(); ++i)
	{
		url.replace("{" + i.key() + "}", jsonValueToString(i.value()));
	}
	return url;
}

bool fetchSecureLinks(const QString &productId, const QString &token, QJsonArray &endpoints, QString *error)
{
	const QUrl url(kContentSystem + "/products/" + productId + "/secure_link?_version=2&generation=2&path=/");
	const HttpResponse r = httpGet(url, apiHeaders(token));
	if (!r.ok()) return fail(error, httpError(r, "Could not get download links"));
	bool ok = false;
	endpoints = parseJson(r.body, &ok)["urls"].toArray();
	if (!ok || endpoints.isEmpty()) return fail(error, QStringLiteral("GOG returned no download links"));
	return true;
}

bool parseDepotManifest(const QJsonObject &depot, const QJsonObject &manifest, Manifest &out, QString *error)
{
	if (!manifest.contains("depot")) return fail(error, QStringLiteral("Invalid depot manifest"));
	const QString productId = depot["productId"].toString();

	using ItemFn = void (*)(const QJsonObject &, const QString &, const QString &, Manifest &);
	static const QHash<QString, ItemFn> handlers{
		{"DepotFile", [](const QJsonObject &item, const QString &path, const QString &pid, Manifest &m)
		{
			FileEntry f = parseFile(item);
			f.path = f.support() ? pid + "/" + path : path;
			m.files << f;
		}},
		{"DepotDirectory", [](const QJsonObject &, const QString &path, const QString &, Manifest &m)
		{
			m.dirs << DirEntry{path};
		}},
		{"DepotLink", [](const QJsonObject &item, const QString &path, const QString &, Manifest &m)
		{
			m.links << LinkEntry{path, item["target"].toString()};
		}},
	};

	for (const auto &v : manifest["depot"].toObject()["items"].toArray())
	{
		const QJsonObject item = v.toObject();
		QString path = item["path"].toString();
		path.replace('\\', '/');
		while (path.startsWith('/')) path.remove(0, 1);
		const auto handler = handlers.constFind(item["type"].toString());
		if (handler != handlers.constEnd()) (*handler)(item, path, productId, out);
	}
	return true;
}

bool parseNewManifest(const InfoOptions &opts, const QString &token, const QJsonObject &meta,
	const QString &versionName, Manifest &out, QString *error)
{
	out = Manifest{};
	out.gameId = opts.gameId;
	out.baseProductId = meta["baseProductId"].toString().isEmpty()
		? opts.gameId : meta["baseProductId"].toString();
	out.buildId = meta["buildId"].toString();
	out.versionName = versionName;
	out.installDirectory = meta["installDirectory"].toString();
	out.dependencies = strings(meta["dependencies"].toArray());

	QList<QJsonObject> depots;
	QList<QUrl> urls;
	for (const auto &v : meta["depots"].toArray())
	{
		const auto d = v.toObject();
		if (!depotMatches(d, opts, out.baseProductId)) continue;
		depots << d;
		urls << QUrl(kCdn + "/content-system/v2/meta/" + galaxyPath(d["manifest"].toString()));
	}
	if (depots.isEmpty())
	{
		return fail(error, QStringLiteral("No depots found for language %1").arg(opts.language));
	}

	const auto responses = httpGetBatch(urls, apiHeaders(token), qMin(4, int(urls.size())), 60000);
	for (int i = 0; i < depots.size(); ++i)
	{
		if (!responses[i].ok()) return fail(error, httpError(responses[i], "Could not load depot manifest"));
		bool ok = false;
		const QJsonObject m = parseJson(decodeMaybeZlib(responses[i].body), &ok);
		if (!ok) return fail(error, QStringLiteral("Invalid depot manifest"));
		if (!parseDepotManifest(depots[i], m, out, error)) return false;
	}
	return true;
}

bool validChunk(const QByteArray &body, const Chunk &chunk, QByteArray &plain)
{
	if (!chunk.compressedMd5.isEmpty()
		&& md5Hex(body).compare(chunk.compressedMd5, Qt::CaseInsensitive) != 0)
	{
		return false;
	}
	if (!inflateZlib(body, plain)) return false;
	if (!chunk.md5.isEmpty() && md5Hex(plain).compare(chunk.md5, Qt::CaseInsensitive) != 0) return false;
	return chunk.size <= 0 || plain.size() == chunk.size;
}

bool downloadChunks(QFile &file, const FileEntry &entry, const QJsonArray &endpoints,
	const QString &token, int workers, qint64 &doneBytes, qint64 totalBytes, QString *error)
{
	const int batch = qMax(1, workers);
	for (int start = 0; start < entry.chunks.size(); start += batch)
	{
		const int end = qMin(start + batch, int(entry.chunks.size()));
		QList<int> pending;
		for (int i = start; i < end; ++i) pending << i;
		QMap<int, QByteArray> data;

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
				const auto &chunk = entry.chunks.at(idx);
				QByteArray plain;
				if (responses[n].ok() && validChunk(responses[n].body, chunk, plain))
				{
					data[idx] = plain;
					doneBytes += chunk.compressedSize > 0 ? chunk.compressedSize : responses[n].body.size();
				}
				else
				{
					retry << idx;
				}
			}
			pending = retry;
			if (!pending.isEmpty() && attempt < 3) QThread::msleep(200);
		}
		if (!pending.isEmpty()) return fail(error, QStringLiteral("Failed to download %1").arg(entry.path));

		for (int i = start; i < end; ++i)
		{
			const QByteArray &plain = data[i];
			if (file.write(plain) != plain.size()) return fail(error, QStringLiteral("Could not write %1").arg(entry.path));
		}
		if (totalBytes > 0)
		{
			std::printf("Progress: %.2f %lld/%lld\n",
				double(doneBytes) * 100.0 / double(totalBytes),
				(long long)doneBytes, (long long)totalBytes);
			std::fflush(stdout);
		}
	}
	return true;
}

QString manifestPath(const QString &gameId)
{
	return configDir() + "/manifests/" + gameId;
}

bool loadOldManifest(const QString &gameId, Manifest &old)
{
	QFile f(manifestPath(gameId));
	if (!f.open(QIODevice::ReadOnly)) return false;
	bool ok = false;
	const QJsonObject o = parseJson(f.readAll(), &ok);
	return ok && manifestFromJson(o, old);
}

bool saveManifest(const Manifest &manifest, QString *error)
{
	const QString path = manifestPath(manifest.gameId);
	QDir().mkpath(QFileInfo(path).absolutePath());
	QSaveFile f(path);
	if (!f.open(QIODevice::WriteOnly)
		|| f.write(QJsonDocument(manifestToJson(manifest)).toJson()) < 0
		|| !f.commit())
	{
		return fail(error, QStringLiteral("Could not save manifest to %1").arg(path));
	}
	return true;
}
} // namespace

QString defaultConfigDir()
{
	return configDir();
}

bool resolveCloudCredentials(const QString &gameId, const QString &platform, Auth &auth,
	CloudCredentials *out, QString *error)
{
	if (error) error->clear();
	InfoOptions opts;
	opts.gameId = gameId;
	opts.platform = platform;
	GameCtx ctx;
	if (!loadGame(opts, auth, ctx, error)) return false;

	const QString clientId = ctx.meta["clientId"].toString();
	const QString clientSecret = ctx.meta["clientSecret"].toString();
	if (clientId.isEmpty() || clientSecret.isEmpty())
	{
		return fail(error, QStringLiteral("Game has no cloud save credentials in its metadata"));
	}

	AuthCredentials scoped;
	if (!auth.gameCredentials(clientId, clientSecret, &scoped, error)) return false;
	if (!scoped.valid()) return fail(error, QStringLiteral("Invalid cloud save token"));

	if (out)
	{
		out->token = scoped.accessToken;
		out->clientId = clientId;
		out->clientSecret = clientSecret;
		out->userId = scoped.userId;
	}
	return true;
}

bool getInfo(const InfoOptions &opts, Auth &auth, QJsonObject *out, QString *error)
{
	if (error) error->clear();
	if (opts.platform == "linux") return linuxInfo(opts, auth, out, error);

	GameCtx ctx;
	if (!loadGame(opts, auth, ctx, error)) return false;
	if (ctx.build["generation"].toInt() == 1) return v1Info(opts, auth, out, error);

	const QString baseId = ctx.meta["baseProductId"].toString().isEmpty()
		? opts.gameId : ctx.meta["baseProductId"].toString();

	QMap<QString, QPair<qint64, qint64>> sizes;
	QSet<QString> languages;
	for (const auto &v : ctx.meta["depots"].toArray())
	{
		const auto d = v.toObject();
		if (d["productId"].toString() != baseId) continue;
		const qint64 compressed = d["compressedSize"].toVariant().toLongLong();
		const qint64 disk = d["size"].toVariant().toLongLong();
		sizes["*"];
		for (const QString &lang : strings(d["languages"].toArray()))
		{
			sizes[lang].first += compressed;
			sizes[lang].second += disk;
			if (lang != "*") languages.insert(lang);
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

	QStringList languageList = languages.values();
	languageList.sort();

	QStringList branches;
	for (const auto &v : ctx.builds["items"].toArray())
	{
		const QString branch = v.toObject()["branch"].toString();
		if (!branch.isEmpty() && !branches.contains(branch)) branches << branch;
	}
	branches.sort();
	QJsonArray branchesArray;
	branchesArray.append(QJsonValue::Null);
	for (const QString &b : branches) branchesArray.append(b);

	if (out)
	{
		*out = QJsonObject{
			{"size", QJsonObject{{baseId, productSize}}},
			{"dlcs", QJsonArray()},
			{"buildId", ctx.build["build_id"].toString()},
			{"languages", QJsonArray::fromStringList(languageList)},
			{"folder_name", ctx.meta["installDirectory"].toString()},
			{"dependencies", ctx.meta["dependencies"].toArray()},
			{"versionEtag", ctx.etag},
			{"versionName", ctx.build["version_name"].toString()},
			{"available_branches", branchesArray},
			{"builds", ctx.builds},
		};
	}
	return true;
}

bool downloadGame(const DownloadOptions &opts, Auth &auth, QString *error)
{
	if (error) error->clear();
	if (opts.path.isEmpty()) return fail(error, QStringLiteral("Missing --path"));
	if (opts.platform == "linux") return linuxDownload(opts, auth, error);

	GameCtx ctx;
	if (!loadGame(opts, auth, ctx, error)) return false;
	if (ctx.build["generation"].toInt() == 1) return v1Download(opts, auth, error);

	Manifest manifest;
	if (!parseNewManifest(opts, ctx.token, ctx.meta, ctx.build["version_name"].toString(), manifest, error))
	{
		return false;
	}

	const QString installRoot = QDir(opts.path).filePath(manifest.installDirectory);
	const QString supportRoot = opts.support.isEmpty() ? QDir(installRoot).filePath("gog-support") : opts.support;
	QDir().mkpath(installRoot);
	QDir().mkpath(supportRoot);

	Manifest old;
	const bool hasOld = loadOldManifest(opts.gameId, old);
	QMap<QString, FileEntry> oldByPath, newByPath;
	if (hasOld)
	{
		for (const auto &f : old.files) oldByPath.insert(f.path.toLower(), f);
	}
	for (const auto &f : manifest.files) newByPath.insert(f.path.toLower(), f);

	struct Pending { FileEntry file; QString fullPath; };
	QList<Pending> pending;
	bool needsChunks = false;
	qint64 totalBytes = 0;
	for (const auto &f : manifest.files)
	{
		const QString full = safeJoin(f.support() ? supportRoot : installRoot, f.path);
		if (full.isEmpty()) return fail(error, QStringLiteral("Unsafe path in manifest: %1").arg(f.path));
		const auto oldIt = oldByPath.constFind(f.path.toLower());
		const bool same = oldIt != oldByPath.constEnd() && sameFile(oldIt.value(), f)
			&& QFileInfo::exists(full)
			&& (!opts.verify || fileMatchesDisk(full, f));
		if (same) continue;
		pending << Pending{f, full};
		for (const auto &c : f.chunks) totalBytes += c.compressedSize;
		if (!f.chunks.isEmpty()) needsChunks = true;
	}

	QJsonArray endpoints;
	if (needsChunks && !fetchSecureLinks(manifest.baseProductId, ctx.token, endpoints, error)) return false;

	QSet<QString> downloadedPaths;
	qint64 doneBytes = 0;
	for (const auto &item : pending)
	{
		QDir().mkpath(QFileInfo(item.fullPath).absolutePath());
		QFile file(item.fullPath);
		if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
		{
			return fail(error, QStringLiteral("Could not open %1 for writing").arg(item.fullPath));
		}
		if (!item.file.chunks.isEmpty()
			&& !downloadChunks(file, item.file, endpoints, ctx.token, opts.workers, doneBytes, totalBytes, error))
		{
			return false;
		}
		file.close();
		if (item.file.executable()) makeExecutable(item.fullPath);
		downloadedPaths.insert(item.file.path.toLower());
	}

	for (const auto &d : manifest.dirs)
	{
		if (const QString full = safeJoin(installRoot, d.path); !full.isEmpty()) QDir().mkpath(full);
	}
	for (const auto &l : manifest.links)
	{
		const QString linkPath = safeJoin(installRoot, l.path);
		if (linkPath.isEmpty()) continue;
		QDir().mkpath(QFileInfo(linkPath).absolutePath());
		QFile::remove(linkPath);
		QFile::link(l.target, linkPath);
	}
	for (const auto &f : manifest.files)
	{
		if (!f.support()) continue;
		const QString appRel = supportAppRelativePath(f.path);
		if (appRel.isEmpty()) continue;
		const QString src = safeJoin(supportRoot, f.path);
		const QString dst = safeJoin(installRoot, appRel);
		if (src.isEmpty() || dst.isEmpty() || !QFileInfo::exists(src)) continue;
		if (!opts.verify && !downloadedPaths.contains(f.path.toLower()) && QFileInfo::exists(dst))
		{
			continue;
		}
		QDir().mkpath(QFileInfo(dst).absolutePath());
		QFile::remove(dst);
		if (!QFile::copy(src, dst))
		{
			return fail(error, QStringLiteral("Could not copy support file %1 to %2").arg(src, dst));
		}
		if (f.executable()) makeExecutable(dst);
	}
	if (hasOld)
	{
		for (const auto &f : old.files)
		{
			if (newByPath.contains(f.path.toLower())) continue;
			const QString full = safeJoin(f.support() ? supportRoot : installRoot, f.path);
			if (!full.isEmpty() && QFileInfo::exists(full)) QFile::remove(full);
			if (f.support())
			{
				const QString appRel = supportAppRelativePath(f.path);
				const QString appFull = appRel.isEmpty() ? QString() : safeJoin(installRoot, appRel);
				if (!appFull.isEmpty() && QFileInfo::exists(appFull)) QFile::remove(appFull);
			}
		}
	}
	if (!manifest.dependencies.isEmpty()
		&& !downloadGameDependencies(manifest.dependencies, installRoot, ctx.token, opts.workers, error))
	{
		return false;
	}
	return saveManifest(manifest, error);
}

QString supportAppRelativePath(const QString &manifestPath)
{
	QString clean = manifestPath;
	clean.replace('\\', '/');
	const int slash = clean.indexOf('/');
	if (slash < 0) return {};
	const QString afterPid = clean.mid(slash + 1);
	if (!afterPid.startsWith("app/", Qt::CaseInsensitive)) return {};
	const QString rel = QDir::cleanPath(afterPid.mid(4));
	if (rel.isEmpty() || rel == "." || rel == ".." || rel.startsWith("../") || QDir::isAbsolutePath(rel))
	{
		return {};
	}
	return rel;
}

QString resolveCaseInsensitivePath(const QString &baseDir, const QString &relativePath)
{
	QString rel = relativePath;
	rel.replace('\\', '/');
	const QString exact = QDir(baseDir).filePath(rel);
	if (QFileInfo::exists(exact)) return exact;

	QDir cur(baseDir);
	const QStringList parts = rel.split('/', Qt::SkipEmptyParts);
	for (const QString &part : parts)
	{
		if (part == ".") continue;
		if (part == "..")
		{
			cur = QDir(cur.filePath(".."));
			continue;
		}
		if (QFileInfo::exists(cur.filePath(part)))
		{
			cur = QDir(cur.filePath(part));
			continue;
		}
		const QStringList entries = cur.entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden);
		QString matched;
		for (const QString &entry : entries)
		{
			if (entry.compare(part, Qt::CaseInsensitive) == 0)
			{
				matched = entry;
				break;
			}
		}
		if (matched.isEmpty()) return exact;
		cur = QDir(cur.filePath(matched));
	}
	return cur.path();
}
