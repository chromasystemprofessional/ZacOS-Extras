#include "ical.h"

#include <QMap>
#include <QRegularExpression>
#include <QTimeZone>
#include <algorithm>

namespace organizer {
namespace {

struct Prop {
	QString name;
	QMap<QString, QString> params;
	QString value;
};

struct Rule {
	QString freq;
	int interval = 1;
	int count = 0;
	bool hasUntil = false;
	QDateTime until;
	QList<int> byDay;        /* 1 = Monday ... 7 = Sunday */
	QList<int> byMonthDay;   /* negative counts from the end of the month */
	QList<int> byMonth;
};

QStringList unfoldLines(const QByteArray &data)
{
	QByteArray text = data;
	text.replace("\r\n", "\n");
	text.replace('\r', '\n');
	const QStringList raw = QString::fromUtf8(text).split(QLatin1Char('\n'));
	QStringList lines;
	for (const QString &line : raw) {
		if ((line.startsWith(QLatin1Char(' ')) || line.startsWith(QLatin1Char('\t')))
				&& !lines.isEmpty()) {
			lines.last() += line.mid(1);
		} else if (!line.isEmpty()) {
			lines.append(line);
		}
	}
	return lines;
}

QString unquote(const QString &value)
{
	if (value.size() >= 2 && value.startsWith(QLatin1Char('"'))
			&& value.endsWith(QLatin1Char('"'))) {
		return value.mid(1, value.size() - 2);
	}
	return value;
}

int findValueColon(const QString &line)
{
	bool quoted = false;
	for (int i = 0; i < line.size(); i++) {
		const QChar c = line.at(i);
		if (c == QLatin1Char('"')) {
			quoted = !quoted;
		} else if (c == QLatin1Char(':') && !quoted) {
			return i;
		}
	}
	return -1;
}

Prop parseProp(const QString &line)
{
	Prop prop;
	const int colon = findValueColon(line);
	if (colon < 0) {
		return prop;
	}
	const QString head = line.left(colon);
	prop.value = line.mid(colon + 1);

	QStringList parts;
	QString current;
	bool quoted = false;
	for (const QChar c : head) {
		if (c == QLatin1Char('"')) {
			quoted = !quoted;
			current += c;
		} else if (c == QLatin1Char(';') && !quoted) {
			parts.append(current);
			current.clear();
		} else {
			current += c;
		}
	}
	parts.append(current);
	prop.name = parts.takeFirst().trimmed().toUpper();

	for (const QString &part : parts) {
		const int eq = part.indexOf(QLatin1Char('='));
		if (eq <= 0) {
			continue;
		}
		const QString key = part.left(eq).trimmed().toUpper();
		const QString value = unquote(part.mid(eq + 1).trimmed());
		if (prop.params.contains(key) && !prop.params.value(key).isEmpty()) {
			prop.params[key] += QLatin1Char(',') + value;
		} else {
			prop.params.insert(key, value);
		}
	}
	return prop;
}

QString unescapeText(const QString &value)
{
	QString out;
	out.reserve(value.size());
	for (int i = 0; i < value.size(); i++) {
		const QChar c = value.at(i);
		if (c == QLatin1Char('\\') && i + 1 < value.size()) {
			const QChar next = value.at(++i);
			if (next == QLatin1Char('n') || next == QLatin1Char('N')) {
				out += QLatin1Char('\n');
			} else {
				out += next;
			}
		} else {
			out += c;
		}
	}
	return out;
}

QString escapeText(const QString &value)
{
	QString out;
	out.reserve(value.size() + 8);
	for (const QChar c : value) {
		switch (c.unicode()) {
		case '\\':
			out += QStringLiteral("\\\\");
			break;
		case ';':
			out += QStringLiteral("\\;");
			break;
		case ',':
			out += QStringLiteral("\\,");
			break;
		case '\n':
			out += QStringLiteral("\\n");
			break;
		case '\r':
			break;
		default:
			out += c;
			break;
		}
	}
	return out;
}

bool parseDateValue(const QString &value, const QMap<QString, QString> &params,
		QDateTime *result, bool *dateOnly, QString *error)
{
	const QString text = value.trimmed();
	const QString valueType = params.value(QStringLiteral("VALUE")).toUpper();
	*dateOnly = valueType == QStringLiteral("DATE") || text.size() == 8;
	if (*dateOnly) {
		const QDate date = QDate::fromString(text.left(8), QStringLiteral("yyyyMMdd"));
		if (!date.isValid()) {
			if (error) {
				*error = QStringLiteral("bad iCalendar date \"%1\"").arg(text);
			}
			return false;
		}
		*result = QDateTime(date, QTime(0, 0));
		return true;
	}

	int t = text.indexOf(QLatin1Char('T'));
	if (t != 8) {
		if (error) {
			*error = QStringLiteral("bad iCalendar date-time \"%1\"").arg(text);
		}
		return false;
	}
	const QDate date = QDate::fromString(text.left(8), QStringLiteral("yyyyMMdd"));
	QString timeText = text.mid(9);
	const bool utc = timeText.endsWith(QLatin1Char('Z'), Qt::CaseInsensitive);
	if (utc) {
		timeText.chop(1);
	}
	QTime time;
	if (timeText.size() == 6) {
		time = QTime::fromString(timeText, QStringLiteral("HHmmss"));
	} else if (timeText.size() == 4) {
		time = QTime::fromString(timeText, QStringLiteral("HHmm"));
	}
	if (!date.isValid() || !time.isValid()) {
		if (error) {
			*error = QStringLiteral("bad iCalendar date-time \"%1\"").arg(text);
		}
		return false;
	}

	const QString tzid = unquote(params.value(QStringLiteral("TZID")));
	if (utc) {
		*result = QDateTime(date, time, QTimeZone::UTC).toLocalTime();
	} else if (!tzid.isEmpty()) {
		QTimeZone zone(tzid.toUtf8());
		if (!zone.isValid()) {
			/* Some exports use a prefixed path, and some use the short name
			 * after the last slash.  Try that before falling back to local. */
			const int slash = tzid.lastIndexOf(QLatin1Char('/'));
			if (slash >= 0) {
				zone = QTimeZone(tzid.mid(slash + 1).toUtf8());
			}
		}
		if (zone.isValid()) {
			*result = QDateTime(date, time, zone).toLocalTime();
		} else {
			*result = QDateTime(date, time);
		}
	} else {
		*result = QDateTime(date, time);
	}
	return true;
}

bool parseDateProp(const Prop &prop, QDateTime *result, bool *dateOnly, QString *error)
{
	return parseDateValue(prop.value, prop.params, result, dateOnly, error);
}

int parseDurationSeconds(const QString &value)
{
	static const QRegularExpression re(QStringLiteral(
		"^P(?:(\\d+)W)?(?:(\\d+)D)?(?:T(?:(\\d+)H)?(?:(\\d+)M)?(?:(\\d+)S)?)?$"),
		QRegularExpression::CaseInsensitiveOption);
	const QRegularExpressionMatch match = re.match(value.trimmed());
	if (!match.hasMatch()) {
		return -1;
	}
	int seconds = 0;
	seconds += match.captured(1).toInt() * 7 * 24 * 3600;
	seconds += match.captured(2).toInt() * 24 * 3600;
	seconds += match.captured(3).toInt() * 3600;
	seconds += match.captured(4).toInt() * 60;
	seconds += match.captured(5).toInt();
	return seconds;
}

const Prop *findProp(const QList<Prop> &props, const QString &name)
{
	for (const Prop &prop : props) {
		if (prop.name == name) {
			return &prop;
		}
	}
	return nullptr;
}

QList<Prop> collectComponent(const QStringList &lines, int &index, const QString &endName)
{
	QList<Prop> props;
	int depth = 1;
	for (index++; index < lines.size(); index++) {
		const QString &line = lines.at(index);
		if (line.startsWith(QStringLiteral("BEGIN:"), Qt::CaseInsensitive)) {
			depth++;
			continue;
		}
		if (line.startsWith(QStringLiteral("END:"), Qt::CaseInsensitive)) {
			depth--;
			if (depth == 0) {
				break;
			}
			continue;
		}
		if (depth != 1) {
			continue; /* inside VALARM or another nested component */
		}
		Q_UNUSED(endName);
		const Prop prop = parseProp(line);
		if (!prop.name.isEmpty()) {
			props.append(prop);
		}
	}
	return props;
}

QList<QList<Prop>> components(const QByteArray &data, const QString &wanted)
{
	const QStringList lines = unfoldLines(data);
	QList<QList<Prop>> found;
	for (int i = 0; i < lines.size(); i++) {
		if (lines.at(i).compare(QStringLiteral("BEGIN:") + wanted, Qt::CaseInsensitive) == 0) {
			found.append(collectComponent(lines, i, wanted));
		}
	}
	return found;
}

Rule parseRule(const QString &value)
{
	Rule rule;
	for (const QString &part : value.split(QLatin1Char(';'), Qt::SkipEmptyParts)) {
		const int eq = part.indexOf(QLatin1Char('='));
		if (eq <= 0) {
			continue;
		}
		const QString key = part.left(eq).trimmed().toUpper();
		const QString val = part.mid(eq + 1).trimmed();
		if (key == QStringLiteral("FREQ")) {
			rule.freq = val.toUpper();
		} else if (key == QStringLiteral("INTERVAL")) {
			rule.interval = qMax(1, val.toInt());
		} else if (key == QStringLiteral("COUNT")) {
			rule.count = qMax(0, val.toInt());
		} else if (key == QStringLiteral("UNTIL")) {
			QDateTime until;
			bool dateOnly = false;
			QString error;
			if (parseDateValue(val, QMap<QString, QString>(), &until, &dateOnly, &error)) {
				if (dateOnly) {
					until.setTime(QTime(23, 59, 59));
				}
				rule.hasUntil = true;
				rule.until = until;
			}
		} else if (key == QStringLiteral("BYDAY")) {
			for (const QString &day : val.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
				QString name = day.trimmed().toUpper();
				while (!name.isEmpty() && (name.at(0).isDigit()
						|| name.at(0) == QLatin1Char('+') || name.at(0) == QLatin1Char('-'))) {
					name.remove(0, 1);
				}
				static const QMap<QString, int> days = {
					{ QStringLiteral("MO"), 1 }, { QStringLiteral("TU"), 2 },
					{ QStringLiteral("WE"), 3 }, { QStringLiteral("TH"), 4 },
					{ QStringLiteral("FR"), 5 }, { QStringLiteral("SA"), 6 },
					{ QStringLiteral("SU"), 7 },
				};
				if (days.contains(name) && !rule.byDay.contains(days.value(name))) {
					rule.byDay.append(days.value(name));
				}
			}
		} else if (key == QStringLiteral("BYMONTHDAY")) {
			for (const QString &day : val.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
				rule.byMonthDay.append(day.trimmed().toInt());
			}
		} else if (key == QStringLiteral("BYMONTH")) {
			for (const QString &month : val.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
				rule.byMonth.append(month.trimmed().toInt());
			}
		}
	}
	return rule;
}

QDateTime propStamp(const QList<Prop> &props, const QString &name)
{
	const Prop *prop = findProp(props, name);
	if (!prop) {
		return QDateTime();
	}
	QDateTime result;
	bool dateOnly = false;
	QString error;
	if (!parseDateProp(*prop, &result, &dateOnly, &error)) {
		return QDateTime();
	}
	return result;
}

Event parseEvent(const QList<Prop> &props, QString *error)
{
	Event event;
	if (const Prop *p = findProp(props, QStringLiteral("UID"))) {
		event.uid = unescapeText(p->value).trimmed();
	}
	if (const Prop *p = findProp(props, QStringLiteral("SUMMARY"))) {
		event.summary = unescapeText(p->value);
	}
	if (const Prop *p = findProp(props, QStringLiteral("LOCATION"))) {
		event.location = unescapeText(p->value);
	}
	if (const Prop *p = findProp(props, QStringLiteral("DESCRIPTION"))) {
		event.description = unescapeText(p->value);
	}
	if (const Prop *p = findProp(props, QStringLiteral("DTSTART"))) {
		bool dateOnly = false;
		if (!parseDateProp(*p, &event.start, &dateOnly, error)) {
			return Event();
		}
		event.allDay = dateOnly;
	}
	if (!event.start.isValid()) {
		return Event();
	}
	if (const Prop *p = findProp(props, QStringLiteral("DTEND"))) {
		bool dateOnly = false;
		if (!parseDateProp(*p, &event.end, &dateOnly, error)) {
			event.end = QDateTime();
		}
	} else if (const Prop *p = findProp(props, QStringLiteral("DURATION"))) {
		const int seconds = parseDurationSeconds(p->value);
		if (seconds >= 0) {
			event.end = event.allDay ? event.start.addDays(qMax(1, seconds / 86400))
						 : event.start.addSecs(seconds);
		}
	}
	if (!event.end.isValid() || event.end <= event.start) {
		event.end = event.allDay ? event.start.addDays(1) : event.start.addSecs(3600);
	}
	if (event.allDay) {
		event.start.setTime(QTime(0, 0));
		event.end.setTime(QTime(0, 0));
		if (event.end <= event.start) {
			event.end = event.start.addDays(1);
		}
	}
	if (const Prop *p = findProp(props, QStringLiteral("RRULE"))) {
		event.rrule = p->value.trimmed();
	}
	for (const Prop &prop : props) {
		if (prop.name != QStringLiteral("EXDATE")) {
			continue;
		}
		for (const QString &value : prop.value.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
			QDateTime date;
			bool dateOnly = false;
			QString ignored;
			if (parseDateValue(value, prop.params, &date, &dateOnly, &ignored)) {
				event.exdates.append(date);
			}
		}
	}
	event.created = propStamp(props, QStringLiteral("CREATED"));
	event.modified = propStamp(props, QStringLiteral("LAST-MODIFIED"));
	if (event.modified.isNull()) {
		event.modified = propStamp(props, QStringLiteral("DTSTAMP"));
	}
	if (event.created.isNull()) {
		event.created = event.modified;
	}
	if (const Prop *p = findProp(props, QStringLiteral("X-ZACOS-GOOGLE"))) {
		event.google = p->value.trimmed() == QStringLiteral("1");
	}
	if (const Prop *p = findProp(props, QStringLiteral("X-ZACOS-GOOGLE-CALENDAR"))) {
		event.googleCalendarId = unescapeText(p->value).trimmed();
		event.google = true;
	}
	if (const Prop *p = findProp(props, QStringLiteral("X-ZACOS-GOOGLE-ID"))) {
		event.googleId = unescapeText(p->value).trimmed();
		event.google = true;
	}
	if (const Prop *p = findProp(props, QStringLiteral("X-ZACOS-GOOGLE-ETAG"))) {
		event.googleEtag = unescapeText(p->value).trimmed();
	}
	if (event.uid.isEmpty()) {
		event.uid = newUid();
		event.generatedUid = true;
	}
	if (event.summary.isEmpty()) {
		event.summary = QStringLiteral("(no title)");
	}
	return event;
}

Task parseTask(const QList<Prop> &props, QString *error)
{
	Task task;
	if (const Prop *p = findProp(props, QStringLiteral("UID"))) {
		task.uid = unescapeText(p->value).trimmed();
	}
	if (const Prop *p = findProp(props, QStringLiteral("SUMMARY"))) {
		task.summary = unescapeText(p->value);
	}
	if (const Prop *p = findProp(props, QStringLiteral("DESCRIPTION"))) {
		task.description = unescapeText(p->value);
	}
	if (const Prop *p = findProp(props, QStringLiteral("DUE"))) {
		QDateTime due;
		bool dateOnly = false;
		if (parseDateProp(*p, &due, &dateOnly, error)) {
			task.due = due.date();
		}
	}
	if (const Prop *p = findProp(props, QStringLiteral("PRIORITY"))) {
		const int priority = p->value.trimmed().toInt();
		if (priority >= 1 && priority <= 9) {
			task.priority = (priority + 1) / 2;
		}
	}
	const Prop *status = findProp(props, QStringLiteral("STATUS"));
	const Prop *completed = findProp(props, QStringLiteral("COMPLETED"));
	const Prop *percent = findProp(props, QStringLiteral("PERCENT-COMPLETE"));
	if ((status && status->value.compare(QStringLiteral("COMPLETED"), Qt::CaseInsensitive) == 0)
			|| completed || (percent && percent->value.trimmed().toInt() >= 100)) {
		task.completed = true;
		task.completedAt = propStamp(props, QStringLiteral("COMPLETED"));
	}
	task.created = propStamp(props, QStringLiteral("CREATED"));
	task.modified = propStamp(props, QStringLiteral("LAST-MODIFIED"));
	if (task.modified.isNull()) {
		task.modified = propStamp(props, QStringLiteral("DTSTAMP"));
	}
	if (task.created.isNull()) {
		task.created = task.modified;
	}
	if (task.uid.isEmpty()) {
		task.uid = newUid();
	}
	if (task.summary.isEmpty()) {
		task.summary = QStringLiteral("(no title)");
	}
	return task;
}

bool excluded(const Event &event, const QDateTime &start)
{
	for (const QDateTime &date : event.exdates) {
		if (event.allDay) {
			if (date.date() == start.date()) {
				return true;
			}
		} else if (date == start) {
			return true;
		} else if (date.time() == QTime(0, 0) && date.date() == start.date()) {
			return true;
		}
	}
	return false;
}

QList<QDateTime> expandStarts(const Event &event, const QDate &from, const QDate &to)
{
	QList<QDateTime> starts;
	const QDateTime rangeStart(from, QTime(0, 0));
	const QDateTime rangeEnd(to.addDays(1), QTime(0, 0));
	const qint64 durationSeconds = qMax<qint64>(0, event.start.secsTo(event.effectiveEnd()));
	const int durationDays = qMax(1, event.start.date().daysTo(event.effectiveEnd().date()));

	auto overlaps = [&](const QDateTime &start) {
		const QDateTime end = event.allDay ? start.addDays(durationDays)
						   : start.addSecs(durationSeconds);
		if (event.allDay) {
			return start < rangeEnd && end > rangeStart;
		}
		return start < rangeEnd && end > rangeStart;
	};

	auto add = [&](const QDateTime &start, int &count, bool &stop) {
		if (start > rangeEnd.addDays(1) || stop) {
			stop = true;
			return;
		}
		count++;
		if (overlaps(start) && !excluded(event, start)) {
			starts.append(start);
		}
	};

	if (event.rrule.trimmed().isEmpty()) {
		if (overlaps(event.start) && !excluded(event, event.start)) {
			starts.append(event.start);
		}
		return starts;
	}

	const Rule rule = parseRule(event.rrule);
	if (rule.freq.isEmpty()) {
		if (overlaps(event.start) && !excluded(event, event.start)) {
			starts.append(event.start);
		}
		return starts;
	}

	int count = 0;
	bool stop = false;
	const int maxIterations = 100000;
	int iterations = 0;

	if (rule.freq == QStringLiteral("DAILY")) {
		QDateTime cursor = event.start;
		while (!stop && cursor.date() <= to && iterations++ < maxIterations) {
			if (rule.hasUntil && cursor > rule.until) {
				break;
			}
			add(cursor, count, stop);
			if (rule.count > 0 && count >= rule.count) {
				break;
			}
			cursor = cursor.addDays(rule.interval);
		}
	} else if (rule.freq == QStringLiteral("WEEKLY")) {
		QDate weekStart = event.start.date().addDays(1 - event.start.date().dayOfWeek());
		QList<int> days = rule.byDay;
		if (days.isEmpty()) {
			days.append(event.start.date().dayOfWeek());
		}
		while (!stop && weekStart <= to.addDays(7) && iterations++ < maxIterations) {
			QList<QDate> dates;
			for (int day : days) {
				const QDate date = weekStart.addDays(day - 1);
				if (date >= event.start.date()) {
					dates.append(date);
				}
			}
			std::sort(dates.begin(), dates.end());
			for (const QDate &date : dates) {
				QDateTime candidate(date, event.allDay ? QTime(0, 0) : event.start.time());
				if (rule.hasUntil && candidate > rule.until) {
					stop = true;
					break;
				}
				add(candidate, count, stop);
				if (rule.count > 0 && count >= rule.count) {
					stop = true;
					break;
				}
			}
			weekStart = weekStart.addDays(7 * rule.interval);
		}
	} else if (rule.freq == QStringLiteral("MONTHLY")) {
		QDate month(event.start.date().year(), event.start.date().month(), 1);
		while (!stop && month <= to && iterations++ < maxIterations) {
			const int daysInMonth = month.daysInMonth();
			QList<int> days = rule.byMonthDay;
			if (days.isEmpty()) {
				days.append(event.start.date().day());
			}
			QList<int> resolved;
			for (int day : days) {
				const int actual = day > 0 ? day : daysInMonth + day + 1;
				if (actual >= 1 && actual <= daysInMonth) {
					resolved.append(actual);
				}
			}
			std::sort(resolved.begin(), resolved.end());
			for (int day : resolved) {
				const QDate date(month.year(), month.month(), day);
				QDateTime candidate(date, event.allDay ? QTime(0, 0) : event.start.time());
				if (candidate < event.start) {
					continue;
				}
				if (rule.hasUntil && candidate > rule.until) {
					stop = true;
					break;
				}
				add(candidate, count, stop);
				if (rule.count > 0 && count >= rule.count) {
					stop = true;
					break;
				}
			}
			month = month.addMonths(rule.interval);
		}
	} else if (rule.freq == QStringLiteral("YEARLY")) {
		int year = event.start.date().year();
		while (!stop && QDate(year, 1, 1) <= to && iterations++ < maxIterations) {
			QList<int> months = rule.byMonth;
			if (months.isEmpty()) {
				months.append(event.start.date().month());
			}
			QList<int> days = rule.byMonthDay;
			if (days.isEmpty()) {
				days.append(event.start.date().day());
			}
			QList<QDate> dates;
			for (int month : months) {
				if (month < 1 || month > 12) {
					continue;
				}
				const int daysInMonth = QDate(year, month, 1).daysInMonth();
				for (int day : days) {
					const int actual = day > 0 ? day : daysInMonth + day + 1;
					if (actual >= 1 && actual <= daysInMonth) {
						dates.append(QDate(year, month, actual));
					}
				}
			}
			std::sort(dates.begin(), dates.end());
			for (const QDate &date : dates) {
				QDateTime candidate(date, event.allDay ? QTime(0, 0) : event.start.time());
				if (candidate < event.start) {
					continue;
				}
				if (rule.hasUntil && candidate > rule.until) {
					stop = true;
					break;
				}
				add(candidate, count, stop);
				if (rule.count > 0 && count >= rule.count) {
					stop = true;
					break;
				}
			}
			year += rule.interval;
		}
	} else {
		if (overlaps(event.start) && !excluded(event, event.start)) {
			starts.append(event.start);
		}
	}
	return starts;
}

QByteArray foldLine(const QString &line)
{
	const QByteArray bytes = line.toUtf8();
	QByteArray out;
	int start = 0;
	int content = 75;
	while (bytes.size() - start > content) {
		int take = content;
		while (take > 0 && start + take < bytes.size()
				&& (static_cast<unsigned char>(bytes.at(start + take)) & 0xC0) == 0x80) {
			take--;
		}
		if (take <= 0) {
			take = content;
		}
		out += bytes.mid(start, take);
		out += "\r\n ";
		start += take;
		content = 74;
	}
	out += bytes.mid(start);
	out += "\r\n";
	return out;
}

QByteArray foldDocument(const QString &text)
{
	QByteArray out;
	const QStringList lines = text.split(QStringLiteral("\r\n"));
	for (int i = 0; i < lines.size(); i++) {
		if (i == lines.size() - 1 && lines.at(i).isEmpty()) {
			break;
		}
		out += foldLine(lines.at(i));
	}
	return out;
}

QString stampNow()
{
	return QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd'T'HHmmss'Z'"));
}

QString stamp(const QDateTime &value)
{
	if (!value.isValid()) {
		return stampNow();
	}
	return value.toUTC().toString(QStringLiteral("yyyyMMdd'T'HHmmss'Z'"));
}

QString dateValue(const QDateTime &value, bool allDay)
{
	if (allDay) {
		return value.date().toString(QStringLiteral("yyyyMMdd"));
	}
	return value.toString(QStringLiteral("yyyyMMdd'T'HHmmss"));
}

QString calendarHeader(const QString &prodId)
{
	QString out;
	out += QStringLiteral("BEGIN:VCALENDAR\r\n");
	out += QStringLiteral("VERSION:2.0\r\n");
	out += QStringLiteral("PRODID:") + (prodId.isEmpty()
		? QStringLiteral("-//ZacOS 9//zacOrganizer 0.1//EN") : prodId) + QStringLiteral("\r\n");
	out += QStringLiteral("CALSCALE:GREGORIAN\r\n");
	return out;
}

} // namespace

QList<Event> parseCalendar(const QByteArray &data, QString *error)
{
	QList<Event> events;
	for (const QList<Prop> &props : components(data, QStringLiteral("VEVENT"))) {
		const Event event = parseEvent(props, error);
		if (event.start.isValid()) {
			events.append(event);
		}
	}
	return events;
}

QByteArray writeCalendar(const QList<Event> &events, const QString &prodId)
{
	QString out = calendarHeader(prodId);
	for (const Event &event : events) {
		out += QStringLiteral("BEGIN:VEVENT\r\n");
		out += QStringLiteral("UID:") + escapeText(event.uid) + QStringLiteral("\r\n");
		out += QStringLiteral("DTSTAMP:") + stamp(event.modified) + QStringLiteral("\r\n");
		out += QStringLiteral("CREATED:") + stamp(event.created) + QStringLiteral("\r\n");
		out += QStringLiteral("LAST-MODIFIED:") + stamp(event.modified) + QStringLiteral("\r\n");
		out += QStringLiteral("SUMMARY:") + escapeText(event.summary) + QStringLiteral("\r\n");
		if (!event.location.isEmpty()) {
			out += QStringLiteral("LOCATION:") + escapeText(event.location) + QStringLiteral("\r\n");
		}
		if (!event.description.isEmpty()) {
			out += QStringLiteral("DESCRIPTION:") + escapeText(event.description) + QStringLiteral("\r\n");
		}
		if (event.allDay) {
			out += QStringLiteral("DTSTART;VALUE=DATE:") + dateValue(event.start, true) + QStringLiteral("\r\n");
			out += QStringLiteral("DTEND;VALUE=DATE:") + dateValue(event.effectiveEnd(), true) + QStringLiteral("\r\n");
		} else {
			out += QStringLiteral("DTSTART:") + dateValue(event.start, false) + QStringLiteral("\r\n");
			out += QStringLiteral("DTEND:") + dateValue(event.effectiveEnd(), false) + QStringLiteral("\r\n");
		}
		if (!event.rrule.trimmed().isEmpty()) {
			out += QStringLiteral("RRULE:") + event.rrule.trimmed() + QStringLiteral("\r\n");
		}
		if (!event.exdates.isEmpty()) {
			QStringList dates;
			for (const QDateTime &date : event.exdates) {
				dates.append(dateValue(date, event.allDay));
			}
			out += QStringLiteral("EXDATE") + (event.allDay ? QStringLiteral(";VALUE=DATE") : QString())
				+ QLatin1Char(':') + dates.join(QLatin1Char(',')) + QStringLiteral("\r\n");
		}
		if (event.google) {
			out += QStringLiteral("X-ZACOS-GOOGLE:1\r\n");
			if (!event.googleCalendarId.isEmpty()) {
				out += QStringLiteral("X-ZACOS-GOOGLE-CALENDAR:") + escapeText(event.googleCalendarId)
					+ QStringLiteral("\r\n");
			}
			if (!event.googleId.isEmpty()) {
				out += QStringLiteral("X-ZACOS-GOOGLE-ID:") + escapeText(event.googleId)
					+ QStringLiteral("\r\n");
			}
			if (!event.googleEtag.isEmpty()) {
				out += QStringLiteral("X-ZACOS-GOOGLE-ETAG:") + escapeText(event.googleEtag)
					+ QStringLiteral("\r\n");
			}
		}
		out += QStringLiteral("END:VEVENT\r\n");
	}
	out += QStringLiteral("END:VCALENDAR\r\n");
	return foldDocument(out);
}

QList<Task> parseTasks(const QByteArray &data, QString *error)
{
	QList<Task> tasks;
	for (const QList<Prop> &props : components(data, QStringLiteral("VTODO"))) {
		Task task = parseTask(props, error);
		if (!task.uid.isEmpty()) {
			tasks.append(task);
		}
	}
	return tasks;
}

QByteArray writeTasks(const QList<Task> &tasks)
{
	QString out = calendarHeader(QString());
	for (const Task &task : tasks) {
		out += QStringLiteral("BEGIN:VTODO\r\n");
		out += QStringLiteral("UID:") + escapeText(task.uid) + QStringLiteral("\r\n");
		out += QStringLiteral("DTSTAMP:") + stamp(task.modified) + QStringLiteral("\r\n");
		out += QStringLiteral("CREATED:") + stamp(task.created) + QStringLiteral("\r\n");
		out += QStringLiteral("LAST-MODIFIED:") + stamp(task.modified) + QStringLiteral("\r\n");
		out += QStringLiteral("SUMMARY:") + escapeText(task.summary) + QStringLiteral("\r\n");
		if (!task.description.isEmpty()) {
			out += QStringLiteral("DESCRIPTION:") + escapeText(task.description) + QStringLiteral("\r\n");
		}
		if (task.due.isValid()) {
			out += QStringLiteral("DUE;VALUE=DATE:") + task.due.toString(QStringLiteral("yyyyMMdd"))
				+ QStringLiteral("\r\n");
		}
		const int priority = qBound(1, task.priority, 5);
		out += QStringLiteral("PRIORITY:%1\r\n").arg((priority - 1) * 2 + 1);
		if (task.completed) {
			out += QStringLiteral("STATUS:COMPLETED\r\n");
			out += QStringLiteral("PERCENT-COMPLETE:100\r\n");
			if (task.completedAt.isValid()) {
				out += QStringLiteral("COMPLETED:") + stamp(task.completedAt) + QStringLiteral("\r\n");
			}
		} else {
			out += QStringLiteral("STATUS:NEEDS-ACTION\r\n");
		}
		out += QStringLiteral("END:VTODO\r\n");
	}
	out += QStringLiteral("END:VCALENDAR\r\n");
	return foldDocument(out);
}

QList<QDateTime> eventStartsInRange(const Event &event, const QDate &from, const QDate &to)
{
	return expandStarts(event, from, to);
}

QList<Occurrence> occurrencesInRange(const QList<Event> &events, const QDate &from, const QDate &to)
{
	QList<Occurrence> result;
	for (int i = 0; i < events.size(); i++) {
		const Event &event = events.at(i);
		for (const QDateTime &start : eventStartsInRange(event, from, to)) {
			Occurrence occurrence;
			occurrence.eventIndex = i;
			occurrence.start = start;
			occurrence.end = event.allDay ? start.addDays(qMax(1, event.start.date().daysTo(event.effectiveEnd().date())))
						      : start.addSecs(qMax<qint64>(0, event.start.secsTo(event.effectiveEnd())));
			occurrence.allDay = event.allDay;
			result.append(occurrence);
		}
	}
	std::sort(result.begin(), result.end(), [](const Occurrence &a, const Occurrence &b) {
		if (a.start == b.start) {
			return a.end < b.end;
		}
		return a.start < b.start;
	});
	return result;
}

bool eventTouchesDate(const Event &event, const QDate &date)
{
	return !eventStartsInRange(event, date, date).isEmpty();
}

} // namespace organizer
