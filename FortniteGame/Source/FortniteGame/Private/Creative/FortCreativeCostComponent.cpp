#include "pch.h"
#include "Creative/FortCreativeCostComponent.h"
#include "Building/BuildingSMActor.h"
#include "Finder.h"
#include "Pawns/FortPawn.h"
#include "Hooks.h"
#include "Items/FortInventory.h"
#include "Items/FortItem.h"
#include "Items/FortItemDefinition.h"
#include "Logging/LogMacros.h"
#include "Natives.h"
#include "ObjectLayout.h"
#include "Player/FortPlayerController.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/Stack.h"
#include "UObject/UnrealType.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortCreativeCost, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortCreativeCost)

// 16.00 (CL-15685441) has lost AFortPlayerController::RemoveFortItemFromPlayer (an empty call on older builds, which
// AFortPlayerController's hooks redirect): the function still checks the player can pay, walks the materials and takes nothing.
bool UFortCreativeCostComponent::TakeWorldResourcesFromPlayer(AFortPawn* Pawn)
{
    if (!TakeWorldResourcesFromPlayerOG(this, Pawn))
    {
        return false;
    }
#if WITH_SERVER_CODE
    AFortPlayerController* const PlayerController = Cast<AFortPlayerController>(static_cast<AController*>(Pawn->Controller));
    AFortInventory* const WorldInventory = PlayerController ? static_cast<AFortInventory*>(PlayerController->WorldInventory) : nullptr;
    if (!WorldInventory || CallVirtual<bool>(PlayerController, HasInfiniteResourcesIndex))
    {
        return true;
    }
    static const UProperty* const ResourceTypeProperty = UFortResourceItemDefinition::StaticClass()->FindPropertyByName(FName(L"ResourceType", FNAME_Find));
    const TArray<int32_t>& Costs = ItemCosts;
    // A copy: what is used up leaves the list.
    FFortItemList& ItemList = WorldInventory->Inventory;
    const TArray<UFortWorldItem*> Items = static_cast<TArray<UFortWorldItem*>&>(ItemList.ItemInstances);
    for (UFortWorldItem* const Item : Items)
    {
        const UFortResourceItemDefinition* const Resource = Item ? Cast<UFortResourceItemDefinition>(Item->GetItemDefinitionBP()) : nullptr;
        const int32_t Type = Resource ? *(reinterpret_cast<const uint8_t*>(Resource) + ResourceTypeProperty->GetOffset_ForInternal()) : Costs.Num();
        // Older builds' call, with the cost for each stack of the material as it is there.
        if (Type < Costs.Num() && Costs[Type] > 0)
        {
            const int32_t Taken = PlayerController->RemoveFortItemFromPlayer(Item, Costs[Type], true);
            UE_LOG(LogFortCreativeCost, Log, TEXT("%s pays %d of %d %s"), *PlayerController->GetName(), Taken, Costs[Type], *Resource->GetName());
        }
    }
#endif
    return true;
}

bool UFortCreativeCostComponent::TakeWorldResourcesFromPlayerHK(UFortCreativeCostComponent* This, AFortPawn* Pawn)
{
    return This->TakeWorldResourcesFromPlayer(Pawn);
}

DEFINE_FUNCTION(UFortCreativeCostComponent::execTakeWorldResourcesFromPlayer)
{
    P_GET_OBJECT(AFortPawn, Z_Param_Pawn);
    P_FINISH;
    P_NATIVE_BEGIN;
    *static_cast<bool*>(RESULT_PARAM) = Z_Param_Pawn && static_cast<UFortCreativeCostComponent*>(Context)->TakeWorldResourcesFromPlayer(Z_Param_Pawn);
    P_NATIVE_END;
}

void UFortCreativeCostComponent::HookNatives()
{
#if WITH_SERVER_CODE
    UFunction* const Function = StaticClass() && Finder::HasColdPieces() ? FindStaticFunction_TakeWorldResourcesFromPlayer() : nullptr;
    if (!Function || !Member_ItemCosts.IsAvailable() || !UFortResourceItemDefinition::StaticClass()
        || !UFortResourceItemDefinition::StaticClass()->FindPropertyByName(FName(L"ResourceType", FNAME_Find)) || (!Natives::FFrame_Step && !Finder::ResolveScriptFrame()))
    {
        return;
    }
    // The walk that takes nothing ends in: test rax, rax (the item's definition); jz; call UFortResourceItemDefinition::StaticClass
    // (0x18C7910), its result unread; add rbx, 8. The exec (0x4D1FD18, at 0x4D1FFFF) has one, and the function the pickups' own
    // give calls (0x45BF270, called at 0x42F31F6) the other.
    const auto TakesNothing = [](uintptr_t Call)
    {
        const uint8_t* const Code = reinterpret_cast<const uint8_t*>(Call);
        return Finder::IsReadable(Code - 5, 14) && Code[-5] == 0x48 && Code[-4] == 0x85 && Code[-3] == 0xC0 && Code[-2] == 0x74 && Code[-1] == 0x05
            && Code[0] == 0xE8 && Code[5] == 0x48 && Code[6] == 0x83 && Code[7] == 0xC3 && Code[8] == 0x08;
    };
    const uintptr_t Exec = reinterpret_cast<uintptr_t>(Function->GetNativeFunc());
    uintptr_t ClassGetter = 0;
    for (const auto& [Site, Target] : Finder::DecodedDirectCalls(Exec))
    {
        ClassGetter = TakesNothing(Site) ? Target : ClassGetter;
    }
    uintptr_t Take = 0;
    int32_t NumTakes = 0;
    for (const uintptr_t Site : ClassGetter ? Finder::CallsTo(ClassGetter, false) : std::vector<uintptr_t>())
    {
        const uintptr_t Owner = TakesNothing(Site) ? Finder::FunctionStart(Site) : 0;
        if (Owner && Owner != Exec)
        {
            Take = Owner;
            ++NumTakes;
        }
    }
    const std::vector<int32_t> Virtuals = NumTakes == 1 ? Finder::DecodedVirtualCallDisplacements(Take) : std::vector<int32_t>();
    if (Virtuals.empty() || Virtuals.front() <= 0 || Virtuals.front() % 8 != 0)
    {
        UE_LOG(LogFortCreativeCost, Error, TEXT("Finder: UFortCreativeCostComponent::TakeWorldResourcesFromPlayer not found (%d candidates), Creative's devices give their items for free"), NumTakes);
        return;
    }
    TakeWorldResourcesFromPlayerOG = reinterpret_cast<decltype(TakeWorldResourcesFromPlayerOG)>(Take);
    HasInfiniteResourcesIndex = Virtuals.front() / 8;
    const std::vector<uintptr_t> Calls = Finder::CallsTo(Take, false);
    for (const uintptr_t Call : Calls)
    {
        Hooks::RedirectCall(L"UFortCreativeCostComponent::TakeWorldResourcesFromPlayer", reinterpret_cast<uint8_t*>(Call), reinterpret_cast<void*>(&TakeWorldResourcesFromPlayerHK));
    }
    Function->SetNativeFunc(&execTakeWorldResourcesFromPlayer);
    UE_LOG(LogFortCreativeCost, Log, TEXT("Finder: UFortCreativeCostComponent::TakeWorldResourcesFromPlayer (0x%llX) takes nothing, restored (native and %llu call(s), infinite resources slot 0x%X)"),
        Take - Finder::ImageBase(), Calls.size(), HasInfiniteResourcesIndex);
#endif
}
