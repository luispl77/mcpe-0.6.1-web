#include "PlayersScreen.h"
#include "ScreenChooser.h"
#include "AccountScreen.h"
#include "ProgressScreen.h"
#include "ServerPasswordScreen.h"
#include "../Font.h"
#include "../Gui.h"
#include "../../Minecraft.h"
#include "../../renderer/gles.h"
#include "../../sound/SoundEngine.h"
#include "../../../AppPlatform.h"
#include "../../../network/RakNetInstance.h"
#include "../../../platform/input/Keyboard.h"
#include "../../../platform/input/Mouse.h"
#include "../../../platform/input/Multitouch.h"
#include "../../../platform/time.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>

#include "../../../network/WebRakNetInstance.h"

static const int ID_BACK         = 1;
static const int ID_JOIN         = 2;
static const int ID_ACCOUNT      = 3;
static const int ID_TAB_FRIENDS  = 4;
static const int ID_TAB_PLAYERS  = 5;
static const int ID_TAB_CHAT     = 6;
static const int ID_CHAT_SEND    = 7;
static const int ID_SIGNIN_CHAT  = 8;
static const int ID_CHAT_MENTION = 9;
static const int ID_MOD_TOGGLE   = 10;
static const int ID_BAN_TOGGLE   = 11;
static const int ID_MESSAGE      = 12;
static const int ID_FRIEND_ACT   = 13;
static const int ID_DECLINE      = 14;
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
	} else if (friendsMode && p.friendStatus == 2) {
		fill((int)x0, y, (int)x1, y + h, 0x28ffd84d);
	}

	const bool isSelf = !selfName.empty() && ChatMentions::equalsIgnoreCase(p.name, selfName);
	const int xx = (int)x0 + 20;

	unsigned int nameColor = p.banned ? 0xffff6666
	                       : (friendsMode && p.friendStatus == 2 ? 0xffffe060
	                       : (isOwner ? 0xffffe040
	                       : (isMod ? 0xff55ddff
	                       : (p.online ? (isSelf ? 0xff80ff80 : 0xffffffff)
	                       : (p.friendStatus == 1 ? 0xffd0d0d0 : 0xffa0a0a0)))));

	std::string subtitle;
	unsigned int subColor = 0xff707070;
	if (friendsMode && p.friendStatus == 2) {
		subtitle = "Wants to be friends";
		subColor = 0xffffd870;
	} else if (friendsMode && p.friendStatus == 3) {
		subtitle = "Friend request sent";
		subColor = 0xff909090;
	} else if (p.online) {
		if (p.route == 0) {
			subtitle = "In menus";
			subColor = 0xff98e898;
		} else {
			subtitle = "Playing in " + (p.serverName.empty() ? std::string("a world") : p.serverName);
			std::string modeLabel = capitalizeMode(p.serverMode);
			if (!modeLabel.empty()) subtitle += " (" + modeLabel + ")";
			if (p.locked) subtitle += " - Password";
			subColor = 0xffcccc90;
		}
	} else if (isMod) {
		subtitle = "Moderator";
		subColor = 0xff55aacc;
	} else if (friendsMode && p.friendStatus == 1) {
		subtitle = "Friend";
		subColor = 0xff70a870;
	}

	int nameY = !subtitle.empty() ? (y + 6) : (y + 12);
	int curX = xx;
	drawString(minecraft->font, p.name, curX, nameY, nameColor);
	curX += minecraft->font->width(p.name);
	if (isMod && p.online) {
		drawString(minecraft->font, " [Mod]", curX, nameY, 0xff44bbdd);
		curX += minecraft->font->width(" [Mod]");
	}
	if (!friendsMode && !isSelf && !p.banned) {
		if (p.friendStatus == 1) {
			drawString(minecraft->font, " [Friend]", curX, nameY, 0xff66dd66);
			curX += minecraft->font->width(" [Friend]");
		} else if (p.friendStatus == 2) {
			drawString(minecraft->font, " [Req]", curX, nameY, 0xffffd84d);
			curX += minecraft->font->width(" [Req]");
		} else if (p.friendStatus == 3) {
			drawString(minecraft->font, " [Sent]", curX, nameY, 0xff888888);
			curX += minecraft->font->width(" [Sent]");
		}
	}
	if (isSelf) {
		drawString(minecraft->font, " (you)", curX, nameY, 0xffaaaaaa);
	}

	if (!subtitle.empty()) {
		drawString(minecraft->font, subtitle, xx, y + 18, subColor);
	}

	const int rightX = (int)x1 - 20;
	if (p.banned) {
		std::string badge = "Banned";
		int bw = minecraft->font->width(badge);
		drawString(minecraft->font, badge, rightX - bw, nameY, 0xffff5555);
	} else if (friendsMode && p.friendStatus == 2) {
		std::string badge = "Request";
		int bw = minecraft->font->width(badge);
		drawString(minecraft->font, badge, rightX - bw, y + 6, 0xffffd84d);
	} else if (friendsMode && p.friendStatus == 3) {
		std::string badge = "Pending";
		int bw = minecraft->font->width(badge);
		drawString(minecraft->font, badge, rightX - bw, y + 6, 0xff909090);
	} else if (p.online) {
		std::string badge = "Online";
		int bw = minecraft->font->width(badge);
		drawString(minecraft->font, badge, rightX - bw, y + 6, 0xff55ff55);
		if (p.dmUnread) {
			std::string dm = "New DM";
			int dw = minecraft->font->width(dm);
			drawString(minecraft->font, dm, rightX - dw, y + 18, 0xff55ffff);
		}
	} else {
		if (p.dmUnread) {
			std::string dm = "New DM";
			int dw = minecraft->font->width(dm);
			drawString(minecraft->font, dm, rightX - dw, y + 6, 0xff55ffff);
			std::string off = "Offline";
			int ow = minecraft->font->width(off);
			drawString(minecraft->font, off, rightX - ow, y + 18, 0xff707070);
		} else {
			std::string badge = "Offline";
			int bw = minecraft->font->width(badge);
			drawString(minecraft->font, badge, rightX - bw, nameY, 0xff707070);
		}
	}
}

PlayersScreen::PlayersScreen()
:	bBack(ID_BACK, "Back"),
	bTabFriends(ID_TAB_FRIENDS, "Friends"),
	bTabPlayers(ID_TAB_PLAYERS, "Players"),
	bTabChat(ID_TAB_CHAT, "Chat"),
	bAccount(ID_ACCOUNT, "Sign in"),
	bJoin(ID_JOIN, "Join World"),
	bMessage(ID_MESSAGE, "Message"),
	bFriend(ID_FRIEND_ACT, "Add Friend"),
	bDecline(ID_DECLINE, "Decline"),
	bMod(ID_MOD_TOGGLE, "Mod"),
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
	_lastFriendStatus(0),
	_modNoticeIsError(false),
	_modNoticeUntil(0.0),
	_joining(false),
	_onlineCount(0),
	_pendingFriendCount(0),
	_activeTab(1),
	_lastWrapWidth(0),
	_chatScroll(0.0f),
	_chatScrollVel(0.0f),
	_chatDragging(false),
	_chatDragPointerId(-1),
	_chatDragLastY(0.0f),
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
	bMessage.active = false;
	bMessage.visible = false;
	bFriend.active = false;
	bFriend.visible = false;
	bDecline.active = false;
	bDecline.visible = false;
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
		minecraft->platform()->closeDm();
		if (!_joining)
			minecraft->cancelLocateMultiplayer();
	}
	delete playersList;
}

void PlayersScreen::init()
{
	buttons.push_back(&bBack);
	buttons.push_back(&bTabFriends);
	buttons.push_back(&bTabPlayers);
	buttons.push_back(&bTabChat);
	buttons.push_back(&bJoin);
	buttons.push_back(&bMessage);
	buttons.push_back(&bFriend);
	buttons.push_back(&bDecline);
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
		int w = minecraft->font->width(bAccount.msg) + 10;
		if (w < 42) w = 42;
		if (w > 74) w = 74;
		bAccount.width = w;
		buttons.push_back(&bAccount);
	}

	minecraft->locateMultiplayer();
	minecraft->platform()->startListingPlayers();
	minecraft->platform()->startLobbyChat();

	playersList = new PlayersList(minecraft, width, height);
	playersList->selfName = _accountName;

	// Default to Friends when signed in, Players when signed out.
	_activeTab = _accountName.empty() ? 1 : 0;

	_chatLastFrameTime = getTimeS();
	setTab(_activeTab);
	refreshDmThreads();
	refreshPlayers();
	refreshChat();
}

void PlayersScreen::removed()
{
	tChatInput.loseFocus(minecraft);
}

void PlayersScreen::openModChat()
{
	if (!_isOwner && !_isModerator) return;
	_dmPeer = "#mods";
	_lastChatRaw.clear();
	_chatMessages.clear();
	_chatLines.clear();
	_chatScroll = 0.0f;
	_chatScrollVel = 0.0f;
	tChatInput.maxLength = 300;
	tChatInput.placeholder = "Message Mods & Turing...";
	if (minecraft) {
		minecraft->platform()->closeDm();
		minecraft->platform()->markModChatSeen();
	}
	setTab(2);
	setupPositions();
	refreshChat();
}

void PlayersScreen::openDmWith(const std::string& peer)
{
	if (peer.empty()) return;
	if (_accountName.empty()) {
		minecraft->setScreen(new AccountScreen(SCREEN_PLAYERS, SCREEN_PLAYERS));
		return;
	}
	_dmPeer = peer;
	_lastChatRaw.clear();
	_chatMessages.clear();
	_chatLines.clear();
	_chatScroll = 0.0f;
	_chatScrollVel = 0.0f;
	tChatInput.maxLength = 160;
	tChatInput.placeholder = "Message " + peer + "...";
	if (minecraft) minecraft->platform()->openDm(peer);
	setTab(2);
	setupPositions();
	refreshDmThreads();
	refreshChat();
}

void PlayersScreen::closeDmConversation()
{
	if (_dmPeer.empty()) return;
	_dmPeer.clear();
	_lastChatRaw.clear();
	_chatMessages.clear();
	_chatLines.clear();
	_chatScroll = 0.0f;
	_chatScrollVel = 0.0f;
	tChatInput.maxLength = 160;
	tChatInput.placeholder = "Message everyone...";
	if (minecraft) {
		minecraft->platform()->closeDm();
		minecraft->platform()->markLobbyChatSeen();
	}
	setTab(2);
	setupPositions();
	refreshChat();
}

void PlayersScreen::setTab(int tab)
{
	const bool wasCompact = isCompactKeyboardScreen();
	if (tab < 0 || tab > 2) tab = 1;
	_activeTab = tab;
	_chatDragging = false;
	_chatDragPointerId = -1;
	_chatScrollVel = 0.0f;
	_mentionChips.clear();

	textBoxes.clear();
	if (_activeTab == 0 || _activeTab == 1) {
		tChatInput.loseFocus(minecraft);
		if (playersList) {
			playersList->friendsMode = (_activeTab == 0);
			playersList->selectedItem = -1;
			playersList->startSelected = -1;
		}
		bSend.visible = false;
		bSend.active = false;
		bMention.visible = false;
		bMention.active = false;
		bSignInChat.visible = false;
		bSignInChat.active = false;
		refreshPlayers();
		updatePlayerActionButtons();
	} else {
		bJoin.visible = false;     bJoin.active = false;
		bMessage.visible = false;  bMessage.active = false;
		bFriend.visible = false;   bFriend.active = false;
		bDecline.visible = false;  bDecline.active = false;
		bMod.visible = false;      bMod.active = false;
		bBan.visible = false;      bBan.active = false;
		bool signedIn = !_accountName.empty();
		bool inDm = !_dmPeer.empty();
		bSend.visible = signedIn;
		bSend.active = signedIn;
		bMention.visible = signedIn && !inDm;
		bMention.active = signedIn && !inDm;
		bSignInChat.visible = !signedIn;
		bSignInChat.active = !signedIn;
		bSignInChat.msg = "Sign in to chat";
		if (signedIn) {
			textBoxes.push_back(&tChatInput);
		} else {
			tChatInput.loseFocus(minecraft);
		}
		if (minecraft) {
			if (isModChat()) minecraft->platform()->markModChatSeen();
			else if (!inDm)  minecraft->platform()->markLobbyChatSeen();
		}
		_chatScroll = 0.0f;
		tChatInput.maxLength = isModChat() ? 300 : 160;
		tChatInput.placeholder = isModChat() ? "Message Mods & Turing..." : (inDm ? ("Message " + _dmPeer + "...") : "Message everyone...");
		refreshDmThreads();
		rebuildDmChips();
		refreshChat();
	}

	if (minecraft && wasCompact != isCompactKeyboardScreen() && minecraft->width > 1 && minecraft->height > 1) {
		minecraft->setSize(minecraft->width, minecraft->height);
	}
}

void PlayersScreen::layoutBottomActionBar()
{
	const int pBarY = height - 26;
	const int pBarH = 26;
	const int gap = 2;

	// Hide everything first, then place only visible action buttons cleanly
	bJoin.x = 0;    bJoin.y = pBarY;    bJoin.width = 0;    bJoin.height = pBarH;
	bMessage.x = 0; bMessage.y = pBarY; bMessage.width = 0; bMessage.height = pBarH;
	bFriend.x = 0;  bFriend.y = pBarY;  bFriend.width = 0;  bFriend.height = pBarH;
	bDecline.x = 0; bDecline.y = pBarY; bDecline.width = 0; bDecline.height = pBarH;
	bMod.x = 0;     bMod.y = pBarY;     bMod.width = 0;     bMod.height = pBarH;
	bBan.x = 0;     bBan.y = pBarY;     bBan.width = 0;     bBan.height = pBarH;

	if (_activeTab == 2) return;

	if (_activeTab == 0) {
		if (_accountName.empty()) {
			bSignInChat.visible = true;
			bSignInChat.active = true;
			bSignInChat.msg = "Sign in to use Friends";
			bSignInChat.x = 0; bSignInChat.y = pBarY; bSignInChat.width = width; bSignInChat.height = pBarH;
			bJoin.visible = bMessage.visible = bFriend.visible = bDecline.visible = bMod.visible = bBan.visible = false;
			return;
		}
		bSignInChat.visible = false;
		bSignInChat.active = false;
		bMod.visible = false;
		bBan.visible = false;

		int selStatus = 0;
		if (playersList && isIndexValid(playersList->selectedItem))
			selStatus = playersList->entries[playersList->selectedItem].friendStatus;

		if (selStatus == 2) {
			// Incoming friend request: [ Accept ] [ Decline ]
			bJoin.visible = false;
			bMessage.visible = false;
			bFriend.visible = true;
			bDecline.visible = true;
			int w1 = (width - gap) / 2;
			bFriend.x = 0;        bFriend.width = w1;
			bDecline.x = w1 + gap; bDecline.width = width - w1 - gap;
		} else if (selStatus == 3) {
			// Outgoing request: [ Cancel Request ]
			bJoin.visible = false;
			bMessage.visible = false;
			bDecline.visible = false;
			bFriend.visible = true;
			bFriend.x = 0; bFriend.width = width;
		} else {
			// Friend (or no selection): [ Join World ] [ Message ] [ Remove ]
			bDecline.visible = false;
			bJoin.visible = true;
			bMessage.visible = true;
			bFriend.visible = true;
			int joinW = (width - gap * 2) * 36 / 100;
			int msgW  = (width - gap * 2) * 36 / 100;
			int remW  = width - joinW - msgW - gap * 2;
			bJoin.x = 0;                  bJoin.width = joinW;
			bMessage.x = joinW + gap;     bMessage.width = msgW;
			bFriend.x = bMessage.x + msgW + gap; bFriend.width = remW;
		}
		return;
	}

	// Tab 1: Players
	bSignInChat.visible = false;
	bSignInChat.active = false;
	bDecline.visible = false;
	bJoin.visible = true;

	if (_accountName.empty()) {
		bMessage.visible = false;
		bFriend.visible = false;
		bMod.visible = false;
		bBan.visible = false;
		bJoin.x = 0; bJoin.width = width;
		return;
	}

	bMessage.visible = true;
	bFriend.visible = true;
	if (_isOwner) {
		bMod.visible = true;
		bBan.visible = true;
		int avail = width - gap * 4;
		int wJoin = avail * 18 / 100;
		int wMsg  = avail * 16 / 100;
		int wFr   = avail * 26 / 100;
		int wMod  = avail * 20 / 100;
		int wBan  = avail - wJoin - wMsg - wFr - wMod;
		int cx = 0;
		bJoin.x = cx;    bJoin.width = wJoin;    cx += wJoin + gap;
		bMessage.x = cx; bMessage.width = wMsg;  cx += wMsg + gap;
		bFriend.x = cx;  bFriend.width = wFr;    cx += wFr + gap;
		bMod.x = cx;     bMod.width = wMod;      cx += wMod + gap;
		bBan.x = cx;     bBan.width = wBan;
	} else if (_isModerator) {
		bMod.visible = false;
		bBan.visible = true;
		int avail = width - gap * 3;
		int wJoin = avail * 24 / 100;
		int wMsg  = avail * 22 / 100;
		int wFr   = avail * 30 / 100;
		int wBan  = avail - wJoin - wMsg - wFr;
		int cx = 0;
		bJoin.x = cx;    bJoin.width = wJoin;    cx += wJoin + gap;
		bMessage.x = cx; bMessage.width = wMsg;  cx += wMsg + gap;
		bFriend.x = cx;  bFriend.width = wFr;    cx += wFr + gap;
		bBan.x = cx;     bBan.width = wBan;
	} else {
		bMod.visible = false;
		bBan.visible = false;
		int avail = width - gap * 2;
		int wJoin = avail * 34 / 100;
		int wMsg  = avail * 30 / 100;
		int wFr   = avail - wJoin - wMsg;
		bJoin.x = 0;                  bJoin.width = wJoin;
		bMessage.x = wJoin + gap;     bMessage.width = wMsg;
		bFriend.x = bMessage.x + wMsg + gap; bFriend.width = wFr;
	}
}

void PlayersScreen::setupPositions()
{
	const bool compact = (height < 115);
	const int topH = compact ? 18 : 24;
	bBack.width = compact ? 34 : 40;
	bBack.height = topH;
	bBack.x = 0;
	bBack.y = 0;

	int rightEdge = width;
	if (_hasAccounts) {
		int aw = minecraft->font->width(bAccount.msg) + 10;
		if (aw < 42) aw = 42;
		if (aw > 74) aw = 74;
		bAccount.width = aw;
		bAccount.height = topH;
		bAccount.x = width - bAccount.width;
		bAccount.y = 0;
		rightEdge = bAccount.x;
	}

	int tabAreaX = bBack.x + bBack.width;
	int tabAreaW = rightEdge - tabAreaX;
	if (tabAreaW < 105) tabAreaW = 105;
	int t1 = tabAreaW / 3;
	int t2 = tabAreaW / 3;
	int t3 = tabAreaW - t1 - t2;

	bTabFriends.x = tabAreaX;          bTabFriends.y = 0; bTabFriends.width = t1; bTabFriends.height = topH;
	bTabPlayers.x = tabAreaX + t1;     bTabPlayers.y = 0; bTabPlayers.width = t2; bTabPlayers.height = topH;
	bTabChat.x    = tabAreaX + t1 + t2; bTabChat.y   = 0; bTabChat.width    = t3; bTabChat.height    = topH;



	layoutBottomActionBar();

	// Chat tab bottom bar: [ @ ] [ tChatInput ] [ Send ]  (in DM: [ tChatInput ] [ Send ])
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

	int inputLeft = (!_dmPeer.empty()) ? 4 : (bMention.x + bMention.width + 3);
	tChatInput.x = inputLeft;
	tChatInput.y = barY;
	tChatInput.w = bSend.x - 3 - tChatInput.x;
	if (tChatInput.w < 60) tChatInput.w = 60;
	tChatInput.h = barH;

	if (_activeTab == 2) {
		bSignInChat.width = width - 8;
		bSignInChat.height = compact ? 18 : 22;
		bSignInChat.x = 4;
		bSignInChat.y = height - (compact ? 20 : 24);
	}

	rebuildDmChips();
	_lastWrapWidth = 0;
	rebuildChatLines();
}

int PlayersScreen::fieldHitAt(int x, int y)
{
	if (_activeTab == 2 && !_accountName.empty()) {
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
	if (_activeTab == 2 && !_accountName.empty()) {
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

static int friendOrderRank(const PlayerDirectoryEntry& e) {
	if (e.friendStatus == 2) return 0; // incoming requests first
	if (e.friendStatus == 1 && e.online) return 1; // online friends
	if (e.friendStatus == 1) return 2; // offline friends
	return 3; // outgoing pending requests
}

static bool compareFriendEntries(const PlayerDirectoryEntry& a, const PlayerDirectoryEntry& b) {
	int ra = friendOrderRank(a);
	int rb = friendOrderRank(b);
	if (ra != rb) return ra < rb;
	if (a.dmUnread != b.dmUnread) return a.dmUnread;
	return a.name < b.name;
}

void PlayersScreen::refreshPlayers()
{
	if (!playersList) return;

	minecraft->raknetInstance->getServerList();

	std::string raw = minecraft->platform()->playerRecords();
	std::vector<PlayerDirectoryEntry> allParsed;
	int online = 0;
	int pendingIn = 0;

	std::string::size_type pos = 0;
	while (pos < raw.size()) {
		std::string::size_type end = raw.find('\n', pos);
		std::string line = raw.substr(pos, end == std::string::npos ? std::string::npos : end - pos);
		pos = (end == std::string::npos) ? raw.size() : end + 1;
		if (line.empty()) continue;

		std::vector<std::string> cols;
		std::string::size_type cpos = 0;
		while (true) {
			std::string::size_type tab = line.find('\t', cpos);
			if (tab == std::string::npos) {
				cols.push_back(line.substr(cpos));
				break;
			}
			cols.push_back(line.substr(cpos, tab - cpos));
			cpos = tab + 1;
		}
		if (cols.size() < 6) continue;

		PlayerDirectoryEntry e;
		e.name         = cols[0];
		e.online       = (cols[1] == "1");
		e.serverName   = cols[2];
		e.serverMode   = cols[3];
		e.route        = (unsigned int)strtoul(cols[4].c_str(), NULL, 10);
		e.locked       = (cols[5] == "1");
		e.moderator    = (cols.size() > 6 && cols[6] == "1");
		e.banned       = (cols.size() > 7 && cols[7] == "1");
		e.friendStatus = (cols.size() > 8) ? atoi(cols[8].c_str()) : 0;
		e.dmUnread     = (cols.size() > 9 && cols[9] == "1");
		if (e.online) online++;
		if (e.friendStatus == 2) pendingIn++;
		allParsed.push_back(e);
	}
	_onlineCount = online;
	int platPending = minecraft->platform()->socialPendingFriendCount();
	_pendingFriendCount = (pendingIn > platPending) ? pendingIn : platPending;

	std::vector<PlayerDirectoryEntry> shown;
	if (_activeTab == 0) {
		if (!_accountName.empty()) {
			for (unsigned int i = 0; i < allParsed.size(); ++i) {
				if (allParsed[i].friendStatus != 0 && !allParsed[i].banned)
					shown.push_back(allParsed[i]);
			}
			std::sort(shown.begin(), shown.end(), compareFriendEntries);
		}
	} else {
		shown = allParsed;
	}

	std::string prevSelectedName;
	if (isIndexValid(playersList->selectedItem))
		prevSelectedName = playersList->entries[playersList->selectedItem].name;

	playersList->entries = shown;

	if (!prevSelectedName.empty()) {
		playersList->selectedItem = -1;
		for (unsigned int i = 0; i < playersList->entries.size(); ++i) {
			if (playersList->entries[i].name == prevSelectedName) {
				playersList->selectedItem = (int)i;
				break;
			}
		}
	}

	updatePlayerActionButtons();
}

void PlayersScreen::updatePlayerActionButtons()
{
	layoutBottomActionBar();

	bool canJoin = false;
	bool canMsg  = false;
	bool canFriend = false;
	bool canDecline = false;
	bool canMod  = false;
	bool canBan  = false;

	bool shortLabels = (_activeTab == 1 && (_isOwner || _isModerator));
	bJoin.msg    = shortLabels ? "Join" : "Join World";
	bMessage.msg = shortLabels ? "DM" : "Message";
	bFriend.msg  = (_activeTab == 0) ? "Remove" : (shortLabels ? "+Friend" : "Add Friend");
	bDecline.msg = "Decline";
	bMod.msg     = "Mod";
	bBan.msg     = "Ban";

	if (playersList && isIndexValid(playersList->selectedItem)) {
		const PlayerDirectoryEntry& sel = playersList->entries[playersList->selectedItem];
		bool isSelf = !_accountName.empty() && ChatMentions::equalsIgnoreCase(sel.name, _accountName);
		bool targetIsOwner = ChatMentions::isOwnerName(sel.name);

		if (sel.online && sel.route != 0 && !sel.banned) {
			canJoin = true;
		}
		if (!_accountName.empty() && !isSelf && !sel.banned) {
			canMsg = true;
			canFriend = true;
			if (_activeTab == 0) {
				if (sel.friendStatus == 2) {
					bFriend.msg = "Accept";
					canDecline = true;
				} else if (sel.friendStatus == 3) {
					bFriend.msg = "Cancel Request";
				} else {
					bFriend.msg = "Remove";
				}
			} else {
				if (sel.friendStatus == 1)
					bFriend.msg = "Unfriend";
				else if (sel.friendStatus == 2)
					bFriend.msg = "Accept";
				else if (sel.friendStatus == 3)
					bFriend.msg = shortLabels ? "Cancel" : "Cancel Req";
				else
					bFriend.msg = shortLabels ? "+Friend" : "Add Friend";
			}
		}
		if (_isOwner && !isSelf && !targetIsOwner && !sel.banned) {
			bMod.msg = sel.moderator ? "Unmod" : "Mod";
			canMod = true;
		}
		if ((_isOwner || _isModerator) && !isSelf && !targetIsOwner && (_isOwner || !sel.moderator)) {
			bBan.msg = sel.banned ? "Unban" : "Ban";
			canBan = true;
		}
	}

	bool modBusy = minecraft && minecraft->platform()->moderationStatus() == 1;
	bool frBusy  = minecraft && minecraft->platform()->friendActionStatus() == 1;

	bJoin.active    = canJoin;
	bMessage.active = canMsg;
	bFriend.active  = canFriend && !frBusy;
	bDecline.active = canDecline && !frBusy;
	bMod.active     = _isOwner && canMod && !modBusy;
	bBan.active     = (_isOwner || _isModerator) && canBan && !modBusy;
}

void PlayersScreen::refreshDmThreads()
{
	std::string raw = minecraft->platform()->dmThreadRecords();
	if (raw == _lastDmThreadsRaw) return;
	_lastDmThreadsRaw = raw;
	_dmThreads.clear();

	std::string::size_type pos = 0;
	while (pos < raw.size()) {
		std::string::size_type end = raw.find('\n', pos);
		std::string line = raw.substr(pos, end == std::string::npos ? std::string::npos : end - pos);
		pos = (end == std::string::npos) ? raw.size() : end + 1;
		if (line.empty()) continue;

		std::vector<std::string> cols;
		std::string::size_type cpos = 0;
		while (true) {
			std::string::size_type tab = line.find('\t', cpos);
			if (tab == std::string::npos) {
				cols.push_back(line.substr(cpos));
				break;
			}
			cols.push_back(line.substr(cpos, tab - cpos));
			cpos = tab + 1;
		}
		if (cols.size() < 7) continue;
		DmThreadEntry e;
		e.peer      = cols[0];
		e.online    = (cols[1] == "1");
		e.moderator = (cols[2] == "1");
		e.lastId    = atoi(cols[3].c_str());
		e.lastFrom  = cols[4];
		e.lastTsSec = strtoll(cols[5].c_str(), NULL, 10);
		e.unread    = (cols[6] == "1");
		e.lastText  = (cols.size() > 7) ? cols[7] : "";
		_dmThreads.push_back(e);
	}
	rebuildDmChips();
}

void PlayersScreen::rebuildDmChips()
{
	_dmChips.clear();
	if (!minecraft || !font) return;
	if (!_isOwner && !_isModerator && _dmPeer.empty() && _dmThreads.empty()) return;

	const bool compact = (height < 115);
	const int px0 = 4;
	const int py0 = compact ? 19 : 26;
	const int px1 = width - 4;
	const int headerH = compact ? 13 : 16;
	const int chipY = py0 + 1;
	const int chipH = headerH - 3;

	// Reserve space on the right for status caption
	int maxRight = px1 - (compact ? 42 : 56);
	int cx = px0 + 4;

	// Chip 0: Global
	DmHeaderChip g;
	g.peer = "";
	int unreadG = (!_dmPeer.empty()) ? minecraft->platform()->socialUnreadGlobalChatCount() : 0;
	g.unread = (unreadG > 0);
	g.active = _dmPeer.empty();
	g.label = g.unread ? "Global*" : "Global";
	g.w = font->width(g.label) + 8;
	g.h = chipH;
	g.x = cx;
	g.y = chipY;
	_dmChips.push_back(g);
	cx += g.w + 3;

	// Chip 1 (staff only): Mods + Turing channel
	if (_isOwner || _isModerator) {
		DmHeaderChip mc;
		mc.peer = "#mods";
		mc.active = isModChat();
		int unreadM = mc.active ? 0 : minecraft->platform()->socialUnreadModChatCount();
		mc.unread = (unreadM > 0);
		mc.label = mc.unread ? "Mods*" : "Mods";
		mc.w = font->width(mc.label) + 8;
		mc.h = chipH;
		mc.x = cx;
		mc.y = chipY;
		_dmChips.push_back(mc);
		cx += mc.w + 3;
	}

	// Build ordered peer list: active _dmPeer first (if any), then recent threads
	std::vector<std::string> peers;
	std::vector<bool> unreads;
	if (!_dmPeer.empty() && !isModChat()) {
		peers.push_back(_dmPeer);
		unreads.push_back(false);
	}
	for (unsigned int i = 0; i < _dmThreads.size(); ++i) {
		if (!_dmPeer.empty() && ChatMentions::equalsIgnoreCase(_dmThreads[i].peer, _dmPeer))
			continue;
		peers.push_back(_dmThreads[i].peer);
		unreads.push_back(_dmThreads[i].unread);
	}

	for (unsigned int i = 0; i < peers.size(); ++i) {
		DmHeaderChip c;
		c.peer = peers[i];
		c.active = (!_dmPeer.empty() && ChatMentions::equalsIgnoreCase(peers[i], _dmPeer));
		c.unread = !c.active && unreads[i];
		std::string shortName = peers[i];
		if ((int)shortName.size() > 11) shortName = shortName.substr(0, 10) + ".";
		c.label = c.unread ? (shortName + "*") : shortName;
		c.w = font->width(c.label) + 8;
		if (cx + c.w > maxRight && _dmChips.size() >= 2) break;
		c.h = chipH;
		c.x = cx;
		c.y = chipY;
		_dmChips.push_back(c);
		cx += c.w + 3;
	}
}

void PlayersScreen::refreshChat()
{
	const bool modCh = isModChat();
	const bool inDm = !_dmPeer.empty() && !modCh;
	std::string raw = modCh ? minecraft->platform()->modChatRecords()
	                        : (inDm ? minecraft->platform()->dmMessageRecords()
	                                : minecraft->platform()->lobbyChatRecords());

	int status = minecraft->platform()->lobbyChatSendStatus();
	if (status != _lastSendStatus) {
		_lastSendStatus = status;
		if (status == 2) {
			tChatInput.text.clear();
			_chatScroll = 0.0f;
			_chatScrollVel = 0.0f;
			std::string notice = minecraft->platform()->lobbyChatSendNotice();
			if (!notice.empty()) {
				_chatError = notice;
				_chatErrorIsNotice = true;
				_chatErrorUntil = getTimeS() + 3.5;
			} else {
				_chatError.clear();
				_chatErrorIsNotice = false;
			}
#if defined(__EMSCRIPTEN__)
			mcpe_notify_keyboard_sync();
#endif
		} else if (status == 3) {
			_chatError = minecraft->platform()->lobbyChatSendError();
			_chatErrorIsNotice = false;
			if (_chatError.empty()) _chatError = "Could not send";
			_chatErrorUntil = getTimeS() + 3.0;
		}
	}

	if (raw != _lastChatRaw) {
		_lastChatRaw = raw;
		_chatMessages.clear();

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
				m.text = line.substr(t4 + 1);
				m.moderator = false;
			} else {
				m.text = line.substr(t4 + 1, t5 - t4 - 1);
				std::string::size_type t6 = line.find('\t', t5 + 1);
				if (t6 == std::string::npos) {
					m.moderator = line.substr(t5 + 1) == "1";
				} else {
					m.moderator = line.substr(t5 + 1, t6 - t5 - 1) == "1";
					m.role = line.substr(t6 + 1);
				}
			}
			_chatMessages.push_back(m);
		}

		// Ping on a newly arrived @mention in Global Chat
		if (!inDm && !_accountName.empty()) {
			int maxId = _lastMentionAlertId;
			bool newlyMentioned = false;
			for (unsigned int i = 0; i < _chatMessages.size(); ++i) {
				const LobbyChatMessage& m = _chatMessages[i];
				if (m.id > maxId) maxId = m.id;
				if (_chatLoadedOnce && m.id > _lastMentionAlertId &&
				    !ChatMentions::equalsIgnoreCase(m.user, _accountName) &&
				    ChatMentions::containsMentionOf(m.text, _accountName)) {
					newlyMentioned = true;
				}
			}
			_lastMentionAlertId = maxId;
			_chatLoadedOnce = true;
			if (newlyMentioned && minecraft && minecraft->soundEngine) {
				minecraft->soundEngine->playUI("random.pop", 0.9f, 1.35f);
			}
		}

		int prevLineCount = (int)_chatLines.size();
		rebuildChatLines();
		if (_chatScroll > 2.0f && (int)_chatLines.size() > prevLineCount) {
			int lh = (height < 115) ? 10 : 11;
			_chatScroll += (float)((int)_chatLines.size() - prevLineCount) * (float)lh;
		}
		if (_activeTab == 2) {
			if (modCh) minecraft->platform()->markModChatSeen();
			else if (!inDm) minecraft->platform()->markLobbyChatSeen();
		}
	}
}

void PlayersScreen::rebuildChatLines()
{
	_chatLines.clear();
	if (!minecraft || !font) return;

	int availW = width - 24;
	if (availW < 80) availW = 80;
	_lastWrapWidth = availW;
	const bool modCh = isModChat();
	const bool inDm = !_dmPeer.empty() && !modCh;

	for (unsigned int i = 0; i < _chatMessages.size(); ++i) {
		const LobbyChatMessage& m = _chatMessages[i];
		const bool isSelf = !_accountName.empty() && ChatMentions::equalsIgnoreCase(m.user, _accountName);
		const bool isTuring = (m.role == "turing") || (modCh && ChatMentions::equalsIgnoreCase(m.user, "Turing"));
		const bool isOwner = !isTuring && ChatMentions::isOwnerName(m.user);
		const bool isMod = !isTuring && !isOwner && m.moderator;
		const bool mentionsSelf = !inDm && !_accountName.empty() && !isSelf && ChatMentions::containsMentionOf(m.text, _accountName);
		std::string prefix = (inDm && isSelf) ? "You: " : (m.user + ": ");
		unsigned int userColor = isTuring ? 0xffc888ff
		                       : (isSelf ? 0xff80ff80
		                       : (isOwner ? 0xffffe040
		                       : (isMod ? 0xff55ddff
		                       : (m.online ? 0xffffd860 : 0xffb8b8b8))));
		std::string age = formatRelativeAge(m.tsSec);
		int ageReserve = age.empty() ? 0 : (font->width(age) + 8);

		int prefixW = font->width(prefix);
		int firstLineMax = availW - prefixW - ageReserve;
		if (firstLineMax < 40) firstLineMax = 40;
		int contLineMax = availW - 6;

		std::string rem = m.text;
		bool first = true;
		while (!rem.empty() || first) {
			int maxW = first ? firstLineMax : contLineMax;
			std::string part;
			if (font->width(rem) <= maxW) {
				part = rem;
				rem.clear();
			} else {
				std::string::size_type cut = 0;
				std::string::size_type lastSpace = std::string::npos;
				while (cut < rem.size()) {
					if (rem[cut] == ' ') lastSpace = cut;
					if (font->width(rem.substr(0, cut + 1)) > maxW) break;
					cut++;
				}
				if (cut == 0) cut = 1;
				if (lastSpace != std::string::npos && lastSpace > 0) {
					part = rem.substr(0, lastSpace);
					rem = rem.substr(lastSpace + 1);
				} else {
					part = rem.substr(0, cut);
					rem = rem.substr(cut);
				}
			}

			ChatWrappedLine wl;
			wl.isFirst = first;
			wl.mentionsSelf = mentionsSelf;
			wl.isOwner = isOwner;
			wl.user = first ? prefix : "";
			wl.userColor = userColor;
			wl.body = part;
			wl.age = first ? age : "";
			_chatLines.push_back(wl);
			first = false;
			if (_chatLines.size() > 600) break;
		}
	}
}

void PlayersScreen::submitChat()
{
	if (_accountName.empty()) {
		minecraft->setScreen(new AccountScreen(SCREEN_PLAYERS, SCREEN_PLAYERS));
		return;
	}
	if (minecraft->platform()->lobbyChatSendStatus() == 1) return;

	std::string text = tChatInput.text;
	std::string::size_type a = text.find_first_not_of(" \t\r\n");
	if (a == std::string::npos) return;
	std::string::size_type b = text.find_last_not_of(" \t\r\n");
	text = text.substr(a, b - a + 1);
	if (text.empty()) return;

	if (isModChat()) {
		minecraft->platform()->sendModChat(text);
	} else if (!_dmPeer.empty()) {
		minecraft->platform()->sendDm(_dmPeer, text);
	} else {
		minecraft->platform()->sendLobbyChat(text);
	}
}

void PlayersScreen::updateMentionChips()
{
	_mentionChips.clear();
	if (_activeTab != 2 || !_dmPeer.empty() || !tChatInput.focused || _accountName.empty() || !minecraft || !font) return;

	std::string::size_type atPos = 0;
	std::string prefix;
	if (!ChatMentions::findActiveMention(tChatInput.text, atPos, prefix)) return;

	std::vector<std::string> onlinePool;
	std::vector<std::string> otherPool;
	if (playersList) {
		for (unsigned int i = 0; i < playersList->entries.size(); ++i) {
			if (playersList->entries[i].online)
				onlinePool.push_back(playersList->entries[i].name);
		}
	}
	for (int i = (int)_chatMessages.size() - 1; i >= 0; --i) {
		if (_chatMessages[i].online) onlinePool.push_back(_chatMessages[i].user);
		else otherPool.push_back(_chatMessages[i].user);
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
			if ((_accountName.empty() && !_dmPeer.empty()) || (isModChat() && !_isOwner && !_isModerator)) {
				_dmPeer.clear();
				minecraft->platform()->closeDm();
			}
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

	int fStatus = minecraft->platform()->friendActionStatus();
	if (fStatus != _lastFriendStatus) {
		_lastFriendStatus = fStatus;
		if (fStatus == 2 || fStatus == 3) {
			_modNotice = minecraft->platform()->friendActionMessage();
			_modNoticeIsError = (fStatus == 3);
			_modNoticeUntil = getTimeS() + 3.5;
			minecraft->platform()->clearFriendActionStatus();
			_lastFriendStatus = 0;
		}
	}

	refreshDmThreads();
	refreshPlayers();
	refreshChat();

	// Keep tab labels crisp with zero clutter
	char buf[48];
	if (_pendingFriendCount > 0)
		snprintf(buf, sizeof(buf), "Friends (%d)", _pendingFriendCount);
	else
		snprintf(buf, sizeof(buf), "Friends");
	bTabFriends.msg = buf;

	if (_onlineCount > 0)
		snprintf(buf, sizeof(buf), "Players (%d)", _onlineCount);
	else
		snprintf(buf, sizeof(buf), "Players");
	bTabPlayers.msg = buf;

	int unreadG = (_activeTab == 2 && _dmPeer.empty()) ? 0 : minecraft->platform()->socialUnreadGlobalChatCount();
	int unreadM = (_activeTab == 2 && isModChat()) ? 0 : minecraft->platform()->socialUnreadModChatCount();
	int unreadD = minecraft->platform()->socialUnreadDmCount();
	int unread = unreadG + unreadM + unreadD;
	if (unread > 9)
		snprintf(buf, sizeof(buf), "Chat (9+)");
	else if (unread > 0)
		snprintf(buf, sizeof(buf), "Chat (%d)", unread);
	else
		snprintf(buf, sizeof(buf), "Chat");
	bTabChat.msg = buf;

	if ((_activeTab == 0 || _activeTab == 1) && playersList)
		playersList->tick();
}

void PlayersScreen::mouseClicked(int x, int y, int buttonNum)
{
	if (_activeTab == 2 && buttonNum == MouseAction::ACTION_LEFT) {
		// Check inline DM/Global chips inside the chat header strip
		for (unsigned int i = 0; i < _dmChips.size(); ++i) {
			const DmHeaderChip& c = _dmChips[i];
			if (x >= c.x && y >= c.y && x < c.x + c.w && y < c.y + c.h) {
				if (minecraft && minecraft->soundEngine)
					minecraft->soundEngine->playUI("random.click", 1, 1);
				if (c.peer.empty()) {
					closeDmConversation();
				} else if (c.peer == "#mods") {
					openModChat();
				} else {
					openDmWith(c.peer);
				}
				return;
			}
		}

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
			_chatDragPointerId = -1;
			if (minecraft && minecraft->useTouchscreen()) {
				int pid = Multitouch::getFirstActivePointerIdEx();
				if (pid >= 0 && Multitouch::isPointerDown(pid)) {
					_chatDragPointerId = pid;
					_chatDragLastY = (float)Multitouch::getY(pid) * Gui::InvGuiScale;
				} else {
					_chatDragLastY = (float)Mouse::getY() * Gui::InvGuiScale;
				}
			} else {
				_chatDragLastY = (float)Mouse::getY() * Gui::InvGuiScale;
			}
			_chatScrollVel = 0.0f;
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
		_chatDragPointerId = -1;
		return;
	}
	Screen::mouseReleased(x, y, buttonNum);
}

void PlayersScreen::mouseWheel(int x, int y, int dy)
{
	if (_activeTab == 0 || _activeTab == 1) {
		if (playersList) playersList->handleWheel(x, y, dy);
	} else {
		if (dy > 6) dy = 6;
		if (dy < -6) dy = -6;
		_chatScroll += (float)dy * 12.0f;
		_chatScrollVel += (float)dy * 140.0f;
	}
}

void PlayersScreen::keyPressed(int eventKey)
{
	if (_activeTab == 2 && tChatInput.focused) {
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
	if (button->id == ID_TAB_FRIENDS) {
		setTab(0);
		return;
	}
	if (button->id == ID_TAB_PLAYERS) {
		setTab(1);
		return;
	}
	if (button->id == ID_TAB_CHAT) {
		setTab(2);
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

	if (button->id == ID_MESSAGE && (_activeTab == 0 || _activeTab == 1) && playersList && isIndexValid(playersList->selectedItem)) {
		const PlayerDirectoryEntry& sel = playersList->entries[playersList->selectedItem];
		if (!sel.banned && !ChatMentions::equalsIgnoreCase(sel.name, _accountName)) {
			openDmWith(sel.name);
		}
		return;
	}

	if (button->id == ID_FRIEND_ACT && (_activeTab == 0 || _activeTab == 1) && playersList && isIndexValid(playersList->selectedItem)) {
		const PlayerDirectoryEntry& sel = playersList->entries[playersList->selectedItem];
		if (!sel.banned && !ChatMentions::equalsIgnoreCase(sel.name, _accountName)) {
			std::string act = "add";
			if (sel.friendStatus == 1) act = "remove";
			else if (sel.friendStatus == 2) act = "accept";
			else if (sel.friendStatus == 3) act = "cancel";
			minecraft->platform()->friendAction(act, sel.name);
			updatePlayerActionButtons();
		}
		return;
	}

	if (button->id == ID_DECLINE && _activeTab == 0 && playersList && isIndexValid(playersList->selectedItem)) {
		const PlayerDirectoryEntry& sel = playersList->entries[playersList->selectedItem];
		if (sel.friendStatus == 2) {
			minecraft->platform()->friendAction("decline", sel.name);
			updatePlayerActionButtons();
		}
		return;
	}

	if (button->id == ID_MOD_TOGGLE && _activeTab == 1 && _isOwner && playersList && isIndexValid(playersList->selectedItem)) {
		const PlayerDirectoryEntry& sel = playersList->entries[playersList->selectedItem];
		if (!ChatMentions::isOwnerName(sel.name) && !sel.banned) {
			minecraft->platform()->moderatePlayer(sel.moderator ? "unmod" : "mod", sel.name);
			updatePlayerActionButtons();
		}
		return;
	}
	if (button->id == ID_BAN_TOGGLE && _activeTab == 1 && (_isOwner || _isModerator) && playersList && isIndexValid(playersList->selectedItem)) {
		const PlayerDirectoryEntry& sel = playersList->entries[playersList->selectedItem];
		if (!ChatMentions::isOwnerName(sel.name) && (_isOwner || !sel.moderator)) {
			minecraft->platform()->moderatePlayer(sel.banned ? "unban" : "ban", sel.name);
			updatePlayerActionButtons();
		}
		return;
	}

	if (button->id == ID_JOIN && (_activeTab == 0 || _activeTab == 1) && isIndexValid(playersList->selectedItem)) {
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
	double now = getTimeS();
	float dt = (float)(now - _chatLastFrameTime);
	_chatLastFrameTime = now;
	if (dt < 0.001f) dt = 0.001f;
	if (dt > 0.1f) dt = 0.1f;

	const bool compact = (height < 115);
	const bool modCh = isModChat();
	const bool inDm = !_dmPeer.empty() && !modCh;
	const int px0 = 4;
	const int py0 = compact ? 19 : 26;
	const int px1 = width - 4;
	const int py1 = compact ? (height - 21) : (height - 26);
	const int headerH = compact ? 13 : 16;
	const int lineH = compact ? 10 : 11;
	const int listTop = py0 + headerH;
	const int listBot = py1 - 2;
	const int viewH = listBot - listTop;

	int totalH = (int)_chatLines.size() * lineH;
	float maxScroll = (float)(totalH - viewH);
	if (maxScroll < 0.0f) maxScroll = 0.0f;

	if (_chatDragging) {
		bool pointerDown = false;
		float curY = _chatDragLastY;
		if (_chatDragPointerId >= 0) {
			if (Multitouch::isPointerDown(_chatDragPointerId)) {
				curY = (float)Multitouch::getY(_chatDragPointerId) * Gui::InvGuiScale;
				pointerDown = true;
			}
		} else if (Mouse::isButtonDown(MouseAction::ACTION_LEFT)) {
			curY = (float)Mouse::getY() * Gui::InvGuiScale;
			pointerDown = true;
		}
		if (!pointerDown) {
			// Pointer already lifted between 20Hz ticks (before mouseReleased runs);
			// stop dragging cleanly without reading GameRenderer's -9999 sentinel.
			_chatDragging = false;
			_chatDragPointerId = -1;
		} else {
			float dy = curY - _chatDragLastY;
			_chatDragLastY = curY;
			if (fabsf(dy) > 0.001f) {
				_chatScroll += dy;
				float instVel = dy / dt;
				if (instVel > 900.0f) instVel = 900.0f;
				if (instVel < -900.0f) instVel = -900.0f;
				_chatScrollVel = _chatScrollVel * 0.4f + instVel * 0.6f;
			} else {
				// Finger paused while still down: bleed velocity so release stays put
				_chatScrollVel *= powf(0.001f, dt);
				if (fabsf(_chatScrollVel) < 4.0f) _chatScrollVel = 0.0f;
			}
		}
	}
	if (!_chatDragging && fabsf(_chatScrollVel) > 4.0f) {
		_chatScroll += _chatScrollVel * dt;
		_chatScrollVel *= powf(0.04f, dt);
		if (fabsf(_chatScrollVel) <= 4.0f) _chatScrollVel = 0.0f;
	}

	if (_chatScroll < 0.0f) { _chatScroll = 0.0f; _chatScrollVel = 0.0f; }
	if (_chatScroll > maxScroll) { _chatScroll = maxScroll; _chatScrollVel = 0.0f; }

	// Native dark MCPE well + 1px border
	fill(px0 - 1, py0 - 1, px1 + 1, py1 + 1, 0xff5a5a5a);
	fill(px0, py0, px1, py1, 0xb8101010);

	// Top status strip inside chat well: either plain "Global Chat" (0 DM threads)
	// or slim conversation chips [Global] [peer] right inside the same 16px strip.
	rebuildDmChips();
	const int hdrY = py0 + (compact ? 2 : 4);
	if (_dmChips.empty()) {
		drawString(font, "Global Chat", px0 + 6, hdrY, 0xffffd860);
	} else {
		for (unsigned int i = 0; i < _dmChips.size(); ++i) {
			const DmHeaderChip& c = _dmChips[i];
			bool hov = (xm >= c.x && ym >= c.y && xm < c.x + c.w && ym < c.y + c.h);
			bool isModsChip = (c.peer == "#mods");
			unsigned int border = c.active ? (isModsChip ? 0xffc888ff : (c.peer.empty() ? 0xffffd84d : 0xff55ffff))
			                    : (c.unread ? (isModsChip ? 0xffc077ff : 0xff55dddd) : (hov ? 0xff888888 : 0xff4a4a4a));
			unsigned int bg     = c.active ? (isModsChip ? 0xff281838 : (c.peer.empty() ? 0xff343020 : 0xff163238))
			                    : (hov ? 0xff333333 : 0xff222222);
			unsigned int txtCol = c.active ? (isModsChip ? 0xffdcb0ff : (c.peer.empty() ? 0xffffe060 : 0xff77ffff))
			                    : (c.unread ? (isModsChip ? 0xffd090ff : 0xff66ffff) : 0xffcccccc);
			fill(c.x, c.y, c.x + c.w, c.y + c.h, border);
			fill(c.x + 1, c.y + 1, c.x + c.w - 1, c.y + c.h - 1, bg);
			drawString(font, c.label, c.x + 4, c.y + (compact ? 1 : 2), txtCol);
		}
	}

	// Right-aligned live status
	char obuf[32];
	if (modCh) {
		const char* lbl = compact ? "Turing" : "Mods + Turing";
		int ow = font->width(lbl);
		drawString(font, lbl, px1 - 6 - ow, hdrY, 0xffc888ff);
	} else if (inDm) {
		bool peerOn = false;
		for (unsigned int i = 0; i < _dmThreads.size(); ++i) {
			if (ChatMentions::equalsIgnoreCase(_dmThreads[i].peer, _dmPeer)) {
				peerOn = _dmThreads[i].online;
				break;
			}
		}
		if (!peerOn && playersList) {
			for (unsigned int i = 0; i < playersList->entries.size(); ++i) {
				if (ChatMentions::equalsIgnoreCase(playersList->entries[i].name, _dmPeer)) {
					peerOn = playersList->entries[i].online;
					break;
				}
			}
		}
		const char* lbl = peerOn ? "Online" : "Offline";
		int ow = font->width(lbl);
		drawString(font, lbl, px1 - 6 - ow, hdrY, peerOn ? 0xff55ff55 : 0xff888888);
	} else if (_onlineCount > 0) {
		snprintf(obuf, sizeof(obuf), "%d online", _onlineCount);
		int ow = font->width(obuf);
		drawString(font, obuf, px1 - 6 - ow, hdrY, 0xff55ff55);
	} else {
		snprintf(obuf, sizeof(obuf), "%d players", minecraft->platform()->socialTotalAccounts());
		int ow = font->width(obuf);
		drawString(font, obuf, px1 - 6 - ow, hdrY, 0xff888888);
	}
	fill(px0 + 2, py0 + headerH - 1, px1 - 2, py0 + headerH, 0x60ffffff);

	if (_chatLines.empty()) {
		std::string emptyMsg = modCh ? "Mods & Turing chat. Suggest fixes or 0.6.1 tweaks!"
		                     : (inDm ? ("Direct messages with " + _dmPeer + ". Say hi!") : "No messages yet. Say hi!");
		drawCenteredString(font, emptyMsg, width / 2, (listTop + listBot) / 2 - 4, 0xff999999);
	} else {
		float startYf = (totalH < viewH) ? (float)(listTop + 2) : ((float)(listBot - totalH) + _chatScroll);
		int startY = (int)floorf(startYf + 0.5f);

		// Scissor-clip the message viewport so lines slide smoothly at top/bottom
		// instead of popping out of view while still partially visible.
		GLint scX = (GLint)floorf((float)(px0 + 1) * Gui::GuiScale);
		GLint scW = (GLint)ceilf((float)(px1 - px0 - 2) * Gui::GuiScale);
		GLint scTop = (GLint)floorf((float)listTop * Gui::GuiScale);
		GLint scBot = (GLint)ceilf((float)listBot * Gui::GuiScale);
		GLint scY = minecraft->height - scBot;
		GLint scH = scBot - scTop;
		if (scX < 0) { scW += scX; scX = 0; }
		if (scY < 0) { scH += scY; scY = 0; }
		if (scW > 0 && scH > 0) {
			glEnable2(GL_SCISSOR_TEST);
			glScissor(scX, scY, scW, scH);

			for (unsigned int i = 0; i < _chatLines.size(); ++i) {
				int ly = startY + (int)i * lineH;
				if (ly + lineH <= listTop || ly >= listBot) continue;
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

			glDisable2(GL_SCISSOR_TEST);
		}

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

	// Native @mention picker strip right above the chat bar (Global Chat only)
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

	if (_activeTab == 0 || _activeTab == 1) {
		if (playersList) playersList->render(xm, ym, a);
	} else {
		renderChatPanel(xm, ym);
	}

	Screen::render(xm, ym, a);

	// Crisp native gold underline on the active tab
	const Touch::TButton& activeBtn = (_activeTab == 0) ? bTabFriends
	                                : ((_activeTab == 1) ? bTabPlayers : bTabChat);
	fill(activeBtn.x + 2, activeBtn.y + activeBtn.height - 2,
	     activeBtn.x + activeBtn.width - 2, activeBtn.y + activeBtn.height, 0xffffd84d);

	if ((_activeTab == 0 || _activeTab == 1) && !_modNotice.empty() && getTimeS() < _modNoticeUntil) {
		int nw = font->width(_modNotice) + 12;
		int nx = (width - nw) / 2;
		int ny = height - 41;
		fill(nx, ny, nx + nw, ny + 12, _modNoticeIsError ? 0xe0451010 : 0xe0123a22);
		drawCenteredString(font, _modNotice, width / 2, ny + 2, _modNoticeIsError ? 0xffff8080 : 0xff80ff99);
	}

	if (_activeTab == 0 && playersList && playersList->entries.empty()) {
		if (_accountName.empty()) {
			drawCenteredString(font, "Sign in to add friends & send DMs", width / 2, height / 2 - 4, 0xffa0a0a0);
		} else {
			drawCenteredString(font, "No friends yet", width / 2, height / 2 - 10, 0xffcccccc);
			drawCenteredString(font, "Open Players to add friends or send a DM", width / 2, height / 2 + 4, 0xff888888);
		}
	} else if (_activeTab == 1 && playersList && playersList->entries.empty()) {
		drawCenteredString(font, "No players yet", width / 2, height / 2 - 4, 0xffa0a0a0);
	}
}

bool PlayersScreen::isInGameScreen()
{
	return false;
}
