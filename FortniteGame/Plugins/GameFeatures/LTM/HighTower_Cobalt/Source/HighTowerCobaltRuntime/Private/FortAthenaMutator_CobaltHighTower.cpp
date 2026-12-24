#include "pch.h"
#include "FortAthenaMutator_CobaltHighTower.h"
#include "AbilitySystemComponent.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Engine/World.h"
#include "GameFramework/Controller.h"
#include "GameFramework/PlayerState.h"
#include "Kismet/GameplayStatics.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortLTMCobaltHighTower, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortLTMCobaltHighTower)

bool AFortAthenaMutator_CobaltHighTower::IsAvailable()
{
    return StaticClass() && AFortAthenaMutator_Cobalt::IsAvailable() && Member_bAllowBuildingDuringWarmup.IsAvailable() && Member_BlockBuildAbilityGameplayEffect.IsAvailable();
}

AFortAthenaMutator_CobaltHighTower* AFortAthenaMutator_CobaltHighTower::GetCurrent(const UObject* WorldContextObject)
{
    const TArray<AActor*> Mutators = WorldContextObject && IsAvailable() ? UGameplayStatics::GetAllActorsOfClass(WorldContextObject, StaticClass()) : TArray<AActor*>();
    return Mutators.Num() > 0 ? static_cast<AFortAthenaMutator_CobaltHighTower*>(reinterpret_cast<UObject*>(Mutators[0])) : nullptr;
}

void AFortAthenaMutator_CobaltHighTower::HandleInitNewPlayer(AController* NewPlayer)
{
#if WITH_SERVER_CODE
    AFortGameStateAthena* const GameState = GetWorld() ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(GetWorld()->GetGameState())) : nullptr;
    AFortPlayerStateAthena* const PlayerState = NewPlayer ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(NewPlayer->PlayerState))) : nullptr;
    UAbilitySystemComponent* const AbilitySystem = PlayerState ? static_cast<UAbilitySystemComponent*>(PlayerState->AbilitySystemComponent) : nullptr;
    UClass* const Effect = BlockBuildAbilityGameplayEffect;
    if (!GameState || !AbilitySystem || !Effect || static_cast<uint8_t>(GameState->GamePhase) > EAthenaGamePhase::GetWarmup()
        || static_cast<const FScalableFloat&>(bAllowBuildingDuringWarmup).GetValueAtLevel(0.0f) != 0.0f || AbilitySystem->GetGameplayEffectCount(Effect) > 0)
    {
        return;
    }
    AbilitySystem->BP_ApplyGameplayEffectToSelf(Effect, 1.0f);
#endif
}

void AFortAthenaMutator_CobaltHighTower::AllowBuilding()
{
#if WITH_SERVER_CODE
    AGameStateBase* const GameState = GetWorld() ? GetWorld()->GetGameState() : nullptr;
    UClass* const Effect = BlockBuildAbilityGameplayEffect;
    if (!GameState || !Effect)
    {
        return;
    }
    for (APlayerState* const State : static_cast<TArray<APlayerState*>&>(GameState->PlayerArray))
    {
        AFortPlayerStateAthena* const PlayerState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(State));
        if (UAbilitySystemComponent* const AbilitySystem = PlayerState ? static_cast<UAbilitySystemComponent*>(PlayerState->AbilitySystemComponent) : nullptr)
        {
            AbilitySystem->RemoveActiveGameplayEffectBySourceEffect(Effect);
        }
    }
#endif
}

void AFortAthenaMutator_CobaltHighTower::HookVTables()
{
#if WITH_SERVER_CODE
    static bool bHooked = false;
    if (bHooked || !IsAvailable())
    {
        return;
    }
    bHooked = true;
    AFortAthenaMutator_Cobalt::HookVTables(StaticClass());
#endif
}
