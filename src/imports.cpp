#include "imports.h"
#include "http.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStringList>

namespace
{
const QString kContentSystem = "https://content-system.gog.com";

bool fail(QString *error, const QString &message)
{
	if (error) *error = message;
	return false;
}

QStringList glob(const QString &dir, const QString &pattern)
{
	QStringList out;
	const auto entries = QDir(dir).entryList({pattern}, QDir::Files);
	for (const QString &name : entries) out << QDir(dir).filePath(name);
	return out;
}

QJsonObject readJson(const QString &path)
{
	QFile f(path);
	if (!f.open(QIODevice::ReadOnly)) return {};
	return QJsonDocument::fromJson(f.readAll()).object();
}

struct GameDetails
{
	QString infoFile;
	QString idFile;
	QString platform = "windows";
	QStringList dlcs;
	bool linuxInstaller = false; // Linux install with a "gameinfo" file
};

GameDetails loadGameDetails(const QString &path)
{
	GameDetails d;
	QString base = path;
	QStringList infos = glob(base, "goggame-*.info");
	QStringList ids = glob(base, "goggame-*.id");

	if (infos.isEmpty())
	{
		base = QDir(path).filePath("Contents/Resources");
		infos = glob(base, "goggame-*.info");
		ids = glob(base, "goggame-*.id");
		d.platform = "osx";
	}
	if (infos.isEmpty())
	{
		base = QDir(path).filePath("game");
		infos = glob(base, "goggame-*.info");
		ids = glob(base, "goggame-*.id");
		d.platform = "linux";
	}

	// Linux installer installs expose a "gameinfo" file instead of *.info.
	if (infos.isEmpty())
	{
		d.linuxInstaller = QFile::exists(QDir(path).filePath("gameinfo"));
		return d; // infoFile left empty
	}

	QString rootId;
	for (const QString &f : infos)
	{
		const QJsonObject data = readJson(f);
		if (rootId.isEmpty()) rootId = data["rootGameId"].toString();
		if (data["gameId"].toString() == rootId) continue;
		d.dlcs << data["gameId"].toString();
	}

	d.infoFile = QDir(base).filePath("goggame-" + rootId + ".info");
	if (!ids.isEmpty()) d.idFile = QDir(base).filePath("goggame-" + rootId + ".id");
	return d;
}

bool fetchVersionName(const QString &gameId, const QString &platform, const QString &buildId,
	QString *versionName)
{
	const QUrl url(kContentSystem + "/products/" + gameId + "/os/" + platform + "/builds?generation=2");
	const HttpResponse r = httpGet(url, {{"User-Agent", "GOGGalaxyCommunicationService/2.0.4.164 (Windows_32bit)"}});
	if (!r.ok()) return false;
	const QJsonArray items = QJsonDocument::fromJson(r.body).object()["items"].toArray();
	for (const auto &v : items)
	{
		const QJsonObject b = v.toObject();
		if (b["build_id"].toString() == buildId)
		{
			*versionName = b["version_name"].toString();
			return true;
		}
	}
	return false;
}

QJsonObject linuxInstallerInfo(const QString &path)
{
	QFile f(QDir(path).filePath("gameinfo"));
	if (!f.open(QIODevice::ReadOnly)) return {};
	const QStringList lines = QString::fromUtf8(f.readAll()).split('\n');
	QJsonObject out;
	out["title"] = lines.value(0);
	out["versionName"] = lines.value(1);
	out["installedLanguage"] = lines.value(3);
	if (lines.size() > 4)
	{
		out["appName"] = lines.value(4);
		out["buildId"] = lines.value(6);
	}
	out["platform"] = "linux";
	out["dlcs"] = QJsonArray();
	return out;
}
} // namespace

bool importInfo(const QString &path, QJsonObject *out, QString *error)
{
	if (error) error->clear();
	if (!QDir(path).exists()) return fail(error, "Provided path does not exist");

	GameDetails d = loadGameDetails(path);

	if (d.infoFile.isEmpty())
	{
		if (d.linuxInstaller)
		{
			if (out) *out = linuxInstallerInfo(path);
			return true;
		}
		return fail(error, "No goggame-*.info file found in " + path);
	}

	const QJsonObject info = readJson(d.infoFile);
	const QString title = info["name"].toString();
	const QString gameId = info["rootGameId"].toString();
	QString buildId = info["buildId"].toString();

	QString language;
	if (info.contains("languages")) language = info["languages"].toArray().first().toString();
	else if (info.contains("language")) language = info["language"].toString();
	if (language.isEmpty()) language = "en-US";

	if (!d.idFile.isEmpty())
	{
		const QJsonObject idData = readJson(d.idFile);
		buildId = idData["buildId"].toString();
	}

	QString versionName = buildId;
	if (!buildId.isEmpty())
	{
		QString fetched;
		if (fetchVersionName(gameId, d.platform, buildId, &fetched)) versionName = fetched;
	}

	if (out)
	{
		*out = QJsonObject{
			{"appName", gameId},
			{"buildId", buildId},
			{"title", title},
			{"tasks", info["playTasks"]},
			{"installedLanguage", language},
			{"dlcs", QJsonArray::fromStringList(d.dlcs)},
			{"platform", d.platform},
			{"versionName", versionName},
		};
	}
	return true;
}
