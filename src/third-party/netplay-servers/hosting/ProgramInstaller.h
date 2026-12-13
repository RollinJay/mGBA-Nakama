/* SPDX-License-Identifier: MIT
 * Part of netplay-servers. */
#pragma once

#include <QCryptographicHash>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

#include <functional>

class QFile;
class QNetworkAccessManager;
class QNetworkReply;
class QProcess;

/* Downloads the programs that a community server runs, Nakama and PostgreSQL, into a
 * folder of the player's own: the versions and the SHA-256 sums that IKEMEN Server Host
 * pins (nakama/host/internal/programs/downloads.json in RollinJay/IkemenGo-Nakama). A
 * download with another sum is deleted, never unpacked. */
class ProgramInstaller : public QObject {
	Q_OBJECT

public:
	explicit ProgramInstaller(const QString& folder, QObject* parent = nullptr);
	~ProgramInstaller() override;

	/* Whether there are programs for this kind of computer. */
	static bool supported();
	/* Where the programs are once installed; empty when they are not. */
	QString nakama() const;
	QString postgresFolder() const;

	bool running() const { return m_running; }
	/* Installs what is missing. */
	void install();
	void cancel();

signals:
	void progress(const QString& text);
	void finished(bool ok, const QString& error);

private:
	struct Asset {
		const char* program;
		const char* system;
		const char* url;
		const char* sha256;
		bool jar;   // a .jar (zip) that holds a .txz, else a .tar.gz
	};
	static const Asset ASSETS[];
	static const Asset* asset(const QString& program);

	void next();
	void download(const Asset&);
	void unpack(const Asset&);
	void runFirst(QList<QStringList> commands, const QString& folder, std::function<void(bool)> done);
	void end(bool ok, const QString& error = QString());

	QString m_folder;
	QNetworkAccessManager* m_http = nullptr;
	QNetworkReply* m_reply = nullptr;
	QProcess* m_process = nullptr;
	QFile* m_file = nullptr;
	QCryptographicHash m_hash{ QCryptographicHash::Sha256 };
	bool m_running = false;
};
