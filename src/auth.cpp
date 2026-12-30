#include "auth.h"
#include "http.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>
#include <QUrlQuery>

namespace
{
const QString kClientId = "46899977096215655";
const QString kClientSecret = "9d85c43b1482497dbbce61f6e4aa173a433796eeae2ca8c5f6129f2dc4de46d9";
const QString kRedirect = "https://embed.gog.com/on_login_success?origin=client";

AuthCredentials toCredentials(const QJsonObject &data)
{
	AuthCredentials creds;
	creds.accessToken = data["access_token"].toString();
	creds.refreshToken = data["refresh_token"].toString();
	creds.userId = data["user_id"].toVariant().toString();
	creds.expiresIn = data["expires_in"].toVariant().toDouble();
	creds.loginTime = data["loginTime"].toDouble();
	creds.raw = data;
	return creds;
}
} // namespace

Auth::Auth(const QString &configPath) : path(configPath)
{
	load();
}

QString Auth::defaultConfigPath()
{
	return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/c-gogdl/auth.json";
}

void Auth::load()
{
	QFile f(path);
	if (!f.open(QIODevice::ReadOnly)) return;
	root = QJsonDocument::fromJson(f.readAll()).object();
}

bool Auth::save(QString *error)
{
	QDir().mkpath(QFileInfo(path).absolutePath());
	QSaveFile f(path);
	if (!f.open(QIODevice::WriteOnly) || f.write(QJsonDocument(root).toJson()) < 0 || !f.commit())
	{
		if (error) *error = QStringLiteral("Could not write %1").arg(path);
		return false;
	}
#ifdef Q_OS_UNIX
	QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
#endif
	return true;
}

bool Auth::exchange(const QString &grantType, const QString &paramName, const QString &paramValue,
	const QString &clientId, const QString &clientSecret, AuthCredentials &out, QString *error,
	bool withoutNewSession)
{
	QUrl url("https://auth.gog.com/token");
	QUrlQuery q;
	q.addQueryItem("client_id", clientId);
	q.addQueryItem("client_secret", clientSecret);
	q.addQueryItem("grant_type", grantType);
	if (grantType == "authorization_code") q.addQueryItem("redirect_uri", kRedirect);
	if (withoutNewSession) q.addQueryItem("without_new_session", "1");
	q.addQueryItem(paramName, paramValue);
	url.setQuery(q);

	const HttpResponse r = httpGet(url);
	if (!r.ok())
	{
		if (error) *error = r.status
			? QStringLiteral("GOG token request failed (HTTP %1)").arg(r.status)
			: QStringLiteral("Could not reach GOG: %1").arg(r.error);
		return false;
	}

	QJsonObject data = QJsonDocument::fromJson(r.body).object();
	if (data["access_token"].toString().isEmpty())
	{
		if (error) *error = QStringLiteral("GOG did not return an access token");
		return false;
	}
	data["loginTime"] = double(QDateTime::currentSecsSinceEpoch());
	root[clientId] = data;
	if (!save(error)) return false;
	out = toCredentials(data);
	return true;
}

bool Auth::loginWithCode(const QString &code, AuthCredentials *out, QString *error)
{
	AuthCredentials creds;
	if (!exchange("authorization_code", "code", code, kClientId, kClientSecret, creds, error)) return false;
	if (out) *out = creds;
	return true;
}

bool Auth::credentials(AuthCredentials *out, QString *error, const QString &clientId, const QString &clientSecret)
{
	const QString cid = clientId.isEmpty() ? kClientId : clientId;
	const QString secret = clientSecret.isEmpty() ? kClientSecret : clientSecret;
	QJsonObject data = root[cid].toObject();
	if (data.isEmpty())
	{
		if (error) *error = QStringLiteral("Not signed in");
		return false;
	}

	const double now = double(QDateTime::currentSecsSinceEpoch());
	const double loginTime = data["loginTime"].toDouble();
	const double expiresIn = data["expires_in"].toVariant().toDouble();
	if (now >= loginTime + expiresIn)
	{
		const QString refresh = data["refresh_token"].toString();
		if (refresh.isEmpty())
		{
			if (error) *error = QStringLiteral("Token expired and no refresh token is available");
			return false;
		}
		AuthCredentials refreshed;
		if (!exchange("refresh_token", "refresh_token", refresh, cid, secret, refreshed, error))
		{
			return false;
		}
		data = root[cid].toObject();
	}

	AuthCredentials creds = toCredentials(data);
	if (!creds.valid())
	{
		if (error) *error = QStringLiteral("Invalid credentials");
		return false;
	}
	if (out) *out = creds;
	return true;
}

bool Auth::gameCredentials(const QString &clientId, const QString &clientSecret,
	AuthCredentials *out, QString *error)
{
	// Reuse a cached (and possibly expired -> refreshed) game token when present.
	if (root.contains(clientId) && !root[clientId].toObject().isEmpty())
	{
		AuthCredentials cached;
		QString ignored;
		if (credentials(&cached, &ignored, clientId, clientSecret))
		{
			if (out) *out = cached;
			return true;
		}
	}

	// Derive a fresh scoped token from the main refresh token.
	AuthCredentials main;
	QString authError;
	if (!credentials(&main, &authError))
	{
		if (error) *error = authError;
		return false;
	}
	if (main.refreshToken.isEmpty())
	{
		if (error) *error = QStringLiteral("No refresh token available");
		return false;
	}

	AuthCredentials scoped;
	if (!exchange("refresh_token", "refresh_token", main.refreshToken, clientId, clientSecret,
		scoped, error, true))
	{
		return false;
	}
	if (out) *out = scoped;
	return true;
}
