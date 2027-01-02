#pragma once

#include "Components/ActorComponent.h"
#include "GameplayEffect.h"
#include "GameplayTagContainer.h"
#include "Math/Vector2D.h"
#include "Reflection.h"
#include "Styling/SlateBrush.h"

// Its owner is a special actor while the component is active: on the game state's list
// (AFortSpecialActorReplicationInfo), so every client's map draws the component's icon where the owner is, within
// RenderDistance of the player. 15.00's characters have one (NPCSpecialActorComponent_C, the speech icon, 75 m by
// Tandem.MapDisplay.RenderRadius), made by the spawner's conversation data (UFortAthenaAISpawnerDataComponent_
// AIBotConversation::OnSpawned, 0x1F9F750). 12.61 to 14.60 have no such characters: there it is on Blueprint actors of
// the map (16.00's fuel pumps carry one, FuelIndicator_C). It isn't replicated; the list is.
class UAthenaSpecialActorComponent : public UActorComponent
{
    DefineUnrealClass(UAthenaSpecialActorComponent, FortniteGame)

public:
    DefineUProperty(FGameplayTag, SpecialActorTag)
    DefineUStructProperty(FSlateBrush, SpecialActorMinimapIconBrush)
    DefineUProperty(FVector2D, SpecialActorMinimapIconScale)
    DefineUStructProperty(FSlateBrush, SpecialActorCompassIconBrush)
    DefineUProperty(FVector2D, SpecialActorCompassIconScale)
    DefineUProperty(bool, bUseCompassIcon)
    DefineUStructProperty(FScalableFloat, RenderDistance)
    DefineUProperty(FGameplayTagContainer, RenderTags)
    // RenderDistance is a plain float in 12.40 to 14.60 and a scalable one from 15.00. 12.00 and 12.21 have neither it nor
    // RenderTags: their icons show from anywhere.
    static bool HasRenderLimits() { return HasFloatRenderDistance() || Member_RenderDistance.IsAvailable() || Member_RenderTags.IsAvailable(); }
    static bool HasFloatRenderDistance() { return Member_FloatRenderDistance.IsAvailable(); }
    // The owner's id on the list; none while it isn't there.
    DefineUProperty(FName, SpecialActorID)

    // Core's name: the actor's, null without one.
    static UAthenaSpecialActorComponent* Get(const AActor* Actor);
    void RegisterSpecialActor();
    void UnregisterSpecialActor();
    static void HookVTables();

private:
    // Core's: the first member RegisterSpecialActor and UnregisterSpecialActor use that the build lacks or has in another
    // shape, null with all of them. Reading such a member ends the server.
    static const TCHAR* FindMissingMember();

    static inline Reflection::FMemberInfo Member_FloatRenderDistance{ &StaticReflectionOwner, TEXT("RenderDistance"), sizeof(float), Reflection::EMemberKind::Value };

    static void ActivateHK(UAthenaSpecialActorComponent* This, bool bReset);
    static void DeactivateHK(UAthenaSpecialActorComponent* This);
    static void OnUnregisterHK(UAthenaSpecialActorComponent* This);
    static void UnregisterSpecialActorHK(UAthenaSpecialActorComponent* This);
    // InternalConvertPawn's search for the component, on a build that inlined the call above away.
    static UActorComponent* FindHiredSpecialActorHK(AActor* Pawn);
    static inline UActorComponent* (*FindHiredSpecialActorOG)(AActor* Pawn) = nullptr;
    static inline void (*ActivateOG)(UAthenaSpecialActorComponent* This, bool bReset) = nullptr;
    static inline void (*DeactivateOG)(UAthenaSpecialActorComponent* This) = nullptr;
    static inline void (*OnUnregisterOG)(UAthenaSpecialActorComponent* This) = nullptr;
};
