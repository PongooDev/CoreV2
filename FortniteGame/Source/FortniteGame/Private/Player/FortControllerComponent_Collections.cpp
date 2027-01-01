#include "pch.h"
#include "Player/FortControllerComponent_Collections.h"
#include "Athena/AI/FortAthenaAIBotController.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPoiVolume.h"
#include "BackendRequest.h"
#include "Containers/Map.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortAssetManager.h"
#include "FortGameData.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerState.h"
#include "GameplayTagContainer.h"
#include "Hooks.h"
#include "Items/FortCollectionData.h"
#include "Items/FortItem.h"
#include "Items/FortItemVariantData.h"
#include "Items/FortTandemCharacterData.h"
#include "Kismet/GameplayStatics.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "McpProfile.h"
#include "Misc/Guid.h"
#include "Online/FortMcpProfileAthena.h"
#include "Online/NotForLicensees/FortMcpConfig.h"
#include "Packed.h"
#include "Player/FortPlayerController.h"
#include "Quests/FortQuestManager.h"
#include "Serialization/JsonWriter.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/StructOnScope.h"
#include "UObject/UObjectIterator.h"
#include "UObject/WeakObjectPtr.h"

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);

namespace
{
    // One kind in a player's collection, as the match has it.
    struct FCollectedVariant
    {
        TArray<FString> ContextTags;
        float Length = 0.0f;
        float Weight = 0.0f;
        // A character's, whose ContextTags are the places it was met at.
        bool bCharacter = false;
        bool bMetInMatch = false;
        int32_t QuestsGiven = 0;
        int32_t QuestsCompleted = 0;
        int32_t Count = 0;
        EFortCollectedState SeenState{};
        // Added in the match, and whether the profile has to hear of the kind.
        int32_t PendingCount = 0;
        bool bPending = false;
    };

    // Epic's component has no reflected member for its pending catches. Collected starts as the player's profile has it;
    // without bProfileRead it has the match's catches alone, until the profile is there.
    struct FPlayerCollection
    {
        FWeakObjectPtr Component;
        TMap<FString, FCollectedVariant> Collected;
        bool bProfileRead = false;
    };
}

static TArray<FPlayerCollection> PlayerCollections;

static FString FishPropertiesJson(float Length, float Weight)
{
    return FString::Printf(TEXT("{\"length\":%.3f,\"weight\":%.3f}"), Length, Weight);
}

static FString PropertiesJson(const FCollectedVariant& Collected)
{
    return Collected.bCharacter ? FString::Printf(TEXT("{\"questsGiven\":%d,\"questsCompleted\":%d}"), Collected.QuestsGiven, Collected.QuestsCompleted) : FishPropertiesJson(Collected.Length, Collected.Weight);
}

static const wchar_t* ItemTypeOf(const FCollectedVariant& Collected)
{
    return Collected.bCharacter ? UFortMcpCollectableCharacter::ItemType : UFortMcpCollectableFish::ItemType;
}

static FString SpeciesOf(const FString& Variant, const FCollectedVariant& Collected)
{
    return Collected.bCharacter ? UFortMcpCollectableCharacter::SpeciesOf(Variant) : UFortMcpCollectableFish::SpeciesOf(Variant);
}

// Up to 14.40 the controller copies the profile from the player's registration. 14.50 (CL-14643651) and 14.60 (CL-14786821) have
// no CollectionsMcpProfile, only the registration's: UFortRegisteredPlayerInfo +0x110, which 14.60's 0x271C110 fills as the
// player registers, where the game state has bFishingCollectionEnabled.
static const UMcpProfile* CollectionsProfileOf(const AFortPlayerController* Controller)
{
    const UMcpProfile* const Profile = Controller && AFortPlayerController::HasCollectionsMcpProfile() ? static_cast<UMcpProfile*>(Controller->CollectionsMcpProfile) : nullptr;
    const UFortRegisteredPlayerInfo* const PlayerInfo = !Profile && Controller ? static_cast<UFortRegisteredPlayerInfo*>(Controller->MyPlayerInfo) : nullptr;
    return PlayerInfo ? static_cast<UMcpProfile*>(PlayerInfo->CollectionsProfile) : Profile;
}

static bool ReadProfile(const UMcpProfile* Profile, TMap<FString, FCollectedVariant>& OutCollected)
{
    // A server's profile is at revision 0 until its query is answered.
    if (!Profile || Profile->ProfileRevision <= 0)
    {
        return false;
    }
    // The profile makes its items with itself as their outer.
    for (TObjectIterator<UFortMcpCollectionBase> It; It; ++It)
    {
        if (It->GetOuter() != Profile)
        {
            continue;
        }
        const bool bCharacter = UFortMcpCollectableCharacter::StaticClass() && It->IsA<UFortMcpCollectableCharacter>();
        const TStructArray<FFortMcpCollectedItemProperties>& Collected = It->Collected;
        for (int32_t Index = 0; Index < Collected.Num(); ++Index)
        {
            const FFortMcpCollectedItemProperties& Item = Collected[Index];
            const FJsonObject* const Properties = static_cast<const FJsonObjectWrapper&>(Item.Properties).JsonObject.Get();
            double Length = 0.0;
            double Weight = 0.0;
            double QuestsGiven = 0.0;
            double QuestsCompleted = 0.0;
            if (Properties && bCharacter)
            {
                Properties->TryGetNumberField(L"questsGiven", QuestsGiven);
                Properties->TryGetNumberField(L"questsCompleted", QuestsCompleted);
            }
            else if (Properties)
            {
                Properties->TryGetNumberField(L"length", Length);
                Properties->TryGetNumberField(L"weight", Weight);
            }
            FCollectedVariant& Variant = OutCollected.FindOrAdd(Item.VariantTag);
            Variant.ContextTags = Item.ContextTags;
            Variant.Length = static_cast<float>(Length);
            Variant.Weight = static_cast<float>(Weight);
            Variant.bCharacter = bCharacter;
            Variant.QuestsGiven = static_cast<int32_t>(QuestsGiven);
            Variant.QuestsCompleted = static_cast<int32_t>(QuestsCompleted);
            Variant.Count = Item.Count;
            Variant.SeenState = Item.SeenState;
        }
    }
    return true;
}

// Reads the profile into the player's collection. What the match added before the profile was there is added to it.
static void ReadProfile(FPlayerCollection& Collection, const AFortPlayerController* Controller)
{
    TMap<FString, FCollectedVariant> Saved;
    if (Collection.bProfileRead || !ReadProfile(CollectionsProfileOf(Controller), Saved))
    {
        return;
    }
    Collection.bProfileRead = true;
    for (const TPair<FString, FCollectedVariant>& Entry : Saved)
    {
        const FCollectedVariant& Before = Entry.Value;
        FCollectedVariant& Collected = Collection.Collected.FindOrAdd(Entry.Key);
        if (Collected.Count <= 0)
        {
            Collected = Before;
            continue;
        }
        Collected.Count += Before.Count;
        if (Collected.bCharacter)
        {
            for (const FString& Place : Before.ContextTags)
            {
                Collected.ContextTags.AddUnique(Place);
            }
            Collected.QuestsGiven += Before.QuestsGiven;
            Collected.QuestsCompleted += Before.QuestsCompleted;
            // Nothing new, if every place of the match was held.
            Collected.SeenState = Collected.ContextTags.Num() == Before.ContextTags.Num() ? Before.SeenState : Collected.SeenState;
            continue;
        }
        const bool bSeen = Collected.SeenState == EFortCollectedState::GetCollected();
        if (Before.Length >= Collected.Length)
        {
            Collected.ContextTags = Before.ContextTags;
            Collected.Length = Before.Length;
            Collected.Weight = Before.Weight;
            Collected.SeenState = bSeen ? Collected.SeenState : Before.SeenState;
        }
        else if (!bSeen && Before.SeenState != EFortCollectedState::GetNewlyCollected())
        {
            Collected.SeenState = EFortCollectedState::GetNewBest();
        }
    }
    UE_LOG(LogFort, Log, TEXT("Fishing Collection: %s's profile has %d kind(s) of fish%s"), *Controller->GetName(), Saved.Num(),
        UFortMcpCollectableCharacter::StaticClass() ? L" and characters" : L"");
}

static FPlayerCollection& CollectionOf(const UFortControllerComponent_Collections* Component)
{
    const AFortPlayerController* const Controller = Cast<AFortPlayerController>(Component->GetOwner());
    const FWeakObjectPtr WeakComponent(Component);
    for (int32_t Index = PlayerCollections.Num() - 1; Index >= 0; --Index)
    {
        if (PlayerCollections[Index].Component == WeakComponent)
        {
            ReadProfile(PlayerCollections[Index], Controller);
            return PlayerCollections[Index];
        }
        if (!PlayerCollections[Index].Component.Get())
        {
            PlayerCollections.RemoveAtSwap(Index);
        }
    }
    FPlayerCollection& Added = PlayerCollections[PlayerCollections.Add(FPlayerCollection{ WeakComponent })];
    ReadProfile(Added, Controller);
    return Added;
}

#if WITH_SERVER_CODE
// The build's collections: the game data's up to 14.60, the player's season's from 15.00 (CL-14835335).
static UFortCollectionsDataTable* GetCollectionsDataTable(const AFortPlayerController* Controller)
{
    UFortCollectionsDataTable* Table = nullptr;
    if (UFortGameData::HasCollectionsDataTable())
    {
        const UFortGameData* const GameData = UFortAssetManager::Get().GetGameData();
        Table = GameData ? GameData->CollectionsDataTable.LoadSynchronous() : nullptr;
    }
    else if (UAthenaSeasonItemDefinition::HasCollectionsDataTable())
    {
        const UFortMcpProfileAthena* const Profile = Controller && AFortPlayerController::HasAthenaProfile() ? Cast<UFortMcpProfileAthena>(static_cast<UObject*>(Controller->AthenaProfile)) : nullptr;
        const UAthenaSeasonItemDefinition* const Season = Profile ? Profile->GetActiveSeasonDefinition() : nullptr;
        Table = Season ? Season->CollectionsDataTable.LoadSynchronous() : nullptr;
    }
    static bool bWarned = false;
    if (!Table && !bWarned)
    {
        bWarned = true;
        UE_LOG(LogFort, Warning, TEXT("Fishing Collection: this build's collections weren't found (the game data %s, the player's season %s): none can be completed, and no character is added"),
            UFortGameData::HasCollectionsDataTable() ? L"has them" : L"hasn't them", UAthenaSeasonItemDefinition::HasCollectionsDataTable() ? L"has them" : L"hasn't them");
    }
    return Table;
}
#endif

bool UFortControllerComponent_Collections::ReportsCatches()
{
    const UFunction* const Function = FindStaticFunction_OnFishCollected();
    return Function && Function->FindPropertyByName(FName(L"OutNewSeenState", FNAME_Find)) && AFortPlayerController::HasCollectionsComponent();
}

UFortControllerComponent_Collections* UFortControllerComponent_Collections::Get(const AFortPlayerController* Controller)
{
    static const bool bReportsCatches = ReportsCatches();
    return bReportsCatches && Controller ? static_cast<UFortControllerComponent_Collections*>(Controller->CollectionsComponent) : nullptr;
}

void UFortControllerComponent_Collections::OnFishCollected(const FFortItemEntry& ItemEntry, const FFortMcpCollectedFishProperties& FishProperties, FGameplayTag& OutFishCollectionTag, FGameplayTag& OutAnalyticsTag,
    EFortCollectedState& OutNewSeenState)
{
#if WITH_SERVER_CODE
    AFortPlayerController* const Controller = Cast<AFortPlayerController>(GetOwner());
    const UWorld* const World = Controller ? Controller->GetWorld() : nullptr;
    const AFortGameStateAthena* const GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    const UFortItemDefToItemVariantDataMapping* const VariantMapping = UFortItemDefToItemVariantDataMapping::Get();
    const FFortVariantData* const Variant = VariantMapping ? VariantMapping->FindVariant(ItemEntry) : nullptr;
    if (!GameState || !Variant)
    {
        return;
    }
    OutFishCollectionTag = Variant->CollectionTag;
    OutAnalyticsTag = Variant->AnalyticsTag;
    if (!AFortGameStateAthena::HasFishingCollectionEnabled() || !GameState->bFishingCollectionEnabled)
    {
        return;
    }
    // Best guess: a catch's context is where the player stands.
    const AActor* const Pawn = reinterpret_cast<const AActor*>(Controller->GetPawn());
    OutNewSeenState = UFortMcpCollectableFish::AddToPlayerCollection(Controller, OutFishCollectionTag, FishProperties,
        Pawn ? GameState->GetPoiGridTagsForLocation(Pawn->GetTransform().Translation) : FGameplayTagContainer());
    SendCollectionStatEvent(OutFishCollectionTag);
    UE_LOG(LogFort, Log, TEXT("Fishing Collection: %s caught %s, length %.2f: %s"), *Controller->GetName(), *OutFishCollectionTag.TagName.ToString(), static_cast<float>(FishProperties.Length), *OutNewSeenState.ToString());
#endif
}

// 14.20 (CL-14354056) adds the stat event AthenaCollection and Quest.Metadata.AthenaCompletedCollection for the Fishy punch
// card (Quest_PunchCard_FishCollection_01), and nothing in the build sends it. Best guess: with a catch, once the player has
// every entry of its collection; a finished quest ignores the later ones. The catch's own tag is the source's Fish.
void UFortControllerComponent_Collections::SendCollectionStatEvent(const FGameplayTag& Variant)
{
#if WITH_SERVER_CODE
    static const uint8_t AthenaCollection = EFortQuestObjectiveStatEvent::StaticEnumInfo().FindValue(L"AthenaCollection");
    const FGameplayTag CompletedCollection{ FName(L"Quest.Metadata.AthenaCompletedCollection", FNAME_Find) };
    if (AthenaCollection == Reflection::InvalidEnumValue || CompletedCollection.TagName.IsNone())
    {
        return;
    }
    const AFortPlayerController* const Controller = Cast<AFortPlayerController>(GetOwner());
    UFortRegisteredPlayerInfo* const PlayerInfo = Controller ? static_cast<UFortRegisteredPlayerInfo*>(Controller->MyPlayerInfo) : nullptr;
    UFortQuestManager* const QuestManager = PlayerInfo ? PlayerInfo->GetAthenaQuestManager() : nullptr;
    UFortCollectionsDataTable* const Table = QuestManager ? GetCollectionsDataTable(Controller) : nullptr;
    if (!Table)
    {
        return;
    }
    const TMap<FString, FCollectedVariant>& Collected = CollectionOf(this).Collected;
    const TStructArray<FFortCollectionDataMapping>& Collections = Table->Collections;
    for (int32_t Index = 0; Index < Collections.Num(); ++Index)
    {
        const UFortCollectionData* const Collection = Collections[Index].Collection.LoadSynchronous();
        if (!Collection)
        {
            continue;
        }
        const TArray<UFortCollectionDataEntry*>& Entries = Collection->Entries;
        bool bHasVariant = false;
        int32_t Missing = 0;
        for (const UFortCollectionDataEntry* const Entry : Entries)
        {
            if (!Entry)
            {
                continue;
            }
            const FGameplayTag EntryTag = UFortCollectionDataEntry::HasEntryTag() ? Entry->EntryTag
                : UFortCollectionDataEntryFish::StaticClass() && Entry->IsA<UFortCollectionDataEntryFish>() ? static_cast<const UFortCollectionDataEntryFish*>(Entry)->EntryTag : FGameplayTag();
            const FCollectedVariant* const Kind = Collected.Find(EntryTag.TagName.ToString());
            bHasVariant |= EntryTag.TagName == Variant.TagName;
            Missing += Kind && Kind->Count > 0 ? 0 : 1;
        }
        if (!bHasVariant || Missing > 0)
        {
            continue;
        }
        FGameplayTagContainer SourceTags;
        FGameplayTagContainer ContextTags;
        QuestManager->GetSourceAndContextTags(SourceTags, ContextTags);
        SourceTags.AddTag(CompletedCollection);
        SourceTags.AddTag(Variant);
        QuestManager->SendStatEvent(EFortQuestObjectiveStatEvent{ AthenaCollection }, nullptr, FGameplayTagContainer(), SourceTags, ContextTags, 1, false);
        UE_LOG(LogFort, Log, TEXT("Fishing Collection: %s has all %d kinds"), *Controller->GetName(), Entries.Num());
        return;
    }
#endif
}

#if WITH_SERVER_CODE
static void SendCharacterToClient(AFortPlayerController* Controller, const FString& Variant, const FCollectedVariant& Collected, EFortCollectedVariantClientUpdate UpdateKind)
{
    if (!Controller)
    {
        return;
    }
    FStructOnScope Update(FFortMcpCollectedItemProperties::StaticStruct());
    FFortMcpCollectedItemProperties& Properties = *reinterpret_cast<FFortMcpCollectedItemProperties*>(Update.GetStructMemory());
    Properties.VariantTag = Variant;
    Properties.ContextTags = Collected.ContextTags;
    static_cast<FJsonObjectWrapper&>(Properties.Properties).JsonString = PropertiesJson(Collected);
    Properties.SeenState = Collected.SeenState;
    Properties.Count = Collected.Count;
    Controller->UpdateClientCollection(ItemTypeOf(Collected), SpeciesOf(Variant, Collected), Properties, UpdateKind);
}
#endif

EFortCollectedState UFortControllerComponent_Collections::AddCollected(const FString& Variant, const TArray<FString>& ContextTags, const FFortMcpCollectedFishProperties& Props)
{
#if WITH_SERVER_CODE
    FCollectedVariant& Collected = CollectionOf(this).Collected.FindOrAdd(Variant);
    const bool bNew = Collected.Count <= 0;
    const bool bBest = bNew || Props.Length > Collected.Length;
    ++Collected.Count;
    ++Collected.PendingCount;
    Collected.bPending = true;
    if (bBest)
    {
        Collected.ContextTags = ContextTags;
        Collected.Length = Props.Length;
        Collected.Weight = Props.Weight;
        // One the player hasn't looked at yet stays new.
        if (bNew || Collected.SeenState != EFortCollectedState::GetNewlyCollected())
        {
            Collected.SeenState = bNew ? EFortCollectedState::GetNewlyCollected() : EFortCollectedState::GetNewBest();
        }
    }

    if (AFortPlayerController* const Controller = Cast<AFortPlayerController>(GetOwner()))
    {
        FStructOnScope Update(FFortMcpCollectedItemProperties::StaticStruct());
        FFortMcpCollectedItemProperties& Properties = *reinterpret_cast<FFortMcpCollectedItemProperties*>(Update.GetStructMemory());
        // The catch itself, not the kind's best. 14.40 (CL-14550713): the client's profile takes only the count from a
        // CollectedCount (0x28EE760), and the catch's popup shows this length unless the state is NewBest or NewRecord
        // (0x566B610): then it shows the profile's best as a "Personal Best!", which a smaller catch isn't.
        Properties.VariantTag = Variant;
        Properties.ContextTags = ContextTags;
        static_cast<FJsonObjectWrapper&>(Properties.Properties).JsonString = FishPropertiesJson(Props.Length, Props.Weight);
        Properties.SeenState = bBest ? Collected.SeenState : EFortCollectedState::GetCollected();
        Properties.Count = Collected.Count;
        Controller->UpdateClientCollection(UFortMcpCollectableFish::ItemType, UFortMcpCollectableFish::SpeciesOf(Variant), Properties, bNew ? EFortCollectedVariantClientUpdate::GetNewVariant()
            : bBest ? EFortCollectedVariantClientUpdate::GetImprovement() : EFortCollectedVariantClientUpdate::GetCollectedCount());
    }
    return bNew ? EFortCollectedState::GetNewlyCollected() : bBest ? EFortCollectedState::GetNewBest() : EFortCollectedState::GetCollected();
#else
    return EFortCollectedState::GetUnknown();
#endif
}

void UFortControllerComponent_Collections::MarkSeen(const FString& Variant)
{
#if WITH_SERVER_CODE
    FCollectedVariant* const Collected = CollectionOf(this).Collected.Find(Variant);
    if (Collected && Collected->bCharacter)
    {
        // As the client's own (15.00 0x29111D0): one met at every place it is listed at is Complete.
        const bool bComplete = Collected->SeenState == EFortCollectedState::GetNewlyCompleted();
        if (bComplete || Collected->SeenState == EFortCollectedState::GetNewLocation())
        {
            Collected->SeenState = bComplete ? EFortCollectedState::GetComplete() : EFortCollectedState::GetCollected();
            Collected->bPending = true;
        }
        return;
    }
    if (Collected && Collected->Count > 0 && Collected->SeenState != EFortCollectedState::GetCollected())
    {
        Collected->SeenState = EFortCollectedState::GetCollected();
        Collected->bPending = true;
    }
#endif
}

#if WITH_SERVER_CODE
struct FListedCharacter
{
    FGameplayTag Tag;
    TWeakObjectPtr<UFortTandemCharacterData> Data;
};

// The season's characters, listed by the first FindCharacterData.
static TArray<FListedCharacter> SeasonCharacters;
#endif

const UFortTandemCharacterData* UFortControllerComponent_Collections::FindCharacterData(const FGameplayTag& Character) const
{
#if WITH_SERVER_CODE
    // Epic's looks through every loaded UFortTandemCharacterData (0x2F1BA70), once a talk. Core's asks at each hit too, and The
    // Mandalorian's data, which nothing on a server loads, is only in the collection: so its list is kept.
    const auto IsCharacter = [&Character](const FListedCharacter& Listed) { return Listed.Tag == Character; };
    const FListedCharacter* const Known = SeasonCharacters.FindByPredicate(IsCharacter);
    const UFortTandemCharacterData* const KnownData = Known ? Known->Data.Get() : nullptr;
    if (KnownData || (SeasonCharacters.Num() > 0 && !Known) || !UFortTandemCharacterData::StaticClass() || !UFortCollectionDataEntryCharacter::StaticClass())
    {
        return KnownData;
    }
    SeasonCharacters.Empty();
    UFortCollectionsDataTable* const Table = GetCollectionsDataTable(Cast<AFortPlayerController>(GetOwner()));
    if (!Table)
    {
        return nullptr;
    }
    const int32_t NumCollections = static_cast<const TStructArray<FFortCollectionDataMapping>&>(Table->Collections).Num();
    for (int32_t Index = 0; Index < NumCollections; ++Index)
    {
        const UFortCollectionData* const Collection = static_cast<const TStructArray<FFortCollectionDataMapping>&>(Table->Collections)[Index].Collection.LoadSynchronous();
        const TArray<UFortCollectionDataEntry*> Entries = Collection ? static_cast<const TArray<UFortCollectionDataEntry*>&>(Collection->Entries) : TArray<UFortCollectionDataEntry*>();
        for (UFortCollectionDataEntry* const Entry : Entries)
        {
            UFortTandemCharacterData* const Data = Entry && Entry->IsA<UFortCollectionDataEntryCharacter>() ? static_cast<UFortCollectionDataEntryCharacter*>(Entry)->CharacterData.LoadSynchronous() : nullptr;
            if (Data)
            {
                SeasonCharacters.Add({ Data->GameplayTag, Data });
            }
        }
    }
    UE_LOG(LogFort, Log, TEXT("Character Collection: %d characters"), SeasonCharacters.Num());
    const FListedCharacter* const Loaded = SeasonCharacters.FindByPredicate(IsCharacter);
    return Loaded ? Loaded->Data.Get() : nullptr;
#else
    return nullptr;
#endif
}

int32_t UFortControllerComponent_Collections::CountCharacters(int32_t& OutMet) const
{
    OutMet = 0;
#if WITH_SERVER_CODE
    // Loads the list.
    FindCharacterData(FGameplayTag());
    for (const TPair<FString, FCollectedVariant>& Collected : CollectionOf(this).Collected)
    {
        OutMet += Collected.Value.bCharacter && Collected.Value.Count > 0 ? 1 : 0;
    }
    return SeasonCharacters.Num();
#else
    return 0;
#endif
}

#if WITH_SERVER_CODE
// The places of a character's list it stands at. A character walks its path, and Core's volumes are boxes round the places
// (AFortPoiVolume::RestorePoiVolumes), so one a little outside all of them is at the nearest.
static FGameplayTagContainer PlacesOfCharacter(const AFortGameStateAthena* GameState, const UFortTandemCharacterData* Character, const FVector& Location)
{
    const FGameplayTagContainer& Listed = Character->POILocations;
    FGameplayTagContainer Places;
    for (const FGameplayTag& Tag : GameState->GetPoiGridTagsForLocation(Location).GameplayTags)
    {
        if (Listed.GameplayTags.Contains(Tag))
        {
            Places.AddTag(Tag);
        }
    }
    if (Places.Num() > 0)
    {
        return Places;
    }
    float NearestSquared = FMath::Square(5000.0f);
    for (AActor* const Actor : UGameplayStatics::GetAllActorsOfClass(GameState, AFortPoiVolume::StaticClass()))
    {
        const AFortPoiVolume* const Volume = static_cast<const AFortPoiVolume*>(Actor);
        const FGameplayTagContainer& VolumeTags = Volume->LocationTags;
        const FGameplayTag* const Tag = VolumeTags.GameplayTags.FindByPredicate([&Listed](const FGameplayTag& VolumeTag) { return Listed.GameplayTags.Contains(VolumeTag); });
        const FBox Box = Tag ? Volume->GetShapeBox() : FBox();
        if (!Tag || !Box.IsValid)
        {
            continue;
        }
        const float X = FMath::Max(FMath::Max(Box.Min.X - Location.X, Location.X - Box.Max.X), 0.0f);
        const float Y = FMath::Max(FMath::Max(Box.Min.Y - Location.Y, Location.Y - Box.Max.Y), 0.0f);
        if (X * X + Y * Y < NearestSquared)
        {
            NearestSquared = X * X + Y * Y;
            Places = FGameplayTagContainer();
            Places.AddTag(*Tag);
        }
    }
    return Places;
}
#endif

bool UFortControllerComponent_Collections::HasMetCharacter(const FGameplayTag& Character) const
{
#if WITH_SERVER_CODE
    const FCollectedVariant* const Collected = CollectionOf(this).Collected.Find(Character.TagName.ToString());
    return Collected && Collected->Count > 0;
#else
    return false;
#endif
}

void UFortControllerComponent_Collections::OnCharacterEncountered(const FGameplayTag& Character, const AActor* Actor, ECharacterEncounterType EncounterType)
{
#if WITH_SERVER_CODE
    AFortPlayerController* const Controller = Cast<AFortPlayerController>(GetOwner());
    const UWorld* const World = Controller ? Controller->GetWorld() : nullptr;
    const AFortGameStateAthena* const GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    if (!GameState || !Actor || !AFortGameStateAthena::HasCharacterCollectionEnabled() || !GameState->bCharacterCollectionEnabled)
    {
        return;
    }
    const UFortTandemCharacterData* const Data = FindCharacterData(Character);
    if (!Data)
    {
        return;
    }
    const EFortCollectedState NewState = UFortMcpCollectableCharacter::AddToPlayerCollection(Controller, Character, PlacesOfCharacter(GameState, Data, Actor->GetTransform().Translation), EncounterType);
    if (NewState != EFortCollectedState::GetUnknown())
    {
        UE_LOG(LogFort, Log, TEXT("Character Collection: %s met %s: %s"), *Controller->GetName(), *Character.TagName.ToString(), *NewState.ToString());
    }
#endif
}

void UFortControllerComponent_Collections::OnActorAttacked(AActor* Actor)
{
#if WITH_SERVER_CODE
    if (!Actor || !AFortGameStateAthena::HasCharacterCollectionEnabled() || !UFortTandemCharacterData::StaticClass())
    {
        return;
    }
    // A character's pawn owns its spawner data's tag (UFortAthenaAISpawnerDataComponent_AbilitySystem's LooseTagsToApplyToPawn), The
    // Mandalorian's too, who can't be talked to.
    FGameplayTagContainer Tags;
    UFortQuestManager::AppendOwnedGameplayTags(reinterpret_cast<UObject*>(Actor), Tags);
    for (const FGameplayTag& Tag : Tags.GameplayTags)
    {
        const FString Variant = Tag.TagName.ToString();
        if (!Variant.StartsWith(L"AISpawnerData.") || !FindCharacterData(Tag))
        {
            continue;
        }
        // Once a match: it doesn't move to another of its places.
        const FCollectedVariant* const Collected = CollectionOf(this).Collected.Find(Variant);
        if (!Collected || !Collected->bMetInMatch)
        {
            OnCharacterEncountered(Tag, Actor, ECharacterEncounterType::GetAttack());
        }
    }
#endif
}

// The changes and the states as the client's profile has them (15.00 0x28F7610, 0x2920390): a character is new at each new place, and
// complete with all of them.
EFortCollectedState UFortControllerComponent_Collections::AddMetCharacter(const FString& Variant, const TArray<FString>& Places, int32_t NumListed, bool bAttack)
{
#if WITH_SERVER_CODE
    TMap<FString, FCollectedVariant>& Characters = CollectionOf(this).Collected;
    const FCollectedVariant* const Before = Characters.Find(Variant);
    const auto IsNewPlace = [Before](const FString& Place) { return !Before || !Before->ContextTags.ContainsByPredicate([&Place](const FString& Held) { return Held.Equals(Place, ESearchCase::IgnoreCase); }); };
    const bool bNewPlace = Places.ContainsByPredicate(IsNewPlace);
    const bool bNew = !Before || Before->Count <= 0;
    if ((bAttack && !bNewPlace) || (Before && Before->bMetInMatch && !bNewPlace))
    {
        return EFortCollectedState::GetUnknown();
    }
    TArray<FString> NewPlaces;
    for (const FString& Place : Places)
    {
        if (IsNewPlace(Place))
        {
            NewPlaces.Add(Place);
        }
    }

    FCollectedVariant& Collected = Characters.FindOrAdd(Variant);
    Collected.bCharacter = true;
    Collected.ContextTags.Append(NewPlaces);
    // Counted once a match, however often they talk.
    if (!Collected.bMetInMatch)
    {
        Collected.bMetInMatch = true;
        ++Collected.Count;
        ++Collected.PendingCount;
    }
    Collected.bPending = true;
    if (!bNew && !bNewPlace)
    {
        return EFortCollectedState::GetCollected();
    }
    Collected.SeenState = Collected.ContextTags.Num() >= NumListed ? EFortCollectedState::GetNewlyCompleted() : EFortCollectedState::GetNewLocation();
    SendCharacterToClient(Cast<AFortPlayerController>(GetOwner()), Variant, Collected, bNew ? EFortCollectedVariantClientUpdate::GetNewVariant() : EFortCollectedVariantClientUpdate::GetImprovement());
    return Collected.SeenState;
#else
    return EFortCollectedState::GetUnknown();
#endif
}

int32_t UFortControllerComponent_Collections::AddMatchingCharacters(const FString& TagMatch)
{
#if WITH_SERVER_CODE
    // Lists the characters.
    FindCharacterData(FGameplayTag());
    int32_t NumCharacters = 0;
    for (const FListedCharacter& Listed : SeasonCharacters)
    {
        const UFortTandemCharacterData* const Data = Listed.Data.Get();
        if (Data && Listed.Tag.TagName.ToString().Contains(TagMatch))
        {
            UFortMcpCollectableCharacter::AddToPlayerCollection(Cast<AFortPlayerController>(GetOwner()), Listed.Tag, Data->POILocations, ECharacterEncounterType::GetConverstation());
            ++NumCharacters;
        }
    }
    return NumCharacters;
#else
    return 0;
#endif
}

void UFortControllerComponent_Collections::AddCharacterQuest(const FString& Variant, bool bCompleted)
{
#if WITH_SERVER_CODE
    // Epic's makes a character the player hasn't met a New one, for a quest a squadmate took. The profile keeps no such one here.
    FCollectedVariant* const Collected = CollectionOf(this).Collected.Find(Variant);
    if (!Collected || !Collected->bCharacter || Collected->Count <= 0)
    {
        return;
    }
    ++(bCompleted ? Collected->QuestsCompleted : Collected->QuestsGiven);
    Collected->bPending = true;
    SendCharacterToClient(Cast<AFortPlayerController>(GetOwner()), Variant, *Collected, EFortCollectedVariantClientUpdate::GetHiddenImprovement());
#endif
}

// Best guess: Epic's server sent the match's catches together (the build's cheats are Collection_FlushPending and
// Collection_FakeMatchEnd) with the profile's own BulkUpdateCollections. Its entries carry their properties as an
// FJsonObject of the engine's, which Core doesn't build, so Core sends the command's request itself.
void UFortControllerComponent_Collections::FlushPending()
{
#if WITH_SERVER_CODE
    const AFortPlayerController* const Controller = Cast<AFortPlayerController>(GetOwner());
    const APlayerState* const PlayerState = Controller ? static_cast<APlayerState*>(Controller->PlayerState) : nullptr;
    const FString AccountId = PlayerState ? PlayerState->UniqueId.ToString() : FString();
    if (!BackendRequest::IsAccountId(AccountId))
    {
        return;
    }
    FPlayerCollection& Collection = CollectionOf(this);
    FString Items;
    int32_t Kinds = 0;
    for (TPair<FString, FCollectedVariant>& Entry : Collection.Collected)
    {
        FCollectedVariant& Collected = Entry.Value;
        if (!Collected.bPending)
        {
            continue;
        }
        FString ContextTags;
        for (const FString& ContextTag : Collected.ContextTags)
        {
            ContextTags += FString::Printf(TEXT("%s\"%s\""), ContextTags.IsEmpty() ? TEXT("") : TEXT(","), *EscapeJsonString(ContextTag));
        }
        Items += FString::Printf(TEXT("%s{\"category\":\"%s:%s\",\"variant\":\"%s\",\"contextTags\":["), Kinds > 0 ? TEXT(",") : TEXT(""), ItemTypeOf(Collected),
            *EscapeJsonString(SpeciesOf(Entry.Key, Collected)), *EscapeJsonString(Entry.Key));
        Items += ContextTags;
        Items += FString::Printf(TEXT("],\"properties\":%s,\"count\":%d"), *PropertiesJson(Collected), Collected.PendingCount);
        // Whether a kind is new isn't known without the profile: the backend tells from its own.
        if (Collection.bProfileRead || Collected.SeenState == EFortCollectedState::GetCollected())
        {
            Items += FString::Printf(TEXT(",\"seenState\":\"%s\""), *Collected.SeenState.ToString());
        }
        Items += L"}";
        Collected.PendingCount = 0;
        Collected.bPending = false;
        ++Kinds;
    }
    if (Kinds == 0)
    {
        return;
    }
    UE_LOG(LogFort, Log, TEXT("Fishing Collection: %s's match is over, %d kind(s) of fish%s go to the profile%s"), *Controller->GetName(), Kinds, UFortMcpCollectableCharacter::StaticClass() ? L" and characters" : L"",
        Collection.bProfileRead ? L"" : L", which the server hadn't read");
    // The catches add up in the profile: the backend counts a reportId once, however often it is sent.
    const FGuid Id = FGuid::NewGuid();
    AFortGameModeAthena::SendPlayerProgress(TEXT("The match's catches"), FString::Printf(TEXT("/fortnite/api/game/v2/profile/%s/dedicated_server/BulkUpdateCollections?profileId=collections&rvn=-1"), *AccountId),
        FString::Printf(TEXT("{\"build\":%u,\"reportId\":\"%08X%08X%08X%08X\",\"items\":["), Packed::Changelist(), Id.A, Id.B, Id.C, Id.D) + Items + L"]" + AFortGameModeAthena::MatchSourceJson() + L"}");
#endif
}

DEFINE_FUNCTION(UFortControllerComponent_Collections::execOnFishCollected)
{
    FStructOnScope Z_Param_ItemEntryTemp(FFortItemEntry::StaticStruct());
    const FFortItemEntry& Z_Param_Out_ItemEntry = P_STACK.StepCompiledInRef<UStructProperty, FFortItemEntry>(Z_Param_ItemEntryTemp.GetStructMemory());
    FStructOnScope Z_Param_FishPropertiesTemp(FFortMcpCollectedFishProperties::StaticStruct());
    const FFortMcpCollectedFishProperties& Z_Param_Out_FishProperties = P_STACK.StepCompiledInRef<UStructProperty, FFortMcpCollectedFishProperties>(Z_Param_FishPropertiesTemp.GetStructMemory());
    FGameplayTag Z_Param_OutFishCollectionTagTemp;
    FGameplayTag& Z_Param_Out_OutFishCollectionTag = P_STACK.StepCompiledInRef<UStructProperty, FGameplayTag>(&Z_Param_OutFishCollectionTagTemp);
    FGameplayTag Z_Param_OutAnalyticsTagTemp;
    FGameplayTag& Z_Param_Out_OutAnalyticsTag = P_STACK.StepCompiledInRef<UStructProperty, FGameplayTag>(&Z_Param_OutAnalyticsTagTemp);
    EFortCollectedState Z_Param_OutNewSeenStateTemp{};
    EFortCollectedState& Z_Param_Out_OutNewSeenState = P_STACK.StepCompiledInRef<UByteProperty, EFortCollectedState>(&Z_Param_OutNewSeenStateTemp);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortControllerComponent_Collections*>(Context)->OnFishCollected(Z_Param_Out_ItemEntry, Z_Param_Out_FishProperties, Z_Param_Out_OutFishCollectionTag, Z_Param_Out_OutAnalyticsTag, Z_Param_Out_OutNewSeenState);
    P_NATIVE_END;
}

#if WITH_SERVER_CODE
static bool bToldOfAttacks = false;

static void CharacterEncounteredCall(UFortControllerComponent_Collections* This, AActor* Character, uint8_t EncounterType)
{
    if (EncounterType == static_cast<uint8_t>(ECharacterEncounterType::GetAttack()))
    {
        This->OnActorAttacked(Character);
    }
}

static int32_t (*GetAttitudeOG)(void* This, AActor* Attacker, AActor* Character, bool bArgument) = nullptr;

static int32_t GetAttitudeCall(void* This, AActor* Attacker, AActor* Character, bool bArgument)
{
    const int32_t Attitude = GetAttitudeOG(This, Attacker, Character, bArgument);
    // ETeamAttitude::Hostile.
    const APawn* const Pawn = Attitude == 2 ? Cast<APawn>(reinterpret_cast<UObject*>(Attacker)) : nullptr;
    if (Pawn)
    {
        if (UFortControllerComponent_Collections* const Collections = UFortControllerComponent_Collections::Get(Cast<AFortPlayerController>(reinterpret_cast<UObject*>(static_cast<AController*>(Pawn->Controller)))))
        {
            Collections->OnActorAttacked(Character);
        }
    }
    return Attitude;
}

// 16.00 (CL-15685441) 0x405DB60 lost the call and the comparison before it, but still asks for the attitude last (0x405DC5A), for
// an attacker with a Collections component only: mov r9b, 1; mov r8, rdi (the pawn); mov rdx, rbp (the attacker's pawn); call 0xE11AC0.
static uint8_t* UnusedAttitudeCall(uintptr_t OnPossessedPawnReceiveDamage)
{
    const std::vector<std::pair<uintptr_t, uintptr_t>> Calls = Finder::HasColdPieces() ? Finder::DecodedDirectCalls(OnPossessedPawnReceiveDamage) : std::vector<std::pair<uintptr_t, uintptr_t>>{};
    static constexpr uint8_t Arguments[] = { 0x41, 0xB1, 0x01, 0x4C, 0x8B, 0xC7, 0x48, 0x8B, 0xD5 };
    if (Calls.empty() || FMemory::Memcmp(reinterpret_cast<const void*>(Calls.back().first - sizeof(Arguments)), Arguments, sizeof(Arguments)) != 0)
    {
        return nullptr;
    }
    // The same function as the attitude the build still acts on.
    int32_t Asked = 0;
    for (const auto& [Call, Target] : Calls)
    {
        Asked += Target == Calls.back().second ? 1 : 0;
    }
    return Asked == 2 ? reinterpret_cast<uint8_t*>(Calls.back().first) : nullptr;
}
#endif

bool UFortControllerComponent_Collections::IsToldOfAttacks()
{
#if WITH_SERVER_CODE
    return bToldOfAttacks;
#else
    return false;
#endif
}

// 15.00 (CL-14835335): AFortAthenaAIBotController::OnPossessedPawnReceiveDamage (0x1D53FE0, bound to its pawn's damage) ends with a
// stripped call (0x1D54101) on the attacker's Collections component, with the pawn and ECharacterEncounterType::Attack, for a
// character whose faction is hostile to the player's (Ruckus, The Mandalorian: nobody talks to them). A neutral one that a hit turns
// against the player isn't: 0x1FBB950's last argument leaves out the attitude between the two actors.
void UFortControllerComponent_Collections::HookAttackedCall()
{
#if WITH_SERVER_CODE
    UFunction* const Function = !bToldOfAttacks && AFortGameStateAthena::HasCharacterCollectionEnabled() && UFortTandemCharacterData::StaticClass() && AFortAthenaAIBotController::StaticClass()
        ? AFortAthenaAIBotController::FindStaticFunction_OnPossessedPawnReceiveDamage() : nullptr;
    if (!Function)
    {
        return;
    }
    // Finder's result (std::vector), kept by rule. The exec's last call is the native.
    const std::vector<std::pair<uintptr_t, uintptr_t>> Calls = Finder::DecodedDirectCalls(reinterpret_cast<uintptr_t>(Function->GetNativeFunc()));
    uint8_t* const Call = Calls.empty() ? nullptr : Finder::StrippedCallIn(Calls.back().second, &Finder::IsStubFunction);
    bToldOfAttacks = Call && Hooks::RedirectCall(L"AFortAthenaAIBotController::OnPossessedPawnReceiveDamage -> UFortControllerComponent_Collections", Call, reinterpret_cast<void*>(&CharacterEncounteredCall));
    if (uint8_t* const AttitudeCall = Call || Calls.empty() ? nullptr : UnusedAttitudeCall(Calls.back().second))
    {
        GetAttitudeOG = reinterpret_cast<decltype(GetAttitudeOG)>(AttitudeCall + 5 + *reinterpret_cast<const int32_t*>(AttitudeCall + 1));
        bToldOfAttacks = Hooks::RedirectCall(L"AFortAthenaAIBotController::OnPossessedPawnReceiveDamage GetAttitude", AttitudeCall, reinterpret_cast<void*>(&GetAttitudeCall));
    }
    if (!bToldOfAttacks)
    {
        UE_LOG(LogFort, Warning, TEXT("Character Collection: OnPossessedPawnReceiveDamage's stripped call wasn't found, the player's own damage events tell of an attacked character"));
    }
#endif
}

void UFortControllerComponent_Collections::HookNatives()
{
#if WITH_SERVER_CODE
    HookAttackedCall();
    // 14.00 (CL-14211474): the exec (0x2F0C370) steps its five parameters and calls the shared empty function.
    UFunction* const Function = ReportsCatches() ? FindStaticFunction_OnFishCollected() : nullptr;
    if (!Function)
    {
        return;
    }
    if (!Finder::StrippedCallIn(reinterpret_cast<uintptr_t>(Function->GetNativeFunc()), &Finder::IsStubFunction) && !Finder::ExecHasNoBody(Function))
    {
        UE_LOG(LogFort, Log, TEXT("Finder: UFortControllerComponent_Collections::OnFishCollected is native in this build"));
        return;
    }
    Function->SetNativeFunc(&execOnFishCollected);
    UE_LOG(LogFort, Log, TEXT("Hook UFortControllerComponent_Collections::OnFishCollected: native"));
#endif
}
