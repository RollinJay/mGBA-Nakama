/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#pragma once

#include <QList>
#include <QObject>
#include <QStringList>

#include <mgba/core/log.h>

#include <memory>

struct mCore;
struct mMix;
struct mScriptContext;
struct VideoBackend;

namespace QGBA {

class CoreController;

// Finds the mixes (doc/mixes.md) in the settings folder and puts them on the games that they
// are for.
class MixController : public QObject {
Q_OBJECT

public:
	struct Mix {
		QString path;
		QString name;
		QString author;
		QString description;
		QString patch; // the whole path, or empty
	};

	MixController(QObject* parent = nullptr);

	// These can be called on any thread
	static QString folder();
	static QList<Mix> mixesFor(const mCore*, uint32_t crc32);
	// The one that the player chose, or else the first. Empty for none.
	static QString choice(const mCore*, uint32_t crc32);
	static mMix* open(const QString& path, bool online, mLogger*);

	// Before the game starts
	void setController(std::shared_ptr<CoreController>);
	void setVideoBackend(VideoBackend*);
	void updateVideoScale();

	// For the game that runs. An empty path is for no mix.
	void choose(const QString& path);
	void reload();
	QString current() const { return m_current; }
	// Makes a folder to start a mix from, and returns its path
	QString create(const QString& name, QString* error);

	QStringList messages() const { return m_messages; }

signals:
	void changed();
	void messagePosted(const QString&);

protected:
	bool eventFilter(QObject*, QEvent*) override;

private slots:
	void postMessage(int level, const QString&);

private:
	void load(const QString& path);

	struct Logger : mLogger {
		MixController* p;
	} m_logger{};

	std::shared_ptr<CoreController> m_controller;
	VideoBackend* m_backend = nullptr;
	QString m_current;
	QString m_patched; // the mix whose patch the game started with
	QStringList m_messages;
};

}
