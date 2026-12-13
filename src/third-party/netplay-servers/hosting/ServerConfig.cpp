/* SPDX-License-Identifier: MIT */
#include "ServerConfig.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QTcpServer>
#include <QUrl>

#include <algorithm>
#include <cmath>

const qint64 ServerConfig::LEVEL_MAX;
const int ServerConfig::LEVEL_LABEL_MAX;
const int ServerConfig::LEVEL_GAME_ID_MAX;

namespace {

const char* const KINDS[] = { "ikemen", "mgba", "melonds" };

/* A level setting that servers.json holds: 0 when there is none, -1 when it is no whole
 * number from 0 to LEVEL_MAX (a file written by hand), which validate() then refuses. */
qint64 levelNumber(const QJsonValue& v) {
	if (v.isUndefined() || v.isNull()) {
		return 0;
	}
	double d = v.toDouble(-1);
	if (!v.isDouble() || !(d >= 0 && d <= double(ServerConfig::LEVEL_MAX)) || d != std::floor(d)) {
		return -1;
	}
	return qint64(d);
}

RankedLevels levelsFromJson(const QJsonObject& o) {
	RankedLevels l;
	l.start = levelNumber(o.value(QStringLiteral("start")));
	l.top = levelNumber(o.value(QStringLiteral("top")));
	l.label = o.value(QStringLiteral("label")).toString();
	return l;
}

/* An entry as IKEMEN GO's modules read it: start and top as JSON numbers (whole numbers up
 * to LEVEL_MAX, which Qt 5's doubles and Qt 6's integers both write exactly), and label
 * (trimmed); each only when it is set. */
QJsonObject levelsToJson(const RankedLevels& l) {
	QJsonObject o;
	if (l.hasRange()) {
		o.insert(QStringLiteral("start"), QJsonValue(l.start));
		o.insert(QStringLiteral("top"), QJsonValue(l.top));
	}
	// without surrounding spaces, which Qt finds in all of Unicode and the modules in ASCII
	// alone: a label that validate() passed passes there too
	QString label = ServerConfig::levelLabel(l.label);
	if (!label.isEmpty()) {
		o.insert(QStringLiteral("label"), label);
	}
	return o;
}

/* A server's level settings in IKEMEN_LEVELS's format, which servers.json keeps as well. */
QJsonObject levelsObject(const ServerProfile& s) {
	QJsonObject root;
	if (!s.levels.isEmpty()) {
		root.insert(QStringLiteral("default"), levelsToJson(s.levels));
	}
	QJsonObject games;
	for (auto it = s.gameLevels.constBegin(); it != s.gameLevels.constEnd(); ++it) {
		games.insert(it.key(), levelsToJson(it.value()));
	}
	if (!games.isEmpty()) {
		root.insert(QStringLiteral("games"), games);
	}
	return root;
}

/* A database address, with or without its postgres:// scheme. */
QUrl addressUrl(const QString& address) {
	QString text = address;
	if (!text.startsWith(QLatin1String("postgres://")) && !text.startsWith(QLatin1String("postgresql://"))) {
		text = QStringLiteral("postgres://") + text;
	}
	return QUrl(text);
}

/* An external database as host:port/database, to tell when two servers share one. */
QString databaseKey(const ServerProfile& s) {
	if (s.managedDatabase()) {
		return QString();
	}
	QUrl url = addressUrl(s.database);
	QString name = url.path().mid(1);
	return QStringLiteral("%1:%2/%3").arg(url.host().toLower()).arg(url.port(5432)).arg(name.isEmpty() ? QStringLiteral("nakama") : name);
}

bool portFree(const QHostAddress& address, int port) {
	QTcpServer probe;
	return probe.listen(address, quint16(port));
}

QStringList toList(const QJsonValue& v) {
	QStringList out;
	for (const QJsonValue& item : v.toArray()) {
		out.append(item.toString());
	}
	return out;
}

/* A YAML double-quoted scalar. YAML refuses non-printable characters even there, so they
 * go in as escapes. */
QByteArray yamlString(const QString& text) {
	QByteArray out = "\"";
	for (uint c : text.toUcs4()) {
		if (c == '"' || c == '\\') {
			out += '\\';
			out += char(c);
		} else if (c == '\n') {
			out += "\\n";
		} else if (c == '\t') {
			out += "\\t";
		} else if (c < 0x20 || c == 0x7F || (c >= 0x80 && c <= 0x9F) || c == 0x2028 || c == 0x2029 || c == 0xFEFF || c == 0xFFFE || c == 0xFFFF ||
		           (c >= 0xD800 && c <= 0xDFFF)) {
			out += "\\u" + QByteArray::number(c, 16).rightJustified(4, '0');
		} else {
			char32_t code = c;
			out += QString::fromUcs4(&code, 1).toUtf8();
		}
	}
	out += '"';
	return out;
}

/* The text of a scalar that yamlString wrote (or of a plain one, such as a number). */
QString yamlText(const QByteArray& scalar) {
	QByteArray v = scalar.trimmed();
	if (v.size() < 2 || !v.startsWith('"') || !v.endsWith('"')) {
		return QString::fromUtf8(v);
	}
	QString out;
	QByteArray run;   // UTF-8 bytes not yet added
	for (int i = 1; i < v.size() - 1; ++i) {
		char c = v.at(i);
		if (c != '\\' || i + 1 >= v.size() - 1) {
			run += c;
			continue;
		}
		char e = v.at(++i);
		if (e == 'u' && i + 4 < v.size() - 1) {
			out += QString::fromUtf8(run);
			run.clear();
			out += QChar(ushort(v.mid(i + 1, 4).toUShort(nullptr, 16)));
			i += 4;
		} else {
			run += e == 'n' ? '\n' : e == 't' ? '\t' : e;
		}
	}
	return out + QString::fromUtf8(run);
}

/* Whether two listen addresses share a port: either is every address, or both are one. */
bool overlap(const QString& a, const QString& b) {
	auto any = [](const QString& x) { return x.isEmpty() || x == QLatin1String("0.0.0.0") || x == QLatin1String("::"); };
	return any(a) || any(b) || QHostAddress(a) == QHostAddress(b);
}

/* Where each of a server's ports listens. */
QString portAddress(const ServerProfile& s, const QString& use) {
	if (use == QLatin1String("database") || (use.startsWith(QLatin1String("console")) && !s.consolePublic)) {
		return QStringLiteral("127.0.0.1");
	}
	return use.startsWith(QLatin1String("console")) ? QString() : s.bind;
}

}

/* The temporary file gets the permissions before anything is written to it, and replaces
 * the old file in one step. */
bool ServerConfig::writePrivate(const QString& path, const QByteArray& data, QString* error) {
	QSaveFile file(path);
	if (!file.open(QIODevice::WriteOnly)) {
		*error = QStringLiteral("%1: %2").arg(path, file.errorString());
		return false;
	}
	file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
	file.write(data);
	if (!file.commit()) {
		*error = QStringLiteral("%1: %2").arg(path, file.errorString());
		return false;
	}
	return true;
}

QList<QPair<int, QString>> ServerProfile::ports() const {
	QList<QPair<int, QString>> out {
		{ port - 1, QStringLiteral("API (gRPC)") },
		{ port, QStringLiteral("API") },
		{ consolePort - 3, QStringLiteral("console (gRPC)") },
		{ consolePort, QStringLiteral("console") },
	};
	if (managedDatabase()) {
		out.append({ databasePort, QStringLiteral("database") });
	}
	return out;
}

QString ServerProfile::kindsLabel() const {
	QStringList labels;
	for (const QString& kind : kinds) {
		labels.append(ServerConfig::kindLabel(kind));
	}
	return labels.join(QStringLiteral(", "));
}

QString ServerProfile::clientHost() const {
	if (!publicHost.isEmpty()) {
		return publicHost;
	}
	if (!bind.isEmpty() && bind != QLatin1String("0.0.0.0") && bind != QLatin1String("::")) {
		return bind;
	}
	return QStringLiteral("127.0.0.1");
}

QByteArray ServerProfile::ikemenLevels() const {
	QJsonObject root = levelsObject(*this);
	return root.isEmpty() ? QByteArray() : QJsonDocument(root).toJson(QJsonDocument::Compact);
}

RankedLevels ServerProfile::levelsOf(const QString& game) const {
	RankedLevels out = levels;
	if (out.label.isEmpty()) {
		out.label = ServerConfig::defaultLevelLabel();
	}
	auto it = gameLevels.constFind(game);
	if (it != gameLevels.constEnd()) {
		// start and top together, as the modules take them
		if (it->hasRange()) {
			out.start = it->start;
			out.top = it->top;
		}
		if (!it->label.isEmpty()) {
			out.label = it->label;
		}
	}
	return out;
}

QByteArray ServerProfile::regionMatching() const {
	return QJsonDocument(QJsonObject {
	    { QStringLiteral("own_seconds"), ownSeconds },
	    { QStringLiteral("nearby_seconds"), nearbySeconds },
	    { QStringLiteral("open"), openSearch },
	}).toJson(QJsonDocument::Compact);
}

bool ServerProfile::levelsInArgs() const {
	for (const QString& arg : extraArgs) {
		QString value = arg;
		for (const char* flag : { "--runtime.env=", "-runtime.env=" }) {
			if (value.startsWith(QLatin1String(flag))) {
				value = value.mid(int(qstrlen(flag)));
			}
		}
		if (value.startsWith(QLatin1String("IKEMEN_LEVELS="))) {
			return true;
		}
	}
	return false;
}

ServerConfig::ServerConfig(const QString& folder)
	: m_folder(folder) {
}

QString ServerConfig::path() const {
	return QDir(m_folder).filePath(QStringLiteral("servers.json"));
}

bool ServerConfig::changedOnDisk() const {
	return QFileInfo(path()).lastModified() != m_stamp;
}

bool ServerConfig::load(QString* error) {
	// what was read before stays until the file has been read in full: a file that cannot be
	// read must not turn into an empty list, which a save would then write
	QDateTime stamp = QFileInfo(path()).lastModified();
	QFile file(path());
	if (!file.exists()) {
		m_servers.clear();
		m_filled = false;
		m_loadError.clear();
		m_stamp = stamp;
		return true;
	}
	if (!file.open(QIODevice::ReadOnly)) {
		*error = m_loadError = QStringLiteral("%1: %2").arg(path(), file.errorString());
		return false;
	}
	QJsonParseError parseError;
	QJsonObject root = QJsonDocument::fromJson(file.readAll(), &parseError).object();
	if (parseError.error != QJsonParseError::NoError) {
		*error = m_loadError = QStringLiteral("%1: %2").arg(path(), parseError.errorString());
		return false;
	}
	QList<ServerProfile> servers;
	bool filled = false;
	for (const QJsonValue& v : root.value(QStringLiteral("servers")).toArray()) {
		QJsonObject o = v.toObject();
		ServerProfile s;
		s.id = o.value(QStringLiteral("id")).toString();
		s.title = o.value(QStringLiteral("title")).toString(s.id);
		s.message = o.value(QStringLiteral("message")).toString();
		s.kinds = toList(o.value(QStringLiteral("kinds")));
		s.region = o.value(QStringLiteral("region")).toString();
		s.ownSeconds = qBound(0, o.value(QStringLiteral("own_seconds")).toInt(20), 300);
		s.nearbySeconds = qBound(0, o.value(QStringLiteral("nearby_seconds")).toInt(20), 300);
		s.openSearch = o.value(QStringLiteral("open_search")).toString(QStringLiteral("allowed"));
		s.matchInterval = qBound(1, o.value(QStringLiteral("match_interval")).toInt(5), 60);
		s.port = o.value(QStringLiteral("port")).toInt(7350);
		s.consolePort = o.value(QStringLiteral("console_port")).toInt(s.port + 1);
		s.consolePublic = o.value(QStringLiteral("console_public")).toBool(false);
		s.bind = o.value(QStringLiteral("bind")).toString();
		s.publicHost = o.value(QStringLiteral("public_host")).toString();
		s.publicPort = o.value(QStringLiteral("public_port")).toInt(0);
		s.clientTls = o.value(QStringLiteral("client_tls")).toBool(false);
		s.database = o.value(QStringLiteral("database")).toString();
		s.databasePort = o.value(QStringLiteral("database_port")).toInt(54330);
		s.serverKey = o.value(QStringLiteral("server_key")).toString();
		s.httpKey = o.value(QStringLiteral("http_key")).toString();
		s.sessionKey = o.value(QStringLiteral("session_key")).toString();
		s.refreshKey = o.value(QStringLiteral("refresh_key")).toString();
		s.consoleUser = o.value(QStringLiteral("console_user")).toString();
		s.consolePassword = o.value(QStringLiteral("console_password")).toString();
		s.consoleSigningKey = o.value(QStringLiteral("console_signing_key")).toString();
		s.mfaKey = o.value(QStringLiteral("mfa_key")).toString();
		s.databasePassword = o.value(QStringLiteral("database_password")).toString();
		s.tlsCertificate = o.value(QStringLiteral("tls_certificate")).toString();
		s.tlsPrivateKey = o.value(QStringLiteral("tls_private_key")).toString();
		s.extraModules = o.value(QStringLiteral("extra_modules")).toString();
		s.extraArgs = toList(o.value(QStringLiteral("extra_args")));
		s.dataDir = o.value(QStringLiteral("data_dir")).toString();
		QJsonObject levels = o.value(QStringLiteral("ikemen_levels")).toObject();
		s.levels = levelsFromJson(levels.value(QStringLiteral("default")).toObject());
		QJsonObject games = levels.value(QStringLiteral("games")).toObject();
		for (auto it = games.constBegin(); it != games.constEnd(); ++it) {
			s.gameLevels.insert(it.key(), levelsFromJson(it.value().toObject()));
		}
		if (s.id.isEmpty()) {
			continue;
		}
		// a file written by hand, or by an earlier version: the missing secrets are made now
		for (QString* secret : { &s.serverKey, &s.httpKey, &s.sessionKey, &s.refreshKey, &s.consolePassword, &s.consoleSigningKey, &s.mfaKey }) {
			if (secret->isEmpty()) {
				*secret = ServerConfig::secret();
				filled = true;
			}
		}
		if (s.consoleUser.isEmpty()) {
			s.consoleUser = QStringLiteral("operator");
			filled = true;
		}
		// a server's own database gets its password when it is created, so a missing one
		// can be made only while there is no database yet
		if (s.managedDatabase() && s.databasePassword.isEmpty() && !QFileInfo::exists(QDir(dataDir(s)).filePath(QStringLiteral("postgres")))) {
			s.databasePassword = ServerConfig::secret();
			filled = true;
		}
		servers.append(s);
	}
	nakamaPath = root.value(QStringLiteral("nakama")).toString();
	postgresPath = root.value(QStringLiteral("postgres")).toString();
	modulesPath = root.value(QStringLiteral("modules")).toString();
	m_servers = servers;
	m_filled = filled;
	m_loadError.clear();
	m_stamp = stamp;
	return true;
}

bool ServerConfig::save(QString* error) const {
	if (!m_loadError.isEmpty()) {
		*error = QStringLiteral("Nothing was saved: %1 could not be read (%2). Fix the file, or move it away, then open the servers again.")
		             .arg(QDir::toNativeSeparators(path()), m_loadError);
		return false;
	}
	QJsonArray servers;
	for (const ServerProfile& s : m_servers) {
		QJsonObject o {
			{ QStringLiteral("id"), s.id },
			{ QStringLiteral("title"), s.title },
			{ QStringLiteral("message"), s.message },
			{ QStringLiteral("kinds"), QJsonArray::fromStringList(s.kinds) },
			{ QStringLiteral("region"), s.region },
			{ QStringLiteral("own_seconds"), s.ownSeconds },
			{ QStringLiteral("nearby_seconds"), s.nearbySeconds },
			{ QStringLiteral("open_search"), s.openSearch },
			{ QStringLiteral("match_interval"), s.matchInterval },
			{ QStringLiteral("port"), s.port },
			{ QStringLiteral("console_port"), s.consolePort },
			{ QStringLiteral("console_public"), s.consolePublic },
			{ QStringLiteral("bind"), s.bind },
			{ QStringLiteral("public_host"), s.publicHost },
			{ QStringLiteral("public_port"), s.publicPort },
			{ QStringLiteral("client_tls"), s.clientTls },
			{ QStringLiteral("database"), s.database },
			{ QStringLiteral("database_port"), s.databasePort },
			{ QStringLiteral("server_key"), s.serverKey },
			{ QStringLiteral("http_key"), s.httpKey },
			{ QStringLiteral("session_key"), s.sessionKey },
			{ QStringLiteral("refresh_key"), s.refreshKey },
			{ QStringLiteral("console_user"), s.consoleUser },
			{ QStringLiteral("console_password"), s.consolePassword },
			{ QStringLiteral("console_signing_key"), s.consoleSigningKey },
			{ QStringLiteral("mfa_key"), s.mfaKey },
			{ QStringLiteral("database_password"), s.databasePassword },
			{ QStringLiteral("tls_certificate"), s.tlsCertificate },
			{ QStringLiteral("tls_private_key"), s.tlsPrivateKey },
			{ QStringLiteral("extra_modules"), s.extraModules },
			{ QStringLiteral("extra_args"), QJsonArray::fromStringList(s.extraArgs) },
			{ QStringLiteral("data_dir"), s.dataDir },
		};
		QJsonObject levels = levelsObject(s);
		if (!levels.isEmpty()) {
			o.insert(QStringLiteral("ikemen_levels"), levels);
		}
		servers.append(o);
	}
	QJsonObject root {
		{ QStringLiteral("version"), 1 },
		{ QStringLiteral("nakama"), nakamaPath },
		{ QStringLiteral("postgres"), postgresPath },
		{ QStringLiteral("modules"), modulesPath },
		{ QStringLiteral("servers"), servers },
	};
	QDir().mkpath(m_folder);
	bool ok = writePrivate(path(), QJsonDocument(root).toJson(), error);
	m_stamp = QFileInfo(path()).lastModified();
	return ok;
}

const ServerProfile* ServerConfig::find(const QString& id) const {
	for (const ServerProfile& s : m_servers) {
		if (s.id == id) {
			return &s;
		}
	}
	return nullptr;
}

void ServerConfig::put(const ServerProfile& server) {
	for (ServerProfile& s : m_servers) {
		if (s.id == server.id) {
			s = server;
			return;
		}
	}
	m_servers.append(server);
}

bool ServerConfig::remove(const QString& id) {
	for (int i = 0; i < m_servers.size(); ++i) {
		if (m_servers[i].id == id) {
			m_servers.removeAt(i);
			return true;
		}
	}
	return false;
}

QString ServerConfig::secret() {
	QByteArray raw(16, Qt::Uninitialized);
	for (int i = 0; i < raw.size(); ++i) {
		raw[i] = char(QRandomGenerator::system()->bounded(256));
	}
	return QString::fromLatin1(raw.toHex());
}

ServerProfile ServerConfig::create(const QString& id, const QStringList& kinds) const {
	ServerProfile s;
	s.id = id;
	s.title = id;
	s.kinds = kinds;
	s.serverKey = secret();
	s.httpKey = secret();
	s.sessionKey = secret();
	s.refreshKey = secret();
	s.consoleUser = QStringLiteral("operator");
	s.consolePassword = secret();
	s.consoleSigningKey = secret();
	s.mfaKey = secret();
	s.databasePassword = secret();
	// the first block of ports that no other server uses and no program holds now: 7350,
	// 7360, ... and, for the database, 54330, 54331, ... (5432 and the ports after it are
	// where PostgreSQL installations put their own clusters)
	QSet<int> used;
	for (const ServerProfile& other : m_servers) {
		for (const auto& p : other.ports()) {
			used.insert(p.first);
		}
	}
	for (int block = 0; block < 100; ++block) {
		s.port = 7350 + 10 * block;
		s.consolePort = s.port + 1;
		s.databasePort = 54330 + block;
		bool free = true;
		for (const auto& p : s.ports()) {
			QHostAddress address = p.second == QLatin1String("database") || p.second.startsWith(QLatin1String("console"))
			                           ? QHostAddress(QHostAddress::LocalHost)
			                           : QHostAddress(QHostAddress::Any);
			free = free && !used.contains(p.first) && portFree(address, p.first);
		}
		if (free) {
			break;
		}
	}
	return s;
}

bool ServerConfig::validId(const QString& id) {
	static const QRegularExpression pattern(QStringLiteral("^[a-z0-9]([a-z0-9-]{0,15})$"));
	return id.size() <= 16 && pattern.match(id).hasMatch();
}

QString ServerConfig::validate(const ServerProfile& s) const {
	if (!validId(s.id)) {
		return QStringLiteral("The id \"%1\" is not valid: use 1 to 16 lowercase letters, digits and dashes, starting with a letter or digit.").arg(s.id);
	}
	if (s.kinds.isEmpty()) {
		return QStringLiteral("Choose at least one kind of game for the server.");
	}
	for (const QString& kind : s.kinds) {
		if (kindFromName(kind) != kind) {
			return QStringLiteral("Unknown kind of game: %1.").arg(kind);
		}
	}
	if (s.port < 2 || s.port > 65535) {
		return QStringLiteral("The port must be between 2 and 65535.");
	}
	if (s.consolePort < 4 || s.consolePort > 65535) {
		return QStringLiteral("The console port must be between 4 and 65535.");
	}
	if (s.publicPort < 0 || s.publicPort > 65535) {
		return QStringLiteral("The public port must be between 1 and 65535 (or 0: the server's port).");
	}
	if (s.managedDatabase() && (s.databasePort < 1 || s.databasePort > 65535)) {
		return QStringLiteral("The database port must be between 1 and 65535.");
	}
	QList<QPair<int, QString>> ports = s.ports();
	for (int i = 0; i < ports.size(); ++i) {
		for (int j = i + 1; j < ports.size(); ++j) {
			if (ports[i].first == ports[j].first) {
				return QStringLiteral("The %1 and the %2 would both use port %3 (the API also takes the port before its own, and the console the port 3 below its own).")
				    .arg(ports[i].second, ports[j].second)
				    .arg(ports[i].first);
			}
		}
	}
	for (QChar c : s.serverKey) {
		// clients send the key as an HTTP basic-auth user name, which ends at the first ':'
		if (c == QLatin1Char(':') || c.unicode() <= 0x20 || c.unicode() == 0x7F) {
			return QStringLiteral("The server key may not hold ':', spaces or control characters.");
		}
	}
	if (!s.bind.isEmpty() && QHostAddress(s.bind).isNull()) {
		return QStringLiteral("The listen address must be an IP address, such as 0.0.0.0 or 192.168.1.20 (or empty: every address).");
	}
	QStringList keys { s.serverKey, s.httpKey, s.sessionKey, s.refreshKey, s.consoleSigningKey, s.mfaKey };
	for (const QString& key : keys) {
		if (key.isEmpty()) {
			return QStringLiteral("A key of the server is empty.");
		}
	}
	QSet<QString> distinct;
	for (const QString& key : keys) {
		distinct.insert(key);
	}
	if (distinct.size() != keys.size()) {
		return QStringLiteral("The server's keys must all differ.");
	}
	if (s.mfaKey.size() != 32) {
		return QStringLiteral("The MFA key must have 32 characters.");
	}
	if (s.consoleUser.isEmpty() || s.consolePassword.isEmpty()) {
		return QStringLiteral("The console needs a user name and a password.");
	}
	if (s.managedDatabase() && s.databasePassword.isEmpty()) {
		return QStringLiteral("The database needs a password.");
	}
	if (!s.managedDatabase()) {
		QUrl url = addressUrl(s.database);
		if (!url.isValid() || url.host().isEmpty()) {
			return QStringLiteral("The database address is not valid; it looks like user:password@host:port/database.");
		}
	}
	QString folderProblem = checkDataDir(dataDir(s));
	if (!folderProblem.isEmpty()) {
		return folderProblem;
	}
	if (!s.extraModules.isEmpty()) {
		QString modules = QDir::cleanPath(QDir(m_folder).absoluteFilePath(s.extraModules));
		QString data = QDir::cleanPath(dataDir(s));
		if (modules == data || modules.startsWith(data + QLatin1Char('/'))) {
			return QStringLiteral("Keep your own modules outside the server's folder: its modules folder is rebuilt at every start.");
		}
	}
	if (s.tlsCertificate.isEmpty() != s.tlsPrivateKey.isEmpty()) {
		return QStringLiteral("TLS needs both a certificate and its private key.");
	}
	if (s.title.contains(QLatin1Char('\n')) || s.title.size() > 64) {
		return QStringLiteral("The title must be one line of at most 64 characters.");
	}
	if (s.message.size() > 500) {
		return QStringLiteral("The message must be at most 500 characters.");
	}
	if (s.levelsInArgs() && (!s.levels.isEmpty() || !s.gameLevels.isEmpty())) {
		return QStringLiteral("The Nakama arguments give IKEMEN_LEVELS too, which Nakama would take instead of the ranked levels: remove one of them.");
	}
	QString levels = checkLevels(s.levels, QStringLiteral("The ranked levels"));
	if (!levels.isEmpty()) {
		return levels;
	}
	for (auto it = s.gameLevels.constBegin(); it != s.gameLevels.constEnd(); ++it) {
		QString game = checkLevelGame(it.key());
		if (game.isEmpty() && it->isEmpty()) {
			game = QStringLiteral("The game %1 is listed with ranked levels of its own, but has none: give its start and top, or its label, or remove it.").arg(it.key());
		}
		if (game.isEmpty()) {
			game = checkLevels(*it, QStringLiteral("The ranked levels of the game %1").arg(it.key()));
		}
		if (!game.isEmpty()) {
			return game;
		}
	}
	return QString();
}

bool ServerConfig::parseLevel(const QString& text, qint64* value, QString* error) {
	QString t = text.trimmed();
	if (t.isEmpty()) {
		*value = 0;
		return true;
	}
	bool ok = false;
	qint64 n = t.toLongLong(&ok);
	if (!ok) {
		// with an exponent, 1e9, or a decimal point, 9001.0: still a whole number
		double d = t.toDouble(&ok);
		ok = ok && std::isfinite(d) && d == std::floor(d) && d >= 0 && d <= double(LEVEL_MAX);
		n = ok ? qint64(d) : -1;
	}
	if (!ok || n < 0 || n > LEVEL_MAX) {
		*error = QStringLiteral("%1 is not a level: give a whole number from 1 to 9000000000000000, such as 9001 or 1e9.").arg(t);
		return false;
	}
	*value = n;
	return true;
}

QString ServerConfig::checkLevels(const RankedLevels& l, const QString& what) {
	if (l.start < 0 || l.top < 0) {
		return QStringLiteral("%1: the start and the top must be whole numbers from 1 to 9000000000000000.").arg(what);
	}
	if (l.hasRange()) {
		if (l.start == 0 || l.top == 0) {
			return QStringLiteral("%1: give both the start and the top, or neither (for the plain Elo ratings).").arg(what);
		}
		if (l.top <= l.start) {
			return QStringLiteral("%1: the top (%2) must be more than the start (%3).").arg(what, levelText(l.top), levelText(l.start));
		}
		if (l.top > LEVEL_MAX) {
			return QStringLiteral("%1: the top must be at most 9,000,000,000,000,000.").arg(what);
		}
	}
	if (!l.label.isEmpty()) {
		QString label = levelLabel(l.label);
		bool control = false;
		const auto characters = label.toUcs4();
		for (uint c : characters) {
			control = control || c < 0x20 || c == 0x7F || (c >= 0x80 && c <= 0x9F);
		}
		if (label.isEmpty() || characters.size() > LEVEL_LABEL_MAX || control) {
			return QStringLiteral("%1: the label must have 1 to %2 characters, none of them a control character.").arg(what, QString::number(LEVEL_LABEL_MAX));
		}
	}
	return QString();
}

QString ServerConfig::checkLevelGame(const QString& game) {
	if (game.isEmpty()) {
		return QStringLiteral("A game with ranked levels of its own needs its game id.");
	}
	if (game.toUtf8().size() > LEVEL_GAME_ID_MAX) {
		return QStringLiteral("The game id %1 is too long for ranked levels of its own: at most %2 bytes.").arg(game, QString::number(LEVEL_GAME_ID_MAX));
	}
	for (uint c : game.toUcs4()) {
		// IKEMEN GO puts the game id in its matchmaking queries, which spaces would split
		if (c <= 0x20 || c == 0x7F || (c >= 0x80 && c <= 0x9F) || QChar::isSpace(c)) {
			return QStringLiteral("The game id \"%1\" has spaces or control characters: give the game id that IKEMEN GO sends (the \"game\" of its server profile).").arg(game);
		}
	}
	return QString();
}

qint64 ServerConfig::levelOf(const RankedLevels& l, double elo) {
	// as ikemen_levels.lua computes it: rounded half up below 2^52, from where every
	// number is whole already
	const double whole = 4503599627370496.0;
	bool range = l.start >= 1 && l.top > l.start;
	double v = range ? double(l.start) * std::pow(double(l.top) / double(l.start), (elo - 1000) / 1000) : elo;
	if (std::isnan(v)) {
		v = 1;
	}
	if (v < whole && v > -whole) {
		v = std::floor(v + 0.5);
	}
	if (range) {
		v = std::max(1.0, std::min(v, double(LEVEL_MAX)));
	}
	return qint64(v);
}

QString ServerConfig::levelText(qint64 n) {
	QString digits = QString::number(n < 0 ? -n : n);
	for (int i = digits.size() - 3; i > 0; i -= 3) {
		digits.insert(i, QLatin1Char(','));
	}
	return n < 0 ? QLatin1Char('-') + digits : digits;
}

QString ServerConfig::describeLevels(const RankedLevels& l) {
	QString label = l.label.isEmpty() ? defaultLevelLabel() : l.label;
	if (!l.hasRange()) {
		return QStringLiteral("%1: the Elo ratings themselves (1000 for a new player)").arg(label);
	}
	return QStringLiteral("%1: %2 for a new player, %3 at +1000 Elo").arg(label, levelText(levelOf(l, 1000)), levelText(levelOf(l, 2000)));
}

QStringList ServerConfig::conflicts(const ServerProfile& s) const {
	QStringList out;
	QString myData = QDir::cleanPath(dataDir(s));
	QString myDatabase = databaseKey(s);
	for (const ServerProfile& other : m_servers) {
		if (other.id == s.id) {
			continue;
		}
		// two Nakama servers on one database share its accounts and records, but not their
		// matches, so the records of one name matches the other cannot find
		bool shared = QDir::cleanPath(dataDir(other)) == myData || (!myDatabase.isEmpty() && databaseKey(other) == myDatabase);
		for (const auto& mine : s.ports()) {
			for (const auto& theirs : other.ports()) {
				shared = shared || (mine.first == theirs.first && overlap(portAddress(s, mine.second), portAddress(other, theirs.second)));
			}
		}
		if (shared) {
			out.append(other.id);
		}
	}
	return out;
}

QString ServerConfig::dataDir(const ServerProfile& s) const {
	if (s.dataDir.isEmpty()) {
		return QDir(m_folder).absoluteFilePath(QStringLiteral("servers/") + s.id);
	}
	return QDir(m_folder).absoluteFilePath(s.dataDir);
}

QString ServerConfig::checkDataDir(const QString& folder) const {
	QString path = QDir::cleanPath(QDir(m_folder).absoluteFilePath(folder));
	QString home = QDir::cleanPath(QDir::homePath());
	if (QDir(path).isRoot() || path == home || path == QDir::cleanPath(QDir(m_folder).absolutePath()) ||
	    path == QDir::cleanPath(QDir(m_folder).absoluteFilePath(QStringLiteral("servers")))) {
		return QStringLiteral("%1 cannot be a server's folder: give each server a folder of its own.").arg(QDir::toNativeSeparators(path));
	}
	for (QStandardPaths::StandardLocation location : { QStandardPaths::DesktopLocation, QStandardPaths::DocumentsLocation, QStandardPaths::DownloadLocation }) {
		for (const QString& p : QStandardPaths::standardLocations(location)) {
			if (QDir::cleanPath(p) == path) {
				return QStringLiteral("%1 cannot be a server's folder: give each server a folder of its own.").arg(QDir::toNativeSeparators(path));
			}
		}
	}
	return QString();
}

QString ServerConfig::folderTaken(const ServerProfile& s) const {
	QDir dir(dataDir(s));
	if (dir.exists() && !dir.entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden).isEmpty()) {
		return QStringLiteral("%1 already holds files, such as those of a removed server, whose database has another password. Delete the folder, or give the new server another one (--data-dir).")
		    .arg(QDir::toNativeSeparators(dir.path()));
	}
	return QString();
}

QString ServerConfig::kindFromName(const QString& name) {
	QString n = name.trimmed().toLower();
	if (n == QLatin1String("ikemen")) {
		return n;
	}
	if (n == QLatin1String("gba") || n == QLatin1String("mgba")) {
		return QStringLiteral("mgba");
	}
	if (n == QLatin1String("ds") || n == QLatin1String("melonds")) {
		return QStringLiteral("melonds");
	}
	return QString();
}

QStringList ServerConfig::parseKinds(const QString& list, QString* error) {
	QStringList out;
	for (const QString& part : list.split(QLatin1Char(','))) {
		if (part.trimmed().isEmpty()) {
			continue;
		}
		if (part.trimmed().toLower() == QLatin1String("all")) {
			for (const char* kind : KINDS) {
				if (!out.contains(QLatin1String(kind))) {
					out.append(QLatin1String(kind));
				}
			}
			continue;
		}
		QString kind = kindFromName(part);
		if (kind.isEmpty()) {
			*error = QStringLiteral("unknown kind \"%1\" (ikemen, gba, ds or all)").arg(part.trimmed());
			return QStringList();
		}
		if (!out.contains(kind)) {
			out.append(kind);
		}
	}
	if (out.isEmpty()) {
		*error = QStringLiteral("no kind of game given (ikemen, gba, ds or all)");
	}
	return out;
}

QString ServerConfig::kindLabel(const QString& kind) {
	if (kind == QLatin1String("mgba")) {
		return QStringLiteral("GBA");
	}
	if (kind == QLatin1String("melonds")) {
		return QStringLiteral("DS");
	}
	if (kind == QLatin1String("ikemen")) {
		return QStringLiteral("IKEMEN");
	}
	return kind;
}

QByteArray ServerConfig::nakamaYaml(const ServerProfile& s, const QString& dataDir) {
	QDir dir(dataDir);
	QByteArray y;
	y += "# Nakama's configuration for the community server \"" + s.id.toUtf8() + "\", written by\n";
	y += "# the emulator every time it starts the server: change the server there, not here.\n";
	y += "name: " + yamlString(s.id) + "\n";
	y += "data_dir: " + yamlString(dir.filePath(QStringLiteral("nakama"))) + "\n";
	y += "logger:\n";
	y += "  level: \"INFO\"\n";
	y += "  stdout: true\n";
	y += "runtime:\n";
	y += "  path: " + yamlString(dir.filePath(QStringLiteral("modules"))) + "\n";
	y += "  http_key: " + yamlString(s.httpKey) + "\n";
	y += "  env:\n";
	y += "    - " + yamlString(QStringLiteral("NMM_TITLE=") + s.title) + "\n";
	y += "    - " + yamlString(QStringLiteral("NMM_MESSAGE=") + s.message) + "\n";
	y += "    - " + yamlString(QStringLiteral("NMM_KINDS=") + s.kinds.join(QLatin1Char(','))) + "\n";
	y += "    - " + yamlString(QStringLiteral("IKEMEN_REGION_MATCHING=") + QString::fromUtf8(s.regionMatching())) + "\n";
	QByteArray levels = s.ikemenLevels();
	if (s.serves(QStringLiteral("ikemen")) && !levels.isEmpty()) {
		// IKEMEN GO's ranked levels, which its modules log when the server starts
		y += "    - " + yamlString(QStringLiteral("IKEMEN_LEVELS=") + QString::fromUtf8(levels)) + "\n";
	}
	y += "socket:\n";
	y += "  server_key: " + yamlString(s.serverKey) + "\n";
	y += "  port: " + QByteArray::number(s.port) + "\n";
	if (!s.bind.isEmpty()) {
		// Nakama joins the address and the port with ':', so an IPv6 address goes in brackets
		bool v6 = QHostAddress(s.bind).protocol() == QAbstractSocket::IPv6Protocol;
		y += "  address: " + yamlString(v6 ? QLatin1Char('[') + s.bind + QLatin1Char(']') : s.bind) + "\n";
	}
	// IKEMEN GO's replay stream headers and melonDS's signals exceed Nakama's 4096-byte default
	y += "  max_message_size_bytes: 65536\n";
	if (!s.tlsCertificate.isEmpty()) {
		y += "  ssl_certificate: " + yamlString(s.tlsCertificate) + "\n";
		y += "  ssl_private_key: " + yamlString(s.tlsPrivateKey) + "\n";
	}
	y += "session:\n";
	y += "  encryption_key: " + yamlString(s.sessionKey) + "\n";
	y += "  refresh_encryption_key: " + yamlString(s.refreshKey) + "\n";
	y += "mfa:\n";
	y += "  storage_encryption_key: " + yamlString(s.mfaKey) + "\n";
	y += "console:\n";
	y += "  port: " + QByteArray::number(s.consolePort) + "\n";
	if (!s.consolePublic) {
		y += "  address: \"127.0.0.1\"\n";
	}
	y += "  username: " + yamlString(s.consoleUser) + "\n";
	y += "  password: " + yamlString(s.consolePassword) + "\n";
	y += "  signing_key: " + yamlString(s.consoleSigningKey) + "\n";
	y += "  mfa:\n";
	y += "    storage_encryption_key: " + yamlString(s.mfaKey) + "\n";
	// how often Nakama pairs players (its default, 15 s, makes every stage of a search late)
	y += "matchmaker:\n";
	y += "  interval_sec: " + QByteArray::number(s.matchInterval) + "\n";
	y += "  max_intervals: 600\n";
	// both tickets' terms count, not only those of the one that Nakama happens to check
	y += "  rev_precision: true\n";
	return y;
}

bool ServerConfig::readStarted(const QString& dataDir, ServerProfile* profile) {
	// the file that nakamaYaml wrote: a section's name at the start of a line, its settings
	// indented below it
	QFile file(QDir(dataDir).filePath(QStringLiteral("nakama.yml")));
	if (!file.open(QIODevice::ReadOnly)) {
		return false;
	}
	ServerProfile s = *profile;
	s.bind.clear();
	s.tlsCertificate.clear();
	bool port = false;
	bool key = false;
	QByteArray section;
	for (const QByteArray& line : file.readAll().split('\n')) {
		if (!line.startsWith(' ')) {
			section = line.trimmed();
			continue;
		}
		QByteArray item = line.trimmed();
		if (section == "runtime:" && item.startsWith("- ")) {
			QString env = yamlText(item.mid(2));
			if (env.startsWith(QLatin1String("NMM_KINDS="))) {
				s.kinds.clear();
				for (const QString& kind : env.mid(10).split(QLatin1Char(','))) {
					if (!kind.isEmpty()) {
						s.kinds.append(kind);
					}
				}
			}
			continue;
		}
		int colon = item.indexOf(':');
		if (colon < 0) {
			continue;
		}
		QByteArray name = item.left(colon);
		QString value = yamlText(item.mid(colon + 1));
		if (section == "runtime:" && name == "http_key") {
			s.httpKey = value;
			key = true;
		} else if (section == "socket:" && name == "port") {
			s.port = value.toInt(&port);
		} else if (section == "socket:" && name == "address") {
			s.bind = value.startsWith(QLatin1Char('[')) && value.endsWith(QLatin1Char(']')) ? value.mid(1, value.size() - 2) : value;
		} else if (section == "socket:" && name == "ssl_certificate") {
			s.tlsCertificate = value;
		}
	}
	if (!port || !key) {
		return false;
	}
	*profile = s;
	return true;
}
