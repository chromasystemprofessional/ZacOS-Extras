/* The card renderer: layer order, pictures, part frames, hilite, and
 * strict black-and-white output. With ZACCARD_SAMPLE_STACKS set to a folder
 * of real stacks, each is also drawn, and "NAME.stack" is compared with
 * "NAME 1.gif" (a capture of its first card) where one exists. */

#include "cardrenderer.h"
#include "macfile.h"
#include "stackbuilder.h"

#include <QDir>
#include <QGuiApplication>
#include <QImage>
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

static bool black(const QImage &img, int x, int y) {
	return (img.pixel(x, y) & 0xFFFFFF) == 0;
}

static bool monochrome(const QImage &img) {
	for (int y = 0; y < img.height(); y++) {
		for (int x = 0; x < img.width(); x++) {
			const QRgb p = img.pixel(x, y) & 0xFFFFFF;
			if (p != 0 && p != 0xFFFFFF) return false;
		}
	}
	return true;
}

static void testSynthetic() {
	std::string error;
	auto stack = parseStack(std::make_shared<const Bytes>(buildStack()), error);
	CHECK(stack != nullptr);
	if (!stack) return;
	CardRenderer renderer(*stack);
	RenderState state;
	const QImage one = renderer.render(0, state);
	CHECK(one.size() == QSize(512, 342));
	CHECK(monochrome(one));
	/* the card picture: row 10 black from x 32 to 63 */
	CHECK(black(one, 32, 10) && black(one, 63, 10) && !black(one, 31, 10) && !black(one, 64, 10));
	CHECK(!black(one, 40, 15));
	/* the background field (rectangle style): its frame */
	CHECK(black(one, 20, 50) && black(one, 150, 50) && black(one, 299, 75) && !black(one, 150, 52));
	/* the card's round-rect button: a black top edge, white inside the corner radius */
	CHECK(black(one, 70, 200) && !black(one, 20, 200));
	CHECK(!black(one, 25, 210));
	CHECK(renderer.pictureErrors().empty());

	/* clicking an autoHilite button inverts it */
	state.pressedPart = 2;
	state.pressedOnBackground = true;
	const QImage pressed = renderer.render(0, state);
	CHECK(!black(one, 405, 310) && black(pressed, 405, 310));
	state = RenderState();

	/* card 2 hides its picture and has a scrolling field with a scroll bar */
	const QImage two = renderer.render(1, state);
	CHECK(!black(two, 40, 10));
	const QRect bar = CardRenderer::scrollBarRect(stack->cards[1].parts[0]);
	CHECK(bar.right() == 299 && bar.width() == 17);
	CHECK(black(two, bar.left(), 150) && black(two, bar.right(), 150));
	CHECK(monochrome(two));

	/* the Button tool outlines card buttons */
	state.tool = Tool::Button;
	state.selectedPart = 1;
	const QImage tool = renderer.render(0, state);
	CHECK(black(tool, 20, 210));
	CHECK(monochrome(tool));

	/* out-of-range cards are blank, not a crash */
	CHECK(renderer.render(99, RenderState()).size() == QSize(512, 342));

	/* An XCMD colour overlay replaces white card areas with its colours but
	 * the card's black ink stays on top. */
	state = RenderState();
	QImage layer(512, 342, QImage::Format_RGB32);
	layer.fill(qRgb(255, 255, 255));
	layer.setPixel(40, 10, qRgb(255, 0, 0));
	layer.setPixel(500, 330, qRgb(0, 200, 0));
	CHECK(!black(one, 500, 330));
	state.externalOverlay = layer;
	const QImage overlaid = renderer.render(0, state);
	CHECK(black(overlaid, 40, 10));
	CHECK(overlaid.pixel(500, 330) == qRgb(0, 200, 0));
}

static void testBuiltinIcon() {
	std::string error;
	auto stack = parseStack(std::make_shared<const Bytes>(buildStack()), error);
	CHECK(stack != nullptr);
	if (!stack) return;
	Part *button = nullptr;
	for (Part &part : stack->cards[0].parts) {
		if (part.isButton) { button = &part; break; }
	}
	if (!button) {
		for (Part &part : stack->backgrounds[0].parts) {
			if (part.isButton) { button = &part; break; }
		}
	}
	CHECK(button != nullptr);
	if (!button) return;
	/* 6560 is HyperCard's HyperCard Tour icon; it lived in HyperCard's
	 * application resources, not in the stack. */
	button->iconId = 6560;
	CardRenderer renderer(*stack);
	renderer.render(0, RenderState());
	CHECK(renderer.missingIcons().empty());
}

static void testSamples() {
	const QByteArray dir = qgetenv("ZACCARD_SAMPLE_STACKS");
	if (dir.isEmpty()) {
		printf("ZACCARD_SAMPLE_STACKS not set: real stacks not tested\n");
		return;
	}
	const QStringList stacks = QDir(QString::fromLocal8Bit(dir)).entryList({ "*.stack" }, QDir::Files);
	CHECK(!stacks.isEmpty());
	for (const QString &name : stacks) {
		const QString path = QString::fromLocal8Bit(dir) + "/" + name;
		MacFile info;
		std::string error;
		auto stack = openStackFile(QFile::encodeName(path).toStdString(), info, error);
		if (!stack) {
			printf("%s: not opened: %s\n", qPrintable(name), error.c_str());
			/* HyperCard 2.4's "Stack Templates" has a damaged master
			 * block size; a linear scan must not hide it. */
			if (name == "TestStrangeFlags.stack") {
				CHECK(false);
			}
			continue;
		}
		CardRenderer renderer(*stack);
		for (size_t i = 0; i < stack->cards.size(); i++) {
			const QImage img = renderer.render(int(i), RenderState());
			CHECK(monochrome(img));
		}
		if (name == "Home.stack") {
			/* Home's buttons use HyperCard's application icons. */
			CHECK(renderer.missingIcons().empty());
		}
		const QString gif = path.left(path.size() - 6) + " 1.gif";
		const QImage reference(gif);
		if (reference.isNull()) {
			printf("%s: %zu cards drawn\n", qPrintable(name), stack->cards.size());
			continue;
		}
		const QImage ours = renderer.render(0, RenderState());
		long differ = 0;
		for (int y = 0; y < std::min(ours.height(), reference.height()); y++) {
			for (int x = 0; x < std::min(ours.width(), reference.width()); x++) {
				if (black(ours, x, y) != black(reference, x, y)) differ++;
			}
		}
		printf("%s: %zu cards drawn; card 1 differs from the reference in %ld of %d pixels\n",
			qPrintable(name), stack->cards.size(), differ, ours.width() * ours.height());
		if (name == "TestBitmap.stack") {
			CHECK(differ == 0); /* pictures alone: must match exactly */
		}
	}
}

int main(int argc, char **argv) {
	QGuiApplication app(argc, argv);
	testSynthetic();
	testBuiltinIcon();
	testSamples();
	if (failures) {
		fprintf(stderr, "%d failure(s)\n", failures);
		return 1;
	}
	printf("zaccard render: all tests passed\n");
	return 0;
}
