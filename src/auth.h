#pragma once
#include <QJsonObject>
#include <QString>

struct AuthCredentials
{
	QString accessToken;
	QString refreshToken;
	QString userId;
	double expiresIn = 0;
	double loginTime = 0;
	QJsonObject raw;

	bool valid() const { return !accessToken.isEmpty(); }
};

class Auth
{
public:
	explicit Auth(const QString &configPath);

	// Exchanges an authorization code and stores the resulting tokens.
	bool loginWithCode(const QString &code, AuthCredentials *out = nullptr, QString *error = nullptr);

	// Returns valid credentials, refreshing the token when needed.
	bool credentials(AuthCredentials *out, QString *error = nullptr,
		const QString &clientId = {}, const QString &clientSecret = {});

	QString configPath() const { return path; }

	static QString defaultConfigPath();

private:
	void load();
	bool save(QString *error = nullptr);
	bool exchange(const QString &grantType, const QString &paramName, const QString &paramValue,
		const QString &clientId, const QString &clientSecret, AuthCredentials &out, QString *error);

	QString path;
	QJsonObject root;
};
