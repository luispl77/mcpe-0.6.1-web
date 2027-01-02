#include "OptionsScreen.h"

#include "StartMenuScreen.h"
#include "DialogDefinitions.h"
#include "../../Minecraft.h"
#include "../../renderer/Textures.h"
#include "../../renderer/gles.h"
#include "../../../AppPlatform.h"
#include "../../../platform/time.h"

#include "../components/OptionsPane.h"
#include "../components/ImageButton.h"
#include "../components/OptionsGroup.h"

#if defined(__EMSCRIPTEN__)
extern "C" void mcpe_request_screenshot();
#endif

namespace {
struct SkinPresetDef {
	const char* id;
	const char* label;
};

static const SkinPresetDef kSkinPresets[] = {
	{ "steve",     "Steve"     },
	{ "alex",      "Alex"      },
	{ "tuxedo",    "Tuxedo"    },
	{ "knight",    "Knight"    },
	{ "creeper",   "Creeper"   },
	{ "enderman",  "Enderman"  },
	{ "astronaut", "Astronaut" },
	{ "miner",     "Miner"     },
	{ "zombie",    "Zombie"    },
	{ "pigman",    "Pigman"    },
};
static const int kSkinPresetCount = (int)(sizeof(kSkinPresets) / sizeof(kSkinPresets[0]));
static const int kSkinBtnBaseId = 100;
static const int kSkinCustomBtnId = 200;
static const int kSkinUploadBtnId = 201;
static const int kScreenshotBtnId = 202;

static std::string skinDisplayName(const std::string& id) {
	if (id == "custom") return "Custom";
	for (int i = 0; i < kSkinPresetCount; ++i) {
		if (id == kSkinPresets[i].id) return kSkinPresets[i].label;
	}
	return "Steve";
}
}

OptionsScreen::OptionsScreen(ScreenId returnTo)
: btnClose(NULL),
  bHeader(NULL),
  currentOptionPane(NULL),
  selectedCategory(0),
  returnTo(returnTo),
  btnSkinCustom(NULL),
  btnSkinUpload(NULL),
  btnScreenshot(NULL),
  skinPreviewModel(0.0f, 0.0f),
  skinPreviewYaw(24.0f),
  draggingPreview(false),
  dragStartX(0),
  dragStartYaw(24.0f),
  previewX(0), previewY(0), previewW(0), previewH(0),
  skinLastVer(-1) {
}

OptionsScreen::~OptionsScreen() {
	if(btnClose != NULL) {
		delete btnClose;
		btnClose = NULL;
	}
	if(bHeader != NULL) {
		delete bHeader;
		bHeader = NULL;
	}
	for(std::vector<Touch::TButton*>::iterator it = categoryButtons.begin(); it != categoryButtons.end(); ++it) {
		if(*it != NULL) {
			delete *it;
			*it = NULL;
		}
	}
	for(std::vector<OptionsPane*>::iterator it = optionPanes.begin(); it != optionPanes.end(); ++it) {
		if(*it != NULL) {
			delete *it;
			*it = NULL;
		}
	}
	for(std::vector<Touch::TButton*>::iterator it = skinPresetButtons.begin(); it != skinPresetButtons.end(); ++it) {
		if(*it != NULL) {
			delete *it;
			*it = NULL;
		}
	}
	delete btnSkinCustom; btnSkinCustom = NULL;
	delete btnSkinUpload; btnSkinUpload = NULL;
	delete btnScreenshot; btnScreenshot = NULL;
	categoryButtons.clear();
	skinPresetButtons.clear();
}

void OptionsScreen::init() {
	bHeader = new Touch::THeader(0, "Options");
	btnClose = new ImageButton(1, "");
	ImageDef def;
	def.name = "gui/touchgui.png";
	def.width = 34;
	def.height = 26;

	def.setSrc(IntRectangle(150, 0, (int)def.width, (int)def.height));
	btnClose->setImageDef(def, true);

	categoryButtons.push_back(new Touch::TButton(2, "Controls"));
	categoryButtons.push_back(new Touch::TButton(3, "Graphics"));
	categoryButtons.push_back(new Touch::TButton(4, "Sound"));
	categoryButtons.push_back(new Touch::TButton(5, "Skin"));
	buttons.push_back(bHeader);
	buttons.push_back(btnClose);
	for(std::vector<Touch::TButton*>::iterator it = categoryButtons.begin(); it != categoryButtons.end(); ++it) {
		buttons.push_back(*it);
		tabButtons.push_back(*it);
	}

	for (int i = 0; i < kSkinPresetCount; ++i) {
		Touch::TButton* b = new Touch::TButton(kSkinBtnBaseId + i, kSkinPresets[i].label);
		b->visible = false;
		skinPresetButtons.push_back(b);
		buttons.push_back(b);
	}
	btnSkinCustom = new Touch::TButton(kSkinCustomBtnId, "Custom");
	btnSkinCustom->visible = false;
	buttons.push_back(btnSkinCustom);

	btnSkinUpload = new Touch::TButton(kSkinUploadBtnId, "Upload PNG");
	btnSkinUpload->visible = false;
	buttons.push_back(btnSkinUpload);

#if defined(__EMSCRIPTEN__)
	if (returnTo == SCREEN_PAUSE) {
		btnScreenshot = new Touch::TButton(kScreenshotBtnId, "Screenshot");
		buttons.push_back(btnScreenshot);
	}
#endif

	generateOptionScreens();
}

void OptionsScreen::setupSkinButtons() {
	if (categoryButtons.empty() || !categoryButtons[0]) return;
	const int paneX = categoryButtons[0]->width;
	const int paneY = bHeader->height;
	const int paneW = width - paneX;
	const int paneH = height - paneY;

	const int pad = 6;
	// Left column: 3D preview box (~36% of pane width, clamped)
	int pvW = (paneW * 36) / 100;
	if (pvW < 64) pvW = 64;
	if (pvW > 110) pvW = 110;
	previewX = paneX + pad;
	previewY = paneY + pad;
	previewW = pvW;
	previewH = paneH - pad * 2 - 14;
	if (previewH < 56) previewH = 56;

	// Right column: 2-column preset grid (5 rows x 2 cols) + bottom row (Custom | Upload PNG)
	const int gridX = previewX + previewW + pad;
	const int gridW = paneX + paneW - gridX - pad;
	const int gapX = 4;
	const int gapY = 3;
	const int colW = (gridW - gapX) / 2;
	const int rows = 5;
	const int availH = paneH - pad * 2 - 14; // leave 14px at bottom for 1-line status caption
	int btnH = (availH - gapY * rows) / (rows + 1);
	if (btnH > 22) btnH = 22;
	if (btnH < 15) btnH = 15;

	for (int i = 0; i < (int)skinPresetButtons.size(); ++i) {
		int r = i / 2;
		int c = i % 2;
		Touch::TButton* b = skinPresetButtons[i];
		b->x = gridX + c * (colW + gapX);
		b->y = paneY + pad + r * (btnH + gapY);
		b->width = colW;
		b->height = btnH;
	}

	const int bottomY = paneY + pad + rows * (btnH + gapY) + 2;
	const int customW = (gridW - gapX) * 42 / 100;
	const int uploadW = gridW - gapX - customW;
	if (btnSkinCustom) {
		btnSkinCustom->x = gridX;
		btnSkinCustom->y = bottomY;
		btnSkinCustom->width = customW;
		btnSkinCustom->height = btnH;
	}
	if (btnSkinUpload) {
		btnSkinUpload->x = gridX + customW + gapX;
		btnSkinUpload->y = bottomY;
		btnSkinUpload->width = uploadW;
		btnSkinUpload->height = btnH;
	}
}

void OptionsScreen::syncSkinSelection() {
	const bool showSkin = (selectedCategory == 3);
	std::string cur = minecraft->platform() ? minecraft->platform()->selectedSkin() : "steve";
	bool hasCust = minecraft->platform() ? minecraft->platform()->hasCustomSkin() : false;

	for (int i = 0; i < (int)skinPresetButtons.size(); ++i) {
		skinPresetButtons[i]->visible = showSkin;
		skinPresetButtons[i]->active = showSkin;
		skinPresetButtons[i]->selected = (cur == kSkinPresets[i].id);
	}
	if (btnSkinCustom) {
		btnSkinCustom->visible = showSkin;
		btnSkinCustom->active = showSkin && hasCust;
		btnSkinCustom->selected = (cur == "custom");
	}
	if (btnSkinUpload) {
		btnSkinUpload->visible = showSkin;
		btnSkinUpload->active = showSkin;
	}
}

void OptionsScreen::setupPositions() {
	int buttonHeight = btnClose->height;
	btnClose->x = width - btnClose->width;
	btnClose->y = 0;
	int offsetNum = 1;
	for(std::vector<Touch::TButton*>::iterator it = categoryButtons.begin(); it != categoryButtons.end(); ++it) {
		(*it)->x = 0;
		(*it)->y = offsetNum * buttonHeight;
		(*it)->selected = false;
		offsetNum++;
	}
	if (btnScreenshot) {
		btnScreenshot->x = 0;
		btnScreenshot->width = (categoryButtons.size() > 0 && categoryButtons[0]) ? categoryButtons[0]->width : 84;
		btnScreenshot->height = buttonHeight;
		int sy = offsetNum * buttonHeight + 4;
		if (sy + buttonHeight > height) sy = height - buttonHeight;
		btnScreenshot->y = sy;
	}
	bHeader->x = 0;
	bHeader->y = 0;
	bHeader->width = width - btnClose->width;
	bHeader->height = btnClose->height;
	for(std::vector<OptionsPane*>::iterator it = optionPanes.begin(); it != optionPanes.end(); ++it) {
		if(categoryButtons.size() > 0 && categoryButtons[0] != NULL) {
			(*it)->x = categoryButtons[0]->width;
			(*it)->y = bHeader->height;
			(*it)->width = width - categoryButtons[0]->width;
			(*it)->setupPositions();
		}
	}
	setupSkinButtons();
	selectCategory(selectedCategory);
}

void OptionsScreen::renderSkinPane(int xm, int ym, float a) {
	if (draggingPreview) {
		if (xm > -1000)
			skinPreviewYaw = dragStartYaw + (float)(xm - dragStartX) * 1.6f;
	} else {
		skinPreviewYaw = (float)getTimeS() * 34.0f;
	}

	// Subtle dark framed preview backdrop (native MCPE look)
	fill(previewX - 1, previewY - 1, previewX + previewW + 1, previewY + previewH + 1, 0xff5a5a5a);
	fill(previewX, previewY, previewX + previewW, previewY + previewH, 0xc814161a);

	// Render live 3D HumanoidModel wearing the selected skin
	std::string skinTex = minecraft->platform()
		? minecraft->platform()->resolvePlayerSkin("__self__")
		: "mob/char.png";
	if (skinTex.empty()) skinTex = "mob/char.png";

	glPushMatrix2();
	glEnable2(GL_DEPTH_TEST);
	glDepthFunc(GL_LEQUAL);
	glClear(GL_DEPTH_BUFFER_BIT);
	glEnable2(GL_TEXTURE_2D);
	glEnable2(GL_ALPHA_TEST);
	glDisable2(GL_CULL_FACE);
	glColor4f2(1.0f, 1.0f, 1.0f, 1.0f);

	float cx = (float)(previewX + previewW / 2);
	float cy = (float)(previewY + previewH / 2 + 2);
	float modelScale = ((float)previewH * 0.72f) / 32.0f;
	if (modelScale < 1.2f) modelScale = 1.2f;
	if (modelScale > 3.8f) modelScale = 3.8f;

	glTranslatef2(cx, cy, -200.0f);
	glScalef2(modelScale, modelScale, modelScale);
	glRotatef2(-8.0f, 1.0f, 0.0f, 0.0f);
	glRotatef2(skinPreviewYaw, 0.0f, 1.0f, 0.0f);
	glTranslatef2(0.0f, -8.0f, 0.0f);

	minecraft->textures->loadAndBindTexture(skinTex);
	float walkPos = (float)getTimeS() * 2.2f;
	skinPreviewModel.render(NULL, walkPos, 0.25f, 0.0f, 0.0f, 0.0f, 1.0f);

	glEnable2(GL_CULL_FACE);
	glDisable2(GL_ALPHA_TEST);
	glDisable2(GL_DEPTH_TEST);
	glPopMatrix2();

	// Active skin label centered under preview box
	std::string cur = minecraft->platform() ? minecraft->platform()->selectedSkin() : "steve";
	drawCenteredString(font, skinDisplayName(cur), previewX + previewW / 2, previewY + previewH + 4, 0xffffe080);

	// Crisp gold underline on whichever skin button is active
	for (int i = 0; i < (int)skinPresetButtons.size(); ++i) {
		Touch::TButton* b = skinPresetButtons[i];
		if (b->visible && b->selected) {
			fill(b->x + 2, b->y + b->height - 2, b->x + b->width - 2, b->y + b->height, 0xffffd84d);
		}
	}
	if (btnSkinCustom && btnSkinCustom->visible && btnSkinCustom->selected) {
		fill(btnSkinCustom->x + 2, btnSkinCustom->y + btnSkinCustom->height - 2,
		     btnSkinCustom->x + btnSkinCustom->width - 2, btnSkinCustom->y + btnSkinCustom->height, 0xffffd84d);
	}

	// Subtle 1-line status caption under the right grid
	if (minecraft->platform() && btnSkinCustom) {
		std::string msg = minecraft->platform()->skinStatusMessage();
		if (!msg.empty()) {
			bool ok = minecraft->platform()->skinStatusOk();
			int gx = btnSkinCustom->x;
			int gy = btnSkinCustom->y + btnSkinCustom->height + 4;
			drawString(font, msg, gx, gy, ok ? 0xffb8d8b8 : 0xffff7878);
		}
	}
}

void OptionsScreen::render( int xm, int ym, float a ) {
	renderBackground();
	super::render(xm, ym, a);
	int xmm = xm * width / minecraft->width;
	int ymm = ym * height / minecraft->height - 1;
	if (selectedCategory == 3) {
		renderSkinPane(xmm, ymm, a);
	} else if (currentOptionPane != NULL) {
		currentOptionPane->render(minecraft, xmm, ymm);
	}
}

void OptionsScreen::removed()
{
	draggingPreview = false;
}

void OptionsScreen::buttonClicked( Button* button ) {
	if(button == btnClose) {
		minecraft->reloadOptions();
		minecraft->screenChooser.setScreen(returnTo);
	} else if(button->id >= 2 && button->id < 2 + (int)categoryButtons.size()) {
		int categoryButton = button->id - categoryButtons[0]->id;
		selectCategory(categoryButton);
	} else if(selectedCategory == 3 && button->id >= kSkinBtnBaseId && button->id < kSkinBtnBaseId + kSkinPresetCount) {
		int idx = button->id - kSkinBtnBaseId;
		if (minecraft->platform()) {
			minecraft->platform()->selectSkin(kSkinPresets[idx].id);
			syncSkinSelection();
		}
	} else if(selectedCategory == 3 && button->id == kSkinCustomBtnId) {
		if (minecraft->platform() && minecraft->platform()->hasCustomSkin()) {
			minecraft->platform()->selectSkin("custom");
			syncSkinSelection();
		}
	} else if(selectedCategory == 3 && button->id == kSkinUploadBtnId) {
		if (minecraft->platform()) {
			minecraft->platform()->uploadCustomSkin();
		}
	} else if(btnScreenshot && button->id == kScreenshotBtnId) {
		minecraft->reloadOptions();
		minecraft->setScreen(NULL);
#if defined(__EMSCRIPTEN__)
		mcpe_request_screenshot();
#endif
	}
}

void OptionsScreen::selectCategory( int index ) {
	selectedCategory = index;
	int currentIndex = 0;
	for(std::vector<Touch::TButton*>::iterator it = categoryButtons.begin(); it != categoryButtons.end(); ++it) {
		(*it)->selected = (index == currentIndex);
		currentIndex++;
	}
	if (index < (int)optionPanes.size())
		currentOptionPane = optionPanes[index];
	else
		currentOptionPane = NULL;
	syncSkinSelection();
}

void OptionsScreen::generateOptionScreens() {
	// First 3 categories use OptionsPane; category 3 (Skin) renders directly cleanly.
	for (int i = 0; i < 3; ++i)
		optionPanes.push_back(new OptionsPane());

	if (minecraft->useTouchscreen()) {
		optionPanes[0]->createOptionsGroup("options.group.touch")
			.addOptionItem(&Options::Option::SENSITIVITY, minecraft)
			.addOptionItem(&Options::Option::USE_TOUCH_JOYPAD, minecraft);
	} else {
		optionPanes[0]->createOptionsGroup("options.group.mouse")
			.addOptionItem(&Options::Option::SENSITIVITY, minecraft)
			.addOptionItem(&Options::Option::INVERT_MOUSE, minecraft);
	}

	optionPanes[1]->createOptionsGroup("options.group.graphics")
		.addOptionItem(&Options::Option::RENDER_DISTANCE, minecraft)
		.addOptionItem(&Options::Option::GRAPHICS, minecraft)
		.addOptionItem(&Options::Option::AMBIENT_OCCLUSION, minecraft);
	optionPanes[1]->createOptionsGroup("options.group.camera")
		.addOptionItem(&Options::Option::VIEW_BOBBING, minecraft)
		.addOptionItem(&Options::Option::THIRD_PERSON, minecraft);

	optionPanes[2]->createOptionsGroup("options.group.volume")
		.addOptionItem(&Options::Option::SOUND, minecraft);
}

void OptionsScreen::mouseClicked( int x, int y, int buttonNum ) {
	if (selectedCategory == 3) {
		if (x >= previewX && x <= previewX + previewW && y >= previewY && y <= previewY + previewH) {
			draggingPreview = true;
			dragStartX = x;
			dragStartYaw = skinPreviewYaw;
		}
	} else if (currentOptionPane != NULL) {
		currentOptionPane->mouseClicked(minecraft, x, y, buttonNum);
	}
	super::mouseClicked(x, y, buttonNum);
}

void OptionsScreen::mouseReleased( int x, int y, int buttonNum ) {
	draggingPreview = false;
	if (selectedCategory != 3 && currentOptionPane != NULL)
		currentOptionPane->mouseReleased(minecraft, x, y, buttonNum);
	super::mouseReleased(x, y, buttonNum);
}

void OptionsScreen::tick() {
	if (selectedCategory == 3) {
		if (minecraft->platform()) {
			int v = minecraft->platform()->skinCatalogVersion();
			if (v != skinLastVer) {
				skinLastVer = v;
				syncSkinSelection();
			}
		}
	} else if (currentOptionPane != NULL) {
		currentOptionPane->tick(minecraft);
	}
	super::tick();
}
