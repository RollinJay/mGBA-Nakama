/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#pragma once

#include <QTimer>
#include <QVector>
#include <QWidget>

#include <mgba/feature/mix.h>

#include <memory>

class QComboBox;
class QLabel;
class QPlainTextEdit;
class QPushButton;

namespace QGBA {

class CoreController;
class MixController;

// Chooses the mix of the game that runs, and shows what plays to people who make mixes
class MixView : public QWidget {
Q_OBJECT

public:
	MixView(std::shared_ptr<CoreController>, MixController*, QWidget* parent = nullptr);

private slots:
	void refresh();
	void updateSongs();
	void chooseMix(int index);
	void createMix();
	void openFolder();

private:
	std::shared_ptr<CoreController> m_controller;
	MixController* m_mixes;

	QComboBox* m_list;
	QLabel* m_about;
	QLabel* m_songs;
	QPlainTextEdit* m_log;
	QPushButton* m_reload;
	QTimer m_timer;
	QVector<mMixSongStatus> m_last;
};

}
