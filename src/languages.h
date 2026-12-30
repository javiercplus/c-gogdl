#pragma once
#include <QJsonObject>
#include <QString>
#include <QStringList>

struct Language
{
	QString code;
	QString name;
	QString nativeName;
	QStringList deprecatedCodes;
};

// Returns the language matching `value` (by code, name or deprecated code,
// case-insensitively), or nullptr when `value` is "*" or unknown.
const Language *parseLanguage(const QString &value);

QJsonObject languageToJson(const Language &lang);
