#include <iostream>
#include "NinecraftApp.h"
#include "AppPlatform.h"
#include <stdio.h>
#include <stdlib.h>
#include <signal.h>
#include <unistd.h>

#include <algorithm>
#include <vector>
#include <string>
#include "world/level/LevelSettings.h"
#include "world/level/Level.h"
#include "world/entity/player/Player.h"
#include "world/level/chunk/ChunkSource.h"
#include "server/ArgumentsSettings.h"
#include "network/ServerSideNetworkHandler.h"
#include "platform/time.h"
#include "SharedConstants.h"
#include "util/StringUtils.h"

#define MAIN_CLASS NinecraftApp
static App* g_app = 0;
static int g_exitCode = 0;
void signal_callback_handler(int signum) {
	std::cout << "Signum caught: " << signum << std::endl;
	if(signum == SIGINT || signum == SIGQUIT || signum == SIGTERM){
		if(g_app != 0) {
			g_app->quit();
		} else {
			exit(g_exitCode);
		}
	}
}

int main(int numArguments, char* pszArgs[]) {
	/* This process is somebody's log. It is started by the manager with pipes
	 * for stdout and stderr, and a pipe is not a terminal, so the C library
	 * block-buffers it: nothing reaches journald until 4 KB have piled up. A
	 * busy world flushes often enough that nobody noticed; a quiet one holds
	 * "so-and-so joined the game" for tens of minutes -- and journald then
	 * stamps the whole burst with the time it arrived, so the timeline reads
	 * as if a player joined at the moment the buffer happened to fill.
	 *
	 * That is exactly backwards for the events worth logging here, which are
	 * rare by nature: joins, disconnects, and whatever the server said just
	 * before it stopped saying anything. Line buffering costs a write per line
	 * on a process that already writes a level to disk every few seconds. */
	setvbuf(stdout, NULL, _IOLBF, 0);
	setvbuf(stderr, NULL, _IOLBF, 0);

	ArgumentsSettings aSettings(numArguments, pszArgs);
	if(aSettings.getShowHelp()) {
		ArgumentsSettings defaultSettings(0, NULL);
		printf("Minecraft Pockect Edition Server %s\n", Common::getGameVersionString("").c_str());
		printf("-------------------------------------------------------\n");
		printf("--cachepath - Path to where the server can store temp stuff (not sure if this is used) [default: \"%s\"]\n", defaultSettings.getCachePath().c_str());
		printf("--externalpath - The path to the place where the server should store the levels. [default: \"%s\"]\n", defaultSettings.getExternalPath().c_str());
		printf("--levelname - The name of the server [default: \"%s\"]\n", defaultSettings.getLevelName().c_str());
		printf("--leveldir - The name of the server [default: \"%s\"]\n", defaultSettings.getLevelDir().c_str());
		printf("--help - Shows this message.\n");
		printf("--port - The port to run the server on. [default: %d]\n", defaultSettings.getPort());
		printf("--gamemode - survival or creative. [default: creative]\n");
		printf("--no-creative-hazards - disable Flint & Steel, Water, and Lava in Creative.\n");
		printf("--no-creative-nether-reactor - disable Nether Reactor Core activation in Creative.\n");
		printf("--seed - world seed, blank for one from the clock.\n");
		printf("--serverkey - The key that the server should use for API calls. [default: \"%s\"]\n", defaultSettings.getServerKey().c_str());
		printf("-------------------------------------------------------\n");
		return 0;
	}
	printf("Level Name: %s\n", aSettings.getLevelName().c_str());
	AppContext appContext;
	appContext.platform = new AppPlatform();
	App* app = new MAIN_CLASS();
	signal(SIGINT, signal_callback_handler);
	signal(SIGTERM, signal_callback_handler);
	g_app = app;
	((MAIN_CLASS*)g_app)->externalStoragePath = aSettings.getExternalPath();
	((MAIN_CLASS*)g_app)->externalCacheStoragePath = aSettings.getCachePath();

	g_app->init(appContext);
	// Creative unless asked otherwise, which is what this always did -- but it is
	// now a choice the caller makes rather than one compiled in, because a
	// dedicated world people actually play on is usually meant to be survival.
	// A seed given on the command line, or the clock. atoll rather than atoi: a
	// Minecraft seed is a 64-bit number and truncating it silently would hand
	// back a different world than the one that was asked for.
	const std::string rawSeed = Util::stringTrim(aSettings.getSeed());
	long long givenSeed = getEpochTimeS();
	if (!rawSeed.empty()) {
		char* endp = NULL;
		long long parsed = strtoll(rawSeed.c_str(), &endp, 10);
		if (endp && *endp == '\0')
			givenSeed = parsed;
		else
			givenSeed = (long long)Util::hashCode(rawSeed);
	}
	LevelSettings settings((long)givenSeed,
	                       aSettings.getGameType() == 0 ? GameType::Survival : GameType::Creative);
	float startTime = getTimeS();
	((MAIN_CLASS*)g_app)->selectLevel(aSettings.getLevelDir(), aSettings.getLevelName(),  settings);
	if (((MAIN_CLASS*)g_app)->level) {
		bool allowHazards = aSettings.getAllowCreativeHazards();
		if (!aSettings.hasExplicitCreativeHazards() && aSettings.getLevelDir() == "global-creative")
			allowHazards = false;
		((MAIN_CLASS*)g_app)->level->adventureSettings.allowCreativeHazards = allowHazards;
		bool allowReactor = aSettings.getAllowCreativeNetherReactor();
		if (!aSettings.hasExplicitCreativeNetherReactor() && aSettings.getLevelDir() == "global-creative")
			allowReactor = false;
		((MAIN_CLASS*)g_app)->level->adventureSettings.allowCreativeNetherReactor = allowReactor;
	}
	((MAIN_CLASS*)g_app)->hostMultiplayer(aSettings.getPort());
	std::string modFilePath = aSettings.getModerationFile();
	if (modFilePath.empty()) {
		std::string ext = aSettings.getExternalPath();
		while (ext.size() > 1 && ext[ext.size() - 1] == '/') ext.erase(ext.size() - 1);
		modFilePath = ext + "/../moderation.txt";
	}
	ServerSideNetworkHandler* serverNet = (ServerSideNetworkHandler*)((MAIN_CLASS*)g_app)->netCallback;
	if (serverNet) serverNet->setModerationFile(modFilePath);

	std::cout << "Level has been generated in " << getTimeS() - startTime << std::endl;
	((MAIN_CLASS*)g_app)->level->saveLevelData();
	std::cout << "Level has been saved!" << std::endl;
	printf("\n[PLAYERS] \n");
	std::string lastPlayersLine;
	float lastPlayersCheck = getTimeS();
	float lastAutoSave = getTimeS();
	float lastModCheck = getTimeS();
	while(!app->wantToQuit()) {
		app->update();
		float nowS = getTimeS();
		if (nowS - lastPlayersCheck >= 0.25f) {
			lastPlayersCheck = nowS;
			Level* lvl = ((MAIN_CLASS*)g_app)->level;
			std::vector<std::string> names;
			if (lvl) {
				for (unsigned int i = 0; i < lvl->players.size(); ++i) {
					Player* p = lvl->players[i];
					if (!p || p->removed || p->reallyRemoveIfPlayer) continue;
					std::string cleanName;
					for (unsigned int c = 0; c < p->name.size(); ++c) {
						char ch = p->name[c];
						if (ch != ',' && ch != '\t' && ch != '\r' && ch != '\n')
							cleanName.push_back(ch);
					}
					if (!cleanName.empty()) names.push_back(cleanName);
				}
			}
			std::sort(names.begin(), names.end());
			std::string cur;
			for (unsigned int i = 0; i < names.size(); ++i) {
				if (i) cur.push_back(',');
				cur += names[i];
			}
			if (cur != lastPlayersLine) {
				lastPlayersLine = cur;
				printf("\n[PLAYERS] %s\n", cur.c_str());
			}
		}
		if (nowS - lastModCheck >= 1.0f) {
			lastModCheck = nowS;
			ServerSideNetworkHandler* snet = (ServerSideNetworkHandler*)((MAIN_CLASS*)g_app)->netCallback;
			if (snet) snet->pollModerationFile(false);
		}
		// Periodic durability flush every 60s (entities, level.dat, player saves, dirty chunks)
		if (nowS - lastAutoSave >= 60.0f) {
			lastAutoSave = nowS;
			Level* lvl = ((MAIN_CLASS*)g_app)->level;
			if (lvl) {
				lvl->saveGame();
				if (lvl->getChunkSource()) lvl->getChunkSource()->saveAll(true);
			}
		}
		// 1ms sleep while players are online keeps incoming RakNet latency minimal;
		// sleep longer when idle while Timer(20) keeps exact 20Hz simulation ticks.
		Level* activeLvl = ((MAIN_CLASS*)g_app)->level;
		bool hasPlayers = activeLvl && !activeLvl->players.empty();
		usleep(hasPlayers ? 1000 : 20000);
	}
	{
		Level* lvl = ((MAIN_CLASS*)g_app)->level;
		if (lvl) {
			lvl->saveGame();
			if (lvl->getChunkSource()) lvl->getChunkSource()->saveAll(true);
		}
	}
	delete app;
	appContext.platform->finish();
	delete appContext.platform;
	std::cout << "Quit correctly" << std::endl;
	return g_exitCode;
}