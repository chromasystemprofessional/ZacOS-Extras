#include "stack.h"

#include "macfile.h"

#include <algorithm>
#include <set>

namespace zaccard {

namespace {

constexpr uint32_t kSTAK = fourCC("STAK"), kLIST = fourCC("LIST"),
	kPAGE = fourCC("PAGE"), kCARD = fourCC("CARD"), kBKGD = fourCC("BKGD"),
	kBMAP = fourCC("BMAP"), kSTBL = fourCC("STBL"), kFTBL = fourCC("FTBL"),
	kPRNT = fourCC("PRNT"), kPRFT = fourCC("PRFT"), kPRST = fourCC("PRST"),
	kFREE = fourCC("FREE"), kTAIL = fourCC("TAIL");

/* Limits well past anything HyperCard produced, so damage can't make us
 * allocate or loop without bound. */
constexpr size_t kMaxBlocks = 1u << 20;
constexpr size_t kMaxCards = 1u << 20;
constexpr int kMaxBitmapSide = 8192;

uint32_t passwordHashNumber(uint32_t x) {
	uint64_t result = uint64_t(x) * 0x41A7u;
	result += result >> 31;
	return uint32_t(result & 0x7FFFFFFFu);
}

std::string normalizePassword(const std::string &password) {
	std::string out = password;
	for (char &c : out) {
		const uint8_t b = uint8_t(c);
		if (b >= 'A' && b <= 'Z') c = char(b + ('a' - 'A'));
	}
	return out;
}

uint32_t hashPasswordString(const std::string &password) {
	uint32_t x = 0;
	const int first = password.empty() ? 0 : uint8_t(password[0]);
	uint32_t s = uint32_t(first + int(password.size()));
	if (s > 0xFFu) s &= 0xFFu;
	else if (first > 0x80) s |= 0xFFFFFF00u;
	for (char raw : password) {
		const uint8_t character = uint8_t(raw);
		for (int bit = 7; bit >= 0; bit--) {
			s = passwordHashNumber(s);
			if ((character >> bit) & 1) x += s;
		}
	}
	if (x == 0) return 0x42696C6Cu; /* 'Bill' */
	return x;
}

uint32_t hashPasswordFourChars(uint32_t firstHash) {
	std::string four(4, '\0');
	four[0] = char((firstHash >> 24) & 0xFF);
	four[1] = char((firstHash >> 16) & 0xFF);
	four[2] = char((firstHash >> 8) & 0xFF);
	four[3] = char(firstHash & 0xFF);
	return hashPasswordString(four);
}

bool knownBlockType(uint32_t type) {
	return type == kSTAK || type == kLIST || type == kPAGE || type == kCARD
		|| type == kBKGD || type == kBMAP || type == kSTBL || type == kFTBL
		|| type == kPRNT || type == kPRFT || type == kPRST
		|| type == kFREE || type == kTAIL;
}

Rect readRect(const Reader &r, size_t o) {
	Rect rect;
	rect.top = r.s16(o);
	rect.left = r.s16(o + 2);
	rect.bottom = r.s16(o + 4);
	rect.right = r.s16(o + 6);
	return rect;
}

struct Parser {
	std::shared_ptr<const Bytes> bytes;
	Reader file;
	Stack &stack;
	int shift = 0; /* -4 for HyperCard 1.x blocks */

	void warn(const std::string &w) {
		if (stack.warnings.size() < 200) {
			stack.warnings.push_back(w);
		}
	}

	void scanBlocks(size_t start) {
		size_t offset = start;
		while (file.has(offset, 12)) {
			const uint32_t size = file.u32(offset), type = file.u32(offset + 4);
			const int id = file.s32(offset + 8);
			if (size < 12 || !file.has(offset, size)) {
				if (type == kTAIL) {
					stack.tailString = file.sub(offset, file.size() - offset).pString(16 + shift);
					return;
				}
				/* HyperCard's master block rounds offsets down to 32 bytes.
				 * Some stacks (Art Bits is one) leave the four-byte gap in
				 * the file; find the block in the same 32-byte window. */
				bool recovered = false;
				for (size_t next = offset + 4; next <= offset + 28; next += 4) {
					if (!file.has(next, 12)) continue;
					const uint32_t nextSize = file.u32(next);
					if (nextSize >= 12 && file.has(next, nextSize)
							&& knownBlockType(file.u32(next + 4))) {
						offset = next;
						recovered = true;
						break;
					}
				}
				if (recovered) {
					continue;
				}
				warn("The block list ends early (a damaged " + fourCCString(type)
					+ " block at offset " + std::to_string(offset) + ").");
				return;
			}
			if (type == kFREE) {
				stack.freeBlockCount++;
			} else if (!stack.blocks.emplace(std::make_pair(type, id),
					Stack::BlockRef{ offset, size }).second) {
				warn("A duplicate " + fourCCString(type) + " block (ID " + std::to_string(id)
					+ ") was ignored.");
			}
			if (type == kTAIL) {
				stack.tailString = file.sub(offset, size).pString(16 + shift);
				return;
			}
			if (stack.blocks.size() > kMaxBlocks) {
				warn("Too many blocks; the rest were ignored.");
				return;
			}
			offset += size;
		}
	}

	/* The master block is the stack's own index. It is the source of truth
	 * for every block: HyperCard's "Stack Templates" (and stacks compacted
	 * by it) can carry a damaged size field that stops a linear scan. */
	bool find(uint32_t type, int id, Reader &out) {
		Stack::BlockRef ref;
		if (!stack.findBlock(type, id, ref)) {
			return false;
		}
		stack.blocks[{ type, id }] = ref;
		out = file.sub(ref.offset, ref.size);
		return true;
	}

	void parseStyles(int id) {
		Reader r;
		if (id == 0 || !find(kSTBL, id, r)) {
			return;
		}
		const uint32_t count = r.u32(0x10);
		for (uint32_t i = 0; i < count; i++) {
			const size_t o = 0x18 + size_t(i) * 24;
			if (!r.has(o, 24)) {
				warn("The style table is truncated.");
				break;
			}
			TextStyle style;
			style.fontId = r.s16(o + 0xC);
			const int16_t bits = r.s16(o + 0xE);
			style.style = bits == -1 ? -1 : (uint16_t(bits) >> 8) & 0xFF;
			style.size = r.s16(o + 0x10);
			stack.styles[int(r.u32(o))] = style;
		}
	}

	bool parseReportTemplate(int id, ReportTemplate &out) {
		Reader r;
		if (!find(kPRFT, id, r) || !r.has(0x126, 1)) return false;
		out.id = id;
		out.unit = r.u8(0x10);
		out.unknown = r.u8(0x11);
		out.margins = readRect(r, 0x12);
		out.spacingHeight = r.u16(0x1A);
		out.spacingWidth = r.u16(0x1C);
		out.cellHeight = r.u16(0x1E);
		out.cellWidth = r.u16(0x20);
		out.flags = r.u16(0x22);
		if (r.has(0x24, 1)) out.header = r.pString(0x24);
		if (!r.has(0x124, 2)) return true;
		const int count = r.u16(0x124);
		size_t off = 0x126;
		for (int i = 0; i < count; i++) {
			if (!r.has(off, 2)) break;
			const uint16_t size = r.u16(off);
			if (size < 0x16 || !r.has(off, size)) break;
			const Reader item = r.sub(off, size);
			ReportItem outItem;
			outItem.rect = readRect(item, 2);
			outItem.columns = item.u16(0xA);
			outItem.flags = item.u16(0xC);
			outItem.textSize = item.u16(0xE);
			outItem.textHeight = item.u16(0x10);
			outItem.textStyle = item.u16(0x12);
			const int16_t align = item.s16(0x14);
			outItem.textAlign = align == 1 ? Align::Center : align == -1 ? Align::Right : Align::Left;
			size_t next = 0;
			outItem.content = item.cString(0x16, &next);
			if (next < item.size()) outItem.font = item.cString(next);
			out.items.push_back(std::move(outItem));
			off += size;
		}
		return true;
	}

	void parsePrintBlocks() {
		/* PRST blocks are preserved byte for byte; PRFT blocks are parsed
		 * whether or not PRNT references them. */
		for (const auto &entry : stack.blocks) {
			if (entry.first.first == kPRST) {
				stack.pageSetupBlocks[entry.first.second] =
					file.bytes(entry.second.offset, entry.second.size);
			}
		}
		for (const auto &entry : stack.blocks) {
			if (entry.first.first != kPRFT) continue;
			ReportTemplate tmpl;
			if (parseReportTemplate(entry.first.second, tmpl)) {
				stack.reportTemplates[entry.first.second] = std::move(tmpl);
			}
		}
		Reader pr;
		int printId = file.s32(0x40);
		if (printId == 0 || !find(kPRNT, printId, pr)) {
			printId = 0;
			for (const auto &entry : stack.blocks) {
				if (entry.first.first == kPRNT) {
					printId = entry.first.second;
					if (find(kPRNT, printId, pr)) break;
				}
			}
			if (printId == 0) return;
		}
		stack.printSettings.id = printId;
		stack.printSettings.pageSetupId = pr.u16(0x30);
		if (!pr.has(0x134, 2)) return;
		const int count = pr.u16(0x134);
		size_t off = 0x136;
		for (int i = 0; i < count; i++) {
			if (!pr.has(off, 36)) break;
			const int id = pr.s32(off);
			const size_t length = std::min<size_t>(pr.u8(off + 4), 31);
			const std::string name(reinterpret_cast<const char *>(pr.data() + off + 5), length);
			stack.printSettings.templateRefs.push_back({ id, name });
			if (auto it = stack.reportTemplates.find(id); it != stack.reportTemplates.end()) {
				it->second.name = name;
			}
			off += 36;
		}
	}

	void parseFonts(int id) {
		Reader r;
		if (id == 0 || !find(kFTBL, id, r)) {
			return;
		}
		const uint32_t count = r.u32(0x10);
		size_t o = 0x18;
		for (uint32_t i = 0; i < count && r.has(o, 3); i++) {
			const int fontId = r.s16(o);
			size_t next = 0;
			stack.fonts[fontId] = r.cString(o + 2, &next);
			o = (next + 1) & ~size_t(1);
		}
	}

	bool parsePart(const Reader &r, Part &part) {
		const uint16_t flags = r.u16(4);
		part.id = r.u16(2);
		part.isButton = (flags >> 8) & 1;
		part.visible = !((flags >> 7) & 1);
		part.dontWrap = (flags >> 5) & 1;
		part.dontSearch = (flags >> 4) & 1;
		part.sharedText = (flags >> 3) & 1;
		part.fixedLineHeight = !((flags >> 2) & 1);
		part.autoTab = (flags >> 1) & 1;
		part.enabled = !(flags & 1);
		part.lockText = flags & 1;
		part.rect = readRect(r, 6);
		const uint8_t flags2 = r.u8(0xE);
		part.showName = part.autoSelect = (flags2 >> 7) & 1;
		part.hilite = part.showLines = (flags2 >> 6) & 1;
		part.autoHilite = part.wideMargins = (flags2 >> 5) & 1;
		part.sharedHilite = !((flags2 >> 4) & 1);
		part.multipleLines = (flags2 >> 4) & 1;
		part.family = flags2 & 0xF;
		const uint8_t style = r.u8(0xF);
		part.style = style <= 11 ? PartStyle(style) : PartStyle::Transparent;
		part.titleWidth = r.u16(0x10);
		part.iconId = part.selectedLine = r.s16(0x12);
		const int16_t align = r.s16(0x14);
		part.textAlign = align == 1 ? Align::Center : align == -1 ? Align::Right : Align::Left;
		const int16_t font = r.s16(0x16);
		part.fontId = font < 0 ? -font - 1 : font;
		part.textSize = r.u16(0x18);
		part.textStyle = r.u8(0x1A);
		part.lineHeight = r.u16(0x1C);
		size_t next = 0;
		part.name = r.cString(0x1E, &next);
		if (next < r.size()) {
			part.script = r.cString(next + 1);
		}
		return r.ok();
	}

	/* The parts and contents shared by CARD and BKGD blocks. */
	bool parseLayer(const Reader &r, size_t partOffset, Layer &layer, const std::string &what) {
		const uint16_t partCount = r.u16(partOffset - 0xE);
		layer.nextPartId = r.u16(partOffset - 0xC);
		const uint32_t partSize = r.u32(partOffset - 0xA);
		const uint16_t contentCount = r.u16(partOffset - 0x6);
		const uint32_t contentSize = r.u32(partOffset - 0x4);
		if (!r.has(partOffset, partSize)) {
			warn(what + ": its part list runs past the end of the block.");
			return false;
		}
		size_t o = partOffset;
		const size_t partEnd = partOffset + partSize;
		bool resynced = false;
		for (int i = 0; i < partCount; i++) {
			uint16_t size = r.u16(o);
			/* A few Apple stacks carry a stale part length or header total
			 * (Power Tools' Menu Maker background is four bytes short at
			 * part 17 and in its part-list total).  Resync to the remaining
			 * part chain and keep the bytes that belong to the previous
			 * part's clipped script. */
			if (i > 0 && (size < 0x1E || o + size > std::min(r.size(), partEnd + 0x40u))) {
				size_t found = 0;
				const size_t searchEnd = std::min(r.size() > 1 ? r.size() - 1 : 0, o + 0x100);
				for (size_t at = o + 1; at < searchEnd && !found; at++) {
					const uint16_t candidate = r.u16(at);
					if (candidate < 0x1E || at + candidate > std::min(r.size(), partEnd + 0x40u)) {
						continue;
					}
					const uint16_t id = r.u16(at + 2);
					if (id == 0 || (layer.nextPartId && id >= layer.nextPartId)) continue;
					if (r.u8(at + 0xF) > 11) continue;
					size_t p = at;
					bool ok = true;
					for (int j = i; j < partCount; j++) {
						if (p + 2 > r.size()) { ok = false; break; }
						const uint16_t nextSize = r.u16(p);
						if (nextSize < 0x1E || p + nextSize > std::min(r.size(), partEnd + 0x40u)) {
							ok = false;
							break;
						}
						p += nextSize;
					}
					if (!ok || p < partEnd) continue;
					if (contentSize && !r.has(p, contentSize)) continue;
					found = at;
				}
				if (!found) {
					warn(what + ": part " + std::to_string(i + 1) + " is damaged; the rest were skipped.");
					break;
				}
				if (!layer.parts.empty()) {
					/* Gap bytes before the next part continue a clipped
					 * NUL-terminated script, up to its terminator. */
					Part &previous = layer.parts.back();
					for (size_t at = o; at < found && r.data()[at] != 0; at++) {
						previous.script += char(r.data()[at]);
					}
				}
				o = found;
				size = r.u16(o);
				resynced = true;
			}
			if (size < 0x1E || o + size > std::min(r.size(), partEnd + 0x40u)) {
				warn(what + ": part " + std::to_string(i + 1) + " is damaged; the rest were skipped.");
				break;
			}
			Part part;
			if (parsePart(r.sub(o, size), part)) {
				layer.parts.push_back(std::move(part));
			}
			o += size;
		}
		/* After a resync the physical end of the parts (not the stale
		 * header total) is where the content entries begin.  When the
		 * header total has padding, partEnd stays the authority. */
		const size_t contentOffset = resynced || o > partEnd ? o : partEnd;
		if (!r.has(contentOffset, contentSize)) {
			warn(what + ": its text runs past the end of the block.");
			return false;
		}
		const Reader contents = r.sub(contentOffset, contentSize);
		o = 0;
		for (int i = 0; i < contentCount; i++) {
			PartContent content;
			const int16_t id = contents.s16(o);
			content.cardPart = id < 0;
			content.partId = id < 0 ? -id : id;
			if (stack.isV2()) {
				const uint16_t size = contents.u16(o + 2);
				if (!contents.has(o + 4, size)) {
					warn(what + ": a text entry is damaged; the rest were skipped.");
					break;
				}
				const Reader c = contents.sub(o + 4, size);
				if (size > 0 && (c.u8(0) & 0x80)) {
					const size_t runsLength = c.u16(0) & 0x7FFF;
					if (runsLength < 2 || runsLength > size) {
						warn(what + ": a text entry has damaged styles.");
					} else {
						for (size_t run = 2; run + 4 <= runsLength; run += 4) {
							content.runs.push_back({ c.u16(run), c.u16(run + 2) });
						}
						content.text.assign(reinterpret_cast<const char *>(c.data()) + runsLength,
							size - runsLength);
					}
				} else if (size > 0) {
					content.text.assign(reinterpret_cast<const char *>(c.data()) + 1, size - 1);
				}
				o += 4 + size;
				o = (o + 1) & ~size_t(1);
			} else {
				size_t next = 0;
				if (!contents.has(o, 3)) {
					warn(what + ": a text entry is damaged; the rest were skipped.");
					break;
				}
				content.text = contents.cString(o + 2, &next);
				o = next;
			}
			layer.contents.push_back(std::move(content));
		}
		size_t next = 0;
		const size_t nameOffset = contentOffset + contentSize;
		layer.name = r.cString(nameOffset, &next);
		if (next < r.size()) {
			layer.script = r.cString(next);
		}
		return true;
	}

	void parseLayerFlags(const Reader &r, Layer &layer) {
		layer.id = r.s32(8);
		layer.bitmapId = r.s32(0x10 + shift);
		const uint16_t flags = r.u16(0x14 + shift);
		layer.cantDelete = (flags >> 14) & 1;
		layer.showPict = !((flags >> 13) & 1);
		layer.dontSearch = (flags >> 11) & 1;
	}

	bool parseCard(int id, Card &card) {
		Reader r;
		if (!find(kCARD, id, r)) {
			warn("Card ID " + std::to_string(id) + " is missing.");
			return false;
		}
		parseLayerFlags(r, card);
		card.backgroundId = r.s32(0x24 + shift);
		return parseLayer(r, size_t(0x36 + shift), card, "Card ID " + std::to_string(id));
	}

	void parseBackgrounds() {
		/* HyperCard orders backgrounds by a linked list, not by where the
		 * blocks happen to sit in the file. Following it also finds
		 * backgrounds after a block whose size field is damaged. */
		const int first = int(file.s32(0x28));
		std::set<int> seen;
		int id = first;
		while (id != 0 && seen.insert(id).second) {
			Reader r;
			if (!find(kBKGD, id, r)) {
				warn("Background ID " + std::to_string(id) + " is missing.");
				break;
			}
			Background bg;
			parseLayerFlags(r, bg);
			bg.cardCount = int(r.u32(0x18 + shift));
			parseLayer(r, size_t(0x32 + shift), bg, "Background ID " + std::to_string(bg.id));
			const int next = r.s32(0x1C + shift);
			stack.backgrounds.push_back(std::move(bg));
			if (next == first || next == id) {
				break;
			}
			id = next;
		}
		/* A stack with no usable chain (or an old/corrupt one) still gets
		 * its scanned backgrounds, in file order, as before. */
		if (stack.backgrounds.empty()) {
			for (const auto &entry : stack.blocks) {
				if (entry.first.first != kBKGD) {
					continue;
				}
				const Reader r = file.sub(entry.second.offset, entry.second.size);
				Background bg;
				parseLayerFlags(r, bg);
				bg.cardCount = int(r.u32(0x18 + shift));
				parseLayer(r, size_t(0x32 + shift), bg, "Background ID " + std::to_string(bg.id));
				stack.backgrounds.push_back(std::move(bg));
			}
			std::sort(stack.backgrounds.begin(), stack.backgrounds.end(),
				[this](const Background &a, const Background &b) {
					return stack.blocks[{ kBKGD, a.id }].offset < stack.blocks[{ kBKGD, b.id }].offset;
				});
		}
	}

	/* The card order, from the List Block and its pages. */
	std::vector<std::pair<int, bool>> cardOrder(int listId) {
		std::vector<std::pair<int, bool>> order;
		Reader list;
		if (!find(kLIST, listId, list)) {
			warn("The card list is missing; cards are shown in file order.");
			for (const auto &entry : stack.blocks) {
				if (entry.first.first == kCARD) {
					order.push_back({ entry.first.second, false });
				}
			}
			std::sort(order.begin(), order.end(), [this](auto a, auto b) {
				return stack.blocks[{ kCARD, a.first }].offset < stack.blocks[{ kCARD, b.first }].offset;
			});
			return order;
		}
		const uint32_t pageCount = list.u32(0x10 + shift);
		const uint16_t refSize = list.u16(0x1C + shift);
		if (refSize < 5 || refSize > 256) {
			warn("The card list is damaged.");
			return order;
		}
		std::set<int> seen;
		for (uint32_t p = 0; p < pageCount; p++) {
			const size_t pageRef = 0x30 + size_t(p) * 6;
			if (!list.has(pageRef, 6)) {
				warn("The card list is truncated.");
				break;
			}
			const int pageId = list.s32(pageRef);
			const uint16_t cardsInPage = list.u16(pageRef + 4);
			Reader page;
			if (!find(kPAGE, pageId, page)) {
				warn("Card list page " + std::to_string(pageId) + " is missing.");
				continue;
			}
			for (uint16_t c = 0; c < cardsInPage; c++) {
				const size_t ref = 0x18 + size_t(c) * refSize;
				if (!page.has(ref, refSize)) {
					warn("Card list page " + std::to_string(pageId) + " is truncated.");
					break;
				}
				const int cardId = page.s32(ref);
				const bool marked = (page.u8(ref + 4) >> 4) & 1;
				if (!seen.insert(cardId).second) {
					warn("Card ID " + std::to_string(cardId) + " is listed twice.");
					continue;
				}
				if (order.size() >= kMaxCards) {
					return order;
				}
				order.push_back({ cardId, marked });
			}
		}
		return order;
	}

	bool parse(std::string &error) {
		const Reader r = file;
		if (r.size() < 0x600 || r.u32(4) != kSTAK) {
			error = "This isn't a HyperCard stack.";
			return false;
		}
		const uint32_t stakSize = r.u32(0);
		stack.formatVersion = int(r.u32(0x10));
		if (stack.formatVersion < 1 || stack.formatVersion > 10) {
			error = "This stack's format (version " + std::to_string(stack.formatVersion)
				+ ") isn't one ZacCard knows.";
			return false;
		}
		if (stack.formatVersion < 8) {
			error = "This stack was made by a pre-release HyperCard 1.0 and can't be read.";
			return false;
		}
		if (stakSize < 0x600 || !r.has(0, stakSize)) {
			error = "The stack's header is damaged.";
			return false;
		}
		shift = stack.isV2() ? 0 : -4;
		/* The master block offset is in the stack header, so it is known
		 * even when the master block's own size field is damaged. */
		const size_t master = size_t(r.u32(0x18));
		if (master == 0 || !r.has(master, 12)) {
			warn("The master block offset is damaged; blocks are read in file order.");
			stack.masterOffset = 0;
		} else {
			stack.masterOffset = master;
		}
		const uint16_t protection = r.u16(0x4C);
		stack.cantPeek = (protection >> 10) & 1;
		stack.cantAbort = (protection >> 11) & 1;
		stack.privateAccess = (protection >> 13) & 1;
		stack.cantDelete = (protection >> 14) & 1;
		stack.cantModify = (protection >> 15) & 1;
		if (stack.isV2()) {
			uint32_t sum = 0;
			for (size_t o = 0; o < 0x600; o += 4) {
				sum += r.u32(o);
			}
			if (sum != 0) {
				stack.warnings.push_back("The stack header's checksum doesn't match.");
			}
		}
		stack.fileSize = r.size();
		stack.passwordHash = r.u32(0x44);
		stack.hasPassword = stack.passwordHash != 0;
		const uint16_t level = r.u16(0x48);
		stack.userLevel = level == 0 || level > 5 ? 5 : level;
		stack.freeSize = r.u32(0x3C);
		stack.createdVersion = r.u32(0x60);
		stack.compactedVersion = r.u32(0x64);
		stack.modifiedSinceCompactVersion = r.u32(0x68);
		stack.modifiedVersion = r.u32(0x6C);
		const int height = r.s16(0x1B8), width = r.s16(0x1BA);
		if (width > 0 && height > 0 && width <= kMaxBitmapSide && height <= kMaxBitmapSide) {
			stack.width = width;
			stack.height = height;
		}
		for (int p = 0; p < 40; p++) {
			for (int row = 0; row < 8; row++) {
				stack.patterns[size_t(p)][size_t(row)] = r.u8(0x2C0 + size_t(p) * 8 + size_t(row));
			}
		}
		stack.script = r.cString(0x600);
		const int bgCount = int(r.u32(0x24)), cardCount = int(r.u32(0x2C));
		const int listId = r.s32(0x34);

		scanBlocks(stakSize);
		if (stack.isV2()) {
			parseFonts(r.s32(0x1B0));
			parseStyles(r.s32(0x1B4));
		}
		parsePrintBlocks();
		parseBackgrounds();
		if (stack.backgrounds.empty()) {
			error = "The stack has no backgrounds; it is damaged.";
			return false;
		}
		if (int(stack.backgrounds.size()) != bgCount) {
			warn("The stack says it has " + std::to_string(bgCount) + " backgrounds but "
				+ std::to_string(stack.backgrounds.size()) + " were found.");
		}
		for (const auto &[id, marked] : cardOrder(listId)) {
			Card card;
			if (!parseCard(id, card)) {
				continue;
			}
			card.marked = marked;
			if (!stack.background(card.backgroundId)) {
				warn("Card ID " + std::to_string(id) + " belongs to a missing background; it was skipped.");
				continue;
			}
			stack.cards.push_back(std::move(card));
		}
		if (stack.cards.empty()) {
			error = "No readable cards were found in the stack.";
			return false;
		}
		if (int(stack.cards.size()) != cardCount) {
			warn("The stack says it has " + std::to_string(cardCount) + " cards but "
				+ std::to_string(stack.cards.size()) + " could be read.");
		}
		return true;
	}
};

void blitLayer(const std::vector<uint8_t> &rows, int rowBytes, const Rect &rect32, const Rect &real,
		std::vector<uint8_t> &plane, int width, int height) {
	const int top = std::max({ real.top, 0, rect32.top });
	const int bottom = std::min({ real.bottom, height, rect32.bottom });
	const int left = std::max({ real.left, 0, rect32.left });
	const int right = std::min({ real.right, width, rect32.right });
	for (int y = top; y < bottom; y++) {
		const size_t row = size_t(y - rect32.top) * size_t(rowBytes);
		for (int x = left; x < right; x++) {
			const int bx = x - rect32.left;
			if ((rows[row + size_t(bx / 8)] >> (7 - bx % 8)) & 1) {
				plane[size_t(y) * size_t(width) + size_t(x)] = 1;
			}
		}
	}
}

void fillRect(const Rect &rect, std::vector<uint8_t> &plane, int width, int height) {
	for (int y = std::max(rect.top, 0); y < std::min(rect.bottom, height); y++) {
		for (int x = std::max(rect.left, 0); x < std::min(rect.right, width); x++) {
			plane[size_t(y) * size_t(width) + size_t(x)] = 1;
		}
	}
}

Rect align32(Rect r) {
	auto floorDiv = [](int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); };
	r.left = floorDiv(r.left, 32) * 32;
	r.right = floorDiv(r.right + 31, 32) * 32;
	return r;
}

} // namespace

const char *partStyleName(PartStyle style, bool button) {
	switch (style) {
	case PartStyle::Transparent: return "transparent";
	case PartStyle::Opaque: return "opaque";
	case PartStyle::Rectangle: return "rectangle";
	case PartStyle::RoundRect: return "roundRect";
	case PartStyle::Shadow: return "shadow";
	case PartStyle::CheckBox: return "checkBox";
	case PartStyle::Radio: return "radioButton";
	case PartStyle::Scrolling: return button ? "transparent" : "scrolling";
	case PartStyle::Standard: return "standard";
	case PartStyle::Default: return "default";
	case PartStyle::Oval: return "oval";
	case PartStyle::Popup: return "popup";
	}
	return "transparent";
}

const Part *Layer::part(int partId) const {
	for (const Part &p : parts) {
		if (p.id == partId) {
			return &p;
		}
	}
	return nullptr;
}

const PartContent *Layer::content(bool cardPart, int partId) const {
	for (const PartContent &c : contents) {
		if (c.cardPart == cardPart && c.partId == partId) {
			return &c;
		}
	}
	return nullptr;
}

PartContent *Layer::content(bool cardPart, int partId) {
	return const_cast<PartContent *>(static_cast<const Layer *>(this)->content(cardPart, partId));
}

const Background *Stack::background(int id) const {
	for (const Background &bg : backgrounds) {
		if (bg.id == id) {
			return &bg;
		}
	}
	return nullptr;
}

Background *Stack::background(int id) {
	return const_cast<Background *>(static_cast<const Stack *>(this)->background(id));
}

int Stack::cardIndexById(int id) const {
	for (size_t i = 0; i < cards.size(); i++) {
		if (cards[i].id == id) {
			return int(i);
		}
	}
	return -1;
}

bool Stack::findBlock(uint32_t type, int id, BlockRef &out) const {
	const auto it = blocks.find({ type, id });
	if (it != blocks.end()) {
		out = it->second;
		return true;
	}
	if (!data || masterOffset == 0) {
		return false;
	}
	const Reader master(*data);
	const uint32_t u = uint32_t(id);
	const size_t slot = size_t(u >> 15) * 0x200 + size_t((u >> 8) & 0x7F) * 4;
	if (slot < 0x20 || !master.has(masterOffset + slot, 4)) {
		return false;
	}
	const uint32_t entry = master.u32(masterOffset + slot);
	if ((entry & 0xFF) != (u & 0xFF)) {
		return false;
	}
	/* The master block stores offsets in 32-byte units, so a block that
	 * starts a few bytes after the rounded value (HyperCard wrote the
	 * gap, not the exact start) must still be found.  Try each 4-byte
	 * position in that 32-byte window. */
	const size_t base = size_t(entry >> 8) * 0x20;
	for (size_t offset = base; offset <= base + 28; offset += 4) {
		if (!master.has(offset, 12) || master.u32(offset + 4) != type
				|| master.s32(offset + 8) != id) {
			continue;
		}
		const uint32_t size = master.u32(offset);
		if (size < 12 || !master.has(offset, size)) {
			continue;
		}
		out = BlockRef{ offset, size };
		return true;
	}
	return false;
}

bool Stack::bitmap(int bitmapId, MaskedBitmap &out, std::string &error) const {
	const auto edited = bitmaps.find(bitmapId);
	if (edited != bitmaps.end()) {
		out = edited->second;
		return true;
	}
	BlockRef ref;
	if (!data || !findBlock(fourCC("BMAP"), bitmapId, ref)) {
		error = "Picture ID " + std::to_string(bitmapId) + " is missing.";
		return false;
	}
	const Reader block = Reader(*data).sub(ref.offset, ref.size);
	return decodeBitmapBlock(block, isV2(), out, error);
}

int Stack::nextBitmapId() const {
	int id = 1;
	for (const auto &[key, ref] : blocks) {
		(void)ref;
		if (key.first == fourCC("BMAP")) {
			id = std::max(id, key.second + 1);
		}
	}
	for (const auto &[bitmapId, bitmap] : bitmaps) {
		(void)bitmap;
		id = std::max(id, bitmapId + 1);
	}
	for (const Card &card : cards) {
		id = std::max(id, card.bitmapId + 1);
	}
	for (const Background &background : backgrounds) {
		id = std::max(id, background.bitmapId + 1);
	}
	return id;
}

int Stack::textStyleId(const TextStyle &style) {
	for (const auto &[id, existing] : styles) {
		if (existing.fontId == style.fontId && existing.style == style.style &&
				existing.size == style.size) {
			return id;
		}
	}
	int id = 1;
	for (const auto &[existing, value] : styles) {
		(void)value;
		id = std::max(id, existing + 1);
	}
	styles[id] = style;
	return id;
}

MaskedBitmap *Stack::editableBitmap(int bitmapId, std::string &error) {
	auto edited = bitmaps.find(bitmapId);
	if (edited != bitmaps.end()) {
		return &edited->second;
	}
	MaskedBitmap decoded;
	if (bitmapId != 0 && !bitmap(bitmapId, decoded, error)) {
		return nullptr;
	}
	if (bitmapId == 0) {
		decoded.width = width;
		decoded.height = height;
		decoded.image.assign(size_t(width) * size_t(height), 0);
		decoded.mask.assign(size_t(width) * size_t(height), 1);
	}
	return &bitmaps.emplace(bitmapId, std::move(decoded)).first->second;
}

const PartContent *partText(const Stack &stack, const Card &card, const Part &part, bool backgroundPart) {
	if (!backgroundPart) {
		return card.content(true, part.id);
	}
	if (part.isButton || part.sharedText) {
		const Background *bg = stack.background(card.backgroundId);
		return bg ? bg->content(false, part.id) : nullptr;
	}
	return card.content(false, part.id);
}

void setPartText(Stack &stack, Card &card, const Part &part, bool backgroundPart, const std::string &text) {
	Layer *layer = &card;
	if (backgroundPart && (part.isButton || part.sharedText)) {
		layer = stack.background(card.backgroundId);
		if (!layer) {
			return;
		}
	}
	PartContent *content = layer->content(!backgroundPart, part.id);
	if (!content) {
		layer->contents.push_back(PartContent{ !backgroundPart, part.id, {}, {} });
		content = &layer->contents.back();
	}
	content->text = text;
	content->runs.clear(); /* put into a field takes the field's own style */
}

bool partHilite(const Card &card, const Part &part, bool backgroundPart) {
	if (backgroundPart && part.isButton && !part.sharedHilite) {
		const PartContent *c = card.content(false, part.id);
		return c && c->text == "1";
	}
	return part.hilite;
}

void setPartHilite(Card &card, Part &part, bool backgroundPart, bool hilite) {
	if (backgroundPart && part.isButton && !part.sharedHilite) {
		PartContent *c = card.content(false, part.id);
		if (!c) {
			card.contents.push_back(PartContent{ false, part.id, {}, {} });
			c = &card.contents.back();
		}
		c->text = hilite ? "1" : "";
		return;
	}
	part.hilite = hilite;
}

bool looksLikeStack(const Bytes &dataFork) {
	const Reader r(dataFork);
	const uint32_t version = r.u32(0x10);
	return r.size() >= 0x600 && r.u32(4) == fourCC("STAK") && r.s32(8) == -1
		&& version >= 1 && version <= 10;
}

std::string versionString(uint32_t v) {
	if (v == 0) {
		return {};
	}
	const int major = (v >> 24) & 0xFF, minor = (v >> 20) & 0xF, bugfix = (v >> 16) & 0xF;
	const int stage = (v >> 8) & 0xFF, release = v & 0xFF;
	std::string s = std::to_string(major) + "." + std::to_string(minor);
	if (bugfix) {
		s += "." + std::to_string(bugfix);
	}
	const char *tag = stage == 0x20 ? "d" : stage == 0x40 ? "a" : stage == 0x60 ? "b" : nullptr;
	if (tag) {
		char hex[8];
		snprintf(hex, sizeof hex, "%x", release);
		s += tag;
		s += hex;
	}
	return s;
}

bool stackNeedsPassword(const Bytes &dataFork) {
	if (dataFork.size() < 0x50) return false;
	const Reader r(dataFork);
	if (r.u32(4) != fourCC("STAK")) return false;
	const int version = int(r.u32(0x10));
	if (version < 8 || version > 10) return false;
	const uint16_t protection = r.u16(0x4C);
	if ((protection >> 13) & 1) return true;
	return r.u32(0x44) != 0;
}

void cryptStackHeader(Bytes &stackBlock, uint32_t firstPasswordHash) {
	if (stackBlock.size() < 0x4A) return;
	uint32_t x = firstPasswordHash;
	for (int i = 0; i < 10; i++) x = passwordHashNumber(x);
	for (size_t i = 0; i <= 0x32 - 4; i += 2) {
		x = passwordHashNumber(x);
		stackBlock[0x18 + i] ^= uint8_t(x >> 24);
		stackBlock[0x18 + i + 1] ^= uint8_t(x >> 16);
		stackBlock[0x18 + i + 2] ^= uint8_t(x >> 8);
		stackBlock[0x18 + i + 3] ^= uint8_t(x);
	}
}

void setStackPassword(Stack &stack, const std::string &password, bool privateAccess) {
	if (password.empty()) {
		stack.hasPassword = false;
		stack.passwordHash = 0;
		stack.privateAccess = false;
		stack.privateAccessKey = 0;
		return;
	}
	const uint32_t first = hashPasswordString(normalizePassword(password));
	stack.hasPassword = true;
	stack.passwordHash = hashPasswordFourChars(first);
	stack.privateAccess = privateAccess;
	stack.privateAccessKey = privateAccess ? first : 0;
}

std::unique_ptr<Stack> parseStack(std::shared_ptr<const Bytes> dataFork, std::string &error,
		const std::string *password) {
	if (!dataFork) {
		error = "No data.";
		return nullptr;
	}
	std::shared_ptr<const Bytes> source = dataFork;
	bool wasPrivate = false;
	uint32_t privateKey = 0;
	if (dataFork->size() >= 0x600) {
		const Reader raw(*dataFork);
		const int version = int(raw.u32(0x10));
		if (raw.u32(4) == fourCC("STAK") && version >= 8 && version <= 10) {
			const uint16_t protection = raw.u16(0x4C);
			wasPrivate = ((protection >> 13) & 1) != 0;
			const uint32_t headerHash = raw.u32(0x44);
			if (wasPrivate) {
				if (!password) {
					error = "This stack has Private Access. A password is required.";
					return nullptr;
				}
				privateKey = hashPasswordString(normalizePassword(*password));
				const uint32_t expected = hashPasswordFourChars(privateKey);
				auto copy = std::make_shared<Bytes>(*dataFork);
				cryptStackHeader(*copy, privateKey);
				const Reader decrypted(*copy);
				if (decrypted.u32(0x44) != expected) {
					error = "The password wasn't correct.";
					return nullptr;
				}
				source = copy;
			} else if (headerHash != 0) {
				if (!password) {
					error = "This stack is password-protected. A password is required.";
					return nullptr;
				}
				const uint32_t first = hashPasswordString(normalizePassword(*password));
				if (hashPasswordFourChars(first) != headerHash) {
					error = "The password wasn't correct.";
					return nullptr;
				}
			}
		}
	}
	auto stack = std::make_unique<Stack>();
	stack->data = source;
	Parser parser{ source, Reader(*source), *stack };
	if (!parser.parse(error)) {
		return nullptr;
	}
	if (wasPrivate) {
		stack->privateAccess = true;
		stack->hasPassword = true;
		stack->privateAccessKey = privateKey;
	}
	return stack;
}

bool decodeWobaLayer(const Reader &data, int rowBytes, int rows, std::vector<uint8_t> &out) {
	out.assign(size_t(rowBytes) * size_t(rows), 0);
	uint8_t patterns[8] = { 0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55 };
	int dh = 0, dv = 0;
	size_t pos = 0;
	int y = 0;
	auto row = [&](int r) { return out.data() + size_t(r) * size_t(rowBytes); };
	auto put = [&](int r, int x, uint8_t v) {
		if (x >= 0 && x < rowBytes) {
			row(r)[x] = v;
		}
	};
	while (y < rows) {
		int x = 0;
		int repeat = 1;
		bool wholeRow = false;
		while (x < rowBytes && !wholeRow) {
			if (!data.has(pos, 1)) {
				return false; /* truncated */
			}
			const uint8_t op = data.u8(pos++);
			if (op <= 0x7F) {
				const int zeros = op & 0xF, count = op >> 4;
				if (!data.has(pos, size_t(count))) {
					return false;
				}
				for (int i = 0; i < count; i++) {
					const uint8_t v = data.u8(pos++);
					for (int r = 0; r < repeat; r++) {
						put(y, x + r * (zeros + count) + zeros + i, v);
					}
				}
				x += (zeros + count) * repeat;
				repeat = 1;
			} else if (op <= 0x86) {
				wholeRow = true;
				uint8_t fill = 0;
				if (op == 0x83) {
					fill = data.u8(pos++);
					patterns[y % 8] = fill;
				}
				if (op == 0x80 && !data.has(pos, size_t(rowBytes))) {
					return false;
				}
				const size_t rowData = pos;
				if (op == 0x80) {
					pos += size_t(rowBytes);
				}
				for (int r = 0; r < repeat && y < rows; r++, y++) {
					uint8_t *dst = row(y);
					switch (op) {
					case 0x80: std::copy_n(data.data() + rowData, rowBytes, dst); break;
					case 0x81: break;
					case 0x82: std::fill_n(dst, rowBytes, 0xFF); break;
					case 0x83: std::fill_n(dst, rowBytes, fill); break;
					case 0x84: std::fill_n(dst, rowBytes, patterns[y % 8]); break;
					case 0x85: if (y >= 1) std::copy_n(row(y - 1), rowBytes, dst); break;
					case 0x86: if (y >= 2) std::copy_n(row(y - 2), rowBytes, dst); break;
					}
				}
			} else if (op >= 0x88 && op <= 0x8F) {
				static const int kDh[8] = { 16, 0, 0, 0, 1, 1, 2, 8 };
				static const int kDv[8] = { 0, 0, 1, 2, 0, 1, 2, 0 };
				dh = kDh[op - 0x88];
				dv = kDv[op - 0x88];
			} else if (op >= 0xA0 && op <= 0xBF) {
				repeat = op & 0x1F;
			} else if (op >= 0xC0 && op <= 0xDF) {
				const int count = (op & 0x1F) * 8;
				if (!data.has(pos, size_t(count))) {
					return false;
				}
				for (int i = 0; i < count; i++) {
					const uint8_t v = data.u8(pos++);
					for (int r = 0; r < repeat; r++) {
						put(y, x + i + r * count, v);
					}
				}
				x += count * repeat;
				repeat = 1;
			} else if (op >= 0xE0) {
				x += (op & 0x1F) * 16 * repeat;
				repeat = 1;
			} else {
				return true; /* 0x87, 0x90-0x9F: the data is over */
			}
		}
		if (wholeRow) {
			continue;
		}
		uint8_t *dst = row(y);
		if (dh != 0) {
			/* Each bit is XORed with the (already transformed) bit dh to its left. */
			const int bits = rowBytes * 8;
			for (int b = dh; b < bits; b++) {
				const int src = b - dh;
				const int bit = (dst[src / 8] >> (7 - src % 8)) & 1;
				dst[b / 8] ^= uint8_t(bit << (7 - b % 8));
			}
		}
		if (dv != 0 && y >= dv) {
			const uint8_t *prev = row(y - dv);
			for (int i = 0; i < rowBytes; i++) {
				dst[i] ^= prev[i];
			}
		}
		y++;
	}
	return true;
}

bool decodeBitmapBlock(const Reader &block, bool v2, MaskedBitmap &out, std::string &error) {
	const int s = v2 ? 0 : -4;
	const Rect card = readRect(block, size_t(0x18 + s));
	const Rect maskRect = readRect(block, size_t(0x20 + s));
	const Rect imageRect = readRect(block, size_t(0x28 + s));
	const uint32_t maskLength = block.u32(size_t(0x38 + s));
	const uint32_t imageLength = block.u32(size_t(0x3C + s));
	const size_t dataOffset = size_t(0x40 + s);
	/* The rectangles are in card coordinates; the planes cover the card
	 * from its top-left corner to the bottom-right of `card`. */
	if (!block.ok() || card.right <= 0 || card.bottom <= 0 || card.right > kMaxBitmapSide
			|| card.bottom > kMaxBitmapSide) {
		error = "A card picture has a damaged header.";
		return false;
	}
	out.width = card.right;
	out.height = card.bottom;
	out.image.assign(size_t(out.width) * size_t(out.height), 0);
	out.mask.assign(out.image.size(), 0);
	bool complete = true;
	auto layer = [&](const Rect &rect, size_t offset, uint32_t length, std::vector<uint8_t> &plane) {
		if (rect.isEmpty()) {
			return;
		}
		if (length == 0) {
			fillRect(rect, plane, out.width, out.height);
			return;
		}
		const Rect r32 = align32(rect);
		if (r32.width() > kMaxBitmapSide || r32.height() > kMaxBitmapSide) {
			complete = false;
			return;
		}
		std::vector<uint8_t> rows;
		const int rowBytes = r32.width() / 8;
		if (!decodeWobaLayer(block.sub(offset, length), rowBytes, r32.height(), rows)) {
			complete = false;
		}
		blitLayer(rows, rowBytes, r32, rect, plane, out.width, out.height);
	};
	if (!block.has(dataOffset, size_t(maskLength) + imageLength)) {
		error = "A card picture is truncated.";
		complete = false;
	}
	layer(maskRect, dataOffset, maskLength, out.mask);
	layer(imageRect, dataOffset + maskLength, imageLength, out.image);
	if (!complete && error.empty()) {
		error = "A card picture is damaged; part of it couldn't be decoded.";
	}
	return complete;
}

namespace {

/* The AddColor database: one #RRRRGGGGBBBB entry after another. */
void readColorObjects(const Bytes &data, std::vector<ColorObject> &out, std::string &warning) {
	const Reader r(data);
	size_t at = 0;
	while (r.has(at, 1)) {
		const uint8_t raw = r.u8(at++);
		ColorObject object;
		object.type = ColorObject::Type(raw & 0x7F);
		object.hidden = (raw & 0x80) != 0;
		switch (object.type) {
		case ColorObject::Type::Button:
		case ColorObject::Type::Field:
			if (!r.has(at, 10)) { warning = "A color button or field entry is truncated."; return; }
			object.id = r.s16(at);
			object.bevel = r.s16(at + 2);
			object.color.red = r.u16(at + 4);
			object.color.green = r.u16(at + 6);
			object.color.blue = r.u16(at + 8);
			at += 10;
			break;
		case ColorObject::Type::Rectangle:
			if (!r.has(at, 16)) { warning = "A color rectangle entry is truncated."; return; }
			object.rect = Rect{ r.s16(at), r.s16(at + 2), r.s16(at + 4), r.s16(at + 6) };
			object.bevel = r.s16(at + 8);
			object.color.red = r.u16(at + 10);
			object.color.green = r.u16(at + 12);
			object.color.blue = r.u16(at + 14);
			at += 16;
			break;
		case ColorObject::Type::Picture: {
			if (!r.has(at, 11)) { warning = "A color picture entry is truncated."; return; }
			object.rect = Rect{ r.s16(at), r.s16(at + 2), r.s16(at + 4), r.s16(at + 6) };
			object.transparent = r.u8(at + 8) != 0;
			const size_t length = r.u8(at + 9);
			if (!r.has(at + 10, length)) { warning = "A color picture name is truncated."; return; }
			const Bytes name = r.bytes(at + 10, length);
			object.picture.assign(name.begin(), name.end());
			at += 10 + length;
			break;
		}
		default:
			warning = "An unknown AddColor object was skipped.";
			return;
		}
		out.push_back(std::move(object));
	}
}

void loadColorResources(Stack &stack) {
	for (const Resource &resource : stack.resources.all()) {
		if (resource.type != fourCC("HCcd") && resource.type != fourCC("HCbg")) continue;
		std::vector<ColorObject> objects;
		std::string warning;
		readColorObjects(resource.data, objects, warning);
		if (!warning.empty()) {
			stack.warnings.push_back("Color resource " + std::to_string(resource.id) + ": " + warning);
		}
		if (resource.type == fourCC("HCcd")) {
			stack.colorCards[resource.id] = std::move(objects);
		} else {
			stack.colorBackgrounds[resource.id] = std::move(objects);
		}
	}
}

void put16(Bytes &out, uint32_t value) {
	out.push_back(uint8_t(value >> 8));
	out.push_back(uint8_t(value));
}

Bytes writeColorObjects(const std::vector<ColorObject> &objects) {
	Bytes out;
	for (const ColorObject &object : objects) {
		out.push_back(uint8_t(uint8_t(object.type) | (object.hidden ? 0x80 : 0)));
		switch (object.type) {
		case ColorObject::Type::Button:
		case ColorObject::Type::Field:
			put16(out, uint32_t(uint16_t(object.id)));
			put16(out, uint32_t(uint16_t(object.bevel)));
			put16(out, object.color.red);
			put16(out, object.color.green);
			put16(out, object.color.blue);
			break;
		case ColorObject::Type::Rectangle:
			put16(out, uint32_t(uint16_t(object.rect.top)));
			put16(out, uint32_t(uint16_t(object.rect.left)));
			put16(out, uint32_t(uint16_t(object.rect.bottom)));
			put16(out, uint32_t(uint16_t(object.rect.right)));
			put16(out, uint32_t(uint16_t(object.bevel)));
			put16(out, object.color.red);
			put16(out, object.color.green);
			put16(out, object.color.blue);
			break;
		case ColorObject::Type::Picture:
			put16(out, uint32_t(uint16_t(object.rect.top)));
			put16(out, uint32_t(uint16_t(object.rect.left)));
			put16(out, uint32_t(uint16_t(object.rect.bottom)));
			put16(out, uint32_t(uint16_t(object.rect.right)));
			out.push_back(object.transparent ? 1 : 0);
			out.push_back(uint8_t(std::min<size_t>(object.picture.size(), 255)));
			out.insert(out.end(), object.picture.begin(),
				object.picture.begin() + std::min<size_t>(object.picture.size(), 255));
			break;
		}
	}
	return out;
}

} // namespace

uint8_t stackPatternRow(const Stack &stack, int pattern, int row) {
	pattern = std::clamp(pattern, 1, 40);
	row = std::clamp(row, 0, 7);
	const auto &rows = stack.patterns[size_t(pattern - 1)];
	bool any = false;
	for (int r = 0; r < 8; r++) {
		if (rows[size_t(r)] != 0) { any = true; break; }
	}
	if (any) return rows[size_t(row)];
	static const uint8_t base[8][8] = {
		{ 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 }, /* white */
		{ 0x80, 0x00, 0x08, 0x00, 0x80, 0x00, 0x08, 0x00 }, /* sparse dots */
		{ 0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55 }, /* 50% checker */
		{ 0x88, 0x22, 0x88, 0x22, 0x88, 0x22, 0x88, 0x22 }, /* 25% gray */
		{ 0xDD, 0x77, 0xDD, 0x77, 0xDD, 0x77, 0xDD, 0x77 }, /* 75% gray */
		{ 0x88, 0x88, 0x88, 0x88, 0x88, 0x88, 0x88, 0x88 }, /* vertical lines */
		{ 0xFF, 0x00, 0x00, 0x00, 0xFF, 0x00, 0x00, 0x00 }, /* horizontal lines */
		{ 0xCC, 0xCC, 0x33, 0x33, 0xCC, 0xCC, 0x33, 0x33 }, /* small checks */
	};
	if (pattern == 1) return 0x00;
	if (pattern == 12) return 0xFF;
	if (pattern == 22) return (row & 1) ? 0xAA : 0x55;
	const int p = ((pattern - 1) % 40 + 40) % 40;
	const int idx = p % 8;
	const int group = p / 8;
	uint8_t v = base[idx][(row + group * (idx == 5 || idx == 6 ? 0 : 2)) % 8];
	if (group == 1) v = uint8_t((v >> 1) | (v << 7));
	else if (group == 2) v = uint8_t(~v);
	else if (group == 3) v = uint8_t((v >> 4) | (v << 4));
	else if (group == 4) v = uint8_t(v ^ ((row & 1) ? 0xFF : 0x00));
	if (v == 0x00 && pattern != 1) v = uint8_t(0x80 >> (row % 8));
	return v;
}

void Stack::syncColorResources() {
	resources.removeAll(fourCC("HCcd"));
	resources.removeAll(fourCC("HCbg"));
	for (const auto &[id, objects] : colorCards) {
		if (!objects.empty()) resources.set(fourCC("HCcd"), id, "", writeColorObjects(objects));
	}
	for (const auto &[id, objects] : colorBackgrounds) {
		if (!objects.empty()) resources.set(fourCC("HCbg"), id, "", writeColorObjects(objects));
	}
}

std::unique_ptr<Stack> openStackFile(const std::string &path, MacFile &info, std::string &error,
		const std::string *password) {
	if (!loadMacFile(path, info, error)) {
		return nullptr;
	}
	/* The same transfer markers can fall inside a stack's data fork;
	 * remove them before reading block offsets, scripts and text. */
	cleanInsertedMarkers(info.dataFork);
	if (!looksLikeStack(info.dataFork)) {
		error = info.type == fourCC("STAK") && info.dataFork.empty()
			? "The stack's data fork is missing; only its resource fork was copied."
			: "This isn't a HyperCard stack.";
		return nullptr;
	}
	auto data = std::make_shared<const Bytes>(std::move(info.dataFork));
	info.dataFork.clear();
	auto stack = parseStack(data, error, password);
	if (!stack) {
		return nullptr;
	}
	if (!info.resourceFork.empty()) {
		std::string rsrcError;
		if (!stack->resources.parse(info.resourceFork, rsrcError)) {
			stack->warnings.push_back("Resource fork: " + rsrcError);
		}
		loadColorResources(*stack);
	}
	return stack;
}

} // namespace zaccard
