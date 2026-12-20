/* Writing what the reader read: parts, text, scripts, pictures, styles
 * and fonts survive a write and parse; a new blank stack is readable. */

#include "macfile.h"
#include "stackbuilder.h"
#include "stackwriter.h"

#include <cstdio>
#include <memory>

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

static std::unique_ptr<Stack> parse(const Bytes &bytes, std::string &error) {
	auto data = std::make_shared<const Bytes>(bytes);
	return parseStack(data, error);
}

int main() {
	std::string error;
	auto original = parse(buildStack(), error);
	CHECK(original != nullptr);
	if (!original) {
		fprintf(stderr, "original: %s\n", error.c_str());
		return 1;
	}

	const Bytes written = writeStack(*original, error);
	CHECK(error.empty());
	CHECK(!written.empty());
	auto again = parse(written, error);
	CHECK(again != nullptr);
	if (!again) {
		FILE *dump = fopen("/tmp/opencode/written.stack", "wb");
		if (dump) {
			fwrite(written.data(), 1, written.size(), dump);
			fclose(dump);
		}
		fprintf(stderr, "written: %s\n", error.c_str());
		return 1;
	}
	CHECK(again->warnings.empty());
	CHECK(again->width == 512 && again->height == 342);
	CHECK(again->cards.size() == 2);
	CHECK(again->backgrounds.size() == 1);
	if (again->cards.size() != 2 || again->backgrounds.empty()) {
		return 1;
	}
	CHECK(again->cards[0].name == "One");
	CHECK(again->cards[0].script.find("Hello from ZacCard!") != std::string::npos);
	CHECK(again->cards[1].name.empty());
	CHECK(again->backgrounds[0].name == "Main");
	CHECK(again->backgrounds[0].parts.size() == 2);
	CHECK(again->backgrounds[0].parts[0].name == "Title");
	CHECK(again->backgrounds[0].parts[0].isButton == false);
	CHECK(again->backgrounds[0].parts[1].name == "Next");
	CHECK(again->backgrounds[0].parts[1].isButton == true);
	CHECK(again->backgrounds[0].parts[1].script.find("go next") != std::string::npos);
	CHECK(again->cards[0].parts.size() == 1);
	CHECK(again->cards[0].contents.size() == 1 && again->cards[0].contents[0].text == "First card");
	CHECK(again->cards[1].contents.size() == 2);
	CHECK(again->cards[1].contents[0].text == "Second");
	CHECK(again->cards[1].contents[1].text == "plain bold");
	CHECK(again->cards[1].contents[1].runs.size() == 2);
	CHECK(again->fonts[3] == "Geneva" && again->fonts[22] == "Courier");
	CHECK(again->styles.size() == 2);
	CHECK(again->styles[2].size == 18 && again->styles[2].fontId == 22);

	MaskedBitmap before, after;
	CHECK(original->bitmap(3000, before, error));
	CHECK(again->bitmap(3000, after, error));
	CHECK(before.width == after.width && before.height == after.height);
	CHECK(before.image == after.image && before.mask == after.mask);

	auto blank = newStack(320, 200);
	CHECK(blank != nullptr && blank->cards.size() == 1 && blank->backgrounds.size() == 1);
	CHECK(blank->width == 320 && blank->height == 200);
	Bytes blankBytes = writeStack(*blank, error);
	CHECK(error.empty());
	/* WOBA row compression keeps a blank 320 x 200 stack small instead of
	 * writing every row raw. */
	CHECK(blankBytes.size() < 6000);
	auto blankAgain = parse(blankBytes, error);
	CHECK(blankAgain != nullptr && blankAgain->cards.size() == 1);
	if (!blankAgain) {
		fprintf(stderr, "blank: %s\n", error.c_str());
		return 1;
	}
	CHECK(blankAgain->width == 320 && blankAgain->height == 200);
	CHECK(blankAgain->backgrounds[0].bitmapId == 3000);
	MaskedBitmap white;
	CHECK(blankAgain->bitmap(3000, white, error));
	bool allWhite = white.image.size() == 320 * 200 && white.mask.size() == 320 * 200;
	for (size_t i = 0; allWhite && i < white.image.size(); i++) {
		allWhite = white.image[i] == 0 && white.mask[i] == 1;
	}
	CHECK(allWhite);

	/* Paint one pixel, save, and find it again. */
	blank->bitmaps[3000].image[10 * 320 + 20] = 1;
	Bytes painted = writeStack(*blank, error);
	CHECK(error.empty());
	auto paintedAgain = parse(painted, error);
	CHECK(paintedAgain != nullptr);
	if (paintedAgain) {
		MaskedBitmap px;
		CHECK(paintedAgain->bitmap(3000, px, error));
		CHECK(px.width == 320 && px.height == 200);
		CHECK(px.image[10 * 320 + 20] == 1);
		CHECK(px.image[10 * 320 + 21] == 0);
	}

	/* Print settings and report templates (PRNT/PRFT) survive a write,
	 * including their item text, fonts, alignment, flags and names. */
	{
		original->printSettings.id = 0x4F00;
		original->printSettings.templateRefs = { { 0x4000, "Labels" }, { 0x4001, "Empty" } };
		ReportTemplate labels;
		labels.id = 0x4000;
		labels.name = "Labels";
		labels.unit = 2;
		labels.unknown = 0x97;
		labels.margins = Rect{ 52, 46, 28, 28 };
		labels.spacingHeight = 8;
		labels.spacingWidth = 9;
		labels.cellHeight = 74;
		labels.cellWidth = 460;
		labels.flags = 0x0100;
		labels.header = "Title";
		ReportItem item;
		item.rect = Rect{ 7, 5, 21, 142 };
		item.columns = 1;
		item.flags = 0x3c1f;
		item.textSize = 10;
		item.textHeight = 13;
		item.textStyle = 0x0100;
		item.textAlign = Align::Center;
		item.content = "field \"Title\"";
		item.font = "Geneva";
		labels.items.push_back(item);
		original->reportTemplates[0x4000] = labels;
		ReportTemplate empty;
		empty.id = 0x4001;
		empty.name = "Empty";
		empty.unit = 3;
		empty.margins = Rect{ 10, 20, 30, 40 };
		empty.cellHeight = 40;
		empty.cellWidth = 60;
		original->reportTemplates[0x4001] = empty;
		const Bytes printBytes = writeStack(*original, error);
		CHECK(error.empty());
		auto printed = parse(printBytes, error);
		CHECK(printed != nullptr);
		if (printed) {
			CHECK(printed->warnings.empty());
			CHECK(printed->printSettings.id != 0);
			CHECK(printed->printSettings.templateRefs.size() == 2);
			CHECK(printed->printSettings.templateRefs[0].second == "Labels");
			CHECK(printed->printSettings.templateRefs[1].second == "Empty");
			CHECK(printed->reportTemplates.size() == 2);
			const auto &out = printed->reportTemplates[0x4000];
			CHECK(out.name == "Labels" && out.unit == 2 && out.cellWidth == 460 && out.cellHeight == 74);
			CHECK(out.margins.left == 46 && out.margins.top == 52 && out.header == "Title");
			CHECK(out.items.size() == 1 && out.items[0].content == "field \"Title\"");
			CHECK(out.items[0].font == "Geneva" && out.items[0].textAlign == Align::Center);
			CHECK(out.items[0].flags == 0x3c1f && out.items[0].textStyle == 0x0100);
			CHECK(printed->reportTemplates[0x4001].name == "Empty");
		}
	}

	/* MacBinary and AppleSingle saves keep both forks and the type. */
	const Bytes dataFork = { 1, 2, 3, 4, 5 };
	const Bytes resourceFork = { 9, 8, 7 };
	MacFile unwrapped;
	for (const Bytes &container : { wrapMacBinary(dataFork, resourceFork, "Test"),
			wrapAppleSingle(dataFork, resourceFork) }) {
		CHECK(unwrapMacFile(container, unwrapped, error));
		CHECK(unwrapped.dataFork == dataFork && unwrapped.resourceFork == resourceFork);
		CHECK(unwrapped.type == fourCC("STAK") && unwrapped.creator == fourCC("WILD"));
	}

	if (failures) {
		fprintf(stderr, "%d failure(s)\n", failures);
		return 1;
	}
	printf("zaccard writer: all tests passed\n");
	return 0;
}
