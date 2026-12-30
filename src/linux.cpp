#include "linux.h"
#include "http.h"
#include "inflate.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUrl>

namespace
{
const QString kApi = "https://api.gog.com";
const QString kContentSystem = "https://content-system.gog.com";

bool fail(QString *error, const QString &message)
{
	if (error) *error = message;
	return false;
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

// Best-effort folder name from the Windows manifest (fallback "UnknownGame").
QString folderName(const QString &gameId, const QString &token)
{
	const HttpResponse r = httpGet(QUrl(kContentSystem + "/products/" + gameId + "/os/windows/builds?generation=2"), apiHeaders(token));
	if (!r.ok()) return "UnknownGame";
	bool ok = false;
	const QJsonObject builds = parseJson(r.body, &ok);
	const QJsonArray items = builds["items"].toArray();
	if (!ok || items.isEmpty()) return "UnknownGame";

	const HttpResponse metaR = httpGet(QUrl(items.first().toObject()["link"].toString()), apiHeaders(token));
	if (!metaR.ok()) return "UnknownGame";
	const QJsonObject meta = parseZlibJson(metaR.body, &ok);
	if (!ok) return "UnknownGame";
	return items.first().toObject()["generation"].toInt() == 2
		? meta["installDirectory"].toString()
		: meta["product"].toObject()["installDirectory"].toString();
}

// Finds the Linux installer best matching the requested language.
QJsonObject findInstaller(const QJsonObject &gameData, const QString &lang)
{
	QList<QJsonObject> installers;
	for (const auto &v : gameData["downloads"].toObject()["installers"].toArray())
	{
		const auto i = v.toObject();
		if (i["os"].toString() == "linux") installers << i;
	}
	if (installers.isEmpty()) return {};
	if (installers.size() == 1) return installers.first();
	for (const auto &i : installers)
	{
		if (i["language"].toString().compare(lang, Qt::CaseInsensitive) == 0) return i;
	}
	for (const auto &i : installers)
	{
		if (i["language"].toString() == "en") return i;
	}
	return installers.first();
}
} // namespace

bool linuxInfo(const InfoOptions &opts, Auth &auth, QJsonObject *out, QString *error)
{
	if (error) error->clear();
	AuthCredentials creds;
	QString authError;
	if (!auth.credentials(&creds, &authError)) return fail(error, authError);

	const QUrl url(kApi + "/products/" + opts.gameId + "?expand=downloads,expanded_dlcs");
	const HttpResponse r = httpGet(url, apiHeaders(creds.accessToken));
	if (!r.ok()) return fail(error, httpError(r, "Could not fetch game data"));
	bool ok = false;
	const QJsonObject data = parseJson(r.body, &ok);
	if (!ok) return fail(error, "Invalid game data response");

	const QJsonObject installer = findInstaller(data, opts.language);
	if (installer.isEmpty()) return fail(error, "No Linux installer available for this game");

	QStringList languages;
	for (const auto &v : data["downloads"].toObject()["installers"].toArray())
	{
		const auto i = v.toObject();
		if (i["os"].toString() == "linux") languages << i["language"].toString();
	}

	if (out)
	{
		*out = QJsonObject{
			{"versionName", installer["version"].toString()},
			{"languages", QJsonArray::fromStringList(languages)},
			{"folder_name", folderName(opts.gameId, creds.accessToken)},
			{"dependencies", QJsonArray()},
			{"dlcs", QJsonArray()},
		};
	}
	return true;
}

bool linuxDownload(const DownloadOptions &opts, Auth &auth, QString *error)
{
	if (error) error->clear();
	if (opts.path.isEmpty()) return fail(error, "Missing --path");

	AuthCredentials creds;
	QString authError;
	if (!auth.credentials(&creds, &authError)) return fail(error, authError);

	const QUrl url(kApi + "/products/" + opts.gameId + "?expand=downloads,expanded_dlcs");
	const HttpResponse r = httpGet(url, apiHeaders(creds.accessToken));
	if (!r.ok()) return fail(error, httpError(r, "Could not fetch game data"));
	bool ok = false;
	const QJsonObject data = parseJson(r.body, &ok);
	if (!ok) return fail(error, "Invalid game data response");

	const QJsonObject installer = findInstaller(data, opts.language);
	if (installer.isEmpty()) return fail(error, "No Linux installer available for this game");

	const QJsonArray files = installer["files"].toArray();
	if (files.isEmpty()) return fail(error, "Installer has no files");

	// The installer's downlink is a small JSON describing the archive URL.
	const QUrl downlinkMeta(files.first().toObject()["downlink"].toString());
	const HttpResponse meta = httpGet(downlinkMeta, apiHeaders(creds.accessToken));
	if (!meta.ok()) return fail(error, httpError(meta, "Could not fetch installer metadata"));
	const QJsonObject metaData = parseJson(meta.body, &ok);
	if (!ok) return fail(error, "Invalid installer metadata");

	const QString archiveUrl = metaData["downlink"].toString();
	if (archiveUrl.isEmpty()) return fail(error, "Installer metadata has no download link");

	QDir().mkpath(opts.path);
	const QString filename = QFileInfo(QUrl(archiveUrl).path()).fileName();
	const QString full = QDir(opts.path).filePath(filename.isEmpty() ? "installer.sh" : filename);

	const HttpResponse archive = httpGet(QUrl(archiveUrl), apiHeaders(creds.accessToken));
	if (!archive.ok()) return fail(error, httpError(archive, "Could not download installer"));

	QFile file(full);
	if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
	{
		return fail(error, "Could not open " + full + " for writing");
	}
	if (file.write(archive.body) != archive.body.size()) return fail(error, "Could not write " + full);
	return true;
}
