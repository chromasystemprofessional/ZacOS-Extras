/*
 * The Contacts module: a card-file list on the left and the selected card on
 * the right, with the same fields Claris Organizer's contact records used:
 * two addresses, four phones, email and notes.
 */
#pragma once

#include "model.h"

#include <QWidget>

#include <functional>

class QLineEdit;
class QLabel;
class QListWidget;
class QVBoxLayout;

namespace organizer {

class GoogleContacts;

class ContactsPage : public QWidget {
public:
	explicit ContactsPage(QList<Contact> *contacts, QList<Contact> *googleContacts,
		GoogleContacts *google, QWidget *parent = nullptr);

	void refresh();
	void newContact();
	void editSelected();
	void deleteSelected();

	std::function<void()> changed;

private:
	void rebuildList(const QString &selectedUid = QString());
	void showSelected();
	void showContact(const Contact &contact);
	void clearCard();
	Contact *contactByUid(const QString &uid);
	void setBusy(bool busy);
	void showError(const QString &title, const QString &message);

	QList<Contact> *m_contacts = nullptr;
	QList<Contact> *m_googleContacts = nullptr;
	GoogleContacts *m_google = nullptr;
	QLineEdit *m_search = nullptr;
	QListWidget *m_list = nullptr;
	QVBoxLayout *m_cardLayout = nullptr;
	QLabel *m_empty = nullptr;
	QString m_selectedUid;
	bool m_rebuilding = false;
	bool m_busy = false;
};

} // namespace organizer
