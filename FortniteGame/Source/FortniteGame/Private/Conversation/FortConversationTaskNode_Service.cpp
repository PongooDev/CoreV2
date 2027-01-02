#include "pch.h"
#include "Conversation/FortConversationTaskNode.h"
#include "Abilities/FortAbilitySystemComponent.h"
#include "Abilities/FortGameplayAbility.h"
#include "Abilities/FortGameplayAbility_ObserveDuels.h"
#include "Abilities/GameplayAbilityTypes.h"
#include "AbilitySystemBlueprintLibrary.h"
#include "AbilitySystemComponent.h"
#include "Athena/AI/FortAthenaAIBotController.h"
#include "Athena/AthenaMarkerComponent.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Conversation/FortControllerEffect.h"
#include "Conversation/FortConversationContextLibrary.h"
#include "Conversation/FortConversationTaskNode_GrantPlayerBounty.h"
#include "Conversation/FortNPCConversationParticipantComponent.h"
#include "Finder.h"
#include "FortAffiliationFunctionLibrary.h"
#include "FortAssetManager.h"
#include "FortGameData.h"
#include "FortKismetLibrary.h"
#include "FortPlayerConversationComponent.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerState.h"
#include "Items/FortInventory.h"
#include "Items/FortItem.h"
#include "Items/FortItemDefinition.h"
#include "Items/FortLootPackage.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Kismet/KismetTextLibrary.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "Pawns/FortPawn.h"
#include "Pawns/FortPawnComponent_Convert.h"
#include "Pawns/FortPawnComponent_Disguise.h"
#include "Pawns/FortPlayerPawn.h"
#include "Player/FortControllerComponent_InventoryService.h"
#include "Player/FortControllerComponent_TransientQuests.h"
#include "Quests/FortQuestItemDefinition.h"
#include "Quests/FortQuestManager.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/WeakObjectPtr.h"
#include "Weapons/FortWeapon.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortConversation, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortConversation)

static FConversationTaskResult MakeResult(uint8_t Type)
{
    FConversationTaskResult Result;
    Result.Type = Type;
    return Result;
}

// The task did its part: on to what follows it (Repeat_C, or the end of the talk).
static FConversationTaskResult AdvanceConversation()
{
    return MakeResult(EConversationTaskResultType::GetAdvanceConversation());
}

// Nothing was sold: the same choices again, as they are now.
static FConversationTaskResult ReturnToCurrentClientChoice()
{
    return MakeResult(EConversationTaskResultType::GetReturnToCurrentClientChoice());
}

static AFortPlayerControllerAthena* GetPlayer(const FConversationContext& Context)
{
    return Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(UFortConversationContextLibrary::GetParticipantPlayerController(Context)));
}

static AFortPawn* GetPlayerPawn(const AFortPlayerControllerAthena* Player)
{
    return Player ? Cast<AFortPawn>(reinterpret_cast<UObject*>(static_cast<APawn*>(Player->Pawn))) : nullptr;
}

static bool CanAfford(const FConversationContext& Context, const TOptional<int32_t>& Price)
{
    const UFortControllerComponent_InventoryService* const InventoryService = UFortControllerComponent_InventoryService::GetInventoryServiceComponent(GetPlayer(Context));
    return Price.IsSet() && InventoryService && InventoryService->GetGlobalCurrencyBalance() >= Price.GetValue();
}

// Delta below 0 takes bars; false, with nothing taken, when the player hasn't that many.
static bool ModifyCurrency(const AFortPlayerControllerAthena* Player, int32_t Delta)
{
    UFortControllerComponent_InventoryService* const InventoryService = UFortControllerComponent_InventoryService::GetInventoryServiceComponent(Player);
    return Delta == 0 || (InventoryService && InventoryService->ModifyGlobalCurrency(Delta));
}

// The build keeps a native tag for each service (15.00 CL-14835335 0x2668250: Athena.Quests.TandemService.UpgradeWeapon,
// SellItem, Hire, PlayerBounty, Intel, Duel) and no code that reads them, as the actions are stripped. A build's quests ask for
// one of two events with the service's tag among the source tags, and for a shotgun or a sniper rifle the upgraded weapon's own
// tags with it: ComplexCustom, or UsedNPCService (from 15.50's data on, with the character's tag as the target; the XP of the
// first purchase, hire, upgrade and intel too). Best guess of the place: once the service is done.
static void SendServiceStatEvent(const FConversationContext& Context, const AFortPlayerControllerAthena* Player, const wchar_t* ServiceTag, const UFortItemDefinition* Item = nullptr, const wchar_t* Type = L"UsedNPCService")
{
    UFortQuestManager* const QuestManager = Player->GetQuestManager(ESubGame::GetAthena());
    if (!QuestManager)
    {
        return;
    }
    FGameplayTagContainer SourceTags;
    if (Item)
    {
        SourceTags.AppendTags(Item->GameplayTags);
    }
    SourceTags.AddTag(FGameplayTag{ FName(ServiceTag) });
    FGameplayTagContainer CharacterTags;
    const UFortNPCConversationParticipantComponent* const Component = UFortNPCConversationParticipantComponent::Get(Context);
    if (const UFortTandemCharacterData* const Character = Component ? static_cast<UFortTandemCharacterData*>(Component->CharacterData) : nullptr)
    {
        CharacterTags.AddTag(Character->GameplayTag);
    }
    QuestManager->SendNamedStatEvent(Type, reinterpret_cast<UObject*>(UFortConversationContextLibrary::GetParticipantActorNPC(Context)), CharacterTags, SourceTags, 1, false);
    const FGameplayTagContainer NoTargetTags;
    bool QuestActive = false;
    bool QuestCompleted = false;
    QuestManager->SendComplexCustomStatEvent(nullptr, SourceTags, NoTargetTags, QuestActive, QuestCompleted, 1);
    UE_LOG(LogFortConversation, Log, TEXT("%s's %s event: %s"), *Player->GetName(), ServiceTag, QuestActive ? (QuestCompleted ? TEXT("completes a quest") : TEXT("moves a quest")) : TEXT("no quest asks for it"));
}

TOptional<int32_t> UFortConversationTaskNode_Service::FindServicePrice(FName RowName, int32_t Level) const
{
    using FFindServicePrice = TOptional<int32_t>* (*)(const UFortConversationTaskNode_Service*, TOptional<int32_t>*, FName, int32_t);
    static const FFindServicePrice FindServicePriceNative = reinterpret_cast<FFindServicePrice>(Finder::FindServicePrice());
    TOptional<int32_t> Price;
    if (FindServicePriceNative && !RowName.IsNone())
    {
        FindServicePriceNative(this, &Price, RowName, Level);
    }
    return Price;
}

// Epic's is the memory of one talk's task; a character's stock is the same for everyone who talks to it.
struct FConversationSellTaskMemory
{
    TWeakObjectPtr<UFortNPCConversationParticipantComponent> Seller;
    int32_t SellSlot = 0;
    UFortWorldItemDefinition* ItemDefinition = nullptr;
    int32_t StackSize = 0;
    int32_t Remaining = 0;
    // What comes with each one sold (15.30).
    FName LootPackage;
    int32_t WorldLevel = 0;
    int32_t ExtraDrops = 0;
};
static TArray<FConversationSellTaskMemory> SellingData;

// Best guess (nothing of it is left in 15.00 CL-14835335; 21.40's FortConversationLootUtils::GetTierDataNumDrops
// 0x1498E7330 reads the stock): the slot's row names a loot tier group. One of its tiers by weight is what the character
// has this match: one pick of its package, NumLootPackageDrops times.
// 15.30 counts a second category in: a weapon's tier has [stock, n] as its minimums (LTG_NPC_Item_Dummy_TheDub_01 [1, 5] with 6
// drops, one Dub in 15.21 as in 15.30). So the first is the stock. The second is most likely the ammo that comes with the weapon:
// only the server's packages can have its rows (AthenaNPCBundleLootPackages_Client has none), and without them nothing is given.
FConversationSellTaskMemory* UFortConversationTaskNode_SellItem::GetSellingData(const FConversationContext& Context) const
{
    UFortNPCConversationParticipantComponent* const Seller = UFortNPCConversationParticipantComponent::Get(Context);
    const int32_t Slot = SellSlot;
    if (!Seller || Slot < 1 || Slot > static_cast<int32_t>(Seller->SupportedSales.Num()))
    {
        return nullptr;
    }
    for (int32_t Index = SellingData.Num() - 1; Index >= 0; --Index)
    {
        if (!SellingData[Index].Seller.Get())
        {
            SellingData.RemoveAt(Index);
        }
        else if (SellingData[Index].Seller.Get() == Seller && SellingData[Index].SellSlot == Slot)
        {
            return SellingData[Index].ItemDefinition ? &SellingData[Index] : nullptr;
        }
    }

    const FNPCSaleInventoryRow& Sale = Seller->SupportedSales[Slot - 1];
    const FName TierGroupName = Sale.LootTier;
    const int32_t WorldLevel = Sale.LootLevel;
    const FGameplayTagContainer LootTags = Sale.LootTags;
    FConversationSellTaskMemory Memory;
    Memory.Seller = Seller;
    Memory.SellSlot = Slot;

    TArray<FFortLootTierRow> Rows;
    float TotalWeight = 0.0f;
    FName LootTierKey;
    int32_t LootTier = 0;
    UFortLootTier::GetLootTierRows(Rows, TotalWeight, TierGroupName, WorldLevel, -1, LootTags, Reflection::InvalidEnumValue);
    UFortGameData* const GameData = UFortAssetManager::Get().GetGameData();
    const FFortLootTierData* const TierData = GameData && UFortLootTier::PickLootTierFromRows(LootTierKey, LootTier, TotalWeight, Rows, nullptr)
        ? GameData->FindLootTierDataRow(LootTierKey, L"UFortConversationTaskNode_SellItem") : nullptr;
    if (TierData)
    {
        TStructArray<FFortItemEntry> Items;
        UFortLootPackage::PickLootDropsFromLootPackage(Items, TierData->LootPackage, WorldLevel, 0, nullptr, LootTags, false);
        if (Items.Num() > 0)
        {
            Memory.ItemDefinition = Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(Items[0].ItemDefinition));
            Memory.StackSize = Items[0].Count;
            Memory.Remaining = static_cast<int32_t>(TierData->NumLootPackageDrops);
            const TArray<int32_t>& Minimums = TierData->LootPackageCategoryMinArray;
            if (Minimums.Num() > 1 && Minimums[0] > 0 && Minimums[1] > 0)
            {
                Memory.Remaining = Minimums[0];
                Memory.LootPackage = TierData->LootPackage;
                Memory.WorldLevel = WorldLevel;
                Memory.ExtraDrops = Minimums[1];
            }
        }
    }
    if (Memory.ItemDefinition)
    {
        // Nothing but this holds it until it is sold.
        Memory.ItemDefinition->AddToRoot();
    }
    UE_LOG(LogFortConversation, Log, TEXT("%s sells %s x%d, %d times (slot %d, %s)"), *Seller->GetName(), Memory.ItemDefinition ? *Memory.ItemDefinition->GetName() : TEXT("nothing"), Memory.StackSize, Memory.Remaining,
        Slot, *TierGroupName.ToString());
    SellingData.Add(Memory);
    return Memory.ItemDefinition ? &SellingData[SellingData.Num() - 1] : nullptr;
}

// The node's PricingTables: CashPricingItemDef by the item's path, CashPricing by what kind of item it is, both by rarity and
// for one of the item.
TOptional<int32_t> UFortConversationTaskNode_SellItem::GetPrice(const FConversationSellTaskMemory& InSellingData) const
{
    const int32_t Rarity = InSellingData.ItemDefinition->GetRarity();
    TOptional<int32_t> Price = FindServicePrice(FName(*InSellingData.ItemDefinition->GetPathName()), Rarity);
    const FGameplayTagContainer& ItemTags = InSellingData.ItemDefinition->GameplayTags;
    for (int32_t Index = 0; !Price.IsSet() && Index < ItemTags.GameplayTags.Num(); ++Index)
    {
        Price = FindServicePrice(ItemTags.GameplayTags[Index].TagName, Rarity);
    }
    return Price.IsSet() ? TOptional<int32_t>(Price.GetValue() * InSellingData.StackSize) : Price;
}

EConversationRequirementResult UFortConversationTaskNode_SellItem::IsRequirementSatisfied_Implementation(const FConversationContext& Context) const
{
    const FConversationSellTaskMemory* const Memory = GetSellingData(Context);
    const TOptional<int32_t> Price = Memory ? GetPrice(*Memory) : TOptional<int32_t>();
    if (!Price.IsSet())
    {
        return EConversationRequirementResult::FailedAndHidden;
    }
    return Memory->Remaining > 0 && CanAfford(Context, Price) ? EConversationRequirementResult::Passed : EConversationRequirementResult::FailedButVisible;
}

// The preview on the wheel before (UFortConversationTaskNode::FillPreviewData, intact, 15.00 CL-14835335 0x2465E70) takes the
// choice's NodeParameters and not its ExtraData: without "remaining" there the wheel said OUT OF STOCK.
static void AddChoiceData(FClientConversationOptionEntry& ChoiceEntry, const wchar_t* Name, const FString& Value)
{
    TArray<FConversationNodeParameterPair>& NodeParameters = ChoiceEntry.ChoiceReference.NodeParameters;
    for (TArray<FConversationNodeParameterPair>* const Parameters : { &NodeParameters, &ChoiceEntry.ExtraData })
    {
        const int32_t Index = Parameters->AddDefaulted();
        (*Parameters)[Index].Name = FString(Name);
        (*Parameters)[Index].Value = Value;
    }
}

// SellLoot_C has no choice node, so its one choice is made here: the names are the build's own (the client's sale widget
// reads them).
void UFortConversationTaskNode_SellItem::GatherDynamicChoices(FConversationBranchPointBuilder& BranchBuilder, const FConversationContext& Context) const
{
    if (!Context.bServer || !Context.ActiveConversation)
    {
        return;
    }
    const EConversationRequirementResult RequirementResult = CheckRequirements(Context);
    const FConversationSellTaskMemory* const Memory = RequirementResult != EConversationRequirementResult::FailedAndHidden ? GetSellingData(Context) : nullptr;
    if (!Memory)
    {
        return;
    }
    FConversationBranchPoint BranchPoint;
    BranchPoint.ReturnScopeStack = Context.ReturnScopeStack;
    FClientConversationOptionEntry& ChoiceEntry = BranchPoint.ClientChoice;
    TArray<FFormatArgumentData> Arguments;
    FFormatArgumentData& ItemName = Arguments[Arguments.AddDefaulted()];
    ItemName.ArgumentName = TEXT("0");
    ItemName.ArgumentValue = Memory->ItemDefinition->DisplayName;
    if (ItemName.ArgumentValue.HasTextData())
    {
        ChoiceEntry.ChoiceText = UKismetTextLibrary::Format(Memory->Remaining > 0 ? BuyTextFormat : SoldOutTextFormat, Arguments);
    }
    ChoiceEntry.ChoiceType = RequirementResult == EConversationRequirementResult::Passed ? EConversationChoiceType::UserChoiceAvailable : EConversationChoiceType::UserChoiceUnavailable;
    ChoiceEntry.ChoiceReference = FConversationChoiceReference(GetNodeHandle());
    GatherStaticExtraData(Context, ChoiceEntry.ExtraData);
    AddChoiceData(ChoiceEntry, TEXT("item"), Memory->ItemDefinition->GetPathName());
    AddChoiceData(ChoiceEntry, TEXT("cost"), FString::FromInt(GetPrice(*Memory).GetValue()));
    AddChoiceData(ChoiceEntry, TEXT("stacksize"), FString::FromInt(Memory->StackSize));
    AddChoiceData(ChoiceEntry, TEXT("remaining"), FString::FromInt(Memory->Remaining));
    BranchBuilder.BranchPoints.Add(BranchPoint);
}

// Two guesses. Nothing left in 15.00 CL-14835335 reads ExpensivePurchaseEmote (Make It Rain, on SellLoot_C), and neither the
// reflection, CashPricing nor the names of 21.40 say who plays it or what is expensive. The character plays it, as an emote
// could cost the buyer a fight, and expensive is an Exotic: EFortRarity::Transcendent on the WID_WaffleTruck_ weapons, or Mythic.
void UFortConversationTaskNode_SellItem::PlayExpensivePurchaseEmote(const FConversationSellTaskMemory& SellingData) const
{
    constexpr uint8_t MythicRarity = 5;
    UFortMontageItemDefinitionBase* const Emote = Member_ExpensivePurchaseEmote.IsAvailable() && SellingData.ItemDefinition->GetRarity() >= MythicRarity ? static_cast<UFortMontageItemDefinitionBase*>(ExpensivePurchaseEmote) : nullptr;
    UFortNPCConversationParticipantComponent* const Seller = SellingData.Seller.Get();
    AFortAthenaAIBotController* const Controller = Emote && Seller ? static_cast<AFortAthenaAIBotController*>(Seller->BotControllerOwner) : nullptr;
    // A character that is alerted, knocked or dead can't be talked to; one in a second talk is busy with somebody else.
    if (!Controller || !Seller->bCanStartConversation || static_cast<TArray<UConversationInstance*>>(Seller->Auth_Conversations).Num() > 1)
    {
        return;
    }
    UE_LOG(LogFortConversation, Log, TEXT("%s plays %s for the sale of %s"), *Controller->GetName(), *Emote->GetName(), *SellingData.ItemDefinition->GetName());
    Controller->PlayEmote(UKismetSystemLibrary::GetPrimaryAssetIdFromObject(Emote));
}

FConversationTaskResult UFortConversationTaskNode_SellItem::ExecuteTaskNode_Implementation(const FConversationContext& Context) const
{
    AFortPlayerControllerAthena* const Player = GetPlayer(Context);
    FConversationSellTaskMemory* const Memory = GetPlayerPawn(Player) ? GetSellingData(Context) : nullptr;
    const TOptional<int32_t> Price = Memory && Memory->Remaining > 0 ? GetPrice(*Memory) : TOptional<int32_t>();
    if (!Price.IsSet() || !ModifyCurrency(Player, -Price.GetValue()))
    {
        return ReturnToCurrentClientChoice();
    }
    --Memory->Remaining;
    UE_LOG(LogFortConversation, Log, TEXT("%s buys %s x%d for %d bars, %d left"), *Player->GetName(), *Memory->ItemDefinition->GetName(), Memory->StackSize, Price.GetValue(), Memory->Remaining);
    // What doesn't fit into the inventory lies at the player's feet.
    UFortKismetLibrary::K2_GiveItemToPlayer(Player, Memory->ItemDefinition, Memory->StackSize, true, 1, true, true);
    for (int32_t Drop = 0; Drop < Memory->ExtraDrops; ++Drop)
    {
        TStructArray<FFortItemEntry> Extras;
        UFortLootPackage::PickLootDropsFromLootPackage(Extras, Memory->LootPackage, Memory->WorldLevel, 1, nullptr, FGameplayTagContainer(), false);
        for (int32_t Index = 0; Index < Extras.Num(); ++Index)
        {
            if (UFortWorldItemDefinition* const Extra = Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(Extras[Index].ItemDefinition)))
            {
                UFortKismetLibrary::K2_GiveItemToPlayer(Player, Extra, Extras[Index].Count, true, 1, true, true);
            }
        }
    }
    SendServiceStatEvent(Context, Player, L"Athena.Quests.TandemService.SellItem");
    PlayExpensivePurchaseEmote(*Memory);
    return AdvanceConversation();
}

// The requirement (intact, 15.00 0x246DFD0) has checked the weapon in hand and the price. The swap is the upgrade bench's: the
// old weapon goes, the new one comes loaded and is held.
FConversationTaskResult UFortConversationTaskNode_UpgradeItem::ExecuteTaskNode_Implementation(const FConversationContext& Context) const
{
    AFortPlayerControllerAthena* const Player = GetPlayer(Context);
    const AFortPawn* const Pawn = GetPlayerPawn(Player);
    const AFortWeapon* const HeldWeapon = Pawn ? static_cast<AFortWeapon*>(Pawn->CurrentWeapon) : nullptr;
    AFortInventory* const Inventory = Player ? static_cast<AFortInventory*>(Player->WorldInventory) : nullptr;
    if (!HeldWeapon || !Inventory)
    {
        return ReturnToCurrentClientChoice();
    }
    const FGuid HeldGuid = HeldWeapon->ItemEntryGuid;
    TArray<UFortWorldItem*>& Items = static_cast<FFortItemList&>(Inventory->Inventory).ItemInstances;
    const UFortWorldItemDefinition* Weapon = nullptr;
    for (UFortWorldItem* const Item : Items)
    {
        const FFortItemEntry* const Entry = Item ? &static_cast<const FFortItemEntry&>(Item->ItemEntry) : nullptr;
        if (Entry && Entry->ItemGuid == HeldGuid)
        {
            Weapon = Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(Entry->ItemDefinition));
        }
    }
    UFortWorldItemDefinition* const Upgraded = Weapon ? UFortKismetLibrary::GetUpgradedWeaponItemVerticalToRarity(Weapon, Weapon->GetRarity() + 1) : nullptr;
    const TOptional<int32_t> Price = Upgraded && Upgraded != Weapon ? FindServicePrice(FName(L"UpgradeItem"), Upgraded->GetRarity()) : TOptional<int32_t>();
    if (!CanAfford(Context, Price) || UFortKismetLibrary::K2_RemoveItemFromPlayerByGuid(Player, HeldGuid, -1, true) <= 0)
    {
        return ReturnToCurrentClientChoice();
    }
    ModifyCurrency(Player, -Price.GetValue());
    const TArray<UFortWorldItem*> Before = Items;
    UFortKismetLibrary::K2_GiveItemToPlayer(Player, Upgraded, 1, true, 1, true);
    for (UFortWorldItem* const Item : Items)
    {
        const FFortItemEntry* const Entry = Item && !Before.Contains(Item) ? &static_cast<const FFortItemEntry&>(Item->ItemEntry) : nullptr;
        if (Entry && static_cast<UFortItemDefinition*>(Entry->ItemDefinition) == Upgraded && AFortPlayerController::FindStaticFunction_ClientEquipItem())
        {
            Player->ClientEquipItem(Entry->ItemGuid, true);
            break;
        }
    }
    UE_LOG(LogFortConversation, Log, TEXT("%s has %s upgraded to %s for %d bars"), *Player->GetName(), *Weapon->GetName(), *Upgraded->GetName(), Price.GetValue());
    SendServiceStatEvent(Context, Player, L"Athena.Quests.TandemService.UpgradeWeapon", Upgraded);
    return AdvanceConversation();
}

// The requirement (intact, 15.00 0x246DDA0) has checked who can hire whom, how many and the price.
FConversationTaskResult UFortConversationTaskNode_HireNPC::ExecuteTaskNode_Implementation(const FConversationContext& Context) const
{
    AFortPlayerControllerAthena* const Player = GetPlayer(Context);
    UFortPawnComponent_Convert* const Converter = UFortPawnComponent_Convert::Get(GetPlayerPawn(Player));
    AFortPawn* const Character = Cast<AFortPawn>(reinterpret_cast<UObject*>(UFortConversationContextLibrary::GetParticipantActorNPC(Context)));
    const TOptional<int32_t> Price = Converter && Character ? FindServicePrice(FName(L"HireNPC"), 0) : TOptional<int32_t>();
    if (!CanAfford(Context, Price))
    {
        return ReturnToCurrentClientChoice();
    }
    if (!Converter->ConvertPawn(Character))
    {
        UE_LOG(LogFortConversation, Warning, TEXT("%s can't take %s into service, the %d bars stay"), *Player->GetName(), *Character->GetName(), Price.GetValue());
        return ReturnToCurrentClientChoice();
    }
    ModifyCurrency(Player, -Price.GetValue());
    UE_LOG(LogFortConversation, Log, TEXT("%s hires %s for %d bars"), *Player->GetName(), *Character->GetName(), Price.GetValue());
    SendServiceStatEvent(Context, Player, L"Athena.Quests.TandemService.Hire");
    return AdvanceConversation();
}

FConversationTaskResult UFortConversationTaskNode_RevealDisguise::ExecuteTaskNode_Implementation(const FConversationContext& Context) const
{
    const AFortPawn* const Character = Cast<AFortPawn>(reinterpret_cast<UObject*>(UFortConversationContextLibrary::GetParticipantActorNPC(Context)));
    UFortPawnComponent_Disguise* const Disguise = UFortPawnComponent_Disguise::Get(Character);
    if (!Disguise || !Disguise->CanBeRevealed())
    {
        return ReturnToCurrentClientChoice();
    }
    Disguise->RevealDisguise();
    UE_LOG(LogFortConversation, Log, TEXT("%s is revealed: %d"), *Character->GetName(), !Disguise->CanBeRevealed());
    return AdvanceConversation();
}

// Source is what the ability asks for as its GetCurrentSourceObject (GA_NPCService_RiftToGo: an actor its rift leaves behind, and no
// rift without one). False when it couldn't be given, or not be started with bActivate.
static bool GiveServiceAbility(const AFortPawn* Pawn, UClass* AbilityClass, int32_t Level, UObject* Source, bool bActivate)
{
    UAbilitySystemComponent* const AbilitySystem = Pawn ? static_cast<UAbilitySystemComponent*>(Pawn->AbilitySystemComponent) : nullptr;
    UObject* const AbilityDefault = AbilityClass ? AbilityClass->GetDefaultObject() : nullptr;
    if (!AbilitySystem || !AbilityDefault)
    {
        return false;
    }
    UScriptStruct* const SpecStruct = FGameplayAbilitySpec::StaticStruct();
    TArray<uint8_t> SpecStorage;
    SpecStorage.AddZeroed(SpecStruct->GetStructureSize());
    SpecStruct->InitializeStruct(SpecStorage.GetData());
    FGameplayAbilitySpec& Spec = *reinterpret_cast<FGameplayAbilitySpec*>(SpecStorage.GetData());
    FGameplayAbilitySpecHandle NewHandle;
    NewHandle.GenerateNewHandle();
    Spec.Handle = NewHandle;
    Spec.Ability = static_cast<UGameplayAbility*>(AbilityDefault);
    Spec.Level = Level;
    Spec.InputID = INDEX_NONE;
    Spec.SourceObject = Source;
    // A passive ability (UFortGameplayAbility_ShowFutureStormCircle) starts as it is given (UFortGameplayAbility::OnGiveAbility, 16.20
    // CL-15987165 0x12A76C4). GiveAbilityAndActivateOnce then starts it a second time, is refused and takes it away again.
    constexpr int32_t ServerInitiated = 2;
    UFortGameplayAbility* const FortAbility = Cast<UFortGameplayAbility>(AbilityDefault);
    const bool bStartsAsGiven = bActivate && FortAbility && UFortGameplayAbility::HasActivationType() && FGameplayAbilitySpec::HasRemoveAfterActivation()
        && FortAbility->ActivationType == EFortGameplayAbilityActivation::GetPassive() && FortAbility->GetNetExecutionPolicyValue() >= ServerInitiated;
    if (bStartsAsGiven)
    {
        Spec.RemoveAfterActivation = true;
    }
    const FGameplayAbilitySpecHandle Handle = !NewHandle.IsValid() ? NewHandle : bActivate && !bStartsAsGiven ? AbilitySystem->GiveAbilityAndActivateOnce(Spec) : AbilitySystem->GiveAbility(Spec);
    SpecStruct->DestroyStruct(SpecStorage.GetData());
    FGameplayAbilitySpec* const Given = Handle.IsValid() ? AbilitySystem->FindAbilitySpecFromHandle(Handle) : nullptr;
    if (bStartsAsGiven)
    {
        return Given && Given->ActiveCount > 0;
    }
    UFortAbilitySystemComponent* const FortAbilitySystem = bActivate && Given ? Cast<UFortAbilitySystemComponent>(reinterpret_cast<UObject*>(AbilitySystem)) : nullptr;
    if (FortAbilitySystem)
    {
        TArray<UGameplayAbility*> Instances = Given->ReplicatedInstances;
        Instances.Append(Given->NonReplicatedInstances);
        for (UGameplayAbility* const Instance : Instances)
        {
            if (Instance && Instance->IsActive())
            {
                FortAbilitySystem->SetGameplayTimersFromMontage(Instance);
            }
        }
    }
    return Handle.IsValid();
}

// The price and whether the ability can start now are the requirement's (intact, 16.00 CL-15685441 0x4582BB8). Best guess of the rest.
FConversationTaskResult UFortConversationTaskNode_ApplyAbility::ExecuteTaskNode_Implementation(const FConversationContext& Context) const
{
    AFortPlayerControllerAthena* const Player = GetPlayer(Context);
    const AFortPawn* const Pawn = GetPlayerPawn(Player);
    const TOptional<int32_t> Price = Pawn ? FindServicePrice(PricingKey, 0) : TOptional<int32_t>();
    if (!CanAfford(Context, Price))
    {
        return ReturnToCurrentClientChoice();
    }
    UClass* const AbilityClass = GrantedAbility;
    if (!GiveServiceAbility(Pawn, AbilityClass, Level, reinterpret_cast<UObject*>(UFortConversationContextLibrary::GetParticipantActorNPC(Context)), bActivateImmediatelyOnGranting))
    {
        UE_LOG(LogFortConversation, Warning, TEXT("%s can't be given %s, the %d bars stay"), *Player->GetName(), AbilityClass ? *AbilityClass->GetName() : TEXT("an ability"), Price.GetValue());
        return ReturnToCurrentClientChoice();
    }
    ModifyCurrency(Player, -Price.GetValue());
    UE_LOG(LogFortConversation, Log, TEXT("%s buys %s for %d bars"), *Player->GetName(), *AbilityClass->GetName(), Price.GetValue());
    const FGameplayTag ServiceTag = ServiceGameplayTag;
    if (ServiceTag.IsValid())
    {
        SendServiceStatEvent(Context, Player, *ServiceTag.TagName.ToString());
    }
    return AdvanceConversation();
}

// The requirement (intact, 16.00 CL-15685441 0x4582F88) asks for the price of this row and that no such ability runs.
FConversationTaskResult UFortConversationTaskNode_ShowFutureStormCircle::ExecuteTaskNode_Implementation(const FConversationContext& Context) const
{
    AFortPlayerControllerAthena* const Player = GetPlayer(Context);
    const AFortPawn* const Pawn = GetPlayerPawn(Player);
    const TOptional<int32_t> Price = Pawn ? FindServicePrice(FName(L"ShowFutureStormCircle"), 0) : TOptional<int32_t>();
    if (!CanAfford(Context, Price))
    {
        return ReturnToCurrentClientChoice();
    }
    if (!GiveServiceAbility(Pawn, GrantedAbility, Level, reinterpret_cast<UObject*>(UFortConversationContextLibrary::GetParticipantActorNPC(Context)), true))
    {
        UE_LOG(LogFortConversation, Warning, TEXT("%s can't be shown the storm circle after the next, the %d bars stay"), *Player->GetName(), Price.GetValue());
        return ReturnToCurrentClientChoice();
    }
    ModifyCurrency(Player, -Price.GetValue());
    UE_LOG(LogFortConversation, Log, TEXT("%s buys the storm circle after the next for %d bars"), *Player->GetName(), Price.GetValue());
    SendServiceStatEvent(Context, Player, L"Athena.Quests.TandemService.ShowFutureStormCircle");
    return AdvanceConversation();
}

// Who has a gift of whom: one of each character in a match.
struct FGivenGift
{
    TWeakObjectPtr<UFortNPCConversationParticipantComponent> Character;
    TWeakObjectPtr<AFortPlayerControllerAthena> Player;
};
static TArray<FGivenGift> GivenGifts;

// Best guess (nothing but the base's empty result is left in 16.00 CL-15685441, 0x457E858): one gift of each character for a
// player, of a kind drawn by weight. The build's data and its effects say what it is, and the client's handler what is shown.
FConversationTaskResult UFortConversationTaskNode_GiveGift::ExecuteTaskNode_Implementation(const FConversationContext& Context) const
{
    GiveGift(Context);
    return AdvanceConversation();
}

void UFortConversationTaskNode_GiveGift::GiveGift(const FConversationContext& Context)
{
    AFortPlayerControllerAthena* const Player = GetPlayer(Context);
    UFortNPCConversationParticipantComponent* const Character = GetPlayerPawn(Player) ? UFortNPCConversationParticipantComponent::Get(Context) : nullptr;
    for (int32_t Index = GivenGifts.Num() - 1; Index >= 0; --Index)
    {
        if (!GivenGifts[Index].Character.Get() || !GivenGifts[Index].Player.Get())
        {
            GivenGifts.RemoveAt(Index);
        }
        else if (GivenGifts[Index].Character.Get() == Character && GivenGifts[Index].Player.Get() == Player)
        {
            return;
        }
    }
    const FNPCConversationGiftRow* const GiftType = Character ? Character->PickGiftType(reinterpret_cast<AController*>(Player)) : nullptr;
    if (!GiftType)
    {
        return;
    }
    FGivenGift Given;
    Given.Character = Character;
    Given.Player = Player;
    GivenGifts.Add(Given);

    const FGameplayTag GiftTag = GiftType->GiftTag;
    const FConversationGiftTypeDefinition* const Definition = static_cast<UFortConversationGiftTypeDefinitions*>(Character->GiftTypeDefinitions)->Find(GiftTag);
    AController* const CharacterController = reinterpret_cast<AController*>(static_cast<AFortAthenaAIBotController*>(Character->BotControllerOwner));
    TArray<FEffectUIParameters> UIParameters;
    const TArray<UFortControllerEffect*>& Effects = Definition->Effects;
    for (const UFortControllerEffect* const Effect : Effects)
    {
        if (Effect)
        {
            Effect->ApplyEffect(reinterpret_cast<AController*>(Player), CharacterController, GiftTag, UIParameters);
        }
    }
    UE_LOG(LogFortConversation, Log, TEXT("%s has %s's gift %s, %d to show"), *Player->GetName(), *Character->GetName(), *GiftTag.TagName.ToString(), UIParameters.Num());

    const UGiftUINotificationHandler* const Handler = Definition->UINotificationType;
    UFortPlayerConversationComponent* const PlayerConversation = Handler && Handler->IsA(UFortUINotificationHandler_ReceivedGiftItem::StaticClass()) ? UFortPlayerConversationComponent::Get(reinterpret_cast<AController*>(Player)) : nullptr;
    const bool bEveryOne = PlayerConversation && static_cast<const UFortUINotificationHandler_ReceivedGiftItem*>(Handler)->bCanGenerateMultipleNotifications;
    for (int32_t Index = 0; PlayerConversation && Index < (bEveryOne ? UIParameters.Num() : FMath::Min(UIParameters.Num(), 1)); ++Index)
    {
        // Epic's client reads them the same way (0x45657B4).
        FString ItemDefinitionPath;
        int32_t Count = 0;
        for (const TPair<FString, FString>& Parameter : UIParameters[Index].ParameterKeyValuePairs)
        {
            if (Parameter.Key.Equals(FString(L"ItemDefinitionPath")))
            {
                ItemDefinitionPath = Parameter.Value;
            }
            else if (Parameter.Key.Equals(FString(L"Count")))
            {
                Count = FCString::Atoi(*Parameter.Value);
            }
        }
        PlayerConversation->ClientReceiveConversationGiftUINotification(ItemDefinitionPath, Count);
    }
    SendServiceStatEvent(Context, Player, *GiftTag.TagName.ToString(), nullptr, L"ReceivedNPCGift");
}

// The challenger's banner for the duel, and for who won it. Best guess at the place: the ability is whole in the build, waits for
// Event.Tandem.Duel.Started (Instigator the challenger, Target the character) and nothing left in 16.00 CL-15685441 or 16.10
// CL-15913292, code or Blueprint, gives it or reads that native tag to send it.
static void ObserveDuel(AFortPlayerPawn* Challenger, AFortPlayerPawn* Character, UClass* AbilityClass)
{
    UAbilitySystemComponent* const AbilitySystem = Challenger ? static_cast<UAbilitySystemComponent*>(Challenger->AbilitySystemComponent) : nullptr;
    if (!AbilitySystem || !Character || !AbilityClass)
    {
        return;
    }
    FGameplayAbilitySpec* const Spec = AbilitySystem->FindAbilitySpecFromClass(AbilityClass);
    if (Spec && Spec->ActiveCount > 0)
    {
        // One instance sees to all of a player's duels; running, it isn't started a second time.
        const TArray<UGameplayAbility*>& Instances = Spec->ReplicatedInstances;
        for (UGameplayAbility* const Instance : Instances)
        {
            if (UFortGameplayAbility_ObserveDuels* const Observer = Cast<UFortGameplayAbility_ObserveDuels>(Instance))
            {
                Observer->AddDuel(Challenger, Character);
                return;
            }
        }
    }
    if (!Spec && !GiveServiceAbility(Challenger, AbilityClass, 1, nullptr, false))
    {
        UE_LOG(LogFortConversation, Warning, TEXT("%s can't be given %s, so the duel has no banner"), *Challenger->GetName(), *AbilityClass->GetName());
        return;
    }
    UAbilitySystemBlueprintLibrary::SendGameplayEventToActor(reinterpret_cast<AActor*>(Challenger), FGameplayTag{ FName(L"Event.Tandem.Duel.Started", FNAME_Find) }, [&](FGameplayEventData& Payload)
    {
        Payload.Instigator = reinterpret_cast<AActor*>(Challenger);
        Payload.Target = reinterpret_cast<AActor*>(Character);
    });
}

// ChallengeNPC_C has told the character's Blueprint who challenges it (SetChallenger: the duel's effect, its prize) and calls
// this. Best guess of what is left to do: they are enemies from now on.
FConversationTaskResult UFortConversationTaskNode_DuelNPC::ExecuteTaskNode_Implementation(const FConversationContext& Context) const
{
    AActor* const Character = UFortConversationContextLibrary::GetParticipantActorNPC(Context);
    const AFortPlayerControllerAthena* const Player = GetPlayer(Context);
    AFortPawn* const Challenger = GetPlayerPawn(Player);
    if (!Character || !Challenger)
    {
        return ReturnToCurrentClientChoice();
    }
    UFortAffiliationFunctionLibrary::ChangeAttitudeBetweenActors(reinterpret_cast<UObject*>(Character), Character, reinterpret_cast<AActor*>(Challenger), EFortFactionAttitude::GetHostile());
    UE_LOG(LogFortConversation, Log, TEXT("%s duels %s"), *Challenger->GetName(), *Character->GetName());
    // Best guess at place and order: 21.40's body is stripped too, and nothing left in 15.00 CL-14835335 or 15.10 CL-15014719
    // reads the native tag Event.Tandem.Duel.BounceBack. It is the only trigger of GAB_Tandem_KnockbackPlayers, which every
    // character holds (GAS_Tandem): that throws every player near it, the challenger too, but no Pawn.Athena.NPC, away
    // from the payload's Instigator, which has to be a pawn. Who is hostile makes no difference to it.
    UAbilitySystemBlueprintLibrary::SendGameplayEventToActor(Character, FGameplayTag{ FName(L"Event.Tandem.Duel.BounceBack", FNAME_Find) }, [&](FGameplayEventData& Payload)
    {
        Payload.Instigator = Character;
        Payload.Target = reinterpret_cast<AActor*>(Challenger);
    });
    if (Member_DuelObserverAbility.IsAvailable() && UFortGameplayAbility_ObserveDuels::StaticClass())
    {
        ObserveDuel(Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(Challenger)), Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(Character)), DuelObserverAbility.LoadSynchronous());
    }
    SendServiceStatEvent(Context, Player, L"Athena.Quests.TandemService.Duel");
    return AdvanceConversation();
}

UFortItemDefinition* UFortConversationTaskNode_GrantQuest::GetQuest(const FConversationContext& Context) const
{
    if (IsA<UFortConversationTaskNode_GrantSlottedQuest>())
    {
        const UFortNPCConversationParticipantComponent* const Component = UFortNPCConversationParticipantComponent::Get(Context);
        return Component ? Component->GetSupportedQuest(static_cast<const UFortConversationTaskNode_GrantSlottedQuest*>(this)->QuestSlot) : nullptr;
    }
    return IsA<UFortConversationTaskNode_GrantStaticQuest>() ? static_cast<const UFortConversationTaskNode_GrantStaticQuest*>(this)->QuestToGrantPtr.LoadSynchronous() : nullptr;
}

static bool HasOrDidQuest(const AFortPlayerController* Player, const UFortItemDefinition* Quest)
{
    UFortQuestManager* const QuestManager = Player ? Player->GetQuestManager(ESubGame::GetAthena()) : nullptr;
    if (!QuestManager)
    {
        return true;
    }
    for (UFortQuestItem* const Active : QuestManager->ActiveTransientQuests)
    {
        if (Active && static_cast<const UFortItemDefinition*>(Active->GetQuestDefinition()) == Quest)
        {
            return true;
        }
    }
    return QuestManager->HasCompletedTransientQuest(Quest);
}

FConversationTaskResult UFortConversationTaskNode_GrantQuest::ExecuteTaskNode_Implementation(const FConversationContext& Context) const
{
    const AFortPlayerControllerAthena* const Player = GetPlayer(Context);
    const UFortQuestItemDefinition* const Quest = Cast<UFortQuestItemDefinition>(static_cast<UObject*>(GetQuest(Context)));
    UFortControllerComponent_TransientQuests* const PlayerQuests = UFortControllerComponent_TransientQuests::Get(Player);
    if (!Quest || !PlayerQuests || !UFortControllerComponent_TransientQuests::CanGrantTransientQuest() || HasOrDidQuest(Player, Quest))
    {
        return ReturnToCurrentClientChoice();
    }
    const bool bToSquad = Quest->bGrantTransientQuestToSquad
        || (IsA<UFortConversationTaskNode_GrantSlottedQuest>() && static_cast<const UFortConversationTaskNode_GrantSlottedQuest*>(this)->bGrantQuestToSquad);
    PlayerQuests->GrantTransientQuest(Quest);
    // The build's grant is one player's (15.00 CL-14835335 0x1FC0390).
    const AFortPlayerStateAthena* const PlayerState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Player->PlayerState)));
    const TArray<UFortControllerComponent_TransientQuests*> Squad = bToSquad ? UFortControllerComponent_TransientQuests::GetLivingSquadComponents(PlayerState) : TArray<UFortControllerComponent_TransientQuests*>();
    for (UFortControllerComponent_TransientQuests* const Squadmate : Squad)
    {
        const AFortPlayerController* const Controller = Cast<AFortPlayerController>(reinterpret_cast<UObject*>(Squadmate->GetOwner()));
        if (Squadmate != PlayerQuests && !HasOrDidQuest(Controller, Quest))
        {
            Squadmate->GrantTransientQuest(Quest);
        }
    }
    UE_LOG(LogFortConversation, Log, TEXT("%s takes the quest %s%s"), *Player->GetName(), *Quest->GetName(), bToSquad ? TEXT(" for the squad") : TEXT(""));
    return AdvanceConversation();
}

// The node names no quest: the event goes to every quest that is ready (SendStatEventToQuests). Without a quest manager the
// build's aborts.
FConversationTaskResult UFortConversationTaskNode_TurnInQuest::ExecuteTaskNode_Implementation(const FConversationContext& Context) const
{
    const AFortPlayerControllerAthena* const Player = GetPlayer(Context);
    UFortQuestManager* const QuestManager = Player ? Player->GetQuestManager(ESubGame::GetAthena()) : nullptr;
    if (!QuestManager)
    {
        return FConversationTaskResult();
    }
    QuestManager->SendNamedStatEvent(L"AthenaTurnInQuest", reinterpret_cast<UObject*>(UFortConversationContextLibrary::GetParticipantActorNPC(Context)), FGameplayTagContainer(), FGameplayTagContainer(), 1, false);
    UE_LOG(LogFortConversation, Log, TEXT("%s turns in what is ready"), *Player->GetName());
    return AdvanceConversation();
}

TArray<AActor*> UFortConversationTaskNode_FindActorByClass::GetFoundActors(const FConversationContext& Context, FFindActorByClassData& OutFilterData) const
{
    using FGetFoundActors = TArray<AActor*>* (*)(const UFortConversationTaskNode_FindActorByClass*, TArray<AActor*>*, const FConversationContext&, FFindActorByClassData*);
    static const FGetFoundActors GetFoundActorsNative = [this]() -> FGetFoundActors
    {
        void* const* const VTable = *reinterpret_cast<void* const* const*>(this);
        const int32_t Index = GetGatherChoicesIndex();
        return reinterpret_cast<FGetFoundActors>(Finder::FindActorByClassGetFoundActors(reinterpret_cast<uintptr_t>(VTable[Index - 2]), reinterpret_cast<uintptr_t>(VTable[Index + 3])));
    }();
    // The native makes the array in place.
    alignas(TArray<AActor*>) uint8_t Storage[sizeof(TArray<AActor*>)];
    if (!GetFoundActorsNative)
    {
        return TArray<AActor*>();
    }
    TArray<AActor*>* const Found = GetFoundActorsNative(this, reinterpret_cast<TArray<AActor*>*>(Storage), Context, &OutFilterData);
    TArray<AActor*> Result = *Found;
    Found->~TArray();
    return Result;
}

// Best guess: what was found is marked for the player, and for the squad where the data says so. The requirement (intact, 15.00
// 0x246DC90) has checked that there is something and the price. What is found is the build's own search (16.00 0x454A4A8): the
// nearest to the player within MaxRadius, at most MaxToFind. BountiesGameData has one car within 100 m (Automobile.MaxToFind 1),
// so next to the car the player came in it marks that one, and the client takes
// the marker away after PlayerMarkerConfig.SpecialServerMarkerTTL, 15 s (#1306).
FConversationTaskResult UFortConversationTaskNode_FindActorByClass::ExecuteTaskNode_Implementation(const FConversationContext& Context) const
{
    AFortPlayerControllerAthena* const Player = GetPlayer(Context);
    UAthenaMarkerComponent* const Markers = Player && AFortPlayerControllerAthena::MarkerComponentOffset() >= 0 ? static_cast<UAthenaMarkerComponent*>(Player->MarkerComponent) : nullptr;
    const UScriptStruct* const DataStruct = FFindActorByClassData::StaticStruct();
    if (!Markers || !DataStruct)
    {
        return ReturnToCurrentClientChoice();
    }
    TArray<uint8_t> Buffer;
    Buffer.AddZeroed(DataStruct->GetStructureSize());
    DataStruct->InitializeStruct(Buffer.GetData());
    FFindActorByClassData& FilterData = *reinterpret_cast<FFindActorByClassData*>(Buffer.GetData());
    const TArray<AActor*> FoundActors = GetFoundActors(Context, FilterData);
    const int32_t Price = static_cast<int32_t>(FilterData.Price.GetValueAtLevel(FilterData.Rarity.GetValueAtLevel(0.0f)));
    const bool bShowToSquad = FilterData.ShowToSquad.GetValueAtLevel(0.0f) > 0.0f;
    const bool bShowMarkerDetails = FilterData.ShowMarkerDetails.GetValueAtLevel(0.0f) > 0.0f;
    DataStruct->DestroyStruct(Buffer.GetData());
    if (FoundActors.Num() == 0 || !ModifyCurrency(Player, -Price))
    {
        return ReturnToCurrentClientChoice();
    }
    const AFortPawn* const PlayerPawn = GetPlayerPawn(Player);
    FString Places;
    for (AActor* const Actor : FoundActors)
    {
        Markers->AddServerMarker(Actor, bShowToSquad, bShowMarkerDetails);
        const float Distance = PlayerPawn && Actor ? PlayerPawn->GetDistanceTo(Actor) : 0.0f;
        Places += FString::Printf(TEXT("%s%s %.0f m away"), Places.IsEmpty() ? TEXT("") : TEXT(", "), *GetNameSafe(reinterpret_cast<UObject*>(Actor)), Distance / 100.0f);
    }
    UE_LOG(LogFortConversation, Log, TEXT("%s learns of %d places for %d bars: %s"), *Player->GetName(), FoundActors.Num(), Price, *Places);
    SendServiceStatEvent(Context, Player, L"Athena.Quests.TandemService.Intel");
    return AdvanceConversation();
}

EConversationRequirementResult UFortConversationTaskNode_GrantPlayerBounty::IsRequirementSatisfied_Implementation(const FConversationContext& Context) const
{
    const AFortPlayerControllerAthena* const Player = GetPlayer(Context);
    const UFortControllerComponent_TransientQuests* const PlayerQuests = UFortControllerComponent_TransientQuests::Get(Player);
    const AFortPlayerStateAthena* const PlayerState = Player ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Player->PlayerState))) : nullptr;
    if (!PlayerQuests || !PlayerState)
    {
        return EConversationRequirementResult::FailedAndHidden;
    }
    const TOptional<int32_t> BountyPrice(static_cast<int32_t>(Price.GetValueAtLevel(Rarity.GetValueAtLevel(0.0f))));
    return !static_cast<AFortPlayerStateAthena*>(PlayerQuests->TrackedHunterBountyTarget) && CanAfford(Context, BountyPrice)
            && FindBountyTarget(PlayerState)
        ? EConversationRequirementResult::Passed : EConversationRequirementResult::FailedButVisible;
}

FConversationTaskResult UFortConversationTaskNode_GrantPlayerBounty::ExecuteTaskNode_Implementation(const FConversationContext& Context) const
{
    AFortPlayerControllerAthena* const Player = GetPlayer(Context);
    const TOptional<int32_t> BountyPrice(static_cast<int32_t>(Price.GetValueAtLevel(Rarity.GetValueAtLevel(0.0f))));
    if (!Player || !CanAfford(Context, BountyPrice) || !GrantPlayerBounty(Player, UFortConversationContextLibrary::GetParticipantActorNPC(Context)))
    {
        return ReturnToCurrentClientChoice();
    }
    ModifyCurrency(Player, -BountyPrice.GetValue());
    SendServiceStatEvent(Context, Player, L"Athena.Quests.TandemService.PlayerBounty");
    return AdvanceConversation();
}
