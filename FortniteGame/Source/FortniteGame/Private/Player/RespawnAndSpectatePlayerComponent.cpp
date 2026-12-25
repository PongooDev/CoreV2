#include "pch.h"
#include "Player/RespawnAndSpectatePlayerComponent.h"
#include "GameFramework/Controller.h"
#include "UObject/Class.h"

bool URespawnAndSpectatePlayerComponent::IsAvailable()
{
    // The two ids, then 0x10 unreflected bytes, lie between the parent's members and RespawnFailSafeTime.
    return StaticClass() && StaticClass()->GetSuperClass() && Member_RespawnFailSafeTime.IsAvailable() && Member_ManagingMutator.IsAvailable() && Member_RespawningState.IsAvailable()
        && Member_ReplicateClientScreenFade_FadeIn.IsAvailable() && Member_RespawnFailSafeTime.GetOffsetChecked() - StaticClass()->GetSuperClass()->GetPropertiesSize() == 0x18;
}

URespawnAndSpectatePlayerComponent* URespawnAndSpectatePlayerComponent::FindFor(AController* Controller)
{
    const TArray<UActorComponent*> Components = Controller && StaticClass() ? reinterpret_cast<AActor*>(Controller)->GetComponentsByClass(StaticClass()) : TArray<UActorComponent*>();
    return Components.Num() > 0 ? static_cast<URespawnAndSpectatePlayerComponent*>(Components[0]) : nullptr;
}

int32_t& URespawnAndSpectatePlayerComponent::GetRespawnTargetId() const
{
    return *reinterpret_cast<int32_t*>(reinterpret_cast<uintptr_t>(this) + Member_RespawnFailSafeTime.GetOffsetChecked() - 0x18);
}

int32_t& URespawnAndSpectatePlayerComponent::GetSpectateTargetId() const
{
    return *reinterpret_cast<int32_t*>(reinterpret_cast<uintptr_t>(this) + Member_RespawnFailSafeTime.GetOffsetChecked() - 0x14);
}
