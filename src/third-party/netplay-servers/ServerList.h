/* SPDX-License-Identifier: MIT
 * Part of netplay-servers. */
#pragma once

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

class QNetworkAccessManager;

namespace NetplayServers {

/* A Nakama server that a player can play on. */
struct ServerEntry {
	enum class Source {
		Official,   // from the emulator's own servers.json
		Added,      // the player's
		File,       // from a profiles file in the online_servers folder
		Room,       // a friend's, or one's own, reached through a room (Room.h)
	};
	QString id;
	QString name;
	QString host;
	int port = 7350;
	QString key = QStringLiteral("defaultkey");
	bool ssl = false;
	QString region;        // a region id (Regions.h), or empty
	QString regionLabel;   // shown instead of the region's own label
	QString operatorName;
	QStringList stun;
	Source source = Source::Added;
	/* Signs in with the install's own device id; the other servers get one derived for
	 * them, so that who runs one cannot sign in as the player anywhere else. */
	bool installAccount = false;

	bool isNull() const { return host.isEmpty(); }
	bool official() const { return source == Source::Official; }
	bool room() const { return source == Source::Room; }
	QString address() const;       // host:port, with brackets around an IPv6 address
	QString regionText() const;    // "Europe", or empty
};

/* The servers a player can choose from and the choice, in the manner of IKEMEN GO's
 * ONLINE SERVER screen: the emulator's official servers (servers.json, in the form of
 * IKEMEN GO's data/online/servers.json), those the player added, and those of the
 * profiles files in the folder online_servers; each one's ping; the nearest official one
 * chosen by itself, if the player allows it; and the matchmaking settings, which go with
 * them: the player's region, and whether a search starts there or worldwide.
 *
 * It is kept in a folder of the emulator's configuration: servers_added.json,
 * server_choice.json and online_servers/. */
class ServerList : public QObject {
	Q_OBJECT

public:
	enum { PING_UNKNOWN = -1, PING_NONE = -2 };
	static const int ADDED_MAX = 32;

	ServerList(const QString& folder, const QStringList& officialFiles, QObject* parent = nullptr);

	/* Where an emulator's own servers.json may be: next to the program, and in the
	 * folders that packages put its data in. */
	static QStringList officialFiles(const QString& program);

	QString folder() const { return m_folder; }
	QString profilesFolder() const;
	void reload();

	const QList<ServerEntry>& servers() const { return m_servers; }
	const ServerEntry* find(const QString& id) const;
	/* The server to play on; null when there is none. */
	ServerEntry selected() const;
	bool select(const QString& id);

	/* The nearest official server, chosen by itself: possible with two of them or more. */
	bool automaticAvailable() const;
	bool automatic() const { return m_automatic; }
	void setAutomatic(bool);
	/* The player signed in on the selected server: the choice never leaves it by itself
	 * from then on, since name and records are each server's own. */
	void noteSignedIn();
	/* An official server at least 40 ms faster than the selected one; null if none. */
	ServerEntry closer() const;

	/* Adds a server, or changes the one at the same address. address is host or
	 * host:port; tls -1: on port 443. Returns its id; empty, with the reason, if it cannot. */
	QString add(const QString& name, const QString& address, const QString& key, int tls, QString* error);
	bool remove(const QString& id, QString* error);
	/* Adds the servers of a profiles file (servers.json's form). */
	int import(const QString& file, QString* error);
	/* A profiles file of one server, to give to others. */
	static QByteArray profilesFile(const ServerEntry&);
	/* The server of an emulator's settings from before there was a list: it stays the
	 * choice, with the account it had. Once only. */
	void adopt(const QString& host, int port, const QString& key, bool ssl);

	/* The server of the room that the player is in. It is the server to play on until they
	 * leave the room or choose another; it is not saved. */
	void openRoom(const QString& code, const QString& name, int port, const QString& key, const QString& match);
	/* Whether the player hides their address in rooms (Room::setHidden). */
	bool hideInRooms() const { return m_hideInRooms; }
	void setHideInRooms(bool);
	/* The player's own relay for rooms (RelayDialog), or empty for the shared one. */
	QString relay() const { return m_relay; }
	void setRelay(const QString&);
	/* Whether the player said no to being asked to set one up. */
	bool relayTipDismissed() const { return m_relayTipDismissed; }
	void dismissRelayTip();
	void closeRoom();
	/* What the room warns the player of (Room::slow), for the windows they play in. */
	QString roomWarning() const { return m_roomWarning; }
	void setRoomWarning(const QString&);

	static bool parseAddress(const QString& text, QString* host, int* port, QString* error);
	/* The device id to sign in to a server with. */
	static QString deviceId(const ServerEntry&, const QString& installId);

	int ping(const ServerEntry&) const;
	bool pinging() const { return m_pending > 0; }
	/* Measures every server's round trip, in the background. */
	void refreshPings();

	/* The player's region: "" from the time zone, "none" for no region, or an id. */
	QString regionSetting() const { return m_region; }
	void setRegionSetting(const QString&);
	/* The region a search starts in: empty for none. */
	QString searchRegion() const;
	bool openSearch() const { return m_openSearch; }
	void setOpenSearch(bool);

signals:
	void changed();          // the servers, the choice or the settings
	void pingsChanged();
	void roomWarningChanged();

private:
	void readFile(const QString& path, ServerEntry::Source);
	bool saveAdded(QString* error) const;
	void loadChoice();
	void saveChoice() const;
	void startProbe(const ServerEntry&, int round);
	void pingsDone();
	QString groupOf(const ServerEntry&) const;   // the rows of one server share it

	QString m_folder;
	QStringList m_officialFiles;
	QString m_officialDefault;
	QList<ServerEntry> m_servers;
	QString m_selected;
	bool m_automatic = false;
	bool m_signedIn = false;
	bool m_adopted = false;
	QString m_region;
	bool m_openSearch = false;
	bool m_hideInRooms = true;
	QString m_relay;
	bool m_relayTipDismissed = false;
	QString m_roomWarning;
	bool m_inRoom = false;         // the room's server is the one to play on
	QHash<QString, int> m_pings;   // by group
	int m_pending = 0;
	QNetworkAccessManager* m_http = nullptr;
};

}
