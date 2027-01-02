#ifndef NET_MINECRAFT_CLIENT_GUI_SCREENS__InBedScreen_H__
#define NET_MINECRAFT_CLIENT_GUI_SCREENS__InBedScreen_H__

#include "../Screen.h"
class Button;

class InBedScreen: public Screen
{
public:
	InBedScreen();

	virtual ~InBedScreen();

	void init();

	void setupPositions();

	void render(int xm, int ym, float a);

	void buttonClicked(Button* button);

	bool isInBedScreen() { return true; }

	bool handleBackEvent(bool isDown);

	int fieldHitAt(int x, int y);

	bool focusFieldAt(int x, int y);

protected:
	void keyPressed(int eventKey);

	void mouseClicked(int x, int y, int buttonNum);

private:
	Button* bWakeUp;
	Button* bChat;
};

#endif /*NET_MINECRAFT_CLIENT_GUI_SCREENS__InBedScreen_H__*/
