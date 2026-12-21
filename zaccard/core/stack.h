#pragma once

/*
 * A HyperCard stack, read from its data fork. The layout follows the
 * reverse-engineered description in HyperCardPreview's StackFormat.md
 * (Pierre Lorenzi, Rebecca Bettencourt, Tyler Vano, Uli Kusterer); this is
 * an independent implementation of it. All text stays in MacRoman, as
 * HyperCard kept it, so style-run and chunk offsets index it directly.
 */

#include "bytes.h"
#include "resources.h"

#include <array>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace zaccard {

struct Rect {
	int top = 0, left = 0, bottom = 0, right = 0;
	int width() const { return right - left; }
	int height() const { return bottom - top; }
	bool isEmpty() const { return right <= left || bottom <= top; }
	bool contains(int x, int y) const { return x >= left && x < right && y >= top && y < bottom; }
	bool operator==(const Rect &o) const {
		return top == o.top && left == o.left && bottom == o.bottom && right == o.right;
	}
};

/* Part styles, in the order HyperCard numbers them. */
enum class PartStyle {
	Transparent = 0, Opaque, Rectangle, RoundRect, Shadow, CheckBox, Radio,
	Scrolling, Standard, Default, Oval, Popup,
};
const char *partStyleName(PartStyle style, bool button);

/* Text style bits, as a part stores them. */
enum TextStyleBits : uint8_t {
	StyleBold = 1, StyleItalic = 2, StyleUnderline = 4, StyleOutline = 8,
	StyleShadow = 16, StyleCondense = 32, StyleExtend = 64, StyleGroup = 128,
};

enum class Align { Left, Center, Right };

struct Part {
	bool isButton = false;
	int id = 0;
	Rect rect;
	PartStyle style = PartStyle::Transparent;
	bool visible = true;
	/* Buttons */
	bool enabled = true;
	bool showName = false;
	bool hilite = false;
	bool autoHilite = false;
	bool sharedHilite = true;
	int family = 0;
	/* HyperCard turned autoHilite on when a family was assigned and put
	 * the old setting back when family returned to 0 (not saved). */
	bool savedAutoHilite = false;
	bool hasSavedAutoHilite = false;
	int iconId = 0;
	int titleWidth = 0;
	int selectedLine = 0; /* pop-up buttons */
	/* Fields */
	bool lockText = false;
	bool dontWrap = false;
	bool dontSearch = false;
	bool sharedText = false;
	bool fixedLineHeight = true;
	bool autoTab = false;
	bool autoSelect = false;
	bool showLines = false;
	bool wideMargins = false;
	bool multipleLines = false;
	/* Text */
	Align textAlign = Align::Left;
	int fontId = 0;
	int textSize = 12;
	uint8_t textStyle = 0;
	int lineHeight = 16;
	std::string name;
	std::string script;
};

struct StyleRun {
	int offset = 0;
	int styleId = 0;
	bool operator==(const StyleRun &o) const { return offset == o.offset && styleId == o.styleId; }
};

/* The text of a part, stored in a card or a background. */
struct PartContent {
	bool cardPart = false; /* a card part's text, or a background part's */
	int partId = 0;
	std::string text;
	std::vector<StyleRun> runs;
};

/* A decoration from the style table; -1 fields inherit from the field. */
struct TextStyle {
	int fontId = -1;
	int style = -1; /* TextStyleBits, or -1 */
	int size = -1;
};

struct Layer {
	int id = 0;
	int bitmapId = 0;
	bool cantDelete = false;
	bool showPict = true;
	bool dontSearch = false;
	int nextPartId = 0;
	std::string name;
	std::string script;
	std::vector<Part> parts;
	std::vector<PartContent> contents;

	const Part *part(int partId) const;
	/* The text stored here for a card part (cardPart) or background part. */
	const PartContent *content(bool cardPart, int partId) const;
	PartContent *content(bool cardPart, int partId);
};

struct Background : Layer {
	int cardCount = 0;
};

struct Card : Layer {
	int backgroundId = 0;
	bool marked = false;
};

/* A card or background picture: black where `image` is set, white where
 * only `mask` is, transparent elsewhere. Both are card-sized. */
struct MaskedBitmap {
	int width = 0, height = 0;
	std::vector<uint8_t> image, mask;
};

/* One entry in AddColor's HCcd/HCbg database.  The resource is a sequence
 * of these, back-to-front; the high bit of `type` is the hidden flag. */
struct ColorRGB {
	uint16_t red = 0, green = 0, blue = 0;
};

struct ColorObject {
	enum class Type : uint8_t { Button = 1, Field = 2, Rectangle = 3, Picture = 4 };
	Type type = Type::Rectangle;
	bool hidden = false;
	int id = 0;          /* button or field ID */
	Rect rect;           /* rectangle, picture */
	int bevel = 0;
	ColorRGB color;
	bool transparent = false;
	std::string picture; /* PICT resource or file name */
	/* Runtime preference for a temporary color file preview; the database
	 * itself decides resource-vs-file by looking for the resource. */
	bool pictureFile = false;
};

struct ReportItem {
	Rect rect;
	int columns = 1;
	uint16_t flags = 0;
	int textSize = 0;
	int textHeight = 0;
	uint16_t textStyle = 0; /* PRFT bit layout, high byte holds TextStyleBits */
	Align textAlign = Align::Left;
	std::string content;
	std::string font;
};

struct ReportTemplate {
	int id = 0;
	std::string name;
	int unit = 0;
	int unknown = 0;
	Rect margins;
	int spacingHeight = 0, spacingWidth = 0;
	int cellHeight = 0, cellWidth = 0;
	uint16_t flags = 0;
	std::string header;
	std::vector<ReportItem> items;
};

struct PrintSettings {
	int id = 0;
	int pageSetupId = 0;
	/* Report template IDs and their names, in menu order. */
	std::vector<std::pair<int, std::string>> templateRefs;
};

struct Stack {
	int formatVersion = 0;  /* 8: HyperCard 1.x, 10: 2.x */
	bool isV2() const { return formatVersion >= 9; }
	uint32_t createdVersion = 0, compactedVersion = 0;
	uint32_t modifiedSinceCompactVersion = 0, modifiedVersion = 0;
	int width = 512, height = 342;
	int userLevel = 5;
	bool cantPeek = false, cantAbort = false, privateAccess = false;
	bool cantDelete = false, cantModify = false;
	bool hasPassword = false;
	/* HyperCard password hash stored at 0x44, and the first password hash
	 * used to encrypt/decrypt a Private Access stack header. */
	uint32_t passwordHash = 0;
	uint32_t privateAccessKey = 0;
	std::array<std::array<uint8_t, 8>, 40> patterns{};
	std::string script;
	std::string tailString;
	size_t fileSize = 0;
	int freeBlockCount = 0;
	size_t freeSize = 0;

	std::vector<Card> cards;             /* in stack order */
	std::vector<Background> backgrounds; /* in stack order (the first-background chain) */
	std::map<int, std::string> fonts;    /* font ID → name */
	std::map<int, TextStyle> styles;     /* style ID → decoration */
	ResourceFork resources;
	/* AddColor database, keyed by card and background ID. */
	std::map<int, std::vector<ColorObject>> colorCards;
	std::map<int, std::vector<ColorObject>> colorBackgrounds;
	/* Replace the HCcd/HCbg resources from the maps above. */
	void syncColorResources();
	/* Print settings (PRNT), report templates (PRFT), and preserved page
	 * setup blocks (PRST). */
	PrintSettings printSettings;
	std::map<int, ReportTemplate> reportTemplates;
	std::map<int, Bytes> pageSetupBlocks;
	std::vector<std::string> warnings;   /* what was skipped or doubtful */

	const Background *background(int id) const;
	Background *background(int id);
	int cardIndexById(int id) const;
	/* Decode a picture; false (and `error`) if it is missing or damaged. */
	bool bitmap(int bitmapId, MaskedBitmap &out, std::string &error) const;

	/* Where each block is in `data`. */
	struct BlockRef {
		size_t offset = 0, size = 0;
	};
	std::map<std::pair<uint32_t, int>, BlockRef> blocks;
	std::shared_ptr<const Bytes> data;
	/* The master block is the file's own index; blocks whose size field is
	 * damaged (HyperCard's "Stack Templates" has one) are only reachable
	 * through it. */
	size_t masterOffset = 0;
	bool findBlock(uint32_t type, int id, BlockRef &out) const;

	/* Pictures changed or added by the author. A layer's bitmapId names
	 * one; bitmaps not here still come from the original file. */
	std::map<int, MaskedBitmap> bitmaps;
	/* The next picture ID not used by a block or an edited bitmap. */
	int nextBitmapId() const;
	/* A style table entry for these decorations, adding one when needed. */
	int textStyleId(const TextStyle &style);
	/* The bitmap to paint into: the edited one, else decoded from the
	 * file. A layer without a picture (bitmapId 0) gets a white one. */
	MaskedBitmap *editableBitmap(int bitmapId, std::string &error);
};

/* Where a part's text lives: a card part's in its card; a background
 * button's, or a shared-text background field's, in the background; any
 * other background field's in each card. */
const PartContent *partText(const Stack &stack, const Card &card, const Part &part, bool backgroundPart);
/* Replace a part's text (in memory only: stacks open read-only). */
void setPartText(Stack &stack, Card &card, const Part &part, bool backgroundPart, const std::string &text);
/* A background button without shared hilite keeps its hilite per card. */
bool partHilite(const Card &card, const Part &part, bool backgroundPart);
void setPartHilite(Card &card, Part &part, bool backgroundPart, bool hilite);
/* One row of a 1..40 stack pattern, using the original fallback palette
 * when the stack has no pattern data for it. */
uint8_t stackPatternRow(const Stack &stack, int pattern, int row);

/* Parse a stack's data fork; null (and `error`) if it isn't a stack HyperCard
 * could open. Recoverable damage is reported in Stack::warnings instead.
 * Password-protected and Private Access stacks need `password`; pass null
 * when no password was supplied yet. */
std::unique_ptr<Stack> parseStack(std::shared_ptr<const Bytes> dataFork, std::string &error,
	const std::string *password = nullptr);
struct MacFile;
/* Read a stack file from disk: unwrap its container, find its resource
 * fork, parse both. The file is only ever read. */
std::unique_ptr<Stack> openStackFile(const std::string &path, MacFile &info, std::string &error,
	const std::string *password = nullptr);
/* Whether opening this data fork will ask for a password (Private Access or
 * a non-zero password hash). */
bool stackNeedsPassword(const Bytes &dataFork);
/* Set or clear a stack's password (and optionally Private Access encryption).
 * An empty password clears both. */
void setStackPassword(Stack &stack, const std::string &password, bool privateAccess);
/* XOR the encrypted 0x18..0x49 header region with the key stream derived
 * from the first password hash (symmetric: decrypts and encrypts). */
void cryptStackHeader(Bytes &stackBlock, uint32_t firstPasswordHash);
/* Cheap check of the first bytes, for file type detection. */
bool looksLikeStack(const Bytes &dataFork);
/* "2.4.1", "2.2b44" (a NumVersion), or empty for zero. */
std::string versionString(uint32_t numVersion);

/* Decode a BMAP block. `data` is the whole block, header included. */
bool decodeBitmapBlock(const Reader &block, bool v2, MaskedBitmap &out, std::string &error);
/* Decode one WOBA layer into rows of rowBytes bytes (1 bit per pixel). */
bool decodeWobaLayer(const Reader &data, int rowBytes, int rows, std::vector<uint8_t> &out);

} // namespace zaccard
