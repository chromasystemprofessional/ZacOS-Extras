/*
 * zacOrganizer: the calendar, contacts, tasks and notes extra.
 *
 * One window per user, one set of files in ~/.local/share/zacos9/organizer.
 * The Phone extra's Syncthing folder and KDE Connect downloads are watched by
 * PhoneCalendar; this program does not start those services itself.
 */

#include "mainwindow.h"
#include "platinum.h"
#include "store.h"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QIcon>
#include <QLockFile>
#include <QMessageBox>
#include <QStandardPaths>

/* The Mouse panel's double-click time, as ZacCard reads it too. */
static int doubleClickMs()
{
	QFile file(QDir::homePath() + QStringLiteral("/.config/zacos9/desktop.conf"));
	if (file.open(QIODevice::ReadOnly)) {
		const QByteArray key = "double-click=";
		for (const QByteArray &line : file.readAll().split('\n')) {
			if (line.startsWith(key)) {
				bool ok = false;
				const int ms = line.mid(key.size()).trimmed().toInt(&ok);
				if (ok && ms >= 150 && ms <= 2000) {
					return ms;
				}
			}
		}
	}
	return 533;
}

int main(int argc, char *argv[])
{
	qputenv("QT_WAYLAND_DISABLE_WINDOWDECORATION", "1");
	QApplication app(argc, argv);
	QApplication::setApplicationName(QStringLiteral("zacOrganizer"));
	QApplication::setApplicationDisplayName(QStringLiteral("zacOrganizer"));
	QApplication::setOrganizationName(QStringLiteral("ZacOS 9"));
	QGuiApplication::setDesktopFileName(QStringLiteral("zacos9-organizer"));
	QApplication::setDoubleClickInterval(doubleClickMs());
	QApplication::setWindowIcon(QIcon::fromTheme(QStringLiteral("zacos9-organizer"),
		organizer::applicationIcon()));
	organizer::applyZacosLook(app);

	const QString dataDir = organizer::defaultDataDirectory();
	QDir().mkpath(dataDir);
	QFile::setPermissions(dataDir, QFileDevice::ReadOwner | QFileDevice::WriteOwner
		| QFileDevice::ExeOwner);
	QLockFile lock(dataDir + QStringLiteral("/organizer.lock"));
	if (!lock.tryLock(100)) {
		QMessageBox::information(nullptr, QStringLiteral("zacOrganizer"),
			QStringLiteral("zacOrganizer is already open."));
		return 1;
	}

	organizer::MainWindow window;
	window.show();
	return app.exec();
}
