/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#include "MixView.h"

#include "CoreController.h"
#include "MixController.h"

#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QGridLayout>
#include <QInputDialog>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QUrl>

#include <mgba/core/thread.h>

#include "moc_MixView.cpp"

using namespace QGBA;

namespace {

const int MAX_SONGS = 16;

}

MixView::MixView(std::shared_ptr<CoreController> controller, MixController* mixes, QWidget* parent)
	: QWidget(parent)
	, m_controller(controller)
	, m_mixes(mixes)
{
	setWindowTitle(tr("Mixes"));

	m_list = new QComboBox;
	m_list->setObjectName("mixList");
	m_about = new QLabel;
	m_about->setWordWrap(true);
	m_songs = new QLabel;
	m_songs->setObjectName("mixSongs");
	m_songs->setWordWrap(true);
	m_songs->setTextInteractionFlags(Qt::TextSelectableByMouse);
	m_log = new QPlainTextEdit;
	m_log->setReadOnly(true);
	m_log->setMaximumBlockCount(500);
	m_reload = new QPushButton(tr("&Reload"));
	m_reload->setToolTip(tr("Look for mixes and read their files again"));
	QPushButton* create = new QPushButton(tr("&New mix..."));
	QPushButton* folder = new QPushButton(tr("&Open folder"));

	QGridLayout* layout = new QGridLayout(this);
	QLabel* listLabel = new QLabel(tr("&Mix for this game:"));
	listLabel->setBuddy(m_list);
	layout->addWidget(listLabel, 0, 0);
	layout->addWidget(m_list, 0, 1, 1, 3);
	layout->addWidget(m_about, 1, 0, 1, 4);
	layout->addWidget(create, 2, 1);
	layout->addWidget(folder, 2, 2);
	layout->addWidget(m_reload, 2, 3);
	layout->addWidget(new QLabel(tr("<b>Playing now</b>")), 3, 0, 1, 4);
	layout->addWidget(m_songs, 4, 0, 1, 4);
	layout->addWidget(new QLabel(tr("<b>Messages</b>")), 5, 0, 1, 4);
	layout->addWidget(m_log, 6, 0, 1, 4);
	layout->setColumnStretch(0, 1);
	layout->setRowStretch(6, 1);
	resize(520, 460);

	connect(m_list, QOverload<int>::of(&QComboBox::activated), this, &MixView::chooseMix);
	connect(create, &QPushButton::clicked, this, &MixView::createMix);
	connect(folder, &QPushButton::clicked, this, &MixView::openFolder);
	connect(m_reload, &QPushButton::clicked, m_mixes, [this]() {
		m_mixes->reload();
	});
	connect(m_mixes, &MixController::changed, this, &MixView::refresh);
	connect(m_mixes, &MixController::messagePosted, m_log, &QPlainTextEdit::appendPlainText);
	for (const QString& message : m_mixes->messages()) {
		m_log->appendPlainText(message);
	}

	connect(&m_timer, &QTimer::timeout, this, &MixView::updateSongs);
	m_timer.start(100);
	refresh();
	updateSongs();
}

void MixView::refresh() {
	m_list->clear();
	m_list->addItem(tr("None"), QString());
	m_about->clear();
	int current = 0;
	for (const MixController::Mix& mix : MixController::mixesFor(m_controller->thread()->core, m_controller->crc32())) {
		m_list->addItem(mix.name, mix.path);
		if (mix.path != m_mixes->current()) {
			continue;
		}
		current = m_list->count() - 1;
		QStringList about;
		if (!mix.author.isEmpty()) {
			about.append(tr("By %1").arg(mix.author));
		}
		if (!mix.description.isEmpty()) {
			about.append(mix.description);
		}
		m_about->setText(about.join("\n"));
	}
	m_about->setTextFormat(Qt::PlainText);
	m_list->setCurrentIndex(current);
	if (m_list->count() == 1) {
		m_about->setText(tr("There is no mix for this game yet. New mix makes a folder to start from."));
	}
	m_last.clear();
}

void MixView::updateSongs() {
	QVector<mMixSongStatus> songs(MAX_SONGS);
	int count = 0;
	bool any = false;
	{
		CoreController::Interrupter interrupter(m_controller);
		if (m_controller->mix()) {
			any = true;
			count = mMixGetSongs(m_controller->mix(), songs.data(), MAX_SONGS);
		}
	}
	songs.resize(count);
	if (!any) {
		m_songs->setText(tr("Choose or make a mix to see the numbers of the game's songs and sounds."));
		return;
	}
	if (!count) {
		m_songs->setText(tr("This game's sound engine isn't one that mixes know, so that its songs have no numbers here. "
		                    "Scripts can still replace its music (doc/mixes.md)."));
		return;
	}
	QStringList lines;
	for (int i = 0; i < count; ++i) {
		const mMixSongStatus& song = songs[i];
		if (!song.header) {
			continue;
		}
		QString name = song.song >= 0 ? tr("song %1").arg(song.song) : tr("a song without a number");
		QString state = song.playing ? tr("playing") : tr("stopped");
		if (song.replaced) {
			state += tr(", from the mix");
		}
		lines.append(tr("Player %1: %2 (%3)").arg(song.player).arg(name, state));
		if (song.playing && i < m_last.size() && (!m_last[i].playing || m_last[i].header != song.header)) {
			m_log->appendPlainText(tr("Player %1 starts %2").arg(song.player).arg(name));
		}
	}
	m_songs->setText(lines.isEmpty() ? tr("Nothing yet") : lines.join("\n"));
	m_last = songs;
}

void MixView::chooseMix(int index) {
	m_mixes->choose(m_list->itemData(index).toString());
}

void MixView::createMix() {
	bool ok;
	QString name = QInputDialog::getText(this, tr("New mix"), tr("Name of the mix:"), QLineEdit::Normal, QString(), &ok);
	if (!ok) {
		return;
	}
	QString error;
	QString path = m_mixes->create(name, &error);
	if (path.isEmpty()) {
		QMessageBox::warning(this, tr("New mix"), error);
		return;
	}
	m_mixes->choose(path);
	QDesktopServices::openUrl(QUrl::fromLocalFile(path));
}

void MixView::openFolder() {
	QString path = m_mixes->current().isEmpty() ? MixController::folder() : m_mixes->current();
	QDir().mkpath(path);
	QDesktopServices::openUrl(QUrl::fromLocalFile(path));
}
