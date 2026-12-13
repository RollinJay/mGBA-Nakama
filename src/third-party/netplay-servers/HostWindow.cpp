/* SPDX-License-Identifier: MIT
 * Part of netplay-servers (HostWindow.h). */
#include "HostWindow.h"

#include "ServerList.h"
#include "ServerListDialog.h"
#include "hosting/ProgramInstaller.h"

#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

static void initModules() {
	// (Q_INIT_RESOURCE may not be in a namespace)
	Q_INIT_RESOURCE(modules);
}

using namespace NetplayServers;

HostWindow* HostWindow::s_window = nullptr;

static const char* const SERVER_ID = "server";

HostWindow* HostWindow::open(ServerList* list, const QString& kind, QWidget* parent) {
	if (!s_window) {
		s_window = new HostWindow(list, kind);
		// the server must be stopped while the application can still wait for it
		connect(qApp, &QCoreApplication::aboutToQuit, s_window, [] { delete s_window; });
	}
	Q_UNUSED(parent);
	s_window->show();
	s_window->raise();
	s_window->activateWindow();
	return s_window;
}

HostWindow::HostWindow(ServerList* list, const QString& kind)
	: m_list(list)
	, m_kind(kind)
	, m_manager(QDir(list->folder()).filePath(QStringLiteral("host"))) {
	initModules();
	setWindowTitle(tr("Host a server"));
	// it does not keep the emulator running, which stops the server as it ends
	setAttribute(Qt::WA_QuitOnClose, false);
	resize(620, 680);
	m_installer = new ProgramInstaller(QDir(m_list->folder()).filePath(QStringLiteral("host/programs")), this);

	QVBoxLayout* layout = new QVBoxLayout(this);
	QHBoxLayout* top = new QHBoxLayout;
	m_state = new QLabel;
	m_state->setWordWrap(true);
	m_start = new QPushButton(tr("Start"));
	top->addWidget(m_state, 1);
	top->addWidget(m_start);
	layout->addLayout(top);

	QHBoxLayout* programs = new QHBoxLayout;
	m_programs = new QLabel;
	m_programs->setWordWrap(true);
	m_download = new QPushButton(tr("Download what is missing"));
	m_download->setToolTip(tr("Nakama, from github.com/heroiclabs/nakama, and PostgreSQL, from Maven Central "
	                          "(zonkyio/embedded-postgres-binaries): about 40 MB"));
	programs->addWidget(m_programs, 1);
	programs->addWidget(m_download);
	layout->addLayout(programs);

	m_settings = new QWidget;
	QVBoxLayout* settings = new QVBoxLayout(m_settings);
	settings->setContentsMargins(0, 0, 0, 0);
	QGroupBox* server = new QGroupBox(tr("Server"));
	QFormLayout* form = new QFormLayout(server);
	m_name = new QLineEdit;
	m_name->setMaxLength(48);
	m_message = new QLineEdit;
	m_message->setMaxLength(200);
	QHBoxLayout* games = new QHBoxLayout;
	m_gba = new QCheckBox(tr("GBA (mGBA)"));
	m_ds = new QCheckBox(tr("DS (melonDS)"));
	games->addWidget(m_gba);
	games->addWidget(m_ds);
	games->addStretch();
	m_region = new QComboBox;
	m_region->addItem(tr("Not said"), QString());
	ServerListDialog::fillRegions(m_region);
	form->addRow(tr("Name:"), m_name);
	form->addRow(tr("Message to players:"), m_message);
	form->addRow(tr("Games:"), games);
	form->addRow(tr("Where it is:"), m_region);
	settings->addWidget(server);

	QGroupBox* network = new QGroupBox(tr("How players reach it"));
	form = new QFormLayout(network);
	m_port = new QSpinBox;
	m_port->setRange(2, 65535);
	m_publicHost = new QLineEdit;
	m_publicHost->setPlaceholderText(tr("your public address or name, or your home network one"));
	m_publicPort = new QSpinBox;
	m_publicPort->setRange(0, 65535);
	m_publicPort->setSpecialValueText(tr("the same"));
	m_tls = new QCheckBox(tr("Players connect with TLS (a proxy in front of the server does it)"));
	form->addRow(tr("Port (TCP):"), m_port);
	form->addRow(tr("Public address:"), m_publicHost);
	form->addRow(tr("Public port:"), m_publicPort);
	form->addRow(QString(), m_tls);
	m_reach = new QLabel;
	m_reach->setWordWrap(true);
	form->addRow(m_reach);
	settings->addWidget(network);

	QGroupBox* matchmaking = new QGroupBox(tr("Matchmaking"));
	form = new QFormLayout(matchmaking);
	m_own = new QSpinBox;
	m_own->setRange(0, 300);
	m_own->setSuffix(tr(" seconds"));
	m_nearby = new QSpinBox;
	m_nearby->setRange(0, 300);
	m_nearby->setSuffix(tr(" seconds"));
	m_open = new QComboBox;
	m_open->addItem(tr("Players choose"), QStringLiteral("allowed"));
	m_open->addItem(tr("No: own region first, always"), QStringLiteral("off"));
	m_open->addItem(tr("Always: regions do not count"), QStringLiteral("only"));
	m_interval = new QSpinBox;
	m_interval->setRange(1, 60);
	m_interval->setSuffix(tr(" seconds"));
	form->addRow(tr("Own region only, for:"), m_own);
	form->addRow(tr("Then nearby regions, for:"), m_nearby);
	form->addRow(tr("Worldwide at once:"), m_open);
	form->addRow(tr("Pair players every:"), m_interval);
	settings->addWidget(matchmaking);
	layout->addWidget(m_settings);

	QHBoxLayout* give = new QHBoxLayout;
	m_use = new QPushButton(tr("Play on it here"));
	m_copy = new QPushButton(tr("Copy for players"));
	m_copy->setToolTip(tr("What your players enter: the address and the server key"));
	m_save = new QPushButton(tr("Save a file for players..."));
	m_save->setToolTip(tr("They open it with From a file..., in their servers' window"));
	give->addWidget(m_use);
	give->addWidget(m_copy);
	give->addWidget(m_save);
	give->addStretch();
	layout->addLayout(give);
	m_log = new QPlainTextEdit;
	m_log->setReadOnly(true);
	m_log->setMaximumBlockCount(2000);
	layout->addWidget(m_log, 1);

	connect(m_start, &QPushButton::clicked, this, &HostWindow::startStop);
	connect(m_use, &QPushButton::clicked, this, &HostWindow::useHere);
	connect(m_copy, &QPushButton::clicked, this, &HostWindow::copyInvite);
	connect(m_save, &QPushButton::clicked, this, &HostWindow::saveFile);
	connect(m_port, static_cast<void (QSpinBox::*)(int)>(&QSpinBox::valueChanged), this, &HostWindow::refresh);
	connect(m_publicHost, &QLineEdit::textChanged, this, &HostWindow::refresh);
	connect(m_download, &QPushButton::clicked, this, [this]() {
		if (m_installer->running()) {
			m_installer->cancel();
		} else {
			m_installer->install();
			refresh();
		}
	});
	connect(m_installer, &ProgramInstaller::progress, this, [this](const QString& text) { m_programs->setText(text); });
	connect(m_installer, &ProgramInstaller::finished, this, [this](bool ok, const QString& error) {
		usePrograms();
		refresh();
		if (!ok) {
			m_programs->setText(error);
		}
	});
	connect(&m_manager, &ServerManager::stateChanged, this, &HostWindow::refresh);
	connect(&m_manager, &ServerManager::logLine, this, [this](const QString&, const QString& line) { m_log->appendPlainText(line); });
	load();
}

HostWindow::~HostWindow() {
	m_manager.disconnect(this);
	s_window = nullptr;
	m_manager.stopAllAndWait(30000);
}

ServerProfile HostWindow::profile() const {
	const ServerProfile* p = m_manager.config().find(QLatin1String(SERVER_ID));
	return p ? *p : ServerProfile();
}

void HostWindow::load() {
	QString error;
	bool ok = m_manager.load(&error);
	if (!ok) {
		m_log->appendPlainText(error);
	}
	ServerConfig& config = m_manager.config();
	if (ok && !config.find(QLatin1String(SERVER_ID))) {
		ServerProfile p = config.create(QLatin1String(SERVER_ID), QStringList { m_kind });
		p.title = tr("My server");
		p.region = m_list->searchRegion();
		config.put(p);
	}
	if (ok && !config.save(&error)) {
		m_log->appendPlainText(error);
	}
	ServerProfile p = profile();
	m_name->setText(p.title);
	m_message->setText(p.message);
	m_gba->setChecked(p.serves(QStringLiteral("mgba")));
	m_ds->setChecked(p.serves(QStringLiteral("melonds")));
	m_region->setCurrentIndex(qMax(0, m_region->findData(p.region)));
	m_port->setValue(p.port);
	m_publicHost->setText(p.publicHost);
	m_publicPort->setValue(p.publicPort);
	m_tls->setChecked(p.clientTls);
	m_own->setValue(p.ownSeconds);
	m_nearby->setValue(p.nearbySeconds);
	m_open->setCurrentIndex(qMax(0, m_open->findData(p.openSearch)));
	m_interval->setValue(p.matchInterval);
	usePrograms();
	refresh();
}

bool HostWindow::store(QString* error) {
	ServerProfile p = profile();
	if (p.id.isEmpty()) {
		*error = m_manager.config().loadError();
		return false;
	}
	p.title = m_name->text().trimmed();
	if (p.title.isEmpty()) {
		p.title = tr("My server");
	}
	p.message = m_message->text().trimmed();
	p.kinds.clear();
	if (m_gba->isChecked()) {
		p.kinds << QStringLiteral("mgba");
	}
	if (m_ds->isChecked()) {
		p.kinds << QStringLiteral("melonds");
	}
	p.region = m_region->currentData().toString();
	if (p.port != m_port->value()) {
		p.port = m_port->value();
		p.consolePort = p.port + (p.port < 65535 ? 1 : -2);
	}
	QString host = m_publicHost->text().trimmed();
	if (!host.isEmpty()) {
		int ignored;
		bool v6 = host.contains(QLatin1Char(':')) && !host.startsWith(QLatin1Char('['));
		if (!ServerList::parseAddress(v6 ? QLatin1Char('[') + host + QLatin1Char(']') : host, &host, &ignored, error)) {
			return false;
		}
	}
	p.publicHost = host;
	p.publicPort = m_publicPort->value();
	p.clientTls = m_tls->isChecked();
	p.ownSeconds = m_own->value();
	p.nearbySeconds = m_nearby->value();
	p.openSearch = m_open->currentData().toString();
	p.matchInterval = m_interval->value();
	*error = m_manager.config().validate(p);
	if (!error->isEmpty()) {
		return false;
	}
	m_manager.config().put(p);
	return m_manager.save(error);
}

void HostWindow::usePrograms() {
	ServerConfig& config = m_manager.config();
	if (config.nakamaPath.isEmpty()) {
		config.nakamaPath = m_installer->nakama();
	}
	if (config.postgresPath.isEmpty()) {
		config.postgresPath = m_installer->postgresFolder();
	}
}

/* The server modules that are part of this program, as files, which Nakama needs. */
QString HostWindow::unpackModules(QString* error) const {
	QDir target(QDir(m_list->folder()).filePath(QStringLiteral("host/server-modules")));
	target.removeRecursively();
	const QString root = QStringLiteral(":/netplay-servers/modules");
	QDirIterator it(root, QDir::Files, QDirIterator::Subdirectories);
	while (it.hasNext()) {
		QString path = it.next();
		QString out = target.filePath(path.mid(root.size() + 1));
		QDir().mkpath(QFileInfo(out).absolutePath());
		if (!QFile::copy(path, out)) {
			*error = tr("Cannot write %1.").arg(QDir::toNativeSeparators(out));
			return QString();
		}
		QFile::setPermissions(out, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
	}
	return target.absolutePath();
}

void HostWindow::startStop() {
	const QString id = QLatin1String(SERVER_ID);
	ServerHost* host = m_manager.host(id);
	if (host && host->active()) {
		m_manager.stop(id);
		return;
	}
	QString error;
	if (!store(&error)) {
		QMessageBox::warning(this, windowTitle(), error);
		return;
	}
	QString modules = unpackModules(&error);
	if (!modules.isEmpty()) {
		m_manager.config().modulesPath = modules;
		m_log->clear();
		if (m_manager.start(id, &error)) {
			refresh();
			return;
		}
	}
	QMessageBox::warning(this, windowTitle(), error);
	refresh();
}

bool HostWindow::localAddress() const {
	return ServerManager::localOnly(m_publicHost->text().trimmed());
}

void HostWindow::refresh() {
	const QString id = QLatin1String(SERVER_ID);
	ServerHost* host = m_manager.host(id);
	ServerHost::State state = m_manager.state(id);
	const bool active = host && host->active();
	QString text = ServerHost::stateLabel(state);
	if (state == ServerHost::State::Failed && host) {
		text = tr("The server failed: %1").arg(host->error());
	} else if (state == ServerHost::State::Running) {
		text = tr("The server is running. It stops when you close the emulator.");
	} else if (state == ServerHost::State::Stopped) {
		text = tr("The server is not running.");
	}
	m_state->setText(text);
	const bool nakama = !m_manager.nakamaProgram().isEmpty();
	const bool postgres = !m_manager.postgresFolder().isEmpty();
	const bool busy = m_installer->running();
	m_start->setText(active ? tr("Stop") : tr("Start"));
	m_start->setEnabled(!busy && state != ServerHost::State::Stopping && (active || (nakama && postgres)));
	m_settings->setEnabled(!active);
	if (!busy) {
		QStringList missing;
		if (!nakama) {
			missing << QStringLiteral("Nakama");
		}
		if (!postgres) {
			missing << QStringLiteral("PostgreSQL");
		}
		m_programs->setText(missing.isEmpty() ? tr("Nakama and PostgreSQL, which run the server, are here.")
		                                      : tr("The server needs %1.").arg(missing.join(tr(" and "))));
	}
	m_download->setText(busy ? tr("Cancel") : tr("Download what is missing"));
	m_download->setVisible(busy || ((!nakama || !postgres) && ProgramInstaller::supported()));
	m_reach->setText(localAddress()
	                     ? tr("For players elsewhere, forward TCP port %1 on your router to this computer and enter your public address. "
	                          "The games themselves go directly between the players.").arg(m_port->value())
	                     : tr("Forward TCP port %1 on your router to this computer.").arg(m_port->value()));
	m_use->setEnabled(state == ServerHost::State::Running);
	m_copy->setEnabled(!localAddress());
	m_save->setEnabled(!localAddress());
}

void HostWindow::useHere() {
	ServerProfile p = profile();
	QString error;
	QString id = m_list->add(tr("%1 (this computer)").arg(p.title), QStringLiteral("127.0.0.1:%1").arg(p.port), p.serverKey, p.tlsCertificate.isEmpty() ? 0 : 1, &error);
	if (id.isEmpty() || !m_list->select(id)) {
		QMessageBox::warning(this, windowTitle(), error);
	}
}

void HostWindow::copyInvite() {
	QString error;
	if (!m_settings->isEnabled() || store(&error)) {
		ServerProfile p = profile();
		ServerEntry s;
		s.host = p.clientHost();
		s.port = p.clientPort();
		QGuiApplication::clipboard()->setText(tr("%1\nServer address: %2\nServer key: %3\nEncrypted: %4\n")
		                                          .arg(p.title, s.address(), p.serverKey, p.clientSsl() ? tr("yes") : tr("no")));
		return;
	}
	QMessageBox::warning(this, windowTitle(), error);
}

void HostWindow::saveFile() {
	QString error;
	if (m_settings->isEnabled() && !store(&error)) {
		QMessageBox::warning(this, windowTitle(), error);
		return;
	}
	QString path = QFileDialog::getSaveFileName(this, tr("Save a file for players"), QStringLiteral("server.json"), tr("Server files (*.json)"));
	if (path.isEmpty()) {
		return;
	}
	ServerProfile p = profile();
	ServerEntry s;
	s.name = p.title;
	s.host = p.clientHost();
	s.port = p.clientPort();
	s.key = p.serverKey;
	s.ssl = p.clientSsl();
	s.region = p.region;
	s.stun = ServerManager::defaultStunServers();
	QFile file(path);
	if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate) || file.write(ServerList::profilesFile(s)) < 0) {
		QMessageBox::warning(this, windowTitle(), file.errorString());
	}
}
