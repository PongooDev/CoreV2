#include "pch.h"
#include "Building/BuildingActor.h"
#include "Building/BuildingSMActor.h"
#include "Components/ShapeComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortKismetLibrary.h"
#include "Hooks.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Log.h"
#include "Missions/FortMissionInterface.h"
#include "Natives.h"
#include "ReflectionParams.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"

#include <algorithm>
#include <vector>
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortBuilding, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortBuilding)

// The mission event params initialization, for the builds that have no copy of it to call: 5.30 to 6.01 inline it
// into AFortMissionState::PostInitializeComponents (6.00 CL-4395664 0x10145B0, 5.41 0xFD4140). For each
// UObjectProperty of the object's class, its supers' included, whose PropertyClass is a UFortMissionEventParams and
// whose value isn't one: SetObjectPropertyValue(NewObject<UObject>(Object, PropertyClass)).
static void InitializeMissionEventParams(UObject* Object)
{
    static UClass* ParamsClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortMissionEventParams");
    if (!Object || !ParamsClass || Object->HasAnyFlags(RF_ClassDefaultObject))
    {
        return;
    }
    for (TFieldIterator<UProperty> It(Object->GetClass()); It; ++It)
    {
        // TFieldIterator<UObjectProperty>, as 6.00's (0x1010910): the fields whose class has the cast flag.
        if (!It->GetClass()->HasAnyCastFlag(CASTCLASS_UObjectProperty))
        {
            continue;
        }
        const UObjectProperty* Property = static_cast<const UObjectProperty*>(*It);
        UClass* PropertyClass = Property->PropertyClass;
        if (!PropertyClass || !PropertyClass->IsChildOf(ParamsClass))
        {
            continue;
        }
        void* PropertyValueAddress = Property->ContainerPtrToValuePtr<void>(Object);
        const UObject* Value = Property->GetObjectPropertyValue(PropertyValueAddress);
        if (!Value || !Value->IsA(ParamsClass))
        {
            Property->SetObjectPropertyValue(PropertyValueAddress, NewObject<UObject>(Object, PropertyClass));
        }
    }
}

void ABuildingActor::PostInitializeComponents()
{
    PostInitializeComponentsOG(this);

#if WITH_SERVER_CODE
    // 2.2 to 2.4.2's ABuildingActor::PostInitializeComponents (2.4.2 0x472580) gives a building that implements
    // UFortMissionInterface its mission event params, as AFortMissionState's does for missions and objectives: each
    // null object property of a UFortMissionEventParams class gets a new object of it. 2.5 (0x9F69F0) lost that call.
    // Wounded Survivor's MED-bot (B_MEDBot) implements the interface in its blueprint and sends its BluGlo deposit as
    // GenDeposit->SetParams(Player) then ExecuteMissionEventEx(TryDepositItem, Params: GenDeposit). With GenDeposit
    // null the event carried no params and no instigator, so Gen_Deposit's TryDepositItem had no player to take the
    // BluGlo from and interacting did nothing (CoreV2 #219).
    //
    // An encampment (EncampmentBase_Parent, a building) starts its Gen_ClearEncounter objective the same way:
    // StartClearAIEncounter->SetParams(its encounter settings, the mission's ClearObjectiveText, ...), then
    // ExecuteMissionEventEx(StartObjective, Params). Without the params object the objective took its deprecated path
    // (default encounter settings, no text) and the objective tracker showed its placeholder text,
    // "GenericObjective_TextDisplay", for "Kill all encampment enemies" (CoreV2 #408, on the builds that inline the
    // initialization, where Core found nothing to call).
    if (UKismetSystemLibrary::DoesImplementInterface(this, UFortMissionInterface::StaticClass()))
    {
        if (Natives::InitializeMissionEventParams)
        {
            Natives::InitializeMissionEventParams(this);
        }
        else
        {
            InitializeMissionEventParams(this);
        }
    }
#endif
}

void ABuildingActor::HookVTables()
{
    if (!Finder::ResolveMissionEventParamsLive())
    {
        return;
    }

    const int32_t Index = Natives::AActor_PostInitializeComponentsIndex;
    UObject* BuildingDefault = StaticClass() ? StaticClass()->GetDefaultObject(false) : nullptr;
    void** BuildingVTable = BuildingDefault ? *reinterpret_cast<void***>(BuildingDefault) : nullptr;
    const uintptr_t PostInitialize = BuildingVTable ? reinterpret_cast<uintptr_t>(BuildingVTable[Index]) : 0;
    const uintptr_t PostInitializeEnd = PostInitialize ? Finder::FunctionEnd(PostInitialize) : 0;
    if (!PostInitializeEnd)
    {
        UE_LOG(LogFortBuilding, Error, TEXT("Finder: ABuildingActor::PostInitializeComponents not found"));
        return;
    }
    const std::vector<std::pair<uintptr_t, uintptr_t>> Calls = Finder::DirectCalls(PostInitialize, PostInitializeEnd);
    const uintptr_t Initialize = reinterpret_cast<uintptr_t>(Natives::InitializeMissionEventParams);
    if (std::any_of(Calls.begin(), Calls.end(), [Initialize](const auto& Call) { return Call.second == Initialize; }))
    {
        return;
    }

    // Classes that inherit it get the hook in their vtable; the ones that override it (ABuildingGameplayActor's, 2.5
    // 0xA2B950) call it as Super, or jump to it, and those calls get it instead.
    PostInitializeComponentsOG = reinterpret_cast<decltype(PostInitializeComponentsOG)>(PostInitialize);
    TArray<uintptr_t> Overrides;
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* Class = *It;
        UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
        void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        const uintptr_t Entry = VTable ? reinterpret_cast<uintptr_t>(VTable[Index]) : 0;
        if (Entry == PostInitialize)
        {
            Hooks::SwapVTable(L"ABuildingActor::PostInitializeComponents", VTable, Index, reinterpret_cast<void*>(&PostInitializeComponentsHK));
        }
        else if (Entry && Entry != reinterpret_cast<uintptr_t>(&PostInitializeComponentsHK) && !Overrides.Contains(Entry))
        {
            Overrides.Add(Entry);
        }
    }
    for (const uintptr_t Site : Finder::CallsTo(PostInitialize, true))
    {
        if (Overrides.Contains(Finder::FunctionStart(Site)))
        {
            Hooks::RedirectCall(L"ABuildingActor::PostInitializeComponents (Super)", reinterpret_cast<uint8_t*>(Site), reinterpret_cast<void*>(&PostInitializeComponentsHK));
        }
    }
}

void ABuildingActor::PostInitializeComponentsHK(ABuildingActor* This)
{
    This->PostInitializeComponents();
}

bool ABuildingActor::ServerOnAttemptInteract(AFortPawn* InteractingPawn, bool bLongPress, UObject* InteractComponent, const FVector* InteractPoint, AFortPlayerController* RequestingPlayerController)
{
#if WITH_SERVER_CODE
    // ETInteractionType::IT_Simple and IT_LongPress.
    constexpr uint8_t InteractSimple = 1;
    constexpr uint8_t InteractLongPress = 2;
    static UClass* const InteractInterface = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortInteractInterface");
    static UScriptStruct* const InteractionStruct = []() -> UScriptStruct*
    {
        UFunction* const Function = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortInteractInterface:ServerOnAttemptInteract");
        UProperty* const Param = Function ? Function->FindPropertyByName(FName(L"InteractType", FNAME_Find)) : nullptr;
        return Param && Param->GetClass()->HasAnyCastFlag(CASTCLASS_UStructProperty) ? static_cast<UStructProperty*>(Param)->Struct : nullptr;
    }();
    const auto Offset = [](const wchar_t* Name)
    {
        UProperty* const Member = InteractionStruct ? InteractionStruct->FindPropertyByName(FName(Name, FNAME_Find)) : nullptr;
        return Member ? Member->GetOffset_ForInternal() : -1;
    };
    static const int32_t Size = InteractionStruct ? InteractionStruct->GetStructureSize() : -1;
    static const int32_t TypeOffset = Offset(L"InteractionType");
    static const int32_t PawnOffset = Offset(L"RequestingPawn");
    static const int32_t ControllerOffset = Offset(L"RequestingPlayerController");
    static const int32_t ComponentOffset = Offset(L"InteractComponent");
    static const int32_t PointOffset = Offset(L"InteractPoint");
    if (!InteractingPawn || !InteractInterface || Size <= 0 || Size > 0x80 || TypeOffset < 0 || PawnOffset < 0 || ComponentOffset < 0 || !Natives::UObject_GetInterfaceAddress
        || !Finder::ResolveServerOnAttemptInteractLive())
    {
        return false;
    }
    void* const Interface = Natives::UObject_GetInterfaceAddress(reinterpret_cast<UObject*>(this), InteractInterface);
    if (!Interface)
    {
        return false;
    }

    alignas(8) uint8_t InteractType[0x80] = {};
    InteractType[TypeOffset] = bLongPress ? InteractLongPress : InteractSimple;
    const FWeakObjectPtr Pawn(reinterpret_cast<UObject*>(InteractingPawn));
    FMemory::Memcpy(InteractType + PawnOffset, &Pawn, sizeof(Pawn));
    const int32_t UnreflectedPawnOffset = ComponentOffset - static_cast<int32_t>(sizeof(Pawn));
    const int32_t AfterReflectedPawn = (ControllerOffset > PawnOffset ? ControllerOffset : PawnOffset) + static_cast<int32_t>(sizeof(Pawn));
    if (UnreflectedPawnOffset >= AfterReflectedPawn)
    {
        FMemory::Memcpy(InteractType + UnreflectedPawnOffset, &Pawn, sizeof(Pawn));
    }
    if (RequestingPlayerController && ControllerOffset >= 0)
    {
        const FWeakObjectPtr PlayerController(reinterpret_cast<UObject*>(RequestingPlayerController));
        FMemory::Memcpy(InteractType + ControllerOffset, &PlayerController, sizeof(PlayerController));
    }
    const FWeakObjectPtr Component(InteractComponent);
    FMemory::Memcpy(InteractType + ComponentOffset, &Component, sizeof(Component));
    if (PointOffset >= 0 && InteractPoint)
    {
        FMemory::Memcpy(InteractType + PointOffset, InteractPoint, sizeof(FVector));
    }

    using FServerOnAttemptInteract = bool (*)(void* This, const void* InteractType);
    void** const VTable = *static_cast<void***>(Interface);
    return reinterpret_cast<FServerOnAttemptInteract>(VTable[Natives::IFortInteractInterface_ServerOnAttemptInteractIndex])(Interface, InteractType);
#else
    return false;
#endif
}

float ABuildingActor::GetHealth() const
{
    Reflection::FParams Params(StaticFunction_GetHealth());
    return Params.Call(const_cast<ABuildingActor*>(this)) ? Params.Take<float>(L"ReturnValue") : 0.0f;
}

float ABuildingActor::GetHealthPercent() const
{
    Reflection::FParams Params(StaticFunction_GetHealthPercent());
    return Params.Call(const_cast<ABuildingActor*>(this)) ? Params.Take<float>(L"ReturnValue") : 0.0f;
}

FVector ABuildingActor::GetCentroid() const
{
    Reflection::FParams Params(StaticFunction_GetCentroid());
    return Params.Call(const_cast<ABuildingActor*>(this)) ? Params.Take<FVector>(L"ReturnValue") : FVector();
}

ABuildingActor* ABuildingActor::SpawnBuildingActor(UWorld* World, UClass* Class, const FTransform& Transform, const FActorSpawnParameters& SpawnParameters)
{
    if (Natives::ABuildingActor_SpawnBuildingActor)
    {
        const FActorSpawnParameters Parameters = SpawnParameters.ForBuild();
        return Natives::ABuildingActor_SpawnBuildingActor(World, Class, &Transform, &Parameters);
    }
    return World && Class ? static_cast<ABuildingActor*>(World->SpawnActor(Class, &Transform, SpawnParameters)) : nullptr;
}

bool ABuildingActor::IsDestroyedByPlacementOf(const ABuildingSMActor* Piece, const FTransform& PieceTransform) const
{
    if (!bDestroyOnPlayerBuildingPlacement)
    {
        return false;
    }
    // UBuildingStructuralSupportSystem::CheckStaticGeometryCollision (14.10 0x22CB0E0, 21.40 0x1496BFF60) sweeps the piece's
    // box over every object type and lists each building it hits that has this flag, whichever component was hit.
    // Creative's TV (BP_Creative_TV_Stream: this flag, no bUseCentroidForBlockBuildingsCheck, two spheres as wide as its View
    // Distance, 10 m and up, that only overlap pawns) is so listed for every piece built within its view distance (#1225).
    // The server's step that destroys the listed ones is stripped, so whether Epic's looks at more than the flag can't be
    // read; best guess: an actor with such a trigger is only in the way of a piece that meets one of its other components.
    // The trigger's own bounds don't say whether it was the one hit: the TV's spheres report their mesh's (14.10).
    const UStaticMeshComponent* const PieceMesh = Piece ? static_cast<UStaticMeshComponent*>(const_cast<ABuildingSMActor*>(Piece)->StaticMeshComponent) : nullptr;
    const UStaticMesh* const Mesh = PieceMesh ? static_cast<UStaticMesh*>(const_cast<UStaticMeshComponent*>(PieceMesh)->StaticMesh) : nullptr;
    const FBox PieceBox = Mesh ? Mesh->GetBoundingBox().TransformBy(PieceTransform) : FBox();
    if (!PieceBox.IsValid || !UPrimitiveComponent::FindStaticFunction_GetCollisionResponseToChannel())
    {
        return true;
    }
    constexpr uint8_t PawnChannel = 2;
    constexpr uint8_t BlockResponse = 2;
    bool bHasTrigger = false;
    const TArray<UActorComponent*> Components = GetComponentsByClass(UPrimitiveComponent::StaticClass());
    for (UActorComponent* Component : Components)
    {
        UPrimitiveComponent* const Primitive = static_cast<UPrimitiveComponent*>(Component);
        if (!Primitive)
        {
            continue;
        }
        if (Primitive->IsA(UShapeComponent::StaticClass()) && Primitive->GetCollisionResponseToChannel(PawnChannel) != BlockResponse)
        {
            bHasTrigger = true;
            continue;
        }
        const FBoxSphereBounds& Bounds = Primitive->GetBounds();
        if (PieceBox.Intersect(FBox(Bounds.Origin - Bounds.BoxExtent, Bounds.Origin + Bounds.BoxExtent)))
        {
            return true;
        }
    }
    return !bHasTrigger;
}

static UProperty* BaseLocToPivotOffsetProperty()
{
    static UProperty* Property = ABuildingActor::StaticClass()->FindPropertyByName(FName(L"BaseLocToPivotOffset", FNAME_Find));
    return Property && static_cast<size_t>(Property->ElementSize) == sizeof(FVector) ? Property : nullptr;
}

static UBoolProperty* RotateInPlaceGameProperty()
{
    static UBoolProperty* Property = static_cast<UBoolProperty*>(ABuildingActor::StaticClass()->FindPropertyByName(FName(L"bRotateInPlaceGame", FNAME_Find)));
    return Property;
}

bool ABuildingActor::ResolveGetStructuralGridWorldLocation()
{
    static const bool bResolved = []
    {
        UProperty* Offset = BaseLocToPivotOffsetProperty();
        UBoolProperty* RotateInPlace = RotateInPlaceGameProperty();
        if (Offset && RotateInPlace)
        {
            Natives::ABuildingActor_GetStructuralGridWorldLocationIndex = Finder::BuildingActorGetStructuralGridWorldLocationSlot(
                RotateInPlace->GetOffset_ForInternal() + RotateInPlace->ByteOffset, RotateInPlace->FieldMask, Offset->GetOffset_ForInternal());
        }
        return Natives::ABuildingActor_GetStructuralGridWorldLocationIndex >= 0;
    }();
    return bResolved;
}

FVector ABuildingActor::GetStructuralGridWorldLocation(const FVector* Location, const FRotator* Rotation) const
{
    if (ResolveGetStructuralGridWorldLocation())
    {
        FVector Result;
        CallVirtual<FVector*>(const_cast<ABuildingActor*>(this), Natives::ABuildingActor_GetStructuralGridWorldLocationIndex, &Result, Location, Rotation);
        return Result;
    }
    // Fallback where the slot isn't found (the finder knows the function only by its bRotateInPlaceGame test ahead of
    // BaseLocToPivotOffset, 3.5.2 to 12.10; a build whose body differs): Epic's body followed with the properties. The
    // pivot moved back by BaseLocToPivotOffset turned with the piece (half a cell along -Y from ABuildingSMActor's
    // constructor, 5.40 0xC761E0), unless bRotateInPlaceGame (set by ABuildingWall's, 0xCE7FC0).
    const FVector PivotLocation = Location ? *Location : GetTransform().GetLocation();
    UProperty* Offset = BaseLocToPivotOffsetProperty();
    UBoolProperty* RotateInPlace = RotateInPlaceGameProperty();
    if (!Offset || (RotateInPlace && RotateInPlace->GetPropertyValue_InContainer(this)))
    {
        return PivotLocation;
    }
    const FRotator PivotRotation = Rotation ? *Rotation : GetActorRotation();
    return PivotLocation - PivotRotation.Quaternion().RotateVector(*Offset->ContainerPtrToValuePtr<FVector>(this));
}

AFortPlayerState* ABuildingActor::GetOwningPlayerState() const
{
    UFunction* Function = FindStaticFunction_GetOwningPlayerState();
    Reflection::FParams Params(Function, true);
    return Function && Params.Call(const_cast<ABuildingActor*>(this)) ? Params.Take<AFortPlayerState*>(L"ReturnValue") : nullptr;
}

void ABuildingActor::SetTeam(uint8_t InTeam)
{
    if (UFunction* Function = FindStaticFunction_SetTeam())
    {
        Reflection::FParams Params(Function, true);
        Params.Set(L"InTeam", InTeam);
        Params.Call(this);
        return;
    }
    if (Role == ROLE_Authority)
    {
        Team = EFortTeam{ InTeam };
    }
}

FString ABuildingActor::DescribeTeamsForEditDiagnostic() const
{
    // TEMPORARY (#701). The interface team is what CanBePlayerEdited compares (7.40: TeamIndex).
    const FString Index = HasTeamIndex() ? FString::FromInt(static_cast<int32_t>(TeamIndex)) : FString(L"-");
    return FString::Printf(L"Team %d, TeamIndex %s, interface team %d", static_cast<int32_t>(static_cast<uint8_t>(Team)), *Index,
        static_cast<int32_t>(UFortKismetLibrary::GetActorTeam(this)));
}

void ABuildingActor::Die(FGameplayTag DeathReason, AController* EventInstigator, AActor* DamageCauser, const FGameplayEffectContextHandle* EffectContext)
{
    if (Natives::ABuildingActor_DieIndex < 0)
    {
        return;
    }
    // The tag goes by value in a register, as the game's callers pass it.
    uint64_t DeathReasonBits = 0;
    static_assert(sizeof(DeathReason) == sizeof(DeathReasonBits));
    FMemory::Memcpy(&DeathReasonBits, &DeathReason, sizeof(DeathReasonBits));
    CallVirtual<void>(this, Natives::ABuildingActor_DieIndex, DeathReasonBits, EventInstigator, DamageCauser, EffectContext);
}

bool ABuildingActor::CountsTowardStructureLimit() const
{
    if (!Member_bFireBuiltAndDestroyedEvents.IsAvailable() || !Member_bPlayerPlaced.IsAvailable() || !Member_bDestroyed.IsAvailable())
    {
        return false;
    }
    const bool bPlayerBuilt = OwnerPersistentID != -1 || bPlayerPlaced;
    return !bDestroyed && bFireBuiltAndDestroyedEvents && bPlayerBuilt;
}

float ABuildingActor::GetMaxHealth() const
{
    Reflection::FParams Params(StaticFunction_GetMaxHealth());
    return Params.Call(const_cast<ABuildingActor*>(this)) ? Params.Take<float>(L"ReturnValue") : 0.0f;
}
