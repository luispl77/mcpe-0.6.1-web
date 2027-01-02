#ifndef NET_MINECRAFT_CLIENT_GUI_SCREENS__OptionsScreen_H__
#define NET_MINECRAFT_CLIENT_GUI_SCREENS__OptionsScreen_H__

#include "../Screen.h"
#include "../components/Button.h"
#include "../../model/HumanoidModel.h"
#include "ScreenChooser.h"

class ImageButton;
class OptionsPane;

class OptionsScreen: public Screen
{
	typedef Screen super;
	void init();

	void generateOptionScreens();
	void setupSkinButtons();
	void syncSkinSelection();
	void renderSkinPane(int xm, int ym, float a);

public:
	/** `returnTo` is where the close button goes. Reaching the options from
	    the pause menu and being dropped back at the title screen would mean
	    leaving the world, so the caller says where it came from. */
	OptionsScreen(ScreenId returnTo = SCREEN_STARTMENU);
	~OptionsScreen();
	void setupPositions();
	void buttonClicked( Button* button );
	void render(int xm, int ym, float a);
	void removed();
	void selectCategory(int index);

	virtual void mouseClicked( int x, int y, int buttonNum );
	virtual void mouseReleased( int x, int y, int buttonNum );
	virtual void tick();
private:
	Touch::THeader* bHeader;
	ImageButton* btnClose;
	std::vector<Touch::TButton*> categoryButtons;
	std::vector<OptionsPane*> optionPanes;
	OptionsPane* currentOptionPane;
	int selectedCategory;
	ScreenId returnTo;

	// Skin tab UI (zero Start Menu clutter — lives cleanly inside Options -> Skin)
	std::vector<Touch::TButton*> skinPresetButtons;
	Touch::TButton* btnSkinCustom;
	Touch::TButton* btnSkinUpload;
	Touch::TButton* btnScreenshot;
	HumanoidModel skinPreviewModel;
	float skinPreviewYaw;
	bool draggingPreview;
	int dragStartX;
	float dragStartYaw;
	int previewX, previewY, previewW, previewH;
	int skinLastVer;
};

#endif /*NET_MINECRAFT_CLIENT_GUI_SCREENS__OptionsScreen_H__*/
