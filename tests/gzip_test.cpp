#include "gzip.h"

#include <QCryptographicHash>
#include <QByteArray>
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

static QString md5(const QByteArray &data)
{
	return QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Md5).toHex());
}

int main()
{
	// 1. Round-trip, including the empty-file edge case.
	struct { const char *text; } cases[] = {
		{""},
		{"hello"},
		{"hello world, this is a test of gzip compression for cloud saves"},
		{"The quick brown fox jumps over the lazy dog. The quick brown fox jumps over the lazy dog."},
	};
	for (const auto &c : cases)
	{
		const QByteArray plain(c.text);
		const QByteArray gz = gzipCompress(plain);
		QByteArray back;
		check(gzipDecompress(gz, back, nullptr), "gzip decompress");
		check(back == plain, "gzip round-trip content");
		check(gz.size() >= 2 && quint8(gz.at(0)) == 0x1F && quint8(gz.at(1)) == 0x8B, "gzip magic");
	}

	// 2. Byte-for-byte compatibility with GOG Galaxy / Heroic (Python gzip.compress
	//    level 6, mtime=0). The MD5 of the gzip must match these known values.
	const QByteArray empty = gzipCompress(QByteArray(""));
	check(md5(empty) == "163be0a88c70ca629fd516dbaadad96a", "empty gzip md5 (Galaxy compat)");

	const QByteArray hello = gzipCompress(QByteArray("hello"));
	check(md5(hello) == "3f564a67972542f5b5b4a05a07341e4f", "hello gzip md5 (Galaxy compat)");

	const QByteArray fox = gzipCompress(QByteArray(
		"The quick brown fox jumps over the lazy dog. The quick brown fox jumps over the lazy dog."));
	check(md5(fox) == "9ce0556126be9b818c344bc7c5488193", "fox gzip md5 (Galaxy compat)");

	// 3. Determinism: compressing twice must yield identical bytes.
	check(gzipCompress(hello) == gzipCompress(hello), "gzip deterministic");

	if (failures == 0)
	{
		std::printf("gzip tests passed\n");
		return 0;
	}
	std::printf("%d gzip test(s) failed\n", failures);
	return 1;
}
