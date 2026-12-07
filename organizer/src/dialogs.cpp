#include "dialogs.h"

#include "platinum.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDateEdit>
#include <QDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTabWidget>
#include <QTimeEdit>
#include <QVBoxLayout>

namespace organizer {
namespace {

QComboBox *labelCombo(const QStringList &labels, const QString &current, QWidget *parent)
{
	auto *combo = new QComboBox(parent);
	combo->setEditable(true);
	combo->addItems(labels);
	if (!current.isEmpty()) {
		const int index = combo->findText(current, Qt::MatchFixedString);
		if (index >= 0) {
			combo->setCurrentIndex(index);
		} else {
			combo->setEditText(current);
		}
	}
	return combo;
}

QLineEdit *line(const QString &text, QWidget *parent)
{
	auto *edit = new QLineEdit(parent);
	edit->setText(text);
	return edit;
}

QString repeatValue(int index, const QString &current)
{
	switch (index) {
	case 0:
		return QString();
	case 1:
		return QStringLiteral("FREQ=DAILY");
	case 2:
		return QStringLiteral("FREQ=WEEKLY");
	case 3:
		return QStringLiteral("FREQ=MONTHLY");
	case 4:
		return QStringLiteral("FREQ=YEARLY");
	default:
		return current;
	}
}

int repeatIndex(const QString &rrule)
{
	const QString rule = rrule.trimmed().toUpper();
	if (rule.isEmpty()) {
		return 0;
	}
	if (rule == QStringLiteral("FREQ=DAILY")) {
		return 1;
	}
	if (rule == QStringLiteral("FREQ=WEEKLY")) {
		return 2;
	}
	if (rule == QStringLiteral("FREQ=MONTHLY")) {
		return 3;
	}
	if (rule == QStringLiteral("FREQ=YEARLY")) {
		return 4;
	}
	return 5;
}

} // namespace

class EventEditor : public QDialog {
public:
	EventEditor(const Event &source, bool readOnly, const QString &readOnlyNote,
		const QList<CalendarOption> &calendars, QWidget *parent)
		: QDialog(parent)
		, m_source(source)
		, m_readOnly(readOnly)
	{
		setWindowTitle(readOnly ? QStringLiteral("Read-only Event")
			: source.uid.isEmpty() ? QStringLiteral("New Event") : QStringLiteral("Event"));
		setMinimumWidth(430);
		auto *layout = new QVBoxLayout(this);
		auto *form = new QFormLayout;
		form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);

		m_summary = line(source.summary, this);
		if (source.uid.isEmpty()) {
			m_summary->selectAll();
		}
		form->addRow(QStringLiteral("Summary:"), m_summary);
		m_location = line(source.location, this);
		form->addRow(QStringLiteral("Location:"), m_location);

		m_allDay = new QCheckBox(QStringLiteral("All day"), this);
		m_allDay->setChecked(source.allDay);
		form->addRow(QString(), m_allDay);

		m_startDate = new QDateEdit(source.start.date(), this);
		m_startDate->setDisplayFormat(QStringLiteral("MMM d, yyyy"));
		m_startDate->setCalendarPopup(true);
		m_startTime = new QTimeEdit(source.start.time(), this);
		m_startTime->setDisplayFormat(QStringLiteral("h:mm AP"));
		m_endDate = new QDateEdit(source.effectiveEnd().addDays(source.allDay ? -1 : 0).date(), this);
		m_endDate->setDisplayFormat(QStringLiteral("MMM d, yyyy"));
		m_endDate->setCalendarPopup(true);
		m_endTime = new QTimeEdit(source.effectiveEnd().time(), this);
		m_endTime->setDisplayFormat(QStringLiteral("h:mm AP"));

		auto *startRow = new QWidget(this);
		auto *startLayout = new QHBoxLayout(startRow);
		startLayout->setContentsMargins(0, 0, 0, 0);
		startLayout->addWidget(m_startDate);
		startLayout->addWidget(m_startTime);
		form->addRow(QStringLiteral("Starts:"), startRow);
		auto *endRow = new QWidget(this);
		auto *endLayout = new QHBoxLayout(endRow);
		endLayout->setContentsMargins(0, 0, 0, 0);
		endLayout->addWidget(m_endDate);
		endLayout->addWidget(m_endTime);
		form->addRow(QStringLiteral("Ends:"), endRow);

		m_repeat = new QComboBox(this);
		m_repeat->addItems({ QStringLiteral("Never"), QStringLiteral("Every Day"),
			QStringLiteral("Every Week"), QStringLiteral("Every Month"),
			QStringLiteral("Every Year"), QStringLiteral("Custom (keep)") });
		const int index = repeatIndex(source.rrule);
		m_repeat->setCurrentIndex(index);
		if (index == 5) {
			m_repeat->setItemText(5, QStringLiteral("Custom (keep the rule)"));
		}
		form->addRow(QStringLiteral("Repeat:"), m_repeat);

		m_calendar = new QComboBox(this);
		if (calendars.isEmpty()) {
			m_calendar->addItem(QStringLiteral("My Calendar"), QString());
		} else {
			for (const CalendarOption &option : calendars) {
				m_calendar->addItem(option.name, option.id);
				m_calendar->setItemData(m_calendar->count() - 1, option.google, Qt::UserRole + 1);
			}
		}
		if (source.google) {
			if (!source.googleCalendarId.isEmpty()) {
				const int index = m_calendar->findData(source.googleCalendarId);
				if (index >= 0) {
					m_calendar->setCurrentIndex(index);
				}
			}
			m_calendar->setEnabled(false);
		} else if (!source.uid.isEmpty() && !readOnly) {
			m_calendar->setEnabled(false);
		}
		form->addRow(QStringLiteral("Calendar:"), m_calendar);
		layout->addLayout(form);

		m_notes = new QPlainTextEdit(this);
		m_notes->setPlainText(source.description);
		m_notes->setTabChangesFocus(true);
		m_notes->setFixedHeight(90);
		layout->addWidget(new QLabel(QStringLiteral("Notes:"), this));
		layout->addWidget(m_notes);

		if (readOnly) {
			auto *sourceLabel = new QLabel(this);
			sourceLabel->setWordWrap(true);
			sourceLabel->setText(readOnlyNote.isEmpty()
				? QStringLiteral("This appointment is read-only.  Duplicate it to edit your "
					"own copy.")
				: readOnlyNote);
			layout->addWidget(sourceLabel);
			for (QWidget *widget : { static_cast<QWidget *>(m_summary),
				     static_cast<QWidget *>(m_location),
				     static_cast<QWidget *>(m_allDay),
				     static_cast<QWidget *>(m_startDate),
				     static_cast<QWidget *>(m_startTime),
				     static_cast<QWidget *>(m_endDate),
				     static_cast<QWidget *>(m_endTime),
				     static_cast<QWidget *>(m_repeat),
				     static_cast<QWidget *>(m_notes) }) {
				widget->setEnabled(false);
			}
		}

		auto *buttons = new QHBoxLayout;
		if (!readOnly && !source.uid.isEmpty()) {
			auto *remove = new QPushButton(QStringLiteral("Delete"), this);
			remove->setAutoDefault(false);
			QObject::connect(remove, &QPushButton::clicked, this, [this] {
				if (QMessageBox::question(this, QStringLiteral("Delete Event"),
						QStringLiteral("Delete “%1”?").arg(m_source.summary),
						QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes) {
					m_result.deleted = true;
					m_result.accepted = false;
					m_result.event = m_source;
					accept();
				}
			});
			buttons->addWidget(remove);
		}
		buttons->addStretch();
		auto *cancel = new QPushButton(readOnly ? QStringLiteral("Close") : QStringLiteral("Cancel"), this);
		cancel->setAutoDefault(false);
		QObject::connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
		buttons->addWidget(cancel);
		auto *save = new QPushButton(readOnly ? QStringLiteral("Duplicate to Calendar")
						  : QStringLiteral("Save"), this);
		save->setDefault(true);
		QObject::connect(save, &QPushButton::clicked, this, [this] { saveClicked(); });
		buttons->addWidget(save);
		layout->addLayout(buttons);

		QObject::connect(m_allDay, &QCheckBox::toggled, this, [this](bool on) {
			m_startTime->setEnabled(!on);
			m_endTime->setEnabled(!on);
			if (on) {
				m_endDate->setDate(m_startDate->date());
			} else {
				const QTime end = m_startTime->time().addSecs(3600);
				if (end < m_startTime->time()) {
					m_endDate->setDate(m_startDate->date().addDays(1));
				} else if (m_endDate->date() < m_startDate->date()) {
					m_endDate->setDate(m_startDate->date());
				}
				m_endTime->setTime(end);
			}
		});
		m_startTime->setEnabled(!source.allDay);
		m_endTime->setEnabled(!source.allDay);
		QObject::connect(m_startDate, &QDateEdit::dateChanged, this, [this](const QDate &date) {
			if (m_endDate->date() < date) {
				m_endDate->setDate(date);
			}
		});
	}

	EventEditResult result() const { return m_result; }

private:
	void saveClicked()
	{
		const QString summary = m_summary->text().trimmed();
		if (summary.isEmpty()) {
			QApplication::beep();
			m_summary->setFocus();
			return;
		}
		const bool allDay = m_allDay->isChecked();
		QDate endDate = m_endDate->date();
		if (allDay && endDate < m_startDate->date()) {
			endDate = m_startDate->date();
		}
		QDateTime start = allDay ? QDateTime(m_startDate->date(), QTime(0, 0))
					 : QDateTime(m_startDate->date(), m_startTime->time());
		QDateTime end = allDay ? QDateTime(endDate.addDays(1), QTime(0, 0))
				       : QDateTime(endDate, m_endTime->time());
		if (end <= start) {
			QMessageBox::warning(this, QStringLiteral("Event"),
				QStringLiteral("The end must be after the start."));
			return;
		}
		Event event = m_source;
		event.summary = summary;
		event.location = m_location->text().trimmed();
		event.description = m_notes->toPlainText();
		event.start = start;
		event.end = end;
		event.allDay = allDay;
		event.rrule = repeatValue(m_repeat->currentIndex(), m_source.rrule);
		event.modified = QDateTime::currentDateTime();
		if (m_readOnly) {
			event.phone = false;
			event.google = false;
			event.googleCalendarId.clear();
			event.googleId.clear();
			event.googleEtag.clear();
			event.uid = newUid();
			event.sourceFile.clear();
			event.created = event.modified;
			event.exdates.clear();
			m_result.duplicate = true;
		} else if (event.uid.isEmpty()) {
			event.uid = newUid();
			event.created = event.modified;
		}
		m_result.accepted = true;
		m_result.event = event;
		m_result.calendarId = m_calendar->currentData(Qt::UserRole).toString();
		m_result.google = m_calendar->currentData(Qt::UserRole + 1).toBool();
		accept();
	}

	Event m_source;
	bool m_readOnly = false;
	EventEditResult m_result;
	QLineEdit *m_summary = nullptr;
	QLineEdit *m_location = nullptr;
	QCheckBox *m_allDay = nullptr;
	QDateEdit *m_startDate = nullptr;
	QTimeEdit *m_startTime = nullptr;
	QDateEdit *m_endDate = nullptr;
	QTimeEdit *m_endTime = nullptr;
	QComboBox *m_repeat = nullptr;
	QComboBox *m_calendar = nullptr;
	QPlainTextEdit *m_notes = nullptr;
};

EventEditResult EventDialog::edit(const Event &source, bool readOnly, const QString &readOnlyNote,
	const QList<CalendarOption> &calendars, QWidget *parent)
{
	EventEditor editor(source, readOnly, readOnlyNote, calendars, parent);
	if (editor.exec() != QDialog::Accepted) {
		return EventEditResult();
	}
	EventEditResult result = editor.result();
	if (result.deleted) {
		result.event = source;
	}
	return result;
}

class TaskEditor : public QDialog {
public:
	TaskEditor(Task &task, QWidget *parent)
		: QDialog(parent)
		, m_task(task)
	{
		setWindowTitle(task.uid.isEmpty() ? QStringLiteral("New Task") : QStringLiteral("Task"));
		setMinimumWidth(400);
		auto *layout = new QVBoxLayout(this);
		auto *form = new QFormLayout;
		form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);

		m_summary = line(task.summary, this);
		form->addRow(QStringLiteral("Task:"), m_summary);

		m_hasDue = new QCheckBox(QStringLiteral("Due date"), this);
		m_hasDue->setChecked(task.due.isValid());
		m_due = new QDateEdit(task.due.isValid() ? task.due : QDate::currentDate(), this);
		m_due->setDisplayFormat(QStringLiteral("MMM d, yyyy"));
		m_due->setCalendarPopup(true);
		m_due->setEnabled(task.due.isValid());
		auto *dueRow = new QWidget(this);
		auto *dueLayout = new QHBoxLayout(dueRow);
		dueLayout->setContentsMargins(0, 0, 0, 0);
		dueLayout->addWidget(m_hasDue);
		dueLayout->addWidget(m_due);
		dueLayout->addStretch();
		form->addRow(QString(), dueRow);

		m_priority = new QComboBox(this);
		m_priority->addItems({ QStringLiteral("1 — Highest"), QStringLiteral("2 — High"),
			QStringLiteral("3 — Normal"), QStringLiteral("4 — Low"),
			QStringLiteral("5 — Lowest") });
		m_priority->setCurrentIndex(qBound(0, task.priority - 1, 4));
		form->addRow(QStringLiteral("Priority:"), m_priority);

		m_completed = new QCheckBox(QStringLiteral("Completed"), this);
		m_completed->setChecked(task.completed);
		form->addRow(QString(), m_completed);
		layout->addLayout(form);

		m_notes = new QPlainTextEdit(this);
		m_notes->setPlainText(task.description);
		m_notes->setTabChangesFocus(true);
		m_notes->setFixedHeight(90);
		layout->addWidget(new QLabel(QStringLiteral("Notes:"), this));
		layout->addWidget(m_notes);

		auto *buttons = new QHBoxLayout;
		buttons->addStretch();
		auto *cancel = new QPushButton(QStringLiteral("Cancel"), this);
		cancel->setAutoDefault(false);
		QObject::connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
		buttons->addWidget(cancel);
		auto *save = new QPushButton(QStringLiteral("Save"), this);
		save->setDefault(true);
		QObject::connect(save, &QPushButton::clicked, this, [this] { saveClicked(); });
		buttons->addWidget(save);
		layout->addLayout(buttons);

		QObject::connect(m_hasDue, &QCheckBox::toggled, m_due, &QWidget::setEnabled);
	}

private:
	void saveClicked()
	{
		const QString summary = m_summary->text().trimmed();
		if (summary.isEmpty()) {
			QApplication::beep();
			m_summary->setFocus();
			return;
		}
		m_task.summary = summary;
		m_task.description = m_notes->toPlainText();
		m_task.due = m_hasDue->isChecked() ? m_due->date() : QDate();
		m_task.priority = m_priority->currentIndex() + 1;
		const bool wasCompleted = m_task.completed;
		m_task.completed = m_completed->isChecked();
		if (m_task.completed && !wasCompleted) {
			m_task.completedAt = QDateTime::currentDateTime();
		} else if (!m_task.completed) {
			m_task.completedAt = QDateTime();
		}
		m_task.modified = QDateTime::currentDateTime();
		if (m_task.uid.isEmpty()) {
			m_task.uid = newUid();
			m_task.created = m_task.modified;
		}
		accept();
	}

	Task &m_task;
	QLineEdit *m_summary = nullptr;
	QCheckBox *m_hasDue = nullptr;
	QDateEdit *m_due = nullptr;
	QComboBox *m_priority = nullptr;
	QCheckBox *m_completed = nullptr;
	QPlainTextEdit *m_notes = nullptr;
};

bool TaskDialog::edit(Task &task, QWidget *parent)
{
	TaskEditor editor(task, parent);
	return editor.exec() == QDialog::Accepted;
}

class ContactEditor : public QDialog {
public:
	ContactEditor(const Contact &source, const QList<ContactOption> &destinations,
		QWidget *parent)
		: QDialog(parent)
		, m_contact(source)
		, m_destinations(destinations)
	{
		setWindowTitle(source.uid.isEmpty() ? QStringLiteral("New Contact")
			: QStringLiteral("Contact"));
		setMinimumSize(480, 430);
		auto *layout = new QVBoxLayout(this);
		auto *tabs = new QTabWidget(this);
		tabs->addTab(nameTab(), QStringLiteral("Name"));
		tabs->addTab(phoneTab(), QStringLiteral("Phones & Email"));
		tabs->addTab(addressTab(), QStringLiteral("Addresses"));
		tabs->addTab(notesTab(), QStringLiteral("Notes"));
		layout->addWidget(tabs);

		auto *buttons = new QHBoxLayout;
		buttons->addStretch();
		auto *cancel = new QPushButton(QStringLiteral("Cancel"), this);
		cancel->setAutoDefault(false);
		QObject::connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
		buttons->addWidget(cancel);
		auto *save = new QPushButton(QStringLiteral("Save"), this);
		save->setDefault(true);
		QObject::connect(save, &QPushButton::clicked, this, [this] { saveClicked(); });
		buttons->addWidget(save);
		layout->addLayout(buttons);
	}

	Contact contact() const { return m_contact; }

	QString destinationId() const
	{
		if (m_destination) {
			return m_destination->currentData().toString();
		}
		return m_destinations.isEmpty() ? QStringLiteral("local") : m_destinations.first().id;
	}

private:
	QWidget *nameTab()
	{
		auto *page = new QWidget(this);
		auto *form = new QFormLayout(page);
		form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
		if (m_destinations.size() > 1) {
			m_destination = new QComboBox(page);
			for (const ContactOption &option : m_destinations) {
				m_destination->addItem(option.name, option.id);
			}
			form->addRow(QStringLiteral("Save to:"), m_destination);
		}
		m_first = line(m_contact.firstName, page);
		m_last = line(m_contact.lastName, page);
		m_company = line(m_contact.company, page);
		m_title = line(m_contact.jobTitle, page);
		m_url = line(m_contact.url, page);
		m_birthday = line(m_contact.birthday, page);
		m_birthday->setPlaceholderText(QStringLiteral("YYYY-MM-DD"));
		form->addRow(QStringLiteral("First name:"), m_first);
		form->addRow(QStringLiteral("Last name:"), m_last);
		form->addRow(QStringLiteral("Company:"), m_company);
		form->addRow(QStringLiteral("Title:"), m_title);
		form->addRow(QStringLiteral("Web page:"), m_url);
		form->addRow(QStringLiteral("Birthday:"), m_birthday);
		return page;
	}

	QWidget *phoneTab()
	{
		auto *page = new QWidget(this);
		auto *form = new QFormLayout(page);
		form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
		const QStringList phoneLabels = { QStringLiteral("Home"), QStringLiteral("Work"),
			QStringLiteral("Mobile"), QStringLiteral("Fax"), QStringLiteral("Other") };
		for (int i = 0; i < 4; i++) {
			const ContactPhone phone = m_contact.phones.value(i);
			auto *row = new QWidget(page);
			auto *rowLayout = new QHBoxLayout(row);
			rowLayout->setContentsMargins(0, 0, 0, 0);
			auto *label = labelCombo(phoneLabels, phone.label, row);
			auto *number = line(phone.number, row);
			rowLayout->addWidget(label);
			rowLayout->addWidget(number, 1);
			form->addRow(i == 0 ? QStringLiteral("Phones:") : QString(), row);
			m_phoneLabels.append(label);
			m_phoneNumbers.append(number);
		}
		const QStringList emailLabels = { QStringLiteral("Home"), QStringLiteral("Work"),
			QStringLiteral("Other") };
		for (int i = 0; i < 2; i++) {
			const auto email = m_contact.emails.value(i);
			auto *row = new QWidget(page);
			auto *rowLayout = new QHBoxLayout(row);
			rowLayout->setContentsMargins(0, 0, 0, 0);
			auto *label = labelCombo(emailLabels, email.first, row);
			auto *address = line(email.second, row);
			rowLayout->addWidget(label);
			rowLayout->addWidget(address, 1);
			form->addRow(i == 0 ? QStringLiteral("Email:") : QString(), row);
			m_emailLabels.append(label);
			m_emails.append(address);
		}
		return page;
	}

	QWidget *addressTab()
	{
		auto *page = new QWidget(this);
		auto *layout = new QVBoxLayout(page);
		for (int i = 0; i < 2; i++) {
			const ContactAddress address = m_contact.addresses.value(i);
			auto *box = new QGroupBox(i == 0 ? QStringLiteral("Address")
						 : QStringLiteral("Second Address"), page);
			auto *form = new QFormLayout(box);
			form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
			auto *label = labelCombo({ QStringLiteral("Home"), QStringLiteral("Work"),
				QStringLiteral("Other") }, address.label, box);
			auto *street = line(address.street, box);
			auto *city = line(address.city, box);
			auto *region = line(address.region, box);
			auto *postal = line(address.postal, box);
			auto *country = line(address.country, box);
			form->addRow(QStringLiteral("Label:"), label);
			form->addRow(QStringLiteral("Street:"), street);
			form->addRow(QStringLiteral("City:"), city);
			form->addRow(QStringLiteral("State:"), region);
			form->addRow(QStringLiteral("Postal code:"), postal);
			form->addRow(QStringLiteral("Country:"), country);
			layout->addWidget(box);
			m_addressLabels.append(label);
			m_streets.append(street);
			m_cities.append(city);
			m_regions.append(region);
			m_postals.append(postal);
			m_countries.append(country);
		}
		layout->addStretch();
		return page;
	}

	QWidget *notesTab()
	{
		auto *page = new QWidget(this);
		auto *layout = new QVBoxLayout(page);
		m_notes = new QPlainTextEdit(page);
		m_notes->setPlainText(m_contact.notes);
		m_notes->setTabChangesFocus(true);
		layout->addWidget(m_notes);
		return page;
	}

	void saveClicked()
	{
		const QString first = m_first->text().trimmed();
		const QString last = m_last->text().trimmed();
		const QString company = m_company->text().trimmed();
		if (first.isEmpty() && last.isEmpty() && company.isEmpty()) {
			QApplication::beep();
			m_first->setFocus();
			return;
		}
		m_contact.firstName = first;
		m_contact.lastName = last;
		m_contact.company = company;
		m_contact.jobTitle = m_title->text().trimmed();
		m_contact.url = m_url->text().trimmed();
		m_contact.birthday = m_birthday->text().trimmed();
		m_contact.notes = m_notes->toPlainText();
		/* The card file shows four phones, two emails and two addresses.  A
		 * Google contact can have more; keep the entries the form doesn't
		 * show instead of dropping them on save. */
		const QList<ContactPhone> extraPhones = m_contact.phones.mid(m_phoneNumbers.size());
		const QList<QPair<QString, QString>> extraEmails =
			m_contact.emails.mid(m_emails.size());
		const QList<ContactAddress> extraAddresses =
			m_contact.addresses.mid(m_streets.size());
		m_contact.phones.clear();
		for (int i = 0; i < m_phoneNumbers.size(); i++) {
			const QString number = m_phoneNumbers.at(i)->text().trimmed();
			if (!number.isEmpty()) {
				m_contact.phones.append({ m_phoneLabels.at(i)->currentText().trimmed(),
					number });
			}
		}
		m_contact.phones += extraPhones;
		m_contact.emails.clear();
		for (int i = 0; i < m_emails.size(); i++) {
			const QString email = m_emails.at(i)->text().trimmed();
			if (!email.isEmpty()) {
				m_contact.emails.append({ m_emailLabels.at(i)->currentText().trimmed(),
					email });
			}
		}
		m_contact.emails += extraEmails;
		m_contact.addresses.clear();
		for (int i = 0; i < m_streets.size(); i++) {
			ContactAddress address;
			address.label = m_addressLabels.at(i)->currentText().trimmed();
			address.street = m_streets.at(i)->text().trimmed();
			address.city = m_cities.at(i)->text().trimmed();
			address.region = m_regions.at(i)->text().trimmed();
			address.postal = m_postals.at(i)->text().trimmed();
			address.country = m_countries.at(i)->text().trimmed();
			if (!address.street.isEmpty() || !address.city.isEmpty()
					|| !address.region.isEmpty() || !address.postal.isEmpty()
					|| !address.country.isEmpty()) {
				m_contact.addresses.append(address);
			}
		}
		m_contact.addresses += extraAddresses;
		m_contact.modified = QDateTime::currentDateTime();
		if (m_contact.uid.isEmpty()) {
			m_contact.uid = newUid();
		}
		accept();
	}

	Contact m_contact;
	QList<ContactOption> m_destinations;
	QComboBox *m_destination = nullptr;
	QLineEdit *m_first = nullptr;
	QLineEdit *m_last = nullptr;
	QLineEdit *m_company = nullptr;
	QLineEdit *m_title = nullptr;
	QLineEdit *m_url = nullptr;
	QLineEdit *m_birthday = nullptr;
	QList<QComboBox *> m_phoneLabels;
	QList<QLineEdit *> m_phoneNumbers;
	QList<QComboBox *> m_emailLabels;
	QList<QLineEdit *> m_emails;
	QList<QComboBox *> m_addressLabels;
	QList<QLineEdit *> m_streets;
	QList<QLineEdit *> m_cities;
	QList<QLineEdit *> m_regions;
	QList<QLineEdit *> m_postals;
	QList<QLineEdit *> m_countries;
	QPlainTextEdit *m_notes = nullptr;
};

ContactEditResult ContactDialog::edit(const Contact &source,
	const QList<ContactOption> &destinations, QWidget *parent)
{
	ContactEditor editor(source, destinations, parent);
	ContactEditResult result;
	if (editor.exec() == QDialog::Accepted) {
		result.accepted = true;
		result.contact = editor.contact();
		result.destinationId = editor.destinationId();
		for (const ContactOption &option : destinations) {
			if (option.id == result.destinationId) {
				result.google = option.google;
				break;
			}
		}
	}
	return result;
}

bool ContactDialog::edit(Contact &contact, QWidget *parent)
{
	const ContactEditResult result = edit(contact,
		{ ContactOption{ QStringLiteral("local"), QStringLiteral("My Contacts"), false } },
		parent);
	if (!result.accepted) {
		return false;
	}
	contact = result.contact;
	return true;
}

} // namespace organizer
