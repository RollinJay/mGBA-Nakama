/* SPDX-License-Identifier: MIT
 * Part of netplay-servers. */
#pragma once

#include <QByteArray>
#include <QObject>
#include <QProcess>
#include <QString>

class QJsonObject;

namespace NetplayServers {

/* A room: a private server for friends, whom its code lets in from anywhere without any
 * other server. The program nakama-room, which comes with the emulator, hosts or joins
 * it (IKEMEN GO's nakama/room): WireGuard within that program, which can reach the
 * room's game server and nothing else of either computer. The room ends with this
 * object, or with the emulator. */
class Room : public QObject {
	Q_OBJECT

public:
	enum class State {
		None,
		Starting,    // looking for the room's host, or starting it
		Open,        // port() and key() are its server's
		Waiting,     // the connection to its host was lost; looking for it again
	};
	/* What a room is for: one game, which those who come in start at once, or any. */
	enum class Type { Lobby, Server };

	explicit Room(QObject* parent = nullptr);
	~Room() override;

	/* Where the program is; empty without it. */
	static QString program();
	/* The code in its usual form (XXXX-XXXX-XXXX-XXXX, perhaps @address); empty if it
	 * is not one. */
	static QString cleanCode(const QString&);

	/* kind: the games it is for, "mgba", "melonds" or "ikemen"; a room of any kind may be
	 * joined with none. game: which, as text. */
	void host(const QString& name, const QString& kind, Type, const QString& game);
	void join(const QString& code, const QString& kind);
	void leave();
	/* From the next room on. Hidden, which is usual: never connects directly over the
	 * internet, so that nobody in the room can find this computer's address. Not hidden,
	 * matches have less delay. */
	void setHidden(bool hidden) { m_hidden = hidden; }
	/* From the next room on: the address of the player's own relay (RelayDialog), which
	 * their rooms and the guests in them use instead of the shared one; empty for none. */
	void setRelay(const QString& url) { m_relay = url; }

	State state() const { return m_state; }
	bool active() const { return m_state != State::None; }
	bool hosting() const { return m_hosting; }
	QString code() const { return m_code; }
	QString name() const { return m_name; }
	QString kind() const { return m_kind; }
	QString game() const { return m_game; }
	Type type() const { return m_type; }
	int port() const { return m_port; }
	QString key() const { return m_key; }
	/* What a match in the room takes for its only STUN server (PeerLinks, P2PLink): the
	 * players see each other's addresses in the room, and no others. */
	QString match() const { return m_match.isEmpty() ? QStringLiteral("room:") : m_match; }
	/* A warning for the player that their matches have more delay, since others cannot
	 * connect to this computer directly, and why; empty when that is not so, or when the
	 * reason is on the others' side (who are warned instead). */
	QString slow() const;
	int guests() const { return m_guests; }
	/* The shared relay has given all it may this month: hidden players go a slower way,
	 * until a community sets up its own (RelayDialog). */
	bool relayFull() const { return m_relayFull; }
	/* Whether a host's room can be found from elsewhere already. */
	bool findable() const { return m_findable; }
	/* Why the room ended, or could not be found yet; empty if all is well. */
	QString problem() const { return m_problem; }

signals:
	void changed();
	/* The room's server can be played on: once for each opening. */
	void opened();
	/* A friend came into the host's room. */
	void guestCame();
	void closed();

private:
	void start(const QStringList& arguments);
	void readLines();
	void event(const QJsonObject&);
	void end(const QString& problem);

	QProcess* m_process = nullptr;
	QByteArray m_unread;
	State m_state = State::None;
	bool m_hosting = false;
	bool m_findable = false;
	QString m_kind;
	QString m_code;
	QString m_name;
	QString m_game;
	Type m_type = Type::Server;
	int m_port = 0;
	QString m_key;
	QString m_match;
	bool m_hidden = true;
	QString m_relay;
	bool m_relayFull = false;
	QString m_slow;
	int m_guests = 0;
	QString m_problem;
};

}
