/* SPDX-License-Identifier: MIT
 * Part of netplay-servers (RelayDialog.h). */
#include "RelayDialog.h"

#include "Room.h"

#include <QDesktopServices>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QStackedWidget>
#include <QUrl>
#include <QVBoxLayout>

using namespace NetplayServers;

namespace {

QLabel* text(const QString& words) {
	QLabel* label = new QLabel(words);
	label->setWordWrap(true);
	label->setTextFormat(Qt::RichText);
	return label;
}

QPushButton* link(const QString& words, const char* url) {
	QPushButton* button = new QPushButton(words);
	QObject::connect(button, &QPushButton::clicked, [url]() { QDesktopServices::openUrl(QUrl(QString::fromLatin1(url))); });
	return button;
}

}

void RelayDialog::open(QWidget* parent, const QString& current, std::function<void(const QString&)> save) {
	RelayDialog* dialog = new RelayDialog(parent, current, save);
	dialog->setAttribute(Qt::WA_DeleteOnClose);
	dialog->show();
}

RelayDialog::RelayDialog(QWidget* parent, const QString& current, std::function<void(const QString&)> save)
	: QDialog(parent)
	, m_current(current)
	, m_save(save) {
	setWindowTitle(tr("Your community's own relay"));
	resize(560, 560);
	QVBoxLayout* layout = new QVBoxLayout(this);
	m_pages = new QStackedWidget;
	layout->addWidget(m_pages);

	QWidget* setup = new QWidget;
	QVBoxLayout* steps = new QVBoxLayout(setup);
	steps->setContentsMargins(0, 0, 0, 0);
	steps->addWidget(text(tr("When players hide their IP addresses, rooms go through a relay at Cloudflare, close to each player. "
	                         "Everyone shares one free relay, which can fill up. A community that plays a lot can have its own: "
	                         "its rooms, and everyone who comes into them, use that one.")));
	steps->addWidget(text(tr("It is free and takes about five minutes. The relay stops itself before it could cost anything "
	                         "(Cloudflare gives 1,000 GB a month free, and a match uses about 50 MB an hour).")));
	steps->addWidget(text(tr("<b>1.</b> Make a free Cloudflare account, or sign in to yours.")));
	steps->addWidget(link(tr("Open Cloudflare's sign-up page"), "https://dash.cloudflare.com/sign-up"));
	steps->addWidget(text(tr("<b>2.</b> Make an API token: <i>Create Token</i>, then <i>Create Custom Token</i>. Give it these three permissions:"
	                         "<ul><li>Account · Workers Scripts · Edit</li>"
	                         "<li>Account · Cloudflare Realtime · Edit</li>"
	                         "<li>Account · Account Analytics · Read</li></ul>"
	                         "Under <i>Account Resources</i>, choose your account. Then <i>Continue to summary</i>, <i>Create Token</i>, and copy it.")));
	steps->addWidget(link(tr("Open the API Tokens page"), "https://dash.cloudflare.com/profile/api-tokens"));
	steps->addWidget(text(tr("<b>3.</b> Paste the token here. It goes to Cloudflare only; your relay keeps it there, to see how much it is used.")));
	QHBoxLayout* line = new QHBoxLayout;
	m_token = new QLineEdit;
	m_token->setEchoMode(QLineEdit::Password);
	m_token->setPlaceholderText(tr("The API token"));
	m_token->setMaxLength(400);
	m_go = new QPushButton(tr("Set up my relay"));
	line->addWidget(m_token, 1);
	line->addWidget(m_go);
	steps->addLayout(line);
	m_progress = new QLabel;
	m_progress->setTextFormat(Qt::PlainText);
	m_progress->setWordWrap(true);
	steps->addWidget(m_progress);
	steps->addStretch();
	m_pages->addWidget(setup);

	QWidget* using_ = new QWidget;
	QVBoxLayout* usingLayout = new QVBoxLayout(using_);
	usingLayout->setContentsMargins(0, 0, 0, 0);
	m_using = new QLabel;
	m_using->setWordWrap(true);
	m_using->setTextFormat(Qt::PlainText);
	m_using->setTextInteractionFlags(Qt::TextSelectableByMouse);
	usingLayout->addWidget(m_using);
	usingLayout->addWidget(text(tr("How much it was used is on your Cloudflare dashboard, under <i>Realtime</i>, <i>TURN Server</i>.")));
	QHBoxLayout* buttons = new QHBoxLayout;
	QPushButton* again = new QPushButton(tr("Set it up again"));
	QPushButton* stop = new QPushButton(tr("Stop using it"));
	buttons->addWidget(again);
	buttons->addWidget(stop);
	buttons->addStretch();
	usingLayout->addLayout(buttons);
	usingLayout->addStretch();
	m_pages->addWidget(using_);

	QHBoxLayout* bottom = new QHBoxLayout;
	bottom->addStretch();
	QPushButton* close = new QPushButton(tr("Close"));
	bottom->addWidget(close);
	layout->addLayout(bottom);

	connect(close, &QPushButton::clicked, this, &QDialog::close);
	connect(m_go, &QPushButton::clicked, this, &RelayDialog::start);
	connect(m_token, &QLineEdit::returnPressed, this, &RelayDialog::start);
	connect(again, &QPushButton::clicked, this, [this]() { m_pages->setCurrentIndex(0); });
	connect(stop, &QPushButton::clicked, this, [this]() {
		m_current.clear();
		m_save(QString());
		m_progress->setText(tr("Your rooms use the shared relay again."));
		m_pages->setCurrentIndex(0);
	});
	showCurrent();
}

void RelayDialog::showCurrent() {
	if (m_current.isEmpty()) {
		m_pages->setCurrentIndex(0);
		return;
	}
	m_using->setText(tr("Your rooms, and the guests in them, use your relay:\n%1").arg(m_current));
	m_pages->setCurrentIndex(1);
}

void RelayDialog::start() {
	const QString token = m_token->text().trimmed();
	if (m_process || token.isEmpty()) {
		return;
	}
	const QString path = Room::program();
	if (path.isEmpty()) {
		m_progress->setText(tr("The program nakama-room, which sets up the relay, is missing."));
		return;
	}
	m_go->setEnabled(false);
	m_token->setEnabled(false);
	m_progress->setText(tr("Starting..."));
	m_unread.clear();
	m_process = new QProcess(this);
	m_process->setProcessChannelMode(QProcess::ForwardedErrorChannel);
	connect(m_process, &QProcess::readyReadStandardOutput, this, &RelayDialog::readLines);
	connect(m_process, static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(&QProcess::finished), this, [this]() {
		readLines();
		m_process->deleteLater();
		m_process = nullptr;
		m_go->setEnabled(true);
		m_token->setEnabled(true);
	});
	m_process->start(path, { QStringLiteral("relay") });
	m_process->write(token.toUtf8() + '\n'); // the channel stays open for an answer, if it asks
	m_token->clear();
}

void RelayDialog::readLines() {
	if (!m_process) {
		return;
	}
	m_unread += m_process->readAllStandardOutput();
	for (int n; (n = m_unread.indexOf('\n')) >= 0;) {
		const QJsonObject o = QJsonDocument::fromJson(m_unread.left(n)).object();
		m_unread.remove(0, n + 1);
		const QString what = o.value(QStringLiteral("event")).toString();
		const QString words = o.value(QStringLiteral("text")).toString().left(400);
		if (what == QLatin1String("step")) {
			m_progress->setText(words + QStringLiteral("..."));
		} else if (what == QLatin1String("ask")) {
			const int count = o.value(QStringLiteral("count")).toInt();
			bool remove = false;
			if (o.value(QStringLiteral("ask")).toString() == QLatin1String("old_keys") && count > 0 && count <= 1000) {
				QMessageBox box(QMessageBox::Question, tr("Your community's own relay"),
				                tr("Your relay no longer uses %n older key(s) for Cloudflare's TURN server. Remove them?", nullptr, count),
				                QMessageBox::NoButton, this);
				box.setInformativeText(tr("Matches going through your relay right now may be cut off. Kept, they do no harm, "
				                          "but the passwords made with them work for up to a day, and the relay cannot stop them."));
				QPushButton* yes = box.addButton(tr("Remove them"), QMessageBox::AcceptRole);
				box.setDefaultButton(box.addButton(tr("Keep them"), QMessageBox::RejectRole));
				box.exec();
				remove = box.clickedButton() == yes;
			}
			// Not a question for the player: unanswered, the keys are kept.
			if (m_process) {
				m_process->write(remove ? "remove\n" : "keep\n");
				m_process->closeWriteChannel();
			}
		} else if (what == QLatin1String("failed")) {
			m_progress->setText(words);
		} else if (what == QLatin1String("done")) {
			const QString url = o.value(QStringLiteral("url")).toString();
			if (url.startsWith(QLatin1String("https://")) && url.size() < 300) {
				m_current = url;
				m_save(url);
				showCurrent();
				if (!o.value(QStringLiteral("ready")).toBool()) {
					m_using->setText(m_using->text() + tr("\n\nCloudflare may take a few minutes before it answers; until then your rooms use the shared relay."));
				}
			}
		}
	}
	if (m_unread.size() > 64 * 1024) {
		m_unread.clear();
	}
}
