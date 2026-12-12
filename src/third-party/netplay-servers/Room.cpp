/* SPDX-License-Identifier: MIT
 * Part of netplay-servers (Room.h). */
#include "Room.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>

using namespace NetplayServers;

namespace {

const int UNREAD_MAX = 64 * 1024;

QString plain(const QString& text, int length) {
	QString out;
	for (QChar c : text) {
		if (c.isPrint()) {
			out.append(c);
		}
	}
	return out.trimmed().left(length);
}

}

Room::Room(QObject* parent)
	: QObject(parent) {
}

Room::~Room() {
	if (m_process) {
		m_process->disconnect(this);
		m_process->closeWriteChannel();   // it ends, and says goodbye to the others
		if (!m_process->waitForFinished(2000)) {
			m_process->kill();
			m_process->waitForFinished(1000);
		}
	}
}

/* Only where the emulator was installed: a program of that name elsewhere is not it. */
QString Room::program() {
#ifdef Q_OS_WIN
	const QString name = QStringLiteral("nakama-room.exe");
#else
	const QString name = QStringLiteral("nakama-room");
#endif
	QDir app(QCoreApplication::applicationDirPath());
	for (const QString& place : { name, QStringLiteral("../libexec/") + name, QStringLiteral("../Helpers/") + name }) {
		QFileInfo file(app.filePath(place));
		if (file.isFile() && file.isExecutable()) {
			return file.absoluteFilePath();
		}
	}
	return QString();
}

QString Room::cleanCode(const QString& text) {
	static const QString letters = QStringLiteral("0123456789ABCDEFGHJKMNPQRSTVWXYZ");
	const QString trimmed = text.trimmed();
	const int at = trimmed.indexOf(QLatin1Char('@'));
	QString code;
	for (QChar c : (at < 0 ? trimmed : trimmed.left(at)).toUpper()) {
		if (c.isSpace() || c == QLatin1Char('-')) {
			continue;
		}
		if (c == QLatin1Char('O')) {
			c = QLatin1Char('0');
		} else if (c == QLatin1Char('I') || c == QLatin1Char('L')) {
			c = QLatin1Char('1');
		}
		if (!letters.contains(c)) {
			return QString();
		}
		if (code.size() % 5 == 4) {
			code.append(QLatin1Char('-'));
		}
		code.append(c);
	}
	if (code.size() != 19) {
		return QString();
	}
	const QString address = at < 0 ? QString() : plain(trimmed.mid(at + 1), 260);
	return address.isEmpty() ? code : code + QLatin1Char('@') + address;
}

void Room::host(const QString& name, const QString& kind, Type type, const QString& game) {
	leave();
	m_hosting = true;
	m_kind = kind;
	m_type = type;
	QStringList arguments { QStringLiteral("host"), QStringLiteral("-name=") + plain(name, 48), QStringLiteral("-kind=") + kind };
	arguments << QStringLiteral("-game=") + plain(game, 60);
	if (type == Type::Lobby) {
		arguments << QStringLiteral("-type=lobby");
	}
	start(arguments);
}

void Room::join(const QString& text, const QString& kind) {
	leave();
	m_hosting = false;
	m_kind = kind;
	m_code = cleanCode(text);
	if (m_code.isEmpty()) {
		m_problem = tr("A room code has 16 letters and digits, such as ABCD-EFGH-JKMN-PQRS.");
		emit changed();
		return;
	}
	start({ QStringLiteral("join"), m_code });
}

void Room::start(const QStringList& arguments) {
	m_problem.clear();
	const QString path = program();
	if (path.isEmpty()) {
		m_code.clear();
		m_problem = tr("The program nakama-room, which makes the rooms, is missing.");
		emit changed();
		return;
	}
	m_state = State::Starting;
	m_process = new QProcess(this);
	m_process->setProcessChannelMode(QProcess::ForwardedErrorChannel);
	connect(m_process, &QProcess::readyReadStandardOutput, this, &Room::readLines);
	connect(m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
		if (error == QProcess::FailedToStart) {
			end(tr("The room did not start: %1.").arg(m_process->errorString()));
		}
	});
	connect(m_process, static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(&QProcess::finished), this, [this]() {
		readLines();
		if (m_process) {
			end(m_state == State::Starting && !m_problem.isEmpty() ? m_problem : tr("The room ended."));
		}
	});
	QStringList all = arguments;
	if (!m_hidden) {
		all << QStringLiteral("-hide=false");
	}
	if (m_relay.startsWith(QLatin1String("https://"))) {
		all << QStringLiteral("-turn=") + m_relay;
	}
	m_process->start(path, all);
	emit changed();
}

void Room::leave() {
	if (m_process) {
		end(QString());
	} else if (!m_problem.isEmpty()) {
		m_problem.clear();
		emit changed();
	}
}

QString Room::slow() const {
	if (m_slow.isEmpty()) {
		return QString();
	}
	if (m_slow == QLatin1String("hide")) {
		return tr("Slower connection: your IP address is hidden, so your matches go through other computers and have more delay. "
		          "With friends you trust, turn off \"Hide my IP address in rooms\" and open or join the room again to connect directly.");
	}
	if (m_slow == QLatin1String("router")) {
		return tr("Slower connection: your router or internet provider does not let other players connect to you directly, so your matches have more delay. "
		          "Another internet connection may work better.");
	}
	if (m_slow == QLatin1String("blocked")) {
		return tr("Slower connection: your network or firewall blocks direct connections, so your matches have more delay. "
		          "Letting this program through the firewall, or another internet connection, may help.");
	}
	return tr("Slower connection: you and another player could not connect directly, so your matches have more delay.");
}

void Room::end(const QString& problem) {
	QProcess* process = m_process;
	m_process = nullptr;
	if (process) {
		process->disconnect(this);
		process->closeWriteChannel();
		if (process->state() == QProcess::NotRunning) {
			process->deleteLater();
		} else {
			// it ends by itself in a moment; its parent kills it at the latest
			connect(process, static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(&QProcess::finished), process, &QObject::deleteLater);
		}
	}
	m_unread.clear();
	m_state = State::None;
	m_findable = false;
	m_port = 0;
	m_key.clear();
	m_match.clear();
	m_slow.clear();
	m_relayFull = false;
	m_guests = 0;
	m_code.clear();
	m_problem = problem;
	emit changed();
	emit closed();
}

void Room::readLines() {
	if (!m_process) {
		return;
	}
	m_unread += m_process->readAllStandardOutput();
	for (;;) {
		int n = m_unread.indexOf('\n');
		if (n < 0) {
			break;
		}
		QByteArray line = m_unread.left(n);
		m_unread.remove(0, n + 1);
		event(QJsonDocument::fromJson(line).object());
		if (!m_process) {
			return;
		}
	}
	if (m_unread.size() > UNREAD_MAX) {
		m_unread.clear();
	}
}

void Room::event(const QJsonObject& o) {
	const QString what = o.value(QStringLiteral("event")).toString();
	if (what == QLatin1String("hosting") || what == QLatin1String("ready")) {
		// what the room says of itself comes from its host: none of it is trusted
		const QJsonObject info = o.value(QStringLiteral("info")).toObject();
		const QString kind = info.value(QStringLiteral("kind")).toString();
		static const QStringList kinds { QStringLiteral("mgba"), QStringLiteral("melonds"), QStringLiteral("ikemen") };
		if (m_kind.isEmpty() && kinds.contains(kind)) {
			m_kind = kind;
		}
		if (kind != m_kind) {
			end(tr("That room is for another program%1.").arg(kind.isEmpty() ? QString() : QStringLiteral(" (%1)").arg(plain(kind, 16))));
			return;
		}
		if (m_hosting) {
			m_code = cleanCode(o.value(QStringLiteral("code")).toString());
		}
		m_name = plain(info.value(QStringLiteral("name")).toString(), 48);
		m_type = info.value(QStringLiteral("type")).toString() == QLatin1String("lobby") ? Type::Lobby : Type::Server;
		m_game = plain(info.value(QStringLiteral("game")).toString(), 60);
		m_port = o.value(QStringLiteral("address")).toString().section(QLatin1Char(':'), -1).toInt();
		m_key = info.value(QStringLiteral("key")).toString();
		m_match = o.value(QStringLiteral("match")).toString();
		m_state = State::Open;
		m_problem.clear();
		emit changed();
		emit opened();
		return;
	}
	if (what == QLatin1String("found")) {
		m_findable = true;
		m_problem.clear();
	} else if (what == QLatin1String("unfound")) {
		m_findable = false;
		m_problem = m_hosting ? tr("Friends elsewhere cannot find the room yet; those on your network can.") : tr("Still looking for the room...");
	} else if (what == QLatin1String("guest") || what == QLatin1String("left")) {
		m_guests = o.value(QStringLiteral("guests")).toInt();
	} else if (what == QLatin1String("slow")) {
		m_slow = o.value(QStringLiteral("cause")).toString();
	} else if (what == QLatin1String("relay")) {
		m_relayFull = o.value(QStringLiteral("cause")).toString() == QLatin1String("full");
	} else if (what == QLatin1String("lost")) {
		m_state = State::Waiting;
	} else if (what == QLatin1String("failed")) {
		end(plain(o.value(QStringLiteral("text")).toString(), 300));
		return;
	} else {
		return;
	}
	emit changed();
	if (what == QLatin1String("guest")) {
		emit guestCame();
	}
}
