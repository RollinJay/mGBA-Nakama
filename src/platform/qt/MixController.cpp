/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#include "MixController.h"

#include "ConfigController.h"
#include "CoreController.h"
#ifdef ENABLE_SCRIPTING
#include "scripting/ScriptingController.h"
#endif

#include <QDir>
#include <QEvent>
#include <QFile>
#include <QSettings>

#include <mgba/core/core.h>
#include <mgba/core/thread.h>
#include <mgba/feature/mix.h>
#ifdef ENABLE_SCRIPTING
#include <mgba/script.h>
#endif

#include "moc_MixController.cpp"

using namespace QGBA;

namespace {

const char* const SETTINGS_GROUP = "mixes";
const char* const NO_MIX = "-"; // can't be confused with a mix, as it isn't shown without a mix.ini
const int MAX_MESSAGES = 500;

QString gameKey(const mCore* core, uint32_t crc32) {
	mGameInfo info{};
	core->getGameInfo(core, &info);
	QString code = QString::fromLatin1(info.code, qstrnlen(info.code, sizeof(info.code)));
	for (QChar c : code) {
		if (!c.isLetterOrNumber()) {
			code.clear();
			break;
		}
	}
	return code.isEmpty() ? QString::number(crc32, 16).rightJustified(8, '0') : code;
}

std::unique_ptr<QSettings> settings() {
	// Its own, as this can be on the thread of a match
	auto settings = std::make_unique<QSettings>(ConfigController::configDir() + "/qt.ini", QSettings::IniFormat);
	settings->beginGroup(SETTINGS_GROUP);
	return settings;
}

#ifdef ENABLE_SCRIPTING
void setupScript(mScriptContext* context, void*) {
#ifdef USE_FREETYPE
	QFile font(":/font.ttf");
	if (font.open(QIODevice::ReadOnly)) {
		QByteArray data = font.readAll();
		mScriptContextSetDefaultFont(context, data.constData(), data.size(), 5.75);
	}
#else
	Q_UNUSED(context);
#endif
}
#endif

}

MixController::MixController(QObject* parent)
	: QObject(parent)
{
	m_logger.p = this;
	m_logger.log = [](mLogger* log, int, enum mLogLevel level, const char* format, va_list args) {
		va_list argc;
		va_copy(argc, args);
		QString message = QString::vasprintf(format, argc);
		va_end(argc);
		// Scripts write on the thread that runs the game
		QMetaObject::invokeMethod(static_cast<Logger*>(log)->p, "postMessage", Qt::AutoConnection,
		                          Q_ARG(int, level), Q_ARG(const QString&, message));
	};
}

QString MixController::folder() {
	return ConfigController::configDir() + "/mixes";
}

QList<MixController::Mix> MixController::mixesFor(const mCore* core, uint32_t crc32) {
	QList<Mix> mixes;
	QDir dir(folder());
	for (const QString& name : dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name | QDir::IgnoreCase)) {
		QString path = dir.filePath(name);
		mMixInfo info;
		if (!mMixInfoLoad(&info, path.toUtf8().constData())) {
			continue;
		}
		if (mMixInfoMatches(&info, core, crc32)) {
			Mix mix;
			mix.path = path;
			mix.name = QString::fromUtf8(info.name);
			mix.author = QString::fromUtf8(info.author);
			mix.description = QString::fromUtf8(info.description);
			if (info.patch) {
				mix.patch = QDir(path).filePath(QString::fromUtf8(info.patch));
			}
			mixes.append(mix);
		}
		mMixInfoDeinit(&info);
	}
	return mixes;
}

QString MixController::choice(const mCore* core, uint32_t crc32) {
	QList<Mix> mixes = mixesFor(core, crc32);
	QString chosen = settings()->value(gameKey(core, crc32)).toString();
	if (mixes.isEmpty() || chosen == NO_MIX) {
		return {};
	}
	for (const Mix& mix : mixes) {
		if (QDir(mix.path).dirName() == chosen) {
			return mix.path;
		}
	}
	return mixes.first().path;
}

mMix* MixController::open(const QString& path, bool online, mLogger* logger) {
	mMixOptions options{};
	options.online = online;
	options.logger = logger;
#ifdef ENABLE_SCRIPTING
	options.setupScript = setupScript;
#endif
	return mMixOpen(path.toUtf8().constData(), &options);
}

void MixController::setController(std::shared_ptr<CoreController> controller) {
	if (m_controller) {
		m_controller->disconnect(this);
	}
	m_controller = std::move(controller);
	m_messages.clear();
	m_current.clear();
	m_patched.clear();
	if (!m_controller) {
		return;
	}
	// What the mix itself has to say comes with the rest of the game's log
	connect(m_controller.get(), &CoreController::logPosted, this, [this](int level, int category, const QString& message) {
		static const int mixes = mLogCategoryById("feature.mix");
		static const int media = mLogCategoryById("feature.mix.media");
		if (category == mixes || category == media) {
			postMessage(level, message);
		}
	});
	connect(m_controller.get(), &CoreController::stopping, this, [this]() {
		setController(nullptr);
	});

	mCore* core = m_controller->thread()->core;
	uint32_t crc32 = m_controller->crc32();
	QString path = choice(core, crc32);
	for (const Mix& mix : mixesFor(core, crc32)) {
		if (mix.path == path && !mix.patch.isEmpty()) {
			if (QFile::exists(mix.patch)) {
				m_controller->loadPatch(mix.patch);
				m_patched = path;
			} else {
				postMessage(mLOG_ERROR, tr("%1 is missing").arg(mix.patch));
			}
		}
	}
	load(path);
}

void MixController::setVideoBackend(VideoBackend* backend) {
	m_backend = backend;
	if (m_controller) {
		CoreController::Interrupter interrupter(m_controller);
		if (m_controller->mix()) {
			mMixSetVideoBackend(m_controller->mix(), backend);
		}
	}
}

void MixController::updateVideoScale() {
	if (m_controller) {
		CoreController::Interrupter interrupter(m_controller);
		if (m_controller->mix()) {
			mMixSetVideoScale(m_controller->mix(), m_controller->videoScale());
		}
	}
}

void MixController::load(const QString& path) {
	m_current.clear();
	mMix* mix = nullptr;
	if (!path.isEmpty()) {
		// What is wrong with the files comes up while they are read, on this thread
		mLogger* old = mLogGetContext();
		mLogSetThreadLogger(&m_logger);
		mix = open(path, false, &m_logger);
		mLogSetThreadLogger(old);
	}
	if (mix) {
		m_current = path;
		mMixSetVideoBackend(mix, m_backend);
	}
	m_controller->setMix(mix);
	emit changed();
}

void MixController::choose(const QString& path) {
	if (!m_controller) {
		return;
	}
	mCore* core = m_controller->thread()->core;
	QString key = gameKey(core, m_controller->crc32());
	settings()->setValue(key, path.isEmpty() ? QString(NO_MIX) : QDir(path).dirName());
	load(path);

	bool patch = false;
	for (const Mix& mix : mixesFor(core, m_controller->crc32())) {
		patch = patch || (mix.path == path && !mix.patch.isEmpty());
	}
	if ((patch && m_patched != path) || (!m_patched.isEmpty() && m_patched != path)) {
		postMessage(mLOG_INFO, tr("The change to the game itself comes when you open the game again."));
	}
}

void MixController::reload() {
	if (m_controller) {
		load(m_current.isEmpty() ? choice(m_controller->thread()->core, m_controller->crc32()) : m_current);
	}
}

QString MixController::create(const QString& name, QString* error) {
	QString folderName;
	for (QChar c : name.trimmed()) {
		folderName += c.isLetterOrNumber() || QStringLiteral(" -_").contains(c) ? c : QChar('_');
	}
	QDir dir(folder());
	if (folderName.isEmpty() || !m_controller) {
		*error = tr("A mix needs a name.");
		return {};
	}
	if (dir.exists(folderName)) {
		*error = tr("There already is a mix in the folder %1.").arg(folderName);
		return {};
	}
	QString path = dir.filePath(folderName);
	for (const char* sub : { "music", "sounds", "movies" }) {
		if (!dir.mkpath(folderName + "/" + sub)) {
			*error = tr("Can't make the folder %1.").arg(path);
			return {};
		}
	}
	QFile resource(":/mix-template.ini");
	QFile file(QDir(path).filePath("mix.ini"));
	if (!resource.open(QIODevice::ReadOnly) || !file.open(QIODevice::WriteOnly)) {
		*error = tr("Can't write to the folder %1.").arg(path);
		return {};
	}
	QByteArray text = resource.readAll();
	text.replace("@NAME@", name.trimmed().toUtf8());
	text.replace("@GAME@", gameKey(m_controller->thread()->core, m_controller->crc32()).toLatin1());
	if (file.write(text) != text.size()) {
		*error = tr("Can't write to the folder %1.").arg(path);
		return {};
	}
	return path;
}

void MixController::postMessage(int level, const QString& message) {
	QString line = message;
	if (level == mLOG_ERROR) {
		line = tr("Error: %1").arg(message);
	} else if (level == mLOG_WARN) {
		line = tr("Warning: %1").arg(message);
	}
	m_messages.append(line);
	if (m_messages.size() > MAX_MESSAGES) {
		m_messages.removeFirst();
	}
	emit messagePosted(line);
}

bool MixController::eventFilter(QObject* object, QEvent* event) {
#ifdef ENABLE_SCRIPTING
	if (!m_controller) {
		return false;
	}
	switch (event->type()) {
	case QEvent::FocusOut:
	case QEvent::WindowDeactivate:
	case QEvent::KeyPress:
	case QEvent::KeyRelease:
	case QEvent::MouseButtonPress:
	case QEvent::MouseButtonRelease:
	case QEvent::MouseMove:
	case QEvent::Wheel:
		break;
	default:
		return false;
	}
	if (m_controller->mix() && mMixGetInfo(m_controller->mix())->script) {
		CoreController::Interrupter interrupter(m_controller);
		mScriptContext* script = mMixScriptContext(m_controller->mix());
		if (script) {
			ScriptingController::inputEvent(script, m_controller.get(), object, event);
		}
	}
#else
	Q_UNUSED(object);
	Q_UNUSED(event);
#endif
	return false;
}
