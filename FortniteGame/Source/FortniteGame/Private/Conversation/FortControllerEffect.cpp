#include "pch.h"
#include "Conversation/FortControllerEffect.h"
#include "Athena/AI/FortAthenaAIBotController.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Conversation/FortNPCConversationParticipantComponent.h"
#include "Finder.h"
#include "FortAssetManager.h"
#include "FortGameData.h"
#include "FortKismetLibrary.h"
#include "GameFramework/Pawn.h"
#include "Hooks.h"
#include "Items/FortInventory.h"
#include "Items/FortItemDefinition.h"
#include "Items/FortLootPackage.h"
#include "Logging/LogMacros.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortConversation, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortConversation)

bool UFortControllerRequirement::IsRequirementMet(AController* Controller, AActor* OtherActor, AController* OtherController) const
{
    Reflection::FParams Params(FindStaticFunction_IsRequirementMet());
    if (FControllerRequirementTestContext* const RequestContext = FControllerRequirementTestContext::StaticStruct()
            ? static_cast<FControllerRequirementTestContext*>(Params.GetAddress(L"RequestContext")) : nullptr)
    {
        RequestContext->OtherController = OtherController;
        RequestContext->OtherActor = OtherActor;
    }
    return Params.Set(L"Controller", Controller) && Params.Call(const_cast<UFortControllerRequirement*>(this)) && Params.Take<bool>(L"ReturnValue");
}

void UFortControllerEffect::ApplyEffect(AController* TargetController, AController* InstigatingController, const FGameplayTag& ContextTag, TArray<FEffectUIParameters>& OutUIParameters) const
{
    Reflection::FParams Params(FindStaticFunction_ApplyEffect(), true);
    FEffectRequestContext* const RequestContext = static_cast<FEffectRequestContext*>(Params.GetAddress(L"RequestContext"));
    if (!RequestContext || !Params.Set(L"TargetController", TargetController))
    {
        return;
    }
    RequestContext->InstigatingController = InstigatingController;
    FGameplayTagContainer& ContextTags = RequestContext->ContextTags;
    ContextTags.AddTag(ContextTag);
    RequestContext->OutUIParameters() = &OutUIParameters;
    Params.Call(const_cast<UFortControllerEffect*>(this));
}

// Best guess: stripped in 16.00 (CL-15685441), whose class has the base's empty body. The character's own gift items (or
// everybody's: 16.00 has one row, LTG_NPC_Gift) name a loot tier group, one of whose packages is given OverrideNumDrops times.
void UFortControllerEffect_NPCGiveItem::ApplyEffectInternal_ImplementationHK(const UFortControllerEffect_NPCGiveItem* Effect, AController* TargetController, const FEffectRequestContext& RequestContext)
{
    // The linker shares the vtable with classes that add no virtual of their own (16.30 CL-16163563 0x6E70AD0, 16.40 CL-16218553
    // 0x6C38AC8: UFortControllerEffect, UFortControllerEffect_NPCGiveGift, UEnvQueryContext and others). The slot is empty in theirs.
    if (!Effect->IsA(StaticClass()))
    {
        return;
    }
    AFortPlayerControllerAthena* const Player = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(TargetController));
    AController* const Character = RequestContext.InstigatingController;
    const APawn* const Pawn = Character ? static_cast<APawn*>(Character->Pawn) : nullptr;
    const TArray<UActorComponent*> Components = Pawn ? Pawn->GetComponentsByClass(UFortNPCConversationParticipantComponent::StaticClass()) : TArray<UActorComponent*>();
    const FNPCGiftItemInventoryRow* const Gift = Player && Components.Num() > 0 ? static_cast<UFortNPCConversationParticipantComponent*>(Components[0])->PickGiftItem() : nullptr;
    if (!Gift)
    {
        return;
    }
    const int32_t WorldLevel = Gift->LootLevel;
    const FGameplayTagContainer LootTags = Gift->LootTags;
    TArray<FFortLootTierRow> Rows;
    float TotalWeight = 0.0f;
    FName LootTierKey;
    int32_t LootTier = 0;
    UFortLootTier::GetLootTierRows(Rows, TotalWeight, Gift->LootTier, WorldLevel, -1, LootTags, Reflection::InvalidEnumValue);
    UFortGameData* const GameData = UFortAssetManager::Get().GetGameData();
    const FFortLootTierData* const TierData = GameData && UFortLootTier::PickLootTierFromRows(LootTierKey, LootTier, TotalWeight, Rows, nullptr)
        ? GameData->FindLootTierDataRow(LootTierKey, L"UFortControllerEffect_NPCGiveItem") : nullptr;
    const int32_t NumDrops = !TierData ? 0 : Gift->OverrideNumDrops > 0 ? static_cast<int32_t>(Gift->OverrideNumDrops) : static_cast<int32_t>(TierData->NumLootPackageDrops);
    for (int32_t Drop = 0; Drop < NumDrops; ++Drop)
    {
        TStructArray<FFortItemEntry> Items;
        UFortLootPackage::PickLootDropsFromLootPackage(Items, TierData->LootPackage, WorldLevel, 0, nullptr, LootTags, false);
        for (int32_t Index = 0; Index < Items.Num(); ++Index)
        {
            UFortWorldItemDefinition* const Item = Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(Items[Index].ItemDefinition));
            if (!Item)
            {
                continue;
            }
            const int32_t Count = Items[Index].Count;
            UFortKismetLibrary::K2_GiveItemToPlayer(Player, Item, Count, true, 1, true, true);
            UE_LOG(LogFortConversation, Log, TEXT("%s gives %s %s x%d"), *Character->GetName(), *Player->GetName(), *Item->GetName(), Count);
            if (TArray<FEffectUIParameters>* const UIParameters = RequestContext.OutUIParameters())
            {
                FEffectUIParameters Parameters;
                Parameters.ParameterKeyValuePairs.Add(FString(L"ItemDefinitionPath"), Item->GetPathName());
                Parameters.ParameterKeyValuePairs.Add(FString(L"Count"), FString::FromInt(Count));
                UIParameters->Add(MoveTemp(Parameters));
            }
        }
    }
}

void UFortControllerEffect_NPCGiveItem::HookVTable()
{
#if WITH_SERVER_CODE
    UObject* const Default = StaticClass() ? StaticClass()->GetDefaultObject() : nullptr;
    UObject* const BaseDefault = Default && FEffectRequestContext::StaticStruct() ? UFortControllerEffect::StaticClass()->GetDefaultObject() : nullptr;
    const int32_t Index = BaseDefault ? Finder::ImplementationIndex(UFortControllerEffect::FindStaticFunction_ApplyEffectInternal()) : -1;
    if (Index <= 0)
    {
        return;
    }
    void** const VTable = *reinterpret_cast<void***>(Default);
    if (VTable[Index] != (*reinterpret_cast<void***>(BaseDefault))[Index])
    {
        UE_LOG(LogFortConversation, Log, TEXT("Finder: UFortControllerEffect_NPCGiveItem::ApplyEffectInternal is the build's own, left alone"));
        return;
    }
    Hooks::SwapVTable(L"UFortControllerEffect_NPCGiveItem::ApplyEffectInternal_Implementation", VTable, Index, reinterpret_cast<void*>(&ApplyEffectInternal_ImplementationHK));
#endif
}

bool FConversationGiftTypeDefinition::AreRequirementsMet(AController* Controller, AActor* OtherActor) const
{
    // RequireAll is 0, RequireAny 1.
    const bool bRequireAny = RequirementMatchPolicy == 1;
    const TArray<UFortControllerRequirement*>& Conditions = Requirements;
    for (const UFortControllerRequirement* const Requirement : Conditions)
    {
        if (Requirement && Requirement->IsRequirementMet(Controller, OtherActor) == bRequireAny)
        {
            return bRequireAny;
        }
    }
    return !bRequireAny || Conditions.Num() == 0;
}

const FConversationGiftTypeDefinition* UFortConversationGiftTypeDefinitions::Find(const FGameplayTag& GiftTag) const
{
    const UScriptStruct* const ValueStruct = FConversationGiftTypeDefinition::StaticStruct();
    if (!ValueStruct)
    {
        return nullptr;
    }
    const FScriptMapLayout Layout = FScriptMap::GetScriptLayout(sizeof(FGameplayTag), alignof(FGameplayTag), ValueStruct->GetStructureSize(), ValueStruct->GetMinAlignment());
    const FScriptMap& Definitions = GiftDefinitionsByGiftTag;
    for (int32_t Index = 0; Index < Definitions.GetMaxIndex(); ++Index)
    {
        if (Definitions.IsValidIndex(Index) && *reinterpret_cast<const FGameplayTag*>(Definitions.GetData(Index, Layout)) == GiftTag)
        {
            return reinterpret_cast<const FConversationGiftTypeDefinition*>(Definitions.GetData(Index, Layout) + Layout.ValueOffset);
        }
    }
    return nullptr;
}
