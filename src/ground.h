#pragma once

// The ground people can walk on around a point, from the game's navmeshes. Only what can be reached from that point on foot is in it, so
// somebody who is put on it can walk there, and isn't inside of a wall or a table.
class Ground
{
public:
	// Everything within this walking distance, in game units. Empty if the place isn't loaded, or the point isn't near walkable ground
	Ground(const RE::TESObjectCELL* a_cell, const RE::NiPoint3& a_from, float a_walkingDistance);

	bool IsEmpty() const { return _triangles.empty(); }

	// How high the ground is at this point, if there is ground at most a_reach above or below a_point where somebody can stand.
	// Not in water, and not in a door
	std::optional<float> HeightAt(const RE::NiPoint3& a_point, float a_reach) const;

	// Whether there is this much room on all sides
	bool HasRoom(const RE::NiPoint3& a_point, float a_radius) const;

	// Whether somebody could walk from one point to the other in a straight line. Nothing is in between then, so they also see each other
	bool IsStraightWay(const RE::NiPoint3& a_from, const RE::NiPoint3& a_to) const;

	// The middle of every part of the ground where somebody can stand
	std::vector<RE::NiPoint3> Middles() const;

private:
	struct Triangle
	{
		RE::NiPoint3 corners[3];
		bool         canStand;  // Not water, and not a door
	};

	std::optional<float> FindHeight(const RE::NiPoint3& a_point, float a_reach, bool a_onlyToStand) const;

	std::vector<Triangle> _triangles;
};
