/*
 * vCard 3.0 contacts for zacOrganizer.  The reader also accepts the 2.1
 * spellings (TEL;HOME;VOICE and quoted-printable text) that older exports
 * and phones use.
 */
#pragma once

#include "model.h"

namespace organizer {

QList<Contact> parseContacts(const QByteArray &data, QString *error = nullptr);
QByteArray writeContacts(const QList<Contact> &contacts);

} // namespace organizer
