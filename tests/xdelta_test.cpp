#include "xdelta.h"

#include <QDir>
#include <QFile>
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

static QByteArray readFile(const QString &path)
{
	QFile f(path);
	if (!f.open(QIODevice::ReadOnly)) return {};
	return f.readAll();
}

int main(int argc, char **argv)
{
	if (argc < 2)
	{
		std::fprintf(stderr, "usage: xdelta-test <fixtures-dir>\n");
		return 2;
	}
	const QString dir = QString::fromLocal8Bit(argv[1]);

	const QByteArray source = readFile(dir + "/source.bin");
	const QByteArray target = readFile(dir + "/target.bin");
	const QByteArray delta = readFile(dir + "/delta.bin");
	const QByteArray other = readFile(dir + "/other.bin");
	const QByteArray truncatedSource = readFile(dir + "/truncated.bin");

	check(!source.isEmpty() && !target.isEmpty() && !delta.isEmpty(), "fixtures loaded");

	// 1. A valid patch must reproduce the target exactly.
	{
		QByteArray out;
		QString err;
		const bool ok = applyVcdiffPatch(source, delta, out, &err);
		check(ok, "valid patch applies");
		check(out == target, "valid patch produces target");
		if (!ok) std::printf("  err: %s\n", err.toUtf8().constData());
	}

	// 2. A source that is too short must fail cleanly.
	{
		QByteArray out;
		QString err;
		check(!applyVcdiffPatch(truncatedSource, delta, out, &err), "truncated source fails");
	}

	// 3. A truncated delta must fail cleanly.
	{
		QByteArray out;
		QString err;
		check(!applyVcdiffPatch(source, delta.left(10), out, &err), "truncated delta fails");
	}

	// 4. Non-VCDIFF input must fail cleanly.
	{
		QByteArray out;
		QString err;
		check(!applyVcdiffPatch(source, QByteArray("hello world, not vcdiff"), out, &err), "non-vcdiff fails");
	}

	if (failures == 0)
	{
		std::printf("xdelta tests passed\n");
		return 0;
	}
	std::printf("%d xdelta test(s) failed\n", failures);
	return 1;
}
