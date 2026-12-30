#include "languages.h"

#include <QJsonArray>

namespace
{
// Mirrors gogdl's LANGUAGES table (code, name, native name, deprecated codes).
const Language kLanguages[] = {
	{"af-ZA", "Afrikaans", "Afrikaans", {}},
	{"ar", "Arabic", "العربية", {}},
	{"az-AZ", "Azeri", "Azərbaycanılı", {}},
	{"be-BY", "Belarusian", "Беларускі", {"be"}},
	{"bn-BD", "Bengali", "বাং", {"bn_BD"}},
	{"bg-BG", "Bulgarian", "български", {"bg", "bl"}},
	{"bs-BA", "Bosnian", "босански", {}},
	{"ca-ES", "Catalan", "Català", {"ca"}},
	{"cs-CZ", "Czech", "Čeština", {"cz"}},
	{"cy-GB", "Welsh", "Cymraeg", {}},
	{"da-DK", "Danish", "Dansk", {"da"}},
	{"de-DE", "German", "Deutsch", {"de"}},
	{"dv-MV", "Divehi", "ދިވެހިބަސް", {}},
	{"el-GR", "Greek", "ελληνικά", {"gk", "el-GK"}},
	{"en-GB", "British English", "British English", {"en_GB"}},
	{"en-US", "English", "English", {"en"}},
	{"es-ES", "Spanish", "Español", {"es"}},
	{"es-MX", "Latin American Spanish", "Español (AL)", {"es_mx"}},
	{"et-EE", "Estonian", "Eesti", {"et"}},
	{"eu-ES", "Basque", "Euskara", {}},
	{"fa-IR", "Persian", "فارسى", {"fa"}},
	{"fi-FI", "Finnish", "Suomi", {"fi"}},
	{"fo-FO", "Faroese", "Føroyskt", {}},
	{"fr-FR", "French", "Français", {"fr"}},
	{"gl-ES", "Galician", "Galego", {}},
	{"gu-IN", "Gujarati", "ગુજરાતી", {"gu"}},
	{"he-IL", "Hebrew", "עברית", {"he"}},
	{"hi-IN", "Hindi", "हिंदी", {"hi"}},
	{"hr-HR", "Croatian", "Hrvatski", {}},
	{"hu-HU", "Hungarian", "Magyar", {"hu"}},
	{"hy-AM", "Armenian", "Հայերեն", {}},
	{"id-ID", "Indonesian", "Bahasa Indonesia", {}},
	{"is-IS", "Icelandic", "Íslenska", {"is"}},
	{"it-IT", "Italian", "Italiano", {"it"}},
	{"ja-JP", "Japanese", "日本語", {"jp"}},
	{"jv-ID", "Javanese", "ꦧꦱꦗꦮ", {"jv"}},
	{"ka-GE", "Georgian", "ქართული", {}},
	{"kk-KZ", "Kazakh", "Қазақ", {}},
	{"kn-IN", "Kannada", "ಕನ್ನಡ", {}},
	{"ko-KR", "Korean", "한국어", {"ko"}},
	{"kok-IN", "Konkani", "कोंकणी", {}},
	{"ky-KG", "Kyrgyz", "Кыргыз", {}},
	{"la", "Latin", "latine", {}},
	{"lt-LT", "Lithuanian", "Lietuvių", {}},
	{"lv-LV", "Latvian", "Latviešu", {}},
	{"ml-IN", "Malayalam", "മലയാളം", {"ml"}},
	{"mi-NZ", "Maori", "Reo Māori", {}},
	{"mk-MK", "Macedonian", "Mакедонски јазик", {}},
	{"mn-MN", "Mongolian", "Монгол хэл", {}},
	{"mr-IN", "Marathi", "मराठी", {"mr"}},
	{"ms-MY", "Malay", "Bahasa Malaysia", {}},
	{"mt-MT", "Maltese", "Malti", {}},
	{"nb-NO", "Norwegian", "Norsk", {"no"}},
	{"nl-NL", "Dutch", "Nederlands", {"nl"}},
	{"ns-ZA", "Northern Sotho", "Sesotho sa Leboa", {}},
	{"pa-IN", "Punjabi", "ਪੰਜਾਬੀ", {}},
	{"pl-PL", "Polish", "Polski", {"pl"}},
	{"ps-AR", "Pashto", "پښتو", {}},
	{"pt-BR", "Portuguese (Brazilian)", "Português do Brasil", {"br"}},
	{"pt-PT", "Portuguese", "Português", {"pt"}},
	{"ro-RO", "Romanian", "Română", {"ro"}},
	{"ru-RU", "Russian", "Pусский", {"ru"}},
	{"sa-IN", "Sanskrit", "संस्कृत", {}},
	{"sk-SK", "Slovak", "Slovenčina", {"sk"}},
	{"sl-SI", "Slovenian", "Slovenski", {}},
	{"sq-AL", "Albanian", "Shqipe", {}},
	{"sr-SP", "Serbian", "Srpski", {"sb"}},
	{"sv-SE", "Swedish", "Svenska", {"sv"}},
	{"sw-KE", "Kiswahili", "Kiswahili", {}},
	{"ta-IN", "Tamil", "தமிழ்", {"ta_IN"}},
	{"te-IN", "Telugu", "తెలుగు", {"te"}},
	{"th-TH", "Thai", "ไทย", {"th"}},
	{"tl-PH", "Tagalog", "Filipino", {}},
	{"tn-ZA", "Setswana", "Setswana", {}},
	{"tr-TR", "Turkish", "Türkçe", {"tr"}},
	{"tt-RU", "Tatar", "Татар", {}},
	{"uk-UA", "Ukrainian", "Українська", {"uk"}},
	{"ur-PK", "Urdu", "اُردو", {"ur_PK"}},
	{"uz-UZ", "Uzbek", "U'zbek", {}},
	{"vi-VN", "Vietnamese", "Tiếng Việt", {"vi"}},
	{"xh-ZA", "isiXhosa", "isiXhosa", {}},
	{"zh-Hans", "Chinese (Simplified)", "中文(简体)", {"zh_Hans", "zh", "cn"}},
	{"zh-Hant", "Chinese (Traditional)", "中文(繁體)", {"zh_Hant"}},
	{"zu-ZA", "isiZulu", "isiZulu", {}},
};

bool matches(const Language &lang, const QString &value)
{
	if (value.compare(lang.code, Qt::CaseInsensitive) == 0) return true;
	if (value.compare(lang.name, Qt::CaseInsensitive) == 0) return true;
	for (const QString &code : lang.deprecatedCodes)
	{
		if (value.compare(code, Qt::CaseInsensitive) == 0) return true;
	}
	return false;
}
} // namespace

const Language *parseLanguage(const QString &value)
{
	if (value == "*" || value.isEmpty()) return nullptr;
	for (const Language &lang : kLanguages)
	{
		if (matches(lang, value)) return &lang;
	}
	return nullptr;
}

QJsonObject languageToJson(const Language &lang)
{
	return QJsonObject{
		{"code", lang.code},
		{"name", lang.name},
		{"native_name", lang.nativeName},
		{"deprecated_codes", QJsonArray::fromStringList(lang.deprecatedCodes)},
	};
}
