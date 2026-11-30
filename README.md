# ROCK Interactive Objects

[![License: personal mod](https://img.shields.io/badge/license-personal%20mod-orange.svg?style=flat-square)](LICENSE)

> A Fallout 4 VR addon for ROCK that lets you work the world with your hands: pull doors open, press buttons, pump water, throw the cryopod lever, flick a bobblehead's head.

**ROCK Interactive Objects is a personal mod.** The author will not release it on Nexus Mods, so do not expect it there: what is in this repository is all that is provided. It has no packaged release and no support, and you build and use it at your own risk. You may use its code in your own mods. You may not release it, or bundle it into your own mod, mod list or pack, without the author's explicit permission. See [License](#license).

## Table of Contents

- [Background](#background)
- [Install](#install)
- [Using it](#using-it)
- [Building ROCK Interactive Objects from source](#building-rock-interactive-objects-from-source)
- [Credits](#credits)
- [License](#license)

## Background

In Fallout 4 VR you point at a door and press a button, and an animation opens it. [ROCK](https://github.com/brunocatani/ROCK) gives you physical hands; ROCK Interactive Objects connects them to the moving parts of the world. Your hand moves the part along the path its own animation takes, and the game is told the result (opened, closed, pressed) the way the activate button would tell it, so quests, locks, scripts and sounds keep working.

What it provides:

- **Doors, gates and hatches** - more than 150 of the base game's door models: house, shack and warehouse doors, vault and Institute doors, cell and jail doors, garage doors, elevator doors, fences and gates, hatches, lockers, display case lids. Grab the handle, or anywhere on a leaf that is already off its latch, and swing or slide it. Doors have weight and keep moving when you let go. Double doors move leaf by leaf. Locked doors, doors that load another place and doors a quest has blocked stay with the game.
- **Containers with doors and drawers** - safes, Nuka-Cola machines, refrigerators and office file cabinet drawers open by hand and stay where you leave them.
- **Buttons** - Red Rocket garage buttons, elevator and lift call buttons and console buttons are pressed with a finger.
- **Vault entrances** - lift the cover of a vault door console and press the button under it to open the entrance, and again to close it.
- **Water pumps** - work the handle to pump.
- **The cryopod lever** - release your spouse's pod in Vault 111 by pulling its lever.
- **Bobbleheads** - the heads sit on a spring. Push one with a finger, or shake or knock the figure, and it bobbles.
- **The pre-war house** - coffee cups and other props can be picked up and glide back to their place when you let go, the crib mobile and the globe spin when a finger pushes them, and the front door opens with a light pull. Using a prop the story waits for counts as activating it.

Every object is matched by its model and base record, so it works wherever the game places that object. An object replaced by a mod with a different model keeps the game's own behaviour.

## Install

ROCK Interactive Objects has no packaged release. This repository is its source: [build it](#building-rock-interactive-objects-from-source) to use it.

### Requirements

- Fallout 4 VR `1.2.72.0` and [F4SEVR](https://f4se.silverlock.org/). The plugin refuses any other game version.
- [ROCK](https://github.com/brunocatani/ROCK) 1.0.4 or newer with its requirements. Without ROCK, or with a ROCK older than the one this build was made for, the addon stays off and the game keeps running.

### Files

A mod manager installs these into `Data`:

```text
F4SE/Plugins/ROCK_Interactive_objects.dll
Meshes/SetDressing/Bobbleheads/
Meshes/SetDressing/PlayerHouse/PlayerHouse_Globe_01.nif
Meshes/Interiors/Vault/Doors/VltGearDoor/
```

The meshes replace the game's own: the twenty bobbleheads get a separate head part and collision that fits the body, the globe's ball becomes a part that turns on its axis, and the two vault gear doors gain a closing sequence, so an entrance can be closed again.

### Compatibility

- **Mesh replacers** for the bobbleheads, the pre-war globe or the vault gear doors conflict with the meshes above. If the other mod wins, that object loses its hand interaction and keeps the game's behaviour.
- **Doors added or replaced by mods** are not covered unless they use a base game door model.
- **The Diamond City entrance gate** is left to the game.

## Using it

- **Doors and lids:** hold the grab button on the handle and move your hand. Once a leaf is open you can grab it anywhere. Push an open leaf with your hand to swing it.
- **Buttons:** press with a fingertip until the button reaches the end of its travel.
- **Levers and pump handles:** grab and move them through their travel.
- **Bobbleheads, mobile and globe:** touch them.

There is no settings file. The state of the objects the addon moves is saved with your game through an F4SE co-save.

The log is `Documents/My Games/Fallout4VR/F4SE/ROCK_Interactive_objects.log`. When reporting a problem, include the object, where it is, what your hand did and the log from that game session.

## Building ROCK Interactive Objects from source

### Prerequisites

- Windows x64 with Visual Studio 2022 (v143 toolset and a Windows SDK), with Desktop development with C++.
- CMake 4.2 or newer and Python 3, which the configure step runs to turn the files in `data` into headers.
- [vcpkg](https://github.com/microsoft/vcpkg), with the `VCPKG_ROOT` environment variable pointing to it.
- Checkouts of [CommonLibF4VR](https://github.com/ArthurHub/CommonLibF4VR), [ROCK](https://github.com/brunocatani/ROCK) and [RPS Framework](https://github.com/brunocatani/RPS_Framework). Only headers are used from ROCK and RPS Framework.

The mod uses C++23. vcpkg installs the other libraries from `vcpkg.json`.

### Build

Copy [CMakeUserPresets.json.template](CMakeUserPresets.json.template) to `CMakeUserPresets.json`, which Git ignores, and set:

- `COPY_PLUGIN_BASE_PATH` to the mod folder the build deploys into (a mod manager's mod folder or the game's `Data` folder);
- `COMMON_LIB_F4VR_PATH` to your CommonLibF4VR checkout;
- `ROCK_INCLUDE_DIR` to ROCK's `include` directory;
- `RPS_FRAMEWORK_INCLUDE_DIR` to RPS Framework's `include` directory.

From this repository's root:

```powershell
cmake --preset custom-fast
cmake --build build-fast --config Release --target ROCK_Interactive_objects
```

The build copies `ROCK_Interactive_objects.dll` and `.pdb` to `F4SE/Plugins` in that folder and `assets/Meshes` to its `Meshes` folder.

The addon requires each ROCK interface at the minor version of the headers it was compiled against, so build against the headers of the ROCK you run.

### Tests

Tests share `build-fast` but are built only on request:

```powershell
cmake --build build-fast --config Release --target build_tests
ctest --test-dir build-fast -C Release --output-on-failure
```

They cover the door, button and lever motion rules, the cryopod lever and the mechanism definitions with their saved state.

### Authored data

The objects are described by data, generated into headers when the project is configured:

| File | Contents |
| --- | --- |
| [data/world-profiles.json](data/world-profiles.json) | Doors, lids, buttons and the water pump: model, base records, moving parts and their path sampled from the game's animation, and where a hand holds them |
| [data/vanilla-door-coverage.json](data/vanilla-door-coverage.json) | Every animated door model of the base game, and whether it is covered, left out or handled elsewhere |
| [data/spinner-profiles.json](data/spinner-profiles.json) | Parts that fingers spin: the crib mobile and the globe |
| [data/prewar-props.json](data/prewar-props.json) | The pre-war house's props and their places |
| [data/cryo-lever-grip.json](data/cryo-lever-grip.json) | The hand's grip on the cryopod lever |

The scripts in [tools](tools/) author these files and rebuild the shipped meshes. They are the author's working tools: several read game files extracted to local folders and call other tools by local path, so adapt those paths before running one.

### Source layout

| Path | Contents |
| --- | --- |
| [assets/Meshes](assets/Meshes/) | The replacement meshes installed with the plugin |
| [data](data/) | Authored data (above) |
| `src/InteractiveObjectsMain.cpp` | F4SE Query and Load |
| `src/mechanism` | Motion rules without engine access: door dynamics, presses, spinners, the bobblehead spring, mechanism definitions and saved state |
| `src/runtime/WorldInteractionRuntime.cpp` | Doors, lids, buttons and pumps |
| `src/runtime/InteractiveObjectRuntime.cpp` | Refrigerator doors and file cabinet drawers |
| `src/runtime/CryopodRuntime.cpp`, `src/runtime/VaultConsoleAction.cpp`, `src/runtime/VaultDoorState.cpp` | The cryopod lever and vault entrances |
| `src/runtime/BobbleheadRuntime.cpp`, `src/runtime/SpinnerRuntime.cpp`, `src/runtime/PrewarPropRuntime.cpp`, `src/runtime/PrewarDoors.cpp` | Bobbleheads, spinners and the pre-war house |
| `src/runtime/NativeActivation.cpp`, `src/runtime/NativeOpenCloseHook.cpp` | Telling the game an object was opened, closed or used |
| [third_party/openvr](third_party/openvr/) | OpenVR header |
| [tests](tests/) | Tests |

## Credits

- The meshes in [assets/Meshes](assets/Meshes/) are edited copies of Fallout 4's own meshes, which belong to Bethesda Softworks. They are included only so the mod works with the game.
- [OpenVR](https://github.com/ValveSoftware/openvr) by Valve, under its BSD 3-Clause license in [third_party/openvr](third_party/openvr/).

## License

[Personal Mod License](LICENSE): the GNU GPL v3's terms with two added rules. In short:

- You may read, build, run and change ROCK Interactive Objects for yourself.
- You may copy parts of its code into a different mod of your own. Those parts are then under the GNU GPL v3.
- You may not release ROCK Interactive Objects, a build of it or a renamed or repackaged version of it, on Nexus Mods or any other mod site, mod list, collection or pack, without the author's explicit permission.
- You may not bundle it into your own mod, mod list or pack without that permission. Name it as a requirement and link to this repository.

The license text decides; this summary does not replace it. The license covers the mod's own code and data, not the game meshes named in the credits.
