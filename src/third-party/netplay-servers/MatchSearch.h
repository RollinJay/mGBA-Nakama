/* SPDX-License-Identifier: MIT
 * Part of netplay-servers. */
#pragma once

#include "Regions.h"

#include <QJsonObject>
#include <QObject>
#include <QTimer>

namespace NetplayServers {

/* A search for an opponent, as IKEMEN GO's: players of the own region first, then those
 * of the nearby regions too, then anyone; or anyone from the start (an open search).
 * Nakama cannot change a matchmaker ticket, so each stage is a new one: ticket() asks for
 * the earlier one's removal and for the new one. */
class MatchSearch : public QObject {
	Q_OBJECT

public:
	/* How long the stages last: the server's (its RPC ikemen_region_info), or these. */
	struct Rules {
		int ownSeconds = 20;
		int nearbySeconds = 20;
		QString open = QStringLiteral("allowed");   // open searches: "allowed", "off" or "only"
		/* An answer of ikemen_region_info; the defaults for what it lacks. */
		static Rules fromJson(const QJsonObject&);
	};
	static QString rulesRpc() { return QStringLiteral("ikemen_region_info"); }

	struct Ticket {
		QString query;
		QVariantMap strings;
		QVariantMap numbers;
	};

	explicit MatchSearch(QObject* parent = nullptr);

	/* Starts: what the ticket asks for besides the region, the player's region (empty:
	 * none, and the search is worldwide), and whether the player wants an open search. */
	void start(const Ticket& base, const QString& region, bool open, const Rules&);
	void stop();
	bool active() const { return m_active; }
	Regions::Stage stage() const { return m_stage; }
	/* Whom it looks for: "players in NA West", "players in or near NA West", "players worldwide". */
	QString describe() const;

signals:
	void ticket(const NetplayServers::MatchSearch::Ticket&);

private:
	void enter(Regions::Stage);

	bool m_active = false;
	Ticket m_base;
	QString m_region;
	QString m_id;
	bool m_open = false;
	bool m_serverRule = false;
	Rules m_rules;
	Regions::Stage m_stage = Regions::Stage::World;
	QTimer m_timer;
};

}

Q_DECLARE_METATYPE(NetplayServers::MatchSearch::Ticket)
