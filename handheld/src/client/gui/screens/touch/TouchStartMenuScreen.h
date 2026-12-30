#ifndef NET_MINECRAFT_CLIENT_GUI_SCREENS_TOUCH__TouchStartMenuScreen_H__
#define NET_MINECRAFT_CLIENT_GUI_SCREENS_TOUCH__TouchStartMenuScreen_H__

#include "../../Screen.h"
#include "../../components/LargeImageButton.h"


class BuyButton: public ImageButton {
	typedef ImageButton super;
public:
	BuyButton(int id);
	void render(Minecraft* minecraft, int xm, int ym);
};


namespace Touch {

class StartMenuScreen: public Screen
{
public:
	StartMenuScreen();
	virtual ~StartMenuScreen();
	
	void init();
	void setupPositions();
	
	void tick();
	void render(int xm, int ym, float a);

	void buttonClicked(Button* button);
	bool handleBackEvent(bool isDown);
	bool isInGameScreen();
private:
	void _updateLicense();
	
	LargeImageButton bHost;
	LargeImageButton bJoin;
	LargeImageButton bOptions;
	void _syncInstallUi();

	TButton bTest;
	TButton bMusic;
	TButton bDiscord;
	TButton bInstall;
	TButton bDismissInstall;
	TButton bInstallClose;
	BuyButton bBuy;
	float _savedMusicVol;
	bool _canInstall;
	bool _installDismissed;
	bool _showInstallModal;
	int _installBarX;
	int _installBarY;
	int _installBarW;
	int _installBarH;

	std::string copyright;
	int copyrightPosX;

	std::string version;
	int versionPosX;
	std::string signedInAs;
};
};

#endif /*NET_MINECRAFT_CLIENT_GUI_SCREENS_TOUCH__TouchStartMenuScreen_H__*/
