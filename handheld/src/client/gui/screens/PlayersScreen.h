#ifndef NET_MINECRAFT_CLIENT_GUI_SCREENS__PlayersScreen_H__
#define NET_MINECRAFT_CLIENT_GUI_SCREENS__PlayersScreen_H__

#include "../Screen.h"
#include "../ChatMentions.h"
#include "../components/Button.h"
#include "../components/TextBox.h"
#include "../components/RolledSelectionListV.h"
#include <string>
#include <vector>

struct PlayerDirectoryEntry
{
	std::string name;
	bool online;
	std::string serverName;
	std::string serverMode;
	unsigned int route;
	bool locked;
	bool moderator;
	bool banned;
	int friendStatus; // 0 = none, 1 = friend, 2 = incoming request, 3 = outgoing request
	bool dmUnread;
};

struct LobbyChatMessage
{
	int id;
	std::string user;
	long long tsSec;
	bool online;
	bool moderator;
	std::string role;
	std::string text;
};

struct DmThreadEntry
{
	std::string peer;
	bool online;
	bool moderator;
	int lastId;
	std::string lastFrom;
	long long lastTsSec;
	bool unread;
	std::string lastText;
};

struct DmHeaderChip
{
	std::string peer; // empty = Global Chat
	std::string label;
	bool active;
	bool unread;
	int x, y, w, h;
};

struct ChatWrappedLine
{
	bool isFirst;
	bool mentionsSelf;
	bool isOwner;
	std::string user;
	unsigned int userColor;
	std::string body;
	std::string age;
};

class PlayersList : public RolledSelectionListV
{
public:
	PlayersList(Minecraft* mc, int width, int height)
	:	RolledSelectionListV(mc, width, height, 0, width, 26, height - 28, 34),
		selectedItem(-1),
		startSelected(-1),
		friendsMode(false)
	{}

	std::vector<PlayerDirectoryEntry> entries;
	std::string selfName;
	int selectedItem;
	int startSelected;
	bool friendsMode;

	virtual int getNumberOfItems() { return (int)entries.size(); }

protected:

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
	virtual void removed();
	virtual void tick();
	virtual void render(int xm, int ym, float a);
	virtual void buttonClicked(Button* button);
	virtual void mouseClicked(int x, int y, int buttonNum);
	virtual void mouseReleased(int x, int y, int buttonNum);
	virtual void mouseWheel(int x, int y, int dy);
	virtual void keyPressed(int eventKey);
	virtual bool handleBackEvent(bool isDown);
	virtual bool isInGameScreen();
	virtual bool isChatScreen() { return _activeTab == 2; }
	virtual bool isCompactKeyboardScreen() { return _activeTab == 2; }
	virtual int fieldHitAt(int x, int y);
	virtual bool focusFieldAt(int x, int y);
	virtual void setMobileInputText(const std::string& text);

private:
	void setTab(int tab);
	bool isModChat() const { return _dmPeer == "#mods"; }
	void openModChat();
	void openDmWith(const std::string& peer);
	void closeDmConversation();
	void refreshPlayers();
	void refreshChat();
	void refreshDmThreads();
	void rebuildChatLines();
	void submitChat();
	void updateMentionChips();
	bool applyMentionChip(int index);
	void rebuildDmChips();
	void renderChatPanel(int xm, int ym);
	bool isIndexValid(int index);
	void updatePlayerActionButtons();
	void layoutBottomActionBar();

	Touch::TButton bBack;
	Touch::TButton bTabFriends;
	Touch::TButton bTabPlayers;
	Touch::TButton bTabChat;
	Touch::TButton bAccount;
	Touch::TButton bJoin;
	Touch::TButton bMessage;
	Touch::TButton bFriend;
	Touch::TButton bDecline;
	Touch::TButton bMod;
	Touch::TButton bBan;
	Touch::TButton bSend;
	Touch::TButton bMention;
	Touch::TButton bSignInChat;
	TextBox tChatInput;
	PlayersList* playersList;

	bool _hasAccounts;
	std::string _accountName;
	bool _isOwner;
	bool _isModerator;
	int _lastModStatus;
	int _lastFriendStatus;
	std::string _modNotice;
	bool _modNoticeIsError;
	double _modNoticeUntil;
	bool _joining;
	int _onlineCount;
	int _pendingFriendCount;
	int _activeTab; // 0 = Friends, 1 = Players, 2 = Chat

	std::string _dmPeer; // empty = Global Chat, non-empty = DM peer
	std::vector<DmThreadEntry> _dmThreads;
	std::vector<DmHeaderChip> _dmChips;
	std::string _lastDmThreadsRaw;

	std::vector<LobbyChatMessage> _chatMessages;
	std::vector<ChatWrappedLine> _chatLines;
	std::string _lastChatRaw;
	int _lastWrapWidth;
	float _chatScroll; // pixels scrolled UP from bottom (0 = pinned to newest)
	float _chatScrollVel;
	bool _chatDragging;
	int _chatDragPointerId;
	float _chatDragLastY;
	double _chatLastFrameTime;

	int _lastSendStatus;
	std::string _chatError;
	bool _chatErrorIsNotice;
	double _chatErrorUntil;

	std::vector<ChatMentions::MentionChip> _mentionChips;
	int _mentionStripY;
	int _mentionStripH;
	int _lastMentionAlertId;
	bool _chatLoadedOnce;
};

#endif /*NET_MINECRAFT_CLIENT_GUI_SCREENS__PlayersScreen_H__*/
