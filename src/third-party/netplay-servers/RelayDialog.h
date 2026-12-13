/* SPDX-License-Identifier: MIT
 * Part of netplay-servers. */
#pragma once

#include <QDialog>

#include <functional>

class QLabel;
class QLineEdit;
class QProcess;
class QPushButton;
class QStackedWidget;

namespace NetplayServers {

/* A relay of the player's own, for a community that plays a lot: when players hide
 * their IP addresses, rooms go through Cloudflare's relay, and the one that everyone
 * shares may fill up. This walks the player through a free Cloudflare account and an
 * API token, and has nakama-room put the relay on that account (IKEMEN GO's
 * nakama/room/cloudflare). Their rooms, and the guests in them, then use it. The token
 * goes to Cloudflare only; nothing here keeps it. */
class RelayDialog : public QDialog {
	Q_OBJECT

public:
	/* current: the relay's address, or empty. save: keeps a new one (empty: none). */
	static void open(QWidget* parent, const QString& current, std::function<void(const QString&)> save);

private:
	RelayDialog(QWidget* parent, const QString& current, std::function<void(const QString&)> save);
	void start();
	void readLines();
	void showCurrent();

	QString m_current;
	std::function<void(const QString&)> m_save;
	QStackedWidget* m_pages;
	QLabel* m_using;
	QLineEdit* m_token;
	QPushButton* m_go;
	QLabel* m_progress;
	QProcess* m_process = nullptr;
	QByteArray m_unread;
};

}
