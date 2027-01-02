
#include "ServerSideNetworkHandler.h"
#include <sys/stat.h>
#include "../world/Facing.h"
#include "../world/level/Level.h"
#include "../world/entity/player/Player.h"
#include "../world/entity/player/Inventory.h"
#include "../world/Container.h"
#include "../world/inventory/BaseContainerMenu.h"
#include "packet/PacketInclude.h"

#include "RakNetInstance.h"
#include "../client/Minecraft.h"
#include "../client/player/LocalPlayer.h"
#include "../client/gamemode/GameMode.h"
#include "../raknet/RakPeerInterface.h"
#include "../raknet/PacketPriority.h"
#ifndef STANDALONE_SERVER
#include "../client/sound/SoundEngine.h"
#endif
#include "../server/ServerPlayer.h"
#include "../world/entity/item/FallingTile.h"
#include "../world/entity/EntityEvent.h"

#define TIMES(x) for(int itc ## __LINE__ = 0; itc ## __LINE__ < x; ++ itc ## __LINE__)

ServerSideNetworkHandler::ServerSideNetworkHandler(Minecraft* minecraft, IRakNetInstance* raknetInstance)
:	minecraft(minecraft),
	raknetInstance(raknetInstance),
	level(NULL),
	_chatHistoryLoaded(false),
	_moderationMtime(-1),
	_moderationSize(-1),
	_moderationIno(-1),
	_modNotifyMtime(-1),
	_modNotifySize(-1),
	_modNotifyIno(-1),
	_lastModNotifyId(0)
{
	allowIncomingConnections(false);
	rakPeer = raknetInstance->getPeer();
}

ServerSideNetworkHandler::~ServerSideNetworkHandler()
{
	if (level) {
		level->removeListener(this);
	}

	for (unsigned int i = 0; i < _pendingPlayers.size(); ++i)
		delete _pendingPlayers[i];
}

void ServerSideNetworkHandler::tileChanged(int x, int y, int z)
{
	//LOGI("tileChanged(%d, %d, %d)\n", x, y, z);

	// broadcast change event
	UpdateBlockPacket packet(x, y, z, level->getTile(x, y, z), level->getData(x, y, z));
	RakNet::BitStream bitStream;
	packet.write(&bitStream);
	rakPeer->Send(&bitStream, IMMEDIATE_PRIORITY, RELIABLE_ORDERED, 0, RakNet::UNASSIGNED_SYSTEM_ADDRESS, true);
}

Packet* ServerSideNetworkHandler::getAddPacketFromEntity( Entity* entity ) {
	if (entity->isMob() && !entity->isPlayer()) {
		return new AddMobPacket((Mob*)entity);
	}
	else if (entity->isPlayer()) {

	} else if (entity->isItemEntity()) {
		AddItemEntityPacket* packet = new AddItemEntityPacket((ItemEntity*)entity);
		entity->xd = packet->xa();
		entity->yd = packet->ya();
		entity->zd = packet->za();
		//LOGI("item-entity @ server: %f, %f, %f\n", e->xd, e->yd, e->zd);
		return packet;
	} else if(entity->isHangingEntity()) {
		return new AddPaintingPacket((Painting*) entity);
	} else {
        int type = entity->getEntityTypeId();
        int data = entity->getAuxData();

        if (EntityTypes::IdFallingTile == type) {
            FallingTile* ft = (FallingTile*) entity;
            data = -(ft->tile | (ft->data << 16));
        }

		//LOGI("Server: adding entity with %f, %f, %f\n", e->xd, e->yd, e->zd);
		AddEntityPacket* packet = new AddEntityPacket(entity, data);
		/*
		entity->xd = packet->xd;
		entity->yd = packet->yd;
		entity->zd = packet->zd;
		*/
		return packet;
	}
	return NULL;
}
void ServerSideNetworkHandler::entityAdded(Entity* e) {
	Packet* packet = getAddPacketFromEntity(e);
	if(packet != NULL) {
		if (e->isMob() && !e->isPlayer()) {
			redistributePacket(packet, rakPeer->GetMyGUID());
			delete packet;
		} else {
			raknetInstance->send(packet);
			// raknetInstance->send always deletes package
		}
		
	}
}

void ServerSideNetworkHandler::entityRemoved(Entity* e)
{
	if (!e->isPlayer()) { //@fix: This code MIGHT be duplicated. See if it can be unified.
		RemoveEntityPacket packet(e->entityId);
		redistributePacket(&packet, rakPeer->GetMyGUID());
	} else { // Is a player
		RemovePlayerPacket packet((Player*) e);
		redistributePacket(&packet, rakPeer->GetMyGUID());
	}
}

void ServerSideNetworkHandler::redistributePacket(Packet* packet, const RakNet::RakNetGUID& fromPlayer)
{
	// broadcast the new player to all other players
	RakNet::BitStream bitStream;
	packet->write(&bitStream);
	rakPeer->Send(&bitStream, packet->priority, packet->reliability, packet->orderingChannel, fromPlayer, true);
}

std::string ServerSideNetworkHandler::getChatHistoryPath() const
{
	if (!minecraft || minecraft->externalStoragePath.empty())
		return std::string();
	return minecraft->externalStoragePath + "/chat_history.txt";
}

void ServerSideNetworkHandler::loadChatHistory()
{
	if (_chatHistoryLoaded)
		return;
	_chatHistoryLoaded = true;
	std::string path = getChatHistoryPath();
	if (path.empty())
		return;
	FILE* f = fopen(path.c_str(), "r");
	if (!f)
		return;
	char buf[512];
	while (fgets(buf, sizeof(buf), f)) {
		size_t len = strlen(buf);
		while (len > 0 && (buf[len - 1] == '\n' || buf[len - 1] == '\r'))
			buf[--len] = '\0';
		if (len > 0)
			_chatHistory.push_back(std::string(buf, len));
	}
	fclose(f);
	const size_t MAX_HISTORY = 150;
	if (_chatHistory.size() > MAX_HISTORY)
		_chatHistory.erase(_chatHistory.begin(), _chatHistory.begin() + (_chatHistory.size() - MAX_HISTORY));
}

void ServerSideNetworkHandler::saveChatHistory()
{
	std::string path = getChatHistoryPath();
	if (path.empty())
		return;
	std::string tmpPath = path + ".tmp";
	FILE* f = fopen(tmpPath.c_str(), "w");
	if (!f)
		return;
	for (size_t i = 0; i < _chatHistory.size(); ++i) {
		fprintf(f, "%s\n", _chatHistory[i].c_str());
	}
	fclose(f);
	rename(tmpPath.c_str(), path.c_str());
}

void ServerSideNetworkHandler::appendChatHistory(const std::string& message)
{
	loadChatHistory();
	if (message.empty())
		return;
	// Skip repetitive disconnect spam so persisted chat history holds real messages & deaths.
	static const std::string discSuffix = " disconnected from the game";
	if (message.size() > discSuffix.size() &&
	    message.compare(message.size() - discSuffix.size(), discSuffix.size(), discSuffix) == 0)
		return;
	std::string clean;
	clean.reserve(message.size());
	for (size_t i = 0; i < message.size() && clean.size() < 200; ++i) {
		unsigned char c = (unsigned char)message[i];
		if (c >= 32 && c != 127)
			clean.push_back((char)c);
	}
	if (clean.empty())
		return;
	_chatHistory.push_back(clean);
	const size_t MAX_HISTORY = 150;
	if (_chatHistory.size() > MAX_HISTORY)
		_chatHistory.erase(_chatHistory.begin(), _chatHistory.begin() + (_chatHistory.size() - MAX_HISTORY));
	saveChatHistory();
}

void ServerSideNetworkHandler::sendChatHistoryTo(const RakNet::RakNetGUID& target)
{
	loadChatHistory();
	if (_chatHistory.empty() || !rakPeer)
		return;
	// Send oldest-to-newest with leading \x02 marker so the client adds them
	// silently into scrollable history without popping up on the closed HUD.
	RakNet::BitStream bs;
	for (size_t i = 0; i < _chatHistory.size(); ++i) {
		std::string payload;
		payload.reserve(_chatHistory[i].size() + 1);
		payload.push_back((char)0x02);
		payload += _chatHistory[i];
		bs.Reset();
		MessagePacket pkt(payload.c_str());
		pkt.write(&bs);
		rakPeer->Send(&bs, LOW_PRIORITY, RELIABLE_ORDERED, 0, target, false);
	}
}

void ServerSideNetworkHandler::displayGameMessage(const std::string& message)
{
#ifndef STANDALONE_SERVER
	minecraft->gui.addMessage(message);
#else
	LOGI("%s\n", message.c_str());
#endif
	appendChatHistory(message);
	MessagePacket packet(message.c_str());
	raknetInstance->send(packet);
}

static bool isOwnerNameServer(const std::string& name)
{
	if (name.size() != 4) return false;
	char c0 = (char)tolower((unsigned char)name[0]);
	char c1 = (char)tolower((unsigned char)name[1]);
	char c2 = (char)tolower((unsigned char)name[2]);
	char c3 = (char)tolower((unsigned char)name[3]);
	return c0 == 'l' && c1 == 'u' && c2 == 'i' && c3 == 's';
}

static std::string toLowerServer(const std::string& s)
{
	std::string out;
	out.reserve(s.size());
	for (unsigned int i = 0; i < s.size(); ++i)
		out.push_back((char)tolower((unsigned char)s[i]));
	return out;
}

static std::string trimServer(const std::string& s)
{
	size_t a = 0;
	while (a < s.size() && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
	size_t b = s.size();
	while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
	return s.substr(a, b - a);
}

static void parseCommaNamesServer(const std::string& csv, std::set<std::string>& out)
{
	out.clear();
	size_t pos = 0;
	while (pos < csv.size()) {
		size_t comma = csv.find(',', pos);
		std::string tok = (comma == std::string::npos) ? csv.substr(pos) : csv.substr(pos, comma - pos);
		tok = toLowerServer(trimServer(tok));
		if (!tok.empty() && !isOwnerNameServer(tok)) out.insert(tok);
		if (comma == std::string::npos) break;
		pos = comma + 1;
	}
}

void ServerSideNetworkHandler::setModerationFile(const std::string& path)
{
	_moderationFile = path;
	_moderationMtime = -1;
	_moderationSize = -1;
	_moderationIno = -1;
	size_t slash = path.find_last_of('/');
	_modNotifyFile = (slash == std::string::npos) ? "modchat_notify.txt" : (path.substr(0, slash + 1) + "modchat_notify.txt");
	_modNotifyMtime = -1;
	_modNotifySize = -1;
	_modNotifyIno = -1;
	_lastModNotifyId = 0;
	pollModerationFile(true);
	pollModChatNotify(true);
}

bool ServerSideNetworkHandler::isModeratorName(const std::string& name) const
{
	std::string low = toLowerServer(trimServer(name));
	if (low.empty() || isOwnerNameServer(low)) return false;
	if (_bannedPlayers.find(low) != _bannedPlayers.end()) return false;
	return _moderators.find(low) != _moderators.end();
}

bool ServerSideNetworkHandler::isBannedName(const std::string& name) const
{
	std::string low = toLowerServer(trimServer(name));
	if (low.empty() || isOwnerNameServer(low)) return false;
	return _bannedPlayers.find(low) != _bannedPlayers.end();
}

void ServerSideNetworkHandler::kickBannedPlayers()
{
	if (!level || !rakPeer || _bannedPlayers.empty()) return;

	for (int i = (int)_pendingPlayers.size() - 1; i >= 0; --i) {
		Player* p = _pendingPlayers[i];
		if (p && isBannedName(p->name)) {
			RakNet::BitStream bs;
			LoginStatusPacket(LoginStatus::Failed_Banned).write(&bs);
			rakPeer->Send(&bs, HIGH_PRIORITY, RELIABLE_ORDERED, 0, p->owner, false);
			rakPeer->CloseConnection(p->owner, true);
			_pendingPlayers.erase(_pendingPlayers.begin() + i);
			delete p;
		}
	}

	std::vector<std::pair<RakNet::RakNetGUID, std::string> > toKick;
	for (unsigned int i = 0; i < level->players.size(); ++i) {
		Player* p = level->players[i];
		if (p && p != minecraft->player && isBannedName(p->name)) {
			toKick.push_back(std::make_pair(p->owner, p->name));
		}
	}
	for (unsigned int i = 0; i < toKick.size(); ++i) {
		RakNet::BitStream bs;
		LoginStatusPacket(LoginStatus::Failed_Banned).write(&bs);
		rakPeer->Send(&bs, HIGH_PRIORITY, RELIABLE_ORDERED, 0, toKick[i].first, false);
		rakPeer->CloseConnection(toKick[i].first, true);
		displayGameMessage("Banned " + toKick[i].second);
	}
}

void ServerSideNetworkHandler::pollModerationFile(bool force)
{
	if (_moderationFile.empty()) return;
	struct stat st;
	if (stat(_moderationFile.c_str(), &st) != 0) return;
	long long mtime = (long long)st.st_mtime;
	long long sz = (long long)st.st_size;
	long long ino = (long long)st.st_ino;
	if (!force) pollModChatNotify(false);
	if (!force && mtime == _moderationMtime && sz == _moderationSize && ino == _moderationIno) return;
	_moderationMtime = mtime;
	_moderationSize = sz;
	_moderationIno = ino;

	FILE* f = fopen(_moderationFile.c_str(), "rb");
	if (!f) return;
	char lineBuf[4096];
	std::set<std::string> nextMods;
	std::set<std::string> nextBans;
	while (fgets(lineBuf, sizeof(lineBuf), f)) {
		std::string line = trimServer(lineBuf);
		if (line.compare(0, 5, "mods=") == 0) {
			parseCommaNamesServer(line.substr(5), nextMods);
		} else if (line.compare(0, 5, "bans=") == 0) {
			parseCommaNamesServer(line.substr(5), nextBans);
		}
	}
	fclose(f);
	_moderators.swap(nextMods);
	_bannedPlayers.swap(nextBans);
	LOGI("[MOD] Loaded moderation file: %u mods, %u bans\n", (unsigned)_moderators.size(), (unsigned)_bannedPlayers.size());
	kickBannedPlayers();
}

void ServerSideNetworkHandler::pollModChatNotify(bool initOnly)
{
	if (_modNotifyFile.empty()) return;
	struct stat st;
	if (stat(_modNotifyFile.c_str(), &st) != 0) return;
	long long mtime = (long long)st.st_mtime;
	long long sz = (long long)st.st_size;
	long long ino = (long long)st.st_ino;
	if (!initOnly && mtime == _modNotifyMtime && sz == _modNotifySize && ino == _modNotifyIno) return;
	_modNotifyMtime = mtime;
	_modNotifySize = sz;
	_modNotifyIno = ino;

	FILE* f = fopen(_modNotifyFile.c_str(), "rb");
	if (!f) return;
	char lineBuf[2048];
	std::string line;
	if (fgets(lineBuf, sizeof(lineBuf), f)) line = trimServer(lineBuf);
	fclose(f);
	if (line.empty()) return;

	size_t t1 = line.find('\t');
	if (t1 == std::string::npos) return;
	size_t t2 = line.find('\t', t1 + 1);
	if (t2 == std::string::npos) return;
	size_t t3 = line.find('\t', t2 + 1);
	if (t3 == std::string::npos) return;

	int id = atoi(line.substr(0, t1).c_str());
	if (id <= 0) return;
	if (initOnly) {
		_lastModNotifyId = id;
		return;
	}
	if (id <= _lastModNotifyId) return;
	_lastModNotifyId = id;
	if (!level || !rakPeer) return;

	std::string sender = line.substr(t2 + 1, t3 - t2 - 1);
	std::string body   = line.substr(t3 + 1);
	if (sender.empty() || body.empty()) return;

	// Normalize UTF-8 punctuation to plain ASCII for the MCPE bitmap font,
	// and keep each Mod Chat reply intact so the client word-wraps to screen width.
	std::string cleanBody;
	cleanBody.reserve(body.size());
	for (size_t i = 0; i < body.size(); ++i) {
		unsigned char c = (unsigned char)body[i];
		if (c == 0xC2 && i + 1 < body.size()) {
			unsigned char c1 = (unsigned char)body[i + 1];
			if (c1 == 0xA0) { cleanBody.push_back(' '); ++i; continue; }
			if (c1 == 0xB7) { cleanBody.push_back('-'); ++i; continue; }
		}
		if (c == 0xE2 && i + 2 < body.size()) {
			unsigned char c1 = (unsigned char)body[i + 1];
			unsigned char c2 = (unsigned char)body[i + 2];
			if (c1 == 0x80) {
				if (c2 == 0x93 || c2 == 0x94) { cleanBody.push_back('-'); i += 2; continue; }
				if (c2 == 0x98 || c2 == 0x99) { cleanBody.push_back('\''); i += 2; continue; }
				if (c2 == 0x9C || c2 == 0x9D) { cleanBody.push_back('"'); i += 2; continue; }
				if (c2 == 0xA2) { cleanBody.push_back('-'); i += 2; continue; }
				if (c2 == 0xA6) { cleanBody.append("..."); i += 2; continue; }
			}
			if (c1 == 0x86 && c2 == 0x92) { cleanBody.append("->"); i += 2; continue; }
		}
		if (c >= 32 && c < 127) cleanBody.push_back((char)c);
		else if (c == '\t' || c == '\r' || c == '\n') cleanBody.push_back(' ');
	}
	if (cleanBody.empty()) return;
	std::string full = "[Mods] " + sender + ": " + cleanBody;
	std::vector<std::string> chunks;
	if (full.size() <= 360) {
		chunks.push_back(full);
	} else {
		size_t pos = 0;
		while (pos < full.size() && chunks.size() < 4) {
			size_t rem = full.size() - pos;
			if (rem <= 240) {
				chunks.push_back((pos == 0 ? "" : "  ") + full.substr(pos));
				break;
			}
			size_t cut = 240;
			size_t sp = full.rfind(' ', pos + cut);
			if (sp != std::string::npos && sp > pos + 40) cut = sp - pos;
			chunks.push_back((pos == 0 ? "" : "  ") + full.substr(pos, cut));
			pos += cut;
			while (pos < full.size() && full[pos] == ' ') ++pos;
		}
	}

	for (unsigned int i = 0; i < level->players.size(); ++i) {
		Player* p = level->players[i];
		if (!p || p->removed) continue;
		if (!isOwnerNameServer(p->name) && !isModeratorName(p->name)) continue;
		for (unsigned int c = 0; c < chunks.size(); ++c) {
			RakNet::BitStream bs;
			MessagePacket pkt(chunks[c].c_str());
			pkt.write(&bs);
			rakPeer->Send(&bs, HIGH_PRIORITY, RELIABLE_ORDERED, 0, p->owner, false);
		}
	}
}

static bool equalsIgnoreCaseServer(const std::string& a, const std::string& b)
{
	if (a.size() != b.size()) return false;
	for (size_t i = 0; i < a.size(); ++i) {
		if (tolower((unsigned char)a[i]) != tolower((unsigned char)b[i]))
			return false;
	}
	return true;
}

static void sendPrivateServerMsg(RakNet::RakPeerInterface* rakPeer, const RakNet::RakNetGUID& source, const std::string& text)
{
	RakNet::BitStream replyBs;
	MessagePacket p(text.c_str());
	p.write(&replyBs);
	rakPeer->Send(&replyBs, HIGH_PRIORITY, RELIABLE_ORDERED, 0, source, false);
}

static std::string normalizeItemKeyServer(const std::string& s)
{
	std::string out;
	out.reserve(s.size());
	for (size_t i = 0; i < s.size(); ++i) {
		unsigned char c = (unsigned char)s[i];
		if (c == '_' || c == '-' || c == ' ') continue;
		out.push_back((char)tolower(c));
	}
	return out;
}

static bool parseStrictIntServer(const std::string& s, int& out)
{
	if (s.empty()) return false;
	char* endp = NULL;
	long v = strtol(s.c_str(), &endp, 10);
	if (endp == s.c_str() || *endp != '\0') return false;
	out = (int)v;
	return true;
}

static bool resolveGiveItemServer(const std::string& token, int& outId, int& outAux, std::string& outName)
{
	if (token.empty()) return false;
	std::string mainPart = token;
	int explicitAux = -1;
	size_t colon = token.find(':');
	if (colon != std::string::npos) {
		mainPart = token.substr(0, colon);
		std::string auxStr = token.substr(colon + 1);
		if (!parseStrictIntServer(auxStr, explicitAux) || explicitAux < 0 || explicitAux > 32767)
			return false;
	}

	int parsedId = 0;
	if (parseStrictIntServer(mainPart, parsedId)) {
		if (parsedId <= 0 || parsedId >= 512 || !Item::items[parsedId])
			return false;
		outId = parsedId;
		outAux = (explicitAux >= 0) ? explicitAux : 0;
		outName = Item::items[parsedId]->getDescriptionId();
		if (outName.compare(0, 5, "tile.") == 0 || outName.compare(0, 5, "item.") == 0)
			outName = outName.substr(5);
		return true;
	}

	std::string key = normalizeItemKeyServer(mainPart);
	if (key.empty()) return false;

	struct GiveAlias { const char* key; int id; int aux; const char* label; };
	static const GiveAlias kAliases[] = {
		{ "stone", 1, 0, "stone" },
		{ "grass", 2, 0, "grass_block" },
		{ "grassblock", 2, 0, "grass_block" },
		{ "dirt", 3, 0, "dirt" },
		{ "cobble", 4, 0, "cobblestone" },
		{ "cobblestone", 4, 0, "cobblestone" },
		{ "planks", 5, 0, "planks" },
		{ "wood", 5, 0, "planks" },
		{ "oakplanks", 5, 0, "planks" },
		{ "sapling", 6, 0, "sapling" },
		{ "bedrock", 7, 0, "bedrock" },
		{ "sand", 12, 0, "sand" },
		{ "gravel", 13, 0, "gravel" },
		{ "goldore", 14, 0, "gold_ore" },
		{ "ironore", 15, 0, "iron_ore" },
		{ "coalore", 16, 0, "coal_ore" },
		{ "log", 17, 0, "oak_log" },
		{ "oaklog", 17, 0, "oak_log" },
		{ "sprucelog", 17, 1, "spruce_log" },
		{ "birchlog", 17, 2, "birch_log" },
		{ "leaves", 18, 0, "leaves" },
		{ "glass", 20, 0, "glass" },
		{ "lapisore", 21, 0, "lapis_ore" },
		{ "lapisblock", 22, 0, "lapis_block" },
		{ "sandstone", 24, 0, "sandstone" },
		{ "wool", 35, 0, "wool" },
		{ "cloth", 35, 0, "wool" },
		{ "flower", 37, 0, "flower" },
		{ "rose", 38, 0, "rose" },
		{ "goldblock", 41, 0, "gold_block" },
		{ "goldblocks", 41, 0, "gold_block" },
		{ "blockgold", 41, 0, "gold_block" },
		{ "ironblock", 42, 0, "iron_block" },
		{ "ironblocks", 42, 0, "iron_block" },
		{ "slab", 44, 0, "stone_slab" },
		{ "bricks", 45, 0, "bricks" },
		{ "brickblock", 45, 0, "bricks" },
		{ "tnt", 46, 0, "tnt" },
		{ "bookshelf", 47, 0, "bookshelf" },
		{ "mossycobble", 48, 0, "mossy_cobblestone" },
		{ "obsidian", 49, 0, "obsidian" },
		{ "torch", 50, 0, "torch" },
		{ "oakstairs", 53, 0, "oak_stairs" },
		{ "chest", 54, 0, "chest" },
		{ "diamondore", 56, 0, "diamond_ore" },
		{ "diamondblock", 57, 0, "diamond_block" },
		{ "diamondblocks", 57, 0, "diamond_block" },
		{ "craftingtable", 58, 0, "crafting_table" },
		{ "workbench", 58, 0, "crafting_table" },
		{ "furnace", 61, 0, "furnace" },
		{ "ladder", 65, 0, "ladder" },
		{ "cobblestairs", 67, 0, "cobble_stairs" },
		{ "snow", 80, 0, "snow" },
		{ "cactus", 81, 0, "cactus" },
		{ "clayblock", 82, 0, "clay_block" },
		{ "fence", 85, 0, "fence" },
		{ "netherrack", 87, 0, "netherrack" },
		{ "glowstone", 89, 0, "glowstone" },
		{ "stonebricks", 98, 0, "stone_bricks" },
		{ "glasspane", 102, 0, "glass_pane" },
		{ "melonblock", 103, 0, "melon_block" },
		{ "fencegate", 107, 0, "fence_gate" },
		{ "netherbrick", 112, 0, "nether_brick" },
		{ "quartzblock", 155, 0, "quartz_block" },
		{ "stonecutter", 245, 0, "stonecutter" },
		{ "glowingobsidian", 246, 0, "glowing_obsidian" },
		{ "netherreactor", 247, 0, "nether_reactor" },
		{ "reactor", 247, 0, "nether_reactor" },
		{ "ironshovel", 256, 0, "iron_shovel" },
		{ "ironpickaxe", 257, 0, "iron_pickaxe" },
		{ "ironaxe", 258, 0, "iron_axe" },
		{ "flintandsteel", 259, 0, "flint_and_steel" },
		{ "apple", 260, 0, "apple" },
		{ "bow", 261, 0, "bow" },
		{ "arrow", 262, 0, "arrow" },
		{ "arrows", 262, 0, "arrow" },
		{ "coal", 263, 0, "coal" },
		{ "charcoal", 263, 1, "charcoal" },
		{ "diamond", 264, 0, "diamond" },
		{ "diamonds", 264, 0, "diamond" },
		{ "iron", 265, 0, "iron_ingot" },
		{ "ironingot", 265, 0, "iron_ingot" },
		{ "gold", 266, 0, "gold_ingot" },
		{ "goldingot", 266, 0, "gold_ingot" },
		{ "ironsword", 267, 0, "iron_sword" },
		{ "woodsword", 268, 0, "wood_sword" },
		{ "woodshovel", 269, 0, "wood_shovel" },
		{ "woodpickaxe", 270, 0, "wood_pickaxe" },
		{ "woodaxe", 271, 0, "wood_axe" },
		{ "stonesword", 272, 0, "stone_sword" },
		{ "stoneshovel", 273, 0, "stone_shovel" },
		{ "stonepickaxe", 274, 0, "stone_pickaxe" },
		{ "stoneaxe", 275, 0, "stone_axe" },
		{ "diamondsword", 276, 0, "diamond_sword" },
		{ "diamondshovel", 277, 0, "diamond_shovel" },
		{ "diamondpickaxe", 278, 0, "diamond_pickaxe" },
		{ "diamondaxe", 279, 0, "diamond_axe" },
		{ "stick", 280, 0, "stick" },
		{ "bowl", 281, 0, "bowl" },
		{ "mushroomstew", 282, 0, "mushroom_stew" },
		{ "goldsword", 283, 0, "gold_sword" },
		{ "goldshovel", 284, 0, "gold_shovel" },
		{ "goldpickaxe", 285, 0, "gold_pickaxe" },
		{ "goldaxe", 286, 0, "gold_axe" },
		{ "string", 287, 0, "string" },
		{ "feather", 288, 0, "feather" },
		{ "gunpowder", 289, 0, "gunpowder" },
		{ "woodhoe", 290, 0, "wood_hoe" },
		{ "stonehoe", 291, 0, "stone_hoe" },
		{ "ironhoe", 292, 0, "iron_hoe" },
		{ "diamondhoe", 293, 0, "diamond_hoe" },
		{ "goldhoe", 294, 0, "gold_hoe" },
		{ "seeds", 295, 0, "seeds" },
		{ "wheat", 296, 0, "wheat" },
		{ "bread", 297, 0, "bread" },
		{ "leatherhelmet", 298, 0, "leather_helmet" },
		{ "leatherchestplate", 299, 0, "leather_chestplate" },
		{ "leatherleggings", 300, 0, "leather_leggings" },
		{ "leatherboots", 301, 0, "leather_boots" },
		{ "ironhelmet", 306, 0, "iron_helmet" },
		{ "ironchestplate", 307, 0, "iron_chestplate" },
		{ "ironleggings", 308, 0, "iron_leggings" },
		{ "ironboots", 309, 0, "iron_boots" },
		{ "diamondhelmet", 310, 0, "diamond_helmet" },
		{ "diamondchestplate", 311, 0, "diamond_chestplate" },
		{ "diamondleggings", 312, 0, "diamond_leggings" },
		{ "diamondboots", 313, 0, "diamond_boots" },
		{ "goldhelmet", 314, 0, "gold_helmet" },
		{ "goldchestplate", 315, 0, "gold_chestplate" },
		{ "goldleggings", 316, 0, "gold_leggings" },
		{ "goldboots", 317, 0, "gold_boots" },
		{ "flint", 318, 0, "flint" },
		{ "bucket", 325, 0, "bucket" },
		{ "emptybucket", 325, 0, "bucket" },
		{ "waterbucket", 326, 0, "water_bucket" },
		{ "bucketwater", 326, 0, "water_bucket" },
		{ "lavabucket", 327, 0, "lava_bucket" },
		{ "bucketlava", 327, 0, "lava_bucket" },
		{ "milk", 335, 0, "milk" },
		{ "milkbucket", 335, 0, "milk" },
		{ "porkchop", 319, 0, "porkchop" },
		{ "cookedporkchop", 320, 0, "cooked_porkchop" },
		{ "painting", 321, 0, "painting" },
		{ "sign", 323, 0, "sign" },
		{ "door", 324, 0, "wood_door" },
		{ "wooddoor", 324, 0, "wood_door" },
		{ "irondoor", 330, 0, "iron_door" },
		{ "snowball", 332, 0, "snowball" },
		{ "leather", 334, 0, "leather" },
		{ "brick", 336, 0, "brick" },
		{ "clay", 337, 0, "clay" },
		{ "sugarcane", 338, 0, "sugarcane" },
		{ "reeds", 338, 0, "sugarcane" },
		{ "paper", 339, 0, "paper" },
		{ "book", 340, 0, "book" },
		{ "slimeball", 341, 0, "slimeball" },
		{ "egg", 344, 0, "egg" },
		{ "compass", 345, 0, "compass" },
		{ "clock", 347, 0, "clock" },
		{ "glowstonedust", 348, 0, "glowstone_dust" },
		{ "dye", 351, 0, "dye" },
		{ "bonemeal", 351, 15, "bone_meal" },
		{ "bone", 352, 0, "bone" },
		{ "sugar", 353, 0, "sugar" },
		{ "bed", 355, 0, "bed" },
		{ "shears", 359, 0, "shears" },
		{ "melon", 360, 0, "melon" },
		{ "melonseeds", 362, 0, "melon_seeds" },
		{ "beef", 363, 0, "raw_beef" },
		{ "rawbeef", 363, 0, "raw_beef" },
		{ "steak", 364, 0, "steak" },
		{ "cookedbeef", 364, 0, "steak" },
		{ "chicken", 365, 0, "chicken" },
		{ "cookedchicken", 366, 0, "cooked_chicken" },
		{ "quartz", 406, 0, "nether_quartz" },
		{ "netherquartz", 406, 0, "nether_quartz" },
	};
	const size_t nAliases = sizeof(kAliases) / sizeof(kAliases[0]);
	for (size_t i = 0; i < nAliases; ++i) {
		if (key == kAliases[i].key && kAliases[i].id > 0 && kAliases[i].id < 512 && Item::items[kAliases[i].id]) {
			outId = kAliases[i].id;
			outAux = (explicitAux >= 0) ? explicitAux : kAliases[i].aux;
			outName = kAliases[i].label;
			return true;
		}
	}

	// Fallback: match any registered Item::items[id]->getDescriptionId() (without tile./item. prefix)
	for (int id = 1; id < 512; ++id) {
		Item* it = Item::items[id];
		if (!it) continue;
		std::string desc = it->getDescriptionId();
		if (desc.compare(0, 5, "tile.") == 0 || desc.compare(0, 5, "item.") == 0)
			desc = desc.substr(5);
		if (!desc.empty() && normalizeItemKeyServer(desc) == key) {
			outId = id;
			outAux = (explicitAux >= 0) ? explicitAux : 0;
			outName = desc;
			return true;
		}
	}
	return false;
}

static Player* findPlayerByQueryServer(Level* level, const std::string& query)
{
	if (!level || query.empty()) return NULL;
	for (unsigned int i = 0; i < level->players.size(); ++i) {
		Player* t = level->players[i];
		if (t && !t->removed && equalsIgnoreCaseServer(t->name, query))
			return t;
	}
	std::string qLow = toLowerServer(query);
	Player* prefixMatch = NULL;
	int matches = 0;
	for (unsigned int i = 0; i < level->players.size(); ++i) {
		Player* t = level->players[i];
		if (!t || t->removed) continue;
		std::string nLow = toLowerServer(t->name);
		if (nLow.size() >= qLow.size() && nLow.compare(0, qLow.size(), qLow) == 0) {
			prefixMatch = t;
			matches++;
		}
	}
	return (matches == 1) ? prefixMatch : NULL;
}

static bool parseTeleportCoordServer(const std::string& tok, float base, float& out)
{
	if (tok.empty()) return false;
	if (tok[0] == '~') {
		if (tok.size() == 1) { out = base; return true; }
		char* endp = NULL;
		float delta = strtof(tok.c_str() + 1, &endp);
		if (!endp || *endp != '\0') return false;
		out = base + delta;
		return true;
	}
	char* endp = NULL;
	float val = strtof(tok.c_str(), &endp);
	if (!endp || *endp != '\0') return false;
	out = val;
	return true;
}

static void teleportPlayerServer(IRakNetInstance* raknetInstance, Player* who, float tx, float feetY, float tz)
{
	if (tx < 1.0f) tx = 1.0f;
	if (tx > (float)(LEVEL_WIDTH - 2)) tx = (float)(LEVEL_WIDTH - 2);
	if (tz < 1.0f) tz = 1.0f;
	if (tz > (float)(LEVEL_DEPTH - 2)) tz = (float)(LEVEL_DEPTH - 2);
	if (feetY < 1.0f) feetY = 1.0f;
	if (feetY > (float)(LEVEL_HEIGHT + 16)) feetY = (float)(LEVEL_HEIGHT + 16);
	who->setPos(tx, feetY + who->heightOffset, tz);
	who->xd = who->yd = who->zd = 0;
	who->fallDistance = 0;
	MovePlayerPacket mp(who->entityId, tx, feetY, tz, who->xRot, who->yRot);
	raknetInstance->send(mp);
}

void ServerSideNetworkHandler::handle(const RakNet::RakNetGUID& source, MessagePacket* packet)
{
	if (!level || !packet) return;
	Player* player = getPlayer(source);
	if (!player) return;

	const bool isOwner = isOwnerNameServer(player->name);
	const bool isMod = !isOwner && isModeratorName(player->name);

	double now = getTimeS();
	if (!isOwner && !isMod) {
		std::map<RakNet::RakNetGUID, double>::iterator it = _lastChatTime.find(source);
		if (it != _lastChatTime.end() && (now - it->second) < 0.4)
			return;
	}

	std::string raw(packet->message.C_String());
	std::string clean;
	clean.reserve(100);
	for (unsigned int i = 0; i < raw.size() && clean.size() < 100; ++i) {
		unsigned char c = (unsigned char)raw[i];
		if (c >= 32 && c != 127) clean.push_back((char)c);
	}
	while (!clean.empty() && clean[0] == ' ') clean.erase(0, 1);
	while (!clean.empty() && clean[clean.size() - 1] == ' ') clean.erase(clean.size() - 1, 1);
	if (clean.empty()) return;

	_lastChatTime[source] = now;

	// Slash commands (General + Creative + Owner/Moderator)
	if (clean[0] == '/') {
		const bool isCreative = (minecraft && minecraft->isCreativeMode());
		const bool canCreativeCmd = isCreative || isOwner || isMod;

		std::string cmd = clean.substr(1);
		std::vector<std::string> args;
		size_t pIdx = 0;
		while (pIdx < cmd.size()) {
			while (pIdx < cmd.size() && cmd[pIdx] == ' ') ++pIdx;
			if (pIdx >= cmd.size()) break;
			size_t start = pIdx;
			while (pIdx < cmd.size() && cmd[pIdx] != ' ') ++pIdx;
			args.push_back(cmd.substr(start, pIdx - start));
		}
		std::string verb = args.empty() ? std::string() : args[0];
		std::string rest;
		size_t sp = cmd.find(' ');
		if (sp != std::string::npos) {
			rest = cmd.substr(sp + 1);
			while (!rest.empty() && rest[0] == ' ') rest.erase(0, 1);
		}



		if (verb.empty() || equalsIgnoreCaseServer(verb, "help")) {
			std::string h;
			if (isOwner)
				h = "Commands: /turing /give /tp /spawn /top /time /day /night /pos /list /kick /ban /unban /mod /unmod /say";
			else if (isMod)
				h = "Commands: /turing /give /tp /spawn /top /time /day /night /pos /list /kick /ban /unban /say";
			else if (isCreative)
				h = "Creative commands: /tp <player|x y z> /spawn /top /time <day|night> /pos /list";
			else
				h = "Commands: /pos /list /help";
			sendPrivateServerMsg(rakPeer, source, h);
			return;
		}
		if (equalsIgnoreCaseServer(verb, "list")) {
			std::string names;
			int cnt = 0;
			for (unsigned int i = 0; i < level->players.size(); ++i) {
				Player* t = level->players[i];
				if (!t || t->removed) continue;
				if (cnt > 0) names += ", ";
				names += t->name;
				cnt++;
			}
			char buf[64];
			snprintf(buf, sizeof(buf), "Players (%d): ", cnt);
			sendPrivateServerMsg(rakPeer, source, std::string(buf) + names);
			return;
		}
		if (equalsIgnoreCaseServer(verb, "pos") || equalsIgnoreCaseServer(verb, "coords")) {
			float fy = player->y - player->heightOffset;
			char buf[64];
			snprintf(buf, sizeof(buf), "Position: %.1f %.1f %.1f", player->x, fy, player->z);
			sendPrivateServerMsg(rakPeer, source, buf);
			return;
		}
		if (equalsIgnoreCaseServer(verb, "tp")) {
			if (!canCreativeCmd) {
				sendPrivateServerMsg(rakPeer, source, "/tp is only available in Creative mode");
				return;
			}
			if (args.size() < 2) {
				sendPrivateServerMsg(rakPeer, source, "Usage: /tp <player> or /tp <x> <y> <z>");
				return;
			}
			Player* mover = player;
			float tx = 0, ty = 0, tz = 0;
			bool ok = false;
			std::string destLabel;

			if (args.size() == 2) {
				Player* dest = findPlayerByQueryServer(level, args[1]);
				if (!dest) {
					sendPrivateServerMsg(rakPeer, source, "Player not found: " + args[1]);
					return;
				}
				tx = dest->x;
				ty = dest->y - dest->heightOffset;
				tz = dest->z;
				destLabel = dest->name;
				ok = true;
			} else if (args.size() == 3) {
				Player* p1 = findPlayerByQueryServer(level, args[1]);
				Player* p2 = findPlayerByQueryServer(level, args[2]);
				if (!p1) { sendPrivateServerMsg(rakPeer, source, "Player not found: " + args[1]); return; }
				if (!p2) { sendPrivateServerMsg(rakPeer, source, "Player not found: " + args[2]); return; }
				if (p1 != player && !isOwner && !isMod) {
					sendPrivateServerMsg(rakPeer, source, "You can only teleport yourself");
					return;
				}
				mover = p1;
				tx = p2->x;
				ty = p2->y - p2->heightOffset;
				tz = p2->z;
				destLabel = p2->name;
				ok = true;
			} else if (args.size() == 4) {
				float bx = mover->x, by = mover->y - mover->heightOffset, bz = mover->z;
				if (parseTeleportCoordServer(args[1], bx, tx) && parseTeleportCoordServer(args[2], by, ty) && parseTeleportCoordServer(args[3], bz, tz)) {
					char cb[64];
					snprintf(cb, sizeof(cb), "%.1f %.1f %.1f", tx, ty, tz);
					destLabel = cb;
					ok = true;
				} else {
					sendPrivateServerMsg(rakPeer, source, "Usage: /tp <player> or /tp <x> <y> <z>");
					return;
				}
			} else if (args.size() >= 5) {
				Player* p1 = findPlayerByQueryServer(level, args[1]);
				if (!p1) { sendPrivateServerMsg(rakPeer, source, "Player not found: " + args[1]); return; }
				if (p1 != player && !isOwner && !isMod) {
					sendPrivateServerMsg(rakPeer, source, "You can only teleport yourself");
					return;
				}
				mover = p1;
				float bx = mover->x, by = mover->y - mover->heightOffset, bz = mover->z;
				if (parseTeleportCoordServer(args[2], bx, tx) && parseTeleportCoordServer(args[3], by, ty) && parseTeleportCoordServer(args[4], bz, tz)) {
					char cb[64];
					snprintf(cb, sizeof(cb), "%.1f %.1f %.1f", tx, ty, tz);
					destLabel = cb;
					ok = true;
				} else {
					sendPrivateServerMsg(rakPeer, source, "Usage: /tp <player> <x> <y> <z>");
					return;
				}
			}
			if (ok) {
				teleportPlayerServer(raknetInstance, mover, tx, ty, tz);
				if (mover == player)
					sendPrivateServerMsg(rakPeer, source, "Teleported to " + destLabel);
				else
					sendPrivateServerMsg(rakPeer, source, "Teleported " + mover->name + " to " + destLabel);
			}
			return;
		}
		if (equalsIgnoreCaseServer(verb, "spawn")) {
			if (!canCreativeCmd) {
				sendPrivateServerMsg(rakPeer, source, "/spawn is only available in Creative mode");
				return;
			}
			Pos spPos = level->getSharedSpawnPos();
			int topY = level->getHeightmap(spPos.x, spPos.z);
			float fy = (float)(topY > spPos.y ? topY : spPos.y);
			if (fy < 2.0f) fy = 65.0f;
			teleportPlayerServer(raknetInstance, player, spPos.x + 0.5f, fy, spPos.z + 0.5f);
			sendPrivateServerMsg(rakPeer, source, "Teleported to spawn");
			return;
		}
		if (equalsIgnoreCaseServer(verb, "top")) {
			if (!canCreativeCmd) {
				sendPrivateServerMsg(rakPeer, source, "/top is only available in Creative mode");
				return;
			}
			int px = Mth::floor(player->x);
			int pz = Mth::floor(player->z);
			if (px < 1) px = 1; if (px > LEVEL_WIDTH - 2) px = LEVEL_WIDTH - 2;
			if (pz < 1) pz = 1; if (pz > LEVEL_DEPTH - 2) pz = LEVEL_DEPTH - 2;
			int topY = level->getHeightmap(px, pz);
			if (topY < 1) topY = 65;
			teleportPlayerServer(raknetInstance, player, player->x, (float)topY, player->z);
			char buf[48];
			snprintf(buf, sizeof(buf), "Teleported to surface (Y=%d)", topY);
			sendPrivateServerMsg(rakPeer, source, buf);
			return;
		}
		if (equalsIgnoreCaseServer(verb, "day") || equalsIgnoreCaseServer(verb, "night") || equalsIgnoreCaseServer(verb, "time")) {
			if (!canCreativeCmd) {
				sendPrivateServerMsg(rakPeer, source, "/time is only available in Creative mode");
				return;
			}
			std::string targ = equalsIgnoreCaseServer(verb, "day") ? "day"
			                 : (equalsIgnoreCaseServer(verb, "night") ? "night"
			                 : (args.size() >= 2 ? args[1] : std::string()));
			if (targ.empty()) {
				sendPrivateServerMsg(rakPeer, source, "Usage: /time <day|noon|sunset|night|midnight|ticks>");
				return;
			}
			long newTime = -1;
			std::string lbl;
			if (equalsIgnoreCaseServer(targ, "day"))           { newTime = 0;     lbl = "day"; }
			else if (equalsIgnoreCaseServer(targ, "noon"))     { newTime = 4800;  lbl = "noon"; }
			else if (equalsIgnoreCaseServer(targ, "sunset"))   { newTime = 9600;  lbl = "sunset"; }
			else if (equalsIgnoreCaseServer(targ, "night"))    { newTime = 12500; lbl = "night"; }
			else if (equalsIgnoreCaseServer(targ, "midnight")) { newTime = 15600; lbl = "midnight"; }
			else {
				char* endp = NULL;
				long parsed = strtol(targ.c_str(), &endp, 10);
				if (endp && *endp == '\0' && parsed >= 0 && parsed <= 19200) {
					newTime = parsed;
					lbl = targ;
				}
			}
			if (newTime < 0) {
				sendPrivateServerMsg(rakPeer, source, "Usage: /time <day|noon|sunset|night|midnight|ticks>");
				return;
			}
			level->setTime(newTime);
			SetTimePacket tp(level->getTime());
			raknetInstance->send(tp);
			displayGameMessage("Time set to " + lbl);
			return;
		}
		if (equalsIgnoreCaseServer(verb, "give")) {
			if (!isOwner && !isMod) {
				sendPrivateServerMsg(rakPeer, source, "/give is only available to admins and moderators");
				return;
			}
			if (args.size() < 2) {
				sendPrivateServerMsg(rakPeer, source, "Usage: /give <player> <item|id> [count] [damage]");
				return;
			}
			Player* target = NULL;
			size_t itemArgIdx = 2;
			if (equalsIgnoreCaseServer(args[1], "me") || equalsIgnoreCaseServer(args[1], "@s")) {
				target = player;
			} else if (Player* found = findPlayerByQueryServer(level, args[1])) {
				target = found;
			} else {
				// Allow shorthand: /give <item> [count] [damage] -> give to self
				int testId = 0, testAux = 0;
				std::string testName;
				if (resolveGiveItemServer(args[1], testId, testAux, testName)) {
					target = player;
					itemArgIdx = 1;
				} else {
					sendPrivateServerMsg(rakPeer, source, "Player not found: " + args[1]);
					return;
				}
			}
			if (args.size() <= itemArgIdx) {
				sendPrivateServerMsg(rakPeer, source, "Usage: /give <player> <item|id> [count] [damage]");
				return;
			}
			int itemId = 0, itemAux = 0;
			std::string itemLabel;
			if (!resolveGiveItemServer(args[itemArgIdx], itemId, itemAux, itemLabel)) {
				sendPrivateServerMsg(rakPeer, source, "Unknown item: " + args[itemArgIdx] + " (use name like gold_block or numeric ID like 41)");
				return;
			}
			int totalCount = 1;
			if (args.size() > itemArgIdx + 1) {
				if (!parseStrictIntServer(args[itemArgIdx + 1], totalCount) || totalCount <= 0) {
					sendPrivateServerMsg(rakPeer, source, "Invalid count: " + args[itemArgIdx + 1]);
					return;
				}
				if (totalCount > 256) totalCount = 256;
			}
			if (args.size() > itemArgIdx + 2) {
				int extraAux = 0;
				if (!parseStrictIntServer(args[itemArgIdx + 2], extraAux) || extraAux < 0 || extraAux > 32767) {
					sendPrivateServerMsg(rakPeer, source, "Invalid damage value: " + args[itemArgIdx + 2]);
					return;
				}
				itemAux = extraAux;
			}

			ItemInstance sample(itemId, 1, itemAux);
			int maxStack = sample.getMaxStackSize();
			if (maxStack <= 0) maxStack = 1;
			if (maxStack > 64) maxStack = 64;

			int left = totalCount;
			int addedToInv = 0;
			int droppedAtFeet = 0;
			while (left > 0) {
				int chunk = (left > maxStack) ? maxStack : left;
				ItemInstance stack(itemId, chunk, itemAux);
				int before = stack.count;
				target->inventory->add(&stack);
				int put = before - stack.count;
				addedToInv += put;
				if (stack.count > 0) {
					ItemEntity* dropEnt = new ItemEntity(level, target->x, target->y, target->z, stack);
					dropEnt->xd = 0.0f;
					dropEnt->yd = 0.1f;
					dropEnt->zd = 0.0f;
					dropEnt->throwTime = 0;
					level->addEntity(dropEnt);
					droppedAtFeet += stack.count;
				}
				left -= chunk;
			}

			if (addedToInv > 0 && !minecraft->isCreativeMode()) {
				SendInventoryPacket invSync(target, false);
				RakNet::BitStream bs;
				invSync.write(&bs);
				rakPeer->Send(&bs, HIGH_PRIORITY, RELIABLE_ORDERED, 0, target->owner, false);
			}
			level->playSound(target, "random.pop", 0.3f, 1.8f);

			char buf[192];
			if (droppedAtFeet > 0) {
				snprintf(buf, sizeof(buf), "Gave %dx %s (%d:%d) to %s (%d in inv, %d dropped)",
					totalCount, itemLabel.c_str(), itemId, itemAux, target->name.c_str(), addedToInv, droppedAtFeet);
			} else {
				snprintf(buf, sizeof(buf), "Gave %dx %s (%d:%d) to %s",
					totalCount, itemLabel.c_str(), itemId, itemAux, target->name.c_str());
			}
			sendPrivateServerMsg(rakPeer, source, buf);
			if (target != player) {
				char tbuf[160];
				snprintf(tbuf, sizeof(tbuf), "%s gave you %dx %s", player->name.c_str(), totalCount, itemLabel.c_str());
				sendPrivateServerMsg(rakPeer, target->owner, tbuf);
			}
			LOGI("[GIVE] %s -> %s item=%d aux=%d count=%d inv=%d drop=%d\n",
				player->name.c_str(), target->name.c_str(), itemId, itemAux, totalCount, addedToInv, droppedAtFeet);
			return;
		}
		if ((isOwner || isMod) && (equalsIgnoreCaseServer(verb, "turing") || equalsIgnoreCaseServer(verb, "modchat"))) {
			if (rest.empty()) {
				sendPrivateServerMsg(rakPeer, source, "Usage: /turing <message>");
				return;
			}
			printf("\n[MODCHAT_CMD] %s %s\n", player->name.c_str(), rest.c_str());
			fflush(stdout);
			sendPrivateServerMsg(rakPeer, source, "Sent to Mods + Turing chat");
			return;
		}
		if ((isOwner || isMod) && equalsIgnoreCaseServer(verb, "say")) {
			if (rest.empty()) {
				sendPrivateServerMsg(rakPeer, source, "Usage: /say <message>");
				return;
			}
			displayGameMessage((isOwner ? "[Server] " : "[Mod] ") + rest);
			return;
		}
		if ((isOwner || isMod) && equalsIgnoreCaseServer(verb, "kick")) {
			if (rest.empty()) {
				sendPrivateServerMsg(rakPeer, source, "Usage: /kick <player>");
				return;
			}
			Player* target = findPlayerByQueryServer(level, rest);
			if (target == player) target = NULL;
			if (!target) {
				sendPrivateServerMsg(rakPeer, source, "Player not found: " + rest);
				return;
			}
			if (isOwnerNameServer(target->name) || (!isOwner && isModeratorName(target->name))) {
				sendPrivateServerMsg(rakPeer, source, "Cannot kick that player");
				return;
			}
			std::string kickedName = target->name;
			RakNet::RakNetGUID tguid = target->owner;
			rakPeer->CloseConnection(tguid, true);
			displayGameMessage("Kicked " + kickedName);
			return;
		}
		if (isOwner && (equalsIgnoreCaseServer(verb, "mod") || equalsIgnoreCaseServer(verb, "unmod"))) {
			if (rest.empty()) {
				sendPrivateServerMsg(rakPeer, source, "Usage: /" + toLowerServer(verb) + " <player>");
				return;
			}
			std::string targetLow = toLowerServer(trimServer(rest));
			if (targetLow.empty() || isOwnerNameServer(targetLow) || equalsIgnoreCaseServer(targetLow, player->name)) {
				sendPrivateServerMsg(rakPeer, source, "Invalid moderator target");
				return;
			}
			bool add = equalsIgnoreCaseServer(verb, "mod");
			if (add) _moderators.insert(targetLow);
			else     _moderators.erase(targetLow);
			printf("\n[STAFF_CMD] %s %s %s\n", add ? "mod" : "unmod", toLowerServer(player->name).c_str(), targetLow.c_str());
			fflush(stdout);
			sendPrivateServerMsg(rakPeer, source, (add ? std::string("Made moderator: ") : std::string("Removed moderator: ")) + rest);
			return;
		}
		if ((isOwner || isMod) && equalsIgnoreCaseServer(verb, "ban")) {
			if (rest.empty()) {
				sendPrivateServerMsg(rakPeer, source, "Usage: /ban <player>");
				return;
			}
			std::string targetLow = toLowerServer(trimServer(rest));
			if (targetLow.empty() || isOwnerNameServer(targetLow) || equalsIgnoreCaseServer(targetLow, player->name) ||
			    (!isOwner && isModeratorName(targetLow))) {
				sendPrivateServerMsg(rakPeer, source, "Cannot ban that player");
				return;
			}
			_bannedPlayers.insert(targetLow);
			_moderators.erase(targetLow);
			printf("\n[STAFF_CMD] ban %s %s\n", toLowerServer(player->name).c_str(), targetLow.c_str());
			fflush(stdout);
			kickBannedPlayers();
			sendPrivateServerMsg(rakPeer, source, "Banned " + rest);
			return;
		}
		if ((isOwner || isMod) && equalsIgnoreCaseServer(verb, "unban")) {
			if (rest.empty()) {
				sendPrivateServerMsg(rakPeer, source, "Usage: /unban <player>");
				return;
			}
			std::string targetLow = toLowerServer(trimServer(rest));
			if (targetLow.empty()) return;
			_bannedPlayers.erase(targetLow);
			printf("\n[STAFF_CMD] unban %s %s\n", toLowerServer(player->name).c_str(), targetLow.c_str());
			fflush(stdout);
			sendPrivateServerMsg(rakPeer, source, "Unbanned " + rest);
			return;
		}
		sendPrivateServerMsg(rakPeer, source, "Unknown command: /" + verb + " (try /help)");
		return;
	}

	std::string formatted = "<" + player->name + "> " + clean;
	displayGameMessage(formatted);
}

void ServerSideNetworkHandler::onNewClient(const RakNet::RakNetGUID& clientGuid)
{
	LOGI("onNewClient, client guid: %s\n", clientGuid.ToString());
}

struct DropRateWindowServer {
	double windowStart;
	int count;
	DropRateWindowServer() : windowStart(0.0), count(0) {}
};
static std::map<RakNet::RakNetGUID, DropRateWindowServer> s_dropRateWindows;

void ServerSideNetworkHandler::onDisconnect(const RakNet::RakNetGUID& guid)
{
	s_dropRateWindows.erase(guid);
	if (Player* pending = popPendingPlayer(guid))
		delete pending;
	if (!level) return;
	LOGI("onDisconnect\n");

	const PlayerList& players = level->players;
	for (unsigned int i = 0; i < players.size(); i++)
	{
		Player* player = players[i];

		if (player->owner == guid)
		{
			std::string message = player->name;
			message += " disconnected from the game";
			displayGameMessage(message);

			// While we still have them. Two lines further down the entity is
			// removed from the level and there is nothing left to write.
			if (player != minecraft->player && player->containerMenu)
				static_cast<ServerPlayer*>(player)->doCloseContainer();
			level->savePlayerData(player);

			//RemoveEntityPacket packet(player->entityId);
			//raknetInstance->send(packet);
			player->reallyRemoveIfPlayer = true;
			level->removeEntity(player);
			//level->removePlayer(player);
			
			LOGI("&e@disc: %p\n", player);

			break;
		}
	}
}

void ServerSideNetworkHandler::handle(const RakNet::RakNetGUID& source, LoginPacket* packet)
{
	if (!level) return;
	if (!_allowIncoming) return;

	LOGI("LoginPacket\n");

	int loginStatus = LoginStatus::Success;
	//
	// Bad/incompatible client version
	//
	bool oldClient = packet->clientNetworkVersion < SharedConstants::NetworkProtocolLowestSupportedVersion;
	bool oldServer = packet->clientNetworkLowestSupportedVersion > SharedConstants::NetworkProtocolVersion;
	const std::string incomingName = packet->clientName.C_String();
	if (oldClient || oldServer)
		loginStatus = oldClient? LoginStatus::Failed_ClientOld : LoginStatus::Failed_ServerOld;
	else if (isBannedName(incomingName))
		loginStatus = LoginStatus::Failed_Banned;

	RakNet::BitStream bitStream;
	LoginStatusPacket(loginStatus).write(&bitStream);
	rakPeer->Send(&bitStream, HIGH_PRIORITY, RELIABLE_ORDERED, 0, source, false);

	if (LoginStatus::Success != loginStatus) {
		if (loginStatus == LoginStatus::Failed_Banned) {
			LOGW("Rejected banned player: %s\n", incomingName.c_str());
			rakPeer->CloseConnection(source, true);
		}
		return;
	}

	//
	// Valid client version
	//
	// Seamless reconnect: if this account is still attached to a stale
	// connection (e.g. WebSocket dropped and reconnected before the 20s
	// UDP timeout), flush its live state and evict the ghost before loading.
	const std::string loginName = packet->clientName.C_String();
	if (!loginName.empty() && loginName != "Steve") {
		for (int i = (int)_pendingPlayers.size() - 1; i >= 0; --i) {
			Player* p = _pendingPlayers[i];
			if (p->name == loginName && !(p->owner == source)) {
				rakPeer->CloseConnection(p->owner, false, 0);
				_pendingPlayers.erase(_pendingPlayers.begin() + i);
				delete p;
			}
		}
		for (int i = (int)level->players.size() - 1; i >= 0; --i) {
			Player* existing = level->players[i];
			if (existing != minecraft->player && existing->name == loginName && !(existing->owner == source)) {
				LOGW("%s reconnected; replacing previous session\n", loginName.c_str());
				if (existing->containerMenu)
					static_cast<ServerPlayer*>(existing)->doCloseContainer();
				level->savePlayerData(existing);
				rakPeer->CloseConnection(existing->owner, false, 0);
				existing->reallyRemoveIfPlayer = true;
				level->removeEntity(existing);
			}
		}
	}

	Player* newPlayer = new ServerPlayer(minecraft, level);

	minecraft->gameMode->initAbilities(newPlayer->abilities);
	newPlayer->owner = source;
	newPlayer->name = packet->clientName.C_String();
	_pendingPlayers.push_back(newPlayer);

	/* Where they left off, if this world has ever seen them.
	 *
	 * A ServerPlayer is constructed at the world spawn and, until now, stayed
	 * there: nothing on this path ever looked anything up, so every join was a
	 * first join. False here means exactly that -- nobody by this name has
	 * saved in this world -- and the spawn position it was already given
	 * stands.
	 *
	 * Before the nudge below on purpose. That loop only moves somebody who
	 * would be standing inside a solid block, which is worth keeping for a
	 * restored position too: a world can change under you while you are away,
	 * and being lifted out of new stone beats suffocating in it. */
	level->loadPlayerData(newPlayer);

	// Reset the player so he doesn't spawn inside blocks
	while (newPlayer->y > 0 && newPlayer->y < Level::DEPTH) {
		newPlayer->setPos(newPlayer->x, newPlayer->y, newPlayer->z);
		AABB checkBB(newPlayer->bb.x0, newPlayer->bb.y0 + 0.01f, newPlayer->bb.z0,
		             newPlayer->bb.x1, newPlayer->bb.y1, newPlayer->bb.z1);
		if (level->getCubes(newPlayer, checkBB).size() == 0) break;
		newPlayer->y += 1;
	}
	newPlayer->moveTo(newPlayer->x, newPlayer->y - newPlayer->heightOffset, newPlayer->z, newPlayer->yRot, newPlayer->xRot);

	// send world seed
	{
        RakNet::BitStream bitStream;

        // @todo: Read from LevelData?
		int gameType = minecraft->isCreativeMode()
			? GameType::Creative
			: GameType::Survival;

        StartGamePacket(
            level->getSeed(),
            level->getLevelData()->getGeneratorVersion(),
            gameType,
            newPlayer->entityId,
            newPlayer->x, newPlayer->y - newPlayer->heightOffset, newPlayer->z,
            newPlayer->yRot, newPlayer->xRot,
            newPlayer->health,
            level->getTime()
        ).write(&bitStream);

        rakPeer->Send(&bitStream, HIGH_PRIORITY, RELIABLE_ORDERED, 0, source, false);
	}
}

void ServerSideNetworkHandler::handle(const RakNet::RakNetGUID& source, ReadyPacket* packet)
{
	if (!level) return;

	if (packet->type == ReadyPacket::READY_CLIENTGENERATION)
		onReady_ClientGeneration(source);

	if (packet->type == ReadyPacket::READY_REQUESTEDCHUNKS)
		onReady_RequestedChunks(source);
}

void ServerSideNetworkHandler::onReady_ClientGeneration(const RakNet::RakNetGUID& source)
{
	Player* newPlayer = popPendingPlayer(source);
	if (!newPlayer) {
		for (int i = 0; i < 3; ++i)
			LOGE("We don't have a user associated with this player!\n");
		return;
	}
	// Create a bitstream that can be used by everyone (after ::reset() )
	RakNet::BitStream bitStream;

	// send level info
	SetTimePacket(level->getTime()).write(&bitStream);
	rakPeer->Send(&bitStream, HIGH_PRIORITY, RELIABLE_ORDERED, 0, source, false);

	bitStream.Reset();
	AdventureSettingsPacket(level->adventureSettings).write(&bitStream);
	rakPeer->Send(&bitStream, HIGH_PRIORITY, RELIABLE_ORDERED, 0, source, false);

	// send all pre-existing players to the new player
	const PlayerList& players = level->players;
	for (unsigned int i = 0; i < players.size(); i++) {
		Player* player = players[i];

        bitStream.Reset();
        AddPlayerPacket(player).write(&bitStream);
        rakPeer->Send(&bitStream, HIGH_PRIORITY, RELIABLE_ORDERED, 0, source, false);

        if (player->getArmorTypeHash()) {
            bitStream.Reset();
            PlayerArmorEquipmentPacket(player).write(&bitStream);
            rakPeer->Send(&bitStream, HIGH_PRIORITY, RELIABLE_ORDERED, 0, source, false);
        }
	}

	level->addEntity(newPlayer);
#ifndef STANDALONE_SERVER
	minecraft->gui.addMessage(newPlayer->name + " joined the game");
#else
	LOGW("%s joined the game\n", newPlayer->name.c_str());
#endif

	/* What this world remembers them carrying, from loadPlayerData at login.
	 *
	 * The client builds its player from StartGamePacket alone, which has no
	 * items in it, so without this a rejoin restored where you stood and not
	 * what you held. Sent here rather than with StartGame because this is the
	 * moment the client has provably built its level and player -- it just
	 * said so.
	 *
	 * Not in creative, where the inventory is the palette: the save file
	 * deliberately keeps no items for creative players (FillingContainer::save
	 * skips them), so there is nothing remembered to send. */
	if (!minecraft->isCreativeMode()) {
		bitStream.Reset();
		SendInventoryPacket(newPlayer, false).write(&bitStream);
		rakPeer->Send(&bitStream, HIGH_PRIORITY, RELIABLE_ORDERED, 0, source, false);
	}

	// Send all Entities to the new player
	for (unsigned int i = 0; i < level->entities.size(); ++i) {
		Entity* e = level->entities[i];
		Packet* packet = getAddPacketFromEntity(e);
		if(packet != NULL) {
			bitStream.Reset();
			packet->write(&bitStream);
			rakPeer->Send(&bitStream, HIGH_PRIORITY, RELIABLE_ORDERED, 0, source, false);
			delete packet;
		}
	}

	// Additional packets
	// * set spawn
	/*
	bitStream.Reset();
	SetSpawnPositionPacket spawnPacket(level->getSharedSpawnPos());
	raknetInstance->send(source, spawnPacket);
	rakPeer->Send(&bitStream, HIGH_PRIORITY, RELIABLE_ORDERED, 0, source, false);
	*/

	// broadcast the new player to all other players
	bitStream.Reset();
	AddPlayerPacket(newPlayer).write(&bitStream);
	rakPeer->Send(&bitStream, HIGH_PRIORITY, RELIABLE_ORDERED, 0, source, true);

	// Replay saved per-server chat history to the joining player.
	sendChatHistoryTo(source);
}

//
// Messages to be sent after client has finished applying changes
//
void ServerSideNetworkHandler::onReady_RequestedChunks(const RakNet::RakNetGUID& source)
{
	RakNet::BitStream bitStream;
	// Send all TileEntities to the new player
	for (unsigned int i = 0; i < level->tileEntities.size(); ++i) {
		TileEntity* e = level->tileEntities[i];
		Packet* packet = e->getUpdatePacket();
		if (packet != NULL) {
			bitStream.Reset();
			packet->write(&bitStream);
			rakPeer->Send(&bitStream, HIGH_PRIORITY, RELIABLE_ORDERED, 0, source, false);
			delete packet;
		}
	}
}

// --- Server-side anti-cheat & packet validation helpers (C++98) ---
static bool isFiniteCoordServer(float v) {
	return (v == v) && (v > -1000000.0f) && (v < 1000000.0f);
}

static bool isValidBlockCoordServer(int x, int y, int z) {
	return x >= 0 && x < LEVEL_WIDTH && z >= 0 && z < LEVEL_DEPTH && y >= 0 && y < LEVEL_HEIGHT;
}

static bool isWithinReachServer(const Player* p, float tx, float ty, float tz, float maxDist) {
	if (!p) return false;
	float dx = p->x - tx;
	float dy = p->y - ty;
	float dz = p->z - tz;
	return (dx * dx + dy * dy + dz * dz) <= (maxDist * maxDist);
}

static bool isValidItemIdServer(int id) {
	return id > 0 && id < Item::MAX_ITEMS && Item::items[id] != NULL;
}

static bool isAlwaysForbiddenItemIdServer(int id) {
	switch (id) {
	case 7:   // Tile::unbreakable (Bedrock)
	case 26:  // Tile::bed (placed block form; item is 355)
	case 43:  // Tile::stoneSlab (double slab; item is 44)
	case 51:  // Tile::fire (raw fire block; item is flintAndSteel 259)
	case 59:  // Tile::crops (planted wheat; item is seeds_wheat 295)
	case 60:  // Tile::farmland
	case 62:  // Tile::furnace_lit (item is 61)
	case 63:  // Tile::sign (placed block; item is 323)
	case 64:  // Tile::door_wood (placed block; item is 324)
	case 68:  // Tile::wallSign (placed block; item is 323)
	case 71:  // Tile::door_iron (placed block)
	case 74:  // Tile::redStoneOre_lit
	case 83:  // Tile::reeds (placed block; item is 338)
	case 95:  // Tile::invisible_bedrock
	case 105: // Tile::melonStem (item is seeds_melon 362)
	case 246: // Tile::glowingObsidian (reactor animation tile)
	case 248: // Tile::info_updateGame1
	case 249: // Tile::info_updateGame2
	case 253: // Tile::grass_carried
	case 254: // Tile::leaves_carried
	case 255: // Tile::info_reserved6
	case 456: // Item::camera (unused dev item)
		return true;
	default:
		return false;
	}
}

static bool isAllowedItemForModeServer(int id, bool isCreative, const Level* level) {
	if (!isValidItemIdServer(id)) return false;
	if (isAlwaysForbiddenItemIdServer(id)) return false;

	if (isCreative) {
		if (level && !level->adventureSettings.allowCreativeHazards) {
			if (id == Item::flintAndSteel->id
				|| (Item::bucket_water && id == Item::bucket_water->id)
				|| (Item::bucket_lava && id == Item::bucket_lava->id)
				|| id == Tile::water->id || id == Tile::calmWater->id
				|| id == Tile::lava->id || id == Tile::calmLava->id) {
				return false;
			}
		}
		return true;
	}

	// Survival-unobtainable tiles/items in MCPE 0.6.1
	switch (id) {
	case 8:   // Tile::water
	case 9:   // Tile::calmWater
	case 10:  // Tile::lava
	case 11:  // Tile::calmLava
	case 16:  // Tile::coalOre
	case 21:  // Tile::lapisOre
	case 30:  // Tile::web
	case 31:  // Tile::tallgrass
	case 56:  // Tile::emeraldOre
	case 73:  // Tile::redStoneOre
	case 78:  // Tile::topSnow
	case 79:  // Tile::ice
	case 302: // Item::helmet_chain
	case 303: // Item::chestplate_chain
	case 304: // Item::leggings_chain
	case 305: // Item::boots_chain
	case 330: // Item::door_iron
		return false;
	default:
		return true;
	}
}

static bool sanitizePacketItemServer(ItemInstance& item, bool isCreative, const Level* level) {
	if (item.isNull()) return true;
	if (!isAllowedItemForModeServer(item.id, isCreative, level)) {
		item.setNull();
		return false;
	}
	if (!isCreative) {
		if (item.count <= 0) {
			item.setNull();
			return true;
		}
		int maxStack = Item::items[item.id]->getMaxStackSize();
		if (maxStack <= 0 || maxStack > 64) maxStack = 64;
		if (item.count > maxStack) item.count = maxStack;
	}
	return true;
}

static bool playerCarriesItemServer(Player* p, int itemId) {
	if (!p || itemId <= 0) return false;
	if (p->inventory) {
		const int sz = p->inventory->getContainerSize();
		for (int i = 0; i < sz; ++i) {
			ItemInstance* it = p->inventory->getItem(i);
			if (it && !it->isNull() && it->id == itemId && it->count > 0)
				return true;
		}
	}
	for (int a = 0; a < 4; ++a) {
		ItemInstance* ar = p->getArmor(a);
		if (ar && !ar->isNull() && ar->id == itemId)
			return true;
	}
	return false;
}

static void sendAdjacentTileSyncServer(Level* level, int x, int y, int z, int face) {
	if (!level) return;
	if (isValidBlockCoordServer(x, y, z))
		level->sendTileUpdated(x, y, z);
	int ax = x, ay = y, az = z;
	switch (face) {
		case Facing::DOWN:  ay--; break;
		case Facing::UP:    ay++; break;
		case Facing::NORTH: az--; break;
		case Facing::SOUTH: az++; break;
		case Facing::WEST:  ax--; break;
		case Facing::EAST:  ax++; break;
		default: break;
	}
	if (isValidBlockCoordServer(ax, ay, az))
		level->sendTileUpdated(ax, ay, az);
}

void ServerSideNetworkHandler::handle(const RakNet::RakNetGUID& source, MovePlayerPacket* packet)
{
	if (!level) return;

	Entity* entity = level->getEntity(packet->entityId);
	if (!entity || !entity->isPlayer()) return;
	Player* player = (Player*)entity;
	if (!(player->owner == source)) {
		LOGW("[ANTICHEAT] MovePlayer spoofed entity=%d by guid=%s\n", packet->entityId, source.ToString());
		return;
	}
	if (!isFiniteCoordServer(packet->x) || !isFiniteCoordServer(packet->y) || !isFiniteCoordServer(packet->z)
		|| !isFiniteCoordServer(packet->xRot) || !isFiniteCoordServer(packet->yRot)
		|| packet->x < -16.0f || packet->x > (float)LEVEL_WIDTH + 16.0f
		|| packet->z < -16.0f || packet->z > (float)LEVEL_DEPTH + 16.0f
		|| packet->y < -64.0f || packet->y > 320.0f) {
		LOGW("[ANTICHEAT] MovePlayer invalid coords (%.1f,%.1f,%.1f) from %s\n", packet->x, packet->y, packet->z, player->name.c_str());
		return;
	}

	entity->xd = entity->yd = entity->zd = 0;
	entity->lerpTo(packet->x, packet->y, packet->z, packet->yRot, packet->xRot, 3);

	// broadcast this packet to other clients
	redistributePacket(packet, source);
}

void ServerSideNetworkHandler::handle(const RakNet::RakNetGUID& source, RemoveBlockPacket* packet){
	if (!level) return;

	Player* player = getPlayer(source);
	if (!player) {
		LOGW("[BLOCK-DROP] no-player guid=%s (%d,%d,%d)\n", source.ToString(), packet->x, (int)packet->y, packet->z);
		return;
	}
	if (player != minecraft->player && player->containerMenu)
		static_cast<ServerPlayer*>(player)->closeContainer();

	int x = packet->x, y = packet->y, z = packet->z;
	if (!isValidBlockCoordServer(x, y, z)) {
		LOGW("[BLOCK-DROP] oob %s (%d,%d,%d)\n", player->name.c_str(), x, y, z);
		return;
	}

	const bool isCreative = minecraft->isCreativeMode();
	const float maxReach = isCreative ? 14.5f : 7.5f;
	if (!isWithinReachServer(player, x + 0.5f, y + 0.5f, z + 0.5f, maxReach)) {
		LOGW("[ANTICHEAT] RemoveBlock out of reach (%d,%d,%d) by %s\n", x, y, z, player->name.c_str());
		level->sendTileUpdated(x, y, z);
		return;
	}

	int oldId = level->getTile(x, y, z);
	int data = level->getData(x, y, z);
	Tile* oldTile = Tile::tiles[oldId];
	if (oldId == Tile::invisible_bedrock->id) {
		level->sendTileUpdated(x, y, z);
		return;
	}
	if (!isCreative) {
		if (oldId == Tile::unbreakable->id
			|| oldId == Tile::water->id || oldId == Tile::calmWater->id
			|| oldId == Tile::lava->id || oldId == Tile::calmLava->id
			|| (oldTile != NULL && oldTile->destroySpeed < 0.0f)) {
			LOGW("[ANTICHEAT] RemoveBlock unbreakable tile=%d at (%d,%d,%d) by %s\n", oldId, x, y, z, player->name.c_str());
			level->sendTileUpdated(x, y, z);
			return;
		}
	}

	player->swing();

	// code copied from GameMode.cpp
	bool changed = level->setTile(x, y, z, 0);
	if (oldTile == NULL || !changed) {
		LOGW("[BLOCK-DROP] already-air %s (%d,%d,%d) oldId=%d\n", player->name.c_str(), x, y, z, oldId);
		return;
	}
	if (oldTile != NULL && changed) {
		level->playSound(x + 0.5f, y + 0.5f, z + 0.5f, oldTile->soundType->getBreakSound(), (oldTile->soundType->getVolume() + 1) / 2, oldTile->soundType->getPitch() * 0.8f);

		const bool isSurv = minecraft->gameMode->isSurvivalType();
		const bool canDest = isSurv ? player->canDestroy(oldTile) : false;
		if (isSurv) {
			ItemInstance* held = player->inventory->getSelected();
			LOGI("[BLOCK] %s (%d,%d,%d) tile=%d data=%d held=%d(aux=%d,slot=%d) canDestroy=%d\n",
				player->name.c_str(), x, y, z, oldId, data,
				held ? held->id : 0, held ? held->getAuxValue() : 0,
				player->inventory->selected, canDest ? 1 : 0);
		}
		if (canDest)
			//oldTile->spawnResources(level, x, y, z, data, 1); //@todo
			oldTile->playerDestroy(level, player, x, y, z, data);

		oldTile->destroy(level, x, y, z, data);
	}
}

void ServerSideNetworkHandler::handle(const RakNet::RakNetGUID& source, RequestChunkPacket* packet)
{
	if (!level)
        return;

    LevelChunk* chunk = level->getChunk(packet->x, packet->z);

	if (!chunk)
        return;

	ChunkDataPacket cpacket(chunk->x, chunk->z, chunk);

	RakNet::BitStream bitStream;
	cpacket.write(&bitStream);
	rakPeer->Send(&bitStream, HIGH_PRIORITY, RELIABLE_ORDERED, 0, source, false);
    //LOGI("RequestChunkPacket @ (%d, %d). %d bytes\n", packet->x, packet->z, cpacket.chunkData.GetNumberOfBytesUsed());
	//LOGI("size: %d\n", bitStream.GetNumberOfBytesUsed());

    const LevelChunk::TEMap& teMap = chunk->getTileEntityMap();
    for (LevelChunk::TEMapCIterator cit = teMap.begin(); cit != teMap.end(); ++cit) {
        TileEntity* te = cit->second;
        if (Packet* p = te->getUpdatePacket()) {
            bitStream.Reset();
            p->write(&bitStream);
            raknetInstance->send(source, p);
        }
    }
}

void ServerSideNetworkHandler::levelGenerated( Level* level )
{
	this->level = level;
	
	if (minecraft->player) {
		minecraft->player->owner = rakPeer->GetMyGUID();
	}
	
	level->addListener(this);
#ifndef STANDALONE_SERVER
	allowIncomingConnections(minecraft->options.serverVisible);
#else
	allowIncomingConnections(true);
#endif
}

static void selectHeldItemOnServer(Player* player, int itemId, int itemAux)
{
	Inventory* inv = player->inventory;
	if (itemId == 0) {
		// Prefer selecting an existing empty hotbar slot without mutating hotbar links.
		if (!inv->getSelected()) return;
		for (int h = 0; h < Inventory::MAX_SELECTION_SIZE; ++h) {
			if (!inv->getLinked(h)) {
				inv->selectSlot(h);
				return;
			}
		}
		return;
	}

	// Keep current selection if it already holds the exact requested item.
	ItemInstance* cur = inv->getSelected();
	if (cur && cur->id == itemId && cur->getAuxValue() == itemAux)
		return;

	// First look in the player's actual hotbar links so we just move `selected`
	// instead of mutating linkedSlots[0].
	int hotbarFallback = -1;
	for (int h = 0; h < Inventory::MAX_SELECTION_SIZE; ++h) {
		ItemInstance* it = inv->getLinked(h);
		if (it && it->id == itemId) {
			if (it->getAuxValue() == itemAux) {
				inv->selectSlot(h);
				return;
			}
			if (hotbarFallback < 0) hotbarFallback = h;
		}
	}
	if (hotbarFallback >= 0) {
		inv->selectSlot(hotbarFallback);
		return;
	}

	// Item exists in backpack but isn't linked yet: link into an empty hotbar slot if possible.
	int found = -1;
	for (int i = Inventory::MAX_SELECTION_SIZE; i < inv->getContainerSize(); ++i) {
		ItemInstance* it = inv->getItem(i);
		if (it && it->id == itemId) {
			if (it->getAuxValue() == itemAux) { found = i; break; }
			if (found < 0) found = i;
		}
	}
	if (found >= 0) {
		int targetHotbar = inv->selected;
		for (int h = 0; h < Inventory::MAX_SELECTION_SIZE; ++h) {
			if (!inv->getLinked(h)) { targetHotbar = h; break; }
		}
		inv->linkSlot(targetHotbar, found, false);
		inv->selectSlot(targetHotbar);
	}
}

void ServerSideNetworkHandler::handle(const RakNet::RakNetGUID& source, PlayerEquipmentPacket* packet)
{
	if (!level) return;

	Player* player = getPlayer(source);
	if (!player) return;
	if (rakPeer->GetMyGUID() == player->owner) return;

	if (player->isUsingItem()) {
		ItemInstance* usingIt = player->getUseItem();
		if (!usingIt || usingIt->id != packet->itemId) {
			player->stopUsingItem();
		}
	}
	packet->entityId = player->entityId;
	const bool isCreative = minecraft->isCreativeMode();
	if (packet->itemId != 0 && !isAllowedItemForModeServer(packet->itemId, isCreative, level)) {
		LOGW("[ANTICHEAT] PlayerEquipment blocked item=%d by %s\n", (int)packet->itemId, player->name.c_str());
		if (isCreative) {
			player->inventory->clearSlot(Inventory::MAX_SELECTION_SIZE);
		}
		return;
	}

	if (!isCreative) {
		// Select the matching hotbar slot without clobbering linkedSlots[0].
		selectHeldItemOnServer(player, packet->itemId, packet->itemAuxValue);
		ItemInstance* held = player->inventory->getSelected();
		LOGI("[EQUIP] %s req=%d(aux=%d) -> slot=%d held=%d(aux=%d)\n",
			player->name.c_str(), (int)packet->itemId, (int)packet->itemAuxValue,
			player->inventory->selected, held ? held->id : 0, held ? held->getAuxValue() : 0);
		redistributePacket(packet, source);
		return;
	}
	// Creative mode: fake held item in slot 9 (creative inventory is never saved)
	int slot = Inventory::MAX_SELECTION_SIZE;
	if (slot >= 0) {
		if (packet->itemId == 0) {
			player->inventory->clearSlot(slot);
		} else {
			ItemInstance newItem(packet->itemId, 128, packet->itemAuxValue);
			player->inventory->replaceSlot(slot, &newItem);
		}
		player->inventory->moveToSelectedSlot(slot, true);
		redistributePacket(packet, source);
	}
}

void ServerSideNetworkHandler::handle(const RakNet::RakNetGUID& source, PlayerArmorEquipmentPacket* packet) {
    if (!level) return;

    Player* player = getPlayer(source);
    if (!player) return;
    if (rakPeer->GetMyGUID() == player->owner) return;

    packet->entityId = player->entityId;
    const bool isCreative = minecraft->isCreativeMode();
    signed char* slots[4] = { &packet->head, &packet->torso, &packet->legs, &packet->feet };
    for (int i = 0; i < 4; ++i) {
        if (*slots[i] >= 0) {
            int id = (int)(*slots[i]) + 256;
            ItemInstance tmp(id, 1, 0);
            if (!isAllowedItemForModeServer(id, isCreative, level)
                || !ItemInstance::isArmorItem(&tmp)
                || ((ArmorItem*)Item::items[id])->slot != i) {
                LOGW("[ANTICHEAT] PlayerArmorEquipment blocked id=%d slot=%d by %s\n", id, i, player->name.c_str());
                *slots[i] = -1;
            }
        }
    }

    packet->fillIn(player);
    redistributePacket(packet, source);
}

void ServerSideNetworkHandler::handle(const RakNet::RakNetGUID& source, InteractPacket* packet) {
	if (!level) return;

	Entity* src = level->getEntity(packet->sourceId);
	Entity* entity = level->getEntity(packet->targetId);
	if (src && entity && src->isPlayer())
	{
		Player* player = (Player*) src;
		if (!(player->owner == source)) {
			LOGW("[ANTICHEAT] Interact spoofed src=%d by guid=%s\n", packet->sourceId, source.ToString());
			return;
		}
		if (src == entity) return;
		const float maxReach = minecraft->isCreativeMode() ? 14.5f : 7.5f;
		if (!isWithinReachServer(player, entity->x, entity->y, entity->z, maxReach)) {
			LOGW("[ANTICHEAT] Interact out of reach target=%d by %s\n", packet->targetId, player->name.c_str());
			return;
		}
		if (InteractPacket::Attack == packet->action) {
			player->swing();
			minecraft->gameMode->attack(player, entity);
		}
		else if (InteractPacket::Interact == packet->action) {
			ItemInstance* heldBefore = (!minecraft->isCreativeMode() && player->inventory) ? player->inventory->getSelected() : NULL;
			bool mayMilkCow = (heldBefore && Item::bucket_empty && heldBefore->id == Item::bucket_empty->id && entity->getEntityTypeId() == MobTypes::Cow);
			player->swing();
			minecraft->gameMode->interact(player, entity);
			if (mayMilkCow) {
				SendInventoryPacket invSync(player, false);
				RakNet::BitStream bs;
				invSync.write(&bs);
				rakPeer->Send(&bs, HIGH_PRIORITY, RELIABLE_ORDERED, 0, player->owner, false);
			}
		}
		else {
			return;
		}

		redistributePacket(packet, source);
	}
}

void ServerSideNetworkHandler::handle(const RakNet::RakNetGUID& source, AnimatePacket* packet)
{
	if (!level)
        return;

    // Own player -> invalid
    if (minecraft->player && minecraft->player->entityId == packet->entityId) {
        return;
    }

	Entity* entity = level->getEntity(packet->entityId);
	if (!entity || !entity->isPlayer())
        return;

    Player* player = (Player*) entity;
    if (!(player->owner == source)) {
        LOGW("[ANTICHEAT] Animate spoofed entity=%d by guid=%s\n", packet->entityId, source.ToString());
        return;
    }

	switch (packet->action) {
	case AnimatePacket::Swing:
		player->swing();
		break;
	default:
		LOGW("Unknown Animate action: %d\n", packet->action);
		return;
	}
	redistributePacket(packet, source);
}

void ServerSideNetworkHandler::handle(const RakNet::RakNetGUID& source, UseItemPacket* packet)
{
	if (!level) return;

	Entity* entity = level->getEntity(packet->entityId);
	if (entity && entity->isPlayer()) {
		Player* player = (Player*) entity;
		if (!(player->owner == source)) {
			LOGW("[ANTICHEAT] UseItem spoofed entity=%d by guid=%s\n", packet->entityId, source.ToString());
			return;
		}
		const bool isCreative = minecraft->isCreativeMode();
		if (packet->face == 255) {
			if (player != minecraft->player && player->containerMenu)
				static_cast<ServerPlayer*>(player)->closeContainer();
			if (packet->item.isNull()) return;
			if (!sanitizePacketItemServer(packet->item, isCreative, level)) {
				LOGW("[ANTICHEAT] UseItem(air) blocked item by %s\n", player->name.c_str());
				return;
			}
			// Special case: x,y,z means direction-of-action
			player->aimDirection.set(packet->x / 32768.0f, packet->y / 32768.0f, packet->z / 32768.0f);
			int useId = packet->item.id;
			bool isBucketAir = (Item::bucket_empty && useId == Item::bucket_empty->id)
				|| (Item::milk && useId == Item::milk->id);
			if (isBucketAir && !isCreative) {
				selectHeldItemOnServer(player, packet->item.id, packet->item.getAuxValue());
				ItemInstance* held = player->inventory ? player->inventory->getSelected() : NULL;
				if (!held || held->id != packet->item.id || held->count <= 0) {
					LOGW("[ANTICHEAT] UseItem(air) bucket mismatch item=%d by %s\n", useId, player->name.c_str());
					SendInventoryPacket invSync(player, false);
					RakNet::BitStream bs;
					invSync.write(&bs);
					rakPeer->Send(&bs, HIGH_PRIORITY, RELIABLE_ORDERED, 0, player->owner, false);
					return;
				}
			}
			if (Item::bucket_empty && useId == Item::bucket_empty->id) {
				player->finishLerp();
			}
			minecraft->gameMode->useItem(player, level, &packet->item);
			if (Item::bucket_empty && useId == Item::bucket_empty->id && !isCreative) {
				SendInventoryPacket invSync(player, false);
				RakNet::BitStream bs;
				invSync.write(&bs);
				rakPeer->Send(&bs, HIGH_PRIORITY, RELIABLE_ORDERED, 0, player->owner, false);
			}
		}
		else {
			int x = packet->x, y = packet->y, z = packet->z;
			if (!isValidBlockCoordServer(x, y, z) || packet->face < 0 || packet->face > 5) return;

			const float maxReach = isCreative ? 14.5f : 7.5f;
			if (!isWithinReachServer(player, x + 0.5f, y + 0.5f, z + 0.5f, maxReach)) {
				LOGW("[ANTICHEAT] UseItem out of reach (%d,%d,%d) by %s\n", x, y, z, player->name.c_str());
				sendAdjacentTileSyncServer(level, x, y, z, packet->face);
				return;
			}

			Tile* t = Tile::tiles[level->getTile(x, y, z)];
			if (t == Tile::invisible_bedrock) return;

			if (!packet->item.isNull()) {
				int origId = packet->item.id;
				if (!sanitizePacketItemServer(packet->item, isCreative, level)) {
					LOGW("[ANTICHEAT] UseItem blocked item=%d at (%d,%d,%d) by %s\n", origId, x, y, z, player->name.c_str());
					sendAdjacentTileSyncServer(level, x, y, z, packet->face);
					return;
				}
			}
			if (player != minecraft->player && player->containerMenu) {
				TileEntity* clickedTe = level->getTileEntity(x, y, z);
				if (!clickedTe || !player->containerMenu->tileEntityDestroyedIsInvalid(clickedTe->runningId))
					static_cast<ServerPlayer*>(player)->closeContainer();
			}
			if (t && t->use(level, x, y, z, player)) return;
			if (packet->item.isNull()) return;

			int useOnId = packet->item.id;
			bool isFilledBucket = (Item::bucket_water && useOnId == Item::bucket_water->id)
				|| (Item::bucket_lava && useOnId == Item::bucket_lava->id);
			if (isFilledBucket && !isCreative) {
				selectHeldItemOnServer(player, packet->item.id, packet->item.getAuxValue());
				ItemInstance* held = player->inventory ? player->inventory->getSelected() : NULL;
				if (!held || held->id != packet->item.id || held->count <= 0) {
					LOGW("[ANTICHEAT] UseItem bucket mismatch item=%d by %s\n", useOnId, player->name.c_str());
					sendAdjacentTileSyncServer(level, x, y, z, packet->face);
					SendInventoryPacket invSync(player, false);
					RakNet::BitStream bs;
					invSync.write(&bs);
					rakPeer->Send(&bs, HIGH_PRIORITY, RELIABLE_ORDERED, 0, player->owner, false);
					return;
				}
			}
			bool usedOk = minecraft->gameMode->useItemOn(player, level, &packet->item, packet->x, packet->y, packet->z, packet->face,
				Vec3(packet->clickX + packet->x, packet->clickY + packet->y, packet->clickZ + packet->z));
			if (!usedOk) {
				sendAdjacentTileSyncServer(level, x, y, z, packet->face);
			}
			if (isFilledBucket && !isCreative) {
				SendInventoryPacket invSync(player, false);
				RakNet::BitStream bs;
				invSync.write(&bs);
				rakPeer->Send(&bs, HIGH_PRIORITY, RELIABLE_ORDERED, 0, player->owner, false);
			}
		}
	}
}

void ServerSideNetworkHandler::handle(const RakNet::RakNetGUID& source, EntityEventPacket* packet) {
	if (!level) return;

	Entity* e = level->getEntity(packet->entityId);
	if (!e || !e->isPlayer()) return;
	Player* p = (Player*)e;
	if (!(p->owner == source)) {
		LOGW("[ANTICHEAT] EntityEvent spoofed entity=%d event=%d by guid=%s\n", packet->entityId, (int)packet->eventId, source.ToString());
		return;
	}
	if (packet->eventId != EntityEvent::USE_ITEM_COMPLETE) {
		LOGW("[ANTICHEAT] EntityEvent blocked event=%d by %s\n", (int)packet->eventId, p->name.c_str());
		return;
	}
	if (!p->isUsingItem()) return;
	bool wasMilk = (!minecraft->isCreativeMode() && p->getUseItem() && Item::milk && p->getUseItem()->id == Item::milk->id);
	p->handleEntityEvent(packet->eventId);
	if (wasMilk) {
		SendInventoryPacket invSync(p, false);
		RakNet::BitStream bs;
		invSync.write(&bs);
		rakPeer->Send(&bs, HIGH_PRIORITY, RELIABLE_ORDERED, 0, p->owner, false);
	}
}

void ServerSideNetworkHandler::handle(const RakNet::RakNetGUID& source, PlayerActionPacket* packet)
{
	if (!level) return;
	Entity* entity = level->getEntity(packet->entityId);
	if (entity && entity->isPlayer()) {
		Player* player = (Player*) entity;
		if (!(player->owner == source)) {
			LOGW("[ANTICHEAT] PlayerAction spoofed entity=%d by guid=%s\n", packet->entityId, source.ToString());
			return;
		}
		if(packet->action == PlayerActionPacket::RELEASE_USE_ITEM) {
			minecraft->gameMode->releaseUsingItem(player);
			return;
		}
		else if(packet->action == PlayerActionPacket::STOP_SLEEPING) {
			player->stopSleepInBed(true, true, true);
		}
	}
}

void ServerSideNetworkHandler::handle( const RakNet::RakNetGUID& source, RespawnPacket* packet )
{
	if (!level) return;

	Player* p = findPlayer(level, &source);
	if (!p || packet->entityId != p->entityId) {
		LOGW("[ANTICHEAT] Respawn spoofed entity=%d by guid=%s\n", packet->entityId, source.ToString());
		return;
	}
	if (p->isAlive() && p->health > 0) {
		LOGW("[ANTICHEAT] Respawn rejected while alive (%s, hp=%d)\n", p->name.c_str(), p->health);
		return;
	}
	if (!isFiniteCoordServer(packet->x) || !isFiniteCoordServer(packet->y) || !isFiniteCoordServer(packet->z)
		|| packet->x < 0.0f || packet->x > (float)LEVEL_WIDTH
		|| packet->z < 0.0f || packet->z > (float)LEVEL_DEPTH
		|| packet->y < 0.0f || packet->y > (float)LEVEL_HEIGHT + 16.0f) {
		Pos sp = p->hasRespawnPosition() ? p->getRespawnPosition() : level->getSharedSpawnPos();
		packet->x = (float)sp.x + 0.5f;
		packet->y = (float)sp.y + 1.0f;
		packet->z = (float)sp.z + 0.5f;
	}

	NetEventCallback::handle(level, source, packet );
	redistributePacket(packet, source);
}

void ServerSideNetworkHandler::handle( const RakNet::RakNetGUID& source, SendInventoryPacket* packet )
{
	if (!level) return;
	if (minecraft->isCreativeMode()) return;

	Entity* entity = level->getEntity(packet->entityId);
	if (entity && entity->isPlayer()) {
		Player* p = (Player*)entity;
		// Only the connection a player belongs to may say what they carry.
		if (!(p->owner == source)) return;

		const int maxInvItems = p->inventory->getContainerSize() - Inventory::MAX_SELECTION_SIZE;
		int numItems = (int)packet->numItems;
		if (numItems < 0) numItems = 0;
		if (numItems > (int)packet->items.size()) numItems = (int)packet->items.size();
		if (maxInvItems > 0 && numItems > maxInvItems) numItems = maxInvItems;

		bool strippedAny = false;
		for (int i = 0; i < numItems; ++i) {
			ItemInstance& it = packet->items[i];
			if (it.isNull()) continue;
			int origId = it.id;
			int origCount = it.count;
			if (!sanitizePacketItemServer(it, false, level)) {
				LOGW("[ANTICHEAT] SendInventory stripped forbidden item=%d from %s\n", origId, p->name.c_str());
				strippedAny = true;
			} else if (it.count != origCount) {
				LOGW("[ANTICHEAT] SendInventory clamped item=%d count %d->%d for %s\n", origId, origCount, it.count, p->name.c_str());
				strippedAny = true;
			}
		}

		ItemInstance* prevHeld = p->inventory->getSelected();
		int prevHeldId = prevHeld ? prevHeld->id : 0;
		int prevHeldAux = prevHeld ? prevHeld->getAuxValue() : 0;

		p->inventory->replace(packet->items, numItems);

		// Armor rode along in this packet from the start; validate each slot.
		for (int i = 0; i < SendInventoryPacket::NumArmorItems; ++i) {
			if (packet->numItems + i >= (int)packet->items.size()) break;
			ItemInstance& item = packet->items[packet->numItems + i];
			if (!item.isNull()) {
				int origId = item.id;
				if (!sanitizePacketItemServer(item, false, level)
					|| !ItemInstance::isArmorItem(&item)
					|| ((ArmorItem*)Item::items[item.id])->slot != i) {
					LOGW("[ANTICHEAT] SendInventory stripped invalid armor id=%d slot=%d from %s\n", origId, i, p->name.c_str());
					item.setNull();
					strippedAny = true;
				}
			}
			p->setArmor(i, item.isNull()? NULL : &item);
		}

		// Copy the client's exact hotbar links 1-to-1 so slot indices match
		// selectedSlot (no compression shift).
		if ((packet->extra & SendInventoryPacket::ExtraLinks) != 0) {
			const int maxSlot = p->inventory->getContainerSize();
			for (int i = 0; i < SendInventoryPacket::NumLinks; ++i) {
				int invSlot = (int)packet->links[i];
				if (invSlot >= Inventory::MAX_SELECTION_SIZE && invSlot < maxSlot)
					p->inventory->linkedSlots[i].inventorySlot = invSlot;
				else
					p->inventory->linkedSlots[i].inventorySlot = -1;
			}
		}

		if ((packet->extra & SendInventoryPacket::ExtraSelected) != 0) {
			if (packet->selectedSlot < Inventory::MAX_SELECTION_SIZE)
				p->inventory->selectSlot(packet->selectedSlot);
		} else {
			// Older clients without ExtraSelected: re-select the previously
			// equipped item instead of silently falling back to slot 0.
			selectHeldItemOnServer(p, prevHeldId, prevHeldAux);
		}

		ItemInstance* nowHeld = p->inventory->getSelected();
		LOGI("[INV] %s items=%d extra=%d sel=%d held=%d(aux=%d)\n",
			p->name.c_str(), numItems, (int)packet->extra,
			p->inventory->selected, nowHeld ? nowHeld->id : 0, nowHeld ? nowHeld->getAuxValue() : 0);

		if (strippedAny && (packet->extra & SendInventoryPacket::ExtraDrop) == 0) {
			SendInventoryPacket syncBack(p, false);
			RakNet::BitStream bs;
			syncBack.write(&bs);
			rakPeer->Send(&bs, HIGH_PRIORITY, RELIABLE_ORDERED, 0, source, false);
		}

		if ((packet->extra & SendInventoryPacket::ExtraDrop) != 0) {
			p->inventory->dropAll(false);
            //@todo @armor : Drop armor
		}
	}
}

void ServerSideNetworkHandler::handle( const RakNet::RakNetGUID& source, DropItemPacket* packet )
{
	if (!level) return;
	if (minecraft->isCreativeMode()) return;

	Entity* entity = level->getEntity(packet->entityId);
	if (entity && entity->isPlayer()) {
		Player* p = (Player*)entity;
		if (!(p->owner == source)) {
			LOGW("[ANTICHEAT] DropItem spoofed entity=%d by guid=%s\n", packet->entityId, source.ToString());
			return;
		}
		ItemInstance dropItem = packet->item;
		if (dropItem.isNull() || dropItem.count <= 0) return;
		int origId = dropItem.id;
		if (!sanitizePacketItemServer(dropItem, false, level) || dropItem.isNull()) {
			LOGW("[ANTICHEAT] DropItem blocked item=%d by %s\n", origId, p->name.c_str());
			return;
		}
		// Per-player drop rate limit + global ItemEntity cap to prevent entity blowups
		double now = getTimeS();
		DropRateWindowServer& win = s_dropRateWindows[source];
		if (now - win.windowStart >= 1.0) {
			win.windowStart = now;
			win.count = 0;
		}
		if (++win.count > 20) {
			LOGW("[ANTICHEAT] DropItem rate-limited (%d/s) by %s\n", win.count, p->name.c_str());
			return;
		}
		if (level->entities.size() > 600) {
			int itemCount = 0;
			for (unsigned int ei = 0; ei < level->entities.size(); ++ei) {
				Entity* e = level->entities[ei];
				if (e && !e->removed && e->isItemEntity()) ++itemCount;
			}
			if (itemCount >= 600) {
				LOGW("[ANTICHEAT] DropItem cap reached (%d items in level) by %s\n", itemCount, p->name.c_str());
				return;
			}
		}
		// Allow drop if player carries it (inventory/armor), has a container open (furnace overflow),
		// or has a completely full inventory (crafting/pickup overflow).
		if (!playerCarriesItemServer(p, dropItem.id)
			&& p->containerMenu == NULL
			&& p->inventory->getNumEmptySlots() > 0) {
			LOGW("[ANTICHEAT] DropItem rejected unowned item=%d count=%d by %s\n", dropItem.id, dropItem.count, p->name.c_str());
			return;
		}
		p->drop(new ItemInstance(dropItem), packet->dropType != 0);
	}
}

void ServerSideNetworkHandler::handle(const RakNet::RakNetGUID& source, ContainerClosePacket* packet) {
	if (!level) return;

	Player* p = findPlayer(level, &source);
	if (!p) return;

	if (p != minecraft->player && p->containerMenu) {
		if (p->containerMenu->containerId == packet->containerId || packet->containerId == (unsigned char)-1) {
			static_cast<ServerPlayer*>(p)->doCloseContainer();
		} else {
			LOGW("ContainerClose id mismatch for %s: server=%d packet=%d\n", p->name.c_str(), (int)p->containerMenu->containerId, (int)packet->containerId);
		}
	}
}

void ServerSideNetworkHandler::handle(const RakNet::RakNetGUID& source, ContainerSetSlotPacket* packet) {
	if (!level) return;

	Player* p = findPlayer(level, &source);
	if (!p) return;

	if (p->containerMenu == NULL) {
		LOGW("User has no container!\n");
		return;
	}
	if (p->containerMenu->containerId != packet->containerId)
	{
		LOGW("Wrong container id: %d vs %d\n", p->containerMenu->containerId, packet->containerId);
		return;
	}

	const int numSlots = (int)p->containerMenu->getItems().size();
	if (packet->slot < 0 || packet->slot >= numSlots) {
		LOGW("[ANTICHEAT] ContainerSetSlot out-of-bounds slot=%d (max=%d) by %s\n", packet->slot, numSlots, p->name.c_str());
		return;
	}

	ItemInstance item = packet->item;
	const bool isCreative = minecraft->isCreativeMode();
	if (!item.isNull()) {
		int origId = item.id;
		if (!sanitizePacketItemServer(item, isCreative, level)) {
			LOGW("[ANTICHEAT] ContainerSetSlot blocked item=%d slot=%d by %s\n", origId, packet->slot, p->name.c_str());
			return;
		}
	}

	if (ContainerType::FURNACE == p->containerMenu->containerType
		|| ContainerType::CONTAINER == p->containerMenu->containerType) {
		p->containerMenu->setSlot(packet->slot, &item);
		// Sync lastSlots for this sender so broadcastChanges() does not echo stale
		// intermediate counts back over rapid client clicks and refill emptied slots.
		BaseContainerMenu::ItemList cur = p->containerMenu->getItems();
		if (packet->slot >= 0 && packet->slot < (int)cur.size()) {
			if (p->containerMenu->lastSlots.size() != cur.size())
				p->containerMenu->lastSlots = cur;
			else
				p->containerMenu->lastSlots[packet->slot] = cur[packet->slot];
		}
	}
}

void ServerSideNetworkHandler::handle( const RakNet::RakNetGUID& source, SetHealthPacket* packet )
{
	if (!level) return;

	for (unsigned int i = 0; i < level->players.size(); ++i) {
		Player* p = level->players[i];
		if (p->owner == source) {
			if (packet->health <= -32) {
				int diff = packet->health - SetHealthPacket::HEALTH_MODIFY_OFFSET;
				if (diff > 0) {
					if (diff > 100) diff = 100;
					p->fallDistance = (float)(diff + 3);
					p->hurt(NULL, diff);
				}
				else if (diff < 0) {
					LOGW("[ANTICHEAT] SetHealth client heal diff=%d rejected for %s\n", diff, p->name.c_str());
				}
			}
			break;
		}
	}
}

void ServerSideNetworkHandler::handle( const RakNet::RakNetGUID& source, SignUpdatePacket* packet ) {
	if (!level)
		return;

	Player* player = getPlayer(source);
	if (!player) return;

	if (!isValidBlockCoordServer(packet->x, packet->y, packet->z)) return;
	const float maxReach = minecraft->isCreativeMode() ? 16.0f : 10.0f;
	if (!isWithinReachServer(player, packet->x + 0.5f, packet->y + 0.5f, packet->z + 0.5f, maxReach)) {
		LOGW("[ANTICHEAT] SignUpdate out of reach (%d,%d,%d) by %s\n", packet->x, packet->y, packet->z, player->name.c_str());
		return;
	}

	TileEntity* te = level->getTileEntity(packet->x, packet->y, packet->z);
	if (TileEntity::isType(te, TileEntityType::Sign)) {
		SignTileEntity* ste = (SignTileEntity*) te;
		if (ste->isEditable()) {
			for (int i = 0; i < SignTileEntity::NUM_LINES; i++) {
				if (packet->lines[i].length() > SignTileEntity::MAX_LINE_LENGTH)
					packet->lines[i].resize(SignTileEntity::MAX_LINE_LENGTH);
				ste->messages[i] = packet->lines[i];
			}
			ste->setEditable(false);
			redistributePacket(packet, source);
		}
	}
}

void ServerSideNetworkHandler::allowIncomingConnections( bool doAllow )
{
	if (doAllow) {
		raknetInstance->announceServer(minecraft->options.username);
	} else {
		raknetInstance->announceServer("");
	}
	_allowIncoming = doAllow;
}

Player* ServerSideNetworkHandler::popPendingPlayer( const RakNet::RakNetGUID& source )
{
	if (!level) {
		LOGE("Could not add player since Level is NULL!\n");
		return NULL;
	}

	for (unsigned int i = 0; i < _pendingPlayers.size(); ++i) {
		Player* p = _pendingPlayers[i];
		if (p->owner == source) {
			_pendingPlayers.erase(_pendingPlayers.begin() + i);
			return p;
		}
	}
	return NULL;
}

void ServerSideNetworkHandler::levelEvent( Player* source, int type, int x, int y, int z, int data )
{
	LevelEventPacket packet(type, x, y, z, data);
	redistributePacket(&packet, source? source->owner : rakPeer->GetMyGUID());
}

void ServerSideNetworkHandler::tileEvent( int x, int y, int z, int b0, int b1 )
{
	TileEventPacket packet(x, y, z, b0, b1);
	raknetInstance->send(packet);
}

Player* ServerSideNetworkHandler::getPlayer( const RakNet::RakNetGUID& source ) {
    for (unsigned int i = 0; i < level->players.size(); ++i)
        if (source == level->players[i]->owner) return level->players[i];
    return NULL;
}
