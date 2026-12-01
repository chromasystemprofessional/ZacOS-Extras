/* With ZacOS's global menu bar (a separate process that only draws text
 * menus), the Tools palette must be the visible floating window. */

#include <QApplication>
#include <QMenu>
#include <QMenuBar>
#include <cstdio>

#include "palettes.h"
#include "zaccardwindow.h"

int main(int argc, char **argv) {
	qputenv("ZACOS9_GLOBAL_MENU", "1");
	QApplication app(argc, argv);
	ZacCardWindow *window = ZacCardWindow::createBlank(320, 200);
	if (!window) return 1;
	QApplication::processEvents();
	if (!ToolsPalette::instance()->isVisible()) {
		fprintf(stderr, "the Tools palette is not visible under the global menu\n");
		return 1;
	}
	QMenu *tools = nullptr;
	for (QAction *action : window->menuBar()->actions()) {
		if (action->text() == "Tools") tools = action->menu();
	}
	if (!tools) {
		fprintf(stderr, "no Tools menu\n");
		return 1;
	}
	QStringList labels;
	for (QAction *action : tools->actions()) labels << action->text();
	if (!labels.contains("Show Tools Palette") || !labels.contains("Hide Tools Palette")) {
		fprintf(stderr, "the Tools menu lacks the palette commands: %s\n",
			qPrintable(labels.join(", ")));
		return 1;
	}
	ToolsPalette::instance()->hide();
	printf("zaccard global menu: all tests passed\n");
	return 0;
}
