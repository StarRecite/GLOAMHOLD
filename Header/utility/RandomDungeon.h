#pragma once

#include <algorithm>
#include <array>
#include <bitset>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numeric>
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace RandomDungeon
{
	inline constexpr int Side = 49;
	inline constexpr float CellSize = 4.0f;
	inline constexpr std::size_t EnemyCount = 5;
	inline constexpr int BossRoomHalfSideCells = 6; // Fixed 13 x 13 cells (52 x 52 world units).
	inline constexpr int MaxGenerationAttempts = 32;

	struct Point
	{
		float x = 0.0f;
		float z = 0.0f;
	};

	constexpr float CellBoundary(int coordinate)
	{
		return (coordinate - Side * 0.5f) * CellSize;
	}

	constexpr Point CellCenter(int x, int z)
	{
		return { CellBoundary(x) + CellSize * 0.5f, CellBoundary(z) + CellSize * 0.5f };
	}

	struct Room
	{
		int minX = 0, minZ = 0;
		int maxX = 0, maxZ = 0;
	};

	constexpr Point RoomCenter(const Room& room)
	{
		return {
			(CellBoundary(room.minX) + CellBoundary(room.maxX + 1)) * 0.5f,
			(CellBoundary(room.minZ) + CellBoundary(room.maxZ + 1)) * 0.5f
		};
	}

	struct Corridor
	{
		std::size_t firstRoom = 0, secondRoom = 0;
		std::vector<Point> waypoints;
		float length = 0.0f;
	};

	enum class SpawnArea { Room, Corridor };

	struct EnemySpawn
	{
		Point position;
		SpawnArea area = SpawnArea::Room;
		std::size_t index = 0;
		std::vector<Point> route;
		std::size_t nextWaypoint = 0;
		float yaw = 0.0f;
	};

	struct Layout
	{
		std::uint32_t seed = 0;
		std::array<bool, Side * Side> floor{};
		std::vector<Room> rooms;
		std::vector<Corridor> corridors;
		Point playerStart;
		float playerYaw = 0.0f;
		std::array<EnemySpawn, EnemyCount> enemies;
		bool hasBossRoom = false;
		std::size_t bossRoom = 0, bossCorridor = 0;
		Point bossStart, bossDoorMin, bossDoorMax;
		float bossYaw = 0.0f;

		bool IsFloor(int x, int z) const
		{
			return x >= 0 && x < Side && z >= 0 && z < Side && floor[z * Side + x];
		}
	};

	// Shared by actor movement and navigation; fading never changes this barrier.
	inline bool BossDoorBlocks(const Layout& layout, Point from, Point to, float radius)
	{
		if (!layout.hasBossRoom) return false;
		float enter = 0, leave = 1;
		const auto axis = [&](float a, float b, float low, float high) {
			low -= radius; high += radius;
			if (std::abs(b - a) < 1e-6f) return a >= low && a <= high;
			float first = (low - a) / (b - a), last = (high - a) / (b - a);
			if (first > last) std::swap(first, last);
			enter = (std::max)(enter, first); leave = (std::min)(leave, last);
			return enter <= leave;
		};
		return axis(from.x, to.x, layout.bossDoorMin.x, layout.bossDoorMax.x) &&
			axis(from.z, to.z, layout.bossDoorMin.z, layout.bossDoorMax.z);
	}

	class Exploration
	{
		std::bitset<Side * Side> m_Visited;

	public:
		void Visit(const Layout& layout, Point position)
		{
			constexpr float start = CellBoundary(0);
			constexpr float end = CellBoundary(Side);
			if (!(position.x >= start && position.x < end && position.z >= start && position.z < end)) return;

			const int x = static_cast<int>((position.x - start) / CellSize);
			const int z = static_cast<int>((position.z - start) / CellSize);
			if (layout.IsFloor(x, z)) m_Visited.set(z * Side + x);
		}

		bool IsVisited(int x, int z) const
		{
			return x >= 0 && x < Side && z >= 0 && z < Side && m_Visited.test(z * Side + x);
		}
	};

	struct Options
	{
		std::uint32_t seed = 0;
		float minEnemyCorridorLength = 22.0f;
		float enemyRadius = 1.0f;
		float playerRadius = 0.72f;
	};

	namespace Detail
	{
		inline constexpr int SectorSide = 3;
		inline constexpr int SectorCount = SectorSide * SectorSide;
		inline constexpr int SectorSpacing = 16;
		inline constexpr int FirstSectorCenter = 8;
		inline constexpr int CorridorHalfWidthCells = 1;
		inline constexpr float WallClearance = 0.75f;
		// Includes the additional body clearance between two patrolling enemies.
		inline constexpr float ActorSeparationMargin = 1.35f;

		inline int Roll(std::mt19937& random, int low, int high)
		{
			return std::uniform_int_distribution<int>(low, high)(random);
		}

		inline int SectorCenter(int sectorCoordinate)
		{
			return FirstSectorCenter + SectorSpacing * sectorCoordinate;
		}

		inline std::array<int, 4> AdjacentSectors(int sector)
		{
			const int x = sector % SectorSide;
			const int z = sector / SectorSide;
			return { x > 0 ? sector - 1 : -1, x + 1 < SectorSide ? sector + 1 : -1,
				z > 0 ? sector - SectorSide : -1, z + 1 < SectorSide ? sector + SectorSide : -1 };
		}

		inline float Distance(Point a, Point b)
		{
			return std::hypot(a.x - b.x, a.z - b.z);
		}

		inline float Facing(Point position, Point target)
		{
			return std::atan2(target.x - position.x, target.z - position.z);
		}

		inline bool AddCorridor(Layout& layout, int firstSector, int secondSector,
			std::size_t firstRoom, std::size_t secondRoom, std::mt19937& random)
		{
			const bool east = secondSector == firstSector + 1;
			const Room& first = layout.rooms[firstRoom];
			const Room& second = layout.rooms[secondRoom];
			const int start = (east ? first.maxX : first.maxZ) + 1;
			const int finish = (east ? second.minX : second.minZ) - 1;
			const int lane = SectorCenter(east ? firstSector / SectorSide : firstSector % SectorSide);
			const int firstDoor = lane + Roll(random, -1, 1);
			// Align the two portals: a passage is one straight rectangle.
			const int secondDoor = firstDoor;
			const int bend = Roll(random, start + CorridorHalfWidthCells, finish - CorridorHalfWidthCells);

			// Each connector stays in the gap between its two rooms. The center
			// strip of each room side remains clear of the perpendicular corridors.
			std::array<bool, Side * Side> cells{};
			const auto carve = [&](int along, int across) {
				const int x = east ? along : across;
				const int z = east ? across : along;
				cells[z * Side + x] = true;
			};
			for (int offset = -CorridorHalfWidthCells; offset <= CorridorHalfWidthCells; ++offset)
			{
				for (int along = start; along <= bend; ++along) carve(along, firstDoor + offset);
				for (int along = bend; along <= finish; ++along) carve(along, secondDoor + offset);
				const int firstCross = (std::min)(firstDoor, secondDoor) - CorridorHalfWidthCells;
				const int lastCross = (std::max)(firstDoor, secondDoor) + CorridorHalfWidthCells;
				for (int across = firstCross; across <= lastCross; ++across)
					carve(bend + offset, across);
			}
			for (std::size_t i = 0; i < cells.size(); ++i)
			{
				if (cells[i] && layout.floor[i]) return false;
				layout.floor[i] = layout.floor[i] || cells[i];
			}

			const auto world = [east](float along, int across) {
				const float cross = CellBoundary(across) + CellSize * 0.5f;
				return east ? Point{ along, cross } : Point{ cross, along };
			};
			Corridor path;
			path.firstRoom = firstRoom;
			path.secondRoom = secondRoom;
			path.waypoints.push_back(world(CellBoundary(start), firstDoor));
			if (firstDoor != secondDoor)
			{
				const float turn = CellBoundary(bend) + CellSize * 0.5f;
				path.waypoints.push_back(world(turn, firstDoor));
				path.waypoints.push_back(world(turn, secondDoor));
			}
			path.waypoints.push_back(world(CellBoundary(finish + 1), secondDoor));
			for (std::size_t i = 1; i < path.waypoints.size(); ++i)
				path.length += Distance(path.waypoints[i - 1], path.waypoints[i]);
			layout.corridors.push_back(std::move(path));
			return true;
		}

		inline bool BuildFloor(Layout& layout, std::mt19937& random)
		{
			std::array<int, SectorCount> roomAt;
			roomAt.fill(-1);
			std::vector<int> sectors{ Roll(random, 0, SectorCount - 1) };
			roomAt[sectors.front()] = 0;
			const int roomCount = Roll(random, 7, SectorCount);
			while (sectors.size() < static_cast<std::size_t>(roomCount))
			{
				std::array<bool, SectorCount> available{};
				for (const int sector : sectors)
					for (const int neighbor : AdjacentSectors(sector))
						if (neighbor >= 0 && roomAt[neighbor] < 0) available[neighbor] = true;

				std::vector<int> frontier;
				for (int sector = 0; sector < SectorCount; ++sector)
					if (available[sector]) frontier.push_back(sector);
				const int next = frontier[Roll(random, 0, static_cast<int>(frontier.size()) - 1)];
				roomAt[next] = static_cast<int>(sectors.size());
				sectors.push_back(next);
			}

			for (const int sector : sectors)
			{
				const int x = SectorCenter(sector % SectorSide);
				const int z = SectorCenter(sector / SectorSide);
				const Room room{ x - Roll(random, 3, 5), z - Roll(random, 3, 5),
					x + Roll(random, 3, 5), z + Roll(random, 3, 5) };
				layout.rooms.push_back(room);
				for (int row = room.minZ; row <= room.maxZ; ++row)
					for (int col = room.minX; col <= room.maxX; ++col)
						layout.floor[row * Side + col] = true;
			}

			std::vector<std::pair<int, int>> links;
			for (const int sector : sectors)
				for (const int neighbor : AdjacentSectors(sector))
					if (neighbor > sector && roomAt[neighbor] >= 0) links.emplace_back(sector, neighbor);
			std::shuffle(links.begin(), links.end(), random);
			std::array<int, SectorCount> component;
			std::iota(component.begin(), component.end(), 0);
			for (const auto& [first, second] : links)
			{
				const int source = component[first];
				const int target = component[second];
				if (source == target && Roll(random, 0, 2) != 0) continue;
				if (!AddCorridor(layout, first, second, roomAt[first], roomAt[second], random)) return false;
				for (int& value : component)
					if (value == source) value = target;
			}
			return true;
		}

		// A one-cell empty notch surrounded on three sides creates a short wall
		// return at a corner. Fill only that notch; straight doorways stay open.
		inline void FillSingleCellCornerNotches(Layout& layout)
		{
			const auto before = layout.floor;
			for (int z = 1; z + 1 < Side; ++z)
				for (int x = 1; x + 1 < Side; ++x)
				{
					const int index = z * Side + x;
					if (before[index]) continue;
					const int neighbors = static_cast<int>(before[index - 1]) +
						static_cast<int>(before[index + 1]) +
						static_cast<int>(before[index - Side]) +
						static_cast<int>(before[index + Side]);
					if (neighbors >= 3) layout.floor[index] = true;
				}
		}

		inline std::vector<Point> RoomRoute(const Room& room, float radius)
		{
			// Keep the loop inside the doorway plane by enough space for an enemy
			// waiting there to turn without blocking the room's patrol.
			const float inset = (std::max)(2.0f, 2.0f * radius + ActorSeparationMargin);
			const float left = CellBoundary(room.minX) + inset;
			const float right = CellBoundary(room.maxX + 1) - inset;
			const float nearZ = CellBoundary(room.minZ) + inset;
			const float farZ = CellBoundary(room.maxZ + 1) - inset;
			return { { left, nearZ }, { right, nearZ }, { right, farZ }, { left, farZ } };
		}

		inline bool PickPosition(EnemySpawn& spawn, const std::vector<Point>& occupied,
			float separation, std::mt19937& random)
		{
			const bool loop = spawn.area == SpawnArea::Room;
			const std::size_t segmentCount = spawn.route.size() - (loop ? 0 : 1);
			const float endMargin = loop ? 0.75f : (std::max)(0.75f, separation * 0.5f);
			for (int trial = 0; trial < 24; ++trial)
			{
				const std::size_t from = static_cast<std::size_t>(Roll(random, 0, static_cast<int>(segmentCount) - 1));
				const std::size_t to = (from + 1) % spawn.route.size();
				const Point start = spawn.route[from];
				const Point finish = spawn.route[to];
				const float length = Distance(start, finish);
				const float minDist = from == 0 ? endMargin : 0.75f;
				const float maxDist = length - (from + 1 == segmentCount ? endMargin : 0.75f);
				if (maxDist <= minDist) continue;
				const float fraction = std::uniform_real_distribution<float>(minDist, maxDist)(random) / length;
				const Point position{ std::lerp(start.x, finish.x, fraction), std::lerp(start.z, finish.z, fraction) };
				if (std::any_of(occupied.begin(), occupied.end(), [&](Point other) { return Distance(position, other) < separation; }))
					continue;
				spawn.position = position;
				spawn.nextWaypoint = to;
				spawn.yaw = Facing(position, finish);
				return true;
			}
			return false;
		}

		inline bool PlaceActors(Layout& layout, const Options& options, std::size_t& maxEligible, std::mt19937& random)
		{
			std::vector<std::size_t> roomChoices(layout.rooms.size());
			std::iota(roomChoices.begin(), roomChoices.end(), 0);
			std::shuffle(roomChoices.begin(), roomChoices.end(), random);
			const std::size_t startRoom = roomChoices.back();
			roomChoices.pop_back();
			layout.playerStart = RoomCenter(layout.rooms[startRoom]);
			for (const auto& corridor : layout.corridors)
			{
				if (corridor.firstRoom != startRoom && corridor.secondRoom != startRoom) continue;
				const Point portal = corridor.firstRoom == startRoom ? corridor.waypoints.front() : corridor.waypoints.back();
				layout.playerYaw = Facing(layout.playerStart, portal);
				break;
			}

			// Reserve a distant leaf room. Sealing its only entrance cannot strand
			// ordinary enemies or split the rest of the dungeon into disconnected areas.
			std::vector<int> distance(layout.rooms.size(), -1), degree(layout.rooms.size(), 0);
			for (const auto& path : layout.corridors) { ++degree[path.firstRoom]; ++degree[path.secondRoom]; }
			std::vector<std::size_t> queue{startRoom}; distance[startRoom] = 0;
			for (std::size_t head = 0; head < queue.size(); ++head)
				for (const auto& path : layout.corridors)
				{
					const auto room = queue[head];
					if (path.firstRoom != room && path.secondRoom != room) continue;
					const auto next = path.firstRoom == room ? path.secondRoom : path.firstRoom;
					if (distance[next] < 0) { distance[next] = distance[room] + 1; queue.push_back(next); }
				}
			int farthest = -1;
			for (std::size_t room = 0; room < layout.rooms.size(); ++room)
				if (room != startRoom && degree[room] == 1 && distance[room] > farthest)
				{ layout.bossRoom = room; farthest = distance[room]; }
			if (farthest < 0) return false;
			layout.hasBossRoom = true;
			// Expand the selected leaf room inside its sector before placing the boss.
			// The original room is at most 11 cells wide, so every old floor tile remains.
			Room& arena = layout.rooms[layout.bossRoom];
			const auto sectorCenter = [](int low, int high) {
				const int midpoint = (low + high) / 2;
				const int sector = (midpoint - FirstSectorCenter + SectorSpacing / 2) / SectorSpacing;
				return FirstSectorCenter + sector * SectorSpacing;
			};
			const int centerX = sectorCenter(arena.minX, arena.maxX);
			const int centerZ = sectorCenter(arena.minZ, arena.maxZ);
			arena = {centerX - BossRoomHalfSideCells, centerZ - BossRoomHalfSideCells,
				centerX + BossRoomHalfSideCells, centerZ + BossRoomHalfSideCells};
			for (int z = arena.minZ; z <= arena.maxZ; ++z)
				for (int x = arena.minX; x <= arena.maxX; ++x)
					layout.floor[z * Side + x] = true;
			FillSingleCellCornerNotches(layout);
			layout.bossStart = RoomCenter(layout.rooms[layout.bossRoom]);
			std::erase(roomChoices, layout.bossRoom);
			for (std::size_t i = 0; i < layout.corridors.size(); ++i)
			{
				const auto& path = layout.corridors[i];
				if (path.firstRoom != layout.bossRoom && path.secondRoom != layout.bossRoom) continue;
				layout.bossCorridor = i;
				Point door = path.firstRoom == layout.bossRoom ? path.waypoints.front() : path.waypoints.back();
				const bool alongX = path.waypoints.front().x == path.waypoints.back().x;
				const Point other = RoomCenter(layout.rooms[path.firstRoom == layout.bossRoom ? path.secondRoom : path.firstRoom]);
				if (alongX) door.z = CellBoundary(other.z > layout.bossStart.z ? arena.maxZ + 1 : arena.minZ);
				else door.x = CellBoundary(other.x > layout.bossStart.x ? arena.maxX + 1 : arena.minX);
				const float halfWidth = (CorridorHalfWidthCells + .5f) * CellSize;
				constexpr float halfThickness = .55f * .5f;
				layout.bossDoorMin = {door.x - (alongX ? halfWidth : halfThickness),
					door.z - (alongX ? halfThickness : halfWidth)};
				layout.bossDoorMax = {door.x + (alongX ? halfWidth : halfThickness),
					door.z + (alongX ? halfThickness : halfWidth)};
				layout.bossYaw = Facing(layout.bossStart, door);
				break;
			}

			std::vector<std::size_t> corridorChoices;
			for (std::size_t i = 0; i < layout.corridors.size(); ++i)
				if (i != layout.bossCorridor && layout.corridors[i].length >= options.minEnemyCorridorLength) corridorChoices.push_back(i);
			maxEligible = (std::max)(maxEligible, corridorChoices.size());
			if (corridorChoices.size() < 2) return false;
			std::shuffle(corridorChoices.begin(), corridorChoices.end(), random);
			const std::size_t roomCount = corridorChoices.size() >= 3 ? Roll(random, 2, 3) : 3;
			const float separation = 2.0f * (std::max)(options.enemyRadius, options.playerRadius) + ActorSeparationMargin;
			std::vector<Point> occupied{ layout.playerStart };
			for (std::size_t i = 0; i < layout.enemies.size(); ++i)
			{
				EnemySpawn& spawn = layout.enemies[i];
				if (i < roomCount)
				{
					spawn.area = SpawnArea::Room;
					spawn.index = roomChoices[i];
					spawn.route = RoomRoute(layout.rooms[spawn.index], options.enemyRadius);
				}
				else
				{
					spawn.area = SpawnArea::Corridor;
					spawn.index = corridorChoices[i - roomCount];
					spawn.route = layout.corridors[spawn.index].waypoints;
				}
				if (Roll(random, 0, 1) == 0) std::reverse(spawn.route.begin(), spawn.route.end());
				if (!PickPosition(spawn, occupied, separation, random)) return false;
				occupied.push_back(spawn.position);
			}
			return true;
		}
	}

	inline bool Generate(const Options& options, Layout& output, std::string& error)
	{
		if (!std::isfinite(options.minEnemyCorridorLength) || options.minEnemyCorridorLength < 0.0f)
		{
			error = "Minimum enemy corridor length must be finite and non-negative.";
			return false;
		}
		constexpr float corridorHalfWidth = (Detail::CorridorHalfWidthCells + 0.5f) * CellSize;
		if (!std::isfinite(options.enemyRadius) || !std::isfinite(options.playerRadius) ||
			options.enemyRadius <= 0.0f || options.playerRadius <= 0.0f ||
			(std::max)(options.enemyRadius, options.playerRadius) + Detail::WallClearance >= corridorHalfWidth)
		{
			error = "Actor collision radii leave insufficient clearance in the 12-unit corridors.";
			return false;
		}

		std::mt19937 random(options.seed);
		std::size_t maxEligible = 0;
		for (int attempt = 0; attempt < MaxGenerationAttempts; ++attempt)
		{
			Layout candidate;
			candidate.seed = options.seed;
			if (Detail::BuildFloor(candidate, random) && Detail::PlaceActors(candidate, options, maxEligible, random))
			{
				output = std::move(candidate);
				error.clear();
				return true;
			}
		}

		error = "Could not place five enemies after " + std::to_string(MaxGenerationAttempts) + " layouts. ";
		if (maxEligible < 2)
			error += "Need at least two distinct corridors meeting the minimum length of " +
				std::to_string(options.minEnemyCorridorLength) + " units; best layout had " + std::to_string(maxEligible) + ".";
		else
			error += "No selected room and corridor positions provided the required separation between actors.";
		return false;
	}
}
