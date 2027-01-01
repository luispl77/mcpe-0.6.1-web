#ifndef NET_MINECRAFT_CLIENT_GUI_SCREENS__TextEditScreen_H__
#define NET_MINECRAFT_CLIENT_GUI_SCREENS__TextEditScreen_H__

//package net.minecraft.client.gui;

#include "../Screen.h"
#include <string>
#include "../components/ImageButton.h"
class SignTileEntity;
class Button;
class TextEditScreen: public Screen
{
    typedef Screen super;
public:
	TextEditScreen(SignTileEntity* signEntity);
	~TextEditScreen();
    void init();
	void tick();
	void removed();
	void updateEvents();
	bool handleBackEvent(bool isDown);
	void render(int xm, int ym, float a);
	virtual void lostFocus();
	virtual void keyPressed(int eventKey);
	virtual void keyboardNewChar(char inputChar);
	virtual void mouseClicked(int x, int y, int buttonNum);
	virtual bool isCompactKeyboardScreen() { return true; }
	virtual bool isEditingSign(const void* s) const { return s != NULL && s == (const void*)sign; }
	virtual int fieldHitAt(int x, int y);
	virtual int getMobileInputMode() { return 2; }
	virtual int getMobileInputMaxLength();
	virtual std::string getMobileInputText();
	virtual void setMobileInputText(const std::string& text);
	virtual void submitMobileInput();
	virtual void mobileBackspaceEmpty();
	virtual bool getMobileInputRect(int& x, int& y, int& w, int& h);
	void setupPositions();
	void buttonClicked(Button* button);
protected:
	bool isShowingKeyboard;
	SignTileEntity* sign;
	int frame;
	int line;
private:
	void getSignLayout(float& outScale, float& outTopY) const;
	void finishEditing();
	ImageButton btnClose;
	bool _syncDirty;
	bool _closed;
};

#endif /*NET_MINECRAFT_CLIENT_GUI_SCREENS__TextEditScreen_H__*/
