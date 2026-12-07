/*
 * The Google Calendar account window: OAuth client setup, browser sign-in,
 * calendar selection and sync.  It stays open while the sync runs and reports
 * Google's error text rather than failing silently.
 */
#pragma once

#include "googlecalendar.h"

#include <QDialog>

class QCheckBox;
class QGroupBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;

namespace organizer {

class GoogleAccountDialog : public QDialog {
public:
	explicit GoogleAccountDialog(GoogleCalendar *google, QWidget *parent = nullptr);

	void reject() override;

private:
	void fillFields();
	void setStatus(const QString &text);
	void setBusy(bool busy);
	void setBuiltInMode(bool builtIn);
	void signIn();
	void fetchCalendars();
	bool applySelection();
	void saveSelection();
	void syncNow();
	void removeAccount();
	void populateCalendars();

	GoogleCalendar *m_google = nullptr;
	QLineEdit *m_clientId = nullptr;
	QLineEdit *m_clientSecret = nullptr;
	QGroupBox *m_clientBox = nullptr;
	QLabel *m_helper = nullptr;
	QLabel *m_builtInLabel = nullptr;
	QLabel *m_firstTime = nullptr;
	QPushButton *m_advanced = nullptr;
	QPushButton *m_console = nullptr;
	QLabel *m_status = nullptr;
	QListWidget *m_calendars = nullptr;
	QCheckBox *m_autoSync = nullptr;
	QPushButton *m_signIn = nullptr;
	QPushButton *m_load = nullptr;
	QPushButton *m_save = nullptr;
	QPushButton *m_sync = nullptr;
	QPushButton *m_remove = nullptr;
	bool m_busy = false;
	bool m_usingBuiltIn = false;
};

} // namespace organizer
