/*
 * zacOrganizer's files.  Each module owns one open file:
 *
 *   calendar.ics   appointments made on this computer
 *   phone.ics      appointments imported from the phone (read-only)
 *   tasks.ics      tasks (VTODO)
 *   contacts.vcf   contacts (vCard 3.0)
 *   notes.json     notes
 *
 * Writes go through QSaveFile, so a crash leaves the previous file intact.
 */
#pragma once

#include "model.h"

#include <QStringList>

namespace organizer {

class Store {
public:
	explicit Store(const QString &directory = QString());

	QString directory() const { return m_directory; }
	QString path(const QString &name) const;

	bool load(QString *error = nullptr);
	QStringList warnings() const { return m_warnings; }

	bool saveCalendar(QString *error = nullptr);
	bool savePhone(QString *error = nullptr);
	bool saveTasks(QString *error = nullptr);
	bool saveContacts(QString *error = nullptr);
	bool saveNotes(QString *error = nullptr);
	bool saveAll(QString *error = nullptr);

	/* Merge another calendar into the local one, replacing events with the
	 * same UID.  Returns how many events were read. */
	int importCalendar(const QString &path, QString *error = nullptr);
	bool exportCalendar(const QString &path, bool includePhone, QString *error = nullptr);
	bool exportCalendar(const QString &path, const QList<Event> &events,
		QString *error = nullptr);

	QList<Event> localEvents;
	QList<Event> phoneEvents;
	QList<Task> tasks;
	QList<Contact> contacts;
	QList<Note> notes;

	QList<Event> allEvents() const;

private:
	bool writeFile(const QString &name, const QByteArray &data, QString *error);
	QByteArray readFile(const QString &name, bool *ok) const;

	QString m_directory;
	QStringList m_warnings;
};

/* ~/.local/share/zacos9/organizer, or $ZACOS9_ORGANIZER_DIR for tests. */
QString defaultDataDirectory();

} // namespace organizer
