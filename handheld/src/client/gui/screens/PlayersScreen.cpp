#include "PlayersScreen.h"
#include "ScreenChooser.h"
#include "AccountScreen.h"
#include "ProgressScreen.h"
#include "ServerPasswordScreen.h"
#include "../Font.h"
#include "../../Minecraft.h"
#include "../../../AppPlatform.h"
#include "../../../platform/input/Multitouch.h"
#include "../../../network/RakNetInstance.h"
#include "../../../network/WebRakNetInstance.h"

#include <cstdio>
#include <cstdlib>

static std::string capitalizeMode(const std::string& m) {
	if (m == "survival") return "Survival";
	if (m == "creative") return "Creative";
	return m;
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
:	bBack(1, "Back"),
	bAccount(2, "Sign in"),
	bJoin(3, "Join World"),
	bHeader(0, ""),
	playersList(NULL),
	_hasAccounts(false),
	_joining(false),
	_onlineCount(0)
{
	bJoin.active = false;
}

PlayersScreen::~PlayersScreen()
{
	if (minecraft) {
		minecraft->platform()->stopListingPlayers();
		if (!_joining)
			minecraft->cancelLocateMultiplayer();
	}
	delete playersList;
}

void PlayersScreen::init()
{
	buttons.push_back(&bBack);
	buttons.push_back(&bJoin);

	_hasAccounts = minecraft->platform()->hasAccounts();
	if (_hasAccounts) {
		_accountName = minecraft->platform()->accountName();
		if (!_accountName.empty())
			bAccount.msg = _accountName;
		int w = minecraft->font->width(bAccount.msg) + 14;
		if (w < 50) w = 50;
		if (w > 92) w = 92;
		bAccount.width = w;
		buttons.push_back(&bAccount);
	}

	buttons.push_back(&bHeader);

	// Keep lobby polling active too so we know the live relay route for each server.
	minecraft->locateMultiplayer();
	minecraft->platform()->startListingPlayers();

	playersList = new PlayersList(minecraft, width, height);
	playersList->selfName = _accountName;
	refreshPlayers();
}

void PlayersScreen::setupPositions()
{
	bBack.x = 0;
	bBack.y = 0;
	bHeader.y = 0;
	bHeader.x = bBack.width;

	if (_hasAccounts) {
		bAccount.x = width - bAccount.width;
		bAccount.y = 0;
	}

	bHeader.width = width - bHeader.x - (_hasAccounts ? bAccount.width : 0);

	bJoin.width = width;
	bJoin.height = 28;
	bJoin.x = 0;
	bJoin.y = height - 28;
}

bool PlayersScreen::isIndexValid(int index)
{
	return playersList && index >= 0 && index < playersList->getNumberOfItems();
}

void PlayersScreen::refreshPlayers()
{
	if (!playersList) return;

	// Drive lobby refresh so routeForId stays fresh.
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
		e.online     = atoi(line.substr(t1 + 1, t2 - t1 - 1).c_str()) != 0;
		e.serverName = line.substr(t2 + 1, t3 - t2 - 1);
		e.serverMode = line.substr(t3 + 1, t4 - t3 - 1);
		e.route      = (unsigned int)strtoul(line.substr(t4 + 1, t5 - t4 - 1).c_str(), NULL, 10);
		e.locked     = atoi(line.substr(t5 + 1).c_str()) != 0;
		if (e.name.empty()) continue;
		if (e.online) online++;
		parsed.push_back(e);
	}

	// Preserve selected player by name across polls.
	std::string prevName;
	if (isIndexValid(playersList->selectedItem))
		prevName = playersList->entries[playersList->selectedItem].name;

	playersList->entries = parsed;
	playersList->selectedItem = -1;
	if (!prevName.empty()) {
		for (unsigned int i = 0; i < playersList->entries.size(); ++i) {
			if (playersList->entries[i].name == prevName) {
				playersList->selectedItem = (int)i;
				break;
			}
		}
	}

	_onlineCount = online;

	bool canJoin = false;
	if (isIndexValid(playersList->selectedItem)) {
		const PlayerDirectoryEntry& sel = playersList->entries[playersList->selectedItem];
		canJoin = sel.online && sel.route != 0;
	}
	bJoin.active = canJoin;
}

void PlayersScreen::tick()
{
	refreshPlayers();
}

void PlayersScreen::mouseWheel(int x, int y, int dy)
{
	if (playersList) playersList->handleWheel(x, y, dy);
}

void PlayersScreen::buttonClicked(Button* button)
{
	if (button->id == bBack.id) {
		minecraft->screenChooser.setScreen(SCREEN_STARTMENU);
		return;
	}

	if (_hasAccounts && button->id == bAccount.id) {
		minecraft->setScreen(new AccountScreen(SCREEN_PLAYERS, SCREEN_PLAYERS));
		return;
	}

	if (button->id == bJoin.id && isIndexValid(playersList->selectedItem)) {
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

void PlayersScreen::render(int xm, int ym, float a)
{
	renderBackground();
	if (playersList) playersList->render(xm, ym, a);
	Screen::render(xm, ym, a);

	const int baseX = bHeader.x + bHeader.width / 2;
	char buf[64];
	if (_onlineCount > 0)
		snprintf(buf, sizeof(buf), "Friends (%d online)", _onlineCount);
	else
		snprintf(buf, sizeof(buf), "Friends");
	std::string title(buf);
	if (minecraft->font->width(title) + 12 > bHeader.width)
		title = "Friends";
	drawCenteredString(minecraft->font, title, baseX, 8, 0xffffffff);

	if (playersList && playersList->getNumberOfItems() == 0) {
		drawCenteredString(minecraft->font, "No players yet", width / 2, height / 2 - 10, 0xffcccccc);
		drawCenteredString(minecraft->font, "Sign in and join a world to appear here.", width / 2, height / 2 + 4, 0xff888888);
	}
}

bool PlayersScreen::isInGameScreen() { return false; }
