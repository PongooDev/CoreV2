#include "pch.h"
#include "Creative/FortCreativeMoveTool.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Building/BuildingSMActor.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/PrimitiveComponent.h"
#include "Creative/CreativeUserContentManager.h"
#include "Creative/FortLevelSaveComponent.h"
#include "Creative/FortVolume.h"
#include "FortPlaysetPropVariants.inl"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/LevelStreaming.h"
#include "Engine/World.h"
#include "Finder.h"
#include "GameFramework/Controller.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerState.h"
#include "GameplayTagContainer.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "HAL/UnrealMemory.h"
#include "Hooks.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Log.h"
#include "Math/Rotator.h"
#include "Misc/Char.h"
#include "Misc/Crc.h"
#include "Natives.h"
#include "ObjectLayout.h"
#include "Pawns/FortPawn.h"
#include "Player/FortPlayerController.h"
#include "PlaysetLevelStreamComponent.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "Templates/Sorting.h"
#include "Templates/TypeHash.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/AssetPtr.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtr.h"

#include <cmath>
#include <cstring>
#include <cwchar>
#include <xmmintrin.h>
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortCreativeMoveTool, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortCreativeMoveTool)

// ECollisionChannel::ECC_WorldStatic; ECollisionResponse ECR_Overlap and ECR_Block.
static constexpr uint8_t ECC_WorldStatic = 0;
static constexpr uint8_t ECR_Overlap = 1;
static constexpr uint8_t ECR_Block = 2;
// EFortStructuralGridQueryResults: CanAdd, ExistingActor, ... ForcedAdd (4); 5 is refused with the rest.
static constexpr int32_t GridCanAdd = 0;
static constexpr int32_t GridExistingActor = 1;
static constexpr int32_t GridForcedAdd = 4;
// ESelectionProperty: one actor, several, several with a grid piece, none.
static constexpr uint8_t SelectionSingle = 0;
static constexpr uint8_t SelectionMultiple = 1;
static constexpr uint8_t SelectionMultipleOnGrid = 2;
static constexpr uint8_t SelectionNone = 3;

static UClass* ClassByPath(const wchar_t* Path)
{
    return FindObject<UClass>(nullptr, Path);
}

static bool IsChildOf(const UObject* Object, const UClass* Class)
{
    return Object && Class && Object->GetClass()->IsChildOf(Class);
}

static bool IsLive(const UObject* Object)
{
    return Object && !Object->IsPendingKill();
}

static int32_t ConsoleInt(const wchar_t* Name, int32_t Default)
{
    IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(Name);
    return Variable ? Variable->GetInt() : Default;
}

static float ConsoleFloat(const wchar_t* Name, float Default)
{
    IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(Name);
    return Variable ? Variable->GetFloat() : Default;
}

// A TArray parameter of a reflected call, filled with Count elements copied from Source (plain data only); the
// parameters' own destruction frees it.
static bool SetArrayParameter(Reflection::FParams& Params, const wchar_t* Name, const void* Source, int32_t Count, int32_t ElementSize)
{
    FScriptArray* Array = static_cast<FScriptArray*>(Params.GetAddress(Name));
    if (!Array)
    {
        return false;
    }
    if (Count > 0)
    {
        Array->Add(Count, ElementSize);
        FMemory::Memcpy(Array->GetData(), Source, static_cast<size_t>(Count) * ElementSize);
    }
    return true;
}

// Epic's FMath::RoundToInt (the SSE cvt, round to nearest, of 2F + 0.5, halved).
static int32_t RoundToInt(float F)
{
    return _mm_cvt_ss2si(_mm_set_ss(F + F + 0.5f)) >> 1;
}

static float SignOf(float Value)
{
    return Value > 0.0f ? 1.0f : (Value < 0.0f ? -1.0f : 0.0f);
}

// Where the player looks: the rotation their moves set (UCharacterMovementComponent::ServerMove_Implementation, 11.10
// CL-9901083 0x31AD4E0). Only through the getter: Fortnite's controllers override SetControlRotation (0x193D760, in the
// protected code) and keep the rotation scrambled, so AController::ControlRotation holds another one (11.11 with yaw 137
// set: the member says 291.7). The phone's own camera transform (0x1DD5870) asks the pawn's GetBaseAimRotation, which on
// the server is this view once the client has sent its camera.
static FRotator ServerViewRotation(AFortPlayerControllerAthena* FortPC)
{
    Reflection::FParams Params(reinterpret_cast<UObject*>(FortPC)->FindFunction(FName(L"GetControlRotation", FNAME_Find)), true);
    return Params.Call(reinterpret_cast<UObject*>(FortPC)) ? Params.Take<FRotator>(L"ReturnValue") : FRotator();
}

// ILevelSaveSpawnable::Execute_CanBeSavedToCreativeVolume (12.21 0x29EDB00): the class's Blueprint event, else the
// interface's _Implementation through the actor's interface address. The interface's own UFunction can't be called on
// the actor: its exec (0x29EEC60, mov rax,[rcx]; call [rax+30h]) takes the interface pointer, so its slot is read from
// there. True where the build lacks any of it (the quickbar's builds before it took every building).
static bool CanBeSavedToCreativeVolume(AActor* Actor)
{
    static UClass* const Interface = ClassByPath(L"/Script/FortniteGame.LevelSaveSpawnable");
    UFunction* const Event = Interface ? Interface->FindFunctionByName(FName(L"CanBeSavedToCreativeVolume", FNAME_Find)) : nullptr;
    if (!Event)
    {
        return true;
    }
    // Core's FindFunction doesn't look into interfaces, so what it finds is a Blueprint's override.
    if (UFunction* const Override = Actor->FindFunction(Event->GetFName()))
    {
        Reflection::FParams Params(Override, true);
        const bool* Result = Params.Call(Actor) ? Params.Get<bool>(L"ReturnValue") : nullptr;
        return !Result || *Result;
    }
    static const int32_t Slot = [Event]()
    {
        const uint8_t* const Exec = reinterpret_cast<const uint8_t*>(Event->GetNativeFunc());
        for (int32_t Offset = 0; Exec && Finder::IsReadable(Exec, 0x40) && Offset + 6 <= 0x40; ++Offset)
        {
            if (Exec[Offset] == 0x48 && Exec[Offset + 1] == 0x8B && Exec[Offset + 2] == 0x01 && Exec[Offset + 3] == 0xFF && Exec[Offset + 4] == 0x50 && Exec[Offset + 5] % 8 == 0)
            {
                return static_cast<int32_t>(Exec[Offset + 5] / 8);
            }
        }
        return -1;
    }();
    if (!Natives::UObject_GetInterfaceAddress)
    {
        Finder::ResolveSpottingLive(ClassByPath(L"/Script/FortniteGame.FortSpottableActorInterface"));
    }
    void* const Spawnable = Slot >= 0 && Natives::UObject_GetInterfaceAddress ? Natives::UObject_GetInterfaceAddress(reinterpret_cast<UObject*>(Actor), Interface) : nullptr;
    return !Spawnable || (*static_cast<bool (***)(void*)>(Spawnable))[Slot](Spawnable);
}

// 8.51 0x1850950: the building grid point nearest Location (512 across, 384 up).
static FVector SnapToBuildingGrid(const FVector& Location)
{
    const auto Across = [](float Value)
    {
        int32_t Cells = RoundToInt(FMath::Abs(Value)) + 256;
        Cells -= Cells % 512;
        return static_cast<float>(static_cast<int32_t>(static_cast<float>(Cells) * SignOf(Value)));
    };
    const int32_t Up = 384 * ((RoundToInt(FMath::Abs(Location.Z)) + 192) / 384);
    return FVector(Across(Location.X), Across(Location.Y), static_cast<float>(static_cast<int32_t>(static_cast<float>(Up) * SignOf(Location.Z))));
}

// 8.51 0x18465A0: a scale axis kept within CreativeMoveTool.MovingFreely_ScaleMin/Max, on the side of Previous.
// FMath::Min(Scale, Bound) keeps minss's NaN case (a NaN Scale gives the bound), as fmin(Bound, Scale) did.
static float ClampScale(float Previous, float Scale)
{
    const float Min = ConsoleFloat(L"CreativeMoveTool.MovingFreely_ScaleMin", 0.333f);
    const float Max = ConsoleFloat(L"CreativeMoveTool.MovingFreely_ScaleMax", 3.0f);
    if (Previous > Min)
    {
        if (Scale >= Min)
        {
            return FMath::Min(Scale, Max);
        }
        return Scale < -Max ? -Max : FMath::Min(Scale, -Min);
    }
    if (Scale > -Min)
    {
        return Scale < Min ? Min : FMath::Min(Scale, Max);
    }
    return Scale < -Max ? -Max : FMath::Min(Scale, -Min);
}

// Both read a second flag, bIncludeFromChildActors, by 12.21 (12.00 has none, 12.61 0x3F64D90 takes it in r9b), and the phone's
// own call passes false (12.61 0x2658C60, 14.50 0x2E6E160). Builds without it ignore it.
static FBox ComponentsBoundingBox(AActor* Actor, bool bNonColliding)
{
    FBox Box;
    CallVirtual<FBox*>(Actor, Natives::AActor_GetComponentsBoundingBoxIndex, &Box, bNonColliding, false);
    return Box;
}

static FBox ComponentsBoundingBoxInLocalSpace(AActor* Actor, bool bNonColliding)
{
    FBox Box;
    CallVirtual<FBox*>(Actor, Natives::AActor_CalculateComponentsBoundingBoxInLocalSpaceIndex, &Box, bNonColliding, false);
    return Box;
}

// ICreativeMoveToolOverrides::Execute_GetCollisionStaticMesh.
static UStaticMesh* GetCollisionStaticMesh(AActor* Actor)
{
    UFunction* Function = Actor->FindFunction(FName(L"GetCollisionStaticMesh"));
    Reflection::FParams Params(Function, true);
    return Function && Params.Call(Actor) ? Params.Take<UStaticMesh*>(L"ReturnValue") : nullptr;
}

// The box the phone moves an actor by, in the actor's own space (8.51 CalculateBounds and SpawnActorWithTransform):
// an override's collision mesh, a building's static mesh, else its components. Null when neither of the first two.
static bool MeshBoundsOf(AActor* Actor, FBox& OutBox)
{
    static UClass* OverridesInterface = ClassByPath(L"/Script/FortniteGame.CreativeMoveToolOverrides");
    if (OverridesInterface && UKismetSystemLibrary::DoesImplementInterface(Actor, OverridesInterface))
    {
        UStaticMesh* Mesh = GetCollisionStaticMesh(Actor);
        if (!IsLive(Mesh))
        {
            return false;
        }
        OutBox = Mesh->GetBoundingBox();
        return true;
    }
    if (IsChildOf(Actor, ABuildingSMActor::StaticClass()))
    {
        UStaticMeshComponent* Component = static_cast<ABuildingSMActor*>(Actor)->StaticMeshComponent;
        if (Component && IsLive(static_cast<UStaticMesh*>(Component->StaticMesh)))
        {
            FVector Min;
            FVector Max;
            Component->GetLocalBounds(Min, Max);
            OutBox = FBox(Min, Max);
            return true;
        }
    }
    return false;
}

// The actor's box in its own space as CalculateBounds measures it: MeshBoundsOf, else its colliding components. A
// device (a BuildingToyProp such as BP_Creative_Speaker_C) has no mesh on its root StaticMeshComponent0, so only its
// components give it a size, and a copy just spawned for the phone came out with no colliding box on the server (#1052,
// 12.21 build-1624: the speaker stood where the half-cell placeholder put it, 190 under the crosshair line and under the
// floor). Its visible components (bNonColliding) are then its box, the mesh the client's own CalculateBounds measures on
// its replicated copy. Best guess at the cause: the copy's collision is off while it's prepared (bIsForPreviewing).
static FBox SelectionBoxOf(AActor* Actor)
{
    FBox Box;
    if (MeshBoundsOf(Actor, Box))
    {
        return Box;
    }
    Box = ComponentsBoundingBoxInLocalSpace(Actor, false);
    return Box.IsValid ? Box : ComponentsBoundingBoxInLocalSpace(Actor, true);
}
namespace
{

    struct FTraceHit
    {
        bool bHit = false;
        FVector ImpactPoint;
        AActor* Actor = nullptr;
    };
}

// UWorld::LineTraceSingleByChannel / LineTraceMultiByChannel on ECC_WorldStatic, every channel's response Response,
// ignoring IgnoredActors. The query parameters are UKismetSystemLibrary's (its ConfigureCollisionParams), where 8.51
// built its own: they differ only in returning the physical material and face index, which nothing here reads.
static TArray<FTraceHit> LineTrace(UWorld* World, const FVector& Start, const FVector& End, uint8_t Response, const TArray<AActor*>& IgnoredActors, bool bMulti)
{
    TArray<FTraceHit> Hits;
    static UScriptStruct* HitStruct = FindObject<UScriptStruct>(nullptr, L"/Script/Engine.HitResult");
    const UProperty* ImpactPointProperty = HitStruct ? HitStruct->FindPropertyByName(FName(L"ImpactPoint", FNAME_Find)) : nullptr;
    const UProperty* ActorProperty = HitStruct ? HitStruct->FindPropertyByName(FName(L"Actor", FNAME_Find)) : nullptr;
    if (!World || !ImpactPointProperty || !ActorProperty)
    {
        return Hits;
    }
    alignas(16) uint8_t QueryParams[0x100] = {};
    if (Natives::KismetSystemLibrary_ConfigureCollisionParams)
    {
        using FConfigure = void* (*)(void*, FName, bool, const TArray<AActor*>*, bool, UObject*);
        reinterpret_cast<FConfigure>(Natives::KismetSystemLibrary_ConfigureCollisionParams)(QueryParams, FName(), false, &IgnoredActors, false, nullptr);
    }
    else
    {
        // 12.10: ConfigureCollisionParams' own steps (bIgnoreSelf false, so no AddIgnoredActor of the context object).
        const uint64_t StatId = 0;
        using FConstruct = void* (*)(void*, FName, const void*, bool, const AActor*);
        using FAddIgnoredActors = void (*)(void*, const TArray<AActor*>*);
        reinterpret_cast<FConstruct>(Natives::FCollisionQueryParams_Constructor)(QueryParams, FName(), &StatId, false, nullptr);
        reinterpret_cast<FAddIgnoredActors>(Natives::FCollisionQueryParams_AddIgnoredActors)(QueryParams, &IgnoredActors);
    }
    uint8_t ResponseParams[32];
    FMemory::Memset(ResponseParams, Response, sizeof(ResponseParams));
    // 16.10 (CL-15913292) inlines LineTraceSingleByChannel into its callers, so what the finder reads there is
    // FGenericPhysicsInterface::RaycastSingle (0xB9287C), which takes FCollisionObjectQueryParams::DefaultObjectQueryParam too. The
    // world's function never reads an eighth argument.
    const uint64_t DefaultObjectQueryParam = 0;

    const int32_t HitSize = HitStruct->GetStructureSize();
    const auto Read = [&](const uint8_t* Hit)
    {
        FTraceHit Result;
        Result.bHit = true;
        Result.ImpactPoint = *reinterpret_cast<const FVector*>(Hit + ImpactPointProperty->GetOffset_ForInternal());
        FWeakObjectPtr Weak;
        FMemory::Memcpy(&Weak, Hit + ActorProperty->GetOffset_ForInternal(), sizeof(Weak));
        Result.Actor = Cast<AActor>(Weak.Get());
        return Result;
    };
    if (bMulti)
    {
        FScriptArray OutHits;
        using FMultiTrace = bool (*)(UWorld*, FScriptArray*, const FVector*, const FVector*, uint8_t, const void*, const void*);
        reinterpret_cast<FMultiTrace>(Natives::UWorld_LineTraceMultiByChannel)(World, &OutHits, &Start, &End, ECC_WorldStatic, QueryParams, ResponseParams);
        for (int32_t Index = 0; Index < OutHits.Num(); ++Index)
        {
            Hits.Add(Read(static_cast<const uint8_t*>(OutHits.GetData()) + static_cast<size_t>(Index) * HitSize));
        }
        OutHits.Empty();
    }
    else
    {
        TArray<uint8_t> OutHit;
        OutHit.AddZeroed(static_cast<int32_t>(HitSize));
        // FHitResult's constructor leaves Time at 1 (and the weak pointers unset).
        *reinterpret_cast<float*>(OutHit.GetData() + 8) = 1.0f;
        const FWeakObjectPtr None;
        FMemory::Memcpy(OutHit.GetData() + ActorProperty->GetOffset_ForInternal(), &None, sizeof(None));
        using FSingleTrace = bool (*)(UWorld*, void*, const FVector*, const FVector*, uint8_t, const void*, const void*, const void*);
        reinterpret_cast<FSingleTrace>(Natives::UWorld_LineTraceSingleByChannel)(World, OutHit.GetData(), &Start, &End, ECC_WorldStatic, QueryParams, ResponseParams, &DefaultObjectQueryParam);
        FTraceHit& Hit = Hits[Hits.Add(Read(OutHit.GetData()))];
        Hit.bHit = Hit.Actor != nullptr;
    }
    // ~FCollisionQueryParams: its ignored components' and actors' heap allocations.
    for (const size_t Allocation : { 0x40, 0x60 })
    {
        if (void* Memory = *reinterpret_cast<void**>(QueryParams + Allocation))
        {
            FMemory::Free(Memory);
        }
    }
    return Hits;
}

// MaxBodySize: for a body with only its server half compiled out, the most bytes what is left of it takes.
static void SwapStubInSubclasses(UFunction* Function, void* Replacement, const wchar_t* Name, size_t MaxBodySize = 0)
{
    UClass* ToolClass = AFortCreativeMoveTool::StaticClass();
    const int32_t Index = Function ? Finder::ImplementationIndex(Function) : -1;
    UObject* Default = ToolClass && Index >= 0 ? ToolClass->GetDefaultObject(false) : nullptr;
    void** DefaultVTable = Default ? *reinterpret_cast<void***>(Default) : nullptr;
    if (!DefaultVTable)
    {
        UE_LOG(LogFortCreativeMoveTool, Error, TEXT("Finder: AFortCreativeMoveTool::%s_Implementation slot not found"), Name);
        return;
    }
    void* const Stub = DefaultVTable[Index];
    const uintptr_t Body = reinterpret_cast<uintptr_t>(Stub);
    if (!Finder::IsStubFunction(Body) && (MaxBodySize == 0 || Finder::FunctionEnd(Body) <= Body || Finder::FunctionEnd(Body) - Body > MaxBodySize))
    {
        UE_LOG(LogFortCreativeMoveTool, Log, TEXT("Finder: AFortCreativeMoveTool::%s_Implementation (slot 0x%X) is native in this build"), Name, Index);
        return;
    }
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* Class = *It;
        UObject* ClassDefault = Class->IsChildOf(ToolClass) ? Class->GetDefaultObject(false) : nullptr;
        void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (VTable && VTable[Index] == Stub)
        {
            Hooks::SwapVTable(*FString::Printf(L"AFortCreativeMoveTool::%s_Implementation", Name), VTable, Index, Replacement);
        }
    }
}

static void AddNewlyPlacedActor(TStructArray<FOriginalAndSpawnedPair>& Placed, AActor* OriginalActor, AActor* SpawnedActor, bool bSpawnedActorIsForPreview)
{
    FOriginalAndSpawnedPair& Pair = Placed.AddDefaulted();
    Pair.OriginalActor = OriginalActor;
    Pair.SpawnedActor = SpawnedActor;
    Pair.bSpawnedActorIsForPreview = bSpawnedActorIsForPreview;
}

// #685: the restored code's refusals, for reports of copies that fail.
static FString NameOf(const UObject* Object)
{
    return Object ? Object->GetName() : FString(L"none");
}

static FString ClassNameOf(const UObject* Object)
{
    return Object ? Object->GetClass()->GetName() : FString(L"none");
}

// What the behaviours' CanInteract (13.00 0x2AB2AF0) asks of the player before it takes an actor, for the refusals' log
// lines: an island the volume manager has them in (0x1DB53E0) that is saved and that they may edit (0x2343D70).
static FString DescribeEditRights(const AFortCreativeMoveTool* MoveTool)
{
    const APawn* const Pawn = Cast<APawn>(static_cast<UObject*>(MoveTool->GetOwner()));
    const AController* const Controller = Pawn ? static_cast<AController*>(Pawn->Controller) : nullptr;
    APlayerState* const PlayerState = Controller ? static_cast<APlayerState*>(Controller->PlayerState) : nullptr;
    AFortVolumeManager* const VolumeManager = AFortVolumeManager::Get(MoveTool);
    AFortVolume* const Volume = PlayerState && IsLive(VolumeManager) ? VolumeManager->GetVolumeForPlayerState(PlayerState) : nullptr;
    if (!Volume)
    {
        return PlayerState ? L"the volume manager has the player on no island" : L"the phone has no player";
    }
    const FString Island = NameOf(reinterpret_cast<const UObject*>(Volume));
    if (AFortVolume::HasNeverAllowSaving() && Volume->bNeverAllowSaving)
    {
        return L"the player is on " + Island + L", an island nobody can edit (the hub or a featured one)";
    }
    const UFortLevelSaveComponent* const LevelSave = UFortLevelSaveComponent::GetForVolume(reinterpret_cast<AActor*>(Volume));
    if (LevelSave && !LevelSave->DoesPlayerHavePermissionToEdit(PlayerState->UniqueId))
    {
        return L"the player may not edit " + Island;
    }
    return L"the player may edit " + Island + L", so it is the actor's class or place";
}

static uintptr_t ImplementationOf(UFunction* Function)
{
    UObject* Default = Function ? AFortCreativeMoveTool::StaticClass()->GetDefaultObject(false) : nullptr;
    const int32_t Index = Default ? Finder::ImplementationIndex(Function) : -1;
    return Index >= 0 ? reinterpret_cast<uintptr_t>((*reinterpret_cast<void***>(Default))[Index]) : 0;
}

void UObjectInteractionBehavior::StartCreativeInteractionOnServer()
{
    // A BlueprintNativeEvent: the UHT thunk calls the object's own version (FindFunctionChecked by name), as 8.51's
    // StartInteracting did (0x19B8D10). 9.00's CreativeInteraction_MoveObjectsFreely overrides it to spawn the selection's
    // previews (B_CreativeMoveTool_Athena's ServerSpawnPreview), what shows the copied props blue (#681).
    UFunction* Base = FindStaticFunction_StartCreativeInteractionOnServer();
    UFunction* Own = Base ? FindFunction(Base->GetFName()) : nullptr;
    Reflection::FParams Params(Own ? Own : Base, true);
    Params.Call(this);
}

void UObjectInteractionBehavior::PlayGameplayAbility(UClass* ActivatedAbilityClass)
{
    Reflection::FParams Params(FindStaticFunction_PlayGameplayAbility(), true);
    if (Params.Set(L"ActivatedAbilityClass", ActivatedAbilityClass))
    {
        Params.Call(this);
    }
}

FActorTemplateRecord::~FActorTemplateRecord()
{
    uint8_t* Components = static_cast<uint8_t*>(ActorComponents.GetData());
    for (int32_t Index = 0; Index < ActorComponents.Num(); ++Index)
    {
        FComponentRecord* Component = reinterpret_cast<FComponentRecord*>(Components + static_cast<size_t>(Index) * Natives::LevelSave_ComponentRecordSize);
        Component->ComponentClassSubPath.~FString();
        Component->ComponentData.~TArray();
    }
    ActorComponents.Empty();
}

UClass* FActorTemplateRecord::GetActorClass() const
{
    FWeakObjectPtr Weak;
    static_assert(sizeof(Weak) == sizeof(ActorClassWeak));
    FMemory::Memcpy(&Weak, ActorClassWeak, sizeof(Weak));
    if (UClass* const Class = Cast<UClass>(Weak.Get()))
    {
        return Class;
    }
    // A saved record's class may have gone with its last actor.
    return ActorClassPath.IsNone() ? nullptr : LoadObject<UClass>(nullptr, *ActorClassPath.ToString());
}

bool& AFortCreativeMoveTool::bClientNeedsToWaitForReplication() const
{
    return *reinterpret_cast<bool*>(reinterpret_cast<uintptr_t>(this) + Member_SelectedActors.GetOffsetChecked() - 0x10);
}

int32_t& AFortCreativeMoveTool::NumberOfReplicatedSelectedActors() const
{
    return *reinterpret_cast<int32_t*>(reinterpret_cast<uintptr_t>(this) + Member_SelectedActors.GetOffsetChecked() - 0xC);
}

bool& AFortCreativeMoveTool::bIsFirstDragTick() const
{
    return *reinterpret_cast<bool*>(reinterpret_cast<uintptr_t>(this) + Member_SelectionSpaceActorsBounds.GetOffsetChecked() + sizeof(FBox));
}

FTransform& AFortCreativeMoveTool::CameraToWorldAtDragStart() const
{
    // After SelectionToWorldAtDragStart (bounds + 0x20).
    return *reinterpret_cast<FTransform*>(reinterpret_cast<uintptr_t>(this) + Member_SelectionSpaceActorsBounds.GetOffsetChecked() + 0x50);
}

float& AFortCreativeMoveTool::TargetTractorBeamOffset() const
{
    // The next aligned float after the bool: +4 where the bool is aligned itself (9.41 +0xCA8 to 13.20 +0xFA8), +1 on 8.51
    // (+0xC07, without bIsQuickbarSupported before it), where +4 and +8 would reach the rotation and scaling bools.
    const uintptr_t Offset = (static_cast<uintptr_t>(Member_bIsAutoTractorBeamRunning.GetOffsetChecked()) + sizeof(bool) + alignof(float) - 1) & ~(alignof(float) - 1);
    return *reinterpret_cast<float*>(reinterpret_cast<uintptr_t>(this) + Offset);
}

float& AFortCreativeMoveTool::TractorBeamOffset() const
{
    return *(&TargetTractorBeamOffset() + 1);
}

uint8_t* AFortCreativeMoveTool::CachedMoveToolSettings() const
{
    // FMoveToolSettings: the gravity and scaling options a selection of one or no actors had.
    return reinterpret_cast<uint8_t*>(reinterpret_cast<uintptr_t>(this) + Member_SelectionProperty.GetOffsetChecked() + 1);
}

AFortPlayerController* AFortCreativeMoveTool::GetOwningFortPlayerController() const
{
    APawn* Pawn = Cast<APawn>(static_cast<UObject*>(GetOwner()));
    return Pawn ? Cast<AFortPlayerController>(static_cast<UObject*>(Pawn->Controller)) : nullptr;
}

UObjectInteractionBehavior* AFortCreativeMoveTool::DetermineActorMoveMode(const TArray<AActor*>& Actors)
{
    using FDetermine = UObjectInteractionBehavior* (*)(AFortCreativeMoveTool*, const TArray<AActor*>*);
    return reinterpret_cast<FDetermine>(Natives::AFortCreativeMoveTool_DetermineActorMoveMode)(this, &Actors);
}

UObjectInteractionBehavior* AFortCreativeMoveTool::GetInteractionBehaviorForActor(AActor* Actor)
{
    using FGet = UObjectInteractionBehavior* (*)(AFortCreativeMoveTool*, AActor*);
    return reinterpret_cast<FGet>(Natives::AFortCreativeMoveTool_GetInteractionBehaviorForActor)(this, Actor);
}

bool AFortCreativeMoveTool::IsOverlappingIdenticalActor(AActor* Actor, const FTransform& Transform)
{
    using FIsOverlapping = bool (*)(AFortCreativeMoveTool*, AActor*, const FTransform*);
    return reinterpret_cast<FIsOverlapping>(Natives::AFortCreativeMoveTool_IsOverlappingIdenticalActor)(this, Actor, &Transform);
}

uint8_t AFortCreativeMoveTool::GetSelectionPropertyForActors()
{
    // 8.51 0x184D900.
    TStructArray<FCreativeSelectedActorInfo>& Selected = SelectedActors;
    if (Selected.Num() <= 1)
    {
        return Selected.Num() == 1 ? SelectionSingle : SelectionNone;
    }
    for (int32_t Index = 0; Index < Selected.Num(); ++Index)
    {
        AActor* Actor = Selected[Index].Actor;
        UObjectInteractionBehavior* Behavior = Actor ? GetInteractionBehaviorForActor(Actor) : nullptr;
        if (IsChildOf(Behavior, UMoveBuildingsOnGrid::StaticClass()))
        {
            return SelectionMultipleOnGrid;
        }
    }
    return SelectionMultiple;
}

void AFortCreativeMoveTool::CalculateBounds(FTransform& OutSelectionToWorld, FBox& OutSelectionSpaceActorsBounds)
{
    // 8.51 0x1847760. The selection's frame is the first actor's location and unsigned scale with no rotation; the box,
    // every actor's box in that frame, is then moved so the frame sits at its bottom centre.
    TStructArray<FCreativeSelectedActorInfo>& Selected = SelectedActors;
    OutSelectionToWorld = FTransform();
    for (int32_t Index = 0; Index < Selected.Num(); ++Index)
    {
        if (AActor* First = Selected[Index].Actor)
        {
            const FTransform FirstTransform = First->GetTransform();
            OutSelectionToWorld.Translation = FirstTransform.Translation;
            OutSelectionToWorld.Scale3D = FVector(FMath::Abs(FirstTransform.Scale3D.X), FMath::Abs(FirstTransform.Scale3D.Y), FMath::Abs(FirstTransform.Scale3D.Z));
            break;
        }
    }
    OutSelectionToWorld.Rotation = FRotator(0.0f, 0.0f, 0.0f).Quaternion();

    FBox Bounds;
    for (int32_t Index = 0; Index < Selected.Num(); ++Index)
    {
        AActor* Actor = Selected[Index].Actor;
        if (!Actor)
        {
            continue;
        }
        const FTransform ActorToSelection = Actor->GetTransform() * OutSelectionToWorld.Inverse();
        const FBox LocalBox = SelectionBoxOf(Actor);
        if (LocalBox.IsValid)
        {
            Bounds += LocalBox.TransformBy(ActorToSelection);
        }
    }

    const FVector Pivot((Bounds.Min.X + Bounds.Max.X) * 0.5f, (Bounds.Min.Y + Bounds.Max.Y) * 0.5f, Bounds.Min.Z);
    OutSelectionToWorld.Translation = OutSelectionToWorld.TransformPosition(Pivot);
    OutSelectionSpaceActorsBounds = FBox(Bounds.Min - Pivot, Bounds.Max - Pivot);
}

void AFortCreativeMoveTool::StartInteracting(const TArray<AActor*>& Actors)
{
    // 8.51 0x1873610.
    if (UObjectInteractionBehavior* Active = ActiveMovementMode)
    {
        const TStructArray<FCreativeSelectedActorInfo>& Held = SelectedActors;
        UE_LOG(LogFortCreativeMoveTool, Log, TEXT("Creative phone: %s is still in %s with %d selected actor(s), so %d new actor(s) aren't selected"), *NameOf(this), *NameOf(Active), Held.Num(), Actors.Num());
        return;
    }
    ActiveMovementMode = DetermineActorMoveMode(Actors);
    UObjectInteractionBehavior* MovementMode = ActiveMovementMode;
    if (!MovementMode)
    {
        return;
    }
    TStructArray<FCreativeSelectedActorInfo>& Selected = SelectedActors;
    for (AActor* Actor : Actors)
    {
        if (IsLive(Actor))
        {
            Selected.AddDefaulted().Actor = Actor;
        }
    }
    FTransform& SelectionTransform = SelectionToWorld;
    FBox& SelectionBounds = SelectionSpaceActorsBounds;
    CalculateBounds(SelectionTransform, SelectionBounds);

    static UClass* BuildingActorClass = ABuildingActor::StaticClass();
    // The building relevancy delegate takes (AActor*, float NewCullDistance): the replication graph's handler (10.40
    // 0x18AB5B0) sets the actor's CullDistanceSquared to (NewCullDistance + 1000)^2. 8.40 (0x17CB57E) passes
    // CreativeMoveTool.ForcedRelevancyDistanceWhileMoving; without it the handler squared a garbage register, so a
    // multi-selection's farther copies stopped replicating their moves until the player came close (#848).
    TMulticastDelegate<AActor*, float>* RelevancyChanged = static_cast<TMulticastDelegate<AActor*, float>*>(Natives::BuildingActorRelevancyChanged);
    const float ForcedRelevancyDistance = ConsoleFloat(L"CreativeMoveTool.ForcedRelevancyDistanceWhileMoving", 55000.0f);
    for (int32_t Index = 0; Index < Selected.Num(); ++Index)
    {
        FCreativeSelectedActorInfo& Info = Selected[Index];
        AActor* Actor = Info.Actor;
        Info.UnscaledActorToSelectionAtDragStart = Actor->GetTransform() * SelectionTransform.Inverse();
        Info.DragStartGridSnapPoint = SelectionTransform.Translation - SnapToBuildingGrid(SelectionTransform.Translation);

        FVector Scale = Actor->GetActorScale3D();
        if (IsChildOf(Actor, BuildingActorClass))
        {
            const float Baseline = 1.0f / FMath::Abs(static_cast<ABuildingActor*>(Actor)->BaselineScale);
            Scale = Scale * Baseline;
        }
        FVector& Modifier = ScaleModifier;
        Modifier = FVector(ClampScale(Modifier.X, Scale.X), ClampScale(Modifier.Y, Scale.Y), ClampScale(Modifier.Z, Scale.Z));

        Info.bWasCollisionEnabled = Actor->bActorEnableCollision;
        if (Info.bWasCollisionEnabled)
        {
            Actor->SetActorEnableCollision(false);
            if (!bClientNeedsToWaitForReplication())
            {
                Reflection::FParams Params(FindStaticFunction_MulticastSetCollisionForActor(), true);
                Params.Set(L"Actor", Actor);
                Params.Set(L"bEnableCollision", false);
                Params.Call(this);
            }
        }

        Info.OriginalRelevancyDistance = 0.0f;
        if (IsChildOf(Actor, BuildingActorClass))
        {
            Info.OriginalRelevancyDistance = static_cast<ABuildingActor*>(Actor)->CullDistance;
            RelevancyChanged->Broadcast(Actor, ForcedRelevancyDistance);
        }
        else
        {
            Info.OriginalRelevancyDistance = FMath::Sqrt(static_cast<float>(Actor->NetCullDistanceSquared));
        }
        Info.bWasDormant = Actor->NetDormancy > DORM_Awake;
        if (Info.bWasDormant)
        {
            Actor->SetNetDormancy(DORM_Awake);
        }
        if (IsChildOf(Actor, ABuildingSMActor::StaticClass()))
        {
            reinterpret_cast<void (*)(AActor*)>(Natives::ABuildingSMActor_PrepareForMove)(Actor);
        }
    }

    if (!bClientNeedsToWaitForReplication())
    {
        const int32_t ElementSize = FCreativeSelectedActorInfo::StaticStruct()->GetStructureSize();
        Reflection::FParams Client(FindStaticFunction_ClientStartInteracting(), true);
        Client.Set(L"NewActiveMovementMode", MovementMode);
        SetArrayParameter(Client, L"NewSelectedActors", Selected.GetData(), Selected.Num(), ElementSize);
        Client.Set(L"NewSelectionToWorld", SelectionTransform);
        Client.Set(L"NewSelectionSpaceActorBounds", SelectionBounds);
        Client.Call(this);

        Reflection::FParams Remote(FindStaticFunction_RemoteClientsUpdateSelectedActors(), true);
        SetArrayParameter(Remote, L"NewSelectedActors", Selected.GetData(), Selected.Num(), ElementSize);
        Remote.Set(L"CurrentObjectInteractionBehvaior", MovementMode);
        Remote.Call(this);
    }

    bIsPushPressed = false;
    bIsPullPressed = false;
    bIsAutoTractorBeamRunning = ConsoleInt(L"CreativeMoveTool.MovingFreely_EnableAutoTractorBeam", 1) != 0;
    TargetTractorBeamOffset() = 0.0f;
    TractorBeamOffset() = 0.0f;
    TargetRotationOffset = FQuat();
    RotationOffset = FQuat();
    bIsRotateClockwisePressed = false;
    bIsRotateCounterclockwisePressed = false;
    bIsFirstDragTick() = true;
    bIsPreviewingMove = true;
    MovementMode->StartCreativeInteractionOnServer();

    const uint8_t NewSelectionProperty = GetSelectionPropertyForActors();
    const uint8_t OldSelectionProperty = SelectionProperty;
    if (NewSelectionProperty != OldSelectionProperty)
    {
        if (OldSelectionProperty == SelectionSingle)
        {
            CachedMoveToolSettings()[0] = bAllowGravityOnPlace;
            CachedMoveToolSettings()[1] = bIsScalingInsteadOfRotating;
        }
        SelectionProperty = NewSelectionProperty;
        uint8_t Parameters = NewSelectionProperty;
        const FMulticastScriptDelegate& Changed = OnSelectionPropertyChanged;
        Changed.ProcessMulticastDelegate(&Parameters);
    }
}

// The actor a level save record describes, with the record's properties (bForPreviewing: off the structural grid).
static AActor* SpawnActorFromTemplate(UWorld* World, const FActorTemplateRecord& Template, const FTransform& TargetTransform, ULevel* Level, AFortPlayerController* Controller,
    AFortVolumeManager* VolumeManager, bool bForPreviewing)
{
    UClass* const TemplateClass = Template.GetActorClass();
    AActor* Spawned = nullptr;
    if (World && TemplateClass)
    {
        FActorSpawnParameters SpawnParameters;
        SpawnParameters.Instigator = Controller->GetPawn();
        SpawnParameters.OverrideLevel = Level;
        SpawnParameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        SpawnParameters.bNoFail = true;
        SpawnParameters.bDeferConstruction = true;
        Spawned = World->SpawnActor(TemplateClass, &TargetTransform, SpawnParameters);
    }
    ABuildingSMActor* SpawnedBuilding = Cast<ABuildingSMActor>(static_cast<UObject*>(Spawned));
    if (bForPreviewing && SpawnedBuilding)
    {
        SpawnedBuilding->bRegisterWithStructuralGrid = false;
        SpawnedBuilding->bIsForPreviewing = true;
    }
    if (Spawned)
    {
        if (Natives::bLevelSaveApplyTemplateTakesGuid)
        {
            // The copy isn't in the island's save yet: ULevelSaveRecord::AddActorToSave (12.00 0x1E1FBF0) gives it a
            // new saved GUID when it joins, so it starts with none, as a freshly spawned actor does.
            // 16.20 (CL-15987165 0x49C6B74) adds the record spawner's delegate (+0x50) as a sixth, broadcast with the actor: none here.
            FMulticastDelegateBase NoListeners;
            reinterpret_cast<void (*)(AActor*, FGuid, const FTransform*, const FActorTemplateRecord*, void*, FMulticastDelegateBase*)>(Natives::LevelSave_ApplyTemplate)(Spawned, FGuid(),
                &TargetTransform, &Template, nullptr, &NoListeners);
        }
        else
        {
            reinterpret_cast<void (*)(AActor*, const FTransform*, const FActorTemplateRecord*, void*)>(Natives::LevelSave_ApplyTemplate)(Spawned, &TargetTransform, &Template, nullptr);
        }
    }
    if (SpawnedBuilding)
    {
        if (Natives::bApplySavedSupportStatusTakesCapture)
        {
            // 12.30: the lambda's body reads its captured actor at +8, 16.00's Execute at +0x18 (Finder::ResolveCreativeMoveToolLive).
            void* Capture[4] = { nullptr, SpawnedBuilding, nullptr, SpawnedBuilding };
            reinterpret_cast<void (*)(void*)>(Natives::ABuildingSMActor_ApplySavedSupportStatus)(Capture);
        }
        else
        {
            reinterpret_cast<void (*)(AActor*)>(Natives::ABuildingSMActor_ApplySavedSupportStatus)(SpawnedBuilding);
        }
        // Set opposite first: SetMirrored does nothing when the flag already matches.
        const bool bMirrored = TargetTransform.Scale3D.X < 0.0f;
        SpawnedBuilding->bMirrored = !bMirrored;
        CallVirtual<void>(SpawnedBuilding, Natives::ABuildingSMActor_SetMirroredIndex, bMirrored);
    }
    if (VolumeManager)
    {
        VolumeManager->ResaveActor(Spawned);
    }
    return Spawned;
}

// What ServerSpawnSelectedActorsWithTransform_Implementation has placed so far, while it runs.
static TArray<AActor*>* PlacedBySelection = nullptr;

AActor* AFortCreativeMoveTool::SpawnActorWithTransform(AActor* ActorToSpawn, FTransform TargetTransform, bool bAllowGravity, bool bAllowOverlap, bool bIgnoreStructuralIssues,
    bool bForPreviewing)
{
    // 8.51 0x1871CB0.
    AActor* Spawned = nullptr;
    const auto Finish = [this, &Spawned, ActorToSpawn, bForPreviewing]()
    {
        if (Spawned)
        {
            if (IsChildOf(Spawned, ABuildingActor::StaticClass()))
            {
                CallVirtual<void>(Spawned, Natives::ABuildingActor_ResolveCollisionTouchesIndex, true);
            }
            // 12.40+: the client's OnRep_NewlyPlacedActors (12.41 0x25D1490) only shows a preview pair again, where a
            // placed one goes to the active behaviour.
            AddNewlyPlacedActor(NewlyPlacedActors, ActorToSpawn, Spawned, bForPreviewing);
            bClientNeedsToProcessNewlyPlacedActors = true;
        }
        if (!Spawned && GetNetMode() == NM_DedicatedServer)
        {
            if (UObjectInteractionBehavior* MovementMode = ActiveMovementMode)
            {
                UClass* FailAbility = MovementMode->FailAbility;
                static UClass* GameplayAbilityClass = ClassByPath(L"/Script/FortniteGame.FortGameplayAbility");
                MovementMode->PlayGameplayAbility(FailAbility && GameplayAbilityClass && FailAbility->IsChildOf(GameplayAbilityClass) ? FailAbility : nullptr);
            }
        }
        return Spawned;
    };
    if (!ActorToSpawn)
    {
        return Finish();
    }

    if (!IsChildOf(ActorToSpawn, ABuildingActor::StaticClass()))
    {
        if (UWorld* World = GetWorld())
        {
            Spawned = World->SpawnActor(ActorToSpawn->GetClass(), &TargetTransform, FActorSpawnParameters());
        }
        return Finish();
    }

    AFortPlayerController* Controller = GetOwningFortPlayerController();
    if (!Controller)
    {
        UE_LOG(LogFortCreativeMoveTool, Log, TEXT("Creative phone: %s can't copy %s: the phone has no player controller"), *NameOf(this), *ClassNameOf(ActorToSpawn));
        return Finish();
    }

    FBox Bounds = ComponentsBoundingBox(ActorToSpawn, true);
    FBox LocalBox;
    if (MeshBoundsOf(ActorToSpawn, LocalBox))
    {
        Bounds = LocalBox.TransformBy(ActorToSpawn->GetTransform());
    }

    if (bAllowGravity && ConsoleInt(L"CreativeMoveTool.MovingFreely_UseGravity", 1) != 0)
    {
        UWorld* World = GetWorld();
        const FVector Centre((Bounds.Max.X + Bounds.Min.X) * 0.5f, (Bounds.Max.Y + Bounds.Min.Y) * 0.5f, 0.0f);
        const FVector Start(Centre.X, Centre.Y, ConsoleFloat(L"CreativeMoveTool.Drops_HitcastOffset", 10.0f) + Bounds.Min.Z);
        TArray<AActor*> Ignored;
        Ignored.Add(ActorToSpawn);
        const TArray<FTraceHit> Floor = LineTrace(World, Start, FVector(Centre.X, Centre.Y, -10000.0f), ECR_Block, Ignored, false);
        if (Floor.Num() > 0 && Floor[0].bHit)
        {
            bool bDrop = true;
            AActor* FloorActor = Floor[0].Actor;
            static UClass* StaticReplicatedClass = ClassByPath(L"/Script/FortniteGame.FortStaticReplicatedActor");
            if (IsChildOf(FloorActor, AStaticMeshActor::StaticClass()) || IsChildOf(FloorActor, StaticReplicatedClass))
            {
                // A static floor over the landscape: dropped only when no landscape is between it and the actor's top.
                static UClass* LandscapeProxyClass = ClassByPath(L"/Script/Landscape.LandscapeStreamingProxy");
                static UClass* LandscapeClass = ClassByPath(L"/Script/Landscape.Landscape");
                Ignored.Add(FloorActor);
                for (const FTraceHit& Hit : LineTrace(World, Floor[0].ImpactPoint, FVector(Centre.X, Centre.Y, Bounds.Max.Z), ECR_Overlap, Ignored, true))
                {
                    if (IsLive(Hit.Actor) && (IsChildOf(Hit.Actor, LandscapeProxyClass) || IsChildOf(Hit.Actor, LandscapeClass)))
                    {
                        bDrop = false;
                    }
                }
            }
            if (bDrop)
            {
                TargetTransform.Translation.Z = Floor[0].ImpactPoint.Z - (Bounds.Min.Z - TargetTransform.Translation.Z);
            }
        }
    }

    FVector Location = TargetTransform.Translation;
    FRotator Rotation = TargetTransform.Rotation.Rotator();
    TArray<ABuildingActor*> ExistingBuildings;
    uint8_t MarkerOptionalAdjustment = 0;
    const int32_t QueryResult = CallVirtual<int32_t>(Controller, Natives::AFortPlayerController_CanPlaceBuildableClassInStructuralGridIndex, ActorToSpawn->GetClass(), &Location,
        &Rotation, false, &ExistingBuildings, &MarkerOptionalAdjustment);
    // A selection's pieces don't replace each other. A gallery's walls stand closer than the grid's 512, so two of them share
    // an edge (15.20's Lazy Links gallery: 7 of its 110), and the later one destroyed the earlier. 9.00+ place the whole
    // selection in one request, whose body is stripped: best guess, Epic's likely leaves the selection out as well.
    for (int32_t Index = ExistingBuildings.Num() - 1; PlacedBySelection && Index >= 0; --Index)
    {
        if (PlacedBySelection->Contains(static_cast<AActor*>(ExistingBuildings[Index])))
        {
            ExistingBuildings.RemoveAt(Index);
        }
    }

    AFortVolumeManager* const VolumeManager = AFortVolumeManager::Get(this);
    ULevel* Level = nullptr;
    if (VolumeManager)
    {
        const FVector Top(TargetTransform.Translation.X, TargetTransform.Translation.Y, TargetTransform.Translation.Z + FMath::Abs(Bounds.Max.Z - Bounds.Min.Z));
        AFortVolume* Volume = VolumeManager->GetVolumeForLocation(Top);
        if (!Volume && bForPreviewing)
        {
            // Core's: ServerDuplicateStartInteracting spawns a grid piece's copy at MovingOnGrid_LowSpawnHeight (-5500),
            // inside the islands of the builds whose body Core follows (8.40 0x17C9550 also refuses a copy without a
            // volume). 10.40 CL-9380822's islands sit around Z 24700 (their spawns) and their volume boxes (0x142E8A0)
            // don't reach -5500, so every grid copy found no volume (#816, #821). 10.31 and 10.40 have the server body
            // stripped (the cvar is only registered), so Epic's later handling can't be read: a preview copy
            // takes the original's island volume (its budget and streamed level).
            const FVector SourceLocation = ActorToSpawn->GetTransform().Translation;
            Volume = VolumeManager->GetVolumeForLocation(FVector(SourceLocation.X, SourceLocation.Y, SourceLocation.Z + FMath::Abs(Bounds.Max.Z - Bounds.Min.Z)));
        }
        if (!Volume)
        {
            UE_LOG(LogFortCreativeMoveTool, Log, TEXT("Creative phone: %s can't copy %s: no island volume at (%.0f, %.0f, %.0f)"), *NameOf(this), *ClassNameOf(ActorToSpawn), Top.X, Top.Y, Top.Z);
            return nullptr;
        }
        // 8.51's body passed ExistingBuildings to its replacement check (0x125A360: only while its cvar is 1, the new actor
        // as a one-element array against them, 0x125A3F0); 9.00+ have only the new-actor check, which Core asks on every build.
        const FFortCreativeBudgetTracker* Budget = Volume->GetBudgetTracker();
        const bool bCanAfford = Budget && Budget->CanAddActor(ActorToSpawn);
        UPlaysetLevelStreamComponent* LevelStream = UPlaysetLevelStreamComponent::GetForActor(reinterpret_cast<AActor*>(Volume));
        ULevelStreaming* Streamed = LevelStream ? static_cast<ULevelStreaming*>(static_cast<UObject*>(LevelStream->StreamedLevel)) : nullptr;
        Level = Streamed ? static_cast<ULevel*>(Streamed->LoadedLevel) : nullptr;
        if (!bCanAfford)
        {
            UE_LOG(LogFortCreativeMoveTool, Log, TEXT("Creative phone: %s can't copy %s: the island's budget refused it (%d existing building(s) to replace, preview %s)"), *NameOf(this), *ClassNameOf(ActorToSpawn),
                ExistingBuildings.Num(), bForPreviewing ? TEXT("true") : TEXT("false"));
            return Finish();
        }
    }

    const bool bGridAllows = QueryResult == GridCanAdd || QueryResult == GridExistingActor || QueryResult == GridForcedAdd;
    const bool bStructureAllows = bIgnoreStructuralIssues || bGridAllows;
    const bool bOverlapAllows = bStructureAllows && (bAllowOverlap || !IsOverlappingIdenticalActor(ActorToSpawn, TargetTransform));
    if (!bOverlapAllows)
    {
        UE_LOG(LogFortCreativeMoveTool, Log, TEXT("Creative phone: %s can't copy %s: %s (structural grid result %d)"), *NameOf(this), *ClassNameOf(ActorToSpawn),
            bStructureAllows ? L"an identical actor overlaps" : L"the structural grid refused it", QueryResult);
    }
    if (bOverlapAllows)
    {
        // Core's: not for a preview copy, which may stand on its original (ServerDuplicateStartInteracting, #848).
        if (bShouldDestroyPropsWhenPlacing && !bForPreviewing)
        {
            const FGameplayTag StructuralDeath{ FName(L"Gameplay.Effect.InstantDeath.StructuralSupport") };
            for (ABuildingActor* Existing : ExistingBuildings)
            {
                if (Existing && Existing->IsDestroyedByPlacementOf(Cast<ABuildingSMActor>(static_cast<UObject*>(ActorToSpawn)), TargetTransform))
                {
                    Existing->Die(StructuralDeath, nullptr, nullptr);
                }
            }
        }

        FActorTemplateRecord Template;
        reinterpret_cast<void (*)(AActor*, FActorTemplateRecord*, int64_t)>(Natives::LevelSave_CreateTemplate)(ActorToSpawn, &Template, 0);
        Spawned = SpawnActorFromTemplate(ActorToSpawn->GetWorld(), Template, TargetTransform, Level, Controller, VolumeManager, bForPreviewing);
        // 11.20 made bRegisterWithStructuralGrid SaveGame (flags 0x0020080001000015; 8.51 to 11.10 0x0020080000010001), so
        // CreateTemplate records the preview copy's false and the piece placed from it kept it: ServerSpawnActorWithTransform
        // never added it to the grid, and nothing above it had support (#1037, EFortStructuralGridQueryResults 3). 9.00+
        // strip this body, so Epic's later handling can't be read; likely the placed piece takes its class's own value,
        // which is what 8.51's template (without the flag) gave it.
        ABuildingSMActor* SpawnedBuilding = Cast<ABuildingSMActor>(static_cast<UObject*>(Spawned));
        ABuildingSMActor* SourceBuilding = Cast<ABuildingSMActor>(static_cast<UObject*>(ActorToSpawn));
        if (!bForPreviewing && SpawnedBuilding && SourceBuilding && SourceBuilding->bIsForPreviewing)
        {
            SpawnedBuilding->bRegisterWithStructuralGrid = static_cast<ABuildingSMActor*>(SpawnedBuilding->GetClass()->GetDefaultObject())->bRegisterWithStructuralGrid;
        }
        static UClass* LevelDuplicatable = ClassByPath(L"/Script/FortniteGame.LevelDuplicatable");
        if (Spawned && LevelDuplicatable && UKismetSystemLibrary::DoesImplementInterface(Spawned, LevelDuplicatable))
        {
            UFunction* PostFinishDuplication = Spawned->FindFunction(FName(L"PostFinishDuplication"));
            Reflection::FParams Params(PostFinishDuplication, true);
            if (PostFinishDuplication && Params.Set(L"SourceObject", static_cast<UObject*>(ActorToSpawn)))
            {
                Params.Call(Spawned);
            }
        }
        if (QueryResult == GridExistingActor && !bForPreviewing)
        {
            for (ABuildingActor* Existing : ExistingBuildings)
            {
                if (static_cast<AActor*>(Existing) != ActorToSpawn && Existing)
                {
                    Existing->Destroy(true, true);
                }
            }
        }
    }
    return Finish();
}

void AFortCreativeMoveTool::ServerStartInteracting_Implementation(const TArray<AActor*>& Actors, const FTransform& DragStart)
{
    // 8.51 0x186ECA0.
    FFlashCountedActorInfo& Cut = CutActors;
    Cut.Actors.Empty();
    Cut.FlashCounter = static_cast<int8_t>(Cut.FlashCounter + 1);
    UObjectInteractionBehavior* MoveMode = DetermineActorMoveMode(Actors);
    if (!MoveMode)
    {
        return;
    }
    if (!IsChildOf(MoveMode, UMoveObjectsFreely::StaticClass()))
    {
        CameraToWorldAtDragStart() = DragStart;
        StartInteracting(Actors);
        return;
    }

    // Props are cut: copies are spawned to move, and the originals hidden until the move ends.
    Reflection::FParams Duplicate(FindStaticFunction_ServerDuplicateStartInteracting(), true);
    SetArrayParameter(Duplicate, L"Actors", Actors.GetData(), Actors.Num(), sizeof(AActor*));
    Duplicate.Set(L"DragStart", DragStart);
    Duplicate.Call(this);
    if (!IsChildOf(static_cast<UObjectInteractionBehavior*>(ActiveMovementMode), UMoveObjectsFreely::StaticClass()))
    {
        return;
    }
    // Only the originals that have a copy, as Finished_CutDuplicateStartInteractingOnServer (9.41+, intact, 10.40 0x1C19D90)
    // goes over its pairs. 8.51's body cut every actor it was sent: the interaction's end on the server (10.40 0x1C19700)
    // destroys all of CutActors once something was placed, so a piece whose copy the island refused was lost.
    TStructArray<FOriginalAndSpawnedPair>& Pairs = NewlyPlacedActors;
    for (int32_t Index = 0; Index < Pairs.Num(); ++Index)
    {
        AActor* const Actor = Pairs[Index].OriginalActor;
        if (!Actor)
        {
            continue;
        }
        FCreativeSelectedActorInfo& Info = Cut.Actors.AddDefaulted();
        Info.Actor = Actor;
        Info.bWasCollisionEnabled = Actor->bActorEnableCollision;
        Cut.FlashCounter = static_cast<int8_t>(Cut.FlashCounter + 1);
        Actor->SetActorEnableCollision(false);
        Actor->SetActorHiddenInGame(true);
    }
    bClientNeedsToProcessNewlyPlacedActors = false;
}

void AFortCreativeMoveTool::ServerDuplicateStartInteracting_Implementation(const TArray<AActor*>& Actors, const FTransform& DragStart)
{
    // 8.51 0x186E0E0. Grid pieces are copied far below the map, where they meet no other piece, until they are placed.
    FFlashCountedActorInfo& Cut = CutActors;
    Cut.Actors.Empty();
    Cut.FlashCounter = static_cast<int8_t>(Cut.FlashCounter + 1);
    if (Actors.Num() <= 0)
    {
        return;
    }
    TStructArray<FOriginalAndSpawnedPair>& Placed = NewlyPlacedActors;
    if (bClientNeedsToWaitForReplication() || Placed.Num() > 0)
    {
        const TStructArray<FCreativeSelectedActorInfo>& Held = SelectedActors;
        UE_LOG(LogFortCreativeMoveTool, Log, TEXT("Creative phone: %s copies %d actor(s) while the last copy waits: %d of %d selected actor(s) reported by the client (waiting %s), %d placed pair(s) unreported"),
            *NameOf(this), Actors.Num(), NumberOfReplicatedSelectedActors(), Held.Num(), bClientNeedsToWaitForReplication() ? TEXT("true") : TEXT("false"), Placed.Num());
    }
    Placed.Empty();
    UObjectInteractionBehavior* MoveMode = DetermineActorMoveMode(Actors);
    if (!MoveMode)
    {
        UE_LOG(LogFortCreativeMoveTool, Log, TEXT("Creative phone: %s can't copy %d actor(s) (the first %s): no interaction behaviour takes them, %s"), *NameOf(this), Actors.Num(), *ClassNameOf(Actors[0]),
            *DescribeEditRights(this));
        return;
    }
    const bool bOnGrid = IsChildOf(MoveMode, UMoveBuildingsOnGrid::StaticClass());
    const float LowSpawnHeight = ConsoleFloat(L"CreativeMoveTool.MovingOnGrid_LowSpawnHeight", -5500.0f);
    // Core's (#848): the copy is selected only when a behaviour takes it, and on a dedicated server the behaviours take an
    // actor only inside the player's island (UObjectInteractionBehavior's slot 0x79, 10.40 0x1C23680: AFortVolume::Contains
    // of the controller's volume, bDoesRequireCreatePermission). 10.40's islands don't reach -5500 (#816), so a grid copy
    // there came back unselected and the phone waited for it for good (NumberOfReplicatedSelectedActors 1, SelectedActors
    // 0). A copy whose low spot is outside the original's island stays where the original is.
    AFortVolumeManager* const VolumeManager = bOnGrid ? AFortVolumeManager::Get(this) : nullptr;
    TArray<AActor*> Copies;
    for (AActor* Actor : Actors)
    {
        if (!Actor)
        {
            Copies.Add(nullptr);
            continue;
        }
        FTransform Transform = Actor->GetTransform();
        const FVector LowSpot(Transform.Translation.X, Transform.Translation.Y, LowSpawnHeight);
        if (bOnGrid && (!VolumeManager || VolumeManager->GetVolumeForLocation(LowSpot) == VolumeManager->GetVolumeForLocation(Transform.Translation)))
        {
            Transform.Translation.Z = LowSpawnHeight;
        }
        Copies.Add(SpawnActorWithTransform(Actor, Transform, false, true, true, true));
    }
    NumberOfReplicatedSelectedActors() = 0;
    bClientNeedsToWaitForReplication() = true;
    bClientNeedsToProcessNewlyPlacedActors = true;
    CameraToWorldAtDragStart() = DragStart;
    StartInteracting(Copies);
}

TSharedPtr<FCreativeUserContent> AFortCreativeMoveTool::SaveActorsToContent(AFortPlayerControllerAthena* FortPC, const TArray<AActor*>& Actors)
{
    if (Actors.Num() <= 0 || !Natives::LevelSave_CreateTemplate || !Natives::LevelSave_ApplyTemplate)
    {
        return nullptr;
    }
    // Best guess at Epic's server half (no build has it): the save the client runs on the same selection for its slot
    // (PopulateQuickbarSlotFromSelection 12.21 0x1C54F80 -> 0x25128B0) asks no interaction behaviour and no island; a
    // behaviour only marks the record bRequiresGridPlacement. Its ULevelSaveRecord::AddActorToSave (0x1F24200) refuses
    // only what isn't ILevelSaveSpawnable or isn't CanBeSavedToCreativeVolume ("IS NOT A WHITELISTED CLASS"). Epic's own
    // servers took Battle Royale island actors into the quickbar (#1055: C2S3 videos), so the behaviour's island check
    // (GetInteractionBehaviorForActor on a dedicated server) isn't asked here.
    for (AActor* Actor : Actors)
    {
        const wchar_t* const Refusal = !IsLive(Actor) || !IsChildOf(Actor, ABuildingActor::StaticClass()) ? L"it isn't a building actor"
            : !CanBeSavedToCreativeVolume(Actor) ? L"it can't be saved to a Creative volume" : nullptr;
        if (Refusal)
        {
            UE_LOG(LogFortCreativeMoveTool, Log, TEXT("Creative phone: %s can't save %s (%s): %s"), *NameOf(this), *NameOf(Actor), *ClassNameOf(Actor), Refusal);
            return nullptr;
        }
    }
    TSharedPtr<FCreativeUserContent> Content = MakeShared<FCreativeUserContent>();
    FVector Pivot;
    for (AActor* Actor : Actors)
    {
        Pivot = Pivot + Actor->GetTransform().Translation;
        Content->bRequiresGridPlacement = Content->bRequiresGridPlacement || IsChildOf(GetInteractionBehaviorForActor(Actor), UMoveBuildingsOnGrid::StaticClass());
    }
    Pivot = Pivot * (1.0f / static_cast<float>(Actors.Num()));
    if (Content->bRequiresGridPlacement)
    {
        Pivot = SnapToBuildingGrid(Pivot);
    }
    for (AActor* Actor : Actors)
    {
        TSharedPtr<FActorTemplateRecord> Template = MakeShared<FActorTemplateRecord>();
        reinterpret_cast<void (*)(AActor*, FActorTemplateRecord*, int64_t)>(Natives::LevelSave_CreateTemplate)(Actor, Template.Get(), 0);
        FTransform Transform = Actor->GetTransform();
        const FBox LocalBox = SelectionBoxOf(Actor);
        Transform.Translation = Transform.Translation - Pivot;
        if (LocalBox.IsValid)
        {
            Content->Bounds += LocalBox.TransformBy(Transform);
        }
        Content->Actors.Add(FCreativeUserContent::FSavedActor{ MoveTemp(Template), Transform });
    }
    return Content;
}

// Epic's file-static ForceMoveActor (12.21 0x24FB070, STAT_ForceMoveActor), which MulticastForceMoveActor_Implementation
// (0x250F000, vtable +0xB68) runs: a building's root is Static (ABuildingSMActor's constructor), and a Static root refuses
// every move once its actor is initialized, so the root is made Movable (SetMobility) before SetActorTransform (teleport),
// between the building's own before/after-move virtuals (+0xE60/+0xE68). A copy the phone just spawned is a building, so
// SetActorLocation alone left it where the record's half-cell placeholder put it (#1052, 12.21 build-1629: the speaker,
// box 65 x 39 x 47, stood ~218 under the crosshair line both times, at exactly the placeholder's hold place). Builds with
// MulticastForceMoveActor run Epic's (on the server and each client that already has the actor); the others do its steps.
static void ForceMoveActor(AFortCreativeMoveTool* MoveTool, AActor* Actor, const FTransform& NewTransform)
{
    if (UFunction* const ForceMove = AFortCreativeMoveTool::FindStaticFunction_MulticastForceMoveActor())
    {
        Reflection::FParams Params(ForceMove, true);
        if (Params.Set(L"ActorToMove", Actor) && Params.Set(L"NewTransform", NewTransform) && Params.Call(MoveTool))
        {
            return;
        }
    }
    USceneComponent* const Root = Actor->GetRootComponent();
    if (IsLive(reinterpret_cast<UObject*>(Root)) && Root->Mobility != EComponentMobility::Movable)
    {
        Root->SetMobility(EComponentMobility::Movable);
    }
    Actor->SetActorLocation(NewTransform.Translation, false, true);
}

static FCreativeMoveToolView ServerView(AFortPlayerControllerAthena* FortPC)
{
    FCreativeMoveToolView View;
    APawn* const Pawn = FortPC->GetPawn();
    APlayerCameraManager* const CameraManager = static_cast<APlayerCameraManager*>(FortPC->PlayerCameraManager);
    View.Pawn = Pawn ? Pawn->GetTransform().Translation : FVector();
    View.Camera = IsLive(reinterpret_cast<UObject*>(CameraManager)) ? CameraManager->GetCameraLocation() : FVector();
    View.Rotation = ServerViewRotation(FortPC);
    return View;
}

void AFortCreativeMoveTool::CancelMovement()
{
#if WITH_SERVER_CODE
    if (Member_ActiveMovementMode.IsAvailable() && static_cast<UObjectInteractionBehavior*>(ActiveMovementMode))
    {
        Reflection::FParams Clear(FindStaticFunction_ServerClearMovementMode(), true);
        Clear.Set(L"bExited", true);
        Clear.Call(this);
    }
#endif
}

bool AFortCreativeMoveTool::AddContentToMoveTool(AFortPlayerControllerAthena* FortPC, const FCreativeUserContent& Content, const FCreativeMoveToolView* RequestView)
{
    // What the phone holds goes first: the client let go of it on its side (11.10 0x1DDDFF0). Cancelled, as HandleExitReleased
    // (0x1DD10E0) and putting the phone away (0x1DC6FD0) do, so the behaviour's ExitCreativeInteraction destroys a copy that
    // wasn't placed and brings a cut prop back (0x1DC8980, 0x1DC88D0). Without bExited its EndCreativeInteraction leaves the
    // copy standing where it was held (#915).
    CancelMovement();
    APawn* const Pawn = FortPC->GetPawn();
    AFortVolumeManager* const VolumeManager = AFortVolumeManager::Get(this);
    const FCreativeMoveToolView PlayerView = RequestView ? *RequestView : ServerView(FortPC);
    const FVector Origin = PlayerView.Pawn;
    AFortVolume* const Volume = Pawn && VolumeManager ? VolumeManager->GetVolumeForLocation(Origin) : nullptr;
    if (!Volume || Content.Actors.Num() <= 0)
    {
        UE_LOG(LogFortCreativeMoveTool, Log, TEXT("Creative phone: %s can't take %d actor(s) at (%.0f, %.0f, %.0f): %s"), *NameOf(this), Content.Actors.Num(), Origin.X, Origin.Y, Origin.Z,
            !Pawn ? TEXT("no pawn") : !Volume ? TEXT("the player is in no island's volume") : TEXT("nothing is saved in it"));
        return false;
    }
    FFlashCountedActorInfo& Cut = CutActors;
    Cut.Actors.Empty();
    Cut.FlashCounter = static_cast<int8_t>(Cut.FlashCounter + 1);

    // The content stands where the client's phone will hold it. The client takes its own camera as CameraToWorldAtDragStart
    // when it sends the request (12.21 AddItemToMoveTool 0x24E5660 -> 0x251A3A0, the view from GetPlayerViewPoint) and
    // holds the replicated selection at that camera-relative place (drag tick 0x251CBA0). Its auto tractor beam starts at
    // the pawn's root projected on the camera's view (0x24EC470, ClosestPointOnSegment) and pulls the selection's pivot
    // (its box's bottom centre) in to MovingFreely_MinInitialDistanceToPlayer (200) plus
    // MinDistance_SelectionSetRadiusMultiplier (1.0) times its bounding sphere's radius (half the box's diagonal) past that
    // start; the cvars are in every Creative build (7.10, 9.00, 11.31, 11.50), the defaults are 11.31's. Best guess at
    // Epic's spawn point for the record (its stripped server half isn't in any build; 12.21's
    // ServerAddItemToMoveTool_Implementation 0x2517420 keeps only the record's load and ClientAddItemToMoveToolComplete):
    // the selection's centre on that view at the beam's hold distance, so the client holds it on its crosshair without a
    // pull. The client's camera is the camera manager's cache its ServerUpdateCamera fills (third person, about 3 m
    // behind the pawn: #1052's log); the move tool's own server camera (0x250D420 on a dedicated server: the pawn's root
    // and GetBaseAimRotation) puts it that camera's offset below and beside the crosshair (#1052, after adae0f59). Without a camera the pawn's root
    // is the view, as that function has it. It keeps the rotation it was saved with, as a copy from the world does
    // (ServerDuplicateStartInteracting gives it the original's transform). With grid snap on the phone never turns it:
    // 11.10's drag (0x1DDF340) takes the rotation of SelectionToWorldAtDragStart and snaps the place alone, so a turn
    // given here stayed off the grid (#915).
    const FRotator View = PlayerView.Rotation;
    const FVector Forward = View.Quaternion().RotateVector(FVector(1.0f, 0.0f, 0.0f));
    const FVector ClientCamera = PlayerView.Camera;
    const FVector Eye = ClientCamera.SizeSquared() > 0.0f ? ClientCamera : Origin;
    const float BeamStart = FMath::Max((Origin - Eye) | Forward, 0.0f);
    const float MinInitialDistance = ConsoleFloat(L"CreativeMoveTool.MovingFreely_MinInitialDistanceToPlayer", 200.0f);
    const float RadiusMultiplier = ConsoleFloat(L"CreativeMoveTool.MovingFreely_MinDistance_SelectionSetRadiusMultiplier", 1.0f);
    const auto HoldCentre = [&](const FBox& Box)
    {
        // The centre on the view at T, so the pivot, Extent.Z below it, is Hold from the eye: T^2 - 2 T h sin + h^2 = Hold^2.
        const FVector Extent = Box.GetExtent();
        const float Hold = BeamStart + MinInitialDistance + Extent.Size() * RadiusMultiplier;
        const float Sin = Forward.Z;
        const float T = Extent.Z * Sin + FMath::Sqrt(FMath::Max(Hold * Hold - Extent.Z * Extent.Z * (1.0f - Sin * Sin), 0.0f));
        const FVector Centre = Eye + Forward * T;
        return VolumeManager->GetVolumeForLocation(Centre) == Volume ? Centre : Origin;
    };
    const FVector Pivot = HoldCentre(Content.Bounds) - Content.Bounds.GetCenter();

    UPlaysetLevelStreamComponent* const LevelStream = UPlaysetLevelStreamComponent::GetForActor(reinterpret_cast<AActor*>(Volume));
    ULevelStreaming* const Streamed = LevelStream ? static_cast<ULevelStreaming*>(static_cast<UObject*>(LevelStream->StreamedLevel)) : nullptr;
    ULevel* const Level = Streamed ? static_cast<ULevel*>(Streamed->LoadedLevel) : nullptr;
    TStructArray<FOriginalAndSpawnedPair>& Placed = NewlyPlacedActors;
    Placed.Empty();
    TArray<AActor*> Copies;
    for (const FCreativeUserContent::FSavedActor& Saved : Content.Actors)
    {
        FTransform Transform = Saved.Transform;
        Transform.Translation = Pivot + Transform.Translation;
        AActor* const Copy = SpawnActorFromTemplate(GetWorld(), *Saved.Template, Transform, Level, FortPC, VolumeManager, true);
        if (!Copy)
        {
            UClass* const CopyClass = Saved.Template->GetActorClass();
            UE_LOG(LogFortCreativeMoveTool, Log, TEXT("Creative phone: %s can't spawn a %s from the quickbar"), *NameOf(this), *(CopyClass ? CopyClass->GetName() : Saved.Template->ActorClassPath.ToString()));
            continue;
        }
        Copies.Add(Copy);
    }
    if (Copies.Num() <= 0)
    {
        return false;
    }
    // A record's actors have no size before they spawn (ReadPlaysetContent gives each half a building cell), so the
    // selection is measured from the copies as CalculateBounds does and moved to its place. Only a selection that moves
    // on the building grid (UMoveBuildingsOnGrid, as SaveActorsToContent asks) is snapped: a device or prop from a
    // prefab snapped too stood up to a cell low and aside (#1052: 370 under the floor, then pulled in to the player).
    FBox CopiesBounds;
    bool bOnGrid = false;
    for (AActor* Copy : Copies)
    {
        const FBox LocalBox = SelectionBoxOf(Copy);
        if (LocalBox.IsValid)
        {
            CopiesBounds += LocalBox.TransformBy(Copy->GetTransform());
        }
        bOnGrid = bOnGrid || IsChildOf(GetInteractionBehaviorForActor(Copy), UMoveBuildingsOnGrid::StaticClass());
    }
    FVector Target = CopiesBounds.IsValid ? Pivot + (HoldCentre(CopiesBounds) - CopiesBounds.GetCenter()) : Pivot;
    if (bOnGrid)
    {
        Target = SnapToBuildingGrid(Target);
    }
    const FVector Offset = Target - Pivot;
    for (AActor* Copy : Copies)
    {
        if (Offset.SizeSquared() > 0.0f)
        {
            FTransform Moved = Copy->GetTransform();
            Moved.Translation = Moved.Translation + Offset;
            ForceMoveActor(this, Copy, Moved);
            VolumeManager->ResaveActor(Copy);
        }
        CallVirtual<void>(Copy, Natives::ABuildingActor_ResolveCollisionTouchesIndex, true);
        // The pair the client reports once the copy has replicated; nothing on the island is its original. Held, not
        // placed, as a copy ServerDuplicateStartInteracting spawns for previewing.
        AddNewlyPlacedActor(Placed, Copy, Copy, true);
    }
    NumberOfReplicatedSelectedActors() = 0;
    bClientNeedsToWaitForReplication() = true;
    bClientNeedsToProcessNewlyPlacedActors = true;
    // The view the client took as its own at the request (it doesn't replicate; the server's drag tick returns at once).
    FTransform Camera;
    Camera.Translation = Eye;
    Camera.Rotation = View.Quaternion();
    CameraToWorldAtDragStart() = Camera;
    StartInteracting(Copies);
    if (!static_cast<UObjectInteractionBehavior*>(ActiveMovementMode))
    {
        // No build has Epic's server half of this (12.41's Finished_DuplicateStartInteractingOnServer 0x25BDF30 keeps the
        // flags and the spawn helper's list, the StartInteracting call after it is compiled out). Best guess at Epic's
        // flow: the record spawner places the actors in front of the player first and StartInteracting (8.51 0x1873610)
        // then just returns when DetermineActorMoveMode finds no behaviour, so they stay where they were spawned, saved on
        // the island (#1152: a propane tank the phone can't hold). Only a building spawned as a preview copy (off the
        // structural grid) goes, as it isn't a placed piece.
        int32_t Kept = 0;
        for (AActor* Copy : Copies)
        {
            ABuildingSMActor* const Building = Cast<ABuildingSMActor>(static_cast<UObject*>(Copy));
            if (Building && Building->bIsForPreviewing)
            {
                Copy->Destroy(true, true);
                continue;
            }
            ++Kept;
        }
        UE_LOG(LogFortCreativeMoveTool, Log, TEXT("Creative phone: %s spawned %d actor(s) from the quickbar, but no interaction behaviour takes them: %d stay where they were spawned; %s"),
            *NameOf(this), Copies.Num(), Kept, *DescribeEditRights(this));
        Placed.Empty();
        bClientNeedsToWaitForReplication() = false;
        return Kept > 0;
    }
    const FVector Stands = static_cast<FTransform&>(SelectionToWorld).Translation;
    const FBox& StandsBox = SelectionSpaceActorsBounds;
    const FVector StandsSize = StandsBox.IsValid ? StandsBox.Max - StandsBox.Min : FVector();
    UE_LOG(LogFortCreativeMoveTool, Log, TEXT("Creative phone: %s at (%.0f, %.0f, %.0f), camera %s(%.0f, %.0f, %.0f), looks pitch %.0f yaw %.0f: %d actor(s) stand at (%.0f, %.0f, %.0f), box %.0f x %.0f x %.0f%s"),
        *NameOf(reinterpret_cast<UObject*>(Pawn)), Origin.X, Origin.Y, Origin.Z, ClientCamera.SizeSquared() > 0.0f ? TEXT("") : TEXT("unknown, the pawn "), Eye.X, Eye.Y, Eye.Z, View.Pitch,
        View.Yaw, Copies.Num(), Stands.X, Stands.Y, Stands.Z, StandsSize.X, StandsSize.Y, StandsSize.Z, CopiesBounds.IsValid ? TEXT("") : TEXT(" (no size: the placeholder's place)"));
    if (UFunction* const Complete = FindStaticFunction_ClientAddItemToMoveToolComplete())
    {
        Reflection::FParams Params(Complete, true);
        if (Params.Set(L"FortPC", FortPC))
        {
            Params.Call(this);
        }
    }
    return true;
}

// A grenade's PlaysetToSpawn is a TSoftObjectPtr<UFortPlaysetItemDefinition> (12.21 +0xA90), loaded as Epic's server would
// (LoadSynchronous); read as a pointer, its weak part (INDEX_NONE while unresolved) crashed the server on 12.10 when the
// phone placed a quick bar slot's device (#1041: reading 0x10000000F).
static UObject* ObjectMember(UObject* Object, const wchar_t* Name)
{
    UProperty* const Member = Object ? Object->GetClass()->FindPropertyByName(FName(Name, FNAME_Find)) : nullptr;
    uint8_t* const Value = Member ? reinterpret_cast<uint8_t*>(Object) + Member->GetOffset_ForInternal() : nullptr;
    if (Cast<UObjectProperty>(Member))
    {
        return *reinterpret_cast<UObject**>(Value);
    }
    return Member && Member->GetClass()->HasAnyCastFlag(CASTCLASS_UAssetObjectProperty) ? reinterpret_cast<TAssetPtr<UObject>*>(Value)->LoadSynchronous() : nullptr;
}

// Whether the prop's name ends in the eight hex digits it has where several props share a class.
static bool IsPlaysetPropVariant(const FString& PropName)
{
    const int32_t Suffix = PropName.Len() - 9;
    bool bHasHash = Suffix > 5 && PropName[Suffix] == L'_';
    for (int32_t Index = Suffix + 1; bHasHash && Index < PropName.Len(); ++Index)
    {
        const wchar_t Digit = FChar::ToLower(PropName[Index]);
        bHasHash = FChar::IsDigit(Digit) || (Digit >= L'a' && Digit <= L'f');
    }
    return bHasHash;
}

// Whether the class is the one the prop was saved from: PPID_<class>, with a variant's digits, and its CP_ copy for some.
// 12.61's records: 17030 of 17090 by the name itself.
static bool IsClassOfPlaysetProp(const FString& ActorClassName, const FString& PropName)
{
    const FString Name = (IsPlaysetPropVariant(PropName) ? PropName.Mid(5, PropName.Len() - 14) : PropName.Mid(5)).ToLower();
    const FString Class = ActorClassName.ToLower();
    return Class == Name + L"_c" || Class == FString(L"cp_") + Name + L"_c";
}

// The end of an actor's tagged properties: the name None (its length, its letters, its number).
static const uint8_t NoMoreProperties[] = { 5, 0, 0, 0, 'N', 'o', 'n', 'e', 0, 0, 0, 0, 0 };

// The digits of a prop's name: its record's class path and data, hashed by Epic's editor as it saved the prop (that code is
// in no client). 12512 of 12.61's 12562 variants without component data have exactly these, and so do the actors in
// 13.00's own levels. The second hash is the record's DataHash (CreateTemplate, 13.20 0x254E3E0, by MemCrc32 0x31C8870).
static uint32_t PlaysetPropDigits(const FString& ClassPath, const TArray<uint8_t>& ActorData)
{
    return HashCombine(FCrc::StrCrc32(*ClassPath), FCrc::MemCrc32(ActorData.GetData(), ActorData.Num()));
}

// Whether the prop was saved from an actor like the template's: a variant by its digits, and a prop without them has no
// data of its own (all 4438 of 12.61's).
static bool IsPlaysetPropTemplate(const FActorTemplateRecord& Template, const FString& PropName)
{
    if (!IsPlaysetPropVariant(PropName))
    {
        return Template.ActorData.Num() == static_cast<int32_t>(sizeof(NoMoreProperties));
    }
    const uint32_t Digits = static_cast<uint32_t>(std::wcstoul(*PropName.Right(8), nullptr, 16));
    return PlaysetPropDigits(Template.ActorClassPath.ToString(), Template.ActorData) == Digits;
}

static void AddDataBytes(TArray<uint8_t>& ActorData, const void* Bytes, int32_t Num)
{
    for (int32_t Index = 0; Index < Num; ++Index)
    {
        ActorData.Add(static_cast<const uint8_t*>(Bytes)[Index]);
    }
}

// Its length with the ending zero, then one byte a letter.
static void AddDataString(TArray<uint8_t>& ActorData, const FString& Text)
{
    const int32_t Size = Text.Len() + 1;
    AddDataBytes(ActorData, &Size, sizeof(Size));
    for (int32_t Index = 0; Index < Text.Len(); ++Index)
    {
        ActorData.Add(static_cast<uint8_t>(Text[Index]));
    }
    ActorData.Add(0);
}

// The start of a tagged property. A struct's or enum's name and the GUID (a byte that says whether there is one) follow.
static void AddDataTag(TArray<uint8_t>& ActorData, const wchar_t* Name, const wchar_t* Type, int32_t Size, int32_t ArrayIndex)
{
    AddDataString(ActorData, Name);
    AddDataString(ActorData, Type);
    AddDataBytes(ActorData, &Size, sizeof(Size));
    AddDataBytes(ActorData, &ArrayIndex, sizeof(ArrayIndex));
}

// A variant's data as CreateTemplate writes it, from the table; false for a prop that isn't in it.
static bool MakePlaysetPropVariantData(uint32_t Digits, TArray<uint8_t>& ActorData)
{
    const FPlaysetPropVariant* Variant = nullptr;
    for (const FPlaysetPropVariant& Entry : PlaysetPropVariants)
    {
        if (Entry.Digits == Digits)
        {
            Variant = &Entry;
            break;
        }
    }
    if (!Variant)
    {
        return false;
    }
    for (int32_t Slot = 0; Slot < 4; ++Slot)
    {
        if (Variant->Textures[Slot] < 0)
        {
            continue;
        }
        const FString Texture = PlaysetPropTextures[Variant->Textures[Slot]];
        // The data names it only, so it has to be in memory as the build reads the data.
        if (Texture != L"None" && !LoadObject<UObject>(nullptr, *Texture))
        {
            return false;
        }
        AddDataTag(ActorData, L"TextureData", L"ObjectProperty", Texture.Len() + 5, Slot);
        ActorData.Add(0);
        AddDataString(ActorData, Texture);
    }
    if (Variant->ResourceType)
    {
        const FString ResourceType = FString(L"EFortResourceType::") + Variant->ResourceType;
        AddDataTag(ActorData, L"ResourceType", L"ByteProperty", ResourceType.Len() + 5, 0);
        AddDataString(ActorData, L"EFortResourceType");
        ActorData.Add(0);
        AddDataString(ActorData, ResourceType);
    }
    if (Variant->bMirrored)
    {
        const uint8_t Yes[] = { 1, 0 };
        AddDataTag(ActorData, L"bMirrored", L"BoolProperty", 0, 0);
        AddDataBytes(ActorData, Yes, sizeof(Yes));
    }
    AddDataBytes(ActorData, NoMoreProperties, sizeof(NoMoreProperties));
    return true;
}

// The GUID of the Creative music blocks' note variable (Index, int), from 12.61's prop records: the editor wrote it into the
// data the names were hashed from, and 13.x's cooked files leave it out, so no actor in a level fits a note's name. The
// digits confirm each note found with it (404 props).
static const FGuid MusicBlockIndexGuid = { 0x3EF417B2, 0x414F05D1, 0x7530209A, 0xCD98F453 };

// Gives the template the note its prop's digits stand for; false where none fits, as for every other prop.
static bool FindMusicBlockNote(FActorTemplateRecord& Template, const FString& PropName)
{
    // Two octaves: 13.00's music block gallery.
    for (int32_t Note = 0; Note < 24; ++Note)
    {
        Template.ActorData.Empty();
        AddDataTag(Template.ActorData, L"Index", L"IntProperty", sizeof(Note), 0);
        Template.ActorData.Add(1);
        AddDataBytes(Template.ActorData, &MusicBlockIndexGuid, sizeof(MusicBlockIndexGuid));
        AddDataBytes(Template.ActorData, &Note, sizeof(Note));
        AddDataBytes(Template.ActorData, NoMoreProperties, sizeof(NoMoreProperties));
        if (IsPlaysetPropTemplate(Template, PropName))
        {
            return true;
        }
    }
    return false;
}

// The record of a prop no level has (13.30's Primitive Shapes gallery: 178 classes, its level isn't in the paks). The class
// is one the prop's playsets count in ActorClassCount. A prop without digits has nothing else in its record (110 of
// 12.61's list components, all without data too); a variant's data is in the table, or a note's, and is only used where it
// gives the prop's own digits. Null where neither fits. With bPlain it is the class as it comes, whatever the digits say.
static TSharedPtr<const FActorTemplateRecord> MakePlaysetPropTemplate(UFortPlaysetPropItemDefinition* Prop, bool bPlain)
{
    const FString PropName = Prop->GetName();
    if (!UFortPlaysetItemDefinition::HasActorClassCount())
    {
        return nullptr;
    }
    TSharedPtr<FActorTemplateRecord> Template = MakeShared<FActorTemplateRecord>();
    bool bMayBeNote = false;
    if (bPlain || !IsPlaysetPropVariant(PropName))
    {
        AddDataBytes(Template->ActorData, NoMoreProperties, sizeof(NoMoreProperties));
    }
    else if (!MakePlaysetPropVariantData(static_cast<uint32_t>(std::wcstoul(*PropName.Right(8), nullptr, 16)), Template->ActorData))
    {
        bMayBeNote = true;
    }
    bool bIsCopy = false;
    const FScriptMapLayout Layout = FScriptMap::GetScriptLayout(sizeof(FSoftObjectPtr), alignof(FSoftObjectPtr), sizeof(int32_t), alignof(int32_t));
    const TArray<TAssetPtr<UObject>>& Playsets = Prop->AssociatedPlaysets;
    for (int32_t PlaysetIndex = 0; PlaysetIndex < Playsets.Num(); ++PlaysetIndex)
    {
        UObject* const Owner = SoftElementAt(Playsets, PlaysetIndex).LoadSynchronous();
        if (!Owner || !Owner->IsA(UFortPlaysetItemDefinition::StaticClass()))
        {
            continue;
        }
        const FScriptMap& Counts = static_cast<UFortPlaysetItemDefinition*>(Owner)->ActorClassCount;
        for (int32_t Index = 0; Index < Counts.GetMaxIndex(); ++Index)
        {
            if (!Counts.IsValidIndex(Index))
            {
                continue;
            }
            const FName Path = reinterpret_cast<const FSoftObjectPtr*>(Counts.GetData(Index, Layout))->ObjectID.AssetPathName;
            const FString PathString = Path.ToString();
            const FString ClassName = PathString.Mid(PathString.Find(L".", ESearchCase::CaseSensitive, ESearchDir::FromEnd) + 1);
            if (!IsClassOfPlaysetProp(ClassName, PropName))
            {
                continue;
            }
            // The class of the prop's own name before its CP_ copy.
            const bool bCopy = ClassName.Left(3).ToLower() == L"cp_" && PropName.Mid(5, 3).ToLower() != L"cp_";
            if (Template->ActorClassPath.IsNone() || (bIsCopy && !bCopy))
            {
                const FName Previous = Template->ActorClassPath;
                Template->ActorClassPath = Path;
                if (bPlain)
                {
                    bIsCopy = bCopy;
                }
                else if (bMayBeNote ? FindMusicBlockNote(*Template, PropName) : IsPlaysetPropTemplate(*Template, PropName))
                {
                    // The digits fit one class only.
                    bIsCopy = bCopy && !IsPlaysetPropVariant(PropName);
                }
                else
                {
                    Template->ActorClassPath = Previous;
                }
            }
        }
    }
    const UClass* const ActorClass = Template->ActorClassPath.IsNone() ? nullptr : Template->GetActorClass();
    // The phone moves building actors only.
    if (!ActorClass || !ActorClass->IsChildOf(ABuildingActor::StaticClass()))
    {
        return nullptr;
    }
    return Template;
}

// The own record of the menu's playset or prop as content; null without one.
static TSharedPtr<FCreativeUserContent> ReadPlaysetContent(AFortCreativeMoveTool* MoveTool, UObject* Item)
{
    // 11.00 to 11.11 send the playset itself. 11.20 (CL-10297577) sends the menu's UFortItemDefinition: a prefab's grenade
    // (PlaysetToSpawn) or a prop (UFortPlaysetPropItemDefinition, its one actor in ActorSaveRecord).
    UObject* const PlaysetObject = !Item || Item->IsA(UFortPlaysetItemDefinition::StaticClass()) ? Item : ObjectMember(Item, L"PlaysetToSpawn");
    UFortPlaysetItemDefinition* const Playset = PlaysetObject && PlaysetObject->IsA(UFortPlaysetItemDefinition::StaticClass()) ? static_cast<UFortPlaysetItemDefinition*>(PlaysetObject) : nullptr;
    // The records to read, each with its place in the content. A prop playset (bUsePlaysetProps, e.g. 12.10's
    // PID_019_PG_Props_S_Loot) has no LevelSaveRecord of its own: its PlaysetPropLevelSaveRecordCollection
    // (ULevelSaveRecordCollection) lists FLevelSaveRecordCollectionItems, each a prop's record (a soft path to the
    // PPID's PlaysetPropActorSaveRecord) and its Transform in the playset. Epic merges them with
    // ULevelSaveRecordCollection::CreateLevelSaveRecord (21.40 PDB; its signature isn't exported), best guess: each
    // prop record's actors at the item's transform, as read here.
    if (Playset)
    {
        Playset->RebuildLevelSaveRecord();
    }
    TArray<TPair<const ULevelSaveRecord*, FTransform>> Records;
    // 13.00 to 13.30 have no prop records either (ActorSaveRecord is null): the prop is taken from the rebuilt record of a
    // playset it is part of, the actor its name's digits fit. Where none does, its record is made (MakePlaysetPropTemplate),
    // and only then it is the first actor of the class.
    FString PropName;
    if (Item && !Playset && UFortPlaysetPropItemDefinition::HasAssociatedPlaysets() && Item->IsA(UFortPlaysetPropItemDefinition::StaticClass()) && !ObjectMember(Item, L"ActorSaveRecord"))
    {
        PropName = Item->GetName();
        const TArray<TAssetPtr<UObject>>& Playsets = static_cast<UFortPlaysetPropItemDefinition*>(Item)->AssociatedPlaysets;
        for (int32_t Index = 0; Index < Playsets.Num(); ++Index)
        {
            UObject* const Owner = SoftElementAt(Playsets, Index).LoadSynchronous();
            UFortPlaysetItemDefinition* const OwnerPlayset = Owner && Owner->IsA(UFortPlaysetItemDefinition::StaticClass()) ? static_cast<UFortPlaysetItemDefinition*>(Owner) : nullptr;
            if (OwnerPlayset)
            {
                OwnerPlayset->RebuildLevelSaveRecord();
                if (const ULevelSaveRecord* const OwnerRecord = OwnerPlayset->GetLevelSaveRecord())
                {
                    Records.Add(TPair<const ULevelSaveRecord*, FTransform>{ OwnerRecord, FTransform() });
                }
            }
        }
    }
    else if (const ULevelSaveRecord* const Own = Playset ? Playset->GetLevelSaveRecord() : static_cast<ULevelSaveRecord*>(ObjectMember(Item, L"ActorSaveRecord")))
    {
        Records.Add(TPair<const ULevelSaveRecord*, FTransform>{ Own, FTransform() });
    }
    else if (UObject* const Collection = Playset ? ObjectMember(Playset, L"PlaysetPropLevelSaveRecordCollection") : nullptr)
    {
        UArrayProperty* const ItemsMember = Cast<UArrayProperty>(Collection->GetClass()->FindPropertyByName(FName(L"Items", FNAME_Find)));
        UStructProperty* const ItemMember = ItemsMember ? Cast<UStructProperty>(ItemsMember->Inner) : nullptr;
        const UScriptStruct* const ItemStruct = ItemMember ? static_cast<const UScriptStruct*>(ItemMember->Struct) : nullptr;
        UProperty* const RecordMember = ItemStruct ? ItemStruct->FindPropertyByName(FName(L"LevelSaveRecord", FNAME_Find)) : nullptr;
        UProperty* const TransformMember = ItemStruct ? ItemStruct->FindPropertyByName(FName(L"Transform", FNAME_Find)) : nullptr;
        if (RecordMember && RecordMember->GetClass()->HasAnyCastFlag(CASTCLASS_UAssetObjectProperty) && TransformMember && TransformMember->ElementSize == sizeof(FTransform))
        {
            const FScriptArray& Items = *reinterpret_cast<const FScriptArray*>(reinterpret_cast<const uint8_t*>(Collection) + ItemsMember->GetOffset_ForInternal());
            const int32_t ItemSize = ItemMember->ElementSize;
            for (int32_t Index = 0; Index < Items.Num(); ++Index)
            {
                const uint8_t* const ItemData = static_cast<const uint8_t*>(Items.GetData()) + static_cast<size_t>(Index) * ItemSize;
                UObject* const PropRecord = reinterpret_cast<const TAssetPtr<UObject>*>(ItemData + RecordMember->GetOffset_ForInternal())->LoadSynchronous();
                if (PropRecord && PropRecord->IsA(ULevelSaveRecord::StaticClass()))
                {
                    Records.Add(TPair<const ULevelSaveRecord*, FTransform>{ static_cast<const ULevelSaveRecord*>(PropRecord),
                        *reinterpret_cast<const FTransform*>(ItemData + TransformMember->GetOffset_ForInternal()) });
                }
            }
        }
    }
    const UScriptStruct* const InstanceStruct = FindObject<UScriptStruct>(nullptr, L"/Script/FortniteGame.ActorInstanceRecord");
    const UScriptStruct* const TemplateStruct = FindObject<UScriptStruct>(nullptr, L"/Script/FortniteGame.ActorTemplateRecord");
    const int32_t InstanceSize = InstanceStruct ? InstanceStruct->GetStructureSize() : 0;
    if ((Records.Num() <= 0 && PropName.IsEmpty()) || !ULevelSaveRecord::HasActorInstanceRecords() || (InstanceSize != sizeof(FActorInstanceRecord) && InstanceSize != sizeof(FActorInstanceRecordGuid))
        || !TemplateStruct || TemplateStruct->GetStructureSize() != sizeof(FActorTemplateRecord))
    {
        return nullptr;
    }
    TSharedPtr<FCreativeUserContent> Content = MakeShared<FCreativeUserContent>();
    int32_t NumLeftOut = 0;
    int32_t NumInstances = 0;
    const FActorTemplateRecord* PropTemplate = nullptr;
    const FActorTemplateRecord* FirstOfClass = nullptr;
    for (const TPair<const ULevelSaveRecord*, FTransform>& Entry : Records)
    {
        const ULevelSaveRecord* const Record = Entry.Key;
        const TMap<int32_t, FActorTemplateRecord>& Templates = reinterpret_cast<const TMap<int32_t, FActorTemplateRecord>&>(Record->TemplateRecords);
        const auto AddInstance = [&](int32_t TemplateRecordID, const FTransform& RecordTransform)
        {
            ++NumInstances;
            const FActorTemplateRecord* const Template = Templates.Find(TemplateRecordID);
            if (PropName.Len() > 0)
            {
                if (!PropTemplate && Template && Template->GetActorClass() && Template->GetActorClass()->IsChildOf(ABuildingActor::StaticClass())
                    && IsClassOfPlaysetProp(Template->GetActorClass()->GetName(), PropName))
                {
                    FirstOfClass = FirstOfClass ? FirstOfClass : Template;
                    PropTemplate = IsPlaysetPropTemplate(*Template, PropName) ? Template : nullptr;
                }
                return;
            }
            // The phone moves building actors only.
            if (!Template || !Template->GetActorClass() || !Template->GetActorClass()->IsChildOf(ABuildingActor::StaticClass()))
            {
                ++NumLeftOut;
                return;
            }
            const FTransform RelativeTransform = RecordTransform * Entry.Value;
            Content->Actors.Add(FCreativeUserContent::FSavedActor{ TSharedPtr<const FActorTemplateRecord>(TSharedPtr<const FActorTemplateRecord>(), Template), RelativeTransform });
            // Half a building cell each way: the actors' own boxes aren't known before they spawn.
            const FVector Location = RelativeTransform.Translation;
            Content->Bounds += FBox(Location - FVector(256.0f, 256.0f, 0.0f), Location + FVector(256.0f, 256.0f, 384.0f));
        };
        if (InstanceSize == sizeof(FActorInstanceRecordGuid))
        {
            for (const TPair<FGuid, FActorInstanceRecordGuid>& Pair : reinterpret_cast<const TMap<FGuid, FActorInstanceRecordGuid>&>(Record->ActorInstanceRecords))
            {
                AddInstance(Pair.Value.TemplateRecordID, Pair.Value.RelativeTransform);
            }
        }
        else
        {
            for (const TPair<FName, FActorInstanceRecord>& Pair : reinterpret_cast<const TMap<FName, FActorInstanceRecord>&>(Record->ActorInstanceRecords))
            {
                AddInstance(Pair.Value.TemplateRecordID, Pair.Value.RelativeTransform);
            }
        }
    }
    if (PropName.Len() > 0)
    {
        static int32_t NumFound = 0;
        static int32_t NumMade = 0;
        static int32_t NumFirst = 0;
        static int32_t NumRefused = 0;
        const TSharedPtr<const FActorTemplateRecord> Made = PropTemplate ? nullptr : MakePlaysetPropTemplate(static_cast<UFortPlaysetPropItemDefinition*>(Item), false);
        // 16.00's paks (CL-15685441) have no gallery's level to take another actor of the class from.
        const TSharedPtr<const FActorTemplateRecord> Plain = PropTemplate || Made || FirstOfClass ? nullptr : MakePlaysetPropTemplate(static_cast<UFortPlaysetPropItemDefinition*>(Item), true);
        const TSharedPtr<const FActorTemplateRecord> Template = Made ? Made : Plain ? Plain
            : TSharedPtr<const FActorTemplateRecord>(TSharedPtr<const FActorTemplateRecord>(), PropTemplate ? PropTemplate : FirstOfClass);
        ++(PropTemplate ? NumFound : Made ? NumMade : FirstOfClass || Plain ? NumFirst : NumRefused);
        if (Template.Get())
        {
            // A prop's own record has it at the origin, unturned (all of 12.61's).
            Content->Actors.Add(FCreativeUserContent::FSavedActor{ Template, FTransform() });
            Content->Bounds += FBox(FVector(-256.0f, -256.0f, 0.0f), FVector(256.0f, 256.0f, 384.0f));
        }
        UE_LOG(LogFortCreativeMoveTool, Log, TEXT("Creative phone: the prop %s is %s (so far %d right, %d made, %d first of their class, %d refused)"), *PropName,
            PropTemplate ? TEXT("the one in its playset's level") : Made ? TEXT("made from its class and name, no level has it") : FirstOfClass ? TEXT("the first of its class, none fits its name") : Plain ? TEXT("its class without the variant's own data, which nothing here has") : TEXT("in no level and not known"),
            NumFound, NumMade, NumFirst, NumRefused);
    }
    // A playset's level is made on the building grid, from its origin.
    Content->bRequiresGridPlacement = Playset != nullptr;
    if (NumLeftOut > 0)
    {
        UE_LOG(LogFortCreativeMoveTool, Log, TEXT("Creative phone: %s goes without %d of %s's %d actors, no building actors"), *NameOf(MoveTool), NumLeftOut, *NameOf(Item), NumInstances);
    }
    return Content->Actors.Num() > 0 ? Content : nullptr;
}

void AFortCreativeMoveTool::OnPlaysetSelected(UFortPlaysetItemDefinition* SelectedPlayset)
{
    Reflection::FParams Params(FindStaticFunction_OnPlaysetSelected(), true);
    if (Params.Has(L"SelectedPlayset") && Params.Set(L"SelectedPlayset", SelectedPlayset))
    {
        Params.Call(this);
    }
}

namespace
{
    // A menu request whose levels and class still load in the background, and what its player had as they asked.
    struct FMenuItemRequest
    {
        int32_t Id = 0;
        FWeakObjectPtr Tool;
        FWeakObjectPtr Player;
        FWeakObjectPtr Item;
        bool bUseVolume = false;
        int32_t NumWaiting = 0;
        double Asked = 0.0;
        // The client holds the selection by its camera at the request (AddContentToMoveTool).
        FCreativeMoveToolView View;
        FWeakObjectPtr Volume;
        bool bToolInHand = false;
        FWeakObjectPtr MovementMode;
        TArray<FWeakObjectPtr> Selected;
    };
}

// One for each phone at most: the menu's newest request is the one its player wants.
static TArray<FMenuItemRequest> MenuItemRequests;
// The request being carried out now that everything it waited for is there.
static const FMenuItemRequest* AnsweredMenuItem = nullptr;

static UObject* VolumeAt(const AFortCreativeMoveTool* MoveTool, const FVector& Location)
{
    AFortVolumeManager* const VolumeManager = AFortVolumeManager::Get(MoveTool);
    return VolumeManager ? reinterpret_cast<UObject*>(VolumeManager->GetVolumeForLocation(Location)) : nullptr;
}

static bool IsInHand(const AFortCreativeMoveTool* MoveTool, AFortPlayerControllerAthena* FortPC)
{
    AFortPawn* const Pawn = AFortPawn::HasCurrentWeapon() ? Cast<AFortPawn>(reinterpret_cast<UObject*>(FortPC->GetPawn())) : nullptr;
    return Pawn && reinterpret_cast<const void*>(static_cast<AFortWeapon*>(Pawn->CurrentWeapon)) == MoveTool;
}

// Why a request that waited isn't carried out any more; null while it is. What the phone let go of since doesn't matter:
// the client lets go as it asks.
static const wchar_t* WhyMovedOn(AFortCreativeMoveTool* MoveTool, AFortPlayerControllerAthena* FortPC, const FMenuItemRequest& Request)
{
    if (Request.bToolInHand && !IsInHand(MoveTool, FortPC))
    {
        return L"the phone was put away meanwhile";
    }
    if (VolumeAt(MoveTool, FortPC->GetPawn()->GetTransform().Translation) != Request.Volume.Get())
    {
        return L"the player went to another island meanwhile";
    }
    UObject* const MovementMode = reinterpret_cast<UObject*>(static_cast<UObjectInteractionBehavior*>(MoveTool->ActiveMovementMode));
    bool bHoldsAnother = MovementMode && MovementMode != Request.MovementMode.Get();
    const TStructArray<FCreativeSelectedActorInfo>& Selected = MoveTool->SelectedActors;
    for (int32_t Index = 0; Index < Selected.Num() && !bHoldsAnother; ++Index)
    {
        UObject* const Actor = reinterpret_cast<UObject*>(static_cast<AActor*>(Selected[Index].Actor));
        bHoldsAnother = Actor && !Request.Selected.ContainsByPredicate([Actor](const FWeakObjectPtr& Held) { return Held.Get() == Actor; });
    }
    return bHoldsAnother ? L"the phone took something else meanwhile" : nullptr;
}

// False once a newer request replaced this one, or it will be refused.
static bool IsMenuItemWanted(int32_t Id)
{
    const FMenuItemRequest* const Request = MenuItemRequests.FindByPredicate([Id](const FMenuItemRequest& Entry) { return Entry.Id == Id; });
    AFortCreativeMoveTool* const Tool = Request ? reinterpret_cast<AFortCreativeMoveTool*>(Request->Tool.Get()) : nullptr;
    AFortPlayerControllerAthena* const FortPC = Request ? reinterpret_cast<AFortPlayerControllerAthena*>(Request->Player.Get()) : nullptr;
    return Tool && FortPC && FortPC->GetPawn() && !WhyMovedOn(Tool, FortPC, *Request);
}

static void MenuItemPartReady(int32_t Id)
{
    const int32_t Index = MenuItemRequests.IndexOfByPredicate([Id](const FMenuItemRequest& Request) { return Request.Id == Id; });
    if (Index < 0 || --MenuItemRequests[Index].NumWaiting > 0)
    {
        return;
    }
    const FMenuItemRequest Request = MoveTemp(MenuItemRequests[Index]);
    MenuItemRequests.RemoveAt(Index);
    AFortCreativeMoveTool* const Tool = reinterpret_cast<AFortCreativeMoveTool*>(Request.Tool.Get());
    if (!Tool)
    {
        return;
    }
    const FMenuItemRequest* const Previous = AnsweredMenuItem;
    AnsweredMenuItem = &Request;
    Tool->ServerAddItemToMoveTool_Implementation(reinterpret_cast<AFortPlayerControllerAthena*>(Request.Player.Get()), Request.Item.Get(), Request.bUseVolume);
    AnsweredMenuItem = Previous;
}

// True while the menu's prefab, or a playset the prop is part of, has no record yet: the levels load in the background, and the
// request goes on once they are in. The menu waits for ClientAddItemToMoveToolComplete meanwhile. What ReadPlaysetContent still
// misses then, it loads at once.
static bool WaitForPlaysetRecord(AFortCreativeMoveTool* MoveTool, AFortPlayerControllerAthena* FortPC, UObject* Item, bool bUseVolume)
{
    UObject* const PlaysetObject = Item->IsA(UFortPlaysetItemDefinition::StaticClass()) ? Item : ObjectMember(Item, L"PlaysetToSpawn");
    TArray<UFortPlaysetItemDefinition*> Playsets;
    // A prop no level has is made from its class (MakePlaysetPropTemplate).
    TArray<FString> Classes;
    if (PlaysetObject && PlaysetObject->IsA(UFortPlaysetItemDefinition::StaticClass()))
    {
        Playsets.Add(static_cast<UFortPlaysetItemDefinition*>(PlaysetObject));
    }
    else if (!PlaysetObject && UFortPlaysetItemDefinition::HasActorClassCount() && UFortPlaysetPropItemDefinition::HasAssociatedPlaysets()
        && Item->IsA(UFortPlaysetPropItemDefinition::StaticClass()) && !ObjectMember(Item, L"ActorSaveRecord"))
    {
        const FString PropName = Item->GetName();
        const FScriptMapLayout Layout = FScriptMap::GetScriptLayout(sizeof(FSoftObjectPtr), alignof(FSoftObjectPtr), sizeof(int32_t), alignof(int32_t));
        const TArray<TAssetPtr<UObject>>& Owners = static_cast<UFortPlaysetPropItemDefinition*>(Item)->AssociatedPlaysets;
        for (int32_t OwnerIndex = 0; OwnerIndex < Owners.Num(); ++OwnerIndex)
        {
            UObject* const Owner = SoftElementAt(Owners, OwnerIndex).LoadSynchronous();
            if (!Owner || !Owner->IsA(UFortPlaysetItemDefinition::StaticClass()))
            {
                continue;
            }
            Playsets.Add(static_cast<UFortPlaysetItemDefinition*>(Owner));
            const FScriptMap& Counts = static_cast<UFortPlaysetItemDefinition*>(Owner)->ActorClassCount;
            for (int32_t Index = 0; Index < Counts.GetMaxIndex(); ++Index)
            {
                if (!Counts.IsValidIndex(Index))
                {
                    continue;
                }
                const FString Path = reinterpret_cast<const FSoftObjectPtr*>(Counts.GetData(Index, Layout))->ObjectID.AssetPathName.ToString();
                if (IsClassOfPlaysetProp(Path.Mid(Path.Find(L".", ESearchCase::CaseSensitive, ESearchDir::FromEnd) + 1), PropName) && !Classes.Contains(Path)
                    && !FindObject<UClass>(nullptr, *Path))
                {
                    Classes.Add(Path);
                }
            }
        }
    }
    if (Playsets.Num() <= 0)
    {
        return false;
    }

    static int32_t LastId = 0;
    const int32_t Id = ++LastId;
    const auto PartReady = [Id]() { MenuItemPartReady(Id); };
    int32_t NumWaiting = 0;
    for (UFortPlaysetItemDefinition* const Playset : Playsets)
    {
        NumWaiting += Playset->RebuildLevelSaveRecordAsync(reinterpret_cast<UObject*>(FortPC), PartReady, [Id]() { return IsMenuItemWanted(Id); });
    }
    for (const FString& Class : Classes)
    {
        NumWaiting += UFortPlaysetItemDefinition::LoadAssetAsync(reinterpret_cast<UObject*>(FortPC), Class, PartReady);
    }
    if (NumWaiting <= 0)
    {
        return false;
    }
    // The answers come with the world's latent actions, never from the calls above.
    FMenuItemRequest Request;
    Request.Id = Id;
    Request.Tool = FWeakObjectPtr(reinterpret_cast<UObject*>(MoveTool));
    Request.Player = FWeakObjectPtr(reinterpret_cast<UObject*>(FortPC));
    Request.Item = FWeakObjectPtr(Item);
    Request.bUseVolume = bUseVolume;
    Request.NumWaiting = NumWaiting;
    Request.Asked = FPlatformTime::Seconds();
    Request.View = ServerView(FortPC);
    Request.Volume = FWeakObjectPtr(VolumeAt(MoveTool, Request.View.Pawn));
    Request.bToolInHand = IsInHand(MoveTool, FortPC);
    Request.MovementMode = FWeakObjectPtr(reinterpret_cast<UObject*>(static_cast<UObjectInteractionBehavior*>(MoveTool->ActiveMovementMode)));
    const TStructArray<FCreativeSelectedActorInfo>& Selected = MoveTool->SelectedActors;
    for (int32_t Index = 0; Index < Selected.Num(); ++Index)
    {
        Request.Selected.Add(FWeakObjectPtr(reinterpret_cast<UObject*>(static_cast<AActor*>(Selected[Index].Actor))));
    }
    MenuItemRequests.Add(MoveTemp(Request));
    return true;
}

void AFortCreativeMoveTool::ServerAddItemToMoveTool_Implementation(AFortPlayerControllerAthena* FortPC, UObject* PlaysetToSpawn, bool bUseVolume)
{
    const FMenuItemRequest* const Waited = AnsweredMenuItem;
    const double Started = FPlatformTime::Seconds();
    if (!Waited)
    {
        MenuItemRequests.RemoveAll([this](const FMenuItemRequest& Request) { return !Request.Tool.Get() || Request.Tool.Get() == reinterpret_cast<UObject*>(this); });
    }
    const wchar_t* Refusal = nullptr;
    if (!FortPC || !FortPC->GetPawn() || !PlaysetToSpawn)
    {
        Refusal = L"no player or no prefab";
    }
    else if (!FortPC->IsCreativeModeEnabledOnServer())
    {
        Refusal = L"no edit rights here";
    }
    else if (Waited)
    {
        Refusal = WhyMovedOn(this, FortPC, *Waited);
    }
    else if (WaitForPlaysetRecord(this, FortPC, PlaysetToSpawn, bUseVolume))
    {
        return;
    }
    if (!Refusal && bUseVolume)
    {
        // 12.50's own body (slot 0x179, 0x...255CDD10) keeps Epic's frame: the mode is cleared, and with bUseVolume a
        // UFortPlaysetGrenadeItemDefinition's GetPlaysetToSpawn (0x...24F854A0) is read and dropped, the stripped call
        // that took it; then ClientAddItemToMoveToolComplete. Best guess at that call: OnPlaysetSelected, the intact
        // UFunction that makes the playset preview (UPlaysetPreview: the prefab's box, S_Deaddrop_VoidArea1024 in the
        // tower grenade's holo) the movement mode. The client's Paste then asks SpawnPlaysetVolumeOnServer (intact,
        // slot 0x15F), whose Blueprint SpawnPlaysetVolume spawns the prefab's volume (AFortVolumeManager::SpawnVolume).
        static UClass* const GrenadeClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortPlaysetGrenadeItemDefinition");
        UObject* const PlaysetObject = GrenadeClass && PlaysetToSpawn->IsA(GrenadeClass) ? ObjectMember(PlaysetToSpawn, L"PlaysetToSpawn") : nullptr;
        UFortPlaysetItemDefinition* const Playset = PlaysetObject && PlaysetObject->IsA(UFortPlaysetItemDefinition::StaticClass()) ? static_cast<UFortPlaysetItemDefinition*>(PlaysetObject) : nullptr;
        UObjectInteractionBehavior* const Preview = Member_PlaysetPreviewInteractionBehavior.IsAvailable() ? static_cast<UObjectInteractionBehavior*>(PlaysetPreviewInteractionBehavior) : nullptr;
        if (Playset)
        {
            // Its volume asks for the record as it spawns.
            Playset->RebuildLevelSaveRecord();
        }
        if (Playset && Preview && FindStaticFunction_OnPlaysetSelected())
        {
            CancelMovement();
            OnPlaysetSelected(Playset);
        }
        if (Playset && Preview && static_cast<UObjectInteractionBehavior*>(ActiveMovementMode) == Preview)
        {
            UE_LOG(LogFortCreativeMoveTool, Log, TEXT("Creative phone: %s takes the prefab %s from the menu as its volume's preview (%s)"), *GetNameSafe(reinterpret_cast<UObject*>(FortPC)),
                *NameOf(PlaysetToSpawn), *NameOf(Playset));
            Reflection::FParams Params(FindStaticFunction_ClientAddItemToMoveToolComplete(), true);
            if (Params.Set(L"FortPC", FortPC))
            {
                Params.Call(this);
            }
            return;
        }
        // Without the preview (no grenade, no PlaysetPreview behaviour) the record's actors are held as below.
    }
    if (!Refusal)
    {
        const TSharedPtr<FCreativeUserContent> Content = ReadPlaysetContent(this, PlaysetToSpawn);
        Refusal = !Content ? L"its record has nothing to spawn" : !AddContentToMoveTool(FortPC, *Content, Waited ? &Waited->View : nullptr) ? L"the phone didn't take it" : nullptr;
    }
    const TStructArray<FCreativeSelectedActorInfo>& Held = SelectedActors;
    UE_LOG(LogFortCreativeMoveTool, Log, TEXT("Creative phone: %s takes the prefab %s from the menu: %s (%.1f ms, asked %.0f ms ago)"), *GetNameSafe(reinterpret_cast<UObject*>(FortPC)), *NameOf(PlaysetToSpawn),
        *(Refusal ? FString(L"refused, ") + Refusal : FString::Printf(L"%d actor(s) selected", Held.Num())), (FPlatformTime::Seconds() - Started) * 1000.0,
        (FPlatformTime::Seconds() - (Waited ? Waited->Asked : Started)) * 1000.0);
    // The build's own body always ends with it, and the menu waits for it.
    if (Refusal)
    {
        Reflection::FParams Params(FindStaticFunction_ClientAddItemToMoveToolComplete(), true);
        if (Params.Set(L"FortPC", FortPC))
        {
            Params.Call(this);
        }
    }
}

static void ServerAddItemToMoveTool_ImplementationHK(AFortCreativeMoveTool* This, AFortPlayerControllerAthena* FortPC, UObject* PlaysetToSpawn, bool bUseVolume)
{
    // The UFunction's third parameter where it has one (12.50); before, the register holds nothing of it.
    static const bool bTakesUseVolume = This->FindFunction(FName(L"ServerAddItemToMoveTool", FNAME_Find))->FindPropertyByName(FName(L"bUseVolume", FNAME_Find)) != nullptr;
    This->ServerAddItemToMoveTool_Implementation(FortPC, PlaysetToSpawn, bTakesUseVolume && bUseVolume);
}

void AFortCreativeMoveTool::ServerSpawnActorWithTransform_Implementation(AActor* ActorToSpawn, const FTransform& TargetTransform, bool bAllowOverlap, bool bAllowGravity,
    bool bIgnoreStructuralIssues, bool bForPreviewing)
{
    // 8.51 0x186EBF0. The refusal is Core's: the interaction behaviours ask for the edit permission and the player's own
    // island before an actor is taken (DescribeEditRights), but this request reaches the spawn without them.
    AFortPlayerControllerAthena* const FortPC = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(GetOwningFortPlayerController()));
    AFortVolumeManager* const VolumeManager = AFortVolumeManager::Get(this);
    AFortVolume* const TargetVolume = VolumeManager ? VolumeManager->GetVolumeForLocation(TargetTransform.Translation) : nullptr;
    APlayerState* const PlayerState = FortPC && AFortVolumeManager::FindStaticFunction_GetVolumeForPlayerState() ? static_cast<APlayerState*>(FortPC->PlayerState) : nullptr;
    const bool bOtherIsland = TargetVolume && PlayerState && VolumeManager->GetVolumeForPlayerState(PlayerState) != TargetVolume;
    if (FortPC && (bOtherIsland || !FortPC->CanPlayerCreateInCurrentVolume()))
    {
        UE_LOG(LogFortCreativeMoveTool, Log, TEXT("Creative phone: %s doesn't place %s: %s"), *NameOf(this), *NameOf(ActorToSpawn), bOtherIsland ? L"it is on another island" : *DescribeEditRights(this));
        return;
    }
    AActor* Spawned = SpawnActorWithTransform(ActorToSpawn, TargetTransform, bAllowGravity, bAllowOverlap, bIgnoreStructuralIssues, bForPreviewing);
    ABuildingSMActor* Building = Cast<ABuildingSMActor>(static_cast<UObject*>(Spawned));
    if (!bForPreviewing && Building && Building->bRegisterWithStructuralGrid)
    {
        // 12.21 and 12.30 (likely from 11.20, where bRegisterWithStructuralGrid became SaveGame): the support restore in
        // SpawnActorFromTemplate runs while the piece still has its preview's false, so its AddToGrid (12.30 0x1B31020)
        // skips the grid, and the call below is no registration on these builds: ABuildingActor's slot pair is
        // DelayedRetestSupportedByWorld and a timer (12.30 0x1B3B590, 12.21 0x1AED420) to the structural check (slot
        // 0x199, 12.30 0x1B39070), which finds a piece outside the grid unsupported and destroys it a few seconds after
        // it's placed (#1108; a piece built against it had no support either). The piece joins the grid first with the
        // build's own ABuildingSMActor::AddToGrid (guarded against a second add; SavedDirectlySupportedStatus is
        // cleared, so it tests the world for direct support). Epic's server body is stripped from 9.00: best guess.
        Building->AddToGrid();
        reinterpret_cast<void (*)(AActor*)>(Natives::ABuildingSMActor_AddToStructuralGrid)(Building);
    }
}

void AFortCreativeMoveTool::ServerSpawnSelectedActorsWithTransform_Implementation(bool bAllowOverlap, bool bAllowGravity, bool bIgnoreStructuralIssues, bool bForPreviewing)
{
    // Core's (no build has the body): what 8.51's client asked one actor at a time (0x185B5D0: the selection lowest first,
    // ServerSpawnActorWithTransform with each actor's transform), now that 9.00's client asks once with the options alone
    // (0x193A490). The server has the selection, moved by ServerMoveSelectionSet.
    TStructArray<FCreativeSelectedActorInfo>& Selected = SelectedActors;
    TArray<AActor*> Actors;
    for (int32_t Index = 0; Index < Selected.Num(); ++Index)
    {
        if (AActor* Actor = Selected[Index].Actor)
        {
            Actors.Add(Actor);
        }
    }
    if (Actors.Num() <= 0)
    {
        UE_LOG(LogFortCreativeMoveTool, Log, TEXT("Creative phone: %s places nothing, no actor is selected"), *NameOf(this));
    }
    // The cut original of each selected copy: ServerStartInteracting fills both lists from the same pairs, in their order.
    FFlashCountedActorInfo& Cut = CutActors;
    const bool bIsCut = Cut.Actors.Num() > 0 && Cut.Actors.Num() == Selected.Num();
    TArray<AActor*> NotPlaced;
    StableSort(Actors.GetData(), Actors.Num(), [](AActor& A, AActor& B) { return A.GetTransform().Translation.Z < B.GetTransform().Translation.Z; });
    const TStructArray<FOriginalAndSpawnedPair>& Placed = NewlyPlacedActors;
    TArray<AActor*> PlacedPieces;
    PlacedBySelection = &PlacedPieces;
    for (AActor* Actor : Actors)
    {
        const int32_t PlacedBefore = Placed.Num();
        ServerSpawnActorWithTransform_Implementation(Actor, Actor->GetTransform(), bAllowOverlap, bAllowGravity, bIgnoreStructuralIssues, bForPreviewing);
        if (Placed.Num() == PlacedBefore)
        {
            UE_LOG(LogFortCreativeMoveTool, Log, TEXT("Creative phone: %s didn't place %s (%s)"), *NameOf(this), *NameOf(Actor), *ClassNameOf(Actor));
            NotPlaced.Add(Actor);
        }
        else if (AActor* const Piece = Placed[Placed.Num() - 1].SpawnedActor)
        {
            PlacedPieces.Add(Piece);
        }
    }
    PlacedBySelection = nullptr;
    // A cut piece that couldn't be placed beside others that were (memory, a class limit, a top outside the island) stays
    // where it was: the interaction's end destroys what CutActors still holds. With nothing placed it restores them itself.
    // The multicast shows every cut actor, so the placed ones' originals are cut again: here, and on the clients as the
    // changed CutActors replicates (OnRep_CutActors, 10.40 0x1C28560; 12.00+ asks for MulticastHideCutActors from there).
    if (bIsCut && NotPlaced.Num() > 0 && NotPlaced.Num() < Actors.Num())
    {
        Reflection::FParams Restore(FindStaticFunction_MulticastRestoreCutActors(), true);
        if (Restore.Call(this))
        {
            for (int32_t Index = Selected.Num() - 1; Index >= 0; --Index)
            {
                if (NotPlaced.Contains(static_cast<AActor*>(Selected[Index].Actor)))
                {
                    Cut.Actors.RemoveAt(Index);
                }
                else if (AActor* const Original = Cut.Actors[Index].Actor)
                {
                    Original->SetActorEnableCollision(false);
                    Original->SetActorHiddenInGame(true);
                }
            }
            Cut.FlashCounter = static_cast<int8_t>(Cut.FlashCounter + 1);
            UE_LOG(LogFortCreativeMoveTool, Log, TEXT("Creative phone: %s leaves %d cut actor(s) where they were"), *NameOf(this), NotPlaced.Num());
        }
    }
    const FMulticastScriptDelegate& Finished = OnFinishedSpawningSelectedActors;
    Finished.ProcessMulticastDelegate(nullptr);
}

void AFortCreativeMoveTool::ServerAddToQuickBar_Implementation(const TArray<AActor*>& Actors, int32_t DesiredSlotIndex)
{
    // Core's (no build has the body). 9.00's client (HandleAddToQuickBarPressed, 0x1939300) sends the selection and its
    // creative quickbar slot, then keeps its own ULevelSaveRecord of the actors (CurrentQuickbarRequestSaveRecord) until
    // ClientAddToQuickBarComplete says which slot took it. The prefab item itself is the profile's (MCP), which Core's
    // backend doesn't serve yet: the server answers with the slot it was asked for when the selection is still there.
    bool bSelectionValid = Actors.Num() > 0;
    for (AActor* Actor : Actors)
    {
        bSelectionValid = bSelectionValid && IsLive(Actor);
    }
    Reflection::FParams Params(FindStaticFunction_ClientAddToQuickBarComplete(), true);
    if (Params.Set(L"SlotPutIn", bSelectionValid ? DesiredSlotIndex : -1))
    {
        Params.Call(this);
    }
}

void AFortCreativeMoveTool::ServerClearQuickBarSlot_Implementation(int32_t DesiredSlotIndex)
{
    // Core's (no build has the body). 9.10 (CL-6639283) adds the RPC with its server half stripped (slot 0x15E, the shared
    // empty function): the client's HandleClearFocusedQuickbarSlotPressed asks for the focused creative quickbar slot and
    // waits for ClientClearQuickBarSlotComplete. The prefab item is the profile's (MCP), as for ServerAddToQuickBar, so
    // the server answers with the slot it was asked to clear.
    Reflection::FParams Params(FindStaticFunction_ClientClearQuickBarSlotComplete(), true);
    if (Params.Set(L"SlotCleared", DesiredSlotIndex))
    {
        Params.Call(this);
    }
}

static void ServerStartInteracting_ImplementationHK(AFortCreativeMoveTool* This, const TArray<AActor*>& Actors, const FTransform& DragStart)
{
    This->ServerStartInteracting_Implementation(Actors, DragStart);
}

static void ServerDuplicateStartInteracting_ImplementationHK(AFortCreativeMoveTool* This, const TArray<AActor*>& Actors, const FTransform& DragStart)
{
    This->ServerDuplicateStartInteracting_Implementation(Actors, DragStart);
}

static void ServerSpawnActorWithTransform_ImplementationHK(AFortCreativeMoveTool* This, AActor* ActorToSpawn, const FTransform& TargetTransform, bool bAllowOverlap,
    bool bAllowGravity, bool bIgnoreStructuralIssues, bool bForPreviewing)
{
    This->ServerSpawnActorWithTransform_Implementation(ActorToSpawn, TargetTransform, bAllowOverlap, bAllowGravity, bIgnoreStructuralIssues, bForPreviewing);
}

static void ServerSpawnSelectedActorsWithTransform_ImplementationHK(AFortCreativeMoveTool* This, bool bAllowOverlap, bool bAllowGravity, bool bIgnoreStructuralIssues,
    bool bForPreviewing)
{
    This->ServerSpawnSelectedActorsWithTransform_Implementation(bAllowOverlap, bAllowGravity, bIgnoreStructuralIssues, bForPreviewing);
}

static void ServerAddToQuickBar_ImplementationHK(AFortCreativeMoveTool* This, const TArray<AActor*>& Actors, int32_t DesiredSlotIndex)
{
    This->ServerAddToQuickBar_Implementation(Actors, DesiredSlotIndex);
}

static void ServerClearQuickBarSlot_ImplementationHK(AFortCreativeMoveTool* This, int32_t DesiredSlotIndex)
{
    This->ServerClearQuickBarSlot_Implementation(DesiredSlotIndex);
}

void AFortCreativeMoveTool::RestoreStrippedServerFunctions()
{
#if WITH_SERVER_CODE
    // 9.00 (CL-6337466) adds ServerSpawnSelectedActorsWithTransform and strips the phone's selection and spawning server
    // code; 7.00 to 8.51 have it natively, older builds no phone.
    if (!StaticClass() || !FindStaticFunction_ServerSpawnSelectedActorsWithTransform())
    {
        return;
    }
    UObject* BuildingDefault = ABuildingActor::StaticClass() ? ABuildingActor::StaticClass()->GetDefaultObject(false) : nullptr;
    UClass* KismetSystem = UKismetSystemLibrary::StaticClass();
    UFunction* LineTraceSingle = KismetSystem ? KismetSystem->FindFunctionByName(FName(L"LineTraceSingle")) : nullptr;
    UFunction* LineTraceMulti = KismetSystem ? KismetSystem->FindFunctionByName(FName(L"LineTraceMulti")) : nullptr;
    UFunction* GetActorBounds = AActor::FindStaticFunction_GetActorBounds();
    const ptrdiff_t ClassTracker = FFortCreativeBudgetTracker::ClassTrackerOffset();

    Finder::FCreativeMoveToolAnchors Anchors;
    Anchors.HandleCopyPickupPressed = ImplementationOf(FindStaticFunction_HandleCopyPickupPressed());
    Anchors.ServerClearMovementMode = ImplementationOf(FindStaticFunction_ServerClearMovementMode());
    Anchors.ClientStartInteracting = ImplementationOf(FindStaticFunction_ClientStartInteracting());
    Anchors.BuildingAnimationOffset = ABuildingSMActor::BuildingAnimationOffset();
    Anchors.InteractionBehaviorsOffset = Member_InteractionBehaviors.IsAvailable() ? Member_InteractionBehaviors.GetOffsetChecked() : -1;
    Anchors.BuildingActorVTable = BuildingDefault ? *reinterpret_cast<void***>(BuildingDefault) : nullptr;
    Anchors.BuildingActorVTableSlots = 0x200;
    Anchors.SavedDirectlySupportedStatusOffset = ABuildingSMActor::SavedDirectlySupportedStatusOffset();
    Anchors.ChildClassesAtLimitOffset = ClassTracker >= 0 && FFortCreativeClassInstanceTracker::ChildClassesAtLimitOffset() >= 0
        ? ClassTracker + FFortCreativeClassInstanceTracker::ChildClassesAtLimitOffset() : -1;
    Anchors.ParentClassesAtLimitOffset = ClassTracker >= 0 && FFortCreativeClassInstanceTracker::ParentClassesAtLimitOffset() >= 0
        ? ClassTracker + FFortCreativeClassInstanceTracker::ParentClassesAtLimitOffset() : -1;
    Anchors.GetActorBoundsExec = GetActorBounds ? reinterpret_cast<uintptr_t>(GetActorBounds->GetNativeFunc()) : 0;
    Anchors.LineTraceSingleExec = LineTraceSingle ? reinterpret_cast<uintptr_t>(LineTraceSingle->GetNativeFunc()) : 0;
    Anchors.LineTraceMultiExec = LineTraceMulti ? reinterpret_cast<uintptr_t>(LineTraceMulti->GetNativeFunc()) : 0;
    const bool bResolved = Finder::ResolveCreativeMoveToolLive(Anchors);
    const bool bBuilding = Natives::AFortPlayerController_CanPlaceBuildableClassInStructuralGridIndex >= 0 && Natives::ABuildingActor_DieIndex >= 0
        && Natives::ABuildingSMActor_SetMirroredIndex >= 0;
    if (!bResolved || !bBuilding || FCreativeSelectedActorInfo::StaticStruct()->GetStructureSize() != 0x60)
    {
        UE_LOG(LogFortCreativeMoveTool, Error, TEXT("Finder: AFortCreativeMoveTool's server functions aren't restored: a piece they need wasn't found (finder %s, building helpers %s)"),
            bResolved ? L"complete" : L"incomplete", bBuilding ? L"found" : L"missing");
        return;
    }

    SwapStubInSubclasses(FindStaticFunction_ServerStartInteracting(), reinterpret_cast<void*>(&ServerStartInteracting_ImplementationHK), L"ServerStartInteracting");
    SwapStubInSubclasses(FindStaticFunction_ServerDuplicateStartInteracting(), reinterpret_cast<void*>(&ServerDuplicateStartInteracting_ImplementationHK), L"ServerDuplicateStartInteracting");
    SwapStubInSubclasses(FindStaticFunction_ServerSpawnActorWithTransform(), reinterpret_cast<void*>(&ServerSpawnActorWithTransform_ImplementationHK), L"ServerSpawnActorWithTransform");
    SwapStubInSubclasses(FindStaticFunction_ServerSpawnSelectedActorsWithTransform(), reinterpret_cast<void*>(&ServerSpawnSelectedActorsWithTransform_ImplementationHK),
        L"ServerSpawnSelectedActorsWithTransform");
    // 9.40 (CL-7315705) moved the quickbar RPCs to UCreativeQuickbarComponent.
    if (UFunction* AddToQuickBar = FindStaticFunction_ServerAddToQuickBar())
    {
        SwapStubInSubclasses(AddToQuickBar, reinterpret_cast<void*>(&ServerAddToQuickBar_ImplementationHK), L"ServerAddToQuickBar");
    }
    // 11.00+: the Creative menu's "place now" for a prefab. 11.10 (CL-9901083) 0x1DDB190, 0x60 bytes, clears the movement
    // mode, duplicates the playset's LevelSaveRecord and answers: what spawned the duplicate is compiled out.
    if (UFunction* AddItemToMoveTool = FindStaticFunction_ServerAddItemToMoveTool(); AddItemToMoveTool && FindStaticFunction_ClientAddItemToMoveToolComplete())
    {
        SwapStubInSubclasses(AddItemToMoveTool, reinterpret_cast<void*>(&ServerAddItemToMoveTool_ImplementationHK), L"ServerAddItemToMoveTool", 0x100);
    }
    if (UFunction* ClearQuickBarSlot = FindStaticFunction_ServerClearQuickBarSlot(); ClearQuickBarSlot && FindStaticFunction_ClientClearQuickBarSlotComplete())
    {
        SwapStubInSubclasses(ClearQuickBarSlot, reinterpret_cast<void*>(&ServerClearQuickBarSlot_ImplementationHK), L"ServerClearQuickBarSlot");
    }
#endif
}
