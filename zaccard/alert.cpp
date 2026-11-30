#include "alert.h"

#include <QApplication>
#include <QMessageBox>
#include <QPushButton>

bool Alert::ask(const QString &message, const QString &ok, const QString &cancel) {
	QApplication::beep();
	QMessageBox box(QMessageBox::Warning, " ", message, QMessageBox::NoButton);
	QPushButton *okButton = box.addButton(ok, QMessageBox::AcceptRole);
	QPushButton *cancelButton = cancel.isEmpty() ? nullptr
		: box.addButton(cancel, QMessageBox::RejectRole);
	box.setDefaultButton(okButton);
	if (cancelButton) {
		box.setEscapeButton(cancelButton);
	}
	box.exec();
	return box.clickedButton() == okButton;
}

Alert::Choice Alert::choose(const QString &message, const QString &ok, const QString &cancel,
		const QString &other) {
	QApplication::beep();
	QMessageBox box(QMessageBox::Warning, " ", message, QMessageBox::NoButton);
	QPushButton *otherButton = other.isEmpty() ? nullptr
		: box.addButton(other, QMessageBox::DestructiveRole);
	QPushButton *cancelButton = cancel.isEmpty() ? nullptr
		: box.addButton(cancel, QMessageBox::RejectRole);
	QPushButton *okButton = box.addButton(ok, QMessageBox::AcceptRole);
	box.setDefaultButton(okButton);
	if (cancelButton) {
		box.setEscapeButton(cancelButton);
	}
	box.exec();
	if (box.clickedButton() == okButton) {
		return Ok;
	}
	if (otherButton && box.clickedButton() == otherButton) {
		return Other;
	}
	return Cancel;
}
