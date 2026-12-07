/*
 * zacOrganizer's window: the four-module bar, the in-window menus, the
 * status line that reports the phone import, and the saving that ties the
 * modules to their files.
 */
#pragma once

#include "model.h"
#include "googlecalendar.h"
#include "googlecontacts.h"
#include "phone.h"
#include "store.h"

#include <QMainWindow>

#include <functional>

class QAction;
class QActionGroup;
class QButtonGroup;
class QLabel;
class QStackedWidget;
class QTimer;

namespace organizer {

struct CalendarOption;
class CalendarPage;
class ContactsPage;
class NotesPage;
class TasksPage;

class MainWindow : public QMainWindow {
public:
	explicit MainWindow(QWidget *parent = nullptr);
	~MainWindow() override;

protected:
	void closeEvent(QCloseEvent *event) override;

private:
	void buildMenus();
	void buildModuleBar();
	void buildPages();
	void loadSettings();
	void saveSettings();
	void setModule(int module);
	void setCalendarMode(int mode);
	void refreshAll();
	void refreshCalendar();
	void refreshPhoneStatus();
	void refreshGoogleStatus();
	void phoneChanged();
	void googleAccount();
	void syncGoogle(bool quiet = false);
	void syncGoogleContacts(bool quiet = false);
	void saveCalendar();
	void saveTasks();
	void saveContacts();
	void saveNotes();
	void newEvent(const QDateTime &when, bool allDay);
	void editEvent(const Event &event);
	void editGoogleEvent(const Event &event);
	void createGoogleEvent(const Event &event, const QString &calendarId);
	QList<CalendarOption> calendarOptions(const QString &extraGoogleId = QString()) const;
	QList<Event> allEvents() const;
	void newTask(const QDate &due);
	void newContact();
	void newNote();
	void importCalendar();
	void importFromUsbPhone();
	void exportCalendar();
	void syncPhone();
	void showPhoneInfo();
	void openShareFolder();
	void showAbout();
	void showLoadWarnings();
	void maybeShowPhoneAlert();
	QString phoneInfoText() const;
	bool phoneExtraInstalled() const;

	Store m_store;
	PhoneCalendar m_phone;
	GoogleCalendar m_google;
	GoogleContacts m_googleContacts;
	QStackedWidget *m_pages = nullptr;
	CalendarPage *m_calendar = nullptr;
	ContactsPage *m_contacts = nullptr;
	TasksPage *m_tasks = nullptr;
	NotesPage *m_notes = nullptr;
	QButtonGroup *m_moduleButtons = nullptr;
	QActionGroup *m_moduleActions = nullptr;
	QActionGroup *m_viewActions = nullptr;
	QLabel *m_phoneStatus = nullptr;
	QLabel *m_googleStatus = nullptr;
	QTimer *m_googleTimer = nullptr;
	int m_module = 0;
	bool m_googleSyncing = false;
	bool m_googleContactsSyncing = false;
};

} // namespace organizer
