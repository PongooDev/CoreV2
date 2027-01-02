#include "pch.h"
#include "Conversation/FortNPCConversationParticipantComponent.h"
#include "Athena/AI/FortAthenaAIBotController.h"
#include "Athena/AthenaSpecialActorComponent.h"
#include "Conversation/FortControllerComponent_ConversationHistory.h"
#include "Conversation/FortControllerEffect.h"
#include "Conversation/FortConversationContextLibrary.h"
#include "Conversation/FortConversationTaskNode.h"
#include "ConversationInstance.h"
#include "ConversationRegistry.h"
#include "Engine/DataTable.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "Items/AthenaSeasonItemDefinition.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "Online/FortMcpProfileCollections.h"
#include "Pawns/FortPawn.h"
#include "Pawns/FortPlayerPawn.h"
#include "Player/FortControllerComponent_Collections.h"
#include "Player/FortPlayerController.h"
#include "Quests/FortQuestItemDefinition.h"
#include "Quests/FortQuestManager.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "UObject/Class.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortConversation, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortConversation)

// Core's natives on the class, bound beside the component's own handlers (OnBotConfigured).
static UFunction* AbortIfUnavailableFunction = nullptr;
static UFunction* PlayerPawnOwnerDiedFunction = nullptr;

static bool HasTagName(const FGameplayTag& Tag, const FString& Name)
{
    return Tag.TagName.ToString() == Name;
}

UFortNPCConversationParticipantComponent* UFortNPCConversationParticipantComponent::Get(const FConversationContext& Context)
{
    return Cast<UFortNPCConversationParticipantComponent>(reinterpret_cast<UObject*>(UFortConversationContextLibrary::GetParticipantComponentNPC(Context)));
}

bool UFortNPCConversationParticipantComponent::IsServiceSupported(const FGameplayTag& ServiceTag) const
{
    return !ServiceTag.IsValid() || static_cast<const FGameplayTagContainer&>(SupportedServices).GameplayTags.Contains(ServiceTag);
}

UFortQuestItemDefinition* UFortNPCConversationParticipantComponent::GetSupportedQuest(int32_t QuestSlot) const
{
    const TArray<FSoftObjectPtr>& SupportedQuestList = SupportedQuests;
    if (QuestSlot < 1 || QuestSlot > SupportedQuestList.Num())
    {
        return nullptr;
    }
    const FString Path = SupportedQuestList[QuestSlot - 1].ObjectID.AssetPathName.ToString();
    return LoadObject<UFortQuestItemDefinition>(nullptr, *Path);
}

const FNPCConversationGiftRow* UFortNPCConversationParticipantComponent::PickGiftType(AController* Player) const
{
    const UFortConversationGiftTypeDefinitions* const Definitions = HasGifts() && UFortConversationGiftTypeDefinitions::StaticClass() ? static_cast<UFortConversationGiftTypeDefinitions*>(GiftTypeDefinitions) : nullptr;
    if (!Definitions)
    {
        return nullptr;
    }
    const TStructArray<FNPCConversationGiftRow>& GiftTypes = SupportedGiftTypes;
    TArray<const FNPCConversationGiftRow*> Fitting;
    float TotalWeight = 0.0f;
    for (int32_t Index = 0; Index < GiftTypes.Num(); ++Index)
    {
        const FConversationGiftTypeDefinition* const Definition = GiftTypes[Index].Weight > 0.0f ? Definitions->Find(GiftTypes[Index].GiftTag) : nullptr;
        if (Definition && Definition->AreRequirementsMet(Player, GetOwner()))
        {
            Fitting.Add(&GiftTypes[Index]);
            TotalWeight += GiftTypes[Index].Weight;
        }
    }
    float Pick = FMath::FRand() * TotalWeight;
    for (int32_t Index = 0; Index < Fitting.Num(); ++Index)
    {
        Pick -= Fitting[Index]->Weight;
        if (Pick < 0.0f || Index == Fitting.Num() - 1)
        {
            return Fitting[Index];
        }
    }
    return nullptr;
}

const FNPCGiftItemInventoryRow* UFortNPCConversationParticipantComponent::PickGiftItem() const
{
    if (!HasGifts())
    {
        return nullptr;
    }
    const TStructArray<FNPCGiftItemInventoryRow>& GiftItems = SupportedGiftItems;
    return GiftItems.Num() > 0 ? &GiftItems[FMath::RandRange(0, GiftItems.Num() - 1)] : nullptr;
}

template <class T>
static TArray<const T*> GetRowsFor(UDataTable* Table, const FGameplayTag& Character)
{
    TArray<const T*> Rows;
    if (Table && T::StaticStruct())
    {
        for (auto& Pair : Table->GetRowMap())
        {
            const T* const Row = reinterpret_cast<const T*>(Pair.Value);
            if (Row && Row->NPC == Character)
            {
                Rows.Add(Row);
            }
        }
    }
    return Rows;
}

// The highest Priority first; rows of the same one keep the table's order.
template <class T>
static void SortByPriority(TArray<const T*>& Rows)
{
    for (int32_t Index = 1; Index < Rows.Num(); ++Index)
    {
        for (int32_t Other = Index; Other > 0 && Rows[Other]->Priority > Rows[Other - 1]->Priority; --Other)
        {
            const T* const Row = Rows[Other];
            Rows[Other] = Rows[Other - 1];
            Rows[Other - 1] = Row;
        }
    }
}

// Best guess: nothing in the build fills SupportedServices, SupportedSales and SupportedQuests (15.00 CL-14835335), only
// the readers are left (IsServiceSupported, GetQuest 0x246ADC0 with a slot counted from 1). A service comes with its
// row's Chance, the ones of the highest Priority first, up to MaxServices. The rows Tandem.Service.Sell1 and Quest1 are
// the slots of the sales and the quests, so a slot nothing can fill isn't offered.
void UFortNPCConversationParticipantComponent::RollOffers()
{
    UFortTandemCharacterData* const Character = CharacterData;
    FGameplayTagContainer& Supported = SupportedServices;
    if (!Character || Supported.GameplayTags.Num() > 0)
    {
        return;
    }
    const FGameplayTag CharacterTag = Character->GameplayTag;

    TArray<const FNPCDynamicServiceRow*> Rolled;
    for (const FNPCDynamicServiceRow* const Row : GetRowsFor<FNPCDynamicServiceRow>(Services, CharacterTag))
    {
        if (FMath::FRand() < Row->Chance)
        {
            Rolled.Add(Row);
        }
    }
    SortByPriority(Rolled);

    TArray<const FNPCSaleInventoryRow*> Sales = GetRowsFor<FNPCSaleInventoryRow>(SalesInventory, CharacterTag);
    SortByPriority(Sales);
    for (const FNPCSaleInventoryRow* const Row : Sales)
    {
        FNPCSaleInventoryRow& Sale = SupportedSales.AddDefaulted();
        Sale.NPC = Row->NPC;
        Sale.LootTier = Row->LootTier;
        Sale.LootLevel = Row->LootLevel;
        Sale.LootTags = Row->LootTags;
        Sale.Priority = Row->Priority;
    }

    // 16.00: the season's own table.
    UDataTable* QuestTable = nullptr;
    if (Member_Quests.IsAvailable())
    {
        QuestTable = Quests;
    }
    else if (UAthenaSeasonItemDefinition::HasNPCConversationQuests())
    {
        const UAthenaSeasonItemDefinition* const Season = UAthenaSeasonItemDefinition::GetBuildSeason();
        QuestTable = Season ? static_cast<UDataTable*>(Season->NPCConversationQuests) : nullptr;
    }
    TArray<const FNPCQuestRow*> QuestRows = GetRowsFor<FNPCQuestRow>(QuestTable, CharacterTag);
    TArray<FSoftObjectPtr>& PickedQuests = SupportedQuests;
    while (QuestRows.Num() > 0)
    {
        float TotalWeight = 0.0f;
        for (const FNPCQuestRow* const Row : QuestRows)
        {
            TotalWeight += Row->Weight;
        }
        float Pick = FMath::FRand() * TotalWeight;
        int32_t Picked = 0;
        while (Picked < QuestRows.Num() - 1 && Pick >= QuestRows[Picked]->Weight)
        {
            Pick -= QuestRows[Picked++]->Weight;
        }
        PickedQuests.Add(FSoftObjectPtr(static_cast<const TAssetPtr<UObject>&>(QuestRows[Picked]->Quest)));
        QuestRows.RemoveAt(Picked);
    }

    // A character's own gifts, else everybody's (16.00's rows are all without a character).
    if (HasGifts())
    {
        TArray<const FNPCConversationGiftRow*> GiftTypes = GetRowsFor<FNPCConversationGiftRow>(Gifts, CharacterTag);
        for (const FNPCConversationGiftRow* const Row : GiftTypes.Num() > 0 ? GiftTypes : GetRowsFor<FNPCConversationGiftRow>(Gifts, FGameplayTag()))
        {
            FNPCConversationGiftRow& GiftType = SupportedGiftTypes.AddDefaulted();
            GiftType.NPC = Row->NPC;
            GiftType.GiftTag = Row->GiftTag;
            GiftType.AnalyticsEventName = Row->AnalyticsEventName;
            GiftType.Weight = Row->Weight;
        }
        TArray<const FNPCGiftItemInventoryRow*> GiftItems = GetRowsFor<FNPCGiftItemInventoryRow>(GiftItemInventory, CharacterTag);
        for (const FNPCGiftItemInventoryRow* const Row : GiftItems.Num() > 0 ? GiftItems : GetRowsFor<FNPCGiftItemInventoryRow>(GiftItemInventory, FGameplayTag()))
        {
            FNPCGiftItemInventoryRow& GiftItem = SupportedGiftItems.AddDefaulted();
            GiftItem.NPC = Row->NPC;
            GiftItem.LootTier = Row->LootTier;
            GiftItem.LootLevel = Row->LootLevel;
            GiftItem.OverrideNumDrops = Row->OverrideNumDrops;
            GiftItem.LootTags = Row->LootTags;
        }
    }

    const int32_t Limit = MaxServices;
    for (const FNPCDynamicServiceRow* const Row : Rolled)
    {
        const FGameplayTag ServiceTag = Row->ServiceTag;
        bool bCanFill = true;
        for (int32_t Slot = 1; Slot <= 9; ++Slot)
        {
            bCanFill = bCanFill && !(Slot > static_cast<int32_t>(SupportedSales.Num()) && HasTagName(ServiceTag, FString::Printf(TEXT("Tandem.Service.Sell%d"), Slot)))
                && !(Slot > PickedQuests.Num() && HasTagName(ServiceTag, FString::Printf(TEXT("Tandem.Service.Quest%d"), Slot)));
        }
        if (bCanFill && (Limit <= 0 || Supported.GameplayTags.Num() < Limit))
        {
            Supported.AddTag(ServiceTag);
        }
    }
    UE_LOG(LogFortConversation, Log, TEXT("%s offers %d services (%d sales, %d quests to give)"), *CharacterTag.TagName.ToString(), Supported.GameplayTags.Num(), SupportedSales.Num(), PickedQuests.Num());
}

// Best guess: nothing in 15.00 (CL-14835335) writes it. Its rep notify (0x2470F70) puts the character's NPCAnimLayer over its
// patrol animations and takes it off again.
void UFortNPCConversationParticipantComponent::SetConversationModeActive(bool bActive)
{
    bConversationModeActive = bActive;
}

// Best guess: nothing in 15.00 (CL-14835335) calls UFortMcpCollectableCharacter::AddToPlayerCollection (0x28F7610), neither its code nor
// a Blueprint; its ECharacterEncounterType says that a talk is one of the two ways a character gets into a collection.
void UFortNPCConversationParticipantComponent::OnConversationStarted(UConversationInstance* Conversation)
{
#if WITH_SERVER_CODE
    const UFortTandemCharacterData* const Character = CharacterData;
    AFortPlayerController* const Player = Character ? UFortConversationContextLibrary::GetParticipantPlayerController(FConversationContext::CreateServerContext(Conversation, nullptr)) : nullptr;
    UFortControllerComponent_Collections* const Collections = UFortControllerComponent_Collections::Get(Player);
    bool bFirstThisMatch = false;
    if (UFortControllerComponent_ConversationHistory* const History = Player ? UFortControllerComponent_ConversationHistory::Get(Player) : nullptr)
    {
        // Best guess of who is known: the character collection of the player's profile.
        bFirstThisMatch = History->OnConversationStarted(Character->GameplayTag, Collections && !Collections->HasMetCharacter(Character->GameplayTag));
    }
    if (Collections)
    {
        Collections->OnCharacterEncountered(Character->GameplayTag, GetOwner(), ECharacterEncounterType::GetConverstation());
    }
    // Best guess of the place, nothing in the builds sends it: quests (16.30's Neymar Jr) and the XP of a talk ask for the event,
    // the XP of each character's first talk for the source tag.
    if (UFortQuestManager* const QuestManager = Player ? Player->GetQuestManager(ESubGame::GetAthena()) : nullptr)
    {
        FGameplayTagContainer CharacterTags;
        CharacterTags.AddTag(Character->GameplayTag);
        FGameplayTagContainer SourceTags;
        if (bFirstThisMatch)
        {
            SourceTags.AddTag(FGameplayTag{ FName(L"Conversation.FirstBetweenParticipantsThisMatch") });
        }
        QuestManager->SendNamedStatEvent(L"InitiatedNPCConversation", reinterpret_cast<UObject*>(GetOwner()), CharacterTags, SourceTags, 1, false);
    }
    // Best guess of the place: nothing left in 16.40 (CL-16218553) reads the flag, and the gift's step is out of the characters'
    // talks (57 of 16.30's and 61 of 16.40's 62 have none), while every character still has its gift tables.
    if (Player && HasGifts() && Member_bTriggerGiftOnFirstConversationEnabled.IsAvailable() && bTriggerGiftOnFirstConversationEnabled)
    {
        UFortConversationTaskNode_GiveGift::GiveGift(FConversationContext::CreateServerContext(Conversation, nullptr));
    }
#endif
}

void UFortNPCConversationParticipantComponent::ServerAbortConversations()
{
    const TArray<UConversationInstance*> Conversations = Auth_Conversations;
    for (UConversationInstance* const Conversation : Conversations)
    {
        if (Conversation)
        {
            Conversation->ServerAbortConversation();
        }
    }
}

DEFINE_FUNCTION(UFortNPCConversationParticipantComponent::execServerAbortIfUnavailable)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    UFortNPCConversationParticipantComponent* const Component = static_cast<UFortNPCConversationParticipantComponent*>(Context);
    if (!Component->bCanStartConversation)
    {
        Component->ServerAbortConversations();
    }
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortNPCConversationParticipantComponent::execOnPlayerPawnOwnerDied)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    UFortNPCConversationParticipantComponent* const Component = static_cast<UFortNPCConversationParticipantComponent*>(Context);
    Component->bCanStartConversation = false;
    Component->ServerAbortConversations();
    // The body 21.40 has (0x4B bytes): the character's icon goes off the map.
    if (UAthenaSpecialActorComponent* const SpecialActorComponent = UAthenaSpecialActorComponent::Get(static_cast<AFortPlayerPawn*>(Component->PlayerPawnOwner)))
    {
        SpecialActorComponent->UnregisterSpecialActor();
    }
    P_NATIVE_END;
}

void UFortNPCConversationParticipantComponent::HookNatives()
{
#if WITH_SERVER_CODE
    if (!StaticClass() || !UConversationInstance::IsAvailable())
    {
        return;
    }
    // The delegates' parameters aren't read. 21.40 has an OnPlayerPawnOwnerDied of its own; 15.00 (CL-14835335) ends no
    // talk when the character is shot, knocked or eliminated, it only takes no new one.
    AbortIfUnavailableFunction = StaticClass()->AddNativeFunction(L"CoreServerAbortIfUnavailable", &execServerAbortIfUnavailable);
    const UFunction* const OnDied = AFortPawn::StaticClass()->FindDelegateSignature(L"OnDied");
    if (OnDied && !StaticClass()->FindFunctionByName(FName(L"OnPlayerPawnOwnerDied", FNAME_Find)))
    {
        PlayerPawnOwnerDiedFunction = StaticClass()->AddNativeFunction(L"OnPlayerPawnOwnerDied", &execOnPlayerPawnOwnerDied, OnDied);
    }
#endif
}

void UFortNPCConversationParticipantComponent::OnBotConfigured(AFortAthenaAIBotController* BotController)
{
#if WITH_SERVER_CODE
    UWorld* const World = BotController && StaticClass() && UConversationInstance::IsAvailable() && AFortAthenaAIBotController::HasStatusDelegates() ? BotController->GetWorld() : nullptr;
    if (!World)
    {
        return;
    }
    // Next tick: the spawner's conversation component (15.00 0x1F9F750) may make the pawn's after the inventory one runs.
    const TWeakObjectPtr<AFortAthenaAIBotController> WeakBot(BotController);
    World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda([WeakBot]
    {
        AFortAthenaAIBotController* const Bot = WeakBot.Get();
        AFortPawn* const Pawn = Bot ? Cast<AFortPawn>(reinterpret_cast<UObject*>(Bot->GetPawn())) : nullptr;
        const TArray<UActorComponent*> Components = Pawn ? Pawn->GetComponentsByClass(StaticClass()) : TArray<UActorComponent*>();
        if (Components.Num() > 0)
        {
            static_cast<UFortNPCConversationParticipantComponent*>(Components[0])->SetBotControllerOwner(Bot, Pawn);
        }
    }));
#endif
}

// Epic's server binds these where the bot's controller is made (stripped from 15.00: the component's own handlers have no
// caller left, and only they run ComputeCanStartConversation, 0x246F8E0). So the character is available from here on.
void UFortNPCConversationParticipantComponent::SetBotControllerOwner(AFortAthenaAIBotController* BotController, AFortPawn* Pawn)
{
#if WITH_SERVER_CODE
    BotControllerOwner = BotController;
    RollOffers();

    UObject* const Listener = reinterpret_cast<UObject*>(this);
    UFunction* const AlertLevelChanged = FindStaticFunction_OnBotControllerAlertLevelChanged();
    UFunction* const DBNOStatusChanged = FindStaticFunction_OnBotControllerDBNOStatusChanged();
    if (!AlertLevelChanged || !DBNOStatusChanged)
    {
        return;
    }
    FMulticastScriptDelegate& OnAlertLevelChanged = BotController->OnAlertLevelChangedEventDelegate;
    FMulticastScriptDelegate& OnDBNOStatusChanged = BotController->OnAgentDBNOStatusChangedEventDelegate;
    OnAlertLevelChanged.AddUniqueDynamic(Listener, AlertLevelChanged->GetFName());
    OnDBNOStatusChanged.AddUniqueDynamic(Listener, DBNOStatusChanged->GetFName());
    // After the component's own, which say whether it can still talk.
    if (AbortIfUnavailableFunction)
    {
        OnAlertLevelChanged.AddUniqueDynamic(Listener, AbortIfUnavailableFunction->GetFName());
        OnDBNOStatusChanged.AddUniqueDynamic(Listener, AbortIfUnavailableFunction->GetFName());
    }
    if (PlayerPawnOwnerDiedFunction)
    {
        Pawn->OnDied.AddUniqueDynamic(Listener, PlayerPawnOwnerDiedFunction->GetFName());
    }

    Reflection::FParams Params(AlertLevelChanged, true);
    if (Params.Set(L"BotController", BotController))
    {
        Params.Call(Listener);
    }
    const UConversationRegistry* const Registry = UConversationRegistry::GetFromWorld(BotController->GetWorld());
    const bool bHasEntryTag = Registry && HasConversationEntryTag();
    UE_LOG(LogFortConversation, Log, TEXT("%s %s: %s, %d entry points"), *Pawn->GetName(), bCanStartConversation ? TEXT("can be talked to") : TEXT("can't be talked to yet"),
        bHasEntryTag ? *ConversationEntryTag.TagName.ToString() : TEXT("no conversation"), bHasEntryTag ? Registry->GetEntryPointGUIDs(ConversationEntryTag).Num() : 0);
#endif
}
