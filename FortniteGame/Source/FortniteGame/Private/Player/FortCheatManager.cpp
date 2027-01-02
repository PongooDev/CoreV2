#include "pch.h"
#include "Player/FortCheatManager.h"
#include "Abilities/GameplayAbility.h"
#include "AbilitySystemBlueprintLibrary.h"
#include "AbilitySystemComponent.h"
#include "AI/FortAIDirector.h"
#include "AI/FortAIEncounterInfo.h"
#include "AI/Navigation/NavigationSystem.h"
#include "Algo/Sort.h"
#include "Athena/AI/AthenaNavSystem.h"
#include "Athena/AI/FortAthenaAIBotController.h"
#include "Athena/AI/FortAthenaAIBotCustomizationData.h"
#include "Athena/AI/FortAthenaAISpawnerData.h"
#include "Athena/AI/FortServerBotManagerAthena.h"
#include "Athena/AthenaBigBaseWall.h"
#include "Athena/AthenaFillFloor.h"
#include "Athena/AthenaMarkerComponent.h"
#include "Athena/FortAthenaExitCraft.h"
#include "Athena/FortAthenaMapInfo.h"
#include "Athena/FortAthenaVehicle.h"
#include "Athena/FortControllerComponent_IndicatedActorManagement.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortHoagieVehicle.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerPawnAthena.h"
#include "Athena/FortPlaylistAthena.h"
#include "Athena/Mutators/FortAthenaMutator_Barrier.h"
#include "Athena/Mutators/FortAthenaMutator_Bots.h"
#include "Athena/Mutators/FortAthenaMutator_Fill.h"
#include "Athena/Mutators/FortAthenaMutator_SpawningPolicyData.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Athena/LivingWorld/FortAthenaLivingWorldManager.h"
#include "Athena/FortSafeZoneIndicator.h"
#include "Building/BuildingFoundation.h"
#include "Building/BuildingSMActor.h"
#include "Building/BuildingTrap.h"
#include "Camera/PlayerCameraManager.h"
#include "Creative/FortActorOptionsComponent.h"
#include "Engine/AssetManager.h"
#include "Engine/CollisionProfile.h"
#include "Engine/Console.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "FortAssetManager.h"
#include "FortGameData.h"
#include "STW/GameDataSTW.h"
#include "FortGameState.h"
#include "FortKismetLibrary.h"
#include "FortPlaylistUserOptions.h"
#include "FortMissionTimerComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/PrimitiveComponent.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Controller.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/Pawn.h"
#include "Items/FortInventory.h"
#include "Items/FortItem.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Kismet/KismetTextLibrary.h"
#include "Items/FortItemDefinition.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Natives.h"
#include "Finder.h"
#include "FortGlobals.h"
#include "Hooks.h"
#include "ObjectLayout.h"
#include "GameThread.h"
#include "GameplayEffect.h"
#include "HAL/PlatformFilemanager.h"
#include "HAL/ThreadHeartBeat.h"
#include "HAL/UnrealMemory.h"
#include "IPlatformFilePak.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/Char.h"
#include "Misc/CommandLine.h"
#include "Misc/CString.h"
#include "Misc/Optional.h"
#include "Misc/Parse.h"
#if WITH_SERVER_CODE
#include "FortDagwoodVehicle.h"
#endif
#include "Minigame/FortMinigame.h"
#include "Missions/FortMission.h"
#include "Missions/FortMissionForceSuccessParams.h"
#include "Missions/FortMissionInfo.h"
#include "Missions/FortMissionLibrary.h"
#include "Missions/FortMissionManager.h"
#include "Missions/FortObjectiveBase.h"
#include "Pawns/FortAIPawn.h"
#include "Pawns/FortPawn.h"
#include "Pawns/FortPlayerPawn.h"
#include "Player/ChildCheatManager.h"
#include "Player/FortCheatManagerMissions.h"
#include "Player/FortCheatManagerSTW.h"
#include "Player/FortCheatManager_Quests.h"
#include "Player/FortControllerComponent_Collections.h"
#include "Player/FortControllerComponent_InventoryService.h"
#include "Player/FortControllerComponent_TransientQuests.h"
#include "Player/FortPlayerController.h"
#include "Player/FortPlayerState.h"
#include "Quests/FortQuestManager.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "Templates/Sorting.h"
#include "Templates/UnrealTemplate.h"
#include "Templates/ValueOrError.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"
#include "UObject/WeakObjectPtr.h"
#include "Vehicles/FortCharacterVehicle.h"
#include "Weapons/FortWeapon.h"
#include "Templates/Tuple.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortCheat, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortCheat)

DEFINE_LOG_CATEGORY_STATIC(LogFortCheats, Log, All);

namespace
{
    // An asset the asset manager lists for a primary asset type, not loaded.
    struct FCheatAsset
    {
        FString Path;
        FString Name;
        // The asset's class name (AthenaDanceItemDefinition), where the asset registry gave one.
        FString Class;
    };
}

// Lower case without spaces, underscores or quotes, so "Proximity Mine" finds G_Generic_ProximityMines.
static FString Simplified(const FString& Text)
{
    FString Result;
    for (int32_t Index = 0; Index < Text.Len(); ++Index)
    {
        const wchar_t Char = Text[Index];
        if (Char != L' ' && Char != L'_' && Char != L'"' && Char != L'\'')
        {
            Result.AppendChar(FChar::ToLower(Char));
        }
    }
    return Result;
}

static bool IsAthenaAsset(const FCheatAsset& Asset)
{
    return Asset.Path.ToLower().Contains(TEXT("/athena/"), ESearchCase::CaseSensitive);
}

// Every asset of the primary asset types (DefaultGame.ini's PrimaryAssetTypesToScan: "Weapon", "Ammo", "Trap",
// "Gadget", "Ingredient", "Food", "WorldItem"...).
static TArray<FCheatAsset> ListAssets(const TArray<const wchar_t*>& PrimaryAssetTypes)
{
    TArray<FCheatAsset> Assets;
    UAssetManager* Manager = GEngine ? static_cast<UAssetManager*>(GEngine->AssetManager) : nullptr;
    for (const wchar_t* Type : PrimaryAssetTypes)
    {
        TArray<FAssetData> AssetDataList;
        if (!Manager || !Manager->GetPrimaryAssetDataList(FName(Type), AssetDataList))
        {
            continue;
        }
        for (int32_t Index = 0; Index < AssetDataList.Num(); ++Index)
        {
            const FAssetData& AssetData = AssetDataList[Index];
            Assets.Add({ AssetData.ObjectPath.ToString(), AssetData.AssetName.ToString(), AssetData.AssetClass.ToString() });
        }
    }
    return Assets;
}

// The asset a cheat's item name means: its exact name or path, the name without its prefix (WID_, TID_, G_...), or a
// part of it, this game's items (Battle Royale's /Athena/ ones or Save the World's) and the shortest name first.
static const FCheatAsset* FindAsset(const TArray<FCheatAsset>& Assets, const FString& Query, bool bBattleRoyale)
{
    int32_t First = 0;
    int32_t Last = Query.Len();
    while (First < Last && (Query[First] == L' ' || Query[First] == L'"'))
    {
        ++First;
    }
    while (Last > First && (Query[Last - 1] == L' ' || Query[Last - 1] == L'"'))
    {
        --Last;
    }
    const FString Trimmed = Query.Mid(First, Last - First);
    const FString Wanted = Trimmed.ToLower();
    const FString WantedSimplified = Simplified(Trimmed);
    if (WantedSimplified.IsEmpty())
    {
        return nullptr;
    }

    const FCheatAsset* Best = nullptr;
    int32_t BestScore = 0;
    for (const FCheatAsset& Asset : Assets)
    {
        const FString Name = Asset.Name.ToLower();
        int32_t Score = 0;
        if (Name.Equals(Wanted) || Asset.Path.ToLower().Equals(Wanted))
        {
            Score = 6;
        }
        else if (Name.Len() > Wanted.Len() && Name.EndsWith(*Wanted, ESearchCase::CaseSensitive) && Name[Name.Len() - Wanted.Len() - 1] == L'_')
        {
            Score = 4;
        }
        else if (Wanted.Contains(TEXT("/"), ESearchCase::CaseSensitive) && Asset.Path.ToLower().Contains(Wanted, ESearchCase::CaseSensitive))
        {
            // Part of a path (#169): "consumables/shields/athena_shields".
            Score = 3;
        }
        else if (Simplified(Asset.Name).Contains(WantedSimplified, ESearchCase::CaseSensitive))
        {
            Score = 2;
        }
        if (Score == 0)
        {
            continue;
        }
        Score += IsAthenaAsset(Asset) == bBattleRoyale ? 1 : 0;
        if (Score > BestScore || (Score == BestScore && Asset.Name.Len() < Best->Name.Len()))
        {
            Best = &Asset;
            BestScore = Score;
        }
    }
    return Best;
}

template <typename T>
static T* LoadAsset(FString Path)
{
    // A package path names the asset of the same name: /Game/Items/Ingredients/Ingredient_Planks.Ingredient_Planks.
    int32_t Slash = INDEX_NONE;
    if (Path.FindLastChar(L'/', Slash) && Path.Find(TEXT("."), ESearchCase::CaseSensitive, ESearchDir::FromStart, Slash) == INDEX_NONE)
    {
        Path += TEXT(".") + Path.Mid(Slash + 1);
    }
    return LoadObject<T>(nullptr, *Path);
}

static UFortWorldItemDefinition* LoadItem(const FString& Path)
{
    return LoadAsset<UFortWorldItemDefinition>(Path);
}

// A path as FModel or the file system writes it (#169): "FortniteGame/Content/Athena/Items/.../Athena_Shields.uasset"
// is /Game/Athena/Items/.../Athena_Shields. bRooted: a path without a mount point is under /Game.
static FString GamePath(FString Path, bool bRooted)
{
    Path = Path.Replace(TEXT("\\"), TEXT("/"), ESearchCase::CaseSensitive);
    for (const wchar_t* Extension : { L".uasset", L".uexp" })
    {
        if (Path.ToLower().EndsWith(Extension, ESearchCase::CaseSensitive))
        {
            Path = Path.LeftChop(static_cast<int32_t>(FCString::Strlen(Extension)));
        }
    }
    const wchar_t* const ContentFolder = TEXT("fortnitegame/content/");
    const int32_t Content = Path.ToLower().Find(ContentFolder, ESearchCase::CaseSensitive);
    if (Content != INDEX_NONE)
    {
        Path = TEXT("/Game/") + Path.Mid(Content + static_cast<int32_t>(FCString::Strlen(ContentFolder)));
    }
    else if (bRooted && !Path.IsEmpty() && Path[0] != L'/')
    {
        Path = TEXT("/Game/") + Path;
    }
    return Path;
}

// The item a cheat's name or path means (#169): a path loads; otherwise the primary asset types' items and every item
// definition already loaded (PongooDev/Core's lookup), so items the asset manager doesn't list under those types, like
// Battle Royale's Athena_Shields on some builds, are found too, and a path's part ("Consumables/Shields") matches.
static UFortWorldItemDefinition* FindItem(const TArray<const wchar_t*>& PrimaryAssetTypes, const FString& Query, bool bBattleRoyale)
{
    int32_t First = 0;
    int32_t Last = Query.Len();
    while (First < Last && (FChar::IsWhitespace(Query[First]) || Query[First] == L'"'))
    {
        ++First;
    }
    while (Last > First && (FChar::IsWhitespace(Query[Last - 1]) || Query[Last - 1] == L'"'))
    {
        --Last;
    }
    const FString Wanted = Query.Mid(First, Last - First);
    const bool bPath = Wanted.Contains(TEXT("/"), ESearchCase::CaseSensitive) || Wanted.Contains(TEXT("\\"), ESearchCase::CaseSensitive);
    if (bPath)
    {
        if (UFortWorldItemDefinition* ItemDefinition = LoadItem(GamePath(Wanted, true)))
        {
            return ItemDefinition;
        }
    }

    TArray<FCheatAsset> Assets = ListAssets(PrimaryAssetTypes);
    // Lower case, so FString's case-insensitive match is the old std::set's.
    TSet<FString> Listed;
    for (const FCheatAsset& Asset : Assets)
    {
        Listed.Add(Asset.Path.ToLower());
    }
    if (UFortWorldItemDefinition::StaticClass())
    {
        for (TObjectIterator<UFortWorldItemDefinition> It(static_cast<EObjectFlags>(RF_ClassDefaultObject | RF_ArchetypeObject)); It; ++It)
        {
            FString Path = It->GetPathName();
            bool bAlreadyListed = false;
            Listed.Add(Path.ToLower(), &bAlreadyListed);
            if (!bAlreadyListed)
            {
                Assets.Add({ MoveTemp(Path), It->GetName() });
            }
        }
    }
    const FCheatAsset* Asset = FindAsset(Assets, bPath ? GamePath(Wanted, false) : Wanted, bBattleRoyale);
    return Asset ? LoadItem(Asset->Path) : nullptr;
}
namespace
{

    // Base destruction PvP's cornerstone (no playlist of these builds plays the mode).
    class AFortPvPBaseCornerstone : public AActor
    {
        DefineUnrealClass(AFortPvPBaseCornerstone, FortniteGame)
        DefineUFunction(OnRep_bInvincible)

    public:
        DefineBitfieldUProperty(bInvincible)

        void SetInvincible(bool bNewInvincible)
        {
            bInvincible = bNewInvincible;
            if (UFunction* Function = FindStaticFunction_OnRep_bInvincible())
            {
                Reflection::FParams Params(Function);
                Params.Call(this);
            }
            ForceNetUpdate();
        }
    };

    // A building that players capture by standing near it (CapturePercentage, 0 to 1).
    class ABuildingCapturePointActor : public AActor
    {
        DefineUnrealClass(ABuildingCapturePointActor, FortniteGame)
        DefineUFunction(OnRep_ReplicatedCapturePercentage)

    public:
        DefineUProperty(float, CapturePercentage)
        DefineUProperty(float, ReplicatedCapturePercentage)

        void SetCapturePercentage(float NewCapturePercentage)
        {
            CapturePercentage = NewCapturePercentage;
            ReplicatedCapturePercentage = NewCapturePercentage;
            if (UFunction* Function = FindStaticFunction_OnRep_ReplicatedCapturePercentage())
            {
                Reflection::FParams Params(Function);
                Params.Call(this);
            }
            ForceNetUpdate();
        }
    };

    // The player-built pieces CountPlayerBuiltBuildingActors sorts by (the native cheat's four, 1.8 0x7D26D0).
    class ABuildingWall : public ABuildingSMActor
    {
        DefineUnrealClass(ABuildingWall, FortniteGame)
    };

    class ABuildingFloor : public ABuildingSMActor
    {
        DefineUnrealClass(ABuildingFloor, FortniteGame)
    };

    class ABuildingRoof : public ABuildingSMActor
    {
        DefineUnrealClass(ABuildingRoof, FortniteGame)
    };

    class ABuildingStairs : public ABuildingSMActor
    {
        DefineUnrealClass(ABuildingStairs, FortniteGame)
    };
}

// Objects of the class in the world, not class defaults or archetypes.
template <typename T>
static TArray<T*> WorldObjects(const UWorld* World)
{
    TArray<T*> Objects;
    if (!T::StaticClass())
    {
        return Objects;
    }
    for (TObjectIterator<T> It(static_cast<EObjectFlags>(RF_ClassDefaultObject | RF_ArchetypeObject)); It; ++It)
    {
        if (It->GetWorld() == World)
        {
            Objects.Add(*It);
        }
    }
    return Objects;
}

static FString Trim(const FString& Text)
{
    int32_t First = 0;
    int32_t Last = Text.Len();
    while (First < Last && FChar::IsWhitespace(Text[First]))
    {
        ++First;
    }
    while (Last > First && FChar::IsWhitespace(Text[Last - 1]))
    {
        --Last;
    }
    return Text.Mid(First, Last - First);
}

// The line's words, split at spaces and tabs.
static TArray<FString> SplitWords(const FString& Line)
{
    TArray<FString> Words;
    for (int32_t Start = 0; Start < Line.Len();)
    {
        while (Start < Line.Len() && FChar::IsWhitespace(Line[Start]))
        {
            ++Start;
        }
        int32_t End = Start;
        while (End < Line.Len() && !FChar::IsWhitespace(Line[End]))
        {
            ++End;
        }
        if (End > Start)
        {
            Words.Add(Line.Mid(Start, End - Start));
        }
        Start = End;
    }
    return Words;
}

// Classes the editor and blueprint compiler leave behind, which nothing spawns.
static bool IsLeftoverClass(const FString& Name)
{
    return Name.StartsWith(TEXT("SKEL_"), ESearchCase::CaseSensitive) || Name.StartsWith(TEXT("REINST_"), ESearchCase::CaseSensitive) ||
        Name.StartsWith(TEXT("TRASHCLASS_"), ESearchCase::CaseSensitive) || Name.StartsWith(TEXT("PLACEHOLDER-CLASS"), ESearchCase::CaseSensitive);
}

// EFortResourceType's building materials, in its order (Wood 0, Stone 1, Metal 2).
static constexpr const wchar_t* BuildMaterialNames[] = { L"Wood", L"Stone", L"Metal" };
// EFortResourceLevel has six, but the game's BuildWith takes 1 to 3 (1.9 0x7FD1F0).
static constexpr int32_t BuildWithMaxLevel = 3;

// "buildwith <material> [level]", either one or both, in either order (#155): the game's own parser (1.9 0x7FD1F0,
// 1.10 0x82B4B0) reads two words, w/wood, s/stone/b, m/metal or a level 1-3, case-insensitively, and silently ignores
// any other word. This one refuses what it can't read, so the player is told. OutMaterial and OutLevel stay -1 when not given (OutLevel is
// 0-based, as EFortResourceLevel), and OutArguments is the line in words the game's parser takes.
static bool ParseBuildWith(const FString& Arguments, int32_t& OutMaterial, int32_t& OutLevel, FString& OutArguments)
{
    OutMaterial = -1;
    OutLevel = -1;
    const TArray<FString> Words = SplitWords(Arguments);
    if (Words.Num() == 0 || Words.Num() > 2)
    {
        return false;
    }
    for (const FString& Word : Words)
    {
        const FString Lowered = Word.ToLower();
        int32_t Material = -1;
        if (Lowered.Equals(TEXT("w")) || Lowered.Equals(TEXT("wood")))
        {
            Material = 0;
        }
        else if (Lowered.Equals(TEXT("s")) || Lowered.Equals(TEXT("stone")) || Lowered.Equals(TEXT("b")) || Lowered.Equals(TEXT("brick")))
        {
            Material = 1;
        }
        else if (Lowered.Equals(TEXT("m")) || Lowered.Equals(TEXT("metal")))
        {
            Material = 2;
        }
        if (Material >= 0)
        {
            if (OutMaterial >= 0)
            {
                return false;
            }
            OutMaterial = Material;
            continue;
        }
        wchar_t* End = nullptr;
        const int32_t Level = FCString::Strtoi(*Lowered, &End, 10);
        if (!End || *End != L'\0' || Level < 1 || Level > BuildWithMaxLevel || OutLevel >= 0)
        {
            return false;
        }
        OutLevel = Level - 1;
    }
    OutArguments.Reset();
    if (OutMaterial >= 0)
    {
        OutArguments = BuildMaterialNames[OutMaterial];
    }
    if (OutLevel >= 0)
    {
        OutArguments += (OutArguments.IsEmpty() ? TEXT("") : TEXT(" ")) + FString::FromInt(OutLevel + 1);
    }
    return true;
}

// Runs the game's own BuildWith (1.9 0x7F5020) on the cheat manager's controller with Arguments: it sets the
// controller's CurrentResourceType and CurrentResourceLevel, picks the building class of that material and level for
// the piece being placed (the game state's building class lists), and brings the build tool out. False when the build
// has no BuildWith.
static bool CallGameBuildWith(UObject* CheatManager, const FString& Arguments)
{
    UFunction* Function = UFortCheatManager::FindStaticFunction_BuildWith();
    if (!Function || !CheatManager)
    {
        return false;
    }
    Reflection::FParams Params(Function);
    Params.Set(L"ResourceTypeAndOrLevel", Arguments);
    return Params.Call(CheatManager);
}

// Whether the class the controller's build tool places is of its CurrentResourceType at its CurrentResourceLevel. The
// game's BuildWith picks one from the game state's lists, or keeps the class it had when they have none (Battle
// Royale has only level 1 pieces), and the build tool then finds no piece of that level to place at all.
static bool PlacesSelectedPiece(const AFortPlayerController* PlayerController)
{
    UClass* const Class = PlayerController ? static_cast<UClass*>(PlayerController->CurrentBuildableClass) : nullptr;
    const ABuildingSMActor* const Default = Class && Class->IsChildOf(ABuildingSMActor::StaticClass()) ? Cast<ABuildingSMActor>(Class->GetDefaultObject()) : nullptr;
    return Default && static_cast<uint8_t>(Default->ResourceType) == PlayerController->CurrentResourceType && Default->CurrentBuildingLevel == PlayerController->CurrentResourceLevel;
}

// BuildWith with a level this game has no pieces of goes back to the level the controller had (PlacesSelectedPiece):
// true when it did.
static bool KeepBuildableLevel(UObject* CheatManager, AFortPlayerController* PlayerController, int32_t Level, int32_t PreviousLevel)
{
    if (Level < 0 || PreviousLevel < 0 || Level == PreviousLevel || PlacesSelectedPiece(PlayerController))
    {
        return false;
    }
    return CallGameBuildWith(CheatManager, FString::FromInt(PreviousLevel + 1));
}

// "cheat buildwith" (#155): the level each player's last buildwith chose (0-based). Save the World builds a level only
// up to its player's MaxBuildLevel attribute (HasRequiredBuildingLevel, 1.9 0x843E00), which their research raises;
// the cheat lets them build up to the level it chose.
static TArray<TPair<TWeakObjectPtr<AFortPlayerController>, int32_t>> BuildWithLevels;

// The Blueprint plots ("LF_Athena_POI_80x80": ABuildingFoundation children, a POI's or a mission's plot) sit in these
// content folders (9.00 CL-6337466 and 8.51 CL-6165369 paks; Battle Royale's first). There is no asset registry to ask,
// so SpawnActor tries each for a short LF_ name. A build without the folder simply loads nothing.
static constexpr const wchar_t* LayoutFoundationFolders[] = {
    L"/Game/Athena/Environments/Blueprints", L"/Game/Athena/Prototype/Terrain",
    L"/Game/WorldTiles/LayoutFoundations/ParentBlueprints", L"/Game/WorldTiles/LayoutFoundations/Temperate",
    L"/Game/WorldTiles/LayoutFoundations/Temperate/Borders", L"/Game/WorldTiles/LayoutFoundations/Temperate/Forest",
    L"/Game/WorldTiles/LayoutFoundations/Temperate/Grassland", L"/Game/WorldTiles/LayoutFoundations/Temperate/Industrial",
    L"/Game/WorldTiles/LayoutFoundations/Temperate/Remote", L"/Game/WorldTiles/LayoutFoundations/Temperate/Suburban",
    L"/Game/WorldTiles/LayoutFoundations/Temperate/TheMansion", L"/Game/WorldTiles/LayoutFoundations/Temperate/Urban",
    L"/Game/WorldTiles/LayoutFoundations/Arid/Borders", L"/Game/WorldTiles/LayoutFoundations/Arid/Desert",
    L"/Game/WorldTiles/LayoutFoundations/Arid/ThunderRoute99", L"/Game/WorldTiles/LayoutFoundations/Arid/Western",
    L"/Game/WorldTiles/LayoutFoundations/AD/Borders", L"/Game/WorldTiles/LayoutFoundations/AD/Forest",
    L"/Game/WorldTiles/LayoutFoundations/AD/Lakeside", L"/Game/WorldTiles/LayoutFoundations/Transylvania/HForest",
    L"/Game/WorldTiles/LayoutFoundations/Transylvania/Swamps", L"/Game/WorldTiles/LayoutFoundations/Missions/BuildRadarGrid",
    L"/Game/WorldTiles/LayoutFoundations/Missions/BuildRadarTower", L"/Game/WorldTiles/LayoutFoundations/Missions/DeliverBomb",
    L"/Game/WorldTiles/LayoutFoundations/Missions/ShadowOrb", L"/Game/WorldTiles/LayoutFoundations/Missions/SurvivorHighGround",
    L"/Game/WorldTiles/LayoutFoundations/Missions/WildRift", L"/Game/WorldTiles/LayoutFoundations/Missions/WoundedSurvivor",
};

// "LF_Athena_POI_80x80" (#677): its Blueprint class, loaded from the first folder that has it.
static UClass* LoadLayoutFoundationClass(const FString& Name)
{
    if (!Name.ToLower().StartsWith(TEXT("lf_"), ESearchCase::CaseSensitive))
    {
        return nullptr;
    }
    const FString AssetName = Name.ToLower().EndsWith(TEXT("_c"), ESearchCase::CaseSensitive) ? Name.LeftChop(2) : Name;
    for (const wchar_t* Folder : LayoutFoundationFolders)
    {
        const FString Path = FString::Printf(TEXT("%s/%s.%s_C"), Folder, *AssetName, *AssetName);
        if (UClass* Class = LoadObject<UClass>(nullptr, *Path, nullptr, static_cast<uint32_t>(LOAD_NoWarn | LOAD_Quiet)))
        {
            return Class;
        }
    }
    return nullptr;
}

// The static mesh SpawnActor names (#677): a path ("/Game/.../SM_Foo.SM_Foo", or the package alone, which takes
// the asset of its name), loaded if it isn't yet, or the name of a mesh that is loaded.
// The text without the quotes around it.
static FString Unquoted(const FString& Text)
{
    int32_t First = 0;
    int32_t Last = Text.Len();
    while (First < Last && (Text[First] == L'"' || Text[First] == L'\''))
    {
        ++First;
    }
    while (Last > First && (Text[Last - 1] == L'"' || Text[Last - 1] == L'\''))
    {
        --Last;
    }
    return Text.Mid(First, Last - First);
}

static UStaticMesh* ResolveStaticMesh(const FString& InQuery)
{
    FString Query = Unquoted(InQuery);
    if (Query.IsEmpty())
    {
        return nullptr;
    }
    if (Query[0] != L'/')
    {
        return FindObject<UStaticMesh>(ANY_PACKAGE, *Query);
    }
    int32_t Slash = INDEX_NONE;
    Query.FindLastChar(L'/', Slash);
    if (Query.Find(TEXT("."), ESearchCase::CaseSensitive, ESearchDir::FromStart, Slash) == INDEX_NONE)
    {
        Query += TEXT(".") + Query.Mid(Slash + 1);
    }
    if (UStaticMesh* Mesh = FindObject<UStaticMesh>(nullptr, *Query))
    {
        return Mesh;
    }
    return LoadObject<UStaticMesh>(nullptr, *Query, nullptr, static_cast<uint32_t>(LOAD_NoWarn | LOAD_Quiet));
}

// The build's pawn Blueprints ("FortAIPawn_Bud"), from the file list of its plugins and Battle Royale's content; Save the
// World's enemies are left out. By name: anything with a "Pawn" in it, so what loads still has to be one. bOutRead: false where
// the list can't be read (before 13.00).
static const TArray<FCheatAsset>& ListPawnBlueprints(bool& bOutRead)
{
    static TArray<FCheatAsset> Pawns;
    static bool bRead = false;
#if WITH_SERVER_CODE
    static bool bListed = false;
    if (!bListed)
    {
        bListed = true;
        const FSlowHeartBeatScope SuspendHeartBeat;
        TArray<FString> Files;
        FPakPlatformFile* const PakFile = Finder::ResolvePakPlatformFileMount()
            ? reinterpret_cast<FPakPlatformFile*>(FPlatformFileManager::Get().FindPlatformFile(FPakPlatformFile::GetTypeName())) : nullptr;
        for (const wchar_t* Directory : { L"../../../FortniteGame/Plugins/", L"../../../FortniteGame/Content/Athena/" })
        {
            bRead = PakFile && PakFile->FindFilesRecursively(Files, Directory, L".uasset") && Files.Num() > 0;
        }
        constexpr const wchar_t* ContentFolder = L"/Content/";
        for (const FString& File : Files)
        {
            int32_t Slash = INDEX_NONE;
            if (!File.FindLastChar(L'/', Slash))
            {
                continue;
            }
            const FString Name = File.Mid(Slash + 1).Replace(TEXT(".uasset"), TEXT(""), ESearchCase::IgnoreCase);
            if (!Name.Contains(TEXT("Pawn"), ESearchCase::CaseSensitive))
            {
                continue;
            }
            // A plugin's content is mounted under the plugin's name: ".../GameFeatures/Buddy/Content/Items/..." is /Buddy/Items/...
            FString Package = GamePath(File.Replace(TEXT("../../../"), TEXT(""), ESearchCase::CaseSensitive), true);
            const int32_t Content = File.Find(ContentFolder, ESearchCase::IgnoreCase);
            if (Content != INDEX_NONE && File.Contains(TEXT("/Plugins/"), ESearchCase::IgnoreCase))
            {
                const FString Plugin = File.Left(Content);
                int32_t PluginSlash = INDEX_NONE;
                Plugin.FindLastChar(L'/', PluginSlash);
                Package = TEXT("/") + Plugin.Mid(PluginSlash + 1) + TEXT("/") + File.Mid(Content + static_cast<int32_t>(FCString::Strlen(ContentFolder))).Replace(TEXT(".uasset"), TEXT(""), ESearchCase::IgnoreCase);
            }
            Pawns.Add({ Package + TEXT(".") + Name + TEXT("_C"), Name });
        }
        UE_LOG(LogFortCheats, Log, TEXT("ListPawnBlueprints: %d of %d files (list read: %d)"), Pawns.Num(), Files.Num(), bRead ? 1 : 0);
    }
#endif
    bOutRead = bRead;
    return Pawns;
}

static bool IsNativeClass(const UClass* Class)
{
    return Class->GetPathName().StartsWith(TEXT("/Script/"), ESearchCase::CaseSensitive);
}

static UClass* LoadPawnBlueprint(const FCheatAsset& Asset)
{
    UClass* const Class = LoadObject<UClass>(nullptr, *Asset.Path, nullptr, static_cast<uint32_t>(LOAD_NoWarn | LOAD_Quiet));
    return Class && Class->IsChildOf(APawn::StaticClass()) ? Class : nullptr;
}

// The actor class SpawnActor names, the way the native Summon finds one (1.7.2 0x1FE9A90, FindObject<UClass>), and
// loading it when it isn't yet:
// - a path, "/Script/Engine.StaticMeshActor", "/Game/Building/ActorBlueprints/Containers/Tiered_Chest_6_Parent.Tiered_Chest_6_Parent_C",
//   or the package alone (".../Tiered_Chest_6_Parent", its _C class), loaded if it isn't;
// - a loaded class's name, with or without its _C ("StaticMeshActor", "Tiered_Chest_6_Parent");
// - else part of a loaded actor class's name, the shortest that has it; where that is a native pawn, the game's Blueprint of
//   it with the part in its name ("bud": FortAIPawn_Bud, not the FortAIBuddy it derives from, which has no mesh);
// - else a pawn Blueprint of that whole name that isn't loaded.
static UClass* ResolveActorClass(const FString& InQuery)
{
    const FString Query = Unquoted(InQuery);
    if (Query.IsEmpty())
    {
        return nullptr;
    }

    if (Query[0] == L'/')
    {
        TArray<FString> Paths;
        int32_t Slash = INDEX_NONE;
        Query.FindLastChar(L'/', Slash);
        if (Query.Find(TEXT("."), ESearchCase::CaseSensitive, ESearchDir::FromStart, Slash) == INDEX_NONE)
        {
            const FString AssetName = Query.Mid(Slash + 1);
            Paths.Add(Query + TEXT(".") + AssetName + TEXT("_C"));
            Paths.Add(Query + TEXT(".") + AssetName);
        }
        else
        {
            Paths.Add(Query);
            if (!Query.ToLower().EndsWith(TEXT("_c"), ESearchCase::CaseSensitive))
            {
                Paths.Add(Query + TEXT("_C"));
            }
        }
        for (const FString& Path : Paths)
        {
            if (UClass* Class = FindObject<UClass>(nullptr, *Path))
            {
                return Class;
            }
        }
        for (const FString& Path : Paths)
        {
            if (UClass* Class = LoadObject<UClass>(nullptr, *Path, nullptr, static_cast<uint32_t>(LOAD_NoWarn | LOAD_Quiet)))
            {
                return Class;
            }
        }
        return nullptr;
    }

    // A short name has no package: "Engine.StaticMeshActor" is StaticMeshActor.
    int32_t Dot = INDEX_NONE;
    const FString Name = Query.FindLastChar(L'.', Dot) ? Query.Mid(Dot + 1) : Query;
    if (Name.IsEmpty())
    {
        return nullptr;
    }
    for (const FString& Candidate : { Name, Name + TEXT("_C") })
    {
        if (UClass* Class = FindObject<UClass>(ANY_PACKAGE, *Candidate))
        {
            return Class;
        }
    }

    if (UClass* Foundation = LoadLayoutFoundationClass(Name))
    {
        return Foundation;
    }

    const FString Wanted = Simplified(Name);
    UClass* Best = nullptr;
    int32_t BestLength = 0;
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* Class = *It;
        if (!Class->IsChildOf(AActor::StaticClass()))
        {
            continue;
        }
        const FString ClassName = Class->GetName();
        if (IsLeftoverClass(ClassName) || (!Wanted.IsEmpty() && !Simplified(ClassName).Contains(Wanted, ESearchCase::CaseSensitive)))
        {
            continue;
        }
        if (!Best || ClassName.Len() < BestLength)
        {
            Best = Class;
            BestLength = ClassName.Len();
        }
    }
    bool bListRead = false;
    if (!Best)
    {
        for (const FCheatAsset& Asset : ListPawnBlueprints(bListRead))
        {
            if (Asset.Name.Equals(Name, ESearchCase::IgnoreCase) || (Asset.Name + TEXT("_C")).Equals(Name, ESearchCase::IgnoreCase))
            {
                return LoadPawnBlueprint(Asset);
            }
        }
        return nullptr;
    }
    if (Wanted.IsEmpty() || !IsNativeClass(Best) || !Best->IsChildOf(APawn::StaticClass()))
    {
        return Best;
    }
    UClass* Blueprint = nullptr;
    const auto Consider = [&](UClass* Class)
    {
        if (Class && Class->IsChildOf(Best) && !IsNativeClass(Class) && !IsLeftoverClass(Class->GetName())
            && Simplified(Class->GetName()).Contains(Wanted, ESearchCase::CaseSensitive) && (!Blueprint || Class->GetName().Len() < Blueprint->GetName().Len()))
        {
            Blueprint = Class;
        }
    };
    for (TObjectIterator<UClass> It; It; ++It)
    {
        Consider(*It);
    }
    if (!Blueprint)
    {
        for (const FCheatAsset& Asset : ListPawnBlueprints(bListRead))
        {
            if (Simplified(Asset.Name).Contains(Wanted, ESearchCase::CaseSensitive))
            {
                Consider(LoadPawnBlueprint(Asset));
            }
        }
    }
    return Blueprint ? Blueprint : Best;
}

static FString PlayerNameOf(const AController* Controller)
{
    const APlayerState* PlayerState = Controller ? static_cast<APlayerState*>(Controller->PlayerState) : nullptr;
    return PlayerState ? PlayerState->GetPlayerName() : GetNameSafe(Controller);
}

// The missions of the world's mission manager (Save the World), the primary ones first.
static TArray<AFortMission*> CurrentMissions(const UObject* WorldContextObject)
{
    TArray<AFortMission*> Missions;
    UWorld* World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
    AFortGameState* GameState = World ? Cast<AFortGameState>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    AFortMissionManager* MissionManager = GameState ? static_cast<AFortMissionManager*>(GameState->MissionManager) : nullptr;
    if (!MissionManager)
    {
        return Missions;
    }
    for (AFortMission* Mission : MissionManager->Missions)
    {
        if (Mission)
        {
            Missions.Add(Mission);
        }
    }
    StableSort(Missions.GetData(), Missions.Num(), [](const AFortMission& A, const AFortMission& B) { return A.IsPrimaryMission() && !B.IsPrimaryMission(); });
    return Missions;
}

// Distance in front of the actor along the ground, the way it faces.
static FVector InFrontOf(const AActor* Actor, float Distance)
{
    const FVector Location = Actor->GetTransform().GetLocation();
    const float Yaw = Actor->GetActorRotation().Yaw * 3.14159265f / 180.0f;
    return FVector(Location.X + FMath::Cos(Yaw) * Distance, Location.Y + FMath::Sin(Yaw) * Distance, Location.Z);
}
namespace
{

    enum class ECheatMode : uint8_t
    {
        Both,
        BattleRoyale,
        SaveTheWorld,
    };

    // "cheat corecheats": the commands Core supports, by category, one line each (#155: short, so the list reads at a
    // glance). Name is the exec function's (left out when the build has none, null for Core's own); Usage is the syntax
    // after "cheat ", Description a few words.
    struct FCoreCheat
    {
        const wchar_t* Category;
        const wchar_t* Name;
        const wchar_t* Usage;
        const wchar_t* Description;
        ECheatMode Mode;
    };
}

static constexpr FCoreCheat CoreCheats[] = {
    { L"Items", L"GiveWeapon", L"giveweapon <name> [level] [count]", L"a weapon or consumable", ECheatMode::Both },
    { L"Items", L"GiveAmmo", L"giveammo [name] [amount]", L"ammo, your gun's without a name", ECheatMode::Both },
    { L"Items", L"GiveTrap", L"givetrap <name> [level] [count]", L"a trap", ECheatMode::Both },
    { L"Items", L"GiveGadget", L"givegadget <name> [level]", L"a gadget", ECheatMode::Both },
    { L"Items", L"GiveSpecificItem", L"givespecificitem <path or name> [count] [level]", L"any item (giveitem, give)", ECheatMode::Both },
    { L"Items", nullptr, L"spawnpickup <path or name> [count] [level]", L"drop an item as if from your inventory", ECheatMode::Both },
    { L"Items", nullptr, L"forcedrop [slot | name | all]", L"drop the held item (or that one), even undroppable ones", ECheatMode::Both },
    { L"Items", L"GiveResources", L"giveresources [amount]", L"wood, stone, metal (givewood...)", ECheatMode::Both },
    { L"Items", L"GiveAllWeapons", L"giveallweapons", L"every weapon (giveallrifles...)", ECheatMode::Both },
    { L"Items", L"GiveAllTraps", L"givealltraps [count]", L"every trap", ECheatMode::Both },
    { L"Items", L"GiveAllConsumables", L"giveallconsumables [count]", L"every consumable", ECheatMode::BattleRoyale },
    { L"Items", L"GiveAllIngredients", L"giveallingredients [count]", L"every ingredient", ECheatMode::SaveTheWorld },
    { L"Items", L"GiveBluGlo", L"givebluglo [amount]", L"BluGlo", ECheatMode::SaveTheWorld },
    { L"Items", L"GiveCheatInventory", L"givecheatinventory", L"the TestGod rifle", ECheatMode::Both },
    { L"Items", L"GiveAthenaFullKit", L"giveathenafullkit", L"a full BR kit", ECheatMode::BattleRoyale },
    { L"Items", L"Badass", L"badass", L"god, build free, STW weapons", ECheatMode::SaveTheWorld },
    { L"Items", L"ListWeapons", L"listweapons", L"item names (listammo, listtraps)", ECheatMode::Both },
    { L"Items", nullptr, L"clearequippeditem", L"remove the item you hold", ECheatMode::Both },
    { L"Items", nullptr, L"infiniteconsumables [on | off]", L"potions, medkits, grenades aren't used up", ECheatMode::Both },
    { L"Items", L"GiveGlobalCurrency", L"giveglobalcurrency <amount>", L"gold bars, kept on your account", ECheatMode::BattleRoyale },
    { L"Items", L"RemoveGlobalCurrency", L"removeglobalcurrency <amount>", L"take gold bars away, off your account too", ECheatMode::BattleRoyale },
    { L"Player", L"God", L"god", L"invulnerable, toggles", ECheatMode::Both },
    { L"Player", nullptr, L"unlimitedhealth [on | off]", L"take no damage", ECheatMode::Both },
    { L"Player", L"ToggleInfiniteStamina", L"infinitestamina", L"stamina never runs out, toggles", ECheatMode::SaveTheWorld },
    { L"Player", L"Pain", L"pain <amount>", L"hurt yourself", ECheatMode::Both },
    { L"Player", L"Fly", L"fly [speed]", L"fly (ghost: through walls; walk: stop)", ECheatMode::Both },
    { L"Player", L"TestInfJumps", L"testinfjumps", L"jump in the air, toggles", ECheatMode::Both },
    { L"Player", nullptr, L"speed <multiplier | reset>", L"move faster or slower", ECheatMode::Both },
    { L"Player", nullptr, L"maxhealth <value | reset>", L"maximum health, healed to it", ECheatMode::Both },
    { L"Player", nullptr, L"healthpercent <0-100>", L"health as a share of the maximum", ECheatMode::Both },
    { L"Player", nullptr, L"sethealth <value>", L"your health", ECheatMode::Both },
    { L"Player", nullptr, L"setshield <value>", L"your shield", ECheatMode::Both },
    { L"Player", nullptr, L"setmaxshield <value | reset>", L"maximum shield", ECheatMode::Both },
    { L"Player", nullptr, L"setscale <x> [y z] | reset", L"your size, for everyone", ECheatMode::Both },
    { L"Player", nullptr, L"killscore <kills>", L"your kill count (kill-based cosmetics)", ECheatMode::BattleRoyale },
    { L"Player", L"ChangeSize", L"changesize <scale>", L"your size", ECheatMode::Both },
    { L"Player", L"BuildFree", L"buildfree", L"free building, toggles (craftfree)", ECheatMode::Both },
    { L"Player", nullptr, L"infinitedurability [on | off]", L"items don't wear out", ECheatMode::Both },
    { L"Player", nullptr, L"nocooldown [on | off]", L"no ability or gadget cooldowns, charges stay full", ECheatMode::Both },
    { L"Player", L"DBNO", L"dbno", L"knock yourself down (revivefromdbno)", ECheatMode::Both },
    { L"Player", L"RespawnPlayerServer", L"respawnplayerserver", L"respawn when dead", ECheatMode::Both },
    { L"Player", L"BackpackSetSize", L"backpacksetsize <slots>", L"backpack size", ECheatMode::Both },
    { L"Player", L"BuildWith", L"buildwith <wood | stone | metal> [1-3]", L"build material and level (levels: STW)", ECheatMode::Both },
    { L"Player", nullptr, L"skin <HID, CID or cosmetic | reset>", L"wear a hero's or outfit's look, or (Battle Royale) a back bling, pickaxe, glider, contrail or other locker cosmetic (BID_, Pickaxe_ID_, Glider_ID_, Trails_ID_...)", ECheatMode::Both },
    { L"Player", nullptr, L"disguise <class, path or mesh> [scale]", L"become a prop or pawn (undisguise)", ECheatMode::Both },
    { L"Player", nullptr, L"disguiseview <back | hide | normal>", L"how you see your disguise", ECheatMode::Both },
    { L"Player", nullptr, L"dance [EID]", L"play an emote", ECheatMode::Both },
    { L"Weapons", nullptr, L"infinitemag [on | off]", L"never reload, never run out", ECheatMode::Both },
    { L"Weapons", nullptr, L"infiniteammo [on | off]", L"reloads never use up ammo", ECheatMode::Both },
    { L"Weapons", nullptr, L"firerate <multiplier | reset>", L"guns fire faster", ECheatMode::Both },
    { L"Weapons", nullptr, L"weapondamage <multiplier | reset>", L"weapons hit harder", ECheatMode::Both },
    { L"Weapons", nullptr, L"bloom [on | off]", L"no spread (your game only)", ECheatMode::Both },
    { L"Weapons", nullptr, L"recoil [on | off]", L"no recoil (your game only)", ECheatMode::Both },
    { L"Weapons", nullptr, L"repair [all]", L"full durability", ECheatMode::Both },
    { L"Movement", L"Teleport", L"teleport", L"to where you look (tp)", ECheatMode::Both },
    { L"Movement", L"TeleportToLocation", L"teleporttolocation <x> <y> <z>", L"to a location", ECheatMode::Both },
    { L"Movement", nullptr, L"teleporttomapmarker", L"to your marker on the map", ECheatMode::BattleRoyale },
    { L"Movement", nullptr, L"teleportto <player>", L"next to a player", ECheatMode::Both },
    { L"Movement", nullptr, L"bring <player | all>", L"a player to you", ECheatMode::Both },
    { L"Movement", nullptr, L"tpactor <class or name> [n]", L"onto the nearest such actor", ECheatMode::Both },
    { L"Movement", nullptr, L"possessplayer <player>", L"control their pawn (unpossess)", ECheatMode::Both },
    { L"World", L"Summon", L"summon <class>", L"spawn an actor", ECheatMode::Both },
    { L"World", nullptr, L"spawnactor <class | path | LF_name | mesh path> [scale]", L"spawn an actor, an LF_ plot or a static mesh (spawn)", ECheatMode::Both },
    { L"World", nullptr, L"spawnbot [count]", L"Phoebe bots around you, 50 at most (bot; 11.00+)", ECheatMode::BattleRoyale },
    { L"World", L"BotFillUp", L"botfillup <players>", L"bots until so many are in the match (11.00+)", ECheatMode::BattleRoyale },
    { L"World", L"BotSpectate", L"botspectate [name | stop]", L"watch a bot, the next without a name", ECheatMode::BattleRoyale },
    { L"World", L"BotStartDogpile", L"botstartdogpile", L"bots come to where you stand (botstopdogpile)", ECheatMode::BattleRoyale },
    { L"World", nullptr, L"spawnai [number | name]", L"a boss, character or animal where you look (alone: this build's, numbered; 12.00+)", ECheatMode::BattleRoyale },
    { L"World", nullptr, L"spawnbosses", L"the season's bosses at their own places, in modes without them too (12.00+)", ECheatMode::BattleRoyale },
    { L"World", nullptr, L"copytargetpath [class | mesh | name]", L"copy what you look at", ECheatMode::Both },
    { L"World", nullptr, L"tvvideo <id | reset>", L"the video of the Creative TV you look at, with IDs longer than its option takes (12.41+)", ECheatMode::BattleRoyale },
    { L"World", L"Slomo", L"slomo <speed>", L"game speed, for everyone", ECheatMode::Both },
    { L"World", L"DestroyTarget", L"destroytarget", L"destroy what you look at", ECheatMode::Both },
    { L"World", L"DamageTarget", L"damagetarget <amount>", L"damage what you look at", ECheatMode::Both },
    { L"World", L"DestroyAll", L"destroyall <class>", L"destroy every actor of a class", ECheatMode::Both },
    { L"World", L"DestroyPawns", L"destroypawns <class>", L"destroy every pawn of a class", ECheatMode::Both },
    { L"World", L"MakeGods", L"makegods <class>", L"pawns of a class can't be hurt, toggles", ECheatMode::Both },
    { L"World", L"MakeBuildingActorsGod", L"makebuildingactorsgod", L"buildings can't be damaged, toggles", ECheatMode::Both },
    { L"World", L"KillPawns", L"killpawns [class]", L"kill every pawn", ECheatMode::Both },
    { L"World", L"SimulateLoot", L"simulateloot <group> <tier> <level>", L"roll a loot group", ECheatMode::Both },
    { L"Match", L"SwitchTeam", L"switchteam [team]", L"to that team (1, 2...), the next one without a number", ECheatMode::BattleRoyale },
    { L"Match", nullptr, L"showenemies [on | off]", L"an icon on every enemy near you, for you alone (12.00+)", ECheatMode::BattleRoyale },
    { L"Match", L"AthenaForceVictory", L"athenaforcevictory <1 | 0>", L"end the match, your team wins (1) or loses (0)", ECheatMode::BattleRoyale },
    { L"Match", L"StartMinigame", L"startminigame", L"start your island's game", ECheatMode::BattleRoyale },
    { L"Match", L"StartLavaMovement", L"startlavamovement", L"The Floor Is Lava: the lava rises (startfillfloormovement)", ECheatMode::BattleRoyale },
    { L"Match", L"BringDownWall", L"bringdownwall", L"Food Fight: the barrier comes down", ECheatMode::BattleRoyale },
    { L"Match", L"CheatMountExitVan", L"cheatmountexitvan", L"The Getaway: to the nearest van", ECheatMode::BattleRoyale },
    { L"Match", L"SetVehicleFuel", L"setvehiclefuel <amount>", L"the fuel of the car you're in", ECheatMode::BattleRoyale },
    { L"Match", nullptr, L"vehiclespeed <multiplier | reset>", L"the top speed of the vehicle you're in", ECheatMode::BattleRoyale },
    { L"Match", nullptr, L"infinitegas [on | off]", L"the vehicle you're in uses no fuel", ECheatMode::BattleRoyale },
    { L"Match", L"TeleportToBountyTarget", L"teleporttobountytarget", L"next to the player you hunt for a bounty", ECheatMode::BattleRoyale },
    { L"Match", L"Collection_ShowNpcCount", L"collection_shownpccount", L"how many characters you have met", ECheatMode::BattleRoyale },
    { L"Storm", L"SetSafeZoneLocationToPlayer", L"safezonelocationtoplayer", L"storm closes on you", ECheatMode::BattleRoyale },
    { L"Storm", L"SetSafeZoneRadius", L"safezoneradius <radius>", L"storm circle radius", ECheatMode::BattleRoyale },
    { L"Save the World", L"SpawnAIGroup", L"spawnaigroup <group>", L"spawn husks", ECheatMode::SaveTheWorld },
    { L"Save the World", L"DisableAI", L"disableai", L"stop the AI (toggleaispawning)", ECheatMode::SaveTheWorld },
    { L"Save the World", L"MakeAIsGod", L"makeaisgod", L"husks can't be hurt, toggles", ECheatMode::SaveTheWorld },
    { L"Save the World", L"MissionForceSuccess", L"missionforcesuccess", L"win the mission (missionforcefailure)", ECheatMode::SaveTheWorld },
    { L"Save the World", L"MissionForcePrimarySuccess", L"missionforceprimarysuccess 1", L"complete the main objective", ECheatMode::SaveTheWorld },
    { L"Save the World", nullptr, L"stoptimer [on | off]", L"the mission timer stops, can't fail on time (resumetimer)", ECheatMode::SaveTheWorld },
    { L"Save the World", L"ClearRespawnTimer",L"clearrespawntimer", L"respawn without waiting", ECheatMode::SaveTheWorld },
    { L"Save the World", L"SetWorldDaysElapsed", L"worlddayselapsed <days>", L"time of day", ECheatMode::SaveTheWorld },
    { L"Save the World", L"SetGameDifficultyOverride", L"gamedifficultyoverride <value>", L"enemy difficulty", ECheatMode::SaveTheWorld },
    { L"Save the World", L"LoadMission", L"loadmission <mission>", L"load a mission", ECheatMode::SaveTheWorld },
    { L"Save the World", L"SendMissionEvent", L"sendmissionevent <event>", L"send a mission event", ECheatMode::SaveTheWorld },
    { L"Save the World", L"TeleportToMissionActor", L"teleporttomissionactor", L"to the objective", ECheatMode::SaveTheWorld },
    { L"Save the World", L"DumpAllActiveMissions", L"dumpallactivemissions", L"list the missions", ECheatMode::SaveTheWorld },
    { L"Save the World", L"SetWorldLevel", L"worldlevel <level>", L"the world level", ECheatMode::SaveTheWorld },
    { L"Save the World", L"ToggleIndestructibleKeep", L"indestructiblekeep", L"objective can't break", ECheatMode::SaveTheWorld },
    { L"Save the World", L"CountPlayerBuiltBuildingActors", L"countplayerbuiltbuildingactors", L"structure count", ECheatMode::SaveTheWorld },
    { L"Other", nullptr, L"progressquest [quest] [amount | all]", L"move a quest on (alone: list them)", ECheatMode::Both },
    { L"Other", nullptr, L"fiendsenses", L"inspect nearby Athena AI senses and goals for your pawn", ECheatMode::BattleRoyale },
    { L"Other", L"CheatScript", L"cheatscript <section>", L"run a list of cheats", ECheatMode::Both },
    { L"Other", L"ListCheats", L"listcheats", L"every exec function", ECheatMode::Both },
    { L"Other", nullptr, L"corecheats [filter | all]", L"this list (help)", ECheatMode::Both },
};

// One asset per item family, the name up to its rarity (WID_Assault_Auto_Athena of WID_Assault_Auto_Athena_R_Ore_T03):
// the rarest, then the highest tier.
static TArray<FCheatAsset> BestOfEachFamily(const TArray<FCheatAsset>& Assets)
{
    static constexpr const wchar_t* Rarities[] = { L"_C_", L"_UC_", L"_R_", L"_VR_", L"_SR_" };
    struct FFamilyBest
    {
        int32_t Rarity;
        // The name from its rarity on ("_R_Ore_T03"), compared case-sensitively for the highest tier.
        FString Rest;
        const FCheatAsset* Asset;
    };
    // Keyed by the lower-case family, sorted below as the std::map before it was.
    TMap<FString, FFamilyBest> Families;
    for (const FCheatAsset& Asset : Assets)
    {
        int32_t Split = INDEX_NONE;
        int32_t Rarity = -1;
        for (int32_t Index = 0; Index < static_cast<int32_t>(UE_ARRAY_COUNT(Rarities)); ++Index)
        {
            const int32_t Found = Asset.Name.Find(Rarities[Index], ESearchCase::CaseSensitive);
            if (Found != INDEX_NONE && (Split == INDEX_NONE || Found < Split))
            {
                Split = Found;
                Rarity = Index;
            }
        }
        const FString FamilyKey = (Split == INDEX_NONE ? Asset.Name : Asset.Name.Left(Split)).ToLower();
        const FString Rest = Split == INDEX_NONE ? FString() : Asset.Name.Mid(Split);
        FFamilyBest* Known = Families.Find(FamilyKey);
        if (!Known)
        {
            Families.Add(FamilyKey, { Rarity, Rest, &Asset });
        }
        else if (Rarity > Known->Rarity || (Rarity == Known->Rarity && FCString::Strcmp(*Rest, *Known->Rest) > 0))
        {
            *Known = { Rarity, Rest, &Asset };
        }
    }
    Families.KeySort([](const FString& A, const FString& B) { return FCString::Strcmp(*A, *B) < 0; });
    TArray<FCheatAsset> Result;
    for (const auto& [Family, Best] : Families)
    {
        Result.Add(*Best.Asset);
    }
    return Result;
}

// The item has the gameplay tag or one under it ("Weapon.Ranged" has Weapon.Ranged.Assault).
static bool HasTagOrChild(const UFortItemDefinition* ItemDefinition, const FString& Tag)
{
    const FGameplayTagContainer& Tags = ItemDefinition->GameplayTags;
    for (const FGameplayTag& ItemTag : Tags.GameplayTags)
    {
        const FString Name = ItemTag.TagName.ToString().ToLower();
        if (Name.Equals(Tag) || Name.StartsWith(*(Tag + TEXT(".")), ESearchCase::CaseSensitive))
        {
            return true;
        }
    }
    return false;
}

static int32_t FullStack(const UFortItemDefinition* ItemDefinition)
{
    const int32_t MaxStackSize = ItemDefinition ? ItemDefinition->GetMaxStackSize() : 0;
    return MaxStackSize > 0 ? MaxStackSize : 999;
}

// UFortCheatManager::GiveUsefulThings (1.7.2 0x7D0290, 1.8 the same list) built these paths for GiveSpecificItem,
// which shipping builds compiled out, and then dropped them.
static constexpr const wchar_t* UsefulThings[] = {
    L"/Game/Items/Ingredients/Ingredient_Twine_T01", L"/Game/Items/Ingredients/Ingredient_Ore_Alloy",
    L"/Game/Items/Ingredients/Ingredient_Planks", L"/Game/Items/Ingredients/Ingredient_Ore_Coal",
    L"/Game/Items/Ingredients/Ingredient_Resin", L"/Game/Items/Ingredients/Ingredient_Herbs",
    L"/Game/Items/Ingredients/Ingredient_Nuts_Bolts", L"/Game/Items/Ingredients/Ingredient_Flowers",
    L"/Game/Items/Ingredients/Ingredient_Bacon", L"/Game/Items/Ingredients/Ingredient_Batteries",
    L"/Game/Items/Ingredients/Ingredient_Blastpowder", L"/Game/Items/Ingredients/Ingredient_Mechanical_Parts_T01",
    L"/Game/Items/Ingredients/Ingredient_Duct_Tape", L"/Game/Items/Ingredients/Ingredient_Ore_Copper",
    L"/Game/Items/Ingredients/Ingredient_Powder_T01",
};

// Every UChildCheatManager class the build has (12.21: UFortCheatManagerSTW, UFortCheatManagerMissions,
// UFortCheatManager_Coupled, UFortPlayerSurveyCheatManager); none before the split.
static const TArray<UClass*>& ChildCheatManagerClasses()
{
    static TArray<UClass*> Classes;
    static bool bFound = false;
    UClass* const ChildClass = UChildCheatManager::StaticClass();
    if (!bFound && ChildClass)
    {
        bFound = true;
        for (TObjectIterator<UClass> It; It; ++It)
        {
            if (*It != ChildClass && It->IsChildOf(ChildClass))
            {
                Classes.Add(*It);
            }
        }
    }
    return Classes;
}

// The cheat manager's class, or one of its child cheat managers' classes, has the exec function. A child's compiled-out
// cheats aren't exec functions any more (HideCompiledOutChildCheats).
static bool HasCheatFunction(const UClass* Class, FName FunctionName)
{
    if (Class && Class->FindFunctionByName(FunctionName))
    {
        return true;
    }
    return ChildCheatManagerClasses().ContainsByPredicate([FunctionName](const UClass* ChildClass)
    {
        const UFunction* Function = ChildClass->FindFunctionByName(FunctionName);
        return Function && Function->HasAnyFunctionFlags(FUNC_Exec);
    });
}

void UFortCheatManager::InitCheatManager()
{
#if WITH_SERVER_CODE
    InitCheatManagerSuper(this);
    if (FParse::Param(FCommandLine::Get(), TEXT("BuildFree")))
    {
        BuildFree();
    }
    // 21.40 broadcasts the static UFortCheatManager::OnInitializedDelegate here; 12.x has nothing bound to it that Core
    // can reach (no handler references UFortPlayerSurveyCheatManager), so it isn't resolved.
    // 21.40 makes UFortCheatManagerCurie only when UCurieGlobals::IsCurieEnabled; no build Core supports has that class.
    const bool bBROnly = UFortGlobals::IsBROnly();
    for (const auto& [ChildClassPath, bWanted] : {
             MakeTuple(L"/Script/FortniteGame.FortCheatManagerSTW", !bBROnly),
             MakeTuple(L"/Script/FortniteGame.FortCheatManagerAthena", true),
             MakeTuple(L"/Script/FortniteGame.FortCheatManagerMissions", true),
             MakeTuple(L"/Script/FortniteGame.FortCheatManager_Affiliation", true),
             MakeTuple(L"/Script/FortniteGame.FortCheatManager_Quests", true),
         })
    {
        UClass* const ChildClass = bWanted ? FindObject<UClass>(nullptr, ChildClassPath) : nullptr;
        // From 15.20 the engine's own (0x4CA3E80) broadcasts the new cheat manager, and an extension can have added itself.
        if (ChildCheatManagers.ContainsByPredicate([ChildClass](const UObject* Child) { return Child && Child->GetClass() == ChildClass; }))
        {
            continue;
        }
        if (UObject* const Child = ChildClass && ChildCheatManagerClasses().Contains(ChildClass) ? NewObject<UObject>(this, ChildClass) : nullptr)
        {
            ChildCheatManagers.Add(Child);
        }
    }
    UE_LOG(LogFortCheat, Log, TEXT("InitCheatManager: %s has %d child cheat managers%s"), *GetName(), ChildCheatManagers.Num(), bBROnly ? TEXT(" (Battle Royale only install)") : TEXT(""));
#endif
}

void UFortCheatManager::InitCheatManagerHK(UFortCheatManager* This)
{
    This->InitCheatManager();
}

void UFortCheatManager::HookVTables()
{
#if WITH_SERVER_CODE
    UObject* const Default = StaticClass() && HasChildCheatManagers() ? StaticClass()->GetDefaultObject(false) : nullptr;
    UObject* const CheatManagerDefault = Default ? UCheatManager::StaticClass()->GetDefaultObject(false) : nullptr;
    if (!CheatManagerDefault || ChildCheatManagerClasses().Num() == 0 || !Finder::ResolveInitCheatManager())
    {
        return;
    }
    void** const VTable = *reinterpret_cast<void***>(Default);
    void** const CheatManagerVTable = *reinterpret_cast<void***>(CheatManagerDefault);
    const int32_t Index = Natives::UCheatManager_InitCheatManagerIndex;
    if (!Finder::IsStubFunction(reinterpret_cast<uintptr_t>(VTable[Index])))
    {
        UE_LOG(LogFortCheat, Log, TEXT("Finder: UFortCheatManager::InitCheatManager (slot 0x%X) is native in this build"), Index);
        return;
    }
    InitCheatManagerSuper = reinterpret_cast<decltype(InitCheatManagerSuper)>(CheatManagerVTable[Index]);
    Hooks::SwapVTable(L"UFortCheatManager::InitCheatManager", VTable, Index, reinterpret_cast<void*>(&InitCheatManagerHK));
    UE_LOG(LogFortCheat, Log, TEXT("Finder: UFortCheatManager::InitCheatManager (slot 0x%X) is stripped, restored: each cheat manager makes its child cheat managers"), Index);
#endif
}

void UFortCheatManager::CreateChildCheatManagers()
{
#if WITH_SERVER_CODE
    if (!HasChildCheatManagers())
    {
        return;
    }
    int32_t Created = 0;
    for (UClass* ChildClass : ChildCheatManagerClasses())
    {
        const bool bHasOne = ChildCheatManagers.ContainsByPredicate([ChildClass](const UObject* Child) { return Child && Child->GetClass() == ChildClass; });
        if (UObject* const Child = bHasOne ? nullptr : NewObject<UObject>(this, ChildClass))
        {
            ChildCheatManagers.Add(Child);
            ++Created;
        }
    }
    if (Created > 0)
    {
        UE_LOG(LogFortCheat, Log, TEXT("CreateChildCheatManagers: %s has %d child cheat managers (%d made here)"), *GetName(), ChildCheatManagers.Num(), Created);
    }
#endif
}

UClass* UFortCheatManager::FindActorClass(const FString& Query)
{
    return ResolveActorClass(Query);
}

AFortPlayerController* UFortCheatManager::GetPlayerController() const
{
    return Cast<AFortPlayerController>(GetOuterAPlayerController());
}

void UFortCheatManager::Reply(const FString& Message) const
{
    AFortPlayerController* PlayerController = GetPlayerController();
    UE_LOG(LogFortCheats, Log, TEXT("%s: %s"), *GetNameSafe(PlayerController), *Message);
    // A cheat run on another player (#122) answers the player who typed it, naming whom it ran on.
    if (ReplyTo && ReplyTo != PlayerController)
    {
        ReplyTo->ClientMessage(FString::Printf(TEXT("[%s] %s"), *PlayerNameOf(PlayerController), *Message));
    }
    else if (PlayerController)
    {
        PlayerController->ClientMessage(Message);
    }
}

AFortPlayerController* UFortCheatManager::GetReceiver() const
{
    AFortPlayerController* PlayerController = GetPlayerController();
    if (PlayerController && !PlayerController->WorldInventory)
    {
        Reply(TEXT("You have no inventory to give items to yet"));
        return nullptr;
    }
    return PlayerController;
}

void UFortCheatManager::GiveNamedItem(const TArray<const wchar_t*>& PrimaryAssetTypes, const FString& Name, int32_t Count, int32_t Level)
{
#if WITH_SERVER_CODE
    AFortPlayerController* PlayerController = GetReceiver();
    if (!PlayerController)
    {
        return;
    }

    UFortWorldItemDefinition* ItemDefinition = FindItem(PrimaryAssetTypes, Name, AFortGameModeAthena::GetCurrent(PlayerController) != nullptr);
    if (!ItemDefinition)
    {
        Reply(FString::Printf(TEXT("No item called '%s' (ListWeapons, ListAmmo, ListTraps and ListGadgets list them)"), *Name));
        return;
    }

    if (Count <= 0)
    {
        Count = 1;
    }
    // What the backpack has no room for drops at the player's feet (#188).
    const int32_t Before = PlayerController->GetItemQuantity(ItemDefinition);
    UFortKismetLibrary::K2_GiveItemToPlayer(PlayerController, ItemDefinition, Count, true, FMath::Max(Level, 0), true, true);
    const int32_t Dropped = FMath::Clamp(Count - (PlayerController->GetItemQuantity(ItemDefinition) - Before), 0, Count);
    Reply(Dropped > 0 ? FString::Printf(TEXT("Gave %d %s, %d dropped at your feet (no room)"), Count - Dropped, *ItemDefinition->GetName(), Dropped)
                      : FString::Printf(TEXT("Gave %d %s"), Count, *ItemDefinition->GetName()));
#endif
}

namespace
{
    // "<name or path> [count] [level]": the trailing numbers come off, the rest is the item (#169).
    struct FItemArguments
    {
        FString Name;
        int32_t Count;
        int32_t Level;
    };
}

static FItemArguments ParseItemArguments(const FString& Arguments)
{
    TArray<FString> Words = SplitWords(Arguments);
    TArray<int32_t> Numbers;
    while (Words.Num() > 1 && Numbers.Num() < 2)
    {
        wchar_t* End = nullptr;
        const int32_t Parsed = FCString::Strtoi(*Words.Last(), &End, 10);
        if (!End || End == *Words.Last() || *End != L'\0')
        {
            break;
        }
        Numbers.Insert(FMath::Clamp(Parsed, 0, 1000000), 0);
        Words.Pop();
    }
    FString Name;
    for (const FString& Word : Words)
    {
        Name += (Name.IsEmpty() ? TEXT("") : TEXT(" ")) + Word;
    }
    return { Name, Numbers.Num() > 0 ? Numbers[0] : 0, Numbers.Num() > 1 ? Numbers[1] : 0 };
}

// Every primary asset type an item is listed under (DefaultGame.ini's PrimaryAssetTypesToScan). Made on use: TArray
// allocates with the game's FMalloc, which 1.1-1.9 don't have yet when Core.dll loads.
static TArray<const wchar_t*> AnyItemTypes()
{
    return { L"Weapon", L"Ammo", L"Trap", L"Gadget", L"Ingredient", L"Food", L"WorldItem" };
}

void UFortCheatManager::GiveItem(const FString& Arguments)
{
    const auto [Name, Count, Level] = ParseItemArguments(Arguments);
    if (Name.IsEmpty())
    {
        Reply(TEXT("Usage: giveitem <name or path> [count] [level], one at level 0 without them"));
        return;
    }
    GiveSpecificItem(Name, Count, Level);
}

void UFortCheatManager::SpawnPickup(const FString& Arguments)
{
#if WITH_SERVER_CODE
    // PongooDev/Core's SpawnPickup (#169): the item lies on the ground in front of the player, found the way
    // GiveSpecificItem finds it.
    const auto [Name, Count, Level] = ParseItemArguments(Arguments);
    if (Name.IsEmpty())
    {
        Reply(TEXT("Usage: spawnpickup <name or path> [count] [level], one without a count; dropped as if by you, the item never enters your inventory"));
        return;
    }
    AFortPlayerController* PlayerController = GetPlayerController();
    AFortPawn* Pawn = PlayerController ? static_cast<AFortPawn*>(PlayerController->MyFortPawn) : nullptr;
    if (!Pawn)
    {
        Reply(TEXT("You have no pawn to spawn a pickup by"));
        return;
    }
    UFortWorldItemDefinition* ItemDefinition = FindItem(AnyItemTypes(), Name, AFortGameModeAthena::GetCurrent(PlayerController) != nullptr);
    if (!ItemDefinition)
    {
        Reply(FString::Printf(TEXT("No item called '%s'"), *Name));
        return;
    }
    const int32_t NumberToSpawn = Count > 0 ? Count : 1;
    // #692: dropped as the player's own drop is (AFortPlayerController::TossDropPickup: SpawnDropPickup at the pawn,
    // PawnWhoDroppedPickup, the toss from the pawn), so Creative's Item Spawner and the other devices that only take a
    // player's drop take it. The item never enters the inventory, so items that can't be dropped spawn too. Builds where
    // SpawnDropPickup isn't found keep the plain pickup in front of the player.
    if (Natives::AFortPlayerController_SpawnDropPickupIndex >= 0 || Finder::ResolvePlayerDropPickupLive())
    {
        UScriptStruct* EntryStruct = FFortItemEntry::StaticStruct();
        TArray<uint8_t> EntryStorage;
        EntryStorage.AddZeroed(EntryStruct->GetStructureSize());
        FFortItemEntry* DropEntry = reinterpret_cast<FFortItemEntry*>(EntryStorage.GetData());
        FFortItemEntry::Construct(DropEntry, ItemDefinition, NumberToSpawn, FMath::Max(Level, 0));
        // Loaded, as the weapon a player is given and then drops is.
        if (AFortGameModeAthena::GetCurrent(PlayerController))
        {
            DropEntry->LoadFullClip();
        }
        const AActor* const Dropped = PlayerController->TossDropPickup(*DropEntry);
        EntryStruct->DestroyStruct(DropEntry);
        if (!Dropped)
        {
            Reply(FString::Printf(TEXT("Couldn't spawn %s"), *ItemDefinition->GetName()));
            return;
        }
        Reply(FString::Printf(TEXT("Dropped %d %s"), NumberToSpawn, *ItemDefinition->GetName()));
        return;
    }
    const FVector Location = InFrontOf(Pawn, 200.0f);
    const FVector Direction = Location - Pawn->GetTransform().GetLocation();
    if (!UFortKismetLibrary::K2_SpawnPickupInWorld(PlayerController, ItemDefinition, NumberToSpawn, Location, Direction, -1, true))
    {
        Reply(FString::Printf(TEXT("Couldn't spawn %s"), *ItemDefinition->GetName()));
        return;
    }
    Reply(FString::Printf(TEXT("Spawned %d %s"), NumberToSpawn, *ItemDefinition->GetName()));
#endif
}

void UFortCheatManager::ForceDrop(const FString& Arguments)
{
#if WITH_SERVER_CODE
    // Core's (#692): items leave the inventory through the player's own drop (AFortPlayerController::DropInventoryItem,
    // the stripped ServerAttemptInventoryDrop's body) with only its bCanBeDropped check skipped. No argument is the held
    // item, a number a primary quickbar slot (only where the server has the quickbar: up to 7.30), "all" everything
    // but the building pieces and the edit tool, anything else an item of the inventory by name.
    const FString Argument = Arguments.TrimStartAndEnd();
    AFortPlayerController* PlayerController = GetPlayerController();
    AFortPawn* Pawn = PlayerController ? static_cast<AFortPawn*>(PlayerController->MyFortPawn) : nullptr;
    AFortInventory* Inventory = PlayerController ? static_cast<AFortInventory*>(PlayerController->WorldInventory) : nullptr;
    if (!Pawn || !Inventory)
    {
        Reply(TEXT("You have no pawn to drop from"));
        return;
    }
    if (Natives::AFortPlayerController_SpawnDropPickupIndex < 0 && !Finder::ResolvePlayerDropPickupLive())
    {
        Reply(TEXT("forcedrop isn't available on this build (its drop wasn't found)"));
        return;
    }

    TArray<FGuid> Drops;
    TArray<UFortWorldItem*>& Instances = Inventory->Inventory.ItemInstances;
    wchar_t* NumberEnd = nullptr;
    const int32_t Slot = Argument.IsEmpty() ? 0 : FCString::Strtoi(*Argument, &NumberEnd, 10);
    if (Argument.IsEmpty())
    {
        AFortWeapon* Weapon = static_cast<AFortWeapon*>(Pawn->CurrentWeapon);
        if (!Weapon || !Inventory->FindWorldItem(Weapon->ItemEntryGuid))
        {
            Reply(TEXT("You aren't holding an item (usage: forcedrop [slot | name | all])"));
            return;
        }
        Drops.Add(Weapon->ItemEntryGuid);
    }
    else if (NumberEnd && NumberEnd != *Argument && *NumberEnd == 0)
    {
        AFortQuickBars* Bars = AFortPlayerController::HasQuickBars() ? static_cast<AFortQuickBars*>(PlayerController->QuickBars) : nullptr;
        if (!Bars)
        {
            Reply(TEXT("This build's quickbar is the client's, so slots aren't known here: forcedrop the held item or an item by name"));
            return;
        }
        FQuickBar& PrimaryQuickBar = Bars->PrimaryQuickBar;
        TStructArray<FQuickBarSlot>& Slots = PrimaryQuickBar.Slots;
        if (Slot < 1 || Slot > Slots.Num() || Bars->GetSlot(EFortQuickBars::GetPrimary(), Slot - 1).Items.Num() == 0)
        {
            Reply(FString::Printf(TEXT("Slot %d has no item (slots 1 to %d)"), Slot, Slots.Num()));
            return;
        }
        Drops.Add(Bars->GetSlot(EFortQuickBars::GetPrimary(), Slot - 1).Items[0]);
    }
    else
    {
        const bool bAll = _wcsicmp(*Argument, L"all") == 0;
        static UClass* const BuildingItemClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortBuildingItemDefinition");
        static UClass* const EditToolClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortEditToolItemDefinition");
        for (int32_t Index = 0; Index < Instances.Num(); ++Index)
        {
            FFortItemEntry* ItemEntry = Instances[Index] ? &static_cast<FFortItemEntry&>(Instances[Index]->ItemEntry) : nullptr;
            const UFortItemDefinition* ItemDefinition = ItemEntry ? static_cast<UFortItemDefinition*>(ItemEntry->ItemDefinition) : nullptr;
            if (!ItemDefinition || ItemEntry->Count <= 0)
            {
                continue;
            }
            if (bAll)
            {
                if (!(BuildingItemClass && ItemDefinition->IsA(BuildingItemClass)) && !(EditToolClass && ItemDefinition->IsA(EditToolClass)))
                {
                    Drops.Add(ItemEntry->ItemGuid);
                }
            }
            else if (_wcsicmp(*ItemDefinition->GetName(), *Argument) == 0 || (Drops.Num() == 0 && ItemDefinition->GetName().Contains(Argument)))
            {
                Drops.Empty();
                Drops.Add(ItemEntry->ItemGuid);
                if (_wcsicmp(*ItemDefinition->GetName(), *Argument) == 0)
                {
                    break;
                }
            }
        }
        if (Drops.Num() == 0)
        {
            Reply(bAll ? FString(TEXT("You have nothing to drop")) : FString::Printf(TEXT("You have no item called '%s'"), *Argument));
            return;
        }
    }

    // Each drop changes the inventory's list, so the drops go by guid.
    int32_t Dropped = 0;
    FString LastName;
    for (const FGuid& ItemGuid : Drops)
    {
        UFortWorldItem* WorldItem = Inventory->FindWorldItem(ItemGuid);
        if (!WorldItem)
        {
            continue;
        }
        FFortItemEntry& ItemEntry = WorldItem->ItemEntry;
        const FString ItemName = GetNameSafe(static_cast<UFortItemDefinition*>(ItemEntry.ItemDefinition));
        if (PlayerController->DropInventoryItem(ItemGuid, static_cast<int32_t>(ItemEntry.Count), true))
        {
            ++Dropped;
            LastName = ItemName;
        }
    }
    UE_LOG(LogFortCheats, Log, TEXT("ForceDrop: %s dropped %d of %d items"), *GetNameSafe(PlayerController), Dropped, Drops.Num());
    if (Dropped == 0)
    {
        Reply(TEXT("Couldn't drop it"));
        return;
    }
    Reply(Dropped == 1 ? FString::Printf(TEXT("Dropped %s"), *LastName) : FString::Printf(TEXT("Dropped %d items"), Dropped));
#endif
}

void UFortCheatManager::GiveWeapon(const FString& WeaponName, int32_t RequestedLevel, int32_t Count)
{
    // Battle Royale's consumables are weapons too (Weapon's directories include /Game/Athena/Items/Consumables).
    GiveNamedItem({ L"Weapon" }, WeaponName, Count, FMath::Max(RequestedLevel, 1));
}

void UFortCheatManager::GiveAmmo(const FString& AmmoNameAndAmount)
{
#if WITH_SERVER_CODE
    // "AmmoDataBulletsHeavy 1000", the CheatScript sections' form. Without a name ("giveammo", "giveammo 100"; #155,
    // PongooDev/Core's form), the ammo the held weapon fires (its definition's AmmoData).
    const TArray<FString> Words = SplitWords(AmmoNameAndAmount);
    FString Name;
    int32_t Amount = 0;
    for (int32_t Index = 0; Index < Words.Num(); ++Index)
    {
        wchar_t* End = nullptr;
        const int32_t Parsed = FCString::Strtoi(*Words[Index], &End, 10);
        if (Index + 1 == Words.Num() && End && End != *Words[Index] && *End == L'\0')
        {
            Amount = FMath::Clamp(Parsed, 0, 1000000);
        }
        else
        {
            Name += (Name.IsEmpty() ? TEXT("") : TEXT(" ")) + Words[Index];
        }
    }

    AFortPlayerController* PlayerController = GetReceiver();
    if (!PlayerController)
    {
        return;
    }
    UFortWorldItemDefinition* Ammo = nullptr;
    if (Name.IsEmpty())
    {
        AFortPawn* Pawn = PlayerController->MyFortPawn;
        AFortWeapon* Weapon = Pawn ? static_cast<AFortWeapon*>(Pawn->CurrentWeapon) : nullptr;
        UFortWeaponItemDefinition* WeaponData = Weapon ? static_cast<UFortWeaponItemDefinition*>(Weapon->WeaponData) : nullptr;
        if (!WeaponData)
        {
            Reply(TEXT("Usage: giveammo [name] [amount], without a name the ammo of the gun you hold (ListAmmo lists the names)"));
            return;
        }
        Ammo = static_cast<TAssetPtr<UFortWorldItemDefinition>&>(WeaponData->AmmoData).LoadSynchronous();
        if (!Ammo)
        {
            Reply(FString::Printf(TEXT("%s uses no ammo"), *WeaponData->GetName()));
            return;
        }
    }
    else
    {
        const TArray<FCheatAsset> Assets = ListAssets({ L"Ammo" });
        const FCheatAsset* Asset = FindAsset(Assets, Name, AFortGameModeAthena::GetCurrent(PlayerController) != nullptr);
        Ammo = Asset ? LoadItem(Asset->Path) : nullptr;
        if (!Ammo)
        {
            Reply(FString::Printf(TEXT("No ammo called '%s' (ListAmmo lists them)"), *Name));
            return;
        }
    }
    const int32_t Count = Amount > 0 ? Amount : FullStack(Ammo);
    UFortKismetLibrary::K2_GiveItemToPlayer(PlayerController, Ammo, Count, true, 1, false, true);
    Reply(FString::Printf(TEXT("Gave %d %s"), Count, *Ammo->GetName()));
#endif
}

void UFortCheatManager::GiveTrap(const FString& TrapName, int32_t RequestedLevel, int32_t NumTrapsToGive)
{
    GiveNamedItem({ L"Trap" }, TrapName, NumTrapsToGive, FMath::Max(RequestedLevel, 1));
}

void UFortCheatManager::GiveGadgets(const FString& GadgetName, int32_t Quantity, int32_t ItemLevel)
{
    GiveNamedItem({ L"Gadget" }, GadgetName, Quantity, FMath::Max(ItemLevel, 1));
}

void UFortCheatManager::GiveSpecificItem(const FString& ItemPath, int32_t ItemAmount, int32_t ItemLevel)
{
    // Without an amount or a level (#169), one at level 0.
    GiveNamedItem(AnyItemTypes(), ItemPath, ItemAmount, ItemLevel);
}

void UFortCheatManager::GiveResource(UFortWorldItemDefinition* Resource, int32_t Amount)
{
#if WITH_SERVER_CODE
    AFortPlayerController* PlayerController = GetReceiver();
    if (!PlayerController || !Resource)
    {
        return;
    }
    const int32_t Count = Amount > 0 ? Amount : FullStack(Resource);
    UFortKismetLibrary::K2_GiveItemToPlayer(PlayerController, Resource, Count, true, 1, false, true);
    Reply(FString::Printf(TEXT("Gave %d %s"), Count, *Resource->GetName()));
#endif
}

void UFortCheatManager::GiveResources(int32_t Amount)
{
    UFortGameData* GameData = UFortAssetManager::Get().GetGameData();
    if (GameData)
    {
        GiveResource(GameData->GetWoodItemDefinition(), Amount);
        GiveResource(GameData->GetStoneItemDefinition(), Amount);
        GiveResource(GameData->GetMetalItemDefinition(), Amount);
    }
}

void UFortCheatManager::GiveWeapons(FName Tag)
{
#if WITH_SERVER_CODE
    AFortPlayerController* PlayerController = GetReceiver();
    if (!PlayerController)
    {
        return;
    }

    // Weapons proper (WID_, not consumables, building pieces, test guns, pickaxes or hero ability weapons), this game's
    // only: Battle Royale's about 20 families, Save the World's about 70, each in every rarity, material and tier.
    const bool bBattleRoyale = AFortGameModeAthena::GetCurrent(PlayerController) != nullptr;
    TArray<FCheatAsset> Weapons;
    for (FCheatAsset& Asset : ListAssets({ L"Weapon" }))
    {
        if (IsAthenaAsset(Asset) == bBattleRoyale && Asset.Name.ToLower().StartsWith(TEXT("wid_"), ESearchCase::CaseSensitive) && Asset.Path.ToLower().Contains(TEXT("/items/weapons/"), ESearchCase::CaseSensitive))
        {
            Weapons.Add(MoveTemp(Asset));
        }
    }

    const FString WantedTag = Tag.IsNone() ? FString() : Tag.ToString().ToLower();
    int32_t Given = 0;
    for (const FCheatAsset& Asset : BestOfEachFamily(Weapons))
    {
        UFortWorldItemDefinition* Weapon = LoadItem(Asset.Path);
        if (Weapon && Weapon->ItemType != EFortItemType::GetWeaponHarvest() && (WantedTag.IsEmpty() || HasTagOrChild(Weapon, WantedTag)))
        {
            UFortKismetLibrary::K2_GiveItemToPlayer(PlayerController, Weapon, 1, true, 1, true, true);
            ++Given;
        }
    }
    Reply(FString::Printf(TEXT("Gave %d weapons%s%s"), Given, WantedTag.IsEmpty() ? TEXT("") : TEXT(" tagged "), *WantedTag));
#endif
}

void UFortCheatManager::GiveAllTraps(int32_t NumItems)
{
#if WITH_SERVER_CODE
    AFortPlayerController* PlayerController = GetReceiver();
    if (!PlayerController)
    {
        return;
    }

    const bool bBattleRoyale = AFortGameModeAthena::GetCurrent(PlayerController) != nullptr;
    TArray<FCheatAsset> Traps;
    for (FCheatAsset& Asset : ListAssets({ L"Trap" }))
    {
        if (IsAthenaAsset(Asset) == bBattleRoyale)
        {
            Traps.Add(MoveTemp(Asset));
        }
    }
    int32_t Given = 0;
    for (const FCheatAsset& Asset : BestOfEachFamily(Traps))
    {
        if (UFortWorldItemDefinition* Trap = LoadItem(Asset.Path))
        {
            UFortKismetLibrary::K2_GiveItemToPlayer(PlayerController, Trap, FMath::Max(NumItems, 1), true, 1, false, true);
            ++Given;
        }
    }
    Reply(FString::Printf(TEXT("Gave %d of %d traps"), FMath::Max(NumItems, 1), Given));
#endif
}

void UFortCheatManager::GiveAllConsumables(int32_t NumItems)
{
#if WITH_SERVER_CODE
    AFortPlayerController* PlayerController = GetReceiver();
    if (!PlayerController)
    {
        return;
    }

    // Battle Royale's consumables are weapons (Athena_Bandage, Athena_Medkit...); Save the World's are Food.
    const bool bBattleRoyale = AFortGameModeAthena::GetCurrent(PlayerController) != nullptr;
    int32_t Given = 0;
    for (const FCheatAsset& Asset : ListAssets({ bBattleRoyale ? L"Weapon" : L"Food" }))
    {
        if (IsAthenaAsset(Asset) != bBattleRoyale || (bBattleRoyale && !Asset.Path.ToLower().Contains(TEXT("/items/consumables/"), ESearchCase::CaseSensitive)))
        {
            continue;
        }
        if (UFortWorldItemDefinition* Consumable = LoadItem(Asset.Path))
        {
            UFortKismetLibrary::K2_GiveItemToPlayer(PlayerController, Consumable, FMath::Max(NumItems, 1), true, 1, false, true);
            ++Given;
        }
    }
    Reply(FString::Printf(TEXT("Gave %d of %d consumables"), FMath::Max(NumItems, 1), Given));
#endif
}

void UFortCheatManager::GiveAllIngredients(int32_t NumIngredients)
{
#if WITH_SERVER_CODE
    AFortPlayerController* PlayerController = GetReceiver();
    if (!PlayerController)
    {
        return;
    }

    int32_t Given = 0;
    for (const FCheatAsset& Asset : ListAssets({ L"Ingredient" }))
    {
        if (UFortWorldItemDefinition* Ingredient = LoadItem(Asset.Path))
        {
            UFortKismetLibrary::K2_GiveItemToPlayer(PlayerController, Ingredient, FMath::Max(NumIngredients, 1), true, 1, false, true);
            ++Given;
        }
    }
    Reply(FString::Printf(TEXT("Gave %d of %d ingredients"), FMath::Max(NumIngredients, 1), Given));
#endif
}

void UFortCheatManager::GiveUsefulThings(int32_t NumOfUsefulThings)
{
    for (const wchar_t* Path : UsefulThings)
    {
        GiveSpecificItem(FString(Path), NumOfUsefulThings, 1);
    }
}

void UFortCheatManager::WannaGun()
{
    // Empty in shipping builds (it shares its stripped exec with AthenaEndlessGame); the build still cooks the test gun of
    // the same name.
    GiveNamedItem({ L"Weapon" }, TEXT("/Game/Items/Weapons/Ranged/WIP/WannaGun"), 1, 1);
}

void UFortCheatManager::GiveCheatInventory()
{
#if WITH_SERVER_CODE
    // The native one loads the game data's CheatInventoryItems and gives them from the load's callback, a method of the
    // cheat manager that shipping builds compiled out (1.7.2 0x7CFD30 binds the shared "ret 0").
    AFortPlayerController* PlayerController = GetReceiver();
    UFortAssetManager& AssetManager = UFortAssetManager::Get();
    UGameDataSTW* GameDataSTW = AssetManager.GetGameDataSTW();
    UFortGameData* GameData = GameDataSTW ? nullptr : AssetManager.GetGameData();
    if (!PlayerController || (!GameDataSTW && !GameData))
    {
        return;
    }
    const TArray<TAssetPtr<UFortWorldItemDefinition>>& Items = GameDataSTW ? GameDataSTW->GetMember_CheatInventoryItems() : GameData->GetMember_CheatInventoryItems();
    for (int32_t Index = 0; Index < Items.Num(); ++Index)
    {
        if (UFortWorldItemDefinition* Item = SoftElementAt(Items, Index).LoadSynchronous())
        {
            UFortKismetLibrary::K2_GiveItemToPlayer(PlayerController, Item, 1, true, 1, true, true);
            Reply(FString::Printf(TEXT("Gave 1 %s"), *Item->GetName()));
        }
    }
#endif
}

void UFortCheatManager::TeleportToLocation(float X, float Y, float Z)
{
#if WITH_SERVER_CODE
    // The native one stores the location in the controller's LocationUnderReticle and calls a virtual that only Save
    // the World's controller implements (1.7.2 slot 0x2D9, AFortPlayerControllerZone 0x82EA80; 1.8 slot 0x2DD; Athena's
    // is the shared "ret 0" on both), so it did nothing in Battle Royale. It teleports the pawn here, facing the same way.
    AFortPlayerController* PlayerController = GetPlayerController();
    APawn* Pawn = PlayerController ? PlayerController->GetPawn() : nullptr;
    if (!Pawn)
    {
        Reply(TEXT("No pawn to teleport"));
        return;
    }
    const FVector Location(X, Y, Z);
    if (!Pawn->TeleportTo(Location, Pawn->GetActorRotation()))
    {
        Reply(FString::Printf(TEXT("Can't teleport to X=%.1f Y=%.1f Z=%.1f (blocked)"), X, Y, Z));
        return;
    }
    Reply(FString::Printf(TEXT("Teleported to X=%.1f Y=%.1f Z=%.1f"), X, Y, Z));
#endif
}

void UFortCheatManager::SetSafeZoneLocationToPlayer()
{
#if WITH_SERVER_CODE
    AFortPlayerController* PlayerController = GetPlayerController();
    AFortGameModeAthena* GameMode = AFortGameModeAthena::GetCurrent(PlayerController);
    APawn* Pawn = PlayerController ? PlayerController->GetPawn() : nullptr;
    if (!GameMode || !Pawn)
    {
        Reply(TEXT("SetSafeZoneLocationToPlayer needs Battle Royale and a pawn"));
        return;
    }

    // The game mode picks every phase's center when the storm starts (SafeZoneLocations, index: the phase) and moves the
    // circle to the next one as each phase begins, so the ones after the current phase close in on the player.
    const FVector Location = Pawn->GetTransform().GetLocation();
    TArray<FVector>& Locations = GameMode->SafeZoneLocations;
    const int32_t FirstPhase = FMath::Max(static_cast<int32_t>(GameMode->SafeZonePhase) + 1, 0);
    if (FirstPhase >= Locations.Num())
    {
        Reply(TEXT("No safe zone left to move (the storm picks them when it starts)"));
        return;
    }
    for (int32_t Phase = FirstPhase; Phase < Locations.Num(); ++Phase)
    {
        Locations[Phase].X = Location.X;
        Locations[Phase].Y = Location.Y;
    }
    Reply(FString::Printf(TEXT("Center of zone successfully moved to X=%.1f Y=%.1f (from phase %d of %d)"), Location.X, Location.Y, FirstPhase, Locations.Num()));
#endif
}

void UFortCheatManager::SetSafeZoneRadius(float NewRadius)
{
#if WITH_SERVER_CODE
    AFortGameModeAthena* GameMode = AFortGameModeAthena::GetCurrent(GetPlayerController());
    AFortSafeZoneIndicator* Indicator = GameMode ? static_cast<AFortSafeZoneIndicator*>(GameMode->SafeZoneIndicator) : nullptr;
    if (!Indicator || NewRadius <= 0.0f)
    {
        Reply(TEXT("SetSafeZoneRadius needs Battle Royale's storm and a radius"));
        return;
    }

    // The circle shrinks from LastRadius to NextRadius during a phase; all three hold the new radius until the next.
    Indicator->Radius = NewRadius;
    Indicator->LastRadius = NewRadius;
    Indicator->NextRadius = NewRadius;
    Indicator->ForceNetUpdate();
    Reply(FString::Printf(TEXT("Safe zone radius set to %.1f"), NewRadius));
#endif
}

void UFortCheatManager::RespawnPlayerServer()
{
#if WITH_SERVER_CODE
    // UFortCheatManager::RespawnPlayer (client) sends "RespawnPlayerServer" with Cheat. A dead player gets a new pawn the
    // way the game mode starts every player.
    AFortPlayerController* PlayerController = GetPlayerController();
    UWorld* World = PlayerController ? PlayerController->GetWorld() : nullptr;
    AGameModeBase* GameMode = World ? World->GetAuthGameMode() : nullptr;
    AFortPawn* Pawn = PlayerController ? static_cast<AFortPawn*>(PlayerController->MyFortPawn) : nullptr;
    if (!GameMode)
    {
        Reply(TEXT("RespawnPlayerServer needs the server's game mode"));
        return;
    }
    if (Pawn && !Pawn->IsDead())
    {
        Reply(TEXT("RespawnPlayerServer respawns a dead player; you are alive"));
        return;
    }
    // From 6.01 a player's death is stored as the game stores one (AFortPlayerControllerAthena::OnPawnDied), and the game
    // mode's FinishRestartPlayer moves a pawn whose player has a stored death to the death's respawn place (6.02
    // 0xBC7430: over where they died, the playlist's RespawnHeight up, to 55000). Only RespawnPlayerAfterDeath, which
    // isn't how this cheat brings the player back, clears it, once they are back (0xC23BF4: every field as the player
    // state's constructor has it). Cleared here first, the player starts where the game mode starts every player, as
    // before, and isn't dead to the squad bar afterwards (IsPlayerDead). FinisherOrDowner goes with it, so the change
    // writes no kill feed line (OnRep_DeathInfo).
    AFortPlayerStateAthena* AthenaState = AFortPlayerStateAthena::HasSetDeathInfo() ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerController->PlayerState))) : nullptr;
    if (AthenaState && FDeathInfo::HasInitialized() && AthenaState->DeathInfo.bInitialized)
    {
        FDeathInfo& DeathInfo = AthenaState->DeathInfo;
        DeathInfo.FinisherOrDowner = nullptr;
        DeathInfo.bDBNO = false;
        DeathInfo.DeathCause = EDeathCause::GetUnspecified();
        if (FDeathInfo::HasDistance())
        {
            DeathInfo.Distance = 0.0f;
        }
        if (FDeathInfo::HasDeathLocation())
        {
            DeathInfo.DeathLocation = FVector(0.0f, 0.0f, 0.0f);
        }
        DeathInfo.bInitialized = false;
        if (FDeathInfo::HasDeathCircumstance())
        {
            DeathInfo.DeathCircumstance = 0;
        }
        AthenaState->ForceNetUpdate();
    }
    GameMode->RestartPlayer(PlayerController);
    Reply(TEXT("Respawned"));
#endif
}

void UFortCheatManager::TestInfJumps()
{
#if WITH_SERVER_CODE
    // Empty in shipping builds (it shares a "do nothing" exec with other compiled-out cheats). A character may jump while
    // in the air as long as JumpCurrentCount < JumpMaxCount (ACharacter::CanJumpInternal, 1.7.2 0x1FCE070, under the Athena
    // pawn's 0x7C3460); JumpMaxCount replicates, so the owning client predicts the extra jumps too.
    AFortPlayerController* PlayerController = GetPlayerController();
    ACharacter* Character = PlayerController ? Cast<ACharacter>(reinterpret_cast<UObject*>(PlayerController->GetPawn())) : nullptr;
    if (!Character)
    {
        Reply(TEXT("No pawn to jump with"));
        return;
    }
    const ACharacter* Default = static_cast<const ACharacter*>(Character->GetClass()->GetDefaultObject(false));
    const int32_t DefaultJumps = Default ? FMath::Max<int32_t>(Default->JumpMaxCount, 1) : 1;
    const bool bInfinite = Character->JumpMaxCount <= DefaultJumps;
    Character->JumpMaxCount = bInfinite ? 100000 : DefaultJumps;
    Character->ForceNetUpdate();
    Reply(bInfinite ? TEXT("Infinite jumps on (until you respawn)") : TEXT("Infinite jumps off"));
#endif
}

void UFortCheatManager::GiveBluGlo(int32_t Amount)
{
    // Empty in shipping builds. The game data names the BluGlo item (BluGloWorldItemData) on every build.
    UFortAssetManager& AssetManager = UFortAssetManager::Get();
    UGameDataSTW* GameDataSTW = AssetManager.GetGameDataSTW();
    UFortGameData* GameData = GameDataSTW ? nullptr : AssetManager.GetGameData();
    UFortWorldItemDefinition* BluGlo = GameDataSTW ? GameDataSTW->BluGloItemDefinition.LoadSynchronous() : GameData ? static_cast<UFortWorldItemDefinition*>(GameData->GetBluGloItemDefinition()) : nullptr;
    if (!BluGlo)
    {
        Reply(TEXT("This build's game data has no BluGlo item"));
        return;
    }
    GiveResource(BluGlo, Amount);
}

void UFortCheatManager::SpawnAIGroup(const FString& SpawnGroupName, bool bFromExternalSpawner)
{
#if WITH_SERVER_CODE
    // The cheats only free their string in shipping builds. A spawn group spawns through an encounter: the encounter's
    // native SpawnAIGroup (1.7.2 0x2D74B0) queues its enemies with the director. UFortMissionLibrary::StartAIEncounter is
    // compiled out (1.7.2 0x6B3D20 returns null), so the group joins an encounter that is already running: the director's
    // debug one, its default one, or the newest of its active ones (a mission's).
    AFortPlayerController* PlayerController = GetPlayerController();
    APawn* Pawn = PlayerController ? PlayerController->GetPawn() : nullptr;
    AFortAIDirector* Director = AFortAIDirector::GetCurrent(PlayerController);
    if (!Pawn || !Director)
    {
        Reply(TEXT("SpawnAIGroup needs Save the World's AI director and a pawn"));
        return;
    }

    const TArray<FCheatAsset> Assets = ListAssets({ L"FortAISpawnGroup" });
    const FCheatAsset* Asset = FindAsset(Assets, SpawnGroupName, false);
    UFortAISpawnGroup* SpawnGroup = Asset ? LoadAsset<UFortAISpawnGroup>(Asset->Path) : nullptr;
    if (!SpawnGroup)
    {
        Reply(FString::Printf(TEXT("No spawn group called '%s' (ListSpawnGroups lists them)"), *SpawnGroupName));
        return;
    }

    UFortAIEncounterInfo* Encounter = Director->ActiveDummyDebugEncounter;
    if (!Encounter)
    {
        Encounter = Director->ActiveDefaultEncounter;
    }
    const TArray<UFortAIEncounterInfo*>& ActiveEncounters = Director->ActiveEncounters;
    for (int32_t Index = ActiveEncounters.Num() - 1; !Encounter && Index >= 0; --Index)
    {
        Encounter = ActiveEncounters[Index];
    }
    if (!Encounter)
    {
        Reply(TEXT("No AI encounter is running to spawn the group through (start a mission's waves first)"));
        return;
    }

    const FVector Location = InFrontOf(Pawn, 600.0f);
    const FRotator Rotation(0.0f, Pawn->GetActorRotation().Yaw + 180.0f, 0.0f);
    if (!Encounter->SpawnAIGroup(SpawnGroup, Location, Rotation, bFromExternalSpawner))
    {
        Reply(TEXT("This build's encounters can't spawn a group"));
        return;
    }
    Reply(FString::Printf(TEXT("Spawning %s through %s"), *SpawnGroup->GetName(), *Encounter->GetName()));
#endif
}

void UFortCheatManager::SendMissionEvent(const FString& MissionEventName)
{
#if WITH_SERVER_CODE
    // Only frees its string in shipping builds. Mission events (the mission manager's MissionEventNames: "ItemCollected",
    // "MissionParTimeHit", the missions' own) go to every mission through the library, as Blueprints send them.
    const FString EventName = Trim(MissionEventName);
    if (EventName.IsEmpty() || !UFortMissionLibrary::FindStaticFunction_ExecuteMissionEvent() || CurrentMissions(GetPlayerController()).Num() == 0)
    {
        Reply(TEXT("SendMissionEvent needs Save the World's missions and an event name"));
        return;
    }
    UFortMissionLibrary::ExecuteMissionEvent(GetPlayerController(), FName(*EventName), nullptr);
    Reply(FString::Printf(TEXT("Sent mission event %s"), *EventName));
#endif
}

void UFortCheatManager::LoadMission(const FString& MissionName)
{
#if WITH_SERVER_CODE
    // Only frees its string in shipping builds. The zone loads its missions through UFortMissionLibrary::LoadMission
    // (AFortWorldManager does the same with its mission records).
    if (CurrentMissions(GetPlayerController()).Num() == 0 || !UFortMissionLibrary::FindStaticFunction_LoadMission())
    {
        Reply(TEXT("LoadMission needs Save the World's mission manager"));
        return;
    }
    const TArray<FCheatAsset> Assets = ListAssets({ L"FortMissionInfo" });
    const FCheatAsset* Asset = FindAsset(Assets, MissionName, false);
    UFortMissionInfo* MissionInfo = Asset ? LoadAsset<UFortMissionInfo>(Asset->Path) : nullptr;
    if (!MissionInfo)
    {
        Reply(FString::Printf(TEXT("No mission called '%s'"), *MissionName));
        return;
    }
    UFortMissionLibrary::LoadMission(GetPlayerController(), MissionInfo);
    Reply(FString::Printf(TEXT("Loading mission %s"), *MissionInfo->GetName()));
#endif
}

void UFortCheatManager::TeleportToMissionActor()
{
#if WITH_SERVER_CODE
    // Empty in shipping builds. The mission actors players go to are its active objectives (the primary mission's first).
    AFortPlayerController* PlayerController = GetPlayerController();
    APawn* Pawn = PlayerController ? PlayerController->GetPawn() : nullptr;
    if (!Pawn)
    {
        Reply(TEXT("No pawn to teleport"));
        return;
    }
    for (AFortMission* Mission : CurrentMissions(PlayerController))
    {
        for (AFortObjectiveBase* Objective : Mission->ActiveObjectives)
        {
            const FVector Location = Objective ? Objective->GetTransform().GetLocation() : FVector(0.0f, 0.0f, 0.0f);
            if (!Objective || (Location.X == 0.0f && Location.Y == 0.0f && Location.Z == 0.0f))
            {
                continue;
            }
            // Next to it rather than inside it; TeleportTo moves the pawn to a free spot.
            const FVector Destination(Location.X + 150.0f, Location.Y, Location.Z + 100.0f);
            if (Pawn->TeleportTo(Destination, Pawn->GetActorRotation()))
            {
                Reply(FString::Printf(TEXT("Teleported to %s (%s)"), *Objective->GetName(), *Mission->GetName()));
                return;
            }
        }
    }
    Reply(TEXT("No mission has an objective to teleport to"));
#endif
}

void UFortCheatManager::DumpAllActiveMissions()
{
#if WITH_SERVER_CODE
    const TArray<AFortMission*> Missions = CurrentMissions(GetPlayerController());
    if (Missions.Num() == 0)
    {
        Reply(TEXT("No missions (Save the World only)"));
        return;
    }
    for (AFortMission* Mission : Missions)
    {
        const UFortMissionInfo* MissionInfo = Mission->MissionInfo;
        const EFortMissionStatus Status = Mission->MissionStatus;
        Reply(FString::Printf(TEXT("%s %s (%s): %s"), Mission->IsPrimaryMission() ? TEXT("Primary") : TEXT("Secondary"), *GetNameSafe(MissionInfo), *Mission->GetName(), *Status.ToString()));
        for (AFortObjectiveBase* Objective : Mission->ActiveObjectives)
        {
            if (Objective)
            {
                const EFortObjectiveStatus ObjectiveStatus = Objective->ObjectiveStatus;
                Reply(FString::Printf(TEXT("  objective %s: %s"), *Objective->GetName(), *ObjectiveStatus.ToString()));
            }
        }
    }
#endif
}

void UFortCheatManager::SimulateLoot(FName TierGroup, int32_t LootTier, int32_t LootLevel)
{
#if WITH_SERVER_CODE
    // Empty in shipping builds. Rolls the tier group the way a container does (Core's loot roll; Battle Royale's redirect
    // first, as its containers roll Loot_Athena* groups) and lists the drops without spawning them.
    AFortPlayerController* PlayerController = GetPlayerController();
    FName Group = TierGroup;
    if (AFortGameModeAthena* GameMode = AFortGameModeAthena::GetCurrent(PlayerController))
    {
        const FName Redirected = GameMode->RedirectLootTierGroup(TierGroup);
        Group = Redirected.IsNone() ? TierGroup : Redirected;
    }
    if (LootLevel <= 0)
    {
        UWorld* World = PlayerController ? PlayerController->GetWorld() : nullptr;
        AFortGameState* GameState = World ? Cast<AFortGameState>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
        LootLevel = GameState ? static_cast<int32_t>(GameState->WorldLevel) : 0;
    }

    TStructArray<FFortItemEntry> LootDrops{};
    if (Group.IsNone() || !UFortKismetLibrary::PickLootDrops(LootDrops, Group, LootLevel, LootTier))
    {
        Reply(FString::Printf(TEXT("Tier group '%s' dropped nothing (Loot_AthenaTreasure, Loot_AthenaFloorLoot, Loot_Treasure...)"), *TierGroup.ToString()));
        LootDrops.Empty();
        return;
    }
    Reply(FString::Printf(TEXT("%s (tier %d, level %d) dropped %d:"), *Group.ToString(), LootTier, LootLevel, LootDrops.Num()));
    for (int32_t Index = 0; Index < LootDrops.Num(); ++Index)
    {
        const FFortItemEntry& Entry = LootDrops[Index];
        Reply(FString::Printf(TEXT("  %d %s"), static_cast<int32_t>(Entry.Count), *GetNameSafe(static_cast<UFortItemDefinition*>(Entry.ItemDefinition))));
    }
    LootDrops.Empty();
#endif
}

void UFortCheatManager::ToggleInvincibleCornerstones()
{
#if WITH_SERVER_CODE
    // Empty in shipping builds. Each team's cornerstone (base destruction PvP) has bInvincible, replicated.
    AFortPlayerController* PlayerController = GetPlayerController();
    const TArray<AFortPvPBaseCornerstone*> Cornerstones = WorldObjects<AFortPvPBaseCornerstone>(PlayerController ? PlayerController->GetWorld() : nullptr);
    if (Cornerstones.Num() == 0)
    {
        Reply(TEXT("No cornerstones in this match (base destruction PvP only)"));
        return;
    }
    const bool bInvincible = !Cornerstones[0]->bInvincible;
    for (AFortPvPBaseCornerstone* Cornerstone : Cornerstones)
    {
        Cornerstone->SetInvincible(bInvincible);
    }
    Reply(FString::Printf(TEXT("%d cornerstones %s"), static_cast<int32_t>(Cornerstones.Num()), bInvincible ? TEXT("invincible") : TEXT("vulnerable")));
#endif
}

void UFortCheatManager::SetCapturePercentage(float NewCapturePercentage)
{
#if WITH_SERVER_CODE
    // Only reads its argument in shipping builds. Sets every capture point's progress, which replicates.
    AFortPlayerController* PlayerController = GetPlayerController();
    const TArray<ABuildingCapturePointActor*> CapturePoints = WorldObjects<ABuildingCapturePointActor>(PlayerController ? PlayerController->GetWorld() : nullptr);
    if (CapturePoints.Num() == 0)
    {
        Reply(TEXT("No capture points in this match"));
        return;
    }
    const float Percentage = FMath::Clamp(NewCapturePercentage > 1.0f ? NewCapturePercentage / 100.0f : NewCapturePercentage, 0.0f, 1.0f);
    for (ABuildingCapturePointActor* CapturePoint : CapturePoints)
    {
        CapturePoint->SetCapturePercentage(Percentage);
    }
    Reply(FString::Printf(TEXT("%d capture points at %.0f%%"), static_cast<int32_t>(CapturePoints.Num()), Percentage * 100.0f));
#endif
}

void UFortCheatManager::CountPlayerBuiltBuildingActors()
{
#if WITH_SERVER_CODE
    // The native body (1.8 0x7D26D0) counts the player-built walls, floors, roofs and stairs, but only writes them to the
    // server's log and a local console, so the player saw nothing. This answers them, with the count the limit uses.
    AFortPlayerController* PlayerController = GetPlayerController();
    UWorld* World = PlayerController ? PlayerController->GetWorld() : nullptr;
    AFortGameStateZone* GameState = World ? Cast<AFortGameStateZone>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    int32_t Total = 0;
    int32_t Max = -1;
    if (!GameState || !GameState->GetPlayerStructures(Total, Max))
    {
        Reply(TEXT("No structure count here (Save the World zones only)"));
        return;
    }

    int32_t Walls = 0;
    int32_t Floors = 0;
    int32_t Roofs = 0;
    int32_t Stairs = 0;
    int32_t Traps = 0;
    int32_t Others = 0;
    for (ABuildingActor* Building : WorldObjects<ABuildingActor>(World))
    {
        if (!Building->CountsTowardStructureLimit())
        {
            continue;
        }
        UObject* Object = reinterpret_cast<UObject*>(Building);
        int32_t& Kind = Object->IsA(ABuildingTrap::StaticClass()) ? Traps
            : ABuildingWall::StaticClass() && Object->IsA(ABuildingWall::StaticClass()) ? Walls
            : ABuildingFloor::StaticClass() && Object->IsA(ABuildingFloor::StaticClass()) ? Floors
            : ABuildingRoof::StaticClass() && Object->IsA(ABuildingRoof::StaticClass()) ? Roofs
            : ABuildingStairs::StaticClass() && Object->IsA(ABuildingStairs::StaticClass()) ? Stairs
            : Others;
        ++Kind;
    }
    const int32_t Counted = Walls + Floors + Roofs + Stairs + Traps + Others;

    Reply(Max < 0 ? FString::Printf(TEXT("Structures: %d (no limit here)"), Total) : FString::Printf(TEXT("Structures: %d of %d%s"), Total, Max, Total >= Max ? TEXT(", building is blocked") : TEXT("")));
    Reply(FString::Printf(TEXT("Standing and counted: %d walls, %d floors, %d roofs, %d stairs, %d traps, %d others (%d)"), Walls, Floors, Roofs, Stairs, Traps, Others, Counted));
    if (Counted != Total)
    {
        Reply(FString::Printf(TEXT("The count is %d %s what is standing"), Total > Counted ? Total - Counted : Counted - Total, Total > Counted ? TEXT("more than") : TEXT("less than")));
    }
#endif
}

void UFortCheatManager::ListCoreCheats(const FString& Filter)
{
    // Core's own: what works, for this mode unless the filter is "all".
    const FString Wanted = Simplified(Trim(Filter));
    const bool bAll = Wanted.Equals(TEXT("all"));
    AFortPlayerController* PlayerController = GetPlayerController();
    const bool bBattleRoyale = AFortGameModeAthena::GetCurrent(PlayerController) != nullptr;
    UClass* Class = GetClass();

    TArray<const FCoreCheat*> Shown;
    for (const FCoreCheat& Cheat : CoreCheats)
    {
        if (!bAll && Cheat.Mode != ECheatMode::Both && (Cheat.Mode == ECheatMode::BattleRoyale) != bBattleRoyale)
        {
            continue;
        }
        if (Cheat.Name && !HasCheatFunction(Class, FName(Cheat.Name, FNAME_Find)))
        {
            continue;
        }
        if (!bAll && !Wanted.IsEmpty() && !Simplified(Cheat.Usage).Contains(Wanted, ESearchCase::CaseSensitive) && !Simplified(Cheat.Category).Contains(Wanted, ESearchCase::CaseSensitive) &&
            !Simplified(Cheat.Description).Contains(Wanted, ESearchCase::CaseSensitive))
        {
            continue;
        }
        Shown.Add(&Cheat);
    }

    if (Shown.Num() == 0)
    {
        Reply(TEXT("Nothing matches; \"cheat corecheats all\" lists every one"));
        return;
    }
    Reply(FString::Printf(TEXT("Core cheats (%d): \"cheat <command>\"; \"set\" and \"toggle\" are optional; end with /Player/ to target someone"),
        static_cast<int32_t>(Shown.Num())));
    const wchar_t* Category = nullptr;
    for (const FCoreCheat* Cheat : Shown)
    {
        if (!Category || FCString::Strcmp(Category, Cheat->Category) != 0)
        {
            Category = Cheat->Category;
            Reply(FString::Printf(TEXT("[%s]"), Category));
        }
        Reply(FString::Printf(TEXT("  %s - %s"), Cheat->Usage, Cheat->Description));
    }
}

void UFortCheatManager::SpawnActor(const FString& Arguments)
{
#if WITH_SERVER_CODE
    // PongooDev/Core's SpawnActor, with a scale (#132). The scale goes on the spawn transform, so a blueprint's
    // construction script builds the actor at that size, and on the root component after (SetActorScale3D). The actor's
    // first bunch carries its scale to the clients (UPackageMapClient::SerializeNewActor, 1.7.2 0x223ABE0), so they spawn
    // it at that size too.
    constexpr float MinScale = 0.01f;
    constexpr float MaxScale = 100.0f;
    const TArray<FString> Words = SplitWords(Arguments);
    const FString Usage = TEXT("Usage: spawnactor <class, path, LF_ plot or mesh path> [scale | x y z], a scale from 0.01 to 100 (\"spawnactor Tiered_Chest_6_Parent 3\", \"spawnactor LF_Athena_POI_80x80\", a static mesh by its path: \"spawnactor /Game/.../SM_Foo.SM_Foo 2\")");
    if (Words.Num() == 0 || Words.Num() == 3 || Words.Num() > 4)
    {
        Reply(Usage);
        return;
    }
    float Scale[3] = { 1.0f, 1.0f, 1.0f };
    for (int32_t Index = 1; Index < Words.Num(); ++Index)
    {
        wchar_t* End = nullptr;
        const float Value = static_cast<float>(FCString::Strtod(*Words[Index], &End));
        if (!End || *End != L'\0' || !FMath::IsFinite(Value) || Value < MinScale || Value > MaxScale)
        {
            Reply(Usage);
            return;
        }
        Scale[Index - 1] = Value;
    }
    if (Words.Num() == 2)
    {
        Scale[1] = Scale[0];
        Scale[2] = Scale[0];
    }
    const FVector Scale3D(Scale[0], Scale[1], Scale[2]);
    const FString ScaleText = Words.Num() == 2 ? FString::Printf(TEXT("%g"), Scale[0]) : FString::Printf(TEXT("%g x %g x %g"), Scale[0], Scale[1], Scale[2]);

    AFortPlayerController* PlayerController = GetPlayerController();
    APawn* Pawn = PlayerController ? PlayerController->GetPawn() : nullptr;
    if (!Pawn)
    {
        Reply(TEXT("SpawnActor needs a pawn to spawn the actor in front of"));
        return;
    }
    UClass* Class = FindActorClass(Words[0]);
    // Not a class: a static mesh, which goes on an AStaticMeshActor (#677).
    UStaticMesh* Mesh = nullptr;
    if (!Class && AStaticMeshActor::StaticClass())
    {
        Mesh = ResolveStaticMesh(Words[0]);
        Class = Mesh ? AStaticMeshActor::StaticClass() : nullptr;
    }
    if (!Class)
    {
        Reply(FString::Printf(TEXT("No class or static mesh called '%s' (give a class's path, /Game/.../X.X_C, or a mesh's, /Game/.../SM_X.SM_X, to load one that isn't yet)"), *Words[0]));
        return;
    }
    if (!Class->IsChildOf(AActor::StaticClass()))
    {
        Reply(FString::Printf(TEXT("%s isn't an actor class"), *Class->GetPathName()));
        return;
    }

    // In front of the player, a pawn at their height and anything else on the floor there (#147: at the player's feet it
    // hung in the air past a ramp or a cliff edge), facing the way they face. A pawn moves up out of what it would stand
    // in, but not out of a hill: the landscape has no inside, so one put under it falls through the world.
    const bool bPawn = Class->IsChildOf(APawn::StaticClass());
    FVector PawnOrigin;
    FVector PawnExtent;
    Pawn->GetActorBounds(true, PawnOrigin, PawnExtent);
    // Distance in front of the player, or Clearance short of the wall or hill that is nearer; where that leaves no room
    // beside them, to a side or behind them.
    const auto WithinReach = [&](float Distance, float Clearance, const TArray<AActor*>& Ignored)
    {
        FVector Best = InFrontOf(Pawn, 0.0f);
        float BestRoom = -1.0f;
        for (const float Turn : { 0.0f, 90.0f, -90.0f, 180.0f })
        {
            const FVector Direction = FRotator(0.0f, Pawn->GetActorRotation().Yaw + Turn, 0.0f).Vector();
            float Room = Distance;
            FVector Hit;
            if (UKismetSystemLibrary::LineTraceSingle(Pawn, PawnOrigin, PawnOrigin + Direction * (Distance + Clearance), 0, false, true, Hit, Ignored))
            {
                Room = FMath::Max((Hit - PawnOrigin).Size() - Clearance, 0.0f);
            }
            if (Room > BestRoom)
            {
                Best = InFrontOf(Pawn, 0.0f) + Direction * Room;
                BestRoom = Room;
            }
            // The player's own capsule is about 42 wide.
            if (Room >= Distance || Room >= Clearance + 50.0f)
            {
                break;
            }
        }
        return Best;
    };
    constexpr float WallClearance = 100.0f;
    // The floor under a point, traced down from the player's head height; their feet's height if there is none. Inside a hill
    // there is none either, so then the floor short of it.
    const auto OnFloor = [&](FVector At)
    {
        if (PawnExtent.Z > 0.0f)
        {
            At.Z = PawnOrigin.Z - PawnExtent.Z;
        }
        FVector Floor;
        const FVector Short = WithinReach(300.0f, WallClearance, {});
        for (const FVector& Point : { At, FVector(Short.X, Short.Y, At.Z) })
        {
            if (UKismetSystemLibrary::LineTraceSingle(Pawn, FVector(Point.X, Point.Y, PawnOrigin.Z + PawnExtent.Z), FVector(Point.X, Point.Y, Point.Z - 100000.0f), 0, false, true, Floor))
            {
                return FVector(Point.X, Point.Y, Floor.Z);
            }
        }
        return At;
    };
    // A character stands by its own capsule, whose size also says how far out it goes: its bounds take trigger volumes in
    // (Bud the Mushroom's 3 m dance radius put him 5.7 m out, under any ground that rises).
    const ACharacter* const CharacterDefault = Class->IsChildOf(ACharacter::StaticClass()) ? static_cast<const ACharacter*>(Class->GetDefaultObject()) : nullptr;
    const float HalfHeight = CharacterDefault ? CharacterDefault->GetDefaultHalfHeight() * Scale3D.Z : 0.0f;
    FVector Location = InFrontOf(Pawn, 300.0f);
    if (HalfHeight > 0.0f)
    {
        const UCapsuleComponent* const Capsule = CharacterDefault->CapsuleComponent;
        const float Radius = Capsule->GetScaledCapsuleRadius() * FMath::Max(Scale3D.X, Scale3D.Y);
        Location = WithinReach(FMath::Max(300.0f, Radius + 150.0f), Radius + 10.0f, {});
        const float Feet = PawnExtent.Z > 0.0f ? PawnOrigin.Z - PawnExtent.Z : Location.Z;
        FVector Floor;
        const bool bFloor = UKismetSystemLibrary::LineTraceSingle(Pawn, FVector(Location.X, Location.Y, PawnOrigin.Z), FVector(Location.X, Location.Y, Feet), 0, false, true, Floor);
        Location.Z = (bFloor ? Floor.Z : Feet) + HalfHeight + 2.0f;
    }
    else if (bPawn)
    {
        Location = WithinReach(300.0f, WallClearance, {});
    }
    else
    {
        Location = OnFloor(Location);
    }
    const FQuat Rotation = FRotator(0.0f, Pawn->GetActorRotation().Yaw, 0.0f).Quaternion();
    const ESpawnActorCollisionHandlingMethod Collision = bPawn ? ESpawnActorCollisionHandlingMethod::AdjustIfPossibleButAlwaysSpawn : ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    const auto Spawn = [&](const FVector& At) -> AActor*
    {
        FTransform SpawnTransform;
        SpawnTransform.Rotation = Rotation;
        SpawnTransform.Translation = At;
        SpawnTransform.Scale3D = Scale3D;
        AActor* Spawned = UGameplayStatics::BeginDeferredActorSpawnFromClass(Pawn, Class, SpawnTransform, Collision);
        if (Spawned && Mesh)
        {
            // Before the components register: AStaticMeshActor's root is a static mesh component with static mobility,
            // which couldn't be moved or have its mesh set afterwards. The component replicates, as its mesh does only
            // then.
            if (UStaticMeshComponent* MeshComponent = static_cast<AStaticMeshActor*>(Spawned)->StaticMeshComponent)
            {
                MeshComponent->Mobility = EComponentMobility::Movable;
                MeshComponent->StaticMesh = Mesh;
                if (UFunction* SetIsReplicated = MeshComponent->FindFunction(FName(L"SetIsReplicated", FNAME_Find)))
                {
                    Reflection::FParams Params(SetIsReplicated);
                    Params.Set(L"ShouldReplicate", true);
                    Params.Call(MeshComponent);
                }
            }
        }
        Spawned = Spawned ? UGameplayStatics::FinishSpawningActor(Spawned, SpawnTransform) : nullptr;
        if (Spawned && Spawned->GetRootComponent())
        {
            Spawned->SetActorScale3D(Scale3D);
        }
        return Spawned;
    };
    AActor* Actor = Spawn(Location);
    if (!Actor)
    {
        Reply(FString::Printf(TEXT("Couldn't spawn %s (an abstract class, or one that can't be spawned here)"), *Class->GetPathName()));
        return;
    }

    const bool bScaled = Actor->GetRootComponent() != nullptr;
    if (bScaled && HalfHeight <= 0.0f)
    {
        // Something bigger than the 300 units in front moves out until it clears the player. A root that can't move
        // (static mobility) is spawned again there instead; nothing has replicated it yet.
        FVector Origin;
        FVector Extent;
        Actor->GetActorBounds(false, Origin, Extent);
        const float Radius = FMath::Sqrt(Extent.X * Extent.X + Extent.Y * Extent.Y);
        const float Distance = Radius + 150.0f;
        if (Distance > 300.0f && Radius < 50000.0f)
        {
            const FVector Center = bPawn ? WithinReach(Distance, WallClearance, { Actor }) : InFrontOf(Pawn, Distance);
            const FVector ActorLocation = Actor->GetTransform().GetLocation();
            const FVector Clear(Center.X - (Origin.X - ActorLocation.X), Center.Y - (Origin.Y - ActorLocation.Y), ActorLocation.Z);
            if (!Actor->SetActorLocation(Clear, false, true))
            {
                if (AActor* Moved = Spawn(Clear))
                {
                    Actor->K2_DestroyActor();
                    Actor = Moved;
                }
            }
        }
    }

    // A plot (an LF_ Blueprint, #677) streams its level in on its own when the world manager updates the world's building
    // actors (the plot's PostUpdate); one placed now has missed that, so it picks and streams its level here, where it
    // finally stands (the clients stream the same level themselves from LevelToStream). 1.7.2 and 1.8 have no
    // LevelStreamInfo, and reading it would end the server; there the plot stays without its level.
    FString StreamedLevel;
    if (ABuildingFoundation::HasLevelStreamInfo() && Actor->IsA(ABuildingFoundation::StaticClass()))
    {
        ABuildingFoundation* Foundation = static_cast<ABuildingFoundation*>(Actor);
        if (!Foundation->bConditionalFoundation && !Foundation->LevelStreamInfo)
        {
            Foundation->SelectAndSetupMyBuildingLevel(nullptr);
        }
        StreamedLevel = Foundation->LevelStreamInfo ? Foundation->LevelToStream.ToString() : FString();
    }

    // The clients only see an actor that replicates; most objects (a StaticMeshActor, a prop) don't by default.
    const bool bReplicatedByDefault = Actor->bReplicates;
    if (!bReplicatedByDefault)
    {
        Actor->SetReplicates(true);
    }
    const bool bReplicates = Actor->bReplicates;
    Actor->ForceNetUpdate();

    const FVector Actual = Actor->GetActorScale3D();
    UE_LOG(LogFortCheats, Log, TEXT("SpawnActor: %s spawned %s (%s) at scale %g %g %g, replicates %d (by default %d)"), *GetNameSafe(PlayerController),
        *Actor->GetName(), *Class->GetPathName(), Actual.X, Actual.Y, Actual.Z, bReplicates ? 1 : 0, bReplicatedByDefault ? 1 : 0);
    Reply(FString::Printf(TEXT("Spawned %s (%s%s)%s%s%s"), *Actor->GetName(), *Class->GetPathName(), Mesh ? *FString::Printf(TEXT(" with %s"), *Mesh->GetPathName()) : TEXT(""),
        bScaled ? *FString::Printf(TEXT(" at scale %s"), *ScaleText) : TEXT(", which has no root component to scale"),
        !StreamedLevel.IsEmpty() ? *FString::Printf(TEXT(", streaming %s"), *StreamedLevel) : TEXT(""),
        !bReplicates ? TEXT("; it doesn't replicate, so only the server has it") : bReplicatedByDefault ? TEXT("") : TEXT("; Core made it replicate, as it didn't")));
#endif
}

#if WITH_SERVER_CODE
// A member the build reflects by this name with this property type, else null: fiendsenses reads nothing unreflected.
static UProperty* FindReflected(const UStruct* Owner, const wchar_t* Name, EClassCastFlags CastFlag)
{
    UProperty* Property = Owner ? Owner->FindPropertyByName(FName(Name, FNAME_Find)) : nullptr;
    return Property && Property->GetClass()->HasAnyCastFlag(CastFlag) ? Property : nullptr;
}

static FString DescribeFloat(const UStruct* Owner, const void* Container, const wchar_t* Name)
{
    UProperty* Property = FindReflected(Owner, Name, CASTCLASS_UFloatProperty);
    return Property ? FString::Printf(TEXT("%.1f"), *Property->ContainerPtrToValuePtr<float>(Container)) : FString(TEXT("?"));
}

static FString DescribeVector(const UStruct* Owner, const void* Container, const wchar_t* Name)
{
    UProperty* Property = FindReflected(Owner, Name, CASTCLASS_UStructProperty);
    if (!Property || Property->ElementSize != static_cast<int32_t>(sizeof(FVector)))
    {
        return TEXT("?");
    }
    const FVector& Value = *Property->ContainerPtrToValuePtr<FVector>(Container);
    return FString::Printf(TEXT("(%.0f, %.0f, %.0f)"), Value.X, Value.Y, Value.Z);
}

static FString DescribeBool(const UStruct* Owner, const void* Container, const wchar_t* Name)
{
    UBoolProperty* Property = static_cast<UBoolProperty*>(FindReflected(Owner, Name, CASTCLASS_UBoolProperty));
    return !Property ? FString(TEXT("?")) : Property->GetPropertyValue_InContainer(Container) ? FString(TEXT("yes")) : FString(TEXT("no"));
}

// A config's FAISenseAffiliationFilter: the bDetect* flags that are set.
static FString DescribeAffiliation(const UStruct* Owner, const void* Container)
{
    UProperty* Property = FindReflected(Owner, L"DetectionByAffiliation", CASTCLASS_UStructProperty);
    if (!Property)
    {
        return TEXT("?");
    }
    const void* Filter = Property->ContainerPtrToValuePtr<void>(Container);
    FString Flags;
    for (TFieldIterator<UBoolProperty> It(static_cast<UStructProperty*>(Property)->Struct); It; ++It)
    {
        if (It->GetPropertyValue_InContainer(Filter))
        {
            Flags += (Flags.IsEmpty() ? FString() : FString(TEXT("+"))) + It->GetName();
        }
    }
    return Flags.IsEmpty() ? FString(TEXT("none")) : Flags;
}

static TArray<UObject*>* GetSensesConfig(UObject* Perception)
{
    UArrayProperty* Array = static_cast<UArrayProperty*>(Perception ? FindReflected(Perception->GetClass(), L"SensesConfig", CASTCLASS_UArrayProperty) : nullptr);
    return Array && Cast<UObjectProperty>(Array->Inner) ? Array->ContainerPtrToValuePtr<TArray<UObject*>>(Perception) : nullptr;
}

// The player's movement as the footstep manager (9.30 CL-7095426 0xED69F0) reads it: CharacterMovement's Velocity
// (a vehicle's instead while in one) scales the noise's range, no noise at zero speed; crouching scales it down.
static FString DescribePlayerMotion(APawn* Player)
{
    ACharacter* Character = Cast<ACharacter>(Player);
    UCharacterMovementComponent* Movement = Character ? Character->CharacterMovement : nullptr;
    if (!Movement)
    {
        return TEXT("no character movement");
    }
    Reflection::FParams Crouching(Movement->FindFunction(FName(L"IsCrouching", FNAME_Find)));
    const FString Crouched = !Crouching.Call(Movement) ? FString(TEXT("?")) : Crouching.Take<bool>(L"ReturnValue") ? FString(TEXT("yes")) : FString(TEXT("no"));
    const FVector Velocity = Movement->Velocity;
    return FString::Printf(TEXT("speed %.0f cm/s (velocity %.0f, %.0f, %.0f), movement mode %d, crouching %s"),
        Velocity.Size(), Velocity.X, Velocity.Y, Velocity.Z, static_cast<int32_t>(Movement->MovementMode), *Crouched);
}

// The world's hearing senses (UAISystem::PerceptionSystem's Senses). The footstep manager queues the players'
// footsteps in NoiseEvents (9.30 RegisterEventsBatch 0x36811A0) and UAISense_Hearing::Update (0x36839B0) delivers
// them to the listeners in range and affiliation, then empties the queue. A queue that keeps growing between samples
// means the sense isn't updating; an entry from the player is a footstep made since the last update.
static FString DescribeHearingSenses(APawn* Player)
{
    UWorld* World = Player->GetWorld();
    UObject* AISystem = World ? reinterpret_cast<UObject*>(World->GetAISystem()) : nullptr;
    UProperty* SystemProperty = AISystem ? FindReflected(AISystem->GetClass(), L"PerceptionSystem", CASTCLASS_UObjectProperty) : nullptr;
    UObject* System = SystemProperty ? *SystemProperty->ContainerPtrToValuePtr<UObject*>(AISystem) : nullptr;
    UArrayProperty* SensesProperty = System ? static_cast<UArrayProperty*>(FindReflected(System->GetClass(), L"Senses", CASTCLASS_UArrayProperty)) : nullptr;
    UClass* HearingClass = FindObject<UClass>(nullptr, L"/Script/AIModule.AISense_Hearing");
    if (!SensesProperty || !Cast<UObjectProperty>(SensesProperty->Inner) || !HearingClass)
    {
        return TEXT(" no AI perception system");
    }
    FString Result;
    for (UObject* Sense : *SensesProperty->ContainerPtrToValuePtr<TArray<UObject*>>(System))
    {
        if (!Sense || !Sense->IsA(HearingClass))
        {
            continue;
        }
        UArrayProperty* EventsProperty = static_cast<UArrayProperty*>(FindReflected(Sense->GetClass(), L"NoiseEvents", CASTCLASS_UArrayProperty));
        UStructProperty* EventProperty = EventsProperty ? Cast<UStructProperty>(EventsProperty->Inner) : nullptr;
        if (!EventProperty)
        {
            Result += FString::Printf(TEXT(" %s (noise queue unavailable)"), *Sense->GetName());
            continue;
        }
        const UScriptStruct* Event = EventProperty->Struct;
        UProperty* Instigator = FindReflected(Event, L"Instigator", CASTCLASS_UObjectProperty);
        const FScriptArray& Events = *EventsProperty->ContainerPtrToValuePtr<FScriptArray>(Sense);
        int32_t FromPlayer = 0;
        FString Last;
        for (int32_t Index = 0; Index < Events.Num(); ++Index)
        {
            const uint8_t* Entry = static_cast<const uint8_t*>(Events.GetData()) + static_cast<size_t>(Index) * EventProperty->ElementSize;
            if (Instigator && *Instigator->ContainerPtrToValuePtr<UObject*>(Entry) == Player)
            {
                ++FromPlayer;
                Last = FString::Printf(TEXT(", newest loudness %s, max range %s, at %s"), *DescribeFloat(Event, Entry, L"Loudness"),
                    *DescribeFloat(Event, Entry, L"MaxRange"), *DescribeVector(Event, Entry, L"NoiseLocation"));
            }
        }
        Result += FString::Printf(TEXT(" %s: %d noise events queued, %d from the player%s"), *Sense->GetName(), Events.Num(), FromPlayer, *Last);
    }
    return Result.IsEmpty() ? FString(TEXT(" no hearing sense registered")) : Result;
}

// The listener's config objects. The perception mode (9.30 UFortAIPerceptionComponent 0xF221F0: 1 dormant,
// 2 alert) writes SightRadius, PeripheralVisionAngleDegrees, AutoSuccessRangeFromLastSeenLocation, HearingRange and
// LoSHearingRange into them from the pawn's stats row, so they show the mode the Fiend is in.
static FString DescribeSenseConfigs(UObject* Perception)
{
    TArray<UObject*>* Configs = GetSensesConfig(Perception);
    if (!Configs)
    {
        return TEXT(" unavailable");
    }
    FString Result;
    for (UObject* Config : *Configs)
    {
        if (!Config)
        {
            continue;
        }
        const UClass* Class = Config->GetClass();
        Result += FString::Printf(TEXT(" %s[max age %s, starts enabled %s"), *Class->GetName(), *DescribeFloat(Class, Config, L"MaxAge"),
            *DescribeBool(Class, Config, L"bStartsEnabled"));
        for (const wchar_t* Name : { L"SightRadius", L"LoseSightRadius", L"PeripheralVisionAngleDegrees", L"AutoSuccessRangeFromLastSeenLocation", L"HearingRange", L"LoSHearingRange" })
        {
            if (FindReflected(Class, Name, CASTCLASS_UFloatProperty))
            {
                Result += FString::Printf(TEXT(", %s %s"), Name, *DescribeFloat(Class, Config, Name));
            }
        }
        Result += FString::Printf(TEXT(", detects %s]"), *DescribeAffiliation(Class, Config));
    }
    return Result.IsEmpty() ? FString(TEXT(" none")) : Result;
}

// The player's record in this listener (UAIPerceptionComponent::GetActorsPerception): the last stimulus each sense
// gave from it, named by UAIPerceptionSystem::GetSenseClassForStimulus. No record: no sense ever delivered the player.
static FString DescribePlayerStimuli(UObject* Perception, APawn* Player)
{
    UFunction* Query = Perception ? Perception->FindFunction(FName(L"GetActorsPerception", FNAME_Find)) : nullptr;
    UStructProperty* InfoProperty = static_cast<UStructProperty*>(FindReflected(Query, L"Info", CASTCLASS_UStructProperty));
    UClass* SystemClass = FindObject<UClass>(nullptr, L"/Script/AIModule.AIPerceptionSystem");
    UObject* System = SystemClass ? SystemClass->GetDefaultObject() : nullptr;
    UFunction* SenseOf = System ? System->FindFunction(FName(L"GetSenseClassForStimulus", FNAME_Find)) : nullptr;
    UClass* HearingClass = FindObject<UClass>(nullptr, L"/Script/AIModule.AISense_Hearing");
    if (!InfoProperty || !FindReflected(Query, L"Actor", CASTCLASS_UObjectProperty))
    {
        return TEXT(" unavailable");
    }
    Reflection::FParams Params(Query, true);
    if (!Params.Set(L"Actor", static_cast<AActor*>(Player)) || !Params.Call(Perception))
    {
        return TEXT(" unavailable");
    }
    if (!Params.Take<bool>(L"ReturnValue"))
    {
        return TEXT(" no record of the player (no sense ever delivered a stimulus from it)");
    }

    const void* Info = Params.GetAddress(L"Info");
    const UScriptStruct* InfoStruct = InfoProperty->Struct;
    UArrayProperty* StimuliProperty = static_cast<UArrayProperty*>(FindReflected(InfoStruct, L"LastSensedStimuli", CASTCLASS_UArrayProperty));
    UStructProperty* StimulusProperty = StimuliProperty ? Cast<UStructProperty>(StimuliProperty->Inner) : nullptr;
    if (!Info || !StimulusProperty)
    {
        return TEXT(" stimuli unavailable");
    }
    const UScriptStruct* Stimulus = StimulusProperty->Struct;
    UProperty* Strength = FindReflected(Stimulus, L"Strength", CASTCLASS_UFloatProperty);
    const FScriptArray& Stimuli = *StimuliProperty->ContainerPtrToValuePtr<FScriptArray>(Info);
    FString Result = FString::Printf(TEXT(" hostile %s;"), *DescribeBool(InfoStruct, Info, L"bIsHostile"));
    bool bHearing = false;
    for (int32_t Index = 0; Index < Stimuli.Num(); ++Index)
    {
        const uint8_t* Entry = static_cast<const uint8_t*>(Stimuli.GetData()) + static_cast<size_t>(Index) * StimulusProperty->ElementSize;
        UClass* Sense = nullptr;
        if (SenseOf)
        {
            Reflection::FParams SenseParams(SenseOf, true);
            if (SenseParams.Set(L"WorldContextObject", static_cast<UObject*>(Player)) && SenseParams.CopyStruct(L"Stimulus", Entry) && SenseParams.Call(System))
            {
                Sense = SenseParams.Take<UClass*>(L"ReturnValue");
            }
        }
        // A sense ID that never gave a stimulus keeps FAIStimulus's defaults: no sense, strength -1.
        if (!Sense && (!Strength || *Strength->ContainerPtrToValuePtr<float>(Entry) < 0.f))
        {
            continue;
        }
        bHearing |= Sense && HearingClass && Sense->IsChildOf(HearingClass);
        Result += FString::Printf(TEXT(" %s[age %s of %s, sensed %s, strength %s, at %s, listener at %s]"),
            Sense ? *Sense->GetName() : *FString::Printf(TEXT("sense #%d"), Index), *DescribeFloat(Stimulus, Entry, L"Age"),
            *DescribeFloat(Stimulus, Entry, L"ExpirationAge"), *DescribeBool(Stimulus, Entry, L"bSuccessfullySensed"),
            *DescribeFloat(Stimulus, Entry, L"Strength"), *DescribeVector(Stimulus, Entry, L"StimulusLocation"),
            *DescribeVector(Stimulus, Entry, L"ReceiverLocation"));
    }
    if (!bHearing)
    {
        Result += TEXT(" no hearing stimulus from the player");
    }
    return Result;
}

static FString DescribePerceivedPlayer(UObject* Perception, APawn* Player)
{
    UFunction* Query = Perception ? Perception->FindFunction(FName(L"GetCurrentlyPerceivedActors", FNAME_Find)) : nullptr;
    TArray<UObject*>* Configs = GetSensesConfig(Perception);
    if (!Configs || !Query)
    {
        return TEXT("sense query unavailable");
    }

    // The hearing implementation in Mash is Athena-specific. Ask for the class each live config uses.
    FString Senses;
    for (UObject* Config : *Configs)
    {
        UProperty* Impl = Config ? Config->GetClass()->FindPropertyByName(FName(L"Implementation", FNAME_Find)) : nullptr;
        if (!Cast<UObjectProperty>(Impl))
        {
            continue;
        }
        UClass* Sense = *Impl->ContainerPtrToValuePtr<UClass*>(Config);
        Reflection::FParams Params(Query, true);
        if (Sense && Params.Has(L"OutActors") && Params.Set(L"SenseToUse", Sense) && Params.Call(Perception))
        {
            const auto* Actors = Params.Get<TArray<AActor*>>(L"OutActors");
            Senses += FString::Printf(TEXT(" %s=%s"), *Sense->GetName(), !Actors ? TEXT("?") : Actors->Contains(Player) ? TEXT("yes") : TEXT("no"));
        }
    }
    return Senses.IsEmpty() ? FString(TEXT("no queryable sense configs")) : Senses;
}
#endif

void UFortCheatManager::FiendSenses(const FString& Arguments)
{
#if WITH_SERVER_CODE
    AFortPlayerController* PC = GetPlayerController();
    APawn* Player = PC ? PC->GetPawn() : nullptr;
    UClass* ControllerClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.AthenaAIController");
    if (!Player || !ControllerClass || !UGameplayStatics::FindStaticFunction_GetAllActorsOfClass())
    {
        Reply(TEXT("FiendSenses needs a possessed player and Battle Royale AI"));
        return;
    }

    struct FSample
    {
        AController* Controller;
        APawn* Pawn;
        float Distance;
    };
    TArray<FSample> Samples;
    for (AActor* Actor : UGameplayStatics::GetAllActorsOfClass(Player, ControllerClass))
    {
        AController* Controller = Cast<AController>(Actor);
        APawn* Pawn = Controller ? Controller->GetPawn() : nullptr;
        if (Pawn && !Pawn->IsPendingKill())
        {
            Samples.Add({Controller, Pawn, (Pawn->GetTransform().GetLocation() - Player->GetTransform().GetLocation()).Size()});
        }
    }
    if (Samples.Num() == 0)
    {
        Reply(TEXT("No possessed Athena AI pawns in this world"));
        return;
    }

    Reply(FString::Printf(TEXT("FiendSenses player %s: %s; hearing:%s"), *Player->GetName(), *DescribePlayerMotion(Player), *DescribeHearingSenses(Player)));
    const int32_t Count = FMath::Min(Samples.Num(), 3);
    Sort(Samples.GetData(), Samples.Num(), [](const FSample& A, const FSample& B) { return A.Distance < B.Distance; });
    for (int32_t Index = 0; Index < Count; ++Index)
    {
        const FSample& Sample = Samples[Index];
        AController* AI = Sample.Controller;
        Reflection::FParams Component(AI->FindFunction(FName(L"GetAIPerceptionComponent", FNAME_Find)));
        UObject* Perception = Component.Call(AI) ? Component.Take<UObject*>(L"ReturnValue") : nullptr;
        Reflection::FParams Goal(AI->FindFunction(FName(L"GetGoalActor", FNAME_Find)));
        FString GoalName = Goal.Call(AI) ? GetNameSafe(Goal.Take<AActor*>(L"ReturnValue")) : FString(TEXT("unavailable"));
        Reflection::FParams Move(AI->FindFunction(FName(L"GetMoveStatus", FNAME_Find)));
        int32_t Status = Move.Call(AI) ? Move.Take<uint8_t>(L"ReturnValue") : -1;
        Reply(FString::Printf(TEXT("FiendSenses %s (%s), player %s at %.0f cm, goal %s, move status %d, senses:%s"),
            *Sample.Pawn->GetName(), *AI->GetName(), *Player->GetName(), Sample.Distance, *GoalName, Status, *DescribePerceivedPlayer(Perception, Player)));
        Reply(FString::Printf(TEXT("FiendSenses %s configs:%s"), *Sample.Pawn->GetName(), *DescribeSenseConfigs(Perception)));
        Reply(FString::Printf(TEXT("FiendSenses %s player stimuli:%s"), *Sample.Pawn->GetName(), *DescribePlayerStimuli(Perception, Player)));
    }
#endif
}

void UFortCheatManager::TvVideo(const FString& Arguments)
{
#if WITH_SERVER_CODE
    // The option is plain text: only the options menu's text box has a limit (15.20 0x5BE8980), so the values travel, save and
    // replicate whole. Set as the menu's own change is (ServerUpdateActorOptions -> SetPropertyOverrides).
    constexpr int32_t LongestId = 64;
    const TArray<FString> Words = SplitWords(Arguments);
    bool bIsId = Words.Num() == 1 && Words[0].Len() <= LongestId;
    for (int32_t Index = 0; bIsId && Index < Words[0].Len(); ++Index)
    {
        const wchar_t Char = Words[0][Index];
        bIsId = (Char >= L'0' && Char <= L'9') || (Char >= L'A' && Char <= L'Z') || (Char >= L'a' && Char <= L'z');
    }
    if (!bIsId)
    {
        Reply(TEXT("Usage: tvvideo <id | reset>, looking at a Creative TV; an id is letters and digits, and capitals count"));
        return;
    }
    FVector Start;
    FRotator View;
    if (!GetPlayerViewPoint(Start, View))
    {
        Reply(TEXT("You have no pawn to look with"));
        return;
    }
    if (!UFortActorOptionsComponent::StaticClass() || !UGameplayStatics::FindStaticFunction_GetAllActorsOfClass())
    {
        Reply(TEXT("This build has no Creative device options"));
        return;
    }

    const auto FindVideoOption = [](AActor* Device, UFortActorOptionsComponent*& OutComponent) -> UPlaylistUserOptionBase*
    {
        for (UActorComponent* const Component : Device->GetComponentsByClass(UFortActorOptionsComponent::StaticClass()))
        {
            OutComponent = static_cast<UFortActorOptionsComponent*>(Component);
            UPlaylistUserOptions* const Options = OutComponent->PlayerOptions;
            if (!Options)
            {
                continue;
            }
            for (UPlaylistUserOptionBase* const Option : Options->Options)
            {
                if (Option && static_cast<FString>(Option->OptionKey) == FString(TEXT("VideoID")))
                {
                    return Option;
                }
            }
        }
        return nullptr;
    };
    // The one the line of sight passes closest to; its screen doesn't block every trace. Its centre is its base's, the range
    // spheres being the largest part of its bounds, so the screen is off it by up to a wall's height.
    constexpr float FarthestMiss = 450.0f;
    const FVector Direction = View.Vector();
    float BestMissSquared = FarthestMiss * FarthestMiss;
    AActor* Device = nullptr;
    UFortActorOptionsComponent* DeviceOptions = nullptr;
    UPlaylistUserOptionBase* VideoOption = nullptr;
    // Each class is asked once: an island has thousands of pieces.
    TMap<UClass*, bool> ClassHasOption;
    for (AActor* const Actor : UGameplayStatics::GetAllActorsOfClass(GetPlayerController(), ABuildingActor::StaticClass()))
    {
        if (!Actor)
        {
            continue;
        }
        const bool* const Known = ClassHasOption.Find(Actor->GetClass());
        if (Known && !*Known)
        {
            continue;
        }
        UFortActorOptionsComponent* Component = nullptr;
        UPlaylistUserOptionBase* const Option = FindVideoOption(Actor, Component);
        if (!Known)
        {
            ClassHasOption.Add(Actor->GetClass(), Option != nullptr);
        }
        if (!Option)
        {
            continue;
        }
        FVector Origin;
        FVector Extent;
        Actor->GetActorBounds(true, Origin, Extent);
        const FVector Offset = Origin - Start;
        const float Ahead = Offset.X * Direction.X + Offset.Y * Direction.Y + Offset.Z * Direction.Z;
        const float MissSquared = Offset.X * Offset.X + Offset.Y * Offset.Y + Offset.Z * Offset.Z - Ahead * Ahead;
        if (Ahead > 0.0f && MissSquared < BestMissSquared)
        {
            BestMissSquared = MissSquared;
            Device = Actor;
            DeviceOptions = Component;
            VideoOption = Option;
        }
    }
    if (!Device)
    {
        Reply(TEXT("You aren't looking at a Creative TV"));
        return;
    }
    const bool bReset = Words[0].Equals(TEXT("reset"), ESearchCase::IgnoreCase);
    TMap<FString, FString> Values;
    Values.Add(VideoOption->GetOptionKey(true), bReset ? FString() : Words[0]);
    if (!DeviceOptions->SetPropertyOverrideValues(Values))
    {
        Reply(TEXT("The TV didn't take the video ID"));
        return;
    }
    Reply(bReset ? FString(TEXT("The TV shows its default stream again")) : FString::Printf(TEXT("The TV's video ID is %s. If it keeps showing the old one, turn it off and on"), *Words[0]));
#endif
}

void UFortCheatManager::TpActor(const FString& Arguments)
{
#if WITH_SERVER_CODE
    // #146. The actors are those whose class (or a parent class) has the name or part of it, or whose own name has it;
    // a path means that class and its subclasses. Index 1 is the nearest, 2 the next, and so on.
    const TArray<FString> Words = SplitWords(Arguments);
    const FString Usage = TEXT("Usage: tpactor <class, name or path> [n], n 1 for the nearest (the default), 2 for the next (\"tpactor Tiered_Chest\", \"tpactor BuildingContainer 3\")");
    if (Words.Num() == 0 || Words.Num() > 2)
    {
        Reply(Usage);
        return;
    }
    int32_t Wanted = 1;
    if (Words.Num() == 2)
    {
        wchar_t* End = nullptr;
        const int32_t Value = FCString::Strtoi(*Words[1], &End, 10);
        if (!End || *End != L'\0' || Value < 1 || Value > 1000000)
        {
            Reply(Usage);
            return;
        }
        Wanted = Value;
    }

    AFortPlayerController* PlayerController = GetPlayerController();
    APawn* Pawn = PlayerController ? PlayerController->GetPawn() : nullptr;
    if (!Pawn)
    {
        Reply(TEXT("No pawn to teleport"));
        return;
    }
    if (!UGameplayStatics::FindStaticFunction_GetAllActorsOfClass())
    {
        Reply(TEXT("TpActor needs GameplayStatics.GetAllActorsOfClass, which this build doesn't have"));
        return;
    }

    const FString& Query = Words[0];
    TArray<AActor*> Matches;
    const auto IsCandidate = [&](const AActor* Actor)
    {
        // Not the player's own pawn or what it carries, nor what has no place in the world (infos, controllers).
        return Actor && Actor != Pawn && Actor->GetRootComponent() && Actor->GetOwner() != Pawn && Actor->GetOwner() != PlayerController;
    };
    if (Query.Contains(TEXT("/"), ESearchCase::CaseSensitive))
    {
        UClass* Class = FindActorClass(Query);
        if (!Class || !Class->IsChildOf(AActor::StaticClass()))
        {
            Reply(FString::Printf(TEXT("No actor class at '%s'"), *Query));
            return;
        }
        for (AActor* Actor : UGameplayStatics::GetAllActorsOfClass(Pawn, Class))
        {
            if (IsCandidate(Actor))
            {
                Matches.Add(Actor);
            }
        }
    }
    else
    {
        const FString Term = Simplified(Query);
        if (Term.IsEmpty())
        {
            Reply(Usage);
            return;
        }
        // Each class is checked once: its name or a parent's, up to AActor.
        TMap<UClass*, bool> ClassMatches;
        const auto ClassMatch = [&](UClass* Class)
        {
            if (const bool* Found = ClassMatches.Find(Class))
            {
                return *Found;
            }
            bool bMatch = false;
            for (UClass* Super = Class; Super && !bMatch; Super = Super == AActor::StaticClass() ? nullptr : Super->GetSuperClass())
            {
                bMatch = Simplified(Super->GetName()).Contains(Term, ESearchCase::CaseSensitive);
            }
            ClassMatches.Add(Class, bMatch);
            return bMatch;
        };
        for (AActor* Actor : UGameplayStatics::GetAllActorsOfClass(Pawn, AActor::StaticClass()))
        {
            if (IsCandidate(Actor) && (ClassMatch(Actor->GetClass()) || Simplified(Actor->GetName()).Contains(Term, ESearchCase::CaseSensitive)))
            {
                Matches.Add(Actor);
            }
        }
    }
    if (Matches.Num() == 0)
    {
        Reply(FString::Printf(TEXT("No actor in the world matches '%s' (give part of its class or its name)"), *Query));
        return;
    }
    // Something you can see comes before what has no bounds at all, a mission's or a manager's logic actor at the
    // world's origin (#147: "tpactor StormChest_C" went to Mission_StormChest_C_0, not a chest). Only those, if that's
    // all there is.
    const auto HasBounds = [](AActor* Actor)
    {
        FVector Origin;
        FVector Extent;
        Actor->GetActorBounds(false, Origin, Extent);
        return Extent.X > 0.0f || Extent.Y > 0.0f || Extent.Z > 0.0f;
    };
    if (Matches.ContainsByPredicate(HasBounds))
    {
        Matches.RemoveAll([&HasBounds](AActor* Actor) { return !HasBounds(Actor); });
    }
    if (Wanted > static_cast<int32_t>(Matches.Num()))
    {
        Reply(FString::Printf(TEXT("Only %d actors match '%s'"), static_cast<int32_t>(Matches.Num()), *Query));
        return;
    }

    const FVector PawnLocation = Pawn->GetTransform().GetLocation();
    const auto DistanceSquared = [&](const FVector& Location)
    {
        return FMath::Square(Location.X - PawnLocation.X) + FMath::Square(Location.Y - PawnLocation.Y) + FMath::Square(Location.Z - PawnLocation.Z);
    };
    TArray<TPair<float, AActor*>> ByDistance;
    ByDistance.Reserve(Matches.Num());
    for (AActor* Actor : Matches)
    {
        ByDistance.Add({ DistanceSquared(Actor->GetTransform().GetLocation()), Actor });
    }
    Sort(ByDistance.GetData(), ByDistance.Num(), [](const TPair<float, AActor*>& A, const TPair<float, AActor*>& B) { return A.Key < B.Key; });
    AActor* Target = ByDistance[Wanted - 1].Value;

    // On top of it: its bounds (what collides, else all of it) give its top, and a trace down from just over that lands
    // the pawn on what is there, the actor itself or the floor under one that doesn't collide. An actor under the map
    // finds nothing below it, so the trace goes again from high above, down to the ground over it. The pawn's feet go on
    // the hit, and the engine's TeleportTo moves it out of anything it would stand in.
    constexpr float TraceClearance = 100.0f;
    constexpr float TraceHeight = 50000.0f;
    constexpr float TraceDepth = 100000.0f;
    FVector Origin;
    FVector Extent;
    Target->GetActorBounds(true, Origin, Extent);
    if (Extent.X <= 0.0f && Extent.Y <= 0.0f && Extent.Z <= 0.0f)
    {
        Target->GetActorBounds(false, Origin, Extent);
    }
    if ((Extent.X <= 0.0f && Extent.Y <= 0.0f && Extent.Z <= 0.0f) || Extent.Z > TraceHeight)
    {
        Origin = Target->GetTransform().GetLocation();
        Extent = FVector(0.0f, 0.0f, 0.0f);
    }
    FVector PawnOrigin;
    FVector PawnExtent;
    Pawn->GetActorBounds(true, PawnOrigin, PawnExtent);
    // How far the pawn's location is over its feet (its capsule's half height; a standing player's 90 if it has none).
    const float FeetOffset = PawnExtent.Z > 0.0f ? PawnLocation.Z - (PawnOrigin.Z - PawnExtent.Z) : 90.0f;
    const float Top = Origin.Z + Extent.Z;
    const float Bottom = Origin.Z - Extent.Z;
    FVector Floor;
    bool bFloor = UKismetSystemLibrary::LineTraceSingle(Pawn, FVector(Origin.X, Origin.Y, Top + TraceClearance), FVector(Origin.X, Origin.Y, Bottom - TraceDepth), 0, false, true, Floor);
    bool bAboveMap = false;
    if (!bFloor)
    {
        bFloor = UKismetSystemLibrary::LineTraceSingle(Pawn, FVector(Origin.X, Origin.Y, Top + TraceHeight), FVector(Origin.X, Origin.Y, Bottom - TraceDepth), 0, false, true, Floor);
        bAboveMap = bFloor && Floor.Z > Top;
    }
    const FVector Destination = bFloor ? FVector(Floor.X, Floor.Y, Floor.Z + FeetOffset + 2.0f) : FVector(Origin.X, Origin.Y, Top + FeetOffset + TraceClearance);
    const FRotator Rotation = Pawn->GetActorRotation();
    bool bTeleported = false;
    for (int32_t Attempt = 0; Attempt < 4 && !bTeleported; ++Attempt)
    {
        bTeleported = Pawn->TeleportTo(FVector(Destination.X, Destination.Y, Destination.Z + 100.0f * static_cast<float>(Attempt)), Rotation);
    }
    const FString What = FString::Printf(TEXT("%s (%s), %d of %d matching"), *Target->GetName(), *Target->GetClass()->GetName(), Wanted, static_cast<int32_t>(Matches.Num()));
    if (!bTeleported)
    {
        Reply(FString::Printf(TEXT("Can't teleport on top of %s: there's no room there"), *What));
        return;
    }
    const float Distance = FMath::Sqrt(ByDistance[Wanted - 1].Key) / 100.0f;
    UE_LOG(LogFortCheats, Log, TEXT("TpActor: %s to %s at X=%.1f Y=%.1f Z=%.1f (floor %d, above the map %d)"), *GetNameSafe(PlayerController), *What,
        Destination.X, Destination.Y, Destination.Z, bFloor ? 1 : 0, bAboveMap ? 1 : 0);
    Reply(FString::Printf(TEXT("Teleported to %s, %.0fm away%s"), *What, Distance,
        bAboveMap ? TEXT("; it's under the map, so onto the ground over it") : bFloor ? TEXT("") : TEXT("; no floor found under it, so just over it")));
#endif
}

#if WITH_SERVER_CODE
// ---- "cheat teleportto" and "cheat bring" (#155) -------------------------------------------------------------------

// Puts Pawn on the floor Distance away from Anchor (a pawn) at the yaw Direction, facing Facing. A wall between them
// brings the spot back to this side of it, a trace down from the anchor's height finds the floor there, and the
// engine's TeleportTo moves the pawn out of anything it would stand in; failing all that, next to the anchor itself.
static bool TeleportNextTo(APawn* Pawn, const AActor* Anchor, float Distance, float Direction, float Facing)
{
    constexpr float WallClearance = 60.0f;
    constexpr float TraceUp = 50.0f;
    constexpr float TraceDown = 3000.0f;
    const FVector AnchorLocation = Anchor->GetTransform().GetLocation();
    const float Radians = Direction * 3.14159265f / 180.0f;
    const FVector Wanted(AnchorLocation.X + FMath::Cos(Radians) * Distance, AnchorLocation.Y + FMath::Sin(Radians) * Distance, AnchorLocation.Z);
    FVector Spot = Wanted;
    FVector Wall;
    if (UKismetSystemLibrary::LineTraceSingle(Pawn, AnchorLocation, Wanted, 0, false, true, Wall))
    {
        const float Reach = FMath::Max(0.0f, FMath::Sqrt(FMath::Square(Wall.X - AnchorLocation.X) + FMath::Square(Wall.Y - AnchorLocation.Y)) - WallClearance);
        Spot = FVector(AnchorLocation.X + FMath::Cos(Radians) * Reach, AnchorLocation.Y + FMath::Sin(Radians) * Reach, AnchorLocation.Z);
    }

    FVector PawnOrigin;
    FVector PawnExtent;
    Pawn->GetActorBounds(true, PawnOrigin, PawnExtent);
    const float FeetOffset = PawnExtent.Z > 0.0f ? Pawn->GetTransform().GetLocation().Z - (PawnOrigin.Z - PawnExtent.Z) : 90.0f;
    FVector Floor;
    const bool bFloor = UKismetSystemLibrary::LineTraceSingle(Pawn, FVector(Spot.X, Spot.Y, Spot.Z + TraceUp), FVector(Spot.X, Spot.Y, Spot.Z - TraceDown), 0, false, true, Floor);
    const FVector Destination = bFloor ? FVector(Floor.X, Floor.Y, Floor.Z + FeetOffset + 2.0f) : Spot;
    const FRotator Rotation(0.0f, Facing, 0.0f);
    for (int32_t Attempt = 0; Attempt < 3; ++Attempt)
    {
        if (Pawn->TeleportTo(FVector(Destination.X, Destination.Y, Destination.Z + 100.0f * static_cast<float>(Attempt)), Rotation))
        {
            return true;
        }
    }
    return Pawn->TeleportTo(FVector(AnchorLocation.X, AnchorLocation.Y, AnchorLocation.Z + 2.0f * FeetOffset), Rotation);
}

// The yaw from one actor to another.
static float YawTowards(const AActor* From, const AActor* To)
{
    const FVector A = From->GetTransform().GetLocation();
    const FVector B = To->GetTransform().GetLocation();
    return FMath::Atan2(B.Y - A.Y, B.X - A.X) * 180.0f / 3.14159265f;
}

// The pawn a player or bot plays now, when it is alive.
static APawn* LivePawnOf(AController* Controller)
{
    APawn* Pawn = Controller ? Controller->GetPawn() : nullptr;
    AFortPawn* FortPawn = Pawn ? Cast<AFortPawn>(reinterpret_cast<UObject*>(Pawn)) : nullptr;
    return Pawn && !(FortPawn && FortPawn->IsDead()) ? Pawn : nullptr;
}

// The words of a command's arguments as one name ("Big Bob").
static FString JoinedName(const FString& Arguments)
{
    FString Name;
    for (const FString& Word : SplitWords(Arguments))
    {
        Name += (Name.IsEmpty() ? TEXT("") : TEXT(" ")) + Word;
    }
    // "/Bob/" names a player the way a cheat's target does.
    if (Name.Len() > 2 && Name[0] == L'/' && Name[Name.Len() - 1] == L'/')
    {
        Name = Name.Mid(1, Name.Len() - 2);
    }
    return Name;
}
#endif

void UFortCheatManager::TeleportTo(const FString& Arguments)
{
#if WITH_SERVER_CODE
    const FString Name = JoinedName(Arguments);
    if (Name.IsEmpty())
    {
        Reply(TEXT("Usage: teleportto <player>, their name or its start (\"teleportto Bob\"): you go next to them"));
        return;
    }
    AFortPlayerController* PlayerController = GetPlayerController();
    APawn* Pawn = LivePawnOf(PlayerController);
    if (!Pawn)
    {
        Reply(TEXT("You have no pawn to teleport"));
        return;
    }
    FString Error;
    // Bots too (#509): the name in the game is the bot's player state's, and its pawn is the one to go to.
    AController* Target = FindCheatTargetController(PlayerController, Name, Error, true);
    if (!Target)
    {
        Reply(Error);
        return;
    }
    const FString TargetName = PlayerNameOf(Target);
    APawn* TargetPawn = Target->GetPawn();
    if (reinterpret_cast<UObject*>(Target) == reinterpret_cast<UObject*>(PlayerController) || TargetPawn == Pawn)
    {
        Reply(TEXT("That's you"));
        return;
    }
    if (!TargetPawn)
    {
        Reply(FString::Printf(TEXT("%s has no pawn to teleport to (dead, or in the aircraft)"), *TargetName));
        return;
    }

    // In front of them, facing them.
    const float TargetYaw = TargetPawn->GetActorRotation().Yaw;
    if (!TeleportNextTo(Pawn, TargetPawn, 150.0f, TargetYaw, TargetYaw + 180.0f))
    {
        Reply(FString::Printf(TEXT("Can't teleport to %s: there's no room there"), *TargetName));
        return;
    }
    UE_LOG(LogFortCheats, Log, TEXT("TeleportTo: %s to %s (%s)"), *GetNameSafe(PlayerController), *TargetName, *GetNameSafe(TargetPawn));
    Reply(FString::Printf(TEXT("Teleported to %s"), *TargetName));
#endif
}

#if WITH_SERVER_CODE
// The player's pawn to the first of Spots with room for it, out of its vehicle and without its speed, and its client told
// at once: it learns of a server teleport only from its next move's correction (#1089), and then without the levels there.
static bool TeleportPlayerPawn(AFortPlayerController* PlayerController, APawn* Pawn, const TArray<FVector>& Spots, FString& OutError)
{
    // Out of the vehicle first: its seat holds the pawn.
    AFortPlayerPawn* const PlayerPawn = Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(Pawn));
    if (PlayerPawn && PlayerPawn->GetVehicleActor())
    {
        PlayerPawn->ServerOnExitVehicle();
        if (PlayerPawn->GetVehicleActor())
        {
            OutError = TEXT("Can't teleport: you can't leave your vehicle here");
            return false;
        }
    }
    // A fall or a skydive ends here: its speed would count as the landing's.
    ACharacter* const Character = Cast<ACharacter>(reinterpret_cast<UObject*>(Pawn));
    if (UCharacterMovementComponent* const Movement = Character ? static_cast<UCharacterMovementComponent*>(Character->CharacterMovement) : nullptr)
    {
        Movement->Velocity = FVector(0.0f, 0.0f, 0.0f);
    }
    const FVector Before = Pawn->GetTransform().GetLocation();
    const FRotator Rotation = Pawn->GetActorRotation();
    if (!Spots.ContainsByPredicate([Pawn, &Rotation](const FVector& Spot) { return Pawn->TeleportTo(Spot, Rotation); }))
    {
        OutError = TEXT("Can't teleport: there's no room there");
        return false;
    }
    const FVector After = Pawn->GetTransform().GetLocation();
    PlayerController->ClientSetLocation(After, PlayerController->GetControlRotation());
    // The client waits for its loading there, so not for a place it already has around it.
    constexpr float LoadedDistance = 10000.0f;
    if ((After - Before).Size() > LoadedDistance)
    {
        PlayerController->ClientFlushLevelStreaming();
    }
    return true;
}
#endif

bool UFortCheatManager::HasTeleportToMapMarker()
{
    return FindStaticFunction_TeleportToMapMarker() || AFortPlayerControllerAthena::HasTeleportToMapMarker();
}

void UFortCheatManager::TeleportToMapMarker()
{
    // Typed without "cheat": a client asks its server, as Fly does. By the controller's role: UNetDriver::GetNetMode is
    // resolved on the server only (ResolveNetMode).
    AFortPlayerController* const Player = GetPlayerController();
    if (Player && static_cast<ENetRole>(Player->Role) != ROLE_Authority)
    {
        Player->ServerCheat(TEXT("TeleportToMapMarker"));
        return;
    }
#if WITH_SERVER_CODE
    // 21.40's (0x14AAF42E0): an AFortPlayerControllerAthena's MarkerComponent, its GetCurrentLocationMarker and that
    // marker's GetCurrentPosition; what it did with the position is compiled out there too. Every build's exec jumps to the
    // shared empty function (8.51 0xA40010, 12.00 0xD49F50, 14.10 0xA51C30). Best guess at the rest: the height is what a
    // trace from above the island hits, as a marker placed on the map has none worth trusting.
    AFortPlayerController* PlayerController = GetPlayerController();
    AFortPlayerControllerAthena* AthenaController = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(PlayerController));
    if (!AthenaController)
    {
        Reply(TEXT("TeleportToMapMarker needs Battle Royale"));
        return;
    }
    APawn* Pawn = LivePawnOf(PlayerController);
    if (!Pawn)
    {
        Reply(TEXT("You have no pawn to teleport (dead, or in the aircraft)"));
        return;
    }
    const TOptional<FVector> Marker = AthenaController->GetMapMarkerPosition();
    if (!Marker.IsSet())
    {
        Reply(TEXT("You have no marker on the map: place one first"));
        return;
    }

    // Simple collision, which the pawn stands on, not a tree's leaves. From Chapter 2 a water body doesn't block the
    // Visibility trace, which goes on to its bed: the higher of the two.
    const FVector Position = Marker.GetValue();
    const FVector Top(Position.X, Position.Y, FMath::Max(30000.0f, Position.Z + 5000.0f));
    const FVector Bottom(Position.X, Position.Y, -50000.0f);
    FVector Floor;
    bool bFloor = UKismetSystemLibrary::LineTraceSingle(Pawn, Top, Bottom, 0, false, true, Floor);
    const uint8_t WaterTraceType = AFortAthenaMapInfo::GetWaterTraceType();
    FVector Surface;
    const bool bWater = WaterTraceType != UCollisionProfile::TraceTypeQuery_MAX && UKismetSystemLibrary::LineTraceSingle(Pawn, Top, Bottom, WaterTraceType, false, true, Surface)
        && (!bFloor || Surface.Z > Floor.Z);
    if (bWater)
    {
        Floor = Surface;
        bFloor = true;
    }
    if (!bFloor)
    {
        Reply(FString::Printf(TEXT("There's no ground at your marker (X=%.0f Y=%.0f)"), Position.X, Position.Y));
        return;
    }

    FVector PawnOrigin;
    FVector PawnExtent;
    Pawn->GetActorBounds(true, PawnOrigin, PawnExtent);
    const float FeetOffset = PawnExtent.Z > 0.0f ? Pawn->GetTransform().GetLocation().Z - (PawnOrigin.Z - PawnExtent.Z) : 90.0f;
    TArray<FVector> Spots;
    for (int32_t Attempt = 0; Attempt < 4; ++Attempt)
    {
        Spots.Add(FVector(Floor.X, Floor.Y, Floor.Z + FeetOffset + 2.0f + 100.0f * static_cast<float>(Attempt)));
    }
    FString Error;
    if (!TeleportPlayerPawn(PlayerController, Pawn, Spots, Error))
    {
        Reply(Error);
        return;
    }
    const FVector Location = Pawn->GetTransform().GetLocation();
    UE_LOG(LogFortCheats, Log, TEXT("TeleportToMapMarker: %s to X=%.1f Y=%.1f Z=%.1f (marker X=%.1f Y=%.1f Z=%.1f, floor Z=%.1f, water %d)"), *GetNameSafe(PlayerController),
        Location.X, Location.Y, Location.Z, Position.X, Position.Y, Position.Z, Floor.Z, bWater ? 1 : 0);
    Reply(TEXT("Teleported to your map marker"));
#endif
}

void UFortCheatManager::SpawnBot(const FString& Arguments)
{
#if WITH_SERVER_CODE
    constexpr int32_t MaxBots = 50;
    const TArray<FString> Words = SplitWords(Arguments);
    int32_t Count = 1;
    if (Words.Num() > 0)
    {
        wchar_t* End = nullptr;
        const int32_t Value = FCString::Strtoi(*Words[0], &End, 10);
        if (Words.Num() > 1 || !End || *End != L'\0' || Value < 1)
        {
            Reply(FString::Printf(TEXT("Usage: spawnbot [count], 1 to %d Phoebe bots around you (\"spawnbot 10\"; or bot)"), MaxBots));
            return;
        }
        Count = Value > MaxBots ? MaxBots : Value;
    }

    // Epic's player bots: Chapter 2's playlists place BP_Phoebe_Mutator, whose SpawnBot spawns through the game mode's
    // server bot manager. Earlier builds run Core's backport, which spawns its bots its own way.
    UFunction* SpawnBotFunction = AFortAthenaMutator_Bots::GetPlaylistPhoebeMutatorClass() ? AFortAthenaMutator_Bots::FindStaticFunction_SpawnBot() : nullptr;
    if (!SpawnBotFunction || !AFortAthenaMutator_Bots::IsAvailable() || !UFortAthenaMutator_PlayerBotSpawningPolicyData::IsAvailable() || !UFortAthenaAIBotCustomizationData::IsAvailable())
    {
        Reply(TEXT("spawnbot needs a build with Epic's player bots (11.00+)"));
        return;
    }
    AFortPlayerController* PlayerController = GetPlayerController();
    APawn* Pawn = LivePawnOf(PlayerController);
    UWorld* World = Pawn ? Pawn->GetWorld() : nullptr;
    if (!World)
    {
        Reply(TEXT("You have no pawn to spawn bots around"));
        return;
    }
    // Creative never had player bots, and a bot's player state has no UniqueId. AFortMinigame::AddMinigamePlayer
    // (CL-9562734 0x1879CD0) adds a blank entry for a new player and asks GetPlayerStateFromUniqueId (0x32AB950) for its
    // id while it is still blank; that call matches a blank id to the first player state without one, so with a bot in
    // the game state it answers the bot, logs "Already registered with the minigame" and leaves the blank entry: the
    // island's game then starts without its players.
    if (AFortPlayerControllerAthena::IsCreativeMatch(reinterpret_cast<UObject*>(World)))
    {
        Reply(TEXT("spawnbot is for Battle Royale matches: Creative's island games can't take player bots"));
        return;
    }
    AFortGameModeAthena* GameMode = Cast<AFortGameModeAthena>(reinterpret_cast<UObject*>(World->GetAuthGameMode()));
    if (!GameMode || !GameMode->GetServerBotManager())
    {
        Reply(TEXT("This match has no player bot manager (its playlist has no Phoebe bots)"));
        return;
    }
    // The match's bots mutator, with the spawning data its own bots come from.
    AFortAthenaMutator_Bots* Mutator = nullptr;
    for (AActor* Actor : UGameplayStatics::GetAllActorsOfClass(reinterpret_cast<UObject*>(World), AFortAthenaMutator_Bots::StaticClass()))
    {
        if ((Mutator = Cast<AFortAthenaMutator_Bots>(reinterpret_cast<UObject*>(Actor))) != nullptr)
        {
            break;
        }
    }
    UFortAthenaMutator_PlayerBotSpawningPolicyData* Item = nullptr;
    for (int32_t Index = 0; Mutator && !Item && Index < Mutator->BotSpawningDataItems.Num(); ++Index)
    {
        Item = Cast<UFortAthenaMutator_PlayerBotSpawningPolicyData>(Mutator->BotSpawningDataItems[Index]);
        Item = Item && Item->PlayerBotPawn ? Item : nullptr;
    }
    if (!Item)
    {
        Reply(Mutator ? FString::Printf(TEXT("%s has no bot spawning data"), *reinterpret_cast<UObject*>(Mutator)->GetName()) : FString(TEXT("This match has no Phoebe bots mutator")));
        return;
    }
    // SpawnBot makes CacheBotData on its first call with only the pawn class; made here first, it carries the skill,
    // skill sets and startup inventory the item gives the mutator's own bots.
    if (!Mutator->CacheBotData)
    {
        if (UFortAthenaAIBotCustomizationData* BotData = NewObject<UFortAthenaAIBotCustomizationData>(reinterpret_cast<UObject*>(Mutator), UFortAthenaAIBotCustomizationData::StaticClass()))
        {
            BotData->PawnClass = Item->PlayerBotPawn;
            BotData->bOverrideSkillLevel = true;
            BotData->SkillLevel = Item->GetSkill();
            BotData->bOverrideSkillSets = true;
            if (UFortAthenaAIBotCustomizationData::HasSkillSetOverrideClasses())
            {
                BotData->SkillSetOverrideClasses = Item->SkillSetOverrideClasses;
            }
            else
            {
                BotData->SkillSets = Item->SkillSets;
            }
            BotData->bOverrideStartupInventory = Item->StartupInventory != nullptr;
            BotData->StartupInventory = Item->StartupInventory;
            Mutator->CacheBotData = reinterpret_cast<UObject*>(BotData);
        }
    }

    // A ring around the player, a wider one every 8 bots, each point on the navmesh when there is one there.
    // UFortServerBotManagerAthena::SpawnBot (CL-9562734 0x13CDD20) snaps the spawn with FindGroundLocationAt (0x1740900)
    // from Z + 200 to -Z - 200: where the ground's Z is below -100 (much of Chapter 2's map, -2600 to -3400 in the
    // owner's match) that trace goes UP and puts the bot on the first thing over the point, so it falls and the
    // landing kills it. The spawning policy has no ground snap of its own to call instead, so the engine's
    // TeleportTo puts each bot back on the floor at its point, walking.
    constexpr int32_t PerRing = 8;
    constexpr float FirstRadius = 600.0f;
    constexpr float RingSpacing = 300.0f;
    const FVector Origin = Pawn->GetTransform().GetLocation();
    const FVector NavExtent(150.0f, 150.0f, 500.0f);
    int32_t Spawned = 0;
    for (int32_t Index = 0; Index < Count; ++Index)
    {
        const int32_t Ring = Index / PerRing;
        const float Angle = 2.0f * 3.14159265f * (static_cast<float>(Index % PerRing) + 0.5f * static_cast<float>(Ring % 2)) / static_cast<float>(PerRing);
        const float Radius = FirstRadius + RingSpacing * static_cast<float>(Ring);
        FVector Location(Origin.X + Radius * FMath::Cos(Angle), Origin.Y + Radius * FMath::Sin(Angle), Origin.Z);
        FVector OnNavMesh;
        if (UNavigationSystem::K2_ProjectPointToNavigation(reinterpret_cast<UObject*>(World), Location, OnNavMesh, nullptr, NavExtent))
        {
            Location = OnNavMesh;
        }
        // Each bot its own look from the item's cosmetic data, as the mutator's own bots get theirs (PostActorSpawn):
        // SpawnBot's configure step copies CacheBotData's overridden CharacterCustomization into the bot.
        UFortAthenaAIBotCustomizationData* BotData = Cast<UFortAthenaAIBotCustomizationData>(Mutator->CacheBotData);
        if (BotData && UFortAthenaAIBotCustomizationData::HasCharacterCustomization() && UFortAthenaAIBotCharacterCustomization::StaticClass())
        {
            UFortAthenaAIBotCharacterCustomization* Customization = NewObject<UFortAthenaAIBotCharacterCustomization>(reinterpret_cast<UObject*>(BotData), UFortAthenaAIBotCharacterCustomization::StaticClass());
            if (Customization && Item->GetRandomCosmeticLoadout(Customization->CustomizationLoadout))
            {
                BotData->CharacterCustomization = reinterpret_cast<UObject*>(Customization);
                BotData->bOverrideCharacterCustomization = true;
            }
        }
        Reflection::FParams Params(SpawnBotFunction, true);
        Params.Set<UClass*>(L"BotPawnClass", Item->PlayerBotPawn);
        Params.Set<FVector>(L"InSpawnLocation", Location);
        Params.Set<bool>(L"bSnapToGround", true);
        APawn* BotPawn = Params.Call(reinterpret_cast<UObject*>(Mutator)) ? Cast<APawn>(Params.Take<UObject*>(L"ReturnValue")) : nullptr;
        if (!BotPawn)
        {
            continue;
        }
        ++Spawned;
        const float Direction = Angle * 180.0f / 3.14159265f;
        TeleportNextTo(BotPawn, Pawn, Radius, Direction, Direction + 180.0f);
        ACharacter* BotCharacter = Cast<ACharacter>(reinterpret_cast<UObject*>(BotPawn));
        if (UCharacterMovementComponent* Movement = BotCharacter ? static_cast<UCharacterMovementComponent*>(BotCharacter->CharacterMovement) : nullptr)
        {
            constexpr uint8_t MOVE_Walking = 1; // EMovementMode
            Movement->SetMovementMode(MOVE_Walking);
        }
    }
    UE_LOG(LogFortCheats, Log, TEXT("SpawnBot: %d of %d %s spawned by %s (%s) around %.0f, %.0f, %.0f"), Spawned, Count, *Item->PlayerBotPawn->GetName(),
        *reinterpret_cast<UObject*>(Mutator)->GetName(), *GetNameSafe(GameMode->GetServerBotManager()), Origin.X, Origin.Y, Origin.Z);
    Reply(Spawned == Count ? FString::Printf(TEXT("Spawned %d Phoebe bot%s around you"), Spawned, Spawned == 1 ? TEXT("") : TEXT("s"))
        : FString::Printf(TEXT("Spawned %d of %d Phoebe bots around you (the server log says why the rest didn't)"), Spawned, Count));
#endif
}

#if WITH_SERVER_CODE
// ---- "cheat spawnai" (#1238) ---------------------------------------------------------------------------------------

// What an AI is spawned from: from 13.00 a UFortAthenaAISpawnerData class (SpawnAI), on 12.x a
// UFortAthenaAIBotCustomizationData asset (SpawnBot; 12.50 to 12.61's AISpawnerData is only a wrapper around one).
struct FCheatAISpawnerData
{
    // Without the class's _C ("BP_AIBotSpawnerData_Gasket_MangAlpha").
    FString Name;
    FString Path;
};

static void AddAISpawnerData(TArray<FCheatAISpawnerData>& SpawnerData, FString Path)
{
    int32_t Separator = INDEX_NONE;
    if (!Path.FindLastChar(L'.', Separator))
    {
        return;
    }
    FString Name = Path.Mid(Separator + 1);
    if (UFortAthenaAISpawnerData::HasCreateComponentListFromClass())
    {
        // The asset registry names the blueprint or its class.
        if (Name.EndsWith(TEXT("_C"), ESearchCase::CaseSensitive))
        {
            Name = Name.LeftChop(2);
        }
        else
        {
            Path += TEXT("_C");
        }
    }
    if (!IsLeftoverClass(Name) && !SpawnerData.ContainsByPredicate([&Path](const FCheatAISpawnerData& Known) { return Known.Path.Equals(Path, ESearchCase::IgnoreCase); }))
    {
        SpawnerData.Add({ Name, Path });
    }
}

// The build's, by name: the asset manager's "AISpawnerData" and whatever is loaded, a game feature plugin's included.
static TArray<FCheatAISpawnerData> ListAISpawnerData()
{
    TArray<FCheatAISpawnerData> SpawnerData;
    if (UFortAthenaAISpawnerData::HasCreateComponentListFromClass())
    {
        for (const FCheatAsset& Asset : ListAssets({ L"AISpawnerData" }))
        {
            AddAISpawnerData(SpawnerData, Asset.Path);
        }
        for (TObjectIterator<UClass> It; It; ++It)
        {
            if (It->IsChildOf(UFortAthenaAISpawnerData::StaticClass()) && !It->GetPathName().StartsWith(TEXT("/Script/"), ESearchCase::CaseSensitive))
            {
                AddAISpawnerData(SpawnerData, It->GetPathName());
            }
        }
    }
    else
    {
        // No asset manager type has the 12.x ones: the henchmen's and bosses' are in one folder, the others are only known once loaded.
        static TArray<FString> Files;
        static bool bListed = false;
        if (!bListed)
        {
            bListed = true;
            FPakPlatformFile* const PakFile = Finder::ResolvePakPlatformFileMount()
                ? reinterpret_cast<FPakPlatformFile*>(FPlatformFileManager::Get().FindPlatformFile(FPakPlatformFile::GetTypeName())) : nullptr;
            if (PakFile)
            {
                PakFile->FindFilesRecursively(Files, L"../../../FortniteGame/Content/Athena/AI/MANG/BotData/", L".uasset");
            }
        }
        for (const FString& File : Files)
        {
            const FString Package = GamePath(File.Replace(TEXT("../../../"), TEXT(""), ESearchCase::CaseSensitive), true);
            int32_t Slash = INDEX_NONE;
            if (Package.FindLastChar(L'/', Slash))
            {
                AddAISpawnerData(SpawnerData, Package + TEXT(".") + Package.Mid(Slash + 1));
            }
        }
        for (TObjectIterator<UFortAthenaAIBotCustomizationData> It(static_cast<EObjectFlags>(RF_ClassDefaultObject | RF_ArchetypeObject)); It; ++It)
        {
            // Not the copy a bots mutator or a spawner made for itself.
            const FString Path = reinterpret_cast<UObject*>(*It)->GetPathName();
            if (Path.StartsWith(TEXT("/Game/"), ESearchCase::CaseSensitive) && !Path.Contains(TEXT(":"), ESearchCase::CaseSensitive))
            {
                AddAISpawnerData(SpawnerData, Path);
            }
        }
    }
    Algo::Sort(SpawnerData, [](const FCheatAISpawnerData& A, const FCheatAISpawnerData& B) { return _wcsicmp(*A.Name, *B.Name) < 0; });
    return SpawnerData;
}

static UObject* LoadAISpawnerData(const FCheatAISpawnerData& SpawnerData)
{
    if (!UFortAthenaAISpawnerData::HasCreateComponentListFromClass())
    {
        return reinterpret_cast<UObject*>(LoadObject<UFortAthenaAIBotCustomizationData>(nullptr, *SpawnerData.Path));
    }
    UClass* const Class = LoadObject<UClass>(nullptr, *SpawnerData.Path);
    return Class && Class->IsChildOf(UFortAthenaAISpawnerData::StaticClass()) ? Class : nullptr;
}

// The name players see over the AI: its FortBotNameSettings' OverrideName, on the spawner data's gameplay component (13.00+)
// or the bot data. Empty where it is named another way (a player bot's, or its outfit's).
static FString AIDisplayName(UObject* SpawnerData)
{
    const auto ReadObject = [](UObject* Container, const wchar_t* Name) -> UObject*
    {
        UProperty* const Property = Container ? FindReflected(Container->GetClass(), Name, static_cast<EClassCastFlags>(CASTCLASS_UObjectProperty | CASTCLASS_UClassProperty)) : nullptr;
        return Property ? *Property->ContainerPtrToValuePtr<UObject*>(Container) : nullptr;
    };
    UObject* NameSettings = nullptr;
    if (UClass* const Class = Cast<UClass>(SpawnerData))
    {
        UClass* const GameplayComponent = Cast<UClass>(ReadObject(Class->GetDefaultObject(), L"GameplayComponent"));
        NameSettings = GameplayComponent ? ReadObject(GameplayComponent->GetDefaultObject(), L"NameSettings") : nullptr;
    }
    else
    {
        NameSettings = ReadObject(SpawnerData, L"BotNameSettings");
    }
    constexpr uint8_t Custom = 3; // EBotNamingMode
    UProperty* const NamingMode = NameSettings ? NameSettings->GetClass()->FindPropertyByName(FName(L"NamingMode", FNAME_Find)) : nullptr;
    UProperty* const OverrideName = NameSettings ? NameSettings->GetClass()->FindPropertyByName(FName(L"OverrideName", FNAME_Find)) : nullptr;
    if (!NamingMode || !OverrideName || OverrideName->ElementSize != static_cast<int32_t>(sizeof(FText)) || *NamingMode->ContainerPtrToValuePtr<uint8_t>(NameSettings) != Custom)
    {
        return FString();
    }
    const FText& Name = *OverrideName->ContainerPtrToValuePtr<FText>(NameSettings);
    return Name.HasTextData() ? UKismetTextLibrary::Conv_TextToString(Name) : FString();
}

// The ones Query means, by the first of these that finds any: the name or path; the end of the name ("MangAlpha", "Date_AR");
// the displayed name ("Shadow Midas"), which loads them all; a part of either name. OutDisplayNames is filled along with the
// names read, by the index in SpawnerData.
static TArray<int32_t> FindAISpawnerData(const TArray<FCheatAISpawnerData>& SpawnerData, const FString& Query, TMap<int32_t, FString>& OutDisplayNames)
{
    TArray<int32_t> Found;
    const FString Wanted = Query.EndsWith(TEXT("_C"), ESearchCase::IgnoreCase) ? Query.LeftChop(2) : Query;
    for (int32_t Index = 0; Index < SpawnerData.Num(); ++Index)
    {
        const FCheatAISpawnerData& Data = SpawnerData[Index];
        int32_t Dot = INDEX_NONE;
        Data.Path.FindLastChar(L'.', Dot);
        if (Data.Name.Equals(Wanted, ESearchCase::IgnoreCase) || Data.Path.Equals(Query, ESearchCase::IgnoreCase) || Data.Path.Left(Dot).Equals(Query, ESearchCase::IgnoreCase)
            || (Data.Path.Left(Dot) + TEXT(".") + Data.Name).Equals(Wanted, ESearchCase::IgnoreCase))
        {
            Found.Add(Index);
        }
    }
    const FString Ending = TEXT("_") + Wanted.Replace(TEXT(" "), TEXT("_"), ESearchCase::CaseSensitive);
    if (Found.Num() == 0)
    {
        for (int32_t Index = 0; Index < SpawnerData.Num(); ++Index)
        {
            if (SpawnerData[Index].Name.EndsWith(*Ending, ESearchCase::IgnoreCase))
            {
                Found.Add(Index);
            }
        }
    }
    const FString WantedSimplified = Simplified(Wanted);
    if (Found.Num() > 0 || WantedSimplified.IsEmpty())
    {
        return Found;
    }

    {
        const FSlowHeartBeatScope SuspendHeartBeat;
        for (int32_t Index = 0; Index < SpawnerData.Num(); ++Index)
        {
            OutDisplayNames.Add(Index, AIDisplayName(LoadAISpawnerData(SpawnerData[Index])));
        }
    }
    // The classes the others derive from carry placeholder names and gear: only by their own name.
    const auto IsBase = [&SpawnerData](int32_t Index) { return SpawnerData[Index].Name.EndsWith(TEXT("_Base"), ESearchCase::IgnoreCase); };
    for (int32_t Index = 0; Index < SpawnerData.Num(); ++Index)
    {
        if (!IsBase(Index) && Simplified(OutDisplayNames.FindChecked(Index)).Equals(WantedSimplified, ESearchCase::CaseSensitive))
        {
            Found.Add(Index);
        }
    }
    if (Found.Num() > 0)
    {
        return Found;
    }
    for (int32_t Index = 0; Index < SpawnerData.Num(); ++Index)
    {
        if (!IsBase(Index) && (Simplified(SpawnerData[Index].Name).Contains(WantedSimplified, ESearchCase::CaseSensitive)
            || Simplified(OutDisplayNames.FindChecked(Index)).Contains(WantedSimplified, ESearchCase::CaseSensitive)))
        {
            Found.Add(Index);
        }
    }
    return Found;
}

enum class ECheatAIKind : uint8_t
{
    Boss,
    Character,
    Wildlife,
    // Not in the numbered list: what others derive from, and the matches' player bots ("spawnbot").
    None,
};

static ECheatAIKind CheatAIKind(const FCheatAISpawnerData& Data, UObject* Loaded)
{
    if (!Loaded || Data.Name.EndsWith(TEXT("_Base"), ESearchCase::IgnoreCase) || Data.Name.Contains(TEXT("Phoebe"), ESearchCase::IgnoreCase))
    {
        return ECheatAIKind::None;
    }
    UClass* PawnClass = nullptr;
    bool bBoss = false;
    if (UClass* const Class = Cast<UClass>(Loaded))
    {
        PawnClass = UFortAthenaAISpawnerData::GetPawnClass(Class);
        bBoss = UFortAthenaAISpawnerData::IsBoss(Class);
    }
    else
    {
        PawnClass = reinterpret_cast<UFortAthenaAIBotCustomizationData*>(Loaded)->PawnClass;
        bBoss = Data.Name.Contains(TEXT("_Boss"), ESearchCase::IgnoreCase) || (PawnClass && PawnClass->GetName().Contains(TEXT("_Boss"), ESearchCase::IgnoreCase));
    }
    return !PawnClass ? ECheatAIKind::None : bBoss ? ECheatAIKind::Boss : PawnClass->IsChildOf(AFortPlayerPawn::StaticClass()) ? ECheatAIKind::Character : ECheatAIKind::Wildlife;
}

// The numbered list: indices in SpawnerData, the bosses, then the characters, then the wildlife, each by name. OutDisplayNames as
// in FindAISpawnerData. Loads them all.
static TArray<int32_t> NumberAISpawnerData(const TArray<FCheatAISpawnerData>& SpawnerData, TMap<int32_t, ECheatAIKind>& OutKinds, TMap<int32_t, FString>& OutDisplayNames)
{
    const FSlowHeartBeatScope SuspendHeartBeat;
    TArray<int32_t> Numbered;
    for (int32_t Index = 0; Index < SpawnerData.Num(); ++Index)
    {
        UObject* const Loaded = LoadAISpawnerData(SpawnerData[Index]);
        const ECheatAIKind Kind = CheatAIKind(SpawnerData[Index], Loaded);
        OutKinds.Add(Index, Kind);
        OutDisplayNames.Add(Index, AIDisplayName(Loaded));
        if (Kind != ECheatAIKind::None)
        {
            int32_t At = Numbered.Num();
            while (At > 0 && OutKinds.FindChecked(Numbered[At - 1]) > Kind)
            {
                --At;
            }
            Numbered.Insert(Index, At);
        }
    }
    return Numbered;
}

// The AI pawn Blueprints Query means, for AI that have no spawner data (Bud the Mushroom, whose spawner names his pawn): the
// whole name, else the end of it ("bud"), else a part.
static TArray<UClass*> FindAIPawnClasses(const FString& Query, bool& bOutListRead)
{
    TArray<UClass*> Found;
    const FString Wanted = Simplified(Query.EndsWith(TEXT("_C"), ESearchCase::IgnoreCase) ? Query.LeftChop(2) : Query);
    const TArray<FCheatAsset>& Listed = ListPawnBlueprints(bOutListRead);
    if (Wanted.IsEmpty() || !AFortAIPawn::StaticClass())
    {
        return Found;
    }
    int32_t FoundScore = 0;
    const auto Consider = [&](const FString& Name, const auto& GetClass)
    {
        const FString Candidate = Simplified(Name);
        const int32_t Score = Candidate.Equals(Wanted, ESearchCase::CaseSensitive) ? 3 : Candidate.EndsWith(*Wanted, ESearchCase::CaseSensitive) ? 2
            : Candidate.Contains(Wanted, ESearchCase::CaseSensitive) ? 1 : 0;
        UClass* const Class = Score > 0 && Score >= FoundScore ? GetClass() : nullptr;
        if (!Class || !Class->IsChildOf(AFortAIPawn::StaticClass()) || IsNativeClass(Class) || IsLeftoverClass(Class->GetName()) || Found.Contains(Class))
        {
            return;
        }
        if (Score > FoundScore)
        {
            Found.Reset();
            FoundScore = Score;
        }
        Found.Add(Class);
    };
    const FSlowHeartBeatScope SuspendHeartBeat;
    for (const FCheatAsset& Asset : Listed)
    {
        Consider(Asset.Name, [&Asset]() { return LoadPawnBlueprint(Asset); });
    }
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* const Class = *It;
        if (Class->IsChildOf(AFortAIPawn::StaticClass()) && Class->GetName().EndsWith(TEXT("_C"), ESearchCase::CaseSensitive))
        {
            Consider(Class->GetName().LeftChop(2), [Class]() { return Class; });
        }
    }
    return Found;
}

// UAIBlueprintHelperLibrary::SpawnAIFromClass, with the pawn's own behaviour tree: how Bud's spawner makes him. He comes with his
// controller; his tree runs once he is fed.
static APawn* SpawnAIFromClass(UWorld* World, UClass* PawnClass, const FVector& Location, const FRotator& Rotation)
{
    static UClass* const HelperClass = FindObject<UClass>(nullptr, L"/Script/AIModule.AIBlueprintHelperLibrary");
    UObject* const Helper = HelperClass ? HelperClass->GetDefaultObject() : nullptr;
    UFunction* const Function = Helper ? Helper->FindFunction(FName(L"SpawnAIFromClass", FNAME_Find)) : nullptr;
    if (!Function)
    {
        return nullptr;
    }
    Reflection::FParams Params(Function, true);
    Params.Set(L"WorldContextObject", reinterpret_cast<UObject*>(World));
    Params.Set(L"PawnClass", PawnClass);
    UObject* const PawnDefault = PawnClass->GetDefaultObject();
    if (UProperty* const BehaviorTree = PawnClass->FindPropertyByName(FName(L"BehaviorTree", FNAME_Find)))
    {
        Params.Set(L"BehaviorTree", *BehaviorTree->ContainerPtrToValuePtr<UObject*>(PawnDefault));
    }
    Params.Set(L"Location", Location);
    Params.Set(L"Rotation", Rotation);
    Params.Set(L"bNoCollisionFail", true);
    return Params.Call(Helper) ? Params.Take<APawn*>(L"ReturnValue") : nullptr;
}

// The ground where the player looks, up to 25 m away; a wall brings it to the wall's foot on the player's side.
static bool GroundLookedAt(AFortPlayerController* PlayerController, APawn* Pawn, FVector& OutGround)
{
    constexpr float Reach = 2500.0f;
    constexpr float NothingHit = 1000.0f;
    constexpr float WallClearance = 100.0f;
    TArray<AActor*> Ignored;
    AFortPlayerPawn* const PlayerPawn = Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(Pawn));
    if (AActor* const Vehicle = PlayerPawn ? PlayerPawn->GetVehicleActor() : nullptr)
    {
        Ignored.Add(Vehicle);
    }
    // The server has no camera of the player's (GetPlayerViewPoint's cache is the client's): from the pawn's head, the way
    // their moves say they look.
    FVector Origin;
    FVector Extent;
    Pawn->GetActorBounds(true, Origin, Extent);
    const FVector Head(Origin.X, Origin.Y, Origin.Z + Extent.Z);
    const FVector Direction = PlayerController->GetControlRotation().Vector();
    FVector Hit;
    FVector Normal(0.0f, 0.0f, 1.0f);
    UObject* HitActor = nullptr;
    UObject* HitComponent = nullptr;
    const bool bHit = UKismetSystemLibrary::LineTraceSingle(Pawn, Head, Head + Direction * Reach, 0, false, true, Hit, HitActor, HitComponent, &Normal, Ignored);
    if (!bHit)
    {
        Hit = Head + Direction * NothingHit;
    }
    else if (Normal.Z < 0.7f)
    {
        Hit = Hit + Normal * WallClearance;
    }
    return UKismetSystemLibrary::LineTraceSingle(Pawn, Hit + FVector(0.0f, 0.0f, 100.0f), Hit - FVector(0.0f, 0.0f, 100000.0f), 0, false, true, OutGround, Ignored);
}

// 12.x's henchmen take their faction's outfit from their spawner (BP_MANG_Spawner's SpawnerFactionTag): the nearest one's.
static FGameplayTag NearestSpawnerFactionTag(const UWorld* World, const FVector& Location)
{
    FGameplayTag Tag;
    UClass* const SpawnerClass = FindObject<UClass>(ANY_PACKAGE, L"BP_MANG_Spawner_C");
    UProperty* const FactionTag = FindReflected(SpawnerClass, L"SpawnerFactionTag", CASTCLASS_UStructProperty);
    if (!FactionTag || FactionTag->ElementSize != static_cast<int32_t>(sizeof(FGameplayTag)))
    {
        return Tag;
    }
    float Nearest = 0.0f;
    for (AActor* const Spawner : UGameplayStatics::GetAllActorsOfClass(World, SpawnerClass))
    {
        const float Distance = (Spawner->GetTransform().GetLocation() - Location).Size();
        if (Tag.TagName.IsNone() || Distance < Nearest)
        {
            Tag = *FactionTag->ContainerPtrToValuePtr<FGameplayTag>(Spawner);
            Nearest = Distance;
        }
    }
    return Tag;
}
#endif

void UFortCheatManager::SpawnAI(const FString& Arguments)
{
#if WITH_SERVER_CODE
    // 21.40's cheat managers have nothing for it: UFortCheatManager_LivingWorldManager's LivingWorldManagerSpawn(FString
    // EventDataName) and its SpawnAtLocation are the nearest, by the living world's events, whose bodies (0x1448464e0,
    // 0x144846500; 14.40's exec 0xA8CC00) are compiled out.
    constexpr int32_t MaxListed = 20;
    const bool bSpawnerData = UFortAthenaAISpawnerData::HasCreateComponentListFromClass() && UFortServerBotManagerAthena::HasSpawnAI();
    if (!bSpawnerData && !(UFortServerBotManagerAthena::HasSpawnBot() && UFortAthenaAIBotCustomizationData::IsAvailable()))
    {
        Reply(TEXT("This build has no AI spawner data: spawnai needs 12.00 or later"));
        return;
    }
    AFortPlayerController* const PlayerController = GetPlayerController();
    if (!AFortGameModeAthena::GetCurrent(PlayerController))
    {
        Reply(TEXT("spawnai is for Battle Royale (Save the World's is spawnaigroup)"));
        return;
    }
    const TArray<FCheatAISpawnerData> SpawnerData = ListAISpawnerData();
    if (SpawnerData.Num() == 0)
    {
        Reply(TEXT("No AI spawner data was found in this build"));
        return;
    }
    TMap<int32_t, FString> DisplayNames;
    const auto ReplyList = [&](const TArray<int32_t>& Indices)
    {
        for (int32_t Listed = 0; Listed < Indices.Num() && Listed < MaxListed; ++Listed)
        {
            const FCheatAISpawnerData& Data = SpawnerData[Indices[Listed]];
            const FString* const Known = DisplayNames.Find(Indices[Listed]);
            const FString DisplayName = Known ? *Known : AIDisplayName(FindObject<UObject>(nullptr, *Data.Path));
            Reply(DisplayName.IsEmpty() ? FString::Printf(TEXT("  %s"), *Data.Name) : FString::Printf(TEXT("  %s (%s)"), *Data.Name, *DisplayName));
        }
        if (Indices.Num() > MaxListed)
        {
            Reply(FString::Printf(TEXT("  and %d more"), Indices.Num() - MaxListed));
        }
    };

    const FString Query = Trim(Unquoted(Trim(Arguments)));
    if (Query.IsEmpty())
    {
        static constexpr const wchar_t* KindNames[] = { L"Bosses:", L"Characters:", L"Wildlife:" };
        TMap<int32_t, ECheatAIKind> Kinds;
        const TArray<int32_t> Numbered = NumberAISpawnerData(SpawnerData, Kinds, DisplayNames);
        Reply(TEXT("Usage: spawnai <number or name>, one of these where you look. A name is the one over its head or its AI spawner data's, all or part of it"));
        ECheatAIKind Kind = ECheatAIKind::None;
        for (int32_t Listed = 0; Listed < Numbered.Num(); ++Listed)
        {
            const int32_t Index = Numbered[Listed];
            if (Kinds.FindChecked(Index) != Kind)
            {
                Kind = Kinds.FindChecked(Index);
                Reply(KindNames[static_cast<uint8_t>(Kind)]);
            }
            const FString& DisplayName = DisplayNames.FindChecked(Index);
            Reply(DisplayName.IsEmpty() ? FString::Printf(TEXT("  %d. %s"), Listed + 1, *SpawnerData[Index].Name) : FString::Printf(TEXT("  %d. %s (%s)"), Listed + 1, *DisplayName, *SpawnerData[Index].Name));
        }
        return;
    }
    TArray<int32_t> Found;
    if (Query.Len() <= 4 && Query.IndexOfByPredicate([](wchar_t Char) { return Char != L'\0' && (Char < L'0' || Char > L'9'); }) == INDEX_NONE)
    {
        TMap<int32_t, ECheatAIKind> Kinds;
        const TArray<int32_t> Numbered = NumberAISpawnerData(SpawnerData, Kinds, DisplayNames);
        const int32_t Number = FCString::Atoi(*Query);
        if (Number < 1 || Number > Numbered.Num())
        {
            Reply(FString::Printf(TEXT("This build's list goes from 1 to %d (\"cheat spawnai\" shows it)"), Numbered.Num()));
            return;
        }
        Found.Add(Numbered[Number - 1]);
    }
    else
    {
        Found = FindAISpawnerData(SpawnerData, Query, DisplayNames);
    }
    bool bPawnListRead = true;
    const TArray<UClass*> PawnClasses = Found.Num() == 0 ? FindAIPawnClasses(Query, bPawnListRead) : TArray<UClass*>();
    if (PawnClasses.Num() > 1)
    {
        Reply(FString::Printf(TEXT("'%s' is %d of this build's AI, name one of them:"), *Query, PawnClasses.Num()));
        for (int32_t Listed = 0; Listed < PawnClasses.Num() && Listed < MaxListed; ++Listed)
        {
            Reply(FString::Printf(TEXT("  %s"), *PawnClasses[Listed]->GetName().LeftChop(2)));
        }
        return;
    }
    UClass* const PawnClass = PawnClasses.Num() == 1 ? PawnClasses[0] : nullptr;
    if (Found.Num() != 1 && !PawnClass)
    {
        Reply(Found.Num() == 0 ? FString::Printf(TEXT("No AI called '%s' in this build (\"cheat spawnai\" lists them)%s"), *Query,
                bPawnListRead ? TEXT("") : TEXT("; its file list can't be read, so AI without spawner data are only found once loaded"))
            : FString::Printf(TEXT("'%s' is %d of this build's AI, name one of them:"), *Query, Found.Num()));
        ReplyList(Found);
        return;
    }

    APawn* const Pawn = LivePawnOf(PlayerController);
    UWorld* const World = Pawn ? Pawn->GetWorld() : nullptr;
    if (!World)
    {
        Reply(TEXT("You have no pawn to spawn an AI in front of"));
        return;
    }
    // As for SpawnBot: an island's game can't start with a bot's player state in the match. Battle Lab has no such game.
    const AFortGameStateAthena* const GameState = Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState()));
    if (AFortPlayerControllerAthena::IsCreativeMatch(reinterpret_cast<UObject*>(World)) && !(GameState && GameState->IsBattleLabModePlaylist()))
    {
        Reply(TEXT("spawnai is for Battle Royale matches: Creative's island games can't take bots"));
        return;
    }
    UFortServerBotManagerAthena* const BotManager = UFortServerBotManagerAthena::GetServerBotManager(reinterpret_cast<UObject*>(World));
    if (!BotManager && !PawnClass)
    {
        Reply(TEXT("This match has no AI manager yet: try again when the match has started"));
        return;
    }
    FVector Ground;
    if (!GroundLookedAt(PlayerController, Pawn, Ground))
    {
        Reply(TEXT("There's no ground where you look"));
        return;
    }
    const FCheatAISpawnerData Data = PawnClass ? FCheatAISpawnerData{ PawnClass->GetName().LeftChop(2), PawnClass->GetPathName() } : SpawnerData[Found[0]];
    UObject* const Loaded = PawnClass ? PawnClass : LoadAISpawnerData(Data);
    if (!Loaded)
    {
        Reply(FString::Printf(TEXT("%s doesn't load in this build"), *Data.Name));
        return;
    }

    // Facing the player. Both spawns turn a zero rotation down.
    const FVector PawnLocation = Pawn->GetTransform().GetLocation();
    const float Yaw = FMath::Atan2(PawnLocation.Y - Ground.Y, PawnLocation.X - Ground.X) * 180.0f / 3.14159265f;
    const FRotator Rotation(0.0f, FMath::Abs(Yaw) < 1.0f ? 1.0f : Yaw, 0.0f);
    APawn* AIPawn = nullptr;
    if (PawnClass)
    {
        const float Up = static_cast<const ACharacter*>(PawnClass->GetDefaultObject())->GetDefaultHalfHeight() + 2.0f;
        AIPawn = SpawnAIFromClass(World, PawnClass, Ground + FVector(0.0f, 0.0f, Up), Rotation);
    }
    else if (bSpawnerData)
    {
        UObject* const ComponentList = UFortAthenaAISpawnerData::CreateComponentListFromClass(static_cast<UClass*>(Loaded), reinterpret_cast<UObject*>(BotManager));
        AIPawn = ComponentList ? BotManager->SpawnAI(Ground, Rotation, ComponentList) : nullptr;
    }
    else
    {
        AIPawn = BotManager->SpawnBot(Ground, Rotation, reinterpret_cast<UFortAthenaAIBotCustomizationData*>(Loaded), NearestSpawnerFactionTag(World, Ground));
    }
    if (!AIPawn)
    {
        UE_LOG(LogFortCheats, Warning, TEXT("SpawnAI: %s spawned nothing at %.0f, %.0f, %.0f"), *Data.Path, Ground.X, Ground.Y, Ground.Z);
        Reply(FString::Printf(TEXT("%s couldn't be spawned there"), *Data.Name));
        return;
    }
    // The spawn's own ground snap can end on what is over the point (SpawnBot above): back down to the ground looked at. By
    // the capsule: an animal's bounds take its bite and sight volumes in (14.40's shark: 14 m).
    const ACharacter* const AICharacter = Cast<ACharacter>(reinterpret_cast<UObject*>(AIPawn));
    const float HalfHeight = AICharacter ? AICharacter->GetDefaultHalfHeight() : 0.0f;
    if (HalfHeight > 0.0f && FMath::Abs(AIPawn->GetTransform().GetLocation().Z - HalfHeight - Ground.Z) > 150.0f)
    {
        AIPawn->TeleportTo(FVector(Ground.X, Ground.Y, Ground.Z + HalfHeight + 2.0f), Rotation);
    }
    UAthenaNavSystem::RegisterCreatureNavigationInvoker(reinterpret_cast<AActor*>(AIPawn));

    const FString DisplayName = PawnClass ? FString() : AIDisplayName(Loaded);
    const FVector At = AIPawn->GetTransform().GetLocation();
    UE_LOG(LogFortCheats, Log, TEXT("SpawnAI: %s spawned %s (%s, \"%s\") at %.0f, %.0f, %.0f, the ground looked at %.0f, %.0f, %.0f, controller %s"), *GetNameSafe(PlayerController), *AIPawn->GetName(),
        *Data.Path, *DisplayName, At.X, At.Y, At.Z, Ground.X, Ground.Y, Ground.Z, *GetNameSafe(static_cast<AController*>(AIPawn->Controller)));
    Reply(DisplayName.IsEmpty() ? FString::Printf(TEXT("Spawned %s"), *Data.Name) : FString::Printf(TEXT("Spawned %s (%s)"), *DisplayName, *Data.Name));
    // Nothing the server can call puts text on a player's clipboard (16.00's CopyToClipboard functions are all local), so the path
    // is a line of its own.
    Reply(Data.Path);
#endif
}

void UFortCheatManager::SpawnBosses(const FString&)
{
#if WITH_SERVER_CODE
    AFortPlayerController* const PlayerController = GetPlayerController();
    UWorld* const World = PlayerController ? PlayerController->GetWorld() : nullptr;
    AFortGameStateAthena* const GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    if (!GameState)
    {
        Reply(TEXT("spawnbosses is for Battle Royale"));
        return;
    }
    if (!UFortServerBotManagerAthena::HasSpawnAI() && !UFortServerBotManagerAthena::HasSpawnBot())
    {
        Reply(TEXT("This build has no bosses: spawnbosses needs 12.00 or later"));
        return;
    }
    if (AFortPlayerControllerAthena::IsCreativeMatch(reinterpret_cast<UObject*>(World)) && !GameState->IsBattleLabModePlaylist())
    {
        Reply(TEXT("spawnbosses is for Battle Royale's island: Creative has none of the bosses' places"));
        return;
    }
    int32_t Requested = 0;
    int32_t AlreadyThere = 0;
    TArray<FString> WithoutPlace;
    UFortAthenaLivingWorldManager* const LivingWorld = UFortAthenaLivingWorldManager::Get(reinterpret_cast<const AActor*>(PlayerController));
    bool bLivingWorld = false;
    if (LivingWorld)
    {
        const FSlowHeartBeatScope SuspendHeartBeat;
        TArray<UClass*> BossSpawnerData;
        for (const FCheatAISpawnerData& Data : ListAISpawnerData())
        {
            UClass* const Class = Cast<UClass>(LoadAISpawnerData(Data));
            if (UFortAthenaAISpawnerData::IsBoss(Class))
            {
                BossSpawnerData.Add(Class);
            }
        }
        bLivingWorld = LivingWorld->SpawnBosses(BossSpawnerData, Requested, AlreadyThere, WithoutPlace);
    }
    // 12.00 to 13.40, whose living world has none: the spy bases' and other POIs' henchmen come with them, out of the same levels.
    int32_t LevelsThere = 0;
    const int32_t Levels = Requested + AlreadyThere + WithoutPlace.Num() > 0 ? 0 : GameState->StreamBossLevels(LevelsThere);
    if (Levels + LevelsThere > 0)
    {
        Reply(Levels > 0 ? FString::Printf(TEXT("The bosses and henchmen of %d places are on their way"), Levels) : FString(TEXT("This mode has the bosses' places already, with their bosses")));
    }
    if (Requested + AlreadyThere > 0)
    {
        Reply(Requested == 0 ? FString::Printf(AlreadyThere == 1 ? TEXT("The season's %d boss is at its place already") : TEXT("All %d bosses are at their places already"), AlreadyThere)
            : AlreadyThere == 0 ? FString::Printf(TEXT("%d boss%s on the way to %s"), Requested, Requested == 1 ? TEXT("") : TEXT("es"), Requested == 1 ? TEXT("its own place") : TEXT("their own places"))
            : FString::Printf(TEXT("%d boss%s on the way to %s, %d there already"), Requested, Requested == 1 ? TEXT("") : TEXT("es"), Requested == 1 ? TEXT("its own place") : TEXT("their own places"), AlreadyThere));
    }
    for (const FString& Event : WithoutPlace)
    {
        Reply(FString::Printf(TEXT("  no free place for %s now"), *Event));
    }
    if (Levels + LevelsThere + Requested + AlreadyThere + WithoutPlace.Num() == 0)
    {
        Reply(LivingWorld && !bLivingWorld ? TEXT("This match's AI aren't loaded yet, or are off: try again when it has started") : TEXT("This season has no bosses with a place of their own (\"cheat spawnai\" lists the build's)"));
    }
#endif
}

void UFortCheatManager::Bring(const FString& Arguments)
{
#if WITH_SERVER_CODE
    const FString Name = JoinedName(Arguments);
    if (Name.IsEmpty())
    {
        Reply(TEXT("Usage: bring <player | all>, their name or its start (\"bring Bob\"): they come to stand in front of you"));
        return;
    }
    AFortPlayerController* PlayerController = GetPlayerController();
    APawn* Pawn = LivePawnOf(PlayerController);
    if (!Pawn)
    {
        Reply(TEXT("You have no pawn to bring anyone to"));
        return;
    }

    // Bots too (#827): a bot's controller is an AI controller, not an AFortPlayerController, so the targets are controllers.
    TArray<AController*> Targets;
    if (Name.ToLower().Equals(TEXT("all")))
    {
        UWorld* World = PlayerController->GetWorld();
        AGameStateBase* GameState = World ? World->GetGameState() : nullptr;
        const TArray<APlayerState*>* PlayerArray = GameState ? &static_cast<const TArray<APlayerState*>&>(GameState->PlayerArray) : nullptr;
        for (int32_t Index = 0; PlayerArray && Index < PlayerArray->Num(); ++Index)
        {
            APlayerState* PlayerState = (*PlayerArray)[Index];
            AController* Controller = PlayerState ? PlayerState->GetOwningController() : nullptr;
            if (Controller && reinterpret_cast<UObject*>(Controller) != reinterpret_cast<UObject*>(PlayerController))
            {
                Targets.Add(Controller);
            }
        }
        if (Targets.Num() == 0)
        {
            Reply(TEXT("There's nobody else to bring"));
            return;
        }
    }
    else
    {
        FString Error;
        AController* Target = FindCheatTargetController(PlayerController, Name, Error, true);
        if (!Target)
        {
            Reply(Error);
            return;
        }
        if (reinterpret_cast<UObject*>(Target) == reinterpret_cast<UObject*>(PlayerController))
        {
            Reply(TEXT("That's you"));
            return;
        }
        Targets.Add(Target);
    }

    // In front of the player, facing them: one 200 units out, several spread over an arc, more in rows behind.
    constexpr int32_t PerRow = 7;
    constexpr float ArcStep = 25.0f;
    const float Yaw = Pawn->GetActorRotation().Yaw;
    FString Brought;
    FString Skipped;
    int32_t Placed = 0;
    for (AController* Target : Targets)
    {
        const FString TargetName = PlayerNameOf(Target);
        APawn* TargetPawn = LivePawnOf(Target);
        if (!TargetPawn || TargetPawn == Pawn)
        {
            Skipped += (Skipped.IsEmpty() ? TEXT("") : TEXT(", ")) + TargetName;
            continue;
        }
        const int32_t Row = Placed / PerRow;
        const int32_t InRow = FMath::Min<int32_t>(PerRow, static_cast<int32_t>(Targets.Num()) - Row * PerRow);
        const float Offset = (static_cast<float>(Placed % PerRow) - static_cast<float>(InRow - 1) * 0.5f) * ArcStep;
        if (TeleportNextTo(TargetPawn, Pawn, 200.0f + 120.0f * static_cast<float>(Row), Yaw + Offset, Yaw + Offset + 180.0f))
        {
            ++Placed;
            Brought += (Brought.IsEmpty() ? TEXT("") : TEXT(", ")) + TargetName;
        }
        else
        {
            Skipped += (Skipped.IsEmpty() ? TEXT("") : TEXT(", ")) + TargetName;
        }
    }
    UE_LOG(LogFortCheats, Log, TEXT("Bring: %s brought %s (not: %s)"), *GetNameSafe(PlayerController), *Brought, *Skipped);
    if (Brought.IsEmpty())
    {
        Reply(FString::Printf(TEXT("Brought nobody: %s %s no live pawn or no room by you"), *Skipped, Targets.Num() == 1 ? TEXT("has") : TEXT("have")));
        return;
    }
    Reply(Skipped.IsEmpty() ? FString::Printf(TEXT("Brought %s"), *Brought)
                          : FString::Printf(TEXT("Brought %s (not %s: no live pawn, the aircraft, or no room)"), *Brought, *Skipped));
#endif
}

#if WITH_SERVER_CODE
// "cheat nocooldown" (#148): the players whose ability and gadget cooldowns end as soon as they start.
static TArray<TWeakObjectPtr<AFortPlayerController>> NoCooldownPlayers;
static bool bClearingCooldowns = false;

static bool HasNoCooldown(const AFortPlayerController* PlayerController)
{
    return NoCooldownPlayers.ContainsByPredicate([PlayerController](const TWeakObjectPtr<AFortPlayerController>& Known) { return Known.Get() == PlayerController; });
}

// The ability systems a player's abilities are granted on: the player state's (the hero's, the gadgets' and the
// player's own) and the pawn's when it has another.
static TArray<UAbilitySystemComponent*> PlayerAbilitySystems(AFortPlayerController* PlayerController)
{
    TArray<UAbilitySystemComponent*> AbilitySystems;
    const auto AddAbilitySystem = [&AbilitySystems](UAbilitySystemComponent* AbilitySystem)
    {
        if (AbilitySystem && !AbilitySystems.Contains(AbilitySystem))
        {
            AbilitySystems.Add(AbilitySystem);
        }
    };
    if (AFortPlayerState* PlayerState = Cast<AFortPlayerState>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerController->PlayerState))))
    {
        AddAbilitySystem(PlayerState->AbilitySystemComponent);
    }
    if (AFortPawn* Pawn = Cast<AFortPawn>(reinterpret_cast<UObject*>(PlayerController->GetPawn())))
    {
        AddAbilitySystem(Pawn->AbilitySystemComponent);
    }
    return AbilitySystems;
}

// Ends the player's cooldowns. A cooldown is the effect an ability's CommitAbility applies to its owner (its
// CooldownGameplayEffectClass, whose granted tags CheckCooldown refuses an activation on), for a hero ability and a
// gadget alike (GA_AirStrike: GE_AirStrike_Cooldown). Every one of those on the player's ability systems comes off.
// The removal replicates, so the client's cooldown tags and HUD timer clear and its next activation isn't refused
// before it reaches the server. How many ability systems it went through.
static int32_t ClearCooldowns(AFortPlayerController* PlayerController)
{
    const TArray<UAbilitySystemComponent*> AbilitySystems = PlayerAbilitySystems(PlayerController);
    for (UAbilitySystemComponent* AbilitySystem : AbilitySystems)
    {
        // The classes first: removing an effect can change what the ability system grants.
        TArray<UClass*> Cooldowns;
        TStructArray<FGameplayAbilitySpec>& Specs = AbilitySystem->ActivatableAbilities.Items;
        for (int32_t Index = 0; Index < Specs.Num(); ++Index)
        {
            UGameplayAbility* Ability = Specs[Index].Ability;
            UClass* Cooldown = Ability ? static_cast<UClass*>(Ability->CooldownGameplayEffectClass) : nullptr;
            if (Cooldown && !Cooldowns.Contains(Cooldown))
            {
                Cooldowns.Add(Cooldown);
            }
        }
        for (UClass* Cooldown : Cooldowns)
        {
            AbilitySystem->RemoveActiveGameplayEffectBySourceEffect(Cooldown);
        }
    }
    return static_cast<int32_t>(AbilitySystems.Num());
}

// The items the player's abilities spend as their cost when they commit (#155): an Item cost of a UFortGameplayAbility
// that is an ammo item (GA_Generic_BotTurret: one AmmoDataBotTurret). A gadget's or a hero ability's charges are such
// an item's count, with or without a RegenCooldown. A consumable spending itself isn't a charge, so it stays out.
static TArray<UFortItemDefinition*> AbilityChargeItems(AFortPlayerController* PlayerController)
{
    TArray<UFortItemDefinition*> Items;
    if (!UFortGameplayAbility::HasAbilityCosts())
    {
        return Items;
    }
    const uint8_t ItemCost = EFortAbilityCostSource::GetItem();
    for (UAbilitySystemComponent* AbilitySystem : PlayerAbilitySystems(PlayerController))
    {
        TStructArray<FGameplayAbilitySpec>& Specs = AbilitySystem->ActivatableAbilities.Items;
        for (int32_t Index = 0; Index < Specs.Num(); ++Index)
        {
            UFortGameplayAbility* Ability = Cast<UFortGameplayAbility>(static_cast<UObject*>(static_cast<UGameplayAbility*>(Specs[Index].Ability)));
            if (!Ability)
            {
                continue;
            }
            TStructArray<FFortAbilityCost>& Costs = Ability->AbilityCosts;
            for (int32_t CostIndex = 0; CostIndex < Costs.Num(); ++CostIndex)
            {
                FFortAbilityCost& Cost = Costs[CostIndex];
                UFortItemDefinition* Item = Cost.ItemDefinition;
                if (Item && static_cast<uint8_t>(Cost.CostSource) == ItemCost && Cast<UFortAmmoItemDefinition>(Item)
                    && !Items.Contains(Item))
                {
                    Items.Add(Item);
                }
            }
        }
    }
    return Items;
}

// A stack of uses nocooldown keeps full (#148, #155): an ammo item with a RegenCooldown (AmmoDataBotTurret: 240 s),
// or one of the player's abilities' Item costs (AbilityChargeItems).
static bool IsAbilityCharge(const UFortItemDefinition* Definition, const TArray<UFortItemDefinition*>& ChargeItems)
{
    const UFortAmmoItemDefinition* AmmoDefinition = Cast<UFortAmmoItemDefinition>(Definition);
    return Definition && ((AmmoDefinition && AmmoDefinition->GetRegenCooldown() > 0.0f)
        || ChargeItems.ContainsByPredicate([Definition](const UFortItemDefinition* Item) { return Item == Definition; }));
}

// The ability charge items each nocooldown player has had (#155), so one whose last charge was spent and that left the
// inventory with it comes back.
static TArray<TPair<TWeakObjectPtr<AFortPlayerController>, TArray<TWeakObjectPtr<UFortWorldItemDefinition>>>> KnownChargeItems;

// Recharges the player's gadgets and ability charges (#148, #155): every stack of uses an ability spends is full.
// Those are the items the player's abilities spend as an Item cost (AbilityChargeItems), and every ammo item with a
// RegenCooldown (AmmoDataBotTurret: 240 s), whose world item keeps a timer while its count is under the regen stack.
// Each one under its stack size is set full through the inventory, as that timer does: the world item's own
// SetNumInStack clears the timer once the count is full, and the count replicates, so the client's slot shows the
// gadget ready. One the player had that is gone from the inventory is given back. Once they are full, a use doesn't
// take from them (UFortCheatManager::KeepsAbilityCharge); this fills them when nocooldown goes on and when the player
// gets a pawn (ReapplyBoosts: a respawn's hero kit). How many items it refilled.
static int32_t RechargeGadgets(AFortPlayerController* PlayerController)
{
    AFortInventory* Inventory = PlayerController->WorldInventory;
    if (!Inventory)
    {
        return 0;
    }

    auto Known = KnownChargeItems.FindByPredicate([PlayerController](const auto& Entry) { return Entry.Key.Get() == PlayerController; });
    if (!Known)
    {
        KnownChargeItems.Add({ TWeakObjectPtr<AFortPlayerController>(PlayerController), TArray<TWeakObjectPtr<UFortWorldItemDefinition>>() });
        Known = &KnownChargeItems.Last();
    }
    TArray<TWeakObjectPtr<UFortWorldItemDefinition>>& Had = Known->Value;

    const TArray<UFortItemDefinition*> ChargeItems = AbilityChargeItems(PlayerController);
    TArray<UFortWorldItemDefinition*> Present;
    int32_t Recharged = 0;
    FFortItemList& ItemList = Inventory->Inventory;
    TArray<UFortWorldItem*>& Instances = ItemList.ItemInstances;
    for (int32_t Index = 0; Index < Instances.Num(); ++Index)
    {
        UFortWorldItem* WorldItem = Instances[Index];
        FFortItemEntry* Entry = WorldItem ? &static_cast<FFortItemEntry&>(WorldItem->ItemEntry) : nullptr;
        UFortItemDefinition* Definition = Entry ? static_cast<UFortItemDefinition*>(Entry->ItemDefinition) : nullptr;
        if (!Definition)
        {
            continue;
        }
        if (!IsAbilityCharge(Definition, ChargeItems))
        {
            continue;
        }
        if (UFortWorldItemDefinition* WorldDefinition = Cast<UFortWorldItemDefinition>(Definition))
        {
            Present.Add(WorldDefinition);
            if (!Had.ContainsByPredicate([WorldDefinition](const TWeakObjectPtr<UFortWorldItemDefinition>& Item) { return Item.Get() == WorldDefinition; }))
            {
                Had.Emplace(WorldDefinition);
            }
        }
        const int32_t Full = FMath::Max(Inventory->GetMaxStackSize(Definition), 1);
        if (Entry->Count < Full)
        {
            Inventory->UpdateWorldItemCount(WorldItem, Full);
            ++Recharged;
        }
    }

    // A charge item its last use took out of the inventory comes back as a full stack, while an ability still spends it.
    Had.RemoveAll([](const TWeakObjectPtr<UFortWorldItemDefinition>& Item) { return !Item.Get(); });
    for (const TWeakObjectPtr<UFortWorldItemDefinition>& Item : Had)
    {
        UFortWorldItemDefinition* Definition = Item.Get();
        const bool bSpent = ChargeItems.Contains(static_cast<UFortItemDefinition*>(Definition));
        if (bSpent && !Present.Contains(Definition))
        {
            UFortKismetLibrary::K2_GiveItemToPlayer(PlayerController, Definition, FMath::Max(Inventory->GetMaxStackSize(Definition), 1), false);
            ++Recharged;
        }
    }
    return Recharged;
}
namespace
{

    // Epic's own switch for nocooldown, AFortPlayerController::bNoCoolDown, is tested in UFortGameplayAbility::CheckCooldown
    // only outside shipping builds (9b714eb), on the server and on the client alike, so the client refuses an activation
    // while the effect's tags are on it and the effect itself has to go. UGameplayAbility::CommitAbilityCooldown and
    // ApplyCooldown (intact engine code) apply it to the ability's owner, whose FActiveGameplayEffectsContainer::
    // AddActiveGameplayEffectGrantedTagsAndModifiers then broadcasts its OnActiveGameplayEffectAddedDelegateToSelf: Core
    // binds each nocooldown player's ability systems to it, and a cooldown that is added comes off on the next tick (the
    // container is still adding it then, under its scope lock).
    struct FCooldownBinding
    {
        TWeakObjectPtr<AFortPlayerController> Player;
        TWeakObjectPtr<UAbilitySystemComponent> AbilitySystem;
        FDelegateHandle Handle;
    };
}

static TArray<FCooldownBinding> CooldownBindings;
namespace
{

    // The cooldowns added since the last tick, to take off.
    struct FAddedCooldown
    {
        TWeakObjectPtr<AFortPlayerController> Player;
        TWeakObjectPtr<UAbilitySystemComponent> AbilitySystem;
        FActiveGameplayEffectHandle Handle;
    };
}

static TArray<FAddedCooldown> AddedCooldowns;
static bool bRemovingAddedCooldowns = false;

// Whether Effect is the cooldown of one of AbilitySystem's abilities (its CooldownGameplayEffectClass, as
// ClearCooldowns finds them).
static bool IsAbilityCooldown(UAbilitySystemComponent* AbilitySystem, const UGameplayEffect* Effect)
{
    UClass* const EffectClass = Effect ? Effect->GetClass() : nullptr;
    TStructArray<FGameplayAbilitySpec>& Specs = AbilitySystem->ActivatableAbilities.Items;
    for (int32_t Index = 0; EffectClass && Index < Specs.Num(); ++Index)
    {
        UGameplayAbility* Ability = Specs[Index].Ability;
        if (Ability && static_cast<UClass*>(Ability->CooldownGameplayEffectClass) == EffectClass)
        {
            return true;
        }
    }
    return false;
}

static void RemoveAddedCooldowns()
{
    UFunction* Remove = FindObject<UFunction>(nullptr, L"/Script/GameplayAbilities.AbilitySystemComponent:RemoveActiveGameplayEffect");
    TArray<FAddedCooldown> PendingAddedCooldowns;
    Swap(PendingAddedCooldowns, AddedCooldowns);
    for (const FAddedCooldown& Added : PendingAddedCooldowns)
    {
        UAbilitySystemComponent* AbilitySystem = Added.AbilitySystem.Get();
        // FActiveGameplayEffectHandle's 8 bytes, as RemoveBoostEffects passes Core's own effects' handles.
        uint64_t Handle = 0;
        FMemory::Memcpy(&Handle, &Added.Handle, sizeof(Handle));
        Reflection::FParams Params(Remove, true);
        if (AbilitySystem && HasNoCooldown(Added.Player.Get()) && Params.Set(L"Handle", Handle) && Params.Set(L"StacksToRemove", -1))
        {
            Params.Call(AbilitySystem);
        }
    }
}

// OnActiveGameplayEffectAddedDelegateToSelf of a nocooldown player's ability system.
static void OnCooldownAdded(TWeakObjectPtr<AFortPlayerController> Player, UAbilitySystemComponent* AbilitySystem, const FGameplayEffectSpec& Spec, FActiveGameplayEffectHandle Handle)
{
    AFortPlayerController* PlayerController = Player.Get();
    if (!PlayerController || !AbilitySystem || !HasNoCooldown(PlayerController) || !Handle.IsValid() || !IsAbilityCooldown(AbilitySystem, Spec.Def))
    {
        return;
    }
    AddedCooldowns.Add({ Player, TWeakObjectPtr<UAbilitySystemComponent>(AbilitySystem), Handle });
    UFortCheatManager::QueueForNextTick(PlayerController, bRemovingAddedCooldowns, &RemoveAddedCooldowns);
}

// The player's ability systems (a new pawn's too) take their cooldowns off as they are added. False where the build's
// OnActiveGameplayEffectAddedDelegateToSelf wasn't found: TickNoCooldown does it then.
static bool BindCooldownRemoval(AFortPlayerController* PlayerController)
{
    if (!UAbilitySystemComponent::HasOnActiveGameplayEffectAdded())
    {
        return false;
    }
    CooldownBindings.RemoveAll([](const FCooldownBinding& Binding) { return !Binding.Player.Get() || !Binding.AbilitySystem.Get(); });
    bool bBound = true;
    for (UAbilitySystemComponent* AbilitySystem : PlayerAbilitySystems(PlayerController))
    {
        const bool bKnown = CooldownBindings.ContainsByPredicate([PlayerController, AbilitySystem](const FCooldownBinding& Binding)
        {
            return Binding.Player.Get() == PlayerController && Binding.AbilitySystem.Get() == AbilitySystem;
        });
        if (bKnown)
        {
            continue;
        }
        const TWeakObjectPtr<AFortPlayerController> Player(PlayerController);
        const FDelegateHandle Handle = AbilitySystem->OnActiveGameplayEffectAddedDelegateToSelf.AddLambda([Player](UAbilitySystemComponent* Owner, const FGameplayEffectSpec& Spec, FActiveGameplayEffectHandle EffectHandle)
        {
            OnCooldownAdded(Player, Owner, Spec, EffectHandle);
        });
        if (!Handle.IsValid())
        {
            bBound = false;
            continue;
        }
        CooldownBindings.Add({ Player, TWeakObjectPtr<UAbilitySystemComponent>(AbilitySystem), Handle });
    }
    return bBound;
}

static void UnbindCooldownRemoval(AFortPlayerController* PlayerController)
{
    CooldownBindings.RemoveAll([PlayerController](const FCooldownBinding& Binding)
    {
        if (Binding.Player.Get() && Binding.Player.Get() != PlayerController)
        {
            return false;
        }
        if (UAbilitySystemComponent* AbilitySystem = Binding.AbilitySystem.Get())
        {
            AbilitySystem->OnActiveGameplayEffectAddedDelegateToSelf.Remove(Binding.Handle);
        }
        return true;
    });
}

// The fallbacks, every frame on the game thread while a player has no cooldowns: where the build's
// OnActiveGameplayEffectAddedDelegateToSelf wasn't found (or Core can't bind native delegates), a cooldown applied
// since the last frame comes off here; and the gadget charges the abilities spend, which are kept at the spend
// (UFortCheatManager::KeepsAbilityCharge, through the inventory owner's RemoveInventoryItem), are refilled here on a
// build where Core has no RemoveInventoryItem.
static void TickNoCooldown()
{
    NoCooldownPlayers.RemoveAll([](const TWeakObjectPtr<AFortPlayerController>& Known) { return !Known.Get(); });
    KnownChargeItems.RemoveAll([](const auto& Entry) { return !HasNoCooldown(Entry.Key.Get()); });
    const bool bClearEveryFrame = !UAbilitySystemComponent::HasOnActiveGameplayEffectAdded();
    const bool bRechargeEveryFrame = !AFortPlayerController::HasInventoryRemovalHook();
    for (const TWeakObjectPtr<AFortPlayerController>& Known : NoCooldownPlayers)
    {
        if (bClearEveryFrame)
        {
            ClearCooldowns(Known.Get());
        }
        if (bRechargeEveryFrame)
        {
            RechargeGadgets(Known.Get());
        }
    }
    bClearingCooldowns = NoCooldownPlayers.Num() > 0 && (bClearEveryFrame || bRechargeEveryFrame) && GameThread::Enqueue(&TickNoCooldown);
}

static bool NeedsNoCooldownTick()
{
    return !UAbilitySystemComponent::HasOnActiveGameplayEffectAdded() || !AFortPlayerController::HasInventoryRemovalHook();
}
#endif

bool UFortCheatManager::KeepsAbilityCharge(AFortPlayerController* PlayerController, const UFortItemDefinition* ItemDefinition)
{
#if WITH_SERVER_CODE
    // An ability's Item cost (1.9 0x28D370, UFortGameplayAbility::ApplyCost) and a weapon's ammo use spend through the
    // inventory owner's RemoveInventoryItem, and a Blueprint's through UFortKismetLibrary::K2_RemoveItemFromPlayer, as
    // infiniteconsumables' KeepsConsumable relies on. A nocooldown player's charge stays full: no refill a frame later,
    // no last charge that leaves the slot and comes back as a new item.
    return ItemDefinition && HasNoCooldown(PlayerController) && IsAbilityCharge(ItemDefinition, AbilityChargeItems(PlayerController));
#else
    return false;
#endif
}

bool UFortCheatManager::KeepsAbilityCharge(AFortPlayerController* PlayerController, const FGuid& ItemGuid)
{
#if WITH_SERVER_CODE
    if (!HasNoCooldown(PlayerController))
    {
        return false;
    }
    AFortInventory* Inventory = PlayerController->WorldInventory;
    UFortWorldItem* WorldItem = Inventory ? Inventory->FindWorldItem(ItemGuid) : nullptr;
    return WorldItem && KeepsAbilityCharge(PlayerController, static_cast<UFortItemDefinition*>(static_cast<FFortItemEntry&>(WorldItem->ItemEntry).ItemDefinition));
#else
    return false;
#endif
}

void UFortCheatManager::NoCooldown(const FString& Arguments)
{
#if WITH_SERVER_CODE
    const TArray<FString> Words = SplitWords(Arguments);
    const FString Word = Words.Num() == 0 ? FString() : Words[0].ToLower();
    if (Words.Num() > 1 || (!Word.IsEmpty() && !Word.Equals(TEXT("on")) && !Word.Equals(TEXT("off"))))
    {
        Reply(TEXT("Usage: nocooldown [on | off], no cooldown on your abilities and gadgets; without on or off it toggles"));
        return;
    }
    AFortPlayerController* PlayerController = GetPlayerController();
    if (!PlayerController)
    {
        return;
    }
    if (!UAbilitySystemComponent::FindStaticFunction_RemoveActiveGameplayEffectBySourceEffect())
    {
        Reply(TEXT("NoCooldown needs AbilitySystemComponent.RemoveActiveGameplayEffectBySourceEffect, which this build doesn't have"));
        return;
    }

    const bool bEnable = Word.IsEmpty() ? !HasNoCooldown(PlayerController) : Word.Equals(TEXT("on"));
    NoCooldownPlayers.RemoveAll([PlayerController](const TWeakObjectPtr<AFortPlayerController>& Known) { return !Known.Get() || Known.Get() == PlayerController; });
    if (bEnable)
    {
        NoCooldownPlayers.Emplace(PlayerController);
    }
    // The game's own flag (replicated), so it says the same as Core.
    if (PlayerController->HasNoCoolDownFlag())
    {
        PlayerController->bNoCoolDown = bEnable;
    }
    if (!bEnable)
    {
        KnownChargeItems.RemoveAll([PlayerController](const auto& Entry) { return Entry.Key.Get() == PlayerController; });
        UnbindCooldownRemoval(PlayerController);
        Reply(TEXT("No cooldown OFF: the next ability or gadget you use cools down and spends its charge again"));
        return;
    }
    const int32_t AbilitySystems = ClearCooldowns(PlayerController);
    const int32_t Recharged = RechargeGadgets(PlayerController);
    const bool bBound = BindCooldownRemoval(PlayerController);
    if (!bClearingCooldowns && NeedsNoCooldownTick())
    {
        bClearingCooldowns = GameThread::Enqueue(&TickNoCooldown);
    }
    UE_LOG(LogFortCheats, Log, TEXT("NoCooldown: %s on, %d ability systems (%s), %d gadgets recharged"), *GetNameSafe(PlayerController), AbilitySystems,
        bBound ? TEXT("cooldowns come off as they are added") : TEXT("cooldowns come off every frame"), Recharged);
    Reply(AbilitySystems > 0 ? TEXT("No cooldown ON: your abilities and gadgets are ready again as soon as you use them, their charges always full (nocooldown off: normal again)")
                             : TEXT("No cooldown ON (nocooldown off: normal again); you have no abilities yet, and they'll have none once you do"));
#endif
}

#if WITH_SERVER_CODE
// "cheat stoptimer" (#186): the world whose mission timers stay stopped, and the timers Core paused there, so resuming
// unpauses only those (one the mission paused itself stays paused).
static TWeakObjectPtr<UWorld> TimerStoppedWorld;
static TArray<TWeakObjectPtr<UFortMissionTimerComponent>> StoppedTimers;
static bool bStoppingTimers = false;

// The countdowns of the world's missions and of their active objectives (SetObjectiveTimer's), the primary mission's
// first.
static TArray<UFortMissionTimerComponent*> MissionTimers(const UObject* WorldContextObject)
{
    TArray<UFortMissionTimerComponent*> Timers;
    for (AFortMission* Mission : CurrentMissions(WorldContextObject))
    {
        if (UFortMissionTimerComponent* Timer = AFortMission::HasTimerComponent() ? static_cast<UFortMissionTimerComponent*>(Mission->TimerComponent) : nullptr)
        {
            Timers.Add(Timer);
        }
        if (!AFortObjectiveBase::HasTimerComponent())
        {
            continue;
        }
        for (AFortObjectiveBase* Objective : Mission->ActiveObjectives)
        {
            if (UFortMissionTimerComponent* Timer = Objective ? static_cast<UFortMissionTimerComponent*>(Objective->TimerComponent) : nullptr)
            {
                Timers.Add(Timer);
            }
        }
    }
    return Timers;
}

// Pauses the countdown if it runs, the game's own PauseMissionTimer: the timer manager keeps its remaining time and the
// paused flag replicates, so the HUD's countdown stops where it is. Whether it paused it.
static bool StopMissionTimer(UFortMissionTimerComponent* Timer)
{
    if (!Timer || !Timer->IsMissionTimerSet() || Timer->IsMissionTimerPaused())
    {
        return false;
    }
    Timer->PauseMissionTimer();
    if (!Timer->IsMissionTimerPaused())
    {
        return false;
    }
    if (!StoppedTimers.ContainsByPredicate([Timer](const TWeakObjectPtr<UFortMissionTimerComponent>& Known) { return Known.Get() == Timer; }))
    {
        StoppedTimers.Emplace(Timer);
    }
    return true;
}

// Pauses every countdown that runs. Returns the timers it paused.
static TArray<UFortMissionTimerComponent*> StopMissionTimers(const UObject* WorldContextObject)
{
    TArray<UFortMissionTimerComponent*> Stopped;
    for (UFortMissionTimerComponent* Timer : MissionTimers(WorldContextObject))
    {
        if (StopMissionTimer(Timer))
        {
            Stopped.Add(Timer);
        }
    }
    return Stopped;
}

// A countdown the mission starts while the timers are stopped (its next phase, a new objective's) stops too. Epic's
// cheat manager has no mission timer pause (stoptimer is Core's own), and a countdown starts when the mission's
// blueprint calls UFortMissionTimerComponent::SetMissionTimer, intact game code, from wherever its graph does (an
// objective's start, a mission event, a delay after either). What it does broadcast is the component's own
// OnMissionTimerComponentUpdated (5.30 0xEC68A0, right after SetMissionTimer sets the timer, and after a pause): Core's
// HandleStoppedMissionTimerUpdated, added to the component's class, is bound to every timer component of the stopped
// world, and to those of the missions and objectives the world spawns meanwhile (UWorld::OnActorSpawned), and stops
// the countdown on the next tick. Nothing is hooked.
static UFunction* StoppedMissionTimerUpdated = nullptr;
static FDelegateHandle StoppedWorldSpawnHandle;
static TWeakObjectPtr<UWorld> StoppedSpawnWorld;
static TArray<TWeakObjectPtr<UFortMissionTimerComponent>> BoundTimers;
static TArray<TWeakObjectPtr<UFortMissionTimerComponent>> UpdatedTimers;
static bool bStoppingUpdatedTimers = false;

static void StopUpdatedTimers()
{
    UWorld* const World = TimerStoppedWorld.Get();
    TArray<TWeakObjectPtr<UFortMissionTimerComponent>> PendingUpdatedTimers;
    Swap(PendingUpdatedTimers, UpdatedTimers);
    for (const TWeakObjectPtr<UFortMissionTimerComponent>& Updated : PendingUpdatedTimers)
    {
        UFortMissionTimerComponent* Timer = Updated.Get();
        if (World && Timer && Timer->GetWorld() == World)
        {
            StopMissionTimer(Timer);
        }
    }
}

static void BindStoppedMissionTimer(UFortMissionTimerComponent* Timer)
{
    if (!Timer || BoundTimers.ContainsByPredicate([Timer](const TWeakObjectPtr<UFortMissionTimerComponent>& Known) { return Known.Get() == Timer; }))
    {
        return;
    }
    FMulticastScriptDelegate& Updated = Timer->OnMissionTimerComponentUpdated;
    Updated.AddUniqueDynamic(Timer, StoppedMissionTimerUpdated->GetFName());
    BoundTimers.Emplace(Timer);
}

// Whether the world's countdowns stop as they start (the timer components' and the world's delegates are there):
// every timer component in it is bound, and the world's spawns bind theirs.
static bool BindStoppedWorld(UWorld* World)
{
    if (!StoppedMissionTimerUpdated || !UFortMissionTimerComponent::HasOnMissionTimerComponentUpdated())
    {
        return false;
    }
    // A world that is gone (the match moved on) took its handler with it.
    if (StoppedSpawnWorld.Get() != World)
    {
        StoppedWorldSpawnHandle = FDelegateHandle();
        BoundTimers.RemoveAll([](const TWeakObjectPtr<UFortMissionTimerComponent>& Known) { return !Known.Get(); });
    }
    if (!StoppedWorldSpawnHandle.IsValid())
    {
        StoppedSpawnWorld = World;
        StoppedWorldSpawnHandle = World->AddOnActorSpawnedHandler(FOnActorSpawned::FDelegate::CreateLambda([](AActor* Actor)
        {
            if (!TimerStoppedWorld.Get() || !Actor)
            {
                return;
            }
            UFortMissionTimerComponent* Timer = nullptr;
            if (AFortMission* Mission = Cast<AFortMission>(reinterpret_cast<UObject*>(Actor)); Mission && AFortMission::HasTimerComponent())
            {
                Timer = Mission->TimerComponent;
            }
            else if (AFortObjectiveBase* Objective = Cast<AFortObjectiveBase>(reinterpret_cast<UObject*>(Actor)); Objective && AFortObjectiveBase::HasTimerComponent())
            {
                Timer = Objective->TimerComponent;
            }
            BindStoppedMissionTimer(Timer);
        }));
        if (!StoppedWorldSpawnHandle.IsValid())
        {
            return false;
        }
    }
    for (TObjectIterator<UFortMissionTimerComponent> It(static_cast<EObjectFlags>(RF_ClassDefaultObject | RF_ArchetypeObject)); It; ++It)
    {
        UFortMissionTimerComponent* Timer = *It;
        if (Timer->GetWorld() == World)
        {
            BindStoppedMissionTimer(Timer);
        }
    }
    return true;
}

static void UnbindStoppedWorld(UWorld* World)
{
    TArray<TWeakObjectPtr<UFortMissionTimerComponent>> PendingBoundTimers;
    Swap(PendingBoundTimers, BoundTimers);
    for (const TWeakObjectPtr<UFortMissionTimerComponent>& Known : PendingBoundTimers)
    {
        if (UFortMissionTimerComponent* Timer = Known.Get())
        {
            FMulticastScriptDelegate& Updated = Timer->OnMissionTimerComponentUpdated;
            Updated.RemoveDynamic(Timer, StoppedMissionTimerUpdated->GetFName());
        }
    }
    if (World && World == StoppedSpawnWorld.Get() && StoppedWorldSpawnHandle.IsValid())
    {
        World->RemoveOnActorSpawnedHandler(StoppedWorldSpawnHandle);
    }
    StoppedWorldSpawnHandle = FDelegateHandle();
    StoppedSpawnWorld = TWeakObjectPtr<UWorld>();
    UpdatedTimers.Reset();
}

// The fallback, every frame on the game thread while the timers are stopped, where the delegates aren't there (the
// build has no OnMissionTimerComponentUpdated, Core couldn't add its native, or the world's OnActorSpawned wasn't
// found): every countdown of the missions and their active objectives that runs stops.
static void TickStopTimers()
{
    UWorld* const World = TimerStoppedWorld.Get();
    if (World)
    {
        StopMissionTimers(World);
    }
    else
    {
        StoppedTimers.Reset();
    }
    bStoppingTimers = World && GameThread::Enqueue(&TickStopTimers);
}

static FString TimeText(float Seconds)
{
    const int32_t Whole = FMath::CeilToInt(FMath::Max(Seconds, 0.0f));
    return FString::Printf(TEXT("%d:%02d"), Whole / 60, Whole % 60);
}
#endif

void UFortCheatManager::StopTimer(const FString& Arguments)
{
#if WITH_SERVER_CODE
    const TArray<FString> Words = SplitWords(Arguments);
    const FString Word = Words.Num() == 0 ? FString() : Words[0].ToLower();
    if (Words.Num() > 1 || (!Word.IsEmpty() && !Word.Equals(TEXT("on")) && !Word.Equals(TEXT("off"))))
    {
        Reply(TEXT("Usage: stoptimer [on | off], the mission's countdown stops (resumetimer: it runs on); without on or off it toggles"));
        return;
    }
    AFortPlayerController* PlayerController = GetPlayerController();
    UWorld* World = PlayerController ? PlayerController->GetWorld() : nullptr;
    if (!World)
    {
        return;
    }
    if (CurrentMissions(World).Num() == 0)
    {
        // Battle Royale's storm is run by the game mode against the safe zone's shrink times; these builds have no pause
        // for it (the safe zone's SetSafeZonePausedForPreview came much later), so there is nothing the game would stop.
        Reply(AFortGameModeAthena::GetCurrent(PlayerController) ? TEXT("stoptimer stops Save the World's mission timer; Battle Royale's storm has no pause in this build")
                                                                : TEXT("No mission timer to stop (Save the World missions only)"));
        return;
    }
    if (!UFortMissionTimerComponent::FindStaticFunction_PauseMissionTimer() || !UFortMissionTimerComponent::FindStaticFunction_UnpauseMissionTimer()
        || !UFortMissionTimerComponent::FindStaticFunction_IsMissionTimerSet() || !UFortMissionTimerComponent::FindStaticFunction_IsMissionTimerPaused()
        || (!AFortMission::HasTimerComponent() && !AFortObjectiveBase::HasTimerComponent()))
    {
        Reply(TEXT("StopTimer needs FortMissionTimerComponent's PauseMissionTimer, which this build doesn't have"));
        return;
    }

    const bool bStopped = TimerStoppedWorld.Get() == World;
    const bool bEnable = Word.IsEmpty() ? !bStopped : Word.Equals(TEXT("on"));
    if (!bEnable)
    {
        int32_t Resumed = 0;
        float Remaining = -1.0f;
        for (const TWeakObjectPtr<UFortMissionTimerComponent>& Known : StoppedTimers)
        {
            UFortMissionTimerComponent* Timer = Known.Get();
            if (!Timer || Timer->GetWorld() != World || !Timer->IsMissionTimerSet() || !Timer->IsMissionTimerPaused())
            {
                continue;
            }
            Timer->UnpauseMissionTimer();
            if (Remaining < 0.0f && UFortMissionTimerComponent::FindStaticFunction_GetMissionTimerTimeRemaining())
            {
                Remaining = Timer->GetMissionTimerTimeRemaining();
            }
            ++Resumed;
        }
        StoppedTimers.Reset();
        UnbindStoppedWorld(World);
        TimerStoppedWorld = TWeakObjectPtr<UWorld>();
        UE_LOG(LogFortCheats, Log, TEXT("StopTimer: off, %d mission timers resumed"), Resumed);
        Reply(Resumed == 0 ? FString(TEXT("Mission timer running again (none was stopped)"))
            : Remaining >= 0.0f ? FString::Printf(TEXT("Mission timer running again from %s"), *TimeText(Remaining))
                                : FString(TEXT("Mission timer running again")));
        return;
    }

    if (UWorld* Previous = TimerStoppedWorld.Get(); Previous && Previous != World)
    {
        UnbindStoppedWorld(Previous);
    }
    TimerStoppedWorld = World;
    const TArray<UFortMissionTimerComponent*> Stopped = StopMissionTimers(World);
    const bool bBound = BindStoppedWorld(World);
    if (!bBound && !bStoppingTimers)
    {
        bStoppingTimers = GameThread::Enqueue(&TickStopTimers);
    }
    UE_LOG(LogFortCheats, Log, TEXT("StopTimer: on, %d mission timers paused (%s)"), static_cast<int32_t>(Stopped.Num()),
        bBound ? TEXT("countdowns stop as they start") : TEXT("countdowns stop every frame"));
    if (Stopped.Num() == 0)
    {
        Reply(TEXT("Mission timer stopped: no countdown runs now, and one that starts stops too (resumetimer: it runs on)"));
        return;
    }
    const float Remaining = UFortMissionTimerComponent::FindStaticFunction_GetMissionTimerTimeRemaining() ? Stopped[0]->GetMissionTimerTimeRemaining() : -1.0f;
    Reply(Remaining >= 0.0f ? FString::Printf(TEXT("Mission timer stopped at %s; it can't run out until resumetimer, which runs it on from there"), *TimeText(Remaining))
                            : FString(TEXT("Mission timer stopped; it can't run out until resumetimer, which runs it on from there")));
#endif
}

void UFortCheatManager::ResumeTimer(const FString& Arguments)
{
#if WITH_SERVER_CODE
    if (SplitWords(Arguments).Num() > 0)
    {
        Reply(TEXT("Usage: resumetimer, the mission's countdown runs on from where stoptimer stopped it"));
        return;
    }
    StopTimer(FString(L"off"));
#endif
}

DEFINE_FUNCTION(UFortCheatManager::execHandleStoppedMissionTimerUpdated)
{
    P_FINISH;
    P_NATIVE_BEGIN;
#if WITH_SERVER_CODE
    // Context: the timer component whose OnMissionTimerComponentUpdated it is. Its SetMissionTimer is still running.
    UFortMissionTimerComponent* const Timer = static_cast<UFortMissionTimerComponent*>(Context);
    UWorld* const World = TimerStoppedWorld.Get();
    if (World && Timer->GetWorld() == World)
    {
        UpdatedTimers.Emplace(Timer);
        QueueForNextTick(Timer, bStoppingUpdatedTimers, &StopUpdatedTimers);
    }
#endif
    P_NATIVE_END;
}

#if WITH_SERVER_CODE
// "cheat infinitemag" (#149): the players whose magazine never empties.
static TArray<TWeakObjectPtr<AFortPlayerController>> InfiniteMagPlayers;

static bool bTickingWeaponCheats = false;

static bool HasInfiniteMag(const AFortPlayerController* PlayerController)
{
    return InfiniteMagPlayers.ContainsByPredicate([PlayerController](const TWeakObjectPtr<AFortPlayerController>& Known) { return Known.Get() == PlayerController; });
}

// "cheat infiniteammo" (#155): the players who asked for the game's bInfiniteAmmo on its own. infinitemag sets the
// flag too, so it stays on while either has it.
static TArray<TWeakObjectPtr<AFortPlayerController>> InfiniteAmmoPlayers;

static bool HasInfiniteAmmo(const AFortPlayerController* PlayerController)
{
    return InfiniteAmmoPlayers.ContainsByPredicate([PlayerController](const TWeakObjectPtr<AFortPlayerController>& Known) { return Known.Get() == PlayerController; });
}

// "cheat infiniteconsumables" (#155): the players whose consumables aren't used up, until they turn it off.
static TArray<TWeakObjectPtr<AFortPlayerController>> InfiniteConsumablesPlayers;

static bool HasInfiniteConsumables(const AFortPlayerController* PlayerController)
{
    return PlayerController && InfiniteConsumablesPlayers.ContainsByPredicate([PlayerController](const TWeakObjectPtr<AFortPlayerController>& Known) { return Known.Get() == PlayerController; });
}

static bool IsOwnAmmoWeapon(const UFortItemDefinition* Definition)
{
    const UFortWeaponItemDefinition* const Weapon = Cast<UFortWeaponItemDefinition>(Definition);
    return Weapon && static_cast<const TAssetPtr<UFortWorldItemDefinition>&>(Weapon->AmmoData).LoadSynchronous() == Definition;
}

// An item its use spends itself (#155): a UFortConsumableItemDefinition; an item of EFortItemType::Consumable (1.8.1
// and later: Athena_Shields, Athena_Medkit, Athena_Bandage...); or a weapon that is its own ammo (AmmoData pointing
// at itself), which is what Battle Royale's consumables and throwables are on every build (Athena_SmokeGrenade,
// Athena_Grenade, Athena_ShieldSmall, Athena_PurpleStuff...: B_UtilityItem_Generic_Athena weapons whose ability
// costs AmmoPrimary, one of the item). Ammo, building materials and traps are none of these, and an ability charge
// (nocooldown's) is an ammo item, so they stay out.
static bool IsConsumableItem(const UFortItemDefinition* Definition)
{
    if (!Definition || Cast<UFortAmmoItemDefinition>(Definition))
    {
        return false;
    }
    if (UClass* ConsumableClass = UFortConsumableItemDefinition::StaticClass(); ConsumableClass && Definition->IsA(ConsumableClass))
    {
        return true;
    }
    const EFortItemType Consumable = EFortItemType::GetConsumable();
    if (Consumable != Reflection::InvalidEnumValue && static_cast<EFortItemType>(Definition->ItemType) == Consumable)
    {
        return true;
    }
    return IsOwnAmmoWeapon(Definition);
}

// Whether the HUD draws ∞ for a consumable or throwable in the hand too (#1288). UAthenaEquippedItemBase writes its one
// count through the same text as a gun's reserve (15.21 0x58DB4C0, 0x58C4280), ∞ above AmountConsideredInfinite. The HUDs
// without that property write the plain number.
static bool ShowsInfiniteConsumables()
{
    static const bool bShows = []()
    {
        UClass* const EquippedItemClass = FindObject<UClass>(nullptr, L"/Script/FortniteUI.AthenaEquippedItemBase");
        return EquippedItemClass && EquippedItemClass->FindPropertyByName(FName(L"AmountConsideredInfinite", FNAME_Find));
    }();
    return bShows;
}

// How the player's client shows bInfiniteAmmo (#230). It has no ∞ of its own for a count: the game's
// AFortWeapon::GetRemainingAmmo (3.0 0xC6B8F0, 1.9 0x6B5150, 1.10 0x6F2E60) answers 0x7FFFFFFF while the flag is on,
// and the item cards (SFortItemCard_StackCountBlock) and the HUD's reserve (AthenaEquippedItemWidget's
// GetRemainingAmmoText) draw that as ∞. The HUD asks again only when the weapon's ammo changes, it is equipped, or the
// inventory changes (UAthenaEquippedItemBase's OnLocalAmmoChanged and OnWeaponEquipped), so a flag flipped while a
// gun is out kept the old reserve on screen until the next shot or reload. Resending the player's ammo and weapon
// entries a moment after the flag (both replicate, the flag first) has the client's inventory change, as an ammo
// pickup does, and the HUD reads the new reserve. Nothing changes in the entries. The moment is a timer on the world's
// timer manager.
// Where the HUD draws ∞ for consumables, their entries are resent too, so one in the hand changes with no gun or ammo held.
static constexpr float AmmoViewDelay = 0.4f;

static void StartWeaponCheatTick();

static void RefreshAmmoView(AFortPlayerController* PlayerController)
{
    AFortInventory* Inventory = PlayerController ? static_cast<AFortInventory*>(PlayerController->WorldInventory) : nullptr;
    if (!Inventory)
    {
        return;
    }
    FFortItemList& ItemList = Inventory->Inventory;
    TStructArray<FFortItemEntry>& Entries = ItemList.ReplicatedEntries;
    bool bChanged = false;
    for (int32_t Index = 0; Index < Entries.Num(); ++Index)
    {
        FFortItemEntry& Entry = Entries[Index];
        const UFortItemDefinition* Definition = static_cast<UFortItemDefinition*>(Entry.ItemDefinition);
        if (Cast<UFortAmmoItemDefinition>(Definition) || (Cast<UFortWeaponItemDefinition>(Definition) && (ShowsInfiniteConsumables() || !IsConsumableItem(Definition))))
        {
            ItemList.MarkItemDirty(Entry);
            bChanged = true;
        }
    }
    if (bChanged)
    {
        Inventory->ForceNetUpdate();
    }
}

// The game's flag (replicated): on while infiniteammo or infinitemag is. The player's HUD is brought up to date with
// it shortly after (RefreshAmmoView).
static void UpdateInfiniteAmmoFlag(AFortPlayerController* PlayerController)
{
    if (!PlayerController->HasInfiniteAmmoFlag())
    {
        return;
    }
    const bool bInfinite = HasInfiniteAmmo(PlayerController) || HasInfiniteMag(PlayerController);
    if (static_cast<bool>(PlayerController->bInfiniteAmmo) == bInfinite)
    {
        return;
    }
    PlayerController->bInfiniteAmmo = bInfinite;
    PlayerController->ForceNetUpdate();
    if (UWorld* World = PlayerController->GetWorld())
    {
        FTimerHandle AmmoViewHandle;
        World->GetTimerManager().SetTimer(AmmoViewHandle, FTimerDelegate::CreateLambda([Player = TWeakObjectPtr<AFortPlayerController>(PlayerController)]()
        {
            if (AFortPlayerController* Controller = Player.Get())
            {
                RefreshAmmoView(Controller);
            }
        }), AmmoViewDelay, false);
    }
}

// Tops the equipped weapon's magazine up through its own ModAmmo: on the server that sets the replicated AmmoCount
// and the item's LoadedAmmo, as a reload does. Melee weapons and tools (no magazine) are left alone.
static void FillMagazine(AFortPlayerController* PlayerController)
{
    AFortPawn* Pawn = PlayerController->MyFortPawn;
    AFortWeapon* Weapon = Pawn ? static_cast<AFortWeapon*>(Pawn->CurrentWeapon) : nullptr;
    const int32_t BulletsPerClip = Weapon ? Weapon->GetBulletsPerClip() : 0;
    const int32_t AmmoCount = Weapon ? static_cast<int32_t>(Weapon->AmmoCount) : 0;
    if (BulletsPerClip > 0 && AmmoCount < BulletsPerClip)
    {
        Weapon->ModAmmo(BulletsPerClip - AmmoCount);
    }
}

// infinitemag's top-up runs when the game says the magazine may be short: the player's pawn equipped a weapon
// (AFortPawn::OnWeaponEquippedDelegate, 5.30 0x117BDC0, on the server too) or the weapon's ammo changed
// (AFortWeapon::OnLocalAmmoChanged, 5.30 0x13056D0, which the server's ModAmmo and ammo use run). Both are Blueprint
// delegates, bound to the player's cheat manager with Core's natives (HandleInfiniteMagWeaponEquipped and
// HandleInfiniteMagAmmoChanged); the magazine is filled on the next tick, out of the ammo change it hears about.
static UFunction* InfiniteMagWeaponEquipped = nullptr;
static UFunction* InfiniteMagAmmoChanged = nullptr;
namespace
{

    struct FInfiniteMagBinding
    {
        TWeakObjectPtr<AFortPlayerController> Player;
        TWeakObjectPtr<UFortCheatManager> CheatManager;
        TWeakObjectPtr<AFortPawn> Pawn;
        TArray<TWeakObjectPtr<AFortWeapon>> Weapons;
    };
}

static TArray<FInfiniteMagBinding> InfiniteMagBindings;
static TArray<TWeakObjectPtr<AFortPlayerController>> MagazinesToFill;
static bool bFillingMagazines = false;

static UFortCheatManager* CheatManagerOf(AFortPlayerController* PlayerController)
{
    return PlayerController ? Cast<UFortCheatManager>(static_cast<UObject*>(static_cast<UCheatManager*>(PlayerController->CheatManager))) : nullptr;
}

static FInfiniteMagBinding* FindInfiniteMagBinding(const AFortPlayerController* PlayerController)
{
    auto Found = InfiniteMagBindings.FindByPredicate([PlayerController](const FInfiniteMagBinding& Binding) { return Binding.Player.Get() == PlayerController; });
    return Found;
}

// The player's pawn and the weapon it holds tell their cheat manager (a pawn or weapon it had before lets go). False
// where the delegates or Core's natives aren't there: TickWeaponCheats tops the magazine up every frame then.
static bool BindInfiniteMag(AFortPlayerController* PlayerController)
{
    UFortCheatManager* CheatManager = CheatManagerOf(PlayerController);
    if (!InfiniteMagWeaponEquipped || !InfiniteMagAmmoChanged || !AFortPawn::HasOnWeaponEquippedDelegate() || !AFortWeapon::HasOnLocalAmmoChanged() || !CheatManager)
    {
        return false;
    }
    FInfiniteMagBinding* Binding = FindInfiniteMagBinding(PlayerController);
    if (!Binding)
    {
        Binding = &InfiniteMagBindings[InfiniteMagBindings.Emplace()];
        Binding->Player = PlayerController;
        Binding->CheatManager = CheatManager;
    }
    AFortPawn* Pawn = PlayerController->MyFortPawn;
    if (Binding->Pawn.Get() != Pawn)
    {
        if (AFortPawn* OldPawn = Binding->Pawn.Get())
        {
            FMulticastScriptDelegate& OldEquipped = OldPawn->OnWeaponEquippedDelegate;
            OldEquipped.RemoveDynamic(CheatManager, InfiniteMagWeaponEquipped->GetFName());
        }
        Binding->Pawn = Pawn;
        if (Pawn)
        {
            FMulticastScriptDelegate& Equipped = Pawn->OnWeaponEquippedDelegate;
            Equipped.AddUniqueDynamic(CheatManager, InfiniteMagWeaponEquipped->GetFName());
        }
    }
    Binding->Weapons.RemoveAll([](const TWeakObjectPtr<AFortWeapon>& Known) { return !Known.Get(); });
    AFortWeapon* Weapon = Pawn ? static_cast<AFortWeapon*>(Pawn->CurrentWeapon) : nullptr;
    if (Weapon && !Binding->Weapons.ContainsByPredicate([Weapon](const TWeakObjectPtr<AFortWeapon>& Known) { return Known.Get() == Weapon; }))
    {
        FMulticastScriptDelegate& AmmoChanged = Weapon->OnLocalAmmoChanged;
        AmmoChanged.AddUniqueDynamic(CheatManager, InfiniteMagAmmoChanged->GetFName());
        Binding->Weapons.Emplace(Weapon);
    }
    return true;
}

static void UnbindInfiniteMag(AFortPlayerController* PlayerController)
{
    InfiniteMagBindings.RemoveAll([PlayerController](FInfiniteMagBinding& Binding)
    {
        if (Binding.Player.Get() && Binding.Player.Get() != PlayerController)
        {
            return false;
        }
        UFortCheatManager* CheatManager = Binding.CheatManager.Get();
        AFortPawn* Pawn = Binding.Pawn.Get();
        if (CheatManager && Pawn)
        {
            FMulticastScriptDelegate& Equipped = Pawn->OnWeaponEquippedDelegate;
            Equipped.RemoveDynamic(CheatManager, InfiniteMagWeaponEquipped->GetFName());
        }
        for (const TWeakObjectPtr<AFortWeapon>& Known : Binding.Weapons)
        {
            if (AFortWeapon* Weapon = Known.Get(); Weapon && CheatManager)
            {
                FMulticastScriptDelegate& AmmoChanged = Weapon->OnLocalAmmoChanged;
                AmmoChanged.RemoveDynamic(CheatManager, InfiniteMagAmmoChanged->GetFName());
            }
        }
        return true;
    });
}

static void FillQueuedMagazines()
{
    TArray<TWeakObjectPtr<AFortPlayerController>> PendingMagazinesToFill;
    Swap(PendingMagazinesToFill, MagazinesToFill);
    for (const TWeakObjectPtr<AFortPlayerController>& Queued : PendingMagazinesToFill)
    {
        AFortPlayerController* PlayerController = Queued.Get();
        if (PlayerController && HasInfiniteMag(PlayerController))
        {
            // A weapon it equipped is bound now.
            BindInfiniteMag(PlayerController);
            FillMagazine(PlayerController);
        }
    }
}

static void QueueMagazineFill(AFortPlayerController* PlayerController)
{
    if (!PlayerController || !HasInfiniteMag(PlayerController))
    {
        return;
    }
    if (!MagazinesToFill.ContainsByPredicate([PlayerController](const TWeakObjectPtr<AFortPlayerController>& Known) { return Known.Get() == PlayerController; }))
    {
        MagazinesToFill.Emplace(PlayerController);
    }
    UFortCheatManager::QueueForNextTick(PlayerController, bFillingMagazines, &FillQueuedMagazines);
}
namespace
{

    // ---- The attributes the cheats keep ------------------------------------------------------------------------------

    // An attribute's change notice Core is bound to on an ability system: the delegate UAbilitySystemComponent::
    // RegisterGameplayAttributeEvent gives (AttributeChangeDelegates), which FActiveGameplayEffectsContainer::
    // InternalUpdateNumericalAttribute broadcasts each time the attribute's current value is worked out again (an effect
    // on it added, removed or changed, its base value set).
    struct FAttributeChangeBinding
    {
        TWeakObjectPtr<UAbilitySystemComponent> AbilitySystem;
        UProperty* Attribute = nullptr;
        FDelegateHandle Handle;

        bool IsBound() const { return Handle.IsValid() && AbilitySystem.Get(); }
    };
}

static void UnbindAttributeChange(FAttributeChangeBinding& Binding)
{
    UAbilitySystemComponent* AbilitySystem = Binding.AbilitySystem.Get();
    FOnGameplayAttributeChange* Delegate = AbilitySystem && Binding.Attribute && Binding.Handle.IsValid() ? AbilitySystem->RegisterGameplayAttributeEvent(FGameplayAttribute(Binding.Attribute)) : nullptr;
    if (Delegate)
    {
        Delegate->Remove(Binding.Handle);
    }
    Binding = FAttributeChangeBinding();
}

// The players one of whose kept attributes (maximum health and shield, Battle Royale's row speed) changed: each is
// set back on the next tick (KeepChangedAttributes), out of the effect application that changed it.
static TArray<TWeakObjectPtr<AFortPlayerController>> ChangedAttributePlayers;
static bool bKeepingChangedAttributes = false;
static void KeepChangedAttributes();

static void OnKeptAttributeChanged(const TWeakObjectPtr<AFortPlayerController>& Player)
{
    AFortPlayerController* PlayerController = Player.Get();
    if (!PlayerController)
    {
        return;
    }
    if (!ChangedAttributePlayers.ContainsByPredicate([PlayerController](const TWeakObjectPtr<AFortPlayerController>& Known) { return Known.Get() == PlayerController; }))
    {
        ChangedAttributePlayers.Emplace(PlayerController);
    }
    UFortCheatManager::QueueForNextTick(PlayerController, bKeepingChangedAttributes, &KeepChangedAttributes);
}

// Binding hears Attribute change on AbilitySystem for the player (a binding it had elsewhere lets go). False where it
// can't: the build's RegisterGameplayAttributeEvent wasn't found, or no ability system has the attribute.
static bool BindAttributeChange(FAttributeChangeBinding& Binding, AFortPlayerController* PlayerController, UAbilitySystemComponent* AbilitySystem, UProperty* Attribute)
{
    if (Binding.IsBound() && Binding.AbilitySystem.Get() == AbilitySystem && Binding.Attribute == Attribute)
    {
        return true;
    }
    UnbindAttributeChange(Binding);
    FOnGameplayAttributeChange* Delegate = PlayerController && AbilitySystem && Attribute && UAbilitySystemComponent::HasGameplayAttributeEvents()
        ? AbilitySystem->RegisterGameplayAttributeEvent(FGameplayAttribute(Attribute)) : nullptr;
    const FDelegateHandle Handle = Delegate ? Delegate->AddLambda([Player = TWeakObjectPtr<AFortPlayerController>(PlayerController)](float, const FGameplayEffectModCallbackData*)
    {
        OnKeptAttributeChanged(Player);
    }) : FDelegateHandle();
    if (!Handle.IsValid())
    {
        return false;
    }
    Binding.AbilitySystem = AbilitySystem;
    Binding.Attribute = Attribute;
    Binding.Handle = Handle;
    return true;
}

// The ability system the pawn's attribute set is on: its own, or its player state's (a player's).
static UAbilitySystemComponent* AbilitySystemWithSet(AFortPawn* Pawn, const UAttributeSet* Set)
{
    if (!Pawn || !Set)
    {
        return nullptr;
    }
    UAbilitySystemComponent* Candidates[] = { UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(Pawn), Pawn->AbilitySystemComponent, nullptr };
    if (AFortPlayerState* PlayerState = Cast<AFortPlayerState>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Pawn->PlayerState))))
    {
        Candidates[2] = PlayerState->AbilitySystemComponent;
    }
    for (UAbilitySystemComponent* AbilitySystem : Candidates)
    {
        if (!AbilitySystem)
        {
            continue;
        }
        const TArray<UAttributeSet*>& Sets = AbilitySystem->SpawnedAttributes;
        if (Sets.ContainsByPredicate([Set](const UAttributeSet* Spawned) { return Spawned == Set; }))
        {
            return AbilitySystem;
        }
    }
    return nullptr;
}

static UProperty* HealthSetAttribute(const wchar_t* Name)
{
    UClass* HealthSetClass = UFortHealthSet::StaticClass();
    return HealthSetClass ? HealthSetClass->FindPropertyByName(FName(Name, FNAME_Find)) : nullptr;
}
namespace
{

    // ---- Weapon attribute boosts: fire rate and damage -------------------------------------------------------------

    // "cheat firerate" (#150) and "cheat weapondamage" (#152) apply the game's own weapon perk effects (infinite
    // GE_Alteration_Attribute_* effects whose multiplicative modifier scales an attribute by a CombatEffects row at the
    // effect's level) at the level that gives the magnitude wanted. A stage is one attribute for one kind of weapon (the
    // modifier's required source tag) and the effect Core uses for it.
    struct FBoostStage
    {
        const wchar_t* EffectPath;
        const wchar_t* AttributeSetPath;
        const wchar_t* Attribute;
        // The tag the modifier requires on the source (the weapon's), and its parent, both passed to the evaluation.
        const wchar_t* SourceTag;
        const wchar_t* SourceParentTag;
        // "guns", "melee weapons".
        const wchar_t* What;
        // The effect's modifier adds to the attribute instead of multiplying it: the boost's Multiplier is then an amount
        // added, measured from 0 (infinitemag's chance to not consume ammo).
        bool bAdditive = false;
    };

    struct FBoostKind
    {
        // "fire rate", "weapon damage": for replies and logs.
        const wchar_t* Name;
        const FBoostStage* Stages;
        int32_t NumStages;
    };
}

// AFortWeaponRanged's fire rate is its stats' FiringRate run through UFortWeaponAttrSet's WeaponRateOfFire aggregator
// on the pawn's ability system (1.9 0x9412D0), on the server and the owning client alike.
static constexpr FBoostStage FireRateStages[] = {
    { L"/Game/Abilities/Player/Alterations/GE_Alteration_Attribute_FireRate.GE_Alteration_Attribute_FireRate_C",
        L"/Script/FortniteGame.FortWeaponAttrSet", L"WeaponRateOfFire", L"weapon.ranged", L"weapon", L"guns" },
};
static constexpr FBoostKind FireRateBoost{ L"fire rate", FireRateStages, UE_ARRAY_COUNT(FireRateStages) };

// Weapon damage goes through UFortDamageSet's OutgoingAbilityDamage, captured from the shooter by the damage
// execution on the server (1.9 0x686AB0). GE_Alteration_Attribute_WeaponDamage multiplies it for "weapon.ranged" by
// GE.Guns.All.Damage and for "weapon.melee" by GE.Melee.All.Damage, so its level is chosen for the guns, and
// GE_Alteration_Attribute_WeaponDamage_Melee (melee only) then brings the melee weapons to the same multiplier when
// the two rows differ.
static constexpr FBoostStage WeaponDamageStages[] = {
    { L"/Game/Abilities/Player/Alterations/GE_Alteration_Attribute_WeaponDamage.GE_Alteration_Attribute_WeaponDamage_C",
        L"/Script/FortniteGame.FortDamageSet", L"OutgoingAbilityDamage", L"weapon.ranged", L"weapon", L"guns" },
    { L"/Game/Abilities/Player/Alterations/GE_Alteration_Attribute_WeaponDamage_Melee.GE_Alteration_Attribute_WeaponDamage_Melee_C",
        L"/Script/FortniteGame.FortDamageSet", L"OutgoingAbilityDamage", L"weapon.melee", L"weapon", L"melee weapons" },
};
static constexpr FBoostKind WeaponDamageBoost{ L"weapon damage", WeaponDamageStages, UE_ARRAY_COUNT(WeaponDamageStages) };

// "cheat speed" in Battle Royale (#155): the game's own move speed alteration multiplies FortMovementSet's RunSpeed
// (by GE.Character.Move.Run), for no weapon in particular. Battle Royale's pawn moves at its stats row's speeds up to
// 1.8.x, not its movement set's, so there the effect alone moves nothing; it is how the multiplier reaches the owning
// client, whose ability system the effect replicates to, and the server and that client both scale the row by it.
// 1.9's pawn moves at its movement set's speeds, of which the effect scales only the run: the server scales the
// others (walk, sprint, crouched) with the pawn's multiplier (AFortPawn::SetCheatSpeedMultiplier, #155).
static constexpr FBoostStage MoveSpeedStages[] = {
    { L"/Game/Abilities/Player/Alterations/GE_Alteration_Attribute_MoveSpeed.GE_Alteration_Attribute_MoveSpeed_C",
        L"/Script/FortniteGame.FortMovementSet", L"RunSpeed", nullptr, nullptr, L"running speed" },
};
static constexpr FBoostKind MoveSpeedBoost{ L"movement speed", MoveSpeedStages, UE_ARRAY_COUNT(MoveSpeedStages) };

// "cheat infinitemag" (#155): a shot takes its rounds through the weapon's ammo use (1.9 0x939490), on the server and
// on the owning client, which counts its own magazine. Before it takes any, it evaluates UFortWeaponAttrSet's
// WeaponChanceToNotConsumeAmmo on the shooter's ability system for the weapon's tags, clamped to 0-1, plus the
// AccumulatedWeaponChanceToNotConsumeAmmo left from earlier shots: at 1 or more the shot takes nothing. The game's
// own ammo-saving perk, GE_Alteration_Attribute_AmmoSave, adds to that chance for "weapon.ranged" (CombatEffects'
// Guns.All.AmmoSave at the effect's level). With effects worth more than 1 on the pawn's ability system, which
// replicates them to its owner, neither the server nor the client takes a round: a one-round weapon stays loaded,
// no reload starts, and the magazine shows its normal size.
static constexpr FBoostStage AmmoSaveStages[] = {
    { L"/Game/Abilities/Player/Alterations/GE_Alteration_Attribute_AmmoSave.GE_Alteration_Attribute_AmmoSave_C",
        L"/Script/FortniteGame.FortWeaponAttrSet", L"WeaponChanceToNotConsumeAmmo", L"weapon.ranged", L"weapon", L"guns", true },
};
static constexpr FBoostKind AmmoSaveBoost{ L"ammo saving", AmmoSaveStages, UE_ARRAY_COUNT(AmmoSaveStages) };
// Over 1, so the effects' sum can't fall a hair short of it: the shot clamps the chance to 1 anyway.
static constexpr float InfiniteMagAmmoSaveChance = 1.5f;
namespace
{

    // The effects Core put on a player's ability system for one kind, kept through respawns.
    struct FAttributeBoost
    {
        const FBoostKind* Kind = nullptr;
        TWeakObjectPtr<AFortPlayerController> Player;
        TWeakObjectPtr<UAbilitySystemComponent> AbilitySystem;
        TWeakObjectPtr<AFortPawn> Pawn;
        float Multiplier = 1.0f;
        // FActiveGameplayEffectHandle (an int32 handle and a bool, 8 bytes) of each effect Core applied.
        TArray<uint64_t> Handles;
        // Battle Royale's speed: RunSpeed's change on the ability system its effects are on (KeepRowSpeed).
        FAttributeChangeBinding RunSpeedChange;
    };
}

static TArray<FAttributeBoost> AttributeBoosts;

static constexpr int32_t BoostCurveLevels = 100;
// The move speed effect gives at most about 2x a stack, so "speed 1000" (#155) takes about a thousand.
static constexpr int32_t MaxBoostEffects = 1000;

// Not kept: nothing roots the class once no effect of it is applied, so it may be collected and loaded again.
static UClass* BoostEffectClass(const FBoostStage& Stage)
{
    UClass* Class = FindObject<UClass>(nullptr, Stage.EffectPath);
    return Class ? Class : LoadObject<UClass>(nullptr, Stage.EffectPath, nullptr, static_cast<uint32_t>(LOAD_NoWarn | LOAD_Quiet));
}

static UClass* BoostAttributeSet(const FBoostStage& Stage)
{
    return FindObject<UClass>(nullptr, Stage.AttributeSetPath);
}

static UProperty* BoostAttribute(const FBoostStage& Stage)
{
    UClass* AttributeSet = BoostAttributeSet(Stage);
    return AttributeSet ? AttributeSet->FindPropertyByName(FName(Stage.Attribute, FNAME_Find)) : nullptr;
}

// The modifier's source tag requirements let the stage's weapons through: none, or the stage's tag among them.
static bool ModifierAppliesTo(FGameplayModifierInfo& Modifier, const FBoostStage& Stage)
{
    const FGameplayTagContainer& Required = static_cast<FGameplayTagRequirements&>(Modifier.SourceTags).RequireTags;
    if (Required.GameplayTags.Num() == 0)
    {
        return true;
    }
    for (const FGameplayTag& Tag : Required.GameplayTags)
    {
        if (Stage.SourceTag && Tag.TagName.ToString().Equals(Stage.SourceTag, ESearchCase::IgnoreCase))
        {
            return true;
        }
    }
    return false;
}

// The effect's multiplicative (an additive stage's: additive) modifier on the stage's attribute for the stage's
// weapons (a scalable float), or null.
static const FScalableFloat* BoostMagnitude(UClass* EffectClass, const FBoostStage& Stage)
{
    UGameplayEffect* Effect = EffectClass ? Cast<UGameplayEffect>(EffectClass->GetDefaultObject()) : nullptr;
    UProperty* Attribute = BoostAttribute(Stage);
    if (!Effect || !Attribute)
    {
        return nullptr;
    }
    TStructArray<FGameplayModifierInfo>& Modifiers = Effect->Modifiers;
    for (int32_t Index = 0; Index < Modifiers.Num(); ++Index)
    {
        FGameplayModifierInfo& Modifier = Modifiers[Index];
        const FGameplayAttribute& ModifiedAttribute = Modifier.Attribute;
        const FGameplayEffectModifierMagnitude& Magnitude = Modifier.ModifierMagnitude;
        if (ModifiedAttribute.GetUProperty() == Attribute && Modifier.ModifierOp == (Stage.bAdditive ? EGameplayModOp::GetAdditive() : EGameplayModOp::GetMultiplicitive())
            && Magnitude.MagnitudeCalculationType == EGameplayEffectMagnitudeCalculation::GetScalableFloat() && ModifierAppliesTo(Modifier, Stage))
        {
            return &static_cast<const FScalableFloat&>(Magnitude.ScalableFloatMagnitude);
        }
    }
    return nullptr;
}

static UFunction* FunctionAt(const wchar_t* Path)
{
    return FindObject<UFunction>(nullptr, Path);
}

static UObject* DefaultObjectOf(const wchar_t* ClassPath)
{
    UClass* Class = FindObject<UClass>(nullptr, ClassPath);
    return Class ? Class->GetDefaultObject() : nullptr;
}

// FScalableFloat::GetValueAtLevel: Value, scaled by its curve table row at Level.
static TOptional<float> ValueAtLevel(const FScalableFloat& ScalableFloat, float Level)
{
    const FCurveTableRowHandle& Curve = ScalableFloat.Curve;
    UObject* CurveTable = Curve.CurveTable;
    if (!CurveTable)
    {
        return static_cast<float>(ScalableFloat.Value);
    }
    UObject* Library = DefaultObjectOf(L"/Script/Engine.DataTableFunctionLibrary");
    Reflection::FParams Params(FunctionAt(L"/Script/Engine.DataTableFunctionLibrary:EvaluateCurveTableRow"), true);
    if (!Library || !Params.Set(L"CurveTable", CurveTable) || !Params.Set(L"RowName", static_cast<FName>(Curve.RowName)) || !Params.Set(L"InXY", Level)
        || !Params.Call(Library) || Params.Take<uint8_t>(L"OutResult") != 0)
    {
        return {};
    }
    return ScalableFloat.Value * Params.Take<float>(L"OutXY");
}
namespace
{

    // The magnitudes one effect can have: its curve at levels 0 to BoostCurveLevels, and the level that gives a
    // magnitude (the curve is piecewise linear, so a bisection inside the step that spans it finds it).
    struct FBoostCurve
    {
        const FScalableFloat* Magnitude = nullptr;
        TArray<float> Values;
        float Min = 1.0f;
        float Max = 1.0f;

        bool Load(const FScalableFloat* InMagnitude)
        {
            Magnitude = InMagnitude;
            Values.Reset();
            for (int32_t Level = 0; Level <= BoostCurveLevels; ++Level)
            {
                const TOptional<float> Value = ValueAtLevel(*Magnitude, static_cast<float>(Level));
                if (!Value)
                {
                    return false;
                }
                Values.Add(Value.GetValue());
            }
            Min = Values[0];
            Max = Values[0];
            for (const float Value : Values)
            {
                Min = Value < Min ? Value : Min;
                Max = Max < Value ? Value : Max;
            }
            return true;
        }

        TOptional<float> LevelFor(float Wanted) const
        {
            for (int32_t Level = 0; Level < static_cast<int32_t>(Values.Num()) - 1; ++Level)
            {
                float Low = Values[Level];
                float High = Values[Level + 1];
                if (Low == Wanted)
                {
                    return static_cast<float>(Level);
                }
                if ((Low - Wanted) * (High - Wanted) > 0.0f || Low == High)
                {
                    continue;
                }
                float From = static_cast<float>(Level);
                float To = From + 1.0f;
                for (int32_t Step = 0; Step < 24; ++Step)
                {
                    const float Middle = (From + To) * 0.5f;
                    const float Value = ValueAtLevel(*Magnitude, Middle).Get(Low);
                    if ((Low - Wanted) * (Value - Wanted) <= 0.0f)
                    {
                        To = Middle;
                        High = Value;
                    }
                    else
                    {
                        From = Middle;
                        Low = Value;
                    }
                }
                return (From + To) * 0.5f;
            }
            return {};
        }
    };
}

// The ability system the stage's attribute is evaluated on: the pawn's (its IAbilitySystemInterface), when it has the
// stage's attribute set.
static UAbilitySystemComponent* BoostAbilitySystem(AFortPlayerController* PlayerController, const FBoostStage& Stage)
{
    AFortPawn* Pawn = PlayerController ? static_cast<AFortPawn*>(PlayerController->MyFortPawn) : nullptr;
    UAbilitySystemComponent* AbilitySystem = Pawn ? UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(Pawn) : nullptr;
    if (!AbilitySystem)
    {
        return nullptr;
    }
    UClass* AttributeSet = BoostAttributeSet(Stage);
    const TArray<UAttributeSet*>& Sets = AbilitySystem->SpawnedAttributes;
    const bool bHasSet = AttributeSet && Sets.ContainsByPredicate([AttributeSet](UAttributeSet* Set) { return Set && Set->IsA(AttributeSet); });
    return bHasSet ? AbilitySystem : nullptr;
}

// The multiplier the stage's attribute has for its weapons, from every effect on it (perks included); for an additive
// stage, what the effects add up to.
static TOptional<float> CurrentBoostMultiplier(UAbilitySystemComponent* AbilitySystem, const FBoostStage& Stage)
{
    UProperty* Property = BoostAttribute(Stage);
    if (!AbilitySystem || !Property || !UAbilitySystemBlueprintLibrary::FindStaticFunction_EvaluateAttributeValueWithTagsAndBase())
    {
        return {};
    }
    FGameplayTagContainer SourceTags;
    if (Stage.SourceTag)
    {
        SourceTags.GameplayTags.Add(FGameplayTag{ FName(Stage.SourceTag, FNAME_Find) });
        SourceTags.ParentTags.Add(FGameplayTag{ FName(Stage.SourceParentTag, FNAME_Find) });
    }
    bool bSuccess = false;
    const float Multiplier = UAbilitySystemBlueprintLibrary::EvaluateAttributeValueWithTagsAndBase(AbilitySystem, FGameplayAttribute(Property), SourceTags, FGameplayTagContainer(),
        Stage.bAdditive ? 0.0f : 1.0f, bSuccess);
    return bSuccess ? TOptional<float>(Multiplier) : TOptional<float>();
}

static void RemoveBoostEffects(FAttributeBoost& Boost)
{
    UAbilitySystemComponent* AbilitySystem = Boost.AbilitySystem.Get();
    UFunction* Remove = FunctionAt(L"/Script/GameplayAbilities.AbilitySystemComponent:RemoveActiveGameplayEffect");
    for (const uint64_t Handle : Boost.Handles)
    {
        Reflection::FParams Params(Remove, true);
        if (AbilitySystem && Params.Set(L"Handle", Handle) && Params.Set(L"StacksToRemove", -1))
        {
            Params.Call(AbilitySystem);
        }
    }
    Boost.Handles.Reset();
}

// Applies one effect at the level to the ability system; the handle of the active effect, or nullopt.
static TOptional<uint64_t> ApplyBoostEffect(UAbilitySystemComponent* AbilitySystem, UClass* EffectClass, float Level)
{
    Reflection::FParams Context(FunctionAt(L"/Script/GameplayAbilities.AbilitySystemComponent:MakeEffectContext"), true);
    if (!Context.Call(AbilitySystem))
    {
        return {};
    }
    Reflection::FParams Outgoing(FunctionAt(L"/Script/GameplayAbilities.AbilitySystemComponent:MakeOutgoingSpec"), true);
    if (!Outgoing.Set(L"GameplayEffectClass", EffectClass) || !Outgoing.Set(L"Level", Level) || !Outgoing.CopyStruct(L"Context", Context.GetAddress(L"ReturnValue"))
        || !Outgoing.Call(AbilitySystem))
    {
        return {};
    }
    // The handle's first member is its spec, null when the effect class is.
    const void* SpecHandle = Outgoing.GetAddress(L"ReturnValue");
    if (!SpecHandle || !*static_cast<void* const*>(SpecHandle))
    {
        return {};
    }
    Reflection::FParams Apply(FunctionAt(L"/Script/GameplayAbilities.AbilitySystemComponent:BP_ApplyGameplayEffectSpecToSelf"), true);
    if (!Apply.CopyStruct(L"SpecHandle", SpecHandle) || !Apply.Call(AbilitySystem))
    {
        return {};
    }
    uint64_t* Handle = Apply.Get<uint64_t>(L"ReturnValue");
    return Handle ? TOptional<uint64_t>(*Handle) : TOptional<uint64_t>();
}

// Brings one stage's attribute from Current to Target (multipliers, 1 + the sum of every modifier's magnitude - 1)
// with effects of the stage's: the effects' magnitudes have to add up to Target - Current, as a few effects of the
// same magnitude when one alone can't reach it. Nothing, or why it couldn't.
static TOptional<FString> ApplyBoostStage(FAttributeBoost& Boost, UAbilitySystemComponent* AbilitySystem, const FBoostStage& Stage, float Current, float Target)
{
    const wchar_t* const Name = Boost.Kind->Name;
    UClass* EffectClass = BoostEffectClass(Stage);
    const FScalableFloat* Magnitude = BoostMagnitude(EffectClass, Stage);
    FBoostCurve Curve;
    if (!Magnitude || !Curve.Load(Magnitude))
    {
        return FString::Printf(TEXT("this build has no %s effect for %s (%s on %s)"), Name, Stage.What, Stage.EffectPath, Stage.Attribute);
    }
    const float Wanted = Target - Current;
    if (FMath::Abs(Wanted) < 0.0001f)
    {
        return {};
    }
    // The furthest one effect goes the way it has to: a multiplier from 1, an addition from 0.
    const float Neutral = Stage.bAdditive ? 0.0f : 1.0f;
    const float Reach = Wanted > 0.0f ? Curve.Max - Neutral : Curve.Min - Neutral;
    if (Wanted * Reach <= 0.0f)
    {
        return FString::Printf(TEXT("the %s effect for %s only goes from %.2fx to %.2fx a stack, so it can't make them %s"), Name, Stage.What, Curve.Min, Curve.Max,
            Wanted > 0.0f ? TEXT("higher") : TEXT("lower"));
    }
    const int32_t Count = FMath::CeilToInt(Wanted / Reach - 0.0001f);
    if (Count > MaxBoostEffects)
    {
        return FString::Printf(TEXT("that needs %d stacks of the %s effect for %s (at most %.2fx each); up to %.1fx works"), Count, Name, Stage.What, Curve.Max,
            1.0f + MaxBoostEffects * Reach / FMath::Max(Current, 0.0001f));
    }
    // Each one's magnitude, kept inside what the curve has.
    const float Each = FMath::Clamp(Neutral + Wanted / static_cast<float>(Count), Curve.Min, Curve.Max);
    const TOptional<float> Level = Curve.LevelFor(Each);
    if (!Level)
    {
        return FString::Printf(TEXT("no level of the %s effect gives %.3f"), Name, Each);
    }
    for (int32_t Index = 0; Index < Count; ++Index)
    {
        const TOptional<uint64_t> Handle = ApplyBoostEffect(AbilitySystem, EffectClass, Level.GetValue());
        if (!Handle)
        {
            return FString::Printf(TEXT("the ability system wouldn't apply the %s effect"), Name);
        }
        Boost.Handles.Add(Handle.GetValue());
    }
    UE_LOG(LogFortCheats, Log, TEXT("%s: %s, %s: %d effects at level %.3f (%.3f each), %.3fx before"), Name, *GetNameSafe(Boost.Player.Get()), Stage.What, Count, Level.GetValue(), Each, Current);
    return {};
}
namespace
{

    // Puts the boost's effects on the player's ability system so the attribute is Multiplier times what it is without
    // Core's effects, stage by stage. The first stage has to work; a later one that can't is left out and said so. The
    // multiplier each stage's weapons have afterwards (to what they had without Core's effects), or an error.
    struct FBoostResult
    {
        TArray<float> Multipliers;
        TArray<FString> Notes;
    };
}

static TValueOrError<FBoostResult, FString> ApplyBoost(FAttributeBoost& Boost)
{
    RemoveBoostEffects(Boost);
    AFortPlayerController* PlayerController = Boost.Player.Get();
    const FBoostKind& Kind = *Boost.Kind;
    UAbilitySystemComponent* AbilitySystem = BoostAbilitySystem(PlayerController, Kind.Stages[0]);
    Boost.AbilitySystem = AbilitySystem;
    Boost.Pawn = PlayerController ? static_cast<AFortPawn*>(PlayerController->MyFortPawn) : nullptr;
    if (!AbilitySystem)
    {
        return MakeError(FString::Printf(TEXT("you have no pawn with the attributes it needs (%s) yet"), Kind.Stages[0].AttributeSetPath));
    }

    // What each stage has without Core's effects, before any stage changes it (a stage's effect may move another's).
    TArray<TOptional<float>> Originals;
    for (int32_t Index = 0; Index < Kind.NumStages; ++Index)
    {
        Originals.Add(CurrentBoostMultiplier(BoostAbilitySystem(PlayerController, Kind.Stages[Index]), Kind.Stages[Index]));
    }

    FBoostResult Result;
    for (int32_t Index = 0; Index < Kind.NumStages; ++Index)
    {
        const FBoostStage& Stage = Kind.Stages[Index];
        const TOptional<float> Current = Originals[Index] ? CurrentBoostMultiplier(AbilitySystem, Stage) : TOptional<float>();
        TOptional<FString> Error = Current ? ApplyBoostStage(Boost, AbilitySystem, Stage, Current.GetValue(),
            Stage.bAdditive ? Originals[Index].GetValue() + Boost.Multiplier : Originals[Index].GetValue() * Boost.Multiplier)
                                               : TOptional<FString>(FString::Printf(TEXT("%s can't be measured on your ability system"), Stage.Attribute));
        if (Error && Index == 0)
        {
            RemoveBoostEffects(Boost);
            return MakeError(Error.GetValue());
        }
        if (Error)
        {
            UE_LOG(LogFortCheats, Warning, TEXT("%s: %s: %s"), Kind.Name, *GetNameSafe(PlayerController), *Error.GetValue());
            Result.Notes.Add(Error.GetValue());
        }
    }
    for (int32_t Index = 0; Index < Kind.NumStages; ++Index)
    {
        const TOptional<float> After = CurrentBoostMultiplier(AbilitySystem, Kind.Stages[Index]);
        const float Original = Originals[Index].Get(1.0f);
        Result.Multipliers.Add(After && Original > 0.0001f ? After.GetValue() / Original : (Index == 0 ? Boost.Multiplier : 1.0f));
    }
    return MakeValue(MoveTemp(Result));
}

// After a respawn the pawn (and maybe its ability system) is new, and the effects may be gone with the old one.
static void KeepBoost(FAttributeBoost& Boost)
{
    AFortPlayerController* PlayerController = Boost.Player.Get();
    AFortPawn* Pawn = PlayerController ? static_cast<AFortPawn*>(PlayerController->MyFortPawn) : nullptr;
    if (!Pawn || Pawn == Boost.Pawn.Get())
    {
        return;
    }
    bool bStillApplied = Boost.AbilitySystem.Get() && Boost.AbilitySystem.Get() == BoostAbilitySystem(PlayerController, Boost.Kind->Stages[0]) && !Boost.Handles.Num() == 0;
    // The library's (static) one: the handle knows its ability system.
    UFunction* StackCount = FunctionAt(L"/Script/GameplayAbilities.AbilitySystemBlueprintLibrary:GetActiveGameplayEffectStackCount");
    UObject* Library = DefaultObjectOf(L"/Script/GameplayAbilities.AbilitySystemBlueprintLibrary");
    if (bStillApplied && StackCount && Library)
    {
        Reflection::FParams Params(StackCount, true);
        bStillApplied = Params.Set(L"ActiveHandle", Boost.Handles[0]) && Params.Call(Library) && Params.Take<int32_t>(L"ReturnValue") > 0;
    }
    if (bStillApplied)
    {
        Boost.Pawn = Pawn;
        return;
    }
    Boost.Handles.Reset();
    const TValueOrError<FBoostResult, FString> Result = ApplyBoost(Boost);
    if (Result.HasError())
    {
        UE_LOG(LogFortCheats, Warning, TEXT("%s: %s's new pawn %s: %s"), Boost.Kind->Name, *GetNameSafe(PlayerController), *GetNameSafe(Pawn), *Result.GetError());
    }
}

static FAttributeBoost* FindBoost(const AFortPlayerController* PlayerController, const FBoostKind& Kind)
{
    auto Found = AttributeBoosts.FindByPredicate([PlayerController, &Kind](const FAttributeBoost& Boost) { return Boost.Kind == &Kind && Boost.Player.Get() == PlayerController; });
    return Found;
}

// "2", "0.5", "2x": a multiplier from 0.05 to Max.
static TOptional<float> ParseMultiplier(FString Word, float Max)
{
    if (!Word.IsEmpty() && Word[Word.Len() - 1] == L'x')
    {
        Word = Word.LeftChop(1);
    }
    wchar_t* End = nullptr;
    const float Value = static_cast<float>(FCString::Strtod(*Word, &End));
    if (End && End != *Word && *End == L'\0' && FMath::IsFinite(Value) && Value >= 0.05f && Value <= Max)
    {
        return Value;
    }
    return {};
}
namespace
{

    // ---- Dance ------------------------------------------------------------------------------------------------------

    // The montage items the emote wheel plays (UFortMontageItemDefinitionBase's): dances (EID_*, victory poses too),
    // 1.11's emoticons, which are dances of their own class (Emoji_*: thrown icons, not an animation of the pawn), and the
    // consumable emotes (EID_GunShow) a match hands out to spend. UAthenaDanceItemDefinition is in Items/FortItemDefinition.h.
    class UAthenaEmojiItemDefinition : public UAthenaDanceItemDefinition
    {
        DefineUnrealClass(UAthenaEmojiItemDefinition, FortniteGame)
    };

    class UAthenaConsumableEmoteItemDefinition : public UFortMontageItemDefinitionBase
    {
        DefineUnrealClass(UAthenaConsumableEmoteItemDefinition, FortniteGame)
    };
}

// "cheat dance" (#152): the folders these builds keep their emotes in (AthenaDanceItemDefinition, EID_*).
static constexpr const wchar_t* EmoteFolders[] = {
    L"/Game/Athena/Items/Cosmetics/Dances/",
    L"/Game/Athena/Items/Cosmetics/VictoryPoses/",
};

// Whether the asset is a dance the pawn plays (#188), not an emoticon, a consumable emote or a placeholder: by its
// class where the registry names it (the emoticons and consumable emotes have their own), and by its name and folder
// (Dances/Emoji/Emoji_*, ConsumableEmotes/, Emoji_Placeholder) where it doesn't.
static bool IsDanceAsset(const FCheatAsset& Asset)
{
    if (!Asset.Class.IsEmpty() && !Asset.Class.Equals(TEXT("None")) && !Asset.Class.Equals(TEXT("AthenaDanceItemDefinition")))
    {
        return false;
    }
    const FString Name = Asset.Name.ToLower();
    const FString Path = Asset.Path.ToLower();
    return !Name.StartsWith(TEXT("emoji_"), ESearchCase::CaseSensitive) && !Name.Contains(TEXT("placeholder"), ESearchCase::CaseSensitive)
        && !Path.Contains(TEXT("/emoji/"), ESearchCase::CaseSensitive) && !Path.Contains(TEXT("/consumableemotes/"), ESearchCase::CaseSensitive);
}

// The same for a loaded emote, by its class: an AthenaDanceItemDefinition that isn't an emoticon.
static bool IsDance(UFortMontageItemDefinitionBase* Emote)
{
    UClass* DanceClass = UAthenaDanceItemDefinition::StaticClass();
    UClass* EmojiClass = UAthenaEmojiItemDefinition::StaticClass();
    if (!Emote || (DanceClass && !Emote->IsA(DanceClass)) || (EmojiClass && Emote->IsA(EmojiClass)))
    {
        return false;
    }
    return IsDanceAsset({ Emote->GetPathName(), Emote->GetName(), Emote->GetClass()->GetName() });
}

// The dances the asset manager lists ("AthenaDance", which takes the emoticons too), and those already loaded (any a
// player has played) it doesn't.
static TArray<FCheatAsset> EmoteAssets()
{
    TArray<FCheatAsset> Emotes = ListAssets({ L"AthenaDance" });
    Emotes.RemoveAll([](const FCheatAsset& Asset) { return !IsDanceAsset(Asset); });
    if (!UFortMontageItemDefinitionBase::StaticClass())
    {
        return Emotes;
    }
    for (TObjectIterator<UFortMontageItemDefinitionBase> It(static_cast<EObjectFlags>(RF_ClassDefaultObject | RF_ArchetypeObject)); It; ++It)
    {
        const FString Path = It->GetPathName();
        const bool bListed = Emotes.ContainsByPredicate([&Path](const FCheatAsset& Asset) { return Asset.Path.Equals(Path, ESearchCase::IgnoreCase); });
        if (!bListed && Path.StartsWith(TEXT("/Game/"), ESearchCase::CaseSensitive) && IsDance(*It))
        {
            Emotes.Add({ Path, It->GetName() });
        }
    }
    return Emotes;
}
namespace
{

    // ---- SetMaxHealth and Speed (#155) --------------------------------------------------------------------------------

    // "cheat setmaxhealth": the maximum a player asked for, and the one their pawn had of its own.
    struct FMaxHealth
    {
        TWeakObjectPtr<AFortPlayerController> Player;
        TWeakObjectPtr<AFortPawn> Pawn;
        float Wanted = 0.0f;
        float Own = 0.0f;
        // MaxHealth's change on the ability system of the pawn's health set (KeepMaxHealth).
        FAttributeChangeBinding Change;
    };
}

static TArray<FMaxHealth> MaxHealths;

static FMaxHealth* FindMaxHealth(const AFortPlayerController* PlayerController)
{
    auto Found = MaxHealths.FindByPredicate([PlayerController](const FMaxHealth& Entry) { return Entry.Player.Get() == PlayerController; });
    return Found;
}

// Brings the pawn's MaxHealth to Wanted through its SetMaxHealth, which sets the attribute's base value. Effects on it
// (Save the World's hero and perks add to it) make its value Scale * base + Add: a second base measures them, and
// the base that gives Wanted goes on. An effect that overrides it (Battle Royale's GE_Map_Athena_Vitality_Health
// holds it at 100, #155) leaves no base that gets there: its current value is then set outright, and kept so
// (KeepMaxHealth). The maximum it has afterwards, or nullopt.
static TOptional<float> ApplyMaxHealth(AFortPawn* Pawn, float Wanted)
{
    if (!AFortPawn::FindStaticFunction_SetMaxHealth())
    {
        return {};
    }
    Pawn->SetMaxHealth(Wanted);
    float Got = Pawn->GetMaxHealth();
    if (FMath::Abs(Got - Wanted) > 0.5f)
    {
        const float Probe = Wanted * 2.0f;
        Pawn->SetMaxHealth(Probe);
        const float Scale = (Pawn->GetMaxHealth() - Got) / (Probe - Wanted);
        Pawn->SetMaxHealth(Scale > 0.01f ? FMath::Max(1.0f, Wanted + (Wanted - Got) / Scale) : Wanted);
        Got = Pawn->GetMaxHealth();
    }
    if (FMath::Abs(Got - Wanted) > 0.5f && Pawn->ForceMaxHealth(Wanted))
    {
        Got = Pawn->GetMaxHealth();
    }
    // Health's clamp follows the maximum it got either way, so the pawn can be healed to it (#155).
    Pawn->ForceMaxHealth(Got);
    return Got;
}

// A possessed pawn gets the maximum again, and its health with it: Possess has just reset its attributes to the hero's
// (ResetGameplayAttributes), which puts MaxHealth's base back (CoreV2 #165: Battle Royale's drop from the aircraft
// possesses a new pawn, and the maximum was gone after it).
static bool BindMaxHealth(FMaxHealth& Entry);

static void ReapplyMaxHealth(FMaxHealth& Entry, AFortPawn* Pawn)
{
    Entry.Pawn = Pawn;
    BindMaxHealth(Entry);
    const float Current = Pawn->GetMaxHealth();
    if (FMath::Abs(Current - Entry.Wanted) > 0.5f && Current > 0.0f)
    {
        Entry.Own = Current;
    }
    if (const TOptional<float> Got = ApplyMaxHealth(Pawn, Entry.Wanted))
    {
        Pawn->SetHealth(Got.GetValue());
        UE_LOG(LogFortCheats, Log, TEXT("SetMaxHealth: %s's new pawn %s has %.0f maximum health"), *GetNameSafe(Entry.Player.Get()), *GetNameSafe(Pawn), Got.GetValue());
    }
}

// The pawn that has the maximum keeps it: an effect on MaxHealth that changes (or an override that held it) works its
// value out again, which goes back to the one asked. A new pawn gets it when it is possessed (ReapplyMaxHealth).
static void KeepMaxHealth(FMaxHealth& Entry)
{
    AFortPlayerController* PlayerController = Entry.Player.Get();
    AFortPawn* Pawn = PlayerController ? static_cast<AFortPawn*>(PlayerController->MyFortPawn) : nullptr;
    // The pawn a possession has them play is another player's: it keeps its own maximum.
    if (Pawn && Pawn == Entry.Pawn.Get() && !Pawn->IsDead() && !UFortCheatManager::IsInPossession(PlayerController))
    {
        Pawn->ForceMaxHealth(Entry.Wanted);
    }
}
namespace
{

    // "cheat setmaxshield" (#155): the maximum shield a player asked for, and the one their pawn had of its own. Shield
    // has no setter of its own: Battle Royale's GE_Map_Athena_Vitality_Health overrides it to 100 and Save the World's
    // hero effects add to it, so its current value is set outright, as maxhealth does past the override, and kept so.
    struct FMaxShield
    {
        TWeakObjectPtr<AFortPlayerController> Player;
        TWeakObjectPtr<AFortPawn> Pawn;
        float Wanted = 0.0f;
        float Own = 0.0f;
        // Shield's change on the ability system of the pawn's health set (KeepMaxShield).
        FAttributeChangeBinding Change;
    };
}

static TArray<FMaxShield> MaxShields;

static FMaxShield* FindMaxShield(const AFortPlayerController* PlayerController)
{
    auto Found = MaxShields.FindByPredicate([PlayerController](const FMaxShield& Entry) { return Entry.Player.Get() == PlayerController; });
    return Found;
}

// A possessed pawn gets the maximum shield again, once Possess has reset its attributes to the hero's (#165). A new
// pawn's own maximum is what reset gives back.
static bool BindMaxShield(FMaxShield& Entry);

static void ReapplyMaxShield(FMaxShield& Entry, AFortPawn* Pawn)
{
    Entry.Pawn = Pawn;
    BindMaxShield(Entry);
    const float Current = Pawn->GetMaxShield();
    if (FMath::Abs(Current - Entry.Wanted) > 0.5f)
    {
        Entry.Own = Current;
    }
    Pawn->ForceMaxShield(Entry.Wanted);
    UE_LOG(LogFortCheats, Log, TEXT("SetMaxShield: %s's new pawn %s gets %.0f maximum shield"), *GetNameSafe(Entry.Player.Get()), *GetNameSafe(Pawn), Entry.Wanted);
}

// An effect on Shield that works its value out again (the pawn's starting effects) is set back to the maximum asked
// for, on the pawn that was given it.
static void KeepMaxShield(FMaxShield& Entry)
{
    AFortPlayerController* PlayerController = Entry.Player.Get();
    AFortPawn* Pawn = PlayerController ? static_cast<AFortPawn*>(PlayerController->MyFortPawn) : nullptr;
    if (Pawn && Pawn == Entry.Pawn.Get() && !Pawn->IsDead() && !UFortCheatManager::IsInPossession(PlayerController))
    {
        Pawn->ForceMaxShield(Entry.Wanted);
    }
}
namespace
{

    // "cheat speed" on a pawn that moves at its movement set's speeds (Save the World): the multiplier Core keeps on
    // whatever pawn the player has.
    struct FSpeedPlayer
    {
        TWeakObjectPtr<AFortPlayerController> Player;
        TWeakObjectPtr<AFortPawn> Pawn;
        float Multiplier = 1.0f;
        // The speed is Epic's AFortPawn::SetMovementSpeedMultiplier (#677), not the movement set's scaling.
        bool bNative = false;
    };
}

static TArray<FSpeedPlayer> SpeedPlayers;

// The movement set's SpeedMultiplier, through Epic's setter. Both sides multiply the pawn's speed by it (14.40
// AFortPlayerPawnAthena::GetMovementSpeed 0x2B051E0) and it replicates, but the server's set also makes it the pawn's and
// its weapon's CustomTimeDilation (UFortMovementSet::PreAttributeChange 0x22E6210). The owning client only follows that
// while an effect holds the attribute (OnRep_SpeedMultiplier 0x22DE400 leaves a player's own pawn alone, its ability system
// replicates Mixed), so its moves come at normal time. The server then expected Multiplier times as much time from them:
// UFortMovementComp_Character::ProcessClientTimeStampForTimeDiscrepancy (0x28CFB50) takes a falling pawn a second behind
// for a stalled one and moves it on by itself, down to the ground (#1239), and a forced position update after a hitch put
// the client's clock Multiplier times too far ahead ("TimeStamp expired"). So the server's dilation goes back.
static void SetPlayerSpeedMultiplier(AFortPawn* Pawn, float Multiplier)
{
    UFortMovementSet* const Set = Pawn->MovementSet;
    const bool bHasEffect = Set && UFortMovementSet::HasSpeedMultiplier()
        && FMath::Abs(static_cast<float>(Set->SpeedMultiplier.CurrentValue) - static_cast<float>(Set->SpeedMultiplier.BaseValue)) > 0.001f;
    AFortWeapon* const Weapon = Pawn->CurrentWeapon;
    const float PawnDilation = Pawn->CustomTimeDilation;
    const float WeaponDilation = Weapon ? static_cast<float>(Weapon->CustomTimeDilation) : 1.0f;
    Pawn->SetMovementSpeedMultiplier(Multiplier);
    // With an effect on the attribute the owning client dilates its pawn too.
    if (bHasEffect)
    {
        return;
    }
    Pawn->CustomTimeDilation = PawnDilation;
    if (Weapon)
    {
        Weapon->CustomTimeDilation = WeaponDilation;
    }
}

static void KeepSpeed(FSpeedPlayer& Entry)
{
    AFortPlayerController* PlayerController = Entry.Player.Get();
    AFortPawn* Pawn = PlayerController ? static_cast<AFortPawn*>(PlayerController->MyFortPawn) : nullptr;
    if (Entry.bNative)
    {
        if (Pawn && Pawn != Entry.Pawn.Get() && !Pawn->IsDead())
        {
            Entry.Pawn = Pawn;
            SetPlayerSpeedMultiplier(Pawn, Entry.Multiplier);
        }
    }
    else if (Pawn && Pawn != Entry.Pawn.Get() && !Pawn->IsDead() && Pawn->MovesWithMovementSet())
    {
        // The set is the player state's, which the old pawn (still dying) scaled: it gives the set back first, so
        // the new pawn scales the player's own speeds and the old one's end doesn't undo them later.
        if (AFortPawn* OldPawn = Entry.Pawn.Get())
        {
            OldPawn->SetCheatSpeedMultiplier(1.0f);
        }
        Entry.Pawn = Pawn;
        Pawn->SetCheatSpeedMultiplier(Entry.Multiplier);
    }
}

// A Battle Royale pawn moves at the RunSpeed multiplier its ability system has (Core's move speed effects): the
// owning client works it out the same way (StartSpeedView), so the two move it alike.
static void KeepRowSpeed(FAttributeBoost& Boost)
{
    AFortPlayerController* PlayerController = Boost.Player.Get();
    AFortPawn* Pawn = PlayerController ? static_cast<AFortPawn*>(PlayerController->MyFortPawn) : nullptr;
    if (!Pawn || Pawn->MovesWithMovementSet())
    {
        return;
    }
    const TOptional<float> Multiplier = CurrentBoostMultiplier(BoostAbilitySystem(PlayerController, MoveSpeedStages[0]), MoveSpeedStages[0]);
    if (Multiplier && Multiplier.GetValue() > 0.01f && FMath::Abs(Multiplier.GetValue() - Pawn->GetCheatSpeedMultiplier()) > 0.001f)
    {
        Pawn->SetCheatSpeedMultiplier(Multiplier.GetValue());
    }
}

// The maximum health and shield hold on the pawn Possess gave them to (UFortCheatManager::ReapplyMaxHealthAndShield):
// any effect on the attribute works its value out again from the aggregator, which InternalUpdateNumericalAttribute
// broadcasts. The binding is on the ability system the pawn's health set is on.
static bool BindMaxHealth(FMaxHealth& Entry)
{
    AFortPawn* Pawn = Entry.Pawn.Get();
    UAbilitySystemComponent* AbilitySystem = Pawn ? AbilitySystemWithSet(Pawn, static_cast<UFortHealthSet*>(Pawn->HealthSet)) : nullptr;
    return BindAttributeChange(Entry.Change, Entry.Player.Get(), AbilitySystem, HealthSetAttribute(L"MaxHealth"));
}

static bool BindMaxShield(FMaxShield& Entry)
{
    AFortPawn* Pawn = Entry.Pawn.Get();
    UAbilitySystemComponent* AbilitySystem = Pawn && UFortHealthSet::HasShield() ? AbilitySystemWithSet(Pawn, static_cast<UFortHealthSet*>(Pawn->HealthSet)) : nullptr;
    return BindAttributeChange(Entry.Change, Entry.Player.Get(), AbilitySystem, HealthSetAttribute(L"Shield"));
}

// Battle Royale's speed follows the RunSpeed multiplier any effect gives, as the owning client does (StartSpeedView):
// RunSpeed's change on the ability system Core's speed effects are on.
static bool BindRowSpeed(FAttributeBoost& Boost)
{
    AFortPlayerController* PlayerController = Boost.Player.Get();
    return BindAttributeChange(Boost.RunSpeedChange, PlayerController, BoostAbilitySystem(PlayerController, MoveSpeedStages[0]), BoostAttribute(MoveSpeedStages[0]));
}

static void KeepChangedAttributes()
{
    TArray<TWeakObjectPtr<AFortPlayerController>> PendingChangedAttributePlayers;
    Swap(PendingChangedAttributePlayers, ChangedAttributePlayers);
    for (const TWeakObjectPtr<AFortPlayerController>& Changed : PendingChangedAttributePlayers)
    {
        AFortPlayerController* PlayerController = Changed.Get();
        if (!PlayerController)
        {
            continue;
        }
        if (FMaxHealth* Entry = FindMaxHealth(PlayerController))
        {
            KeepMaxHealth(*Entry);
        }
        if (FMaxShield* Entry = FindMaxShield(PlayerController))
        {
            KeepMaxShield(*Entry);
        }
        if (FAttributeBoost* Boost = FindBoost(PlayerController, MoveSpeedBoost))
        {
            KeepRowSpeed(*Boost);
        }
    }
}

static void ForgetPlayersWhoLeft()
{
    InfiniteMagPlayers.RemoveAll([](const TWeakObjectPtr<AFortPlayerController>& Known) { return !Known.Get(); });
    UnbindInfiniteMag(nullptr);
    InfiniteConsumablesPlayers.RemoveAll([](const TWeakObjectPtr<AFortPlayerController>& Known) { return !Known.Get(); });
    AttributeBoosts.RemoveAll([](FAttributeBoost& Boost)
    {
        if (Boost.Player.Get())
        {
            return false;
        }
        UnbindAttributeChange(Boost.RunSpeedChange);
        return true;
    });
    MaxHealths.RemoveAll([](FMaxHealth& Entry)
    {
        if (Entry.Player.Get())
        {
            return false;
        }
        UnbindAttributeChange(Entry.Change);
        return true;
    });
    MaxShields.RemoveAll([](FMaxShield& Entry)
    {
        if (Entry.Player.Get())
        {
            return false;
        }
        UnbindAttributeChange(Entry.Change);
        return true;
    });
    SpeedPlayers.RemoveAll([](const FSpeedPlayer& Entry) { return !Entry.Player.Get(); });
}

// What TickWeaponCheats still has to do every frame: the cheats whose notices aren't bound.
static bool HasUnboundWeaponCheats()
{
    const bool bMagazines = InfiniteMagPlayers.ContainsByPredicate([](const TWeakObjectPtr<AFortPlayerController>& Known) { return !FindInfiniteMagBinding(Known.Get()); });
    const bool bRowSpeeds = AttributeBoosts.ContainsByPredicate([](const FAttributeBoost& Boost) { return Boost.Kind == &MoveSpeedBoost && !Boost.RunSpeedChange.IsBound(); });
    const bool bMaxHealths = MaxHealths.ContainsByPredicate([](const FMaxHealth& Entry) { return !Entry.Change.IsBound(); });
    const bool bMaxShields = MaxShields.ContainsByPredicate([](const FMaxShield& Entry) { return !Entry.Change.IsBound(); });
    return bMagazines || bRowSpeeds || bMaxHealths || bMaxShields;
}

// The fallback, every frame on the game thread, for what the game's notices can't drive here: infinitemag where the
// pawn's and weapon's delegates (or Core's natives for them) aren't there, and a maximum health or shield or Battle
// Royale speed whose attribute change Core couldn't bind (the build's RegisterGameplayAttributeEvent not found, or
// Core can't bind native delegates). The rest runs from the game's own broadcasts: QueueMagazineFill and
// OnKeptAttributeChanged. A respawned pawn gets the effects and the speed again when the controller possesses it
// (UFortCheatManager::ReapplyBoosts). Nothing is hooked.
static void TickWeaponCheats()
{
    ForgetPlayersWhoLeft();
    for (const TWeakObjectPtr<AFortPlayerController>& Known : InfiniteMagPlayers)
    {
        if (!FindInfiniteMagBinding(Known.Get()))
        {
            FillMagazine(Known.Get());
        }
    }
    for (FAttributeBoost& Boost : AttributeBoosts)
    {
        if (Boost.Kind == &MoveSpeedBoost && !Boost.RunSpeedChange.IsBound())
        {
            KeepRowSpeed(Boost);
        }
    }
    for (FMaxHealth& Entry : MaxHealths)
    {
        if (!Entry.Change.IsBound())
        {
            KeepMaxHealth(Entry);
        }
    }
    for (FMaxShield& Entry : MaxShields)
    {
        if (!Entry.Change.IsBound())
        {
            KeepMaxShield(Entry);
        }
    }
    bTickingWeaponCheats = HasUnboundWeaponCheats() && GameThread::Enqueue(&TickWeaponCheats);
}

// Starts the fallback where one of the weapon cheats has a notice it couldn't bind.
static void StartWeaponCheatTick()
{
    if (!bTickingWeaponCheats && HasUnboundWeaponCheats())
    {
        bTickingWeaponCheats = GameThread::Enqueue(&TickWeaponCheats);
    }
}
#endif

void UFortCheatManager::ReapplyBoosts(AFortPlayerController* PlayerController)
{
#if WITH_SERVER_CODE
    // The pawn the controller possessed (a respawn, Battle Royale's drop from the aircraft, a disguise and its end) gets the
    // player's cheats again. They used to wait for a frame task to see the new pawn; Possess is where the pawn changes,
    // as Epic's later AController::OnPossess is. It runs on the next tick (Epic's FTimerManager::SetTimerForNextTick), as
    // the frame task did: Possess is still setting the pawn up (the hero, the attribute reset, the starting items and the
    // hero kit) when it gets here.
    // A disguise or possession the controller is in sees whether this possession (a respawn) ended it.
    OnPossessedForDisguises(PlayerController);
    const auto IsPlayers = [PlayerController](const auto& Entry) { return Entry.Player.Get() == PlayerController; };
    if (!PlayerController || (!AttributeBoosts.ContainsByPredicate(IsPlayers) && !SpeedPlayers.ContainsByPredicate(IsPlayers)
            && !HasNoCooldown(PlayerController)))
    {
        return;
    }
    GameThread::Enqueue([Player = TWeakObjectPtr<AFortPlayerController>(PlayerController)]()
    {
        ForgetPlayersWhoLeft();
        AFortPlayerController* const Controller = Player.Get();
        if (!Controller)
        {
            return;
        }
        // firerate, weapondamage, infinitemag's ammo saving and Battle Royale's speed: their effects on the new pawn's
        // ability system, unless the old one is still its own (the player state's), and the row speed they give.
        for (FAttributeBoost& Boost : AttributeBoosts)
        {
            if (Boost.Player.Get() == Controller)
            {
                KeepBoost(Boost);
                if (Boost.Kind == &MoveSpeedBoost)
                {
                    BindRowSpeed(Boost);
                    KeepRowSpeed(Boost);
                }
            }
        }
        // infinitemag: the new pawn's weapon equips and its weapons' ammo changes top the magazine up.
        if (HasInfiniteMag(Controller))
        {
            BindInfiniteMag(Controller);
            QueueMagazineFill(Controller);
        }
        StartWeaponCheatTick();
        // Save the World's speed: the movement set's speeds for the new pawn.
        for (FSpeedPlayer& Entry : SpeedPlayers)
        {
            if (Entry.Player.Get() == Controller)
            {
                KeepSpeed(Entry);
            }
        }
        // nocooldown: the gadgets a respawn's hero kit gives start full, and the new pawn's ability system (where it has
        // its own) takes its cooldowns off as they are added.
        if (HasNoCooldown(Controller))
        {
            RechargeGadgets(Controller);
            BindCooldownRemoval(Controller);
        }
    });
#endif
}

void UFortCheatManager::InfiniteMag(const FString& Arguments)
{
#if WITH_SERVER_CODE
    const TArray<FString> Words = SplitWords(Arguments);
    const FString Word = Words.Num() == 0 ? FString() : Words[0].ToLower();
    if (Words.Num() > 1 || (!Word.IsEmpty() && !Word.Equals(TEXT("on")) && !Word.Equals(TEXT("off"))))
    {
        Reply(TEXT("Usage: infinitemag [on | off], your magazine never empties so you never reload; without on or off it toggles"));
        return;
    }
    AFortPlayerController* PlayerController = GetPlayerController();
    if (!PlayerController)
    {
        return;
    }

    const bool bEnable = Word.IsEmpty() ? !HasInfiniteMag(PlayerController) : Word.Equals(TEXT("on"));
    InfiniteMagPlayers.RemoveAll([PlayerController](const TWeakObjectPtr<AFortPlayerController>& Known) { return !Known.Get() || Known.Get() == PlayerController; });
    if (bEnable)
    {
        InfiniteMagPlayers.Emplace(PlayerController);
    }
    // The game's own flag (replicated): the reserve never runs out, and the player's client knows to keep its own count
    // of the magazine full while the server's is (StartInfiniteMagazineView). "infiniteammo" keeps it on by itself.
    UpdateInfiniteAmmoFlag(PlayerController);
    // The game's own ammo saving, at a chance over 1, so a shot takes no round on the server or the client (#155); kept
    // through respawns like firerate's effects.
    if (FAttributeBoost* AmmoSave = FindBoost(PlayerController, AmmoSaveBoost))
    {
        RemoveBoostEffects(*AmmoSave);
        AttributeBoosts.RemoveAll([AmmoSave](const FAttributeBoost& Boost) { return &Boost == AmmoSave; });
    }
    if (!bEnable)
    {
        UnbindInfiniteMag(PlayerController);
        Reply(TEXT("Infinite magazine OFF: your shots use up the magazine again"));
        return;
    }
    FAttributeBoost AmmoSave;
    AmmoSave.Kind = &AmmoSaveBoost;
    AmmoSave.Player = PlayerController;
    AmmoSave.Multiplier = InfiniteMagAmmoSaveChance;
    const TValueOrError<FBoostResult, FString> SaveResult = ApplyBoost(AmmoSave);
    if (SaveResult.HasError())
    {
        // Without it (no pawn yet, or a build without the effect) the magazine is still topped up every frame; a new
        // pawn tries again.
        UE_LOG(LogFortCheats, Warning, TEXT("InfiniteMag: %s's ammo saving: %s"), *GetNameSafe(PlayerController), *SaveResult.GetError());
    }
    AttributeBoosts.Add(MoveTemp(AmmoSave));
    FillMagazine(PlayerController);
    // The top-up from then on comes with the game's own notices of a weapon equipped or its ammo changed; without them,
    // every frame.
    const bool bBound = BindInfiniteMag(PlayerController);
    StartWeaponCheatTick();
    UE_LOG(LogFortCheats, Log, TEXT("InfiniteMag: %s on (%s)"), *GetNameSafe(PlayerController),
        bBound ? TEXT("the magazine is topped up as a weapon is equipped or its ammo changes") : TEXT("the magazine is topped up every frame"));
    Reply(TEXT("Infinite magazine ON: your weapon stays loaded and never needs a reload (infinitemag off: normal again)"));
#endif
}

DEFINE_FUNCTION(UFortCheatManager::execHandleInfiniteMagWeaponEquipped)
{
    P_FINISH;
    P_NATIVE_BEGIN;
#if WITH_SERVER_CODE
    // Context: the cheat manager of the player whose pawn's OnWeaponEquippedDelegate it is.
    QueueMagazineFill(static_cast<UFortCheatManager*>(Context)->GetPlayerController());
#endif
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execHandleInfiniteMagAmmoChanged)
{
    P_FINISH;
    P_NATIVE_BEGIN;
#if WITH_SERVER_CODE
    // Context: the cheat manager of the player whose weapon's OnLocalAmmoChanged it is. ModAmmo is still running.
    QueueMagazineFill(static_cast<UFortCheatManager*>(Context)->GetPlayerController());
#endif
    P_NATIVE_END;
}

void UFortCheatManager::UnlimitedHealth(const FString& Arguments)
{
#if WITH_SERVER_CODE
    // The game's ToggleUnlimitedHealth flips the flag without a word; this sets it and says so (#155).
    const TArray<FString> Words = SplitWords(Arguments);
    const FString Word = Words.Num() == 0 ? FString() : Words[0].ToLower();
    if (Words.Num() > 1 || (!Word.IsEmpty() && !Word.Equals(TEXT("on")) && !Word.Equals(TEXT("off"))))
    {
        Reply(TEXT("Usage: unlimitedhealth [on | off], nothing can hurt you; without on or off it toggles"));
        return;
    }
    if (!HasUnlimitedHealthFlag())
    {
        Reply(TEXT("This build's cheat manager has no bUnlimitedHealth"));
        return;
    }
    const bool bEnable = Word.IsEmpty() ? !bUnlimitedHealth : Word.Equals(TEXT("on"));
    bUnlimitedHealth = bEnable;
    UE_LOG(LogFortCheats, Log, TEXT("UnlimitedHealth: %s %s"), *GetNameSafe(GetPlayerController()), bEnable ? TEXT("on") : TEXT("off"));
    Reply(bEnable ? TEXT("Unlimited health ON: nothing can hurt you (unlimitedhealth off: normal again)")
                  : TEXT("Unlimited health OFF: you can be hurt again"));
#endif
}

void UFortCheatManager::Repair(const FString& Arguments)
{
#if WITH_SERVER_CODE
    const TArray<FString> Words = SplitWords(Arguments);
    const bool bAll = Words.Num() == 1 && Words[0].ToLower().Equals(TEXT("all"));
    if (Words.Num() > 1 || (Words.Num() > 0 && !bAll))
    {
        Reply(TEXT("Usage: repair [all], your weapon (or with all, every item that wears out) back to full durability"));
        return;
    }
    AFortPlayerController* PlayerController = GetPlayerController();
    AFortInventory* Inventory = PlayerController ? static_cast<AFortInventory*>(PlayerController->WorldInventory) : nullptr;
    if (!Inventory)
    {
        Reply(TEXT("Repair needs your inventory, which you don't have yet"));
        return;
    }

    TArray<UFortWorldItem*> Items;
    if (bAll)
    {
        FFortItemList& ItemList = Inventory->Inventory;
        TArray<UFortWorldItem*>& Instances = ItemList.ItemInstances;
        for (int32_t Index = 0; Index < Instances.Num(); ++Index)
        {
            if (Instances[Index])
            {
                Items.Add(Instances[Index]);
            }
        }
    }
    else
    {
        AFortPawn* Pawn = PlayerController->MyFortPawn;
        AFortWeapon* Weapon = Pawn ? static_cast<AFortWeapon*>(Pawn->CurrentWeapon) : nullptr;
        UFortWorldItem* WorldItem = Weapon ? Inventory->FindWorldItem(static_cast<FGuid&>(Weapon->ItemEntryGuid)) : nullptr;
        if (!WorldItem)
        {
            Reply(TEXT("You have no weapon from your inventory in your hands (repair all: everything you carry)"));
            return;
        }
        Items.Add(WorldItem);
    }

    // Each one through ModDurability with its full durability forced: the world item's own SetDurability, as the game's
    // wear does, and the replicated entry the client's inventory shows.
    int32_t Repaired = 0;
    int32_t Durable = 0;
    FFortItemList& ItemList = Inventory->Inventory;
    for (UFortWorldItem* WorldItem : Items)
    {
        UFortWorldItemDefinition* ItemDefinition = Cast<UFortWorldItemDefinition>(WorldItem->GetItemDefinitionBP());
        if (!ItemDefinition || !WorldItem->HasDurability())
        {
            continue;
        }
        ++Durable;
        FFortItemEntry& ItemEntry = WorldItem->ItemEntry;
        const float MaxDurability = ItemDefinition->GetMaxDurability(WorldItem->GetLevel());
        if (!(MaxDurability > 0.0f) || ItemEntry.Durability >= MaxDurability)
        {
            continue;
        }
        const FGuid ItemGuid = ItemEntry.ItemGuid;
        if (!PlayerController->ModDurability(ItemGuid, MaxDurability, true))
        {
            continue;
        }
        if (FFortItemEntry* ReplicatedEntry = ItemList.FindReplicatedEntry(ItemGuid))
        {
            ReplicatedEntry->Durability = static_cast<float>(ItemEntry.Durability);
            ItemList.MarkItemDirty(*ReplicatedEntry);
        }
        ++Repaired;
    }
    if (Repaired > 0)
    {
        Inventory->HandleInventoryLocalUpdate();
    }
    UE_LOG(LogFortCheats, Log, TEXT("Repair: %s, %d of %d items that wear out repaired"), *GetNameSafe(PlayerController), Repaired, Durable);
    if (!bAll)
    {
        Reply(Durable == 0 ? TEXT("Your weapon doesn't wear out")
            : Repaired > 0 ? TEXT("Your weapon is back to full durability")
                           : TEXT("Your weapon is already at full durability"));
        return;
    }
    Reply(Durable == 0 ? FString(TEXT("You carry nothing that wears out"))
                       : FString::Printf(TEXT("Repaired %d item%s to full durability (%d already were)"), Repaired, Repaired == 1 ? TEXT("") : TEXT("s"), Durable - Repaired));
#endif
}

#if WITH_SERVER_CODE
// "firerate" and "weapondamage": a multiplier (Max at most) or reset for the player, as the reply to send.
static FString RunBoostCommand(AFortPlayerController* PlayerController, const FBoostKind& Kind, const FString& Command, const FString& Arguments, float Max,
    const wchar_t* Example, const wchar_t* ResetReply)
{
    ForgetPlayersWhoLeft();
    const TArray<FString> Words = SplitWords(Arguments);
    const FString Word = Words.Num() == 1 ? Words[0].ToLower() : FString();
    const bool bReset = Word.Equals(TEXT("reset")) || Word.Equals(TEXT("off"));
    const TOptional<float> Multiplier = !Word.IsEmpty() && !bReset ? ParseMultiplier(Word, Max) : TOptional<float>();
    FAttributeBoost* Existing = FindBoost(PlayerController, Kind);
    const FString Usage = FString::Printf(TEXT("Usage: %s <multiplier 0.05-%.0f | reset>, %s; reset puts it back"), *Command, Max, Example);
    if (!bReset && !Multiplier)
    {
        return Existing ? FString::Printf(TEXT("Your %s is %.2fx. %s"), Kind.Name, Existing->Multiplier, *Usage) : Usage;
    }
    if (!PlayerController)
    {
        return FString();
    }

    if (Existing)
    {
        RemoveBoostEffects(*Existing);
        UnbindAttributeChange(Existing->RunSpeedChange);
        AttributeBoosts.RemoveAll([Existing](const FAttributeBoost& Boost) { return &Boost == Existing; });
    }
    if (bReset || Multiplier.GetValue() == 1.0f)
    {
        return FString(ResetReply);
    }

    FAttributeBoost Boost;
    Boost.Kind = &Kind;
    Boost.Player = PlayerController;
    Boost.Multiplier = Multiplier.GetValue();
    const TValueOrError<FBoostResult, FString> Result = ApplyBoost(Boost);
    if (Result.HasError())
    {
        return FString::Printf(TEXT("Can't change your %s: %s"), Kind.Name, *Result.GetError());
    }
    // Kept through respawns by ReapplyBoosts, from Possess.
    AttributeBoosts.Add(MoveTemp(Boost));

    const FBoostResult& Applied = Result.GetValue();
    FString Reply;
    for (int32_t Index = 0; Index < Kind.NumStages && Index < Applied.Multipliers.Num(); ++Index)
    {
        Reply += (Index == 0 ? TEXT("") : TEXT(", ")) + FString(Kind.Stages[Index].What) + TEXT(" ") + FString::FromInt(static_cast<int32_t>(FMath::RoundHalfFromZero(Applied.Multipliers[Index] * 100.0f))) + TEXT("%");
    }
    for (const FString& Note : Applied.Notes)
    {
        Reply += TEXT(" (") + Note + TEXT(")");
    }
    return FString::Printf(TEXT("Your %s is %.2fx what it was: %s of before (%s reset: back to normal)"), Kind.Name, Multiplier.GetValue(), *Reply, *Command);
}
#endif

void UFortCheatManager::FireRate(const FString& Arguments)
{
#if WITH_SERVER_CODE
    const FString Message = RunBoostCommand(GetPlayerController(), FireRateBoost, L"firerate", Arguments, 100.0f,
        L"\"firerate 2\" fires twice as fast as your guns do on their own", L"Your guns fire at their own rate again");
    if (!Message.IsEmpty())
    {
        Reply(Message);
    }
#endif
}

void UFortCheatManager::WeaponDamage(const FString& Arguments)
{
#if WITH_SERVER_CODE
    // No cap of Core's own (#312: it was 100x): how far the game's damage effects stack (MaxBoostEffects) is the limit,
    // and ApplyBoostStage says how far that is when a multiplier goes beyond it.
    const FString Message = RunBoostCommand(GetPlayerController(), WeaponDamageBoost, L"weapondamage", Arguments, 1000000.0f,
        L"\"weapondamage 2\" makes your guns and melee weapons do twice the damage they do on their own", L"Your weapons do their own damage again");
    if (!Message.IsEmpty())
    {
        Reply(Message);
    }
#endif
}

void UFortCheatManager::ReapplyMaxHealthAndShield(AFortPlayerController* PlayerController)
{
#if WITH_SERVER_CODE
    // The maximums are the player's (kept per controller, as the hero the attributes come from is), not the pawn's:
    // every pawn the player is given takes them once its attributes are its hero's again. The pawn a possession has them
    // play is another player's and keeps its own.
    AFortPawn* Pawn = PlayerController ? static_cast<AFortPawn*>(PlayerController->MyFortPawn) : nullptr;
    if (!Pawn || Pawn->IsDead() || IsInPossession(PlayerController))
    {
        return;
    }
    if (FMaxHealth* Entry = FindMaxHealth(PlayerController))
    {
        ReapplyMaxHealth(*Entry, Pawn);
    }
    if (FMaxShield* Entry = FindMaxShield(PlayerController))
    {
        ReapplyMaxShield(*Entry, Pawn);
    }
#endif
}

void UFortCheatManager::MaxHealth(const FString& Arguments)
{
#if WITH_SERVER_CODE
    // #155. Health is UFortHealthSet's Health and MaxHealth on the pawn's ability system; the pawn's own SetMaxHealth
    // and SetHealth set their base values there, which replicate (the HUD's health bar follows).
    constexpr float MaxValue = 1000000.0f;
    const TArray<FString> Words = SplitWords(Arguments);
    const FString Word = Words.Num() == 1 ? Words[0].ToLower() : FString();
    const bool bReset = Word.Equals(TEXT("reset")) || Word.Equals(TEXT("off"));
    wchar_t* End = nullptr;
    const float Value = !Word.IsEmpty() && !bReset ? static_cast<float>(FCString::Strtod(*Word, &End)) : 0.0f;
    if (!bReset && (Word.IsEmpty() || !End || *End != L'\0' || !FMath::IsFinite(Value) || Value < 1.0f || Value > MaxValue))
    {
        AFortPlayerController* PlayerController = GetPlayerController();
        AFortPawn* Pawn = PlayerController ? static_cast<AFortPawn*>(PlayerController->MyFortPawn) : nullptr;
        Reply(FString::Printf(TEXT("%sUsage: maxhealth <1-%d | reset>, \"maxhealth 500\" makes your maximum health 500 and heals you to it"),
            Pawn ? *FString::Printf(TEXT("Your maximum health is %.0f. "), Pawn->GetMaxHealth()) : TEXT(""), static_cast<int32_t>(MaxValue)));
        return;
    }
    AFortPlayerController* PlayerController = GetPlayerController();
    AFortPawn* Pawn = PlayerController ? static_cast<AFortPawn*>(PlayerController->MyFortPawn) : nullptr;
    if (!Pawn || Pawn->IsDead())
    {
        Reply(TEXT("You have no pawn that is alive to change the health of"));
        return;
    }
    if (!AFortPawn::FindStaticFunction_SetMaxHealth() || !AFortPawn::FindStaticFunction_SetHealth())
    {
        Reply(TEXT("MaxHealth needs FortPawn's SetMaxHealth and SetHealth, which this build doesn't have"));
        return;
    }

    FMaxHealth* Existing = FindMaxHealth(PlayerController);
    if (bReset)
    {
        if (!Existing)
        {
            Reply(FString::Printf(TEXT("Your maximum health is your own already (%.0f)"), Pawn->GetMaxHealth()));
            return;
        }
        const float Own = Existing->Own;
        UnbindAttributeChange(Existing->Change);
        MaxHealths.RemoveAt(static_cast<int32_t>(Existing - MaxHealths.GetData()));
        const float Health = Pawn->GetHealth();
        const float Got = ApplyMaxHealth(Pawn, Own).Get(Pawn->GetMaxHealth());
        Pawn->SetHealth(FMath::Min(Health, Got));
        Reply(FString::Printf(TEXT("Your maximum health is your own again: %.0f"), Got));
        return;
    }

    const float Own = Existing ? Existing->Own : Pawn->GetMaxHealth();
    const TOptional<float> Got = ApplyMaxHealth(Pawn, Value);
    if (!Got)
    {
        Reply(TEXT("Your pawn wouldn't take a maximum health"));
        return;
    }
    Pawn->SetHealth(Got.GetValue());
    if (!Existing)
    {
        Existing = &MaxHealths[MaxHealths.Emplace()];
        Existing->Player = PlayerController;
    }
    Existing->Pawn = Pawn;
    Existing->Wanted = Value;
    Existing->Own = Own;
    BindMaxHealth(*Existing);
    StartWeaponCheatTick();
    UE_LOG(LogFortCheats, Log, TEXT("MaxHealth: %s asked for %.0f, has %.0f (own %.0f), health %.0f (%s)"), *GetNameSafe(PlayerController), Value, Got.GetValue(), Own, Pawn->GetHealth(),
        Existing->Change.IsBound() ? TEXT("kept as MaxHealth changes") : TEXT("kept every frame"));
    Reply(FString::Printf(TEXT("Max health set to %.0f, health %.0f/%.0f%s (your own: %.0f; maxhealth reset gives it back)"), Got.GetValue(), Pawn->GetHealth(), Pawn->GetMaxHealth(),
        FMath::Abs(Got.GetValue() - Value) > 0.5f ? TEXT(", the game won't let it go further") : TEXT(""), Own));
#endif
}

void UFortCheatManager::HealthPercent(const FString& Arguments)
{
#if WITH_SERVER_CODE
    // The game's SetHealthPercent (1.9 0x8179C0) sets the health to the pawn's maximum times the fraction and answers
    // nothing; this does the same with the maximum the pawn has now (maxhealth's included, #155) and says what it set.
    // 0 to 1 is a fraction ("0.5"), above 1 a percent ("50").
    const TArray<FString> Words = SplitWords(Arguments);
    FString Word = Words.Num() == 1 ? Words[0] : FString();
    if (!Word.IsEmpty() && Word[Word.Len() - 1] == L'%')
    {
        Word = Word.LeftChop(1);
    }
    wchar_t* End = nullptr;
    const float Value = !Word.IsEmpty() ? static_cast<float>(FCString::Strtod(*Word, &End)) : -1.0f;
    AFortPlayerController* PlayerController = GetPlayerController();
    AFortPawn* Pawn = PlayerController ? static_cast<AFortPawn*>(PlayerController->MyFortPawn) : nullptr;
    if (Word.IsEmpty() || !End || End == *Word || *End != L'\0' || !FMath::IsFinite(Value) || Value < 0.0f || Value > 100.0f)
    {
        Reply(FString::Printf(TEXT("%sUsage: healthpercent <0-100>, \"healthpercent 50\" (or 0.5) puts your health at half your maximum"),
            Pawn ? *FString::Printf(TEXT("Your health is %.0f/%.0f. "), Pawn->GetHealth(), Pawn->GetMaxHealth()) : TEXT("")));
        return;
    }
    if (!Pawn || Pawn->IsDead())
    {
        Reply(TEXT("You have no pawn that is alive to change the health of"));
        return;
    }
    const float Fraction = Value > 1.0f ? Value / 100.0f : Value;
    const float Max = Pawn->GetMaxHealth();
    // At least 1: a pawn at 0 health that isn't dead is stuck between the two.
    if (!AFortPawn::FindStaticFunction_SetHealth())
    {
        Reply(TEXT("HealthPercent needs FortPawn's SetHealth, which this build doesn't have"));
        return;
    }
    Pawn->SetHealth(FMath::Max(1.0f, Max * Fraction));
    Reply(FString::Printf(TEXT("Health set to %.0f/%.0f (%.0f%%)"), Pawn->GetHealth(), Max, Fraction * 100.0f));
#endif
}

void UFortCheatManager::InfiniteDurability(const FString& Arguments)
{
#if WITH_SERVER_CODE
    // The game's ToggleInfiniteDurability flips the controller's replicated bInfiniteDurability and writes the result to
    // the server's own console only (1.9 0x81DD30), so the player saw nothing.
    const TArray<FString> Words = SplitWords(Arguments);
    const FString Word = Words.Num() == 0 ? FString() : Words[0].ToLower();
    if (Words.Num() > 1 || (!Word.IsEmpty() && !Word.Equals(TEXT("on")) && !Word.Equals(TEXT("off"))))
    {
        Reply(TEXT("Usage: infinitedurability [on | off], your items don't wear out; without on or off it toggles"));
        return;
    }
    AFortPlayerController* PlayerController = GetPlayerController();
    if (!PlayerController || !AFortPlayerController::HasInfiniteDurabilityFlag())
    {
        Reply(TEXT("This build has no infinite durability flag"));
        return;
    }
    const bool bEnable = Word.IsEmpty() ? !PlayerController->bInfiniteDurability : Word.Equals(TEXT("on"));
    PlayerController->bInfiniteDurability = bEnable;
    PlayerController->ForceNetUpdate();
    Reply(bEnable ? TEXT("Infinite durability ON: your items don't wear out") : TEXT("Infinite durability OFF: your items wear out again"));
#endif
}

namespace
{
    // The kills "cheat killscore" added to (or took from) the ones the player made, kept so Core's count of the
    // eliminations (AFortGameModeAthena's results, once a second) doesn't put KillScore back.
    struct FKillScoreOffset
    {
        TWeakObjectPtr<AFortPlayerStateAthena> PlayerState;
        int32_t Offset = 0;
    };
}

static TArray<FKillScoreOffset> KillScoreOffsets;

int32_t UFortCheatManager::KillScoreOffset(const AFortPlayerStateAthena* PlayerState)
{
    KillScoreOffsets.RemoveAll([](const FKillScoreOffset& Entry) { return !Entry.PlayerState.Get(); });
    const auto Found = KillScoreOffsets.FindByPredicate([PlayerState](const FKillScoreOffset& Entry) { return Entry.PlayerState.Get() == PlayerState; });
    return Found ? Found->Offset : 0;
}

void UFortCheatManager::KillScore(const FString& Arguments)
{
#if WITH_SERVER_CODE
    // Core-Backend #145: the player's kills, set the way the game keeps them, so what reads them can be tried without
    // eliminating anyone. 1.8 and later keep them in AFortPlayerStateAthena's KillScore (replicated, OnRep_Kills: the
    // HUD's count), with TeamKillScore for the team (SetKillScore); 1.7.2 in Kills, which its death handler adds to.
    // The end-of-match screen and the backend's results read them (GetKills), and the player's later kills add on.
    constexpr int32_t MaxKills = 10000;
    AFortPlayerController* PlayerController = GetPlayerController();
    AFortPlayerStateAthena* PlayerState = PlayerController ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerController->PlayerState))) : nullptr;
    if (!PlayerState)
    {
        Reply(TEXT("killscore is Battle Royale's: you have no Battle Royale player state"));
        return;
    }
    const TArray<FString> Words = SplitWords(Arguments);
    wchar_t* End = nullptr;
    const int32_t Value = Words.Num() == 1 ? FCString::Strtoi(*Words[0], &End, 10) : -1;
    if (Words.Num() != 1 || !End || End == *Words[0] || *End != L'\0' || Value < 0 || Value > MaxKills)
    {
        Reply(FString::Printf(TEXT("You have %d kills. Usage: killscore <0-%d> (\"killscore 10\")"), PlayerState->GetKills(), MaxKills));
        return;
    }
    const int32_t Kills = static_cast<int32_t>(Value);
    if (AFortPlayerStateAthena::CountsKills())
    {
        PlayerState->Kills = Kills;
        PlayerState->ForceNetUpdate();
        Reply(FString::Printf(TEXT("Kills set to %d"), PlayerState->GetKills()));
        return;
    }
    if (!AFortPlayerStateAthena::HasKillScore())
    {
        Reply(TEXT("This build's player state has no KillScore"));
        return;
    }

    const int32_t Change = Kills - PlayerState->GetKills();
    auto Found = KillScoreOffsets.FindByPredicate([PlayerState](const FKillScoreOffset& Entry) { return Entry.PlayerState.Get() == PlayerState; });
    if (!Found)
    {
        KillScoreOffsets.Add({ TWeakObjectPtr<AFortPlayerStateAthena>(PlayerState), Change });
    }
    else
    {
        Found->Offset += Change;
    }
    PlayerState->SetKillScore(Kills);
    UE_LOG(LogFortCheats, Log, TEXT("KillScore: %s has %d kills (%d from cheats)"), *PlayerState->GetPlayerName(), PlayerState->GetKills(), KillScoreOffset(PlayerState));
    Reply(AFortPlayerStateAthena::HasTeamKillScore()
        ? FString::Printf(TEXT("Kills set to %d (your team's: %d)"), PlayerState->GetKills(), static_cast<int32_t>(PlayerState->TeamKillScore))
        : FString::Printf(TEXT("Kills set to %d"), PlayerState->GetKills()));
#endif
}

void UFortCheatManager::InfiniteAmmo(const FString& Arguments)
{
#if WITH_SERVER_CODE
    // The game's ToggleInfiniteAmmo (#155): it flips the controller's replicated bInfiniteAmmo (1.9 0x81DB70, 1.10
    // 0x85BAF0), which GetRemainingAmmo reads (1.9 0x6B5150, 1.10 0x6F2E60: unlimited while it is on), so reloads never
    // run the reserve out; the magazine still empties and reloads, unlike infinitemag. This sets the same flag and says
    // which way it went, and has the HUD show it at once (RefreshAmmoView, #230). On these builds GetRemainingAmmo (3.0
    // 0xC6B8F0) answers 0x7FFFFFFF for every weapon while the flag is on, before it looks at the ammo, so the game's own
    // cheat shows ∞ on the consumables and throwables too, which are weapons that are their own ammo. The flag is one per
    // player and the client draws it, so the server can't keep it to guns.
    const TArray<FString> Words = SplitWords(Arguments);
    const FString Word = Words.Num() == 0 ? FString() : Words[0].ToLower();
    if (Words.Num() > 1 || (!Word.IsEmpty() && !Word.Equals(TEXT("on")) && !Word.Equals(TEXT("off"))))
    {
        Reply(TEXT("Usage: infiniteammo [on | off], reloading never uses up your ammo (the magazine still empties: infinitemag keeps it full); without on or off it toggles"));
        return;
    }
    AFortPlayerController* PlayerController = GetPlayerController();
    if (!PlayerController)
    {
        return;
    }
    if (!AFortPlayerController::HasInfiniteAmmoFlag())
    {
        Reply(TEXT("This build's player controller has no bInfiniteAmmo"));
        return;
    }
    const bool bEnable = Word.IsEmpty() ? !HasInfiniteAmmo(PlayerController) : Word.Equals(TEXT("on"));
    InfiniteAmmoPlayers.RemoveAll([PlayerController](const TWeakObjectPtr<AFortPlayerController>& Known) { return !Known.Get() || Known.Get() == PlayerController; });
    if (bEnable)
    {
        InfiniteAmmoPlayers.Emplace(PlayerController);
    }
    UpdateInfiniteAmmoFlag(PlayerController);
    UE_LOG(LogFortCheats, Log, TEXT("InfiniteAmmo: %s %s"), *GetNameSafe(PlayerController), bEnable ? TEXT("on") : TEXT("off"));
    if (bEnable)
    {
        Reply(ShowsInfiniteConsumables() ? TEXT("Infinite ammo ON: your ammo, throwables and consumables are never used up (infiniteammo off: normal again)")
                                         : TEXT("Infinite ammo ON: reloading never uses up your ammo (infiniteammo off: normal again)"));
    }
    else
    {
        Reply(HasInfiniteMag(PlayerController) ? TEXT("Infinite ammo OFF (infinitemag is still on and keeps your magazine full)")
                                               : TEXT("Infinite ammo OFF: reloading uses up your ammo again"));
    }
#endif
}

void UFortCheatManager::InfiniteConsumables(const FString& Arguments)
{
#if WITH_SERVER_CODE
    // infiniteammo for consumables (#155): while it is on, using a consumable leaves its count as it was. The game spends
    // one through the controller's IFortInventoryOwnerInterface::RemoveInventoryItem (a self-ammo weapon's ammo use, 1.9
    // 0x9629B0 and 1.10 0x9B3D10; an ability's Item cost, 1.9 0x28D370), which Core already implements, and Core's
    // KeepsConsumable turns that removal into nothing: the inventory entry never changes, so the quick bar and the HUD keep
    // the count, and the last one never leaves the inventory or the hand. Drops, deaths and Core's own removals don't go
    // through the game's call, so they still take the item.
    const TArray<FString> Words = SplitWords(Arguments);
    const FString Word = Words.Num() == 0 ? FString() : Words[0].ToLower();
    if (Words.Num() > 1 || (!Word.IsEmpty() && !Word.Equals(TEXT("on")) && !Word.Equals(TEXT("off"))))
    {
        Reply(TEXT("Usage: infiniteconsumables [on | off], using a consumable (potions, medkits, bandages, grenades...) doesn't use it up; without on or off it toggles"));
        return;
    }
    AFortPlayerController* PlayerController = GetPlayerController();
    if (!PlayerController)
    {
        return;
    }
    if (!AFortPlayerController::HasInventoryRemovalHook())
    {
        Reply(TEXT("Infinite consumables needs the inventory's RemoveInventoryItem, which Core didn't find on this build"));
        return;
    }
    const bool bEnable = Word.IsEmpty() ? !HasInfiniteConsumables(PlayerController) : Word.Equals(TEXT("on"));
    InfiniteConsumablesPlayers.RemoveAll([PlayerController](const TWeakObjectPtr<AFortPlayerController>& Known) { return !Known.Get() || Known.Get() == PlayerController; });
    if (bEnable)
    {
        InfiniteConsumablesPlayers.Emplace(PlayerController);
    }
    // The counts stay the real ones (#230). These builds have no flag for it (Epic's later bInfiniteConsumables, beside
    // bInfiniteAmmo in the 21.40 PDB, isn't on any of them), and the HUD writes a consumable's count as a plain number
    // (AthenaEquippedItemWidget's UtilityItemCountChanged), so a count of 0x7FFFFFFF read "2,147,483,647" there and
    // "x2.1B" on its card instead of ∞.
    UE_LOG(LogFortCheats, Log, TEXT("InfiniteConsumables: %s %s"), *GetNameSafe(PlayerController), bEnable ? TEXT("on") : TEXT("off"));
    Reply(bEnable ? TEXT("Infinite consumables ON: using a consumable doesn't use it up (infiniteconsumables off: normal again)")
                  : TEXT("Infinite consumables OFF: consumables are used up again"));
#endif
}

#if WITH_SERVER_CODE
// "cheat infiniteammo" for the consumables and throwables that are their own ammo, where the HUD shows ∞ on them (#1288).
// The weapon's own ammo use asks the flag and takes nothing (15.21 0x2F83C50), but a throwable whose Blueprint takes the
// item itself (GA_Athena_Consumable_ThrowWithTrajectoryAsHeldObjectBGA_Parent, K2_RemoveItemFromPlayerByGuid) asks nobody.
static bool KeepsOwnAmmo(const AFortPlayerController* PlayerController, const UFortItemDefinition* ItemDefinition)
{
    return PlayerController && HasInfiniteAmmo(PlayerController) && ShowsInfiniteConsumables() && IsOwnAmmoWeapon(ItemDefinition);
}
#endif

bool UFortCheatManager::KeepsConsumable(AFortPlayerController* PlayerController, const UFortItemDefinition* ItemDefinition)
{
#if WITH_SERVER_CODE
    return (HasInfiniteConsumables(PlayerController) && IsConsumableItem(ItemDefinition)) || KeepsOwnAmmo(PlayerController, ItemDefinition);
#else
    return false;
#endif
}

bool UFortCheatManager::KeepsConsumable(AFortPlayerController* PlayerController, const FGuid& ItemGuid)
{
#if WITH_SERVER_CODE
    if (!HasInfiniteConsumables(PlayerController) && !(PlayerController && HasInfiniteAmmo(PlayerController)))
    {
        return false;
    }
    AFortInventory* Inventory = PlayerController->WorldInventory;
    UFortWorldItem* WorldItem = Inventory ? Inventory->FindWorldItem(ItemGuid) : nullptr;
    return WorldItem && KeepsConsumable(PlayerController, static_cast<UFortItemDefinition*>(static_cast<FFortItemEntry&>(WorldItem->ItemEntry).ItemDefinition));
#else
    return false;
#endif
}

void UFortCheatManager::BuildWith(const FString& Arguments)
{
#if WITH_SERVER_CODE
    // The game's BuildWith (1.9 0x7F5020) sets CurrentResourceType and CurrentResourceLevel on the controller it runs on,
    // picks the building class of that material and level, and brings the build tool out. None of that replicates, and the
    // client sends the class it picked itself in ServerCreateBuildingActor, so run here alone it only brought the build
    // tool out (the quick bar is the server's) and the pieces stayed as the client had them (#155). The client runs it
    // too now (RunClientBuildWith); here it keeps the server's state the same and answers.
    int32_t Material = -1;
    int32_t Level = -1;
    FString GameArguments;
    if (!ParseBuildWith(Arguments, Material, Level, GameArguments))
    {
        Reply(TEXT("Usage: buildwith <wood | stone | metal> [1-3], the material and level you build with, either or both (\"buildwith metal 3\", \"buildwith 2\")"));
        return;
    }
    AFortPlayerController* PlayerController = GetPlayerController();
    if (!PlayerController)
    {
        return;
    }
    const bool bSelection = AFortPlayerController::HasBuildResourceSelection();
    const int32_t PreviousLevel = bSelection ? static_cast<int32_t>(PlayerController->CurrentResourceLevel) : -1;
    if (!CallGameBuildWith(this, GameArguments))
    {
        Reply(TEXT("This build has no BuildWith cheat"));
        return;
    }

    // The game's BuildWith always sets the material and level it is given. Later builds compile its body out: 6.22
    // (0xF00280), 6.30 (0xF341E0) and 6.31 (0xF3F6C0) only free the string, on the server and in the player's game alike,
    // so nothing changed and the old reply named the old material and "no level 3 pieces" (#469).
    if (bSelection && ((Material >= 0 && static_cast<int32_t>(PlayerController->CurrentResourceType) != Material)
        || (Level >= 0 && static_cast<int32_t>(PlayerController->CurrentResourceLevel) != Level)))
    {
        UE_LOG(LogFortCheats, Log, TEXT("BuildWith: \"%s\" changed nothing for %s: this build's BuildWith is compiled out"), *GameArguments, *GetNameSafe(PlayerController));
        Reply(TEXT("This build's BuildWith cheat is compiled out of the game, on the server and in your game, so it can't change the material or level you build with. "
                   "In Save the World, upgrade a piece by interacting with it; the levels you can upgrade to come from your account's upgrades"));
        return;
    }

    const bool bOtherPlayer = ReplyTo && ReplyTo != PlayerController;
    const wchar_t* const OwnGame = bOtherPlayer ? TEXT(". Their game picks the pieces they place, so those only change when they type it themselves") : TEXT("");
    if (!bSelection)
    {
        if (Level >= 0)
        {
            BuildWithLevels.RemoveAll([PlayerController](const auto& Entry) { return !Entry.Key.Get() || Entry.Key.Get() == PlayerController; });
            BuildWithLevels.Add({ TWeakObjectPtr<AFortPlayerController>(PlayerController), Level });
        }
        Reply(FString::Printf(TEXT("Building with %s%s"), *GameArguments.ToLower(), OwnGame));
        return;
    }

    // A level the game state has no pieces of (Battle Royale has only level 1's) goes back to the one before; the
    // client does the same.
    const bool bLevelKept = KeepBuildableLevel(this, PlayerController, Level, PreviousLevel);
    const int32_t NowMaterial = PlayerController->CurrentResourceType;
    const int32_t NowLevel = PlayerController->CurrentResourceLevel;
    const FString MaterialName = NowMaterial >= 0 && NowMaterial < static_cast<int32_t>(UE_ARRAY_COUNT(BuildMaterialNames)) ? FString(BuildMaterialNames[NowMaterial]).ToLower() : FString::FromInt(NowMaterial);
    UE_LOG(LogFortCheats, Log, TEXT("BuildWith: %s builds with %s at level %d (%s)"), *GetNameSafe(PlayerController), *MaterialName, NowLevel + 1,
        *GetNameSafe(static_cast<UClass*>(PlayerController->CurrentBuildableClass)));
    if (!bLevelKept && Level >= 0)
    {
        BuildWithLevels.RemoveAll([PlayerController](const auto& Entry) { return !Entry.Key.Get() || Entry.Key.Get() == PlayerController; });
        BuildWithLevels.Add({ TWeakObjectPtr<AFortPlayerController>(PlayerController), NowLevel });
    }
    if (bLevelKept)
    {
        Reply(FString::Printf(TEXT("This game has no level %d %s pieces: building with %s at level %d%s"), Level + 1, *MaterialName, *MaterialName, NowLevel + 1, OwnGame));
        return;
    }
    Reply(FString::Printf(TEXT("Building with %s at level %d%s"), *MaterialName, NowLevel + 1, OwnGame));
#endif
}

int32_t UFortCheatManager::BuildWithLevel(const AFortPlayerController* PlayerController)
{
    for (const auto& [Player, Level] : BuildWithLevels)
    {
        if (PlayerController && Player.Get() == PlayerController)
        {
            return Level;
        }
    }
    return -1;
}

void UFortCheatManager::RunClientBuildWith(APlayerController* PlayerController, const FString& Msg)
{
#if !UE_SERVER
    // Another player's "/Name/" can't reach their game: the server answers for it.
    FString Command = Msg;
    FString TargetName;
    if (!PlayerController || SplitCheatTarget(Msg, Command, TargetName))
    {
        return;
    }
    const FString Line = Trim(Command);
    const int32_t NameEnd = Line.IndexOfByPredicate([](wchar_t Char) { return Char == L' ' || Char == L'\t'; });
    if (!(NameEnd == INDEX_NONE ? Line : Line.Left(NameEnd)).ToLower().Equals(TEXT("buildwith")))
    {
        return;
    }
    int32_t Material = -1;
    int32_t Level = -1;
    FString GameArguments;
    if (!ParseBuildWith(NameEnd == INDEX_NONE ? FString() : Line.Mid(NameEnd), Material, Level, GameArguments))
    {
        return;
    }
    if (!PlayerController->CheatManager)
    {
        PlayerController->AddCheats(true);
    }
    UObject* const CheatManagerObject = static_cast<UObject*>(PlayerController->CheatManager);
    AFortPlayerController* const FortPlayerController = Cast<AFortPlayerController>(static_cast<UObject*>(PlayerController));
    const bool bSelection = FortPlayerController && AFortPlayerController::HasBuildResourceSelection();
    const int32_t PreviousLevel = bSelection ? static_cast<int32_t>(FortPlayerController->CurrentResourceLevel) : -1;
    const bool bRan = CallGameBuildWith(CheatManagerObject, GameArguments);
    const bool bLevelKept = bRan && bSelection && KeepBuildableLevel(CheatManagerObject, FortPlayerController, Level, PreviousLevel);
    UE_LOG(LogFortCheats, Log, TEXT("BuildWith: \"%s\" on this client %s%s (cheat manager %s)"), *GameArguments, bRan ? TEXT("ran") : TEXT("couldn't run"),
        bLevelKept ? TEXT(", no pieces of that level") : TEXT(""), *GetNameSafe(CheatManagerObject));
#else
    (void)PlayerController;
    (void)Msg;
#endif
}

void UFortCheatManager::SetHealth(const FString& Arguments)
{
#if WITH_SERVER_CODE
    // PongooDev/Core's SetHealth (#155): the pawn's own SetHealth, which sets Health's base value through its ability
    // system (1.9 0x7DEAD0) and replicates with the health set. Health is clamped to the maximum health (maxhealth
    // raises that).
    const TArray<FString> Words = SplitWords(Arguments);
    wchar_t* End = nullptr;
    const float Value = Words.Num() == 1 ? static_cast<float>(FCString::Strtod(*Words[0], &End)) : -1.0f;
    AFortPlayerController* PlayerController = GetPlayerController();
    AFortPawn* Pawn = PlayerController ? static_cast<AFortPawn*>(PlayerController->MyFortPawn) : nullptr;
    if (Words.Num() != 1 || !End || End == *Words[0] || *End != L'\0' || !FMath::IsFinite(Value) || Value < 1.0f)
    {
        Reply(FString::Printf(TEXT("%sUsage: sethealth <value>, at least 1 and up to your maximum health (\"sethealth 50\")"),
            Pawn ? *FString::Printf(TEXT("Your health is %.0f/%.0f. "), Pawn->GetHealth(), Pawn->GetMaxHealth()) : TEXT("")));
        return;
    }
    if (!Pawn || Pawn->IsDead())
    {
        Reply(TEXT("You have no pawn that is alive to change the health of"));
        return;
    }
    const float Max = Pawn->GetMaxHealth();
    if (!AFortPawn::FindStaticFunction_SetHealth())
    {
        Reply(TEXT("SetHealth needs FortPawn's SetHealth, which this build doesn't have"));
        return;
    }
    Pawn->SetHealth(FMath::Min(Value, Max));
    Reply(FString::Printf(TEXT("Health set to %.0f/%.0f%s"), Pawn->GetHealth(), Max,
        Value > Max + 0.5f ? TEXT(" (your maximum; maxhealth raises it)") : TEXT("")));
#endif
}

void UFortCheatManager::SetShield(const FString& Arguments)
{
#if WITH_SERVER_CODE
    // PongooDev/Core's SetShield (#155): the health set's CurrentShield (Save the World's and Battle Royale's shield), up
    // to the maximum shield (setmaxshield raises that).
    const TArray<FString> Words = SplitWords(Arguments);
    wchar_t* End = nullptr;
    const float Value = Words.Num() == 1 ? static_cast<float>(FCString::Strtod(*Words[0], &End)) : -1.0f;
    AFortPlayerController* PlayerController = GetPlayerController();
    AFortPawn* Pawn = PlayerController ? static_cast<AFortPawn*>(PlayerController->MyFortPawn) : nullptr;
    if (Words.Num() != 1 || !End || End == *Words[0] || *End != L'\0' || !FMath::IsFinite(Value) || Value < 0.0f)
    {
        Reply(FString::Printf(TEXT("%sUsage: setshield <value>, 0 up to your maximum shield (\"setshield 100\")"),
            Pawn ? *FString::Printf(TEXT("Your shield is %.0f/%.0f. "), Pawn->GetShield(), Pawn->GetMaxShield()) : TEXT("")));
        return;
    }
    if (!Pawn || Pawn->IsDead())
    {
        Reply(TEXT("You have no pawn that is alive to change the shield of"));
        return;
    }
    const float Max = Pawn->GetMaxShield();
    if (!Pawn->SetShield(Value))
    {
        Reply(TEXT("This build's health set has no shield"));
        return;
    }
    Reply(FString::Printf(TEXT("Shield set to %.0f/%.0f%s"), Pawn->GetShield(), Max,
        Value > Max + 0.5f ? TEXT(" (your maximum; setmaxshield raises it)") : TEXT("")));
#endif
}

void UFortCheatManager::SetMaxShield(const FString& Arguments)
{
#if WITH_SERVER_CODE
    // PongooDev/Core's SetMaxShield (#155), kept like maxhealth: the health set's Shield is the maximum shield, which
    // Battle Royale's GE_Map_Athena_Vitality_Health overrides to 100 and Save the World's hero effects add to, so its
    // value is set outright (replicated: the HUD's OnRep_Shield) and kept every frame and through respawns until reset.
    constexpr float MaxValue = 1000000.0f;
    const TArray<FString> Words = SplitWords(Arguments);
    const FString Word = Words.Num() == 1 ? Words[0].ToLower() : FString();
    const bool bReset = Word.Equals(TEXT("reset")) || Word.Equals(TEXT("off"));
    wchar_t* End = nullptr;
    const float Value = !Word.IsEmpty() && !bReset ? static_cast<float>(FCString::Strtod(*Word, &End)) : 0.0f;
    AFortPlayerController* PlayerController = GetPlayerController();
    AFortPawn* Pawn = PlayerController ? static_cast<AFortPawn*>(PlayerController->MyFortPawn) : nullptr;
    if (!bReset && (Word.IsEmpty() || !End || End == *Word || *End != L'\0' || !FMath::IsFinite(Value) || Value < 0.0f || Value > MaxValue))
    {
        Reply(FString::Printf(TEXT("%sUsage: setmaxshield <0-%d | reset>, \"setmaxshield 500\" lets your shield go up to 500 (setshield fills it)"),
            Pawn ? *FString::Printf(TEXT("Your shield is %.0f/%.0f. "), Pawn->GetShield(), Pawn->GetMaxShield()) : TEXT(""), static_cast<int32_t>(MaxValue)));
        return;
    }
    if (!Pawn || Pawn->IsDead())
    {
        Reply(TEXT("You have no pawn that is alive to change the shield of"));
        return;
    }
    if (!Pawn->HealthSet || !UFortHealthSet::HasShield())
    {
        Reply(TEXT("This build's health set has no shield"));
        return;
    }

    FMaxShield* Existing = FindMaxShield(PlayerController);
    if (bReset)
    {
        if (!Existing)
        {
            Reply(FString::Printf(TEXT("Your maximum shield is your own already (%.0f)"), Pawn->GetMaxShield()));
            return;
        }
        const float Own = Existing->Own;
        UnbindAttributeChange(Existing->Change);
        MaxShields.RemoveAt(static_cast<int32_t>(Existing - MaxShields.GetData()));
        Pawn->ForceMaxShield(Own);
        Reply(FString::Printf(TEXT("Your maximum shield is your own again: %.0f, shield %.0f"), Pawn->GetMaxShield(), Pawn->GetShield()));
        return;
    }

    const float Own = Existing ? Existing->Own : Pawn->GetMaxShield();
    Pawn->ForceMaxShield(Value);
    if (!Existing)
    {
        Existing = &MaxShields[MaxShields.Emplace()];
        Existing->Player = PlayerController;
    }
    Existing->Pawn = Pawn;
    Existing->Wanted = Value;
    Existing->Own = Own;
    BindMaxShield(*Existing);
    StartWeaponCheatTick();
    UE_LOG(LogFortCheats, Log, TEXT("SetMaxShield: %s asked for %.0f, has %.0f (own %.0f; %s)"), *GetNameSafe(PlayerController), Value, Pawn->GetMaxShield(), Own,
        Existing->Change.IsBound() ? TEXT("kept as Shield changes") : TEXT("kept every frame"));
    Reply(FString::Printf(TEXT("Max shield set to %.0f, shield %.0f/%.0f (your own: %.0f; setmaxshield reset gives it back, setshield fills it)"),
        Value, Pawn->GetShield(), Pawn->GetMaxShield(), Own));
#endif
}

void UFortCheatManager::ClearEquippedItem(const FString& Arguments)
{
#if WITH_SERVER_CODE
    // PongooDev/Core's ClearEquippedItem (#155): the item the player holds leaves their inventory, the way an item whose
    // durability or stack runs out does (AFortPlayerController::HandleItemZeroDurability: the weapon is destroyed as
    // spent, RemoveInventoryItem takes the item off the quick bars and out of the inventory, which replicates, and the
    // pawn equips what it held before).
    if (SplitWords(Arguments).Num() > 0)
    {
        Reply(TEXT("Usage: clearequippeditem, removes the item you are holding from your inventory"));
        return;
    }
    AFortPlayerController* PlayerController = GetPlayerController();
    AFortPawn* Pawn = PlayerController ? static_cast<AFortPawn*>(PlayerController->MyFortPawn) : nullptr;
    AFortWeapon* Weapon = Pawn ? static_cast<AFortWeapon*>(Pawn->CurrentWeapon) : nullptr;
    AFortInventory* Inventory = PlayerController ? static_cast<AFortInventory*>(PlayerController->WorldInventory) : nullptr;
    if (!Weapon || !Inventory)
    {
        Reply(TEXT("You aren't holding anything"));
        return;
    }
    const FGuid ItemGuid = Weapon->ItemEntryGuid;
    UFortWorldItem* WorldItem = Inventory->FindWorldItem(ItemGuid);
    if (!WorldItem)
    {
        // An ability's weapon (a hero ability, a disguise) has no item.
        Reply(FString::Printf(TEXT("%s isn't an item in your inventory"), *GetNameSafe(reinterpret_cast<UObject*>(static_cast<UFortWeaponItemDefinition*>(Weapon->WeaponData)))));
        return;
    }
    FFortItemEntry& ItemEntry = WorldItem->ItemEntry;
    const FString ItemName = GetNameSafe(static_cast<UFortItemDefinition*>(ItemEntry.ItemDefinition));
    if (!PlayerController->HandleItemZeroDurability(ItemGuid))
    {
        Reply(FString::Printf(TEXT("Couldn't remove %s"), *ItemName));
        return;
    }
    UE_LOG(LogFortCheats, Log, TEXT("ClearEquippedItem: %s's %s removed"), *GetNameSafe(PlayerController), *ItemName);
    Reply(FString::Printf(TEXT("Removed %s from your inventory"), *ItemName));
#endif
}

void UFortCheatManager::ProgressQuest(const FString& Arguments)
{
#if WITH_SERVER_CODE
    // PongooDev/Core's ProgressQuest (#155): an objective of one of the player's quests moves on through the quest
    // manager's own progress (UFortQuestManager::AdvanceObjective): its flush sends UpdateQuests to the player's profile,
    // as the game's stat events do, and the client is shown the new count. Battle Royale's challenges (1.8 and later)
    // are the athena quest manager's, Save the World's the campaign's.
    constexpr int32_t MaxListed = 12;
    const TArray<FString> Words = SplitWords(Arguments);
    AFortPlayerController* PlayerController = GetPlayerController();
    UFortRegisteredPlayerInfo* PlayerInfo = PlayerController ? static_cast<UFortRegisteredPlayerInfo*>(PlayerController->MyPlayerInfo) : nullptr;
    const bool bBattleRoyale = AFortGameModeAthena::GetCurrent(PlayerController) != nullptr;
    UFortQuestManager* QuestManager = !PlayerInfo ? nullptr : bBattleRoyale ? PlayerInfo->GetAthenaQuestManager() : PlayerInfo->GetCampaignQuestManager();
    if (!QuestManager)
    {
        Reply(bBattleRoyale ? TEXT("This build's Battle Royale has no challenges (they came with 1.8), or your quests haven't loaded")
                            : TEXT("Your quests haven't loaded"));
        return;
    }
    if (!UFortQuestManager::HasCurrentQuests() || !UFortQuestItem::HasObjectives())
    {
        Reply(TEXT("This build's quest manager has no quest list Core can read"));
        return;
    }

    // "progressquest <quest> [amount | all]": the last word is the amount when it is a number or "all".
    FString Query;
    int32_t Amount = 1;
    bool bAll = false;
    int32_t QueryWords = Words.Num();
    if (QueryWords > 1)
    {
        const FString Last = Words.Last().ToLower();
        wchar_t* End = nullptr;
        const int32_t Parsed = FCString::Strtoi(*Last, &End, 10);
        if (Last.Equals(TEXT("all")) || Last.Equals(TEXT("max")))
        {
            bAll = true;
            --QueryWords;
        }
        else if (End && End != *Last && *End == L'\0')
        {
            if (Parsed < 1 || Parsed > 1000000)
            {
                Reply(TEXT("The amount is from 1 to 1000000, or all"));
                return;
            }
            Amount = Parsed;
            --QueryWords;
        }
    }
    for (int32_t Index = 0; Index < QueryWords; ++Index)
    {
        Query += (Index ? TEXT("_") : TEXT("")) + Words[Index];
    }
    const FString Wanted = Simplified(Query);

    // The quests still open, each with its first objective not done; a query matches a quest's name or an objective's
    // BackendName, an exact one first.
    struct FOpenObjective
    {
        UFortQuestItem* Quest;
        UFortQuestObjectiveInfo* Objective;
        FString QuestName;
        bool bExact;
    };
    TArray<FOpenObjective> Matches;
    const TArray<UFortQuestItem*>& Quests = QuestManager->CurrentQuests;
    for (int32_t QuestIndex = 0; QuestIndex < Quests.Num(); ++QuestIndex)
    {
        UFortQuestItem* Quest = Quests[QuestIndex];
        if (!Quest || Quest->quest_state != EFortQuestState::GetActive())
        {
            continue;
        }
        UFortItemDefinition* Definition = Quest->GetQuestDefinition();
        const FString QuestName = Definition ? Definition->GetName() : Quest->GetName();
        const FString QuestSimplified = Simplified(QuestName);
        const TArray<UFortQuestObjectiveInfo*>& Objectives = Quest->Objectives;
        UFortQuestObjectiveInfo* First = nullptr;
        UFortQuestObjectiveInfo* Named = nullptr;
        bool bExactObjective = false;
        for (int32_t ObjectiveIndex = 0; ObjectiveIndex < Objectives.Num(); ++ObjectiveIndex)
        {
            UFortQuestObjectiveInfo* Objective = Objectives[ObjectiveIndex];
            if (!Objective || Objective->AchievedCount >= Objective->RequiredCount)
            {
                continue;
            }
            First = First ? First : Objective;
            const FString Backend = Simplified(Objective->BackendName.ToString());
            if (!Wanted.IsEmpty() && !Named && Backend.Contains(Wanted, ESearchCase::CaseSensitive))
            {
                Named = Objective;
                bExactObjective = Backend.Equals(Wanted);
            }
        }
        if (!First)
        {
            continue;
        }
        if (Wanted.IsEmpty() || QuestSimplified.Contains(Wanted, ESearchCase::CaseSensitive))
        {
            Matches.Add({ Quest, First, QuestName, QuestSimplified.Equals(Wanted) });
        }
        else if (Named)
        {
            Matches.Add({ Quest, Named, QuestName, bExactObjective });
        }
    }
    const auto Exact = Matches.FindByPredicate([](const FOpenObjective& Match) { return Match.bExact; });
    if (Exact)
    {
        Matches = { *Exact };
    }

    const auto Progress = [](const FOpenObjective& Match)
    {
        return FString::Printf(TEXT("%s - %s %d/%d"), *Match.QuestName, *Match.Objective->BackendName.ToString(),
            static_cast<int32_t>(Match.Objective->AchievedCount), static_cast<int32_t>(Match.Objective->RequiredCount));
    };
    if (Matches.Num() != 1 || Wanted.IsEmpty())
    {
        if (Matches.Num() == 0)
        {
            Reply(Wanted.IsEmpty() ? FString(TEXT("You have no open quests"))
                                 : FString::Printf(TEXT("None of your open quests is called '%s' (progressquest alone lists them)"), *Query));
            return;
        }
        Reply(FString::Printf(TEXT("%s (progressquest <part of a name> [amount | all]):"),
            Wanted.IsEmpty() ? TEXT("Your open quests") : *FString::Printf(TEXT("%d quests match '%s'"), static_cast<int32_t>(Matches.Num()), *Query)));
        for (int32_t Index = 0; Index < Matches.Num() && Index < MaxListed; ++Index)
        {
            Reply(FString::Printf(TEXT("  %s"), *Progress(Matches[Index])));
        }
        if (Matches.Num() > MaxListed)
        {
            Reply(FString::Printf(TEXT("  and %d more"), Matches.Num() - MaxListed));
        }
        return;
    }

    const FOpenObjective& Match = Matches[0];
    const int32_t Remaining = Match.Objective->RequiredCount - Match.Objective->AchievedCount;
    const int32_t Count = bAll ? Remaining : FMath::Min(Amount, Remaining);
    const int32_t NewCount = QuestManager->AdvanceObjective(PlayerController, Match.Quest, Match.Objective, Count);
    if (NewCount < 0)
    {
        Reply(TEXT("ProgressQuest needs the quest manager's stat event flush, which wasn't found in this build"));
        return;
    }
    UE_LOG(LogFortCheats, Log, TEXT("ProgressQuest: %s's %s %s +%d -> %d"), *GetNameSafe(PlayerController), *Match.QuestName, *Match.Objective->BackendName.ToString(), Count, NewCount);
    Reply(FString::Printf(TEXT("%s (+%d)%s"), *Progress(Match), Count,
        NewCount >= Match.Objective->RequiredCount ? TEXT(", objective done") : TEXT("")));
#endif
}

void UFortCheatManager::Speed(const FString& Arguments)
{
#if WITH_SERVER_CODE
    // Up to 1000x (#155: 10 was too few); ParseMultiplier turns away anything not finite or under 0.05.
    constexpr float MaxMultiplier = 1000.0f;
    ForgetPlayersWhoLeft();
    const TArray<FString> Words = SplitWords(Arguments);
    const FString Word = Words.Num() == 1 ? Words[0].ToLower() : FString();
    const bool bReset = Word.Equals(TEXT("reset")) || Word.Equals(TEXT("off"));
    const TOptional<float> Multiplier = !Word.IsEmpty() && !bReset ? ParseMultiplier(Word, MaxMultiplier) : TOptional<float>();
    AFortPlayerController* PlayerController = GetPlayerController();
    FSpeedPlayer* const SetSpeed = [PlayerController]() -> FSpeedPlayer*
    {
        auto Found = SpeedPlayers.FindByPredicate([PlayerController](const FSpeedPlayer& Entry) { return Entry.Player.Get() == PlayerController; });
        return Found;
    }();
    FAttributeBoost* const RowSpeed = FindBoost(PlayerController, MoveSpeedBoost);
    if (!bReset && !Multiplier)
    {
        const float Current = SetSpeed ? SetSpeed->Multiplier : RowSpeed ? RowSpeed->Multiplier : 1.0f;
        Reply(FString::Printf(TEXT("You move at %.2fx your own speed. Usage: speed <0.05-%.0f | reset>, \"speed 2\" walks, runs and sprints twice as fast"),
            Current, MaxMultiplier));
        return;
    }
    AFortPawn* Pawn = PlayerController ? static_cast<AFortPawn*>(PlayerController->MyFortPawn) : nullptr;
    if (!Pawn)
    {
        Reply(TEXT("You have no pawn to change the speed of"));
        return;
    }

    // The last speed goes first.
    const bool bHadNativeSpeed = SetSpeed && SetSpeed->bNative;
    if (SetSpeed)
    {
        SpeedPlayers.RemoveAt(static_cast<int32_t>(SetSpeed - SpeedPlayers.GetData()));
    }
    if (RowSpeed)
    {
        RemoveBoostEffects(*RowSpeed);
        UnbindAttributeChange(RowSpeed->RunSpeedChange);
        AttributeBoosts.RemoveAll([RowSpeed](const FAttributeBoost& Boost) { return &Boost == RowSpeed; });
    }
    Pawn->SetCheatSpeedMultiplier(1.0f);
    if (bHadNativeSpeed)
    {
        SetPlayerSpeedMultiplier(Pawn, 1.0f);
    }
    if (bReset || Multiplier.GetValue() == 1.0f)
    {
        Reply(TEXT("Speed reset: you move at your own speed again"));
        return;
    }

    // Epic's own way to change a pawn's speed (#677), on the builds that have it (6.01 on); the movement set's and the
    // stats row's scaling below stay for the older ones.
    if (AFortPawn::FindStaticFunction_SetMovementSpeedMultiplier())
    {
        SetPlayerSpeedMultiplier(Pawn, Multiplier.GetValue());
        FSpeedPlayer& Entry = SpeedPlayers[SpeedPlayers.Emplace()];
        Entry.Player = PlayerController;
        Entry.Pawn = Pawn;
        Entry.Multiplier = Multiplier.GetValue();
        Entry.bNative = true;
        UE_LOG(LogFortCheats, Log, TEXT("Speed: %s moves at %.2fx (AFortPawn::SetMovementSpeedMultiplier)"), *GetNameSafe(PlayerController), Multiplier.GetValue());
        Reply(FString::Printf(TEXT("Speed set to %.2fx (speed reset: your own speed)"), Multiplier.GetValue()));
        return;
    }

    // Save the World: the movement set's walk, run and sprint speeds, which replicate to the player's client.
    if (Pawn->MovesWithMovementSet())
    {
        FSpeedPlayer& Entry = SpeedPlayers[SpeedPlayers.Emplace()];
        Entry.Player = PlayerController;
        Entry.Pawn = Pawn;
        Entry.Multiplier = Multiplier.GetValue();
        // A new pawn takes it from Possess (ReapplyBoosts); the set replicates by itself.
        const float OwnSpeed = Pawn->SetCheatSpeedMultiplier(Multiplier.GetValue());
        UE_LOG(LogFortCheats, Log, TEXT("Speed: %s moves at %.2fx (movement set, own run speed %.0f)"), *GetNameSafe(PlayerController), Multiplier.GetValue(), OwnSpeed);
        Reply(FString::Printf(TEXT("Speed set to %.2fx: running at %.0f, your own %.0f (speed reset: your own speed)"), Multiplier.GetValue(), OwnSpeed * Multiplier.GetValue(), OwnSpeed));
        return;
    }

    // Battle Royale: the move speed effect carries the multiplier to the client; both sides scale the stats row by it.
    FAttributeBoost Boost;
    Boost.Kind = &MoveSpeedBoost;
    Boost.Player = PlayerController;
    Boost.Multiplier = Multiplier.GetValue();
    const TValueOrError<FBoostResult, FString> Result = ApplyBoost(Boost);
    if (Result.HasError())
    {
        Reply(FString::Printf(TEXT("Can't change your speed: %s"), *Result.GetError()));
        return;
    }
    AttributeBoosts.Add(MoveTemp(Boost));
    // The row speed follows RunSpeed's changes from then on; without them, every frame.
    BindRowSpeed(AttributeBoosts.Last());
    StartWeaponCheatTick();
    const TOptional<float> Applied = CurrentBoostMultiplier(BoostAbilitySystem(PlayerController, MoveSpeedStages[0]), MoveSpeedStages[0]);
    const float Moved = Applied && Applied.GetValue() > 0.01f ? Applied.GetValue() : Multiplier.GetValue();
    const float OwnSpeed = Pawn->SetCheatSpeedMultiplier(Moved);
    UE_LOG(LogFortCheats, Log, TEXT("Speed: %s moves at %.3fx (asked %.2fx; stats row, own run speed %.0f)"), *GetNameSafe(PlayerController), Moved, Multiplier.GetValue(), OwnSpeed);
    Reply(FString::Printf(TEXT("Speed set to %.2fx: running at %.0f, your own %.0f (speed reset: your own speed)"), Moved, OwnSpeed * Moved, OwnSpeed));
#endif
}

void UFortCheatManager::Dance(const FString& Arguments)
{
#if WITH_SERVER_CODE
    const TArray<FString> Words = SplitWords(Arguments);
    if (Words.Num() > 1)
    {
        Reply(TEXT("Usage: dance [EID], plays the emote (\"dance EID_DanceMoves\", or its path); without one, a random emote"));
        return;
    }
    AFortPlayerController* PlayerController = GetPlayerController();
    if (!PlayerController || !PlayerController->MyFortPawn)
    {
        Reply(TEXT("Dance needs a pawn to dance"));
        return;
    }
    UFunction* PlayEmote = AFortPlayerController::FindStaticFunction_ServerPlayEmoteItem();
    if (!PlayEmote)
    {
        Reply(TEXT("This build has no emotes (AFortPlayerController::ServerPlayEmoteItem wasn't found)"));
        return;
    }

    UFortMontageItemDefinitionBase* Emote = nullptr;
    const FString Query = Words.Num() == 0 ? FString() : Words[0];
    if (!Query.IsEmpty() && Query[0] == L'/')
    {
        Emote = LoadAsset<UFortMontageItemDefinitionBase>(Query);
    }
    else
    {
        const TArray<FCheatAsset> Emotes = EmoteAssets();
        const FCheatAsset* Found = nullptr;
        if (Query.IsEmpty() && Emotes.Num() > 0)
        {
            Found = &Emotes[FMath::RandRange(0, Emotes.Num() - 1)];
        }
        else if (!Query.IsEmpty())
        {
            Found = FindAsset(Emotes, Query, AFortGameModeAthena::GetCurrent(PlayerController) != nullptr);
        }
        if (Found)
        {
            Emote = LoadAsset<UFortMontageItemDefinitionBase>(Found->Path);
        }
        else if (!Query.IsEmpty())
        {
            // Not listed: the folders these builds keep their emotes in.
            for (const wchar_t* Folder : EmoteFolders)
            {
                const FString Name = Query.ToLower().StartsWith(TEXT("eid_"), ESearchCase::CaseSensitive) ? Query : TEXT("EID_") + Query;
                Emote = LoadObject<UFortMontageItemDefinitionBase>(nullptr, *(FString(Folder) + Name + TEXT(".") + Name), nullptr, static_cast<uint32_t>(LOAD_NoWarn | LOAD_Quiet));
                if (Emote)
                {
                    break;
                }
            }
        }
        if (!Emote)
        {
            Reply(Query.IsEmpty() ? FString(TEXT("This build lists no emotes to pick from (\"dance <EID or path>\" plays one by name)"))
                                : FString::Printf(TEXT("No emote called '%s' (an EID_* name, or its path: /Game/Athena/Items/Cosmetics/Dances/EID_DanceMoves)"), *Query));
            return;
        }
    }
    if (!Emote || !Emote->IsA(UFortMontageItemDefinitionBase::StaticClass()))
    {
        Reply(FString::Printf(TEXT("%s isn't an emote"), *Query));
        return;
    }
    // Only dances (#188): an emoticon, a consumable emote or a placeholder named by its path isn't played.
    if (!IsDance(Emote))
    {
        Reply(FString::Printf(TEXT("%s isn't a dance (emoticons and consumable emotes aren't played)"), *Emote->GetName()));
        return;
    }

    // The emote wheel's own RPC, run here on the server: the build's body (or Core's, where 1.9 strips it) gives the pawn
    // the emote ability with the emote and activates it, and the montage replicates to everyone.
    Reflection::FParams Params(PlayEmote);
    if (!Params.Set(L"EmoteAsset", Emote) || !Params.Call(PlayerController))
    {
        Reply(TEXT("Couldn't play the emote"));
        return;
    }
    UE_LOG(LogFortCheats, Log, TEXT("Dance: %s plays %s"), *GetNameSafe(PlayerController), *Emote->GetName());
    Reply(FString::Printf(TEXT("Dancing %s (moving or using an item stops it)"), *Emote->GetName()));
#endif
}

#if !UE_SERVER
// The client's half of "cheat infinitemag" (#149). A client counts its own magazine: its shots take from that count
// at once, and the server's replicated AmmoCount only replaces it once one of the two is empty (AFortWeapon's
// OnRep_AmmoCount), so a server that keeps AmmoCount full alone can't stop the client running dry and reloading.
// While the server has bInfiniteAmmo on for this player, and its AmmoCount still has rounds, the client's count is
// topped up through the weapon's own ModAmmo, which on a client changes only that count. bInfiniteAmmo alone is
// "cheat infiniteammo" too (#155), which leaves the magazine to empty: only a server magazine kept full (infinitemag
// tops it up every frame) means the client's is to stay full, where the client counts its own.
static void TickInfiniteMagazineView()
{
    UWorld* World = Natives::GWorld ? static_cast<UWorld*>(GWorld) : nullptr;
    UGameInstance* GameInstance = World ? static_cast<UGameInstance*>(World->OwningGameInstance) : nullptr;
    const TArray<ULocalPlayer*>* LocalPlayers = GameInstance ? &static_cast<TArray<ULocalPlayer*>&>(GameInstance->LocalPlayers) : nullptr;
    ULocalPlayer* Player = LocalPlayers && LocalPlayers->Num() > 0 ? (*LocalPlayers)[0] : nullptr;
    AFortPlayerController* PlayerController = Player ? Cast<AFortPlayerController>(reinterpret_cast<UObject*>(static_cast<APlayerController*>(Player->PlayerController))) : nullptr;
    AFortPawn* Pawn = PlayerController && PlayerController->HasInfiniteAmmoFlag() && PlayerController->bInfiniteAmmo
        ? Cast<AFortPawn>(reinterpret_cast<UObject*>(PlayerController->GetPawn())) : nullptr;
    AFortWeapon* Weapon = Pawn && static_cast<ENetRole>(Pawn->Role) == ROLE_AutonomousProxy ? static_cast<AFortWeapon*>(Pawn->CurrentWeapon) : nullptr;
    if (Weapon && static_cast<ENetRole>(Weapon->Role) != ROLE_Authority && static_cast<int32_t>(Weapon->AmmoCount) > 0)
    {
        const int32_t BulletsPerClip = Weapon->GetBulletsPerClip();
        const int32_t Local = Weapon->GetLocalMagazineAmmoCount();
        const bool bServerFull = Local < 0 || static_cast<int32_t>(Weapon->AmmoCount) >= BulletsPerClip;
        if (BulletsPerClip > 0 && Local < BulletsPerClip && bServerFull)
        {
            // Without the getter (-1), a whole magazine: ModAmmo stops at a full one.
            Weapon->ModAmmo(Local >= 0 ? BulletsPerClip - Local : BulletsPerClip);
        }
    }
    GameThread::Enqueue(&TickInfiniteMagazineView);
}
#endif

void UFortCheatManager::StartInfiniteMagazineView()
{
#if !UE_SERVER
    static bool bStarted = false;
    if (!bStarted)
    {
        bStarted = GameThread::Enqueue(&TickInfiniteMagazineView);
    }
#endif
}

#if !UE_SERVER
// The client's half of "cheat speed" in Battle Royale (#155). The pawn moves at its stats row's speeds, which nothing
// replicates, and its movement is predicted here, so this client has to move it at the server's speed. The server
// puts the game's move speed alteration (RunSpeed) on the pawn's ability system, which replicates here, and scales
// the row by the RunSpeed multiplier it gives; four times a second this client does the same. A Save the World pawn
// reads its movement set, which the server scales and replicates itself, so it is left alone.
static constexpr ULONGLONG SpeedViewMs = 250;
static ULONGLONG NextSpeedView = 0;

static void TickSpeedView()
{
    const ULONGLONG Now = GetTickCount64();
    if (Now >= NextSpeedView)
    {
        NextSpeedView = Now + SpeedViewMs;
        UWorld* World = Natives::GWorld ? static_cast<UWorld*>(GWorld) : nullptr;
        UGameInstance* GameInstance = World ? static_cast<UGameInstance*>(World->OwningGameInstance) : nullptr;
        const TArray<ULocalPlayer*>* LocalPlayers = GameInstance ? &static_cast<TArray<ULocalPlayer*>&>(GameInstance->LocalPlayers) : nullptr;
        ULocalPlayer* Player = LocalPlayers && LocalPlayers->Num() > 0 ? (*LocalPlayers)[0] : nullptr;
        APlayerController* PlayerController = Player ? static_cast<APlayerController*>(Player->PlayerController) : nullptr;
        AFortPawn* Pawn = PlayerController ? Cast<AFortPawn>(reinterpret_cast<UObject*>(PlayerController->GetPawn())) : nullptr;
        UClass* MovementSetClass = Pawn && static_cast<ENetRole>(Pawn->Role) == ROLE_AutonomousProxy && !Pawn->MovesWithMovementSet()
            ? FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortMovementSet") : nullptr;
        UProperty* RunSpeed = MovementSetClass ? MovementSetClass->FindPropertyByName(FName(L"RunSpeed", FNAME_Find)) : nullptr;
        UAbilitySystemComponent* AbilitySystem = RunSpeed && UAbilitySystemBlueprintLibrary::FindStaticFunction_EvaluateAttributeValueWithTagsAndBase()
            ? UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(Pawn) : nullptr;
        // Only with the set: an attribute of a set the ability system doesn't have can't be evaluated.
        const TArray<UAttributeSet*>* Sets = AbilitySystem ? &static_cast<const TArray<UAttributeSet*>&>(AbilitySystem->SpawnedAttributes) : nullptr;
        const bool bHasSet = Sets && Sets->ContainsByPredicate([MovementSetClass](UAttributeSet* Set) { return Set && Set->IsA(MovementSetClass); });
        if (bHasSet)
        {
            bool bSuccess = false;
            const float Multiplier = UAbilitySystemBlueprintLibrary::EvaluateAttributeValueWithTagsAndBase(AbilitySystem, FGameplayAttribute(RunSpeed), FGameplayTagContainer(), FGameplayTagContainer(), 1.0f, bSuccess);
            if (bSuccess && Multiplier > 0.01f && FMath::Abs(Multiplier - Pawn->GetCheatSpeedMultiplier()) > 0.001f)
            {
                const float OwnSpeed = Pawn->SetCheatSpeedMultiplier(Multiplier);
                UE_LOG(LogFortCheats, Log, TEXT("SpeedView: %s moves at %.3fx (own run speed %.0f)"), *GetNameSafe(Pawn), Multiplier, OwnSpeed);
            }
        }
    }
    GameThread::Enqueue(&TickSpeedView);
}
#endif

void UFortCheatManager::StartSpeedView()
{
#if !UE_SERVER
    static bool bStarted = false;
    if (!bStarted)
    {
        bStarted = GameThread::Enqueue(&TickSpeedView);
    }
#endif
}

#if !UE_SERVER
namespace
{
    // ---- "cheat togglebloom" and "cheat togglerecoil" (#152), on the client ------------------------------------------

    // A ranged weapon's spread and recoil are this game's own: its shots are traced here, with the spread and recoil of
    // its stats row (FFortRangedWeaponStats in the item definition's WeaponStatHandle table, read again for every shot,
    // 1.9 0x3CF110), and only the hits go to the server. Spread is Spread times the aiming, crouching and moving
    // multipliers, and every shot heats it up by Spread again (1.9 0x933ED0); aiming down sights lerps it by
    // SpreadDownsights (0x95C590). The reticle spread is clamped to the heat curve's keys on a shot (HeatX1 is its floor,
    // 2.85 on an assault rifle) and to the cool curve's keys while it cools (0x95C590), so with only Spread zeroed hipfire
    // keeps that floor; the heat and cool keys are zeroed too (CoreV2 #1113). Recoil is RecoilVert and RecoilHoriz (times
    // their keyboard or gamepad scales) through
    // UFortWeaponAttrSet's recoil attributes, clamped at 0 (0x948070, 0x9419E0), or in Battle Royale, when the game's
    // console variable asks for it, a random magnitude and roll between AthenaRecoilMagnitudeMin/Max and
    // AthenaRecoilRollMagnitudeMin/Max (0x9339C0). Core sets those to 0 in the rows of the weapons this player holds, and
    // puts them back when the toggle goes off. The rows are shared by every weapon of the same stats here, which on this
    // client only this player shoots.
    enum class EWeaponStatCheat : uint8_t
    {
        Bloom,
        Recoil,
    };
}

static constexpr const wchar_t* BloomFields[] = { L"Spread", L"SpreadDownsights", L"HeatX1", L"HeatX2", L"HeatX3", L"HeatY1",
    L"HeatY2", L"HeatY3", L"CoolX1", L"CoolX2", L"CoolX3", L"CoolY1", L"CoolY2", L"CoolY3" };
static constexpr const wchar_t* RecoilFields[] = { L"RecoilVert", L"RecoilHoriz", L"AthenaRecoilMagnitudeMin", L"AthenaRecoilMagnitudeMax", L"AthenaRecoilRollMagnitudeMin", L"AthenaRecoilRollMagnitudeMax" };
namespace
{

    // A stats row field Core zeroed, and the value it had.
    struct FWeaponStatEdit
    {
        EWeaponStatCheat Cheat;
        TWeakObjectPtr<UDataTable> Table;
        FName RowName;
        int32_t Offset = 0;
        float Original = 0.0f;
    };
}

static TArray<FWeaponStatEdit> WeaponStatEdits;
static bool bNoBloom = false;
static bool bNoRecoil = false;
static bool bTickingWeaponStats = false;

static AFortPlayerController* LocalFortPlayerController()
{
    UWorld* World = Natives::GWorld ? static_cast<UWorld*>(GWorld) : nullptr;
    UGameInstance* GameInstance = World ? static_cast<UGameInstance*>(World->OwningGameInstance) : nullptr;
    const TArray<ULocalPlayer*>* LocalPlayers = GameInstance ? &static_cast<TArray<ULocalPlayer*>&>(GameInstance->LocalPlayers) : nullptr;
    ULocalPlayer* Player = LocalPlayers && LocalPlayers->Num() > 0 ? (*LocalPlayers)[0] : nullptr;
    return Player ? Cast<AFortPlayerController>(reinterpret_cast<UObject*>(static_cast<APlayerController*>(Player->PlayerController))) : nullptr;
}

static void ZeroWeaponStats(UDataTable* Table, FName RowName, EWeaponStatCheat Cheat)
{
    UScriptStruct* RowStruct = Table->RowStruct;
    uint8_t* Row = RowStruct ? Table->FindRowUnchecked(RowName) : nullptr;
    if (!Row)
    {
        return;
    }
    const wchar_t* const* const Fields = Cheat == EWeaponStatCheat::Bloom ? BloomFields : RecoilFields;
    const int32_t NumFields = static_cast<int32_t>(Cheat == EWeaponStatCheat::Bloom ? UE_ARRAY_COUNT(BloomFields) : UE_ARRAY_COUNT(RecoilFields));
    for (int32_t FieldIndex = 0; FieldIndex < NumFields; ++FieldIndex)
    {
        const wchar_t* const Field = Fields[FieldIndex];
        // A melee row has none of them, and an early build may lack the Athena ones.
        const UProperty* Property = RowStruct->FindPropertyByName(FName(Field, FNAME_Find));
        if (!Property || Property->ElementSize != sizeof(float))
        {
            continue;
        }
        const int32_t Offset = Property->GetOffset_ForInternal();
        const bool bEdited = WeaponStatEdits.ContainsByPredicate([Table, RowName, Offset](const FWeaponStatEdit& Edit)
            { return Edit.Table.Get() == Table && Edit.RowName == RowName && Edit.Offset == Offset; });
        float& Value = *reinterpret_cast<float*>(Row + Offset);
        if (bEdited || Value == 0.0f)
        {
            continue;
        }
        WeaponStatEdits.Add({ Cheat, TWeakObjectPtr<UDataTable>(Table), RowName, Offset, Value });
        Value = 0.0f;
    }
}

static void RestoreWeaponStats(EWeaponStatCheat Cheat)
{
    for (const FWeaponStatEdit& Edit : WeaponStatEdits)
    {
        UDataTable* Table = Edit.Cheat == Cheat ? Edit.Table.Get() : nullptr;
        if (uint8_t* Row = Table ? Table->FindRowUnchecked(Edit.RowName) : nullptr)
        {
            *reinterpret_cast<float*>(Row + Edit.Offset) = Edit.Original;
        }
    }
    WeaponStatEdits.RemoveAll([Cheat](const FWeaponStatEdit& Edit) { return Edit.Cheat == Cheat; });
}

// Every frame while either is on: the weapon in the player's hands gets its row's fields zeroed as soon as it is
// equipped. Nothing is hooked.
static void TickWeaponStatsView()
{
    if (!bNoBloom && !bNoRecoil)
    {
        bTickingWeaponStats = false;
        return;
    }
    AFortPlayerController* PlayerController = LocalFortPlayerController();
    AFortPawn* Pawn = PlayerController ? Cast<AFortPawn>(reinterpret_cast<UObject*>(PlayerController->GetPawn())) : nullptr;
    AFortWeapon* Weapon = Pawn ? static_cast<AFortWeapon*>(Pawn->CurrentWeapon) : nullptr;
    UFortWeaponItemDefinition* WeaponData = Weapon ? static_cast<UFortWeaponItemDefinition*>(Weapon->WeaponData) : nullptr;
    if (WeaponData)
    {
        const FDataTableRowHandle& StatHandle = WeaponData->WeaponStatHandle;
        UDataTable* Table = StatHandle.DataTable;
        const FName RowName = StatHandle.RowName;
        if (Table && !RowName.IsNone())
        {
            if (bNoBloom)
            {
                ZeroWeaponStats(Table, RowName, EWeaponStatCheat::Bloom);
            }
            if (bNoRecoil)
            {
                ZeroWeaponStats(Table, RowName, EWeaponStatCheat::Recoil);
            }
        }
    }
    bTickingWeaponStats = GameThread::Enqueue(&TickWeaponStatsView);
}

static FString ToggleWeaponStats(EWeaponStatCheat Cheat, const FString& Word)
{
    bool& bOn = Cheat == EWeaponStatCheat::Bloom ? bNoBloom : bNoRecoil;
    bOn = Word.IsEmpty() ? !bOn : Word.Equals(TEXT("on"));
    if (!bOn)
    {
        RestoreWeaponStats(Cheat);
    }
    else if (!bTickingWeaponStats)
    {
        bTickingWeaponStats = GameThread::Enqueue(&TickWeaponStatsView);
    }
    if (Cheat == EWeaponStatCheat::Bloom)
    {
        return bOn ? FString(TEXT("No bloom ON: your guns shoot dead on where you aim (bloom off: normal)"))
                   : FString(TEXT("No bloom OFF: your guns spread as they do on their own"));
    }
    return bOn ? FString(TEXT("No recoil ON: your aim stays put when you fire (recoil off: normal)"))
               : FString(TEXT("No recoil OFF: your guns kick as they do on their own"));
}
namespace
{

    // ---- "cheat copytargetpath" (#152), on the client ---------------------------------------------------------------

    class APlayerCameraManagerFunctions : public UObject
    {
        DefineUnrealClass(APlayerCameraManager, Engine)
        DefineUFunction(GetCameraLocation)
        DefineUFunction(GetCameraRotation)

    public:
        FVector GetCameraLocation()
        {
            Reflection::FParams Params(FindStaticFunction_GetCameraLocation());
            return Params.Call(this) ? Params.Take<FVector>(L"ReturnValue") : FVector();
        }

        FRotator GetCameraRotation()
        {
            Reflection::FParams Params(FindStaticFunction_GetCameraRotation());
            return Params.Call(this) ? Params.Take<FRotator>(L"ReturnValue") : FRotator();
        }
    };
}

// The object property Name of Object's class (a component's StaticMesh or SkeletalMesh), or null.
static UObject* ObjectPropertyOf(UObject* Object, const wchar_t* Name)
{
    UClass* Class = Object ? Object->GetClass() : nullptr;
    const UProperty* Property = Class ? Class->FindPropertyByName(FName(Name, FNAME_Find)) : nullptr;
    if (!Property || !Property->GetClass()->HasAnyCastFlag(CASTCLASS_UObjectPropertyBase) || Property->ElementSize != sizeof(UObject*))
    {
        return nullptr;
    }
    return *Property->ContainerPtrToValuePtr<UObject*>(Object);
}

// The clipboard, through Windows' own API (FPlatformApplicationMisc::ClipboardCopy isn't exported by these builds).
static bool CopyToClipboard(const FString& Text)
{
    if (!OpenClipboard(nullptr))
    {
        return false;
    }
    bool bCopied = false;
    const size_t Bytes = (Text.Len() + 1) * sizeof(wchar_t);
    if (EmptyClipboard())
    {
        if (HGLOBAL Memory = GlobalAlloc(GMEM_MOVEABLE, Bytes))
        {
            if (void* Destination = GlobalLock(Memory))
            {
                FMemory::Memcpy(Destination, *Text, Bytes);
                GlobalUnlock(Memory);
                bCopied = SetClipboardData(CF_UNICODETEXT, Memory) != nullptr;
            }
            if (!bCopied)
            {
                GlobalFree(Memory);
            }
        }
    }
    CloseClipboard();
    return bCopied;
}

// What the player looks at: a trace from the camera along its view, past the player's own pawn. The hit actor's
// name and class path, and the mesh its hit component shows; the class path is copied (spawnactor, tpactor and
// disguise take it), or the mesh for an actor of a native class (a StaticMeshActor), unless Which picks one.
static FString CopyTargetPath(APlayerController* PlayerController, const FString& Which)
{
    if (!Which.IsEmpty() && !Which.Equals(TEXT("class")) && !Which.Equals(TEXT("mesh")) && !Which.Equals(TEXT("name")))
    {
        return FString(TEXT("Usage: copytargetpath [class | mesh | name], copies the path of what you look at (the class, or the mesh of a mesh actor, without one)"));
    }
    UObject* CameraManager = reinterpret_cast<UObject*>(static_cast<APlayerCameraManager*>(PlayerController->PlayerCameraManager));
    if (!CameraManager || !APlayerCameraManagerFunctions::FindStaticFunction_GetCameraLocation() || !APlayerCameraManagerFunctions::FindStaticFunction_GetCameraRotation())
    {
        return FString(TEXT("Copytargetpath needs your camera"));
    }
    APlayerCameraManagerFunctions* Camera = static_cast<APlayerCameraManagerFunctions*>(CameraManager);
    const FVector Start = Camera->GetCameraLocation();
    const FRotator Rotation = Camera->GetCameraRotation();
    constexpr float DegreesToRadians = 3.1415926535897932f / 180.0f;
    const float Pitch = Rotation.Pitch * DegreesToRadians;
    const float Yaw = Rotation.Yaw * DegreesToRadians;
    const FVector Direction(FMath::Cos(Pitch) * FMath::Cos(Yaw), FMath::Cos(Pitch) * FMath::Sin(Yaw), FMath::Sin(Pitch));
    const FVector End = Start + Direction * 100000.0f;

    // The pawn as the world context, so the trace goes through it (third person).
    APawn* Pawn = PlayerController->GetPawn();
    UObject* Context = Pawn ? reinterpret_cast<UObject*>(Pawn) : reinterpret_cast<UObject*>(PlayerController);
    FVector Impact;
    UObject* HitActor = nullptr;
    UObject* HitComponent = nullptr;
    // Visibility, then Camera for what only blocks the camera.
    if (!UKismetSystemLibrary::LineTraceSingle(Context, Start, End, 0, true, true, Impact, HitActor, HitComponent) || !HitActor)
    {
        UKismetSystemLibrary::LineTraceSingle(Context, Start, End, 1, true, true, Impact, HitActor, HitComponent);
    }
    if (!HitActor)
    {
        return FString(TEXT("You aren't looking at anything (nothing within 1000 m blocks your view)"));
    }

    const FString Name = HitActor->GetName();
    UClass* Class = HitActor->GetClass();
    const FString ClassPath = Class ? Class->GetPathName() : FString();
    UObject* Mesh = ObjectPropertyOf(HitComponent, L"StaticMesh");
    if (!Mesh)
    {
        Mesh = ObjectPropertyOf(HitComponent, L"SkeletalMesh");
    }
    const FString MeshPath = Mesh ? Mesh->GetPathName() : FString();

    FString Copied;
    if (Which.Equals(TEXT("name")))
    {
        Copied = Name;
    }
    else if (Which.Equals(TEXT("mesh")))
    {
        Copied = MeshPath;
    }
    else if (Which.Equals(TEXT("class")))
    {
        Copied = ClassPath;
    }
    else
    {
        Copied = !MeshPath.IsEmpty() && !ClassPath.StartsWith(TEXT("/Game/"), ESearchCase::CaseSensitive) ? MeshPath : ClassPath;
    }
    if (Copied.IsEmpty())
    {
        return FString::Printf(TEXT("%s (%s) has no %s to copy"), *Name, *ClassPath, *Which);
    }
    const bool bCopied = CopyToClipboard(Copied);
    const float Distance = (Impact - Start).Size() / 100.0f;
    UE_LOG(LogFortCheat, Log, TEXT("CopyTargetPath: %s (%s), mesh %s, %.1f m"), *Name, *ClassPath, MeshPath.IsEmpty() ? TEXT("none") : *MeshPath, Distance);
    return FString::Printf(TEXT("%s %s%s. %.1f m away: %s, class %s%s%s"), bCopied ? TEXT("Copied") : TEXT("Couldn't copy"), *Copied,
        bCopied ? TEXT("") : TEXT(" (the clipboard is busy)"), Distance, *Name, *ClassPath, MeshPath.IsEmpty() ? TEXT("") : TEXT(", mesh "), *MeshPath);
}
#endif

bool UFortCheatManager::RunClientCheatCommand(APlayerController* PlayerController, const FString& Msg)
{
#if !UE_SERVER
    FString Command = Msg;
    FString TargetName;
    const bool bTargeted = SplitCheatTarget(Msg, Command, TargetName);
    const TArray<FString> Words = SplitWords(Command);
    // "bloom" and "recoil" too (#155).
    const auto IsClientCommand = [](const FString& Candidate) { return Candidate.Equals(TEXT("togglebloom")) || Candidate.Equals(TEXT("togglerecoil")) || Candidate.Equals(TEXT("copytargetpath")); };
    const FString Name = Words.Num() == 0 ? FString() : ResolveCommandName(PlayerController, Words[0], IsClientCommand);
    if (!IsClientCommand(Name))
    {
        return false;
    }

    FString Message;
    const FString Word = Words.Num() > 1 ? Words[1].ToLower() : FString();
    if (bTargeted)
    {
        Message = FString::Printf(TEXT("%s only works on your own game: %s's game would have to run it"), *Words[0], *TargetName);
    }
    else if (Name.Equals(TEXT("copytargetpath")))
    {
        Message = Words.Num() > 2 ? FString(TEXT("Usage: copytargetpath [class | mesh | name]")) : CopyTargetPath(PlayerController, Word);
    }
    else if (Words.Num() > 2 || (!Word.IsEmpty() && !Word.Equals(TEXT("on")) && !Word.Equals(TEXT("off"))))
    {
        Message = FString::Printf(TEXT("Usage: %s [on | off]; without on or off it toggles"), *Words[0]);
    }
    else
    {
        Message = ToggleWeaponStats(Name.Equals(TEXT("togglebloom")) ? EWeaponStatCheat::Bloom : EWeaponStatCheat::Recoil, Word);
    }
    UE_LOG(LogFortCheats, Log, TEXT("%s: %s"), *Msg, *Message);
    if (PlayerController)
    {
        // A client function called on its own client runs here.
        PlayerController->ClientMessage(Message);
    }
    return true;
#else
    (void)PlayerController;
    (void)Msg;
    return false;
#endif
}

bool UFortCheatManager::SplitCheatTarget(const FString& Msg, FString& OutCommand, FString& OutTarget)
{
    // "giveweapon Scar 0 1 /diddy/": a last "/Name/" (it may hold spaces, "/John Doe/") that starts the line or follows a
    // space, so item paths (/Game/Items/...) aren't taken for one.
    const FString Line = Trim(Msg);
    if (Line.Len() < 3 || Line[Line.Len() - 1] != L'/')
    {
        return false;
    }
    const int32_t Close = Line.Len() - 1;
    int32_t Open = INDEX_NONE;
    if (!Line.Left(Close).FindLastChar(L'/', Open) || Open + 1 >= Close || (Open > 0 && !FChar::IsWhitespace(Line[Open - 1])))
    {
        return false;
    }
    const FString Target = Trim(Line.Mid(Open + 1, Close - Open - 1));
    if (Target.IsEmpty())
    {
        return false;
    }
    OutCommand = Trim(Line.Left(Open));
    OutTarget = Target;
    return true;
}

FString UFortCheatManager::ResolveCommandName(APlayerController* PlayerController, const FString& Name, bool (*IsKnown)(const FString&))
{
    // The exec functions the console runs a command as: the controller's, its cheat manager's (this game's class when the
    // client has none) and its pawn's.
    UObject* CheatManagerObject = PlayerController ? static_cast<UObject*>(PlayerController->CheatManager) : nullptr;
    APawn* Pawn = PlayerController ? PlayerController->GetPawn() : nullptr;
    // From 12.21 also its child cheat managers' (UChildCheatManager), which its ProcessConsoleExec tries first.
    TArray<const UClass*> Classes = {
        PlayerController ? PlayerController->GetClass() : nullptr,
        CheatManagerObject ? CheatManagerObject->GetClass() : UFortCheatManager::StaticClass(),
        Pawn ? Pawn->GetClass() : nullptr,
    };
    for (UClass* ChildClass : ChildCheatManagerClasses())
    {
        Classes.Add(ChildClass);
    }
    const auto IsCommand = [&](const FString& Candidate)
    {
        if (IsKnown && IsKnown(Candidate))
        {
            return true;
        }
        const FName FunctionName(*Candidate, FNAME_Find);
        if (FunctionName.IsNone())
        {
            return false;
        }
        for (const UClass* Class : Classes)
        {
            UFunction* Function = Class ? Class->FindFunctionByName(FunctionName) : nullptr;
            if (Function && Function->HasAnyFunctionFlags(FUNC_Exec))
            {
                return true;
            }
        }
        return false;
    };

    const FString Lowered = Name.ToLower();
    if (Lowered.IsEmpty() || IsCommand(Lowered))
    {
        return Lowered;
    }
    for (const wchar_t* Prefix : { L"set", L"toggle" })
    {
        if (IsCommand(Prefix + Lowered))
        {
            return Prefix + Lowered;
        }
    }
    // Core's own short name (#1205).
    if (Lowered.Equals(TEXT("tp")) && IsCommand(TEXT("teleport")))
    {
        return TEXT("teleport");
    }
    return Lowered;
}

bool UFortCheatManager::ParseCheatMovement(const FString& Command, FString& OutCommand, float& OutSpeed, FString& OutError)
{
    // The speed is how fast the pawn runs while it flies, in cm/s; it walks and sprints faster by as much.
    constexpr float MaxSpeed = 100000.0f;
    const TArray<FString> Words = SplitWords(Command);
    if (Words.Num() == 0)
    {
        return false;
    }
    const FString Name = Words[0].ToLower();
    if (!Name.Equals(TEXT("fly")) && !Name.Equals(TEXT("ghost")) && !Name.Equals(TEXT("walk")))
    {
        return false;
    }

    OutCommand = Command;
    OutSpeed = 0.0f;
    OutError = FString();
    if (Name.Equals(TEXT("walk")) || Words.Num() == 1)
    {
        return true;
    }

    wchar_t* End = nullptr;
    const float Speed = static_cast<float>(FCString::Strtod(*Words[1], &End));
    if (Words.Num() > 2 || !End || *End != L'\0' || !FMath::IsFinite(Speed) || Speed < 1.0f || Speed > MaxSpeed)
    {
        OutError = FString::Printf(TEXT("Usage: %s [speed], a speed from 1 to %d (\"cheat %s 3000\")"), *Name, static_cast<int32_t>(MaxSpeed), *Name);
        return true;
    }
    OutCommand = FString(*Words[0]);
    OutSpeed = Speed;
    return true;
}

void UFortCheatManager::OnCheatMovement(ACharacter* Character, ECheatMovement Movement)
{
    const float Speed = Movement == ECheatMovement::Walk ? 0.0f : CheatMoveSpeed;
    CheatMoveSpeed = 0.0f;
    AFortPawn* const Pawn = Cast<AFortPawn>(static_cast<UObject*>(Character));
    if (!Pawn)
    {
        return;
    }
    const float OwnSpeed = Pawn->SetCheatMoveSpeed(Speed);
    if (Speed > 0.0f)
    {
        UE_LOG(LogFortCheats, Log, TEXT("%s runs at %.0f while it flies (its own speed %.0f)"), *GetNameSafe(Pawn), Speed, OwnSpeed);
    }

#if WITH_SERVER_CODE
    AController* const Controller = Pawn->Controller;
    AFortPlayerController* const PlayerController = Cast<AFortPlayerController>(static_cast<UObject*>(Controller));
    if (PlayerController && Speed > 0.0f)
    {
        PlayerController->ClientMessage(OwnSpeed > 0.0f
            ? FString::Printf(TEXT("Flying at speed %d (your own: %d); \"cheat %s\" without a speed for your own"), static_cast<int32_t>(Speed), static_cast<int32_t>(OwnSpeed), Movement == ECheatMovement::Ghost ? TEXT("ghost") : TEXT("fly"))
            : FString(TEXT("This pawn has no speed to change; it moves at its own")));
    }
#endif
}

AFortPlayerController* UFortCheatManager::FindCheatTarget(const UObject* WorldContextObject, const FString& Name, FString& OutError)
{
    return Cast<AFortPlayerController>(reinterpret_cast<UObject*>(FindCheatTargetController(WorldContextObject, Name, OutError, false)));
}

AController* UFortCheatManager::FindCheatTargetController(const UObject* WorldContextObject, const FString& Name, FString& OutError, bool bIncludeBots)
{
    UWorld* World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
    AGameStateBase* GameState = World ? World->GetGameState() : nullptr;
    if (!GameState)
    {
        OutError = TEXT("No players to pick from");
        return nullptr;
    }

    const FString Wanted = Name.ToLower();
    TArray<TPair<AController*, FString>> Exact;
    TArray<TPair<AController*, FString>> Prefixed;
    const TArray<APlayerState*>& PlayerArray = GameState->PlayerArray;
    for (APlayerState* PlayerState : PlayerArray)
    {
        UObject* Owner = PlayerState ? reinterpret_cast<UObject*>(PlayerState->GetOwner()) : nullptr;
        AController* Controller = Owner ? Cast<AController>(Owner) : nullptr;
        if (Controller && !bIncludeBots && !Cast<AFortPlayerController>(Owner))
        {
            Controller = nullptr;
        }
        if (!Controller)
        {
            continue;
        }
        const FString PlayerName = PlayerState->GetPlayerName();
        const FString Candidate = PlayerName.ToLower();
        if (Candidate.Equals(Wanted))
        {
            Exact.Add({ Controller, PlayerName });
        }
        else if (Candidate.StartsWith(*Wanted, ESearchCase::CaseSensitive))
        {
            Prefixed.Add({ Controller, PlayerName });
        }
    }

    const TArray<TPair<AController*, FString>>& Matches = Exact.Num() > 0 ? Exact : Prefixed;
    if (Matches.Num() == 1)
    {
        return Matches[0].Key;
    }
    if (Matches.Num() == 0)
    {
        OutError = FString::Printf(TEXT("No player called '%s'"), *Name);
        return nullptr;
    }
    FString Names;
    for (const auto& [Controller, PlayerName] : Matches)
    {
        Names += (Names.IsEmpty() ? TEXT("") : TEXT(", ")) + PlayerName;
    }
    OutError = FString::Printf(TEXT("'%s' matches %d players (%s); give more of the name"), *Name, static_cast<int32_t>(Matches.Num()), *Names);
    return nullptr;
}

DEFINE_FUNCTION(UFortCheatManager::execGiveWeapon)
{
    P_GET_PROPERTY(UStrProperty, Z_Param_WeaponName);
    P_GET_PROPERTY(UIntProperty, Z_Param_RequestedLevel);
    P_GET_PROPERTY(UIntProperty, Z_Param_Count);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->GiveWeapon(Z_Param_WeaponName, Z_Param_RequestedLevel, Z_Param_Count);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execGiveAmmo)
{
    P_GET_PROPERTY(UStrProperty, Z_Param_AmmoNameAndAmmount);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->GiveAmmo(Z_Param_AmmoNameAndAmmount);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execGiveTrap)
{
    P_GET_PROPERTY(UStrProperty, Z_Param_TrapName);
    P_GET_PROPERTY(UIntProperty, Z_Param_RequestedLevel);
    P_GET_PROPERTY(UIntProperty, Z_Param_NumTrapsToGive);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->GiveTrap(Z_Param_TrapName, Z_Param_RequestedLevel, Z_Param_NumTrapsToGive);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execGiveGadget)
{
    P_GET_PROPERTY(UStrProperty, Z_Param_GadgetName);
    P_GET_PROPERTY(UIntProperty, Z_Param_ItemLevel);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->GiveGadgets(Z_Param_GadgetName, 1, Z_Param_ItemLevel);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execGiveGadgets)
{
    P_GET_PROPERTY(UStrProperty, Z_Param_GadgetName);
    P_GET_PROPERTY(UIntProperty, Z_Param_Quantity);
    P_GET_PROPERTY(UIntProperty, Z_Param_ItemLevel);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->GiveGadgets(Z_Param_GadgetName, Z_Param_Quantity, Z_Param_ItemLevel);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execGiveSpecificItem)
{
    P_GET_PROPERTY(UStrProperty, Z_Param_ItemPath);
    P_GET_PROPERTY(UIntProperty, Z_Param_ItemAmount);
    P_GET_PROPERTY(UIntProperty, Z_Param_ItemLevel);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->GiveSpecificItem(Z_Param_ItemPath, Z_Param_ItemAmount, Z_Param_ItemLevel);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execGiveResources)
{
    P_GET_PROPERTY(UIntProperty, Z_Param_Amount);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->GiveResources(Z_Param_Amount);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execGiveWood)
{
    P_GET_PROPERTY(UIntProperty, Z_Param_Amount);
    P_FINISH;
    P_NATIVE_BEGIN;
    UFortGameData* GameData = UFortAssetManager::Get().GetGameData();
    static_cast<UFortCheatManager*>(Context)->GiveResource(GameData ? static_cast<UFortWorldItemDefinition*>(GameData->GetWoodItemDefinition()) : nullptr, Z_Param_Amount);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execGiveStone)
{
    P_GET_PROPERTY(UIntProperty, Z_Param_Amount);
    P_FINISH;
    P_NATIVE_BEGIN;
    UFortGameData* GameData = UFortAssetManager::Get().GetGameData();
    static_cast<UFortCheatManager*>(Context)->GiveResource(GameData ? static_cast<UFortWorldItemDefinition*>(GameData->GetStoneItemDefinition()) : nullptr, Z_Param_Amount);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execGiveMetal)
{
    P_GET_PROPERTY(UIntProperty, Z_Param_Amount);
    P_FINISH;
    P_NATIVE_BEGIN;
    UFortGameData* GameData = UFortAssetManager::Get().GetGameData();
    static_cast<UFortCheatManager*>(Context)->GiveResource(GameData ? static_cast<UFortWorldItemDefinition*>(GameData->GetMetalItemDefinition()) : nullptr, Z_Param_Amount);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execGiveWeapons)
{
    P_GET_PROPERTY(UNameProperty, Z_Param_Tag);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->GiveWeapons(Z_Param_Tag);
    P_NATIVE_END;
}

// GiveAllMelee, GiveAllPistols, GiveAllRifles and GiveAllShotguns are GiveWeapons with the tag their bodies still name
// (1.7.2 0x7CFB00-0x7CFB60); GiveAllWeapons passes None.
DEFINE_FUNCTION(UFortCheatManager::execGiveAllMelee)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->GiveWeapons(FName(L"Weapon.Melee"));
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execGiveAllPistols)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->GiveWeapons(FName(L"Weapon.Ranged.Pistol"));
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execGiveAllRifles)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->GiveWeapons(FName(L"Weapon.Ranged.Assault"));
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execGiveAllShotguns)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->GiveWeapons(FName(L"Weapon.Ranged.Shotgun"));
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execGiveAllWeapons)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->GiveWeapons(FName());
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execGiveAllTraps)
{
    P_GET_PROPERTY(UIntProperty, Z_Param_NumItems);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->GiveAllTraps(Z_Param_NumItems);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execGiveAllConsumables)
{
    P_GET_PROPERTY(UIntProperty, Z_Param_NumItems);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->GiveAllConsumables(Z_Param_NumItems);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execGiveAllIngredients)
{
    P_GET_PROPERTY(UIntProperty, Z_Param_NumIngredients);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->GiveAllIngredients(Z_Param_NumIngredients);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execGiveUsefulThings)
{
    P_GET_PROPERTY(UIntProperty, Z_Param_NumOfUsefulThings);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->GiveUsefulThings(Z_Param_NumOfUsefulThings);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execWannaGun)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->WannaGun();
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execGiveCheatInventory)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->GiveCheatInventory();
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execTeleportToLocation)
{
    P_GET_PROPERTY(UFloatProperty, Z_Param_X);
    P_GET_PROPERTY(UFloatProperty, Z_Param_Y);
    P_GET_PROPERTY(UFloatProperty, Z_Param_Z);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->TeleportToLocation(Z_Param_X, Z_Param_Y, Z_Param_Z);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execSetSafeZoneLocationToPlayer)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->SetSafeZoneLocationToPlayer();
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execSetSafeZoneRadius)
{
    P_GET_PROPERTY(UFloatProperty, Z_Param_NewRadius);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->SetSafeZoneRadius(Z_Param_NewRadius);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execRespawnPlayerServer)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->RespawnPlayerServer();
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execTestInfJumps)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->TestInfJumps();
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execGiveBluGlo)
{
    P_GET_PROPERTY(UIntProperty, Z_Param_Amount);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->GiveBluGlo(Z_Param_Amount);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execSpawnAIGroup)
{
    P_GET_PROPERTY(UStrProperty, Z_Param_SpawnGroupName);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->SpawnAIGroup(Z_Param_SpawnGroupName, false);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execSpawnAIGroupFromExternalSpawner)
{
    P_GET_PROPERTY(UStrProperty, Z_Param_SpawnGroupName);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->SpawnAIGroup(Z_Param_SpawnGroupName, true);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execSendMissionEvent)
{
    P_GET_PROPERTY(UStrProperty, Z_Param_MissionEventName);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->SendMissionEvent(Z_Param_MissionEventName);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execLoadMission)
{
    P_GET_PROPERTY(UStrProperty, Z_Param_MissionName);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->LoadMission(Z_Param_MissionName);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execTeleportToMapMarker)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->TeleportToMapMarker();
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execTeleportToMissionActor)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->TeleportToMissionActor();
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execDumpAllActiveMissions)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->DumpAllActiveMissions();
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execSimulateLoot)
{
    P_GET_PROPERTY(UNameProperty, Z_Param_TierGroup);
    P_GET_PROPERTY(UIntProperty, Z_Param_LootTier);
    P_GET_PROPERTY(UIntProperty, Z_Param_LootLevel);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->SimulateLoot(Z_Param_TierGroup, Z_Param_LootTier, Z_Param_LootLevel);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execToggleInvincibleCornerstones)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->ToggleInvincibleCornerstones();
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execSetCapturePercentage)
{
    P_GET_PROPERTY(UFloatProperty, Z_Param_NewCapturePercentage);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->SetCapturePercentage(Z_Param_NewCapturePercentage);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execCountPlayerBuiltBuildingActors)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->CountPlayerBuiltBuildingActors();
    P_NATIVE_END;
}

void UFortCheatManager::Fly()
{
#if WITH_SERVER_CODE
    // 4.1's (0xF25090). A client asks its server; the server toggles between flying and walking by the pawn's own
    // bCheatFlying, and sends the pawn's ClientCheatFly or ClientCheatWalk. The pawn isn't locally controlled on the
    // dedicated server, so the RPC's body (Core's ClientCheat*_Implementation, ACharacter::HookCheatMovement) runs here too.
    APlayerController* PlayerController = GetOuterAPlayerController();
    if (!PlayerController)
    {
        return;
    }
    if (PlayerController->GetNetMode() == NM_Client)
    {
        if (AFortPlayerController* FortPlayerController = Cast<AFortPlayerController>(PlayerController))
        {
            FortPlayerController->ServerCheat(TEXT("Fly"));
        }
        return;
    }
    ACharacter* Character = Cast<ACharacter>(PlayerController->GetPawn());
    if (!Character)
    {
        return;
    }
    UCharacterMovementComponent* Movement = Character->CharacterMovement;
    const bool bFlying = Movement && Movement->bCheatFlying;
    PlayerController->ClientMessage(bFlying ? TEXT("[Fly Cheat Disabled] Back to the ground with you") : TEXT("[Fly Cheat Enabled] You feel much lighter"));
    UFunction* const Function = bFlying ? ACharacter::StaticFunction_ClientCheatWalk() : ACharacter::StaticFunction_ClientCheatFly();
    Reflection::FParams Params(Function);
    Params.Call(Character);
    if (const int32_t Index = Finder::ImplementationIndex(Function); Index >= 0)
    {
        CallVirtual<void>(Character, Index);
    }
#endif
}

void UFortCheatManager::BuildFree()
{
#if WITH_SERVER_CODE
    // 4.1's (0xF1B070): the controller's replicated bBuildFree, which its building cost checks read, flips.
    AFortPlayerController* PlayerController = GetPlayerController();
    if (!PlayerController || !AFortPlayerController::HasBuildFreeFlag())
    {
        return;
    }
    PlayerController->bBuildFree = !PlayerController->bBuildFree;
    PlayerController->ClientMessage(FString::Printf(TEXT("BuildFree is %d"), static_cast<bool>(PlayerController->bBuildFree) ? 1 : 0));
#endif
}

void UFortCheatManager::GiveAthenaFullKit()
{
#if WITH_SERVER_CODE
    // 4.1's (0xF2BF80).
    CheatScript(TEXT("GiveAthenaFullKit"));
#endif
}

void UFortCheatManager::God()
{
#if WITH_SERVER_CODE
    // 4.1's (0xF2C820), UCheatManager::God's override: the possessed pawn's replicated bIsInvulnerable flips.
    APlayerController* PlayerController = GetOuterAPlayerController();
    if (!PlayerController)
    {
        return;
    }
    AFortPawn* Pawn = Cast<AFortPawn>(PlayerController->GetPawn());
    if (!Pawn || !AFortPawn::HasInvulnerable())
    {
        PlayerController->ClientMessage(TEXT("No FortPawn* possessed"));
        return;
    }
    if (Pawn->bIsInvulnerable)
    {
        Pawn->bIsInvulnerable = false;
        PlayerController->ClientMessage(TEXT("God Mode off"));
    }
    else
    {
        Pawn->bIsInvulnerable = true;
        PlayerController->ClientMessage(TEXT("God mode on"));
    }
#endif
}

bool UFortCheatManager::GetPlayerViewPoint(FVector& OutLocation, FRotator& OutRotation) const
{
    AFortPlayerController* const PlayerController = GetPlayerController();
    APawn* const Pawn = PlayerController ? PlayerController->GetPawn() : nullptr;
    if (!Pawn)
    {
        return false;
    }
    // On a server the camera manager's view is the one the player's client sends (ServerUpdateCamera). From the pawn's
    // head, the way its moves say it looks, where there is none, or an old one from somewhere else.
    constexpr float FarthestCamera = 5000.0f;
    FVector Origin;
    FVector Extent;
    Pawn->GetActorBounds(true, Origin, Extent);
    APlayerCameraManager* const CameraManager = APlayerCameraManager::HasCameraView() ? static_cast<APlayerCameraManager*>(PlayerController->PlayerCameraManager) : nullptr;
    const FVector Camera = CameraManager ? CameraManager->GetCameraLocation() : FVector();
    const bool bCamera = CameraManager && (Camera - Origin).Size() < FarthestCamera;
    OutLocation = bCamera ? Camera : FVector(Origin.X, Origin.Y, Origin.Z + Extent.Z);
    OutRotation = bCamera ? CameraManager->GetCameraRotation() : PlayerController->GetControlRotation();
    return true;
}

void UFortCheatManager::Teleport()
{
#if WITH_SERVER_CODE
    // From 5.21 UFortCheatManager's override of UCheatManager::Teleport (vtable slot 74, 5.30 0x3A74248) is the shared empty
    // function (5.30 0x2C79C0, 14.40 0x9B38A0; #370). 21.40's (0x14AAF2EC0) marks the camera and calls UCheatManager's:
    // a trace from the view point, then the pawn's TeleportTo 4 uu off what it hit. That failed more often than not
    // (#1259): the pawn's middle goes there, so its capsule starts in the ground and AActor::TeleportTo gives up when one
    // step doesn't free it; nothing hit means the world's origin; nobody is told either way. The same steps here, with the
    // capsule clear of the surface.
    AFortPlayerController* const PlayerController = GetPlayerController();
    APawn* const Pawn = LivePawnOf(PlayerController);
    FVector Start;
    FRotator View;
    if (!Pawn || !GetPlayerViewPoint(Start, View))
    {
        Reply(TEXT("You have no pawn to teleport (dead, or in the aircraft)"));
        return;
    }
    // UCheatManager's own reach.
    constexpr float Reach = 1000000.0f;
    constexpr float Clearance = 4.0f;
    const FVector Direction = View.Vector();
    const FVector End = Start + Direction * Reach;
    TArray<AActor*> Ignored;
    AFortPlayerPawn* const PlayerPawn = Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(Pawn));
    if (AActor* const Vehicle = PlayerPawn ? PlayerPawn->GetVehicleActor() : nullptr)
    {
        Ignored.Add(Vehicle);
    }
    // Simple collision, which the pawn stands on, not a tree's leaves. From Chapter 2 a water body doesn't block the
    // Visibility trace, which goes on to its bed: the nearer of the two.
    FVector Hit;
    FVector Normal(0.0f, 0.0f, 1.0f);
    UObject* HitActor = nullptr;
    UObject* HitComponent = nullptr;
    bool bHit = UKismetSystemLibrary::LineTraceSingle(Pawn, Start, End, 0, false, true, Hit, HitActor, HitComponent, &Normal, Ignored);
    const uint8_t WaterTraceType = AFortAthenaMapInfo::GetWaterTraceType();
    FVector Surface;
    if (WaterTraceType != UCollisionProfile::TraceTypeQuery_MAX && UKismetSystemLibrary::LineTraceSingle(Pawn, Start, End, WaterTraceType, false, true, Surface, Ignored)
        && (!bHit || (Surface - Start).Size() < (Hit - Start).Size()))
    {
        Hit = Surface;
        Normal = FVector(0.0f, 0.0f, 1.0f);
        HitActor = nullptr;
        bHit = true;
    }
    if (!bHit)
    {
        UE_LOG(LogFortCheats, Log, TEXT("Teleport: %s looks at nothing from X=%.1f Y=%.1f Z=%.1f (pitch %.1f, yaw %.1f)"), *GetNameSafe(PlayerController), Start.X, Start.Y, Start.Z, View.Pitch, View.Yaw);
        Reply(TEXT("There's nothing to teleport to where you look"));
        return;
    }

    // As far off the surface as the capsule reaches towards it, then higher, then back towards the player.
    ACharacter* const Character = Cast<ACharacter>(reinterpret_cast<UObject*>(Pawn));
    UCapsuleComponent* const Capsule = Character ? static_cast<UCapsuleComponent*>(Character->CapsuleComponent) : nullptr;
    const float CapsuleHalfHeight = Capsule ? Capsule->GetScaledCapsuleHalfHeight() : 0.0f;
    const float CapsuleRadius = Capsule ? Capsule->GetScaledCapsuleRadius() : 0.0f;
    // The player's capsule standing, where the build can't say.
    const float HalfHeight = CapsuleHalfHeight > 0.0f ? CapsuleHalfHeight : 96.0f;
    const float Radius = CapsuleRadius > 0.0f ? CapsuleRadius : 42.0f;
    const FVector Beside = Hit + Normal * ((HalfHeight - Radius) * FMath::Abs(Normal.Z) + Radius + Clearance);
    TArray<FVector> Spots;
    for (const float Up : { 0.0f, 50.0f, 100.0f, 200.0f })
    {
        Spots.Add(Beside + FVector(0.0f, 0.0f, Up));
    }
    const float Distance = (Hit - Start).Size();
    for (const float Back : { 150.0f, 300.0f, 600.0f })
    {
        if (Back < Distance)
        {
            Spots.Add(Beside - Direction * Back);
        }
    }
    FString Error;
    if (!TeleportPlayerPawn(PlayerController, Pawn, Spots, Error))
    {
        UE_LOG(LogFortCheats, Log, TEXT("Teleport: no room for %s at X=%.1f Y=%.1f Z=%.1f (%s)"), *GetNameSafe(PlayerController), Hit.X, Hit.Y, Hit.Z, *GetNameSafe(HitActor));
        Reply(Error);
        return;
    }
    const FVector Location = Pawn->GetTransform().GetLocation();
    UE_LOG(LogFortCheats, Log, TEXT("Teleport: %s to X=%.1f Y=%.1f Z=%.1f, %.0f m away (hit %s at Z=%.1f)"), *GetNameSafe(PlayerController), Location.X, Location.Y, Location.Z,
        Distance / 100.0f, *GetNameSafe(HitActor), Hit.Z);
    Reply(FString::Printf(TEXT("Teleported %.0f m"), Distance / 100.0f));
#endif
}

#if WITH_SERVER_CODE
static uint8_t TeamOf(AController* Controller)
{
    AFortPlayerStateAthena* const PlayerState = Controller ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Controller->PlayerState))) : nullptr;
    return PlayerState ? static_cast<uint8_t>(PlayerState->TeamIndex) : 0;
}

// The match's Epic bots still in it.
static TArray<AFortAthenaAIBotController*> AliveBotsOf(AFortGameModeAthena* GameMode)
{
    TArray<AFortAthenaAIBotController*> Bots;
    if (GameMode && AFortGameModeAthena::HasAliveBots())
    {
        for (AFortAthenaAIBotController* const Bot : static_cast<const TArray<AFortAthenaAIBotController*>&>(GameMode->AliveBots))
        {
            if (LivePawnOf(reinterpret_cast<AController*>(Bot)))
            {
                Bots.Add(Bot);
            }
        }
    }
    return Bots;
}

// AFortGameModeAthena::GetCurrent for a Battle Royale match, not a Creative island: its games end and fill up their own way.
static AFortGameModeAthena* BattleRoyaleMatchOf(AFortPlayerController* PlayerController)
{
    UWorld* const World = PlayerController ? PlayerController->GetWorld() : nullptr;
    return World && !AFortPlayerControllerAthena::IsCreativeMatch(reinterpret_cast<UObject*>(World)) ? AFortGameModeAthena::GetCurrent(PlayerController) : nullptr;
}
#endif

// The cheats from here to CheatMountExitVan are empty (#1260; 14.40: the shared execs 0xA8CA20,
// 0x1333350, 0x135AFD0, and 0xA8CC00, which only frees its string). Each does what its name says through the
// game's own function for it: best guesses, as no build shows Epic's.

void UFortCheatManager::SwitchTeam()
{
    SwitchTeam(FString());
}

void UFortCheatManager::SwitchTeam(const FString& Arguments)
{
#if WITH_SERVER_CODE
    AFortPlayerController* const PlayerController = GetPlayerController();
    AFortGameModeAthena* const GameMode = BattleRoyaleMatchOf(PlayerController);
    AFortGameStateAthena* const GameState = GameMode ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(GameMode->GetWorld()->GetGameState())) : nullptr;
    UFortPlaylistAthena* const Playlist = GameState && AFortGameStateAthena::HasCurrentPlaylist() ? GameState->GetCurrentPlaylist() : nullptr;
    if (!Playlist || !UFortPlaylist::HasDefaultFirstTeam() || !UFortPlaylist::HasDefaultLastTeam()
        || !Finder::ResolveAttemptChangeTeamLive(FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortPlayerControllerAthena:ServerSetTeam")))
    {
        Reply(TEXT("SwitchTeam needs a Battle Royale match with teams"));
        return;
    }
    const uint8_t First = Playlist->DefaultFirstTeam;
    const uint8_t Last = Playlist->DefaultLastTeam;
    const uint8_t Team = TeamOf(PlayerController);
    if (First >= Last || !LivePawnOf(PlayerController))
    {
        Reply(First >= Last ? TEXT("This playlist has no other team") : TEXT("You can only switch teams while you're in the match"));
        return;
    }
    // The playlist's teams start at DefaultFirstTeam (3): a player counts them from 1.
    const int32_t NumTeams = Last - First + 1;
    const int32_t Number = Team < First || Team > Last ? 0 : Team - First + 1;
    const TArray<FString> Words = SplitWords(Arguments);
    int32_t NewNumber = Number % NumTeams + 1;
    if (Words.Num() > 0)
    {
        bool bNumber = Words.Num() == 1;
        for (int32_t Index = 0; Index < Words[0].Len(); ++Index)
        {
            bNumber = bNumber && Words[0][Index] >= L'0' && Words[0][Index] <= L'9';
        }
        NewNumber = bNumber && Words[0].Len() <= 4 ? FCString::Atoi(*Words[0]) : 0;
        if (NewNumber < 1 || NewNumber > NumTeams)
        {
            Reply(bNumber ? FString::Printf(TEXT("This match has teams 1 to %d, no team %s"), NumTeams, *Words[0])
                          : FString::Printf(TEXT("Usage: switchteam [team], a team from 1 to %d; the next one without a number"), NumTeams));
            return;
        }
        if (NewNumber == Number)
        {
            Reply(FString::Printf(TEXT("You are on team %d already (teams 1 to %d)"), Number, NumTeams));
            return;
        }
    }
    const uint8_t NewTeam = static_cast<uint8_t>(First + NewNumber - 1);
    UFortKismetLibrary::ChangeTeam(reinterpret_cast<AActor*>(PlayerController), nullptr, NewTeam, FGameplayTagContainer());
    if (TeamOf(PlayerController) != NewTeam)
    {
        // Outside a playlist with team switching AttemptChangeTeam (15.21 0x26E0C80) asks the reservation beacon first, which
        // moves a whole party and only for its leader, into a team with room for it. The cheat moves one player: the change
        // itself, which AttemptChangeTeam ends in.
        CallVirtual<bool>(static_cast<AFortGameMode*>(GameMode), Natives::AFortGameMode_AttemptChangeTeamInfoForControllerIndex, static_cast<uint32_t>(NewTeam), PlayerController);
    }
    if (TeamOf(PlayerController) != NewTeam)
    {
        Reply(FString::Printf(TEXT("The game didn't let you change to team %d"), NewNumber));
        return;
    }
    const bool bJoinedSquad = GameMode->JoinSquadOfNewTeam(Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerController->PlayerState))));
    Reply(FString::Printf(TEXT("You are on team %d now (it was %d; teams 1 to %d)%s"), NewNumber, Number, NumTeams, bJoinedSquad ? TEXT("") : TEXT(". Its squad is full, so you're in a squad of your own")));
#endif
}

#if WITH_SERVER_CODE
// The players who see their enemies in this world (showenemies), and the timer that keeps their lists up to date.
static TArray<TWeakObjectPtr<AFortPlayerController>> EnemyViewers;
static FTimerHandle EnemyViewTimer;
static TWeakObjectPtr<UWorld> EnemyViewWorld;
// Tells the cheat's entries from a reveal's.
static constexpr const wchar_t* EnemyViewGroup = L"CoreShowEnemies";

static UFortControllerComponent_IndicatedActorManagement* IndicatedActorsOf(AFortPlayerController* Player)
{
    AFortPlayerControllerAthena* const Athena = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(Player));
    return Athena && UFortControllerComponent_IndicatedActorManagement::StaticClass() && FIndicatedActorData::StaticStruct() ? Athena->IndicatedActorManagementComponent : nullptr;
}

// The pawns of the living players and bots on other teams.
static TArray<AActor*> LivingEnemiesOf(AFortPlayerController* Player)
{
    TArray<AActor*> Enemies;
    AFortGameModeAthena* const GameMode = BattleRoyaleMatchOf(Player);
    AFortGameStateAthena* const GameState = GameMode ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(GameMode->GetWorld()->GetGameState())) : nullptr;
    if (!GameState)
    {
        return Enemies;
    }
    const uint8_t Team = TeamOf(Player);
    for (APlayerState* const PlayerState : static_cast<const TArray<APlayerState*>&>(GameState->PlayerArray))
    {
        AController* const Controller = PlayerState ? Cast<AController>(reinterpret_cast<UObject*>(PlayerState->GetOwner())) : nullptr;
        APawn* const Pawn = Controller != static_cast<AController*>(Player) ? LivePawnOf(Controller) : nullptr;
        if (Pawn && TeamOf(Controller) != Team && !UFortServerBotManagerAthena::IsNonParticipant(reinterpret_cast<const UObject*>(Controller)))
        {
            Enemies.AddUnique(reinterpret_cast<AActor*>(Pawn));
        }
    }
    return Enemies;
}

// Brings the player's list to Enemies. The client draws each entry at its actor's own place every frame (15.21
// STeamIndicatorLayer::BuildIndicators 0x58F8200), so an entry is only sent as an enemy comes in or goes out, never for a
// move, and one whose pawn isn't relevant to the player yet shows once it is. A reveal's entry stays as it is.
static void UpdateEnemyView(AFortPlayerController* Player, const TArray<AActor*>& Enemies)
{
    UFortControllerComponent_IndicatedActorManagement* const Component = IndicatedActorsOf(Player);
    if (!Component)
    {
        return;
    }
    const FString Group(EnemyViewGroup);
    FStructOnScope DataScope(FIndicatedActorData::StaticStruct());
    FIndicatedActorData& Data = *reinterpret_cast<FIndicatedActorData*>(DataScope.GetStructMemory());
    Data.GroupIdentifier = Group;
    Data.Duration = 0.0f;
    Data.StepTime = 0.0f;
    Data.bIncludeSquad = false;
    Data.ShareActorWith = 0;
    Data.IndicatorOffset = FVector(0.0f, 0.0f, 90.0f);
    if (Enemies.Num() == 0)
    {
        Component->RemoveGroupFromIndicatedList(Group, Data.IndicatedType, false);
        return;
    }
    TArray<AActor*> Missing = Enemies;
    TArray<AActor*> Gone;
    TStructArray<FIndicatedActorInfoEntry>& Entries = Component->GetMember_IndicatedActorList().Entries;
    for (int32_t Index = 0; Index < Entries.Num(); ++Index)
    {
        AActor* const Actor = Entries[Index].Actor;
        FIndicatedActorData& Shown = Entries[Index].Data;
        if (Enemies.Contains(Actor))
        {
            Missing.RemoveSingle(Actor);
        }
        else if (Shown.GroupIdentifier == Group)
        {
            Gone.Add(Actor);
        }
    }
    for (AActor* const Actor : Gone)
    {
        Component->RemoveActorFromIndicatedList(Actor, Data.IndicatedType, false);
    }
    if (Missing.Num() > 0)
    {
        Component->AddActorsToIndicatedList(Missing, Data);
    }
}

static void UpdateEnemyViews()
{
    UWorld* const World = EnemyViewWorld.Get();
    AFortGameStateAthena* const GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    const bool bMatchOver = !GameState || GameState->GamePhase == EAthenaGamePhase::GetEndGame();
    for (const TWeakObjectPtr<AFortPlayerController>& Viewer : EnemyViewers)
    {
        if (AFortPlayerController* const Player = Viewer.Get())
        {
            UpdateEnemyView(Player, bMatchOver ? TArray<AActor*>() : LivingEnemiesOf(Player));
        }
    }
    EnemyViewers.RemoveAll([bMatchOver](const TWeakObjectPtr<AFortPlayerController>& Viewer) { return bMatchOver || !Viewer.Get(); });
    if (World && EnemyViewers.Num() == 0)
    {
        World->GetTimerManager().ClearTimer(EnemyViewTimer);
    }
}
#endif

void UFortCheatManager::ShowEnemies(const FString& Arguments)
{
#if WITH_SERVER_CODE
    const TArray<FString> Words = SplitWords(Arguments);
    const FString Word = Words.Num() == 0 ? FString() : Words[0].ToLower();
    if (Words.Num() > 1 || (!Word.IsEmpty() && !Word.Equals(TEXT("on")) && !Word.Equals(TEXT("off"))))
    {
        Reply(TEXT("Usage: showenemies [on | off], an icon on every enemy near you that only you see; without on or off it toggles"));
        return;
    }
    AFortPlayerController* const PlayerController = GetPlayerController();
    AFortGameModeAthena* const GameMode = BattleRoyaleMatchOf(PlayerController);
    if (!GameMode)
    {
        Reply(TEXT("ShowEnemies needs a Battle Royale match"));
        return;
    }
    // Before 12.00 nothing the server sends to one player draws an actor: a squad marker goes to the whole squad and stays
    // where it was put.
    if (!IndicatedActorsOf(PlayerController))
    {
        Reply(TEXT("This version of Fortnite can't show you where enemies are (12.00 and later can)"));
        return;
    }
    UWorld* const World = GameMode->GetWorld();
    if (EnemyViewWorld.Get() != World)
    {
        EnemyViewers.Empty();
        EnemyViewTimer = FTimerHandle();
        EnemyViewWorld = World;
    }
    const bool bWasOn = EnemyViewers.ContainsByPredicate([PlayerController](const TWeakObjectPtr<AFortPlayerController>& Viewer) { return Viewer.Get() == PlayerController; });
    const bool bEnable = Word.IsEmpty() ? !bWasOn : Word.Equals(TEXT("on"));
    AFortGameStateAthena* const GameState = Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState()));
    if (bEnable && (!GameState || GameState->GamePhase == EAthenaGamePhase::GetEndGame()))
    {
        Reply(TEXT("The match is over"));
        return;
    }
    const TArray<AActor*> Enemies = bEnable ? LivingEnemiesOf(PlayerController) : TArray<AActor*>();
    UpdateEnemyView(PlayerController, Enemies);
    if (!bEnable)
    {
        EnemyViewers.RemoveAll([PlayerController](const TWeakObjectPtr<AFortPlayerController>& Viewer) { return !Viewer.Get() || Viewer.Get() == PlayerController; });
        if (EnemyViewers.Num() == 0)
        {
            World->GetTimerManager().ClearTimer(EnemyViewTimer);
        }
        Reply(TEXT("Enemies OFF: you no longer see where they are"));
        return;
    }
    if (!bWasOn)
    {
        EnemyViewers.Emplace(PlayerController);
    }
    // Who is in, out or on another team is looked at once a second.
    constexpr float UpdateInterval = 1.0f;
    World->GetTimerManager().SetTimer(EnemyViewTimer, FTimerDelegate::CreateLambda([]() { UpdateEnemyViews(); }), UpdateInterval, true);
    APawn* const Pawn = LivePawnOf(PlayerController);
    float Nearest = -1.0f;
    for (AActor* const Enemy : Enemies)
    {
        const float Distance = Pawn ? FVector::Dist(Pawn->GetTransform().GetLocation(), Enemy->GetTransform().GetLocation()) : -1.0f;
        Nearest = Nearest < 0.0f || Distance < Nearest ? Distance : Nearest;
    }
    Reply(FString::Printf(TEXT("Enemies ON: an icon marks each one near enough for your game to know, only you see it (%d left%s; showenemies off ends it)"), Enemies.Num(),
        Nearest >= 0.0f ? *FString::Printf(TEXT(", the nearest %.0f m away"), Nearest / 100.0f) : TEXT("")));
#endif
}

void UFortCheatManager::AthenaForceVictory(bool bVictory)
{
#if WITH_SERVER_CODE
    AFortPlayerController* const PlayerController = GetPlayerController();
    AFortGameModeAthena* const GameMode = BattleRoyaleMatchOf(PlayerController);
    if (!GameMode || !AFortGameModeAthena::HasAlivePlayers())
    {
        Reply(TEXT("AthenaForceVictory needs a Battle Royale match"));
        return;
    }
    const uint8_t Team = TeamOf(PlayerController);
    TArray<uint8_t> Winners;
    if (bVictory)
    {
        Winners.Add(Team);
    }
    else
    {
        TArray<AController*> Others;
        for (AFortPlayerControllerAthena* const Player : static_cast<const TArray<AFortPlayerControllerAthena*>&>(GameMode->AlivePlayers))
        {
            Others.Add(reinterpret_cast<AController*>(Player));
        }
        for (AFortAthenaAIBotController* const Bot : AliveBotsOf(GameMode))
        {
            Others.Add(reinterpret_cast<AController*>(Bot));
        }
        const int32_t Winner = Others.IndexOfByPredicate([Team](AController* Other) { return Other && TeamOf(Other) != Team; });
        if (Winner != INDEX_NONE)
        {
            Winners.Add(TeamOf(Others[Winner]));
        }
    }
    const int32_t WinningTeam = Winners.Num() > 0 ? static_cast<int32_t>(Winners[0]) : 0;
    if (!GameMode->EndMatchForTeams(Winners))
    {
        Reply(TEXT("The match can't be ended (it's over already, or this build has no way to)"));
        return;
    }
    UE_LOG(LogFortCheats, Log, TEXT("AthenaForceVictory: %s ends the match, team %d wins"), *GetNameSafe(PlayerController), WinningTeam);
    Reply(bVictory ? FString(TEXT("Your team wins the match")) : WinningTeam ? FString::Printf(TEXT("Your team loses the match to team %d"), WinningTeam) : FString(TEXT("Your team loses the match")));
#endif
}

void UFortCheatManager::AthenaForceVictory_Delayed(bool bVictory, float DelayTime)
{
#if WITH_SERVER_CODE
    AFortGameModeAthena* const GameMode = BattleRoyaleMatchOf(GetPlayerController());
    if (DelayTime <= 0.0f || !GameMode)
    {
        AthenaForceVictory(bVictory);
        return;
    }
    FTimerHandle Handle;
    GameMode->GetWorld()->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateLambda([WeakThis = TWeakObjectPtr<UFortCheatManager>(this), bVictory]()
    {
        if (UFortCheatManager* const This = WeakThis.Get())
        {
            This->AthenaForceVictory(bVictory);
        }
    }), DelayTime, false);
    Reply(FString::Printf(TEXT("The match ends in %.0f s"), DelayTime));
#endif
}

void UFortCheatManager::StartMinigame()
{
#if WITH_SERVER_CODE
    AFortPlayerControllerAthena* const PlayerController = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(GetPlayerController()));
    AFortMinigame* const Minigame = PlayerController ? PlayerController->GetMinigame() : nullptr;
    UFunction* const Function = Minigame ? AFortMinigame::FindStaticFunction_StartMinigame() : nullptr;
    if (!Function)
    {
        Reply(TEXT("You aren't on an island with a game to start"));
        return;
    }
    // The build's own, intact (14.40).
    Reflection::FParams Params(Function, true);
    Params.Set(L"InstigatorPC", PlayerController);
    Params.Call(reinterpret_cast<UObject*>(Minigame));
    Reply(FString::Printf(TEXT("%s asked to start"), *Minigame->GetName()));
#endif
}

void UFortCheatManager::BotFillUp(int32_t Amount)
{
#if WITH_SERVER_CODE
    AFortGameModeAthena* const GameMode = BattleRoyaleMatchOf(GetPlayerController());
    if (Amount < 1 || !GameMode || !AFortGameModeAthena::HasAlivePlayers() || !AFortGameModeAthena::HasAliveBots())
    {
        Reply(Amount < 1 ? TEXT("Usage: botfillup <players>: Phoebe bots until so many players and bots are in the match")
                         : TEXT("BotFillUp needs a Battle Royale match with Epic's player bots (11.00+)"));
        return;
    }
    const int32_t Now = static_cast<const TArray<AFortPlayerControllerAthena*>&>(GameMode->AlivePlayers).Num() + static_cast<const TArray<AFortAthenaAIBotController*>&>(GameMode->AliveBots).Num();
    if (Now >= Amount)
    {
        Reply(FString::Printf(TEXT("There are %d players and bots already"), Now));
        return;
    }
    // SpawnBot says how many came, 50 at most.
    SpawnBot(FString::Printf(TEXT("%d"), Amount - Now));
#endif
}

void UFortCheatManager::BotSpectate(const FString& BotCommand)
{
#if WITH_SERVER_CODE
    AFortPlayerController* const PlayerController = GetPlayerController();
    const TArray<AFortAthenaAIBotController*> Bots = AliveBotsOf(BattleRoyaleMatchOf(PlayerController));
    const FString Name = JoinedName(BotCommand);
    if (Name.Equals(TEXT("stop"), ESearchCase::IgnoreCase) || Name.Equals(TEXT("off"), ESearchCase::IgnoreCase))
    {
        APawn* const Pawn = PlayerController ? PlayerController->GetPawn() : nullptr;
        if (PlayerController)
        {
            PlayerController->SetViewTargetWithBlend(Pawn ? reinterpret_cast<AActor*>(Pawn) : reinterpret_cast<AActor*>(PlayerController));
        }
        Reply(TEXT("You see yourself again"));
        return;
    }
    if (Bots.Num() == 0)
    {
        Reply(TEXT("No Phoebe bots are alive in this match (11.00+)"));
        return;
    }
    int32_t Index = 0;
    if (Name.IsEmpty())
    {
        const AActor* const Viewed = Natives::AController_GetViewTargetIndex >= 0 ? PlayerController->GetViewTarget() : nullptr;
        const int32_t Current = Bots.IndexOfByPredicate([Viewed](AFortAthenaAIBotController* Bot) { return reinterpret_cast<const AActor*>(reinterpret_cast<AController*>(Bot)->GetPawn()) == Viewed; });
        Index = (Current + 1) % Bots.Num();
    }
    else
    {
        Index = Bots.IndexOfByPredicate([&Name](AFortAthenaAIBotController* Bot) { return PlayerNameOf(reinterpret_cast<AController*>(Bot)).StartsWith(*Name, ESearchCase::IgnoreCase); });
        if (Index == INDEX_NONE)
        {
            Reply(FString::Printf(TEXT("No living bot's name starts with '%s'"), *Name));
            return;
        }
    }
    AController* const Bot = reinterpret_cast<AController*>(Bots[Index]);
    // The player keeps their pawn, and their camera comes back to it when the bot's is gone.
    if (!PlayerController->SetViewTargetWithBlend(reinterpret_cast<AActor*>(Bot->GetPawn())))
    {
        Reply(TEXT("This build can't move your camera"));
        return;
    }
    Reply(FString::Printf(TEXT("You watch %s (%d of %d; botspectate: the next one, botspectate stop: yourself). Your own pawn stays where it is"), *PlayerNameOf(Bot), Index + 1, Bots.Num()));
#endif
}

#if WITH_SERVER_CODE
// One dogpile a match, whoever asked last.
static FTimerHandle DogpileTimer;
static TWeakObjectPtr<UWorld> DogpileWorld;

static bool ClearDogpile()
{
    UWorld* const World = DogpileWorld.Get();
    if (World)
    {
        World->GetTimerManager().ClearTimer(DogpileTimer);
    }
    DogpileWorld = nullptr;
    return World != nullptr;
}
#endif

void UFortCheatManager::BotStartDogpile()
{
#if WITH_SERVER_CODE
    // Epic's likely sent AFortPlayerControllerAthena::ClientBotStartDogpile (DogpilePosition) to its automated clients, which
    // no one here has: the match's own bots hear of the player there, as of a fight, until told to stop.
    AFortPlayerController* const PlayerController = GetPlayerController();
    APawn* const Pawn = LivePawnOf(PlayerController);
    AFortGameModeAthena* const GameMode = BattleRoyaleMatchOf(PlayerController);
    const int32_t NumBots = AliveBotsOf(GameMode).Num();
    if (!Pawn || NumBots == 0 || !AFortAthenaAIBotController::HasQueueStim())
    {
        Reply(Pawn ? TEXT("No Phoebe bots to call in this match (11.00+)") : TEXT("You have no pawn for the bots to come to"));
        return;
    }
    ClearDogpile();
    const auto CallBots = [WeakPlayer = TWeakObjectPtr<AFortPlayerController>(PlayerController), Location = Pawn->GetTransform().GetLocation()]()
    {
        AFortPlayerController* const Player = WeakPlayer.Get();
        APawn* const Target = LivePawnOf(Player);
        if (!Target)
        {
            return;
        }
        const uint8_t Team = TeamOf(Player);
        for (AFortAthenaAIBotController* const Bot : AliveBotsOf(BattleRoyaleMatchOf(Player)))
        {
            if (TeamOf(reinterpret_cast<AController*>(Bot)) != Team)
            {
                Bot->QueueStim(reinterpret_cast<AActor*>(Target), Location, FVector(), EStimType::GetEnemy(), 1.0f, FName());
            }
        }
    };
    // Core's rate: a bot forgets what it hears of once.
    constexpr float CallInterval = 5.0f;
    CallBots();
    DogpileWorld = GameMode->GetWorld();
    GameMode->GetWorld()->GetTimerManager().SetTimer(DogpileTimer, FTimerDelegate::CreateLambda(CallBots), CallInterval, true);
    Reply(FString::Printf(TEXT("%d bots are called to where you stand (botstopdogpile ends it)"), NumBots));
#endif
}

void UFortCheatManager::BotStopDogpile()
{
#if WITH_SERVER_CODE
    Reply(ClearDogpile() ? TEXT("The bots go their own way again") : TEXT("No dogpile is on"));
#endif
}

void UFortCheatManager::StartLavaMovement()
{
#if WITH_SERVER_CODE
    AFortPlayerController* const PlayerController = GetPlayerController();
    UClass* const MutatorClass = AFortAthenaMutator_Fill::StaticClass();
    int32_t Floors = 0;
    for (AActor* const Actor : PlayerController && MutatorClass ? UGameplayStatics::GetAllActorsOfClass(PlayerController, MutatorClass) : TArray<AActor*>())
    {
        AFortAthenaMutator_Fill* const Mutator = Cast<AFortAthenaMutator_Fill>(reinterpret_cast<UObject*>(Actor));
        if (AAthenaFillFloor* const Lava = Mutator ? static_cast<AAthenaFillFloor*>(Mutator->LavaFloor) : nullptr)
        {
            ++Floors;
            Reply(Lava->StartMovementNow(Mutator));
        }
    }
    if (Floors == 0)
    {
        Reply(TEXT("There's no lava in this match (The Floor Is Lava)"));
    }
#endif
}

void UFortCheatManager::StartFillFloorMovement()
{
#if WITH_SERVER_CODE
    // Any ABuildingFillFloor, not only The Floor Is Lava's (15.20: Save the World's LavaFloor_Starlight). Before 11.21 the
    // class is the mutator's AAthenaFillFloor.
    AFortPlayerController* const PlayerController = GetPlayerController();
    UClass* const BaseClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.BuildingFillFloor");
    UClass* const FloorClass = BaseClass ? BaseClass : AAthenaFillFloor::StaticClass();
    UClass* const MutatorClass = AFortAthenaMutator_Fill::StaticClass();
    const TArray<AActor*> Mutators = PlayerController && MutatorClass ? UGameplayStatics::GetAllActorsOfClass(PlayerController, MutatorClass) : TArray<AActor*>();
    int32_t Floors = 0;
    for (AActor* const Actor : PlayerController && FloorClass ? UGameplayStatics::GetAllActorsOfClass(PlayerController, FloorClass) : TArray<AActor*>())
    {
        AFortAthenaMutator_Fill* Fill = nullptr;
        for (AActor* const Mutator : Mutators)
        {
            AFortAthenaMutator_Fill* const Candidate = reinterpret_cast<AFortAthenaMutator_Fill*>(Mutator);
            Fill = reinterpret_cast<AActor*>(static_cast<AAthenaFillFloor*>(Candidate->LavaFloor)) == Actor ? Candidate : Fill;
        }
        ++Floors;
        Reply(reinterpret_cast<AAthenaFillFloor*>(Actor)->StartMovementNow(Fill));
    }
    if (Floors == 0)
    {
        Reply(TEXT("There's no rising floor in this match"));
    }
#endif
}

void UFortCheatManager::BringDownWall()
{
#if WITH_SERVER_CODE
    AFortPlayerController* const PlayerController = GetPlayerController();
    AFortGameModeAthena* const GameMode = BattleRoyaleMatchOf(PlayerController);
    UClass* const MutatorClass = AFortAthenaMutator_Barrier::StaticClass();
    bool bWall = false;
    bool bDown = false;
    for (AActor* const Actor : GameMode && MutatorClass ? UGameplayStatics::GetAllActorsOfClass(PlayerController, MutatorClass) : TArray<AActor*>())
    {
        AFortAthenaMutator_Barrier* const Mutator = Cast<AFortAthenaMutator_Barrier>(reinterpret_cast<UObject*>(Actor));
        bWall = bWall || (Mutator && static_cast<AAthenaBigBaseWall*>(Mutator->BigBaseWall));
        bDown = (Mutator && Mutator->BringDownWall(GameMode)) || bDown;
    }
    Reply(!bWall ? TEXT("There's no barrier in this match (Food Fight)") : bDown ? TEXT("The barrier comes down") : TEXT("The barrier is down already, or can't be brought down here"));
#endif
}

void UFortCheatManager::CheatMountExitVan()
{
#if WITH_SERVER_CODE
    // The van takes no one by itself: The Getaway's mutator lets a team in once its jewel's carrier is at a waiting van
    // (AFortAthenaMutator_Heist's tick, 7.40 0x11DB0D0). Core's: the player next to the nearest van, for that to run. 21.40's
    // (0x14AA7C700) takes the first van and calls its CheatDepart (0x148E00700): the pawns that overlap it are seated and it
    // leaves, which needs a player at the van and its SeatPawns.
    AFortPlayerController* const PlayerController = GetPlayerController();
    APawn* const Pawn = LivePawnOf(PlayerController);
    if (!Pawn)
    {
        Reply(TEXT("You have no pawn to put in the van"));
        return;
    }
    const FVector Location = Pawn->GetTransform().GetLocation();
    AActor* Nearest = nullptr;
    float NearestDistance = 0.0f;
    for (AActor* const Van : AFortAthenaExitCraft::StaticClass() ? UGameplayStatics::GetAllActorsOfClass(PlayerController, AFortAthenaExitCraft::StaticClass()) : TArray<AActor*>())
    {
        const float Distance = (Van->GetTransform().GetLocation() - Location).Size();
        if (!Nearest || Distance < NearestDistance)
        {
            Nearest = Van;
            NearestDistance = Distance;
        }
    }
    if (!Nearest)
    {
        Reply(TEXT("There's no getaway van on the island now (The Getaway)"));
        return;
    }
    const float Yaw = Nearest->GetActorRotation().Yaw;
    if (!TeleportNextTo(Pawn, Nearest, 200.0f, Yaw, Yaw + 180.0f))
    {
        Reply(TEXT("There's no room at the van"));
        return;
    }
    PlayerController->ClientSetLocation(Pawn->GetTransform().GetLocation(), PlayerController->GetControlRotation());
    Reply(TEXT("You're at the van: it takes your team in when you carry the jewel and it's waiting"));
#endif
}

// Empty in 15.30. Best guess from its name and the profile's BulkUpdateCollections command: the characters TagMatch finds are met,
// and go to the profile at once.
void UFortCheatManager::Collection_NpcBulkUpdateCollections(const FString& TagMatch)
{
#if WITH_SERVER_CODE
    UFortControllerComponent_Collections* const Collections = UFortControllerComponent_Collections::Get(GetPlayerController());
    const int32_t NumCharacters = Collections && !TagMatch.IsEmpty() ? Collections->AddMatchingCharacters(TagMatch) : 0;
    if (NumCharacters > 0)
    {
        Collections->FlushPending();
    }
    Reply(TagMatch.IsEmpty() ? FString(L"Usage: collection_npcbulkupdatecollections <part of the characters' tags>")
                             : FString::Printf(TEXT("%d character(s) with \"%s\" in their tag are in your collection"), NumCharacters, *TagMatch));
#endif
}

// Empty too (15.21: the shared execs 0xECE310 and 0xABCFE0; 21.40 has their names only). SetPartyLocation (0xEE4180) stays
// empty: EFortPartyMemberLocation is the player's place in their party, which their own game tells the party of.
void UFortCheatManager::SetVehicleFuel(float FuelAmount)
{
#if WITH_SERVER_CODE
    AFortPlayerPawn* const Pawn = Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(LivePawnOf(GetPlayerController())));
    AFortDagwoodVehicle* const Car = Pawn && AFortDagwoodVehicle::StaticClass() ? Cast<AFortDagwoodVehicle>(reinterpret_cast<UObject*>(Pawn->GetVehicleActor())) : nullptr;
    if (!Car)
    {
        Reply(TEXT("SetVehicleFuel needs you in a car"));
        return;
    }
    Car->SetFuel(FMath::Clamp(FuelAmount, 0.0f, Car->GetFuelCapacity()));
    Reply(FString::Printf(TEXT("Your car has %.0f of %.0f fuel"), Car->GetFuel(), Car->GetFuelCapacity()));
#endif
}

#if WITH_SERVER_CODE
// The car's gears as the build has them, by GearIndex: its Gears, and what the game itself changed of them (GearInfos).
static TArray<FRuntimeGearInfo> GetOwnGears(AFortDagwoodVehicle* Car)
{
    TArray<FRuntimeGearInfo> OwnGears;
    UArrayProperty* const Gears = static_cast<UArrayProperty*>(FindReflected(Car->GetClass(), L"Gears", CASTCLASS_UArrayProperty));
    UArrayProperty* const ReverseGears = static_cast<UArrayProperty*>(FindReflected(Car->GetClass(), L"ReverseGears", CASTCLASS_UArrayProperty));
    UProperty* const Inner = Gears ? static_cast<UProperty*>(Gears->Inner) : nullptr;
    const UScriptStruct* const GearStruct = Inner && Inner->GetClass()->HasAnyCastFlag(CASTCLASS_UStructProperty) ? static_cast<UStructProperty*>(Inner)->Struct : nullptr;
    UProperty* const TopSpeed = FindReflected(GearStruct, L"TopSpeed", CASTCLASS_UFloatProperty);
    UProperty* const MinSpeed = FindReflected(GearStruct, L"MinSpeed", CASTCLASS_UFloatProperty);
    UProperty* const PushForce = FindReflected(GearStruct, L"PushForce", CASTCLASS_UFloatProperty);
    if (!ReverseGears || !TopSpeed || !MinSpeed || !PushForce)
    {
        return OwnGears;
    }
    const int32_t NumReverseGears = ReverseGears->ContainerPtrToValuePtr<FScriptArray>(Car)->Num();
    FScriptArray& GearArray = *Gears->ContainerPtrToValuePtr<FScriptArray>(Car);
    for (int32_t Index = 0; Index < GearArray.Num(); ++Index)
    {
        void* const Gear = static_cast<uint8_t*>(GearArray.GetData()) + static_cast<size_t>(Index) * Inner->ElementSize;
        OwnGears.Add(FRuntimeGearInfo{ NumReverseGears + Index, *TopSpeed->ContainerPtrToValuePtr<float>(Gear), *MinSpeed->ContainerPtrToValuePtr<float>(Gear), *PushForce->ContainerPtrToValuePtr<float>(Gear) });
    }
    // 16.20 renames the member.
    UProperty* Modifiers = FindReflected(Car->GetClass(), L"DagwoodRuntimeModifiedProperties", CASTCLASS_UStructProperty);
    Modifiers = Modifiers ? Modifiers : FindReflected(Car->GetClass(), L"RuntimeModifiedProperties", CASTCLASS_UStructProperty);
    UArrayProperty* const GearInfos = Modifiers ? static_cast<UArrayProperty*>(FindReflected(static_cast<UStructProperty*>(Modifiers)->Struct, L"GearInfos", CASTCLASS_UArrayProperty)) : nullptr;
    if (GearInfos && static_cast<UProperty*>(GearInfos->Inner)->ElementSize == sizeof(FRuntimeGearInfo))
    {
        for (const FRuntimeGearInfo& Changed : *GearInfos->ContainerPtrToValuePtr<TArray<FRuntimeGearInfo>>(Modifiers->ContainerPtrToValuePtr<void>(Car)))
        {
            for (FRuntimeGearInfo& Gear : OwnGears)
            {
                Gear = Gear.GearIndex == Changed.GearIndex ? Changed : Gear;
            }
        }
    }
    return OwnGears;
}

// TopSpeedScale only moves the speed at which the last gear stops pushing (16.00 0x42711A4). The air holds a car at about that
// speed anyway: its drag is 0.0001 x speed^2 (cm/s, UFortPhysicsVehicleConfigs' DragCoefficient2, 16.00 0x4267DB0) and the Whiplash's
// last gear pushes 600, so 84 km/h of its 90 (16.20's assets). For Multiplier times the speed the push has to be Multiplier^2 times, in the
// gears before the last too: off the road the limit and the push are both a fraction, and the car never gets to the last one.
static bool ScaleGears(AFortDagwoodVehicle* Car, float Multiplier)
{
    // What each car had before the first "vehiclespeed": GearInfos has Core's own gears after it.
    static TMap<FWeakObjectPtr, TArray<FRuntimeGearInfo>> OwnGearsByCar;
    const FWeakObjectPtr Key(reinterpret_cast<const UObject*>(Car));
    if (!OwnGearsByCar.Contains(Key))
    {
        OwnGearsByCar.Add(Key, GetOwnGears(Car));
    }
    const TArray<FRuntimeGearInfo>& OwnGears = *OwnGearsByCar.Find(Key);
    if (OwnGears.Num() == 0)
    {
        return false;
    }
    const int32_t Last = OwnGears.Num() - 1;
    for (int32_t Index = 0; Index <= Last; ++Index)
    {
        FRuntimeGearInfo Gear = OwnGears[Index];
        if (Multiplier > 1.0f)
        {
            Gear.PushForce = FMath::Max(Gear.PushForce, OwnGears[Last].PushForce * Multiplier * Multiplier);
        }
        else
        {
            // Only the last gear has the limit, so the car has to be in it by then. The limit itself is TopSpeedScale's.
            Gear.MinSpeed *= Multiplier;
            Gear.TopSpeed *= Index < Last ? Multiplier : 1.0f;
        }
        Car->ServerAddRuntimeGearsInfo(Gear);
        UE_LOG(LogFortCheats, Log, TEXT("VehicleSpeed: %s gear %d: %.0f to %.0f km/h, push %.0f (its own %.0f to %.0f, %.0f)"), *Car->GetName(), Gear.GearIndex, Gear.MinSpeed, Gear.TopSpeed, Gear.PushForce,
            OwnGears[Index].MinSpeed, OwnGears[Index].TopSpeed, OwnGears[Index].PushForce);
    }
    return true;
}
#endif

void UFortCheatManager::VehicleSpeed(const FString& Arguments)
{
#if WITH_SERVER_CODE
    constexpr float MaxMultiplier = 20.0f;
    const FString Word = Trim(Arguments).ToLower();
    const bool bReset = Word.Equals(TEXT("reset")) || Word.Equals(TEXT("off"));
    TOptional<float> Multiplier = bReset ? TOptional<float>(1.0f) : ParseMultiplier(Word, MaxMultiplier);
    APawn* const Pawn = LivePawnOf(GetPlayerController());
    AFortPlayerPawn* const PlayerPawn = Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(Pawn));
    FString Done = bReset ? FString(TEXT("The vehicle has its own top speed again"))
        : FString::Printf(TEXT("The vehicle's top speed is %.2fx its own (vehiclespeed reset: its own again)"), Multiplier.Get(1.0f));
    const FString Usage = FString::Printf(TEXT("Usage: vehiclespeed <0.05-%.0f | reset>, \"vehiclespeed 2\" doubles the top speed of the vehicle you're in"), MaxMultiplier);

    // The B.R.U.T.E. is the driver's pawn and walks by its movement set, as in "speed".
    if (PlayerPawn && AFortCharacterVehicle::StaticClass() && PlayerPawn->IsA(AFortCharacterVehicle::StaticClass()))
    {
        if (!Multiplier || !AFortPawn::FindStaticFunction_SetMovementSpeedMultiplier())
        {
            Reply(Multiplier ? FString(TEXT("This build's game has no speed the server can set for this vehicle")) : Usage);
            return;
        }
        SetPlayerSpeedMultiplier(PlayerPawn, Multiplier.GetValue());
        UE_LOG(LogFortCheats, Log, TEXT("VehicleSpeed: %s drives %s at %.2fx"), *GetNameSafe(GetPlayerController()), *PlayerPawn->GetName(), Multiplier.GetValue());
        Reply(Done);
        return;
    }

    AFortAthenaVehicle* const Vehicle = PlayerPawn && AFortAthenaVehicle::StaticClass() ? Cast<AFortAthenaVehicle>(reinterpret_cast<UObject*>(PlayerPawn->GetVehicleActor())) : nullptr;
    if (!Vehicle)
    {
        Reply(Multiplier ? FString(TEXT("vehiclespeed needs you in a vehicle")) : Usage);
        return;
    }
    // The driver's game drives the vehicle, so only what replicates to it counts: VehicleAttributes, by whose TopSpeedScale both
    // sides multiply the last gear's top speed (16.00 0x42711A4) and a plane's (0x425C9D4), and a car's runtime gears. A car in the
    // async physics uses neither by itself: the driver's CoreClient.dll puts them in (AFortDagwoodVehicle::ApplyRuntimeGears). The other
    // vehicles' gears and every vehicle's configs are each game's own class defaults, and the Choppa flies by its own alone.
    static const FName TopSpeedScale(L"TopSpeedScale");
    const TOptional<float> Current = Vehicle->GetVehicleAttribute(TopSpeedScale);
    if (!Current)
    {
        Reply(TEXT("This build's game takes no top speed from the server: vehiclespeed needs a later build"));
        return;
    }
    if (AFortHoagieVehicle::StaticClass() && Vehicle->IsA(AFortHoagieVehicle::StaticClass()))
    {
        Reply(TEXT("The Choppa flies at its own game's speed: the server can't set it"));
        return;
    }
    if (!Multiplier)
    {
        Reply(FString::Printf(TEXT("The vehicle's top speed is %.2fx its own. %s"), Current.GetValue(), *Usage));
        return;
    }
    AFortDagwoodVehicle* const Car = AFortDagwoodVehicle::HasServerAddRuntimeGearsInfo() ? Cast<AFortDagwoodVehicle>(Vehicle) : nullptr;
    // Core's limit: 5 already gives the Whiplash's last gear 15000, near four times the push of its first.
    constexpr float MaxCarMultiplier = 5.0f;
    const bool bTooFast = Car && Multiplier.GetValue() > MaxCarMultiplier;
    if (bTooFast)
    {
        Multiplier = MaxCarMultiplier;
    }
    if (Car && ScaleGears(Car, Multiplier.GetValue()))
    {
        Done = bReset ? Done : FString::Printf(TEXT("The car's top speed is %.2fx its own%s (vehiclespeed reset: its own again). The driver needs the newest CoreClient.dll for it"), Multiplier.GetValue(), bTooFast ? TEXT(", the most a car takes") : TEXT(""));
    }
    else if (Multiplier.GetValue() > 1.0f)
    {
        Done = FString::Printf(TEXT("The vehicle's speed limit is %.2fx its own, but the server can't make its engine stronger on this build, so it may not get faster (vehiclespeed reset: its own again)"), Multiplier.GetValue());
    }
    // The set's too, which an effect on the vehicle (ice) writes back from.
    UProperty* const SetProperty = FindReflected(Vehicle->GetClass(), L"VehicleMovementSet", CASTCLASS_UObjectProperty);
    UObject* const MovementSet = SetProperty ? *SetProperty->ContainerPtrToValuePtr<UObject*>(Vehicle) : nullptr;
    UProperty* const Attribute = MovementSet ? FindReflected(MovementSet->GetClass(), L"TopSpeedScale", CASTCLASS_UStructProperty) : nullptr;
    if (Attribute && Attribute->ElementSize >= FGameplayAttributeData::StaticStruct()->GetPropertiesSize())
    {
        FGameplayAttributeData& Data = *Attribute->ContainerPtrToValuePtr<FGameplayAttributeData>(MovementSet);
        Data.BaseValue = Multiplier.GetValue();
        Data.CurrentValue = Multiplier.GetValue();
    }
    Vehicle->SetVehicleAttribute(TopSpeedScale, Multiplier.GetValue());
    if (Car)
    {
        // The server's own car, which the driver's states correct.
        Car->ApplyRuntimeGears();
    }
    Vehicle->ForceNetUpdate();
    UE_LOG(LogFortCheats, Log, TEXT("VehicleSpeed: %s's %s has TopSpeedScale %.2f (was %.2f)"), *GetNameSafe(GetPlayerController()), *Vehicle->GetName(),
        Vehicle->GetVehicleAttribute(TopSpeedScale).Get(0.0f), Current.GetValue());
    Reply(Done);
#endif
}

// The build's own switch: its fuel code uses nothing while the vehicle's configs have bInfiniteFuel above 0 (16.00 0xCFB4F0, by the
// vehicle interface's 0xD22DA8), and only the server counts the fuel down. Every vehicle of a type shares its configs, the class's
// default object, so this one gets a copy of its own. The members that point to it keep the copy alive.
void UFortCheatManager::InfiniteGas(const FString& Arguments)
{
#if WITH_SERVER_CODE
    const FString Word = Trim(Arguments).ToLower();
    if (!Word.IsEmpty() && !Word.Equals(TEXT("on")) && !Word.Equals(TEXT("off")))
    {
        Reply(TEXT("Usage: infinitegas [on | off], the vehicle you're in uses no fuel; without on or off it toggles"));
        return;
    }
    AFortPlayerPawn* const Pawn = Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(LivePawnOf(GetPlayerController())));
    AFortAthenaVehicle* const Vehicle = Pawn && AFortAthenaVehicle::StaticClass() ? Cast<AFortAthenaVehicle>(reinterpret_cast<UObject*>(Pawn->GetVehicleActor())) : nullptr;
    if (!Vehicle)
    {
        Reply(TEXT("infinitegas needs you in a vehicle"));
        return;
    }
    AFortDagwoodVehicle* const Car = AFortDagwoodVehicle::StaticClass() && AFortDagwoodVehicle::FindStaticFunction_GetFuel() && AFortDagwoodVehicle::FindStaticFunction_GetFuelCapacity()
        ? Cast<AFortDagwoodVehicle>(Vehicle) : nullptr;
    UProperty* const FuelComponent = FindReflected(Vehicle->GetClass(), L"FuelComponent", CASTCLASS_UObjectProperty);
    if (!Car && (!FuelComponent || !*FuelComponent->ContainerPtrToValuePtr<UObject*>(Vehicle)))
    {
        Reply(TEXT("This vehicle uses no fuel"));
        return;
    }
    UObject* Configs = reinterpret_cast<UObject*>(Vehicle->GetVehicleConfigs());
    UProperty* const InfiniteFuel = Configs ? FindReflected(Configs->GetClass(), L"bInfiniteFuel", CASTCLASS_UStructProperty) : nullptr;
    if (!InfiniteFuel || !FScalableFloat::StaticStruct() || InfiniteFuel->ElementSize != FScalableFloat::StaticStruct()->GetPropertiesSize())
    {
        Reply(TEXT("This build's game has no infinite fuel setting for this vehicle"));
        return;
    }
    UObject* const Shared = Configs->GetClass()->GetDefaultObject();
    if (InfiniteFuel->ContainerPtrToValuePtr<FScalableFloat>(Shared)->GetValueAtLevel(0.0f) > 0.0f)
    {
        Reply(TEXT("This vehicle never uses fuel: the game made it so"));
        return;
    }
    const bool bWasOn = InfiniteFuel->ContainerPtrToValuePtr<FScalableFloat>(Configs)->GetValueAtLevel(0.0f) > 0.0f;
    const bool bEnable = Word.IsEmpty() ? !bWasOn : Word.Equals(TEXT("on"));
    if (bEnable && Configs->GetOuter() != reinterpret_cast<UObject*>(Vehicle))
    {
        UObject* const Copy = NewObject<UObject>(reinterpret_cast<UObject*>(Vehicle), Configs->GetClass(), FName(), RF_Transient, Configs);
        TArray<UObject**> Pointers;
        for (TFieldIterator<UObjectProperty> It(Vehicle->GetClass()); Copy && It; ++It)
        {
            UObject** const Pointer = It->ContainerPtrToValuePtr<UObject*>(Vehicle);
            if (*Pointer == Configs)
            {
                *Pointer = Copy;
                Pointers.Add(Pointer);
            }
        }
        if (!Copy || reinterpret_cast<UObject*>(Vehicle->GetVehicleConfigs()) != Copy)
        {
            for (UObject** const Pointer : Pointers)
            {
                *Pointer = Configs;
            }
            UE_LOG(LogFortCheats, Warning, TEXT("InfiniteGas: %s doesn't take configs of its own (%d members point to %s)"), *Vehicle->GetName(), Pointers.Num(), *Configs->GetName());
            Reply(TEXT("This build's game keeps one fuel setting for every vehicle of this type, so yours alone can't be changed"));
            return;
        }
        Configs = Copy;
    }
    if (bEnable)
    {
        FScalableFloat& Value = *InfiniteFuel->ContainerPtrToValuePtr<FScalableFloat>(Configs);
        FCurveTableRowHandle& Curve = Value.Curve;
        Curve.CurveTable = nullptr;
        Curve.RowName = FName();
        Value.Value = 1.0f;
    }
    else if (bWasOn)
    {
        FMemory::Memcpy(InfiniteFuel->ContainerPtrToValuePtr<void>(Configs), InfiniteFuel->ContainerPtrToValuePtr<void>(Shared), InfiniteFuel->ElementSize);
    }
    // The driver's game doesn't start an empty car, whatever the setting.
    const bool bFill = bEnable && Car && AFortDagwoodVehicle::FindStaticFunction_SetFuel() && Car->GetFuel() <= 0.0f;
    if (bFill)
    {
        Car->SetFuel(Car->GetFuelCapacity());
    }
    UE_LOG(LogFortCheats, Log, TEXT("InfiniteGas: %s's %s %s (was %s), bInfiniteFuel %.0f in %s, its type's %.0f, fuel %.1f"), *GetNameSafe(GetPlayerController()), *Vehicle->GetName(), bEnable ? TEXT("on") : TEXT("off"),
        bWasOn ? TEXT("on") : TEXT("off"), InfiniteFuel->ContainerPtrToValuePtr<FScalableFloat>(Configs)->GetValueAtLevel(0.0f), *Configs->GetName(),
        InfiniteFuel->ContainerPtrToValuePtr<FScalableFloat>(Shared)->GetValueAtLevel(0.0f), Car ? Car->GetFuel() : -1.0f);
    Reply(!bEnable ? TEXT("Infinite gas OFF: this vehicle uses fuel again")
        : bFill    ? TEXT("Infinite gas ON: this vehicle's empty tank is full now and stays full (infinitegas off: it uses fuel again)")
        : Car      ? TEXT("Infinite gas ON: this vehicle uses no fuel (infinitegas off: it uses fuel again)")
                   : TEXT("Infinite gas ON: this vehicle uses no fuel, but fill it first if it is empty (infinitegas off: it uses fuel again)"));
#endif
}

void UFortCheatManager::Collection_ShowNpcCount()
{
#if WITH_SERVER_CODE
    const UFortControllerComponent_Collections* const Collections = UFortControllerComponent_Collections::Get(GetPlayerController());
    int32_t NumMet = 0;
    const int32_t NumCharacters = Collections ? Collections->CountCharacters(NumMet) : 0;
    Reply(NumCharacters > 0 ? FString::Printf(TEXT("You have met %d of %d characters"), NumMet, NumCharacters) : FString(TEXT("There's no character collection here")));
#endif
}

void UFortCheatManager::TeleportToBountyTarget()
{
#if WITH_SERVER_CODE
    AFortPlayerController* const PlayerController = GetPlayerController();
    APawn* const Pawn = LivePawnOf(PlayerController);
    const UFortControllerComponent_TransientQuests* const TransientQuests = UFortControllerComponent_TransientQuests::Get(PlayerController);
    AFortPlayerStateAthena* const Target = TransientQuests ? static_cast<AFortPlayerStateAthena*>(TransientQuests->TrackedHunterBountyTarget) : nullptr;
    APawn* const TargetPawn = Target ? LivePawnOf(Cast<AController>(reinterpret_cast<UObject*>(Target->GetOwner()))) : nullptr;
    if (!Pawn || !TargetPawn)
    {
        Reply(!Pawn ? TEXT("You have no pawn to teleport") : Target ? TEXT("Your bounty's target has no pawn to teleport to") : TEXT("You have no bounty"));
        return;
    }
    const float TargetYaw = TargetPawn->GetActorRotation().Yaw;
    if (!TeleportNextTo(Pawn, TargetPawn, 150.0f, TargetYaw, TargetYaw + 180.0f))
    {
        Reply(TEXT("Can't teleport to your bounty's target: there's no room there"));
        return;
    }
    PlayerController->ClientSetLocation(Pawn->GetTransform().GetLocation(), PlayerController->GetControlRotation());
    Reply(FString::Printf(TEXT("Teleported to %s"), *PlayerNameOf(TargetPawn->Controller)));
#endif
}

// Both empty in the builds that have bars (15.21: the shared exec 0xBB3490).
void UFortCheatManager::GiveGlobalCurrency(int32_t Amount)
{
#if WITH_SERVER_CODE
    UFortControllerComponent_InventoryService* const InventoryService = UFortControllerComponent_InventoryService::GetInventoryServiceComponent(GetPlayerController());
    if (!InventoryService || !LivePawnOf(GetPlayerController()) || Amount <= 0)
    {
        Reply(Amount <= 0 ? TEXT("Usage: giveglobalcurrency <amount>") : TEXT("You have no pawn to hold bars"));
        return;
    }
    InventoryService->ModifyGlobalCurrency(Amount);
    Reply(FString::Printf(TEXT("You have %d bars"), InventoryService->GetGlobalCurrencyBalance()));
#endif
}

void UFortCheatManager::RemoveGlobalCurrency(int32_t Amount)
{
#if WITH_SERVER_CODE
    UFortControllerComponent_InventoryService* const InventoryService = UFortControllerComponent_InventoryService::GetInventoryServiceComponent(GetPlayerController());
    if (!InventoryService || Amount <= 0)
    {
        Reply(Amount <= 0 ? TEXT("Usage: removeglobalcurrency <amount>") : TEXT("You have no bars here"));
        return;
    }
    InventoryService->ModifyGlobalCurrency(-FMath::Min(Amount, InventoryService->GetGlobalCurrencyBalance()));
    Reply(FString::Printf(TEXT("You have %d bars"), InventoryService->GetGlobalCurrencyBalance()));
#endif
}

void UFortCheatManager::DBNO()
{
#if WITH_SERVER_CODE
    // 4.1's (0xF1EC30): an effect context with the player as instigator and a fatal hit, the death event to the pawn's
    // ability system, HandleDeath with no damage and no tags, then the damage cue. The body is compiled out from 4.2, so a
    // later build's own steps are a best guess; its AFortPawn::Die(FGameplayTagContainer, ...) still runs the same ones but
    // the event (11.01 0x1AA7690). HandleDeath and StartDBNO, the build's, decide between going down and dying.
    APlayerController* PlayerController = GetOuterAPlayerController();
    AFortPawn* Pawn = PlayerController ? Cast<AFortPawn>(PlayerController->GetPawn()) : nullptr;
    UAbilitySystemComponent* AbilitySystem = Pawn && Pawn->Role == ROLE_Authority ? static_cast<UAbilitySystemComponent*>(Pawn->AbilitySystemComponent) : nullptr;
    if (!AbilitySystem)
    {
        return;
    }
    if (!AFortPawn::HasHandleDeath())
    {
        UE_LOG(LogFortCheats, Warning, TEXT("DBNO: AFortPawn::HandleDeath isn't known on this build, so %s stays up"), *GetNameSafe(Pawn));
        return;
    }
    Reflection::FParams Context(FunctionAt(L"/Script/GameplayAbilities.AbilitySystemComponent:MakeEffectContext"), true);
    if (!Context.Call(reinterpret_cast<UObject*>(AbilitySystem)))
    {
        return;
    }
    // The handle's shared FFortGameplayEffectContext follows its vtable. MakeEffectContext names the ability system's owner
    // (the player state) and the pawn; Epic's then calls AddInstigator(PlayerController, Pawn).
    const void* ContextHandle = Context.GetAddress(L"ReturnValue");
    uint8_t* ContextData = ContextHandle ? static_cast<uint8_t* const*>(ContextHandle)[1] : nullptr;
    const UScriptStruct* ContextStruct = FindObject<UScriptStruct>(nullptr, L"/Script/FortniteGame.FortGameplayEffectContext");
    if (!ContextData || !ContextStruct)
    {
        return;
    }
    if (const UProperty* Instigator = ContextStruct->FindPropertyByName(FName(L"Instigator", FNAME_Find)))
    {
        *reinterpret_cast<FWeakObjectPtr*>(ContextData + Instigator->GetOffset_ForInternal()) = reinterpret_cast<UObject*>(PlayerController);
    }
    if (const UProperty* FatalHit = ContextStruct->FindPropertyByName(FName(L"bIsFatalHit", FNAME_Find)))
    {
        *reinterpret_cast<bool*>(ContextData + FatalHit->GetOffset_ForInternal()) = true;
    }

    // 21.40 (0x14AA898E0) in Battle Royale: this tag is on the ability system for as long as the cheat runs, and StartDBNO
    // (0x149164CE0) then downs a player nobody could revive.
    const FName ForceDBNOTag(L"Athena.Gameplay.Status.ForceDBNO", FNAME_Find);
    const bool bForceDBNO = !ForceDBNOTag.IsNone() && UAbilitySystemComponent::CanAddLooseGameplayTags() && Pawn->IsA(AFortPlayerPawnAthena::StaticClass());
    if (bForceDBNO)
    {
        AbilitySystem->AddLooseGameplayTag(FGameplayTag{ ForceDBNOTag });
    }

    // HandleGameplayEvent with an empty payload. In Battle Royale 21.40 sends DiedAthena instead: it starts GAB_AthenaDBNO,
    // whose effects make the player bleed. Without it the player lies there at full health, and no shot or revive counts.
    FName DiedTag(L"Event.Damage.Died", FNAME_Find);
    if (Pawn->IsA(AFortPlayerPawnAthena::StaticClass()))
    {
        const FName DiedAthenaTag(L"Event.Damage.DiedAthena", FNAME_Find);
        DiedTag = DiedAthenaTag.IsNone() ? DiedTag : DiedAthenaTag;
    }
    Reflection::FParams Event(FunctionAt(L"/Script/GameplayAbilities.AbilitySystemBlueprintLibrary:SendGameplayEventToActor"), true);
    if (!DiedTag.IsNone() && Event.Set(L"Actor", reinterpret_cast<AActor*>(Pawn)) && Event.Set(L"EventTag", FGameplayTag{ DiedTag }))
    {
        Event.Call(UAbilitySystemBlueprintLibrary::StaticClass()->GetDefaultObject());
    }

    const bool bHandled = Pawn->HandleDeath(0.0f, FGameplayTagContainer(), *static_cast<const FGameplayEffectContextHandle*>(ContextHandle), reinterpret_cast<AController*>(PlayerController), reinterpret_cast<AActor*>(Pawn));
    UE_LOG(LogFortCheats, Log, TEXT("DBNO: %s's HandleDeath %s: DBNO %s, dying %s"), *GetNameSafe(Pawn), bHandled ? TEXT("ran") : TEXT("got no effect spec, nothing done"),
        Pawn->bIsDBNO ? TEXT("yes") : TEXT("no"), Pawn->bIsDying ? TEXT("yes") : TEXT("no"));

    // UAbilitySystemComponent::ExecuteGameplayCue (4.1 0x52D690) isn't a UFunction: the multicast it ends in is.
    const FName DamageCue(L"GameplayCue.Damage", FNAME_Find);
    Reflection::FParams Cue(FunctionAt(L"/Script/GameplayAbilities.AbilitySystemComponent:NetMulticast_InvokeGameplayCueExecuted"), true);
    if (bHandled && !DamageCue.IsNone() && Cue.Set(L"GameplayCueTag", FGameplayTag{ DamageCue }) && Cue.CopyStruct(L"EffectContext", ContextHandle))
    {
        Cue.Call(reinterpret_cast<UObject*>(AbilitySystem));
    }
    if (bForceDBNO)
    {
        AbilitySystem->AddLooseGameplayTag(FGameplayTag{ ForceDBNOTag }, -1);
    }
#endif
}

void UFortCheatManager::CraftFree()
{
#if WITH_SERVER_CODE
    // 4.1's (0xF1E390): the controller's replicated bCraftFree, which crafting's cost checks read, flips.
    AFortPlayerController* PlayerController = GetPlayerController();
    if (!PlayerController || !AFortPlayerController::HasCraftFreeFlag())
    {
        return;
    }
    PlayerController->bCraftFree = !PlayerController->bCraftFree;
    PlayerController->ClientMessage(FString::Printf(TEXT("CraftFree is %d"), static_cast<bool>(PlayerController->bCraftFree) ? 1 : 0));
#endif
}

void UFortCheatManager::BackpackSetSize(int32_t Size)
{
#if WITH_SERVER_CODE
    // 4.1's (0xF19E20): the controller's replicated OverriddenBackpackSize, which the inventory's slot count reads.
    AFortPlayerController* PlayerController = GetPlayerController();
    if (!PlayerController || !AFortPlayerController::HasOverriddenBackpackSize())
    {
        return;
    }
    PlayerController->OverriddenBackpackSize = Size;
#endif
}

void UFortCheatManager::ListSpawnGroups()
{
#if WITH_SERVER_CODE
    // 4.1's (0xF35AC0) prints the spawn groups SpawnAIGroup takes on the server's own screen and log, where the player
    // doesn't see them: here they answer the player, by the names SpawnAIGroup finds them by.
    TArray<FCheatAsset> Assets = ListAssets({ L"FortAISpawnGroup" });
    Sort(Assets.GetData(), Assets.Num(), [](const FCheatAsset& A, const FCheatAsset& B) { return FCString::Strcmp(*A.Name, *B.Name) < 0; });
    Reply(TEXT("Valid spawn group names that can be spawned with SpawnAIGroup:"));
    for (const FCheatAsset& Asset : Assets)
    {
        Reply(FString::Printf(TEXT("Name: %s"), *Asset.Name));
    }
#endif
}

void UFortCheatManager::ToggleInfiniteStamina()
{
#if WITH_SERVER_CODE
    // 4.1's (0xF4E710): this cheat manager's bInfiniteStamina flips, and its controller hears which it is.
    if (!HasInfiniteStaminaFlag())
    {
        return;
    }
    bInfiniteStamina = !bInfiniteStamina;
    if (APlayerController* PlayerController = GetOuterAPlayerController())
    {
        PlayerController->ClientMessage(FString::Printf(TEXT("Infinite stamina is %d"), static_cast<bool>(bInfiniteStamina) ? 1 : 0));
    }
#endif
}

void UFortCheatManager::MakeBuildingActorsGod()
{
#if WITH_SERVER_CODE
    // 4.1's (0xF36C40): every building actor in the world (a TActorIterator<ABuildingActor>, as GetAllActorsOfClass walks
    // it) flips its replicated bIsInvulnerable, so running it again undoes it. It answers nothing; the server's log says
    // how many it flipped.
    UWorld* World = GetWorld();
    if (!World || !ABuildingActor::HasInvulnerable())
    {
        return;
    }
    int32_t Invulnerable = 0;
    int32_t Vulnerable = 0;
    for (AActor* Actor : UGameplayStatics::GetAllActorsOfClass(World, ABuildingActor::StaticClass()))
    {
        if (ABuildingActor* Building = Cast<ABuildingActor>(Actor))
        {
            const bool bInvulnerable = !Building->bIsInvulnerable;
            Building->bIsInvulnerable = bInvulnerable;
            Invulnerable += bInvulnerable ? 1 : 0;
            Vulnerable += bInvulnerable ? 0 : 1;
        }
    }
    UE_LOG(LogFortCheats, Log, TEXT("MakeBuildingActorsGod: %d building actors are invulnerable now, %d are not"), Invulnerable, Vulnerable);
#endif
}

void UFortCheatManager::MissionForcePrimarySuccess(float FractionCompleted)
{
#if WITH_SERVER_CODE
    // 4.1's (0xF3BDA0): the mission manager's first primary mission gets the "MissionForceSuccess" mission event, by its
    // MissionGuid, with a UFortMissionForceSuccessParams holding FractionCompleted. 4.1's hands it to the mission manager
    // itself; UFortMissionLibrary::ExecuteMissionEvent (4.1 0xDA4C40) builds the same event and hands it to the same
    // manager. The mission's own handler (4.1 0xD821F0, 4.2 0xD675E0, 4.4.2 0xDBD660) sets it Succeeded, and the zone
    // ends from there as for a mission won by playing.
    AFortPlayerController* PlayerController = GetPlayerController();
    if (!PlayerController || PlayerController->GetNetMode() == NM_Client)
    {
        return;
    }
    for (AFortMission* Mission : CurrentMissions(PlayerController))
    {
        if (!Mission->IsPrimaryMission())
        {
            continue;
        }
        UObject* TransientPackage = StaticFindObject(nullptr, nullptr, L"/Engine/Transient");
        UFortMissionForceSuccessParams* Params = NewObject<UFortMissionForceSuccessParams>(TransientPackage, UFortMissionForceSuccessParams::StaticClass());
        if (Params)
        {
            Params->SetParams(FractionCompleted);
        }
        UE_LOG(LogFortCheats, Log, TEXT("MissionForcePrimarySuccess: MissionForceSuccess (%.2f) to %s"), FractionCompleted, *Mission->GetName());
        UFortMissionLibrary::ExecuteMissionEvent(PlayerController, FName(L"MissionForceSuccess"), Mission->MissionGuid, FGameplayTagContainer(), Params);
        return;
    }
#endif
}

void UFortCheatManager::FlyHK(UFortCheatManager* This)
{
    This->Fly();
}

void UFortCheatManager::GodHK(UFortCheatManager* This)
{
    This->God();
}

void UFortCheatManager::TeleportHK(UFortCheatManager* This)
{
    This->Teleport();
}

void UFortCheatManager::DBNOHK(UFortCheatManager* This)
{
    This->DBNO();
}

DEFINE_FUNCTION(UFortCheatManager::execCraftFree)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->CraftFree();
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execBackpackSetSize)
{
    P_GET_PROPERTY(UIntProperty, Z_Param_Size);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->BackpackSetSize(Z_Param_Size);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execToggleInfiniteStamina)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->ToggleInfiniteStamina();
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execMakeBuildingActorsGod)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->MakeBuildingActorsGod();
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execSwitchTeam)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->SwitchTeam();
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execAthenaForceVictory)
{
    P_GET_UBOOL(Z_Param_bVictory);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->AthenaForceVictory(Z_Param_bVictory);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execAthenaForceVictory_Delayed)
{
    P_GET_UBOOL(Z_Param_bVictory);
    P_GET_PROPERTY(UFloatProperty, Z_Param_DelayTime);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->AthenaForceVictory_Delayed(Z_Param_bVictory, Z_Param_DelayTime);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execStartMinigame)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->StartMinigame();
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execBotFillUp)
{
    P_GET_PROPERTY(UIntProperty, Z_Param_Amount);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->BotFillUp(Z_Param_Amount);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execBotSpectate)
{
    P_GET_PROPERTY(UStrProperty, Z_Param_BotCommand);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->BotSpectate(Z_Param_BotCommand);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execBotStartDogpile)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->BotStartDogpile();
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execBotStopDogpile)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->BotStopDogpile();
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execStartLavaMovement)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->StartLavaMovement();
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execStartFillFloorMovement)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->StartFillFloorMovement();
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execBringDownWall)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->BringDownWall();
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execCollection_NpcBulkUpdateCollections)
{
    P_GET_PROPERTY(UStrProperty, Z_Param_TagMatch);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->Collection_NpcBulkUpdateCollections(Z_Param_TagMatch);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execGiveGlobalCurrency)
{
    P_GET_PROPERTY(UIntProperty, Z_Param_Amount);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->GiveGlobalCurrency(Z_Param_Amount);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execRemoveGlobalCurrency)
{
    P_GET_PROPERTY(UIntProperty, Z_Param_Amount);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->RemoveGlobalCurrency(Z_Param_Amount);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execCheatMountExitVan)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->CheatMountExitVan();
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execSetVehicleFuel)
{
    P_GET_PROPERTY(UFloatProperty, Z_Param_FuelAmount);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->SetVehicleFuel(Z_Param_FuelAmount);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execCollection_ShowNpcCount)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->Collection_ShowNpcCount();
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execMissionForcePrimarySuccess)
{
    P_GET_PROPERTY(UFloatProperty, Z_Param_FractionCompleted);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->MissionForcePrimarySuccess(Z_Param_FractionCompleted);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execListSpawnGroups)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->ListSpawnGroups();
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execBuildFree)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->BuildFree();
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execGiveAthenaFullKit)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager*>(Context)->GiveAthenaFullKit();
    P_NATIVE_END;
}

// A parameterless exec ("Code += !!Code", then "jmp Body") whose body is the shared empty function: the cheat is
// compiled out of this build.
static bool ExecJumpsToStub(UFunction* Function)
{
    if (Finder::ExecHasNoBody(Function))
    {
        return true;
    }
    const uintptr_t Exec = Function ? reinterpret_cast<uintptr_t>(Function->GetNativeFunc()) : 0;
    if (!Exec)
    {
        return false;
    }
    static constexpr uint8_t TailJump[] = { 0x4C, 0x89, 0x42, 0x20, 0xE9 }; // mov [rdx+20h], r8; jmp rel32
    for (uintptr_t Address = Exec; Address < Exec + 0x20; ++Address)
    {
        if (FMemory::Memcmp(reinterpret_cast<const void*>(Address), TailJump, sizeof(TailJump)) == 0)
        {
            return Finder::IsStubFunction(Finder::RelativeTarget(Address + 4, 1, 5));
        }
    }
    return false;
}

// An exec with parameters (4.2's shared int exec, 0x1107770: the argument read through FFrame::Step, then "call Body")
// whose body is the shared empty function.
static bool ExecCallsStub(UFunction* Function)
{
    if (Finder::ExecHasNoBody(Function))
    {
        return true;
    }
    const uintptr_t Exec = Function ? reinterpret_cast<uintptr_t>(Function->GetNativeFunc()) : 0;
    const uintptr_t End = Exec ? Finder::FunctionEnd(Exec) : 0;
    if (!Exec || !End || End - Exec > 0x200)
    {
        return false;
    }
    for (const auto& [Call, Target] : Finder::DirectCalls(Exec, End))
    {
        if (Finder::IsStubFunction(Target))
        {
            return true;
        }
    }
    return false;
}

// Each UFortCheatManager class's vtable slot Index, where the base class's holds the shared empty function (an
// override compiled out of this build), gets Hook.
static bool RestoreStubbedOverride(UClass* BaseClass, int32_t Index, void* Hook, const wchar_t* Name)
{
    UObject* const Default = BaseClass->GetDefaultObject(false);
    void** const DefaultVTable = Default ? *reinterpret_cast<void***>(Default) : nullptr;
    void* const Original = DefaultVTable && Index >= 0 ? DefaultVTable[Index] : nullptr;
    if (!Original || !Finder::IsStubFunction(reinterpret_cast<uintptr_t>(Original)))
    {
        return false;
    }
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* Class = *It;
        UObject* ClassDefault = Class->IsChildOf(BaseClass) ? Class->GetDefaultObject(false) : nullptr;
        void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (VTable && VTable[Index] == Original)
        {
            Hooks::SwapVTable(Name, VTable, Index, Hook);
        }
    }
    return true;
}

UFunction* UFortCheatManager::AddDelegateNative(UClass* Class, const wchar_t* Name, FNativeFuncPtr Native, UClass* DelegateClass, const wchar_t* DelegateName)
{
    const UFunction* Signature = Class && DelegateClass ? DelegateClass->FindDelegateSignature(DelegateName) : nullptr;
    UFunction* Function = Signature ? Class->AddNativeFunction(Name, Native, Signature) : nullptr;
    if (!Function)
    {
        UE_LOG(LogFortCheat, Warning, TEXT("Cheats: %s.%s %s, so the cheat that binds it keeps its frame task"), *(DelegateClass ? DelegateClass->GetName() : FString(L"?")), DelegateName,
            Signature ? TEXT("can't call Core's native") : TEXT("isn't in this build"));
    }
    return Function;
}

void UFortCheatManager::QueueForNextTick(const UObject* WorldContextObject, bool& bQueued, void (*Work)())
{
    UWorld* World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
    if (bQueued || !World)
    {
        return;
    }
    bQueued = true;
    World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda([&bQueued, Work]()
    {
        bQueued = false;
        Work();
    }));
}

static bool IsInGameText(uintptr_t Address)
{
    return Address >= Finder::TextBegin() && Address < Finder::TextEnd();
}

// A by-value FString parameter's compiled-out body only frees the string (12.21 0x6A4410, 0x1BC1DF0: mov rcx, [rdx]
// or [r8]; test rcx, rcx; jnz FMemory::Free; ret).
static bool OnlyFreesString(uintptr_t Function)
{
    if (!IsInGameText(Function))
    {
        return false;
    }
    const uint8_t* Code = reinterpret_cast<const uint8_t*>(Function);
    const bool bLoad = (Code[0] == 0x48 && Code[1] == 0x8B && Code[2] == 0x0A) || (Code[0] == 0x49 && Code[1] == 0x8B && (Code[2] == 0x08 || Code[2] == 0x09));
    static constexpr uint8_t TestJnz[] = { 0x48, 0x85, 0xC9, 0x0F, 0x85 };
    return bLoad && FMemory::Memcmp(Code + 3, TestJnz, sizeof(TestJnz)) == 0 && Code[12] == 0xC3;
}

// The exec's cheat is compiled out of this build: it steps its parameters into the shared empty function, a body that
// only frees its string, or a virtual whose slot in the class is the empty function (12.21
// UFortCheatManagerSTW::execDumpAppliedHomebaseEffectsWithCoreAttributes, 0x25B47F0: jmp [rax+260h]).
static bool IsCompiledOutCheat(UClass* Class, UFunction* Function)
{
    // Core's natives are outside the game's code.
    const uintptr_t Exec = Function ? reinterpret_cast<uintptr_t>(Function->GetNativeFunc()) : 0;
    if (!IsInGameText(Exec))
    {
        return false;
    }
    if (ExecJumpsToStub(Function) || ExecCallsStub(Function))
    {
        return true;
    }
    for (const auto& [Site, Target] : Finder::DecodedDirectBranches(Exec))
    {
        if (Finder::IsStubFunction(Target) || OnlyFreesString(Target))
        {
            return true;
        }
    }
    const int32_t Index = Finder::ImplementationIndex(Function);
    UObject* const Default = Index >= 0 ? Class->GetDefaultObject(false) : nullptr;
    void** const VTable = Default ? *reinterpret_cast<void***>(Default) : nullptr;
    return VTable && Finder::IsStubFunction(reinterpret_cast<uintptr_t>(VTable[Index]));
}

// 12.21 as shipped never creates its child cheat managers (UFortCheatManager::InitCheatManager is stripped), so every
// command on them was "Command not recognized". Core creates them (InitCheatManager, CreateChildCheatManagers) for the
// cheats it gives a body; their other compiled-out exec functions stop being exec functions, so
// UObject::ProcessConsoleExec doesn't take the command and do nothing: it goes on to the next child, UFortCheatManager's own and the rest, and still says "Command not recognized" when none has it.
// Intact ones (UFortCheatManagerMissions::DumpAllDisplayedMissions) and Core's natives stay.
static void HideCompiledOutChildCheats()
{
    for (UClass* ChildClass : ChildCheatManagerClasses())
    {
        int32_t Hidden = 0;
        for (UField* Field = ChildClass->Children; Field; Field = Field->Next)
        {
            UFunction* const Function = Cast<UFunction>(Field);
            if (!Function || !Function->HasAnyFunctionFlags(FUNC_Exec) || !IsCompiledOutCheat(ChildClass, Function))
            {
                continue;
            }
            Function->FunctionFlags = static_cast<EFunctionFlags>(Function->FunctionFlags & ~FUNC_Exec);
            ++Hidden;
        }
        UE_LOG(LogFortCheat, Log, TEXT("%s: %d compiled-out cheats are no longer exec functions"), *ChildClass->GetName(), Hidden);
    }
}

TArray<TTuple<UFunction*, FNativeFuncPtr, const wchar_t*>> UFortCheatManager::RestoredCheats()
{
    // Each of these is stripped on 1.2, 1.7.2 and 1.8 alike (Cheats.md): GiveWeapon, GiveAmmo, GiveTrap, GiveGadget(s),
    // GiveSpecificItem only free their string (1.7.2 0x7D01A0), GiveResources/Wood/Stone/Metal, GiveWeapons, GiveAllTraps,
    // GiveAllConsumables, GiveAllIngredients, RespawnPlayerServer and WannaGun are the shared "ret 0", and the rest call one of
    // those or something else compiled out (TeleportToLocation a virtual in Battle Royale, SetSafeZoneLocationToPlayer and
    // SetSafeZoneRadius the game mode's setters, GiveCheatInventory its load callback). The second batch (TestInfJumps,
    // GiveBluGlo, SpawnAIGroup(FromExternalSpawner), SendMissionEvent, LoadMission, TeleportToMissionActor,
    // DumpAllActiveMissions, SimulateLoot, ToggleInvincibleCornerstones, SetCapturePercentage) is empty or only frees or
    // reads its argument the same way. A build without one of them (1.1 and 1.2 have no Battle Royale safe zone cheats,
    // CoreV2 #118; 1.1 no TestInfJumps or DumpAllActiveMissions) skips it instead of stopping the server.
    // CountPlayerBuiltBuildingActors keeps its body, but it only writes to the server's log, so Core's answers the player.
    return {
        MakeTuple(FindStaticFunction_GiveWeapon(), &execGiveWeapon, L"UFortCheatManager::GiveWeapon"),
        MakeTuple(FindStaticFunction_GiveAmmo(), &execGiveAmmo, L"UFortCheatManager::GiveAmmo"),
        MakeTuple(FindStaticFunction_GiveTrap(), &execGiveTrap, L"UFortCheatManager::GiveTrap"),
        MakeTuple(FindStaticFunction_GiveGadget(), &execGiveGadget, L"UFortCheatManager::GiveGadget"),
        MakeTuple(FindStaticFunction_GiveGadgets(), &execGiveGadgets, L"UFortCheatManager::GiveGadgets"),
        MakeTuple(FindStaticFunction_GiveSpecificItem(), &execGiveSpecificItem, L"UFortCheatManager::GiveSpecificItem"),
        MakeTuple(FindStaticFunction_GiveResources(), &execGiveResources, L"UFortCheatManager::GiveResources"),
        MakeTuple(FindStaticFunction_GiveWood(), &execGiveWood, L"UFortCheatManager::GiveWood"),
        MakeTuple(FindStaticFunction_GiveStone(), &execGiveStone, L"UFortCheatManager::GiveStone"),
        MakeTuple(FindStaticFunction_GiveMetal(), &execGiveMetal, L"UFortCheatManager::GiveMetal"),
        MakeTuple(FindStaticFunction_GiveWeapons(), &execGiveWeapons, L"UFortCheatManager::GiveWeapons"),
        MakeTuple(FindStaticFunction_GiveAllMelee(), &execGiveAllMelee, L"UFortCheatManager::GiveAllMelee"),
        MakeTuple(FindStaticFunction_GiveAllPistols(), &execGiveAllPistols, L"UFortCheatManager::GiveAllPistols"),
        MakeTuple(FindStaticFunction_GiveAllRifles(), &execGiveAllRifles, L"UFortCheatManager::GiveAllRifles"),
        MakeTuple(FindStaticFunction_GiveAllShotguns(), &execGiveAllShotguns, L"UFortCheatManager::GiveAllShotguns"),
        MakeTuple(FindStaticFunction_GiveAllWeapons(), &execGiveAllWeapons, L"UFortCheatManager::GiveAllWeapons"),
        MakeTuple(FindStaticFunction_GiveAllTraps(), &execGiveAllTraps, L"UFortCheatManager::GiveAllTraps"),
        MakeTuple(FindStaticFunction_GiveAllConsumables(), &execGiveAllConsumables, L"UFortCheatManager::GiveAllConsumables"),
        MakeTuple(FindStaticFunction_GiveAllIngredients(), &execGiveAllIngredients, L"UFortCheatManager::GiveAllIngredients"),
        MakeTuple(FindStaticFunction_GiveUsefulThings(), &execGiveUsefulThings, L"UFortCheatManager::GiveUsefulThings"),
        MakeTuple(FindStaticFunction_GiveCheatInventory(), &execGiveCheatInventory, L"UFortCheatManager::GiveCheatInventory"),
        MakeTuple(FindStaticFunction_WannaGun(), &execWannaGun, L"UFortCheatManager::WannaGun"),
        MakeTuple(FindStaticFunction_TeleportToLocation(), &execTeleportToLocation, L"UFortCheatManager::TeleportToLocation"),
        MakeTuple(FindStaticFunction_SetSafeZoneLocationToPlayer(), &execSetSafeZoneLocationToPlayer, L"UFortCheatManager::SetSafeZoneLocationToPlayer"),
        MakeTuple(FindStaticFunction_SetSafeZoneRadius(), &execSetSafeZoneRadius, L"UFortCheatManager::SetSafeZoneRadius"),
        MakeTuple(FindStaticFunction_RespawnPlayerServer(), &execRespawnPlayerServer, L"UFortCheatManager::RespawnPlayerServer"),
        MakeTuple(FindStaticFunction_TestInfJumps(), &execTestInfJumps, L"UFortCheatManager::TestInfJumps"),
        MakeTuple(FindStaticFunction_GiveBluGlo(), &execGiveBluGlo, L"UFortCheatManager::GiveBluGlo"),
        MakeTuple(FindStaticFunction_SpawnAIGroup(), &execSpawnAIGroup, L"UFortCheatManager::SpawnAIGroup"),
        MakeTuple(FindStaticFunction_SpawnAIGroupFromExternalSpawner(), &execSpawnAIGroupFromExternalSpawner, L"UFortCheatManager::SpawnAIGroupFromExternalSpawner"),
        MakeTuple(FindStaticFunction_SendMissionEvent(), &execSendMissionEvent, L"UFortCheatManager::SendMissionEvent"),
        MakeTuple(FindStaticFunction_LoadMission(), &execLoadMission, L"UFortCheatManager::LoadMission"),
        MakeTuple(FindStaticFunction_TeleportToMissionActor(), &execTeleportToMissionActor, L"UFortCheatManager::TeleportToMissionActor"),
        MakeTuple(FindStaticFunction_DumpAllActiveMissions(), &execDumpAllActiveMissions, L"UFortCheatManager::DumpAllActiveMissions"),
        MakeTuple(FindStaticFunction_SimulateLoot(), &execSimulateLoot, L"UFortCheatManager::SimulateLoot"),
        MakeTuple(FindStaticFunction_ToggleInvincibleCornerstones(), &execToggleInvincibleCornerstones, L"UFortCheatManager::ToggleInvincibleCornerstones"),
        MakeTuple(FindStaticFunction_SetCapturePercentage(), &execSetCapturePercentage, L"UFortCheatManager::SetCapturePercentage"),
        MakeTuple(FindStaticFunction_CountPlayerBuiltBuildingActors(), &execCountPlayerBuiltBuildingActors, L"UFortCheatManager::CountPlayerBuiltBuildingActors"),
        // #1260: 14.40's are empty, and every build's use the execs its other empty cheats share (7.40 to 15.10).
        MakeTuple(FindStaticFunction_SwitchTeam(), &execSwitchTeam, L"UFortCheatManager::SwitchTeam"),
        MakeTuple(FindStaticFunction_AthenaForceVictory(), &execAthenaForceVictory, L"UFortCheatManager::AthenaForceVictory"),
        MakeTuple(FindStaticFunction_AthenaForceVictory_Delayed(), &execAthenaForceVictory_Delayed, L"UFortCheatManager::AthenaForceVictory_Delayed"),
        MakeTuple(FindStaticFunction_StartMinigame(), &execStartMinigame, L"UFortCheatManager::StartMinigame"),
        MakeTuple(FindStaticFunction_BotFillUp(), &execBotFillUp, L"UFortCheatManager::BotFillUp"),
        MakeTuple(FindStaticFunction_BotSpectate(), &execBotSpectate, L"UFortCheatManager::BotSpectate"),
        MakeTuple(FindStaticFunction_BotStartDogpile(), &execBotStartDogpile, L"UFortCheatManager::BotStartDogpile"),
        MakeTuple(FindStaticFunction_BotStopDogpile(), &execBotStopDogpile, L"UFortCheatManager::BotStopDogpile"),
        MakeTuple(FindStaticFunction_StartLavaMovement(), &execStartLavaMovement, L"UFortCheatManager::StartLavaMovement"),
        MakeTuple(FindStaticFunction_StartFillFloorMovement(), &execStartFillFloorMovement, L"UFortCheatManager::StartFillFloorMovement"),
        MakeTuple(FindStaticFunction_BringDownWall(), &execBringDownWall, L"UFortCheatManager::BringDownWall"),
        MakeTuple(FindStaticFunction_CheatMountExitVan(), &execCheatMountExitVan, L"UFortCheatManager::CheatMountExitVan"),
        MakeTuple(FindStaticFunction_Collection_NpcBulkUpdateCollections(), &execCollection_NpcBulkUpdateCollections, L"UFortCheatManager::Collection_NpcBulkUpdateCollections"),
        MakeTuple(FindStaticFunction_SetVehicleFuel(), &execSetVehicleFuel, L"UFortCheatManager::SetVehicleFuel"),
        MakeTuple(FindStaticFunction_Collection_ShowNpcCount(), &execCollection_ShowNpcCount, L"UFortCheatManager::Collection_ShowNpcCount"),
        MakeTuple(FindStaticFunction_GiveGlobalCurrency(), &execGiveGlobalCurrency, L"UFortCheatManager::GiveGlobalCurrency"),
        MakeTuple(FindStaticFunction_RemoveGlobalCurrency(), &execRemoveGlobalCurrency, L"UFortCheatManager::RemoveGlobalCurrency"),
    };
}

bool UFortCheatManager::IsCompiledOutCommand(APlayerController* PlayerController, const FString& Command)
{
    // A joined client only: in the lobby, and on a host, there is no other game to run it. By the controller's role, as
    // TeleportToMapMarker.
    if (!PlayerController || static_cast<ENetRole>(PlayerController->Role) == ROLE_Authority || !AFortPlayerController::FindStaticFunction_Cheat())
    {
        return false;
    }
    const TArray<FString> Words = SplitWords(Command);
    const FName FunctionName = Words.Num() > 0 ? FName(*Words[0], FNAME_Find) : FName();
    if (FunctionName.IsNone())
    {
        return false;
    }

    // Where the console looks (APlayerController::ProcessConsoleExec). One body left in any of them runs here, as typed
    // (#75): the camera cheats, and the flags this game predicts with (infinite stamina, ammo).
    UObject* const CheatManagerObject = static_cast<UObject*>(PlayerController->CheatManager);
    APawn* const Pawn = PlayerController->GetPawn();
    TArray<UClass*> Classes = {
        PlayerController->GetClass(),
        CheatManagerObject ? CheatManagerObject->GetClass() : UFortCheatManager::StaticClass(),
        Pawn ? Pawn->GetClass() : nullptr,
        // GiveAthenaXp (12.21+): the console lists it, but the server passes it on (AFortPlayerController::RunServerCheat).
        UFortQuestManager::FindStaticFunction_GiveAthenaXp() ? UFortQuestManager::StaticClass() : nullptr,
    };
    // A client has no child cheat managers (12.21+): only the server makes them.
    Classes.Append(ChildCheatManagerClasses());

    const auto Restored = RestoredCheats();
    bool bCompiledOut = false;
    for (UClass* const Class : Classes)
    {
        UFunction* const Function = Class ? Class->FindFunctionByName(FunctionName) : nullptr;
        if (!Function || !Function->HasAnyFunctionFlags(FUNC_Exec))
        {
            continue;
        }
        // Older builds' GiveAllRifles and its kind keep a body, which only calls the empty one (1.7.2 0x7CFB00).
        const bool bRestored = Restored.ContainsByPredicate([Function](const auto& Cheat) { return Cheat.template Get<0>() == Function; });
        if (!bRestored && !IsCompiledOutCheat(Class, Function))
        {
            return false;
        }
        bCompiledOut = true;
    }
    if (bCompiledOut)
    {
        UE_LOG(LogFortCheat, Log, TEXT("%s is compiled out of this game: it goes to the server"), *Words[0]);
    }
    return bCompiledOut;
}

void UFortCheatManager::HookClientNatives()
{
    UConsole::IsServerCommand = &IsCompiledOutCommand;
    if (!Natives::FFrame_Step && !Finder::ResolveScriptFrame())
    {
        return;
    }
    for (const auto& [Function, Native] : {
             MakeTuple(FindStaticFunction_TeleportToMapMarker(), &execTeleportToMapMarker),
             MakeTuple(AFortPlayerControllerAthena::FindStaticFunction_TeleportToMapMarker(), &AFortPlayerControllerAthena::execTeleportToMapMarker),
         })
    {
        if (ExecJumpsToStub(Function))
        {
            Function->SetNativeFunc(Native);
            UE_LOG(LogFortCheat, Log, TEXT("Hook TeleportToMapMarker: native"));
        }
    }
}

void UFortCheatManager::HookNatives()
{
    if (!Natives::FFrame_Step && !Finder::ResolveScriptFrame())
    {
        return;
    }

    for (const auto& [Function, Native, Name] : RestoredCheats())
    {
        if (Function)
        {
            Function->SetNativeFunc(Native);
            UE_LOG(LogFortCheat, Log, TEXT("Hook %s: native"), Name);
        }
    }

    // 12.21 moved Save the World's cheats (GiveBluGlo, LoadMission...) to UFortCheatManagerSTW and UFortCheatManagerMissions,
    // where UFortCheatManager has none.
    UFortCheatManagerSTW::HookNatives();
    UFortCheatManagerMissions::HookNatives();
    UFortCheatManager_Quests::HookNatives();
    HideCompiledOutChildCheats();

    // 4.2 compiles out cheats that 4.1 still has (#312): BuildFree's and GiveAthenaFullKit's execs both tail-jump to the
    // shared empty function (4.2 0x1105C30 -> 0x4D4750; 4.1's reach 0xF1B070 and 0xF2BF80). Only a build whose exec does
    // that runs Core's body.
    for (const auto& [Function, Native, Name] : {
             MakeTuple(FindStaticFunction_BuildFree(), &execBuildFree, L"UFortCheatManager::BuildFree"),
             MakeTuple(FindStaticFunction_GiveAthenaFullKit(), &execGiveAthenaFullKit, L"UFortCheatManager::GiveAthenaFullKit"),
             // CraftFree (4.1 0xF1E390) too.
             MakeTuple(FindStaticFunction_CraftFree(), &execCraftFree, L"UFortCheatManager::CraftFree"),
             // ListSpawnGroups (4.1 0xF35AC0) too.
             MakeTuple(FindStaticFunction_ListSpawnGroups(), &execListSpawnGroups, L"UFortCheatManager::ListSpawnGroups"),
             // ToggleInfiniteStamina (4.1 0xF4E710) too: 4.4.2's exec (0x117E1A0) jumps to the moved empty function.
             MakeTuple(FindStaticFunction_ToggleInfiniteStamina(), &execToggleInfiniteStamina, L"UFortCheatManager::ToggleInfiniteStamina"),
             // MakeBuildingActorsGod (4.1 0xF36C40) too.
             MakeTuple(FindStaticFunction_MakeBuildingActorsGod(), &execMakeBuildingActorsGod, L"UFortCheatManager::MakeBuildingActorsGod"),
             // TeleportToMapMarker, empty in every build that has it; one exec shared by all the empty ones (14.10 0xA51C30).
             MakeTuple(FindStaticFunction_TeleportToMapMarker(), &execTeleportToMapMarker, L"UFortCheatManager::TeleportToMapMarker"),
             MakeTuple(AFortPlayerControllerAthena::FindStaticFunction_TeleportToMapMarker(), &AFortPlayerControllerAthena::execTeleportToMapMarker, L"AFortPlayerControllerAthena::TeleportToMapMarker"),
         })
    {
        if (ExecJumpsToStub(Function))
        {
            Function->SetNativeFunc(Native);
            UE_LOG(LogFortCheat, Log, TEXT("Hook %s: native"), Name);
        }
    }
    // BackpackSetSize's exec (4.2's shared int exec, 0x1107770) reads its argument and calls the empty function, where
    // 4.1's reaches 0xF19E20.
    if (UFunction* Function = FindStaticFunction_BackpackSetSize(); ExecCallsStub(Function))
    {
        Function->SetNativeFunc(&execBackpackSetSize);
        UE_LOG(LogFortCheat, Log, TEXT("Hook UFortCheatManager::BackpackSetSize: native"));
    }
    // So does MissionForcePrimarySuccess's (4.2 0x1105FD0, 4.4.2 0x117C930) with its float, where 4.1's reaches 0xF3BDA0.
    if (UFunction* Function = FindStaticFunction_MissionForcePrimarySuccess(); ExecCallsStub(Function))
    {
        Function->SetNativeFunc(&execMissionForcePrimarySuccess);
        UE_LOG(LogFortCheat, Log, TEXT("Hook UFortCheatManager::MissionForcePrimarySuccess: native"));
    }

    // UFortCheatManager::Fly and God, UCheatManager's overrides (4.1 0xF25090 and 0xF2C820), are the shared empty function
    // in 4.2's vtable (0x4D4750), so "cheat fly" and "cheat god" answered nothing and did nothing (#312). Where they are,
    // the slot gets Core's body back.
    RestoreStubbedOverride(StaticClass(), Finder::ImplementationIndex(FindStaticFunction_Fly()), reinterpret_cast<void*>(&FlyHK), L"UFortCheatManager::Fly");
    RestoreStubbedOverride(StaticClass(), Finder::ImplementationIndex(FindStaticFunction_God()), reinterpret_cast<void*>(&GodHK), L"UFortCheatManager::God");
    // So is UFortCheatManager::Teleport on 5.21 and 5.30 (#370); before, the slot is UCheatManager's own and stays.
    RestoreStubbedOverride(StaticClass(), Finder::ImplementationIndex(FindStaticFunction_Teleport()), reinterpret_cast<void*>(&TeleportHK), L"UFortCheatManager::Teleport");
    // And UFortCheatManager::DBNO from 4.2 on (#859): execDBNO jumps to its slot (4.1 0x87, 4.2 0x86, 11.00 0x9A).
    if (RestoreStubbedOverride(StaticClass(), Finder::ImplementationIndex(FindStaticFunction_DBNO()), reinterpret_cast<void*>(&DBNOHK), L"UFortCheatManager::DBNO"))
    {
        // Looked for now so the boot log says whether the cheat has what it runs.
        AFortPawn::HasHandleDeath();
    }
    Finder::ResolveAssetManagerLive();

#if WITH_SERVER_CODE
    // The natives the cheats bind the game's Blueprint delegates to (UClass::AddNativeFunction: at boot, before anything
    // looks a function up by these names). Where one isn't added, the cheat keeps its frame task.
    InfiniteMagWeaponEquipped = AddDelegateNative(StaticClass(), L"HandleInfiniteMagWeaponEquipped", &execHandleInfiniteMagWeaponEquipped, AFortPawn::StaticClass(), L"OnWeaponEquippedDelegate");
    InfiniteMagAmmoChanged = AddDelegateNative(StaticClass(), L"HandleInfiniteMagAmmoChanged", &execHandleInfiniteMagAmmoChanged, AFortWeapon::StaticClass(), L"OnLocalAmmoChanged");
    StoppedMissionTimerUpdated = AddDelegateNative(UFortMissionTimerComponent::StaticClass(), L"HandleStoppedMissionTimerUpdated", &execHandleStoppedMissionTimerUpdated,
        UFortMissionTimerComponent::StaticClass(), L"OnMissionTimerComponentUpdated");
    HookDisguiseNatives();
    // The native delegates the cheats bind, looked for now so the boot log says whether the build has them.
    UAbilitySystemComponent::ResolveNatives();
    UWorld::ResolveOnActorSpawned();
#endif
}

