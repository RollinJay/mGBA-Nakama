/* SPDX-License-Identifier: MIT
 * Part of netplay-servers (ServerList.h). */
#include "ServerList.h"

#include "Regions.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageAuthenticationCode>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QTimer>
#include <QUrl>

#include <memory>

using namespace NetplayServers;

const int ServerList::ADDED_MAX;

namespace {

const qint64 FILE_MAX = 256 * 1024;

/* A name as it is shown: one line, without control characters. */
QString clean(const QString& text, int length) {
	QString out;
	for (QChar c : text) {
		if (c.isPrint()) {
			out.append(c);
		}
	}
	return out.trimmed().left(length);
}

bool validKey(const QString& key) {
	if (key.isEmpty() || key.size() > 128) {
		return false;
	}
	for (QChar c : key) {
		// a basic-auth user name ends at the first ':'
		if (c.unicode() <= 0x20 || c.unicode() >= 0x7F || c == QLatin1Char(':')) {
			return false;
		}
	}
	return true;
}

QString addedId(const QString& host, int port) {
	QByteArray address = QStringLiteral("%1:%2").arg(host.toLower()).arg(port).toUtf8();
	return QStringLiteral("added-") + QString::fromLatin1(QCryptographicHash::hash(address, QCryptographicHash::Sha256).toHex().left(10));
}

QJsonObject toJson(const ServerEntry& s) {
	QJsonObject o {
		{ QStringLiteral("id"), s.id },
		{ QStringLiteral("name"), s.name },
		{ QStringLiteral("host"), s.host },
		{ QStringLiteral("port"), s.port },
		{ QStringLiteral("server_key"), s.key },
		{ QStringLiteral("ssl"), s.ssl },
	};
	if (!s.region.isEmpty()) {
		o.insert(QStringLiteral("region"), s.region);
	}
	if (!s.stun.isEmpty()) {
		o.insert(QStringLiteral("stun_servers"), QJsonArray::fromStringList(s.stun));
	}
	return o;
}

/* False for an entry that is not a server. */
bool fromJson(const QJsonObject& o, ServerEntry* out) {
	ServerEntry s;
	QString error;
	QString host = o.value(QStringLiteral("host")).toString().trimmed();
	int port = o.value(QStringLiteral("port")).toInt(7350);
	if (host.contains(QLatin1Char(':')) && !host.startsWith(QLatin1Char('['))) {
		host = QLatin1Char('[') + host + QLatin1Char(']');
	}
	int ignored;
	if (port < 1 || port > 65535 || !ServerList::parseAddress(host, &s.host, &ignored, &error)) {
		return false;
	}
	s.port = port;
	s.key = o.value(QStringLiteral("server_key")).toString();
	if (s.key.isEmpty()) {
		s.key = QStringLiteral("defaultkey");
	}
	if (!validKey(s.key)) {
		return false;
	}
	s.ssl = o.value(QStringLiteral("ssl")).toBool(false);
	s.id = clean(o.value(QStringLiteral("id")).toString(), 64);
	s.name = clean(o.value(QStringLiteral("name")).toString(), 48);
	if (s.name.isEmpty()) {
		s.name = s.address();
	}
	QString region = o.value(QStringLiteral("region")).toString();
	if (Regions::validId(region)) {
		s.region = region;
	}
	s.regionLabel = clean(o.value(QStringLiteral("region_label")).toString(), 32);
	s.operatorName = clean(o.value(QStringLiteral("operator")).toString(), 32);
	for (const QJsonValue& v : o.value(QStringLiteral("stun_servers")).toArray()) {
		QString stun = clean(v.toString(), 128);
		if (!stun.isEmpty() && !stun.startsWith(QLatin1String("room:")) && s.stun.size() < 8) {
			s.stun.append(stun);
		}
	}
	*out = s;
	return true;
}

bool readJson(const QString& path, QJsonObject* out, QString* error) {
	QFile file(path);
	if (!file.open(QIODevice::ReadOnly)) {
		*error = file.errorString();
		return false;
	}
	if (file.size() > FILE_MAX) {
		*error = QCoreApplication::translate("NetplayServers::ServerList", "the file is too large");
		return false;
	}
	QJsonParseError parse;
	QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &parse);
	if (!doc.isObject()) {
		*error = parse.errorString();
		return false;
	}
	*out = doc.object();
	return true;
}

bool writeJson(const QString& path, const QJsonObject& o, QString* error) {
	QDir().mkpath(QFileInfo(path).absolutePath());
	QSaveFile file(path);
	if (!file.open(QIODevice::WriteOnly) || file.write(QJsonDocument(o).toJson()) < 0 || !file.commit()) {
		*error = QStringLiteral("%1: %2").arg(QDir::toNativeSeparators(path), file.errorString());
		return false;
	}
	return true;
}

}

QString ServerEntry::address() const {
	return (host.contains(QLatin1Char(':')) ? QStringLiteral("[%1]:%2") : QStringLiteral("%1:%2")).arg(host).arg(port);
}

QString ServerEntry::regionText() const {
	return !regionLabel.isEmpty() ? regionLabel : Regions::label(region);
}

ServerList::ServerList(const QString& folder, const QStringList& official, QObject* parent)
	: QObject(parent)
	, m_folder(folder)
	, m_officialFiles(official) {
	loadChoice();
	reload();
}

QStringList ServerList::officialFiles(const QString& program) {
	QDir app(QCoreApplication::applicationDirPath());
	return QStringList {
		app.filePath(QStringLiteral("online/servers.json")),
		app.filePath(QStringLiteral("../share/%1/online/servers.json").arg(program)),
		app.filePath(QStringLiteral("../Resources/online/servers.json")),
	};
}

QString ServerList::profilesFolder() const {
	return QDir(m_folder).filePath(QStringLiteral("online_servers"));
}

QString ServerList::groupOf(const ServerEntry& s) const {
	return s.address().toLower();
}

void ServerList::readFile(const QString& path, ServerEntry::Source source) {
	QJsonObject root;
	QString error;
	if (!readJson(path, &root, &error)) {
		return;
	}
	const bool official = source == ServerEntry::Source::Official;
	for (const QJsonValue& v : root.value(QStringLiteral("servers")).toArray()) {
		QJsonObject o = v.toObject();
		ServerEntry s;
		if (!fromJson(o, &s)) {
			continue;
		}
		s.source = source;
		if (official) {
			// IKEMEN GO's scope: "server" for a server someone else runs
			s.installAccount = o.value(QStringLiteral("device_id_scope")).toString() != QLatin1String("server");
			if (s.id.isEmpty() || s.id.startsWith(QLatin1String("added-"))) {
				s.id = QStringLiteral("official-") + addedId(s.host, s.port).mid(6);
			}
			if (find(s.id)) {
				continue;
			}
		} else {
			s.id = addedId(s.host, s.port);
			s.regionLabel.clear();
			s.operatorName.clear();
			if (source == ServerEntry::Source::Added) {
				// the one from before there was a list (adopt)
				s.installAccount = o.value(QStringLiteral("install_account")).toBool(false);
			}
			// one entry per address, an official server's first
			bool known = false;
			int others = 0;
			for (const ServerEntry& e : m_servers) {
				known = known || groupOf(e) == groupOf(s);
				others += e.official() ? 0 : 1;
			}
			if (known || others >= ADDED_MAX) {
				continue;
			}
		}
		m_servers.append(s);
	}
	if (official) {
		m_officialDefault = root.value(QStringLiteral("default")).toString();
	}
}

void ServerList::reload() {
	ServerEntry room;
	for (const ServerEntry& s : m_servers) {
		if (s.room()) {
			room = s;
		}
	}
	m_servers.clear();
	m_officialDefault.clear();
	for (const QString& path : m_officialFiles) {
		if (QFileInfo::exists(path)) {
			readFile(path, ServerEntry::Source::Official);
			break;
		}
	}
	readFile(QDir(m_folder).filePath(QStringLiteral("servers_added.json")), ServerEntry::Source::Added);
	QDir profiles(profilesFolder());
	for (const QString& name : profiles.entryList(QStringList { QStringLiteral("*.json") }, QDir::Files, QDir::Name)) {
		readFile(profiles.filePath(name), ServerEntry::Source::File);
	}
	if (!room.isNull()) {
		m_servers.append(room);
	}
	emit changed();
}

const ServerEntry* ServerList::find(const QString& id) const {
	for (const ServerEntry& s : m_servers) {
		if (s.id == id) {
			return &s;
		}
	}
	return nullptr;
}

ServerEntry ServerList::selected() const {
	if (m_inRoom) {
		for (const ServerEntry& s : m_servers) {
			if (s.room()) {
				return s;
			}
		}
	}
	if (const ServerEntry* s = find(m_selected)) {
		return *s;
	}
	if (const ServerEntry* s = find(m_officialDefault)) {
		return *s;
	}
	for (const ServerEntry& s : m_servers) {
		if (!s.room()) {
			return s;
		}
	}
	return ServerEntry();
}

bool ServerList::select(const QString& id) {
	const ServerEntry* s = find(id);
	if (!s) {
		return false;
	}
	if (s->room()) {
		m_inRoom = true;
		emit changed();
		return true;
	}
	m_inRoom = false;
	ServerEntry before = selected();
	m_signedIn = m_signedIn && !before.isNull() && groupOf(before) == groupOf(*s);
	m_automatic = false;
	m_selected = id;
	saveChoice();
	emit changed();
	return true;
}

bool ServerList::automaticAvailable() const {
	QSet<QString> groups;
	for (const ServerEntry& s : m_servers) {
		if (s.official()) {
			groups.insert(groupOf(s));
		}
	}
	return groups.size() >= 2;
}

void ServerList::setAutomatic(bool automatic) {
	if (automatic == m_automatic) {
		return;
	}
	m_automatic = automatic;
	if (automatic) {
		m_signedIn = false;   // the player asks for a pick
		if (!pinging()) {
			refreshPings();
		}
	}
	saveChoice();
	emit changed();
}

void ServerList::noteSignedIn() {
	ServerEntry s = selected();
	if (s.isNull() || s.room() || (m_signedIn && m_selected == s.id)) {
		return;
	}
	m_signedIn = true;
	m_selected = s.id;
	saveChoice();
}

ServerEntry ServerList::closer() const {
	ServerEntry current = selected();
	int now = current.isNull() ? int(PING_UNKNOWN) : ping(current);
	ServerEntry best;
	if (now == PING_UNKNOWN || current.room()) {
		return best;
	}
	for (const ServerEntry& s : m_servers) {
		int ms = ping(s);
		if (s.official() && ms >= 0 && groupOf(s) != groupOf(current) && (now < 0 || ms + 40 <= now) && (best.isNull() || ms < ping(best))) {
			best = s;
		}
	}
	return best;
}

bool ServerList::parseAddress(const QString& text, QString* host, int* port, QString* error) {
	QString t = text.trimmed();
	QString h = t;
	QString p;
	bool v6 = false;
	if (t.startsWith(QLatin1Char('['))) {
		int end = t.indexOf(QLatin1Char(']'));
		h = t.mid(1, end - 1);
		QString rest = end < 0 ? QStringLiteral("?") : t.mid(end + 1);
		if (!rest.isEmpty()) {
			p = rest.startsWith(QLatin1Char(':')) ? rest.mid(1) : QStringLiteral("?");
		}
		v6 = true;
	} else if (t.contains(QLatin1Char(':'))) {
		h = t.section(QLatin1Char(':'), 0, 0);
		p = t.section(QLatin1Char(':'), 1);
		if (p.isEmpty()) {
			p = QStringLiteral("?");
		}
	}
	static const QRegularExpression name(QStringLiteral("^[A-Za-z0-9]([A-Za-z0-9._-]{0,251}[A-Za-z0-9])?$"));
	bool ok = v6 ? QHostAddress(h).protocol() == QAbstractSocket::IPv6Protocol : name.match(h).hasMatch();
	int number = 7350;
	if (ok && !p.isEmpty()) {
		static const QRegularExpression digits(QStringLiteral("^[0-9]{1,5}$"));
		number = digits.match(p).hasMatch() ? p.toInt() : 0;
		ok = number >= 1 && number <= 65535;
	}
	if (!ok) {
		*error = tr("That is not a server's address. Enter it as a name or number and, if it has one, its port: online.example.org or 203.0.113.5:7350.");
		return false;
	}
	*host = h;
	*port = number;
	return true;
}

QString ServerList::add(const QString& name, const QString& address, const QString& key, int tls, QString* error) {
	ServerEntry s;
	if (!parseAddress(address, &s.host, &s.port, error)) {
		return QString();
	}
	s.key = key.trimmed().isEmpty() ? QStringLiteral("defaultkey") : key.trimmed();
	if (!validKey(s.key)) {
		*error = tr("The server key has 1 to 128 letters, digits and signs, without spaces or ':'.");
		return QString();
	}
	s.ssl = tls < 0 ? s.port == 443 : tls != 0;
	s.name = clean(name, 48);
	if (s.name.isEmpty()) {
		s.name = s.address();
	}
	s.id = addedId(s.host, s.port);
	int added = 0;
	int same = -1;
	for (int i = 0; i < m_servers.size(); ++i) {
		const ServerEntry& e = m_servers[i];
		if (groupOf(e) == groupOf(s)) {
			if (e.official()) {
				*error = tr("That is one of the official servers: choose it in the list.");
				return QString();
			}
			if (e.source == ServerEntry::Source::File) {
				*error = tr("That server comes from a file in %1: change it there.").arg(QDir::toNativeSeparators(profilesFolder()));
				return QString();
			}
			if (e.room()) {
				*error = tr("That is the room you are in.");
				return QString();
			}
			same = i;
		}
		added += e.official() || e.room() ? 0 : 1;
	}
	ServerEntry before;
	if (same >= 0) {
		before = m_servers[same];
		s.installAccount = before.installAccount;
		s.region = before.region;
		s.stun = before.stun;
		m_servers[same] = s;
	} else if (added >= ADDED_MAX) {
		*error = tr("There are %1 added servers already; remove one first.").arg(int(ADDED_MAX));
		return QString();
	} else {
		m_servers.append(s);
	}
	if (!saveAdded(error)) {
		if (same >= 0) {
			m_servers[same] = before;
		} else {
			m_servers.removeLast();
		}
		return QString();
	}
	emit changed();
	return s.id;
}

bool ServerList::remove(const QString& id, QString* error) {
	for (int i = 0; i < m_servers.size(); ++i) {
		if (m_servers[i].id != id) {
			continue;
		}
		if (m_servers[i].official()) {
			*error = tr("The official servers cannot be removed.");
			return false;
		}
		if (m_servers[i].source == ServerEntry::Source::File) {
			*error = tr("That server comes from a file in %1: delete it there.").arg(QDir::toNativeSeparators(profilesFolder()));
			return false;
		}
		if (m_servers[i].room()) {
			*error = tr("That is the room you are in: leave it under Play with friends.");
			return false;
		}
		ServerEntry s = m_servers.takeAt(i);
		if (!saveAdded(error)) {
			m_servers.insert(i, s);
			return false;
		}
		if (m_selected == id) {
			m_selected.clear();
			m_signedIn = false;
			saveChoice();
		}
		emit changed();
		return true;
	}
	*error = tr("There is no such server.");
	return false;
}

int ServerList::import(const QString& file, QString* error) {
	QJsonObject root;
	if (!readJson(file, &root, error)) {
		return 0;
	}
	int count = 0;
	QString why;
	for (const QJsonValue& v : root.value(QStringLiteral("servers")).toArray()) {
		ServerEntry s;
		if (!fromJson(v.toObject(), &s)) {
			why = tr("an entry of the file is not a server");
			continue;
		}
		QString id = add(s.name, s.address(), s.key, s.ssl ? 1 : 0, &why);
		if (id.isEmpty()) {
			continue;
		}
		for (ServerEntry& e : m_servers) {
			if (e.id == id) {
				e.region = s.region;
				e.stun = s.stun;
			}
		}
		++count;
	}
	if (count) {
		saveAdded(&why);
		emit changed();
	} else {
		*error = why.isEmpty() ? tr("it lists no servers") : why;
	}
	return count;
}

QByteArray ServerList::profilesFile(const ServerEntry& server) {
	ServerEntry s = server;
	s.id = QStringLiteral("server");
	return QJsonDocument(QJsonObject {
	    { QStringLiteral("version"), 1 },
	    { QStringLiteral("default"), s.id },
	    { QStringLiteral("servers"), QJsonArray { toJson(s) } },
	}).toJson();
}

void ServerList::adopt(const QString& host, int port, const QString& key, bool ssl) {
	if (m_adopted) {
		return;
	}
	m_adopted = true;
	QString error;
	QString literal = host.contains(QLatin1Char(':')) ? QStringLiteral("[%1]").arg(host) : host;
	QString id = add(QString(), QStringLiteral("%1:%2").arg(literal).arg(port), key, ssl ? 1 : 0, &error);
	if (!id.isEmpty()) {
		for (ServerEntry& s : m_servers) {
			if (s.id == id) {
				s.installAccount = true;
			}
		}
		saveAdded(&error);
		m_selected = id;
		m_signedIn = true;
	} else {
		// one of the official servers, perhaps
		for (const ServerEntry& s : m_servers) {
			if (s.address().toLower() == QStringLiteral("%1:%2").arg(literal).arg(port).toLower()) {
				m_selected = s.id;
				m_signedIn = true;
			}
		}
	}
	saveChoice();
	emit changed();
}

void ServerList::openRoom(const QString& code, const QString& name, int port, const QString& key, const QString& match) {
	closeRoom();
	ServerEntry s;
	s.id = QStringLiteral("room-") + QString::fromLatin1(QCryptographicHash::hash(code.toUtf8(), QCryptographicHash::Sha256).toHex().left(32));
	s.name = clean(name, 48);
	if (s.name.isEmpty()) {
		s.name = tr("Room");
	}
	// always this computer, whatever the room says of itself
	s.host = QStringLiteral("127.0.0.1");
	s.port = port;
	s.key = key;
	s.stun = QStringList(match);
	if (port < 1 || port > 65535 || !validKey(key)) {
		return;
	}
	s.source = ServerEntry::Source::Room;
	m_servers.append(s);
	m_inRoom = true;
	emit changed();
}

void ServerList::closeRoom() {
	m_inRoom = false;
	for (int i = 0; i < m_servers.size(); ++i) {
		if (m_servers[i].room()) {
			m_servers.removeAt(i);
			emit changed();
			return;
		}
	}
}

QString ServerList::deviceId(const ServerEntry& s, const QString& installId) {
	if (s.installAccount) {
		return installId;
	}
	// a room's address is this computer's, so its account goes with its code
	QString scope = s.room() ? s.id : QStringLiteral("%1:%2").arg(s.host.toLower()).arg(s.port);
	QByteArray message = QByteArray("ikemen-device/v1", 17) + scope.toUtf8();
	QByteArray mac = QMessageAuthenticationCode::hash(message, installId.toUtf8(), QCryptographicHash::Sha256);
	return QStringLiteral("s1") + QString::fromLatin1(mac.toHex().left(40));
}

bool ServerList::saveAdded(QString* error) const {
	QJsonArray servers;
	for (const ServerEntry& s : m_servers) {
		if (s.source != ServerEntry::Source::Added) {
			continue;
		}
		QJsonObject o = toJson(s);
		if (s.installAccount) {
			o.insert(QStringLiteral("install_account"), true);
		}
		servers.append(o);
	}
	return writeJson(QDir(m_folder).filePath(QStringLiteral("servers_added.json")),
	                 QJsonObject { { QStringLiteral("version"), 1 }, { QStringLiteral("servers"), servers } }, error);
}

void ServerList::loadChoice() {
	QJsonObject o;
	QString error;
	if (!readJson(QDir(m_folder).filePath(QStringLiteral("server_choice.json")), &o, &error)) {
		return;
	}
	m_automatic = o.value(QStringLiteral("mode")).toString() == QLatin1String("auto");
	m_selected = o.value(QStringLiteral("server_id")).toString();
	m_signedIn = o.value(QStringLiteral("logged_in")).toBool();
	m_adopted = o.value(QStringLiteral("adopted")).toBool();
	QString region = o.value(QStringLiteral("region")).toString();
	m_region = Regions::validId(region) ? region : QString();
	m_hideInRooms = o.value(QStringLiteral("hide_in_rooms")).toBool(true);
	const QString relay = o.value(QStringLiteral("relay")).toString();
	m_relay = relay.startsWith(QLatin1String("https://")) && relay.size() < 300 ? relay : QString();
	m_relayTipDismissed = o.value(QStringLiteral("relay_tip_dismissed")).toBool();
	m_openSearch = o.value(QStringLiteral("region_search")).toString() == QLatin1String("open");
}

void ServerList::saveChoice() const {
	QString error;
	writeJson(QDir(m_folder).filePath(QStringLiteral("server_choice.json")), QJsonObject {
	    { QStringLiteral("version"), 1 },
	    { QStringLiteral("mode"), m_automatic ? QStringLiteral("auto") : QStringLiteral("manual") },
	    { QStringLiteral("server_id"), m_selected },
	    { QStringLiteral("logged_in"), m_signedIn },
	    { QStringLiteral("adopted"), m_adopted },
	    { QStringLiteral("region"), m_region },
	    { QStringLiteral("region_search"), m_openSearch ? QStringLiteral("open") : QStringLiteral("priority") },
	    { QStringLiteral("hide_in_rooms"), m_hideInRooms },
	    { QStringLiteral("relay"), m_relay },
	    { QStringLiteral("relay_tip_dismissed"), m_relayTipDismissed },
	}, &error);
}

void ServerList::setRoomWarning(const QString& text) {
	if (text != m_roomWarning) {
		m_roomWarning = text;
		emit roomWarningChanged();
	}
}

void ServerList::setHideInRooms(bool hide) {
	m_hideInRooms = hide;
	saveChoice();
}

void ServerList::setRelay(const QString& url) {
	m_relay = url;
	saveChoice();
}

void ServerList::dismissRelayTip() {
	m_relayTipDismissed = true;
	saveChoice();
}

void ServerList::setRegionSetting(const QString& region) {
	m_region = region;
	saveChoice();
	emit changed();
}

void ServerList::setOpenSearch(bool open) {
	m_openSearch = open;
	saveChoice();
	emit changed();
}

QString ServerList::searchRegion() const {
	if (m_region == QLatin1String("none")) {
		return QString();
	}
	if (!m_region.isEmpty()) {
		return m_region;
	}
	ServerEntry s = selected();
	// a server listed once per region: the row says which the player chose
	int rows = 0;
	for (const ServerEntry& e : m_servers) {
		rows += !s.isNull() && groupOf(e) == groupOf(s) ? 1 : 0;
	}
	if (rows > 1 && !s.region.isEmpty()) {
		return s.region;
	}
	QString guess = Regions::guess();
	return guess.isEmpty() ? s.region : guess;
}

int ServerList::ping(const ServerEntry& s) const {
	return m_pings.value(groupOf(s), PING_UNKNOWN);
}

void ServerList::refreshPings() {
	if (m_pending > 0) {
		return;
	}
	if (!m_http) {
		m_http = new QNetworkAccessManager(this);
	}
	m_pings.clear();
	QSet<QString> seen;
	QList<ServerEntry> list;
	for (const ServerEntry& s : m_servers) {
		if (!seen.contains(groupOf(s))) {
			seen.insert(groupOf(s));
			list.append(s);
		}
	}
	m_pending = list.size();
	for (const ServerEntry& s : list) {
		startProbe(s, 0);
	}
	emit pingsChanged();
}

/* A server's health check, four times on one connection: the first one, which opens the
 * connection, does not count, and the fastest of the others does. */
void ServerList::startProbe(const ServerEntry& s, int round) {
	QUrl url;
	url.setScheme(s.ssl ? QStringLiteral("https") : QStringLiteral("http"));
	url.setHost(s.host);
	url.setPort(s.port);
	url.setPath(QStringLiteral("/healthcheck"));
	QNetworkRequest request(url);
	request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
	auto clock = std::make_shared<QElapsedTimer>();
	clock->start();
	QNetworkReply* reply = m_http->get(request);
	QTimer::singleShot(4000, reply, &QNetworkReply::abort);
	connect(reply, &QNetworkReply::finished, this, [this, reply, clock, s, round]() {
		reply->deleteLater();
		int ms = int(clock->elapsed());
		bool ok = reply->error() == QNetworkReply::NoError;
		QString group = groupOf(s);
		if (ok && round > 0) {
			int best = m_pings.value(group, PING_UNKNOWN);
			m_pings.insert(group, best < 0 ? ms : qMin(best, ms));
		} else if (!ok && !m_pings.contains(group)) {
			m_pings.insert(group, PING_NONE);
		}
		if (ok && round < 3) {
			startProbe(s, round + 1);
			return;
		}
		--m_pending;
		emit pingsChanged();
		if (m_pending == 0) {
			pingsDone();
		}
	});
}

void ServerList::pingsDone() {
	if (!m_automatic || m_signedIn || !automaticAvailable()) {
		return;
	}
	ServerEntry best;
	for (const ServerEntry& s : m_servers) {
		if (s.official() && ping(s) >= 0 && (best.isNull() || ping(s) < ping(best))) {
			best = s;
		}
	}
	if (best.isNull() || best.id == m_selected) {
		return;
	}
	m_selected = best.id;
	saveChoice();
	emit changed();
}
