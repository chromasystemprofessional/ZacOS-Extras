/*
 * zacOrganizer's records: appointments, tasks, contacts and notes.
 *
 * The records are kept in open formats under ~/.local/share/zacos9/organizer:
 * calendar.ics, phone.ics, tasks.ics, contacts.vcf and notes.json. Nothing in
 * this file knows about Qt widgets, so the readers and writers can be tested
 * on their own.
 */
#pragma once

#include <QDate>
#include <QDateTime>
#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>

namespace organizer {

/* One appointment.  For an all-day event start and end are at midnight and
 * end is exclusive, as in iCalendar.  start and end are local wall-clock
 * times; a phone calendar's time zones are converted when it is read. */
struct Event {
	QString uid;
	QString summary;
	QString location;
	QString description;
	QDateTime start;
	QDateTime end;
	bool allDay = false;
	QString rrule;                 /* the RRULE value, without "RRULE:" */
	QList<QDateTime> exdates;
	QDateTime created;
	QDateTime modified;
	bool phone = false;            /* came from the phone, so it is read-only */
	bool google = false;           /* came from a Google Calendar account */
	QString googleCalendarId;      /* the Google calendar's id */
	QString googleId;              /* the Google event's id */
	QString googleEtag;            /* for If-Match on update */
	bool generatedUid = false;     /* UID was made up by the reader */
	QString sourceFile;            /* the .ics it came from, for the info window */

	bool isValid() const { return start.isValid() && summary.size() > 0; }
	QDateTime effectiveEnd() const;
};

/* A generated instance of an event, used by the calendar views. */
struct Occurrence {
	int eventIndex = -1;
	QDateTime start;
	QDateTime end;
	bool allDay = false;
};

/* A task (Claris Organizer's To Do).  priority is 1 (highest) to 5 (lowest),
 * with 3 the ordinary level. */
struct Task {
	QString uid;
	QString summary;
	QString description;
	QDate due;
	int priority = 3;
	bool completed = false;
	QDateTime completedAt;
	QDateTime created;
	QDateTime modified;
	QString sourceFile;            /* set when it came from a phone .ics */
};

struct ContactPhone {
	QString label;                 /* Home, Work, Mobile, Fax or a custom one */
	QString number;
};

struct ContactAddress {
	QString label;
	QString street;
	QString city;
	QString region;
	QString postal;
	QString country;
};

struct Contact {
	QString uid;
	QString firstName;
	QString lastName;
	QString company;
	QString jobTitle;
	QList<ContactPhone> phones;
	QList<QPair<QString, QString>> emails;  /* label, address */
	QList<ContactAddress> addresses;
	QString url;
	QString birthday;
	QString notes;
	QDateTime modified;
	/* A contact in the Google account.  The resource name and ETag are the
	 * People API's identity and conflict check; they are cached in
	 * google-contacts.vcf so edits work offline. */
	bool google = false;
	QString googleResourceName;
	QString googleEtag;

	QString displayName() const;
	QString sortName() const;
};

struct Note {
	QString uid;
	QString title;
	QString body;
	QDateTime created;
	QDateTime modified;
};

QString newUid();
QString defaultEventSummary();
QString formatDuration(const QDateTime &from, const QDateTime &to);

/* The event's end, or the start plus one day for an all-day event whose end
 * was never set. */
inline QDateTime Event::effectiveEnd() const
{
	if (end.isValid() && end > start) {
		return end;
	}
	return allDay ? start.addDays(1) : start.addSecs(3600);
}

} // namespace organizer
