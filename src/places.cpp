#include "places.h"

#include "ground.h"

#include <map>
#include <numbers>

namespace
{
	// Which kind of place a location is, by its keywords from Skyrim.esm. Mods that add places use them too
	enum PlaceKeyword : RE::FormID
	{
		kLocTypeDungeon = 0x130DB,
		kLocTypeTown = 0x13166,
		kLocTypeSettlement = 0x13167,
		kLocTypeCity = 0x13168,
		kLocTypeOrcStronghold = 0x130E9,
		kLocTypeHabitation = 0x39793,
		kLocTypeHold = 0x16771,
	};

	// A way into an indoor place: where somebody stands after they have come through the door, and the way they face
	struct Entrance
	{
		RE::FormID   door;  // The door inside of the place
		RE::NiPoint3 arrival;
		float        heading;  // Clockwise from north, in radians
		bool         isFromOutdoors;
		RE::FormID   doorBefore;  // The door on the other side, which leads here
	};

	// By the cell they lead into, also those that lead outdoors. The best entrance of a place comes first: from outdoors, then the one the
	// game has had for longest
	using Entrances = std::map<RE::FormID, std::vector<Entrance>>;

	Entrances ReadEntrances()
	{
		std::vector<const RE::TESObjectREFR*> doors;
		{
			const auto& [forms, lock] = RE::TESForm::GetAllForms();
			const RE::BSReadLockGuard guard(lock);
			if (forms) {
				for (const auto& [id, form] : *forms) {
					const auto* reference = form && form->Is(RE::FormType::Reference) ? static_cast<const RE::TESObjectREFR*>(form) : nullptr;
					if (reference && reference->extraList.HasType(RE::ExtraDataType::kTeleport)) {
						doors.push_back(reference);
					}
				}
			}
		}

		Entrances entrances;
		for (const auto* before : doors) {
			const auto* teleport = before->extraList.GetByType<RE::ExtraTeleport>();
			const auto* data = teleport ? teleport->teleportData : nullptr;
			const auto  door = data ? data->linkedDoor.get() : RE::NiPointer<RE::TESObjectREFR>();
			const auto* cell = door ? door->GetParentCell() : nullptr;
			if (!cell) {
				continue;
			}
			const auto* cellBefore = before->GetParentCell();
			entrances[cell->GetFormID()].push_back({ .door = door->GetFormID(),
				.arrival = data->position,
				.heading = data->rotation.z,
				.isFromOutdoors = !cellBefore || cellBefore->IsExteriorCell(),
				.doorBefore = before->GetFormID() });
		}
		for (auto& [cell, list] : entrances) {
			std::ranges::sort(list, {}, [](const Entrance& a_entrance) { return std::pair(!a_entrance.isFromOutdoors, a_entrance.doorBefore); });
		}
		logs::info("Found {} doors that lead somewhere", doors.size());
		return entrances;
	}

	// Doors that lead somewhere stay in memory, so they are only looked for once
	const Entrances& GetEntrances()
	{
		static const Entrances entrances = ReadEntrances();
		return entrances;
	}

	bool IsThere(RE::FormID a_reference)
	{
		const auto* reference = RE::TESForm::LookupByID<RE::TESObjectREFR>(a_reference);
		return reference && !reference->IsDeleted() && !reference->IsDisabled();
	}

	// The ways into a place that are there right now
	std::vector<Entrance> FindEntrances(const RE::TESObjectCELL* a_place)
	{
		std::vector<Entrance> found;
		if (const auto it = GetEntrances().find(a_place->GetFormID()); it != GetEntrances().end()) {
			std::ranges::copy_if(it->second, std::back_inserter(found), [](const Entrance& a_entrance) {
				return IsThere(a_entrance.door) && IsThere(a_entrance.doorBefore);
			});
		}
		return found;
	}

	// The entrance somebody who comes to this place uses: the one the player is next to if they are in there already, or the main one
	std::optional<Entrance> FindEntrance(const RE::TESObjectCELL* a_place)
	{
		const auto entrances = FindEntrances(a_place);
		if (entrances.empty()) {
			return std::nullopt;
		}
		const auto* player = RE::PlayerCharacter::GetSingleton();
		if (player && player->GetParentCell() == a_place) {
			return *std::ranges::min_element(entrances, {}, [&](const Entrance& a_entrance) { return a_entrance.arrival.GetDistance(player->GetPosition()); });
		}
		return entrances.front();
	}

	// How a place is named to Mantella, the same in every game with this file: "Skyrim.esm:01605E"
	std::string PlaceID(const RE::TESObjectCELL* a_place)
	{
		const auto* file = a_place->GetFile(0);
		const auto  id = a_place->GetFormID();
		return file ? std::format("{}:{:06X}", file->GetFilename(), id & ((id >> 24) == 0xFE ? 0xFFF : 0xFFFFFF)) : ""s;
	}

	RE::TESObjectCELL* FindPlace(std::string_view a_placeID)
	{
		const auto split = a_placeID.rfind(':');
		auto*      dataHandler = RE::TESDataHandler::GetSingleton();
		if (split == std::string_view::npos || !dataHandler) {
			return nullptr;
		}
		RE::FormID  id = 0;
		const auto  number = a_placeID.substr(split + 1);
		const auto* end = number.data() + number.size();
		const auto [pointer, error] = std::from_chars(number.data(), end, id, 16);
		if (error != std::errc{} || pointer != end) {
			return nullptr;
		}
		return dataHandler->LookupForm<RE::TESObjectCELL>(id, a_placeID.substr(0, split));
	}

	const RE::BGSLocation* FindHold(const RE::BGSLocation* a_place)
	{
		const auto* place = a_place;
		while (place && !place->HasKeywordID(kLocTypeHold)) {
			place = place->parentLoc;
		}
		return place;
	}

	// The name of a place as it goes into a list whose parts are separated by "|"
	std::string CleanName(const char* a_name)
	{
		std::string name = a_name ? a_name : "";
		std::ranges::replace(name, '|', '/');
		return name;
	}

	// Every indoor place with a name and a door, as "id|name|hold|town". Hold and town are empty if the game doesn't say
	std::vector<std::string> ListPlaces(RE::StaticFunctionTag*)
	{
		std::vector<std::string> places;
		for (const auto& [id, all] : GetEntrances()) {
			const auto* cell = RE::TESForm::LookupByID<RE::TESObjectCELL>(id);
			const auto  name = cell && cell->IsInteriorCell() ? CleanName(cell->GetFullName()) : ""s;
			const auto  placeID = name.empty() ? ""s : PlaceID(cell);
			if (placeID.empty()) {
				continue;
			}
			const auto entrances = FindEntrances(cell);
			if (entrances.empty()) {
				continue;
			}
			// Not every place says where it is. Its door does then
			const auto* door = RE::TESForm::LookupByID<RE::TESObjectREFR>(entrances.front().doorBefore);
			const auto* outside = door ? door->GetEditorLocation() : nullptr;
			const auto* inside = cell->GetLocation();
			const auto* hold = FindHold(inside);
			if (!hold) {
				hold = FindHold(outside);
			}
			const auto* town = Places::FindTown(inside ? inside : outside);
			places.push_back(std::format("{}|{}|{}|{}", placeID, name, CleanName(hold ? hold->GetFullName() : nullptr), CleanName(town ? town->GetFullName() : nullptr)));
		}
		logs::info("Listed {} places", places.size());
		return places;
	}

	constexpr float ToDegrees(float a_radians) { return a_radians * 180.0f / std::numbers::pi_v<float>; }

	// Which way somebody faces who looks from one point to the other: clockwise from north, in radians
	float HeadingTo(const RE::NiPoint3& a_from, const RE::NiPoint3& a_to) { return std::atan2(a_to.x - a_from.x, a_to.y - a_from.y); }

	void AddSpot(std::vector<float>& a_spots, const RE::NiPoint3& a_position, float a_heading)
	{
		a_spots.insert(a_spots.end(), { a_position.x, a_position.y, a_position.z, ToDegrees(a_heading) });
	}

	// The door inside of a place, which somebody who comes from outside arrives at
	RE::TESObjectREFR* FindPlaceDoor(RE::StaticFunctionTag*, std::string a_place)
	{
		const auto* place = FindPlace(a_place);
		const auto  entrance = place ? FindEntrance(place) : std::nullopt;
		if (!entrance) {
			logs::warn("There is no door into {}", a_place);
			return nullptr;
		}
		return RE::TESForm::LookupByID<RE::TESObjectREFR>(entrance->door);
	}

	// Where somebody stands who has just come through that door, as x, y, z and the way they face in degrees
	std::vector<float> FindArrivalSpot(RE::StaticFunctionTag*, std::string a_place)
	{
		std::vector<float> spot;
		const auto*        place = FindPlace(a_place);
		if (const auto entrance = place ? FindEntrance(place) : std::nullopt) {
			AddSpot(spot, entrance->arrival, entrance->heading);
		}
		return spot;
	}

	// Where to look for spots to stand at
	struct Search
	{
		float farthest;       // From the arrival, in game units
		int   widest;         // Degrees to each side of where somebody who arrives looks
		float room;           // Around the spot
		bool  isStraightWay;  // Whether somebody who arrives sees them right away
	};

	// Tried in this order until there are enough. In Skyrim.esm the first one is enough for three people in 512 of 544 places, and all of
	// them together in 534
	constexpr Search kSearches[] = {
		{ 600.0f, 60, 40.0f, true },
		{ 800.0f, 120, 28.0f, true },
		{ 800.0f, 180, 28.0f, false },
	};

	struct Candidate
	{
		RE::NiPoint3 position;
		float        cost;  // The lower, the better
	};

	std::vector<Candidate> FindCandidates(const Ground& a_ground, const Entrance& a_entrance, const std::vector<Entrance>& a_doors, const Search& a_search)
	{
		constexpr float kNearest = 160.0f;
		constexpr float kStep = 40.0f;
		constexpr int   kDegrees = 10;
		constexpr float kBest = 280.0f;     // About 4 m from the door
		constexpr float kReach = 150.0f;    // Stairs right behind the door
		constexpr float kFromDoor = 120.0f;

		std::vector<Candidate> candidates;
		for (float distance = kNearest; distance <= a_search.farthest; distance += kStep) {
			for (int degrees = -a_search.widest; degrees <= a_search.widest; degrees += kDegrees) {
				const float  heading = a_entrance.heading + static_cast<float>(degrees) * std::numbers::pi_v<float> / 180.0f;
				RE::NiPoint3 position{ a_entrance.arrival.x + distance * std::sin(heading), a_entrance.arrival.y + distance * std::cos(heading), a_entrance.arrival.z };
				const auto   height = a_ground.HeightAt(position, kReach);
				if (!height) {
					continue;
				}
				position.z = *height;
				const bool isAtDoor = std::ranges::any_of(a_doors, [&](const Entrance& a_door) { return a_door.arrival.GetDistance(position) < kFromDoor; });
				if (isAtDoor || !a_ground.HasRoom(position, a_search.room) || (a_search.isStraightWay && !a_ground.IsStraightWay(a_entrance.arrival, position))) {
					continue;
				}
				candidates.push_back({ position, std::abs(distance - kBest) / kStep + std::abs(static_cast<float>(degrees)) / 20.0f });
			}
		}
		std::ranges::sort(candidates, {}, &Candidate::cost);
		return candidates;
	}

	// Spots next to each other, not in each other's way
	std::vector<RE::NiPoint3> FindGroup(const std::vector<Candidate>& a_candidates, std::size_t a_count)
	{
		constexpr float       kApart = 80.0f;
		constexpr float       kBestApart = 90.0f;
		constexpr float       kFarthestApart = 300.0f;
		constexpr std::size_t kTries = 12;

		std::vector<RE::NiPoint3> best;
		for (std::size_t first = 0; first < (std::min)(kTries, a_candidates.size()) && best.size() < a_count; ++first) {
			std::vector<RE::NiPoint3> group{ a_candidates[first].position };
			while (group.size() < a_count) {
				const Candidate* next = nullptr;
				float            nextCost = 0.0f;
				for (const auto& candidate : a_candidates) {
					float cost = candidate.cost;
					bool  fits = true;
					for (const auto& other : group) {
						const float apart = other.GetDistance(candidate.position);
						fits = fits && apart >= kApart && apart <= kFarthestApart;
						cost += std::abs(apart - kBestApart) / 40.0f / static_cast<float>(group.size());
					}
					if (fits && (!next || cost < nextCost)) {
						next = &candidate;
						nextCost = cost;
					}
				}
				if (!next) {
					break;
				}
				group.push_back(next->position);
			}
			if (group.size() > best.size()) {
				best = std::move(group);
			}
		}
		return best;
	}

	// Spots next to each other for people who wait in a place: in front of the door, where somebody who comes in sees them, and facing it.
	// Four numbers for each: x, y, z and the way they face in degrees. Fewer than asked for if there is no more room, and none while the
	// place isn't loaded
	std::vector<float> FindStandingSpots(RE::StaticFunctionTag*, std::string a_place, std::int32_t a_count)
	{
		std::vector<float> spots;
		const auto*        place = FindPlace(a_place);
		const auto         entrance = place ? FindEntrance(place) : std::nullopt;
		if (!entrance || a_count <= 0) {
			logs::warn("No spots in {}: there is no door into it", a_place);
			return spots;
		}
		constexpr float kWalkingDistance = 1200.0f;
		const Ground    ground(place, entrance->arrival, kWalkingDistance);
		if (ground.IsEmpty()) {
			logs::warn("No spots in {}: it isn't loaded, or people can't walk in there", a_place);
			return spots;
		}
		const auto                doors = FindEntrances(place);
		const auto                count = static_cast<std::size_t>(a_count);
		std::vector<RE::NiPoint3> best;
		for (const auto& search : kSearches) {
			auto group = FindGroup(FindCandidates(ground, *entrance, doors, search), count);
			if (group.size() > best.size()) {
				best = std::move(group);
			}
			if (best.size() == count) {
				break;
			}
		}
		for (const auto& position : best) {
			AddSpot(spots, position, HeadingTo(position, entrance->arrival));
			logs::info("Spot in {}: {:.0f}, {:.0f}, {:.0f}", a_place, position.x, position.y, position.z);
		}
		logs::info("Found {} of {} spots in {}", best.size(), count, a_place);
		return spots;
	}

	// What the player sees right now
	class View
	{
	public:
		explicit View(RE::PlayerCharacter* a_player) :
			_eyes(a_player->GetPosition() + RE::NiPoint3{ 0.0f, 0.0f, 110.0f }),
			_heading(a_player->GetAngleZ())
		{
			a_player->GetCollisionFilterInfo(_playerCollision);
			// The camera can be behind the player, and look somewhere else
			const auto* camera = RE::PlayerCamera::GetSingleton();
			if (camera && camera->cameraRoot) {
				const auto& world = camera->cameraRoot->world;
				const auto  forward = world.rotate.GetVectorY();
				_eyes = world.translate;
				if (std::hypot(forward.x, forward.y) > 0.01f) {
					_heading = std::atan2(forward.x, forward.y);
				}
			}
		}

		// Whether the player would see somebody who stands there
		bool Shows(const RE::NiPoint3& a_position) const
		{
			constexpr float kHalfView = 1.05f;  // 60 degrees to each side, more than the widest usual field of view
			constexpr float kBodyParts[] = { 60.0f, 115.0f };
			const float     angle = std::remainder(HeadingTo(_eyes, a_position) - _heading, 2.0f * std::numbers::pi_v<float>);
			return std::abs(angle) < kHalfView && std::ranges::any_of(kBodyParts, [&](float a_height) {
				return !IsBlocked(a_position + RE::NiPoint3{ 0.0f, 0.0f, a_height });
			});
		}

	private:
		// Whether a wall, a house or a hill is in between
		bool IsBlocked(const RE::NiPoint3& a_point) const
		{
			auto* world = RE::TES::GetSingleton();
			if (!world) {
				return false;
			}
			const float     scale = RE::bhkWorld::GetWorldScale();
			RE::bhkPickData ray;
			ray.rayInput.from = RE::hkVector4(_eyes * scale);
			ray.rayInput.to = RE::hkVector4(a_point * scale);
			ray.rayInput.filterInfo.SetCollisionLayer(RE::COL_LAYER::kLineOfSight);
			ray.rayInput.filterInfo.SetSystemGroup(_playerCollision.GetSystemGroup());  // Their own body isn't in the way
			world->Pick(ray);
			return ray.rayOutput.HasHit();
		}

		RE::NiPoint3 _eyes;
		float        _heading;
		RE::CFilter  _playerCollision{};
	};

	struct HidingPlace
	{
		RE::NiPoint3 position;
		float        heading;
		float        cost;  // The lower, the better
		bool         isAtDoor;
	};

	// Where people who come out of a door near the player would stand. Doors in other parts of the world aren't on the player's ground
	void AddDoors(std::vector<HidingPlace>& a_places, const Ground& a_ground, const RE::NiPoint3& a_player)
	{
		constexpr float kNearest = 250.0f;
		constexpr float kFarthest = 3000.0f;
		constexpr float kReach = 100.0f;
		for (const auto& [cell, entrances] : GetEntrances()) {
			for (const auto& entrance : entrances) {
				const float distance = entrance.arrival.GetDistance(a_player);
				if (distance < kNearest || distance > kFarthest || !a_ground.HeightAt(entrance.arrival, kReach)) {
					continue;
				}
				const auto* door = RE::TESForm::LookupByID<RE::TESObjectREFR>(entrance.door);
				if (door && door->Is3DLoaded() && IsThere(entrance.door)) {  // Also tells different worlds with the same numbers apart
					a_places.push_back({ entrance.arrival, entrance.heading, std::abs(distance - 1000.0f) / 500.0f - 1.0f, true });
				}
			}
		}
	}

	// Everywhere else around the player
	void AddGround(std::vector<HidingPlace>& a_places, const Ground& a_ground, const RE::NiPoint3& a_player)
	{
		constexpr float kNearest = 600.0f;
		constexpr float kFarthest = 3000.0f;
		for (const auto& position : a_ground.Middles()) {
			const float distance = position.GetDistance(a_player);
			if (distance >= kNearest && distance <= kFarthest) {
				a_places.push_back({ position, HeadingTo(position, a_player), std::abs(distance - 1000.0f) / 500.0f, false });
			}
		}
	}

	// A spot near the player from which somebody can walk up to them, and where the player doesn't see them appear: at a door, or somewhere
	// they aren't looking. A door they are looking at if there is nothing better, as if somebody came in. x, y, z and the way to face in
	// degrees, or nothing if there is no such spot
	std::vector<float> FindHiddenSpot(RE::StaticFunctionTag*)
	{
		std::vector<float> spot;
		auto*              player = RE::PlayerCharacter::GetSingleton();
		const auto*        cell = player ? player->GetParentCell() : nullptr;
		if (!cell) {
			return spot;
		}
		constexpr float kWalkingDistance = 4000.0f;
		constexpr float kRoom = 28.0f;
		constexpr int   kMostLooks = 200;
		const auto      from = player->GetPosition();
		const Ground    ground(cell, from, kWalkingDistance);

		std::vector<HidingPlace> places;
		AddDoors(places, ground, from);
		AddGround(places, ground, from);
		std::ranges::sort(places, {}, &HidingPlace::cost);

		const View         view(player);
		const HidingPlace* seenDoor = nullptr;
		const HidingPlace* hidden = nullptr;
		int                looks = 0;
		for (const auto& place : places) {
			if (hidden || ++looks > kMostLooks) {
				break;
			}
			if (!place.isAtDoor && !ground.HasRoom(place.position, kRoom)) {
				continue;
			}
			if (!view.Shows(place.position)) {
				hidden = &place;
			} else if (place.isAtDoor && !seenDoor) {
				seenDoor = &place;
			}
		}
		const auto* best = hidden ? hidden : seenDoor;
		if (!best) {
			logs::info("No spot near the player where somebody could appear, of {}", places.size());
			return spot;
		}
		AddSpot(spot, best->position, best->heading);
		logs::info("Somebody can appear {:.0f} units from the player, {}, {}", best->position.GetDistance(from), best->isAtDoor ? "at a door" : "on open ground", hidden ? "where they don't look" : "in front of them");
		return spot;
	}
}

namespace Places
{
	const RE::BGSLocation* FindTown(const RE::BGSLocation* a_place)
	{
		const RE::BGSLocation* settlement = nullptr;
		for (const auto* place = a_place; place; place = place->parentLoc) {
			if (place->HasKeywordID(kLocTypeDungeon)) {
				return nullptr;
			}
			if (place->HasKeywordID(kLocTypeCity) || place->HasKeywordID(kLocTypeTown)) {
				return place;  // Also for a settlement inside of it, such as Honningbrew Meadery in Whiterun
			}
			if (!settlement && (place->HasKeywordID(kLocTypeSettlement) || place->HasKeywordID(kLocTypeOrcStronghold) || place->HasKeywordID(kLocTypeHabitation))) {
				settlement = place;
			}
		}
		return settlement;
	}

	void RegisterFunctions(RE::BSScript::IVirtualMachine* a_vm, std::string_view a_script)
	{
		a_vm->RegisterFunction("ListPlaces"sv, a_script, ListPlaces);
		a_vm->RegisterFunction("FindPlaceDoor"sv, a_script, FindPlaceDoor);
		a_vm->RegisterFunction("FindArrivalSpot"sv, a_script, FindArrivalSpot);
		a_vm->RegisterFunction("FindStandingSpots"sv, a_script, FindStandingSpots);
		a_vm->RegisterFunction("FindHiddenSpot"sv, a_script, FindHiddenSpot);
	}
}
