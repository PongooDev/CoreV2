#include "pch.h"
#include "Player/FortPlayerController.h"
#include "Abilities/FortPlayerAttrSet.h"
#include "Abilities/GameplayAbility.h"
#include "AbilitySystemComponent.h"
#include "Athena/AI/AthenaNavSystem.h"
#include "Athena/FortGameStateAthena.h"
#include "Building/BuildingSMActor.h"
#include "Building/BuildingStructuralSupportSystem.h"
#include "Building/BuildingTrap.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortAssetManager.h"
#include "FortGameData.h"
#include "FortGameMode.h"
#include "FortGameState.h"
#include "FortKismetLibrary.h"
#include "FortRuntimeOptions.h"
#include "GameplayTagContainer.h"
#include "Hooks.h"
#include "Items/FortInventory.h"
#include "Items/FortItemDefinition.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Missions/FortStormShieldComponent.h"
#include "Natives.h"
#include "ObjectLayout.h"
#include "Pawns/FortPawn.h"
#include "Pawns/FortPlayerPawn.h"
#include "AI/FortAIFunctionLibrary.h"
#include "Player/FortCheatManager.h"
#include "Player/FortPlayerState.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/UObjectIterator.h"
#include "Weapons/FortDecoTool.h"
#include "Weapons/FortWeapon.h"
#include "Templates/Tuple.h"

#include <cstring>

DEFINE_LOG_CATEGORY_STATIC(LogFortPlayerController, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortPlayerController)

// 1.8.1 (CL-3729133) strips AFortPlayerController's six building RPC bodies: ServerCreate/Edit/BeginEditing/EndEditing/
// Repair/UpgradeBuildingActor_Implementation (slots 0x1EF-0x1FA) all hold the shared empty function, so the client's
// pieces, edits and repairs never reached the world (#123). Everything those bodies call is still there. These follow
// 1.8's bodies (1.8 0x845D70, 0x846A20, 0x8456A0, 0x846C90, 0x847840, 0x849280) and call the same helpers through the
// slots Finder::ResolveBuildingRestorationLive finds. They leave out 1.8's analytics event ("Building.BuildingAction"),
// its messages and feedback to the client when the server refuses (the client asks the same questions before it sends
// the RPC and shows its own), and two cosmetic montages after a piece is placed (the build tool's and the pawn's).

DEFINE_LOG_CATEGORY_STATIC(LogFortBuilding, Log, All);

// 1.8 reports the builder's noise to the AI's hearing at the piece: loudness 1, range 1000 (0x30B8B0).
// 14.00's own step for a placed piece (AFortPlayerController slot 0x33B, 0x29E6500) makes it with the tag Building.
static constexpr float BuildingNoiseRange = 1000.0f;

static UObject* AuthGameModeOf(const AActor* Actor)
{
    UWorld* World = Actor ? Actor->GetWorld() : nullptr;
    return World ? reinterpret_cast<UObject*>(World->GetAuthGameMode()) : nullptr;
}

// Where 1.8 takes a piece's location: its root component's, or the zero vector.
static FVector PieceLocation(const AActor* Actor)
{
    return Actor && Actor->GetRootComponent() ? Actor->GetTransform().GetLocation() : FVector();
}

static UFortWorldItem* FindItemForDefinition(AFortInventory* Inventory, const UFortItemDefinition* ItemDefinition)
{
    if (!Inventory || !ItemDefinition)
    {
        return nullptr;
    }
    TArray<UFortWorldItem*>& Instances = Inventory->Inventory.ItemInstances;
    for (int32_t Index = 0; Index < Instances.Num(); ++Index)
    {
        UFortWorldItem* Item = Instances[Index];
        if (Item && static_cast<UFortItemDefinition*>(Item->ItemEntry.ItemDefinition) == ItemDefinition)
        {
            return Item;
        }
    }
    return nullptr;
}

static APlayerState* PlayerStateOf(const AFortPlayerController* Controller)
{
    return static_cast<APlayerState*>(Controller->PlayerState);
}

static AFortPlayerStateZone* EditingPlayerOf(ABuildingSMActor* Building)
{
    return CallVirtual<AFortPlayerStateZone*>(Building, Natives::ABuildingSMActor_GetEditingPlayerIndex);
}

static void SetEditingPlayer(ABuildingSMActor* Building, AFortPlayerStateZone* EditingPlayer)
{
    CallVirtual<void>(Building, Natives::ABuildingSMActor_SetEditingPlayerIndex, EditingPlayer);
}

// TEMPORARY (#701, bots' pieces editable on 7.40): one line per edit RPC with both sides' teams. Remove once #701 is
// resolved, with ABuildingActor::DescribeTeamsForEditDiagnostic.
static void LogEditDiagnostic(const wchar_t* Rpc, AFortPlayerController* Editor, ABuildingSMActor* Building, const wchar_t* CanBePlayerEdited, bool bAllowed)
{
    UE_LOG(LogFortPlayerController, Log, TEXT("Building (#701): %s by %s (team %d) on %s: %s; CanBePlayerEdited %s, edit %s"), Rpc, *Editor->GetName(),
        static_cast<int32_t>(UFortKismetLibrary::GetActorTeam(reinterpret_cast<AActor*>(Editor))), *(Building ? Building->GetName() : FString(L"(none)")),
        *(Building ? Building->DescribeTeamsForEditDiagnostic() : FString(L"-")), CanBePlayerEdited, bAllowed ? L"allowed" : L"refused");
}

// A player's piece is player built (IsPlayerBuilt: an OwnerPersistentID or bPlayerPlaced). InitializeBuildingActor
// (6.21 0xD29550) sets bPlayerPlaced itself for a placer with a WorldPlayerId, which Save the World's players have and
// Battle Royale's lacked until AFortGameModeAthena::Login's Super::Login call reached Core's (CoreV2 #443), so such a
// piece never was. Where the id is still -1 (Login not hooked) the flag is needed here. 6.20 and 6.21 keep a setter of the bit alone with no caller left (6.21 0x144F090, 6.20 0x143B650: `or byte ptr
// [rcx+514h], 40h`), the stripped placement body's. What reads it: AFortPlayspace::ClearPlayspace (6.21 slot 0x136,
// 0x12F4EC0) kills the player-built pieces in a Playground playspace when its minigame is reset or restarted, and
// passed over every Battle Royale piece, so a building challenge's pieces stayed (CoreV2 #435); the zone's structure
// count (InitializeBuildingActor counts a player-built piece, OnDeathServer takes it off), so it is set before
// InitializeBuildingActor runs; Core's bots, which leave player pieces unharvested.
static void MarkPlayerPlaced(ABuildingSMActor* Building)
{
    if (Building && ABuildingActor::HasPlayerPlaced())
    {
        Building->bPlayerPlaced = true;
    }
}

void AFortPlayerController::HookBuildingVTables()
{
    UObject* PlayerControllerDefault = StaticClass()->GetDefaultObject(false);
    void** PlayerControllerVTable = PlayerControllerDefault ? *reinterpret_cast<void***>(PlayerControllerDefault) : nullptr;

    // ServerOnMaterialSelection_Implementation (10.40 has the RPC, 7.40 doesn't) is stripped the same way: 12.50
    // (CL-13137020) has the shared empty function 0x6879A0 in slot 0x226 of the controller vtables 0x5DA2848, 0x60A7A38
    // and 0x60BEA88 (its exec 0x2A05820 calls _Validate at +0x1128, then it at +0x1130). It needs none of the building
    // helpers found below, so it is restored before they are looked for.
    UFunction* MaterialSelection = HasBuildResourceSelection() ? FindStaticFunction_ServerOnMaterialSelection() : nullptr;
    const int32_t MaterialSelectionIndex = MaterialSelection ? Finder::ImplementationIndex(MaterialSelection) : -1;
    if (PlayerControllerVTable && MaterialSelectionIndex >= 0 && PlayerControllerVTable[MaterialSelectionIndex] == Natives::SharedEmptyFunction)
    {
        for (TObjectIterator<UClass> It; It; ++It)
        {
            UClass* Class = *It;
            UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
            void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
            if (VTable && VTable[MaterialSelectionIndex] == Natives::SharedEmptyFunction)
            {
                Hooks::SwapVTable(L"AFortPlayerController::ServerOnMaterialSelection_Implementation", VTable, MaterialSelectionIndex, reinterpret_cast<void*>(&ServerOnMaterialSelection_ImplementationHK));
            }
        }
    }

    UFunction* EditFunction = StaticFunction_ServerEditBuildingActor();
    const UProperty* RotationIterations = EditFunction ? EditFunction->FindPropertyByName(FName(L"RotationIterations", FNAME_Find)) : nullptr;
    const TTuple<UFunction*, void*, const wchar_t*> Restorations[] = {
        MakeTuple(StaticFunction_ServerCreateBuildingActor(), FCreateBuildingActorData::StaticStruct()
            ? reinterpret_cast<void*>(static_cast<void (*)(AFortPlayerController*, const FCreateBuildingActorData&)>(&ServerCreateBuildingActor_ImplementationHK))
            : reinterpret_cast<void*>(static_cast<void (*)(AFortPlayerController*, const FBuildingClassData&, const FVector&, const FRotator&, bool)>(&ServerCreateBuildingActor_ImplementationHK)),
            L"AFortPlayerController::ServerCreateBuildingActor_Implementation"),
        MakeTuple(StaticFunction_ServerEditBuildingActor(), RotationIterations && RotationIterations->ElementSize == sizeof(uint8_t)
            ? reinterpret_cast<void*>(static_cast<void (*)(AFortPlayerController*, ABuildingSMActor*, UClass*, uint8_t, bool)>(&ServerEditBuildingActor_ImplementationHK))
            : reinterpret_cast<void*>(static_cast<void (*)(AFortPlayerController*, ABuildingSMActor*, UClass*, int32_t, bool)>(&ServerEditBuildingActor_ImplementationHK)),
            L"AFortPlayerController::ServerEditBuildingActor_Implementation"),
        MakeTuple(StaticFunction_ServerBeginEditingBuildingActor(), reinterpret_cast<void*>(&ServerBeginEditingBuildingActor_ImplementationHK), L"AFortPlayerController::ServerBeginEditingBuildingActor_Implementation"),
        MakeTuple(StaticFunction_ServerEndEditingBuildingActor(), reinterpret_cast<void*>(&ServerEndEditingBuildingActor_ImplementationHK), L"AFortPlayerController::ServerEndEditingBuildingActor_Implementation"),
        MakeTuple(StaticFunction_ServerRepairBuildingActor(), reinterpret_cast<void*>(&ServerRepairBuildingActor_ImplementationHK), L"AFortPlayerController::ServerRepairBuildingActor_Implementation"),
        MakeTuple(StaticFunction_ServerUpgradeBuildingActor(), reinterpret_cast<void*>(&ServerUpgradeBuildingActor_ImplementationHK), L"AFortPlayerController::ServerUpgradeBuildingActor_Implementation"),
    };

    // Only where the build's own body is the empty stub: 1.1 to 1.8 keep theirs.
    bool bStripped = false;
    for (const auto& [Function, Implementation, Name] : Restorations)
    {
        const int32_t Index = Finder::ImplementationIndex(Function);
        bStripped = bStripped || (PlayerControllerVTable && Index >= 0 && PlayerControllerVTable[Index] == Natives::SharedEmptyFunction);
    }
    if (!bStripped)
    {
        return;
    }
    if (!Finder::ResolveBuildingRestorationLive(ABuildingSMActor::EditingPlayerOffset()))
    {
        UE_LOG(LogFortPlayerController, Error, TEXT("Building: this build strips AFortPlayerController's building RPCs and their helpers were not found, so nobody can build"));
        return;
    }

    for (const auto& [Function, Implementation, Name] : Restorations)
    {
        const int32_t Index = Finder::ImplementationIndex(Function);
        if (Index < 0)
        {
            UE_LOG(LogFortPlayerController, Error, TEXT("Finder: %s slot not found"), Name);
            continue;
        }
        // 8.30 (CL-5793395) leaves a remnant of ServerCreateBuildingActor_Implementation (0x1640EC0, 0x62 bytes): the zone
        // game state's cast and the handle's read, nothing built. AFortPlayerController's own body is taken as stripped
        // there when it is that small.
        void* StrippedBody = Natives::SharedEmptyFunction;
        if (Function == StaticFunction_ServerCreateBuildingActor() && FCreateBuildingActorData::StaticStruct() && PlayerControllerVTable)
        {
            const uintptr_t Body = reinterpret_cast<uintptr_t>(PlayerControllerVTable[Index]);
            const uintptr_t BodyEnd = Finder::FunctionEnd(Body);
            StrippedBody = BodyEnd > Body && BodyEnd - Body < 0x80 ? PlayerControllerVTable[Index] : Natives::SharedEmptyFunction;
        }
        for (TObjectIterator<UClass> It; It; ++It)
        {
            UClass* Class = *It;
            UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
            void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
            if (VTable && (VTable[Index] == Natives::SharedEmptyFunction || VTable[Index] == StrippedBody))
            {
                Hooks::SwapVTable(Name, VTable, Index, Implementation);
            }
        }
    }

    // 7.40's trap floor: AFortDecoTool::ServerCreateBuildingAndSpawnDeco_Implementation is the game's, but its call that
    // makes the piece for the trap goes into the stub (Finder::ResolveCreateBuildingAndSpawnDecoLive), so it returns
    // nothing and the trap isn't placed. It goes to the piece ServerCreateBuildingActor_Implementation places instead.
    if (Finder::ResolveCreateBuildingAndSpawnDecoLive())
    {
        Hooks::RedirectCall(L"AFortDecoTool::ServerCreateBuildingAndSpawnDeco_Implementation -> AFortPlayerController::ServerCreateBuildingActorInternal",
            Natives::AFortDecoTool_ServerCreateBuildingAndSpawnDeco_CreateBuildingCall, reinterpret_cast<void*>(&ServerCreateBuildingAndSpawnDecoCreateBuildingCall));
        if (Natives::AFortDecoTool_ContextTrap_ServerCreateBuildingAndSpawnDeco_CreateBuildingCall)
        {
            Hooks::RedirectCall(L"AFortDecoTool_ContextTrap::ServerCreateBuildingAndSpawnDeco_Implementation -> AFortPlayerController::ServerCreateBuildingActorInternal",
                Natives::AFortDecoTool_ContextTrap_ServerCreateBuildingAndSpawnDeco_CreateBuildingCall, reinterpret_cast<void*>(&ServerCreateBuildingAndSpawnDecoCreateBuildingCall));
        }
    }
#if WITH_SERVER_CODE
    else
    {
        AFortDecoTool::HookServerCreateBuildingAndSpawnDeco();
    }
#endif
}

void AFortPlayerController::HookPostPlaceDecoActor()
{
    if (!Finder::ResolvePostPlaceDecoActorLive())
    {
        return;
    }
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* Class = *It;
        UObject* ClassDefault = Class->IsChildOf(AFortPlayerController::StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
        void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (VTable && VTable[Natives::AFortPlayerController_PostPlaceDecoActorIndex] == Natives::SharedEmptyFunction)
        {
            Hooks::SwapVTable(L"AFortPlayerController::PostPlaceDecoActor", VTable, Natives::AFortPlayerController_PostPlaceDecoActorIndex, reinterpret_cast<void*>(&PostPlaceDecoActorHK));
        }
    }
}

void AFortPlayerController::PostPlaceDecoActorHK(AFortPlayerController* This, ABuildingActor* DecoActor, const UFortItemDefinition* DecoItemDef)
{
    if (ABuildingTrap* Trap = Cast<ABuildingTrap>(DecoActor))
    {
        Trap->OnPlacedBy(This);
    }
}

int32_t FBuildingClassData::GetGameUpgradeLevel() const
{
    static const bool bByteLevel = []
    {
        UScriptStruct* Struct = StaticStruct();
        const UProperty* Property = Struct ? Struct->FindPropertyByName(FName(L"UpgradeLevel", FNAME_Find)) : nullptr;
        return Property && Property->ElementSize == 1;
    }();
    return bByteLevel ? static_cast<int32_t>(*reinterpret_cast<const uint8_t*>(&UpgradeLevel)) : UpgradeLevel;
}

static bool ValidateBuildingClassData(FBuildingClassData& BuildingClassData)
{
    // 1.8's check (0x826370, gone from 1.8.1): a building actor class. A client places the class of its CurrentResourceLevel
    // (1.9 0x848740), which BuildWith sets ("buildwith metal 3", #155): Save the World has a class per level (PBWA_M1 to
    // M3...), whose default is at that level, and the client sends UpgradeLevel 0 with it (1.9 0x847480). 1.8 swaps such a
    // class for its level 0 one from the game state's lists; Core places the class the client previewed, at its level, so
    // the piece is the one its build preview showed, and HasRequiredBuildingLevel checks that level.
    UClass* BuildingClass = BuildingClassData.BuildingClass;
    ABuildingActor* Default = BuildingClass && BuildingClass->IsChildOf(ABuildingActor::StaticClass()) ? Cast<ABuildingActor>(BuildingClass->GetDefaultObject()) : nullptr;
    if (!Default)
    {
        return false;
    }
    BuildingClassData.UpgradeLevel = FMath::Max<int32_t>(BuildingClassData.UpgradeLevel, Default->CurrentBuildingLevel);
    return true;
}

bool AFortPlayerController::HasRequiredBuildingLevel(int32_t BuildingLevel, EFortResourceType ResourceType)
{
    // The build's own (1.9 0x843E00): true below the player's MaxBuildLevel for ResourceType, which Save the World's
    // research raises. A level the player's "cheat buildwith" chose is theirs to build too (#155).
    if (CallVirtual<bool>(this, Natives::AFortPlayerController_HasRequiredBuildingLevelIndex, BuildingLevel, static_cast<uint8_t>(ResourceType)))
    {
        return true;
    }
    return BuildingLevel > 0 && BuildingLevel <= UFortCheatManager::BuildWithLevel(this);
}

bool AFortPlayerController::ShouldDestroyBuildingsOnPlacement() const
{
    return !Finder::ResolveShouldDestroyBuildingsOnPlacementLive()
        || CallVirtual<bool>(const_cast<AFortPlayerController*>(this), Natives::AFortPlayerController_ShouldDestroyBuildingsOnPlacementIndex);
}

void AFortPlayerController::ServerCreateBuildingActor_Implementation(const FBuildingClassData& InBuildingClassData, const FVector& InBuildLoc, const FRotator& InBuildRot, bool bMirrored)
{
    ServerCreateBuildingActorInternal(InBuildingClassData, InBuildLoc, InBuildRot, bMirrored, 0.0f, false, false, false);
}

void AFortPlayerController::ServerCreateBuildingActor_Implementation(const FCreateBuildingActorData& CreateBuildingData)
{
#if WITH_SERVER_CODE
    // 8.30's body (0x1640EC0) keeps only the zone game state's cast and the handle's read: the class is
    // AllPlayerBuildableClasses[BuildingClassHandle], and the rest of the data is the client's.
    UWorld* World = GetWorld();
    AFortGameStateZone* GameState = World ? Cast<AFortGameStateZone>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    if (!GameState || !AFortGameStateZone::HasAllPlayerBuildableClasses())
    {
        return;
    }
    const TArray<UClass*>& BuildableClasses = GameState->AllPlayerBuildableClasses;
    const int32_t Handle = static_cast<int32_t>(CreateBuildingData.BuildingClassHandle);
    if (Handle < 0 || Handle >= BuildableClasses.Num())
    {
        UE_LOG(LogFortBuilding, Warning, TEXT("%s's build has class handle %d of %d buildable classes"), *GetName(), Handle, BuildableClasses.Num());
        return;
    }
    FBuildingClassData BuildingClassData;
    BuildingClassData.BuildingClass = BuildableClasses[Handle];
    BuildingClassData.UpgradeLevel = CreateBuildingData.BuildingClassData.GetGameUpgradeLevel();
    // Where a piece was destroyed a moment ago the request waits with the other players' (from 10.40).
    AFortGameMode* GameMode = Cast<AFortGameMode>(AuthGameModeOf(this));
    if (GameMode && GameMode->AddContestedBuildingRequest(this, BuildingClassData, CreateBuildingData.BuildLoc, CreateBuildingData.BuildRot, CreateBuildingData.bMirrored))
    {
        return;
    }
    ServerCreateBuildingActorInternal(BuildingClassData, CreateBuildingData.BuildLoc, CreateBuildingData.BuildRot, CreateBuildingData.bMirrored, 0.0f, false, false, false);
#endif
}

ABuildingSMActor* AFortPlayerController::ServerCreateBuildingActorInternal(const FBuildingClassData& InBuildingClassData, const FVector& InBuildLoc, const FRotator& InBuildRot, bool bMirrored,
    float SyncKey, bool bIgnoreInteractBuildCheck, bool bIgnoreCost, bool bIgnoreBuildingValidity)
{
#if WITH_SERVER_CODE
    FBuildingClassData BuildingClassData = InBuildingClassData;
    // Best guess at what Trap.Building.Validity.Ignore skips (its only reader is the stripped call): this check. The class
    // is the server's own pick then. It still runs, since it may adjust the data.
    if (!ValidateBuildingClassData(BuildingClassData) && !bIgnoreBuildingValidity)
    {
        return nullptr;
    }
    UClass* BuildingClass = BuildingClassData.BuildingClass;
    if (!BuildingClass || !BuildingClass->IsChildOf(ABuildingSMActor::StaticClass()))
    {
        return nullptr;
    }
    const FGameplayTag InteractBuild{ FName(L"Gameplay.Action.Player.InteractBuild") };
    if (!bIgnoreInteractBuildCheck && !CallVirtual<bool>(this, Natives::AFortPlayerController_CanPerformActionIndex, &InteractBuild))
    {
        return nullptr;
    }

    // The structural grid may snap the location and rotation; the piece goes where it says.
    FVector BuildLoc = InBuildLoc;
    FRotator BuildRot = InBuildRot;
    if (CallVirtual<bool>(this, Natives::AFortPlayerController_IsBuildingRestrictedIndex, &BuildingClassData, &BuildLoc, &BuildRot))
    {
        return nullptr;
    }
    // Creative's hub, and an island whose game doesn't allow building: the volume's CreativeMutator_Minigame_BlockBuilding. The
    // stripped body's own call (best guess of its place): no code in the client asks the game state on the server.
    UWorld* const BuildWorld = GetWorld();
    AFortGameStateAthena* const AthenaGameState = BuildWorld ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(BuildWorld->GetGameState())) : nullptr;
    AFortPawn* const BuildPawn = MyFortPawn;
    if (!bIgnoreInteractBuildCheck && AthenaGameState && BuildPawn && AthenaGameState->ShouldBlockBuilding(reinterpret_cast<const AActor*>(BuildPawn)))
    {
        UE_LOG(LogFortBuilding, Log, TEXT("%s can't build here: its volume's mutators block building"), *GetName());
        return nullptr;
    }
    FBuildingClassData AffordClassData = BuildingClassData;
    const bool bCanAfford = bIgnoreCost || CallVirtual<bool>(this, Natives::AFortPlayerController_CanAffordToPlaceBuildableClassIndex, &AffordClassData);
    // 1.8's check (0x82FD70, gone from 1.8.1): HasRequiredBuildingLevel with the class's resource type.
    const ABuildingSMActor* BuildingDefault = Cast<ABuildingSMActor>(BuildingClass->GetDefaultObject());
    const bool bHasRequiredLevel = BuildingDefault && HasRequiredBuildingLevel(BuildingClassData.UpgradeLevel, BuildingDefault->ResourceType);
    TArray<ABuildingActor*> ExistingBuildings;
    // 7.00 (CL-4629139) gives CanPlaceBuildableClassInStructuralGrid a sixth argument, the grid query's
    // MarkerOptionalAdjustment out parameter (the build preview query 0x12965B0 hands on its caller's, 0x140EE00 and
    // 0x141D010 pass a local's). AFortPlayerControllerAthena's (0xC40A30) and AFortPlayerController's (0x1274060) hand it
    // to UBuildingStructuralSupportSystem::CanAddBuildingActorToGrid (0xD81760), whose grid search can store
    // FreeWallPieceOnTop in it (0xD8607E). Without it the grid wrote through whatever the stack slot held, and the server
    // crashed as players built (#419, #479). It is passed on every build: before 7.00 (6.31 0x12BC380) the five-argument
    // function never reads the sixth slot.
    EFortBuildPreviewMarkerOptionalAdjustment MarkerOptionalAdjustment = EFortBuildPreviewMarkerOptionalAdjustment::None;
    const int32_t QueryResult = CallVirtual<int32_t>(this, Natives::AFortPlayerController_CanPlaceBuildableClassInStructuralGridIndex, BuildingClass, &BuildLoc, &BuildRot, bMirrored, &ExistingBuildings,
        &MarkerOptionalAdjustment);
    UWorld* World = GetWorld();
    if (!bCanAfford || !bHasRequiredLevel || QueryResult != 0 || !World)
    {
        return nullptr;
    }

    AFortPlayerState* FortPlayerState = Cast<AFortPlayerState>(reinterpret_cast<UObject*>(PlayerStateOf(this)));
    const int32_t WorldPlayerId = FortPlayerState ? static_cast<int32_t>(FortPlayerState->WorldPlayerId) : -1;
    UObject* GameMode = AuthGameModeOf(this);
    // The piece at Location: what the grid says is in the way goes, and the piece is spawned as the player's.
    const auto Place = [&](const FVector& Location, const FRotator& Rotation, TArray<ABuildingActor*>& InTheWay) -> ABuildingSMActor*
    {
        FTransform SpawnTransform;
        SpawnTransform.Rotation = Rotation.Quaternion();
        SpawnTransform.SetLocation(Location);

        // Props and trees in the way die as if they lost their support.
        const FGameplayTag StructuralDeath{ FName(L"Gameplay.Effect.InstantDeath.StructuralSupport") };
        // 21.40 has ShouldDestroyBuildingsOnPlacement on the controller; the build's one caller left is SetBuildingHighlight,
        // the preview's "will be destroyed" colour, so asking it here is the stripped placement's likely use.
        const bool bDestroy = InTheWay.Num() > 0 && ShouldDestroyBuildingsOnPlacement();
        for (int32_t Index = 0; bDestroy && Index < InTheWay.Num(); ++Index)
        {
            ABuildingActor* Existing = InTheWay[Index];
            if (Existing && Existing->IsDestroyedByPlacementOf(BuildingDefault, SpawnTransform))
            {
                Existing->Die(StructuralDeath, nullptr, nullptr);
            }
        }

        FActorSpawnParameters SpawnParameters;
        SpawnParameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        ABuildingSMActor* Placed = Cast<ABuildingSMActor>(ABuildingActor::SpawnBuildingActor(World, BuildingClass, SpawnTransform, SpawnParameters));
        if (!Placed)
        {
            return nullptr;
        }

        // SetCurrentBuildingLevel (slot 0xC3): the level, on the server.
        if (Placed->Role == ROLE_Authority)
        {
            Placed->CurrentBuildingLevel = BuildingClassData.UpgradeLevel;
        }
        CallVirtual<void>(Placed, Natives::ABuildingSMActor_SetMirroredIndex, bMirrored);
        MarkPlayerPlaced(Placed);
        CallVirtual<void>(Placed, Natives::ABuildingActor_InitializeBuildingActorIndex, EFortBuildingInitializationReason::Spawned, WorldPlayerId, static_cast<void*>(nullptr), static_cast<void*>(nullptr), false);
        CallVirtual<void>(Placed, Natives::ABuildingActor_PostInitializeSpawnedBuildingActorIndex, EFortBuildingInitializationReason::Spawned);
        UAthenaNavSystem::AddDirtyArea(Placed);
        // Epic's server building step (stripped with ServerCreateBuildingActor_Implementation) tells the builder's storm
        // shield component, which fires a storm safe zone's OnPlayerPlacedBuildingActorInRadius (best guess of the call site).
        AFortPawn* BuilderPawn = static_cast<AFortPawn*>(MyFortPawn);
        if (BuilderPawn && AFortPawn::HasStormShieldComponent() && BuilderPawn->StormShieldComponent)
        {
            BuilderPawn->StormShieldComponent->CheckIfPlayerPlacedBuildingInSafeArea(Placed);
        }
        return Placed;
    };
    // The game mode scores a piece with its builder; Battle Royale's gives it the builder's team there (#120).
    const auto Score = [&](ABuildingSMActor* Placed)
    {
        if (GameMode)
        {
            CallVirtual<void>(GameMode, Natives::AFortGameMode_ScoreBuildingConstructionIndex, static_cast<AController*>(this), Placed);
        }
    };

    ABuildingSMActor* Building = Place(BuildLoc, BuildRot, ExistingBuildings);
    if (!Building)
    {
        return nullptr;
    }
    if (!bIgnoreCost)
    {
        FBuildingClassData PayClassData = BuildingClassData;
        CallVirtual<int32_t>(this, Natives::AFortPlayerController_PayBuildableClassPlacementCostIndex, &PayClassData);
    }
    Score(Building);
    if (AFortPawn* Pawn = MyFortPawn)
    {
        UFortAIFunctionLibrary::MakeNoiseEventAtLocation(Pawn, BuildingNoiseRange, PieceLocation(Building), FName(L"Building"));
    }

    // 7.20: "To help with situations where walls are built mostly underground, we've added functionality where an extra
    // piece will be built for free on top of that piece. This occurs when the wall piece is showing less than 30% above
    // ground" (v7.20 notes). The grid's query gives the adjustment for such a wall (FreeWallPieceOnTop; 7.00's grid
    // search 0xD8607E stores it), UFortRuntimeOptions::bUsingBuildingExtraPiece turns the feature on (its constructor
    // sets it from 7.20, 0x1583225; 7.00 and 7.10 leave it off, 7.10 0x149A00E) and MaxBuildingIntoTerrainIntersection-
    // Percentage is the 30% (0.3). The client draws the free piece's preview at the grid cell above (below for
    // FreeWallPieceOnBottom) with the same X and Y and the rotation (7.20 0x13C1141: the support system's cell for the
    // location, its Z index +1 or -1, that cell's world location's Z; shown only with bUsingBuildingExtraPiece, 0x13C1256).
    // The server's half is stripped with ServerCreateBuildingActor_Implementation; this places it there. Core's: the free
    // piece is asked of the grid like any piece (and placed only where it may go), is not paid for, and is scored with
    // its builder as the first one is, which gives it the builder's team in Battle Royale.
    const UFortRuntimeOptions* RuntimeOptions = MarkerOptionalAdjustment != EFortBuildPreviewMarkerOptionalAdjustment::None && UFortRuntimeOptions::HasUsingBuildingExtraPiece() ? UFortRuntimeOptions::Get() : nullptr;
    AFortGameStateZone* GameStateZone = RuntimeOptions && RuntimeOptions->bUsingBuildingExtraPiece ? Cast<AFortGameStateZone>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    UBuildingStructuralSupportSystem* SupportSystem = GameStateZone ? static_cast<UBuildingStructuralSupportSystem*>(GameStateZone->StructuralSupportSystem) : nullptr;
    FBuildingSupportCellIndex Cell;
    FVector CellLocation;
    if (!SupportSystem || !SupportSystem->K2_GetGridIndicesFromWorldLoc(BuildLoc, Cell))
    {
        return Building;
    }
    const bool bOnTop = MarkerOptionalAdjustment == EFortBuildPreviewMarkerOptionalAdjustment::FreeWallPieceOnTop;
    Cell.Z += bOnTop ? 1 : -1;
    if (!SupportSystem->K2_GetWorldLocFromGridIndices(Cell, CellLocation))
    {
        return Building;
    }
    FVector ExtraLoc(BuildLoc.X, BuildLoc.Y, CellLocation.Z);
    FRotator ExtraRot = BuildRot;
    TArray<ABuildingActor*> ExtraInTheWay;
    EFortBuildPreviewMarkerOptionalAdjustment ExtraAdjustment = EFortBuildPreviewMarkerOptionalAdjustment::None;
    const int32_t ExtraQuery = CallVirtual<int32_t>(this, Natives::AFortPlayerController_CanPlaceBuildableClassInStructuralGridIndex, BuildingClass, &ExtraLoc, &ExtraRot, bMirrored, &ExtraInTheWay,
        &ExtraAdjustment);
    ABuildingSMActor* ExtraPiece = ExtraQuery == 0 ? Place(ExtraLoc, ExtraRot, ExtraInTheWay) : nullptr;
    if (ExtraPiece)
    {
        Score(ExtraPiece);
    }
    UE_LOG(LogFortBuilding, Log, TEXT("%s's wall %s is mostly underground: the free piece %s goes %s it at (%.0f, %.0f, %.0f) (grid query %d)"), *GetName(), *Building->GetName(),
        ExtraPiece ? *ExtraPiece->GetName() : TEXT("(none)"), bOnTop ? TEXT("on top of") : TEXT("under"), ExtraLoc.X, ExtraLoc.Y, ExtraLoc.Z, ExtraQuery);
    return Building;
#else
    return nullptr;
#endif
}

void AFortPlayerController::ServerEditBuildingActor_Implementation(ABuildingSMActor* BuildingActorToEdit, UClass* NewBuildingClass, int32_t RotationIterations, bool bMirrored)
{
#if WITH_SERVER_CODE
    ABuildingSMActor* Building = BuildingActorToEdit;
    const bool bAllowed = Building && Building->GetWorld() && reinterpret_cast<UObject*>(EditingPlayerOf(Building)) == reinterpret_cast<UObject*>(PlayerStateOf(this)) && !Building->bDestroyed;
    // TEMPORARY (#701, bots' pieces editable on 7.40). Remove once #701 is resolved.
    if (Building)
    {
        const bool bCanBePlayerEdited = CallVirtual<bool>(Building, Natives::ABuildingSMActor_CanBePlayerEditedIndex, this);
        LogEditDiagnostic(L"ServerEditBuildingActor", this, Building, bCanBePlayerEdited ? L"true" : L"false", bAllowed);
    }
    if (!bAllowed)
    {
        return;
    }
    if (!Building->CanBeEditedInto(NewBuildingClass))
    {
        UE_LOG(LogFortBuilding, Warning, TEXT("%s's edit of %s asks for %s, refused"), *GetName(), *Building->GetName(), NewBuildingClass ? *NewBuildingClass->GetName() : TEXT("(no class)"));
        SetEditingPlayer(Building, nullptr);
        return;
    }

    SetEditingPlayer(Building, nullptr);
    // Replacement type 1 (edited): the new piece takes the old one's place and team (ReplaceBuildingActor, 1.8.1 0x4A3760).
    const int32_t BuildingLevel = Building->CurrentBuildingLevel;
    const bool bWasPlayerPlaced = ABuildingActor::HasPlayerPlaced() && Building->bPlayerPlaced;
    UAthenaNavSystem::AddDirtyArea(Building);
    ABuildingSMActor* NewBuilding = CallVirtual<ABuildingSMActor*>(Building, Natives::ABuildingSMActor_ReplaceBuildingActorIndex, static_cast<uint8_t>(1), NewBuildingClass, BuildingLevel, RotationIterations, bMirrored, this);
    // The edited piece is still the player's (ReplaceBuildingActor initializes it with the old one's OwnerPersistentID,
    // -1 in Battle Royale, so it doesn't carry the flag over itself).
    if (bWasPlayerPlaced)
    {
        MarkPlayerPlaced(NewBuilding);
    }
    if (UObject* GameMode = AuthGameModeOf(this))
    {
        CallVirtual<void>(GameMode, Natives::AFortGameMode_ScoreBuildingEditIndex, static_cast<AController*>(this), Building);
    }
#endif
}

static void ExecuteEditTool(AFortPlayerController* PlayerController, ABuildingSMActor* EditActor)
{
    // The edit tool comes out (UFortGameData::EditToolItem's world item) and edits EditActor. Held already (an edit
    // started from the edit tool), it isn't equipped again.
    AFortPawn* Pawn = PlayerController->MyFortPawn;
    if (!Pawn || !Cast<AFortWeap_EditingTool>(static_cast<AFortWeapon*>(Pawn->CurrentWeapon)))
    {
        UFortGameData* GameData = UFortAssetManager::Get().GetGameData();
        UFortWorldItemDefinition* EditTool = GameData ? GameData->EditToolItem.LoadSynchronous() : nullptr;
        UFortWorldItem* Item = FindItemForDefinition(PlayerController->WorldInventory, EditTool);
        if (!Item || !EditTool || !EditTool->ServerExecute(Item, PlayerController))
        {
            return;
        }
    }
    if (AFortWeap_EditingTool* Weapon = Pawn ? Cast<AFortWeap_EditingTool>(static_cast<AFortWeapon*>(Pawn->CurrentWeapon)) : nullptr)
    {
        Weapon->SetEditActor(EditActor);
    }
}

void AFortPlayerController::ServerBeginEditingBuildingActor_Implementation(ABuildingSMActor* BuildingActorToEdit)
{
#if WITH_SERVER_CODE
    ABuildingSMActor* Building = BuildingActorToEdit;
    const bool bCanBePlayerEdited = Building && CallVirtual<bool>(Building, Natives::ABuildingSMActor_CanBePlayerEditedIndex, this);
    APlayerState* State = PlayerStateOf(this);
    // TEMPORARY (#701, bots' pieces editable on 7.40). Remove once #701 is resolved.
    LogEditDiagnostic(L"ServerBeginEditingBuildingActor", this, Building, bCanBePlayerEdited ? L"true" : L"false", bCanBePlayerEdited && MyFortPawn && State);
    if (!Building || !MyFortPawn || !bCanBePlayerEdited || !State)
    {
        // The client entered edit mode on its own prediction; the refusal takes it back out (its impl drops the
        // pending edit actor and resets the edit tool, 12.00 0x...C99F00). Core's: sent on every refusal of a piece,
        // the stripped body's exact conditions aren't kept by any client build.
        if (Building)
        {
            ClientFailedToBeginEditingBuildingActor(Building);
        }
        return;
    }

    SetEditingPlayer(Building, Cast<AFortPlayerStateZone>(reinterpret_cast<UObject*>(State)));
    ExecuteEditTool(this, Building);
#endif
}

void AFortPlayerController::ServerEndEditingBuildingActor_Implementation(ABuildingSMActor* BuildingActorToStopEditing)
{
#if WITH_SERVER_CODE
    ABuildingSMActor* Building = BuildingActorToStopEditing;
    if (!Building || !MyFortPawn || reinterpret_cast<UObject*>(EditingPlayerOf(Building)) != reinterpret_cast<UObject*>(PlayerStateOf(this)) || Building->bDestroyed)
    {
        return;
    }

    SetEditingPlayer(Building, nullptr);
    // The edit tool lets go of the piece, wherever it is. Core's: ending an edit equips nothing. 1.8's body (0x846C90)
    // first equips UFortGameData::EditToolItem again (its ServerExecute) and then clears the held tool's edit actor, but
    // a player who leaves edit mode by switching weapons sends this after the new weapon's ServerExecuteInventoryItem,
    // and equipping the edit tool here put it back in their hands.
    const TArray<AFortWeapon*>& Weapons = MyFortPawn->CurrentWeaponList;
    for (int32_t Index = 0; Index < Weapons.Num(); ++Index)
    {
        if (AFortWeap_EditingTool* Weapon = Cast<AFortWeap_EditingTool>(Weapons[Index]))
        {
            Weapon->SetEditActor(nullptr);
        }
    }
#endif
}

void AFortPlayerController::FortClientPlaySoundAtLocation(UObject* Sound, const FVector& Location, float VolumeMultiplier, float PitchMultiplier)
{
    Reflection::FParams Params(StaticFunction_FortClientPlaySoundAtLocation());
    Params.Set(L"Sound", Sound);
    Params.Set(L"Location", Location);
    Params.Set(L"VolumeMultiplier", VolumeMultiplier);
    Params.Set(L"PitchMultiplier", PitchMultiplier);
    Params.Call(this);
}

void AFortPlayerController::ClientFailedToBeginEditingBuildingActor(ABuildingSMActor* BuildingActorToStopEditing)
{
    // 3.0+; gated for older builds without it.
    UFunction* Function = FindStaticFunction_ClientFailedToBeginEditingBuildingActor();
    if (!Function)
    {
        return;
    }
    Reflection::FParams Params(Function);
    Params.Set(L"BuildingActorToStopEditing", BuildingActorToStopEditing);
    Params.Call(this);
}

void AFortPlayerController::ServerRepairBuildingActor_Implementation(ABuildingSMActor* BuildingActorToRepair)
{
#if WITH_SERVER_CODE
    ABuildingSMActor* Building = BuildingActorToRepair;
    UWorld* World = Building ? Building->GetWorld() : nullptr;
    if (!World)
    {
        return;
    }

    const bool bNeedsRepair = CallVirtual<bool>(Building, Natives::ABuildingSMActor_NeedsRepairIndex);
    FVector Location = PieceLocation(Building);
    FRotator Rotation = Building->GetActorRotation();
    const bool bHasPermission = CallVirtual<bool>(this, Natives::AFortPlayerController_HasPermissionToEditWorldIndex, static_cast<ABuildingActor*>(Building), &Location, &Rotation);
    if ((!bNeedsRepair && !bHasPermission) || (bHasPermission && CallVirtual<bool>(Building, Natives::ABuildingSMActor_IsBeingPlayerEditedIndex)) || !bNeedsRepair)
    {
        return;
    }
    if (!CallVirtual<bool>(this, Natives::AFortPlayerController_CanAffordToRepairIndex, Building))
    {
        return;
    }

    const int32_t ResourcesSpent = CallVirtual<int32_t>(this, Natives::AFortPlayerController_PayBuildingRepairCostIndex, Building);
    CallVirtual<void>(Building, Natives::ABuildingSMActor_RepairBuildingIndex, this, ResourcesSpent);
    if (UObject* GameMode = AuthGameModeOf(this))
    {
        CallVirtual<void>(GameMode, Natives::AFortGameMode_ScoreBuildingRepairIndex, static_cast<AController*>(this), static_cast<ABuildingActor*>(Building));
    }
    if (AFortPawn* Pawn = MyFortPawn)
    {
        UFortAIFunctionLibrary::MakeNoiseEventAtLocation(Pawn, BuildingNoiseRange, Location, FName(L"Building"));
    }

    // Every player in the world hears the repair start there (0x5FE470). 5.21 (CL-4288479) moves StartRepairSound to
    // ABuildingSMActor, which plays it itself at its location when the repair starts (0xCA2AE0).
    if (!Member_StartRepairSound.IsAvailable())
    {
        return;
    }
    const TAssetPtr<UObject>& RepairSound = StartRepairSound;
    if (UObject* Sound = RepairSound.LoadSynchronous())
    {
        for (FConstPlayerControllerIterator Iterator = World->GetPlayerControllerIterator(); Iterator; ++Iterator)
        {
            AFortPlayerController* const PlayerController = Cast<AFortPlayerController>(reinterpret_cast<UObject*>(Iterator->Get()));
            if (PlayerController)
            {
                PlayerController->FortClientPlaySoundAtLocation(Sound, Location, 1.0f, 1.0f);
            }
        }
    }
#endif
}

void AFortPlayerController::ServerUpgradeBuildingActor_Implementation(ABuildingActor* BuildingActorToUpgrade, int32_t NewUpgradeLevel)
{
#if WITH_SERVER_CODE
    if (BuildingActorToUpgrade && BuildingActorToUpgrade->GetWorld())
    {
        CallVirtual<void>(BuildingActorToUpgrade, Natives::ABuildingSMActor_OnServerAttemptBuildingUpgradeIndex, this, NewUpgradeLevel);
    }
#endif
}

void AFortPlayerController::ServerOnMaterialSelection_Implementation(EFortResourceType NewResourceType, uint8_t NewResourceLevel)
{
#if WITH_SERVER_CODE
    // The client's LocalOnMaterialSelection (21.40 0x14AB68EA0, 12.50 0x2351340) sets these two on its own controller and
    // sends them here whenever the player changes material. The server reads them where it picks a piece itself: for a
    // trap with nothing under it, FindAvailableBuildingClassForBuildingTypeAndEditModePattern (12.50 0x2338780, 10.40
    // 0x199BDD0) takes the affordable class of CurrentResourceType, and with this left at wood the piece was wood whatever
    // the player had selected (#1187). Best guess: no build keeps the body (21.40's 0x14AB92580 is stripped too).
    CurrentResourceType = NewResourceType;
    CurrentResourceLevel = NewResourceLevel;
#endif
}

void AFortPlayerController::ServerOnMaterialSelection_ImplementationHK(AFortPlayerController* This, uint8_t NewResourceType, uint8_t NewResourceLevel)
{
    This->ServerOnMaterialSelection_Implementation(EFortResourceType{ NewResourceType }, NewResourceLevel);
}

void AFortPlayerController::ServerCreateBuildingActor_ImplementationHK(AFortPlayerController* This, const FBuildingClassData& BuildingClassData, const FVector& BuildLoc, const FRotator& BuildRot, bool bMirrored)
{
    This->ServerCreateBuildingActor_Implementation(BuildingClassData, BuildLoc, BuildRot, bMirrored);
}

void AFortPlayerController::ServerCreateBuildingActor_ImplementationHK(AFortPlayerController* This, const FCreateBuildingActorData& CreateBuildingData)
{
    This->ServerCreateBuildingActor_Implementation(CreateBuildingData);
}

ABuildingSMActor* AFortPlayerController::ServerCreateBuildingActorInternalHK(AFortPlayerController* This, const FBuildingClassData& BuildingClassData, const FVector& BuildLoc, const FRotator& BuildRot, bool bMirrored,
    float SyncKey, bool bIgnoreInteractBuildCheck, bool bIgnoreCost, bool bIgnoreBuildingValidity)
{
    // The queued request's class data is the one ServerCreateBuildingActor_Implementation made. The contested call passes
    // true as its last flag; which check that skips on a class the server took from its own list makes no difference here.
    return This ? This->ServerCreateBuildingActorInternal(BuildingClassData, BuildLoc, BuildRot, bMirrored, SyncKey, bIgnoreInteractBuildCheck, bIgnoreCost, bIgnoreBuildingValidity) : nullptr;
}

ABuildingSMActor* AFortPlayerController::ServerCreateBuildingAndSpawnDecoCreateBuildingCall(AFortPlayerController* This, const FBuildingClassData& InBuildingClassData, const FVector& BuildLoc, const FRotator& BuildRot, bool bMirrored,
    float SyncKey, bool bIgnoreInteractBuildCheck, bool bIgnoreCost, bool bIgnoreBuildingValidity)
{
    FBuildingClassData BuildingClassData = InBuildingClassData;
    BuildingClassData.UpgradeLevel = InBuildingClassData.GetGameUpgradeLevel();
    // The trap's owner's controller (7.40 0x15B0710), null when the tool's owner isn't a player's pawn. The client's sync
    // key (the world's time here) only pairs a predicted piece with the server's; Core's pieces aren't predicted.
    AFortPlayerController* Placer = Cast<AFortPlayerController>(reinterpret_cast<UObject*>(This));
    // 10.20 on, from the context trap's item tags (11.01 0x1DCF3B0): Trap.IgnoreInteractBuildCheck, passed as true only
    // while CanPerformAction(Gameplay.Action.Player.InteractBuild) refuses; Trap.ExtraPiece.Cost.Ignore;
    // Trap.Building.Validity.Ignore. The thrown Zapper Trap (TID_ZippyTroutTrap_Context) has all three. Its throw ability
    // (Gameplay.Action.Player.Medium) blocks InteractBuild until PostThrowCancelDelay, 0.4 s after the throw, so without the
    // first a trap that lands sooner gets no piece (#900).
    const bool bFlags = Natives::AFortDecoTool_ServerCreateBuildingAndSpawnDeco_bCreateBuildingIgnoreFlags;
    bIgnoreInteractBuildCheck = bFlags && bIgnoreInteractBuildCheck;
    bIgnoreCost = bFlags && bIgnoreCost;
    bIgnoreBuildingValidity = bFlags && bIgnoreBuildingValidity;
    ABuildingSMActor* Building =
        Placer ? Placer->ServerCreateBuildingActorInternal(BuildingClassData, BuildLoc, BuildRot, bMirrored, SyncKey, bIgnoreInteractBuildCheck, bIgnoreCost, bIgnoreBuildingValidity) : nullptr;
    UE_LOG(LogFortBuilding, Log, TEXT("%s's trap has nothing under it: %s %s for it at (%.0f, %.0f, %.0f), ignoring interact build %d, cost %d, validity %d"),
        Placer ? *Placer->GetName() : TEXT("nobody"), BuildingClassData.BuildingClass ? *BuildingClassData.BuildingClass->GetName() : TEXT("(no class)"),
        Building ? TEXT("placed") : TEXT("can't be placed"), BuildLoc.X, BuildLoc.Y, BuildLoc.Z, bIgnoreInteractBuildCheck ? 1 : 0, bIgnoreCost ? 1 : 0, bIgnoreBuildingValidity ? 1 : 0);
    return Building;
}

void AFortPlayerController::ServerEditBuildingActor_ImplementationHK(AFortPlayerController* This, ABuildingSMActor* BuildingActorToEdit, UClass* NewBuildingClass, int32_t RotationIterations, bool bMirrored)
{
    This->ServerEditBuildingActor_Implementation(BuildingActorToEdit, NewBuildingClass, RotationIterations, bMirrored);
}

void AFortPlayerController::ServerEditBuildingActor_ImplementationHK(AFortPlayerController* This, ABuildingSMActor* BuildingActorToEdit, UClass* NewBuildingClass, uint8_t RotationIterations, bool bMirrored)
{
    This->ServerEditBuildingActor_Implementation(BuildingActorToEdit, NewBuildingClass, RotationIterations, bMirrored);
}

void AFortPlayerController::ServerBeginEditingBuildingActor_ImplementationHK(AFortPlayerController* This, ABuildingSMActor* BuildingActorToEdit)
{
    This->ServerBeginEditingBuildingActor_Implementation(BuildingActorToEdit);
}

void AFortPlayerController::ServerEndEditingBuildingActor_ImplementationHK(AFortPlayerController* This, ABuildingSMActor* BuildingActorToStopEditing)
{
    This->ServerEndEditingBuildingActor_Implementation(BuildingActorToStopEditing);
}

void AFortPlayerController::ServerRepairBuildingActor_ImplementationHK(AFortPlayerController* This, ABuildingSMActor* BuildingActorToRepair)
{
    This->ServerRepairBuildingActor_Implementation(BuildingActorToRepair);
}

void AFortPlayerController::ServerUpgradeBuildingActor_ImplementationHK(AFortPlayerController* This, ABuildingActor* BuildingActorToUpgrade, int32_t NewUpgradeLevel)
{
    This->ServerUpgradeBuildingActor_Implementation(BuildingActorToUpgrade, NewUpgradeLevel);
}
