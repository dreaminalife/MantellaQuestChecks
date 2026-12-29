#include "ground.h"

#include <numbers>
#include <queue>
#include <unordered_set>

namespace
{
	// Marks of a navmesh triangle that CommonLib has no names for
	constexpr std::uint16_t kWater = 1 << 9;
	constexpr std::uint16_t kDoor = 1 << 10;

	constexpr std::uint16_t kNoNeighbour = 0xFFFF;
	constexpr float         kFarFromGround = 300.0f;  // A starting point this far from any walkable ground isn't on it

	// Whether the point lies in the triangle, seen from above
	bool Contains(const RE::NiPoint3 (&a_corners)[3], const RE::NiPoint3& a_point)
	{
		const auto side = [&](const RE::NiPoint3& a_from, const RE::NiPoint3& a_to) {
			return (a_point.x - a_to.x) * (a_from.y - a_to.y) - (a_from.x - a_to.x) * (a_point.y - a_to.y);
		};
		const float sides[] = { side(a_corners[0], a_corners[1]), side(a_corners[1], a_corners[2]), side(a_corners[2], a_corners[0]) };
		const bool  isLeft = std::ranges::any_of(sides, [](float a_side) { return a_side < 0.0f; });
		const bool  isRight = std::ranges::any_of(sides, [](float a_side) { return a_side > 0.0f; });
		return !(isLeft && isRight);
	}

	// How high the triangle is at a point that lies in it
	float HeightIn(const RE::NiPoint3 (&a_corners)[3], const RE::NiPoint3& a_point)
	{
		const auto& [a, b, c] = a_corners;
		const float size = (b.y - c.y) * (a.x - c.x) + (c.x - b.x) * (a.y - c.y);
		if (std::abs(size) < 0.001f) {
			return a.z;
		}
		const float partA = ((b.y - c.y) * (a_point.x - c.x) + (c.x - b.x) * (a_point.y - c.y)) / size;
		const float partB = ((c.y - a.y) * (a_point.x - c.x) + (a.x - c.x) * (a_point.y - c.y)) / size;
		return partA * a.z + partB * b.z + (1.0f - partA - partB) * c.z;
	}

	RE::NiPoint3 MiddleOf(const RE::NiPoint3 (&a_corners)[3])
	{
		return (a_corners[0] + a_corners[1] + a_corners[2]) / 3.0f;
	}

	// One triangle of one navmesh
	struct Position
	{
		const RE::BSNavmesh* mesh;
		std::uint16_t        triangle;

		bool operator==(const Position&) const = default;

		bool IsValid() const
		{
			if (!mesh || triangle >= mesh->triangles.size()) {
				return false;
			}
			const auto& corners = mesh->triangles[triangle].vertices;
			return std::ranges::all_of(corners, [&](std::uint16_t a_corner) { return a_corner < mesh->vertices.size(); });
		}

		void ReadCorners(RE::NiPoint3 (&a_corners)[3]) const
		{
			for (std::size_t i = 0; i < 3; ++i) {
				a_corners[i] = mesh->vertices[mesh->triangles[triangle].vertices[i]].location;
			}
		}

		// The triangle on the other side of an edge, which can belong to another navmesh. Not valid if there is none
		Position Neighbour(std::size_t a_edge) const
		{
			const auto& here = mesh->triangles[triangle];
			const auto  index = here.triangles[a_edge];
			if (index == kNoNeighbour) {
				return { nullptr, 0 };
			}
			if ((here.triangleFlags.underlying() >> a_edge & 1) == 0) {
				return { mesh, index };
			}
			if (index >= mesh->extraEdgeInfo.size() || mesh->extraEdgeInfo[index].type.get() != RE::EDGE_EXTRA_INFO_TYPE::kPortal) {
				return { nullptr, 0 };  // Somewhere to jump down
			}
			const auto& portal = mesh->extraEdgeInfo[index].portal;
			return { RE::TESForm::LookupByID<RE::NavMesh>(portal.otherMeshID), portal.triangle };
		}
	};

	struct PositionHash
	{
		std::size_t operator()(const Position& a_position) const
		{
			return std::hash<const void*>{}(a_position.mesh) ^ (static_cast<std::size_t>(a_position.triangle) * 0x9E3779B97F4A7C15ull);
		}
	};

	struct Step
	{
		float        walked;
		Position     position;
		RE::NiPoint3 at;

		bool operator>(const Step& a_other) const { return walked > a_other.walked; }
	};

	// The triangle the point stands on. A point where people arrive can lie a little beside the ground, so otherwise the nearest one
	Position FindStart(const RE::TESObjectCELL* a_cell, const RE::NiPoint3& a_from)
	{
		Position    best{ nullptr, 0 };
		float       bestDistance = kFarFromGround;
		const auto* meshes = a_cell ? a_cell->GetRuntimeData().navMeshes : nullptr;
		if (!meshes) {
			return best;
		}
		for (const auto& mesh : meshes->navMeshes) {
			if (!mesh) {
				continue;
			}
			for (std::uint32_t i = 0; i < mesh->triangles.size(); ++i) {
				const Position position{ mesh.get(), static_cast<std::uint16_t>(i) };
				if (!position.IsValid()) {
					continue;
				}
				RE::NiPoint3 corners[3];
				position.ReadCorners(corners);
				const float distance = Contains(corners, a_from) ?
				                           std::abs(HeightIn(corners, a_from) - a_from.z) :
				                           100.0f + MiddleOf(corners).GetDistance(a_from);
				if (distance < bestDistance) {
					bestDistance = distance;
					best = position;
				}
			}
		}
		return best;
	}
}

Ground::Ground(const RE::TESObjectCELL* a_cell, const RE::NiPoint3& a_from, float a_walkingDistance)
{
	const auto start = FindStart(a_cell, a_from);
	if (!start.IsValid()) {
		return;
	}
	std::priority_queue<Step, std::vector<Step>, std::greater<>> next;
	std::unordered_set<Position, PositionHash>                   seen;
	next.push({ 0.0f, start, a_from });
	while (!next.empty()) {
		const auto step = next.top();
		next.pop();
		if (!seen.insert(step.position).second) {
			continue;
		}
		Triangle triangle;
		step.position.ReadCorners(triangle.corners);
		const auto flags = step.position.mesh->triangles[step.position.triangle].triangleFlags.underlying();
		triangle.canStand = (flags & (kWater | kDoor)) == 0;
		_triangles.push_back(triangle);
		for (std::size_t edge = 0; edge < 3; ++edge) {
			const auto neighbour = step.position.Neighbour(edge);
			if (!neighbour.IsValid() || seen.contains(neighbour)) {
				continue;
			}
			RE::NiPoint3 corners[3];
			neighbour.ReadCorners(corners);
			const auto  middle = MiddleOf(corners);
			const float walked = step.walked + step.at.GetDistance(middle);
			if (walked <= a_walkingDistance) {
				next.push({ walked, neighbour, middle });
			}
		}
	}
}

std::optional<float> Ground::HeightAt(const RE::NiPoint3& a_point, float a_reach) const
{
	return FindHeight(a_point, a_reach, true);
}

std::optional<float> Ground::FindHeight(const RE::NiPoint3& a_point, float a_reach, bool a_onlyToStand) const
{
	std::optional<float> best;
	for (const auto& triangle : _triangles) {
		if ((a_onlyToStand && !triangle.canStand) || !Contains(triangle.corners, a_point)) {
			continue;
		}
		const float height = HeightIn(triangle.corners, a_point);
		const float distance = std::abs(height - a_point.z);
		if (distance <= a_reach && (!best || distance < std::abs(*best - a_point.z))) {
			best = height;
		}
	}
	return best;
}

bool Ground::HasRoom(const RE::NiPoint3& a_point, float a_radius) const
{
	constexpr int   kDirections = 8;
	constexpr float kStep = 64.0f;  // Stairs and slopes
	for (int i = 0; i < kDirections; ++i) {
		const float        angle = 2.0f * std::numbers::pi_v<float> * static_cast<float>(i) / kDirections;
		const RE::NiPoint3 beside{ a_point.x + a_radius * std::sin(angle), a_point.y + a_radius * std::cos(angle), a_point.z };
		if (!FindHeight(beside, kStep, true)) {
			return false;
		}
	}
	return true;
}

bool Ground::IsStraightWay(const RE::NiPoint3& a_from, const RE::NiPoint3& a_to) const
{
	constexpr float kStep = 24.0f;
	constexpr float kReach = 64.0f;
	constexpr float kAtTheDoor = 72.0f;  // A point where people arrive can lie a little beside the ground
	const float     length = std::hypot(a_to.x - a_from.x, a_to.y - a_from.y);
	const int       steps = (std::max)(1, static_cast<int>(length / kStep));  // In brackets, as Windows has a macro with this name
	float           height = a_from.z;
	for (int i = 1; i <= steps; ++i) {
		const float        part = static_cast<float>(i) / static_cast<float>(steps);
		const RE::NiPoint3 point{ a_from.x + (a_to.x - a_from.x) * part, a_from.y + (a_to.y - a_from.y) * part, height };
		if (const auto ground = FindHeight(point, kReach, false)) {
			height = *ground;
		} else if (length * part >= kAtTheDoor) {
			return false;
		}
	}
	return true;
}

std::vector<RE::NiPoint3> Ground::Middles() const
{
	std::vector<RE::NiPoint3> middles;
	for (const auto& triangle : _triangles) {
		if (triangle.canStand) {
			middles.push_back(MiddleOf(triangle.corners));
		}
	}
	return middles;
}
