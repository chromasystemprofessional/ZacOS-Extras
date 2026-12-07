/*
 * The Notes module: a list of notes and a title/body editor.  Edits are saved
 * after a short pause and whenever another note or module is chosen.
 */
#pragma once

#include "model.h"

#include <QWidget>

#include <functional>

class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QTimer;

namespace organizer {

class NotesPage : public QWidget {
public:
	explicit NotesPage(QList<Note> *notes, QWidget *parent = nullptr);

	void refresh();
	void newNote();
	void deleteSelected();
	void flush();

	std::function<void()> changed;

private:
	void rebuildList(const QString &selectUid = QString());
	void loadNote(const QString &uid);
	void saveCurrent();
	void setEditorEnabled(bool enabled);
	Note *noteByUid(const QString &uid);
	void updateListTitle();

	QList<Note> *m_notes = nullptr;
	QLineEdit *m_search = nullptr;
	QListWidget *m_list = nullptr;
	QLineEdit *m_title = nullptr;
	QPlainTextEdit *m_body = nullptr;
	QTimer *m_saveTimer = nullptr;
	QString m_currentUid;
	bool m_loading = false;
	bool m_dirty = false;
};

} // namespace organizer
