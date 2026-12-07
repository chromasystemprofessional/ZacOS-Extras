#include "notes_page.h"

#include "platinum.h"

#include <QApplication>
#include <QDateTime>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

namespace organizer {
namespace {

QString noteTitle(const Note &note)
{
	const QString title = note.title.trimmed();
	if (title.isEmpty()) {
		return QStringLiteral("New Note");
	}
	return title;
}

} // namespace

NotesPage::NotesPage(QList<Note> *notes, QWidget *parent)
	: QWidget(parent)
	, m_notes(notes)
{
	auto *layout = new QHBoxLayout(this);
	layout->setContentsMargins(8, 6, 8, 6);
	layout->setSpacing(6);

	auto *left = new QWidget(this);
	auto *leftLayout = new QVBoxLayout(left);
	leftLayout->setContentsMargins(0, 0, 0, 0);
	leftLayout->setSpacing(5);
	auto *bar = new QHBoxLayout;
	auto *newButton = new QToolButton(left);
	newButton->setText(QStringLiteral("New Note"));
	bar->addWidget(newButton);
	auto *deleteButton = new QToolButton(left);
	deleteButton->setText(QStringLiteral("Delete"));
	bar->addWidget(deleteButton);
	leftLayout->addLayout(bar);
	m_search = new QLineEdit(left);
	m_search->setPlaceholderText(QStringLiteral("Search notes"));
	m_search->setClearButtonEnabled(true);
	leftLayout->addWidget(m_search);
	m_list = new QListWidget(left);
	m_list->setMinimumWidth(210);
	m_list->setMaximumWidth(300);
	m_list->setAlternatingRowColors(true);
	leftLayout->addWidget(m_list, 1);
	layout->addWidget(left);

	auto *right = new QWidget(this);
	auto *rightLayout = new QVBoxLayout(right);
	rightLayout->setContentsMargins(0, 0, 0, 0);
	rightLayout->setSpacing(4);
	m_title = new QLineEdit(right);
	m_title->setFont(uiFont(14, true));
	m_title->setPlaceholderText(QStringLiteral("Note title"));
	rightLayout->addWidget(m_title);
	m_body = new QPlainTextEdit(right);
	m_body->setFont(uiFont(12));
	m_body->setTabChangesFocus(false);
	rightLayout->addWidget(m_body, 1);
	layout->addWidget(right, 1);

	m_saveTimer = new QTimer(this);
	m_saveTimer->setSingleShot(true);
	m_saveTimer->setInterval(700);
	QObject::connect(m_saveTimer, &QTimer::timeout, this, [this] { saveCurrent(); });

	QObject::connect(newButton, &QToolButton::clicked, this, [this] { newNote(); });
	QObject::connect(deleteButton, &QToolButton::clicked, this, [this] { deleteSelected(); });
	QObject::connect(m_search, &QLineEdit::textChanged, this,
		[this] { rebuildList(m_currentUid); });
	QObject::connect(m_list, &QListWidget::currentItemChanged, this,
		[this](QListWidgetItem *current, QListWidgetItem *) {
			if (m_loading) {
				return;
			}
			saveCurrent();
			loadNote(current ? current->data(Qt::UserRole).toString() : QString());
		});
	QObject::connect(m_title, &QLineEdit::textChanged, this, [this] {
		if (m_loading) {
			return;
		}
		m_dirty = true;
		updateListTitle();
		m_saveTimer->start();
	});
	QObject::connect(m_body, &QPlainTextEdit::textChanged, this, [this] {
		if (m_loading) {
			return;
		}
		m_dirty = true;
		m_saveTimer->start();
	});

	setEditorEnabled(false);
	refresh();
}

void NotesPage::refresh()
{
	flush();
	rebuildList(m_currentUid);
}

void NotesPage::rebuildList(const QString &selectUid)
{
	saveCurrent();
	m_loading = true;
	const QSignalBlocker blocker(m_list);
	m_list->clear();
	const QString filter = m_search->text().trimmed();
	QList<const Note *> shown;
	for (const Note &note : *m_notes) {
		if (!filter.isEmpty()
				&& !note.title.contains(filter, Qt::CaseInsensitive)
				&& !note.body.contains(filter, Qt::CaseInsensitive)) {
			continue;
		}
		shown.append(&note);
	}
	std::sort(shown.begin(), shown.end(), [](const Note *a, const Note *b) {
		if (a->modified != b->modified) {
			return a->modified > b->modified;
		}
		return noteTitle(*a).localeAwareCompare(noteTitle(*b)) < 0;
	});
	int selectRow = -1;
	for (const Note *note : shown) {
		auto *item = new QListWidgetItem(noteTitle(*note));
		item->setData(Qt::UserRole, note->uid);
		item->setToolTip(note->body.left(200));
		m_list->addItem(item);
		if (note->uid == selectUid) {
			selectRow = m_list->count() - 1;
		}
	}
	if (selectRow >= 0) {
		m_list->setCurrentRow(selectRow);
	} else if (m_list->count() > 0) {
		m_list->setCurrentRow(0);
	}
	m_loading = false;
	if (m_list->currentItem()) {
		loadNote(m_list->currentItem()->data(Qt::UserRole).toString());
	} else {
		loadNote(QString());
	}
}

void NotesPage::loadNote(const QString &uid)
{
	Note *note = noteByUid(uid);
	m_loading = true;
	m_currentUid = note ? uid : QString();
	if (note) {
		m_title->setText(note->title);
		m_body->setPlainText(note->body);
		setEditorEnabled(true);
	} else {
		m_title->clear();
		m_body->clear();
		setEditorEnabled(false);
	}
	m_dirty = false;
	m_loading = false;
	if (note && isVisible()) {
		m_body->setFocus();
	}
}

void NotesPage::saveCurrent()
{
	if (m_saveTimer->isActive()) {
		m_saveTimer->stop();
	}
	if (m_loading || m_currentUid.isEmpty() || !m_dirty) {
		return;
	}
	Note *note = noteByUid(m_currentUid);
	if (!note) {
		return;
	}
	const QString title = m_title->text().trimmed();
	const QString body = m_body->toPlainText();
	if (note->title == title && note->body == body) {
		m_dirty = false;
		return;
	}
	note->title = title.isEmpty() ? QStringLiteral("New Note") : title;
	note->body = body;
	note->modified = QDateTime::currentDateTime();
	m_dirty = false;
	updateListTitle();
	if (changed) {
		changed();
	}
}

void NotesPage::flush()
{
	if (m_saveTimer->isActive()) {
		m_saveTimer->stop();
	}
	saveCurrent();
}

void NotesPage::newNote()
{
	flush();
	Note note;
	note.title = QStringLiteral("New Note");
	note.created = QDateTime::currentDateTime();
	note.modified = note.created;
	note.uid = newUid();
	m_notes->append(note);
	if (changed) {
		changed();
	}
	m_currentUid = note.uid;
	rebuildList(note.uid);
	loadNote(note.uid);
	m_title->setFocus();
	m_title->selectAll();
}

void NotesPage::deleteSelected()
{
	if (m_currentUid.isEmpty()) {
		return;
	}
	Note *note = noteByUid(m_currentUid);
	if (!note) {
		return;
	}
	if (QMessageBox::question(this, QStringLiteral("Delete Note"),
			QStringLiteral("Delete “%1”?").arg(noteTitle(*note)),
			QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) {
		return;
	}
	for (int i = 0; i < m_notes->size(); i++) {
		if (m_notes->at(i).uid == m_currentUid) {
			m_notes->removeAt(i);
			break;
		}
	}
	m_currentUid.clear();
	m_dirty = false;
	if (changed) {
		changed();
	}
	rebuildList();
}

Note *NotesPage::noteByUid(const QString &uid)
{
	for (Note &note : *m_notes) {
		if (note.uid == uid) {
			return &note;
		}
	}
	return nullptr;
}

void NotesPage::updateListTitle()
{
	if (m_currentUid.isEmpty()) {
		return;
	}
	const QString title = m_title->text().trimmed().isEmpty()
		? QStringLiteral("New Note") : m_title->text().trimmed();
	for (int row = 0; row < m_list->count(); row++) {
		QListWidgetItem *item = m_list->item(row);
		if (item && item->data(Qt::UserRole).toString() == m_currentUid) {
			item->setText(title);
			item->setToolTip(m_body->toPlainText().left(200));
			break;
		}
	}
}

void NotesPage::setEditorEnabled(bool enabled)
{
	m_title->setEnabled(enabled);
	m_body->setEnabled(enabled);
}

} // namespace organizer
