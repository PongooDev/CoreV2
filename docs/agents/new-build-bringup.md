# New-build bring-up

When the owner says "start supporting X" (or "move to X", "let's support X"), do the whole routine below without
asking for the steps. The owner sets up the build folder, the SDK, the IDA instance and the FModel instance
beforehand. **Only one build is in development at a time:** starting X promotes the previous in-development build
to full support everywhere.

Core moves forward one build at a time and skips builds nobody has (no 3.4, 4.3, 5.20 or 7.01). Every change made
for X must keep 1.1 onwards working.

## 1. Find the resources

- `project_status` (core MCP) lists them. Fallback:
  - build folder: under `F:\Builds\<version>-CL-<CL>\...` or `D:\Fortnite Builds\<version>` (the one holding
    `FortniteGame` and `Engine`);
  - SDK: `C:\Dumper-7\<UE>-<CL>+++Fortnite+Release-<version>-FortniteGame`;
  - IDA: probe ports 13337 to 13342 (`ida.py --port=<p> health`, or a read-only `py_eval` of
    `ida_nalt.get_input_file_path()`);
  - FModel: the `fmodel` MCP's instance list.
- The CL and engine version are in the exe's version string (`++Fortnite+Release-7.20-CL-4727874`).

## 2. Promote the previous build, mark X in development

| Repo | Change |
| --- | --- |
| Core-Launcher | `src/Core.Launcher.Hosting/Builds/KnownBuilds.cs`: a `FortniteXY = <CL>` const with a factual one-line summary (UE version, season, release date, patch-notes link); a `Builds` entry `BuildSupport.InProgress` with `BattleRoyale: true` (and `Creative: true` from 7.00); the previous build becomes `BuildSupport.Full`. Tests: move the "unsupported" example to a build Core doesn't know and update the range strings (`BuildSupportTests`). README status table. Then build, run the tests, commit, push and tag the next `v1.0.x` (see Core-Launcher's AGENTS.md) |
| CoreV2 | README status table (range row and the per-build `<details>` row); `.github/ISSUE_TEMPLATE/bug_report.yml` build dropdown |
| Core-Backend | README status table; `.github/ISSUE_TEMPLATE/bug_report.yml` build dropdown; `src/builds/detect.js` `buildVersions` (and `buildReleases` where dated) as part of its game data step |

## 3. Gameserver bring-up (this repo)

1. **SDK diffs** against the previous build's SDK, before the first boot (`finders.md`, "SDK diff tools"): member
   names, members per class, UFunctions, and `sdk_type_check.py` for types, sizes, parameters and enums. Guard every
   dropped or changed item.
2. **Strip diff:** `stripdiff.py --old <prev port> --new <new port> --out <scratch>\stripdiff.txt`. New stubs that
   Core doesn't restore yet, and who calls them, are the likely first-match failures.
3. **Boot once** headless for Save the World and once for Battle Royale (`headless-server-testing.md`). Fix only what
   fails: missing finders, fatals, errors. Re-boot until every group says 0 missing and the loot lines pass.
4. **Regression boots:** the previous build, plus a Season 1 build and 1.10 for any change to shared code.
5. **Read-only sweeps** for what a boot never shows:
   - functions that became stubs, or new stubs, and their callers (new features calling stripped code);
   - members Core reads whose type, size or layout changed, and UFunctions whose parameters changed (Core's
     replaced natives must read every parameter); a stack-argument sweep of the functions Core replaces or calls;
   - new client-to-backend requests: MCP command names and route strings in the new exe that Core-Backend doesn't
     answer (hand these to Core-Backend);
   - each patch-note feature traced to the server code and data it needs: new items, LTMs and their playlist
     mutators, map events and their calendar flags, server-only Blueprints that must be in the server-assets pak;
   - the first-match player path, read statically: join, loadout and inventory, quickbar, interact, quests,
     replication with a client connected, match start, elimination, results; Save the World login and mission start
     and end.
6. Commit each fix on its own, with the build's addresses (`7.20 0x...`) and what was verified live or statically.

### Map locations

`tools/maplocs.py` lists every named place, landmark and location tag of a build, says where Core puts each one, and compares
them with Core-Backend and with the build before. From 12.50 the client build has the location volumes without their shape or
place, so Core works both out from the build's other data (`FortPoiVolume.cpp`; `PlaceSources` is the order, most exact
first). Find what a new build lacks before a player does:

1. **Prepare** (once per PC): a data folder outside the repository with a `settings.json` (see "The pak reader"), named by
   `--data` or the `CORE_MAPLOCS` variable.
2. **Read the build**, before the first boot and not while a server runs:
   `python tools/maplocs.py <build> "<build folder>" --cl <changelist>`. It needs a pak reader that is **not in this
   repository**. Opening all paks can be the slow part (2 seconds to 3.5 minutes for 13.30's 43 files, by how busy the PC is; 90 seconds for the whole read), so the reader does it once
   and then takes every job. It reads only the files it needs by name and the levels that are new or changed, and keeps each
   one: after a stop, run the command again. It then knows which paks hold what and opens only those. The changelist must be the build's own, or the Core-Backend part
   compares with another build.
3. **Read what it prints:** each `missing` and each `guessed` place with the reason, each `name` that Core-Backend has to
   fill in, and how many places do not fit Core-Backend. The rest is in `report.md` in the build's folder: a place is right,
   guessed or missing, with its source, the challenges that need it, and what changed since the build before.
4. **Compare the builds:** when the build's data is in Core-Backend, `python tools/maplocs.py --census <Core-Backend folder>`
   writes `places.md`: tags and visit rows that come and go between builds, rows that name no place, and tags spelt in two ways.
5. **Read Core's line** in the first Battle Royale boot, `POI: this build's locations ...`. It is printed before the match
   starts and again when it does (some levels only stream in by then), with the tags a rule placed and the tags without a
   place.
6. **Compare the two:** the command of step 2 with `--log <server log>` instead of the build folder. Where they differ, the
   tool or Core is wrong; the tool is a copy of Core's rules, so change both together.

What it can't tell: places of builds before 12.50 (Core uses other sources there; names, tags and the Core-Backend part still
count), and quest text in Core-Backend, which keeps none, so names are compared with quests only for a build that was read.

What a gap means:

| The report or the line says | Usually | Do |
| --- | --- | --- |
| Missing, "nothing names it" | A new place no data marks yet, or one that streams in at the match start | Look for its actors or level in `world.tsv`, and add a rule that finds them. No coordinates |
| Missing, one of a numbered set (`Thing.01`, `.02`, ...) | Its plot or actor doesn't have the volume's number in its name (`FindNumberedThing` places those that do, a switched-off plot too) | Look how the set is spelt in `world.tsv`: plain mesh actors are only told apart by their mesh, in their level's own JSON (`FindSentinelHead`) |
| Guessed, by level names, actor names or landmarks | Found by its name only | Compare the box with what stands there. If it is right, leave it |
| "Its row ... is outside", "the only plot named for it ... is away" | Two of the build's own sources disagree | See what stands at each. The place with the actors is right |
| A volume with `EventsEnabledDuring`, or a plot a `BP_CalendarDynamicPOISelect` turns on | The game leaves the place out while the calendar event is off | Serve the event in Core-Backend: always, or on Epic's days with an admin card (`events/floodwater.js`, `events/nexuswar.js`) |
| A challenge needs a tag with no volume | The build's own gap, or the tag of another water level | Leave it as Epic shipped it, and note it |
| The name is `<SOMETHING>` | A placeholder; Epic's text hotfix filled it in | Add the text in Core-Backend (`texthotfix.js`). It stays a guess until Epic's own text is found |
| "Core-Backend can not count" its discovery | The quest or stat row isn't in the build's gamedata, or names another tag | Extract the build's quests and stat table again; if Epic's own data has it so, leave it |
| Names that differ | Epic renamed the place in one of the two | Leave it, unless one of the texts comes from Core-Backend |
| A row "names no place" in `places.md` | The build's own row is empty, so Core counts any visit for it (an empty tag list matches everything): too easy, not blocked | Compare with the neighbours. If the build's table has it so, leave it |
| A bot drop row that is on, without a place | The row's name isn't the tag's | See `MakePOIListsFromManagerData` |
| Fewer "where 12.61 had them" than the build before | Epic saved those volumes again, so 12.61's place no longer counts | Check where the rules put them now |

`Season12Transforms` holds what only 12.61's server assets tell (biomes, the undersides of bridges, numbered signs, a few
scales). An entry is used only while the volume's brush and saved size still are 12.61's, and the build's own quest data
comes first unless the two boxes would not even touch. Add to it only from a build's own server assets, never by eye.

#### The pak reader

`maplocs.py` can't open paks. **The program that can is not in this repository**; on a PC without it the tool only checks
builds whose data folder is already filled. `<data folder>/settings.json` names it as `pakread`. To replace it, write a small
CUE4Parse program that gets the build's keys from the PC's own FModel settings and never prints them:

`pakread <build folder> <engine, "4.26"> [pak file names...]` opens the paks (all, or only the named ones), prints
`ready ...` and then does jobs from its standard input until that closes. A job is a line with its parts separated by tabs. It
answers `ok` or `error <why>`; any other line it prints is progress. A `<list>` is a text file with one path a line. It writes
each file under another name and renames it when it is whole. All files are UTF-8; the rows below are made up.

`world <map.umap> <out.tsv>`: a tab-separated file with a header line and 13 columns. One row for each actor of
the map, of its streaming levels and of the levels its building foundations stream, in world units (`<TAB>` is one tab):

```
depth<TAB>level<TAB>actor<TAB>class<TAB>x<TAB>y<TAB>z<TAB>yaw<TAB>sx<TAB>sy<TAB>sz<TAB>tags<TAB>extra
1<TAB>Example_Foundations<TAB>Example_Foundation_2<TAB>LF_5x5_Example_C<TAB>1000<TAB>2000<TAB>-300<TAB>90.0<TAB>1.00<TAB>1.00<TAB>1.00<TAB>Athena.Location.POI.Example,#EditorTag<TAB>sbb=-1280,-1280,0,1280,1280,900;worlds=/Game/Example/Maps/Example_5x5.Example_5x5
2<TAB>Example_5x5<TAB>Example_Chest_7<TAB>Tiered_Chest_Example_C<TAB>1200<TAB>2100<TAB>-250<TAB>0.0<TAB>1.00<TAB>1.00<TAB>1.00<TAB><TAB>
2<TAB>Example_5x5<TAB>FortPoiVolume_Example<TAB>@VOLUME<TAB>1000<TAB>2000<TAB>-300<TAB>90.0<TAB>1<TAB>1<TAB>1<TAB><TAB>pkg=ExampleGame/Content/Example/Maps/Example_5x5.umap
```

- `depth`: 0 the map, 1 its streaming levels, 2 and more the levels foundations stream. `level` is the level's file name.
- The place is the root component's in the world: its own transform, its parents' and its level's. `yaw` in degrees.
- `tags`: `StaticGameplayTags`, comma-separated; plain actor `Tags` get a `#` in front.
- `extra`: `key=value` joined by `;`. A foundation needs `sbb` (its `StreamingBoundingBox`: min x, y, z, max x, y, z) and
  `worlds` (`AdditionalWorlds` and `LevelToStream`, joined by `|`).
- A location volume gets a row with the class `@VOLUME` at its **level's** place: its own is what the cook took away.

`scan <list> <out>`: the path of every level of the list whose name table has `FortPoiVolume`, one a line. One it can't
read is a line that starts with `fail`:

```
ExampleGame/Content/Example/Maps/Example_LocationVolumes.umap
```

`json <out folder> <list>`: `<file name>.json` for each file, all its exports as FModel's "Save Properties"
writes them. `raw:<file>` is copied as it is (`.uasset`, `.uexp`):

```
[ { "Type": "FortPoiVolume", "Name": "FortPoiVolume_Example", "Properties": { "LocationTags": [ "Athena.Location.POI.Example" ], "CurrentFortPoiVolumeSize": 1000000.0 } } ]
```

`list <out>`: every file in the paks: its path, its size in bytes, and the pak it is in:

```
ExampleGame/Content/Example/Quests/Quest_Example.uasset<TAB>1234<TAB>example0.pak
```

## 4. Backend data (Core-Backend)

The build's game data (`gamedata/<CL>`), version name, events and patch-note changes: see Core-Backend's
`docs/agents/gamedata.md` and its `add-build-gamedata` skill. Once it is on main, restart the owner's 5595 backend
(core MCP `restart_backend`, or Core-Backend's `docs/agents/restarting-the-live-backend.md`).

## 5. Server assets

Check Core-ServerAssets' `manifest.json` for the CL. A boot without the pak uses Core's fallbacks (POI volumes "not
placed", embedded loot tables). Don't copy a pak into the build folder; the launcher installs it.

## 6. Limits

- Server boots may run side by side, each on its own test backend port; test backend ports only; never 5595; no client launches; no full matches.
- Read-only sweeps can run in parallel, but the IDA instances are shared: keep it to a few at once.
- Every writer works in its own worktree and stages only its own paths.

## 7. Report

List: commits per repo; each boot (build, mode, result, the key log lines); what was only checked statically; the
follow-ups found but not built (they become issues or `HANDOFF.md` items). A bring-up can't replace a live match:
say what stays unconfirmed. Per-build facts for the knowledge base go to the owner (or `HANDOFF.md`); agents don't
edit the knowledge base.
