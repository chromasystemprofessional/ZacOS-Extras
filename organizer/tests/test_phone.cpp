/* The phone watcher: .ics files in the Phone extra's folders, changed files,
 * and events without UIDs. */

#include "ical.h"
#include "phone.h"

#include <QCoreApplication>
#include <QDir>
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

static void writeFile(const QString &path, const QByteArray &data)
{
	QFile file(path);
	if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		file.write(data);
	}
}

static QByteArray eventFile(const QList<QPair<QString, QString>> &events)
{
	QString data = QStringLiteral("BEGIN:VCALENDAR\r\nVERSION:2.0\r\n");
	for (const auto &event : events) {
		data += QStringLiteral("BEGIN:VEVENT\r\n");
		if (!event.first.isEmpty()) {
			data += QStringLiteral("UID:") + event.first + QStringLiteral("\r\n");
		}
		data += QStringLiteral("SUMMARY:") + event.second + QStringLiteral("\r\n");
		data += QStringLiteral("DTSTART:20261207T090000\r\n");
		data += QStringLiteral("DTEND:20261207T100000\r\n");
		data += QStringLiteral("END:VEVENT\r\n");
	}
	data += QStringLiteral("END:VCALENDAR\r\n");
	return data.toUtf8();
}

int main(int argc, char **argv)
{
	QCoreApplication app(argc, argv);
	QTemporaryDir temp;
	CHECK(temp.isValid());
	if (!temp.isValid()) {
		return 1;
	}
	const QString dataDir = temp.filePath(QStringLiteral("data"));
	const QString shareDir = temp.filePath(QStringLiteral("share"));
	QDir().mkpath(dataDir);
	QDir().mkpath(shareDir);
	qputenv("ZACOS9_ORGANIZER_PHONE_DIRS", shareDir.toUtf8());

	const QString first = shareDir + QStringLiteral("/phone.ics");
	writeFile(first, eventFile({ { QStringLiteral("a"), QStringLiteral("One") },
		{ QStringLiteral("b"), QStringLiteral("Two") } }));

	int changed = 0;
	PhoneCalendar phone(dataDir);
	phone.start([&] { changed++; });
	CHECK(phone.events().size() == 2);
	CHECK(changed == 1);
	CHECK(QFile::exists(dataDir + QStringLiteral("/phone.ics")));
	CHECK(QFile::exists(dataDir + QStringLiteral("/phone-imports.json")));
	CHECK(phone.statusText().contains(QStringLiteral("2 events")));

	/* A changed export replaces its old appointments. */
	writeFile(first, eventFile({ { QStringLiteral("a"), QStringLiteral("One changed") } }));
	phone.scanNow();
	CHECK(phone.events().size() == 1);
	CHECK(phone.events().value(0).summary == QStringLiteral("One changed"));
	CHECK(changed == 2);

	/* The same file again is not a change. */
	phone.scanNow();
	CHECK(changed == 2);

	/* No UID: the watcher gives it a stable one, so a changed copy replaces
	 * the old appointment rather than adding another. */
	const QString second = shareDir + QStringLiteral("/no-uid.ics");
	writeFile(second, eventFile({ { QString(), QStringLiteral("No UID") } }));
	phone.scanNow();
	CHECK(phone.events().size() == 2);
	CHECK(changed == 3);
	QString generated;
	for (const Event &event : phone.events()) {
		if (event.summary == QStringLiteral("No UID")) {
			generated = event.uid;
		}
	}
	CHECK(generated.startsWith(QStringLiteral("phone-")));

	writeFile(second, eventFile({ { QString(), QStringLiteral("No UID changed") } }));
	phone.scanNow();
	CHECK(phone.events().size() == 2);
	QString generatedAgain;
	for (const Event &event : phone.events()) {
		if (event.summary == QStringLiteral("No UID changed")) {
			generatedAgain = event.uid;
		}
	}
	CHECK(!generatedAgain.isEmpty());
	CHECK(generatedAgain != generated);

	/* The merged file is itself a valid calendar. */
	QFile merged(dataDir + QStringLiteral("/phone.ics"));
	CHECK(merged.open(QIODevice::ReadOnly));
	const QList<Event> saved = parseCalendar(merged.readAll());
	CHECK(saved.size() == 2);

	phone.stop();

	/* A fake USB phone mount under XDG_RUNTIME_DIR: the MTP scan and a direct
	 * import of the exported .ics. */
	const QString runtime = temp.filePath(QStringLiteral("runtime"));
	const QString mount = runtime + QStringLiteral("/gvfs/mtp:host=TEST");
	const QString download = mount + QStringLiteral("/Internal storage/Download");
	QDir().mkpath(download);
	const QString usbFile = download + QStringLiteral("/phone.ics");
	writeFile(usbFile, eventFile({ { QStringLiteral("usb"), QStringLiteral("From USB") } }));
	qputenv("XDG_RUNTIME_DIR", runtime.toUtf8());
	CHECK(phoneUsbMounts().contains(mount));
	QString usbError;
	const QList<UsbCalendarFile> usbFiles = phoneUsbCalendarFiles(&usbError);
	CHECK(usbFiles.size() == 1);
	CHECK(usbFiles.value(0).path == usbFile);
	CHECK(usbError.isEmpty());
	PhoneCalendar usb(temp.filePath(QStringLiteral("usb-data")));
	CHECK(usb.importExternalFile(usbFile, &usbError));
	CHECK(usb.events().size() == 1);
	CHECK(usb.events().value(0).summary == QStringLiteral("From USB"));
	CHECK(!usb.importExternalFile(usbFile, &usbError));
	CHECK(usbError.contains(QStringLiteral("already")));

	/* Syncthing's config also has a <defaults><folder path="~"> entry.
	 * Only top-level <folder> elements are real shares; the home folder must
	 * not be scanned as one. */
	qunsetenv("ZACOS9_ORGANIZER_PHONE_DIRS");
	const QString stateHome = temp.filePath(QStringLiteral("state"));
	QDir().mkpath(stateHome + QStringLiteral("/syncthing"));
	qputenv("XDG_STATE_HOME", stateHome.toUtf8());
	const QString config = stateHome + QStringLiteral("/syncthing/config.xml");
	writeFile(config, QStringLiteral(
		"<configuration>"
		"<folder id=\"share\" label=\"ZacOS Share\" path=\"%1\" type=\"sendreceive\"/>"
		"<defaults><folder id=\"\" label=\"\" path=\"~\" type=\"sendreceive\"/></defaults>"
		"</configuration>").arg(shareDir).toUtf8());
	PhoneCalendar discovered(temp.filePath(QStringLiteral("discovered")));
	discovered.start(nullptr);
	CHECK(discovered.watchedDirectories().contains(shareDir));
	CHECK(!discovered.watchedDirectories().contains(QDir::homePath()));
	discovered.stop();

	if (failures) {
		fprintf(stderr, "%d failure(s)\n", failures);
		return 1;
	}
	printf("phone watcher tests passed\n");
	return 0;
}
