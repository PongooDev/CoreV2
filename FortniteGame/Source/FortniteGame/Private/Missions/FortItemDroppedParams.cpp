#include "pch.h"
#include "Missions/FortItemDroppedParams.h"
#include "Configuration.h"
#include "Engine/World.h"
#include "FortGameState.h"
#include "Missions/FortMissionLibrary.h"
#include "Items/FortItemDefinition.h"
#include "Player/FortPlayerController.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"

bool UFortItemDroppedParams::SetParams(UFortWorldItemDefinition* DroppedItemDefinition, AFortPlayerController* DroppedBy, int32_t AmountDropped)
{
    Reflection::FParams Params(StaticFunction_SetParams());
    // 13.20's names: the amount is _AmountCollected here too, as UFortItemCollectedParams calls its own.
    if (!Params.Has(L"_DroppedItemDefinition") || !Params.Has(L"_DroppedBy") || !Params.Has(L"_AmountCollected"))
    {
        return false;
    }
    Params.Set(L"_DroppedItemDefinition", DroppedItemDefinition);
    Params.Set(L"_DroppedBy", DroppedBy);
    Params.Set(L"_AmountCollected", AmountDropped);
    return Params.Call(this);
}

void UFortItemDroppedParams::SendItemDropped(AFortPlayerController* DroppedBy, UFortWorldItemDefinition* DroppedItemDefinition, int32_t AmountDropped)
{
#if WITH_SERVER_CODE
    // The mission event a dropped item sends: Save the World's collect objectives (Gen_Collect: the BluGlo of Eliminate and
    // Collect, Resupply and Fight the Storm's tutorial) count what is still held 0.2 s after it. Nothing in 13.20's exe
    // builds these parameters: Epic's sender went with the stripped drop.
    if (!DroppedBy || !DroppedItemDefinition || AmountDropped <= 0 || !StaticClass() || !FindStaticFunction_SetParams())
    {
        return;
    }
    // Save the World's missions only: a Battle Royale or Creative match drops far too much to make an object for each,
    // and nothing there listens. Creative has a mission manager of its own (AAthenaCreativeRift), so that alone won't do.
    UWorld* const World = Configuration::Get().IsBattleRoyale() ? nullptr : DroppedBy->GetWorld();
    AFortGameState* const GameState = World ? Cast<AFortGameState>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    if (!GameState || !AFortGameState::HasMissionManager() || !GameState->MissionManager)
    {
        return;
    }
    const FName ItemDropped(L"ItemDropped", FNAME_Find);
    if (ItemDropped.IsNone())
    {
        return;
    }
    UObject* const TransientPackage = StaticFindObject(nullptr, nullptr, L"/Engine/Transient");
    UFortItemDroppedParams* const Params = NewObject<UFortItemDroppedParams>(TransientPackage, StaticClass());
    if (Params && Params->SetParams(DroppedItemDefinition, DroppedBy, AmountDropped))
    {
        UFortMissionLibrary::ExecuteMissionEvent(DroppedBy, ItemDropped, Params);
    }
#endif
}
