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
static const int ID_CHAT_SEND   = 6;
static const int ID_SIGNIN_CHAT = 7;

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
	if ((startSelected == i && Multitouch::getFirstActivePointerIdEx() >= 0) ||
	    selectedItem == i) {
		fill((int)x0, y, (int)x1, y + h, 0x809E684F);
	}

	const PlayerDirectoryEntry& p = entries[i];
	const bool isSelf = !selfName.empty() && p.name == selfName;
	const int xx = (int)x0 + 24;

	unsigned int nameColor = p.online ? (isSelf ? 0xff80ff80 : 0xffffb0) : 0xffa0a0a0;
	unsigned int subColor  = p.online ? 0xffcccc90 : 0xff707070;

	std::string title = isSelf ? (p.name + " (you)") : p.name;
	if (p.online) {
		drawString(minecraft->font, title, xx, y + 6, nameColor);
		std::string subtitle = "Playing in " + (p.serverName.empty() ? std::string("a world") : p.serverName);
		std::string modeLabel = capitalizeMode(p.serverMode);
		if (!modeLabel.empty()) subtitle += " (" + modeLabel + ")";
		if (p.locked) subtitle += " - Password";
		drawString(minecraft->font, subtitle, xx, y + 18, subColor);
		std::string badge = "Online";
		int bw = minecraft->font->width(badge);
		drawString(minecraft->font, badge, (int)x1 - 24 - bw, y + 6, 0xff55ff55);
	} else {
		drawString(minecraft->font, title, xx, y + 12, nameColor);
		std::string badge = "Offline";
		int bw = minecraft->font->width(badge);
		drawString(minecraft->font, badge, (int)x1 - 24 - bw, y + 12, 0xff707070);
	}
}

PlayersScreen::PlayersScreen()
:	bBack(ID_BACK, "Back"),
	bTabPlayers(ID_TAB_PLAYERS, "Players"),
	bTabChat(ID_TAB_CHAT, "Chat"),
	bAccount(ID_ACCOUNT, "Sign in"),
	bJoin(ID_JOIN, "Join World"),
	bSend(ID_CHAT_SEND, "Send"),
	bSignInChat(ID_SIGNIN_CHAT, "Sign in to chat"),
	tChatInput(20, ""),
	playersList(NULL),
	_hasAccounts(false),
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
	_chatErrorUntil(0.0)
{
	bJoin.active = false;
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
	buttons.push_back(&bSend);
	buttons.push_back(&bSignInChat);

	_hasAccounts = minecraft->platform()->hasAccounts();
	if (_hasAccounts) {
		_accountName = minecraft->platform()->accountName();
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
	_activeTab = (tab == 1) ? 1 : 0;
	_chatDragging = false;
	_chatScrollVel = 0.0f;

	textBoxes.clear();
	if (_activeTab == 0) {
		tChatInput.loseFocus(minecraft);
		bJoin.visible = true;
		bSend.visible = false;
		bSend.active = false;
		bSignInChat.visible = false;
		bSignInChat.active = false;
	} else {
		bJoin.visible = false;
		bJoin.active = false;
		bool signedIn = !_accountName.empty();
		bSend.visible = signedIn;
		bSend.active = signedIn;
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
}

void PlayersScreen::setupPositions()
{
	const int topH = 24;
	bBack.width = 44;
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
	bJoin.width = width;
	bJoin.height = 26;
	bJoin.x = 0;
	bJoin.y = height - 26;

	// Chat tab bottom bar
	const int barH = 19;
	const int barY = height - 23;
	bSend.width = 44;
	bSend.height = barH;
	bSend.x = width - 4 - bSend.width;
	bSend.y = barY;

	tChatInput.x = 4;
	tChatInput.y = barY;
	tChatInput.w = bSend.x - 3 - tChatInput.x;
	if (tChatInput.w < 60) tChatInput.w = 60;
	tChatInput.h = barH;

	bSignInChat.width = width - 8;
	bSignInChat.height = 22;
	bSignInChat.x = 4;
	bSignInChat.y = height - 24;

	_lastWrapWidth = 0;
	rebuildChatLines();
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
		e.locked     = line.substr(t5 + 1) == "1";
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

	if (_activeTab == 0) {
		bool canJoin = false;
		if (isIndexValid(playersList->selectedItem)) {
			const PlayerDirectoryEntry& sel = playersList->entries[playersList->selectedItem];
			canJoin = sel.online && sel.route != 0;
		}
		bJoin.active = canJoin;
	}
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
			_chatErrorUntil = getTimeS() + 3.5;
		} else if (status == 2) {
			_chatError.clear();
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
		m.text   = line.substr(t4 + 1);
		parsed.push_back(m);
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
		std::string prefix = m.user + ": ";
		int prefixW = f->width(prefix);

		bool isSelf = (!_accountName.empty() && m.user == _accountName);
		unsigned int uColor = isSelf ? 0xff80ff80 : (m.online ? 0xffffd860 : 0xffcccccc);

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
	_chatScroll = 0.0f;
	_chatScrollVel = 0.0f;
	minecraft->soundEngine->playUI("random.click", 1, 1);
}

void PlayersScreen::tick()
{
	if (_hasAccounts) {
		std::string now = minecraft->platform()->accountName();
		if (now != _accountName) {
			_accountName = now;
			bAccount.msg = _accountName.empty() ? "Sign in" : _accountName;
			if (playersList) playersList->selfName = _accountName;
			setTab(_activeTab);
			setupPositions();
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
		if (y >= 26 && y <= height - 26) {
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
	if (_activeTab == 1 && eventKey == Keyboard::KEY_RETURN && tChatInput.focused) {
		submitChat();
		return;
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

	const int px0 = 4;
	const int py0 = 26;
	const int px1 = width - 4;
	const int py1 = height - 26;
	const int lineH = 11;
	const int listTop = py0 + 15;
	const int listBot = py1 - 3;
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
	drawString(font, "Global Chat", px0 + 6, py0 + 3, 0xffffd860);
	char obuf[32];
	if (_onlineCount > 0) {
		snprintf(obuf, sizeof(obuf), "%d online", _onlineCount);
		int ow = font->width(obuf);
		drawString(font, obuf, px1 - 6 - ow, py0 + 3, 0xff55ff55);
	} else {
		snprintf(obuf, sizeof(obuf), "%d players", minecraft->platform()->socialTotalAccounts());
		int ow = font->width(obuf);
		drawString(font, obuf, px1 - 6 - ow, py0 + 3, 0xff888888);
	}
	fill(px0 + 2, py0 + 13, px1 - 2, py0 + 14, 0x60ffffff);

	if (_chatLines.empty()) {
		drawCenteredString(font, "No messages yet. Say hi!", width / 2, (listTop + listBot) / 2 - 4, 0xff999999);
	} else {
		int startY = listBot - totalH + (int)_chatScroll;
		if (totalH < viewH) startY = listTop + 2;

		for (unsigned int i = 0; i < _chatLines.size(); ++i) {
			int ly = startY + (int)i * lineH;
			if (ly < listTop - 1 || ly + 9 > listBot + 1) continue;
			const ChatWrappedLine& wl = _chatLines[i];
			if (wl.isFirst) {
				int x = px0 + 6;
				drawString(font, wl.user, x, ly, wl.userColor);
				int uw = font->width(wl.user);
				drawString(font, wl.body, x + uw, ly, 0xfff0f0f0);
				if (!wl.age.empty()) {
					int aw = font->width(wl.age);
					drawString(font, wl.age, px1 - 6 - aw, ly, 0xff707070);
				}
			} else {
				drawString(font, wl.body, px0 + 12, ly, 0xffe0e0e0);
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
		fill(ex, ey, ex + ew, ey + 11, 0xd0401010);
		drawCenteredString(font, _chatError, width / 2, ey + 2, 0xffff7777);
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

	if (_activeTab == 0 && playersList && playersList->entries.empty()) {
		drawCenteredString(font, "No players yet", width / 2, height / 2 - 4, 0xffa0a0a0);
	}
}

bool PlayersScreen::isInGameScreen()
{
	return false;
}
