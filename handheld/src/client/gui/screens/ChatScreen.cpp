#include "ChatScreen.h"
#include "InBedScreen.h"
#include "../Gui.h"
#include "../Font.h"
#include "../../Minecraft.h"
#include "../../player/LocalPlayer.h"
#include "../../sound/SoundEngine.h"
#include "../../../world/level/Level.h"
#include "../../../world/entity/player/Player.h"
#include "../../User.h"
#include "../../../AppPlatform.h"
#include "../../../platform/time.h"
#include "../../../platform/input/Keyboard.h"
#include "../../../platform/input/Mouse.h"
#include "../../../network/RakNetInstance.h"
#include "../../../network/packet/MessagePacket.h"

static const int ID_CHAT_SEND    = 1;
static const int ID_CHAT_CLOSE   = 2;
static const int ID_CHAT_MENTION = 3;
static const int KEY_TAB_CODE    = 9;

#if defined(__EMSCRIPTEN__)
extern "C" void mcpe_notify_keyboard_sync();
#endif

ChatScreen::ChatScreen(const std::string& initialText)
:	tInput(10, initialText),
	bMention(ID_CHAT_MENTION, "@"),
	bSend(ID_CHAT_SEND, "Send"),
	bClose(ID_CHAT_CLOSE, "X"),
	_openedAt(0.0),
	_mentionStripY(0),
	_mentionStripH(0),
	_chatDragActive(false),
	_chatDragged(false),
	_chatDragStartY(0),
	_chatDragLastY(0),
	_chatDragAccum(0)
{
	tInput.placeholder = "Type a message...";
	tInput.maxLength = 100;
}

ChatScreen::~ChatScreen()
{
}

void ChatScreen::init()
{
	_openedAt = getTimeS();
	if (minecraft) {
		minecraft->gui.resetChatScroll();
		minecraft->gui.closePlayerList();
	}
	buttons.push_back(&bMention);
	buttons.push_back(&bSend);
	buttons.push_back(&bClose);
	textBoxes.push_back(&tInput);
	tInput.setFocus(minecraft);
}

void ChatScreen::removed()
{
	tInput.loseFocus(minecraft);
}

void ChatScreen::setupPositions()
{
	const bool touch = minecraft && minecraft->useTouchscreen();
	const int barH = touch ? 22 : 18;
	const int y = height - barH - 4;
	const int closeW = touch ? 22 : 18;
	const int sendW = touch ? 46 : 40;
	const int gap = 3;

	bClose.width = closeW;
	bClose.height = barH;
	bClose.x = width - 4 - closeW;
	bClose.y = y;

	bSend.width = sendW;
	bSend.height = barH;
	bSend.x = bClose.x - gap - sendW;
	bSend.y = y;

	const int mentionW = touch ? 22 : 18;
	bMention.width = mentionW;
	bMention.height = barH;
	bMention.x = 4;
	bMention.y = y;

	tInput.x = bMention.x + bMention.width + gap;
	tInput.y = y;
	tInput.w = bSend.x - gap - tInput.x;
	if (tInput.w < 60) tInput.w = 60;
	tInput.h = barH;
}

int ChatScreen::fieldHitAt(int x, int y)
{
	if (tInput.isInside(x, y)) return 1;
	if (x >= bMention.x && y >= bMention.y &&
	    x < bMention.x + bMention.width && y < bMention.y + bMention.height) {
		return 1;
	}
	if ((!_mentionChips.empty() || !_commandChips.empty()) && y >= _mentionStripY && y < _mentionStripY + _mentionStripH &&
	    x >= 4 && x < width - 4) {
		return 2;
	}
	return Screen::fieldHitAt(x, y);
}

bool ChatScreen::focusFieldAt(int x, int y)
{
	if (tInput.isInside(x, y) ||
	    (x >= bMention.x && y >= bMention.y &&
	     x < bMention.x + bMention.width && y < bMention.y + bMention.height)) {
		tInput.focused = true;
		return true;
	}
	return Screen::focusFieldAt(x, y);
}

void ChatScreen::setMobileInputText(const std::string& text)
{
	Screen::setMobileInputText(text);
	updateMentionChips();
}

static bool startsWithICase(const std::string& s, const std::string& pre);

static void appendPlayerCommandChips(
	Minecraft* minecraft,
	const std::string& selfName,
	const std::string& head,
	const std::string& curTok,
	bool includeSelf,
	std::vector<CommandChip>& raw)
{
	std::vector<std::string> others;
	bool sawSelf = false;
	if (minecraft && minecraft->level) {
		for (unsigned int i = 0; i < minecraft->level->players.size(); ++i) {
			Player* p = minecraft->level->players[i];
			if (!p || p->removed || p->name.empty()) continue;
			if (!selfName.empty() && ChatMentions::equalsIgnoreCase(p->name, selfName)) {
				sawSelf = true;
				continue;
			}
			if (startsWithICase(p->name, curTok))
				others.push_back(p->name);
		}
	}
	for (unsigned int i = 0; i < others.size(); ++i) {
		CommandChip c;
		c.label = others[i];
		c.insertText = head + others[i];
		c.isCommand = false;
		c.x = c.y = c.w = c.h = 0;
		raw.push_back(c);
	}
	if (includeSelf && (sawSelf || !selfName.empty()) && !selfName.empty() && startsWithICase(selfName, curTok)) {
		CommandChip c;
		c.label = selfName;
		c.insertText = head + selfName;
		c.isCommand = false;
		c.x = c.y = c.w = c.h = 0;
		raw.push_back(c);
	}
}

static bool startsWithICase(const std::string& s, const std::string& pre) {
	if (pre.size() > s.size()) return false;
	for (size_t i = 0; i < pre.size(); ++i) {
		char a = s[i], b = pre[i];
		if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
		if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
		if (a != b) return false;
	}
	return true;
}

void ChatScreen::updateMentionChips()
{
	_mentionChips.clear();
	_commandChips.clear();
	_mentionStripY = 0;
	_mentionStripH = 0;
	if (!minecraft || !minecraft->font) return;

	// Slash command & argument autocomplete when input starts with '/'
	if (!tInput.text.empty() && tInput.text[0] == '/') {
		std::string selfName = (minecraft->player && !minecraft->player->name.empty())
			? minecraft->player->name
			: (minecraft->user ? minecraft->user->name : std::string());
		const bool isCreative = minecraft->isCreativeMode();
		const bool isOwner = (minecraft->platform() && minecraft->platform()->accountIsAdmin())
		                  || ChatMentions::isOwnerName(selfName);
		const bool isMod = !isOwner && (minecraft->platform() && minecraft->platform()->accountIsModerator());
		const bool canCreative = isCreative || isOwner || isMod;

		const std::string& txt = tInput.text;
		size_t firstSp = txt.find(' ');

		std::vector<CommandChip> raw;
		if (firstSp == std::string::npos) {
			// Completing command name
			std::string typedVerb = txt.substr(1);
			struct CmdDef { const char* name; bool takesArg; bool needCreative; bool needMod; bool needOwner; };
			static const CmdDef kCmds[] = {
				{ "tp",     true,  true,  false, false },
				{ "spawn",  false, true,  false, false },
				{ "top",    false, true,  false, false },
				{ "time",   true,  true,  false, false },
				{ "day",    false, true,  false, false },
				{ "night",  false, true,  false, false },
				{ "pos",    false, false, false, false },
				{ "list",   false, false, false, false },
				{ "help",   false, false, false, false },
				{ "turing", true,  false, true,  false },
				{ "give",   true,  false, true,  false },
				{ "kick",   true,  false, true,  false },
				{ "ban",    true,  false, true,  false },
				{ "unban",  true,  false, true,  false },
				{ "say",    true,  false, true,  false },
				{ "mod",    true,  false, false, true  },
				{ "unmod",  true,  false, false, true  },
			};
			const size_t nCmds = sizeof(kCmds) / sizeof(kCmds[0]);
			for (size_t i = 0; i < nCmds; ++i) {
				if (kCmds[i].needOwner && !isOwner) continue;
				if (kCmds[i].needMod && !isOwner && !isMod) continue;
				if (kCmds[i].needCreative && !canCreative) continue;
				std::string nm(kCmds[i].name);
				if (!startsWithICase(nm, typedVerb)) continue;
				CommandChip c;
				c.label = "/" + nm;
				c.insertText = "/" + nm + (kCmds[i].takesArg ? " " : "");
				c.isCommand = true;
				c.x = c.y = c.w = c.h = 0;
				raw.push_back(c);
			}
		} else {
			// Completing command argument (last space-separated token)
			std::string verb = txt.substr(1, firstSp - 1);
			size_t lastSp = txt.rfind(' ');
			std::string head = txt.substr(0, lastSp + 1);
			std::string curTok = txt.substr(lastSp + 1);

			// Count how many completed args exist before curTok
			int argIndex = 0;
			size_t k = firstSp;
			while (k < lastSp) {
				while (k < lastSp && txt[k] == ' ') ++k;
				if (k >= lastSp) break;
				argIndex++;
				while (k < lastSp && txt[k] != ' ') ++k;
			}

			if (ChatMentions::equalsIgnoreCase(verb, "tp") && canCreative) {
				if (argIndex == 0 || (argIndex == 1 && (isOwner || isMod))) {
					appendPlayerCommandChips(minecraft, selfName, head, curTok, argIndex == 0 && (isOwner || isMod), raw);
					if (curTok.empty() || curTok[0] == '~') {
						CommandChip c;
						c.label = "~ ~10 ~";
						c.insertText = head + "~ ~10 ~";
						c.isCommand = false;
						c.x = c.y = c.w = c.h = 0;
						raw.push_back(c);
					}
				}
			} else if (ChatMentions::equalsIgnoreCase(verb, "time") && canCreative && argIndex == 0) {
				static const char* kTimes[] = { "day", "noon", "sunset", "night", "midnight" };
				for (size_t i = 0; i < 5; ++i) {
					if (startsWithICase(kTimes[i], curTok)) {
						CommandChip c;
						c.label = kTimes[i];
						c.insertText = head + kTimes[i];
						c.isCommand = false;
						c.x = c.y = c.w = c.h = 0;
						raw.push_back(c);
					}
				}
			} else if ((isOwner || isMod) && ChatMentions::equalsIgnoreCase(verb, "give")) {
				if (argIndex == 0) {
					appendPlayerCommandChips(minecraft, selfName, head, curTok, true, raw);
				} else if (argIndex == 1) {
					static const char* kGiveItems[] = {
						"gold_block", "iron_block", "diamond_block", "diamond", "iron_ingot", "gold_ingot",
						"coal", "cobblestone", "stone", "grass_block", "dirt", "planks", "oak_log", "glass",
						"obsidian", "torch", "chest", "furnace", "bed", "tnt", "shears", "bucket",
						"water_bucket", "lava_bucket", "milk", "wood_door",
						"diamond_sword", "diamond_pickaxe", "diamond_axe", "diamond_shovel", "bow", "arrow",
						"bread", "steak", "wool", "glowstone", "nether_reactor", "bookshelf", "ladder", "sign"
					};
					const size_t nGive = sizeof(kGiveItems) / sizeof(kGiveItems[0]);
					for (size_t i = 0; i < nGive; ++i) {
						if (startsWithICase(kGiveItems[i], curTok)) {
							CommandChip c;
							c.label = kGiveItems[i];
							c.insertText = head + kGiveItems[i] + " ";
							c.isCommand = false;
							c.x = c.y = c.w = c.h = 0;
							raw.push_back(c);
						}
					}
				} else if (argIndex == 2) {
					static const char* kCounts[] = { "1", "4", "16", "64" };
					for (size_t i = 0; i < 4; ++i) {
						if (startsWithICase(kCounts[i], curTok)) {
							CommandChip c;
							c.label = kCounts[i];
							c.insertText = head + kCounts[i];
							c.isCommand = false;
							c.x = c.y = c.w = c.h = 0;
							raw.push_back(c);
						}
					}
				}
			} else if ((isOwner || isMod) && argIndex == 0 &&
			           (ChatMentions::equalsIgnoreCase(verb, "kick") ||
			            ChatMentions::equalsIgnoreCase(verb, "ban") ||
			            (isOwner && (ChatMentions::equalsIgnoreCase(verb, "mod") || ChatMentions::equalsIgnoreCase(verb, "unmod"))))) {
				appendPlayerCommandChips(minecraft, selfName, head, curTok, false, raw);
			}
		}

		if (raw.empty()) return;
		if (raw.size() == 1 && ChatMentions::equalsIgnoreCase(raw[0].insertText, txt)) return;
		const int stripH = 15;
		const int stripY = tInput.y - stripH - 3;
		_mentionStripY = stripY;
		_mentionStripH = stripH;

		int cx = 6;
		const int maxX = width - 6;
		for (unsigned int i = 0; i < raw.size() && _commandChips.size() < 8; ++i) {
			int cw = minecraft->font->width(raw[i].label) + 8;
			if (cx + cw > maxX && !_commandChips.empty()) break;
			if (cx + cw > maxX) cw = maxX - cx;
			if (cw < 16) break;
			CommandChip chip = raw[i];
			chip.x = cx;
			chip.y = stripY + 1;
			chip.w = cw;
			chip.h = stripH - 2;
			_commandChips.push_back(chip);
			cx += cw + 3;
		}
		return;
	}

	std::string::size_type atPos = 0;
	std::string prefix;
	if (!ChatMentions::findActiveMention(tInput.text, atPos, prefix))
		return;

	std::string selfName = (minecraft->player && !minecraft->player->name.empty())
		? minecraft->player->name
		: (minecraft->user ? minecraft->user->name : std::string());

	std::vector<std::string> onlinePool;
	std::vector<std::string> emptyPool;
	if (minecraft->level) {
		for (unsigned int i = 0; i < minecraft->level->players.size(); ++i) {
			Player* p = minecraft->level->players[i];
			if (!p || p->removed || p->name.empty()) continue;
			onlinePool.push_back(p->name);
		}
	}
	if (!selfName.empty()) onlinePool.push_back(selfName);

	std::vector<ChatMentions::MentionChip> raw;
	ChatMentions::buildSuggestions(prefix, onlinePool, emptyPool, selfName, raw, 8);
	if (raw.empty()) return;

	const int stripH = 15;
	const int stripY = tInput.y - stripH - 3;
	_mentionStripY = stripY;
	_mentionStripH = stripH;

	int cx = 6;
	const int maxX = width - 6;
	for (unsigned int i = 0; i < raw.size(); ++i) {
		std::string lbl = "@" + raw[i].name;
		int cw = minecraft->font->width(lbl) + 8;
		if (cx + cw > maxX && !_mentionChips.empty()) break;
		if (cx + cw > maxX) cw = maxX - cx;
		if (cw < 16) break;
		ChatMentions::MentionChip chip = raw[i];
		chip.x = cx;
		chip.y = stripY + 1;
		chip.w = cw;
		chip.h = stripH - 2;
		_mentionChips.push_back(chip);
		cx += cw + 3;
	}
}

bool ChatScreen::applyMentionChip(int index)
{
	if (!_commandChips.empty()) {
		if (index < 0 || index >= (int)_commandChips.size()) return false;
		std::string nextText = _commandChips[index].insertText;
		if (nextText.size() > tInput.maxLength) nextText.resize(tInput.maxLength);
		tInput.text = nextText;
		tInput.setFocus(minecraft);
		updateMentionChips();
#if defined(__EMSCRIPTEN__)
		mcpe_notify_keyboard_sync();
#endif
		if (minecraft && minecraft->soundEngine)
			minecraft->soundEngine->playUI("random.click", 1, 1);
		return true;
	}
	if (index < 0 || index >= (int)_mentionChips.size()) return false;
	std::string::size_type atPos = 0;
	std::string prefix;
	if (!ChatMentions::findActiveMention(tInput.text, atPos, prefix)) return false;

	ChatMentions::applyMention(tInput.text, atPos, _mentionChips[index].name, tInput.maxLength);
	tInput.setFocus(minecraft);
	_mentionChips.clear();
#if defined(__EMSCRIPTEN__)
	mcpe_notify_keyboard_sync();
#endif
	if (minecraft && minecraft->soundEngine)
		minecraft->soundEngine->playUI("random.click", 1, 1);
	return true;
}

void ChatScreen::closeChat()
{
	if (minecraft) minecraft->gui.resetChatScroll();
	tInput.loseFocus(minecraft);
	if (minecraft && minecraft->player && minecraft->player->isSleeping()) {
		minecraft->setScreen(new InBedScreen());
	} else if (minecraft) {
		minecraft->setScreen(NULL);
	}
}

void ChatScreen::submitMessage()
{
	std::string msg = tInput.text;
	while (!msg.empty() && msg[0] == ' ') msg.erase(0, 1);
	while (!msg.empty() && msg[msg.size() - 1] == ' ') msg.erase(msg.size() - 1, 1);

	if (!msg.empty()) {
		std::string sender = (minecraft->player && !minecraft->player->name.empty())
			? minecraft->player->name
			: (minecraft->user ? minecraft->user->name : std::string("Steve"));

		if (minecraft->raknetInstance && !minecraft->raknetInstance->isServer()) {
			MessagePacket packet(msg.c_str());
			minecraft->raknetInstance->send(packet);
		} else {
			std::string formatted = "<" + sender + "> " + msg;
			minecraft->gui.addMessage(formatted);
			if (minecraft->raknetInstance && minecraft->raknetInstance->isServer()) {
				MessagePacket packet(formatted.c_str());
				minecraft->raknetInstance->send(packet);
			}
		}
	}
	closeChat();
}

void ChatScreen::buttonClicked(Button* button)
{
	if (button->id == ID_CHAT_SEND) {
		submitMessage();
	} else if (button->id == ID_CHAT_CLOSE) {
		closeChat();
	} else if (button->id == ID_CHAT_MENTION) {
		tInput.setFocus(minecraft);
		std::string::size_type atPos = 0;
		std::string prefix;
		if (!ChatMentions::findActiveMention(tInput.text, atPos, prefix)) {
			if (!tInput.text.empty() && tInput.text[tInput.text.size() - 1] != ' ') {
				if (tInput.text.size() + 2 <= tInput.maxLength)
					tInput.text += " @";
			} else if (tInput.text.size() + 1 <= tInput.maxLength) {
				tInput.text += "@";
			}
		}
		updateMentionChips();
#if defined(__EMSCRIPTEN__)
		mcpe_notify_keyboard_sync();
#endif
	}
}

void ChatScreen::mouseClicked(int x, int y, int buttonNum)
{
	if (buttonNum == MouseAction::ACTION_LEFT) {
		updateMentionChips();
		for (unsigned int i = 0; i < _commandChips.size(); ++i) {
			const CommandChip& c = _commandChips[i];
			if (x >= c.x && y >= c.y && x < c.x + c.w && y < c.y + c.h) {
				applyMentionChip((int)i);
				return;
			}
		}
		for (unsigned int i = 0; i < _mentionChips.size(); ++i) {
			const ChatMentions::MentionChip& c = _mentionChips[i];
			if (x >= c.x && y >= c.y && x < c.x + c.w && y < c.y + c.h) {
				applyMentionChip((int)i);
				return;
			}
		}
	}
	const int stripH = (minecraft && minecraft->useTouchscreen()) ? 30 : 26;
	if (buttonNum == MouseAction::ACTION_LEFT && y < height - stripH) {
		if (minecraft && minecraft->gui.hitPlayerBadge((int)(x * Gui::GuiScale), (int)(y * Gui::GuiScale))) {
			minecraft->gui.togglePlayerList();
			return;
		}
		_chatDragActive = true;
		_chatDragged = false;
		_chatDragStartY = y;
		_chatDragLastY = y;
		_chatDragAccum = 0;
		return;
	}
	Screen::mouseClicked(x, y, buttonNum);
}

void ChatScreen::mouseReleased(int x, int y, int buttonNum)
{
	if (buttonNum == MouseAction::ACTION_LEFT && _chatDragActive) {
		bool wasDrag = _chatDragged;
		_chatDragActive = false;
		_chatDragged = false;
		const int stripH = (minecraft && minecraft->useTouchscreen()) ? 30 : 26;
		if (!wasDrag && y < height - stripH) {
			closeChat();
		}
		return;
	}
	Screen::mouseReleased(x, y, buttonNum);
}

void ChatScreen::mouseWheel(int x, int y, int dy)
{
	if (minecraft && dy != 0) {
		minecraft->gui.scrollChat(dy > 0 ? 3 : -3);
	}
}

void ChatScreen::keyPressed(int eventKey)
{
	if (eventKey == Keyboard::KEY_RETURN) {
		submitMessage();
		return;
	}
	if (eventKey == Keyboard::KEY_ARROW_UP) {
		if (minecraft) minecraft->gui.scrollChat(2);
		return;
	}
	if (eventKey == Keyboard::KEY_ARROW_DOWN) {
		if (minecraft) minecraft->gui.scrollChat(-2);
		return;
	}
	if (eventKey == KEY_TAB_CODE) {
		updateMentionChips();
		if (!_commandChips.empty() || !_mentionChips.empty()) {
			applyMentionChip(0);
			return;
		}
	}
	if (eventKey == Keyboard::KEY_ESCAPE) {
		closeChat();
		return;
	}
	Screen::keyPressed(eventKey);
}

void ChatScreen::keyboardNewChar(char inputChar)
{
	// Opening chat with 'T' delivers SDL_TEXTINPUT('t') right after SDL_KEYDOWN.
	if (!(minecraft && minecraft->useTouchscreen()) && getTimeS() - _openedAt < 0.08) return;
	Screen::keyboardNewChar(inputChar);
}

bool ChatScreen::handleBackEvent(bool isDown)
{
	if (!isDown) closeChat();
	return true;
}

void ChatScreen::render(int xm, int ym, float a)
{
	if (_chatDragActive && Mouse::isButtonDown(MouseAction::ACTION_LEFT) && ym > -1000) {
		int dy = ym - _chatDragLastY;
		_chatDragLastY = ym;
		if (Mth::abs(ym - _chatDragStartY) >= 5) {
			_chatDragged = true;
		}
		if (_chatDragged && dy != 0 && minecraft) {
			_chatDragAccum += dy;
			int lines = _chatDragAccum / 9;
			if (lines != 0) {
				_chatDragAccum -= lines * 9;
				minecraft->gui.scrollChat(lines);
			}
		}
	}
	// Subtle dark strip behind the input bar so the live world stays visible above.
	const int stripH = (minecraft && minecraft->useTouchscreen()) ? 30 : 26;
	fill(0, height - stripH, width, height, 0x90000000);
	Screen::render(xm, ym, a);

	updateMentionChips();
	if (!_commandChips.empty()) {
		fill(3, _mentionStripY - 1, width - 3, _mentionStripY + _mentionStripH + 1, 0xff7a7a7a);
		fill(4, _mentionStripY, width - 4, _mentionStripY + _mentionStripH, 0xe8161616);
		for (unsigned int i = 0; i < _commandChips.size(); ++i) {
			const CommandChip& c = _commandChips[i];
			bool hovered = (xm >= c.x && ym >= c.y && xm < c.x + c.w && ym < c.y + c.h);
			unsigned int border = (i == 0 || hovered) ? 0xff55ddff : 0xff5a5a5a;
			unsigned int bg = hovered ? 0xff30444a : (i == 0 ? 0xff1e3038 : 0xff262626);
			unsigned int col = c.isCommand ? 0xff77eeff : 0xffffe070;
			fill(c.x - 1, c.y, c.x + c.w + 1, c.y + c.h, border);
			fill(c.x, c.y + 1, c.x + c.w, c.y + c.h - 1, bg);
			drawString(font, c.label, c.x + 4, c.y + 3, col);
		}
	} else if (!_mentionChips.empty()) {
		fill(3, _mentionStripY - 1, width - 3, _mentionStripY + _mentionStripH + 1, 0xff7a7a7a);
		fill(4, _mentionStripY, width - 4, _mentionStripY + _mentionStripH, 0xe8161616);
		for (unsigned int i = 0; i < _mentionChips.size(); ++i) {
			const ChatMentions::MentionChip& c = _mentionChips[i];
			bool hovered = (xm >= c.x && ym >= c.y && xm < c.x + c.w && ym < c.y + c.h);
			unsigned int border = (i == 0 || hovered) ? 0xffffd84d : 0xff5a5a5a;
			unsigned int bg = hovered ? 0xff464646 : (i == 0 ? 0xff323228 : 0xff262626);
			fill(c.x - 1, c.y, c.x + c.w + 1, c.y + c.h, border);
			fill(c.x, c.y + 1, c.x + c.w, c.y + c.h - 1, bg);
			drawString(font, "@" + c.name, c.x + 4, c.y + 3, 0xffffd860);
		}
	}
}
