#pragma once

#include "Components/PrimitiveComponent.h"

#include <cstdint>

template <typename InElementType>
class TArrayView;

class ULandscapeHeightfieldCollisionComponent : public UPrimitiveComponent
{
    DefineUnrealClass(ULandscapeHeightfieldCollisionComponent, Landscape)

public:
    /// <summary>
    /// Writes this component's heights into a tile of Heights. False when there is nothing to take them from.
    /// </summary>
    bool FillHeightTile(const TArrayView<float>& Heights, int32_t Offset, int32_t Stride) const;

    static void Hook();

private:
    // Epic takes the view by value, which the x64 ABI passes as the address of a copy: a reference here.
    static inline bool (*FillHeightTileOG)(const ULandscapeHeightfieldCollisionComponent* This, const TArrayView<float>& Heights, int32_t Offset, int32_t Stride) = nullptr;
    static bool FillHeightTileHK(const ULandscapeHeightfieldCollisionComponent* This, const TArrayView<float>& Heights, int32_t Offset, int32_t Stride);
};
