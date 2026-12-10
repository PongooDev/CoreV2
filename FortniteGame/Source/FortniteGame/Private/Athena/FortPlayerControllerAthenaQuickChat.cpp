#include "pch.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Engine/World.h"
#include "Finder.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerState.h"
#include "Hooks.h"
#include "Items/FortItemDefinition.h"
#include "Log.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectIterator.h"
#include "UObject/WeakObjectPtr.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortChat, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortChat)

// Whether the build reflects FAthenaQuickChatActiveEntry's member Name as a TWeakObjectPtr (5.21 on) rather than a
// raw object pointer (3.3 to 5.10). Both are 8 bytes at the same offset; reading 5.21's ObjectIndex and SerialNumber
// as a pointer is what crashed the server on a callout.
static bool IsWeakObjectMember(const wchar_t* Name)
{
    const UScriptStruct* Struct = FAthenaQuickChatActiveEntry::StaticStruct();
    const UProperty* Property = Struct ? Struct->FindPropertyByName(FName(Name, FNAME_Find)) : nullptr;
    return Property && Property->GetClass()->HasAnyCastFlag(CASTCLASS_UWeakObjectProperty);
}

static UObject* ReadObjectMember(const void* Member, bool bWeak)
{
    return bWeak ? static_cast<const FWeakObjectPtr*>(Member)->Get() : *static_cast<UObject* const*>(Member);
}

UAthenaQuickChatBank* FAthenaQuickChatActiveEntry::GetBank() const
{
    static const bool bWeak = IsWeakObjectMember(L"Bank");
    return reinterpret_cast<UAthenaQuickChatBank*>(ReadObjectMember(&GetMember_Bank(), bWeak));
}

UObject* FAthenaQuickChatActiveEntry::GetContextObject() const
{
    static const bool bWeak = IsWeakObjectMember(L"ContextObject");
    return ReadObjectMember(&GetMember_ContextObject(), bWeak);
}

// Squad Comms (3.5's patch notes: "Enemy Spotted", "Need Meds", "Need Shields", "Need Materials", "Need Weapon", "Need
// Ammo", on V). The wheel's client (3.5.1 0xA34270) shows the callout over its own pawn (CurrQuickChatBrush), starts its
// cooldown (MinQuickChatCooldown, QuickChatOffCooldownTime) and sends ServerPlaySquadQuickChatMessage. The squad sees a
// callout through the sender's player state: ReplicatedTeamMemberState, whose OnRep (0xA66160) tells the HUD and ends it
// on a timer. Nothing in 3.5.1 sets it: the RPC's _Implementation (slot 0x365, 0xA2D450) only destroys SenderID, and
// AFortPlayerStateAthena::SetTeamMemberState (21.40's name) has no body left (the OnRep's timer at 0xA70710 is the only
// other writer, setting None). ClientReceiveSquadQuickChatMessage_Implementation (slot 0x363) is the shared empty function
// on the client, and the client stub that sends it is gone with the server code.
//
// The sender sees their own callout as an emoji (#267): every callout of AthenaQuickChatOptions has EmojiItemDefinition
// Emoji_Comm, whose EmojiGameplayCueTag (GameplayCue.Abilities.DisplaySquadTeamChat, GCNS_GM_OnDisplayChatEmoji) shows
// the callout bubble over the instigator's head, its icon from that pawn's CurrQuickChatBrush, on the instigator's own
// client only (everyone else's is deactivated), and its Animation (Toss_Emoji) is the toss. The cue only comes from the
// emote ability, which the server gives the pawn with the emoji as its source object, as the emote wheel's
// ServerPlayEmoteItem does; nothing on the client plays it, so the stripped body played it.
//
// 3.3 has the RPC but no team member state; it is left alone.
void AFortPlayerControllerAthena::ServerPlaySquadQuickChatMessage_Implementation(const FAthenaQuickChatActiveEntry& ChatEntry)
{
#if WITH_SERVER_CODE
    AFortPlayerStateAthena* SenderState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerState)));
    UObject* BankObject = ChatEntry.GetBank();
    UAthenaQuickChatBank* Bank = BankObject && BankObject->IsA(UAthenaQuickChatBank::StaticClass()) ? reinterpret_cast<UAthenaQuickChatBank*>(BankObject) : nullptr;
    const int32_t Index = ChatEntry.Index;
    if (!SenderState || !Bank || Index < 0 || Index >= Bank->ChatOptions.Num())
    {
        UE_LOG(LogFortChat, Warning, TEXT("Squad Comms: %s sent a callout that isn't on the wheel (bank %s, index %d)"), *GetName(), BankObject ? *BankObject->GetName() : TEXT("none"), Index);
        return;
    }

    // The callout's emoji, in every mode (solo has no squad, but the sender still sees it): played as the emote wheel
    // plays one, through ServerPlayEmoteItem's implementation (the build's, or Core's where it is stripped).
    UFortMontageItemDefinitionBase* Emoji = Bank->ChatOptions[Index].EmojiItemDefinition;
    if (UFunction* PlayEmote = Emoji ? FindStaticFunction_ServerPlayEmoteItem() : nullptr)
    {
        Reflection::FParams Params(PlayEmote);
        if (!Params.Set(L"EmoteAsset", Emoji) || !Params.Call(this))
        {
            UE_LOG(LogFortChat, Warning, TEXT("Squad Comms: %s couldn't play the callout's emoji %s"), *GetName(), *Emoji->GetName());
        }
    }

    // The callout's TeamCommType is what the squad's HUD shows over the sender.
    const uint8_t TeamCommType = Bank->ChatOptions[Index].TeamCommType;
    SenderState->SetTeamMemberState(TeamCommType);

    // The sender's squad (their team where the build has no squads) gets the callout too.
    UWorld* World = GetWorld();
    AGameStateBase* GameState = World ? World->GetGameState() : nullptr;
    int32_t Receivers = 0;
    if (GameState)
    {
        const bool bSquads = AFortPlayerStateAthena::HasSquadId() && static_cast<uint8_t>(SenderState->SquadId) != 0;
        for (APlayerState* Other : GameState->PlayerArray)
        {
            AFortPlayerStateAthena* OtherState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(Other));
            if (!OtherState || OtherState == SenderState || OtherState->TeamIndex != SenderState->TeamIndex || (bSquads && OtherState->SquadId != SenderState->SquadId))
            {
                continue;
            }
            if (AFortPlayerControllerAthena* OtherController = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(OtherState->GetOwner())))
            {
                OtherController->ClientReceiveSquadQuickChatMessage(ChatEntry, this);
                ++Receivers;
            }
        }
    }
    UE_LOG(LogFortChat, Log, TEXT("Squad Comms: %s calls out %s (%s index %d), %d squadmates told"), *GetName(), ETeamMemberState::StaticEnumInfo().GetValueName(TeamCommType).c_str(), *Bank->GetName(), Index, Receivers);
#endif
}

void AFortPlayerControllerAthena::ClientReceiveSquadQuickChatMessage(const FAthenaQuickChatActiveEntry& ChatEntry, AFortPlayerController* SenderPC)
{
    UFunction* Function = FindStaticFunction_ClientReceiveSquadQuickChatMessage();
    Reflection::FParams Params(Function, true);
    if (Function && Params.CopyStruct(L"ChatEntry", &ChatEntry) && Params.Set(L"SenderPC", SenderPC))
    {
        Params.Call(this);
    }
}

void AFortPlayerControllerAthena::HookQuickChatVTables()
{
#if WITH_SERVER_CODE
    UFunction* ServerPlay = FindStaticFunction_ServerPlaySquadQuickChatMessage();
    if (!ServerPlay || !AFortPlayerStateAthena::HasTeamMemberState() || !FAthenaQuickChatActiveEntry::StaticStruct())
    {
        return;
    }
    const int32_t Index = Finder::ImplementationIndex(ServerPlay);
    UObject* AthenaDefault = StaticClass()->GetDefaultObject(false);
    void** AthenaVTable = AthenaDefault ? *reinterpret_cast<void***>(AthenaDefault) : nullptr;
    if (Index < 0 || !AthenaVTable)
    {
        UE_LOG(LogFortChat, Error, TEXT("Finder: AFortPlayerControllerAthena::ServerPlaySquadQuickChatMessage_Implementation slot not found"));
        return;
    }

    // Only a stripped body: 3.5.1's is 0x62 bytes, SenderID's destructor and nothing else. A body that sets the team
    // member state or tells the squad is far longer. 5.0's (CL-4204761 0xC013B0, slot 0x3B8) only tail-calls that
    // destructor, "mov rcx, r8; jmp ~FUniqueNetIdRepl": a leaf with no .pdata entry, so it has no known end.
    void* const Implementation = AthenaVTable[Index];
    const uintptr_t Begin = reinterpret_cast<uintptr_t>(Implementation);
    const auto* Code = reinterpret_cast<const uint8_t*>(Begin);
    const bool bDestructorTailCall = Finder::IsReadable(Code, 8) && Code[0] == 0x49 && Code[1] == 0x8B && Code[2] == 0xC8 && (Code[3] == 0xE9 || Code[3] == 0xEB);
    const uintptr_t End = bDestructorTailCall ? Begin + (Code[3] == 0xE9 ? 8 : 5) : Finder::FunctionEnd(Begin);
    if (!End || End - Begin > 0x80)
    {
        UE_LOG(LogFortChat, Log, TEXT("Finder: AFortPlayerControllerAthena::ServerPlaySquadQuickChatMessage_Implementation (slot 0x%X) is native in this build"), Index);
        return;
    }

    ServerPlaySquadQuickChatMessage_ImplementationOG = reinterpret_cast<decltype(ServerPlaySquadQuickChatMessage_ImplementationOG)>(Implementation);
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* Class = *It;
        UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
        void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (VTable && VTable[Index] == Implementation)
        {
            Hooks::SwapVTable(L"AFortPlayerControllerAthena::ServerPlaySquadQuickChatMessage_Implementation", VTable, Index, reinterpret_cast<void*>(&ServerPlaySquadQuickChatMessage_ImplementationHK));
        }
    }
#endif
}

void AFortPlayerControllerAthena::ServerPlaySquadQuickChatMessage_ImplementationHK(AFortPlayerControllerAthena* This, FAthenaQuickChatActiveEntry* ChatEntry, void* SenderID)
{
    if (ChatEntry)
    {
        This->ServerPlaySquadQuickChatMessage_Implementation(*ChatEntry);
    }
    // The stripped body: SenderID's destructor, as the callee owns its by-value parameters.
    ServerPlaySquadQuickChatMessage_ImplementationOG(This, ChatEntry, SenderID);
}
