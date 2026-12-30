#include "content.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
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
	// supportAppRelativePath extracts `<pid>/app/<rel>` and rejects non-app or unsafe paths.
	check(supportAppRelativePath("1435829353/app/dosbox_daggerfall.conf") == "dosbox_daggerfall.conf",
		"support app conf at root");
	check(supportAppRelativePath("1435829353\\App\\Sub\\file.cfg") == "Sub/file.cfg",
		"support app nested case-insensitive");
	check(supportAppRelativePath("1435829353/support/foo.txt").isEmpty(),
		"support non-app ignored");
	check(supportAppRelativePath("app/dosbox.conf").isEmpty(),
		"support missing product prefix ignored");
	check(supportAppRelativePath("1435829353/app/../outside.txt").isEmpty(),
		"support path traversal rejected");
	check(supportAppRelativePath("1435829353/app/").isEmpty(),
		"support empty relative path rejected");

	// resolveCaseInsensitivePath finds files and directories despite casing mismatches.
	QTemporaryDir tmp;
	check(tmp.isValid(), "temporary dir valid");
	if (tmp.isValid())
	{
		const QDir root(tmp.path());
		check(root.mkpath("DOSBOX"), "create DOSBOX dir");
		QFile exe(root.filePath("DOSBOX/DOSBox.exe"));
		check(exe.open(QIODevice::WriteOnly), "create DOSBox.exe");
		exe.close();

		const QString resolvedExe = resolveCaseInsensitivePath(tmp.path(), "dosbox\\dosbox.exe");
		check(resolvedExe == root.filePath("DOSBOX/DOSBox.exe"),
			"resolve DOSBox.exe case-insensitively");

		const QString resolvedDir = resolveCaseInsensitivePath(tmp.path(), "dosbox");
		check(resolvedDir == root.filePath("DOSBOX"),
			"resolve DOSBOX dir case-insensitively");

		const QString missing = resolveCaseInsensitivePath(tmp.path(), "dosbox/missing.exe");
		check(missing == root.filePath("dosbox/missing.exe"),
			"missing path falls back to exact join");
	}

	if (failures == 0)
	{
		std::printf("content tests passed\n");
		return 0;
	}
	std::printf("%d content test(s) failed\n", failures);
	return 1;
}
