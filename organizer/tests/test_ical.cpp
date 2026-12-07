/* The iCalendar reader, writer and recurrence expansion. */

#include "ical.h"

#include <QCoreApplication>
#include <QDate>
#include <QDateTime>
#include <QTimeZone>

#include <cstdio>

using namespace organizer;

static int failures = 0;
#define CHECK(cond) \
	do { \
		if (!(cond)) { \
			fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond); \
			failures++; \
		} \
	} while (0)

static const char *sample = R"(BEGIN:VCALENDAR
VERSION:2.0
BEGIN:VEVENT
UID:one
SUMMARY:Standup\, daily
LOCATION:Kitchen
DTSTART:20261207T090000
DTEND:20261207T093000
RRULE:FREQ=WEEKLY;BYDAY=MO,WE;COUNT=4
EXDATE:20261209T090000
END:VEVENT
BEGIN:VEVENT
UID:two
SUMMARY:Holiday
DTSTART;VALUE=DATE:20261208
DTEND;VALUE=DATE:20261210
END:VEVENT
BEGIN:VEVENT
UID:three
SUMMARY:Dinner
DESCRIPTION:Line one\nLine two
DTSTART:20261207T180000
DURATION:PT1H30M
END:VEVENT
END:VCALENDAR
)";

static void testRead()
{
	QString error;
	const QList<Event> events = parseCalendar(QByteArray(sample), &error);
	CHECK(error.isEmpty());
	CHECK(events.size() == 3);
	if (events.size() != 3) {
		return;
	}
	CHECK(events[0].uid == QStringLiteral("one"));
	CHECK(events[0].summary == QStringLiteral("Standup, daily"));
	CHECK(events[0].location == QStringLiteral("Kitchen"));
	CHECK(events[0].start == QDateTime(QDate(2026, 12, 7), QTime(9, 0)));
	CHECK(events[0].end == QDateTime(QDate(2026, 12, 7), QTime(9, 30)));
	CHECK(!events[0].allDay);
	CHECK(events[0].rrule == QStringLiteral("FREQ=WEEKLY;BYDAY=MO,WE;COUNT=4"));
	CHECK(events[0].exdates.size() == 1);
	CHECK(events[1].allDay);
	CHECK(events[1].start == QDateTime(QDate(2026, 12, 8), QTime(0, 0)));
	CHECK(events[1].end == QDateTime(QDate(2026, 12, 10), QTime(0, 0)));
	CHECK(events[2].description == QStringLiteral("Line one\nLine two"));
	CHECK(events[2].end == QDateTime(QDate(2026, 12, 7), QTime(19, 30)));
}

static void testRecurrence()
{
	QString error;
	const QList<Event> events = parseCalendar(QByteArray(sample), &error);
	CHECK(events.size() == 3);
	if (events.size() != 3) {
		return;
	}
	const QList<QDateTime> starts = eventStartsInRange(events[0], QDate(2026, 12, 1),
		QDate(2026, 12, 31));
	CHECK(starts.size() == 3);
	if (starts.size() == 3) {
		CHECK(starts[0] == QDateTime(QDate(2026, 12, 7), QTime(9, 0)));
		CHECK(starts[1] == QDateTime(QDate(2026, 12, 14), QTime(9, 0)));
		CHECK(starts[2] == QDateTime(QDate(2026, 12, 16), QTime(9, 0)));
	}
	CHECK(eventTouchesDate(events[1], QDate(2026, 12, 8)));
	CHECK(eventTouchesDate(events[1], QDate(2026, 12, 9)));
	CHECK(!eventTouchesDate(events[1], QDate(2026, 12, 10)));

	const char *monthly = "BEGIN:VCALENDAR\nBEGIN:VEVENT\nUID:m\nSUMMARY:Last\n"
		"DTSTART:20260131T100000\nDTEND:20260131T110000\n"
		"RRULE:FREQ=MONTHLY;COUNT=3\nEND:VEVENT\nEND:VCALENDAR\n";
	const QList<Event> months = parseCalendar(QByteArray(monthly));
	CHECK(months.size() == 1);
	if (months.size() == 1) {
		const QList<QDateTime> dates = eventStartsInRange(months[0], QDate(2026, 1, 1),
			QDate(2026, 12, 31));
		CHECK(dates.size() == 3);
		if (dates.size() == 3) {
			CHECK(dates[0].date() == QDate(2026, 1, 31));
			CHECK(dates[1].date() == QDate(2026, 3, 31));
			CHECK(dates[2].date() == QDate(2026, 5, 31));
		}
	}
}

static void testTimeZoneAndAlarm()
{
	const char *sample = "BEGIN:VCALENDAR\n"
		"BEGIN:VEVENT\n"
		"UID:tz\n"
		"SUMMARY:Call\n"
		"DTSTART;TZID=America/New_York:20261207T090000\n"
		"DTEND;TZID=America/New_York:20261207T100000\n"
		"BEGIN:VALARM\n"
		"TRIGGER:-PT15M\n"
		"ACTION:DISPLAY\n"
		"DESCRIPTION:Reminder\n"
		"END:VALARM\n"
		"END:VEVENT\n"
		"END:VCALENDAR\n";
	QString error;
	const QList<Event> events = parseCalendar(QByteArray(sample), &error);
	CHECK(error.isEmpty());
	CHECK(events.size() == 1);
	if (events.size() == 1) {
		CHECK(events[0].start.toUTC()
			== QDateTime(QDate(2026, 12, 7), QTime(14, 0), QTimeZone::UTC));
		CHECK(events[0].end.toUTC()
			== QDateTime(QDate(2026, 12, 7), QTime(15, 0), QTimeZone::UTC));
	}

	const char *allDay = "BEGIN:VCALENDAR\n"
		"BEGIN:VEVENT\nUID:days\nSUMMARY:Week\n"
		"DTSTART;VALUE=DATE:20261207\nDTEND;VALUE=DATE:20261208\n"
		"RRULE:FREQ=DAILY;COUNT=3\nEXDATE;VALUE=DATE:20261208\n"
		"END:VEVENT\nEND:VCALENDAR\n";
	const QList<Event> days = parseCalendar(QByteArray(allDay));
	CHECK(days.size() == 1);
	if (days.size() == 1) {
		const QList<QDateTime> starts = eventStartsInRange(days[0], QDate(2026, 12, 1),
			QDate(2026, 12, 31));
		CHECK(starts.size() == 2);
		if (starts.size() == 2) {
			CHECK(starts[0].date() == QDate(2026, 12, 7));
			CHECK(starts[1].date() == QDate(2026, 12, 9));
		}
	}

	const char *until = "BEGIN:VCALENDAR\nBEGIN:VEVENT\nUID:until\nSUMMARY:Three\n"
		"DTSTART:20261207T090000\nDTEND:20261207T100000\n"
		"RRULE:FREQ=DAILY;UNTIL=20261209T090000\nEND:VEVENT\nEND:VCALENDAR\n";
	const QList<Event> untilDays = parseCalendar(QByteArray(until));
	CHECK(untilDays.size() == 1);
	if (untilDays.size() == 1) {
		const QList<QDateTime> starts = eventStartsInRange(untilDays[0], QDate(2026, 12, 1),
			QDate(2026, 12, 31));
		CHECK(starts.size() == 3);
		if (starts.size() == 3) {
			CHECK(starts.last().date() == QDate(2026, 12, 9));
		}
	}
}

static void testWrite()
{
	Event event;
	event.uid = QStringLiteral("round-trip");
	event.summary = QStringLiteral("Lunch; with, Pat");
	event.location = QStringLiteral("Cafe");
	event.description = QStringLiteral("First line\nSecond line");
	event.start = QDateTime(QDate(2026, 12, 7), QTime(12, 0));
	event.end = QDateTime(QDate(2026, 12, 7), QTime(13, 0));
	event.rrule = QStringLiteral("FREQ=DAILY;COUNT=2");
	event.exdates.append(QDateTime(QDate(2026, 12, 8), QTime(12, 0)));
	event.created = QDateTime(QDate(2026, 12, 1), QTime(8, 0));
	event.modified = QDateTime(QDate(2026, 12, 2), QTime(8, 0));

	const QByteArray data = writeCalendar({ event });
	CHECK(data.contains("DTSTART:20261207T120000"));
	CHECK(data.contains("SUMMARY:Lunch\\; with\\, Pat"));
	QString error;
	const QList<Event> events = parseCalendar(data, &error);
	CHECK(error.isEmpty());
	CHECK(events.size() == 1);
	if (events.size() == 1) {
		CHECK(events[0].uid == event.uid);
		CHECK(events[0].summary == event.summary);
		CHECK(events[0].description == event.description);
		CHECK(events[0].start == event.start);
		CHECK(events[0].end == event.end);
		CHECK(events[0].rrule == event.rrule);
		CHECK(events[0].exdates.size() == 1);
	}

	Event allDay;
	allDay.uid = QStringLiteral("all-day");
	allDay.summary = QStringLiteral("Trip");
	allDay.allDay = true;
	allDay.start = QDateTime(QDate(2026, 12, 8), QTime(0, 0));
	allDay.end = QDateTime(QDate(2026, 12, 10), QTime(0, 0));
	const QList<Event> day = parseCalendar(writeCalendar({ allDay }));
	CHECK(day.size() == 1 && day[0].allDay && day[0].end == allDay.end);

	Task task;
	task.uid = QStringLiteral("task");
	task.summary = QStringLiteral("Buy milk");
	task.due = QDate(2026, 12, 8);
	task.priority = 1;
	task.completed = true;
	task.completedAt = QDateTime(QDate(2026, 12, 8), QTime(14, 0));
	const QList<Task> tasks = parseTasks(writeTasks({ task }));
	CHECK(tasks.size() == 1);
	if (tasks.size() == 1) {
		CHECK(tasks[0].summary == task.summary);
		CHECK(tasks[0].due == task.due);
		CHECK(tasks[0].priority == 1);
		CHECK(tasks[0].completed);
	}
}

int main(int argc, char **argv)
{
	QCoreApplication app(argc, argv);
	testRead();
	testRecurrence();
	testTimeZoneAndAlarm();
	testWrite();
	if (failures) {
		fprintf(stderr, "%d failure(s)\n", failures);
		return 1;
	}
	printf("iCalendar tests passed\n");
	return 0;
}
