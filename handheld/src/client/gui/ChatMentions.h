#ifndef NET_MINECRAFT_CLIENT_GUI__ChatMentions_H__
#define NET_MINECRAFT_CLIENT_GUI__ChatMentions_H__

#include "Font.h"
#include <cctype>
#include <string>
#include <vector>

namespace ChatMentions {

struct MentionChip {
	std::string name;
	bool online;
	int x;
	int y;
	int w;
	int h;
};

inline bool isNameChar(char c) {
	unsigned char uc = (unsigned char)c;
	return std::isalnum(uc) || c == '_' || c == '-';
}

inline std::string toLowerAscii(const std::string& s) {
	std::string out(s);
	for (unsigned int i = 0; i < out.size(); ++i) {
		unsigned char c = (unsigned char)out[i];
		if (c >= 'A' && c <= 'Z') out[i] = (char)(c + ('a' - 'A'));
	}
	return out;
}

inline bool equalsIgnoreCase(const std::string& a, const std::string& b) {
	if (a.size() != b.size()) return false;
	for (unsigned int i = 0; i < a.size(); ++i) {
		unsigned char ca = (unsigned char)a[i];
		unsigned char cb = (unsigned char)b[i];
		if (ca >= 'A' && ca <= 'Z') ca += ('a' - 'A');
		if (cb >= 'A' && cb <= 'Z') cb += ('a' - 'A');
		if (ca != cb) return false;
	}
	return true;
}

inline bool isOwnerName(const std::string& name) {
	return equalsIgnoreCase(name, "luis");
}

// Normalize common UTF-8 punctuation to plain ASCII so the CP437 bitmap font
// renders clean characters instead of mojibake glyphs.
inline std::string sanitizeForBitmapFont(const std::string& in) {
	std::string out;
	out.reserve(in.size());
	const size_t n = in.size();
	for (size_t i = 0; i < n; ++i) {
		unsigned char c = (unsigned char)in[i];
		if (c == 0xC2 && i + 1 < n) {
			unsigned char c1 = (unsigned char)in[i + 1];
			if (c1 == 0xA0) { out.push_back(' '); ++i; continue; }
			if (c1 == 0xB7) { out.push_back('-'); ++i; continue; }
		}
		if (c == 0xE2 && i + 2 < n) {
			unsigned char c1 = (unsigned char)in[i + 1];
			unsigned char c2 = (unsigned char)in[i + 2];
			if (c1 == 0x80) {
				if (c2 == 0x93 || c2 == 0x94) { out.push_back('-'); i += 2; continue; }
				if (c2 == 0x98 || c2 == 0x99) { out.push_back('\''); i += 2; continue; }
				if (c2 == 0x9C || c2 == 0x9D) { out.push_back('"'); i += 2; continue; }
				if (c2 == 0xA2) { out.push_back('-'); i += 2; continue; }
				if (c2 == 0xA6) { out.append("..."); i += 2; continue; }
			}
			if (c1 == 0x86 && c2 == 0x92) { out.append("->"); i += 2; continue; }
		}
		if (c == '\r' || c == '\n' || c == '\t') {
			out.push_back(' ');
		} else if (c >= 32 && c < 127) {
			out.push_back((char)c);
		}
	}
	return out;
}

// Finds an active @prefix token at the end of `text` (ready for autocomplete).
inline bool findActiveMention(const std::string& text, std::string::size_type& outAtPos, std::string& outPrefix) {
	if (text.empty()) return false;
	std::string::size_type i = text.size();
	while (i > 0) {
		char c = text[i - 1];
		if (c == '@') {
			std::string::size_type atPos = i - 1;
			if (atPos == 0 || !isNameChar(text[atPos - 1])) {
				outAtPos = atPos;
				outPrefix = text.substr(atPos + 1);
				return true;
			}
			return false;
		}
		if (!isNameChar(c)) return false;
		--i;
	}
	return false;
}

// Replaces from `atPos` to end with "@<name> " (respecting maxLen).
inline bool applyMention(std::string& text, std::string::size_type atPos, const std::string& name, unsigned int maxLen) {
	if (atPos > text.size() || name.empty()) return false;
	std::string next = text.substr(0, atPos) + "@" + name + " ";
	if (maxLen > 0 && next.size() > maxLen) {
		next = text.substr(0, atPos) + "@" + name;
		if (next.size() > maxLen) next.resize(maxLen);
	}
	text = next;
	return true;
}

inline bool containsMentionOf(const std::string& text, const std::string& selfName) {
	if (selfName.empty() || text.empty()) return false;
	const std::string::size_type n = text.size();
	for (std::string::size_type i = 0; i < n; ++i) {
		if (text[i] != '@') continue;
		if (i > 0 && isNameChar(text[i - 1])) continue;
		std::string::size_type j = i + 1;
		while (j < n && isNameChar(text[j])) ++j;
		if (j > i + 1 && equalsIgnoreCase(text.substr(i + 1, j - i - 1), selfName)) {
			return true;
		}
		i = j - 1;
	}
	return false;
}

inline void buildSuggestions(
	const std::string& prefix,
	const std::vector<std::string>& onlinePool,
	const std::vector<std::string>& otherPool,
	const std::string& selfName,
	std::vector<MentionChip>& out,
	int maxChips
) {
	out.clear();
	std::string lowPrefix = toLowerAscii(prefix);
	std::vector<std::string> seen;

	// Helper pass: matchMode 0 = startsWith, 1 = contains
	for (int matchMode = 0; matchMode < 2 && (int)out.size() < maxChips; ++matchMode) {
		if (matchMode == 1 && lowPrefix.empty()) break;
		for (int selfPass = 0; selfPass < 2 && (int)out.size() < maxChips; ++selfPass) {
			for (int poolIdx = 0; poolIdx < 2 && (int)out.size() < maxChips; ++poolIdx) {
				const std::vector<std::string>& pool = (poolIdx == 0) ? onlinePool : otherPool;
				bool isOnline = (poolIdx == 0);
				for (unsigned int i = 0; i < pool.size() && (int)out.size() < maxChips; ++i) {
					const std::string& cand = pool[i];
					if (cand.empty()) continue;
					bool isSelf = (!selfName.empty() && equalsIgnoreCase(cand, selfName));
					if ((selfPass == 0) == isSelf) continue; // others first, self last

					std::string lowCand = toLowerAscii(cand);
					if (!lowPrefix.empty()) {
						std::string::size_type pos = lowCand.find(lowPrefix);
						if (matchMode == 0) {
							if (pos != 0) continue;
						} else {
							if (pos == std::string::npos || pos == 0) continue;
						}
					}

					bool dup = false;
					for (unsigned int s = 0; s < seen.size(); ++s) {
						if (seen[s] == lowCand) { dup = true; break; }
					}
					if (dup) continue;
					seen.push_back(lowCand);

					MentionChip chip;
					chip.name = cand;
					chip.online = isOnline;
					chip.x = chip.y = chip.w = chip.h = 0;
					out.push_back(chip);
				}
			}
		}
	}
}

inline void drawWithMentions(
	Font* font,
	const std::string& text,
	int x,
	int y,
	unsigned int baseRgb,
	const std::string& selfName,
	int alpha,
	bool shadow
) {
	if (!font || text.empty()) return;
	const unsigned int aMask = ((unsigned int)(alpha & 0xff)) << 24;
	const unsigned int baseCol = (baseRgb & 0x00ffffffu) | aMask;
	const unsigned int selfCol = 0x00ffd84du | aMask;
	const unsigned int otherCol = 0x0066ddffu | aMask;

	int curX = x;
	const std::string::size_type n = text.size();
	std::string::size_type segStart = 0;
	std::string::size_type i = 0;

	while (i < n) {
		if (text[i] == '@' && (i == 0 || !isNameChar(text[i - 1]))) {
			std::string::size_type j = i + 1;
			while (j < n && isNameChar(text[j])) ++j;
			if (j > i + 1) {
				if (i > segStart) {
					std::string plain = text.substr(segStart, i - segStart);
					if (shadow) font->drawShadow(plain, (float)curX, (float)y, (int)baseCol);
					else font->draw(plain, (float)curX, (float)y, (int)baseCol);
					curX += font->width(plain);
				}
				std::string token = text.substr(i, j - i);
				std::string uname = text.substr(i + 1, j - i - 1);
				unsigned int col = (!selfName.empty() && equalsIgnoreCase(uname, selfName)) ? selfCol : otherCol;
				if (shadow) font->drawShadow(token, (float)curX, (float)y, (int)col);
				else font->draw(token, (float)curX, (float)y, (int)col);
				curX += font->width(token);
				segStart = j;
				i = j;
				continue;
			}
		}
		++i;
	}

	if (segStart < n) {
		std::string tail = text.substr(segStart);
		if (shadow) font->drawShadow(tail, (float)curX, (float)y, (int)baseCol);
		else font->draw(tail, (float)curX, (float)y, (int)baseCol);
	}
}

inline bool isOwnerChatLine(const std::string& msg) {
	if (msg.size() > 3 && msg[0] == '<') {
		std::string::size_type closePos = msg.find('>');
		if (closePos != std::string::npos && closePos > 1) {
			return isOwnerName(msg.substr(1, closePos - 1));
		}
	}
	return false;
}

inline void drawChatLine(
	Font* font,
	const std::string& msg,
	int x,
	int y,
	const std::string& selfName,
	int alpha,
	bool shadow
) {
	if (!font || msg.empty()) return;
	const unsigned int aMask = ((unsigned int)(alpha & 0xff)) << 24;
	const unsigned int whiteCol     = 0x00ffffffu | aMask;
	const unsigned int ownerNameCol = 0x00ffe040u | aMask;

	// Styled Mods + Turing channel prefix: "[Mods] Sender: ..."
	if (msg.size() > 7 && msg.compare(0, 7, "[Mods] ") == 0) {
		const unsigned int tagCol    = 0x00d098ffu | aMask;
		const unsigned int turingCol = 0x009ee0ffu | aMask;
		const unsigned int modCol    = 0x00a8f0a8u | aMask;
		int curX = x;
		std::string tag = "[Mods] ";
		if (shadow) font->drawShadow(tag, (float)curX, (float)y, (int)tagCol);
		else font->draw(tag, (float)curX, (float)y, (int)tagCol);
		curX += font->width(tag);
		std::string rest = msg.substr(7);
		std::string::size_type colon = rest.find(':');
		if (colon != std::string::npos && colon > 0 && colon <= 20) {
			std::string sender = rest.substr(0, colon);
			unsigned int sCol = isOwnerName(sender) ? ownerNameCol
				: (equalsIgnoreCase(sender, "Turing") ? turingCol : modCol);
			std::string sTok = sender + ":";
			if (shadow) font->drawShadow(sTok, (float)curX, (float)y, (int)sCol);
			else font->draw(sTok, (float)curX, (float)y, (int)sCol);
			curX += font->width(sTok);
			drawWithMentions(font, rest.substr(colon + 1), curX, y, 0xf2f0fa, selfName, alpha, shadow);
		} else {
			drawWithMentions(font, rest, curX, y, 0xf2f0fa, selfName, alpha, shadow);
		}
		return;
	}

	// Subtle continuation tint for word-wrapped lines
	if (msg.size() > 2 && msg[0] == ' ' && msg[1] == ' ') {
		drawWithMentions(font, msg, x, y, 0xe4e4ee, selfName, alpha, shadow);
		return;
	}

	// Yellow sender name for luis: "<luis> ..."
	if (msg.size() > 3 && msg[0] == '<') {
		std::string::size_type closePos = msg.find('>');
		if (closePos != std::string::npos && closePos > 1) {
			std::string sender = msg.substr(1, closePos - 1);
			if (isOwnerName(sender)) {
				int curX = x;
				if (shadow) font->drawShadow("<", (float)curX, (float)y, (int)whiteCol);
				else font->draw("<", (float)curX, (float)y, (int)whiteCol);
				curX += font->width("<");
				if (shadow) font->drawShadow(sender, (float)curX, (float)y, (int)ownerNameCol);
				else font->draw(sender, (float)curX, (float)y, (int)ownerNameCol);
				curX += font->width(sender);
				if (shadow) font->drawShadow(">", (float)curX, (float)y, (int)whiteCol);
				else font->draw(">", (float)curX, (float)y, (int)whiteCol);
				curX += font->width(">");
				drawWithMentions(font, msg.substr(closePos + 1), curX, y, 0xffffff, selfName, alpha, shadow);
				return;
			}
		}
	}

	drawWithMentions(font, msg, x, y, 0xffffff, selfName, alpha, shadow);
}

} // namespace ChatMentions

#endif /*NET_MINECRAFT_CLIENT_GUI__ChatMentions_H__*/
