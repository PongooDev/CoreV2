#include "pch.h"
#include "Athena/FortControllerComponent_IndicatedActorManagement.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortAssetManager.h"
#include "FortGameData.h"
#include "FortTeamInfo.h"
#include "Materials/MaterialParameterCollection.h"
#include "Math/UnrealMathUtility.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "Algo/StableSort.h"
#include "Hooks.h"
#include "Log.h"
#include "Math/Vector.h"
#include "Natives.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFort)


FIndicatedActorInfoArray* UFortControllerComponent_IndicatedActorManagement::GetDeferredIndicatedActorList() const
{
    // 12.00's constructor (0x1ADEC30) builds both lists; 21.40 names the second DeferredIndicatedActorList (a plain TArray
    // there). Its offset is IndicatedActorList's plus that struct's size, checked against the class's size.
    FIndicatedActorInfoArray& List = GetMember_IndicatedActorList();
    const ptrdiff_t Offset = reinterpret_cast<uint8_t*>(&List) - reinterpret_cast<const uint8_t*>(this);
    const int32_t ListSize = FIndicatedActorInfoArray::StaticStruct()->GetStructureSize();
    if (Offset + 2 * ListSize > StaticClass()->GetPropertiesSize())
    {
        return nullptr;
    }
    return reinterpret_cast<FIndicatedActorInfoArray*>(reinterpret_cast<uint8_t*>(&List) + ListSize);
}

// The squadmates' components (the owning player's GetSquadMemberPlayerStates, without the player).
static TArray<UFortControllerComponent_IndicatedActorManagement*> GetSquadComponents(const UFortControllerComponent_IndicatedActorManagement* ManagementComponent)
{
    TArray<UFortControllerComponent_IndicatedActorManagement*> Components;
    AFortPlayerControllerAthena* PlayerController = Cast<AFortPlayerControllerAthena>(ManagementComponent->GetOwner());
    UFunction* Function = AFortPlayerControllerAthena::FindStaticFunction_GetSquadMemberPlayerStates();
    Reflection::FParams Params(Function, true);
    if (!PlayerController || !Function || !Params.Set(L"bIncludeSelf", false) || !Params.Call(PlayerController))
    {
        return Components;
    }
    for (AFortPlayerStateAthena* PlayerState : Params.Take<TArray<AFortPlayerStateAthena*>>(L"ReturnValue"))
    {
        // A bot's owner is its AI controller, which has no such component.
        AFortPlayerControllerAthena* Mate = PlayerState ? Cast<AFortPlayerControllerAthena>(PlayerState->GetOwner()) : nullptr;
        UFortControllerComponent_IndicatedActorManagement* Component = Mate && Mate != PlayerController ? Mate->IndicatedActorManagementComponent : nullptr;
        if (Component)
        {
            Components.AddUnique(Component);
        }
    }
    return Components;
}

// The components ShareActorWith (12.21+) shares an add with. AllTeam is the whole team, not the squad: Epic's Blueprints
// choose between the two (13.00: GAB_InterrogatePlayer_Reveal passes SquadOnTeam, GA_SpyTech_Informant and
// GA_SpyTech_TracerRounds AllTeam) in modes whose teams hold several squads (Playlist_Respawn_Op: MaxTeamSize 16,
// MaxSquadSize 4).
static TArray<UFortControllerComponent_IndicatedActorManagement*> GetSharedComponents(const UFortControllerComponent_IndicatedActorManagement* ManagementComponent, uint8_t ShareActorWith)
{
    TArray<UFortControllerComponent_IndicatedActorManagement*> Components;
    if (ShareActorWith == 0)
    {
        return Components;
    }
    Components = GetSquadComponents(ManagementComponent);
    if (ShareActorWith != EShareActorWith::StaticEnumInfo().FindValue(L"AllTeam") || !AFortPlayerState::HasPlayerTeam() || !AFortTeamInfo::HasTeamMembers())
    {
        return Components;
    }
    AFortPlayerControllerAthena* PlayerController = Cast<AFortPlayerControllerAthena>(ManagementComponent->GetOwner());
    AFortPlayerStateAthena* PlayerState = PlayerController ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerController->PlayerState))) : nullptr;
    AFortTeamInfo* Team = PlayerState ? static_cast<AFortTeamInfo*>(PlayerState->PlayerTeam) : nullptr;
    if (!Team)
    {
        return Components;
    }
    const TArray<AController*>& TeamMembers = Team->TeamMembers;
    for (int32_t Index = 0; Index < TeamMembers.Num(); ++Index)
    {
        // A bot's AI controller has no such component.
        AFortPlayerControllerAthena* Member = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(TeamMembers[Index]));
        UFortControllerComponent_IndicatedActorManagement* Component = Member && Member != PlayerController ? Member->IndicatedActorManagementComponent : nullptr;
        if (Component)
        {
            Components.AddUnique(Component);
        }
    }
    return Components;
}

template <class PredicateType>
static void RemoveIndicatedActors(UFortControllerComponent_IndicatedActorManagement* ManagementComponent, const PredicateType& Predicate)
{
    FIndicatedActorInfoArray* Lists[] = { &ManagementComponent->GetMember_IndicatedActorList(), ManagementComponent->GetDeferredIndicatedActorList() };
    for (FIndicatedActorInfoArray* List : Lists)
    {
        if (!List)
        {
            continue;
        }
        TStructArray<FIndicatedActorInfoEntry>& Entries = List->Entries;
        bool bRemoved = false;
        for (int32_t Index = Entries.Num() - 1; Index >= 0; --Index)
        {
            if (Predicate(Entries[Index]))
            {
                Entries.RemoveAt(Index);
                bRemoved = true;
            }
        }
        if (bRemoved)
        {
            List->MarkArrayDirty();
        }
    }
}

static void AddIndicatedActors(UFortControllerComponent_IndicatedActorManagement* ManagementComponent, const TArray<AActor*>& SortedActors, const FIndicatedActorData& IndicatedActorData, float Now,
    bool bAllowOwningPlayer)
{
    AController* Controller = Cast<AController>(ManagementComponent->GetOwner());
    AActor* OwningPawn = Controller ? Controller->GetPawn() : nullptr;
    UScriptStruct* DataStruct = FIndicatedActorData::StaticStruct();
    FIndicatedActorInfoArray* DeferredList = ManagementComponent->GetDeferredIndicatedActorList();
    const float StepTime = IndicatedActorData.StepTime;
    const float Duration = IndicatedActorData.Duration;
    const uint8_t IndicatedType = IndicatedActorData.IndicatedType;
    for (int32_t Index = 0; Index < SortedActors.Num(); ++Index)
    {
        AActor* Actor = SortedActors[Index];
        if (!Actor || (!bAllowOwningPlayer && Actor == OwningPawn))
        {
            continue;
        }
        // An actor already shown the same way is shown again from now on.
        RemoveIndicatedActors(ManagementComponent, [Actor, IndicatedType](FIndicatedActorInfoEntry& Entry)
        {
            FIndicatedActorData& Data = Entry.Data;
            return Entry.Actor == Actor && Data.IndicatedType == IndicatedType;
        });
        // The tick moves a deferred entry once its StartTime (> 0) has passed, so StepTime spreads the reveal out from
        // the nearest actor.
        const bool bDeferred = StepTime > 0.0f && DeferredList;
        FIndicatedActorInfoArray& List = bDeferred ? *DeferredList : ManagementComponent->GetMember_IndicatedActorList();
        TStructArray<FIndicatedActorInfoEntry>& Entries = List.Entries;
        FIndicatedActorInfoEntry& Entry = Entries.AddDefaulted();
        Entry.Actor = Actor;
        Entry.StartTime = bDeferred ? Now + StepTime * static_cast<float>(Index) : Now;
        Entry.EndTime = Duration > 0.0f ? Entry.StartTime + Duration : 0.0f;
        FIndicatedActorData& EntryData = Entry.Data;
        DataStruct->CopyScriptStruct(&EntryData, &IndicatedActorData);
        if (!bDeferred)
        {
            List.MarkItemDirty(Entry);
        }
    }
}

void UFortControllerComponent_IndicatedActorManagement::AddActorsToIndicatedList(TArray<AActor*>& IndicatedActors, const FIndicatedActorData& IndicatedActorData, bool bAllowOwningPlayer)
{
#if WITH_SERVER_CODE
    // Best guess at the stripped body (12.00's exec 0x25CD970 keeps only the parameters). The tick times entries with
    // GetServerWorldTimeSeconds, which is the world's own time on the server.
    UWorld* World = GetWorld();
    if (!World || IndicatedActors.Num() == 0)
    {
        return;
    }
    AController* Controller = Cast<AController>(GetOwner());
    APawn* Pawn = Controller ? Controller->GetPawn() : nullptr;
    USceneComponent* PawnRoot = Pawn ? Pawn->GetRootComponent() : nullptr;
    if (PawnRoot && IndicatedActorData.StepTime > 0.0f)
    {
        const FVector Origin = PawnRoot->GetComponentLocation();
        Algo::StableSort(IndicatedActors, [&Origin](AActor* A, AActor* B)
        {
            USceneComponent* RootA = A ? A->GetRootComponent() : nullptr;
            USceneComponent* RootB = B ? B->GetRootComponent() : nullptr;
            const float DistA = RootA ? FVector::DistSquared(Origin, RootA->GetComponentLocation()) : 3.4e38f;
            const float DistB = RootB ? FVector::DistSquared(Origin, RootB->GetComponentLocation()) : 3.4e38f;
            return DistA < DistB;
        });
    }
    const float Now = World->GetTimeSeconds();
    AddIndicatedActors(this, IndicatedActors, IndicatedActorData, Now, bAllowOwningPlayer);
    // The tick's bIncludeSquad branch (stripped) would have copied deferred entries to the squad as they start; the
    // squad gets its copies here instead, at the same times. 12.21+ has ShareActorWith in its place.
    const TArray<UFortControllerComponent_IndicatedActorManagement*> SharedComponents = IndicatedActorData.bIncludeSquad ? GetSquadComponents(this)
        : GetSharedComponents(this, IndicatedActorData.ShareActorWith);
    if (SharedComponents.Num() > 0)
    {
        FStructOnScope SquadData(FIndicatedActorData::StaticStruct());
        FIndicatedActorData& Data = *reinterpret_cast<FIndicatedActorData*>(SquadData.GetStructMemory());
        FIndicatedActorData::StaticStruct()->CopyScriptStruct(&Data, &IndicatedActorData);
        Data.bIncludeSquad = false;
        Data.ShareActorWith = 0;
        for (UFortControllerComponent_IndicatedActorManagement* Component : SharedComponents)
        {
            AddIndicatedActors(Component, IndicatedActors, Data, Now, bAllowOwningPlayer);
        }
    }
#endif
}

void UFortControllerComponent_IndicatedActorManagement::RemoveActorFromIndicatedList(AActor* IndicatedActor, uint8_t IndicatedType, bool bIncludeSquad)
{
#if WITH_SERVER_CODE
    RemoveIndicatedActors(this, [IndicatedActor, IndicatedType](FIndicatedActorInfoEntry& Entry)
    {
        FIndicatedActorData& Data = Entry.Data;
        return Entry.Actor == IndicatedActor && Data.IndicatedType == IndicatedType;
    });
    if (bIncludeSquad)
    {
        for (UFortControllerComponent_IndicatedActorManagement* Component : GetSquadComponents(this))
        {
            Component->RemoveActorFromIndicatedList(IndicatedActor, IndicatedType, false);
        }
    }
#endif
}

void UFortControllerComponent_IndicatedActorManagement::RemoveGroupFromIndicatedList(const FString& GroupIdentifier, uint8_t IndicatedType, bool bIncludeSquad)
{
#if WITH_SERVER_CODE
    RemoveIndicatedActors(this, [&GroupIdentifier, IndicatedType](FIndicatedActorInfoEntry& Entry)
    {
        FIndicatedActorData& Data = Entry.Data;
        return Data.IndicatedType == IndicatedType && Data.GroupIdentifier == GroupIdentifier;
    });
    if (bIncludeSquad)
    {
        for (UFortControllerComponent_IndicatedActorManagement* Component : GetSquadComponents(this))
        {
            Component->RemoveGroupFromIndicatedList(GroupIdentifier, IndicatedType, false);
        }
    }
#endif
}

FStenciledActorInfoArray* UFortControllerComponent_IndicatedActorManagement::GetDeferredStenciledActorList() const
{
    // 12.21's constructor (0x1BBF700) builds four lists: IndicatedActorList, its deferred twin, StenciledActorList and its
    // deferred twin (+0x410), the second read as GetDeferredIndicatedActorList reads the first.
    FStenciledActorInfoArray& List = GetMember_StenciledActorList();
    const ptrdiff_t Offset = reinterpret_cast<uint8_t*>(&List) - reinterpret_cast<const uint8_t*>(this);
    const int32_t ListSize = FStenciledActorInfoArray::StaticStruct()->GetStructureSize();
    if (Offset + 2 * ListSize > StaticClass()->GetPropertiesSize())
    {
        return nullptr;
    }
    return reinterpret_cast<FStenciledActorInfoArray*>(reinterpret_cast<uint8_t*>(&List) + ListSize);
}

template <class PredicateType>
static void RemoveStenciledActors(UFortControllerComponent_IndicatedActorManagement* ManagementComponent, const PredicateType& Predicate)
{
    FStenciledActorInfoArray* Lists[] = { &ManagementComponent->GetMember_StenciledActorList(), ManagementComponent->GetDeferredStenciledActorList() };
    for (FStenciledActorInfoArray* List : Lists)
    {
        if (!List)
        {
            continue;
        }
        TStructArray<FStenciledActorInfoEntry>& Entries = List->Entries;
        bool bRemoved = false;
        for (int32_t Index = Entries.Num() - 1; Index >= 0; --Index)
        {
            if (Predicate(Entries[Index]))
            {
                Entries.RemoveAt(Index);
                bRemoved = true;
            }
        }
        if (bRemoved)
        {
            List->MarkArrayDirty();
        }
    }
}

static void AddStenciledActors(UFortControllerComponent_IndicatedActorManagement* ManagementComponent, const TArray<AActor*>& SortedActors, const FStenciledActorData& Data, float Now)
{
    UScriptStruct* DataStruct = FStenciledActorData::StaticStruct();
    FStenciledActorInfoArray* DeferredList = ManagementComponent->GetDeferredStenciledActorList();
    const float StepTime = Data.StepTime;
    const float Duration = Data.Duration;
    for (int32_t Index = 0; Index < SortedActors.Num(); ++Index)
    {
        AActor* Actor = SortedActors[Index];
        if (!Actor)
        {
            continue;
        }
        // An actor already outlined is outlined again from now on (21.40 checks with IsActorInStenciledList).
        RemoveStenciledActors(ManagementComponent, [Actor](FStenciledActorInfoEntry& Entry)
        {
            return Entry.Actor == Actor;
        });
        const bool bDeferred = StepTime > 0.0f && DeferredList;
        FStenciledActorInfoArray& List = bDeferred ? *DeferredList : ManagementComponent->GetMember_StenciledActorList();
        TStructArray<FStenciledActorInfoEntry>& Entries = List.Entries;
        FStenciledActorInfoEntry& Entry = Entries.AddDefaulted();
        Entry.Actor = Actor;
        Entry.StartTime = bDeferred ? Now + StepTime * static_cast<float>(Index) : Now;
        Entry.EndTime = Duration > 0.0f ? Entry.StartTime + Duration : 0.0f;
        FStenciledActorData& EntryData = Entry.Data;
        DataStruct->CopyScriptStruct(&EntryData, &Data);
        if (!bDeferred)
        {
            List.MarkItemDirty(Entry);
        }
    }
}

// A stencil name's index: its scalar in UFortGameData's StencilDefinitionCollection, rounded, the way the intact
// UFortHighlightObjectInWorldComponent (12.21 BeginPlay 0x1C01520) fills FHighlightObjectData's indices from their names.
// 0 for None or a name the collection doesn't have.
static uint8_t StencilIndexOf(const UMaterialParameterCollection* Collection, FName StencilName)
{
    const FCollectionScalarParameter* Parameter = Collection && !StencilName.IsNone() ? Collection->GetScalarParameterByName(StencilName) : nullptr;
    return Parameter ? static_cast<uint8_t>(FMath::RoundToInt(Parameter->DefaultValue)) : 0;
}

void UFortControllerComponent_IndicatedActorManagement::AddActorsToStenciledList(TArray<AActor*>& StenciledActors, const FStenciledActorData& Data)
{
#if WITH_SERVER_CODE
    // Best guess at the stripped body (12.21's 0x1BC1DF0 keeps only the data copy's free), as AddActorsToIndicatedList:
    // sorted from the pawn when StepTime spreads the reveal out, the squad given its own copies. The client applies the
    // replicated indices as they are, so the names are turned into indices here.
    UWorld* World = GetWorld();
    if (!World || StenciledActors.Num() == 0)
    {
        return;
    }
    AController* Controller = Cast<AController>(GetOwner());
    APawn* Pawn = Controller ? Controller->GetPawn() : nullptr;
    USceneComponent* PawnRoot = Pawn ? Pawn->GetRootComponent() : nullptr;
    if (PawnRoot && Data.StepTime > 0.0f)
    {
        const FVector Origin = PawnRoot->GetComponentLocation();
        Algo::StableSort(StenciledActors, [&Origin](AActor* A, AActor* B)
        {
            USceneComponent* RootA = A ? A->GetRootComponent() : nullptr;
            USceneComponent* RootB = B ? B->GetRootComponent() : nullptr;
            const float DistA = RootA ? FVector::DistSquared(Origin, RootA->GetComponentLocation()) : 3.4e38f;
            const float DistB = RootB ? FVector::DistSquared(Origin, RootB->GetComponentLocation()) : 3.4e38f;
            return DistA < DistB;
        });
    }
    FStructOnScope ResolvedData(FStenciledActorData::StaticStruct());
    FStenciledActorData& Resolved = *reinterpret_cast<FStenciledActorData*>(ResolvedData.GetStructMemory());
    FStenciledActorData::StaticStruct()->CopyScriptStruct(&Resolved, &Data);
    UFortGameData* GameData = UFortGameData::HasStencilDefinitionCollection() ? UFortAssetManager::Get().GetGameData() : nullptr;
    UObject* CollectionObject = GameData ? GameData->StencilDefinitionCollection.LoadSynchronous() : nullptr;
    const UMaterialParameterCollection* Collection = CollectionObject ? Cast<UMaterialParameterCollection>(CollectionObject) : nullptr;
    Resolved.FriendlyStencilIndex = StencilIndexOf(Collection, Resolved.FriendlyStencilName);
    Resolved.EnemyStencilIndex = StencilIndexOf(Collection, Resolved.EnemyStencilName);
    const float Now = World->GetTimeSeconds();
    AddStenciledActors(this, StenciledActors, Resolved, Now);
    // The tick's ShareActorWith branch is stripped to a GroupIdentifier copy; the squad or team gets its copies here,
    // at the same times.
    const TArray<UFortControllerComponent_IndicatedActorManagement*> SharedComponents = GetSharedComponents(this, Resolved.ShareActorWith);
    if (SharedComponents.Num() > 0)
    {
        Resolved.ShareActorWith = 0;
        for (UFortControllerComponent_IndicatedActorManagement* Component : SharedComponents)
        {
            AddStenciledActors(Component, StenciledActors, Resolved, Now);
        }
    }
    UE_LOG(LogFort, Log, TEXT("IndicatedActorManagement: %s outlines %d actor(s) for %.1f s (group '%s', stencils %u/%u)"), *GetOwner()->GetName(), StenciledActors.Num(),
        Resolved.Duration, *Resolved.GroupIdentifier, Resolved.FriendlyStencilIndex, Resolved.EnemyStencilIndex);
#endif
}

void UFortControllerComponent_IndicatedActorManagement::RemoveActorFromStenciledList(AActor* StenciledActor, bool bIncludeSquad)
{
#if WITH_SERVER_CODE
    RemoveStenciledActors(this, [StenciledActor](FStenciledActorInfoEntry& Entry)
    {
        return Entry.Actor == StenciledActor;
    });
    if (bIncludeSquad)
    {
        for (UFortControllerComponent_IndicatedActorManagement* Component : GetSquadComponents(this))
        {
            Component->RemoveActorFromStenciledList(StenciledActor, false);
        }
    }
#endif
}

void UFortControllerComponent_IndicatedActorManagement::RemoveGroupFromStenciledList(const FString& GroupIdentifier, bool bIncludeSquad)
{
#if WITH_SERVER_CODE
    RemoveStenciledActors(this, [&GroupIdentifier](FStenciledActorInfoEntry& Entry)
    {
        FStenciledActorData& Data = Entry.Data;
        return Data.GroupIdentifier == GroupIdentifier;
    });
    if (bIncludeSquad)
    {
        for (UFortControllerComponent_IndicatedActorManagement* Component : GetSquadComponents(this))
        {
            Component->RemoveGroupFromStenciledList(GroupIdentifier, false);
        }
    }
#endif
}

// Moves a deferred list's started entries into the replicated one, as 14.30's tick (0x23F8E40) does.
template <class ArrayType, class EntryType, class DataType>
static int32_t MoveStartedEntries(ArrayType& List, ArrayType& DeferredList, float Now)
{
    TStructArray<EntryType>& Entries = List.Entries;
    TStructArray<EntryType>& DeferredEntries = DeferredList.Entries;
    int32_t Moved = 0;
    for (int32_t Index = 0; Index < DeferredEntries.Num();)
    {
        EntryType& Deferred = DeferredEntries[Index];
        if (static_cast<float>(Deferred.StartTime) > Now)
        {
            ++Index;
            continue;
        }
        EntryType& Entry = Entries.AddDefaulted();
        Entry.Actor = static_cast<AActor*>(Deferred.Actor);
        Entry.StartTime = static_cast<float>(Deferred.StartTime);
        Entry.EndTime = static_cast<float>(Deferred.EndTime);
        DataType& Data = Entry.Data;
        const DataType& DeferredData = Deferred.Data;
        DataType::StaticStruct()->CopyScriptStruct(&Data, &DeferredData);
        List.MarkItemDirty(Entry);
        DeferredEntries.RemoveAt(Index);
        ++Moved;
    }
    return Moved;
}

void UFortControllerComponent_IndicatedActorManagement::TickComponent()
{
#if WITH_SERVER_CODE
    UWorld* const World = GetWorld();
    AActor* const Owner = GetOwner();
    if (!World || !Owner || Owner->Role != ROLE_Authority)
    {
        return;
    }
    const float Now = World->GetTimeSeconds();
    FIndicatedActorInfoArray* const DeferredIndicated = GetDeferredIndicatedActorList();
    FStenciledActorInfoArray* const DeferredStenciled = HasStenciledActorList() ? GetDeferredStenciledActorList() : nullptr;
    const int32_t Indicated = DeferredIndicated ? MoveStartedEntries<FIndicatedActorInfoArray, FIndicatedActorInfoEntry, FIndicatedActorData>(GetMember_IndicatedActorList(), *DeferredIndicated, Now) : 0;
    const int32_t Stenciled = DeferredStenciled ? MoveStartedEntries<FStenciledActorInfoArray, FStenciledActorInfoEntry, FStenciledActorData>(GetMember_StenciledActorList(), *DeferredStenciled, Now) : 0;
    if (Indicated > 0 || Stenciled > 0)
    {
        Owner->ForceNetUpdate();
        UE_LOG(LogFort, Log, TEXT("IndicatedActorManagement: %s is shown %d deferred icon(s) and %d outline(s)"), *Owner->GetName(), Indicated, Stenciled);
    }
#endif
}

void UFortControllerComponent_IndicatedActorManagement::TickComponentHK(UFortControllerComponent_IndicatedActorManagement* This, float DeltaTime, int32_t TickType, void* ThisTickFunction)
{
    // First: the build's own body throws the started entries away.
    This->TickComponent();
    TickComponentOG(This, DeltaTime, TickType, ThisTickFunction);
}

void UFortControllerComponent_IndicatedActorManagement::HookTickComponent()
{
#if WITH_SERVER_CODE
    // The tick is the virtual that reads both lists' Entries. One that moves the started entries comes back to
    // IndicatedActorList's after it has read the deferred ones (12.00 to 14.30: 0x1B0BC20, 0x23F8E40); 14.40's (0x24390C0,
    // slot 0x69) and 14.50's (0x24334D0) never do.
    UFortControllerComponent_IndicatedActorManagement* const Default = static_cast<UFortControllerComponent_IndicatedActorManagement*>(StaticClass()->GetDefaultObject(false));
    FIndicatedActorInfoArray* const DeferredList = Default ? Default->GetDeferredIndicatedActorList() : nullptr;
    if (!DeferredList || TickComponentOG)
    {
        return;
    }
    TStructArray<FIndicatedActorInfoEntry>& Entries = Default->GetMember_IndicatedActorList().Entries;
    TStructArray<FIndicatedActorInfoEntry>& DeferredEntries = DeferredList->Entries;
    const int32_t EntriesOffset = static_cast<int32_t>(reinterpret_cast<uint8_t*>(&Entries) - reinterpret_cast<uint8_t*>(Default));
    const int32_t DeferredEntriesOffset = static_cast<int32_t>(reinterpret_cast<uint8_t*>(&DeferredEntries) - reinterpret_cast<uint8_t*>(Default));
    void** const VTable = *reinterpret_cast<void***>(Default);
    for (int32_t Index = 0x40; Index < 0x80; ++Index)
    {
        const uintptr_t Function = Finder::Unthunk(reinterpret_cast<uintptr_t>(VTable[Index]));
        if (Function < Finder::TextBegin() || Function >= Finder::TextEnd())
        {
            continue;
        }
        uintptr_t FirstEntries = 0;
        uintptr_t LastEntries = 0;
        uintptr_t FirstDeferred = 0;
        for (const auto& [Begin, End] : Finder::FunctionChunks(Function))
        {
            for (uintptr_t Address = Begin; Address + sizeof(int32_t) <= End; ++Address)
            {
                const int32_t Value = *reinterpret_cast<const int32_t*>(Address);
                if (Value == EntriesOffset)
                {
                    FirstEntries = FirstEntries ? FMath::Min(FirstEntries, Address) : Address;
                    LastEntries = FMath::Max(LastEntries, Address);
                }
                else if (Value == DeferredEntriesOffset)
                {
                    FirstDeferred = FirstDeferred ? FMath::Min(FirstDeferred, Address) : Address;
                }
            }
        }
        if (!FirstEntries || !FirstDeferred)
        {
            continue;
        }
        if (FirstEntries < FirstDeferred && LastEntries < FirstDeferred)
        {
            TickComponentOG = reinterpret_cast<decltype(TickComponentOG)>(VTable[Index]);
            Hooks::SwapVTable(L"UFortControllerComponent_IndicatedActorManagement::TickComponent", VTable, Index, reinterpret_cast<void*>(&TickComponentHK));
            UE_LOG(LogFort, Log, TEXT("Finder: UFortControllerComponent_IndicatedActorManagement::TickComponent (slot 0x%X) no longer shows deferred entries, restored"), Index);
        }
        return;
    }
    UE_LOG(LogFort, Warning, TEXT("Finder: UFortControllerComponent_IndicatedActorManagement::TickComponent not found"));
#endif
}

DEFINE_FUNCTION(UFortControllerComponent_IndicatedActorManagement::execAddActorsToIndicatedList)
{
    // IndicatedActors is a reference parameter: Blueprint bytecode steps a copy of it into the array (a ProcessEvent
    // call, whose out parameters StepExplicitProperty doesn't copy, leaves it empty).
    TArray<AActor*> Z_Param_IndicatedActors;
    P_STACK.StepCompiledIn<UArrayProperty>(&Z_Param_IndicatedActors);
    FStructOnScope Z_Param_IndicatedActorData(FIndicatedActorData::StaticStruct());
    P_STACK.StepCompiledIn<UStructProperty>(Z_Param_IndicatedActorData.GetStructMemory());
    // 12.10 (CL-11883027) adds bool bAddAsUnique. Core's add already replaces an actor's entry of the same type, so the
    // list stays unique either way; the parameter is only stepped.
    static const bool bTakesAddAsUnique = FindStaticFunction_AddActorsToIndicatedList()->FindPropertyByName(FName(L"bAddAsUnique", FNAME_Find)) != nullptr;
    if (bTakesAddAsUnique)
    {
        P_GET_UBOOL(Z_Param_bAddAsUnique);
    }
    // 13.20 (CL-13777676) adds bool bAllowOwningPlayer, read from its name: false leaves a player's own pawn out of what they are shown.
    // BGA_Athena_PurpleMouse_Jumper passes false with every pawn in its blast, its Instigator's among them;
    // GA_ApplyMarkerOnFire, which can mark the shooter, passes a variable (default true). Older builds have no such filter.
    bool bAllowOwningPlayer = true;
    static const bool bTakesAllowOwningPlayer = FindStaticFunction_AddActorsToIndicatedList()->FindPropertyByName(FName(L"bAllowOwningPlayer", FNAME_Find)) != nullptr;
    if (bTakesAllowOwningPlayer)
    {
        P_GET_UBOOL(Z_Param_bAllowOwningPlayer);
        bAllowOwningPlayer = Z_Param_bAllowOwningPlayer;
    }
    // 14.30 (CL-14456520) adds bool bReplaceExistingEntry; Core's add always replaces an actor's entry, so it is only stepped.
    static const bool bTakesReplaceExistingEntry = FindStaticFunction_AddActorsToIndicatedList()->FindPropertyByName(FName(L"bReplaceExistingEntry", FNAME_Find)) != nullptr;
    if (bTakesReplaceExistingEntry)
    {
        P_GET_UBOOL(Z_Param_bReplaceExistingEntry);
    }
    // 16.20 (CL-15987165) adds bool bRefreshExistingEntry; replacing an entry refreshes it too, so it is only stepped.
    static const bool bTakesRefreshExistingEntry = FindStaticFunction_AddActorsToIndicatedList()->FindPropertyByName(FName(L"bRefreshExistingEntry", FNAME_Find)) != nullptr;
    if (bTakesRefreshExistingEntry)
    {
        P_GET_UBOOL(Z_Param_bRefreshExistingEntry);
    }
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortControllerComponent_IndicatedActorManagement*>(Context)->AddActorsToIndicatedList(Z_Param_IndicatedActors, *reinterpret_cast<const FIndicatedActorData*>(Z_Param_IndicatedActorData.GetStructMemory()),
        bAllowOwningPlayer);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortControllerComponent_IndicatedActorManagement::execRemoveActorFromIndicatedList)
{
    P_GET_OBJECT(AActor, Z_Param_IndicatedActor);
    // 12.21 (CL-12353830) drops IndicatedType: 0 then matches every entry, whose IndicatedType reads 0 too.
    static const bool bTakesIndicatedType = FindStaticFunction_RemoveActorFromIndicatedList()->FindPropertyByName(FName(L"IndicatedType", FNAME_Find)) != nullptr;
    uint8_t Z_Param_IndicatedType = 0;
    if (bTakesIndicatedType)
    {
        P_STACK.StepCompiledIn<UByteProperty>(&Z_Param_IndicatedType);
    }
    P_GET_UBOOL(Z_Param_bIncludeSquad);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortControllerComponent_IndicatedActorManagement*>(Context)->RemoveActorFromIndicatedList(Z_Param_IndicatedActor, Z_Param_IndicatedType, Z_Param_bIncludeSquad);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortControllerComponent_IndicatedActorManagement::execRemoveGroupFromIndicatedList)
{
    P_GET_PROPERTY(UStrProperty, Z_Param_GroupIdentifier);
    static const bool bTakesIndicatedType = FindStaticFunction_RemoveGroupFromIndicatedList()->FindPropertyByName(FName(L"IndicatedType", FNAME_Find)) != nullptr;
    uint8_t Z_Param_IndicatedType = 0;
    if (bTakesIndicatedType)
    {
        P_STACK.StepCompiledIn<UByteProperty>(&Z_Param_IndicatedType);
    }
    P_GET_UBOOL(Z_Param_bIncludeSquad);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortControllerComponent_IndicatedActorManagement*>(Context)->RemoveGroupFromIndicatedList(Z_Param_GroupIdentifier, Z_Param_IndicatedType, Z_Param_bIncludeSquad);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortControllerComponent_IndicatedActorManagement::execAddActorsToStenciledList)
{
    // StenciledActors is a reference parameter, stepped into a copy as AddActorsToIndicatedList's.
    TArray<AActor*> Z_Param_StenciledActors;
    P_STACK.StepCompiledIn<UArrayProperty>(&Z_Param_StenciledActors);
    FStructOnScope Z_Param_Data(FStenciledActorData::StaticStruct());
    P_STACK.StepCompiledIn<UStructProperty>(Z_Param_Data.GetStructMemory());
    // Core's add already replaces an actor's entry, so the list stays unique either way.
    P_GET_UBOOL(Z_Param_bAddAsUnique);
    static const bool bTakesReplaceExistingEntry = FindStaticFunction_AddActorsToStenciledList()->FindPropertyByName(FName(L"bReplaceExistingEntry", FNAME_Find)) != nullptr;
    if (bTakesReplaceExistingEntry)
    {
        P_GET_UBOOL(Z_Param_bReplaceExistingEntry);
    }
    static const bool bTakesRefreshExistingEntry = FindStaticFunction_AddActorsToStenciledList()->FindPropertyByName(FName(L"bRefreshExistingEntry", FNAME_Find)) != nullptr;
    if (bTakesRefreshExistingEntry)
    {
        P_GET_UBOOL(Z_Param_bRefreshExistingEntry);
    }
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortControllerComponent_IndicatedActorManagement*>(Context)->AddActorsToStenciledList(Z_Param_StenciledActors, *reinterpret_cast<const FStenciledActorData*>(Z_Param_Data.GetStructMemory()));
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortControllerComponent_IndicatedActorManagement::execRemoveActorFromStenciledList)
{
    P_GET_OBJECT(AActor, Z_Param_StenciledActor);
    P_GET_UBOOL(Z_Param_bIncludeSquad);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortControllerComponent_IndicatedActorManagement*>(Context)->RemoveActorFromStenciledList(Z_Param_StenciledActor, Z_Param_bIncludeSquad);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortControllerComponent_IndicatedActorManagement::execRemoveGroupFromStenciledList)
{
    P_GET_PROPERTY(UStrProperty, Z_Param_GroupIdentifier);
    P_GET_UBOOL(Z_Param_bIncludeSquad);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortControllerComponent_IndicatedActorManagement*>(Context)->RemoveGroupFromStenciledList(Z_Param_GroupIdentifier, Z_Param_bIncludeSquad);
    P_NATIVE_END;
}

void UFortControllerComponent_IndicatedActorManagement::HookNatives()
{
    HookStenciledNatives();
    // The three are stripped together. Add's stripped body only frees its array copy, which no stub check knows, so
    // RemoveActorFromIndicatedList's exec, which ends in the shared empty function, stands for all three.
    UFunction* RemoveActor = StaticClass() ? FindStaticFunction_RemoveActorFromIndicatedList() : nullptr;
    UFunction* RemoveGroup = RemoveActor ? FindStaticFunction_RemoveGroupFromIndicatedList() : nullptr;
    UFunction* AddActors = RemoveGroup ? FindStaticFunction_AddActorsToIndicatedList() : nullptr;
    if (!AddActors || !FIndicatedActorInfoArray::StaticStruct() || !FIndicatedActorData::StaticStruct())
    {
        return;
    }
    if (!Finder::ExecRunsStub(RemoveActor))
    {
        UE_LOG(LogFort, Log, TEXT("Finder: UFortControllerComponent_IndicatedActorManagement's natives are intact in this build"));
        return;
    }
    AddActors->SetNativeFunc(&execAddActorsToIndicatedList);
    RemoveActor->SetNativeFunc(&execRemoveActorFromIndicatedList);
    RemoveGroup->SetNativeFunc(&execRemoveGroupFromIndicatedList);
    HookTickComponent();
    const UFortControllerComponent_IndicatedActorManagement* Default = static_cast<const UFortControllerComponent_IndicatedActorManagement*>(StaticClass()->GetDefaultObject());
    UE_LOG(LogFort, Log, TEXT("Hook UFortControllerComponent_IndicatedActorManagement: AddActorsToIndicatedList, RemoveActorFromIndicatedList, RemoveGroupFromIndicatedList natives%s"),
        Default && Default->GetDeferredIndicatedActorList() ? L"" : L" (no deferred list: every entry starts at once)");
}

void UFortControllerComponent_IndicatedActorManagement::HookStenciledNatives()
{
    // 12.20+. Stripped together; RemoveActorFromStenciledList's exec, the shared stub, stands for the three.
    UFunction* RemoveActor = StaticClass() && HasStenciledActorList() ? FindStaticFunction_RemoveActorFromStenciledList() : nullptr;
    UFunction* RemoveGroup = RemoveActor ? FindStaticFunction_RemoveGroupFromStenciledList() : nullptr;
    UFunction* AddActors = RemoveGroup ? FindStaticFunction_AddActorsToStenciledList() : nullptr;
    if (!AddActors || !FStenciledActorInfoArray::StaticStruct() || !FStenciledActorData::StaticStruct())
    {
        return;
    }
    if (!Finder::ExecRunsStub(RemoveActor))
    {
        UE_LOG(LogFort, Log, TEXT("Finder: UFortControllerComponent_IndicatedActorManagement's stenciled natives are intact in this build"));
        return;
    }
    AddActors->SetNativeFunc(&execAddActorsToStenciledList);
    RemoveActor->SetNativeFunc(&execRemoveActorFromStenciledList);
    RemoveGroup->SetNativeFunc(&execRemoveGroupFromStenciledList);
    const UFortControllerComponent_IndicatedActorManagement* Default = static_cast<const UFortControllerComponent_IndicatedActorManagement*>(StaticClass()->GetDefaultObject());
    UE_LOG(LogFort, Log, TEXT("Hook UFortControllerComponent_IndicatedActorManagement: AddActorsToStenciledList, RemoveActorFromStenciledList, RemoveGroupFromStenciledList natives%s"),
        Default && Default->GetDeferredStenciledActorList() ? L"" : L" (no deferred list: every entry starts at once)");
}
