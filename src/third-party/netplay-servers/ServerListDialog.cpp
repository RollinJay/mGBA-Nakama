/* SPDX-License-Identifier: MIT
 * Part of netplay-servers (ServerListDialog.h). */
#include "ServerListDialog.h"

#include "Regions.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

using namespace NetplayServers;

ServerListDialog::ServerListDialog(ServerList* list, QWidget* parent)
	: QDialog(parent)
	, m_list(list) {
	setWindowTitle(tr("Servers and matchmaking"));
	resize(640, 480);

	QVBoxLayout* layout = new QVBoxLayout(this);
	m_tree = new QTreeWidget;
	m_tree->setRootIsDecorated(false);
	m_tree->setUniformRowHeights(true);
	m_tree->setHeaderLabels({ tr("Server"), tr("Region"), tr("Ping"), tr("Kind") });
	m_tree->header()->setStretchLastSection(false);
	m_tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
	layout->addWidget(m_tree, 1);

	QHBoxLayout* buttons = new QHBoxLayout;
	m_use = new QPushButton(tr("Use this server"));
	QPushButton* add = new QPushButton(tr("Add..."));
	m_edit = new QPushButton(tr("Change..."));
	m_remove = new QPushButton(tr("Remove"));
	QPushButton* import = new QPushButton(tr("From a file..."));
	import->setToolTip(tr("Adds the servers of a file that someone who runs a server gave you"));
	QPushButton* refresh = new QPushButton(tr("Refresh pings"));
	for (QPushButton* b : { m_use, add, m_edit, m_remove, import, refresh }) {
		b->setAutoDefault(false);
		buttons->addWidget(b);
	}
	layout->addLayout(buttons);

	m_automatic = new QCheckBox(tr("Choose the nearest official server for me"));
	m_automatic->setToolTip(tr("Contacts every official server to measure its ping; whoever runs one sees your IP address. "
	                           "Once you have played on a server, it stays your server."));
	layout->addWidget(m_automatic);
	m_notice = new QLabel;
	m_notice->setWordWrap(true);
	layout->addWidget(m_notice);

	QGroupBox* matchmaking = new QGroupBox(tr("Matchmaking"));
	QFormLayout* form = new QFormLayout(matchmaking);
	m_region = new QComboBox;
	fillRegions(m_region);
	QString guess = Regions::guess();
	m_region->insertItem(0, guess.isEmpty() ? tr("Automatic") : tr("Automatic (%1)").arg(Regions::label(guess)), QString());
	m_region->addItem(tr("No region"), QStringLiteral("none"));
	m_region->setCurrentIndex(qMax(0, m_region->findData(m_list->regionSetting())));
	form->addRow(tr("Your region:"), m_region);
	m_search = new QComboBox;
	m_search->addItem(tr("My region first, then nearby, then worldwide"), false);
	m_search->addItem(tr("Open: worldwide from the start"), true);
	m_search->setCurrentIndex(m_list->openSearch() ? 1 : 0);
	form->addRow(tr("Look for players:"), m_search);
	layout->addWidget(matchmaking);

	QLabel* note = new QLabel(tr("Your name and account are separate on each server."));
	note->setWordWrap(true);
	layout->addWidget(note);
	QDialogButtonBox* close = new QDialogButtonBox(QDialogButtonBox::Close);
	close->button(QDialogButtonBox::Close)->setAutoDefault(false);
	layout->addWidget(close);

	connect(close, &QDialogButtonBox::rejected, this, &QDialog::accept);
	connect(m_use, &QPushButton::clicked, this, &ServerListDialog::use);
	connect(m_tree, &QTreeWidget::itemDoubleClicked, this, &ServerListDialog::use);
	connect(m_tree, &QTreeWidget::itemSelectionChanged, this, &ServerListDialog::updateButtons);
	connect(add, &QPushButton::clicked, this, [this]() { edit(ServerEntry()); });
	connect(m_edit, &QPushButton::clicked, this, [this]() {
		if (const ServerEntry* s = m_list->find(current())) {
			edit(ServerEntry(*s));
		}
	});
	connect(m_remove, &QPushButton::clicked, this, &ServerListDialog::removeCurrent);
	connect(import, &QPushButton::clicked, this, &ServerListDialog::import);
	connect(refresh, &QPushButton::clicked, m_list, &ServerList::refreshPings);
	connect(m_automatic, &QCheckBox::toggled, this, [this](bool on) {
		if (!m_filling) {
			m_list->setAutomatic(on);
		}
	});
	connect(m_region, static_cast<void (QComboBox::*)(int)>(&QComboBox::activated), this,
	        [this](int) { m_list->setRegionSetting(m_region->currentData().toString()); });
	connect(m_search, static_cast<void (QComboBox::*)(int)>(&QComboBox::activated), this,
	        [this](int) { m_list->setOpenSearch(m_search->currentData().toBool()); });
	connect(m_list, &ServerList::changed, this, &ServerListDialog::fill);
	connect(m_list, &ServerList::pingsChanged, this, &ServerListDialog::fill);
	fill();
	m_list->refreshPings();
}

void ServerListDialog::fillRegions(QComboBox* box) {
	for (const Region& r : Regions::all()) {
		box->addItem(QString::fromLatin1(r.label), QString::fromLatin1(r.id));
	}
}

QString ServerListDialog::current() const {
	QTreeWidgetItem* item = m_tree->currentItem();
	return item ? item->data(0, Qt::UserRole).toString() : QString();
}

void ServerListDialog::fill() {
	m_filling = true;
	const ServerEntry selected = m_list->selected();
	QString keep = current();
	if (keep.isEmpty()) {
		keep = selected.id;
	}
	m_tree->clear();
	for (const ServerEntry& s : m_list->servers()) {
		const bool chosen = !selected.isNull() && s.id == selected.id;
		int ms = m_list->ping(s);
		QString ping = ms >= 0 ? tr("%1 ms").arg(ms) : ms == ServerList::PING_NONE ? tr("no answer") : m_list->pinging() ? tr("...") : QString();
		QTreeWidgetItem* item = new QTreeWidgetItem({ chosen ? tr("%1 (in use)").arg(s.name) : s.name, s.regionText(), ping,
		                                              s.official() ? tr("Official") : s.room() ? tr("Temporary") : tr("Unofficial") });
		item->setData(0, Qt::UserRole, s.id);
		item->setToolTip(0, s.room() ? tr("A friend's room: it is here until you leave it") : s.operatorName.isEmpty() ? s.address() : tr("%1, run by %2").arg(s.address(), s.operatorName));
		if (chosen) {
			QFont font = item->font(0);
			font.setBold(true);
			item->setFont(0, font);
		}
		m_tree->addTopLevelItem(item);
		if (s.id == keep) {
			m_tree->setCurrentItem(item);
		}
	}
	for (int column : { 1, 2, 3 }) {
		m_tree->resizeColumnToContents(column);
	}
	m_automatic->setVisible(m_list->automaticAvailable());
	m_automatic->setChecked(m_list->automatic());
	const ServerEntry closer = m_list->closer();
	if (m_list->servers().isEmpty()) {
		m_notice->setText(tr("There are no servers yet. Add the address of one, or take it from a file that its owner gave you."));
	} else if (!closer.isNull()) {
		m_notice->setText(tr("%1 is closer to you (%2 ms). Your name and account there would be new.").arg(closer.name).arg(m_list->ping(closer)));
	} else {
		m_notice->clear();
	}
	m_notice->setVisible(!m_notice->text().isEmpty());
	m_filling = false;
	updateButtons();
}

void ServerListDialog::updateButtons() {
	const ServerEntry* s = m_list->find(current());
	const bool added = s && s->source == ServerEntry::Source::Added;
	m_use->setEnabled(s && s->id != m_list->selected().id);
	m_edit->setEnabled(added);
	m_remove->setEnabled(added);
}

void ServerListDialog::use() {
	m_list->select(current());
}

void ServerListDialog::edit(const ServerEntry& server) {
	QDialog dialog(this);
	dialog.setWindowTitle(server.isNull() ? tr("Add a server") : tr("Change the server"));
	QFormLayout* form = new QFormLayout(&dialog);
	QLineEdit* address = new QLineEdit(server.isNull() ? QString() : server.address());
	address->setPlaceholderText(tr("online.example.org or 203.0.113.5:7350"));
	address->setMinimumWidth(320);
	address->setEnabled(server.isNull());
	QLineEdit* key = new QLineEdit(server.isNull() ? QString() : server.key);
	key->setPlaceholderText(tr("from whoever runs the server"));
	QLineEdit* name = new QLineEdit(server.name);
	name->setMaxLength(48);
	QComboBox* tls = new QComboBox;
	if (server.isNull()) {
		tls->addItem(tr("Automatic (on port 443)"), -1);
	}
	tls->addItem(tr("Yes (https)"), 1);
	tls->addItem(tr("No (http)"), 0);
	if (!server.isNull()) {
		tls->setCurrentIndex(tls->findData(server.ssl ? 1 : 0));
	}
	form->addRow(tr("Address:"), address);
	form->addRow(tr("Server key:"), key);
	form->addRow(tr("Name:"), name);
	form->addRow(tr("Encrypted:"), tls);
	QLabel* problem = new QLabel;
	problem->setWordWrap(true);
	problem->hide();
	form->addRow(problem);
	QDialogButtonBox* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
	form->addRow(buttons);
	connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
	connect(buttons, &QDialogButtonBox::accepted, &dialog, [&]() {
		QString error;
		const bool first = m_list->selected().isNull();
		QString id = m_list->add(name->text(), address->text(), key->text(), tls->currentData().toInt(), &error);
		if (id.isEmpty()) {
			problem->setText(error);
			problem->show();
			return;
		}
		if (first) {
			m_list->select(id);
		}
		dialog.accept();
	});
	if (dialog.exec() == QDialog::Accepted) {
		m_list->refreshPings();
	}
}

void ServerListDialog::removeCurrent() {
	const ServerEntry* s = m_list->find(current());
	if (!s || QMessageBox::question(this, windowTitle(), tr("Remove %1 from your servers?").arg(s->name)) != QMessageBox::Yes) {
		return;
	}
	QString error;
	if (!m_list->remove(QString(s->id), &error)) {
		QMessageBox::warning(this, windowTitle(), error);
	}
}

void ServerListDialog::import() {
	QString file = QFileDialog::getOpenFileName(this, tr("A server's file"), QString(), tr("Server files (*.json)"));
	if (file.isEmpty()) {
		return;
	}
	QString error;
	int count = m_list->import(file, &error);
	if (!count) {
		QMessageBox::warning(this, windowTitle(), tr("No server was added: %1.").arg(error));
		return;
	}
	m_list->refreshPings();
}
