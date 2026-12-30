#include "languages.h"

#include <QJsonArray>
#include <cstdio>

static int failures = 0;

static void check(bool cond, const char *what)
{
	if (!cond)
	{
		std::printf("FAIL: %s\n", what);
		++failures;
	}
}

int main()
{
	// By code.
	const Language *l = parseLanguage("en-US");
	check(l && l->code == "en-US", "parse en-US by code");

	// By name (case-insensitive).
	l = parseLanguage("Spanish");
	check(l && l->code == "es-ES", "parse 'Spanish' by name");

	// By deprecated code.
	l = parseLanguage("de");
	check(l && l->code == "de-DE", "parse 'de' by deprecated code");
	l = parseLanguage("zh");
	check(l && l->code == "zh-Hans", "parse 'zh' by deprecated code");

	// Case-insensitive deprecated code.
	l = parseLanguage("ES");
	check(l && l->code == "es-ES", "parse 'ES' case-insensitive");

	// Wildcard and empty -> nullptr.
	check(parseLanguage("*") == nullptr, "parse '*' is null");
	check(parseLanguage("") == nullptr, "parse empty is null");

	// Unknown -> nullptr.
	check(parseLanguage("xx-YY") == nullptr, "parse unknown is null");

	// JSON shape.
	const QJsonObject o = languageToJson(*parseLanguage("es-ES"));
	check(o["code"].toString() == "es-ES", "json code");
	check(o["name"].toString() == "Spanish", "json name");
	check(o["deprecated_codes"].toArray().size() == 1, "json deprecated_codes size");

	if (failures == 0)
	{
		std::printf("languages tests passed\n");
		return 0;
	}
	std::printf("%d language test(s) failed\n", failures);
	return 1;
}
