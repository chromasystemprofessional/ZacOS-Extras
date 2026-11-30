/* A stack window, offscreen: opening a stack file, clicking a button whose
 * script goes to the next card, the Message Box, arrow keys and Back. */

#include "cardview.h"
#include "palettes.h"
#include "stackbuilder.h"
#include "zaccardwindow.h"

#include <QApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QTemporaryDir>
#include <cstdio>

using namespace zaccard;
using namespace zaccard::test;

static int failures = 0;
#define CHECK(cond) \
	do { \
		if (!(cond)) { \
			fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond); \
			failures++; \
		} \
	} while (0)

static void click(QWidget *w, QPoint p) {
	QMouseEvent press(QEvent::MouseButtonPress, p, w->mapToGlobal(p), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
	QApplication::sendEvent(w, &press);
	QMouseEvent release(QEvent::MouseButtonRelease, p, w->mapToGlobal(p), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
	QApplication::sendEvent(w, &release);
}

static void key(QWidget *w, int k) {
	QKeyEvent press(QEvent::KeyPress, k, Qt::NoModifier);
	QApplication::sendEvent(w, &press);
}

int main(int argc, char **argv) {
	QApplication app(argc, argv);
	QTemporaryDir dir;
	const QString path = dir.path() + "/Navigation";
	const Bytes bytes = buildStack();
	QFile f(path);
	CHECK(f.open(QIODevice::WriteOnly));
	f.write(reinterpret_cast<const char *>(bytes.data()), qint64(bytes.size()));
	f.close();

	ZacCardWindow *w = ZacCardWindow::open(path);
	CHECK(w != nullptr);
	if (!w) return 1;
	CHECK(w->windowTitle() == "Navigation");
	CHECK(w->currentCard() == 0);
	auto *view = static_cast<CardView *>(w->centralWidget());
	CHECK(view->size() == QSize(512, 342));

	/* the background button "Next" runs "go next" through HyperTalk */
	bool background = false;
	const Part *part = view->partAt(QPoint(440, 310), background);
	CHECK(part && part->name == "Next" && background);
	click(view, QPoint(440, 310));
	CHECK(w->currentCard() == 1);

	/* the Message Box runs a line against the current card */
	w->runMessageBox("go to card \"One\"");
	CHECK(w->currentCard() == 0);
	w->runMessageBox("put the number of cards into msg");
	CHECK(MessageBox::instance()->text() == "2");
	w->runMessageBox("put \"Hi\" into field 1");
	CHECK(w->text(w->partRef(w->background().parts[0], true)) == "Hi");

	/* arrow keys page through the stack (and wrap); Back returns */
	key(view, Qt::Key_Right);
	CHECK(w->currentCard() == 1);
	key(view, Qt::Key_Right);
	CHECK(w->currentCard() == 0);
	w->goBack();
	CHECK(w->currentCard() == 1);

	/* the Button tool selects instead of clicking */
	w->goToCard(0);
	ZacCardWindow::setTool(Tool::Button);
	click(view, QPoint(60, 210));
	CHECK(w->renderState().selectedPart == 1);
	CHECK(w->currentCard() == 0);
	ZacCardWindow::setTool(Tool::Browse);

	/* the file on disk is untouched */
	QFile again(path);
	CHECK(again.open(QIODevice::ReadOnly));
	const QByteArray now = again.readAll();
	CHECK(now == QByteArray(reinterpret_cast<const char *>(bytes.data()), qsizetype(bytes.size())));

	w->close();
	QApplication::processEvents();
	if (failures) {
		fprintf(stderr, "%d failure(s)\n", failures);
		return 1;
	}
	printf("zaccard window: all tests passed\n");
	return 0;
}
