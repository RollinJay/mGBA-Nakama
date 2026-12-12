/* SPDX-License-Identifier: MIT
 * Part of netplay-servers: the server list, the matchmaking settings and the community
 * servers that the mGBA and melonDS forks share. */
#pragma once

#include <QList>
#include <QString>
#include <QStringList>
#include <QVariantMap>

namespace NetplayServers {

/* The regions that searches go by: IKEMEN GO's table (nakama/hostproto/regions.go and
 * nakama/modules/ikemen_regions.lua in RollinJay/IkemenGo-Nakama), so that the same
 * server modules serve them. */
struct Region {
	const char* id;
	const char* label;
	QStringList neighbours;
};

namespace Regions {

const QList<Region>& all();
bool known(const QString& id);
/* "NA West"; the id itself for a region outside the table. */
QString label(const QString& id);
/* The regions searched after id's own: those it lists and those that list it. */
QStringList nearby(const QString& id);
/* Lowercase letters, digits and dashes, at most 16. */
bool validId(const QString& id);

/* The region of a time zone (an IANA name), by its name or else its standard offset from
 * UTC in minutes; empty when it tells nothing (UTC, for one). */
QString ofTimeZone(const QString& name, int standardOffsetMinutes);
/* The region of this computer's time zone; empty when it tells nothing. */
QString guess();

/* Whom a search may meet. */
enum class Stage { Own, Nearby, World };

/* The terms of a matchmaker ticket, as ikemen_regions.lua writes them: they hold
 * whichever of two tickets the matchmaker checks, so that a search that meets anyone
 * never pulls a player out of their region before that player's own wait is over. */
struct Terms {
	QStringList clauses;
	QVariantMap strings;
	QVariantMap numbers;
};
Terms terms(const QString& region, Stage);
/* The number of a region id in the terms (ikemen_regions.lua, M.code). */
int code(const QString& id);

}

}
