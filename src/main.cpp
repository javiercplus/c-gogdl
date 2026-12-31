#include "auth.h"
#include "content.h"
#include "dependencies.h"
#include "imports.h"
#include "languages.h"
#include "saves.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QProcessEnvironment>
#include <QTextStream>

#include <cstdio>
#include <limits>

namespace
{
struct Cli
{
	QString authPath = Auth::defaultConfigPath();
	QString command;
	QStringList args;
};

struct CliOption
{
	bool takesValue = true;
	std::function<bool(const QString &value, QString *error)> set;
};

using OptionTable = QHash<QString, CliOption>;

void addOption(OptionTable &table, const QStringList &names, CliOption option)
{
	for (const QString &name : names) table.insert(name, option);
}

void valueOption(OptionTable &table, const QStringList &names, QString &target)
{
	addOption(table, names, {true, [&target](const QString &v, QString *)
	{
		target = v;
		return true;
	}});
}

void intOption(OptionTable &table, const QStringList &names, int &target,
	int minValue = std::numeric_limits<int>::min())
{
	addOption(table, names, {true, [&target, names, minValue](const QString &v, QString *error)
	{
		bool ok = false;
		const int n = v.toInt(&ok);
		if (!ok || n < minValue)
		{
			if (error) *error = QStringLiteral("Invalid value for %1: %2").arg(names.first(), v);
			return false;
		}
		target = n;
		return true;
	}});
}

void flagOption(OptionTable &table, const QStringList &names, bool &target, bool value = true)
{
	addOption(table, names, {false, [&target, value](const QString &, QString *)
	{
		target = value;
		return true;
	}});
}

void ignoreOption(OptionTable &table, const QStringList &names)
{
	addOption(table, names, {true, [](const QString &, QString *) { return true; }});
}

bool parseOptions(const QStringList &args, const OptionTable &table,
	QStringList &positionals, QStringList *passthrough, QString *error)
{
	for (int i = 0; i < args.size(); ++i)
	{
		const QString arg = args.at(i);
		if (arg == "--" && passthrough)
		{
			for (int n = i + 1; n < args.size(); ++n) passthrough->append(args.at(n));
			break;
		}
		const auto it = table.constFind(arg);
		if (it == table.constEnd())
		{
			if (arg.startsWith('-'))
			{
				if (error) *error = QStringLiteral("Unknown option: %1").arg(arg);
				return false;
			}
			positionals << arg;
			continue;
		}
		QString value;
		if (it->takesValue)
		{
			if (i + 1 >= args.size())
			{
				if (error) *error = QStringLiteral("Missing value for %1").arg(arg);
				return false;
			}
			value = args.at(++i);
		}
		if (!it->set(value, error)) return false;
	}
	return true;
}

OptionTable commonOptions(InfoOptions &opts)
{
	OptionTable table;
	valueOption(table, {"--platform", "--os"}, opts.platform);
	valueOption(table, {"--lang", "-l"}, opts.language);
	valueOption(table, {"--build", "-b"}, opts.build);
	valueOption(table, {"--branch"}, opts.branch);
	valueOption(table, {"--password"}, opts.password);
	flagOption(table, {"--with-dlcs"}, opts.dlcs, true);
	flagOption(table, {"--skip-dlcs"}, opts.dlcs, false);
	valueOption(table, {"--dlcs"}, opts.dlcsList);
	flagOption(table, {"--dlc-only"}, opts.dlcOnly);
	return table;
}

void usage()
{
	QTextStream out(stdout);
	out << "c-gogdl 0.1.0\n"
		<< "Usage:\n"
		<< "  c-gogdl [--auth-config-path PATH] auth [--code CODE] [--client-id ID] [--client-secret SECRET]\n"
		<< "  c-gogdl [--auth-config-path PATH] info <id> [--platform windows|osx|linux] [--lang en-US]\n"
		<< "         [--build ID] [--branch NAME] [--password PASS]\n"
		<< "  c-gogdl [--auth-config-path PATH] download <id> --path DIR [--support DIR]\n"
		<< "         [--platform windows|osx|linux] [--lang en-US] [--build ID] [--branch NAME]\n"
		<< "         [--password PASS] [--workers N] [--skip-dlcs] [--verify]\n"
		<< "  c-gogdl repair <id> --path DIR [--platform ...] [--lang ...]\n"
		<< "  c-gogdl launch <install-path> <id> --platform windows|osx|linux\n"
		<< "         [--wine BIN] [--wine-prefix DIR] [--wrapper CMD] [--no-wine]\n"
		<< "         [--override-exe EXE] [--prefer-task N] [-- extra args...]\n"
		<< "  c-gogdl save-sync <id> --path DIR [--platform windows|osx|linux]\n"
		<< "         [--dirname NAME] [--timestamp TS] [--prefer ACTION]\n"
		<< "  c-gogdl save-clear <id> [--platform windows|osx|linux] [--dirname NAME]\n"
		<< "  c-gogdl lang-match --language LANG\n"
		<< "  c-gogdl import --path DIR\n"
		<< "  c-gogdl redist --ids a,b,c --path DIR [--workers N]\n";
}

int syntaxError(const QString &message)
{
	QTextStream(stderr) << message << "\n";
	return 2;
}

bool checkPositionals(const QStringList &positionals, int min, int max, const QString &what,
	QString *error)
{
	if (positionals.size() < min)
	{
		if (error) *error = what;
		return false;
	}
	if (positionals.size() > max)
	{
		if (error) *error = "Unexpected argument: " + positionals.at(max);
		return false;
	}
	return true;
}

int cmdAuth(Cli &cli)
{
	QString code, clientId, clientSecret;
	OptionTable table;
	valueOption(table, {"--code"}, code);
	valueOption(table, {"--client-id"}, clientId);
	valueOption(table, {"--client-secret"}, clientSecret);

	QStringList positionals;
	QString error;
	if (!parseOptions(cli.args, table, positionals, nullptr, &error)) return syntaxError(error);
	if (!checkPositionals(positionals, 0, 0, {}, &error)) return syntaxError(error);

	Auth auth(cli.authPath);
	if (!code.isEmpty())
	{
		AuthCredentials creds;
		if (!auth.loginWithCode(code, &creds, &error))
		{
			QTextStream(stderr) << error << "\n";
			return 1;
		}
		QTextStream(stdout) << QJsonDocument(creds.raw).toJson(QJsonDocument::Compact) << "\n";
		return 0;
	}

	AuthCredentials creds;
	if (!auth.credentials(&creds, &error, clientId, clientSecret))
	{
		QTextStream(stdout) << "null\n";
		if (!error.isEmpty()) QTextStream(stderr) << error << "\n";
		return 1;
	}
	QTextStream(stdout) << QJsonDocument(creds.raw).toJson(QJsonDocument::Compact) << "\n";
	return 0;
}

int cmdInfo(Cli &cli)
{
	InfoOptions opts;
	QStringList positionals;
	QString error;
	if (!parseOptions(cli.args, commonOptions(opts), positionals, nullptr, &error)) return syntaxError(error);
	if (!checkPositionals(positionals, 1, 1, "info: missing game id", &error)) return syntaxError(error);
	opts.gameId = positionals.first();

	Auth auth(cli.authPath);
	QJsonObject info;
	if (!getInfo(opts, auth, &info, &error))
	{
		QTextStream(stderr) << error << "\n";
		return 1;
	}
	QTextStream(stdout) << QJsonDocument(info).toJson(QJsonDocument::Compact) << "\n";
	return 0;
}

int cmdDownloadLike(Cli &cli, bool forceVerify)
{
	DownloadOptions opts;
	OptionTable table = commonOptions(opts);
	valueOption(table, {"--path", "-p"}, opts.path);
	valueOption(table, {"--support"}, opts.support);
	intOption(table, {"--workers", "--max-workers"}, opts.workers, 1);
	flagOption(table, {"--verify"}, opts.verify);
	ignoreOption(table, {"--force-gen"});

	QStringList positionals;
	QString error;
	if (!parseOptions(cli.args, table, positionals, nullptr, &error)) return syntaxError(error);
	if (!checkPositionals(positionals, 1, 1, "download: missing game id", &error)) return syntaxError(error);
	opts.gameId = positionals.first();
	if (opts.path.isEmpty()) return syntaxError("download: missing --path");
	opts.verify = opts.verify || forceVerify;

	Auth auth(cli.authPath);
	if (!downloadGame(opts, auth, &error))
	{
		QTextStream(stderr) << error << "\n";
		return 1;
	}
	return 0;
}

int cmdDownload(Cli &cli) { return cmdDownloadLike(cli, false); }
int cmdRepair(Cli &cli) { return cmdDownloadLike(cli, true); }

OptionTable saveOptions(SaveOptions &opts)
{
	OptionTable table;
	valueOption(table, {"--platform", "--os"}, opts.platform);
	valueOption(table, {"--path", "-p"}, opts.path);
	valueOption(table, {"--dirname", "--name"}, opts.dirname);
	valueOption(table, {"--timestamp", "--ts"}, opts.timestamp);
	valueOption(table, {"--prefer"}, opts.preferAction);
	addOption(table, {"--force-download"}, {false, [&](const QString &, QString *) { opts.preferAction = "forcedownload"; return true; }});
	addOption(table, {"--force-upload"}, {false, [&](const QString &, QString *) { opts.preferAction = "forceupload"; return true; }});
	addOption(table, {"--skip-upload"}, {false, [&](const QString &, QString *) { opts.preferAction = "download"; return true; }});
	addOption(table, {"--skip-download"}, {false, [&](const QString &, QString *) { opts.preferAction = "upload"; return true; }});
	return table;
}

int cmdSaveSync(Cli &cli)
{
	SaveOptions opts;
	QStringList positionals;
	QString error;
	if (!parseOptions(cli.args, saveOptions(opts), positionals, nullptr, &error)) return syntaxError(error);
	if (opts.path.isEmpty() && positionals.size() == 2)
	{
		opts.path = positionals.at(0);
		opts.gameId = positionals.at(1);
	}
	else
	{
		if (!checkPositionals(positionals, 1, 1, "save-sync: missing game id", &error)) return syntaxError(error);
		opts.gameId = positionals.first();
	}
	if (opts.path.isEmpty()) return syntaxError("save-sync: missing --path");

	Auth auth(cli.authPath);
	if (!saveSync(opts, auth, &error))
	{
		QTextStream(stderr) << error << "\n";
		return 1;
	}
	QTextStream(stdout) << QJsonDocument(QJsonObject{{{"timestamp", double(QDateTime::currentSecsSinceEpoch())}}})
						.toJson(QJsonDocument::Compact) << "\n";
	return 0;
}

int cmdSaveClear(Cli &cli)
{
	SaveOptions opts;
	QStringList positionals;
	QString error;
	if (!parseOptions(cli.args, saveOptions(opts), positionals, nullptr, &error)) return syntaxError(error);
	if (!checkPositionals(positionals, 1, 1, "save-clear: missing game id", &error)) return syntaxError(error);
	opts.gameId = positionals.first();

	Auth auth(cli.authPath);
	if (!saveClear(opts, auth, &error))
	{
		QTextStream(stderr) << error << "\n";
		return 1;
	}
	return 0;
}

int cmdLangMatch(Cli &cli)
{
	QString language;
	OptionTable table;
	valueOption(table, {"--language", "--lang", "-l"}, language);

	QStringList positionals;
	QString error;
	if (!parseOptions(cli.args, table, positionals, nullptr, &error)) return syntaxError(error);
	if (!checkPositionals(positionals, 0, 0, {}, &error)) return syntaxError(error);

	const Language *lang = parseLanguage(language);
	const QJsonObject out = lang ? languageToJson(*lang) : QJsonObject();
	QTextStream(stdout) << QJsonDocument(out).toJson(QJsonDocument::Compact) << "\n";
	return 0;
}

int cmdImport(Cli &cli)
{
	QString path;
	OptionTable table;
	valueOption(table, {"--path", "-p"}, path);

	QStringList positionals;
	QString error;
	if (!parseOptions(cli.args, table, positionals, nullptr, &error)) return syntaxError(error);
	if (!checkPositionals(positionals, 0, 0, {}, &error)) return syntaxError(error);
	if (path.isEmpty()) return syntaxError("import: missing --path");

	QJsonObject info;
	if (!importInfo(path, &info, &error))
	{
		QTextStream(stderr) << error << "\n";
		return 1;
	}
	QTextStream(stdout) << QJsonDocument(info).toJson(QJsonDocument::Compact) << "\n";
	return 0;
}

int cmdRedist(Cli &cli)
{
	DependencyOptions opts;
	QString ids;
	OptionTable table;
	valueOption(table, {"--ids"}, ids);
	valueOption(table, {"--path", "-p"}, opts.path);
	intOption(table, {"--workers", "--max-workers"}, opts.workers, 1);

	QStringList positionals;
	QString error;
	if (!parseOptions(cli.args, table, positionals, nullptr, &error)) return syntaxError(error);
	if (!checkPositionals(positionals, 0, 0, {}, &error)) return syntaxError(error);
	if (ids.isEmpty()) return syntaxError("redist: missing --ids");
	if (opts.path.isEmpty()) return syntaxError("redist: missing --path");
	opts.ids = ids.split(',', Qt::SkipEmptyParts);

	Auth auth(cli.authPath);
	if (!downloadDependencies(opts, auth, &error))
	{
		QTextStream(stderr) << error << "\n";
		return 1;
	}
	return 0;
}

struct LaunchOptions
{
	QString path, id, platform = "windows";
	QString wine, winePrefix, wrapper, overrideExe;
	int preferTask = -1;
	bool noWine = false;
	QStringList extra;
};

OptionTable launchOptions(LaunchOptions &opts)
{
	OptionTable table;
	valueOption(table, {"--platform", "--os"}, opts.platform);
	valueOption(table, {"--wine"}, opts.wine);
	valueOption(table, {"--wine-prefix"}, opts.winePrefix);
	valueOption(table, {"--wrapper"}, opts.wrapper);
	valueOption(table, {"--override-exe"}, opts.overrideExe);
	intOption(table, {"--prefer-task"}, opts.preferTask);
	flagOption(table, {"--no-wine"}, opts.noWine);
	return table;
}

bool resolveLinuxExecutable(const LaunchOptions &opts, QString &executable, QString *error)
{
	const QString start = QDir(opts.path).filePath("start.sh");
	const QFileInfo info(start);
	if (!info.exists())
	{
		if (error) *error = "start.sh not found in " + opts.path;
		return false;
	}
	if (!info.isExecutable())
	{
		QFile::setPermissions(start, info.permissions()
			| QFileDevice::ExeOwner | QFileDevice::ExeGroup | QFileDevice::ExeOther);
	}
	executable = start;
	return true;
}

QJsonObject pickPlayTask(const QJsonArray &tasks, int preferred)
{
	if (preferred >= 0 && preferred < tasks.size()) return tasks.at(preferred).toObject();
	for (const auto &v : tasks)
	{
		if (v.toObject()["isPrimary"].toBool()) return v.toObject();
	}
	return tasks.first().toObject();
}

bool resolveGameExecutable(const LaunchOptions &opts, QString &executable, QString &workingDir,
	QStringList &gameArgs, QString *error)
{
	const QString filename = "goggame-" + opts.id + ".info";
	const QString infoPath = opts.platform == "osx"
		? QDir(opts.path).filePath("Contents/Resources/" + filename)
		: QDir(opts.path).filePath(filename);
	QFile f(infoPath);
	if (!f.open(QIODevice::ReadOnly))
	{
		if (error) *error = "Game info file not found: " + infoPath;
		return false;
	}
	const QJsonObject info = QJsonDocument::fromJson(f.readAll()).object();
	const QJsonArray tasks = info["playTasks"].toArray();
	if (tasks.isEmpty())
	{
		if (error) *error = "No play tasks in " + infoPath;
		return false;
	}
	const QJsonObject task = pickPlayTask(tasks, opts.preferTask);
	if (task["type"].toString() == "URLTask")
	{
		if (error) *error = "URL play tasks are not supported";
		return false;
	}

	QString rel = task["path"].toString();
	rel.replace('\\', '/');
	executable = opts.overrideExe.isEmpty()
		? resolveCaseInsensitivePath(opts.path, rel)
		: opts.overrideExe;

	QString relWork = task["workingDir"].toString();
	if (!relWork.isEmpty())
	{
		relWork.replace('\\', '/');
		workingDir = resolveCaseInsensitivePath(opts.path, relWork);
	}
	QString rawArgs = task["arguments"].toString();
	if (opts.overrideExe.isEmpty() && !rawArgs.isEmpty())
	{
		rawArgs.replace('\\', '/');
		gameArgs << QProcess::splitCommand(rawArgs);
	}
	return true;
}

int cmdLaunch(Cli &cli)
{
	LaunchOptions opts;
	QStringList positionals;
	QString error;
	if (!parseOptions(cli.args, launchOptions(opts), positionals, &opts.extra, &error))
	{
		return syntaxError(error);
	}
	if (!checkPositionals(positionals, 2, std::numeric_limits<int>::max(),
		"launch: expected <install-path> <game-id>", &error))
	{
		return syntaxError(error);
	}
	opts.path = positionals.at(0);
	opts.id = positionals.at(1);
	for (int i = 2; i < positionals.size(); ++i) opts.extra << positionals.at(i);

	QString executable;
	QString workingDir = opts.path;
	QStringList gameArgs;
	const bool resolved = opts.platform == "linux"
		? resolveLinuxExecutable(opts, executable, &error)
		: resolveGameExecutable(opts, executable, workingDir, gameArgs, &error);
	if (!resolved)
	{
		QTextStream(stderr) << error << "\n";
		return 1;
	}

	QStringList command = QProcess::splitCommand(opts.wrapper);
	if (opts.platform == "windows" && !opts.noWine && !opts.wine.isEmpty()) command << opts.wine;
	command << executable << gameArgs << opts.extra;

	QTextStream(stdout) << "Launch command: [" << command.join(", ") << "]\n";
	std::fflush(stdout);

	if (!QDir(workingDir).exists())
	{
		QTextStream(stderr) << "Working directory not found: " << workingDir << "\n";
		return 1;
	}

	QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
	if (!opts.winePrefix.isEmpty()) env.insert("WINEPREFIX", opts.winePrefix);

	QProcess process;
	process.setWorkingDirectory(workingDir);
	process.setProcessEnvironment(env);
	process.setProcessChannelMode(QProcess::ForwardedChannels);
	process.start(command.first(), command.mid(1));
	if (!process.waitForStarted(10000))
	{
		QTextStream(stderr) << "Failed to start: " << process.errorString() << "\n";
		return 1;
	}
	process.waitForFinished(-1);
	return process.exitStatus() == QProcess::NormalExit ? process.exitCode() : 1;
}
} // namespace

int main(int argc, char **argv)
{
	QCoreApplication app(argc, argv);
	app.setApplicationName("c-gogdl");
	app.setOrganizationName("qartridge");

	QStringList raw = app.arguments().mid(1);
	Cli cli;
	for (int i = 0; i < raw.size();)
	{
		if (raw.at(i) == "--auth-config-path")
		{
			if (i + 1 >= raw.size()) return syntaxError("Missing value for --auth-config-path");
			cli.authPath = raw.at(i + 1);
			raw.remove(i, 2);
			continue;
		}
		++i;
	}
	if (raw.isEmpty())
	{
		usage();
		return 2;
	}
	cli.command = raw.takeFirst();
	cli.args = raw;

	if (cli.command == "--help" || cli.command == "-h" || cli.command == "help")
	{
		usage();
		return 0;
	}

	using Handler = int (*)(Cli &);
	static const QHash<QString, Handler> commands{
		{"auth", cmdAuth},
		{"info", cmdInfo},
		{"download", cmdDownload},
		{"update", cmdDownload},
		{"repair", cmdRepair},
		{"launch", cmdLaunch},
		{"save-sync", cmdSaveSync},
		{"save-clear", cmdSaveClear},
		{"lang-match", cmdLangMatch},
		{"import", cmdImport},
		{"redist", cmdRedist},
		{"dependencies", cmdRedist},
	};
	const auto handler = commands.constFind(cli.command);
	if (handler == commands.constEnd())
	{
		QTextStream(stderr) << "Unknown command: " << cli.command << "\n";
		usage();
		return 2;
	}
	return (*handler)(cli);
}
