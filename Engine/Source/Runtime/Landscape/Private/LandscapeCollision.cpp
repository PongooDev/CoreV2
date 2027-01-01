#include "pch.h"
#include "LandscapeHeightfieldCollisionComponent.h"
#include "Finder.h"
#include "Hooks.h"
#include "Natives.h"

bool ULandscapeHeightfieldCollisionComponent::FillHeightTile(const TArrayView<float>& Heights, int32_t Offset, int32_t Stride) const
{
    // 21.40 (0x14FB385C0) starts with this check of HeightfieldRef; 16.00's (CL-15685441 0x594E688) reads through it without
    // one (0x594E6BC). A ULandscapeMeshCollisionComponent keeps its collision in MeshRef, so its HeightfieldRef stays null.
    // Of all of 16.00's maps only the guided tutorial's two (Athena_Tutorial_Map_A and _B) have such components, and the
    // dust around every local player (GCN_Loop_PlayerWorldPFX_Persistent, new in 16.00, added by the client's own
    // BP_AmbientAudioController) asks the landscape under it for its heights (FNDI_Landscape_SharedResource::Initialize,
    // 0x38B06CC, the only caller): the game crashed as the tutorial's player came in (CoreV2 #1289).
    const void* const HeightfieldRef = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(this) + Natives::ULandscapeHeightfieldCollisionComponent_HeightfieldRefOffset);
    return HeightfieldRef && FillHeightTileOG(this, Heights, Offset, Stride);
}

bool ULandscapeHeightfieldCollisionComponent::FillHeightTileHK(const ULandscapeHeightfieldCollisionComponent* This, const TArrayView<float>& Heights, int32_t Offset, int32_t Stride)
{
    return This->FillHeightTile(Heights, Offset, Stride);
}

void ULandscapeHeightfieldCollisionComponent::Hook()
{
    if (!Finder::ResolveFillHeightTile())
    {
        return;
    }
    Hooks::Detour(L"ULandscapeHeightfieldCollisionComponent::FillHeightTile", reinterpret_cast<void*>(Natives::ULandscapeHeightfieldCollisionComponent_FillHeightTile), &FillHeightTileHK, &FillHeightTileOG);
}
