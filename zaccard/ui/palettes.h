#pragma once

/* HyperCard's floating windows: the Message Box, the tools palette, and
 * the read-only Info dialogs. One Message Box and one palette serve every
 * stack window, as in HyperCard. */

#include <QDialog>
#include <QString>
#include <QWidget>
#include <utility>
#include <vector>

class QLineEdit;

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

class ToolsPalette : public QWidget {
public:
	static ToolsPalette *instance();
	QSize sizeHint() const override;

protected:
	void paintEvent(QPaintEvent *) override;
	void mousePressEvent(QMouseEvent *) override;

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
