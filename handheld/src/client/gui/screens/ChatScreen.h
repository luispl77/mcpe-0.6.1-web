#ifndef NET_MINECRAFT_CLIENT_GUI_SCREENS__ChatScreen_H__
#define NET_MINECRAFT_CLIENT_GUI_SCREENS__ChatScreen_H__

#include "../Screen.h"
#include "../components/Button.h"
#include "../components/TextBox.h"

class ChatScreen: public Screen
{
public:
	ChatScreen();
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

protected:
	virtual void buttonClicked(Button* button);
	virtual void mouseClicked(int x, int y, int buttonNum);
	virtual void keyPressed(int eventKey);
	virtual void keyboardNewChar(char inputChar);

private:
	void submitMessage();
	void closeChat();

	TextBox tInput;
	Touch::TButton bSend;
	Touch::TButton bClose;
	double _openedAt;
};

#endif /*NET_MINECRAFT_CLIENT_GUI_SCREENS__ChatScreen_H__*/
