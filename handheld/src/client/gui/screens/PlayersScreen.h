#ifndef NET_MINECRAFT_CLIENT_GUI_SCREENS__PlayersScreen_H__
#define NET_MINECRAFT_CLIENT_GUI_SCREENS__PlayersScreen_H__

#include <string>
#include <vector>

#include "../Screen.h"
#include "../components/Button.h"
#include "../components/SmallButton.h"
#include "../components/RolledSelectionListV.h"

struct PlayerDirectoryEntry {
	std::string name;
	bool online;
	std::string serverName;
	std::string serverMode;
	unsigned int route;
	bool locked;
};

class PlayersList : public RolledSelectionListV
{
	int startSelected;
	int selectedItem;
	std::vector<PlayerDirectoryEntry> entries;
	std::string selfName;

	friend class PlayersScreen;

public:
	PlayersList(Minecraft* _minecraft, int _width, int _height)
	:	RolledSelectionListV(_minecraft, _width, _height, 0, _width, 24, _height - 28, 34),
		selectedItem(-1),
		startSelected(-1)
	{
	}

protected:
	virtual int getNumberOfItems() { return (int)entries.size(); }

	virtual void selectCancel();
	virtual void selectStart(int item);
	virtual void selectItem(int item, bool doubleClick);

	virtual bool isSelectedItem(int item) { return item == selectedItem; }

	virtual void renderBackground() {}
	virtual void renderItem(int i, int x, int y, int h, Tesselator& t);
};

class PlayersScreen : public Screen
{
public:
	PlayersScreen();
	virtual ~PlayersScreen();

	virtual void init();
	virtual void setupPositions();
	virtual void tick();
	virtual void render(int xm, int ym, float a);
	virtual void buttonClicked(Button* button);
	virtual void mouseWheel(int x, int y, int dy);
	virtual bool handleBackEvent(bool isDown);
	virtual bool isInGameScreen();

private:
	void refreshPlayers();
	bool isIndexValid(int index);

	Touch::TButton bBack;
	Touch::TButton bAccount;
	Touch::TButton bJoin;
	Touch::THeader bHeader;
	PlayersList* playersList;

	bool _hasAccounts;
	std::string _accountName;
	bool _joining;
	int _onlineCount;
};

#endif /*NET_MINECRAFT_CLIENT_GUI_SCREENS__PlayersScreen_H__*/
