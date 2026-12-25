#ifndef NET_MINECRAFT_NETWORK_PACKET__StartGamePacket_H__
#define NET_MINECRAFT_NETWORK_PACKET__StartGamePacket_H__

#include <stdint.h>
#include "../Packet.h"

class StartGamePacket : public Packet
{
public:
	int32_t levelSeed;
	int levelGeneratorVersion;
	int gameType;

	int entityId;
	float x, y, z;

	// Where they were looking and how hurt they were when they left. Last on
	// the wire, so either end may be a build that does not know about them:
	// an older client ignores the tail, and from an older server the reads
	// fail and these defaults stand. Health 0 or less means "not told".
	float yRot, xRot;
	int health;
	// The time of day, so the first frame is not noon in a world where it is
	// night. Below zero means "not told".
	int32_t time;

	StartGamePacket()
	:	yRot(0),
		xRot(0),
		health(0),
		time(-1)
	{
	}

	StartGamePacket(int32_t seed, int levelGeneratorVersion, int gameType, int entityId, float x, float y, float z, float yRot, float xRot, int health, int32_t time)
	:	levelSeed(seed),
		levelGeneratorVersion(levelGeneratorVersion),
		gameType(gameType),
		entityId(entityId),
		x(x),
		y(y),
		z(z),
		yRot(yRot),
		xRot(xRot),
		health(health),
		time(time)
	{
	}

	void write(RakNet::BitStream* bitStream)
	{
		bitStream->Write((RakNet::MessageID)(ID_USER_PACKET_ENUM + PACKET_STARTGAME));

		bitStream->Write(levelSeed);
		bitStream->Write(levelGeneratorVersion);
		bitStream->Write(gameType);
		bitStream->Write(entityId);
		bitStream->Write(x);
		bitStream->Write(y);
		bitStream->Write(z);
		bitStream->Write(yRot);
		bitStream->Write(xRot);
		bitStream->Write((signed char)health);
		bitStream->Write(time);
	}

	void read(RakNet::BitStream* bitStream)
	{
		bitStream->Read(levelSeed);
		bitStream->Read(levelGeneratorVersion);
		bitStream->Read(gameType);
		bitStream->Read(entityId);
		bitStream->Read(x);
		bitStream->Read(y);
		bitStream->Read(z);

		float ry, rx;
		signed char h;
		if (bitStream->Read(ry) && bitStream->Read(rx) && bitStream->Read(h)) {
			yRot = ry;
			xRot = rx;
			health = h;
		}

		int32_t t;
		if (bitStream->Read(t))
			time = t;
	}

	void handle(const RakNet::RakNetGUID& source, NetEventCallback* callback)
	{
		callback->handle(source, (StartGamePacket*)this);
	}
};

#endif /*NET_MINECRAFT_NETWORK_PACKET__StartGamePacket_H__*/
