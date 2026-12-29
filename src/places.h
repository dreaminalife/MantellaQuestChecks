#pragma once

// Places people can meet at, and spots for people to stand or to appear at (Mantella's World Stories and MeetAt).
// Everything here runs on the game's main thread, as it reads game state.
namespace Places
{
	// The town a place lies in: a city or village, or otherwise a farm, a mine, a stronghold and the like. Null in open country and in
	// dungeons, also in those that belong to a town
	const RE::BGSLocation* FindTown(const RE::BGSLocation* a_place);

	void RegisterFunctions(RE::BSScript::IVirtualMachine* a_vm, std::string_view a_script);
}
