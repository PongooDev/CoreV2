#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_Bots.h"
#include "Athena/AI/CoreAthenaBotManager.h"
#include "Athena/AI/FortAthenaAIBotController.h"
#include "Athena/AI/FortServerBotManagerAthena.h"
#include "Athena/AI/Systems/AthenaAIServiceManager.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlaylistAthena.h"
#include "Athena/FortAthenaSpawningPolicyManager.h"
#include "Athena/Mutators/FortAthenaMutator_Cobalt.h"
#include "Athena/Mutators/FortAthenaMutator_SpawningPolicyData.h"
#include "Dom/JsonObject.h"
#if WITH_SERVER_CODE
#include "FortAthenaMutator_Daybreak.h"
#endif
#include "Engine/DataTable.h"
#include "GameplayTagContainer.h"
#include "EnvironmentQuery/EnvQuery.h"
#include "HAL/IConsoleManager.h"
#include "Kismet/GameplayStatics.h"
#include "Finder.h"
#include "Hooks.h"
#include "IPlatformFilePak.h"
#include "Log.h"
#include "Natives.h"
#include "Engine/World.h"
#include "Math/Transform.h"
#include "Misc/Char.h"
#include "Math/UnrealMathUtility.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "UObject/AssetPtr.h"
#include "UObject/Class.h"
#include "UObject/ScriptInterface.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogAthenaBots, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogAthenaBots)

// 10.40 (CL-9380822): the Phoebe assets a bots mutator Blueprint would reference (the pawn's AIControllerClass is
// BP_PhoebePlayerController_C, whose BehaviorTree is BT_Phoebe).
static constexpr const wchar_t* PhoebeManagerClassPath = L"/Game/Athena/AI/Phoebe/BP_PhoebeManager.BP_PhoebeManager_C";
static constexpr const wchar_t* PhoebePawnClassPath = L"/Game/Athena/AI/Phoebe/BP_PlayerPawn_Athena_Phoebe.BP_PlayerPawn_Athena_Phoebe_C";
static constexpr const wchar_t* BaseQueryPath = L"/Game/Athena/AI/Phoebe/EQS/EQS_Phoebe_BaseNavigation.EQS_Phoebe_BaseNavigation";
static constexpr const wchar_t* PlacementQueryPath = L"/Game/Athena/AI/Phoebe/EQS/EQS_Phoebe_SpawnAroundPOI.EQS_Phoebe_SpawnAroundPOI";
// 11.00 (CL-9603448): Epic's own bots mutator, which the Battle Royale playlists' GameplayMod_Phoebe_DM_* modifiers
// spawn (as BP_Phoebe_Mutator_DM_Solo and its siblings, children of it).
static constexpr const wchar_t* PhoebeMutatorClassPath = L"/Game/Athena/AI/Phoebe/BP_Phoebe_Mutator.BP_Phoebe_Mutator_C";
// Its child without a team size's tables, Playlist_DefaultSquad's (GameplayMod_Phoebe_DM). Its parent keeps the native
// class's bBotHostileToHumanPlayersOnly (true: the players against bots playlists'), which this one clears.
static constexpr const wchar_t* PhoebeDeathmatchMutatorClassPath = L"/Game/Athena/AI/Phoebe/BP_Phoebe_Mutator_DM.BP_Phoebe_Mutator_DM_C";
// The other mutator of the GameplayMod_Phoebe_DM modifiers (12.10's GameplayMod_Phoebe_DM and _DM_Solo list it after
// the bots mutator): the bots match's end. Its FortGameModeAthena_CheckWinConditionOnPlayerRemoval (12.00 CL-11556442
// 0x179BBC0), which RemoveFromAlivePlayers asks the game mode's mutators, ends the match once no player is left with
// bots in it.
static constexpr const wchar_t* BotsWinConditionClassPath = L"/Script/FortniteGame.FortAthenaMutator_BotsWinCondition";
// Epic's Phoebe gameplay modifiers (FortGameplayModifierItemDefinition; Mutators: the mode's bots mutator, then
// FortAthenaMutator_BotsWinCondition). Epic picked one per playlist through its own ModifierList: 12.21's
// Playlist_DefaultSolo GameplayMod_Phoebe_DM_Solo (BP_Phoebe_Mutator_DM_Solo: Solo's override table), Playlist_DefaultDuo
// GameplayMod_Phoebe_DM_Duo, Playlist_DefaultSquad GameplayMod_Phoebe_DM; 12.10 has those three. 12.21 adds Team
// Rumble's, PhoebeTR/GameplayMod_Phoebe_DM_TR (BP_Phoebe_Mutator_TR, a BP_Phoebe_Mutator_DM child with
// BP_PhoebeSpawningItemData_TR, whose pawn's controller is BP_PhoebePlayerController_TR with BT_Phoebe_TR), which no 12.21
// playlist lists yet (Playlist_Respawn_24's ModifierList is RespawnGameplayModifier and ContextTutorial only). No Phoebe
// table maps modes to modifiers (Phoebe_MutatorData has one SpawnInAir row), so the forced pick follows the playlists
// Epic gave each to: Team Rumble's tag, else the team size.
static constexpr const wchar_t* PhoebeTeamRumbleModifierPath = L"/Game/Athena/AI/PhoebeTR/GameplayMod_Phoebe_DM_TR.GameplayMod_Phoebe_DM_TR";
static constexpr const wchar_t* PhoebeSoloModifierPath = L"/Game/Athena/AI/Phoebe/GameplayMod_Phoebe_DM_Solo.GameplayMod_Phoebe_DM_Solo";
static constexpr const wchar_t* PhoebeDuoModifierPath = L"/Game/Athena/AI/Phoebe/GameplayMod_Phoebe_DM_Duo.GameplayMod_Phoebe_DM_Duo";
static constexpr const wchar_t* PhoebeSquadModifierPath = L"/Game/Athena/AI/Phoebe/GameplayMod_Phoebe_DM.GameplayMod_Phoebe_DM";
// 12.21's Team Rumble playlists (Playlist_Respawn_24: Athena.Playlist.TeamRumble, IsALargeTeamMode, Core).
static constexpr const wchar_t* TeamRumbleTagName = L"Athena.Playlist.TeamRumble";

// The Phoebe modifier Epic made for the playlist's mode, or null where the build has none of them.
static UObject* LoadForcedPhoebeModifier(UFortPlaylistAthena* Playlist)
{
    TArray<const wchar_t*> Paths;
    const FName TeamRumbleTag(TeamRumbleTagName, FNAME_Find);
    UProperty* const TagsProperty = Playlist && TeamRumbleTag != FName() ? Playlist->GetClass()->FindPropertyByName(FName(L"GameplayTagContainer", FNAME_Find)) : nullptr;
    if (TagsProperty && TagsProperty->ContainerPtrToValuePtr<FGameplayTagContainer>(Playlist)->HasTag(FGameplayTag{ TeamRumbleTag }))
    {
        Paths.Add(PhoebeTeamRumbleModifierPath);
    }
    const int32_t TeamSize = Playlist && UFortPlaylistAthena::HasMaxTeamSize() ? Playlist->MaxTeamSize : 0;
    if (TeamSize == 1)
    {
        Paths.Add(PhoebeSoloModifierPath);
    }
    else if (TeamSize == 2)
    {
        Paths.Add(PhoebeDuoModifierPath);
    }
    Paths.Add(PhoebeSquadModifierPath);
    for (const wchar_t* const Path : Paths)
    {
        if (UObject* const Modifier = StaticLoadObject(UObject::StaticClass(), nullptr, Path, nullptr, LOAD_NoWarn | LOAD_Quiet))
        {
            return Modifier;
        }
    }
    return nullptr;
}

// The modifier's Mutators (TArray<TSoftClassPtr<AFortAthenaMutator>>), loaded.
static TArray<UClass*> LoadModifierMutatorClasses(UObject* Modifier)
{
    TArray<UClass*> Classes;
    UProperty* const MutatorsProperty = Modifier ? Modifier->GetClass()->FindPropertyByName(FName(L"Mutators", FNAME_Find)) : nullptr;
    if (!MutatorsProperty)
    {
        return Classes;
    }
    for (const FSoftObjectPtr& Mutator : *MutatorsProperty->ContainerPtrToValuePtr<TArray<FSoftObjectPtr>>(Modifier))
    {
        const FString Path = Mutator.ObjectID.AssetPathName != FName() ? Mutator.ObjectID.AssetPathName.ToString() : FString();
        if (UClass* const Class = Path.Len() > 0 ? LoadObject<UClass>(nullptr, *Path, nullptr, LOAD_NoWarn | LOAD_Quiet) : nullptr)
        {
            Classes.Add(Class);
        }
    }
    return Classes;
}

// The playlists Epic gave its bots, whose AISettings (14.20: Phoebe_Default_AISettings) name the bots' AI services.
static constexpr const wchar_t* PhoebePlaylistPaths[] = { L"/Game/Athena/Playlists/Playlist_DefaultSquad.Playlist_DefaultSquad", L"/Game/Athena/Playlists/Playlist_DefaultSolo.Playlist_DefaultSolo" };

// From 13.40 the bots' loot is a service the build makes from the game mode's AISettings, the playlist's. A playlist Epic gave
// no bots names no service (14.20: Team Rumble, Marvel Takeover and Marvel Knockout have no settings, Arena's have none):
// "Creating 0 AI Services", and the forced bots' UFortAthenaAIBotEvaluator_Loot (its CachedAIServiceLoot null for good) found
// nothing to loot. The build made the services before Core's bots are settled, so they start here.
// The services only, not the settings: their goal manager would drive the mode's own creatures (AIGoalManagerBR's sharks and
// loot gatherers), and nothing of Phoebe's asks it.
static void StartPhoebeAIServices(AFortGameModeAthena* GameMode, UFortPlaylistAthena* Playlist)
{
#if WITH_SERVER_CODE
    UAthenaAIServiceManager* const Manager = UAthenaAIServiceManager::GetCurrent(GameMode->GetWorld());
    if (!Manager || !Playlist || !UFortPlaylistAthena::HasAISettings() || static_cast<TArray<UAthenaAIService*>&>(Manager->AIServices).Num() > 0)
    {
        return;
    }
    UObject* Settings = nullptr;
    for (const wchar_t* const Path : PhoebePlaylistPaths)
    {
        UFortPlaylistAthena* const BotPlaylist = Settings ? nullptr : LoadObject<UFortPlaylistAthena>(nullptr, Path, nullptr, LOAD_NoWarn | LOAD_Quiet);
        Settings = BotPlaylist ? static_cast<UObject*>(BotPlaylist->AISettings) : Settings;
    }
    const bool bStarted = Settings && Manager->StartServices(*Settings);
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s has no bot AI services, the forced bots bring %s's: %d started"), *Playlist->GetName(),
        Settings ? *Settings->GetName() : L"nobody", bStarted ? static_cast<TArray<UAthenaAIService*>&>(Manager->AIServices).Num() : 0);
#endif
}

static void CheckForBotBrainActivation(AFortGameModeAthena* GameMode)
{
    UObject* const Manager = GameMode ? GameMode->GetServerBotManager() : nullptr;
    if (Manager && UFortServerBotManagerAthena::StaticClass() && Manager->IsA(UFortServerBotManagerAthena::StaticClass()))
    {
        reinterpret_cast<UFortServerBotManagerAthena*>(Manager)->CheckForBotBrainActivation();
    }
}

UClass* AFortAthenaMutator_Bots::GetPlaylistPhoebeMutatorClass()
{
    // Not cached: the Blueprint class goes with the garbage collection after a match's map is left, and a kept pointer then
    // named another object (the next match spawned Bridge_Railing_01_C in its place).
    return LoadObject<UClass>(nullptr, PhoebeMutatorClassPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
}

void AFortAthenaMutator_Bots::RegisterTables()
{
#if WITH_SERVER_CODE
    static bool bDone = false;
    UClass* const MutatorClass = bDone ? nullptr : GetPlaylistPhoebeMutatorClass();
    UObject* const MutatorDefault = MutatorClass ? MutatorClass->GetDefaultObject(false) : nullptr;
    UProperty* const TablesProperty = MutatorDefault ? MutatorClass->FindPropertyByName(FName(L"AllPossibleOverrideTables", FNAME_Find)) : nullptr;
    UClass* const HelpersClass = TablesProperty ? FindObject<UClass>(nullptr, L"/Script/AssetRegistry.AssetRegistryHelpers") : nullptr;
    if (!HelpersClass)
    {
        return;
    }
    bDone = true;
    Reflection::FParams RegistryParams(HelpersClass->FindFunctionByName(FName(L"GetAssetRegistry", FNAME_Find)), true);
    UObject* const Registry = RegistryParams.Call(HelpersClass->GetDefaultObject()) ? RegistryParams.Take<FScriptInterface>(L"ReturnValue").GetObject() : nullptr;
    // IAssetRegistry's own functions: the object's class doesn't list its interfaces' ones.
    UFunction* const GetAssetByObjectPath = Registry ? FindObject<UFunction>(nullptr, L"/Script/AssetRegistry.AssetRegistry:GetAssetByObjectPath") : nullptr;
    UFunction* const ScanPathsSynchronous = Registry ? FindObject<UFunction>(nullptr, L"/Script/AssetRegistry.AssetRegistry:ScanPathsSynchronous") : nullptr;
    if (!GetAssetByObjectPath || !ScanPathsSynchronous)
    {
        UE_LOG(LogAthenaBots, Warning, TEXT("Phoebe: no asset registry to learn of the bots' override tables (%s), they play with the default ones"), Registry ? *Registry->GetName() : L"none");
        return;
    }
    const TArray<FSoftObjectPtr::FSoftObjectPath>& Tables = *TablesProperty->ContainerPtrToValuePtr<TArray<FSoftObjectPtr::FSoftObjectPath>>(MutatorDefault);
    const auto CountKnown = [&]()
    {
        int32_t Known = 0;
        for (const FSoftObjectPtr::FSoftObjectPath& Table : Tables)
        {
            Reflection::FParams Params(GetAssetByObjectPath, true);
            Params.Set(L"ObjectPath", Table.AssetPathName);
            // FAssetData's first member is its ObjectPath, none for an asset the registry doesn't have.
            Known += Params.Call(Registry) && *static_cast<const FName*>(Params.GetAddress(L"ReturnValue")) != FName() ? 1 : 0;
        }
        return Known;
    };
    const int32_t KnownBefore = CountKnown();
    // Not where the packages are in IoStore containers: a scan finds none there, and the cache it then saves for the next start
    // (<user folder>/FortniteGame/Intermediate/AssetRegistryCache/<hash>NoDeps.bin) is its magic and version alone, 24 bytes.
    // The next start's scan reads a name table after those (15.10 FAssetDataGatherer::Run 0x4A5CE80, no check of
    // the archive's error) and asks for memory by whatever is there: "Ran out of memory" as the world starts.
    if (KnownBefore < Tables.Num() && !FPakPlatformFile::UsesIoStore())
    {
        // Phoebe's folder: the mutator Blueprint's, with the tables below it.
        const FString MutatorPath(PhoebeMutatorClassPath);
        TArray<FString> Paths;
        Paths.Add(MutatorPath.Left(MutatorPath.Find(L"/", ESearchCase::CaseSensitive, ESearchDir::FromEnd)));
        Reflection::FParams Params(ScanPathsSynchronous, true);
        Params.Set(L"InPaths", Paths);
        Params.Call(Registry);
    }
    int32_t Known = CountKnown();
    int32_t NumLoaded = 0;
    if (Known == 0)
    {
        // 14.40: the packages are in IoStore containers. The registry answers for a loaded
        // asset first (UAssetRegistryImpl::GetAssetByObjectPath 0x48FDD20, asked by Phoebe through GetAssetDataForPath without
        // bIncludeOnlyOnDiskAssets), so the tables are loaded and kept.
        for (const FSoftObjectPtr::FSoftObjectPath& Table : Tables)
        {
            UObject* const Loaded = LoadObject<UObject>(nullptr, *Table.AssetPathName.ToString(), nullptr, LOAD_NoWarn | LOAD_Quiet);
            if (Loaded)
            {
                Loaded->AddToRoot();
                ++NumLoaded;
            }
        }
        Known = CountKnown();
    }
    UE_LOG(LogAthenaBots, Log, TEXT("Phoebe: the asset registry knows %d of the bots' %d override tables (%d before, %d loaded for it)"), Known, Tables.Num(), KnownBefore, NumLoaded);
#endif
}

IConsoleVariable* AFortAthenaMutator_Bots::FindOverrideMMRValue(IConsoleVariable** OutOverrideMMR)
{
    // 14.20 renamed Phoebe.OverrideMMR and its value to Athena.* (15.10 0x57C6D0, 0x57C740).
    static const wchar_t* const Names[][2] = { { L"Phoebe.OverrideMMR", L"Phoebe.OverrideMMRValue" }, { L"Athena.OverrideMMR", L"Athena.OverrideMMRValue" } };
    IConsoleManager& Console = IConsoleManager::Get();
    for (const auto& Name : Names)
    {
        IConsoleVariable* const OverrideMMR = Console.FindConsoleVariable(Name[0]);
        if (IConsoleVariable* const Value = OverrideMMR ? Console.FindConsoleVariable(Name[1]) : nullptr)
        {
            *OutOverrideMMR = OverrideMMR;
            return Value;
        }
    }
    *OutOverrideMMR = nullptr;
    return nullptr;
}

void AFortAthenaMutator_Bots::ApplyMatchAverageMMR(const FJsonObject* MatchOptions)
{
#if WITH_SERVER_CODE
    IConsoleVariable* OverrideMMR = nullptr;
    IConsoleVariable* const OverrideMMRValue = FindOverrideMMRValue(&OverrideMMR);
    if (!OverrideMMRValue)
    {
        return;
    }
    static bool bCoreSet = false;
    static int32_t CoreValue = 0;
    if (OverrideMMR->GetInt() != 0 && !(bCoreSet && OverrideMMRValue->GetInt() == CoreValue))
    {
        UE_LOG(LogAthenaBots, Log, TEXT("Phoebe: the match's average MMR is Phoebe.OverrideMMRValue's %d, set outside Core"), OverrideMMRValue->GetInt());
        return;
    }
    // Read only past the cvars' gate: the builds that have them (11.00 on) take matchOptionsV2's object here; earlier
    // builds' assignments are a TMap.
    FString AssignedText;
    bool bAssigned = MatchOptions && MatchOptions->TryGetStringField(FString(L"match.option.averageMMR"), AssignedText) && AssignedText.Len() > 0 && AssignedText.Len() <= 9;
    for (int32_t Index = 0; bAssigned && Index < AssignedText.Len(); ++Index)
    {
        bAssigned = FChar::IsDigit(AssignedText[Index]) || (Index == 0 && AssignedText[Index] == L'-' && AssignedText.Len() > 1);
    }
    if (bAssigned)
    {
        OverrideMMRValue->SetWithCurrentPriority(FCString::Atoi(*AssignedText));
        OverrideMMR->SetWithCurrentPriority(1);
        CoreValue = OverrideMMRValue->GetInt();
        bCoreSet = true;
        UE_LOG(LogAthenaBots, Log, TEXT("Phoebe: the match's average MMR is %d, its assignment's (match.option.averageMMR; Phoebe.OverrideMMR %d)"), CoreValue,
            OverrideMMR->GetInt());
        return;
    }
    UClass* const MutatorClass = GetPlaylistPhoebeMutatorClass();
    UObject* const MutatorDefault = MutatorClass ? MutatorClass->GetDefaultObject(false) : nullptr;
    UProperty* const SpecProperty = MutatorDefault ? MutatorClass->FindPropertyByName(FName(L"MMRSpawnSpec", FNAME_Find)) : nullptr;
    const FSoftObjectPtr* const Spec = SpecProperty ? SpecProperty->ContainerPtrToValuePtr<FSoftObjectPtr>(MutatorDefault) : nullptr;
    const FString SpecPath = Spec && Spec->ObjectID.AssetPathName != FName() ? Spec->ObjectID.AssetPathName.ToString() : FString();
    UDataTable* const Table = SpecPath.Len() > 0 ? LoadObject<UDataTable>(nullptr, *SpecPath, nullptr, LOAD_NoWarn | LOAD_Quiet) : nullptr;
    UScriptStruct* const RowStruct = Table ? static_cast<UScriptStruct*>(Table->RowStruct) : nullptr;
    UProperty* const LowProperty = RowStruct ? RowStruct->FindPropertyByName(FName(L"MMRBracketLow", FNAME_Find)) : nullptr;
    UProperty* const HighProperty = LowProperty ? RowStruct->FindPropertyByName(FName(L"MMRBracketHigh", FNAME_Find)) : nullptr;
    if (!HighProperty)
    {
        UE_LOG(LogAthenaBots, Warning, TEXT("Phoebe: no MMR brackets to pick the match's average MMR from (%s), its bots take the failsafe skill"), SpecPath.Len() > 0 ? *SpecPath : L"no MMRSpawnSpec");
        return;
    }
    // A bracket InitializeMMRInfos accepts: its low above -99999 and below its high (12.10 0x...F18AE60).
    int32_t LowestLow = 0;
    int32_t LowestHigh = 0;
    bool bFound = false;
    for (const auto& [RowName, Row] : Table->GetRowMap())
    {
        const int32_t Low = Row ? *LowProperty->ContainerPtrToValuePtr<int32_t>(Row) : 0;
        const int32_t High = Row ? *HighProperty->ContainerPtrToValuePtr<int32_t>(Row) : 0;
        if (Row && Low > -99999 && Low < High && (!bFound || Low < LowestLow))
        {
            LowestLow = Low;
            LowestHigh = High;
            bFound = true;
        }
    }
    if (!bFound)
    {
        UE_LOG(LogAthenaBots, Warning, TEXT("Phoebe: %s has no valid MMR bracket, the match's bots take the failsafe skill"), *Table->GetName());
        return;
    }
    OverrideMMRValue->SetWithCurrentPriority(LowestHigh);
    OverrideMMR->SetWithCurrentPriority(1);
    CoreValue = OverrideMMRValue->GetInt();
    bCoreSet = true;
    UE_LOG(LogAthenaBots, Log, TEXT("Phoebe: the match's average MMR is %d, the top of %s's lowest bracket (%d to %d; Phoebe.OverrideMMR %d): %s"), CoreValue, *Table->GetName(), LowestLow,
        LowestHigh, OverrideMMR->GetInt(), MatchOptions ? L"the assignment has no match.option.averageMMR" : L"no assignment");
#endif
}

bool AFortAthenaMutator_Bots::IsForced() const
{
    return ForcedMutator.Get() == this;
}

bool AFortAthenaMutator_Bots::HasForced(UWorld* World)
{
    AFortAthenaMutator_Bots* const Mutator = ForcedMutator.Get();
    return Mutator && World && reinterpret_cast<AActor*>(Mutator)->GetWorld() == World;
}

FString AFortAthenaMutator_Bots::DescribeSpawningInfos() const
{
#if WITH_SERVER_CODE
    // The spawning update's gate (11.01 CL-9728272 0x13F6DF0): assigned players, spawning infos, and as many bots in them
    // as the mutator wants (0x13F24C0: the playlist's MaxPlayers less the assigned players).
    const int32_t AssignedPlayers = Finder::ResolvePhoebeInitializeMMRInfosLive()
        ? *reinterpret_cast<const int32_t*>(reinterpret_cast<const uint8_t*>(this) + Natives::AFortAthenaMutator_Bots_AssignedPlayersOffset) : -1;
    const int32_t Infos = Member_CachedMMRSpawningInfo.IsAvailable() && FMMRSpawningBotsRuntimeInfo::HasELOSpawningInfos() ? CachedMMRSpawningInfo.ELOSpawningInfos.Num() : -1;
    UWorld* const World = GetWorld();
    AFortGameStateAthena* const GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    UFortPlaylistAthena* const Playlist = GameState && AFortGameStateAthena::HasCurrentPlaylist() ? GameState->GetCurrentPlaylist() : nullptr;
    const int32_t MaxPlayers = Playlist && UFortPlaylistAthena::HasMaxPlayers() ? static_cast<int32_t>(Playlist->MaxPlayers) : 0;
    const FString Name = Playlist ? Playlist->PlaylistNameText() : FString(L"no playlist");
    if (AssignedPlayers == 0)
    {
        return FString::Printf(L"spawns no bots on %s: the match has no assigned players", *Name);
    }
    if (Infos == 0)
    {
        return FString::Printf(L"spawns no bots on %s: it has no spawning infos", *Name);
    }
    if (!Playlist || MaxPlayers <= AssignedPlayers)
    {
        return FString::Printf(L"spawns no bots on %s: %d assigned player(s) fill its %d places", *Name, AssignedPlayers, MaxPlayers);
    }
    return FString::Printf(L"will spawn %d bots on %s (its %d places less %d assigned player(s), %d spawning info(s))", MaxPlayers - FMath::Max(AssignedPlayers, 0), *Name, MaxPlayers,
        AssignedPlayers, Infos);
#else
    return FString();
#endif
}

#if WITH_SERVER_CODE
// In a Knockout a player without Fill keeps their team (UFortServerBotManagerAthena::PickNextBotTeam), whose open places no
// other team of the bracket has room for: the bots brought for them sat the first round out. The build's own limit
// (Phoebe.MaxSpawnAmount; 15.21 0x226B880, which counts the wanted bots once, after the mutator's BeginPlay) leaves them out.
// 0, its default, is no limit.
static void LimitBotsToOpenPlaces(AFortGameModeAthena* GameMode, UFortPlaylistAthena* Playlist)
{
    IConsoleVariable* const MaxSpawnAmount = Natives::IConsoleManager_Singleton ? IConsoleManager::Get().FindConsoleVariable(L"Phoebe.MaxSpawnAmount") : nullptr;
    const FCoreAthenaBotManager* const BotManager = FCoreAthenaBotManager::Get();
    if (!MaxSpawnAmount || !BotManager)
    {
        return;
    }
    static bool bLimited = false;
    int32_t Limit = 0;
    if (Playlist && UFortPlaylistAthena::HasTeamSizes() && Playlist->MaxTeamSize > 1 && Playlist->MaxTeamSize <= Playlist->MaxSquadSize
        && Playlist->MaxTeamCount * Playlist->MaxTeamSize <= Playlist->MaxPlayers && AFortAthenaMutator_Cobalt::GetCurrent(GameMode))
    {
        TMap<uint8_t, int32_t> Reserved;
        TSet<uint8_t> KeptTeams;
        int32_t OpenPlaces = Playlist->MaxTeamCount * Playlist->MaxTeamSize;
        for (const TPair<uint8_t, FString>& Reservation : GameMode->GetTeamReservations())
        {
            ++Reserved.FindOrAdd(Reservation.Key);
            --OpenPlaces;
            if (BotManager->GetSettings().NoFillAccounts.Contains(Reservation.Value))
            {
                KeptTeams.Add(Reservation.Key);
            }
        }
        int32_t KeptPlaces = 0;
        for (const uint8_t Team : KeptTeams)
        {
            KeptPlaces += FMath::Max(Playlist->MaxTeamSize - Reserved.FindOrAdd(Team), 0);
        }
        if (KeptPlaces > 0)
        {
            Limit = FMath::Max(OpenPlaces - KeptPlaces, 1);
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %d at most on %s, %d place(s) stay open on the teams of players without Fill"), Limit, *Playlist->GetName(), KeptPlaces);
        }
    }
    if (Limit > 0 || bLimited)
    {
        MaxSpawnAmount->Set(Limit, ECVF_SetByCode);
        bLimited = Limit > 0;
    }
}
#endif

AFortAthenaMutator_Bots* AFortAthenaMutator_Bots::SpawnPhoebeMutator(AFortGameModeAthena* GameMode, int32_t NumBots)
{
#if WITH_SERVER_CODE
    if (!GameMode || NumBots <= 0 || !IsAvailable() || !UFortAthenaMutator_PlayerBotSpawningPolicyData::IsAvailable() || !AFortAthenaMutator_SpawningPolicyEQS::StaticClass())
    {
        return nullptr;
    }
    // A build whose playlists carry Phoebe (11.00+) has Epic's mutator Blueprint, with its own spawning data, skill sets
    // and tables: that one is placed, as a playlist's modifier would place it. Its count is Epic's (the spawning tables
    // fill the match up to the playlist's MaxPlayers), so NumBots isn't applied.
    if (UClass* PlaylistMutatorClass = GetPlaylistPhoebeMutatorClass())
    {
        FTransform SpawnTransform;
        SpawnTransform.Rotation.W = 1.0f;
        // Owned by the game state, as a playlist modifier's mutators are (11.00 0x1721C70 spawns them with it as owner):
        // the spawning policy's BeginPlay (0x13E1330) registers the mutator with its Owner's (+0xE0) mutator list.
        // With none it isn't registered there.
        UWorld* World = GameMode->GetWorld();
        AActor* GameState = World ? reinterpret_cast<AActor*>(World->GetGameState()) : nullptr;
        AFortGameStateAthena* const AthenaState = Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(GameState));
        UFortPlaylistAthena* const Playlist = AthenaState && AFortGameStateAthena::HasCurrentPlaylist() ? AthenaState->GetCurrentPlaylist() : nullptr;
        // The mode's modifier's mutators, as its playlist would place them: its bots mutator, and the others after it.
        UObject* const Modifier = LoadForcedPhoebeModifier(Playlist);
        TArray<UClass*> OtherMutatorClasses;
        bool bModifierBots = false;
        for (UClass* const Class : LoadModifierMutatorClasses(Modifier))
        {
            if (!bModifierBots && Class->IsChildOf(StaticClass()))
            {
                PlaylistMutatorClass = Class;
                bModifierBots = true;
            }
            else
            {
                OtherMutatorClasses.Add(Class);
            }
        }
        if (!bModifierBots)
        {
            if (UClass* DeathmatchMutatorClass = LoadObject<UClass>(nullptr, PhoebeDeathmatchMutatorClassPath, nullptr, LOAD_NoWarn | LOAD_Quiet))
            {
                PlaylistMutatorClass = DeathmatchMutatorClass;
            }
            OtherMutatorClasses.Reset();
            if (UClass* const WinConditionClass = FindObject<UClass>(nullptr, BotsWinConditionClassPath))
            {
                OtherMutatorClasses.Add(WinConditionClass);
            }
        }
        // Before the mutator's BeginPlay, whose bot manager looks for the loot service (StartBotMutatorServices).
        StartPhoebeAIServices(GameMode, Playlist);
        LimitBotsToOpenPlaces(GameMode, Playlist);
        AFortAthenaMutator_Bots* Mutator = Cast<AFortAthenaMutator_Bots>(UGameplayStatics::BeginDeferredActorSpawnFromClass(GameMode, PlaylistMutatorClass, SpawnTransform,
            ESpawnActorCollisionHandlingMethod::AlwaysSpawn, GameState));
        if (!Mutator)
        {
            UE_LOG(LogAthenaBots, Error, TEXT("Battle Royale bots: %s didn't spawn"), *PlaylistMutatorClass->GetName());
            return nullptr;
        }
        // Before its BeginPlay, which hands it to the server bot manager (SetBotMutator).
        ForcedMutator = TWeakObjectPtr<AFortAthenaMutator_Bots>(Mutator);
        UGameplayStatics::FinishSpawningActor(Mutator, SpawnTransform);
        // Handed to the spawning policy manager here if it is already up; else as the game mode spawns it
        // (AFortGameModeAthena::CreateSpawningPolicyManager), which the mutator's BeginPlay may only reach after this.
        AFortAthenaSpawningPolicyManager* PolicyManager = static_cast<AFortAthenaSpawningPolicyManager*>(GameMode->GetSpawningPolicyManager());
        RegisterForcedMutatorWith(PolicyManager);
        // The game mode is another of those observers (11.01 CL-9728272 0x12D0080, into its mutator list component): it asks
        // the mutators of its list, ShouldPauseWarmupTime among the rest, which holds the warmup while the bots spawn.
        TArray<UObject*>* const ModeMutators = GameMode->GetGameplayMutatorList();
        if (ModeMutators)
        {
            ModeMutators->AddUnique(reinterpret_cast<UObject*>(Mutator));
        }
        // The modifier's win condition with it (CoreV2 #1039): forced without it, on a playlist Epic gave no bots (12.00's
        // Arena, Playlist_ShowdownAlt_*, whose ModifierList is ShowdownAbilityModifier only), no mutator ended the match
        // once the players were out or the bots were.
        // Not on a playlist that respawns its players (CoreV2 #1099): FortAthenaMutator_BotsWinCondition (12.21
        // 0x...5F0E2150, asked by RemoveFromAlivePlayers) ends the match once no human is left, and on 12.21's
        // Playlist_Rumble_Op (InfiniteRespawnExceptStorm) the only human's storm death ended it at 33 of 150 with them
        // placed first. Epic's Team Rumble modifier lists it too, for matches full of humans; a respawn playlist is won by
        // its own mutators (MutatorControlledGoalScore), so Core's forced bots leave the end to them.
        UFortPlaylistAthena* const RespawnPlaylist = Playlist && UFortPlaylistAthena::HasRespawnType() ? Playlist : nullptr;
        const bool bPlaylistRespawns = RespawnPlaylist && RespawnPlaylist->RespawnType != EAthenaRespawnType::GetNone();
        for (UClass* const OtherClass : OtherMutatorClasses)
        {
            const bool bWinCondition = OtherClass->GetName() == FString(L"FortAthenaMutator_BotsWinCondition");
            // Impossible Escape ends by its own mutator too.
            if (bWinCondition && AFortAthenaMutator_Daybreak::GetCurrent())
            {
                continue;
            }
            if (bWinCondition && bPlaylistRespawns)
            {
                UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: Core's forced Phoebe leaves out %s: %s respawns its players, its own mutators end the match"), *OtherClass->GetName(),
                    *Playlist->GetName());
                continue;
            }
            if (UGameplayStatics::GetAllActorsOfClass(GameMode, OtherClass).Num() > 0)
            {
                continue;
            }
            AActor* const Other = UGameplayStatics::BeginDeferredActorSpawnFromClass(GameMode, OtherClass, SpawnTransform, ESpawnActorCollisionHandlingMethod::AlwaysSpawn, GameState);
            if (Other)
            {
                UGameplayStatics::FinishSpawningActor(Other, SpawnTransform);
                if (ModeMutators)
                {
                    ModeMutators->AddUnique(reinterpret_cast<UObject*>(Other));
                }
            }
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: Core's forced Phoebe comes with %s, as %s's mutators do"),
                Other ? *Other->GetName() : *FString::Printf(L"no %s (it didn't spawn)", *OtherClass->GetName()), Modifier ? *Modifier->GetName() : L"GameplayMod_Phoebe_DM");
        }
        UObject* Manager = GameMode->GetServerBotManager();
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: Core's forced %s %s; the game mode's server bot manager is %s, its spawning policy manager %s (%d polic%s)"),
            *Mutator->GetName(), *Mutator->DescribeSpawningInfos(),
            Manager ? *Manager->GetName() : L"none",
            PolicyManager ? *reinterpret_cast<UObject*>(PolicyManager)->GetName() : L"none", PolicyManager ? PolicyManager->SpawningPolicyMutatorList.Num() : 0,
            PolicyManager && PolicyManager->SpawningPolicyMutatorList.Num() == 1 ? L"y" : L"ies");
        return Mutator;
    }

    UClass* ManagerClass = LoadObject<UClass>(nullptr, PhoebeManagerClassPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
    UClass* PawnClass = LoadObject<UClass>(nullptr, PhoebePawnClassPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
    UObject* BaseQuery = StaticLoadObject(UEnvQuery::StaticClass(), nullptr, BaseQueryPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
    UObject* PlacementQuery = StaticLoadObject(UEnvQuery::StaticClass(), nullptr, PlacementQueryPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
    if (!ManagerClass || !PawnClass || !BaseQuery || !PlacementQuery)
    {
        UE_LOG(LogAthenaBots, Error, TEXT("Battle Royale bots: Phoebe's assets didn't load (manager %s, pawn %s, base query %s, placement query %s), so the match has no native bots"),
            (ManagerClass != nullptr) ? TEXT("true") : TEXT("false"), (PawnClass != nullptr) ? TEXT("true") : TEXT("false"), (BaseQuery != nullptr) ? TEXT("true") : TEXT("false"), (PlacementQuery != nullptr) ? TEXT("true") : TEXT("false"));
        return nullptr;
    }

    // Deferred, so the items are in place before its BeginPlay counts them and has the game mode make the manager.
    FTransform SpawnTransform;
    SpawnTransform.Rotation.W = 1.0f;
    AFortAthenaMutator_Bots* Mutator = Cast<AFortAthenaMutator_Bots>(UGameplayStatics::BeginDeferredActorSpawnFromClass(GameMode, StaticClass(), SpawnTransform,
        ESpawnActorCollisionHandlingMethod::AlwaysSpawn));
    if (!Mutator)
    {
        UE_LOG(LogAthenaBots, Error, TEXT("Battle Royale bots: the bots mutator didn't spawn"));
        return nullptr;
    }
    UFortAthenaMutator_PlayerBotSpawningPolicyData* Item = NewObject<UFortAthenaMutator_PlayerBotSpawningPolicyData>(Mutator, UFortAthenaMutator_PlayerBotSpawningPolicyData::StaticClass());
    if (Item)
    {
        Item->NumItemsToSpawn.Value = static_cast<float>(NumBots);
        Item->GetMember_ItemPlacementQuery().SetPath(PlacementQuery->GetPathName());
        Item->PlayerBotPawn = PawnClass;
        Mutator->BotSpawningDataItems.Add(Item);
    }
    Mutator->ServerBotManagerClass = ManagerClass;
    if (AFortGameModeAthena::HasServerBotManagerClass() && !GameMode->ServerBotManagerClass)
    {
        GameMode->ServerBotManagerClass = ManagerClass;
    }
    Mutator->GetMember_BasePlacementQuery().SetPath(BaseQuery->GetPathName());
    UGameplayStatics::FinishSpawningActor(Mutator, SpawnTransform);
    UObject* Manager = GameMode->GetServerBotManager();
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s spawns Phoebe (%s, %d bots at most, from game phase %d); the game mode's server bot manager is %s"), *Mutator->GetName(),
        *PawnClass->GetName(), NumBots, static_cast<int32_t>(Mutator->GamePhaseToStartSpawning), Manager ? *Manager->GetName() : L"none");
    return Mutator;
#else
    return nullptr;
#endif
}

void AFortAthenaMutator_Bots::RegisterForcedMutatorWith(AFortAthenaSpawningPolicyManager* PolicyManager)
{
#if WITH_SERVER_CODE
    // The spawning policy manager learns of mutators from the game state (IGameplayMutatorObserverInterface): as each
    // registers, and, as the manager registers itself in its BeginPlay (11.31 CL-10800459 0x14DCD30 -> 0x1BC8610), by a
    // replay of the active playlist modifiers' mutators only (AFortGameStateAthena 0x19C6210: its +0xBE0 array). The forced
    // one isn't a modifier's, and the manager is spawned with the server bot manager, from the mutator's own BeginPlay,
    // after the mutator registered: it never reached SpawningPolicyMutatorList, its spawning update never ran and no bot
    // spawned (#990, 11.31 Battle Lab and Gun Game). So it is handed over as the manager's OnGameplayMutatorRegistered
    // (11.00 0x12A9CA0, 11.31 0x14F6BE0) does: into SpawningPolicyMutatorList, its tick on with the first.
    AFortAthenaMutator_Bots* const Mutator = ForcedMutator.Get();
    // The pointer outlives its match until a garbage collection: a later match's manager takes only its own world's.
    if (!PolicyManager || !Mutator || Mutator->GetWorld() != reinterpret_cast<AActor*>(PolicyManager)->GetWorld()
        || PolicyManager->SpawningPolicyMutatorList.Contains(reinterpret_cast<UObject*>(Mutator)))
    {
        return;
    }
    if (PolicyManager->SpawningPolicyMutatorList.Num() == 0)
    {
        reinterpret_cast<AActor*>(PolicyManager)->SetActorTickEnabled(true);
    }
    PolicyManager->SpawningPolicyMutatorList.Add(reinterpret_cast<UObject*>(Mutator));
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: Core's forced %s joins %s's spawning policies (%d now)"), *reinterpret_cast<UObject*>(Mutator)->GetName(),
        *reinterpret_cast<UObject*>(PolicyManager)->GetName(), PolicyManager->SpawningPolicyMutatorList.Num());
#endif
}

void AFortAthenaMutator_Bots::HookWarmupUnpause()
{
    UClass* BotsClass = StaticClass();
    if (!BotsClass || !AFortGameModeAthena::HasServerBotManager() || !Finder::ResolvePhoebeWarmupUnpauseLive(AFortGameModeAthena::ServerBotManagerOffset()))
    {
        return;
    }
    const int32_t Index = Natives::AFortAthenaMutator_Bots_OnAllBotsSpawnedIndex;
    void* const Original = (*reinterpret_cast<void***>(BotsClass->GetDefaultObject(false)))[Index];
    OnAllBotsSpawnedOG = reinterpret_cast<decltype(OnAllBotsSpawnedOG)>(Original);
    // Its Blueprints (BP_Phoebe_Mutator_C, the playlists' BP_Phoebe_Mutator_DM_*) are built on this native class's vtable;
    // native subclasses with their own vtable that keep the slot get the restore too.
    int32_t Restored = 0;
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* Class = *It;
        UObject* ClassDefault = Class->IsChildOf(BotsClass) ? Class->GetDefaultObject(false) : nullptr;
        void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (VTable && VTable[Index] == Original)
        {
            Restored += Hooks::SwapVTable(L"AFortAthenaMutator_Bots::OnAllBotsSpawned", VTable, Index, reinterpret_cast<void*>(&OnAllBotsSpawnedHK)) ? 1 : 0;
        }
    }
    Hooks::RedirectAddress(L"AFortAthenaMutator_Bots::UnpauseWarmupFailSafe", Natives::AFortAthenaMutator_Bots_UnpauseWarmupFailSafeBinding, reinterpret_cast<void*>(&UnpauseWarmupFailSafeHK));
    for (uint8_t* const Call : Natives::AFortAthenaMutator_Bots_SpawningDoneCalls)
    {
        if (Call)
        {
            Hooks::RedirectCall(L"AFortAthenaMutator_Bots's spawning update (no bots to spawn)", Call, reinterpret_cast<void*>(&SpawningDoneCall));
        }
    }
    UE_LOG(LogAthenaBots, Log, TEXT("Finder: AFortAthenaMutator_Bots::OnAllBotsSpawned restored in %d classes, UnpauseWarmupFailSafe's binding redirected"), Restored);
    static UClass* const BotControllerClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortAthenaAIBotController");
    UProperty* const BehaviorTree = BotControllerClass ? BotControllerClass->FindPropertyByName(FName(L"BehaviorTree", FNAME_Find)) : nullptr;
    Finder::ResolveBotBrainActivationLive(BehaviorTree ? BehaviorTree->GetOffset_ForInternal() : -1);
}

void AFortAthenaMutator_Bots::OnAllBotsSpawnedHK(AFortAthenaMutator_Bots* This)
{
    OnAllBotsSpawnedOG(This);
#if WITH_SERVER_CODE
    const bool bAllSpawned = *(reinterpret_cast<const uint8_t*>(This) + Natives::AFortAthenaMutator_Bots_AllBotsSpawnedOffset) != 0;
    UWorld* World = bAllSpawned ? This->GetWorld() : nullptr;
    if (AFortGameModeAthena* GameMode = World ? Cast<AFortGameModeAthena>(reinterpret_cast<UObject*>(World->GetAuthGameMode())) : nullptr)
    {
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s has all its bots, the warmup goes on%s"), *reinterpret_cast<UObject*>(This)->GetName(), *GameMode->DescribeTeamXPlayersLeft());
        GameMode->UnPauseWarmup();
        CheckForBotBrainActivation(GameMode);
    }
#endif
}

UBotELOSpawningInfo* AFortAthenaMutator_Bots::GetSpawningInfoBeingSpawned() const
{
    if (!Member_NextSpawnTime.IsAvailable() || !Member_CachedMMRSpawningInfo.IsAvailable() || !FMMRSpawningBotsRuntimeInfo::HasELOSpawningInfos() || !UBotELOSpawningInfo::IsAvailable())
    {
        return nullptr;
    }
    // The infos share one item, so one spawn delay: the latest time is this update's. An info it tried first and had nothing
    // queued for has the same time, so of equal ones the last in the update's order.
    const FNextSpawnTimeMap& NextSpawnTime = Reflection::AccessMember<FNextSpawnTimeMap>(this, Member_NextSpawnTime);
    UBotELOSpawningInfo* Info = nullptr;
    float LatestTime = 0.0f;
    for (UObject* const Object : CachedMMRSpawningInfo.ELOSpawningInfos)
    {
        UBotELOSpawningInfo* const Candidate = Cast<UBotELOSpawningInfo>(Object);
        const float* const Time = Candidate ? NextSpawnTime.Find(Candidate) : nullptr;
        if (Time && (!Info || *Time >= LatestTime))
        {
            Info = Candidate;
            LatestTime = *Time;
        }
    }
    return Info;
}

void AFortAthenaMutator_Bots::OnBotSpawnedBySpawnAI(AFortAthenaAIBotController* LastPlayerBot)
{
#if WITH_SERVER_CODE
    // OnAllBotsSpawned compares the bots wanted with the manager's own (registered in the controller's BeginPlay) itself.
    const auto AllBotsSpawned = [](const AFortAthenaMutator_Bots* Mutator)
    {
        return *(reinterpret_cast<const uint8_t*>(Mutator) + Natives::AFortAthenaMutator_Bots_AllBotsSpawnedOffset) != 0;
    };
    UWorld* const World = OnAllBotsSpawnedOG && Natives::AFortAthenaMutator_Bots_AllBotsSpawnedOffset > 0 ? GetWorld() : nullptr;
    // A henchman's spawn finds a player bot that was here before, not always the same one (PlayerBots loses the dead).
    static TArray<TWeakObjectPtr<AFortAthenaAIBotController>> SeenBots;
    const TWeakObjectPtr<AFortAthenaAIBotController> WeakBot(LastPlayerBot && !SeenBots.Contains(TWeakObjectPtr<AFortAthenaAIBotController>(LastPlayerBot)) ? LastPlayerBot : nullptr);
    // The spawning update doesn't ask the done flag (13.00 0x1EABB70), so a bot that replaces a lost one after it still
    // needs its skill.
    if (!World || (!WeakBot.Get() && AllBotsSpawned(this)))
    {
        return;
    }
    if (WeakBot.Get())
    {
        SeenBots.RemoveAll([](const TWeakObjectPtr<AFortAthenaAIBotController>& Bot) { return !Bot.IsValid(); });
        SeenBots.Add(WeakBot);
    }
    // Read now, inside the spawning update; set once SpawnAI's own skill set component has run.
    const UBotELOSpawningInfo* const Info = GetSpawningInfoBeingSpawned();
    const TOptional<float> Skill = Info ? Info->GetSkill() : TOptional<float>();
    const TWeakObjectPtr<AFortAthenaMutator_Bots> WeakThis(this);
    World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda([WeakThis, WeakBot, Skill, AllBotsSpawned]()
    {
        AFortAthenaAIBotController* const Controller = WeakBot.Get();
        if (Controller && Controller->IsAnAthenaGameParticipant() && Skill.IsSet() && Skill.GetValue() > 0.0f)
        {
            Controller->OverrideSkill(Skill.GetValue());
        }
        else if (Controller)
        {
            static int32_t Logged = 0;
            if (Logged < 5)
            {
                ++Logged;
                UE_LOG(LogAthenaBots, Log, TEXT("Phoebe: %s keeps its spawner data's skill (MMR bracket's %.0f)"), *reinterpret_cast<UObject*>(Controller)->GetName(), Skill.IsSet() ? Skill.GetValue() : -1.0f);
            }
        }
        AFortAthenaMutator_Bots* const Mutator = WeakThis.Get();
        if (Mutator && !AllBotsSpawned(Mutator))
        {
            OnAllBotsSpawnedHK(Mutator);
        }
    }));
#endif
}

void AFortAthenaMutator_Bots::SpawningDoneCall(AFortAthenaMutator_Bots* This)
{
    Natives::AFortAthenaMutator_Bots_SpawningDone(This);
#if WITH_SERVER_CODE
    UWorld* const World = This->GetWorld();
    if (AFortGameModeAthena* const GameMode = World ? Cast<AFortGameModeAthena>(reinterpret_cast<UObject*>(World->GetAuthGameMode())) : nullptr)
    {
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s has no bots to spawn, the warmup goes on"), *reinterpret_cast<UObject*>(This)->GetName());
        GameMode->UnPauseWarmup();
        CheckForBotBrainActivation(GameMode);
    }
#endif
}

void AFortAthenaMutator_Bots::UnpauseWarmupFailSafeHK(AFortAthenaMutator_Bots* This)
{
    // Best guess: once OnAllBotsSpawned has marked the spawning done the fail safe has nothing left to do, as if its timer
    // had been cleared there (21.40 keeps UnpauseWarmupFailSafeTimerHandle beside OnAllBotsSpawned; 11.00 clears it
    // nowhere). Clearing the handle (+0x560) from OnAllBotsSpawned was tried: it was already 0 there and the timer still
    // fired 60 s after the warmup began, so the done flag is asked here instead.
    if (*(reinterpret_cast<const uint8_t*>(This) + Natives::AFortAthenaMutator_Bots_AllBotsSpawnedOffset) != 0)
    {
        return;
    }
    Natives::AFortAthenaMutator_Bots_UnpauseWarmupFailSafe(This);
#if WITH_SERVER_CODE
    UWorld* World = This->GetWorld();
    if (AFortGameModeAthena* GameMode = World ? Cast<AFortGameModeAthena>(reinterpret_cast<UObject*>(World->GetAuthGameMode())) : nullptr)
    {
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s's fail safe ends the warmup's wait for bots"), *reinterpret_cast<UObject*>(This)->GetName());
        GameMode->UnPauseWarmup();
        CheckForBotBrainActivation(GameMode);
    }
#endif
}
