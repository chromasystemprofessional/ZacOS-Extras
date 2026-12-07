/* Saving and loading each module, and importing/exporting a calendar. */

#include "ical.h"
#include "store.h"

#include <QCoreApplication>
#include <QFile>
#include <QTemporaryDir>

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

int main(int argc, char **argv)
{
	QCoreApplication app(argc, argv);
	QTemporaryDir temp;
	CHECK(temp.isValid());
	if (!temp.isValid()) {
		return 1;
	}

	{
		Store store(temp.path());
		QString error;
		CHECK(store.load(&error));

		Event event;
		event.uid = QStringLiteral("e1");
		event.summary = QStringLiteral("Dentist");
		event.start = QDateTime(QDate(2026, 12, 7), QTime(10, 0));
		event.end = QDateTime(QDate(2026, 12, 7), QTime(11, 0));
		store.localEvents.append(event);

		Task task;
		task.uid = QStringLiteral("t1");
		task.summary = QStringLiteral("Call the dentist");
		task.due = QDate(2026, 12, 8);
		task.priority = 2;
		store.tasks.append(task);

		Contact contact;
		contact.uid = QStringLiteral("c1");
		contact.firstName = QStringLiteral("Pat");
		contact.lastName = QStringLiteral("Lee");
		contact.phones.append({ QStringLiteral("Home"), QStringLiteral("555-0100") });
		store.contacts.append(contact);

		Note note;
		note.uid = QStringLiteral("n1");
		note.title = QStringLiteral("Groceries");
		note.body = QStringLiteral("Milk\nEggs");
		note.created = QDateTime::currentDateTime();
		note.modified = note.created;
		store.notes.append(note);

		CHECK(store.saveAll(&error));
		CHECK(error.isEmpty());
		CHECK(QFile::exists(store.path(QStringLiteral("calendar.ics"))));
		CHECK(QFile::exists(store.path(QStringLiteral("tasks.ics"))));
		CHECK(QFile::exists(store.path(QStringLiteral("contacts.vcf"))));
		CHECK(QFile::exists(store.path(QStringLiteral("notes.json"))));
	}

	{
		Store store(temp.path());
		QString error;
		CHECK(store.load(&error));
		CHECK(store.localEvents.size() == 1);
		CHECK(store.localEvents.value(0).summary == QStringLiteral("Dentist"));
		CHECK(store.tasks.size() == 1);
		CHECK(store.tasks.value(0).priority == 2);
		CHECK(store.contacts.size() == 1);
		CHECK(store.contacts.value(0).displayName() == QStringLiteral("Pat Lee"));
		CHECK(store.notes.size() == 1);
		CHECK(store.notes.value(0).body == QStringLiteral("Milk\nEggs"));

		const QString importPath = temp.filePath(QStringLiteral("import.ics"));
		QFile import(importPath);
		CHECK(import.open(QIODevice::WriteOnly));
		import.write("BEGIN:VCALENDAR\r\nVERSION:2.0\r\nBEGIN:VEVENT\r\nUID:e1\r\n"
			"SUMMARY:Dentist moved\r\nDTSTART:20261207T110000\r\n"
			"DTEND:20261207T120000\r\nEND:VEVENT\r\n"
			"BEGIN:VEVENT\r\nUID:e2\r\nSUMMARY:New\r\nDTSTART;VALUE=DATE:20261209\r\n"
			"DTEND;VALUE=DATE:20261210\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n");
		import.close();
		CHECK(store.importCalendar(importPath, &error) == 2);
		CHECK(store.localEvents.size() == 2);
		CHECK(store.localEvents.value(0).summary == QStringLiteral("Dentist moved"));

		const QString exportPath = temp.filePath(QStringLiteral("export.ics"));
		CHECK(store.exportCalendar(exportPath, false, &error));
		QFile exported(exportPath);
		CHECK(exported.open(QIODevice::ReadOnly));
		CHECK(parseCalendar(exported.readAll()).size() == 2);
	}

	if (failures) {
		fprintf(stderr, "%d failure(s)\n", failures);
		return 1;
	}
	printf("store tests passed\n");
	return 0;
}
