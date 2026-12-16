#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_Uranium.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlayerPushableCart.h"
#include "Athena/FortPlaylistAthena.h"
#include "Engine/World.h"
#include "Finder.h"
#include "Hooks.h"
#include "Natives.h"
#include "UObject/Class.h"

#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortUranium, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortUranium)

// AFortAthenaMutator_Uranium's own BeginPlay (12.50 0x1AEBC20), which runs its parent's and the client's half.
static void (*UraniumBeginPlay)(AFortAthenaMutator_Uranium* This) = nullptr;

void AFortAthenaMutator_Uranium::BeginPlay()
{
    UraniumBeginPlay(this);
#if WITH_SERVER_CODE
    // The authority's half, as 12.50's AFortAthenaMutator_DeimosSurvival::BeginPlay (0x1A99030) has it: the mutator's
    // OnPlaylistDataLoaded on the game state's OnCurrentPlaylistLoaded.
    AFortGameStateAthena* const GameState = Role == ROLE_Authority && GetWorld() ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(GetWorld()->GetGameState())) : nullptr;
    UFunction* const Handler = FindStaticFunction_OnPlaylistDataLoaded();
    if (GameState && Handler && AFortGameStateAthena::HasCurrentPlaylistLoaded())
    {
        FMulticastScriptDelegate& OnCurrentPlaylistLoaded = GameState->OnCurrentPlaylistLoaded;
        OnCurrentPlaylistLoaded.AddUniqueDynamic(this, Handler->GetFName());
        UE_LOG(LogFortUranium, Log, TEXT("Operation: Payload: %s waits for the playlist's data"), *GetName());
    }
#endif
}

void AFortAthenaMutator_Uranium::OnPlaylistDataLoaded(FName PlaylistName, const FGameplayTagContainer& PlaylistContainerTags)
{
#if WITH_SERVER_CODE
    // 21.40's name; 12.50's body is stripped. Core's best guess at what it did: the cart, once (PushCartClass, read by
    // nothing else the build keeps). Its place on the round's route is the round machine's (SetupForNextRound,
    // CartMovementRuleOnNewRound), once the route levels are visible and their splines have registered.
    if (!PushCart.Get())
    {
        SpawnPushCart();
    }
#endif
}

void AFortAthenaMutator_Uranium::SpawnPushCart()
{
#if WITH_SERVER_CODE
    UWorld* const World = GetWorld();
    UClass* const CartClass = PushCartClass;
    if (!World || !CartClass)
    {
        UE_LOG(LogFortUranium, Error, TEXT("Operation: Payload: %s has no cart to spawn"), *GetName());
        return;
    }
    FActorSpawnParameters SpawnParameters;
    SpawnParameters.Owner = this;
    SpawnParameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    const FTransform SpawnTransform = GetTransform();
    AFortPlayerPushableCart* const Cart = Cast<AFortPlayerPushableCart>(World->SpawnActor(CartClass, &SpawnTransform, SpawnParameters));
    if (!Cart)
    {
        UE_LOG(LogFortUranium, Error, TEXT("Operation: Payload: %s couldn't be spawned"), *CartClass->GetName());
        return;
    }
    Cart->UraniumMutatorOwner = TWeakObjectPtr<AFortAthenaMutator_Uranium>(this);
    PushCart = TWeakObjectPtr<AFortPlayerPushableCart>(Cart);
    // The server doesn't get its own OnRep: the build's binds the mutator to the cart's checkpoints and team roles.
    OnRep_PushCart();

    // Core's: the first round's roles, the playlist's first team pushing and the next defending (Playlist_Uranium_P: teams
    // 3 and 4). bOnRoundEndSwitchTeamRoles swaps them each round (the round machine's). OnRep_TeamRoles (0x1A25980)
    // broadcasts PlayerPushableCartOnTeamsRolesChanged, which OnRep_PushCart bound OnPushCartTeamsRolesChanged to.
    AFortGameStateAthena* const GameState = Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState()));
    const UFortPlaylistAthena* const Playlist = GameState && AFortGameStateAthena::HasCurrentPlaylist() ? GameState->GetCurrentPlaylist() : nullptr;
    const uint8_t FirstTeam = Playlist && UFortPlaylistAthena::HasDefaultFirstTeam() ? Playlist->DefaultFirstTeam : 3;
    FTeamRoles& Roles = Cart->TeamRoles;
    Roles.PusherTeam = FirstTeam;
    Roles.DefenderTeam = static_cast<uint8_t>(FirstTeam + 1);
    if (UFunction* const OnRepTeamRoles = AFortPlayerPushableCart::FindStaticFunction_OnRep_TeamRoles())
    {
        Cart->ProcessEvent(OnRepTeamRoles, nullptr);
    }
    Cart->ForceNetUpdate();
    UE_LOG(LogFortUranium, Log, TEXT("Operation: Payload: %s spawned, team %d pushes and team %d defends"), *Cart->GetName(), static_cast<int32_t>(Roles.PusherTeam),
        static_cast<int32_t>(Roles.DefenderTeam));
#endif
}

void AFortAthenaMutator_Uranium::OnRep_PushCart()
{
    if (UFunction* const Function = FindStaticFunction_OnRep_PushCart())
    {
        ProcessEvent(Function, nullptr);
    }
}

DEFINE_FUNCTION(AFortAthenaMutator_Uranium::execOnPlaylistDataLoaded)
{
    P_GET_PROPERTY(UNameProperty, Z_Param_PlaylistName);
    P_GET_STRUCT(FGameplayTagContainer, Z_Param_PlaylistContainerTags);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaMutator_Uranium*>(Context)->OnPlaylistDataLoaded(Z_Param_PlaylistName, Z_Param_PlaylistContainerTags);
    P_NATIVE_END;
}

void AFortAthenaMutator_Uranium::BeginPlayHK(AFortAthenaMutator_Uranium* This)
{
    This->BeginPlay();
}

void AFortAthenaMutator_Uranium::HookVTables()
{
#if WITH_SERVER_CODE
    static bool bHooked = false;
    if (bHooked)
    {
        return;
    }
    bHooked = true;
    // 12.50 only (Operation: Payload). AFortAthenaMutator's BeginPlay slot comes from the Storm mutator's (0x65 here).
    UFunction* const Handler = IsAvailable() && AFortPlayerPushableCart::IsAvailable() ? FindStaticFunction_OnPlaylistDataLoaded() : nullptr;
    UObject* const Default = Handler ? StaticClass()->GetDefaultObject(false) : nullptr;
    if (!Default || !FindStaticFunction_OnRep_PushCart() || !AFortGameStateAthena::HasCurrentPlaylistLoaded()
        || !Finder::ResolveStormMutatorLive(AFortGameModeAthena::SafeZoneLocationsInitializedOffset()))
    {
        return;
    }
    // BeginPlay's authority half is gone when it is only the base's call and the client's branch (12.50 0x1AEBC20, 0x48
    // bytes); OnPlaylistDataLoaded's when its exec calls the stub.
    void** const VTable = *reinterpret_cast<void***>(Default);
    const int32_t BeginPlayIndex = Natives::AFortAthenaMutator_BeginPlayIndex;
    const uintptr_t OwnBeginPlay = reinterpret_cast<uintptr_t>(VTable[BeginPlayIndex]);
    const uintptr_t OwnBeginPlayEnd = Finder::FunctionEnd(OwnBeginPlay);
    if (!OwnBeginPlayEnd || OwnBeginPlayEnd - OwnBeginPlay > 0x60 || !Finder::StrippedBodyCall(Handler, &Finder::IsStubFunction))
    {
        UE_LOG(LogFortUranium, Log, TEXT("Finder: AFortAthenaMutator_Uranium's BeginPlay or OnPlaylistDataLoaded has a body in this build, left alone"));
        return;
    }
    if (!Natives::FFrame_Step && !Finder::ResolveScriptFrame())
    {
        UE_LOG(LogFortUranium, Error, TEXT("Finder: FFrame::Step not found, AFortAthenaMutator_Uranium isn't restored"));
        return;
    }
    UraniumBeginPlay = reinterpret_cast<decltype(UraniumBeginPlay)>(OwnBeginPlay);
    Hooks::SwapVTable(L"AFortAthenaMutator_Uranium::BeginPlay", VTable, BeginPlayIndex, reinterpret_cast<void*>(&BeginPlayHK));
    // Uranium's own exec (12.50 0x27E2970), shared with nothing.
    Handler->SetNativeFunc(&execOnPlaylistDataLoaded);
    UE_LOG(LogFortUranium, Log, TEXT("Finder: AFortAthenaMutator_Uranium's BeginPlay (slot 0x%X) and OnPlaylistDataLoaded are stripped, restored"), BeginPlayIndex);
#endif
}
