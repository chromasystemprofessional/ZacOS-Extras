#include "store.h"

#include "ical.h"
#include "vcard.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>

namespace organizer {
namespace {

QJsonObject noteToJson(const Note &note)
{
	QJsonObject object;
	object.insert(QStringLiteral("uid"), note.uid);
	object.insert(QStringLiteral("title"), note.title);
	object.insert(QStringLiteral("body"), note.body);
	object.insert(QStringLiteral("created"), note.created.toString(Qt::ISODate));
	object.insert(QStringLiteral("modified"), note.modified.toString(Qt::ISODate));
	return object;
}

Note noteFromJson(const QJsonObject &object)
{
	Note note;
	note.uid = object.value(QStringLiteral("uid")).toString();
	note.title = object.value(QStringLiteral("title")).toString();
	note.body = object.value(QStringLiteral("body")).toString();
	note.created = QDateTime::fromString(object.value(QStringLiteral("created")).toString(), Qt::ISODate);
	note.modified = QDateTime::fromString(object.value(QStringLiteral("modified")).toString(), Qt::ISODate);
	if (note.uid.isEmpty()) {
		note.uid = newUid();
	}
	if (note.title.isEmpty()) {
		note.title = QStringLiteral("New Note");
	}
	return note;
}

} // namespace

QString defaultDataDirectory()
{
	const QString override = qEnvironmentVariable("ZACOS9_ORGANIZER_DIR");
	if (!override.isEmpty()) {
		return override;
	}
	return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
		+ QStringLiteral("/zacos9/organizer");
}

Store::Store(const QString &directory)
	: m_directory(directory.isEmpty() ? defaultDataDirectory() : directory)
{
	QDir().mkpath(m_directory);
	QFile::setPermissions(m_directory, QFileDevice::ReadOwner | QFileDevice::WriteOwner
		| QFileDevice::ExeOwner);
}

QString Store::path(const QString &name) const
{
	return m_directory + QLatin1Char('/') + name;
}

QByteArray Store::readFile(const QString &name, bool *ok) const
{
	QFile file(path(name));
	if (!file.open(QIODevice::ReadOnly)) {
		*ok = !file.exists();
		return QByteArray();
	}
	*ok = true;
	return file.readAll();
}

bool Store::load(QString *error)
{
	m_warnings.clear();
	localEvents.clear();
	phoneEvents.clear();
	tasks.clear();
	contacts.clear();
	notes.clear();

	auto report = [&](const QString &message) {
		m_warnings.append(message);
		if (error && error->isEmpty()) {
			*error = message;
		}
	};

	bool ok = false;
	QByteArray data = readFile(QStringLiteral("calendar.ics"), &ok);
	if (!ok) {
		report(QStringLiteral("calendar.ics couldn't be read."));
	} else if (!data.isEmpty()) {
		QString parseError;
		localEvents = parseCalendar(data, &parseError);
		if (!parseError.isEmpty()) {
			report(QStringLiteral("calendar.ics: %1").arg(parseError));
		}
		for (Event &event : localEvents) {
			event.phone = false;
			event.google = false;
			event.googleCalendarId.clear();
			event.googleId.clear();
			event.googleEtag.clear();
			event.sourceFile.clear();
		}
	}

	data = readFile(QStringLiteral("phone.ics"), &ok);
	if (!ok) {
		report(QStringLiteral("phone.ics couldn't be read."));
	} else if (!data.isEmpty()) {
		QString parseError;
		phoneEvents = parseCalendar(data, &parseError);
		if (!parseError.isEmpty()) {
			report(QStringLiteral("phone.ics: %1").arg(parseError));
		}
		for (Event &event : phoneEvents) {
			event.phone = true;
		}
	}

	data = readFile(QStringLiteral("tasks.ics"), &ok);
	if (!ok) {
		report(QStringLiteral("tasks.ics couldn't be read."));
	} else if (!data.isEmpty()) {
		QString parseError;
		tasks = parseTasks(data, &parseError);
		if (!parseError.isEmpty()) {
			report(QStringLiteral("tasks.ics: %1").arg(parseError));
		}
	}

	data = readFile(QStringLiteral("contacts.vcf"), &ok);
	if (!ok) {
		report(QStringLiteral("contacts.vcf couldn't be read."));
	} else if (!data.isEmpty()) {
		QString parseError;
		contacts = parseContacts(data, &parseError);
		if (!parseError.isEmpty()) {
			report(QStringLiteral("contacts.vcf: %1").arg(parseError));
		}
	}

	data = readFile(QStringLiteral("notes.json"), &ok);
	if (!ok) {
		report(QStringLiteral("notes.json couldn't be read."));
	} else if (!data.isEmpty()) {
		QJsonParseError parseError;
		const QJsonDocument document = QJsonDocument::fromJson(data, &parseError);
		if (parseError.error != QJsonParseError::NoError) {
			report(QStringLiteral("notes.json: %1").arg(parseError.errorString()));
		} else if (document.isArray()) {
			for (const QJsonValue &value : document.array()) {
				if (value.isObject()) {
					notes.append(noteFromJson(value.toObject()));
				}
			}
		}
	}

	return true;
}

bool Store::writeFile(const QString &name, const QByteArray &data, QString *error)
{
	QSaveFile file(path(name));
	if (!file.open(QIODevice::WriteOnly)) {
		if (error) {
			*error = QStringLiteral("%1 couldn't be written: %2").arg(name, file.errorString());
		}
		return false;
	}
	file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
	if (file.write(data) != data.size() || !file.commit()) {
		if (error) {
			*error = QStringLiteral("%1 couldn't be written: %2").arg(name, file.errorString());
		}
		return false;
	}
	QFile::setPermissions(path(name), QFileDevice::ReadOwner | QFileDevice::WriteOwner);
	return true;
}

bool Store::saveCalendar(QString *error)
{
	return writeFile(QStringLiteral("calendar.ics"), writeCalendar(localEvents), error);
}

bool Store::savePhone(QString *error)
{
	return writeFile(QStringLiteral("phone.ics"), writeCalendar(phoneEvents), error);
}

bool Store::saveTasks(QString *error)
{
	return writeFile(QStringLiteral("tasks.ics"), writeTasks(tasks), error);
}

bool Store::saveContacts(QString *error)
{
	return writeFile(QStringLiteral("contacts.vcf"), writeContacts(contacts), error);
}

bool Store::saveNotes(QString *error)
{
	QJsonArray array;
	for (const Note &note : notes) {
		array.append(noteToJson(note));
	}
	const QJsonDocument document(array);
	return writeFile(QStringLiteral("notes.json"), document.toJson(QJsonDocument::Indented), error);
}

bool Store::saveAll(QString *error)
{
	return saveCalendar(error) && savePhone(error) && saveTasks(error)
		&& saveContacts(error) && saveNotes(error);
}

int Store::importCalendar(const QString &file, QString *error)
{
	QFile input(file);
	if (!input.open(QIODevice::ReadOnly)) {
		if (error) {
			*error = QStringLiteral("%1 couldn't be read: %2").arg(file, input.errorString());
		}
		return 0;
	}
	QString parseError;
	const QList<Event> imported = parseCalendar(input.readAll(), &parseError);
	if (!parseError.isEmpty() && error) {
		*error = parseError;
	}
	for (const Event &source : imported) {
		Event event = source;
		event.phone = false;
		event.google = false;
		event.googleCalendarId.clear();
		event.googleId.clear();
		event.googleEtag.clear();
		event.sourceFile.clear();
		if (event.uid.isEmpty()) {
			event.uid = newUid();
		}
		bool replaced = false;
		for (Event &existing : localEvents) {
			if (existing.uid == event.uid) {
				existing = event;
				replaced = true;
				break;
			}
		}
		if (!replaced) {
			localEvents.append(event);
		}
	}
	return imported.size();
}

bool Store::exportCalendar(const QString &file, bool includePhone, QString *error)
{
	QList<Event> events = localEvents;
	if (includePhone) {
		for (Event event : phoneEvents) {
			event.phone = false;
			events.append(event);
		}
	}
	return exportCalendar(file, events, error);
}

bool Store::exportCalendar(const QString &file, const QList<Event> &events, QString *error)
{
	QSaveFile output(file);
	if (!output.open(QIODevice::WriteOnly)) {
		if (error) {
			*error = QStringLiteral("%1 couldn't be written: %2").arg(file, output.errorString());
		}
		return false;
	}
	const QByteArray data = writeCalendar(events);
	if (output.write(data) != data.size() || !output.commit()) {
		if (error) {
			*error = QStringLiteral("%1 couldn't be written: %2").arg(file, output.errorString());
		}
		return false;
	}
	return true;
}

QList<Event> Store::allEvents() const
{
	QList<Event> events = localEvents;
	events += phoneEvents;
	return events;
}

} // namespace organizer
