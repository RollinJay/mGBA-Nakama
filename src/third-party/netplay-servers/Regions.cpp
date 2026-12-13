/* SPDX-License-Identifier: MIT
 * Part of netplay-servers (Regions.h). */
#include "Regions.h"

#include <QDateTime>
#include <QTimeZone>

namespace NetplayServers {
namespace Regions {

const QList<Region>& all() {
	static const QList<Region> regions {
		{ "us-west", "NA West", { "us-east", "latam", "oce" } },
		{ "us-east", "NA East", { "us-west", "latam", "eu" } },
		{ "latam", "Central America", { "us-east", "us-west", "sa" } },
		{ "sa", "South America", { "latam", "us-east" } },
		{ "eu", "Europe", { "me", "af", "us-east" } },
		{ "me", "Middle East", { "eu", "sas", "af" } },
		{ "af", "Africa", { "eu", "me" } },
		{ "sas", "South Asia", { "me", "sea" } },
		{ "sea", "Southeast Asia", { "asia", "sas", "oce" } },
		{ "asia", "East Asia", { "sea", "oce", "us-west" } },
		{ "oce", "Oceania", { "sea", "us-west", "asia" } },
	};
	return regions;
}

static const Region* find(const QString& id) {
	for (const Region& r : all()) {
		if (id == QLatin1String(r.id)) {
			return &r;
		}
	}
	return nullptr;
}

bool known(const QString& id) {
	return find(id) != nullptr;
}

QString label(const QString& id) {
	const Region* r = find(id);
	return r ? QString::fromLatin1(r->label) : id;
}

QStringList nearby(const QString& id) {
	QStringList out;
	const Region* self = find(id);
	if (!self) {
		return out;
	}
	for (const Region& r : all()) {
		QString other = QString::fromLatin1(r.id);
		if (other != id && (self->neighbours.contains(other) || r.neighbours.contains(id))) {
			out.append(other);
		}
	}
	return out;
}

bool validId(const QString& id) {
	if (id.isEmpty() || id.size() > 16) {
		return false;
	}
	for (QChar c : id) {
		if (!((c >= QLatin1Char('a') && c <= QLatin1Char('z')) || (c >= QLatin1Char('0') && c <= QLatin1Char('9')) || c == QLatin1Char('-'))) {
			return false;
		}
	}
	return true;
}

int code(const QString& id) {
	qint64 h = 7;
	for (char c : id.toLatin1()) {
		h = (h * 31 + uchar(c)) % 16777213;
	}
	return int(h) + 1;
}

static QString key(const QString& id) {
	return QString(id).replace(QLatin1Char('-'), QLatin1Char('_'));
}

Terms terms(const QString& region, Stage stage) {
	Terms t;
	if (region.isEmpty()) {
		return t;
	}
	const QString group = known(region) ? key(region) : QStringLiteral("custom");
	const int c = code(region);
	// a region outside the table has no nearby ones: its own again
	if (stage == Stage::Nearby && !known(region)) {
		stage = Stage::Own;
	}
	if (stage == Stage::Own) {
		t.numbers.insert(QStringLiteral("region_lock"), c);
		t.clauses << QStringLiteral("+properties.region:%1").arg(region);
	} else if (stage == Stage::Nearby) {
		const QStringList near = nearby(region);
		for (const Region& r : all()) {
			QString id = QString::fromLatin1(r.id);
			if (id == region || near.contains(id)) {
				continue;
			}
			t.strings.insert(QStringLiteral("region_no_") + key(id), QStringLiteral("1"));
			t.clauses << QStringLiteral("-properties.region_is_%1:1").arg(key(id));
		}
		t.strings.insert(QStringLiteral("region_no_custom"), QStringLiteral("1"));
		t.clauses << QStringLiteral("-properties.region_is_custom:1");
	}
	t.strings.insert(QStringLiteral("region_is_") + group, QStringLiteral("1"));
	t.clauses << QStringLiteral("-properties.region_lock:<%1").arg(c) << QStringLiteral("-properties.region_lock:>%1").arg(c)
	          << QStringLiteral("-properties.region_no_%1:1").arg(group);
	return t;
}

/* IKEMEN GO's table of time zones (src/nakama_region_tz.go), for the zones that their
 * continent or offset would put in the wrong region. */
struct ZoneRegion {
	const char* region;
	const char* zones;   // each one between spaces
};
static const ZoneRegion ZONES[] = {
	{ "us-west",
	  " America/Los_Angeles America/Vancouver America/Tijuana America/Ensenada America/Whitehorse America/Dawson America/Dawson_Creek "
	  "America/Fort_Nelson America/Creston America/Denver America/Boise America/Phoenix America/Edmonton America/Yellowknife "
	  "America/Cambridge_Bay America/Inuvik America/Shiprock America/Anchorage America/Juneau America/Sitka America/Metlakatla "
	  "America/Nome America/Yakutat America/Adak Pacific/Honolulu US/Pacific US/Mountain US/Arizona US/Alaska US/Hawaii "
	  "Canada/Pacific Canada/Mountain Canada/Yukon Navajo PST8PDT MST7MDT MST HST " },
	{ "us-east",
	  " America/Chicago America/New_York America/Detroit America/Toronto America/Montreal America/Winnipeg America/Regina "
	  "America/Swift_Current America/Rainy_River America/Rankin_Inlet America/Resolute America/Atikokan America/Iqaluit "
	  "America/Nipigon America/Thunder_Bay America/Menominee America/Halifax America/Glace_Bay America/Moncton America/Goose_Bay "
	  "America/St_Johns America/Miquelon America/Indianapolis America/Louisville Atlantic/Bermuda US/Central US/Eastern "
	  "US/Michigan CST6CDT EST5EDT EST " },
	{ "latam",
	  " America/Mexico_City America/Monterrey America/Merida America/Cancun America/Matamoros America/Chihuahua America/Ojinaga "
	  "America/Ciudad_Juarez America/Hermosillo America/Mazatlan America/Bahia_Banderas America/Guatemala America/Belize "
	  "America/El_Salvador America/Tegucigalpa America/Managua America/Costa_Rica America/Panama America/Havana America/Jamaica "
	  "America/Port-au-Prince America/Santo_Domingo America/Puerto_Rico America/Nassau America/Cayman America/Grand_Turk "
	  "America/Barbados America/Martinique America/Guadeloupe America/Port_of_Spain America/Curacao America/Aruba "
	  "America/St_Thomas America/Antigua America/Dominica America/Grenada America/St_Lucia America/St_Vincent Cuba Jamaica " },
	{ "sa",
	  " America/Bogota America/Caracas America/Lima America/Guayaquil America/La_Paz America/Santiago America/Punta_Arenas "
	  "America/Buenos_Aires America/Cordoba America/Montevideo America/Asuncion America/Sao_Paulo America/Rio_Branco "
	  "America/Manaus America/Belem America/Fortaleza America/Recife America/Maceio America/Bahia America/Cuiaba "
	  "America/Campo_Grande America/Porto_Velho America/Boa_Vista America/Santarem America/Araguaina America/Noronha "
	  "America/Eirunepe America/Cayenne America/Paramaribo America/Guyana Atlantic/Stanley Pacific/Easter Pacific/Galapagos " },
	{ "eu",
	  " Asia/Yekaterinburg Asia/Omsk Asia/Novosibirsk Asia/Barnaul Asia/Tomsk Asia/Novokuznetsk Asia/Krasnoyarsk America/Nuuk "
	  "America/Godthab America/Scoresbysund America/Danmarkshavn Atlantic/Azores Atlantic/Madeira Atlantic/Canary Atlantic/Faroe "
	  "Atlantic/Reykjavik Asia/Istanbul Turkey Iceland Portugal Poland Eire GB WET CET MET EET " },
	{ "af", " Egypt Libya Atlantic/Cape_Verde Indian/Mauritius Indian/Reunion Indian/Mahe Indian/Comoro Indian/Antananarivo Indian/Mayotte " },
	{ "me",
	  " Asia/Dubai Asia/Riyadh Asia/Qatar Asia/Bahrain Asia/Kuwait Asia/Muscat Asia/Baghdad Asia/Tehran Asia/Jerusalem "
	  "Asia/Tel_Aviv Asia/Beirut Asia/Damascus Asia/Amman Asia/Gaza Asia/Hebron Asia/Aden Asia/Nicosia Asia/Famagusta Asia/Baku "
	  "Asia/Tbilisi Asia/Yerevan Europe/Nicosia Iran Israel " },
	{ "sas",
	  " Asia/Karachi Asia/Kolkata Asia/Calcutta Asia/Dhaka Asia/Kathmandu Asia/Katmandu Asia/Colombo Asia/Thimphu Asia/Kabul "
	  "Asia/Tashkent Asia/Samarkand Asia/Dushanbe Asia/Bishkek Asia/Almaty Asia/Qostanay Asia/Qyzylorda Asia/Aqtobe Asia/Aqtau "
	  "Asia/Atyrau Asia/Oral Asia/Ashgabat Indian/Maldives Indian/Chagos " },
	{ "sea",
	  " Asia/Manila Asia/Singapore Asia/Jakarta Asia/Pontianak Asia/Makassar Asia/Jayapura Asia/Bangkok Asia/Kuala_Lumpur "
	  "Asia/Kuching Asia/Ho_Chi_Minh Asia/Saigon Asia/Phnom_Penh Asia/Vientiane Asia/Yangon Asia/Rangoon Asia/Brunei Asia/Dili "
	  "Indian/Christmas Indian/Cocos Singapore " },
	{ "asia",
	  " Asia/Shanghai Asia/Chongqing Asia/Harbin Asia/Urumqi Asia/Hong_Kong Asia/Macau Asia/Taipei Asia/Tokyo Asia/Seoul "
	  "Asia/Pyongyang Asia/Ulaanbaatar Asia/Hovd Asia/Choibalsan Asia/Vladivostok Asia/Sakhalin Asia/Yakutsk Asia/Khandyga "
	  "Asia/Chita Asia/Irkutsk Asia/Magadan Asia/Srednekolymsk Asia/Kamchatka Asia/Anadyr Asia/Ust-Nera Pacific/Guam "
	  "Pacific/Saipan PRC ROC ROK Japan Hongkong " },
	{ "oce", " NZ NZ-CHAT " },
};
static const char* const PREFIXES[][2] = {
	{ "Europe/", "eu" }, { "Africa/", "af" }, { "Australia/", "oce" }, { "Pacific/", "oce" }, { "Brazil/", "sa" },
	{ "Canada/", "us-east" }, { "America/Indiana/", "us-east" }, { "America/Kentucky/", "us-east" },
	{ "America/North_Dakota/", "us-east" }, { "America/Argentina/", "sa" },
};

QString ofTimeZone(const QString& name, int minutes) {
	static const QStringList nothing { QStringLiteral("UTC"), QStringLiteral("UCT"), QStringLiteral("GMT"), QStringLiteral("GMT0"),
		                               QStringLiteral("Greenwich"), QStringLiteral("Universal"), QStringLiteral("Zulu"), QStringLiteral("Factory") };
	if (name.isEmpty() || nothing.contains(name) || name.startsWith(QLatin1String("Etc/"))) {
		return QString();
	}
	const QString spaced = QLatin1Char(' ') + name + QLatin1Char(' ');
	for (const ZoneRegion& z : ZONES) {
		if (QString::fromLatin1(z.zones).contains(spaced)) {
			return QString::fromLatin1(z.region);
		}
	}
	for (const auto& p : PREFIXES) {
		if (name.startsWith(QLatin1String(p[0]))) {
			return QString::fromLatin1(p[1]);
		}
	}
	const char* region = minutes <= -390 ? "us-west" : minutes <= -300 ? "us-east" : minutes <= -180 ? "sa" : minutes <= 150 ? "eu" :
	                     minutes <= 240  ? "me"      : minutes <= 360  ? "sas"     : minutes <= 420  ? "sea" : minutes <= 540 ? "asia" : "oce";
	return QString::fromLatin1(region);
}

QString guess() {
	QTimeZone zone = QTimeZone::systemTimeZone();
	if (!zone.isValid()) {
		return QString();
	}
	return ofTimeZone(QString::fromLatin1(zone.id()), zone.standardTimeOffset(QDateTime::currentDateTime()) / 60);
}

}
}
