#include "pch.h"
#include "Athena/AthenaMarkerComponent.h"
#include "Athena/AI/CoreAthenaBotManager.h"
#include "Athena/AI/FortAthenaAIBotController.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Configuration.h"
#include "Engine/World.h"
#include "Finder.h"
#include "GameFramework/GameStateBase.h"
#include "Hooks.h"
#include "Items/FortItem.h"
#include "Items/FortPickup.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Natives.h"
#include "Quests/FortQuestManager.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFort)

DEFINE_LOG_CATEGORY_STATIC(LogAthenaMarker, Log, All);

// Squad markers never reached the squad (8.20 CL-5625478 to 10.10 CL-7955722). The owner's client builds the whole
// FFortWorldMarkerData, shows it itself and sends only an FFortClientMarkerRequest (10.10 0x1313000: InstanceID, type,
// the three vectors and MarkedActor); its squadmates' clients add a marker only from ClientAddMarker (10.10 0x12F4FB0,
// the same local add 0x1304CE0, which ignores a marker without Owner) and drop one only from ClientCancelMarker
// (0x12F4FD0, by MarkerID). Both server halves are the shared empty function after a return-true _Validate (10.10
// UAthenaMarkerComponent slots 0x7C and 0x7E; 8.20 the same), and nothing else sends either client RPC. No build keeps
// the server's body (8.00's ServerAddMapMarker took the whole FFortWorldMarkerData and only destroyed it): the request,
// the data the client fills from it and the two client RPCs are the evidence.
void UAthenaMarkerComponent::ServerAddMapMarker_Implementation(const FFortClientMarkerRequest& MarkerRequest)
{
#if WITH_SERVER_CODE
    if (AFortAthenaAIBotController* const Bot = Cast<AFortAthenaAIBotController>(reinterpret_cast<UObject*>(GetOwner())))
    {
        AddBotMarker(Bot, MarkerRequest);
        return;
    }
    AFortPlayerControllerAthena* Controller = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(GetOwner()));
    AFortPlayerState* MarkerOwner = Controller ? Cast<AFortPlayerState>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Controller->PlayerState))) : nullptr;
    if (!MarkerOwner)
    {
        return;
    }
    const TArray<UAthenaMarkerComponent*> Squad = GetSquadMarkerComponents();
    for (UAthenaMarkerComponent* Squadmate : Squad)
    {
        Squadmate->ClientAddMarker(MarkerRequest, MarkerOwner);
    }
    TellSquadBots(MarkerOwner, MarkerRequest);
    UE_LOG(LogAthenaMarker, Log, TEXT("ServerAddMapMarker: %s marks type %d at (%.0f, %.0f, %.0f) for %d squadmate(s)"), *Controller->GetName(),
        static_cast<int32_t>(MarkerRequest.MarkerType), MarkerRequest.WorldPosition.X, MarkerRequest.WorldPosition.Y, MarkerRequest.WorldPosition.Z, Squad.Num());
    SendMarkerStatEvent(Controller, MarkerRequest);
#endif
}

void UAthenaMarkerComponent::AddBotMarker(AFortAthenaAIBotController* Bot, const FFortClientMarkerRequest& MarkerRequest)
{
#if WITH_SERVER_CODE
    AFortPlayerState* const MarkerOwner = Cast<AFortPlayerState>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Bot->PlayerState)));
    if (!MarkerOwner || !FCoreAthenaBotManager::HasNativePlayerBots())
    {
        return;
    }
    SetBotLocationMarker(MarkerRequest);
    TellSquadBots(MarkerOwner, MarkerRequest);
    static int32_t Logged = 0;
    if (Logged < 12)
    {
        ++Logged;
        const AFortPlayerStateAthena* const AthenaState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(MarkerOwner));
        UE_LOG(LogAthenaMarker, Log, TEXT("ServerAddMapMarker: %s marks type %d at (%.0f, %.0f, %.0f) for its squad %d"), *Bot->GetName(), static_cast<int32_t>(MarkerRequest.MarkerType),
            MarkerRequest.WorldPosition.X, MarkerRequest.WorldPosition.Y, MarkerRequest.WorldPosition.Z, AthenaState ? static_cast<int32_t>(static_cast<uint8_t>(AthenaState->SquadId)) : -1);
    }
#endif
}

// Only the Location marker, all that the squad's bots read (11.11 0x10B9190: its type and position), and one object for
// it, changed in place. A UFortWorldMarker that is let go uncancelled runs its cancel step (0x1419190) from its destructor
// (0x14025D0), inside garbage collection: there the lookup of Data.MarkedActor by its path is the engine's fatal error
// "Illegal call to StaticFindObject() while collecting garbage!" (#922), and Data.Owner may be freed already. So neither is
// set.
void UAthenaMarkerComponent::SetBotLocationMarker(const FFortClientMarkerRequest& MarkerRequest)
{
#if WITH_SERVER_CODE
    if (MarkerRequest.MarkerType != EFortWorldMarkerType::GetLocation() || !UFortWorldMarker::IsAvailable() || !Member_MarkerStream.IsAvailable())
    {
        return;
    }
    TArray<UFortWorldMarker*>& Stream = MarkerStream;
    UFortWorldMarker* Marker = nullptr;
    for (UFortWorldMarker* const Existing : Stream)
    {
        if (Existing && Existing->Data.MarkerType == MarkerRequest.MarkerType)
        {
            Marker = Existing;
            break;
        }
    }
    if (!Marker)
    {
        Marker = NewObject<UFortWorldMarker>(this, UFortWorldMarker::StaticClass());
        if (!Marker)
        {
            return;
        }
        Marker->MarkerComponent = this;
        Marker->Data.MarkerType = MarkerRequest.MarkerType;
        Stream.Add(Marker);
    }
    Marker->Data.WorldPosition = MarkerRequest.WorldPosition;
    Marker->Data.WorldPositionOffset = MarkerRequest.WorldPositionOffset;
    Marker->Data.WorldNormal = MarkerRequest.WorldNormal;
#endif
}

void UAthenaMarkerComponent::TellSquadBots(AFortPlayerState* MarkerOwner, const FFortClientMarkerRequest& MarkerRequest) const
{
#if WITH_SERVER_CODE
    static UClass* const BotClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortAthenaAIBotController");
    static UFunction* const OnServerMarkerAdded = BotClass ? BotClass->FindFunctionByName(FName(L"OnServerMarkerAdded", FNAME_Find)) : nullptr;
    const AFortPlayerStateAthena* const OwnerState = OnServerMarkerAdded && FCoreAthenaBotManager::HasNativePlayerBots() ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(MarkerOwner)) : nullptr;
    // For an enemy marker without a live actor the bot goes on to its owner's AI controller, unchecked (11.11 0x10C0940
    // reads +0x430 of it): a player has none.
    AActor* const MarkedActor = MarkerRequest.MarkedActor;
    if (OwnerState && MarkerRequest.MarkerType == EFortWorldMarkerType::GetEnemy() && (!MarkedActor || reinterpret_cast<UObject*>(MarkedActor)->IsPendingKill())
        && !Cast<AFortAthenaAIBotController>(reinterpret_cast<UObject*>(MarkerOwner->GetOwner())))
    {
        return;
    }
    UWorld* const World = OwnerState ? MarkerOwner->GetWorld() : nullptr;
    AGameStateBase* const GameState = World ? World->GetGameState() : nullptr;
    if (!GameState)
    {
        return;
    }
    const TArray<APlayerState*>& PlayerArray = GameState->PlayerArray;
    for (APlayerState* PlayerState : PlayerArray)
    {
        const AFortPlayerStateAthena* const Other = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(PlayerState));
        if (!Other || Other == OwnerState || Other->TeamIndex != OwnerState->TeamIndex || Other->SquadId != OwnerState->SquadId)
        {
            continue;
        }
        UObject* const Bot = reinterpret_cast<UObject*>(Other->GetOwner());
        if (Bot && Bot->IsA(BotClass))
        {
            Reflection::FParams Params(OnServerMarkerAdded, true);
            if (FFortWorldMarkerData* const MarkerData = static_cast<FFortWorldMarkerData*>(Params.GetAddress(L"MarkerData")))
            {
                FillMarkerData(*MarkerData, MarkerRequest, MarkerOwner);
                Params.Call(Bot);
            }
        }
    }
#endif
}

// 11.00's "Mark an Uncommon, Rare and Epic item" (Quest_S11_W02_06: mark_item_uncommon/rare/epic, Type AthenaMarker, target
// Rarity.Uncommon/Rare/VeryRare) has no sender left: none of the build's typed stat event calls is AthenaMarker (CL-9603448's
// 20 calls of the stripped wrapper +0x1BD44F0 carry Kill, KillContribution, Visit, Land, Interact, Heal, PlaceTrap,
// DownOrElim, StormPhase, WaveComplete, DistanceTraveled, the vehicle ones and ComplexCustom). 🟡 Epic's went with the
// stripped server half above: a marked pickup is the target, its item's tags (the rarity among them) the target tags; any
// other marked actor is the target with its own tags (10.30's "Mark a chest": Building.Type.Container.TreasureChest).
void UAthenaMarkerComponent::SendMarkerStatEvent(AFortPlayerControllerAthena* Controller, const FFortClientMarkerRequest& MarkerRequest)
{
#if WITH_SERVER_CODE
    static const EFortQuestObjectiveStatEvent AthenaMarker{ EFortQuestObjectiveStatEvent::StaticEnumInfo().FindValue(L"AthenaMarker") };
    AActor* MarkedActor = MarkerRequest.MarkedActor;
    AFortPickup* Pickup = MarkedActor ? Cast<AFortPickup>(reinterpret_cast<UObject*>(MarkedActor)) : nullptr;
    UFortItemDefinition* ItemDefinition = Pickup ? static_cast<UFortItemDefinition*>(Pickup->PrimaryPickupItemEntry.ItemDefinition) : nullptr;
    UFortRegisteredPlayerInfo* PlayerInfo = Controller->MyPlayerInfo;
    UFortQuestManager* QuestManager = PlayerInfo && Configuration::Get().IsBattleRoyale() ? PlayerInfo->GetAthenaQuestManager() : nullptr;
    if (static_cast<uint8_t>(AthenaMarker) == Reflection::InvalidEnumValue || !MarkedActor || (Pickup && !ItemDefinition) || !QuestManager)
    {
        return;
    }
    FGameplayTagContainer TargetTags;
    if (ItemDefinition)
    {
        TargetTags = ItemDefinition->GameplayTags;
    }
    else
    {
        UFortQuestManager::AppendOwnedGameplayTags(reinterpret_cast<UObject*>(MarkedActor), TargetTags);
    }
    FGameplayTagContainer SourceTags;
    FGameplayTagContainer ContextTags;
    QuestManager->GetSourceAndContextTags(SourceTags, ContextTags);
    QuestManager->SendStatEvent(AthenaMarker, reinterpret_cast<UObject*>(MarkedActor), TargetTags, SourceTags, ContextTags, 1, false);
#endif
}

void UAthenaMarkerComponent::ServerRemoveMapMarker_Implementation(FMarkerID MarkerID, uint32_t CancelReason)
{
#if WITH_SERVER_CODE
    for (UAthenaMarkerComponent* Squadmate : GetSquadMarkerComponents())
    {
        Squadmate->ClientCancelMarker(MarkerID);
    }
#endif
}

TArray<UAthenaMarkerComponent*> UAthenaMarkerComponent::GetSquadMarkerComponents() const
{
    TArray<UAthenaMarkerComponent*> Components;
    AFortPlayerControllerAthena* Controller = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(GetOwner()));
    AFortPlayerStateAthena* OwnerState = Controller ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Controller->PlayerState))) : nullptr;
    UWorld* World = Controller ? Controller->GetWorld() : nullptr;
    AGameStateBase* GameState = World ? World->GetGameState() : nullptr;
    if (!OwnerState || !GameState)
    {
        return Components;
    }

    const TArray<APlayerState*>& PlayerArray = GameState->PlayerArray;
    for (APlayerState* PlayerState : PlayerArray)
    {
        AFortPlayerStateAthena* Other = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(PlayerState));
        if (!Other || Other == OwnerState || Other->TeamIndex != OwnerState->TeamIndex || Other->SquadId != OwnerState->SquadId)
        {
            continue;
        }
        // A bot's player state belongs to its AI controller, which has no marker component.
        AFortPlayerControllerAthena* OtherController = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(Other->GetOwner()));
        if (UAthenaMarkerComponent* Markers = OtherController ? static_cast<UAthenaMarkerComponent*>(OtherController->MarkerComponent) : nullptr)
        {
            Components.Add(Markers);
        }
    }
    return Components;
}

// The squadmate's copy of the marker as the owner's client filled it: the owner and its id, the request's type and
// vectors, the marked actor and its class, and the item when it is a pickup.
void UAthenaMarkerComponent::FillMarkerData(FFortWorldMarkerData& MarkerData, const FFortClientMarkerRequest& MarkerRequest, AFortPlayerState* MarkerOwner)
{
    MarkerData.MarkerID = FMarkerID{ reinterpret_cast<APlayerState*>(MarkerOwner)->PlayerId, MarkerRequest.InstanceID };
    MarkerData.Owner = MarkerOwner;
    MarkerData.MarkerType = MarkerRequest.MarkerType;
    MarkerData.WorldPosition = MarkerRequest.WorldPosition;
    MarkerData.WorldPositionOffset = MarkerRequest.WorldPositionOffset;
    MarkerData.WorldNormal = MarkerRequest.WorldNormal;
    if (AActor* MarkedActor = MarkerRequest.MarkedActor)
    {
        MarkerData.GetMember_MarkedActor().SetPath(MarkedActor->GetPathName());
        MarkerData.GetMember_MarkedActorClass().SetPath(MarkedActor->GetClass()->GetPathName());
        if (AFortPickup* Pickup = Cast<AFortPickup>(reinterpret_cast<UObject*>(MarkedActor)))
        {
            MarkerData.ItemDefinition = Pickup->PrimaryPickupItemEntry.ItemDefinition;
            MarkerData.ItemCount = Pickup->PrimaryPickupItemEntry.Count;
        }
    }
}

void UAthenaMarkerComponent::ClientAddMarker(const FFortClientMarkerRequest& MarkerRequest, AFortPlayerState* MarkerOwner)
{
    Reflection::FParams Params(StaticFunction_ClientAddMarker(), true);
    if (FFortWorldMarkerData* MarkerData = static_cast<FFortWorldMarkerData*>(Params.GetAddress(L"MarkerData")))
    {
        FillMarkerData(*MarkerData, MarkerRequest, MarkerOwner);
        Params.Call(this);
    }
}

void UAthenaMarkerComponent::ClientCancelMarker(FMarkerID MarkerID)
{
    Reflection::FParams Params(StaticFunction_ClientCancelMarker(), true);
    if (Params.Set(L"MarkerID", MarkerID))
    {
        Params.Call(this);
    }
}

void UAthenaMarkerComponent::ServerAddMapMarker_ImplementationHK(UAthenaMarkerComponent* This, const FFortClientMarkerRequest& MarkerRequest)
{
    This->ServerAddMapMarker_Implementation(MarkerRequest);
}

void UAthenaMarkerComponent::ServerRemoveMapMarker_ImplementationHK(UAthenaMarkerComponent* This, FMarkerID MarkerID, uint32_t CancelReason)
{
    This->ServerRemoveMapMarker_Implementation(MarkerID, CancelReason);
}

void UAthenaMarkerComponent::HookVTables()
{
#if WITH_SERVER_CODE
    // 8.20+ only: 8.00's ServerAddMapMarker takes the whole FFortWorldMarkerData and its ClientAddMarker an owner too.
    if (!StaticClass() || !FFortClientMarkerRequest::StaticStruct() || !FFortWorldMarkerData::StaticStruct() || !FindStaticFunction_ServerAddMapMarker()
        || !FindStaticFunction_ServerRemoveMapMarker() || !FindStaticFunction_ClientAddMarker() || !FindStaticFunction_ClientCancelMarker())
    {
        return;
    }
    UObject* Default = StaticClass()->GetDefaultObject(false);
    void** VTable = Default ? *reinterpret_cast<void***>(Default) : nullptr;
    const int32_t AddIndex = Finder::ImplementationIndex(FindStaticFunction_ServerAddMapMarker());
    const int32_t RemoveIndex = Finder::ImplementationIndex(FindStaticFunction_ServerRemoveMapMarker());
    if (!VTable || AddIndex < 0 || RemoveIndex < 0)
    {
        UE_LOG(LogFort, Error, TEXT("Finder: UAthenaMarkerComponent's ServerAddMapMarker/ServerRemoveMapMarker slots not found (0x%X, 0x%X)"), AddIndex, RemoveIndex);
        return;
    }
    if (VTable[AddIndex] != Natives::SharedEmptyFunction || VTable[RemoveIndex] != Natives::SharedEmptyFunction)
    {
        UE_LOG(LogFort, Log, TEXT("Finder: UAthenaMarkerComponent::ServerAddMapMarker (slot 0x%X) and ServerRemoveMapMarker (slot 0x%X) are native in this build"), AddIndex, RemoveIndex);
        return;
    }
    // UAthenaMarkerComponent is final (no subclasses), so its own vtable is the one to swap.
    Hooks::SwapVTable(L"UAthenaMarkerComponent::ServerAddMapMarker_Implementation", VTable, AddIndex, reinterpret_cast<void*>(&ServerAddMapMarker_ImplementationHK));
    Hooks::SwapVTable(L"UAthenaMarkerComponent::ServerRemoveMapMarker_Implementation", VTable, RemoveIndex, reinterpret_cast<void*>(&ServerRemoveMapMarker_ImplementationHK));
    UE_LOG(LogFort, Log, TEXT("Finder: UAthenaMarkerComponent::ServerAddMapMarker (slot 0x%X) and ServerRemoveMapMarker (slot 0x%X) are stripped, restored: squad markers reach the squad"), AddIndex, RemoveIndex);
#endif
}
