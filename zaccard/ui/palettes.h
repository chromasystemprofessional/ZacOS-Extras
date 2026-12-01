#pragma once

/* HyperCard's floating windows: the Message Box, the tools palette, and
 * the read-only Info dialogs. One Message Box and one palette serve every
 * stack window, as in HyperCard. */

#include <QDialog>
#include <QString>
#include <QWidget>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

class QLineEdit;

namespace zaccard {
struct Part;
}

class MessageBox : public QWidget {
public:
	static MessageBox *instance();
	QString text() const;
	void setText(const QString &text);
	void toggle();

protected:
	void keyPressEvent(QKeyEvent *event) override;

private:
	MessageBox();
	QLineEdit *m_edit;
};

/* HyperCard's 3 × 6 tool grid. The menu's copy has a tear-off strip at the
 * top; clicking it calls detachRequested with the global position to put a
 * floating palette there. */
class ToolGrid : public QWidget {
public:
	explicit ToolGrid(bool detachable = false, QWidget *parent = nullptr);
	QSize sizeHint() const override;
	std::function<void(QPoint)> detachRequested;

protected:
	void paintEvent(QPaintEvent *) override;
	void mousePressEvent(QMouseEvent *) override;
	void mouseMoveEvent(QMouseEvent *) override;
	void leaveEvent(QEvent *) override;

private:
	int handleHeight() const { return m_detachable ? 9 : 0; }
	int cellAt(QPoint pos) const;

	bool m_detachable;
	int m_hover = -1;
};

class ToolsPalette : public ToolGrid {
public:
	static ToolsPalette *instance();

private:
	ToolsPalette();
};

/* A Get Info box: properties as label/value rows, and the script, read-only. */
class InfoDialog : public QDialog {
public:
	InfoDialog(QWidget *parent, const QString &title,
		const std::vector<std::pair<QString, QString>> &rows, const QString &script,
		const QStringList &notes = {});
};

/* Edit a button or field: name, style, rectangle, flags, script and (for a
 * field) its text. Changes are written to `part` and `text` only when the
 * dialog is accepted. */
bool editPartDialog(QWidget *parent, const QString &title, zaccard::Part &part, QString &text,
	const std::function<std::string(const QString &)> &check = {});

/* Edit a card's, background's or stack's name and script; `facts` is a
 * read-only summary shown above them. `check` returns a compile error, or
 * empty, for the Check Script button. */
bool editInfoDialog(QWidget *parent, const QString &title, const QString &facts,
	QString &name, QString &script, bool showName = true,
	const std::function<std::string(const QString &)> &check = {});

/* Edit a part's text font, size, style bits and alignment. */
bool editTextStyleDialog(QWidget *parent, const QString &title, zaccard::Part &part,
	const std::map<int, std::string> &fonts);
