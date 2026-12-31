#include "pch.h"
#include "Athena/AI/AthenaAISense_Hearing.h"
#include "AI/FortAIDirector.h"
#include "AIController.h"
#include "Athena/AI/AthenaAIDirector.h"
#include "Athena/FortGameModeAthena.h"
#include "Engine/World.h"
#include "Finder.h"
#include "Athena/FortPlayerPawnAthena.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerState.h"
#include "Hooks.h"
#include "Math/NumericLimits.h"
#include "Natives.h"
#include "Pawns/FortPawn.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"

// UAthenaAISettings::MaxNPCHearingRange of the match's settings (the build keeps the running value in a static; 15.50
// 0x8FA44BC, 5500).
static float GetMaxNPCHearingRange(UWorld* World)
{
    AFortGameModeAthena* const GameMode = Cast<AFortGameModeAthena>(reinterpret_cast<UObject*>(World->GetAuthGameMode()));
    UObject* const Settings = GameMode && AFortGameModeAthena::HasAISettings() ? GameMode->AISettings : nullptr;
    UProperty* const Property = Settings ? Settings->GetClass()->FindPropertyByName(FName(L"MaxNPCHearingRange", FNAME_Find)) : nullptr;
    const float Range = Property && Property->ElementSize == sizeof(float) ? *Property->ContainerPtrToValuePtr<float>(Settings) : 0.0f;
    return Range > 0.0f ? Range : 5500.0f;
}

float UAthenaAISense_Hearing::Update()
{
#if WITH_SERVER_CODE
    // 21.40's, which 15.50's (0x20A1510) follows. Epic asks the director for the controllers around each noise
    // (GetAIControllersInRange, GetAIBotControllersInRange: both gone from 16.00); Core goes through the perception system's
    // listeners, which are those controllers' components, by the location the system keeps of them.
    UWorld* const World = GetWorld();
    if (World && Cast<AAthenaAIDirector>(reinterpret_cast<UObject*>(AFortAIDirector::GetCurrent(World))))
    {
        // UAthenaAISettings::MaxBotHearingRangeStatic (15.50 0x8FA44C0), unreflected.
        constexpr float MaxBotHearingRange = 25000.0f;
        const float MaxNPCHearingRange = GetMaxNPCHearingRange(World);
        const float SpeedOfSoundSqInv = SpeedOfSoundSq > 0.0f ? 1.0f / SpeedOfSoundSq : 0.0f;
        uint8_t* const PerceptionSystem = *reinterpret_cast<uint8_t**>(reinterpret_cast<uint8_t*>(this) + Natives::UAISense_PerceptionSystemInstanceOffset);
        const uint8_t SenseID = *(reinterpret_cast<const uint8_t*>(this) + Natives::UAISense_SenseIDOffset);
        TMap<int32_t, FPerceptionListener>& Listeners = *reinterpret_cast<TMap<int32_t, FPerceptionListener>*>(PerceptionSystem + Natives::UAIPerceptionSystem_ListenerContainerOffset);
        for (const FAINoiseEvent& Event : GetMember_NoiseEvents())
        {
            const AFortPlayerPawnAthena* const PlayerPawn = Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(Event.Instigator));
            if (PlayerPawn && PlayerPawn->IsIgnoredByAllAI())
            {
                continue;
            }
            APawn* const InstigatorPawn = Event.Instigator ? Event.Instigator->Instigator : nullptr;
            const float Loudness = Event.Loudness > 0.0f ? Event.Loudness : 0.0f;
            const float NPCRange = (Event.MaxRange > 0.0f && Event.MaxRange <= MaxNPCHearingRange ? Event.MaxRange : MaxNPCHearingRange) * Loudness;
            const float BotRange = Event.MaxRange > 0.0f ? Event.MaxRange : MaxBotHearingRange;
            for (const auto& [ListenerID, Listener] : Listeners)
            {
                const FDigestedHearingProperties* const Properties = (Listener.Filter & (1u << SenseID)) ? GetDigestedProperties().Find(ListenerID) : nullptr;
                if (!Properties)
                {
                    continue;
                }
                const float DistanceSquared = (Listener.CachedLocation - Event.NoiseLocation).SizeSquared();
                if (DistanceSquared > NPCRange * NPCRange && DistanceSquared > BotRange * BotRange)
                {
                    continue;
                }
                UObject* const Component = Listener.Listener.Get();
                AAIController* const Controller = Component ? Cast<AAIController>(Component->GetOuter()) : nullptr;
                if (!Controller || !Controller->Pawn || (InstigatorPawn && InstigatorPawn->Controller == Controller))
                {
                    continue;
                }
                const APlayerState* const PlayerState = Controller->PlayerState;
                const bool bHeard = PlayerState && PlayerState->bIsABot ? DistanceSquared <= Properties->HearingRangeSq && DistanceSquared <= BotRange * BotRange
                    : DistanceSquared <= NPCRange * NPCRange;
                if (!bHeard)
                {
                    continue;
                }
                // FAISenseAffiliationFilter::ShouldSenseTeam: 7 detects every attitude.
                if (Event.Instigator && Properties->AffiliationFlags != 7)
                {
                    static UClass* const TeamAgentInterface = FindObject<UClass>(nullptr, L"/Script/AIModule.GenericTeamAgentInterface");
                    void* const TeamAgent = TeamAgentInterface ? Natives::UObject_GetInterfaceAddress(Controller, TeamAgentInterface) : nullptr;
                    // IGenericTeamAgentInterface::GetTeamAttitudeTowards, slot 4 of its own table on 15.50 and 16.00; neutral without one.
                    const uint8_t Attitude = TeamAgent ? (*reinterpret_cast<uint8_t (***)(void*, const AActor*)>(TeamAgent))[4](TeamAgent, Event.Instigator) : 1;
                    if ((Properties->AffiliationFlags & (1 << Attitude)) == 0)
                    {
                        continue;
                    }
                }
                else if (!Event.Instigator && !Natives::FAISenseAffiliationFilter_ShouldSenseTeam(Listener.TeamIdentifier, Event.TeamIdentifier, Properties->AffiliationFlags))
                {
                    continue;
                }
                FAIStimulus Stimulus;
                Natives::FAIStimulus_FAIStimulus(&Stimulus, this, Loudness, &Event.NoiseLocation, &Listener.CachedLocation, 0, Event.Tag);
                Natives::UAIPerceptionSystem_RegisterDelayedStimulus(PerceptionSystem, &ListenerID, FMath::Sqrt(DistanceSquared * SpeedOfSoundSqInv), Event.Instigator, &Stimulus);
            }
        }
    }
    GetMember_NoiseEvents().Reset();
#endif
    return TNumericLimits<float>::Max();
}

void UAthenaAISense_Hearing::HookCallSites()
{
#if WITH_SERVER_CODE
    // Update reads Cast<AAthenaAIDirector>(AFortAIDirector::GetCurrent(GetWorld())) and, without a director, empties the
    // noise queue unheard: every player's footsteps are dropped, and a dormant Fiend (200 cm sight) only reacts once it is
    // hit or walked into (#730).
    // From 12.00 Core's stand-in director is an AAthenaAIDirector, which Update's cast takes. The noises of a shot are the
    // game's own (14.00: UFortGameplayAbility_RangedWeapon's OnTargetDataReadyCallback 0x1B8A3D0 WeaponFiring, the hit's
    // 0x1B71080 ProjectileImpact; 13.00: 0x19FF2C0), and a henchman who hears one is alerted.
    if (uint8_t* Call = Finder::AthenaHearingDirectorGetCurrentCall())
    {
        Hooks::RedirectCall(L"UAthenaAISense_Hearing::Update AFortAIDirector::GetCurrent", Call, reinterpret_cast<void*>(&AFortAIDirector::GetCurrent));
    }
    else if (Finder::HasColdPieces() && HasNoiseEvents() && Natives::UObject_GetInterfaceAddress)
    {
        // 16.00 (0x40EC6C8): GetCurrent was inlined to null and all that Update does with a director went with it.
        const int32_t Index = Finder::ResolveAthenaHearingUpdate();
        if (Index >= 0)
        {
            Hooks::SwapVTable(L"UAthenaAISense_Hearing::Update", *reinterpret_cast<void***>(StaticClass()->GetDefaultObject()), Index, reinterpret_cast<void*>(+[](UAthenaAISense_Hearing* This) { return This->Update(); }));
        }
    }
#endif
}
