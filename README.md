# MantellaQuestChecks

An SKSE plugin for [Mantella](https://github.com/art-from-the-machine/Mantella). It answers the checks behind Mantella's quest tags: has this quest reached this step, is this NPC dead, and so on.

Mantella reads the `code_N` conditions of bio template tags and turns them into a list of checks. Mantella-Spell hands that list to this plugin when a save loads, and asks for the answers at the start of every conversation and every time the player speaks. The plugin answers the whole list in one go, in about one frame, using the game's own condition functions. All the logic (comparing, combining, deciding what NPCs are told) is in Mantella.

One DLL works with Skyrim SE, AE and VR. It needs SKSE and the Address Library for SKSE Plugins.

## Papyrus

```papyrus
Scriptname MantellaQuestChecks Hidden

Bool Function SetCheckList(String version, String[] functions, String[] subjects, String[] arguments) Global Native
String Function GetListVersion() Global Native
Float[] Function Evaluate() Global Native
String[] Function AskAboutPeople(String[] names, String[] baseIds, String[] refIds, Faction following) Global Native
Actor[] Function FindWhoCanCome(String[] names, String[] baseIds, String[] refIds, Faction following, Float maxDistance) Global Native
Actor[] Function FindPeople(String[] names, String[] baseIds, String[] refIds) Global Native
String[] Function ListPlaces() Global Native
ObjectReference Function FindPlaceDoor(String place) Global Native
Float[] Function FindArrivalSpot(String place) Global Native
Float[] Function FindStandingSpots(String place, Int count) Global Native
Float[] Function FindHiddenSpot() Global Native
Bool Function SetObjectiveText(Quest questWithObjective, Int objective, String text) Global Native
```

`Evaluate` returns one number per check. Two reserved values mark a check whose subject doesn't exist in this game (`-9999901`) or isn't loaded right now, such as an NPC far away (`-9999902`).

`AskAboutPeople` tells Mantella's World Stories what the game knows about people, wherever they are. It takes names and the last six digits of their base and reference FormIDs (empty if not known), and returns one text per person, `flags|reference id|name in this game`. The flags are added up: 1 exists, 2 dead, 4 child, 8 following the player, 16 in memory right now, 32 disabled (only known with 16). Someone who isn't in memory counts as dead if their base character has died at least once.

`FindWhoCanCome` tells World Stories which of these people can walk up to the player now, in the order given: those who live in the town, village or settlement the player is in, are at most `maxDistance` game units away (0 for any distance) and don't follow the player. In a dungeon or in open country, that is nobody.

The other functions are for meeting people at a place. A spot is four numbers: x, y, z and the way to face in degrees.

- `FindPeople` returns the people themselves, wherever they are, in the order given. It has None for those who aren't in memory.
- `ListPlaces` returns every indoor place that has a name and a door, as `id|name|hold|town`. The ID is the same in every game with this file, such as `Skyrim.esm:01605E`.
- `FindPlaceDoor` returns the door inside of a place, and `FindArrivalSpot` the spot where somebody stands who has just come through it.
- `FindStandingSpots` returns spots next to each other in front of this door, facing it. They are taken from the game's navmesh, so nobody stands inside of a table or a wall. The place has to be loaded.
- `FindHiddenSpot` returns a spot near the player from which somebody can walk up to them, and where the player doesn't see them appear.
- `SetObjectiveText` changes the text of a line in the journal. It isn't kept in saves, so it has to be done again after the game has started.

## Script variables

`GetVMQuestVariable <quest> <name>` and `GetVMScriptVariable <reference> <name>` are answered by reading the variable from the scripts attached to the quest or reference, not by the game's condition function. The name can be the variable (`::CityToSwitch_var`) or the property (`CityToSwitch`). Int, Float and Bool variables are answered as numbers. A name no attached script has answers `-9999903` (the check can't be run) and is logged once.

## Building

The DLL is built by GitHub Actions on every push (`.github/workflows/build.yml`); download it from the run's Artifacts. To build locally you need VS 2022 with the C++ workload and [xmake](https://xmake.io) 3.0+:

```bat
git clone --recurse-submodules <this repository>
xmake config --mode=releasedbg
xmake build
```

The output is in `build/windows/x64/releasedbg/`.

## License

The source code in this repository is MIT licensed (see `LICENSE`). The built DLL statically links [CommonLibSSE-NG](https://github.com/alandtse/CommonLibVR) (`lib/commonlibsse-ng`), which is GPL-3.0 with a modding exception, so the DLL is distributed under those terms.

Started from the [commonlibsse-ng-template](https://github.com/libxse/commonlibsse-ng-template).
