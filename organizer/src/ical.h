/*
 * A small iCalendar reader and writer, enough for the appointments and tasks
 * zacOrganizer keeps and for the .ics files a phone exports.
 *
 * It understands VEVENT, VTODO, all-day values, TZID, UTC values, EXDATE and
 * the common RRULE forms (daily, weekly, monthly and yearly, with INTERVAL,
 * COUNT, UNTIL, BYDAY, BYMONTHDAY and BYMONTH).  Unknown properties are
 * ignored and preserved only as far as their known meaning goes.
 */
#pragma once

#include "model.h"

namespace organizer {

QList<Event> parseCalendar(const QByteArray &data, QString *error = nullptr);
QByteArray writeCalendar(const QList<Event> &events, const QString &prodId = QString());

QList<Task> parseTasks(const QByteArray &data, QString *error = nullptr);
QByteArray writeTasks(const QList<Task> &tasks);

/* The event's start times that fall in the range, expanded from its RRULE.
 * The range is inclusive of both dates. */
QList<QDateTime> eventStartsInRange(const Event &event, const QDate &from, const QDate &to);

/* Every occurrence overlapping [from, to], sorted by start; eventIndex points
 * into the list the caller passed in. */
QList<Occurrence> occurrencesInRange(const QList<Event> &events, const QDate &from, const QDate &to);

bool eventTouchesDate(const Event &event, const QDate &date);

} // namespace organizer
