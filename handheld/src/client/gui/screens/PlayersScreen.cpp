#include "PlayersScreen.h"
#include "ScreenChooser.h"
#include "AccountScreen.h"
#include "ProgressScreen.h"
#include "ServerPasswordScreen.h"
#include "../Font.h"
#include "../../Minecraft.h"
#include "../../sound/SoundEngine.h"
#include "../../../AppPlatform.h"
#include "../../../platform/time.h"
#include "../../../platform/input/Keyboard.h"
#include "../../../platform/input/Mouse.h"
#include "../../../platform/input/Multitouch.h"
#include "../../../network/RakNetInstance.h"
#include "../../../network/WebRakNetInstance.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>

static const int ID_BACK        = 1;
static const int ID_ACCOUNT     = 2;
static const int ID_JOIN        = 3;
static const int ID_TAB_PLAYERS = 4;
static const int ID_TAB_CHAT    = 5;
static const int ID_CHAT_SEND    = 6;
static const int ID_SIGNIN_CHAT  = 7;
static const int ID_CHAT_MENTION = 8;
static const int ID_MOD_TOGGLE   = 9;
static const int ID_BAN_TOGGLE   = 10;
static const int KEY_TAB_CODE    = 9;

#if defined(__EMSCRIPTEN__)
extern "C" void mcpe_notify_keyboard_sync();
#endif

static std::string capitalizeMode(const std::string& m) {
	if (m == "survival") return "Survival";
	if (m == "creative") return "Creative";
	return m;
}

static std::string formatRelativeAge(long long tsSec) {
	if (tsSec <= 0) return "";
	long long now = (long long)time(NULL);
	long long diff = now - tsSec;
	if (diff < 60) return "now";
	char buf[24];
	if (diff < 3600) {
		snprintf(buf, sizeof(buf), "%lldm", diff / 60);
		return buf;
	}
	if (diff < 86400) {
		snprintf(buf, sizeof(buf), "%lldh", diff / 3600);
		return buf;
	}
	snprintf(buf, sizeof(buf), "%lldd", diff / 86400);
	return buf;
}

void PlayersList::selectStart(int item) {
	startSelected = item;
}

void PlayersList::selectCancel() {
	startSelected = -1;
}

void PlayersList::selectItem(int item, bool doubleClick) {
	(void)doubleClick;
	selectedItem = item;
}

void PlayersList::renderItem(int i, int x, int y, int h, Tesselator& t) {
	(void)x;
	(void)t;
	const PlayerDirectoryEntry& p = entries[i];
	const bool isOwner = ChatMentions::isOwnerName(p.name);
	const bool isMod = !isOwner && p.moderator && !p.banned;
	const bool isSel = (startSelected == i && Multitouch::getFirstActivePointerIdEx() >= 0) ||
	                   selectedItem == i;

	if (isSel) {
		fill((int)x0, y, (int)x1, y + h, 0x809E684F);
	}

	const bool isSelf = !selfName.empty() && ChatMentions::equalsIgnoreCase(p.name, selfName);
	const int xx = (int)x0 + 24;

	unsigned int nameColor = p.banned ? 0xffff6666
	                       : (isOwner ? 0xffffe040
	                       : (isMod ? 0xff55ddff
	                       : (p.online ? (isSelf ? 0xff80ff80 : 0xffffffff) : 0xffa0a0a0)));
	unsigned int subColor  = p.online ? 0xffcccc90 : (isMod ? 0xff55aacc : 0xff707070);

	const bool hasSub = p.online || isMod;
	int nameY = hasSub ? (y + 6) : (y + 12);
	int curX = xx;
	drawString(minecraft->font, p.name, curX, nameY, nameColor);
	curX += minecraft->font->width(p.name);
	if (isMod && p.online) {
		drawString(minecraft->font, " [Mod]", curX, nameY, 0xff44bbdd);
		curX += minecraft->font->width(" [Mod]");
	}
	if (isSelf) {
		drawString(minecraft->font, " (you)", curX, nameY, 0xffaaaaaa);
	}

	if (p.online) {
		std::string subtitle = "Playing in " + (p.serverName.empty() ? std::string("a world") : p.serverName);
		std::string modeLabel = capitalizeMode(p.serverMode);
		if (!modeLabel.empty()) subtitle += " (" + modeLabel + ")";
		if (p.locked) subtitle += " - Password";
		drawString(minecraft->font, subtitle, xx, y + 18, subColor);
	} else if (isMod) {
		drawString(minecraft->font, "Moderator", xx, y + 18, subColor);
	}

	if (p.banned) {
		std::string badge = "Banned";
		int bw = minecraft->font->width(badge);
		drawString(minecraft->font, badge, (int)x1 - 24 - bw, nameY, 0xffff5555);
	} else if (p.online) {
		std::string badge = "Online";
		int bw = minecraft->font->width(badge);
		drawString(minecraft->font, badge, (int)x1 - 24 - bw, y + 6, 0xff55ff55);
	} else {
		std::string badge = "Offline";
		int bw = minecraft->font->width(badge);
		drawString(minecraft->font, badge, (int)x1 - 24 - bw, nameY, 0xff707070);
	}
}

PlayersScreen::PlayersScreen()
:	bBack(ID_BACK, "Back"),
	bTabPlayers(ID_TAB_PLAYERS, "Players"),
	bTabChat(ID_TAB_CHAT, "Chat"),
	bAccount(ID_ACCOUNT, "Sign in"),
	bJoin(ID_JOIN, "Join World"),
	bMod(ID_MOD_TOGGLE, "Make Mod"),
	bBan(ID_BAN_TOGGLE, "Ban"),
	bSend(ID_CHAT_SEND, "Send"),
	bMention(ID_CHAT_MENTION, "@"),
	bSignInChat(ID_SIGNIN_CHAT, "Sign in to chat"),
	tChatInput(20, ""),
	playersList(NULL),
	_hasAccounts(false),
	_isOwner(false),
	_isModerator(false),
	_lastModStatus(0),
	_modNoticeIsError(false),
	_modNoticeUntil(0.0),
	_joining(false),
	_onlineCount(0),
	_activeTab(0),
	_lastWrapWidth(0),
	_chatScroll(0.0f),
	_chatScrollVel(0.0f),
	_chatDragging(false),
	_chatDragLastY(0),
	_chatLastFrameTime(0.0),
	_lastSendStatus(0),
	_chatErrorIsNotice(false),
	_chatErrorUntil(0.0),
	_mentionStripY(0),
	_mentionStripH(0),
	_lastMentionAlertId(0),
	_chatLoadedOnce(false)
{
	bJoin.active = false;
	bMod.active = false;
	bMod.visible = false;
	bBan.active = false;
	bBan.visible = false;
	tChatInput.placeholder = "Message everyone...";
	tChatInput.maxLength = 160;
}

PlayersScreen::~PlayersScreen()
{
	if (minecraft) {
		minecraft->platform()->stopListingPlayers();
		minecraft->platform()->stopLobbyChat();
		if (!_joining)
			minecraft->cancelLocateMultiplayer();
	}
	delete playersList;
}

void PlayersScreen::init()
{
	buttons.push_back(&bBack);
	buttons.push_back(&bTabPlayers);
	buttons.push_back(&bTabChat);
	buttons.push_back(&bJoin);
	buttons.push_back(&bMod);
	buttons.push_back(&bBan);
	buttons.push_back(&bSend);
	buttons.push_back(&bMention);
	buttons.push_back(&bSignInChat);

	_hasAccounts = minecraft->platform()->hasAccounts();
	if (_hasAccounts) {
		_accountName = minecraft->platform()->accountName();
		_isOwner = minecraft->platform()->accountIsAdmin() || ChatMentions::isOwnerName(_accountName);
		_isModerator = !_isOwner && minecraft->platform()->accountIsModerator();
		if (!_accountName.empty())
			bAccount.msg = _accountName;
		int w = minecraft->font->width(bAccount.msg) + 12;
		if (w < 46) w = 46;
		if (w > 84) w = 84;
		bAccount.width = w;
		buttons.push_back(&bAccount);
	}

	minecraft->locateMultiplayer();
	minecraft->platform()->startListingPlayers();
	minecraft->platform()->startLobbyChat();

	playersList = new PlayersList(minecraft, width, height);
	playersList->selfName = _accountName;

	_chatLastFrameTime = getTimeS();
	setTab(_activeTab);
	refreshPlayers();
	refreshChat();
}

void PlayersScreen::removed()
{
	tChatInput.loseFocus(minecraft);
}

void PlayersScreen::setTab(int tab)
{
	const bool wasCompact = isCompactKeyboardScreen();
	_activeTab = (tab == 1) ? 1 : 0;
	_chatDragging = false;
	_chatScrollVel = 0.0f;
	_mentionChips.clear();

	textBoxes.clear();
	if (_activeTab == 0) {
		tChatInput.loseFocus(minecraft);
		bJoin.visible = true;
		bMod.visible = _isOwner;
		bBan.visible = (_isOwner || _isModerator);
		bSend.visible = false;
		bSend.active = false;
		bMention.visible = false;
		bMention.active = false;
		bSignInChat.visible = false;
		bSignInChat.active = false;
		updatePlayerActionButtons();
	} else {
		bJoin.visible = false;
		bJoin.active = false;
		bMod.visible = false;
		bMod.active = false;
		bBan.visible = false;
		bBan.active = false;
		bool signedIn = !_accountName.empty();
		bSend.visible = signedIn;
		bSend.active = signedIn;
		bMention.visible = signedIn;
		bMention.active = signedIn;
		bSignInChat.visible = !signedIn;
		bSignInChat.active = !signedIn;
		if (signedIn) {
			textBoxes.push_back(&tChatInput);
		} else {
			tChatInput.loseFocus(minecraft);
		}
		if (minecraft) minecraft->platform()->markLobbyChatSeen();
		_chatScroll = 0.0f;
	}

	if (minecraft && wasCompact != isCompactKeyboardScreen() && minecraft->width > 1 && minecraft->height > 1) {
		minecraft->setSize(minecraft->width, minecraft->height);
	}
}

void PlayersScreen::setupPositions()
{
	const bool compact = (height < 115);
	const int topH = compact ? 18 : 24;
	bBack.width = compact ? 38 : 44;
	bBack.height = topH;
	bBack.x = 0;
	bBack.y = 0;

	int rightEdge = width;
	if (_hasAccounts) {
		bAccount.height = topH;
		bAccount.x = width - bAccount.width;
		bAccount.y = 0;
		rightEdge = bAccount.x;
	}

	int tabAreaX = bBack.x + bBack.width;
	int tabAreaW = rightEdge - tabAreaX;
	if (tabAreaW < 80) tabAreaW = 80;
	int tabW = tabAreaW / 2;

	bTabPlayers.x = tabAreaX;
	bTabPlayers.y = 0;
	bTabPlayers.width = tabW;
	bTabPlayers.height = topH;

	bTabChat.x = tabAreaX + tabW;
	bTabChat.y = 0;
	bTabChat.width = tabAreaW - tabW;
	bTabChat.height = topH;

	// Players tab bottom bar
	const int pBarY = height - 26;
	const int pBarH = 26;
	if (_isOwner) {
		int gap = 2;
		int joinW = (width - gap * 2) * 34 / 100;
		int modW  = (width - gap * 2) * 36 / 100;
		int banW  = width - joinW - modW - gap * 2;
		bJoin.x = 0;                 bJoin.y = pBarY; bJoin.width = joinW; bJoin.height = pBarH;
		bMod.x  = joinW + gap;       bMod.y  = pBarY; bMod.width  = modW;  bMod.height  = pBarH;
		bBan.x  = bMod.x + modW + gap; bBan.y = pBarY; bBan.width = banW;  bBan.height  = pBarH;
	} else if (_isModerator) {
		int gap = 2;
		int joinW = (width - gap) * 60 / 100;
		int banW  = width - joinW - gap;
		bJoin.x = 0;           bJoin.y = pBarY; bJoin.width = joinW; bJoin.height = pBarH;
		bBan.x  = joinW + gap; bBan.y  = pBarY; bBan.width  = banW;  bBan.height  = pBarH;
		bMod.x  = 0;           bMod.y  = pBarY; bMod.width  = 0;     bMod.height  = pBarH;
	} else {
		bJoin.width = width; bJoin.height = pBarH; bJoin.x = 0; bJoin.y = pBarY;
		bMod.width  = 0;     bMod.height  = pBarH; bMod.x  = 0; bMod.y  = pBarY;
		bBan.width  = 0;     bBan.height  = pBarH; bBan.x  = 0; bBan.y  = pBarY;
	}

	// Chat tab bottom bar: [ @ ] [ tChatInput ] [ Send ]
	const int barH = compact ? 17 : 19;
	const int barY = height - (compact ? 19 : 23);
	bMention.width = compact ? 18 : 20;
	bMention.height = barH;
	bMention.x = 4;
	bMention.y = barY;

	bSend.width = compact ? 40 : 44;
	bSend.height = barH;
	bSend.x = width - 4 - bSend.width;
	bSend.y = barY;

	tChatInput.x = bMention.x + bMention.width + 3;
	tChatInput.y = barY;
	tChatInput.w = bSend.x - 3 - tChatInput.x;
	if (tChatInput.w < 60) tChatInput.w = 60;
	tChatInput.h = barH;

	bSignInChat.width = width - 8;
	bSignInChat.height = compact ? 18 : 22;
	bSignInChat.x = 4;
	bSignInChat.y = height - (compact ? 20 : 24);

	_lastWrapWidth = 0;
	rebuildChatLines();
}

int PlayersScreen::fieldHitAt(int x, int y)
{
	if (_activeTab == 1 && !_accountName.empty()) {
		if (tChatInput.isInside(x, y)) return 1;
		if (bMention.visible && bMention.active &&
		    x >= bMention.x && y >= bMention.y &&
		    x < bMention.x + bMention.width && y < bMention.y + bMention.height) {
			return 1;
		}
		if (tChatInput.focused && !_mentionChips.empty() &&
		    y >= _mentionStripY && y < _mentionStripY + _mentionStripH &&
		    x >= 4 && x < width - 4) {
			return 2;
		}
	}
	return Screen::fieldHitAt(x, y);
}

bool PlayersScreen::focusFieldAt(int x, int y)
{
	if (_activeTab == 1 && !_accountName.empty()) {
		if (tChatInput.isInside(x, y) ||
		    (bMention.visible && bMention.active &&
		     x >= bMention.x && y >= bMention.y &&
		     x < bMention.x + bMention.width && y < bMention.y + bMention.height)) {
			tChatInput.focused = true;
			return true;
		}
	}
	return Screen::focusFieldAt(x, y);
}

void PlayersScreen::setMobileInputText(const std::string& text)
{
	Screen::setMobileInputText(text);
	updateMentionChips();
}

bool PlayersScreen::isIndexValid(int index)
{
	return playersList && index >= 0 && index < playersList->getNumberOfItems();
}

void PlayersScreen::refreshPlayers()
{
	if (!playersList) return;

	minecraft->raknetInstance->getServerList();

	std::string raw = minecraft->platform()->playerRecords();
	std::vector<PlayerDirectoryEntry> parsed;
	int online = 0;

	std::string::size_type pos = 0;
	while (pos < raw.size()) {
		std::string::size_type end = raw.find('\n', pos);
		std::string line = raw.substr(pos, end == std::string::npos ? std::string::npos : end - pos);
		pos = (end == std::string::npos) ? raw.size() : end + 1;
		if (line.empty()) continue;

		std::string::size_type t1 = line.find('\t');
		if (t1 == std::string::npos) continue;
		std::string::size_type t2 = line.find('\t', t1 + 1);
		if (t2 == std::string::npos) continue;
		std::string::size_type t3 = line.find('\t', t2 + 1);
		if (t3 == std::string::npos) continue;
		std::string::size_type t4 = line.find('\t', t3 + 1);
		if (t4 == std::string::npos) continue;
		std::string::size_type t5 = line.find('\t', t4 + 1);
		if (t5 == std::string::npos) continue;

		PlayerDirectoryEntry e;
		e.name       = line.substr(0, t1);
		e.online     = line.substr(t1 + 1, t2 - t1 - 1) == "1";
		e.serverName = line.substr(t2 + 1, t3 - t2 - 1);
		e.serverMode = line.substr(t3 + 1, t4 - t3 - 1);
		e.route      = (unsigned int)strtoul(line.substr(t4 + 1, t5 - t4 - 1).c_str(), NULL, 10);
		std::string::size_type t6 = line.find('\t', t5 + 1);
		if (t6 == std::string::npos) {
			e.locked    = line.substr(t5 + 1) == "1";
			e.moderator = false;
			e.banned    = false;
		} else {
			e.locked = line.substr(t5 + 1, t6 - t5 - 1) == "1";
			std::string::size_type t7 = line.find('\t', t6 + 1);
			if (t7 == std::string::npos) {
				e.moderator = line.substr(t6 + 1) == "1";
				e.banned    = false;
			} else {
				e.moderator = line.substr(t6 + 1, t7 - t6 - 1) == "1";
				e.banned    = line.substr(t7 + 1) == "1";
			}
		}
		if (e.online) online++;
		parsed.push_back(e);
	}

	std::string prevSelectedName;
	if (isIndexValid(playersList->selectedItem))
		prevSelectedName = playersList->entries[playersList->selectedItem].name;

	playersList->entries.swap(parsed);
	_onlineCount = online;

	playersList->selectedItem = -1;
	if (!prevSelectedName.empty()) {
		for (int i = 0; i < (int)playersList->entries.size(); ++i) {
			if (playersList->entries[i].name == prevSelectedName) {
				playersList->selectedItem = i;
				break;
			}
		}
	}

	updatePlayerActionButtons();
}

void PlayersScreen::updatePlayerActionButtons()
{
	if (_activeTab != 0) return;
	bJoin.visible = true;
	bMod.visible = _isOwner;
	bBan.visible = (_isOwner || _isModerator);

	bool canJoin = false;
	bool canMod = false;
	bool canBan = false;
	bMod.msg = "Make Mod";
	bBan.msg = "Ban";

	if (playersList && isIndexValid(playersList->selectedItem)) {
		const PlayerDirectoryEntry& sel = playersList->entries[playersList->selectedItem];
		canJoin = sel.online && sel.route != 0 && !sel.banned;
		const bool selIsOwner = ChatMentions::isOwnerName(sel.name);
		const bool selIsSelf = !_accountName.empty() && ChatMentions::equalsIgnoreCase(sel.name, _accountName);
		if (_isOwner && !selIsOwner && !selIsSelf) {
			bMod.msg = sel.moderator ? "Remove Mod" : "Make Mod";
			canMod = !sel.banned;
			bBan.msg = sel.banned ? "Unban" : "Ban";
			canBan = true;
		} else if (_isModerator && !selIsOwner && !selIsSelf && !sel.moderator) {
			bBan.msg = sel.banned ? "Unban" : "Ban";
			canBan = true;
		}
	}

	bool busy = minecraft && minecraft->platform()->moderationStatus() == 1;
	bJoin.active = canJoin;
	bMod.active  = _isOwner && canMod && !busy;
	bBan.active  = (_isOwner || _isModerator) && canBan && !busy;
}

void PlayersScreen::refreshChat()
{
	if (!minecraft) return;

	int status = minecraft->platform()->lobbyChatSendStatus();
	if (status != _lastSendStatus) {
		_lastSendStatus = status;
		if (status == 3) {
			_chatError = minecraft->platform()->lobbyChatSendError();
			if (_chatError.empty()) _chatError = "Could not send";
			_chatErrorIsNotice = false;
			_chatErrorUntil = getTimeS() + 3.5;
		} else if (status == 2) {
			std::string notice = minecraft->platform()->lobbyChatSendNotice();
			if (!notice.empty()) {
				_chatError = notice;
				_chatErrorIsNotice = true;
				_chatErrorUntil = getTimeS() + 3.5;
			} else {
				_chatError.clear();
			}
		}
	}

	std::string raw = minecraft->platform()->lobbyChatRecords();
	if (raw == _lastChatRaw) {
		if (_activeTab == 1) minecraft->platform()->markLobbyChatSeen();
		return;
	}
	_lastChatRaw = raw;

	std::vector<LobbyChatMessage> parsed;
	std::string::size_type pos = 0;
	while (pos < raw.size()) {
		std::string::size_type end = raw.find('\n', pos);
		std::string line = raw.substr(pos, end == std::string::npos ? std::string::npos : end - pos);
		pos = (end == std::string::npos) ? raw.size() : end + 1;
		if (line.empty()) continue;

		std::string::size_type t1 = line.find('\t');
		if (t1 == std::string::npos) continue;
		std::string::size_type t2 = line.find('\t', t1 + 1);
		if (t2 == std::string::npos) continue;
		std::string::size_type t3 = line.find('\t', t2 + 1);
		if (t3 == std::string::npos) continue;
		std::string::size_type t4 = line.find('\t', t3 + 1);
		if (t4 == std::string::npos) continue;

		LobbyChatMessage m;
		m.id     = atoi(line.substr(0, t1).c_str());
		m.user   = line.substr(t1 + 1, t2 - t1 - 1);
		m.tsSec  = strtoll(line.substr(t2 + 1, t3 - t2 - 1).c_str(), NULL, 10);
		m.online = line.substr(t3 + 1, t4 - t3 - 1) == "1";
		std::string::size_type t5 = line.find('\t', t4 + 1);
		if (t5 == std::string::npos) {
			m.text      = line.substr(t4 + 1);
			m.moderator = false;
		} else {
			m.text      = line.substr(t4 + 1, t5 - t4 - 1);
			m.moderator = line.substr(t5 + 1) == "1";
		}
		parsed.push_back(m);
	}

	int maxId = _lastMentionAlertId;
	bool newMentionMe = false;
	for (unsigned int i = 0; i < parsed.size(); ++i) {
		if (parsed[i].id > maxId) maxId = parsed[i].id;
		if (_chatLoadedOnce && parsed[i].id > _lastMentionAlertId &&
		    !_accountName.empty() &&
		    !ChatMentions::equalsIgnoreCase(parsed[i].user, _accountName) &&
		    ChatMentions::containsMentionOf(parsed[i].text, _accountName)) {
			newMentionMe = true;
		}
	}
	_lastMentionAlertId = maxId;
	_chatLoadedOnce = true;
	if (newMentionMe && minecraft && minecraft->soundEngine) {
		minecraft->soundEngine->playUI("random.pop", 0.75f, 1.25f);
	}

	bool wasNearBottom = (_chatScroll < 14.0f);
	_chatMessages.swap(parsed);
	rebuildChatLines();
	if (wasNearBottom) _chatScroll = 0.0f;
	if (_activeTab == 1) minecraft->platform()->markLobbyChatSeen();
}

void PlayersScreen::rebuildChatLines()
{
	if (!minecraft || !minecraft->font) return;
	int panelW = width - 16;
	if (panelW < 80) panelW = 80;
	_lastWrapWidth = panelW;
	_chatLines.clear();

	Font* f = minecraft->font;
	for (unsigned int i = 0; i < _chatMessages.size(); ++i) {
		const LobbyChatMessage& m = _chatMessages[i];
		std::string age = formatRelativeAge(m.tsSec);
		int ageW = age.empty() ? 0 : (f->width(age) + 6);
		bool isOwner = ChatMentions::isOwnerName(m.user);
		std::string prefix = m.user + ": ";
		int prefixW = f->width(prefix);

		bool isSelf = (!_accountName.empty() && ChatMentions::equalsIgnoreCase(m.user, _accountName));
		bool mentionsSelf = (!_accountName.empty() && ChatMentions::containsMentionOf(m.text, _accountName));
		unsigned int uColor = isOwner ? 0xffffe040 : (m.moderator ? 0xff55ddff : (isSelf ? 0xff80ff80 : (m.online ? 0xfff0f0f0 : 0xffaaaaaa)));

		std::string rest = m.text;
		bool first = true;
		while (!rest.empty() || first) {
			int avail = first ? (panelW - prefixW - ageW) : (panelW - 8);
			if (avail < 36) avail = 36;

			std::string chunk;
			if (f->width(rest) <= avail) {
				chunk = rest;
				rest.clear();
			} else {
				unsigned int cut = 1;
				unsigned int lastSpace = 0;
				while (cut < rest.size() && f->width(rest.substr(0, cut + 1)) <= avail) {
					if (rest[cut] == ' ') lastSpace = cut;
					cut++;
				}
				if (lastSpace > 0) {
					chunk = rest.substr(0, lastSpace);
					rest = rest.substr(lastSpace + 1);
				} else {
					chunk = rest.substr(0, cut);
					rest = rest.substr(cut);
				}
			}

			ChatWrappedLine wl;
			wl.isFirst = first;
			wl.mentionsSelf = mentionsSelf;
			wl.isOwner = isOwner;
			wl.user = first ? prefix : "";
			wl.userColor = uColor;
			wl.body = chunk;
			wl.age = first ? age : "";
			_chatLines.push_back(wl);
			first = false;
		}
	}
}

void PlayersScreen::submitChat()
{
	if (_accountName.empty()) {
		minecraft->setScreen(new AccountScreen(SCREEN_PLAYERS, SCREEN_PLAYERS));
		return;
	}
	std::string msg = tChatInput.text;
	while (!msg.empty() && msg[0] == ' ') msg.erase(0, 1);
	while (!msg.empty() && msg[msg.size() - 1] == ' ') msg.erase(msg.size() - 1, 1);
	if (msg.empty()) return;

	minecraft->platform()->sendLobbyChat(msg);
	tChatInput.text.clear();
	_mentionChips.clear();
#if defined(__EMSCRIPTEN__)
	mcpe_notify_keyboard_sync();
#endif
	_chatScroll = 0.0f;
	_chatScrollVel = 0.0f;
	minecraft->soundEngine->playUI("random.click", 1, 1);
}

void PlayersScreen::updateMentionChips()
{
	_mentionChips.clear();
	_mentionStripY = 0;
	_mentionStripH = 0;
	if (_activeTab != 1 || _accountName.empty() || !tChatInput.focused || !minecraft || !minecraft->font)
		return;

	std::string::size_type atPos = 0;
	std::string prefix;
	if (!ChatMentions::findActiveMention(tChatInput.text, atPos, prefix))
		return;

	std::vector<std::string> onlinePool;
	std::vector<std::string> otherPool;
	if (playersList) {
		for (unsigned int i = 0; i < playersList->entries.size(); ++i) {
			if (playersList->entries[i].online)
				onlinePool.push_back(playersList->entries[i].name);
		}
	}
	// Recent chat participants (newest first) come right after online players
	for (int i = (int)_chatMessages.size() - 1; i >= 0; --i) {
		if (_chatMessages[i].online)
			onlinePool.push_back(_chatMessages[i].user);
		else
			otherPool.push_back(_chatMessages[i].user);
	}
	if (playersList) {
		for (unsigned int i = 0; i < playersList->entries.size(); ++i) {
			if (!playersList->entries[i].online)
				otherPool.push_back(playersList->entries[i].name);
		}
	}

	std::vector<ChatMentions::MentionChip> raw;
	ChatMentions::buildSuggestions(prefix, onlinePool, otherPool, _accountName, raw, 8);
	if (raw.empty()) return;

	const int stripH = 15;
	const int stripY = tChatInput.y - stripH - 2;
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

bool PlayersScreen::applyMentionChip(int index)
{
	if (index < 0 || index >= (int)_mentionChips.size()) return false;
	std::string::size_type atPos = 0;
	std::string prefix;
	if (!ChatMentions::findActiveMention(tChatInput.text, atPos, prefix)) return false;

	ChatMentions::applyMention(tChatInput.text, atPos, _mentionChips[index].name, tChatInput.maxLength);
	tChatInput.setFocus(minecraft);
	_mentionChips.clear();
#if defined(__EMSCRIPTEN__)
	mcpe_notify_keyboard_sync();
#endif
	if (minecraft && minecraft->soundEngine)
		minecraft->soundEngine->playUI("random.click", 1, 1);
	return true;
}

void PlayersScreen::tick()
{
	if (_hasAccounts) {
		std::string now = minecraft->platform()->accountName();
		bool nowOwner = minecraft->platform()->accountIsAdmin() || ChatMentions::isOwnerName(now);
		bool nowMod = !nowOwner && minecraft->platform()->accountIsModerator();
		if (now != _accountName || nowOwner != _isOwner || nowMod != _isModerator) {
			_accountName = now;
			_isOwner = nowOwner;
			_isModerator = nowMod;
			bAccount.msg = _accountName.empty() ? "Sign in" : _accountName;
			if (playersList) playersList->selfName = _accountName;
			setTab(_activeTab);
			setupPositions();
		}
	}

	int mStatus = minecraft->platform()->moderationStatus();
	if (mStatus != _lastModStatus) {
		_lastModStatus = mStatus;
		if (mStatus == 2 || mStatus == 3) {
			_modNotice = minecraft->platform()->moderationMessage();
			_modNoticeIsError = (mStatus == 3);
			_modNoticeUntil = getTimeS() + 3.5;
			minecraft->platform()->clearModerationStatus();
			_lastModStatus = 0;
		}
	}

	refreshPlayers();
	refreshChat();

	// Keep tab labels fresh with online & unread counts
	char buf[48];
	if (_onlineCount > 0)
		snprintf(buf, sizeof(buf), "Players (%d)", _onlineCount);
	else
		snprintf(buf, sizeof(buf), "Players");
	bTabPlayers.msg = buf;

	int unread = (_activeTab == 0) ? minecraft->platform()->socialUnreadChatCount() : 0;
	if (unread > 9)
		snprintf(buf, sizeof(buf), "Chat (9+)");
	else if (unread > 0)
		snprintf(buf, sizeof(buf), "Chat (%d)", unread);
	else
		snprintf(buf, sizeof(buf), "Chat");
	bTabChat.msg = buf;

	if (_activeTab == 0 && playersList)
		playersList->tick();
}

void PlayersScreen::mouseClicked(int x, int y, int buttonNum)
{
	if (_activeTab == 1 && buttonNum == MouseAction::ACTION_LEFT) {
		updateMentionChips();
		for (unsigned int i = 0; i < _mentionChips.size(); ++i) {
			const ChatMentions::MentionChip& c = _mentionChips[i];
			if (x >= c.x && y >= c.y && x < c.x + c.w && y < c.y + c.h) {
				applyMentionChip((int)i);
				return;
			}
		}
		const bool compact = (height < 115);
		const int py0 = compact ? 19 : 26;
		const int py1 = compact ? (height - 21) : (height - 26);
		if (y >= py0 && y <= py1) {
			_chatDragging = true;
			_chatDragLastY = y;
			_chatScrollVel = 0.0f;
			// Clicking the message list blurs the text box cleanly on touch
			tChatInput.loseFocus(minecraft);
			return;
		}
	}
	Screen::mouseClicked(x, y, buttonNum);
}

void PlayersScreen::mouseReleased(int x, int y, int buttonNum)
{
	if (buttonNum == MouseAction::ACTION_LEFT && _chatDragging) {
		_chatDragging = false;
		return;
	}
	Screen::mouseReleased(x, y, buttonNum);
}

void PlayersScreen::mouseWheel(int x, int y, int dy)
{
	if (_activeTab == 0) {
		if (playersList) playersList->handleWheel(x, y, dy);
	} else {
		if (dy > 6) dy = 6;
		if (dy < -6) dy = -6;
		// Scrolling wheel UP (dy > 0) scrolls up into older chat history
		_chatScroll += (float)dy * 12.0f;
		_chatScrollVel += (float)dy * 140.0f;
	}
}

void PlayersScreen::keyPressed(int eventKey)
{
	if (_activeTab == 1 && tChatInput.focused) {
		if (eventKey == Keyboard::KEY_RETURN) {
			submitChat();
			return;
		}
		if (eventKey == KEY_TAB_CODE) {
			updateMentionChips();
			if (!_mentionChips.empty()) {
				applyMentionChip(0);
				return;
			}
		}
	}
	Screen::keyPressed(eventKey);
}

void PlayersScreen::buttonClicked(Button* button)
{
	if (button->id == ID_BACK) {
		minecraft->screenChooser.setScreen(SCREEN_STARTMENU);
		return;
	}
	if (button->id == ID_TAB_PLAYERS) {
		setTab(0);
		return;
	}
	if (button->id == ID_TAB_CHAT) {
		setTab(1);
		return;
	}
	if (_hasAccounts && button->id == ID_ACCOUNT) {
		minecraft->setScreen(new AccountScreen(SCREEN_PLAYERS, SCREEN_PLAYERS));
		return;
	}
	if (button->id == ID_SIGNIN_CHAT) {
		minecraft->setScreen(new AccountScreen(SCREEN_PLAYERS, SCREEN_PLAYERS));
		return;
	}
	if (button->id == ID_CHAT_SEND) {
		submitChat();
		return;
	}
	if (button->id == ID_CHAT_MENTION) {
		if (_accountName.empty()) {
			minecraft->setScreen(new AccountScreen(SCREEN_PLAYERS, SCREEN_PLAYERS));
			return;
		}
		tChatInput.setFocus(minecraft);
		std::string::size_type atPos = 0;
		std::string prefix;
		if (!ChatMentions::findActiveMention(tChatInput.text, atPos, prefix)) {
			if (!tChatInput.text.empty() && tChatInput.text[tChatInput.text.size() - 1] != ' ') {
				if (tChatInput.text.size() + 2 <= tChatInput.maxLength)
					tChatInput.text += " @";
			} else if (tChatInput.text.size() + 1 <= tChatInput.maxLength) {
				tChatInput.text += "@";
			}
		}
		updateMentionChips();
#if defined(__EMSCRIPTEN__)
		mcpe_notify_keyboard_sync();
#endif
		return;
	}

	if (button->id == ID_MOD_TOGGLE && _activeTab == 0 && _isOwner && playersList && isIndexValid(playersList->selectedItem)) {
		const PlayerDirectoryEntry& sel = playersList->entries[playersList->selectedItem];
		if (!ChatMentions::isOwnerName(sel.name) && !sel.banned) {
			minecraft->platform()->moderatePlayer(sel.moderator ? "unmod" : "mod", sel.name);
			updatePlayerActionButtons();
		}
		return;
	}
	if (button->id == ID_BAN_TOGGLE && _activeTab == 0 && (_isOwner || _isModerator) && playersList && isIndexValid(playersList->selectedItem)) {
		const PlayerDirectoryEntry& sel = playersList->entries[playersList->selectedItem];
		if (!ChatMentions::isOwnerName(sel.name) && (_isOwner || !sel.moderator)) {
			minecraft->platform()->moderatePlayer(sel.banned ? "unban" : "ban", sel.name);
			updatePlayerActionButtons();
		}
		return;
	}

	if (button->id == ID_JOIN && _activeTab == 0 && isIndexValid(playersList->selectedItem)) {
		const PlayerDirectoryEntry& sel = playersList->entries[playersList->selectedItem];
		if (!sel.online || sel.route == 0) return;

#if defined(MC_WASM)
		if (_hasAccounts && _accountName.empty()) {
			minecraft->setScreen(new AccountScreen(SCREEN_PLAYERS, SCREEN_PLAYERS));
			return;
		}

		PingedCompatibleServer target;
		target.name = sel.serverName.c_str();
		target.address = mcpeAddressFromRoute(sel.route);
		target.pingTime = 0;
		target.isSpecial = false;
		target.isDedicated = true;
		target.isLocked = sel.locked;
		target.playerCount = 1;
		target.maxPlayers = 16;
		target.mode = sel.serverMode;

		_joining = true;
		if (target.isLocked) {
			minecraft->setScreen(new ServerPasswordScreen(target, sel.route));
			return;
		}
		minecraft->joinMultiplayer(target);
		bJoin.active = false;
		bBack.active = false;
		minecraft->setScreen(new ProgressScreen());
#endif
	}
}

bool PlayersScreen::handleBackEvent(bool isDown)
{
	if (!isDown) {
		minecraft->screenChooser.setScreen(SCREEN_STARTMENU);
	}
	return true;
}

void PlayersScreen::renderChatPanel(int xm, int ym)
{
	(void)xm;
	double now = getTimeS();
	float dt = (float)(now - _chatLastFrameTime);
	_chatLastFrameTime = now;
	if (dt < 0.001f) dt = 0.001f;
	if (dt > 0.1f) dt = 0.1f;

	const bool compact = (height < 115);
	const int px0 = 4;
	const int py0 = compact ? 19 : 26;
	const int px1 = width - 4;
	const int py1 = compact ? (height - 21) : (height - 26);
	const int headerH = compact ? 12 : 15;
	const int lineH = compact ? 10 : 11;
	const int listTop = py0 + headerH;
	const int listBot = py1 - 2;
	const int viewH = listBot - listTop;

	int totalH = (int)_chatLines.size() * lineH;
	float maxScroll = (float)(totalH - viewH);
	if (maxScroll < 0.0f) maxScroll = 0.0f;

	if (_chatDragging) {
		int dy = ym - _chatDragLastY;
		_chatDragLastY = ym;
		if (dy != 0) {
			_chatScroll += (float)dy;
			float instVel = (float)dy / dt;
			_chatScrollVel = _chatScrollVel * 0.45f + instVel * 0.55f;
		}
	} else if (fabs(_chatScrollVel) > 4.0f) {
		_chatScroll += _chatScrollVel * dt;
		_chatScrollVel *= powf(0.05f, dt);
		if (fabs(_chatScrollVel) <= 4.0f) _chatScrollVel = 0.0f;
	}

	if (_chatScroll < 0.0f) { _chatScroll = 0.0f; _chatScrollVel = 0.0f; }
	if (_chatScroll > maxScroll) { _chatScroll = maxScroll; _chatScrollVel = 0.0f; }

	// Native dark MCPE well + 1px border
	fill(px0 - 1, py0 - 1, px1 + 1, py1 + 1, 0xff5a5a5a);
	fill(px0, py0, px1, py1, 0xb8101010);

	// Subtle top status strip inside chat well
	const int hdrY = py0 + (compact ? 2 : 3);
	drawString(font, "Global Chat", px0 + 6, hdrY, 0xffffd860);
	char obuf[32];
	if (_onlineCount > 0) {
		snprintf(obuf, sizeof(obuf), "%d online", _onlineCount);
		int ow = font->width(obuf);
		drawString(font, obuf, px1 - 6 - ow, hdrY, 0xff55ff55);
	} else {
		snprintf(obuf, sizeof(obuf), "%d players", minecraft->platform()->socialTotalAccounts());
		int ow = font->width(obuf);
		drawString(font, obuf, px1 - 6 - ow, hdrY, 0xff888888);
	}
	fill(px0 + 2, py0 + headerH - 2, px1 - 2, py0 + headerH - 1, 0x60ffffff);

	if (_chatLines.empty()) {
		drawCenteredString(font, "No messages yet. Say hi!", width / 2, (listTop + listBot) / 2 - 4, 0xff999999);
	} else {
		int startY = listBot - totalH + (int)_chatScroll;
		if (totalH < viewH) startY = listTop + 2;

		for (unsigned int i = 0; i < _chatLines.size(); ++i) {
			int ly = startY + (int)i * lineH;
			if (ly < listTop - 1 || ly + 8 > listBot + 1) continue;
			const ChatWrappedLine& wl = _chatLines[i];
			if (wl.mentionsSelf) {
				fill(px0 + 2, ly - 1, px1 - 4, ly + 9, 0x36ffd84d);
			}
			if (wl.isFirst) {
				int x = px0 + 6;
				drawString(font, wl.user, x, ly, wl.userColor);
				int uw = font->width(wl.user);
				ChatMentions::drawWithMentions(font, wl.body, x + uw, ly, 0xf0f0f0, _accountName, 255, true);
				if (!wl.age.empty()) {
					int aw = font->width(wl.age);
					drawString(font, wl.age, px1 - 6 - aw, ly, 0xff707070);
				}
			} else {
				ChatMentions::drawWithMentions(font, wl.body, px0 + 12, ly, 0xe0e0e0, _accountName, 255, true);
			}
		}

		// Subtle scrollbar indicator when scrollable
		if (maxScroll > 1.0f) {
			int barTrackH = viewH - 4;
			int thumbH = (int)(barTrackH * ((float)viewH / (float)totalH));
			if (thumbH < 12) thumbH = 12;
			float fracFromTop = 1.0f - (_chatScroll / maxScroll);
			int thumbY = listTop + 2 + (int)(fracFromTop * (barTrackH - thumbH));
			fill(px1 - 3, thumbY, px1 - 1, thumbY + thumbH, 0x90cccccc);
		}
	}

	if (!_chatError.empty() && now < _chatErrorUntil) {
		int ew = font->width(_chatError) + 10;
		int ex = (width - ew) / 2;
		int ey = py1 - 13;
		fill(ex, ey, ex + ew, ey + 11, _chatErrorIsNotice ? 0xd0103820 : 0xd0401010);
		drawCenteredString(font, _chatError, width / 2, ey + 2, _chatErrorIsNotice ? 0xff77ff99 : 0xffff7777);
	}

	// Native @mention picker strip right above the chat bar
	updateMentionChips();
	if (!_mentionChips.empty()) {
		fill(px0 - 1, _mentionStripY - 1, px1 + 1, _mentionStripY + _mentionStripH + 1, 0xff7a7a7a);
		fill(px0, _mentionStripY, px1, _mentionStripY + _mentionStripH, 0xee161616);
		for (unsigned int i = 0; i < _mentionChips.size(); ++i) {
			const ChatMentions::MentionChip& c = _mentionChips[i];
			bool hovered = (xm >= c.x && ym >= c.y && xm < c.x + c.w && ym < c.y + c.h);
			unsigned int border = (i == 0 || hovered) ? 0xffffd84d : 0xff5a5a5a;
			unsigned int bg = hovered ? 0xff464646 : (i == 0 ? 0xff323228 : 0xff262626);
			fill(c.x - 1, c.y, c.x + c.w + 1, c.y + c.h, border);
			fill(c.x, c.y + 1, c.x + c.w, c.y + c.h - 1, bg);
			unsigned int col = c.online ? 0xffffd860 : 0xffcccccc;
			drawString(font, "@" + c.name, c.x + 4, c.y + 3, col);
		}
	}
}

void PlayersScreen::render(int xm, int ym, float a)
{
	renderBackground();

	if (_activeTab == 0) {
		if (playersList) playersList->render(xm, ym, a);
	} else {
		renderChatPanel(xm, ym);
	}

	Screen::render(xm, ym, a);

	// Crisp native gold underline on the active tab so it reads at a glance
	const Touch::TButton& activeBtn = (_activeTab == 0) ? bTabPlayers : bTabChat;
	fill(activeBtn.x + 2, activeBtn.y + activeBtn.height - 2,
	     activeBtn.x + activeBtn.width - 2, activeBtn.y + activeBtn.height, 0xffffd84d);

	if (_activeTab == 0 && !_modNotice.empty() && getTimeS() < _modNoticeUntil) {
		int nw = font->width(_modNotice) + 12;
		int nx = (width - nw) / 2;
		int ny = height - 41;
		fill(nx, ny, nx + nw, ny + 12, _modNoticeIsError ? 0xe0451010 : 0xe0123a22);
		drawCenteredString(font, _modNotice, width / 2, ny + 2, _modNoticeIsError ? 0xffff8080 : 0xff80ff99);
	}

	if (_activeTab == 0 && playersList && playersList->entries.empty()) {
		drawCenteredString(font, "No players yet", width / 2, height / 2 - 4, 0xffa0a0a0);
	}
}

bool PlayersScreen::isInGameScreen()
{
	return false;
}
