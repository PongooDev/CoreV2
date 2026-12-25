#pragma once

#include "Delegates/Delegate.h"
#include "GameFramework/Actor.h"
#include "Natives.h"
#include "ObjectLayout.h"
#include "Reflection.h"

class FScriptArray;

// What delivers gameplay effects as it is touched or explodes: AFortProjectileBase (grenades, rockets) and the like.
class AFortGameplayEffectDeliveryActor : public AActor
{
    DefineUnrealClass(AFortGameplayEffectDeliveryActor, FortniteGame)

public:
    // The delivery actor, the actors it hit and their FHitResults (a TArray<FHitResult>, left untyped).
    using FOnExplodeEvent = TMulticastDelegate<AActor*, const TArray<AActor*>&, const FScriptArray&>;

    DefineBitfieldUProperty(bHasExploded)
    // Unreflected: where Finder::ResolveOnExplodedDelegateLive found it.
    DefineNativeObject(FOnExplodeEvent, OnExplodedDelegate, AFortGameplayEffectDeliveryActor_OnExplodedDelegate)

    static bool HasExplodedFlag() { return StaticClass() && Member_bHasExploded.IsAvailable(); }
    static ptrdiff_t HasExplodedOffset() { return Member_bHasExploded.GetOffsetChecked(); }
};
