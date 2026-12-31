#include "pch.h"
#include "Quests/QuestInteractableComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Finder.h"
#include "GameFramework/Actor.h"
#include "Hooks.h"
#include "Log.h"
#include "Natives.h"
#include "ReflectionParams.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortQuest, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortQuest)

static const wchar_t* const PlaylistReadyActionPath = L"/Script/FortniteGame.FortAsyncAction_CurrentPlaylistReady";
static constexpr int32_t SceneComponentSlots = 0x100;

static bool bLoggedFirstSetup = false;

// A reflected member of an object whose class Core doesn't declare, by name and size.
template <typename T>
static T* ReflectedMember(UObject* Object, const wchar_t* Name)
{
    UProperty* Property = Object ? Object->GetClass()->FindPropertyByName(FName(Name, FNAME_Find)) : nullptr;
    return Property && static_cast<size_t>(Property->ElementSize) == sizeof(T)
        ? reinterpret_cast<T*>(reinterpret_cast<uint8_t*>(Object) + Property->GetOffset_ForInternal()) : nullptr;
}

// Where an exec's direct calls and tail jumps lead, and through a lone jmp (11.40's OnRep_Ready exec calls
// 0x...9AAFB40, a jmp to the body 0x...9AB76A0). A leaf exec without .pdata of its own (11.40's OnCalendarUpdated,
// 0x...A7A07F0: steps Code, then jmp to the body) isn't decoded as a function: its first bytes are read instead,
// taking only rel32 targets that start a function or are a lone jmp to one. 11.50's and 12.00's OnRep_Ready exec
// is such a leaf whose jmp goes to a jmp thunk without .pdata (12.00 0x2890AE0 -> 0x1B2D3B0 -> body 0x1B355B0,
// which BeginPlay 0x1B1C530 calls directly; 11.50 0x2633F40 -> 0x193E950 -> 0x19464B0).
static TArray<uintptr_t> ExecTargets(FNativeFuncPtr Exec)
{
    TArray<uintptr_t> Targets;
    const uintptr_t ExecAddress = reinterpret_cast<uintptr_t>(Exec);
    if (!ExecAddress || !Finder::IsReadable(reinterpret_cast<const void*>(ExecAddress), 0x40))
    {
        return Targets;
    }
    if (Finder::FunctionStart(ExecAddress) == ExecAddress)
    {
        for (const auto& [Site, Target] : Finder::DecodedDirectBranches(ExecAddress))
        {
            Targets.AddUnique(Target);
        }
    }
    else
    {
        for (uintptr_t At = ExecAddress; At < ExecAddress + 0x40; ++At)
        {
            const uint8_t Opcode = *reinterpret_cast<const uint8_t*>(At);
            const uintptr_t Target = Opcode == 0xE8 || Opcode == 0xE9 ? Finder::RelativeTarget(At, 1, 5) : 0;
            const bool bThunk = Target && Finder::IsReadable(reinterpret_cast<const void*>(Target), 5) && *reinterpret_cast<const uint8_t*>(Target) == 0xE9
                && Finder::FunctionStart(Finder::RelativeTarget(Target, 1, 5)) == Finder::RelativeTarget(Target, 1, 5);
            if (Target && (Finder::FunctionStart(Target) == Target || bThunk))
            {
                Targets.AddUnique(Target);
            }
        }
    }
    for (int32_t Index = 0, Num = Targets.Num(); Index < Num; ++Index)
    {
        const uintptr_t Target = Targets[Index];
        if (Finder::IsReadable(reinterpret_cast<const void*>(Target), 5) && *reinterpret_cast<const uint8_t*>(Target) == 0xE9)
        {
            Targets.AddUnique(Finder::RelativeTarget(Target, 1, 5));
        }
    }
    return Targets;
}

// The TOptional<bool> a native's body stores its answer in. 11.40: TOptional::operator='s self check, then the value
// and bIsSet: lea rcx, [rbp+338h] ... cmp rdx, rcx; jz +6; mov [rcx], al; mov byte ptr [rcx+1], 1. The body is the
// exec's direct call or tail jump whose code has it; -1 where none does.
static ptrdiff_t StoredOptionalOffset(FNativeFuncPtr Exec)
{
    static constexpr uint8_t Store[] = { 0x48, 0x3B, 0xD1, 0x74, 0x06, 0x88, 0x01, 0xC6, 0x41, 0x01, 0x01 };
    for (const uintptr_t Body : ExecTargets(Exec))
    {
        const uintptr_t End = Finder::FunctionStart(Body) == Body ? Finder::FunctionEnd(Body) : 0;
        for (uintptr_t At = Body; End && At + sizeof(Store) <= End; ++At)
        {
            if (FMemory::Memcmp(reinterpret_cast<const void*>(At), Store, sizeof(Store)) != 0)
            {
                continue;
            }
            for (uintptr_t Lea = At - 7; Lea + 0x20 >= At && Lea >= Body; --Lea)
            {
                const uint8_t* Code = reinterpret_cast<const uint8_t*>(Lea);
                // lea rcx, [reg+disp32] (REX.W, mod 10, reg rcx, no SIB)
                if ((Code[0] == 0x48 || Code[0] == 0x49) && Code[1] == 0x8D && (Code[2] & 0xF8) == 0x88 && (Code[2] & 7) != 4)
                {
                    return *reinterpret_cast<const int32_t*>(Code + 3);
                }
            }
        }
    }
    // 16.00 (CL-15685441) calls TOptional::operator= (0x15925D4), OnPlaylistDataReady from the exec itself (0x4EEFC41): lea rcx,
    // [rdi+348h]; mov [rbp+20h], al; lea rdx, [rbp+20h]; call.
    TArray<uintptr_t> Bodies = Finder::HasColdPieces() ? ExecTargets(Exec) : TArray<uintptr_t>();
    if (Finder::HasColdPieces())
    {
        Bodies.Add(reinterpret_cast<uintptr_t>(Exec));
    }
    for (const uintptr_t Body : Bodies)
    {
        for (const auto& [Site, Target] : Finder::FunctionStart(Body) == Body ? Finder::DecodedDirectCalls(Body) : std::vector<std::pair<uintptr_t, uintptr_t>>())
        {
            static constexpr uint8_t Compare[] = { 0x48, 0x3B, 0xD1 };
            static constexpr uint8_t SetsIsSet[] = { 0xC6, 0x41, 0x01, 0x01 };
            const uint8_t* const Assign = reinterpret_cast<const uint8_t*>(Target);
            bool bAssigns = false;
            for (int32_t At = 0; !bAssigns && Finder::IsReadable(Assign, 0x20) && At < 0x10; ++At)
            {
                bAssigns = FMemory::Memcmp(Assign + At, SetsIsSet, sizeof(SetsIsSet)) == 0;
            }
            for (uintptr_t Lea = Site - 7; bAssigns && FMemory::Memcmp(Assign, Compare, sizeof(Compare)) == 0 && Lea + 0x18 >= Site && Lea >= Body; --Lea)
            {
                const uint8_t* const Code = reinterpret_cast<const uint8_t*>(Lea);
                if ((Code[0] == 0x48 || Code[0] == 0x49) && Code[1] == 0x8D && (Code[2] & 0xF8) == 0x88 && (Code[2] & 7) != 4)
                {
                    return *reinterpret_cast<const int32_t*>(Code + 3);
                }
            }
        }
    }
    return -1;
}

static bool OptionalIsSet(const UObject* Object, ptrdiff_t Offset, bool& bOutValue)
{
    const uint8_t* Optional = reinterpret_cast<const uint8_t*>(Object) + Offset;
    bOutValue = Optional[0] != 0;
    return Optional[1] != 0;
}

void UQuestInteractableComponent::BeginPlayHK(UQuestInteractableComponent* This)
{
    This->BeginPlay();
}

// The server half, from the game's own triggers. Best guess at Epic's binds (not in the build): the game state's
// CallOrRegister_OnPlaylistDataReady, here through the game's own UFortAsyncAction_CurrentPlaylistReady (its OnReady has
// OnPlaylistDataReady's signature; the factory registers it with the game instance and it calls back at once once the
// playlist is in), and the game instance's UFortSeasonalEventManager (what OnCalendarUpdated reads, GameInstance+0x708)
// with its OnActiveEventFlagsChanged, which the stripped `Cast<UFortGameInstance>` above the client branch hints at.
void UQuestInteractableComponent::BeginPlay()
{
    BeginPlayOG(this);
#if WITH_SERVER_CODE
    AActor* Owner = GetOwner();
    UWorld* World = Owner ? Owner->GetWorld() : nullptr;
    if (!World || Owner->Role != ROLE_Authority)
    {
        return;
    }
    UObject* Self = reinterpret_cast<UObject*>(this);
    UGameInstance* GameInstance = static_cast<UGameInstance*>(World->OwningGameInstance);
    UObject* const* EventManager = ReflectedMember<UObject*>(reinterpret_cast<UObject*>(GameInstance), L"SeasonalEventManager");
    if (FMulticastScriptDelegate* FlagsChanged = EventManager && *EventManager ? ReflectedMember<FMulticastScriptDelegate>(*EventManager, L"OnActiveEventFlagsChanged") : nullptr)
    {
        FlagsChanged->AddUniqueDynamic(Self, FindStaticFunction_OnCalendarUpdated()->GetFName());
    }
    Self->ProcessEvent(FindStaticFunction_OnCalendarUpdated(), nullptr);

    UClass* ActionClass = FindObject<UClass>(nullptr, PlaylistReadyActionPath);
    UObject* ActionDefault = ActionClass ? ActionClass->GetDefaultObject() : nullptr;
    Reflection::FParams Params(ActionDefault ? ActionDefault->FindFunction(FName(L"PlaylistDataReadyAsync", FNAME_Find)) : nullptr, true);
    UObject* Action = Params.Set(L"WorldContextObject", Self) && Params.Call(ActionDefault) ? Params.Take<UObject*>(L"ReturnValue") : nullptr;
    FMulticastScriptDelegate* OnReady = ReflectedMember<FMulticastScriptDelegate>(Action, L"OnReady");
    if (!OnReady)
    {
        UE_LOG(LogFortQuest, Warning, TEXT("Quests: %s has no playlist-ready action, so its quest pickup stays off"), *Owner->GetName());
        return;
    }
    OnReady->AddUniqueDynamic(Self, FindStaticFunction_OnPlaylistDataReady()->GetFName());
    Reflection::FParams Activate(Action->FindFunction(FName(L"Activate", FNAME_Find)), true);
    Activate.Call(Action);
#endif
}

void UQuestInteractableComponent::UpdateServerAvailability()
{
#if WITH_SERVER_CODE
    AActor* Owner = GetOwner();
    bool bPlaylistAllows = false;
    bool bCalendarAllows = false;
    if (!Owner || Owner->Role != ROLE_Authority || bReady || !OptionalIsSet(reinterpret_cast<UObject*>(this), PlaylistDataReadyOffset, bPlaylistAllows)
        || !OptionalIsSet(reinterpret_cast<UObject*>(this), CalendarEventActiveOffset, bCalendarAllows))
    {
        return;
    }
    // The native stores whether the seasonal event manager's active flags hold CalendarEnableEvent (12.00 0x202CE10, a
    // set lookup), so an empty name is never active. Best guess at the stripped server step: an empty name is no
    // calendar gate. Every 12.00 XP coin has none (the weekly quest itself gates them), and they would all go otherwise.
    if (Member_CalendarEnableEvent.IsAvailable() && CalendarEnableEvent.Len() == 0)
    {
        bCalendarAllows = true;
    }
    if (bPlaylistAllows && bCalendarAllows)
    {
        // OnRep_Ready is the client's; a dedicated server doesn't call it.
        Owner->FlushNetDormancy();
        bReady = true;
        Owner->ForceNetUpdate();
        SetupForServer.ProcessMulticastDelegate(nullptr);
        if (!bLoggedFirstSetup)
        {
            bLoggedFirstSetup = true;
            UE_LOG(LogFortQuest, Log, TEXT("Quests: %s's quest pickup is set up for the server (playlist and calendar allow it), ready for its players"), *Owner->GetName());
        }
        return;
    }
    Unavailable.ProcessMulticastDelegate(nullptr);
    UE_LOG(LogFortQuest, Log, TEXT("Quests: %s's quest pickup isn't available (%s), %s"), *Owner->GetName(),
        bPlaylistAllows ? L"its calendar event isn't active" : L"the playlist blocks it", bDestroyActorWhenUnavailable ? L"removed" : L"kept");
    if (bDestroyActorWhenUnavailable)
    {
        Owner->Destroy();
    }
#endif
}

DEFINE_FUNCTION(UQuestInteractableComponent::execOnPlaylistDataReady)
{
    OnPlaylistDataReadyOG(Context, TheStack, RESULT_PARAM);
    // Core's: the calendar is read again here, as the match's playlist comes in long after the map's pickups began
    // play: a server whose calendar wasn't fetched yet then would otherwise remove them. Its native runs the update.
    Context->ProcessEvent(FindStaticFunction_OnCalendarUpdated(), nullptr);
}

DEFINE_FUNCTION(UQuestInteractableComponent::execOnCalendarUpdated)
{
    OnCalendarUpdatedOG(Context, TheStack, RESULT_PARAM);
    static_cast<UQuestInteractableComponent*>(Context)->UpdateServerAvailability();
}

void UQuestInteractableComponent::HookVTables()
{
    // Each world's UWorld::OnBeforeBeginPlay runs it; 11.40 added the class.
    if (BeginPlayOG || !StaticClass())
    {
        return;
    }
    UFunction* PlaylistReady = FindStaticFunction_OnPlaylistDataReady();
    UFunction* CalendarUpdated = FindStaticFunction_OnCalendarUpdated();
    UFunction* OnRepReady = FindStaticFunction_OnRep_Ready();
    if (!PlaylistReady || !CalendarUpdated || !OnRepReady || !Member_SetupForServer.IsAvailable() || !Member_Unavailable.IsAvailable() || !Member_bReady.IsAvailable()
        || !Member_bDestroyActorWhenUnavailable.IsAvailable())
    {
        UE_LOG(LogFortQuest, Error, TEXT("Finder: UQuestInteractableComponent's natives or members aren't all reflected, so its quest pickups stay off"));
        return;
    }
    PlaylistDataReadyOffset = StoredOptionalOffset(PlaylistReady->GetNativeFunc());
    CalendarEventActiveOffset = StoredOptionalOffset(CalendarUpdated->GetNativeFunc());

    // BeginPlay: the override that calls USceneComponent's slot and OnRep_Ready's body (the client branch); EndPlay
    // calls its Super too but not OnRep_Ready.
    UObject* Default = StaticClass()->GetDefaultObject(false);
    UObject* SceneDefault = USceneComponent::StaticClass() ? USceneComponent::StaticClass()->GetDefaultObject(false) : nullptr;
    void** VTable = Default ? *reinterpret_cast<void***>(Default) : nullptr;
    void** SceneVTable = SceneDefault ? *reinterpret_cast<void***>(SceneDefault) : nullptr;
    TArray<uintptr_t> OnRepBodies = ExecTargets(OnRepReady->GetNativeFunc());
    // 12.21 (CL-12353830) makes OnRep_Ready's body a jump (0x1C14EC0: jmp 0x1C1F110) and BeginPlay (slot 0x64,
    // 0x1C01F90) only sets a timer whose callback (0x1C08080) runs that client branch when not the authority; the
    // server branch there is stripped. The restored server half still runs from BeginPlay, one timer earlier.
    for (const uintptr_t Body : TArray<uintptr_t>(OnRepBodies))
    {
        if (*reinterpret_cast<const uint8_t*>(Body) == 0xE9)
        {
            OnRepBodies.AddUnique(Finder::RelativeTarget(Body, 1, 5));
        }
    }
    int32_t BeginPlayIndex = -1;
    for (int32_t Index = 1; VTable && SceneVTable && OnRepBodies.Num() > 0 && Index < SceneComponentSlots; ++Index)
    {
        if (!Finder::IsReadable(VTable + Index, sizeof(void*)) || !Finder::IsReadable(SceneVTable + Index, sizeof(void*)))
        {
            break;
        }
        const uintptr_t Own = reinterpret_cast<uintptr_t>(VTable[Index]);
        const uintptr_t Super = reinterpret_cast<uintptr_t>(SceneVTable[Index]);
        if (Own == Super || Finder::FunctionStart(Own) != Own)
        {
            continue;
        }
        bool bCallsSuper = false;
        bool bCallsOnRep = false;
        for (const auto& [Site, Target] : Finder::DecodedDirectBranches(Own))
        {
            bCallsSuper |= Target == Super;
            bCallsOnRep |= OnRepBodies.Contains(Target);
        }
        for (const auto& [Site, Callback] : bCallsSuper && !bCallsOnRep ? Finder::DecodedAddressesTaken(Own) : std::vector<std::pair<uintptr_t, uintptr_t>>())
        {
            for (const auto& [CallbackSite, Target] : Finder::FunctionStart(Callback) == Callback ? Finder::DecodedDirectBranches(Callback) : std::vector<std::pair<uintptr_t, uintptr_t>>())
            {
                bCallsOnRep |= OnRepBodies.Contains(Target);
            }
        }
        if (bCallsSuper && bCallsOnRep)
        {
            BeginPlayIndex = BeginPlayIndex < 0 ? Index : -2;
        }
    }
    if (BeginPlayIndex >= 0)
    {
        // Every component's, whatever becomes of the quest pickups.
        Natives::UActorComponent_BeginPlayIndex = BeginPlayIndex;
    }
    if (BeginPlayIndex < 0 || PlaylistDataReadyOffset <= 0 || CalendarEventActiveOffset <= 0)
    {
        UE_LOG(LogFortQuest, Error, TEXT("Finder: UQuestInteractableComponent's BeginPlay (slot %d) or the TOptionals its OnPlaylistDataReady (0x%llX) and OnCalendarUpdated (0x%llX) store aren't found, so its quest pickups stay off"),
            BeginPlayIndex, PlaylistDataReadyOffset, CalendarEventActiveOffset);
        return;
    }
    OnPlaylistDataReadyOG = PlaylistReady->GetNativeFunc();
    OnCalendarUpdatedOG = CalendarUpdated->GetNativeFunc();
    PlaylistReady->SetNativeFunc(&execOnPlaylistDataReady);
    CalendarUpdated->SetNativeFunc(&execOnCalendarUpdated);
    Hooks::SwapVTable(L"UQuestInteractableComponent::BeginPlay", VTable, BeginPlayIndex, reinterpret_cast<void*>(&BeginPlayHK), reinterpret_cast<void**>(&BeginPlayOG));
    UE_LOG(LogFortQuest, Log, TEXT("Finder: UQuestInteractableComponent's server half is stripped, restored: BeginPlay (slot 0x%X) binds OnPlaylistDataReady (bPlaylistDataReady +0x%llX) and OnCalendarUpdated ")
        TEXT("(bCalendarEventActive +0x%llX), whose natives now set bReady and broadcast SetupForServer or Unavailable"), BeginPlayIndex, PlaylistDataReadyOffset, CalendarEventActiveOffset);
}
