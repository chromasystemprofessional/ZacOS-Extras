/*
 * Import a phone's exported calendar over a USB cable.  Android exposes the
 * phone's storage over MTP, not its calendar database, so the phone exports
 * the calendar as an .ics file first; this dialog finds it in Download,
 * Documents or Calendar and feeds it to PhoneCalendar.
 */
#pragma once

#include "phone.h"

#include <QDialog>
#include <QList>

class QLabel;
class QListWidget;
class QProcess;
class QPushButton;

namespace organizer {

class UsbPhoneDialog : public QDialog {
public:
	explicit UsbPhoneDialog(PhoneCalendar *phone, QWidget *parent = nullptr);

private:
	void scan();
	void mountPhone();
	void importSelected();
	void setBusy(bool busy);

	PhoneCalendar *m_phone = nullptr;
	QListWidget *m_list = nullptr;
	QLabel *m_status = nullptr;
	QPushButton *m_scan = nullptr;
	QPushButton *m_mount = nullptr;
	QPushButton *m_import = nullptr;
	QPushButton *m_close = nullptr;
	QList<UsbCalendarFile> m_files;
	QProcess *m_process = nullptr;
};

} // namespace organizer
