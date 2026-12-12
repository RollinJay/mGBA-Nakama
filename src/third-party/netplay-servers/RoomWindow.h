/* SPDX-License-Identifier: MIT
 * Part of netplay-servers. */
#pragma once

#include "Room.h"

#include <QWidget>

#include <functional>

class QCheckBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QRadioButton;
class QStackedWidget;

namespace NetplayServers {

class ServerList;

/* Play with friends: opens a room, or goes into one with its code (Room.h). While the
 * player is in one it is the server to play on, at the list's end. There is one window;
 * the room stays open until it is left or the emulator ends, whether the window is open
 * or not. */
class RoomWindow : public QWidget {
	Q_OBJECT

public:
	/* kind: the emulator's games, "mgba" or "melonds". game: the loaded one, for a
	 * lobby, as text, or empty. play: starts playing on the selected server; in a lobby,
	 * with whoever comes. */
	static RoomWindow* open(ServerList*, const QString& kind, const QString& game, std::function<void(bool lobby)> play);
	/* play must not be called any more, whose window is gone. */
	static void forgetPlay();
	~RoomWindow() override;

private:
	RoomWindow(ServerList*, const QString& kind);
	void host();
	void join();
	void refresh();
	void openRelay();

	static RoomWindow* s_window;

	ServerList* m_list;
	QString m_kind;
	std::function<void(bool)> m_play;
	Room m_room;

	QStackedWidget* m_pages;
	QLineEdit* m_code;
	QPushButton* m_join;
	QLineEdit* m_name;
	QRadioButton* m_lobby;
	QRadioButton* m_server;
	QLineEdit* m_game;
	QPushButton* m_host;
	QCheckBox* m_hide;
	QWidget* m_relayTip;
	QLabel* m_relayTipText;
	bool m_relayTipHidden = false;   // for this room
	QLabel* m_setupProblem;

	QLabel* m_title;
	QLabel* m_state;
	QLabel* m_slow;
	QWidget* m_codeBox;
	QLabel* m_roomCode;
	QPushButton* m_playButton;
	QPushButton* m_leave;
};

}
