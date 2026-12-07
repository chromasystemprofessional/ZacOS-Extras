/*
 * The modal editors: an appointment, a task, and a contact card.  They are
 * plain QDialogs so ZacOS's Qt style draws them in Platinum.
 */
#pragma once

#include "model.h"

#include <QWidget>

namespace organizer {

struct CalendarOption {
	QString id;       /* empty for My Calendar */
	QString name;
	bool google = false;
};

struct EventEditResult {
	bool accepted = false;
	bool deleted = false;
	bool duplicate = false;
	Event event;
	QString calendarId;
	bool google = false;
};

class EventDialog {
public:
	static EventEditResult edit(const Event &source, bool readOnly, const QString &readOnlyNote,
		const QList<CalendarOption> &calendars, QWidget *parent);
};

class TaskDialog {
public:
	static bool edit(Task &task, QWidget *parent);
};

struct ContactOption {
	QString id;
	QString name;
	bool google = false;
};

struct ContactEditResult {
	bool accepted = false;
	Contact contact;
	QString destinationId;
	bool google = false;
};

class ContactDialog {
public:
	static bool edit(Contact &contact, QWidget *parent);
	static ContactEditResult edit(const Contact &source,
		const QList<ContactOption> &destinations, QWidget *parent);
};

} // namespace organizer
