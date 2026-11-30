#pragma once

#include <QString>

/*
 * ZacCard's alerts, with the desktop's Platinum Qt style. The main tree's
 * Alert draws with panelkit; an extra can't link that, so this one asks
 * QMessageBox for the same buttons and roles. Return chooses the default
 * button; Escape cancels.
 */
class Alert {
public:
	/* Shows the alert modally; true if the default button was chosen. */
	static bool ask(const QString &message, const QString &ok = "OK",
		const QString &cancel = "Cancel");

	/* With a third button: Ok (the default), Cancel or Other. */
	enum Choice { Cancel = 0, Ok = 1, Other = 2 };
	static Choice choose(const QString &message, const QString &ok, const QString &cancel,
		const QString &other);
};
