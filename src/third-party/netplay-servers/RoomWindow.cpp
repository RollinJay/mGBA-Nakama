/* SPDX-License-Identifier: MIT
 * Part of netplay-servers (RoomWindow.h). */
#include "RoomWindow.h"

#include "RelayDialog.h"
#include "ServerList.h"

#include <QCheckBox>
#include <QClipboard>
#include <QCoreApplication>
#include <QFont>
#include <QFormLayout>
#include <QGroupBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QRadioButton>
#include <QStackedWidget>
#include <QVBoxLayout>

using namespace NetplayServers;

RoomWindow* RoomWindow::s_window = nullptr;

RoomWindow* RoomWindow::open(ServerList* list, const QString& kind, const QString& game, std::function<void(bool)> play) {
	if (!s_window) {
		s_window = new RoomWindow(list, kind);
		// the room says goodbye while the application can still wait for it
		connect(qApp, &QCoreApplication::aboutToQuit, s_window, [] { delete s_window; });
	}
	s_window->m_play = play;
	if (!game.isEmpty() || s_window->m_game->text().isEmpty()) {
		s_window->m_game->setText(game);
	}
	s_window->refresh();
	s_window->show();
	s_window->raise();
	s_window->activateWindow();
	return s_window;
}

void RoomWindow::forgetPlay() {
	if (s_window) {
		s_window->m_play = nullptr;
		s_window->refresh();
	}
}

RoomWindow::RoomWindow(ServerList* list, const QString& kind)
	: m_list(list)
	, m_kind(kind) {
	setWindowTitle(tr("Play with friends"));
	setAttribute(Qt::WA_QuitOnClose, false);
	resize(520, 440);
	m_pages = new QStackedWidget;
	QVBoxLayout* layout = new QVBoxLayout(this);
	layout->addWidget(m_pages);

	QWidget* setup = new QWidget;
	QVBoxLayout* setupLayout = new QVBoxLayout(setup);
	setupLayout->setContentsMargins(0, 0, 0, 0);
	QLabel* intro = new QLabel(tr("A room is a private server for you and your friends. It needs no other game server, so it works even when they are down."));
	intro->setWordWrap(true);
	setupLayout->addWidget(intro);

	QGroupBox* joinBox = new QGroupBox(tr("A friend's room"));
	QHBoxLayout* joinLayout = new QHBoxLayout(joinBox);
	m_code = new QLineEdit;
	m_code->setPlaceholderText(tr("Room code: ABCD-EFGH-JKMN-PQRS"));
	m_code->setMaxLength(300);
	m_join = new QPushButton(tr("Join"));
	joinLayout->addWidget(m_code, 1);
	joinLayout->addWidget(m_join);
	setupLayout->addWidget(joinBox);

	QGroupBox* hostBox = new QGroupBox(tr("A room of your own"));
	QFormLayout* form = new QFormLayout(hostBox);
	m_name = new QLineEdit;
	m_name->setMaxLength(48);
	m_name->setPlaceholderText(tr("My room"));
	form->addRow(tr("Name:"), m_name);
	m_lobby = new QRadioButton(tr("Lobby: one game, which friends start at once"));
	m_server = new QRadioButton(tr("Temporary server: any game, in the server list until you close it"));
	m_lobby->setChecked(true);
	form->addRow(m_lobby);
	form->addRow(m_server);
	m_game = new QLineEdit;
	m_game->setMaxLength(60);
	m_game->setPlaceholderText(tr("What the lobby plays"));
	form->addRow(tr("Game:"), m_game);
	m_host = new QPushButton(tr("Open the room"));
	form->addRow(m_host);
	setupLayout->addWidget(hostBox);

	QLabel* safety = new QLabel(tr("In a room, friends can reach its game server and nothing else on your computer or network. "
	                               "Instead of your IP address they see a made-up one, and a new one for every match."));
	safety->setWordWrap(true);
	setupLayout->addWidget(safety);
	m_hide = new QCheckBox(tr("Hide my IP address in rooms (safer, with more delay)"));
	m_hide->setToolTip(tr("On: everything goes through a relay near you (Cloudflare's, or else volunteers' computers in the Yggdrasil network), so nobody in the room can find your IP address, but matches have more delay.\nOff: the computers connect directly when they can, which plays best, but somebody with the right tools could find it.\nIt counts from the next room you open or join."));
	m_hide->setChecked(list->hideInRooms());
	m_room.setHidden(list->hideInRooms());
	connect(m_hide, &QCheckBox::toggled, this, [this](bool hide) {
		m_list->setHideInRooms(hide);
		m_room.setHidden(hide);
	});
	setupLayout->addWidget(m_hide);
	m_room.setRelay(list->relay());
	QHBoxLayout* relayLine = new QHBoxLayout;
	QPushButton* relay = new QPushButton(tr("Your community's own relay..."));
	relay->setToolTip(tr("For a community that plays a lot: a free relay of its own at Cloudflare, which its rooms and their guests use instead of the shared one."));
	connect(relay, &QPushButton::clicked, this, &RoomWindow::openRelay);
	relayLine->addWidget(relay);
	relayLine->addStretch();
	setupLayout->addLayout(relayLine);
	m_setupProblem = new QLabel;
	m_setupProblem->setTextFormat(Qt::PlainText);
	m_setupProblem->setWordWrap(true);
	setupLayout->addWidget(m_setupProblem);
	setupLayout->addStretch();
	m_pages->addWidget(setup);

	QWidget* inside = new QWidget;
	QVBoxLayout* insideLayout = new QVBoxLayout(inside);
	insideLayout->setContentsMargins(0, 0, 0, 0);
	m_title = new QLabel;
	m_title->setTextFormat(Qt::PlainText);
	m_title->setWordWrap(true);
	QFont big = m_title->font();
	big.setBold(true);
	big.setPointSizeF(big.pointSizeF() * 1.4);
	m_title->setFont(big);
	insideLayout->addWidget(m_title);
	m_state = new QLabel;
	m_state->setTextFormat(Qt::PlainText);
	m_state->setWordWrap(true);
	insideLayout->addWidget(m_state);
	m_slow = new QLabel;
	m_slow->setTextFormat(Qt::PlainText);
	m_slow->setWordWrap(true);
	m_slow->setStyleSheet(QStringLiteral("color: #d98200; font-weight: bold;"));
	insideLayout->addWidget(m_slow);
	m_relayTip = new QWidget;
	QHBoxLayout* tipLayout = new QHBoxLayout(m_relayTip);
	tipLayout->setContentsMargins(0, 6, 0, 6);
	m_relayTipText = new QLabel;
	m_relayTipText->setWordWrap(true);
	m_relayTipText->setTextFormat(Qt::PlainText);
	tipLayout->addWidget(m_relayTipText, 1);
	QPushButton* tipYes = new QPushButton(tr("Set it up"));
	QPushButton* tipNo = new QPushButton(tr("Not now"));
	tipLayout->addWidget(tipYes);
	tipLayout->addWidget(tipNo);
	connect(tipYes, &QPushButton::clicked, this, &RoomWindow::openRelay);
	connect(tipNo, &QPushButton::clicked, this, [this]() {
		if (!m_room.relayFull()) {
			m_list->dismissRelayTip();
		}
		m_relayTipHidden = true;
		refresh();
	});
	insideLayout->addWidget(m_relayTip);
	m_codeBox = new QWidget;
	QVBoxLayout* codeLayout = new QVBoxLayout(m_codeBox);
	codeLayout->setContentsMargins(0, 12, 0, 12);
	codeLayout->addWidget(new QLabel(tr("Give your friends this code:")));
	m_roomCode = new QLabel;
	m_roomCode->setTextInteractionFlags(Qt::TextSelectableByMouse);
	QFont code(QStringLiteral("monospace"));
	code.setStyleHint(QFont::Monospace);
	code.setPointSizeF(m_state->font().pointSizeF() * 1.7);
	m_roomCode->setFont(code);
	codeLayout->addWidget(m_roomCode);
	QHBoxLayout* copyLine = new QHBoxLayout;
	QPushButton* copy = new QPushButton(tr("Copy the code"));
	copyLine->addWidget(copy);
	copyLine->addStretch();
	codeLayout->addLayout(copyLine);
	insideLayout->addWidget(m_codeBox);
	insideLayout->addStretch();
	QHBoxLayout* buttons = new QHBoxLayout;
	m_playButton = new QPushButton(tr("Play"));
	m_leave = new QPushButton;
	buttons->addWidget(m_playButton);
	buttons->addStretch();
	buttons->addWidget(m_leave);
	insideLayout->addLayout(buttons);
	m_pages->addWidget(inside);

	connect(m_join, &QPushButton::clicked, this, &RoomWindow::join);
	connect(m_code, &QLineEdit::returnPressed, this, &RoomWindow::join);
	connect(m_host, &QPushButton::clicked, this, &RoomWindow::host);
	connect(m_lobby, &QRadioButton::toggled, m_game, &QWidget::setEnabled);
	connect(copy, &QPushButton::clicked, this, [this]() { QGuiApplication::clipboard()->setText(m_room.code()); });
	connect(m_leave, &QPushButton::clicked, this, [this]() {
		if (!m_room.hosting() || m_room.guests() == 0 ||
		    QMessageBox::question(this, tr("Close the room"), tr("Everyone in the room loses the connection, and matches in it end. Close it?")) == QMessageBox::Yes) {
			m_room.leave();
		}
	});
	connect(m_playButton, &QPushButton::clicked, this, [this]() {
		if (m_play) {
			m_play(m_room.type() == Room::Type::Lobby);
		}
	});
	connect(&m_room, &Room::changed, this, &RoomWindow::refresh);
	connect(&m_room, &Room::guestCame, this, [this]() {
		if (m_room.type() == Room::Type::Lobby && m_room.guests() == 1 && m_play) {
			m_play(true);
		}
	});
	connect(&m_room, &Room::opened, this, [this]() {
		m_list->openRoom(m_room.code(), m_room.name(), m_room.port(), m_room.key(), m_room.match());
		// (the host gives the code out first, and starts when a friend comes)
		if (m_room.type() == Room::Type::Lobby && !m_room.hosting() && m_play) {
			m_play(m_room.type() == Room::Type::Lobby);
		}
	});
	connect(&m_room, &Room::closed, m_list, &ServerList::closeRoom);
	refresh();
}

RoomWindow::~RoomWindow() {
	m_room.disconnect(this);
	s_window = nullptr;
}

void RoomWindow::host() {
	const bool lobby = m_lobby->isChecked();
	QString name = m_name->text().trimmed();
	m_room.host(name.isEmpty() ? tr("My room") : name, m_kind, lobby ? Room::Type::Lobby : Room::Type::Server, lobby ? m_game->text() : QString());
}

void RoomWindow::openRelay() {
	RelayDialog::open(this, m_list->relay(), [this](const QString& url) {
		m_list->setRelay(url);
		m_room.setRelay(url);
		m_relayTipHidden = true;
		refresh();
	});
}

void RoomWindow::join() {
	m_room.join(m_code->text(), m_kind);
}

void RoomWindow::refresh() {
	const bool active = m_room.active();
	m_list->setRoomWarning(m_room.slow());
	m_slow->setText(m_room.slow());
	m_slow->setVisible(!m_room.slow().isEmpty());
	m_pages->setCurrentIndex(active ? 1 : 0);
	m_setupProblem->setText(active ? QString() : m_room.problem());
	if (!active) {
		m_relayTipHidden = false;   // asked again in the next room
		return;
	}
	// A community's host, or anyone once the shared relay is full, is asked whether they
	// want a relay of their own.
	const bool full = m_room.relayFull();
	const bool community = m_room.hosting() && m_room.type() == Room::Type::Server && !m_list->relayTipDismissed();
	m_relayTip->setVisible(m_list->relay().isEmpty() && !m_relayTipHidden && (full || community));
	m_relayTipText->setText(full
	    ? tr("The shared relay is full this month, so the matches of players who hide their IP address go a slower way. "
	         "A community can set up a free relay of its own in a few minutes.")
	    : tr("Hosting for a community? Give it a free relay of its own at Cloudflare, so its rooms never wait for the shared one."));
	const bool open = m_room.state() == Room::State::Open;
	const bool lobby = m_room.type() == Room::Type::Lobby;
	QString title = m_room.name();
	if (!open && m_room.port() == 0) {
		title = m_room.hosting() ? tr("Opening the room...") : tr("Looking for the room...");
	} else if (lobby && !m_room.game().isEmpty()) {
		title = tr("%1: %2").arg(m_room.name(), m_room.game());
	}
	m_title->setText(title);
	QStringList text;
	if (open && m_room.hosting()) {
		text << (lobby ? tr("Your lobby is open.") : tr("Your temporary server is open, and it is in your server list."));
		text << (m_room.guests() == 0 ? tr("Nobody else is in it yet.")
		         : m_room.guests() == 1 ? tr("1 friend is in it.") : tr("%1 friends are in it.").arg(m_room.guests()));
		if (m_room.findable()) {
			text << tr("Friends can find it from anywhere.");
		}
	} else if (open) {
		text << (lobby ? tr("You are in the lobby.") : tr("You are on the temporary server, which is in your server list."));
	} else if (m_room.state() == Room::State::Waiting) {
		text << tr("The connection to the room's host was lost. Trying again...");
	} else {
		text << tr("This can take a minute.");
	}
	if (!m_room.problem().isEmpty()) {
		text << m_room.problem();
	}
	m_state->setText(text.join(QLatin1Char('\n')));
	m_codeBox->setVisible(m_room.hosting() && open);
	m_roomCode->setText(m_room.code());
	m_playButton->setEnabled(open && m_play);
	m_leave->setText(m_room.hosting() ? tr("Close the room") : tr("Leave the room"));
}
