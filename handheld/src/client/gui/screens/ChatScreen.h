#ifndef NET_MINECRAFT_CLIENT_GUI_SCREENS__ChatScreen_H__
#define NET_MINECRAFT_CLIENT_GUI_SCREENS__ChatScreen_H__

#include "../Screen.h"
#include "../ChatMentions.h"
#include <vector>
#include "../components/Button.h"
#include "../components/TextBox.h"

struct CommandChip {
	std::string label;
	std::string insertText; // full replacement for tInput.text when applied
	bool isCommand;         // true = /command, false = arg (player/time/coords)
	int x, y, w, h;
};

class ChatScreen: public Screen
{
public:
	ChatScreen(const std::string& initialText = "");
	virtual ~ChatScreen();

	virtual void init();
	virtual void setupPositions();
	virtual void removed();
	virtual void render(int xm, int ym, float a);
	virtual bool handleBackEvent(bool isDown);
	virtual bool isPauseScreen() { return false; }
	virtual bool isInGameScreen() { return false; }
	virtual bool isChatScreen() { return true; }
	virtual bool renderGameBehind() { return true; }
	virtual int fieldHitAt(int x, int y);
	virtual bool focusFieldAt(int x, int y);
	virtual void setMobileInputText(const std::string& text);

protected:
	virtual void buttonClicked(Button* button);
	virtual void mouseClicked(int x, int y, int buttonNum);
	virtual void mouseReleased(int x, int y, int buttonNum);
	virtual void mouseWheel(int x, int y, int dy);
	virtual void keyPressed(int eventKey);
	virtual void keyboardNewChar(char inputChar);

private:
	void submitMessage();
	void closeChat();
	void updateMentionChips();
	bool applyMentionChip(int index);

	TextBox tInput;
	Touch::TButton bMention;
	Touch::TButton bSend;
	Touch::TButton bClose;
	double _openedAt;
	std::vector<ChatMentions::MentionChip> _mentionChips;
	std::vector<CommandChip> _commandChips;
	int _mentionStripY;
	int _mentionStripH;
	bool _chatDragActive;
	bool _chatDragged;
	int _chatDragStartY;
	int _chatDragLastY;
	int _chatDragAccum;
};

#endif /*NET_MINECRAFT_CLIENT_GUI_SCREENS__ChatScreen_H__*/
