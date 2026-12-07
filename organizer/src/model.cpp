#include "model.h"

#include <QUuid>

namespace organizer {

QString newUid()
{
	return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

QString defaultEventSummary()
{
	return QStringLiteral("New Event");
}

QString formatDuration(const QDateTime &from, const QDateTime &to)
{
	const qint64 seconds = from.secsTo(to);
	if (seconds <= 0) {
		return QString();
	}
	const qint64 minutes = seconds / 60;
	if (minutes < 60) {
		return QStringLiteral("%1 min").arg(minutes);
	}
	const qint64 hours = minutes / 60;
	const qint64 rest = minutes % 60;
	if (rest == 0) {
		return QStringLiteral("%1 hr").arg(hours);
	}
	return QStringLiteral("%1 hr %2 min").arg(hours).arg(rest);
}

QString Contact::displayName() const
{
	QString name = QStringLiteral("%1 %2").arg(firstName, lastName).trimmed();
	if (name.isEmpty()) {
		name = company;
	}
	if (name.isEmpty()) {
		name = jobTitle;
	}
	if (name.isEmpty()) {
		name = QStringLiteral("(no name)");
	}
	return name;
}

QString Contact::sortName() const
{
	if (lastName.isEmpty() && firstName.isEmpty()) {
		return company.isEmpty() ? displayName() : company;
	}
	if (lastName.isEmpty()) {
		return firstName;
	}
	if (firstName.isEmpty()) {
		return lastName;
	}
	return QStringLiteral("%1, %2").arg(lastName, firstName);
}

} // namespace organizer
