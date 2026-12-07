/* A smoke test for the window and every module, and a set of screenshots for
 * looking at the Platinum layout without a display.  It uses a temporary data
 * folder and a sample phone calendar. */

#include "dialogs.h"
#include "googleaccountdialog.h"
#include "googlecalendar.h"
#include "googlecontacts.h"
#include "ical.h"
#include "mainwindow.h"
#include "platinum.h"
#include "store.h"
#include "vcard.h"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QApplication>
#include <QElapsedTimer>
#include <QDir>
#include <QFile>
#include <QListWidget>
#include <QMenuBar>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>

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

static void wait(int ms)
{
	QElapsedTimer timer;
	timer.start();
	while (timer.elapsed() < ms) {
		QApplication::processEvents(QEventLoop::AllEvents, 20);
	}
}

static void triggerAction(QWidget *window, const QString &text)
{
	for (QAction *action : window->findChildren<QAction *>()) {
		if (action->text() == text) {
			action->trigger();
			return;
		}
	}
	fprintf(stderr, "no action named %s\n", qPrintable(text));
}

static void shot(QWidget *window, const QString &name)
{
	QString dir = qEnvironmentVariable("ZACOS9_ORGANIZER_SCREENSHOT_DIR");
	if (dir.isEmpty()) {
		dir = QDir::tempPath();
	}
	QDir().mkpath(dir);
	const QString path = dir + QStringLiteral("/organizer-%1.png").arg(name);
	if (window->grab().save(path)) {
		printf("%s\n", qPrintable(path));
	}
}

int main(int argc, char **argv)
{
	QTemporaryDir temp;
	if (!temp.isValid()) {
		return 1;
	}
	const QString dataDir = temp.filePath(QStringLiteral("data"));
	const QString shareDir = temp.filePath(QStringLiteral("share"));
	const QString configDir = temp.filePath(QStringLiteral("config"));
	QDir().mkpath(dataDir);
	QDir().mkpath(shareDir);
	QDir().mkpath(configDir);
	qputenv("ZACOS9_ORGANIZER_DIR", dataDir.toUtf8());
	qputenv("ZACOS9_ORGANIZER_PHONE_DIRS", shareDir.toUtf8());
	qputenv("ZACOS9_ORGANIZER_NO_PHONE_ALERT", "1");
	qputenv("XDG_CONFIG_HOME", configDir.toUtf8());

	QApplication app(argc, argv);
	applyZacosLook(app);

	/* A little of each module, saved through the real store. */
	Store store(dataDir);
	Event event;
	event.uid = QStringLiteral("demo-event");
	event.summary = QStringLiteral("Design review");
	event.location = QStringLiteral("Studio");
	event.start = QDateTime(QDate::currentDate(), QTime(10, 0));
	event.end = QDateTime(QDate::currentDate(), QTime(11, 30));
	event.description = QStringLiteral("Bring the sketches.");
	store.localEvents.append(event);

	Event allDay;
	allDay.uid = QStringLiteral("demo-all-day");
	allDay.summary = QStringLiteral("Ship 1.0");
	allDay.allDay = true;
	allDay.start = QDateTime(QDate::currentDate().addDays(2), QTime(0, 0));
	allDay.end = allDay.start.addDays(1);
	store.localEvents.append(allDay);

	Task task;
	task.uid = QStringLiteral("demo-task");
	task.summary = QStringLiteral("Print the proofs");
	task.due = QDate::currentDate();
	task.priority = 2;
	store.tasks.append(task);

	Contact contact;
	contact.uid = QStringLiteral("demo-contact");
	contact.firstName = QStringLiteral("Pat");
	contact.lastName = QStringLiteral("Morgan");
	contact.company = QStringLiteral("Zac Systems");
	contact.jobTitle = QStringLiteral("Designer");
	contact.phones.append({ QStringLiteral("Work"), QStringLiteral("555-0142") });
	contact.phones.append({ QStringLiteral("Mobile"), QStringLiteral("555-0199") });
	contact.emails.append({ QStringLiteral("Work"), QStringLiteral("pat@example.com") });
	contact.addresses.append({ QStringLiteral("Work"), QStringLiteral("12 Main Street"),
		QStringLiteral("Springfield"), QStringLiteral("ON"), QStringLiteral("K1A 0B1"),
		QStringLiteral("Canada") });
	contact.notes = QStringLiteral("Prefers afternoon calls.");
	store.contacts.append(contact);

	Contact googleContact;
	googleContact.uid = QStringLiteral("google:people/demo");
	googleContact.google = true;
	googleContact.googleResourceName = QStringLiteral("people/demo");
	googleContact.googleEtag = QStringLiteral("\"etag-demo\"");
	googleContact.firstName = QStringLiteral("Grace");
	googleContact.lastName = QStringLiteral("Hopper");
	googleContact.company = QStringLiteral("US Navy");
	googleContact.jobTitle = QStringLiteral("Rear Admiral");
	googleContact.phones.append({ QStringLiteral("Work"), QStringLiteral("555-0108") });
	googleContact.emails.append({ QStringLiteral("Work"), QStringLiteral("grace@example.com") });
	QFile googleContactsFile(dataDir + QStringLiteral("/google-contacts.vcf"));
	if (googleContactsFile.open(QIODevice::WriteOnly)) {
		googleContactsFile.write(writeContacts({ googleContact }));
		googleContactsFile.close();
	}
	QFile googleContactsConfig(dataDir + QStringLiteral("/google-contacts.json"));
	if (googleContactsConfig.open(QIODevice::WriteOnly)) {
		googleContactsConfig.write("{\"connected\":true,\"auto_sync\":false,"
			"\"account\":\"Home\"}");
		googleContactsConfig.close();
	}

	Note note;
	note.uid = QStringLiteral("demo-note");
	note.title = QStringLiteral("Ideas");
	note.body = QStringLiteral("A four-module organizer with the phone's calendar beside it.");
	note.created = note.modified = QDateTime::currentDateTime();
	store.notes.append(note);
	store.saveAll();

	Event googleEvent;
	googleEvent.uid = QStringLiteral("google-demo");
	googleEvent.summary = QStringLiteral("Google event");
	googleEvent.google = true;
	googleEvent.googleCalendarId = QStringLiteral("primary");
	googleEvent.googleId = QStringLiteral("g1");
	googleEvent.googleEtag = QStringLiteral("\"etag-g1\"");
	googleEvent.start = QDateTime(QDate::currentDate().addDays(3), QTime(11, 0));
	googleEvent.end = googleEvent.start.addSecs(3600);
	QFile googleFile(dataDir + QStringLiteral("/google.ics"));
	if (googleFile.open(QIODevice::WriteOnly)) {
		googleFile.write(writeCalendar({ googleEvent }));
		googleFile.close();
	}

	/* The phone's export, from the Phone extra's share folder. */
	Event phoneEvent;
	phoneEvent.uid = QStringLiteral("phone-event");
	phoneEvent.summary = QStringLiteral("Dentist");
	phoneEvent.start = QDateTime(QDate::currentDate(), QTime(14, 0));
	phoneEvent.end = QDateTime(QDate::currentDate(), QTime(15, 0));
	QFile phone(shareDir + QStringLiteral("/phone.ics"));
	if (phone.open(QIODevice::WriteOnly)) {
		phone.write(writeCalendar({ phoneEvent }));
		phone.close();
	}

	QSettings settings(configDir + QStringLiteral("/zacos9/organizer.conf"),
		QSettings::IniFormat);
	settings.setValue(QStringLiteral("calendar-mode"), 2);
	settings.sync();

	MainWindow window;
	window.resize(1000, 720);
	window.show();
	wait(500);
	shot(&window, QStringLiteral("month"));

	triggerAction(&window, QStringLiteral("Day"));
	wait(250);
	shot(&window, QStringLiteral("day"));

	/* The day view's task checkbox must reach the stored task, not just the
	 * page's copy. */
	bool foundTaskItem = false;
	for (QListWidget *list : window.findChildren<QListWidget *>()) {
		for (int row = 0; row < list->count(); row++) {
			QListWidgetItem *item = list->item(row);
			if (item && item->text().contains(QStringLiteral("Print the proofs"))) {
				foundTaskItem = true;
				item->setCheckState(Qt::Checked);
				wait(250);
				Store saved(dataDir);
				saved.load();
				bool completed = false;
				for (const Task &task : saved.tasks) {
					if (task.summary == QStringLiteral("Print the proofs") && task.completed) {
						completed = true;
					}
				}
				if (!completed) {
					fprintf(stderr, "day task checkbox did not save\n");
					failures++;
				}
			}
		}
	}
	if (!foundTaskItem) {
		fprintf(stderr, "the day view did not show its task\n");
		failures++;
	}

	triggerAction(&window, QStringLiteral("Week"));
	wait(250);
	shot(&window, QStringLiteral("week"));

	triggerAction(&window, QStringLiteral("Contacts"));
	wait(250);
	shot(&window, QStringLiteral("contacts"));

	triggerAction(&window, QStringLiteral("Tasks"));
	wait(250);
	shot(&window, QStringLiteral("tasks"));

	triggerAction(&window, QStringLiteral("Notes"));
	wait(250);
	shot(&window, QStringLiteral("notes"));

	/* The event editor must offer My Calendar and the Google calendars. */
	CalendarOption local;
	local.name = QStringLiteral("My Calendar");
	CalendarOption google;
	google.id = QStringLiteral("primary");
	google.name = QStringLiteral("Google — Test");
	google.google = true;
	Event dialogEvent;
	dialogEvent.summary = QStringLiteral("Dialog test");
	dialogEvent.start = QDateTime(QDate::currentDate(), QTime(9, 0));
	dialogEvent.end = dialogEvent.start.addSecs(3600);
	bool sawCalendars = false;
	QTimer::singleShot(100, [&] {
		for (QWidget *widget : QApplication::topLevelWidgets()) {
			auto *dialog = qobject_cast<QDialog *>(widget);
			if (!dialog) {
				continue;
			}
			for (QComboBox *combo : dialog->findChildren<QComboBox *>()) {
				if (combo->findText(QStringLiteral("My Calendar")) >= 0
						&& combo->findText(QStringLiteral("Google — Test")) >= 0) {
					sawCalendars = true;
				}
			}
			dialog->reject();
		}
	});
	const EventEditResult dialogResult = EventDialog::edit(dialogEvent, false, QString(),
		{ local, google }, &window);
	CHECK(!dialogResult.accepted);
	CHECK(sawCalendars);

	/* A new contact can be saved locally or to Google. */
	const ContactOption localDestination{ QStringLiteral("local"), QStringLiteral("My Contacts"), false };
	const ContactOption googleDestination{ QStringLiteral("google"), QStringLiteral("Google — Test"), true };
	bool sawContactDestinations = false;
	QTimer::singleShot(100, [&] {
		for (QWidget *widget : QApplication::topLevelWidgets()) {
			auto *dialog = qobject_cast<QDialog *>(widget);
			if (!dialog) {
				continue;
			}
			for (QComboBox *combo : dialog->findChildren<QComboBox *>()) {
				if (combo->findText(QStringLiteral("My Contacts")) >= 0
						&& combo->findText(QStringLiteral("Google — Test")) >= 0) {
					sawContactDestinations = true;
				}
			}
			dialog->reject();
		}
	});
	const ContactEditResult contactResult = ContactDialog::edit(Contact(),
		{ localDestination, googleDestination }, &window);
	CHECK(!contactResult.accepted);
	CHECK(sawContactDestinations);

	/* The account window offers the contacts switch. */
	GoogleCalendar googleAccount(dataDir);
	googleAccount.load();
	GoogleContacts googleContacts(dataDir);
	googleContacts.load();
	GoogleAccountDialog accountDialog(&googleAccount, &googleContacts, &window);
	bool sawContactsSwitch = false;
	QTimer::singleShot(100, [&] {
		for (QCheckBox *check : accountDialog.findChildren<QCheckBox *>()) {
			if (check->text().contains(QStringLiteral("contacts"), Qt::CaseInsensitive)) {
				sawContactsSwitch = true;
			}
		}
		accountDialog.reject();
	});
	accountDialog.exec();
	CHECK(sawContactsSwitch);

	window.close();
	return failures ? 1 : 0;
}
