#include "pch.h"
#include "Creative/FortGameplayMessageDispatcherComponent.h"
#include "Creative/FortGameplayMessageComponentBase.h"
#include "Creative/FortGameplayReceiverMessageComponent.h"
#include "Creative/FortGameplayTriggerMessageComponent.h"
#include "Engine/World.h"
#include "Finder.h"
#include "GameFramework/Controller.h"
#include "HAL/IConsoleManager.h"
#include "Hooks.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Natives.h"
#include "Player/FortPlayerController.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFort)

DEFINE_LOG_CATEGORY_STATIC(LogFortCreative, Log, All);

// The game's CreativeMessageDispatcher.* console variables (registered in 9.20/9.21 with the rest of the dispatcher
// stripped); Fallback where one isn't found.
static int32_t DispatcherSetting(const wchar_t* Name, int32_t Fallback)
{
    IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(Name);
    const int32_t Value = Variable ? Variable->GetInt() : 0;
    return Value > 0 ? Value : Fallback;
}

void UFortGameplayMessageDispatcherComponent::RegisterReceiver(UFortGameplayReceiverMessageComponent* Receiver)
{
    if (!Receiver)
    {
        return;
    }
    const int32_t MaxBoundReceivers = DispatcherSetting(L"CreativeMessageDispatcher.MaxBoundReceivers", 1000);
    const int32_t MaxReceiversPerChannel = DispatcherSetting(L"CreativeMessageDispatcher.MaxReceiversPerChannel", 1000);
    FFortGameplayMessageReceiverChannels& Channels = GetReceiverChannelList();
    for (auto& Channel : Channels)
    {
        if (Channel.Value.Receivers.Contains(Receiver))
        {
            return;
        }
    }
    const FGameplayTagContainer& ReceiverChannels = Receiver->ChannelIds;
    // A receiver without a channel yet waits under the empty tag, so RefreshReceiverChannels can still move it.
    TArray<FGameplayTag> Keys = ReceiverChannels.GameplayTags;
    if (Keys.Num() == 0)
    {
        Keys.Add(FGameplayTag());
    }
    bool bBound = false;
    for (const FGameplayTag& ChannelId : Keys)
    {
        TArray<UFortGameplayReceiverMessageComponent*>& Receivers = Channels.FindOrAdd(ChannelId).Receivers;
        if (NumBoundReceivers >= MaxBoundReceivers || (ChannelId.IsValid() && Receivers.Num() >= MaxReceiversPerChannel))
        {
            UE_LOG(LogFortCreative, Warning, TEXT("Message dispatcher %s: %s can't listen on %s (%d receivers bound, %d on the channel)"), *GetName(),
                *Receiver->GetName(), *ChannelId.TagName.ToString(), static_cast<int32_t>(NumBoundReceivers), Receivers.Num());
            continue;
        }
        Receivers.Add(Receiver);
        bBound = true;
    }
    if (bBound)
    {
        NumBoundReceivers = NumBoundReceivers + 1;
    }
}

void UFortGameplayMessageDispatcherComponent::UnregisterReceiver(UFortGameplayReceiverMessageComponent* Receiver)
{
    bool bWasBound = false;
    FFortGameplayMessageReceiverChannels& Channels = GetReceiverChannelList();
    for (auto& Channel : Channels)
    {
        bWasBound |= Channel.Value.Receivers.RemoveSingle(Receiver) > 0;
    }
    if (bWasBound && NumBoundReceivers > 0)
    {
        NumBoundReceivers = NumBoundReceivers - 1;
    }
}

void UFortGameplayMessageDispatcherComponent::RegisterTrigger(UFortGameplayTriggerMessageComponent* Trigger)
{
    if (!Trigger)
    {
        return;
    }
    const int32_t MaxTriggers = DispatcherSetting(L"CreativeMessageDispatcher.MaxTriggers", 1000);
    FFortGameplayMessageTriggerChannels& Channels = GetTriggersChannelList();
    for (auto& Channel : Channels)
    {
        if (Channel.Value.Triggers.Contains(Trigger))
        {
            return;
        }
    }
    if (NumBoundTriggers >= MaxTriggers)
    {
        UE_LOG(LogFortCreative, Warning, TEXT("Message dispatcher %s: %s can't send (%d triggers bound)"), *GetName(), *Trigger->GetName(), static_cast<int32_t>(NumBoundTriggers));
        return;
    }
    // A trigger sends on its ChannelIds as they are when it fires, so it is only counted here, under its channels now.
    const FGameplayTagContainer& TriggerChannels = Trigger->ChannelIds;
    Channels.FindOrAdd(TriggerChannels.GameplayTags.Num() > 0 ? TriggerChannels.GameplayTags[0] : FGameplayTag()).Triggers.Add(Trigger);
    NumBoundTriggers = NumBoundTriggers + 1;
}

void UFortGameplayMessageDispatcherComponent::UnregisterTrigger(UFortGameplayTriggerMessageComponent* Trigger)
{
    FFortGameplayMessageTriggerChannels& Channels = GetTriggersChannelList();
    for (auto& Channel : Channels)
    {
        if (Channel.Value.Triggers.RemoveSingle(Trigger) > 0)
        {
            if (NumBoundTriggers > 0)
            {
                NumBoundTriggers = NumBoundTriggers - 1;
            }
            return;
        }
    }
}

// A level save applies a device's saved ChannelIds after its components registered, and a receiver's channels can change
// with no call the server sees, so the receivers are put on their current channels before a message goes out. Core's:
// 9.20/9.21 has no other trace of how Epic kept the lists current (21.40's dispatcher defers registrations and hears of
// loaded channels through OnChannelIdLoaded).
void UFortGameplayMessageDispatcherComponent::RefreshReceiverChannels()
{
    FFortGameplayMessageReceiverChannels& Channels = GetReceiverChannelList();
    TArray<UFortGameplayReceiverMessageComponent*> Bound;
    for (auto& Channel : Channels)
    {
        TArray<UFortGameplayReceiverMessageComponent*>& Receivers = Channel.Value.Receivers;
        for (int32_t Index = Receivers.Num() - 1; Index >= 0; --Index)
        {
            UFortGameplayReceiverMessageComponent* Receiver = Receivers[Index];
            if (!Receiver || Receiver->IsPendingKill())
            {
                Receivers.RemoveAt(Index);
            }
            else if (!Bound.Contains(Receiver))
            {
                Bound.Add(Receiver);
            }
        }
    }
    NumBoundReceivers = Bound.Num();
    for (UFortGameplayReceiverMessageComponent* Receiver : Bound)
    {
        // Where it is listed against where its ChannelIds (or, without any, the empty tag) say it should be.
        const FGameplayTagContainer& ReceiverChannels = Receiver->ChannelIds;
        bool bCurrent = true;
        for (auto& Channel : Channels)
        {
            const bool bListed = Channel.Value.Receivers.Contains(Receiver);
            const bool bWanted = Channel.Key.IsValid() ? ReceiverChannels.GameplayTags.Contains(Channel.Key) : ReceiverChannels.GameplayTags.Num() == 0;
            bCurrent &= bListed == bWanted;
        }
        for (const FGameplayTag& ChannelId : ReceiverChannels.GameplayTags)
        {
            bCurrent &= !ChannelId.IsValid() || Channels.Contains(ChannelId);
        }
        if (!bCurrent)
        {
            UnregisterReceiver(Receiver);
            RegisterReceiver(Receiver);
        }
    }
}

void UFortGameplayMessageDispatcherComponent::EnqueueMessage(UFortGameplayTriggerMessageComponent* Sender, const FGameplayTag& ChannelId, AController* TriggerInstigator)
{
    TArray<FFortTriggeredGameplayMessage>& Messages = EnqueuedMessages;
    const int32_t MaxEnqueuedMessages = DispatcherSetting(L"CreativeMessageDispatcher.MaxEnqueuedMessages", 1000);
    if (Messages.Num() >= MaxEnqueuedMessages)
    {
        UE_LOG(LogFortCreative, Warning, TEXT("Message dispatcher %s: %s's message on %s dropped (%d messages queued)"), *GetName(), Sender ? *Sender->GetName() : TEXT("None"),
            *ChannelId.TagName.ToString(), Messages.Num());
        return;
    }
    RefreshReceiverChannels();
    const bool bWasIdle = !ActiveMessage.Sender && Messages.Num() == 0;
    FFortTriggeredGameplayMessage Message;
    Message.Sender = Sender;
    Message.ChannelId = ChannelId;
    Message.TriggerInstigator = TriggerInstigator;
    Messages.Add(Message);
    const FFortGameplayMessageReceiverChannels& Channels = GetReceiverChannelList();
    const FFortGameplayMessageReceiverList* Listeners = Channels.Find(ChannelId);
    UE_LOG(LogFortCreative, Log, TEXT("Message dispatcher %s: %s sends on %s to %d receiver(s)"), *GetName(), Sender ? *Sender->GetName() : TEXT("None"),
        *ChannelId.TagName.ToString(), Listeners ? Listeners->Receivers.Num() : 0);
    if (bWasIdle)
    {
        ScheduleProcessTriggerMessages();
    }
}

void UFortGameplayMessageDispatcherComponent::ScheduleProcessTriggerMessages()
{
    AActor* Owner = GetOwner();
    UWorld* World = Owner ? Owner->GetWorld() : nullptr;
    if (!World)
    {
        return;
    }
    const TWeakObjectPtr<UFortGameplayMessageDispatcherComponent> WeakThis(this);
    World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda([WeakThis]
    {
        if (UFortGameplayMessageDispatcherComponent* Dispatcher = WeakThis.Get())
        {
            Dispatcher->ProcessTriggerMessages();
        }
    }));
}

void UFortGameplayMessageDispatcherComponent::ProcessTriggerMessages()
{
    int32_t Budget = DispatcherSetting(L"CreativeMessageDispatcher.NumReceiversToProcessEachFrame", 100);
    TArray<FFortTriggeredGameplayMessage>& Messages = EnqueuedMessages;
    FFortTriggeredGameplayMessage& Active = ActiveMessage;
    TArray<UFortGameplayReceiverMessageComponent*>& Pending = ActiveMessageReceivers.Receivers;
    while (Budget > 0)
    {
        if (!Active.Sender)
        {
            if (Messages.Num() == 0)
            {
                break;
            }
            Active = Messages[0];
            Messages.RemoveAt(0);
            const FFortGameplayMessageReceiverChannels& Channels = GetReceiverChannelList();
            const FFortGameplayMessageReceiverList* Listeners = Channels.Find(Active.ChannelId);
            Pending = Listeners ? Listeners->Receivers : TArray<UFortGameplayReceiverMessageComponent*>();
        }
        while (Budget > 0 && Pending.Num() > 0)
        {
            UFortGameplayReceiverMessageComponent* Receiver = Pending[0];
            Pending.RemoveAt(0);
            --Budget;
            if (Receiver && !Receiver->IsPendingKill())
            {
                Receiver->ReceiveMessage(Active.TriggerInstigator.Get());
            }
        }
        if (Pending.Num() == 0)
        {
            Active = FFortTriggeredGameplayMessage();
        }
    }
    if (Active.Sender || Messages.Num() > 0)
    {
        ScheduleProcessTriggerMessages();
    }
}

// AFortMinigame::SetMinigameState's Setup and EndGame call it on the island's dispatcher (15.10 0x290B580, 0x28E35C5), so
// a message from before a game doesn't reach a device in it, nor one of the ended game a device after it.
// Best guess from the name and the dispatcher's members: no build has the body (21.40 0x149A61210 is empty too).
void UFortGameplayMessageDispatcherComponent::CancelAllTriggersInFlight()
{
    TArray<FFortTriggeredGameplayMessage>& Messages = EnqueuedMessages;
    if (Messages.Num() > 0 || ActiveMessage.Sender)
    {
        UE_LOG(LogFortCreative, Log, TEXT("Message dispatcher %s: %d message(s) in flight cancelled"), *GetName(), Messages.Num() + (ActiveMessage.Sender ? 1 : 0));
    }
    // ProcessTriggerMessages may be the caller (a Round Settings device that receives the active message ends the round): its loop finds nothing left.
    Messages.Empty();
    ActiveMessageReceivers.Receivers.Empty();
    ActiveMessage = FFortTriggeredGameplayMessage();
}

void UFortGameplayMessageDispatcherComponent::CancelAllTriggersInFlightCall(UFortGameplayMessageDispatcherComponent* This)
{
    This->CancelAllTriggersInFlight();
}

// 16.00 (CL 15685441) inlined the empty function away. Left of both places (0x47BFC85 and 0x47A860B) is the cast of what the
// volume's FindComponentByClass gave: test rax, rax; je over; call StaticClass, whose result nothing uses. The test and the
// jump become mov rcx, rax and a nop, and the call takes the component.
void UFortGameplayMessageDispatcherComponent::HookInlinedCancelCalls()
{
#if WITH_SERVER_CODE
    static constexpr uint8_t CastTest[] = { 0x48, 0x85, 0xC0, 0x74, 0x05 };
    static constexpr uint8_t PassComponent[] = { 0x48, 0x8B, 0xC8, 0x66, 0x90 };
    TArray<uintptr_t> Sites;
    TArray<uintptr_t> DirectSites;
    for (const uintptr_t Reference : Finder::StringRefs(L"FortGameplayMessageDispatcherComponent"))
    {
        const uintptr_t StaticClassGetter = Finder::FunctionStart(Reference);
        for (const uintptr_t Call : StaticClassGetter ? Finder::CallsTo(StaticClassGetter, false) : std::vector<uintptr_t>())
        {
            // call qword ptr [r8+disp32] before the test.
            const uint8_t* const Code = reinterpret_cast<const uint8_t*>(Call);
            if (memcmp(Code - 5, CastTest, sizeof(CastTest)) == 0 && Code[-12] == 0x41 && Code[-11] == 0xFF && Code[-10] == 0x90)
            {
                Sites.AddUnique(Call);
            }
            else if (memcmp(Code - 5, CastTest, sizeof(CastTest)) == 0 && Code[-10] == 0xE8)
            {
                DirectSites.AddUnique(Call);
            }
        }
    }
    // 16.20 (CL-15987165) calls FindComponentByClass directly in the end of the game (0x49CEEDF, the cast 0x49CEEE9), not in Setup (0x49E992E).
    // 16.30 (CL-16163563) in both (0x4AB8546, 0x4AA5E7F).
    if (Sites.Num() + DirectSites.Num() == 2)
    {
        for (const uintptr_t Site : DirectSites)
        {
            Sites.Add(Site);
        }
    }
    if (Sites.Num() != 2)
    {
        UE_LOG(LogFort, Warning, TEXT("Finder: UFortGameplayMessageDispatcherComponent::CancelAllTriggersInFlight: %d inlined calls found, not restored"), Sites.Num());
        return;
    }
    for (const uintptr_t Site : Sites)
    {
        if (Hooks::RedirectCall(L"AFortMinigame -> UFortGameplayMessageDispatcherComponent::CancelAllTriggersInFlight", reinterpret_cast<uint8_t*>(Site), reinterpret_cast<void*>(&CancelAllTriggersInFlightOfCast)))
        {
            Hooks::WriteBytes(L"AFortMinigame's dispatcher", reinterpret_cast<void*>(Site - sizeof(PassComponent)), PassComponent);
        }
    }
    UE_LOG(LogFort, Log, TEXT("Finder: UFortGameplayMessageDispatcherComponent::CancelAllTriggersInFlight is stripped and inlined, restored at the minigame's casts 0x%llX and 0x%llX"),
        Sites[0] - Finder::ImageBase(), Sites[1] - Finder::ImageBase());
#endif
}

void UFortGameplayMessageDispatcherComponent::CancelAllTriggersInFlightOfCast(UFortGameplayMessageDispatcherComponent* Found)
{
    // Between the redirect and the bytes before it Found would be whatever rcx held; both are written before the game runs.
    if (Found)
    {
        Found->CancelAllTriggersInFlight();
    }
}

// The minigame's two calls of the shared empty function on the dispatcher it finds on its volume: each follows the cast's
// call of the dispatcher's StaticClass. Exactly two on 9.41 to 15.10.
void UFortGameplayMessageDispatcherComponent::HookCancelCalls()
{
#if WITH_SERVER_CODE
    TArray<uintptr_t> Sites;
    for (const uintptr_t Reference : Finder::StringRefs(L"FortGameplayMessageDispatcherComponent"))
    {
        const uintptr_t StaticClassGetter = Finder::FunctionStart(Reference);
        for (const uintptr_t Call : StaticClassGetter ? Finder::CallsTo(StaticClassGetter, false) : decltype(Finder::CallsTo(0, false))())
        {
            const uintptr_t Function = Finder::FunctionStart(Call);
            for (const auto& [Site, Target] : Function ? Finder::DecodedDirectCalls(Function) : decltype(Finder::DecodedDirectCalls(0))())
            {
                if (Site > Call && Site < Call + 0x40)
                {
                    if (Target == reinterpret_cast<uintptr_t>(Natives::SharedEmptyFunction))
                    {
                        Sites.AddUnique(Site);
                    }
                    break;
                }
            }
        }
    }
    if (Sites.Num() == 0 && Finder::HasColdPieces())
    {
        HookInlinedCancelCalls();
        return;
    }
    if (Sites.Num() != 2)
    {
        UE_LOG(LogFort, Warning, TEXT("Finder: UFortGameplayMessageDispatcherComponent::CancelAllTriggersInFlight: %d calls found, not restored"), Sites.Num());
        return;
    }
    for (const uintptr_t Site : Sites)
    {
        Hooks::RedirectCall(L"AFortMinigame -> UFortGameplayMessageDispatcherComponent::CancelAllTriggersInFlight", reinterpret_cast<uint8_t*>(Site),
            reinterpret_cast<void*>(&CancelAllTriggersInFlightCall));
    }
    UE_LOG(LogFort, Log, TEXT("Finder: UFortGameplayMessageDispatcherComponent::CancelAllTriggersInFlight is stripped, restored at the minigame's calls 0x%llX and 0x%llX"),
        Sites[0] - Finder::ImageBase(), Sites[1] - Finder::ImageBase());
#endif
}

// 16.00's ServerUpdateMessageComponents: the request runs its resaves in the same call, so each owner's components get their
// channels right before their owner is saved, behind the build's own check of the player's right to edit.
static void (*ServerUpdateMessageComponentsOG)(AFortPlayerController* This, const TArray<UFortGameplayMessageComponentBase*>& ModifiedComponents, const TArray<FGameplayTagContainer>& NewChannelIds) = nullptr;
static void (*ResaveActorOG)(void* VolumeManager, AActor* Actor) = nullptr;
static const TArray<UFortGameplayMessageComponentBase*>* RequestedComponents = nullptr;
static const TArray<FGameplayTagContainer>* RequestedChannelIds = nullptr;

static void ServerUpdateMessageComponentsHK(AFortPlayerController* This, const TArray<UFortGameplayMessageComponentBase*>& ModifiedComponents, const TArray<FGameplayTagContainer>& NewChannelIds)
{
    RequestedComponents = &ModifiedComponents;
    RequestedChannelIds = &NewChannelIds;
    ServerUpdateMessageComponentsOG(This, ModifiedComponents, NewChannelIds);
    RequestedComponents = nullptr;
    RequestedChannelIds = nullptr;
}

static void ResaveActorCall(void* VolumeManager, AActor* Actor)
{
    for (int32_t Index = 0; RequestedComponents && Index < RequestedComponents->Num() && Index < RequestedChannelIds->Num(); ++Index)
    {
        UFortGameplayMessageComponentBase* const Component = (*RequestedComponents)[Index];
        if (Component && Component->GetOwner() == Actor)
        {
            Component->SetChannelId((*RequestedChannelIds)[Index]);
        }
    }
    ResaveActorOG(VolumeManager, Actor);
}

// 9.20 and 9.21 (CL-6822798, CL-6922310) strip the Creative channels' server code:
// - UFortGameplayTriggerMessageComponent::execSendTriggerMessage (9.21 0x1ABC560) steps the controller and calls the
//   shared empty function, so a Trigger device (BP_Creative_Trigger_C's SendTriggerEvent) sends nothing;
// - the Trigger and Receiver components' OnRegister (UActorComponent slot 0x52) and EndPlay (0x60) overrides are only a
//   jmp to UActorComponent's (9.21 0x6EBEA0, 0x12978F0), so nothing registers on the island's dispatcher;
// - AFortPlayerController::ServerUpdateMessageComponents_Implementation (9.21 0x18AC370) calls the shared empty
//   function where it sets each component's channels (SetChannelId), so a channel picked in the device's menu isn't kept;
// - the dispatcher has no server code at all (its vtable overrides only the destructor; AFortMinigame's calls of it,
//   0x1624B2B and 0x164500B, call the shared empty function): HookCancelCalls.
// The game's own triggers are used: the exec, the vtable slots and the _Implementation's call. 9.10 and older have no
// message components.
void UFortGameplayMessageDispatcherComponent::HookMessageComponents()
{
#if WITH_SERVER_CODE
    UClass* const Class = StaticClass();
    UClass* const TriggerClass = Class ? UFortGameplayTriggerMessageComponent::StaticClass() : nullptr;
    UClass* const ReceiverClass = TriggerClass ? UFortGameplayReceiverMessageComponent::StaticClass() : nullptr;
    UFunction* const SendTriggerMessage = ReceiverClass ? UFortGameplayTriggerMessageComponent::FindStaticFunction_SendTriggerMessage() : nullptr;
    if (!SendTriggerMessage)
    {
        return;
    }
    uint8_t* const NativeCall = Finder::ImplementationCall(SendTriggerMessage);
    if ((!NativeCall || !Finder::IsStubFunction(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(NativeCall), 1, 5))) && !Finder::ExecHasNoBody(SendTriggerMessage))
    {
        UE_LOG(LogFort, Log, TEXT("Finder: UFortGameplayTriggerMessageComponent::SendTriggerMessage is native in this build"));
        return;
    }
    if (!Member_ReceiverChannelList.IsAvailable() || !Member_TriggersChannelList.IsAvailable() || !Member_EnqueuedMessages.IsAvailable() || !Member_ActiveMessage.IsAvailable()
        || !Member_ActiveMessageReceivers.IsAvailable() || !Member_NumBoundReceivers.IsAvailable() || !Member_NumBoundTriggers.IsAvailable()
        || !UFortGameplayMessageComponentBase::HasChannelIds() || !UFortGameplayReceiverMessageComponent::HasOnGameplayMessageReceived())
    {
        UE_LOG(LogFort, Error, TEXT("Finder: UFortGameplayTriggerMessageComponent::SendTriggerMessage is stripped, but a member of the message components or the dispatcher is missing, so Creative channels don't work"));
        return;
    }

    // OnRegister and EndPlay: the two UActorComponent slots both components override with a jmp to UActorComponent's.
    UObject* const ComponentDefault = UActorComponent::StaticClass()->GetDefaultObject(false);
    void** const ComponentVTable = ComponentDefault ? *reinterpret_cast<void***>(ComponentDefault) : nullptr;
    const auto IsCode = [](const void* Address)
    {
        return reinterpret_cast<uintptr_t>(Address) >= Finder::TextBegin() && reinterpret_cast<uintptr_t>(Address) < Finder::TextEnd();
    };
    const auto ForwardingSlots = [&](UClass* ComponentClass)
    {
        TArray<int32_t> Slots;
        UObject* const Default = ComponentClass->GetDefaultObject(false);
        void** const VTable = Default ? *reinterpret_cast<void***>(Default) : nullptr;
        for (int32_t Index = 1; ComponentVTable && VTable && Index < 0x100 && IsCode(ComponentVTable[Index]); ++Index)
        {
            const uint8_t* const Code = reinterpret_cast<const uint8_t*>(VTable[Index]);
            if (VTable[Index] != ComponentVTable[Index] && IsCode(Code) && Code[0] == 0xE9
                && reinterpret_cast<uintptr_t>(Code) + 5 + *reinterpret_cast<const int32_t*>(Code + 1) == reinterpret_cast<uintptr_t>(ComponentVTable[Index]))
            {
                Slots.Add(Index);
            }
        }
        return Slots;
    };
    const TArray<int32_t> TriggerSlots = ForwardingSlots(TriggerClass);
    const TArray<int32_t> ReceiverSlots = ForwardingSlots(ReceiverClass);
    const bool bSlotsFound = TriggerSlots.Num() == 2 && ReceiverSlots.Num() == 2 && TriggerSlots[0] == ReceiverSlots[0] && TriggerSlots[1] == ReceiverSlots[1];

    // ServerUpdateMessageComponents_Implementation's one call of the shared empty function (SetChannelId).
    UFunction* const UpdateMessageComponents = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortPlayerController:ServerUpdateMessageComponents");
    const int32_t UpdateIndex = UpdateMessageComponents ? Finder::ImplementationIndex(UpdateMessageComponents) : -1;
    UObject* const ControllerDefault = UpdateIndex >= 0 && AFortPlayerController::StaticClass() ? AFortPlayerController::StaticClass()->GetDefaultObject(false) : nullptr;
    const uintptr_t UpdateImplementation = ControllerDefault ? reinterpret_cast<uintptr_t>((*reinterpret_cast<void***>(ControllerDefault))[UpdateIndex]) : 0;
    uintptr_t SetChannelIdCall = 0;
    int32_t EmptyCalls = 0;
    for (const auto& [Site, Target] : UpdateImplementation && Natives::SharedEmptyFunction ? Finder::DecodedDirectCalls(UpdateImplementation) : std::vector<std::pair<uintptr_t, uintptr_t>>())
    {
        if (Target == reinterpret_cast<uintptr_t>(Natives::SharedEmptyFunction))
        {
            SetChannelIdCall = Site;
            ++EmptyCalls;
        }
    }

    // 16.00 (CL-15685441 0x49BD2C0) has the empty SetChannelId inlined in its loop over the components. What is left is the resave of
    // each component's owner, once the player's right to edit is checked (mov rdx, [rbx]; test rdx, rdx; je; mov rcx, r14; call).
    uintptr_t ResaveCall = 0;
    if (EmptyCalls == 0 && Finder::HasColdPieces() && UpdateImplementation && UFortGameplayMessageComponentBase::FindStaticFunction_SetChannelId()
        && Finder::ExecHasNoBody(UFortGameplayMessageComponentBase::FindStaticFunction_SetChannelId()))
    {
        for (const auto& [Site, Target] : Finder::DecodedDirectCalls(UpdateImplementation))
        {
            if (Finder::BodyIs(Site - 11, { 0x48, 0x8B, 0x13, 0x48, 0x85, 0xD2, 0x74, 0x08, 0x49, 0x8B, 0xCE }))
            {
                ResaveCall = Site;
                ++EmptyCalls;
            }
        }
    }

    if (!bSlotsFound || EmptyCalls != 1)
    {
        UE_LOG(LogFort, Error, TEXT("Finder: UFortGameplayTriggerMessageComponent::SendTriggerMessage is stripped, but its restoration is missing a part (OnRegister/EndPlay slots: trigger %d, receiver %d; ")
            TEXT("ServerUpdateMessageComponents_Implementation's SetChannelId call: %d candidates), so Creative channels don't work"),
            TriggerSlots.Num(), ReceiverSlots.Num(), EmptyCalls);
        return;
    }

    const uintptr_t GameExec = reinterpret_cast<uintptr_t>(SendTriggerMessage->GetNativeFunc());
    SendTriggerMessage->SetNativeFunc(&UFortGameplayTriggerMessageComponent::execSendTriggerMessage);
    const int32_t OnRegisterIndex = TriggerSlots[0];
    const int32_t EndPlayIndex = TriggerSlots[1];
    void** const TriggerVTable = *reinterpret_cast<void***>(TriggerClass->GetDefaultObject(false));
    void** const ReceiverVTable = *reinterpret_cast<void***>(ReceiverClass->GetDefaultObject(false));
    UFortGameplayTriggerMessageComponent::OnRegisterOG = reinterpret_cast<decltype(UFortGameplayTriggerMessageComponent::OnRegisterOG)>(TriggerVTable[OnRegisterIndex]);
    UFortGameplayTriggerMessageComponent::EndPlayOG = reinterpret_cast<decltype(UFortGameplayTriggerMessageComponent::EndPlayOG)>(TriggerVTable[EndPlayIndex]);
    UFortGameplayReceiverMessageComponent::OnRegisterOG = reinterpret_cast<decltype(UFortGameplayReceiverMessageComponent::OnRegisterOG)>(ReceiverVTable[OnRegisterIndex]);
    UFortGameplayReceiverMessageComponent::EndPlayOG = reinterpret_cast<decltype(UFortGameplayReceiverMessageComponent::EndPlayOG)>(ReceiverVTable[EndPlayIndex]);
    int32_t Swapped = 0;
    for (TObjectIterator<UClass> It; It; ++It)
    {
        const bool bTrigger = It->IsChildOf(TriggerClass);
        const bool bReceiver = !bTrigger && It->IsChildOf(ReceiverClass);
        UObject* const ClassDefault = bTrigger || bReceiver ? It->GetDefaultObject(false) : nullptr;
        void** const ClassVTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (!ClassVTable)
        {
            continue;
        }
        if (bTrigger && ClassVTable[OnRegisterIndex] == reinterpret_cast<void*>(UFortGameplayTriggerMessageComponent::OnRegisterOG))
        {
            Hooks::SwapVTable(L"UFortGameplayTriggerMessageComponent::OnRegister", ClassVTable, OnRegisterIndex, reinterpret_cast<void*>(&UFortGameplayTriggerMessageComponent::OnRegisterHK));
            Hooks::SwapVTable(L"UFortGameplayTriggerMessageComponent::EndPlay", ClassVTable, EndPlayIndex, reinterpret_cast<void*>(&UFortGameplayTriggerMessageComponent::EndPlayHK));
            ++Swapped;
        }
        else if (bReceiver && ClassVTable[OnRegisterIndex] == reinterpret_cast<void*>(UFortGameplayReceiverMessageComponent::OnRegisterOG))
        {
            Hooks::SwapVTable(L"UFortGameplayReceiverMessageComponent::OnRegister", ClassVTable, OnRegisterIndex, reinterpret_cast<void*>(&UFortGameplayReceiverMessageComponent::OnRegisterHK));
            Hooks::SwapVTable(L"UFortGameplayReceiverMessageComponent::EndPlay", ClassVTable, EndPlayIndex, reinterpret_cast<void*>(&UFortGameplayReceiverMessageComponent::EndPlayHK));
            ++Swapped;
        }
    }
    if (ResaveCall)
    {
        ServerUpdateMessageComponentsOG = reinterpret_cast<decltype(ServerUpdateMessageComponentsOG)>(UpdateImplementation);
        ResaveActorOG = reinterpret_cast<decltype(ResaveActorOG)>(Finder::RelativeTarget(ResaveCall, 1, 5));
        Hooks::RedirectCall(L"AFortPlayerController::ServerUpdateMessageComponents_Implementation's resave (stripped SetChannelId)", reinterpret_cast<uint8_t*>(ResaveCall),
            reinterpret_cast<void*>(&ResaveActorCall));
        for (TObjectIterator<UClass> It; It; ++It)
        {
            UObject* const ClassDefault = It->IsChildOf(AFortPlayerController::StaticClass()) ? It->GetDefaultObject(false) : nullptr;
            void** const ClassVTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
            if (ClassVTable && ClassVTable[UpdateIndex] == reinterpret_cast<void*>(UpdateImplementation))
            {
                Hooks::SwapVTable(L"AFortPlayerController::ServerUpdateMessageComponents_Implementation", ClassVTable, UpdateIndex, reinterpret_cast<void*>(&ServerUpdateMessageComponentsHK));
            }
        }
    }
    else
    {
        Hooks::RedirectCall(L"AFortPlayerController::ServerUpdateMessageComponents_Implementation -> UFortGameplayMessageComponentBase::SetChannelId",
            reinterpret_cast<uint8_t*>(SetChannelIdCall), reinterpret_cast<void*>(&UFortGameplayMessageComponentBase::SetChannelIdCall));
    }
    // 10.40 (0x1CC4700) and later also have SetChannelId as a UFunction, whose exec calls the shared empty function.
    UFunction* const SetChannelId = UFortGameplayMessageComponentBase::FindStaticFunction_SetChannelId();
    uint8_t* const SetChannelIdNative = SetChannelId ? Finder::ImplementationCall(SetChannelId) : nullptr;
    const bool bSetChannelIdStripped = (SetChannelIdNative && Finder::IsStubFunction(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(SetChannelIdNative), 1, 5))) || Finder::ExecHasNoBody(SetChannelId);
    if (bSetChannelIdStripped)
    {
        SetChannelId->SetNativeFunc(&UFortGameplayMessageComponentBase::execSetChannelId);
    }
    UE_LOG(LogFort, Log, TEXT("Finder: UFortGameplayMessageComponentBase::SetChannelId %s"), !SetChannelId ? TEXT("is not a UFunction in this build")
        : bSetChannelIdStripped ? TEXT("is stripped, restored") : TEXT("is native in this build"));
    const uintptr_t Base = Finder::ImageBase();
    UE_LOG(LogFort, Log, TEXT("Finder: Creative's channels are stripped (SendTriggerMessage's exec +0x%llX), restored: the message components register on their island's ")
        TEXT("dispatcher (OnRegister slot 0x%X, EndPlay 0x%X, %d classes), ServerUpdateMessageComponents_Implementation's SetChannelId call (16.00: the resave after it) +0x%llX"),
        GameExec - Base, OnRegisterIndex, EndPlayIndex, Swapped, (ResaveCall ? ResaveCall : SetChannelIdCall) - Base);
    HookCancelCalls();
#endif
}
