/* SPDX-License-Identifier: MIT
 * Part of netplay-servers. */
#pragma once

#include "hosting/ServerManager.h"

#include <QWidget>

class ProgramInstaller;
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QSpinBox;

namespace NetplayServers {

class ServerList;

/* Runs a server on this computer, for the player and their friends: Nakama and a
 * database of its own, started and stopped here (hosting/ServerHost.h). It has the
 * server's settings, those of its matchmaking, and what to give to the players. There is
 * one of it; the server runs until it is stopped or the emulator ends, whether the window
 * is open or not. */
class HostWindow : public QWidget {
	Q_OBJECT

public:
	/* kind: the emulator's games, "mgba" or "melonds", which a new server is for. */
	static HostWindow* open(ServerList*, const QString& kind, QWidget* parent);
	~HostWindow() override;

private:
	HostWindow(ServerList*, const QString& kind);
	void load();
	bool store(QString* error);
	void startStop();
	void refresh();
	void usePrograms();
	QString unpackModules(QString* error) const;
	ServerProfile profile() const;
	bool localAddress() const;
	void useHere();
	void saveFile();
	void copyInvite();

	static HostWindow* s_window;

	ServerList* m_list;
	QString m_kind;
	ServerManager m_manager;
	ProgramInstaller* m_installer;

	QLabel* m_state;
	QPushButton* m_start;
	QPushButton* m_use;
	QPushButton* m_copy;
	QPushButton* m_save;
	QLabel* m_programs;
	QPushButton* m_download;
	QWidget* m_settings;
	QLineEdit* m_name;
	QLineEdit* m_message;
	QCheckBox* m_gba;
	QCheckBox* m_ds;
	QComboBox* m_region;
	QSpinBox* m_port;
	QLineEdit* m_publicHost;
	QSpinBox* m_publicPort;
	QCheckBox* m_tls;
	QSpinBox* m_own;
	QSpinBox* m_nearby;
	QComboBox* m_open;
	QSpinBox* m_interval;
	QLabel* m_reach;
	QPlainTextEdit* m_log;
};

}
