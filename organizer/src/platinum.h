/*
 * The small Platinum-facing pieces zacOrganizer draws itself: the four
 * module pictures, the application icon, the pixel font and a few colours.
 * No Claris artwork is used; these are drawn from rectangles in ZacOS's own
 * palette.
 */
#pragma once

#include <QColor>
#include <QDate>
#include <QFont>
#include <QIcon>
#include <QPalette>
#include <QString>

class QApplication;

namespace organizer {

enum class Module {
	Calendar,
	Contacts,
	Tasks,
	Notes,
};

QFont uiFont(int pixelSize, bool bold = false);
void applyZacosLook(QApplication &app);
QIcon applicationIcon();
QIcon moduleIcon(Module module);
QIcon arrowIcon(bool left);
QIcon phoneIcon();

QColor eventColor(const QPalette &palette, bool phone, bool google = false);
QColor eventTextColor(bool phone);

QString longDate(const QDate &date);
QString monthTitle(const QDate &date);
QString weekTitle(const QDate &date);
QString dayTitle(const QDate &date);
QString shortDayName(int dayOfWeek);

} // namespace organizer
