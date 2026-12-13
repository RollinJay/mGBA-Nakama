/* SPDX-License-Identifier: MIT
 * Part of netplay-servers (ProgramInstaller.h). */
#include "ProgramInstaller.h"

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QStandardPaths>
#include <QSysInfo>
#include <QUrl>

const ProgramInstaller::Asset ProgramInstaller::ASSETS[] = {
	{ "nakama", "linux-amd64",
	  "https://github.com/heroiclabs/nakama/releases/download/v3.41.0/nakama-3.41.0-linux-amd64.tar.gz",
	  "71aea14384b097e043917d0b1e8c3799594064acbab01853e71ea10d80624ce2", false },
	{ "nakama", "linux-arm64",
	  "https://github.com/heroiclabs/nakama/releases/download/v3.41.0/nakama-3.41.0-linux-arm64.tar.gz",
	  "91cbd3cfb1e65e50ed61eb2d09a189ee56befcec015ca449df4a7138f533b63d", false },
	{ "nakama", "darwin-amd64",
	  "https://github.com/heroiclabs/nakama/releases/download/v3.41.0/nakama-3.41.0-darwin-amd64.tar.gz",
	  "36c7e9bd768cc358cc8c7731dc92afe1a4510e9a645aa12fd559f2b7ae400944", false },
	{ "nakama", "darwin-arm64",
	  "https://github.com/heroiclabs/nakama/releases/download/v3.41.0/nakama-3.41.0-darwin-arm64.tar.gz",
	  "2b47bf935474df81bebc1b24a563ae579d5c93c0ec16eb673aa37480f1f0393e", false },
	{ "nakama", "windows-amd64",
	  "https://github.com/heroiclabs/nakama/releases/download/v3.41.0/nakama-3.41.0-windows-amd64.tar.gz",
	  "9ff754c2750d9e8c11916f59fe6b2b07b6a6c514f8f4a9c96fc27f5df0049890", false },
	{ "nakama", "windows-arm64",
	  "https://github.com/heroiclabs/nakama/releases/download/v3.41.0/nakama-3.41.0-windows-amd64.tar.gz",
	  "9ff754c2750d9e8c11916f59fe6b2b07b6a6c514f8f4a9c96fc27f5df0049890", false },
	{ "postgresql", "linux-amd64",
	  "https://repo1.maven.org/maven2/io/zonky/test/postgres/embedded-postgres-binaries-linux-amd64/17.12.0/embedded-postgres-binaries-linux-amd64-17.12.0.jar",
	  "7a8951dc117490f2d4161600836c8b1055306aff86e0a472aad55457651e5cbd", true },
	{ "postgresql", "linux-arm64",
	  "https://repo1.maven.org/maven2/io/zonky/test/postgres/embedded-postgres-binaries-linux-arm64v8/17.12.0/embedded-postgres-binaries-linux-arm64v8-17.12.0.jar",
	  "b1b880df7027b711852b6fb64d8ceb4d149e1d02bc5fc7665b6af881c64d0fdc", true },
	{ "postgresql", "darwin-amd64",
	  "https://repo1.maven.org/maven2/io/zonky/test/postgres/embedded-postgres-binaries-darwin-amd64/17.12.0/embedded-postgres-binaries-darwin-amd64-17.12.0.jar",
	  "aa639f96ffc1358a6191364835d93a8739289cee01d95ff1eab54ffe365625a8", true },
	{ "postgresql", "darwin-arm64",
	  "https://repo1.maven.org/maven2/io/zonky/test/postgres/embedded-postgres-binaries-darwin-arm64v8/17.12.0/embedded-postgres-binaries-darwin-arm64v8-17.12.0.jar",
	  "31fcf0b329fa909e050c1bc615bdb0fd6180add1043c2612f5acd5a086449c0b", true },
	{ "postgresql", "windows-amd64",
	  "https://repo1.maven.org/maven2/io/zonky/test/postgres/embedded-postgres-binaries-windows-amd64/17.12.0/embedded-postgres-binaries-windows-amd64-17.12.0.jar",
	  "bebadbe868ed53adb1c12033a381e41005915205ea9fedaa2349f5467fa7016b", true },
	{ "postgresql", "windows-arm64",
	  "https://repo1.maven.org/maven2/io/zonky/test/postgres/embedded-postgres-binaries-windows-amd64/17.12.0/embedded-postgres-binaries-windows-amd64-17.12.0.jar",
	  "bebadbe868ed53adb1c12033a381e41005915205ea9fedaa2349f5467fa7016b", true },
	{ nullptr, nullptr, nullptr, nullptr, false },
};

namespace {

QString systemName() {
	QString cpu = QSysInfo::currentCpuArchitecture();
	QString arch = cpu == QLatin1String("x86_64") ? QStringLiteral("amd64") : cpu == QLatin1String("arm64") ? QStringLiteral("arm64") : QString();
#if defined(Q_OS_WIN)
	QString os = QStringLiteral("windows");
#elif defined(Q_OS_MACOS)
	QString os = QStringLiteral("darwin");
#elif defined(Q_OS_LINUX)
	QString os = QStringLiteral("linux");
#else
	QString os;
#endif
	return arch.isEmpty() || os.isEmpty() ? QString() : os + QLatin1Char('-') + arch;
}

QString exe(const QString& name) {
#ifdef Q_OS_WIN
	return name + QStringLiteral(".exe");
#else
	return name;
#endif
}

/* The system's tar: on Windows the one it ships, not another program of that name that
 * happens to be in the PATH (Git's does not read zip files). */
QString tar() {
#ifdef Q_OS_WIN
	return QDir(qEnvironmentVariable("SystemRoot", QStringLiteral("C:/Windows"))).filePath(QStringLiteral("System32/tar.exe"));
#else
	return QStringLiteral("tar");
#endif
}

}

ProgramInstaller::ProgramInstaller(const QString& folder, QObject* parent)
	: QObject(parent)
	, m_folder(folder) {
}

ProgramInstaller::~ProgramInstaller() {
	m_running = false;
	if (m_process) {
		m_process->disconnect(this);
		m_process->kill();
		m_process->waitForFinished(2000);
	}
	if (m_reply) {
		m_reply->disconnect(this);
		m_reply->abort();
	}
	delete m_file;
}

const ProgramInstaller::Asset* ProgramInstaller::asset(const QString& program) {
	QString system = systemName();
	for (const Asset* a = ASSETS; a->program; ++a) {
		if (program == QLatin1String(a->program) && system == QLatin1String(a->system)) {
			return a;
		}
	}
	return nullptr;
}

bool ProgramInstaller::supported() {
	return asset(QStringLiteral("nakama")) && asset(QStringLiteral("postgresql"));
}

QString ProgramInstaller::nakama() const {
	QString path = QDir(m_folder).filePath(QStringLiteral("nakama/") + exe(QStringLiteral("nakama")));
	return QFileInfo(path).isExecutable() ? path : QString();
}

QString ProgramInstaller::postgresFolder() const {
	QDir bin(QDir(m_folder).filePath(QStringLiteral("postgresql/bin")));
	return QFileInfo(bin.filePath(exe(QStringLiteral("initdb")))).isExecutable() ? bin.path() : QString();
}

void ProgramInstaller::install() {
	if (m_running) {
		return;
	}
	m_running = true;
	next();
}

void ProgramInstaller::cancel() {
	if (!m_running) {
		return;
	}
	end(false, tr("Cancelled."));
}

void ProgramInstaller::end(bool ok, const QString& error) {
	m_running = false;
	if (m_reply) {
		m_reply->disconnect(this);
		m_reply->abort();
		m_reply->deleteLater();
		m_reply = nullptr;
	}
	if (m_process) {
		m_process->disconnect(this);
		m_process->kill();
		m_process->deleteLater();
		m_process = nullptr;
	}
	if (m_file) {
		m_file->remove();
		delete m_file;
		m_file = nullptr;
	}
	emit finished(ok, error);
}

void ProgramInstaller::next() {
	for (const char* program : { "nakama", "postgresql" }) {
		bool there = program[0] == 'n' ? !nakama().isEmpty() : !postgresFolder().isEmpty();
		if (there) {
			continue;
		}
		const Asset* a = asset(QLatin1String(program));
		if (!a) {
			end(false, tr("There is no download of %1 for this computer; install it yourself.").arg(QLatin1String(program)));
			return;
		}
		download(*a);
		return;
	}
	end(true);
}

void ProgramInstaller::download(const Asset& a) {
	QString name = QLatin1String(a.program);
	if (!QDir().mkpath(m_folder)) {
		end(false, tr("Cannot create %1.").arg(QDir::toNativeSeparators(m_folder)));
		return;
	}
	m_file = new QFile(QDir(m_folder).filePath(name + QStringLiteral(".download")));
	if (!m_file->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		end(false, m_file->errorString());
		return;
	}
	m_hash.reset();
	if (!m_http) {
		m_http = new QNetworkAccessManager(this);
	}
	QNetworkRequest request{ QUrl(QLatin1String(a.url)) };
#if (QT_VERSION >= QT_VERSION_CHECK(5, 9, 0))
	request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
#endif
	m_reply = m_http->get(request);
	emit progress(tr("Downloading %1...").arg(name));
	connect(m_reply, &QNetworkReply::readyRead, this, [this]() {
		QByteArray data = m_reply->readAll();
		m_hash.addData(data);
		if (m_file->write(data) != data.size()) {
			end(false, m_file->errorString());
		}
	});
	connect(m_reply, &QNetworkReply::downloadProgress, this, [this, name](qint64 done, qint64 total) {
		if (total > 0) {
			emit progress(tr("Downloading %1: %2 of %3 MB").arg(name).arg(done / 1048576).arg(total / 1048576));
		}
	});
	const Asset* asset = &a;
	connect(m_reply, &QNetworkReply::finished, this, [this, asset, name]() {
		QNetworkReply* reply = m_reply;
		m_reply = nullptr;
		reply->deleteLater();
		if (reply->error() != QNetworkReply::NoError) {
			end(false, tr("Cannot download %1: %2").arg(name, reply->errorString()));
			return;
		}
		QByteArray rest = reply->readAll();
		m_hash.addData(rest);
		m_file->write(rest);
		if (!m_file->flush()) {
			end(false, m_file->errorString());
			return;
		}
		if (m_hash.result().toHex() != QByteArray(asset->sha256)) {
			end(false, tr("The download of %1 is not the file it should be (its SHA-256 differs), so it was deleted.").arg(name));
			return;
		}
		m_file->close();
		unpack(*asset);
	});
}

void ProgramInstaller::unpack(const Asset& a) {
	QString name = QLatin1String(a.program);
	emit progress(tr("Unpacking %1...").arg(name));
	QDir folder(m_folder);
	QString building = folder.filePath(name + QStringLiteral(".new"));
	QDir(building).removeRecursively();
	QDir().mkpath(building);
	QString archive = QFileInfo(m_file->fileName()).absoluteFilePath();
	auto install = [this, name, building](bool ok) {
		QDir folder(m_folder);
		QString target = folder.filePath(name);
		if (ok) {
			QDir(target).removeRecursively();
			ok = QDir().rename(building, target);
		}
		QDir(building).removeRecursively();
		m_file->remove();
		delete m_file;
		m_file = nullptr;
		bool there = name == QLatin1String("nakama") ? !nakama().isEmpty() : !postgresFolder().isEmpty();
		if (!ok || !there) {
			end(false, tr("Cannot unpack %1. It needs the program tar (and, on Linux, unzip or Python, and xz); or install %1 yourself.").arg(name));
			return;
		}
		next();
	};
	if (!a.jar) {
		runFirst({ { tar(), QStringLiteral("-xzf"), archive } }, building, install);
		return;
	}
	QList<QStringList> unzip {
		{ QStringLiteral("bsdtar"), QStringLiteral("-xf"), archive },
		{ QStringLiteral("unzip"), QStringLiteral("-o"), QStringLiteral("-q"), archive },
		{ QStringLiteral("python3"), QStringLiteral("-I"), QStringLiteral("-m"), QStringLiteral("zipfile"), QStringLiteral("-e"), archive, QStringLiteral(".") },
	};
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
	unzip = { { tar(), QStringLiteral("-xf"), archive } };   // bsdtar, which reads zip files
#endif
	QString outer = folder.filePath(name + QStringLiteral(".jar"));
	QDir(outer).removeRecursively();
	QDir().mkpath(outer);
	runFirst(unzip, outer, [this, outer, building, install](bool ok) {
		QString txz;
		QDirIterator files(outer, QStringList { QStringLiteral("*.txz") }, QDir::Files, QDirIterator::Subdirectories);
		if (files.hasNext()) {
			txz = files.next();
		}
		if (!ok || txz.isEmpty()) {
			QDir(outer).removeRecursively();
			install(false);
			return;
		}
		runFirst({ { tar(), QStringLiteral("-xf"), QFileInfo(txz).absoluteFilePath() } }, building, [outer, install](bool ok) {
			QDir(outer).removeRecursively();
			install(ok);
		});
	});
}

/* Runs the first of the commands that works. */
void ProgramInstaller::runFirst(QList<QStringList> commands, const QString& folder, std::function<void(bool)> done) {
	if (commands.isEmpty()) {
		done(false);
		return;
	}
	QStringList command = commands.takeFirst();
	QString program = command.takeFirst();
	QString path = QFileInfo(program).isAbsolute() ? program : QStandardPaths::findExecutable(program);
	if (path.isEmpty()) {
		runFirst(commands, folder, done);
		return;
	}
	m_process = new QProcess(this);
	m_process->setWorkingDirectory(folder);
	m_process->setProcessChannelMode(QProcess::MergedChannels);
	QProcess* process = m_process;
	auto finish = [this, process, commands, folder, done](bool ok) {
		if (m_process != process) {
			return;
		}
		m_process = nullptr;
		process->disconnect(this);
		process->deleteLater();
		if (ok) {
			done(true);
		} else {
			runFirst(commands, folder, done);
		}
	};
	connect(process, static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(&QProcess::finished), this,
	        [finish](int code, QProcess::ExitStatus status) { finish(status == QProcess::NormalExit && code == 0); });
	connect(process, &QProcess::errorOccurred, this, [finish](QProcess::ProcessError e) {
		if (e == QProcess::FailedToStart) {
			finish(false);
		}
	}, Qt::QueuedConnection);
	process->start(path, command);
}
