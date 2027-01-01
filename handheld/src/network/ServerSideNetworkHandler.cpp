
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

#define TIMES(x) for(int itc ## __LINE__ = 0; itc ## __LINE__ < x; ++ itc ## __LINE__)

ServerSideNetworkHandler::ServerSideNetworkHandler(Minecraft* minecraft, IRakNetInstance* raknetInstance)
:	minecraft(minecraft),
	raknetInstance(raknetInstance),
	level(NULL),
	_chatHistoryLoaded(false),
	_moderationMtime(-1),
	_moderationSize(-1)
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
	rakPeer->Send(&bitStream, packet->priority, packet->reliability, 0, fromPlayer, true);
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
	pollModerationFile(true);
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
	if (!force && mtime == _moderationMtime && sz == _moderationSize) return;
	_moderationMtime = mtime;
	_moderationSize = sz;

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
	kickBannedPlayers();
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
				h = "Commands: /tp /spawn /top /time /day /night /pos /list /kick /ban /unban /mod /unmod /say";
			else if (isMod)
				h = "Commands: /tp /spawn /top /time /day /night /pos /list /kick /ban /unban /say";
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
		if ((isOwner || isMod) && equalsIgnoreCaseServer(verb, "say") && !rest.empty()) {
			displayGameMessage((isOwner ? "[Server] " : "[Mod] ") + rest);
			return;
		}
		if ((isOwner || isMod) && equalsIgnoreCaseServer(verb, "kick") && !rest.empty()) {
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
		if (isOwner && (equalsIgnoreCaseServer(verb, "mod") || equalsIgnoreCaseServer(verb, "unmod")) && !rest.empty()) {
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
		if ((isOwner || isMod) && equalsIgnoreCaseServer(verb, "ban") && !rest.empty()) {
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
		if ((isOwner || isMod) && equalsIgnoreCaseServer(verb, "unban") && !rest.empty()) {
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

void ServerSideNetworkHandler::onDisconnect(const RakNet::RakNetGUID& guid)
{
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

void ServerSideNetworkHandler::handle(const RakNet::RakNetGUID& source, MovePlayerPacket* packet)
{
	if (!level) return;

	//LOGI("MovePlayerPacket\n");
	if (Entity* entity = level->getEntity(packet->entityId))
	{
		entity->xd = entity->yd = entity->zd = 0;
		entity->lerpTo(packet->x, packet->y, packet->z, packet->yRot, packet->xRot, 3);

		// broadcast this packet to other clients
		redistributePacket(packet, source);
	}
}

void ServerSideNetworkHandler::handle(const RakNet::RakNetGUID& source, RemoveBlockPacket* packet){
	if (!level) return;

	Player* player = getPlayer(source);
	if (!player) return;

	player->swing();

	int x = packet->x, y = packet->y, z = packet->z;

	// code copied from GameMode.cpp
	int oldId = level->getTile(x, y, z);
	int data = level->getData(x, y, z);
	Tile* oldTile = Tile::tiles[oldId];
	bool changed = level->setTile(x, y, z, 0);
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
	if (!minecraft->isCreativeMode()) {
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
		bool blockedHazard = !level->adventureSettings.allowCreativeHazards
			&& (packet->itemId == Item::flintAndSteel->id
				|| packet->itemId == Tile::water->id
				|| packet->itemId == Tile::calmWater->id
				|| packet->itemId == Tile::lava->id
				|| packet->itemId == Tile::calmLava->id);
		if (packet->itemId == 0 || blockedHazard) {
			player->inventory->clearSlot(slot);
			if (blockedHazard) return;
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
		if (InteractPacket::Attack == packet->action) {
			player->swing();
			minecraft->gameMode->attack(player, entity);
		}
		if (InteractPacket::Interact == packet->action) {
			player->swing();
			minecraft->gameMode->interact(player, entity);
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

	switch (packet->action) {
	case AnimatePacket::Swing:
		player->swing();
		break;
	default:
		LOGW("Unknown Animate action: %d\n", packet->action);
		break;
	}
	redistributePacket(packet, source);
}

void ServerSideNetworkHandler::handle(const RakNet::RakNetGUID& source, UseItemPacket* packet)
{
	if (!level) return;

	LOGI("UseItemPacket\n");
	Entity* entity = level->getEntity(packet->entityId);
	if (entity && entity->isPlayer()) {
		Player* player = (Player*) entity;
		if (packet->face == 255) {
			if (packet->item.isNull()) return;
			// Special case: x,y,z means direction-of-action
			player->aimDirection.set(packet->x / 32768.0f, packet->y / 32768.0f, packet->z / 32768.0f);
			minecraft->gameMode->useItem(player, level, &packet->item);
		}
		else {
			int x = packet->x, y = packet->y, z = packet->z;
			Tile* t = Tile::tiles[level->getTile(x, y, z)];

			if (t == Tile::invisible_bedrock) return;
			if (minecraft->isCreativeMode() && !level->adventureSettings.allowCreativeHazards) {
				int pid = packet->item.id;
				if (pid == Item::flintAndSteel->id
					|| pid == Tile::water->id || pid == Tile::calmWater->id
					|| pid == Tile::lava->id || pid == Tile::calmLava->id) {
					level->sendTileUpdated(x, y, z);
					int ax = x, ay = y, az = z;
					switch (packet->face) {
						case Facing::DOWN:  ay--; break;
						case Facing::UP:    ay++; break;
						case Facing::NORTH: az--; break;
						case Facing::SOUTH: az++; break;
						case Facing::WEST:  ax--; break;
						case Facing::EAST:  ax++; break;
					}
					level->sendTileUpdated(ax, ay, az);
					return;
				}
			}
			if (t && t->use(level, x, y, z, player)) return;
			if (packet->item.isNull()) return;

			minecraft->gameMode->useItemOn(player, level, &packet->item, packet->x, packet->y, packet->z, packet->face,
				Vec3(packet->clickX + packet->x, packet->clickY + packet->y, packet->clickZ + packet->z));
		}
		
		//LOGW("Use Item not working! Out of synch?\n");

		// Don't have to redistribute (ugg.. this will mess up), cause tileUpdated is sent
		//redistributePacket(packet, source);
	}
}

void ServerSideNetworkHandler::handle(const RakNet::RakNetGUID& source, EntityEventPacket* packet) {
	if (!level) return;

	if (Entity* e = level->getEntity(packet->entityId))
		e->handleEntityEvent(packet->eventId);
}

void ServerSideNetworkHandler::handle(const RakNet::RakNetGUID& source, PlayerActionPacket* packet)
{
	if (!level) return;
	LOGI("PlayerActionPacket\n");
	Entity* entity = level->getEntity(packet->entityId);
	if (entity && entity->isPlayer()) {
		Player* player = (Player*) entity;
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

	NetEventCallback::handle(level, source, packet );
	redistributePacket(packet, source);
}

void ServerSideNetworkHandler::handle( const RakNet::RakNetGUID& source, SendInventoryPacket* packet )
{
	if (!level) return;

	Entity* entity = level->getEntity(packet->entityId);
	if (entity && entity->isPlayer()) {
		Player* p = (Player*)entity;
		// Only the connection a player belongs to may say what they carry.
		// The entity id in the packet is whatever the sender wrote there, and
		// this is now the ordinary way inventories change on the server rather
		// than a death-only message, so it has to stop being a way to rewrite
		// somebody else's.
		if (!(p->owner == source)) return;

		ItemInstance* prevHeld = p->inventory->getSelected();
		int prevHeldId = prevHeld ? prevHeld->id : 0;
		int prevHeldAux = prevHeld ? prevHeld->getAuxValue() : 0;

		p->inventory->replace(packet->items, packet->numItems);

		// Armor rode along in this packet from the start; only the drop-out
		// path ever looked at it. Keep it, so the save file knows.
		for (int i = 0; i < SendInventoryPacket::NumArmorItems; ++i) {
			if (packet->numItems + i >= (int)packet->items.size()) break;
			ItemInstance& item = packet->items[packet->numItems + i];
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
			p->name.c_str(), (int)packet->numItems, (int)packet->extra,
			p->inventory->selected, nowHeld ? nowHeld->id : 0, nowHeld ? nowHeld->getAuxValue() : 0);

		if ((packet->extra & SendInventoryPacket::ExtraDrop) != 0) {
			p->inventory->dropAll(false);
            //@todo @armor : Drop armor
		}
	}
}

void ServerSideNetworkHandler::handle( const RakNet::RakNetGUID& source, DropItemPacket* packet )
{
	if (!level) return;

	Entity* entity = level->getEntity(packet->entityId);
	if (entity && entity->isPlayer()) {
		Player* p = (Player*)entity;
		p->drop(new ItemInstance(packet->item), packet->dropType != 0);
	}
}

void ServerSideNetworkHandler::handle(const RakNet::RakNetGUID& source, ContainerClosePacket* packet) {
	if (!level) return;

	Player* p = findPlayer(level, &source);
	if (!p) return;

	if (p != minecraft->player)
		static_cast<ServerPlayer*>(p)->doCloseContainer();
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
	
	if (ContainerType::FURNACE == p->containerMenu->containerType) {
		//LOGI("Server:Setting slot %d: %s\n", packet->slot, packet->item.toString().c_str());
		p->containerMenu->setSlot(packet->slot, &packet->item);
		//p->containerMenu->setSlot(packet->slot, packet->item.isNull()? NULL : &packet->item);
	}
	if (ContainerType::CONTAINER == p->containerMenu->containerType) {
		//LOGI("Server:Setting slot %d: %s\n", packet->slot, packet->item.toString().c_str());
		p->containerMenu->setSlot(packet->slot, &packet->item);
		//p->containerMenu->setSlot(packet->slot, packet->item.isNull()? NULL : &packet->item);
	}
}

void ServerSideNetworkHandler::handle( const RakNet::RakNetGUID& source, SetHealthPacket* packet )
{
	for (unsigned int i = 0; i < level->players.size(); ++i) {
		Player* p = level->players[i];
		if (p->owner == source) {
			if (packet->health <= -32) {
				int diff = packet->health - SetHealthPacket::HEALTH_MODIFY_OFFSET;
				if (diff > 0) {
					p->fallDistance = (float)(diff + 3);
					p->hurt(NULL, diff);
				}
				else if (diff < 0) p->heal(-diff);
			}
			break;
		}
	}
}

void ServerSideNetworkHandler::handle( const RakNet::RakNetGUID& source, SignUpdatePacket* packet ) {
	redistributePacket(packet, source);
	if (!level)
		return;

	TileEntity* te = level->getTileEntity(packet->x, packet->y, packet->z);
	if (TileEntity::isType(te, TileEntityType::Sign)) {
		SignTileEntity* ste = (SignTileEntity*) te;
		if (ste->isEditable()) {
			for (int i = 0; i < SignTileEntity::NUM_LINES; i++) {
				ste->messages[i] = packet->lines[i];
			}
			//ste->setChanged();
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
