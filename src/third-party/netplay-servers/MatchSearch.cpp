/* SPDX-License-Identifier: MIT
 * Part of netplay-servers (MatchSearch.h). */
#include "MatchSearch.h"

#include <QRandomGenerator>

using namespace NetplayServers;

MatchSearch::Rules MatchSearch::Rules::fromJson(const QJsonObject& o) {
	Rules r;
	r.ownSeconds = qBound(0, o.value(QStringLiteral("own_seconds")).toInt(r.ownSeconds), 300);
	r.nearbySeconds = qBound(0, o.value(QStringLiteral("nearby_seconds")).toInt(r.nearbySeconds), 300);
	QString open = o.value(QStringLiteral("open")).toString();
	if (open == QLatin1String("off") || open == QLatin1String("only")) {
		r.open = open;
	}
	return r;
}

MatchSearch::MatchSearch(QObject* parent)
	: QObject(parent) {
	m_timer.setSingleShot(true);
	connect(&m_timer, &QTimer::timeout, this, [this]() {
		if (!m_active) {
			return;
		}
		enter(m_stage == Regions::Stage::Own && m_rules.nearbySeconds > 0 && Regions::known(m_region) ? Regions::Stage::Nearby : Regions::Stage::World);
	});
}

void MatchSearch::start(const Ticket& base, const QString& region, bool open, const Rules& rules) {
	stop();
	m_active = true;
	m_base = base;
	m_rules = rules;
	m_region = Regions::validId(region) ? region : QString();
	m_serverRule = (rules.open == QLatin1String("off") && open) || (rules.open == QLatin1String("only") && !open);
	m_open = rules.open == QLatin1String("only") || (open && rules.open != QLatin1String("off"));
	m_id = QStringLiteral("%1").arg(QRandomGenerator::global()->generate64(), 16, 16, QLatin1Char('0'));
	if (m_open || m_region.isEmpty()) {
		enter(Regions::Stage::World);
	} else if (rules.ownSeconds > 0) {
		enter(Regions::Stage::Own);
	} else if (rules.nearbySeconds > 0 && Regions::known(m_region)) {
		enter(Regions::Stage::Nearby);
	} else {
		enter(Regions::Stage::World);
	}
}

void MatchSearch::stop() {
	m_active = false;
	m_timer.stop();
}

void MatchSearch::enter(Regions::Stage stage) {
	m_stage = stage;
	Ticket t = m_base;
	if (!m_region.isEmpty()) {
		// the server's module, where it has one, reads these and writes the terms itself
		t.strings.insert(QStringLiteral("region"), m_region);
		t.strings.insert(QStringLiteral("region_client"), QStringLiteral("1"));
		t.strings.insert(QStringLiteral("region_search"), m_open ? QStringLiteral("open") : QStringLiteral("priority"));
		t.strings.insert(QStringLiteral("region_stage"), stage == Regions::Stage::Own    ? QStringLiteral("own") :
		                                                 stage == Regions::Stage::Nearby ? QStringLiteral("near") :
		                                                                                   QStringLiteral("world"));
		t.strings.insert(QStringLiteral("region_search_id"), m_id);
		const Regions::Terms terms = Regions::terms(m_region, stage);
		for (const QString& clause : terms.clauses) {
			t.query += QLatin1Char(' ') + clause;
		}
		for (auto it = terms.strings.begin(); it != terms.strings.end(); ++it) {
			t.strings.insert(it.key(), it.value());
		}
		for (auto it = terms.numbers.begin(); it != terms.numbers.end(); ++it) {
			t.numbers.insert(it.key(), it.value());
		}
	}
	if (stage == Regions::Stage::Own) {
		m_timer.start(m_rules.ownSeconds * 1000);
	} else if (stage == Regions::Stage::Nearby) {
		m_timer.start(m_rules.nearbySeconds * 1000);
	}
	emit ticket(t);
}

QString MatchSearch::describe() const {
	QString who = tr("players worldwide");
	if (m_stage == Regions::Stage::Own) {
		who = tr("players in %1").arg(Regions::label(m_region));
	} else if (m_stage == Regions::Stage::Nearby) {
		who = tr("players in or near %1").arg(Regions::label(m_region));
	}
	return m_serverRule ? tr("%1 (the server's rule)").arg(who) : who;
}
