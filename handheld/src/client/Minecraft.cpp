#include "Minecraft.h"

#if defined(__APPLE__)
    #include <TargetConditionals.h>
#endif

#if defined(APPLE_DEMO_PROMOTION)
    #define NO_NETWORK
#endif

#if defined(RPI)
	#define CREATORMODE
#endif

#include "../network/RakNetInstance.h"
#include "../network/WebRakNetInstance.h"
#include "../network/ClientSideNetworkHandler.h"
#include "../network/ServerSideNetworkHandler.h"
//#include "../network/Packet.h"
#include "../world/entity/player/Inventory.h"
#include "../world/level/chunk/ChunkCache.h"
#include "../world/level/tile/Tile.h"
#include "../world/level/storage/LevelStorageSource.h"
#include "../world/level/storage/LevelStorage.h"
#include "player/input/KeyboardInput.h"
#ifndef STANDALONE_SERVER
#include "player/input/touchscreen/TouchInputHolder.h"
#endif
#include "player/LocalPlayer.h"
#include "gamemode/CreativeMode.h"
#include "gamemode/SurvivalMode.h"
#include "player/LocalPlayer.h"
#ifndef STANDALONE_SERVER
#include "particle/ParticleEngine.h"
#if defined(__EMSCRIPTEN__)
extern "C" void mcpe_notify_screen_changed();
#endif
#include "gui/Screen.h"
#include "gui/Font.h"
#include "gui/screens/RenameMPLevelScreen.h"
#include "sound/SoundEngine.h"
#endif
#ifdef __EMSCRIPTEN__
	#include <emscripten.h>
#endif
#include "../platform/CThread.h"
#include "../platform/input/Mouse.h"
#include "../AppPlatform.h"
#include "../Performance.h"
#include "../LicenseCodes.h"
#include "../util/PerfTimer.h"
#include "../util/PerfRenderer.h"
#include "player/input/MouseBuildInput.h"

#include "../world/Facing.h"

#include "../network/packet/PlaceBlockPacket.h"

#include "player/input/IInputHolder.h"
#ifndef STANDALONE_SERVER
#include "player/input/touchscreen/TouchscreenInput.h"

#include "player/input/ControllerTurnInput.h"
#include "player/input/XperiaPlayInput.h"

#endif

#include "player/input/MouseTurnInput.h"
#include "../world/entity/MobFactory.h"
#include "../world/entity/animal/Animal.h"
#include "../world/level/MobSpawner.h"
#include "../util/Mth.h"
#include "../network/packet/InteractPacket.h"
#ifndef STANDALONE_SERVER
#include "gui/screens/PrerenderTilesScreen.h"
#include "renderer/Textures.h"
#include "gui/screens/DeathScreen.h"
#endif

#include "../network/packet/RespawnPacket.h"
#include "IConfigListener.h"
#include "../world/entity/MobCategory.h"
#ifndef STANDALONE_SERVER
#include "gui/screens/FurnaceScreen.h"
#endif
#include "../world/Difficulty.h"
#include "../server/ServerLevel.h"
#ifdef CREATORMODE
#include "../server/CreatorLevel.h"
#endif
#include "../network/packet/AdventureSettingsPacket.h"
#include "../network/packet/SetSpawnPositionPacket.h"
#include "../network/packet/SendInventoryPacket.h"
#include "../network/command/CommandServer.h"
#include "gamemode/CreatorMode.h"
#ifndef STANDALONE_SERVER
#include "gui/screens/ArmorScreen.h"
#include "gui/screens/ChatScreen.h"
#endif
#include "../world/level/levelgen/synth/ImprovedNoise.h"
#ifndef STANDALONE_SERVER
#include "renderer/tileentity/TileEntityRenderDispatcher.h"
#endif

#ifndef STANDALONE_SERVER
#include "renderer/ptexture/DynamicTexture.h"
#include "renderer/GameRenderer.h"
#include "renderer/ItemInHandRenderer.h"
#include "renderer/LevelRenderer.h"
#include "renderer/entity/EntityRenderDispatcher.h"
#include "gui/Screen.h"
#include "gui/Font.h"
#include "gui/screens/RenameMPLevelScreen.h"
#include "gui/screens/DisconnectionScreen.h"
#include "gui/screens/ReconnectScreen.h"
#include "sound/SoundEngine.h"
#endif

static void checkGlError(const char* tag) {
#ifdef GLDEBUG
	while (1) {
        const int errCode = glGetError();
        if (errCode == GL_NO_ERROR) break;

		LOGE("################\nOpenGL-error @ %s : #%d\n", tag, errCode);
	}
#endif /*GLDEBUG*/
}

/*static*/
const char* Minecraft::progressMessages[] = {
	"Locating server",
	"Building terrain",
	"Preparing",
	"Saving chunks"
};

int Minecraft::customDebugId = Minecraft::CDI_NONE;

#if defined(_MSC_VER)
	#pragma warning( disable : 4355 ) // 'this' pointer in initialization list which is perfectly legal
#endif

bool Minecraft::useAmbientOcclusion = false;

Minecraft::Minecraft()
:	user(NULL),
	level(NULL),
	player(NULL),
	cameraTargetPlayer(NULL),
	levelRenderer(NULL),
	gameRenderer(NULL),
#ifndef STANDALONE_SERVER
	particleEngine(NULL),
	_perfRenderer(NULL),
#endif
	_commandServer(NULL),
#ifndef STANDALONE_SERVER
	textures(NULL),
#endif
	lastTickTime(-1),
	lastTime(0),
	ticksSinceLastUpdate(0),
	gameMode(NULL),
	_isCreativeMode(false),
	mouseGrabbed(true),
	_musicOn(false),
	_musicVolume(-1.0f),
	missTime(0),
	pause(false),
	_running(false),
	timer(20),
#ifndef STANDALONE_SERVER
	gui(this),
#endif
	netCallback(NULL),
#ifndef STANDALONE_SERVER
	screen(NULL),
	font(NULL),
#endif
	screenMutex(false),
#ifndef STANDALONE_SERVER
	scheduledScreen(NULL),
	hasScheduledScreen(false),
	soundEngine(NULL),
#endif
	ticks(0),
	isGeneratingLevel(false),
	_hasSignaledGeneratingLevelFinished(true),
	_prepChunkIndex(0),
	_prepInProgress(false),
	_prepPhase(0),
	generateLevelThread(NULL),
	progressStagePercentage(0),
	progressStageStatusId(0),
	isLookingForMultiplayer(false),
	_licenseId(LicenseCodes::WAIT_PLATFORM_NOT_READY),
	inputHolder(0),
	_supportsNonTouchscreen(false),
#ifndef STANDALONE_SERVER
	screenChooser(this),
#endif
	width(1), height(1),
	//_respawnPlayerTicks(-1),
#ifdef __APPLE__
    _isSuperFast(false),
#endif
	_powerVr(false),
	commandPort(4711),
	reserved_d1(0),reserved_d2(0),
	reserved_f1(0),reserved_f2(0),
	_lastServer(NULL),
	_hasLastServer(false),
	_disconnectPending(false),
	_disconnectNoReconnect(false),
	_reconnecting(false)
{
//#ifdef ANDROID

#if defined(NO_NETWORK)
    raknetInstance = new IRakNetInstance();
#elif defined(MC_WASM)
	// Not RakNetInstance: in a browser its pingForHosts() takes RakPeer through
	// a Startup() that cannot succeed and then pings anyway, off the end of an
	// empty socketList. This one lists players from the lobby service instead of
	// broadcasting, and carries the game's traffic over a WebSocket relay rather
	// than UDP -- see WebRakNetInstance.h for the whole mechanism. With no relay
	// configured, which is what github.io serves, it lists and refuses to join.
	raknetInstance = new WebRakNetInstance();
#else
	raknetInstance = new RakNetInstance();
#endif
#ifndef STANDALONE_SERVER
	soundEngine = new SoundEngine(20.0f);
	soundEngine->init(this, &options);
#endif
	//setupPieces();
}

Minecraft::~Minecraft()
{
	delete _lastServer;
	_lastServer = NULL;
	delete netCallback;
	delete raknetInstance;
#ifndef STANDALONE_SERVER
	delete levelRenderer;
	delete gameRenderer;
	delete particleEngine;

	delete soundEngine;
#endif
	delete gameMode;
#ifndef STANDALONE_SERVER
	delete font;
	delete textures;

	if (screen != NULL) {
		delete screen;
		screen = NULL;
	}
#endif
	if (level != NULL) {
		level->saveGame();
		if (level->getChunkSource())
			level->getChunkSource()->saveAll(true);
		delete level->getLevelStorage();
		delete level;
		level = NULL;
	}

	//delete player;
	delete user;
	delete inputHolder;

	delete storageSource;
	delete _perfRenderer;
	delete _commandServer;

	MobFactory::clearStaticTestMobs();
#ifndef STANDALONE_SERVER
	EntityRenderDispatcher::destroy();
#endif
}

// Only called by server
void Minecraft::selectLevel( const std::string& levelId, const std::string& levelName, const LevelSettings& settings )
{
#if defined(CREATORMODE)
	level = new CreatorLevel(
#else
	level = new ServerLevel(
#endif
		storageSource->selectLevel(levelId, false),
		levelName,
		settings,
		SharedConstants::GeneratorVersion);

	// note: settings is useless beyond this point, since it's
	//       either copied to LevelData (or LevelData read from file)
	setLevel(level, "Generating level");
	setIsCreativeMode(level->getLevelData()->getGameType() == GameType::Creative);
	_running = true;
}

void Minecraft::setLevel(Level* level, const std::string& message /* ="" */, LocalPlayer* forceInsertPlayer /* = NULL */) {
	cameraTargetPlayer = NULL;
	LOGI("Seed is %ld\n", level->getSeed());

	if (level != NULL) {
		level->raknetInstance = raknetInstance;
        gameMode->initLevel(level);
#if defined(MC_WASM)
		// hostMultiplayer() is what tells the lobby a world is running, but its
		// signature carries only the player's name. This is the first point the
		// world has one, and selectLevel() runs it before hostMultiplayer().
		if (level->getLevelData())
			mcpeLobbySetWorld(level->getLevelData()->getLevelName());
#endif

		if (!player && forceInsertPlayer)
		{
			player = forceInsertPlayer;
			if (!level->isClientSide)
				player->resetPos(false);
			//level->addEntity(forceInsertPlayer);
		}
		else if (player != NULL) {
			player->resetPos(false);
			if (level != NULL) {
				level->addEntity(player);
			}
		}
		this->level = level;
		_hasSignaledGeneratingLevelFinished = false;
		// Threads in wasm mean pthreads, which mean SharedArrayBuffer, which
		// means COOP/COEP response headers -- and GitHub Pages cannot send
		// those. Generating on the main thread just blocks for a second or two.
#if defined(STANDALONE_SERVER) || defined(__EMSCRIPTEN__)
		const bool threadedLevelCreation = false;
#else
		const bool threadedLevelCreation = true;
#endif

		if (threadedLevelCreation) {
			// Threaded
			// "Lock"
			isGeneratingLevel = true;
			generateLevelThread = new CThread(Minecraft::prepareLevel_tspawn, this);
		} else {
#if defined(MC_WASM)
			// Same lock, driven from update() a slice at a time instead of by a
			// thread, so the frame in between paints ProgressScreen and the bar
			// moves. Running it here would block the page's only thread for the
			// whole generation and nothing would be drawn at all.
			isGeneratingLevel = true;
			_prepInProgress = true;
			prepareLevelBegin();
#else
			// Non-threaded
			generateLevel("Currently not used", level);
#endif
		}
    } else {
        player = NULL;
    }

    this->lastTickTime = 0;
	this->_running = true;
}

void Minecraft::leaveGame(bool renameLevel /*=false*/)
{
    if (isGeneratingLevel || !_hasSignaledGeneratingLevelFinished)
        return;
	_disconnectPending = false;
	_reconnecting = false;
#ifndef STANDALONE_SERVER
	gui.clearMessages();
#endif
    
	isGeneratingLevel = false;
	bool saveLevel = level && (!level->isClientSide || renameLevel);

	if (level && level->isClientSide && player && !isCreativeMode() && raknetInstance) {
		SendInventoryPacket finalInv(player, false);
		raknetInstance->send(finalInv);
	}
	raknetInstance->disconnect();
	if (saveLevel) {
		if (level->isClientSide && renameLevel) {
			// Multiplayer join skips upfront saving of TempLevelId; save all chunks now if copying map.
			level->saveLevelData();
			level->getChunkSource()->saveAll(false);
			level->saveGame();
		} else {
			// If server or wanting to save level as client, save all unsaved chunks!
			level->getChunkSource()->saveAll(true);
		}
	}

	LOGI("Clearing levels\n");

	cameraTargetPlayer = NULL;
#ifndef STANDALONE_SERVER
	levelRenderer->setLevel(NULL);
	particleEngine->setLevel(NULL);
#endif
	LOGI("Erasing callback\n");
	delete netCallback;
	netCallback = NULL;

	LOGI("Erasing level\n");
	if (level != NULL) {
		delete level->getLevelStorage();
		delete level;
		level = NULL;
	}
	//delete player;
	player = NULL;
	cameraTargetPlayer = NULL;

	_running = false;
#ifndef STANDALONE_SERVER
	if (renameLevel) {
		setScreen(new RenameMPLevelScreen(LevelStorageSource::TempLevelId));
	}
	else
		screenChooser.setScreen(SCREEN_STARTMENU);
#endif
}

void Minecraft::handleUnexpectedDisconnect(const std::string& reason, bool allowReconnect)
{
	if (_disconnectPending && _disconnectNoReconnect && allowReconnect)
		return;
	_disconnectPending = true;
	_disconnectNoReconnect = !allowReconnect;
	_disconnectReason = reason;
}

void Minecraft::cleanupMultiplayerForReconnect()
{
	isGeneratingLevel = false;
	_hasSignaledGeneratingLevelFinished = true;
	_prepInProgress = false;
	isLookingForMultiplayer = false;
	if (raknetInstance)
		raknetInstance->disconnect();
	cameraTargetPlayer = NULL;
#ifndef STANDALONE_SERVER
	if (levelRenderer) levelRenderer->setLevel(NULL);
	if (particleEngine) particleEngine->setLevel(NULL);
#endif
	delete netCallback;
	netCallback = NULL;
	if (level != NULL) {
		delete level->getLevelStorage();
		delete level;
		level = NULL;
	}
	player = NULL;
	cameraTargetPlayer = NULL;
	_running = false;
	progressStageStatusId = 0;
	progressStagePercentage = 0;
}

void Minecraft::forceLeaveGame()
{
	_disconnectPending = false;
	_disconnectNoReconnect = false;
	_reconnecting = false;
	cleanupMultiplayerForReconnect();
#ifndef STANDALONE_SERVER
	screenChooser.setScreen(SCREEN_STARTMENU);
#endif
}

bool Minecraft::beginReconnectAttempt(const PingedCompatibleServer& server)
{
	cleanupMultiplayerForReconnect();
	_reconnecting = true;
	locateMultiplayer();
	return joinMultiplayer(server);
}

void Minecraft::openReconnectScreen(const std::string& reason, bool manualRetry)
{
#ifndef STANDALONE_SERVER
	_disconnectPending = false;
	cleanupMultiplayerForReconnect();
	if (_hasLastServer && _lastServer) {
		setScreen(new ReconnectScreen(*_lastServer, _lastServerId, reason, manualRetry));
	} else {
		setScreen(new DisconnectionScreen(reason, false));
	}
#endif
}

void Minecraft::prepareLevel(const std::string& title) {
	// Straight through, exactly as this always ran. Only the web splits it up;
	// see prepareLevelChunkStep and the note in Minecraft.h.
	prepareLevelBegin();
	prepareLevelChunkStep(-1);
	prepareLevelFinish();
}

void Minecraft::prepareLevelBegin() {
	LOGI("status: 1\n");
	progressStageStatusId = 1;
	progressStagePercentage = 0;

	// Dont update lights if we load the level (ok, actually just with leveldata version=1.+(?))
	if (!level->isNew())
		level->setUpdateLights(false);

	// Both reset here rather than at construction: this runs for every world
	// load, and a second one starting at the phase the first finished on would
	// skip straight past generating anything.
	_prepChunkIndex = 0;
	_prepPhase = 0;
}

/** The expensive pass: one getTile per chunk column, which is what actually
    generates the world, plus the light settling behind it.

    It was two nested loops over x and z. They are folded into one index so the
    pass can stop between any two chunks and pick up next frame -- the whole
    point of the split. The arithmetic below reproduces the original bounds:
    both loops ran from 8 to CHUNK_CACHE_WIDTH * CHUNK_WIDTH stepping a chunk,
    which is CHUNK_CACHE_WIDTH steps each, so the index divides and remainders
    straight back into them. */
bool Minecraft::prepareLevelChunkStep(int maxIterations) {
	const int Max = CHUNK_CACHE_WIDTH * CHUNK_CACHE_WIDTH;
	int done = 0;

	while (_prepChunkIndex < Max) {
		if (maxIterations > 0 && done >= maxIterations)
			return false;

		const int x = 8 + (_prepChunkIndex / CHUNK_CACHE_WIDTH) * CHUNK_WIDTH;
		const int z = 8 + (_prepChunkIndex % CHUNK_CACHE_WIDTH) * CHUNK_WIDTH;

		progressStagePercentage = 100 * _prepChunkIndex / Max;
		++_prepChunkIndex;
		++done;

		level->getTile(x, 64, z);
		if (level->isNew())
			while (level->updateLights())
				;
	}

	return true;
}

void Minecraft::prepareLevelFinish() {
	prepareLevelSave();
	prepareLevelPrepare();
}

void Minecraft::prepareLevelSave() {
	level->setUpdateLights(true);
	level->relightSkyGaps();

	for (int x = 0; x < CHUNK_CACHE_WIDTH; x++)
	{
		for (int z = 0; z < CHUNK_CACHE_WIDTH; z++)
		{
			LevelChunk* chunk = level->getChunk(x, z);
			if (chunk && !chunk->createdFromSave)
			{
				chunk->unsaved = false;
				chunk->clearUpdateMap();
			}
		}
	}

	if (!level->isClientSide) {
		LOGI("status: 3\n");
		progressStageStatusId = 3;
		if (level->isNew()) {
			level->setInitialSpawn(); // @note: should obviously be called from Level itself
			level->saveLevelData();
			level->getChunkSource()->saveAll(false);
			level->saveGame();
		} else {
			level->saveLevelData();
			level->loadEntities();
		}
	}

}

void Minecraft::prepareLevelPrepare() {
	progressStagePercentage = -1;
	progressStageStatusId = 2;
	LOGI("status: 2\n");

	level->prepare();

	// The per-phase Stopwatch prints went with the split -- they straddled the
	// three functions and cannot span frames. generateLevel still times and
	// prints the whole thing, which is the number that was ever read anyway.
	progressStageStatusId = 0;
}

void Minecraft::update() {
	//LOGI("Enter Update\n");

	if (Options::debugGl)
		LOGI(">>>>>>>>>>\n");

	TIMER_PUSH("root");

	updateMusic();

	//if (level) {
	//	LOGI("numplayers: %d\n", level->players.size());
	//	for (int i = 0; i < level->players.size(); ++i) {
	//		Player* p = level->players[i];
	//		bool inEnt = std::find(level->entities.begin(), level->entities.end(), p) != level->entities.end();
	//		LOGI("  %p, %d, %d - in? %d\n", p, p->entityId, p->owner.ToUint32(p->owner), inEnt);
	//	}
	//}

	if (pause && level != NULL) {
		float lastA = timer.a;
		timer.advanceTime();
		timer.a = lastA;
	} else {
		timer.advanceTime();
	}

	if (raknetInstance) {
		raknetInstance->runEvents(netCallback);
	}

	TIMER_PUSH("tick");
	int toTick = timer.ticks;
#if defined(MC_WASM)
	if (isGeneratingLevel && toTick > 1)
		toTick = 1;
#endif
	for (int i = 0; i < toTick; ++i, ++ticks)
		tick(i, toTick-1);
	if (toTick > 0 && raknetInstance) {
		raknetInstance->flush();
	}

	TIMER_POP_PUSH("updatelights");
	if (level && !isGeneratingLevel) {
		level->updateLights();
	}
	TIMER_POP();

	#ifndef STANDALONE_SERVER
		if (gameMode != NULL) gameMode->render(timer.a);
		TIMER_PUSH("sound");
		soundEngine->update(player, timer.a);
		TIMER_POP_PUSH("render");
		gameRenderer->render(timer.a);
		TIMER_POP();
#if defined(MC_WASM)
		// Drive world generation once per 60Hz animation frame right AFTER
		// ProgressScreen renders, rather than inside 20Hz tick(). That keeps the
		// progress bar advancing every frame (~3x faster wall time) without
		// letting timer catch-up ticks chain multiple slices into a hitch.
		if (isGeneratingLevel && _prepInProgress) {
			if (_prepPhase == 0) {
				const int sliceStart = getTimeMs();
				bool passDone;
				do {
					passDone = prepareLevelChunkStep(1);
				} while (!passDone && (getTimeMs() - sliceStart) < 12);

				if (passDone) {
					if (level && level->isClientSide) {
						// Multiplayer clients do not write TempLevelId to storage on join;
						// run the light/flag cleanup now and move straight to Preparing.
						prepareLevelSave();
						progressStagePercentage = 100;
						progressStageStatusId = 2;
						_prepPhase = 2;
					} else {
						progressStagePercentage = 100;
						progressStageStatusId = 3;
						_prepPhase = 1;
					}
				}
			} else if (_prepPhase == 1) {
				prepareLevelSave();
				progressStagePercentage = -1;
				progressStageStatusId = 2;
				_prepPhase = 2;
			} else {
				prepareLevelPrepare();
				_prepInProgress = false;
				isGeneratingLevel = false;
				_levelGenerated();
				timer.skipTime();
			}
		}
#endif
	#else
	CThread::sleep(1);
	#endif
#ifndef STANDALONE_SERVER
	Multitouch::resetThisUpdate();
#endif
	TIMER_POP();
#ifndef STANDALONE_SERVER
	checkGlError("Update finished");

	if (options.renderDebug) {
		if (!PerfTimer::enabled) {
			PerfTimer::reset();
			PerfTimer::enabled = true;
		}

		//TIMER_PUSH("debugfps");
		_perfRenderer->renderFpsMeter(1);
		checkGlError("render debug");
		//TIMER_POP();
	} else {
		PerfTimer::enabled = false;
	}
#endif
	//LOGI("Exit Update\n");
}

void Minecraft::tick(int nTick, int maxTick) {
#ifndef STANDALONE_SERVER
	if (_disconnectPending) {
		_disconnectPending = false;
		bool noReconnect = _disconnectNoReconnect;
		_disconnectNoReconnect = false;
		std::string reason = _disconnectReason;
		if (noReconnect) {
			_reconnecting = false;
			cleanupMultiplayerForReconnect();
			setScreen(new DisconnectionScreen(reason, false));
		} else if (_reconnecting) {
			cleanupMultiplayerForReconnect();
		} else {
			cleanupMultiplayerForReconnect();
			if (_hasLastServer && _lastServer) {
				setScreen(new ReconnectScreen(*_lastServer, _lastServerId, reason, false));
			} else {
				setScreen(new DisconnectionScreen(reason, false));
			}
		}
		return;
	}
#endif
	if (missTime > 0) missTime--;
#ifndef STANDALONE_SERVER
	if (!screen && player) {
		if (player->health <= 0) {
			setScreen(new DeathScreen());
		}
	}
#endif
	TIMER_PUSH("gameMode");
	if (level && !pause) {
		gameMode->tick();
	}

	TIMER_POP_PUSH("commandServer");
	if (level && _commandServer) {
		_commandServer->tick();
	}

	TIMER_POP_PUSH("input");
	tickInput();
#ifndef STANDALONE_SERVER
	TIMER_POP_PUSH("gui");
	gui.tick();
#endif
	//
	// Ongoing level generation in a (perhaps) different thread. When it's
	// ready, _levelGenerated() is called once and any threads are deleted.
	//
	if (isGeneratingLevel) {
		return;
	} else if (!_hasSignaledGeneratingLevelFinished) {
		if (generateLevelThread) {
			delete generateLevelThread;
			generateLevelThread = NULL;
		}
		_levelGenerated();
	}

	//
	// Normal game loop, run before or efter level generation
	//
	if (level != NULL)
	{
		if (!pause) {
#ifndef STANDALONE_SERVER
			TIMER_POP_PUSH("gameRenderer");
			gameRenderer->tick(nTick, maxTick);

			TIMER_POP_PUSH("levelRenderer");
			levelRenderer->tick();
#endif
			level->difficulty = options.difficulty;
			if (level->isClientSide) level->difficulty = Difficulty::EASY;

			TIMER_POP_PUSH("level");
			level->tickEntities();
			level->tick();
#ifndef STANDALONE_SERVER
			TIMER_POP_PUSH("animateTick");
			if (player) {
				level->animateTick(Mth::floor(player->x), Mth::floor(player->y), Mth::floor(player->z));
			}
#endif
		}
	}
#ifndef STANDALONE_SERVER
	textures->loadAndBindTexture("terrain.png");
	if (!pause && !(screen && !screen->renderGameBehind())) {
		#if !defined(RPI)
			#ifdef __APPLE__
			if (isSuperFast())
			#endif
			{
			if (nTick == maxTick) {
				TIMER_POP_PUSH("textures");
				textures->tick(true);
			}
			}
		#endif
	}
	TIMER_POP_PUSH("particles");
	particleEngine->tick();
	if (screen) {
		screenMutex = true;
		screen->tick();
		screenMutex = false;
		if (hasScheduledScreen) {
			setScreen(scheduledScreen);
			scheduledScreen = NULL;
			hasScheduledScreen = false;
		}
	}

	// @note: fix to keep "isPressed" and "isReleased" as long as necessary.
	//      Most likely keyboard and mouse could/should be reset here as well.
	Multitouch::reset();
#endif
	TIMER_POP();
}

class InputRAII {
public:
	~InputRAII() {
#ifndef STANDALONE_SERVER
		Mouse::reset();
		Keyboard::reset();
#endif
	}
};

void Minecraft::tickInput() {
#ifndef STANDALONE_SERVER
	InputRAII raiiInput;

	if (screen && !screen->passEvents) {
		screenMutex = true;
		screen->updateEvents();
		//screen->updateSetScreen();
		screenMutex = false;
		if (hasScheduledScreen) {
			setScreen(scheduledScreen);
			scheduledScreen = NULL;
			hasScheduledScreen = false;
		}
		return;
	}

	if (!player) {
		return;
	}

// MC_SDL2: this is about having a real pointer to grab, as opposed to a
// touchscreen, which is what the #else branch below assumes.
#if defined(RPI) || defined(MC_SDL2)
	// While the mouse is grabbed the cursor is parked wherever it was last seen,
	// so routing clicks to the GUI would let a dig click also hit the hotbar.
	bool mouseDiggable = true;
	bool allowGuiClicks = !mouseGrabbed;
#else
	bool mouseDiggable = !gui.isInside(Mouse::getX(), Mouse::getY());
	bool allowGuiClicks = true;
#endif

	TIMER_PUSH("mouse");
	while (Mouse::next()) {
		//if (Mouse::getButtonState(MouseAction::ACTION_LEFT))
		//	LOGI("mouse-down-at: %d, %d\n", Mouse::getX(), Mouse::getY());
        	int passedTime = getTimeMs() - lastTickTime;
        	if (passedTime > 200) continue; // @note: As long Mouse::clear CLEARS the whole buffer, it's safe to break here
		// But since it might be rewritten anyway (and hopefully there aren't a lot of messages, we just continue.

		const MouseAction& e = Mouse::getEvent();

// On the web this click is doubly important: browsers only grant pointer lock
// from inside a user gesture, so the grab has to originate from a real click.
#if defined(RPI) || defined(MC_SDL2) // If clicked when not having focus, get focus @keyboard
		if (!mouseGrabbed) {
			if (!screen && e.data == MouseAction::DATA_DOWN) {
				if (gui.hitPlayerBadge(Mouse::getX(), Mouse::getY())) {
					gui.togglePlayerList();
					continue;
				}
				gui.closePlayerList();
				grabMouse();
			}
		}
#endif

		if (allowGuiClicks && e.action == MouseAction::ACTION_LEFT && e.data == MouseAction::DATA_DOWN) {
			gui.handleClick(MouseAction::ACTION_LEFT, Mouse::getX(), Mouse::getY());
		}

		if (e.action == MouseAction::ACTION_WHEEL) {
			Inventory* v = player->inventory;
			int numSlots = gui.getNumSlots() - 1;
			int slot = (v->selected - e.dy + numSlots) % numSlots;
			v->selectSlot(slot);
		}
		/*
		if (mouseDiggable && options.useMouseForDigging) {
			if (Mouse::getEventButton() == MouseAction::ACTION_LEFT && Mouse::getEventButtonState()) {
				handleMouseClick(MouseAction::ACTION_LEFT);
				lastClickTick = ticks;
			}
			if (Mouse::getEventButton() == MouseAction::ACTION_RIGHT && Mouse::getEventButtonState()) {
				handleMouseClick(MouseAction::ACTION_RIGHT);
				lastClickTick = ticks;
			}
		}
		*/
	}

	TIMER_POP_PUSH("keyboard");
	while (Keyboard::next()) {
		int key = Keyboard::getEventKey();
		bool isPressed = (Keyboard::getEventKeyState() == KeyboardAction::KEYDOWN);
		player->setKey(key, isPressed);

		if (isPressed) {
			gui.handleKeyPressed(key);

			// Number keys pick a hotbar slot. This was gated to Win32 and the
			// Pi, so every SDL build -- macOS and web included -- had no way
			// to change slot but the scroll wheel.
			#if defined(WIN32) || defined(RPI) || defined(MC_SDL2)
				if (key >= '0' && key <= '9') {
					int digit = key - '0';
					int slot = digit - 1;

					if (slot >= 0 && slot < gui.getNumSlots()-1)
						player->inventory->selectSlot(slot);

					#if defined(WIN32)
						if (digit >= 1 && GetAsyncKeyState(VK_CONTROL) < 0) {
							// Set adventure settings here!
							AdventureSettingsPacket p(level->adventureSettings);
							p.toggle((AdventureSettingsPacket::Flags)(1 << slot));
							p.fillIn(level->adventureSettings);
							raknetInstance->send(p);
						}
						if (digit == 0) {
							Pos pos((int)player->x, (int)player->y-1, (int)player->z);
							SetSpawnPositionPacket p(pos);
							raknetInstance->send(p);
						}
					#endif
				}
			#endif
			#if defined(RPI)
				if (key == Keyboard::KEY_E) {
					screenChooser.setScreen(SCREEN_BLOCKSELECTION);
				}
				if (!screen && key == Keyboard::KEY_O || key == 250) {
					releaseMouse();
				}
			#endif

			#if defined(MC_SDL2)
				// Screen shortcuts. Each key is the one this source had already
				// chosen for the job -- E is Options::keyBuild, named
				// "key.inventory"; G is what the Win32 block opened the armour
				// screen with; Q is keyCraft and is already wired up through
				// KeyboardInput -- they were just never reachable from an SDL
				// build. Q only does anything in survival, since creative has
				// no crafting in this version.
				if (key == Keyboard::KEY_E)
					screenChooser.setScreen(SCREEN_BLOCKSELECTION);

				if (key == Keyboard::KEY_G)
					setScreen(new ArmorScreen());

				if (key == Keyboard::KEY_T || key == Keyboard::KEY_RETURN)
					setScreen(new ChatScreen());
				if (key == 47)
					setScreen(new ChatScreen("/"));
			#endif
			#if defined(WIN32)
				if (key == Keyboard::KEY_F) {
					options.isFlying = !options.isFlying;
					player->noPhysics = options.isFlying;
				}

				if (key == Keyboard::KEY_T) {
					options.thirdPersonView = !options.thirdPersonView;
					/*
					ImprovedNoise noise;
					for (int i = 0; i < 16; ++i)
						printf("%d\t%f\n", i, noise.grad2(i, 3, 8));
					*/
				}

				if (key == Keyboard::KEY_O) {
					useAmbientOcclusion = !useAmbientOcclusion;
					options.ambientOcclusion = useAmbientOcclusion;
					levelRenderer->allChanged();
				}

				if (key == Keyboard::KEY_L)
					options.viewDistance = (options.viewDistance + 1) % 4;

				if (key == Keyboard::KEY_U) {
					onGraphicsReset();
					player->heal(100);
				}

				if (key == Keyboard::KEY_B || key == 108) // Toggle the game mode
					setIsCreativeMode(!isCreativeMode());

				if (key == Keyboard::KEY_P) // Step forward in time
					level->setTime( level->getTime() + 1000);

				if (key == Keyboard::KEY_G) {
					setScreen(new ArmorScreen());
					/*
					std::vector<AABB>& boxs = level->getCubes(NULL, AABB(128.1f, 73, 128.1f, 128.9f, 74.9f, 128.9f));
					LOGI("boxes: %d\n", (int)boxs.size());
					*/
				}

				if (key == Keyboard::KEY_Y) {
					textures->reloadAll();
					player->hurtTo(2);
				}
				if (key == Keyboard::KEY_Z || key == 108) {
					for (int i = 0; i < 1; ++i) {
						Mob* mob = NULL;
						int forceId = 0;//MobTypes::Sheep;

						int types[] = {
							MobTypes::Sheep,
							MobTypes::Pig,
							MobTypes::Chicken,
							MobTypes::Cow,
						};

						int mobType = (forceId > 0)? forceId : types[Mth::random(sizeof(types) / sizeof(int))];
						mob = MobFactory::CreateMob(mobType, level);

						//((Animal*)mob)->setAge(-1000);
						float dx = 4 - 8 * Mth::random() + 4 * Mth::sin(Mth::DEGRAD * player->yRot);
						float dz = 4 - 8 * Mth::random() + 4 * Mth::cos(Mth::DEGRAD * player->yRot);
						if (mob && !MobSpawner::addMob(level, mob, player->x + dx, player->y, player->z + dz, Mth::random()*360, 0, true))
							delete mob;
					}
				}

				if (key == Keyboard::KEY_X) {
					const EntityList& entities = level->getAllEntities();
					for (int i = entities.size()-1; i >= 0; --i) {
						Entity* e = entities[i];
						if (!e->isPlayer())
							level->removeEntity(e);
					}
				}

				if (key == Keyboard::KEY_C /*|| key == 4*/) {
					player->inventory->clearInventoryWithDefault();
					// @todo: Add saving here for benchmarking
				}
				if (key == Keyboard::KEY_H) {
					setScreen( new PrerenderTilesScreen() );
				}

				if (key == Keyboard::KEY_O) {
					for (int i = Inventory::MAX_SELECTION_SIZE; i < player->inventory->getContainerSize(); ++i)
						if (player->inventory->getItem(i))
							player->inventory->dropSlot(i, false);
				}
				if (key == Keyboard::KEY_F3) {
					options.renderDebug = !options.renderDebug;
				}
				if (key == Keyboard::KEY_M) {
					options.difficulty = (options.difficulty == Difficulty::PEACEFUL)?
						Difficulty::NORMAL : Difficulty::PEACEFUL;
					//setIsCreativeMode( !isCreativeMode() );
				}

				if (options.renderDebug) {
					if (key >= '0' && key <= '9') {
						_perfRenderer->debugFpsMeterKeyPress(key - '0');
					}
				}
			#endif

			#if defined(MC_SDL2)
				// Escape hands the cursor back first; pressing it again (with
				// the mouse already free) opens the pause menu.
				//
				// In a browser the first step is done for us: Escape is how the
				// user exits pointer lock, and the browser swallows that
				// keypress rather than delivering it. main_sdl.h watches for the
				// lock being dropped and releases the grab to match, so the
				// second press -- which does arrive -- lands here and pauses.
				if (key == Keyboard::KEY_ESCAPE) {
					if (mouseGrabbed)
						releaseMouse();
					else
						pauseGame(false);
				}
			#elif !defined(RPI)
				if (key == 82)
					pauseGame(false);
			#else
				if (key == Keyboard::KEY_ESCAPE)
					pauseGame(false);
			#endif

			#ifndef OPENGL_ES
				if (key == Keyboard::KEY_P) {
					static bool isWireFrame = false;
					isWireFrame = !isWireFrame;
					glPolygonMode(GL_FRONT, isWireFrame? GL_LINE : GL_FILL);
					//glPolygonMode(GL_BACK, isWireFrame? GL_LINE : GL_FILL);
				}
			#endif
		}
		#ifdef WIN32
			if (key == Keyboard::KEY_M) {
				for (int i = 0; i < 5 * SharedConstants::TicksPerSecond; ++i)
					level->tick();
			}
		#endif


		//if (!isPressed) LOGI("Key released: %d\n", key);

		if (!options.useMouseForDigging) {
			int passedTime = getTimeMs() - lastTickTime;
			if (passedTime > 200) continue;

			// Destroy and attack is on same button
			if (key == options.keyDestroy.key && isPressed) {
				BuildActionIntention bai(BuildActionIntention::BAI_REMOVE | BuildActionIntention::BAI_ATTACK);
				handleBuildAction(&bai);
			}
			else // Build and use/interact is on same button
			if (key == options.keyUse.key && isPressed) {
				BuildActionIntention bai(BuildActionIntention::BAI_BUILD | BuildActionIntention::BAI_INTERACT);
				handleBuildAction(&bai);
			}
		}
	}

	TIMER_POP_PUSH("tickbuild");
	BuildActionIntention bai;
	// @note: This might be a problem. This method is polling based here, but
	//        event based when using mouse (or keys..), and in java. Not quite
	//        sure just yet what way to go.
	bool buildHandled = inputHolder->getBuildInput()->tickBuild(player, &bai);
	if (buildHandled) {
		if (!bai.isRemoveContinue())
			handleBuildAction(&bai);
	}

	bool isTryingToDestroyBlock = (options.useMouseForDigging
			?	(Mouse::isButtonDown(MouseAction::ACTION_LEFT) && mouseDiggable)
			:	Keyboard::isKeyDown(options.keyDestroy.key))
		||	(buildHandled && bai.isRemove());

	TIMER_POP_PUSH("handlemouse");
#ifdef RPI
	handleMouseDown(MouseAction::ACTION_LEFT, isTryingToDestroyBlock);
	handleMouseClick(buildHandled && bai.isInteract()
		|| options.useMouseForDigging && Mouse::isButtonDown(MouseAction::ACTION_RIGHT));
#else
	handleMouseDown(MouseAction::ACTION_LEFT, isTryingToDestroyBlock || (buildHandled && bai.isInteract()));
#endif

	lastTickTime = getTimeMs();

	// we have (hopefully) handled the keyboard & mouse queue and it
	// can now be emptied. If wanted, the reset could be changed to:
	// index -= numRead; // then this code doesn't have to be placed here
	// + it prepares for tick not handling all or any events.
	// update: RAII'ing instead, see above
	//Keyboard::reset();
	//Mouse::reset();

	TIMER_POP();
#endif
}

void Minecraft::handleMouseDown(int button, bool down) {
#ifndef STANDALONE_SERVER
#ifndef RPI
	if(player->isUsingItem()) {
		bool holdingUse = down
			|| Keyboard::isKeyDown(options.keyUse.key)
			|| (!useTouchscreen() && Mouse::isButtonDown(MouseAction::ACTION_RIGHT));
		if(!holdingUse) {
			gameMode->releaseUsingItem(player);
		}
		return;
	}
#endif
	if(player->isSleeping()) {
		return;
	}
    if (button == MouseAction::ACTION_LEFT && missTime > 0) return;
	if (down && hitResult.type == TILE && button == MouseAction::ACTION_LEFT && !hitResult.indirectHit) {
        int x = hitResult.x;
        int y = hitResult.y;
        int z = hitResult.z;
        gameMode->continueDestroyBlock(x, y, z, hitResult.f);
        particleEngine->crack(x, y, z, hitResult.f);
		player->swing();
    } else {
        gameMode->stopDestroyBlock();
    }
#endif
}

void Minecraft::handleMouseClick(int button) {
//	BuildActionIntention bai(
//		(button == MouseAction::ACTION_LEFT)?
//			BuildActionIntention::BAI_REMOVE
//		:	BuildActionIntention::BAI_BUILD);
//
//	handleBuildAction(&bai);
}

void Minecraft::handleBuildAction(BuildActionIntention* action) {
#ifndef STANDALONE_SERVER
	if(player->isUsingItem())
		return;
	if (action->isRemove() && action->isInteract()) {
		ItemInstance* held = player->inventory->getSelected();
		if (held && held->getItem()) {
			bool canStartUse = false;
			if (held->getItem()->isFood()) {
				canStartUse = !player->abilities.invulnerable && player->isHurt();
			} else if (held->id == Item::bow->id) {
				canStartUse = player->abilities.instabuild || player->hasResource(Item::arrow->id);
			} else if (Item::milk && held->id == Item::milk->id) {
				canStartUse = true;
			}
			if (canStartUse) {
				if (gameMode->useItem(player, level, held)) {
					gameRenderer->itemInHandRenderer->itemUsed();
				}
				if (held && held->count <= 0) {
					player->inventory->clearSlot(player->inventory->selected);
				}
				return;
			}
		}
	}
	if (action->isRemove()) {
		if (missTime > 0) return;
		player->swing();
	}
    bool mayUse = true;

	if (!hitResult.isHit()) {
		if (action->isRemove() && !gameMode->isCreativeType()) {
			missTime = 10;
		}
    } else if (hitResult.type == ENTITY) {
        ItemInstance* heldEnt = player->inventory->getSelected();
        bool cowMilkInteract = hitResult.entity
            && hitResult.entity->getEntityTypeId() == MobTypes::Cow
            && heldEnt && Item::bucket_empty && heldEnt->id == Item::bucket_empty->id;
        bool mobileFeedTap = action->isBuild() && action->isAttack()
            && hitResult.entity
            && ((hitResult.entity->getCreatureBaseType() == MobTypes::BaseCreature
                && ((Animal*)hitResult.entity)->canBeFed(heldEnt))
                || cowMilkInteract);
        if (action->isAttack() && !mobileFeedTap) {
			player->swing();
			//LOGI("attacking!\n");
			InteractPacket packet(InteractPacket::Attack, player->entityId, hitResult.entity->entityId);
			raknetInstance->send(packet);
            gameMode->attack(player, hitResult.entity);
		} else if (action->isInteract() || mobileFeedTap) {
			if (mobileFeedTap) player->swing();
			if (hitResult.entity->interactPreventDefault() || cowMilkInteract)
				mayUse = false;
			//LOGI("interacting!\n");
			InteractPacket packet(InteractPacket::Interact, player->entityId, hitResult.entity->entityId);
			raknetInstance->send(packet);
            gameMode->interact(player, hitResult.entity);
        }
    } else if (hitResult.type == TILE) {
		int x = hitResult.x;
        int y = hitResult.y;
        int z = hitResult.z;
        int face = hitResult.f;

		int oldTileId = level->getTile(x, y, z);
        Tile* oldTile = Tile::tiles[oldTileId];

		//bool tryDestroyBlock = false;

		if (action->isRemove()) {
			if (!oldTile)
				return;

			//LOGI("tile: %s - %d, %d, %d. b: %f - %f\n", oldTile->getDescriptionId().c_str(), x, y, z, oldTile->getBrightness(level, x, y, z), oldTile->getBrightness(level, x, y+1, z));
            level->extinguishFire(x, y, z, hitResult.f);
			gameMode->startDestroyBlock(x, y, z, hitResult.f);
        }
		else {
			ItemInstance* item = player->inventory->getSelected();
 			if (gameMode->useItemOn(player, level, item, x, y, z, face, hitResult.pos)) {
			    mayUse = false;
			    player->swing();
			#ifdef RPI
				} else if (item && item->id == ((Item*)Item::sword_iron)->id) {
					player->swing();
			#endif
			}
			if (item && item->count <= 0) {
				player->inventory->clearSlot(player->inventory->selected);
			}
			//} else if (item && item->count != oldCount) {
			//	  gameRenderer->itemInHandRenderer->itemPlaced();
			//}
		}
	}
	ItemInstance* useItemCand = player->inventory->getSelected();
	bool bucketBuildTap = action->isBuild() && useItemCand && Item::bucket_empty && useItemCand->id == Item::bucket_empty->id;
	if (mayUse && (action->isInteract() || bucketBuildTap)) {
		ItemInstance* item = useItemCand;
		if (item && !player->isUsingItem()) {
			if (gameMode->useItem(player, level, item)) {
				gameRenderer->itemInHandRenderer->itemUsed();
			}
			if (item && item->count <= 0) {
				player->inventory->clearSlot(player->inventory->selected);
			}
		}
	}
#endif
}

bool Minecraft::isOnlineClient()
{
    return (level != NULL && level->isClientSide);
}

bool Minecraft::isOnline()
{
	return netCallback != NULL;
}

void Minecraft::pauseGame(bool isBackPaused) {
#ifndef STANDALONE_SERVER
	if (screen != NULL) return;
	screenChooser.setScreen(isBackPaused? SCREEN_PAUSEPREV : SCREEN_PAUSE);
#endif
}
void Minecraft::gameLostFocus() {
#ifndef STANDALONE_SERVER
	if(screen != NULL) {
		screen->lostFocus();
	}
#endif
}


void Minecraft::setScreen( Screen* screen )
{
#ifndef	STANDALONE_SERVER
	Mouse::reset();
	Multitouch::reset();
	Multitouch::resetThisUpdate();

	if (screenMutex) {
		hasScheduledScreen = true;
		scheduledScreen = screen;
		return;
	}

	if (screen != NULL && screen->isErrorScreen())
		return;
	if (screen == NULL && level == NULL)
		screen = screenChooser.createScreen(SCREEN_STARTMENU);

	const bool wasCompact = (this->screen != NULL && this->screen->isCompactKeyboardScreen());
	if (this->screen != NULL) {
		this->screen->removed();
		delete this->screen;
	}

	this->screen = screen;
	const bool isCompact = (screen != NULL && screen->isCompactKeyboardScreen());
	if (wasCompact != isCompact && width > 1 && height > 1) {
		setSize(width, height);
	}
	if (screen != NULL) {
		releaseMouse();
		//ScreenSizeCalculator ssc = new ScreenSizeCalculator(options, width, height);
		int screenWidth = (int)(width * Gui::InvGuiScale); //ssc.getWidth();
		int screenHeight = (int)(height * Gui::InvGuiScale); //ssc.getHeight();
		screen->init(this, screenWidth, screenHeight);

		if (screen->isInGameScreen() && level) {
			level->saveLevelData();
            level->saveGame();
        }

		//noRender = false;
	} else {
		grabMouse();
	}
#if defined(__EMSCRIPTEN__)
	mcpe_notify_screen_changed();
#endif
#endif
}

/** Menu music, which 0.6.1 never had. SoundEngine only ever plays one-shots --
    everything in data/sound is about a second long -- but Options has carried a
    Music slider since 2013 with nothing behind it, so that is what this drives.

    The track is streamed by the page rather than played through OpenAL: it is
    two orders of magnitude longer than any sound in the game, and that path
    decodes a whole file into memory before playing it. See the music block in
    shell.html.

    Music plays whenever no world is loaded, which is exactly the menus -- the
    title screen, the level list, the settings -- and stops on the way into a
    world. This runs every frame, so it only speaks when the answer changes. */
void Minecraft::updateMusic()
{
#if defined(__EMSCRIPTEN__) && !defined(STANDALONE_SERVER)
	const bool on = (level == NULL) && (options.music > 0.0f);
	const float volume = options.music;

	if (on == _musicOn && volume == _musicVolume)
		return;

	_musicOn = on;
	_musicVolume = volume;

	EM_ASM({
		if (window.mcpeMusic) window.mcpeMusic.set($0 != 0, $1);
	}, on ? 1 : 0, (double)volume);
#endif
}

void Minecraft::grabMouse()
{
#ifndef STANDALONE_SERVER
	if (mouseGrabbed) return;

	// There is no cursor to capture on a touchscreen: looking around is the
	// drag itself, and the input holder reads the raw pointers. This is the one
	// gate that matters, because setScreen(NULL) grabs on the way out of every
	// menu -- and on the web a grab means asking the browser for pointer lock,
	// which a phone would either refuse or, worse, honour.
	if (useTouchscreen()) return;

	mouseGrabbed = true;
	mouseHandler.grab();
	//setScreen(NULL);
#endif
}

void Minecraft::releaseMouse()
{
#ifndef STANDALONE_SERVER
	if (!mouseGrabbed) {
		return;
	}
	if (player) {
		player->releaseAllKeys();
	}
	mouseGrabbed = false;
	mouseHandler.release();
#endif
}

bool Minecraft::useTouchscreen() {
#ifdef RPI
	return false;
#endif
	return options.useTouchScreen || !_supportsNonTouchscreen;
}
bool Minecraft::supportNonTouchScreen() {
	return _supportsNonTouchscreen;
}
void Minecraft::init()
{
	options.minecraft = this;
#ifndef STANDALONE_SERVER
	// Has to be known *before* initDefaultValues(), which picks the touch vs
	// keyboard control defaults from supportNonTouchScreen(). It used to be set
	// afterwards, so the default read back as the constructor's `false` and
	// every platform silently forced useTouchScreen on.
	_supportsNonTouchscreen = !platform()->supportsTouchscreen();
#endif
	options.initDefaultValues();
#ifndef STANDALONE_SERVER
	checkGlError("Init enter");

	LOGI("IS TOUCHSCREEN? %d\n", options.useTouchScreen);

	textures = new Textures(&options, platform());
	textures->addDynamicTexture(new WaterTexture());
	textures->addDynamicTexture(new WaterSideTexture());
	gui.texturesLoaded(textures);

	levelRenderer = new LevelRenderer(this);
	gameRenderer = new GameRenderer(this);
	particleEngine = new ParticleEngine(level, textures);

	// Platform specific initialization here
	font = new Font(&options, "font/default8.png", textures);

	_perfRenderer = new PerfRenderer(this, font);

	checkGlError("Init complete");
#endif

	user = new User("TestUser", "");
	setIsCreativeMode(false); // false means it's Survival Mode
	reloadOptions();

}

void Minecraft::setSize(int w, int h) {
#ifndef STANDALONE_SERVER
    transformResolution(&w, &h);

	width  = w;
	height = h;

	if (width >= 1000) {
        #ifdef __APPLE__
            Gui::GuiScale = (width > 2000)? 8.0f : 4.0f;
        #else
            Gui::GuiScale = 4.0f;
        #endif
    }
	else if (width >= 800) {
#ifdef __APPLE__
        Gui::GuiScale = 4.0f;
#else
		Gui::GuiScale = 3.0f;
#endif
    }
	else if (width >= 400)
		Gui::GuiScale = 2.0f;
	else
		Gui::GuiScale = 1.0f;

	// The ladder above reads width alone, which stood in fine for screen size
	// when every device this shipped on was 16:9 or squarer. A phone held
	// sideways today is 2.2:1 or wider, so an 863x360 viewport picks the scale
	// meant for a desktop window and the pause menu's last button lands below
	// the bottom of the screen. Step back down until the tallest screen fits:
	// PauseScreen puts its third button at y=112 in GUI units and it is about
	// 24 tall, so nothing may be laid out in less than 140 of them.
	// ChatScreen only needs a compact bottom bar + message strip, so on a
	// landscape phone with the soft keyboard open (~120-160px tall) keep
	// GuiScale >= 2 when possible so text and Send/X remain legible & tappable.
	const bool compactKbd = (screen != NULL && screen->isCompactKeyboardScreen());
	const float MinGuiHeight = compactKbd ? 44.0f : 140.0f;
	if (compactKbd && height < 420 && Gui::GuiScale > 2.0f)
		Gui::GuiScale = 2.0f;
	while (Gui::GuiScale > 1.0f && (float)height < MinGuiHeight * Gui::GuiScale)
		Gui::GuiScale -= 1.0f;

	Gui::InvGuiScale = 1.0f / Gui::GuiScale;
	int screenWidth  = (int)(width  * Gui::InvGuiScale);
	int screenHeight = (int)(height * Gui::InvGuiScale);

	if (platform()) {
		float pixelsPerMillimeter = options.getProgressValue(&Options::Option::PIXELS_PER_MILLIMETER);
		pixelCalc.setPixelsPerMillimeter(pixelsPerMillimeter);
		pixelCalcUi.setPixelsPerMillimeter(pixelsPerMillimeter * Gui::InvGuiScale);
	}

	Config config = createConfig(this);
	gui.onConfigChanged(config);
    
	if (screen)
		screen->setSize(screenWidth, screenHeight);

	if (inputHolder)
		inputHolder->onConfigChanged(config);
	//LOGI("Setting size: %d, %d: %f\n", width, height, Gui::InvGuiScale);

#ifdef WIN32
	char resbuf[128];
	sprintf(resbuf, "            %d x %d @ scale %.2f", width, height, Gui::GuiScale);
	//gui.addMessage(resbuf);
#endif
#endif /* STANDALONE_SERVER */
}

void Minecraft::reloadOptions() {
	// options.txt is otherwise resolved relative to the working directory --
	// wherever the binary happened to be launched from on the desktop, and a
	// throwaway MEMFS root in the browser. Put it next to the saves instead.
	options.setStorageDirectory(externalStoragePath);

	options.update();
	options.save();
	bool wasTouchscreen = options.useTouchScreen;
	options.useTouchScreen = useTouchscreen();
	options.save();

	if ((wasTouchscreen != options.useTouchScreen) || (inputHolder == 0))
		_reloadInput();

	user->name = options.username;

	LOGI("Reloading-options\n");

    // @todo @fix Android and iOS behaves a bit differently when leaving
    //            an options screen (Android recreates OpenGL surface)
    setSize(width, height);
}

void Minecraft::_reloadInput() {
#ifndef STANDALONE_SERVER
	delete inputHolder;

	if (useTouchscreen()) {
		inputHolder = new TouchInputHolder(this, &options);
	} else {
		#if defined(ANDROID) || (defined(__APPLE__) && TARGET_OS_IPHONE)
			inputHolder = new CustomInputHolder(
				new XperiaPlayInput(&options),
				new ControllerTurnInput(2, ControllerTurnInput::MODE_DELTA),
				new IBuildInput());
		#else
			inputHolder = new CustomInputHolder(
				new KeyboardInput(&options),
				new MouseTurnInput(MouseTurnInput::MODE_DELTA, width/2, height/2),
				new MouseBuildInput());
		#endif
	}

	mouseHandler.setTurnInput(inputHolder->getTurnInput());
	if (level && player) {
		player->input = inputHolder->getMoveInput();
	}
#endif
}


//
// Multiplayer
//
void Minecraft::locateMultiplayer() {
	isLookingForMultiplayer = true;

	raknetInstance->pingForHosts(19132);
	netCallback = new ClientSideNetworkHandler(this, raknetInstance);
}

void Minecraft::cancelLocateMultiplayer() {
	isLookingForMultiplayer = false;

	raknetInstance->stopPingForHosts();

	delete netCallback;
	netCallback = NULL;
}

bool Minecraft::joinMultiplayer( const PingedCompatibleServer& server )
{
	if (isLookingForMultiplayer && netCallback) {
		/* Join as who you signed in as.
		 *
		 * The name in the LoginPacket is the key everything server-side hangs
		 * off -- chat, the player list, and the per-player save file -- and
		 * the default is the same "Steve" for every anonymous tab, so two
		 * strangers in one world were sharing a single position and
		 * inventory. Only where an account exists; everywhere else the old
		 * name stands, which keeps LAN and local play exactly as they were. */
		const std::string account = platform()->accountName();
		if (!account.empty())
			user->name = account;

		if (!_lastServer) _lastServer = new PingedCompatibleServer(server);
		else *_lastServer = server;
		_hasLastServer = true;
#if defined(MC_WASM)
		{
			std::string sid = mcpeLobbyIdForRoute(mcpeRouteOf(server.address));
			if (!sid.empty()) _lastServerId = sid;
		}
#endif
		isLookingForMultiplayer = false;
		return raknetInstance->connect(server.address.ToString(false), server.address.GetPort());
	}
	return false;
}

void Minecraft::hostMultiplayer(int port) {
    // Tear down last instance
    raknetInstance->disconnect();
    delete netCallback;
    netCallback = NULL;

#if !defined(NO_NETWORK)
	netCallback = new ServerSideNetworkHandler(this, raknetInstance);
    #ifdef STANDALONE_SERVER
        raknetInstance->host(user->name, port, 16);
    #else
        raknetInstance->host(user->name, port);
    #endif
#endif
}

//
// Level generation
//
/*static*/

	void* Minecraft::prepareLevel_tspawn(void *p_param)
{
	Minecraft* mc = (Minecraft*) p_param;
	mc->generateLevel("Currently not used", mc->level);
	return 0;
}

void Minecraft::generateLevel( const std::string& message, Level* level )
{
	Stopwatch s;
	s.start();
	prepareLevel(message);
	s.stop();
	s.print("Level generated: ");

	// "Unlock"
	isGeneratingLevel = false;
}

void Minecraft::_levelGenerated()
{
#ifndef STANDALONE_SERVER
	if (player == NULL) {
		player = (LocalPlayer*) gameMode->createPlayer(level);
		gameMode->initPlayer(player);
	}

	if (player) {
		player->input = inputHolder->getMoveInput();
	}

	if (levelRenderer != NULL) levelRenderer->setLevel(level);
	if (particleEngine != NULL) particleEngine->setLevel(level);

	gameMode->adjustPlayer(player);
	gui.onLevelGenerated();
#endif

	level->validateSpawn();
	level->loadPlayer(player, true);
	// if we are client side, we trust the server to have given us a correct position
	if (player && !level->isClientSide) {
		player->resetPos(false);
	}

	this->cameraTargetPlayer = player;
#ifndef STANDALONE_SERVER
	if (gameRenderer) gameRenderer->snapFog();
#endif

	if (raknetInstance->isServer())
		raknetInstance->announceServer(user->name);

	if (netCallback) {
		netCallback->levelGenerated(level);
	}

#if defined(WIN32) || defined(RPI)
	if (_commandServer) {
		delete _commandServer;
	}
	_commandServer = new CommandServer(this);
	_commandServer->init(commandPort);
#endif

	// Hack to (hopefully) get the players to show (note: in LevelListener
	// instead, since adding yourself always generates a entityAdded)
	//EntityRenderDispatcher::getInstance()->onGraphicsReset();
	_hasSignaledGeneratingLevelFinished = true;
}

Player* Minecraft::respawnPlayer(int playerId) {
	for (unsigned int i = 0; i < level->players.size(); ++i) {
		if (level->players[i]->entityId == playerId) {
			resetPlayer(level->players[i]);
			return level->players[i];
		}
	}
	return NULL;
}

void Minecraft::resetPlayer(Player* player) {
	level->validateSpawn();
	player->reset();

	Pos p;
	if(player->hasRespawnPosition()) {
		p = player->getRespawnPosition();
	}
	else {
		p = level->getSharedSpawnPos();
	}
	player->setPos((float)p.x + 0.5f, (float)p.y + 1.0f, (float)p.z + 0.5f);
	player->resetPos(true);

	if (isCreativeMode())
		player->inventory->clearInventoryWithDefault();
}

void Minecraft::respawnPlayer() {
	// RESET THE FRACKING PLAYER HERE
	//bool slowCheck = false;
	//for (int i = 0; i < level->entities.size(); ++i)
	//	if (level->entities[i] == player) slowCheck = true;
	//
	//LOGI("Has entity? %d, %d\n", level->getEntity(player->entityId), slowCheck);

	resetPlayer(player);

	// tell server (or other client) that we re-spawned
	RespawnPacket packet(player);
	raknetInstance->send(packet);
}

void Minecraft::onGraphicsReset()
{
#ifndef STANDALONE_SERVER
	textures->clear();
	
	font->onGraphicsReset();
	gui.onGraphicsReset();

	if (levelRenderer) levelRenderer->onGraphicsReset();
	if (gameRenderer) gameRenderer->onGraphicsReset();

	EntityRenderDispatcher::getInstance()->onGraphicsReset();
	TileEntityRenderDispatcher::getInstance()->onGraphicsReset();
#endif
}

int Minecraft::getProgressStatusId() {
	return progressStageStatusId;
}

const char* Minecraft::getProgressMessage()
{
	return progressMessages[progressStageStatusId];
}

bool Minecraft::isLevelGenerated()
{
	return level != NULL && !isGeneratingLevel && _hasSignaledGeneratingLevelFinished;
}

LevelStorageSource* Minecraft::getLevelSource()
{
	return storageSource;
}

int Minecraft::getLicenseId() {
	if (!LicenseCodes::isReady(_licenseId))
		_licenseId = platform()->checkLicense();
	return _licenseId;
}

void Minecraft::audioEngineOn() {
#ifndef STANDALONE_SERVER
    soundEngine->enable(true);
#endif
}
void Minecraft::audioEngineOff() {
#ifndef STANDALONE_SERVER
    soundEngine->enable(false);
#endif
}

void Minecraft::setIsCreativeMode(bool isCreative)
{
#ifdef CREATORMODE
	delete gameMode;
	gameMode = new CreatorMode(this);
	_isCreativeMode = true;
#else
	if (!gameMode || isCreative != _isCreativeMode)
	{
		delete gameMode;
		if (isCreative) gameMode = new CreativeMode(this);
		else			gameMode = new SurvivalMode(this);
		_isCreativeMode = isCreative;
	}
#endif
	if (player)
		gameMode->initAbilities(player->abilities);
}

bool Minecraft::isCreativeMode() {
	return _isCreativeMode;
}

bool Minecraft::isKindleFire(int kindleVersion) {
	if (kindleVersion != 1)
		return false;

	std::string model = platform()->getPlatformStringVar(PlatformStringVars::DEVICE_BUILD_MODEL);
	std::string modelLower(model);
	std::transform(modelLower.begin(), modelLower.end(), modelLower.begin(), tolower);

	return (modelLower.find("kindle") != std::string::npos) && (modelLower.find("fire") != std::string::npos);
}

bool Minecraft::transformResolution(int* w, int* h)
{
	bool changed = false;

	// Kindle Fire 1: reporting wrong height in
	// certain cases (e.g. after screen lock)
	if (isKindleFire(1) && *h >= 560 && *h <= 620) {
		*h = 580;
		changed = true;
	}

	return changed;
}

ICreator* Minecraft::getCreator()
{
#ifdef CREATORMODE
	return ((CreatorMode*)gameMode)->getCreator();
#else
	return NULL;
#endif
}

void Minecraft::optionUpdated( const Options::Option* option, bool value ) {
	if(netCallback != NULL && option == &Options::Option::SERVER_VISIBLE) {
		ServerSideNetworkHandler* ss = (ServerSideNetworkHandler*) netCallback;
		ss->allowIncomingConnections(value);
	}
}

void Minecraft::optionUpdated( const Options::Option* option, float value ) {
#ifndef STANDALONE_SERVER
	if(option == &Options::Option::PIXELS_PER_MILLIMETER) {
		pixelCalcUi.setPixelsPerMillimeter(value * Gui::InvGuiScale);
		pixelCalc.setPixelsPerMillimeter(value);
	}
#endif
}

void Minecraft::optionUpdated( const Options::Option* option, int value ) {

}
