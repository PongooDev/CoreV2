#include "pch.h"
#include "AI/Navigation/FortNavigationGraph.h"
#include "AI/FortNavSystem.h"
#include "Building/BuildingStructuralSupportSystem.h"
#include "Engine/Level.h"
#include "Engine/LevelStreaming.h"
#include "Containers/UnrealString.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortGameState.h"
#include "FortWorldSettings.h"
#include "HAL/PlatformTime.h"
#include "HAL/UnrealMemory.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Math/Transform.h"
#include "Packed.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"

#include <cmath>
#include <cstring>
#include <initializer_list>

DEFINE_LOG_CATEGORY_STATIC(LogFortNavigation, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortNavigation)

DEFINE_LOG_CATEGORY_STATIC(LogNavigation, Log, All);

static constexpr int32_t MaxGridCells = 256;
static constexpr int32_t BlockShift[3] = { 3, 3, 2 };
static constexpr uint32_t SuspendBlockUpdates = 1;
static constexpr size_t PathSearchSize = 0x90;
static constexpr int32_t WorldCellsHeader = 0x7FFFFFFF;
static constexpr int32_t WorldCellsVersion = 1;
static constexpr float CellSizeXY = 512.0f;
static constexpr float CellSizeZ = 384.0f;

static uint8_t Byte(uintptr_t Address)
{
    return *reinterpret_cast<const uint8_t*>(Address);
}

static int32_t Displacement(uintptr_t Address)
{
    return *reinterpret_cast<const int32_t*>(Address);
}

// The disp32 of `Opcode Reg, [this+disp32]` where BuildBlockLinks keeps `this` in r13 (1.1, 1.2) or r12 (1.7.2,
// whose base takes a SIB byte).
static uintptr_t ThisDisplacement(uintptr_t Begin, uintptr_t End, uint8_t Opcode, uint8_t Reg)
{
    for (uintptr_t Site = Begin; Site + 8 <= End; ++Site)
    {
        if (Byte(Site) != 0x49 || Byte(Site + 1) != Opcode)
        {
            continue;
        }
        if (Byte(Site + 2) == (0x80 | (Reg << 3) | 5) && Byte(Site + 5) == 0x00 && Byte(Site + 6) == 0x00)
        {
            return Site + 3;
        }
        if (Byte(Site + 2) == (0x80 | (Reg << 3) | 4) && Byte(Site + 3) == 0x24 && Byte(Site + 6) == 0x00 && Byte(Site + 7) == 0x00)
        {
            return Site + 4;
        }
    }
    return 0;
}

// The same for 5.0+, whose BuildBlockLinks keeps `this` in rsi: `48 Opcode modrm(rsi) disp32`; Rex 0x49 is 16.00's r14.
static uintptr_t RsiDisplacement(uintptr_t Begin, uintptr_t End, uint8_t Opcode, uint8_t Reg, uint8_t Rex = 0x48)
{
    for (uintptr_t Site = Begin; Site + 7 <= End; ++Site)
    {
        if (Byte(Site) == Rex && Byte(Site + 1) == Opcode && Byte(Site + 2) == (0x80 | (Reg << 3) | 6) && Byte(Site + 5) == 0x00 && Byte(Site + 6) == 0x00)
        {
            return Site + 3;
        }
    }
    return 0;
}

// FGraphAStar<FNavGraphCells>'s constructor (FNavGraphPathSearch, 0x90 bytes), which 5.0+ inlines into its users (5.30
// 0xAEE2EB): Graph; NodePool, a TSet of search nodes (Elements' FirstFreeIndex -1); OpenList, which refers to NodePool and
// sorts with a predicate that refers to it too. 1.1-4.5 call the game's own copy (4.5 0x957CB0); its Reserve(64) calls
// only presize the node pool and the open list, which grow on first use without them.
static void* ConstructNavGraphPathSearch(void* Memory, AFortNavigationGraph* Graph)
{
    if (!Memory)
    {
        return nullptr;
    }
    uint8_t* Search = static_cast<uint8_t*>(Memory);
    FMemory::Memzero(Search, PathSearchSize);
    uint8_t* NodePool = Search + 0x08;
    *reinterpret_cast<AFortNavigationGraph**>(Search) = Graph;
    *reinterpret_cast<int32_t*>(NodePool + 0x40) = -1;
    *reinterpret_cast<uint8_t**>(Search + 0x68) = NodePool;
    *reinterpret_cast<uint8_t**>(Search + 0x80) = NodePool;
    *reinterpret_cast<uint8_t**>(Search + 0x88) = Search + 0x68;
    return Memory;
}

// The byte patterns here and Finder's results (std::vector) in ResolveNatives/ResolveTerrainLoader are Finder code, kept by rule.
static uintptr_t FindPattern(uintptr_t Begin, uintptr_t End, std::initializer_list<int32_t> Pattern)
{
    const size_t Length = Pattern.size();
    for (uintptr_t Address = Begin; Address + Length <= End; ++Address)
    {
        size_t Index = 0;
        for (int32_t Expected : Pattern)
        {
            if (Expected >= 0 && Byte(Address + Index) != static_cast<uint8_t>(Expected))
            {
                break;
            }
            ++Index;
        }
        if (Index == Length)
        {
            return Address;
        }
    }
    return 0;
}

static uintptr_t FindUnique(std::initializer_list<int32_t> Pattern)
{
    uintptr_t Found = 0;
    int32_t Matches = 0;
    for (uintptr_t Site = FindPattern(Finder::TextBegin(), Finder::TextEnd(), Pattern); Site; Site = FindPattern(Site + 1, Finder::TextEnd(), Pattern))
    {
        Found = Site;
        ++Matches;
    }
    return Matches == 1 ? Found : 0;
}

// UBuildingStructuralSupportSystem's MaxGridSizeX (21.40's name; MaxGridSizeY and MaxGridSizeZ follow it), from where
// InitializeGrid stores the X and Y cell counts: mov [this+MaxGridSizeX], ecx, then mov [this+MaxGridSizeX+4], edx, with
// `this` in any register but rsp (6.22 CL-4543176 0xDDA850 / 0xDDA86D, 6.31 CL-4573279 0xE0A9A7 / 0xE0A9D8, both rsi).
// Up to 6.22 the three sizes end right where GridOrigin begins. 6.30 (CL-4573096) put FloorIndexOffset, the cells of one
// floor (X * Y, 6.31 0xE0AA2A), between MaxGridSizeZ and GridOrigin, as 21.40 still has it, so the sizes start 16 bytes
// before GridOrigin there. 12.21 (CL-12353830 0x1B77E23 / 0x1B77E68) stores X from edx and Y from r9d, so where no ecx
// store pairs up, any source register is taken (a REX.B base still isn't). -1 when the stores aren't found.
static int32_t FindGridSizeOffset(uintptr_t InitializeGrid, int32_t GridOrigin, bool bAnySource)
{
    const uintptr_t End = InitializeGrid ? Finder::FunctionEnd(InitializeGrid) : 0;
    // A REX prefix with R set would make the source r9d or r10d; one with B or W set isn't a 32-bit store to the base.
    const auto HasRexR = [](uintptr_t Site) { const uint8_t Prefix = Byte(Site - 1); return (Prefix & 0xF0) == 0x40 && (Prefix & 0x04) != 0; };
    const auto HasRexBaseOrWide = [](uintptr_t Site) { const uint8_t Prefix = Byte(Site - 1); return (Prefix & 0xF0) == 0x40 && (Prefix & 0x09) != 0; };
    for (uintptr_t Site = InitializeGrid + 1; End && Site + 6 <= End; ++Site)
    {
        const uint8_t ModRm = Byte(Site + 1);
        // mov r/m32, r32 with a disp32 base (mod 10), source ecx (reg 001) unless bAnySource, not through a SIB byte (rm 100).
        if (Byte(Site) != 0x89 || (ModRm & 0xC0) != 0x80 || (ModRm & 7) == 4
            || (bAnySource ? HasRexBaseOrWide(Site) : ((ModRm & 0x38) != 0x08 || HasRexR(Site))))
        {
            continue;
        }
        const int32_t SizeX = Displacement(Site + 2);
        if (SizeX != GridOrigin - 12 && SizeX != GridOrigin - 16)
        {
            continue;
        }
        // mov [same base+SizeX+4], r32: edx on 6.22/6.31; later builds store Y from r8d (10.10 CL-7955722 0x146EFB0:
        // 44 89 86 6C 03 00 00, after mov [rsi+368h], ecx). Taking only edx left those builds reading the sizes 12 bytes
        // before GridOrigin, as (Y, Z, X * Y): 9.00 and 9.41 Save the World logged "Levels bounds are too large!
        // Current(x:100 y:60 z:10000)", 10.10 Battle Royale Current(x:1075 y:60 z:1316875).
        for (uintptr_t Other = InitializeGrid + 1; Other + 6 <= End; ++Other)
        {
            const uint8_t OtherModRm = Byte(Other + 1);
            const uint8_t Prefix = Byte(Other - 1);
            const bool bRexBaseOrWide = (Prefix & 0xF0) == 0x40 && (Prefix & 0x09) != 0;
            if (Byte(Other) == 0x89 && (OtherModRm & 0xC7) == (0x80 | (ModRm & 7)) && !bRexBaseOrWide && Displacement(Other + 2) == SizeX + 4)
            {
                return SizeX;
            }
        }
    }
    return -1;
}

static uintptr_t FirstCallTarget(uintptr_t Function, size_t MaxDistance)
{
    for (uintptr_t Site = Function; Function && Site + 5 <= Function + MaxDistance; ++Site)
    {
        if (Byte(Site) == 0xE8)
        {
            const uintptr_t Target = Finder::RelativeTarget(Site, 1, 5);
            if (Target >= Finder::TextBegin() && Target < Finder::TextEnd())
            {
                return Target;
            }
        }
    }
    return 0;
}

static uint8_t RotateDirections(uint8_t Directions, int32_t Quarter)
{
    const int32_t Shift = (Quarter & 3) * 2;
    return Shift ? static_cast<uint8_t>((Directions << Shift) | (Directions >> (8 - Shift))) : Directions;
}

static float TransformYaw(const FTransform& Transform)
{
    const FQuat& Q = Transform.Rotation;
    return FMath::Atan2(2.0f * (Q.W * Q.Z + Q.X * Q.Y), 1.0f - 2.0f * (Q.Y * Q.Y + Q.Z * Q.Z)) * (180.0f / 3.1415926535897932f);
}

static void RotateQuarter(float X, float Y, int32_t Quarter, float& OutX, float& OutY)
{
    switch (Quarter & 3)
    {
    case 1: OutX = -Y; OutY = X; break;
    case 2: OutX = -X; OutY = -Y; break;
    case 3: OutX = Y; OutY = -X; break;
    default: OutX = X; OutY = Y; break;
    }
}

static bool IsAligned(float Value, float Step)
{
    return FMath::Abs(Value - FMath::RoundHalfFromZero(Value / Step) * Step) <= 1.0f;
}

// AFortNavigationGraph::OnWorldInitialized, the function that logs its own time, where its body is there: it builds every
// block's links itself (12.10 CL-11883027 0x1623B70 calls the block link builder 0x1625CF0 for each block, the one
// UpdateDirtyBlocks 0x16339B0 calls). 1.7.2 keeps only the string.
static uintptr_t FindOnWorldInitialized(uintptr_t BuildBlockLinks)
{
    const std::vector<uintptr_t> Refs = Finder::StringRefs(L"AFortNavigationGraph::OnWorldInitialized time:%.3fms memory:%.1fkB");
    const uintptr_t Function = Refs.size() == 1 ? Finder::FunctionStart(Refs[0]) : 0;
    if (!Function || !BuildBlockLinks)
    {
        return 0;
    }
    std::vector<std::pair<uintptr_t, uintptr_t>> Chunks = Finder::FunctionChunks(Function);
    if (Chunks.empty())
    {
        Chunks.emplace_back(Function, Finder::FunctionEnd(Function));
    }
    for (const auto& [Begin, End] : Chunks)
    {
        for (const auto& [Site, Target] : End > Begin ? Finder::DirectCalls(Begin, End) : std::vector<std::pair<uintptr_t, uintptr_t>>())
        {
            if (Target == BuildBlockLinks)
            {
                return Function;
            }
        }
    }
    return 0;
}

bool AFortNavigationGraph::ResolveNatives()
{
    if (Natives::AFortNavigationGraph_UpdateDirtyBlocks)
    {
        return true;
    }

    const uintptr_t GridOriginZ = FindUnique({ 0xC7, 0x81, -1, -1, 0x00, 0x00, 0x00, 0x00, 0x70, 0xC5 });
    uintptr_t InitializeGrid = GridOriginZ ? Finder::FunctionStart(GridOriginZ) : 0;
    int32_t GridOrigin = GridOriginZ ? Displacement(GridOriginZ + 2) - 8 : -1;
    uintptr_t GridOriginStore = InitializeGrid ? FindPattern(InitializeGrid, GridOriginZ, { 0xF2, 0x0F, 0x11, 0x81, GridOrigin & 0xFF, (GridOrigin >> 8) & 0xFF, 0x00, 0x00 }) : 0;
    if (!GridOriginZ)
    {
        // 5.0+ (UE 4.21) has no hard-coded -3840 Z: InitializeGrid takes the grid's bottom cell (Origin.Z = 384 * MinCellZ) as a
        // seventh argument. Its opening stores the grid center: or [this+flags], 1; movsd xmm0, [rdx];
        // movsd [this+GridOrigin], xmm0; mov eax, [rdx+8] (5.30 0xD259FD, 5.21 0xD07C9D, 5.0 0xCE2E1D).
        const uintptr_t CenterStore = FindUnique({ 0x83, 0x89, -1, -1, 0x00, 0x00, 0x01, 0xF2, 0x0F, 0x10, 0x02, 0xF2, 0x0F, 0x11, 0x81, -1, -1, 0x00, 0x00, 0x8B, 0x42, 0x08 });
        InitializeGrid = CenterStore ? Finder::FunctionStart(CenterStore) : 0;
        GridOrigin = CenterStore ? Displacement(CenterStore + 15) : -1;
        GridOriginStore = InitializeGrid ? CenterStore + 11 : 0;
    }

    // mov [rsp+10h], rbx; push rdi; sub rsp, 20h on 1.1-4.5; 5.0+ saves four registers first, so only the body after the
    // prologue is the same: xor edi, edi; mov qword [rcx+DirtyBlocks+18h], 0; mov rbx, rcx; cmp [rcx+DirtyBlocks+8], edi.
    const std::initializer_list<int32_t> UpdateDirtyBlocksBody = { 0x33, 0xFF, 0x48, 0xC7, 0x81, -1, -1, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x48, 0x8B, 0xD9, 0x39, 0xB9 };
    uintptr_t UpdateDirtyBlocks = FindUnique({ 0x48, 0x89, 0x5C, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x33, 0xFF, 0x48, 0xC7, 0x81, -1, -1, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x48, 0x8B, 0xD9, 0x39, 0xB9 });
    uintptr_t UpdateDirtyBlocksBodyStart = UpdateDirtyBlocks ? UpdateDirtyBlocks + 10 : 0;
    if (!UpdateDirtyBlocks)
    {
        UpdateDirtyBlocksBodyStart = FindUnique(UpdateDirtyBlocksBody);
        UpdateDirtyBlocks = UpdateDirtyBlocksBodyStart ? Finder::FunctionStart(UpdateDirtyBlocksBodyStart) : 0;
    }
    int32_t DirtyBlocks = UpdateDirtyBlocks ? Displacement(UpdateDirtyBlocksBodyStart + 18) - 8 : -1;
    if (!UpdateDirtyBlocks)
    {
        // 16.00 (CL-15685441 0x40DC5C4): and qword [rcx+DirtyBlocks+18h], 0; lea rdi, [rcx+DirtyBlocks]; xor ebp, ebp; mov rbx, rcx;
        // cmp [rcx+DirtyBlocks+8], ebp.
        UpdateDirtyBlocksBodyStart = FindUnique({ 0x48, 0x83, 0xA1, -1, -1, 0x00, 0x00, 0x00, 0x48, 0x8D, 0xB9, -1, -1, 0x00, 0x00, 0x33, 0xED, 0x48, 0x8B, 0xD9, 0x39, 0xA9, -1, -1, 0x00, 0x00 });
        UpdateDirtyBlocks = UpdateDirtyBlocksBodyStart ? Finder::FunctionStart(UpdateDirtyBlocksBodyStart) : 0;
        DirtyBlocks = UpdateDirtyBlocks ? Displacement(UpdateDirtyBlocksBodyStart + 11) : -1;
    }
    const uintptr_t UpdateDirtyBlocksEnd = UpdateDirtyBlocks ? Finder::FunctionEnd(UpdateDirtyBlocks) : 0;
    const uintptr_t ClearDirtyFlag = UpdateDirtyBlocksEnd ? FindPattern(UpdateDirtyBlocks, UpdateDirtyBlocksEnd, { 0x83, 0xA3, -1, -1, 0x00, 0x00, 0xFD }) : 0;
    uintptr_t BuildBlockLinks = UpdateDirtyBlocks ? FirstCallTarget(UpdateDirtyBlocks, 0x60) : 0;
    // add rcx, [this+BlockLinks]; mov rax, [this+Cells.BlockCells]. 5.0+ keeps `this` in rsi (5.30 0xAF5FD0, 0xAF5FF1).
    uintptr_t BlockLinksAdd = BuildBlockLinks ? ThisDisplacement(BuildBlockLinks, BuildBlockLinks + 0x80, 0x03, 1) : 0;
    uintptr_t BlockCellsLoad = BuildBlockLinks ? ThisDisplacement(BuildBlockLinks, BuildBlockLinks + 0x100, 0x8B, 0) : 0;
    if (BuildBlockLinks && (!BlockLinksAdd || !BlockCellsLoad))
    {
        BlockLinksAdd = RsiDisplacement(BuildBlockLinks, BuildBlockLinks + 0x80, 0x03, 1);
        BlockCellsLoad = RsiDisplacement(BuildBlockLinks, BuildBlockLinks + 0x100, 0x8B, 0);
    }
    if (UpdateDirtyBlocks && (!BlockLinksAdd || !BlockCellsLoad))
    {
        // 10.10 (CL-7955722) moves DirtyBlocks to +0x4E8, so the raw scan takes the E8 of mov qword [rcx+4E8h], 0
        // (0x10AE2BC) for a call: BuildBlockLinks is the first decoded call (0x10AE2ED -> 0x10A32A0).
        const std::vector<std::pair<uintptr_t, uintptr_t>> Calls = Finder::DecodedDirectCalls(UpdateDirtyBlocks);
        BuildBlockLinks = Calls.empty() ? 0 : Calls.front().second;
        BlockLinksAdd = BuildBlockLinks ? RsiDisplacement(BuildBlockLinks, BuildBlockLinks + 0x80, 0x03, 1) : 0;
        BlockCellsLoad = BuildBlockLinks ? RsiDisplacement(BuildBlockLinks, BuildBlockLinks + 0x100, 0x8B, 0) : 0;
        if (BuildBlockLinks && !BlockLinksAdd && !BlockCellsLoad)
        {
            // 16.00 (CL-15685441 0x40D1F40) keeps `this` in r14.
            BlockLinksAdd = RsiDisplacement(BuildBlockLinks, BuildBlockLinks + 0x80, 0x03, 1, 0x49);
            BlockCellsLoad = RsiDisplacement(BuildBlockLinks, BuildBlockLinks + 0x100, 0x8B, 0, 0x49);
        }
    }

    uintptr_t CellIndexBody = FindUnique({ 0x8B, 0x52, 0x08, 0x8B, 0x49, 0x38, 0xD3, 0xFA, 0x0F, 0xAF, 0x53, 0x1C });
    if (!CellIndexBody)
    {
        // 5.0+ loads the coordinates into other registers and allocates a missing block inline: mov ecx, [rcx+38h] (BlockShift
        // Z) ... sar r8d, cl; imul r8d, [rsi+1Ch] (Blocks Y) (5.30 0xAE7CE0).
        CellIndexBody = FindUnique({ 0x8B, 0x49, 0x38, -1, -1, -1, -1, -1, -1, -1, -1, 0xD3, -1, -1, 0x0F, 0xAF, -1, 0x1C });
    }
    if (!CellIndexBody)
    {
        // 16.00 (CL-15685441 0x40C1C38) has four functions that work a cell's index out; this one allocates a missing block:
        // mov ecx, [rcx+38h]; mov rbp, [rbx+48h] (BlockCells); sar edx, cl; mov ecx, r9d; imul edx, [rbx+1Ch].
        CellIndexBody = FindUnique({ 0x8B, 0x49, 0x38, 0x48, 0x8B, 0x6B, 0x48, 0xD3, 0xFA, 0x41, 0x8B, 0xC9, 0x0F, 0xAF, 0x53, 0x1C });
    }
    const std::initializer_list<int32_t> PathSearchPattern = { 0x48, 0x8D, 0x59, 0x08, 0x48, 0x89, 0x11, 0x33, 0xF6, 0x48, 0x8B, 0xF9, 0x48, 0x89, 0x33 };
    uintptr_t PathSearchBody = FindUnique(PathSearchPattern);
    if (!PathSearchBody)
    {
        // 3.5.1 has a second constructor of the same shape (0x90E390, the flood fill's search of 32-byte nodes): take the
        // one whose first call reserves FNavGraphPathSearch's 40-byte nodes (0x90E430: lea rcx, [rbx+rbx*4]; xor edx,
        // edx; shl rcx, 3 in 0xDBEA50).
        int32_t Matches = 0;
        for (uintptr_t Site = FindPattern(Finder::TextBegin(), Finder::TextEnd(), PathSearchPattern); Site; Site = FindPattern(Site + 1, Finder::TextEnd(), PathSearchPattern))
        {
            const uintptr_t Reserve = FirstCallTarget(Site, 0x50);
            if (Reserve && FindPattern(Reserve, Reserve + 0x20, { 0x48, 0x8D, 0x0C, 0x9B, 0x33, 0xD2, 0x48, 0xC1, 0xE1, 0x03 }))
            {
                PathSearchBody = Site;
                ++Matches;
            }
        }
        PathSearchBody = Matches == 1 ? PathSearchBody : 0;
    }
    bool bConstructPathSearch = false;
    if (!PathSearchBody)
    {
        // 5.0+ inlines the constructor into its users (5.30 0xAEE2EB, 0xAF48C3): FGraphAStar's same 0x90 bytes, built in place
        // by Core's FNavGraphPathSearch constructor. Take it only when the inlined copy shows the layout:
        // mov dword [rbx+40h], -1 (NodePool's FirstFreeIndex) ... cmp dword [rbx+0Ch], 40h ... mov [rsi+68h], rbx (OpenList).
        const std::initializer_list<int32_t> InlinedLayout = { 0xC7, 0x43, 0x40, 0xFF, 0xFF, 0xFF, 0xFF };
        for (uintptr_t Site = FindPattern(Finder::TextBegin(), Finder::TextEnd(), InlinedLayout); Site && !bConstructPathSearch; Site = FindPattern(Site + 1, Finder::TextEnd(), InlinedLayout))
        {
            uintptr_t Reserve = FindPattern(Site, Site + 0x20, { 0x83, 0x7B, 0x0C, 0x40 });
            // 12.10 (CL-11883027 0x161B650, 0x1623E46) reserves without the capacity check: mov edx, 40h before the
            // stores, then call; lea rcx, [rsi+70h]; mov [rsi+68h], rbx.
            Reserve = Reserve ? Reserve : FindPattern(Site, Site + 0x20, { 0xE8, -1, -1, -1, -1, 0x48, 0x8D, -1, 0x70, 0x48, 0x89, -1, 0x68 });
            bConstructPathSearch = Reserve && FindPattern(Reserve, Reserve + 0x20, { 0x48, 0x89, -1, 0x68 }) && PathSearchSize == 0x90;
        }
        // 15.00 (CL-14835335 0x1DE0441, 0x1DE8EF4) calls the node pool's constructor and inlines the rest: mov ecx, 90h;
        // mov [rdi+38h], rbx; call operator new ... call NodePool's constructor; lea rcx, [rbx+70h]; mov [rbx+68h], rsi
        // (OpenList); lea rdx, [rbx+68h]; ...; mov [rcx+18h], rdx.
        const std::initializer_list<int32_t> OpenListLayout = { 0xE8, -1, -1, -1, -1, 0x48, 0x8D, -1, 0x70, 0x48, 0x89, -1, 0x68, 0x48, 0x8D, -1, 0x68 };
        for (uintptr_t Site = bConstructPathSearch ? 0 : FindPattern(Finder::TextBegin(), Finder::TextEnd(), OpenListLayout); Site && !bConstructPathSearch; Site = FindPattern(Site + 1, Finder::TextEnd(), OpenListLayout))
        {
            // The pool's own FirstFreeIndex, Elements at +0x10: mov dword [rbx+30h], -1 (0x1DCDC93).
            const uintptr_t PoolConstructor = FirstCallTarget(Site, 5);
            bConstructPathSearch = PoolConstructor && FindPattern(PoolConstructor, PoolConstructor + 0x60, { 0xC7, 0x43, 0x30, 0xFF, 0xFF, 0xFF, 0xFF })
                && FindPattern(Site - 0x30, Site, { 0xB9, 0x90, 0x00, 0x00, 0x00 }) && PathSearchSize == 0x90;
        }
    }
    uintptr_t FloodFill = FindUnique({ 0x40, 0x57, 0x41, 0x56, 0x48, 0x83, 0xEC, 0x48, 0x48, 0x8B, 0xF9, 0x4D, 0x8B, 0xF0, 0x48, 0x8B, 0x89 });
    uintptr_t PathSearchLoad = FloodFill ? FloodFill + 17 : 0;
    for (const uintptr_t Ref : FloodFill ? std::vector<uintptr_t>() : Finder::StringRefs(L"STAT_NavGraphFlowField"))
    {
        // 3.5.1's (0x920050) opens with SCOPE_CYCLE_COUNTER(STAT_NavGraphFlowField), as the function after it does: the
        // flood fill keeps this in rdi and loads the path search into rcx, mov rdi, rcx; mov rcx, [rcx+618h].
        const uintptr_t Function = Finder::FunctionStart(Ref);
        uintptr_t Load = Function ? FindPattern(Function, Function + 0x40, { 0x48, 0x8B, 0xF9, 0x48, 0x8B, 0x89, -1, -1, 0x00, 0x00 }) : 0;
        // 9.00 (CL-6337466 0xEC5772) keeps this in rsi and the path search in rdi: mov rsi, rcx; mov rdi, [rcx+4F8h]. The
        // function after it (0xEC5A82, 8.51 0xE398C2) opens the same way, with the same path search.
        const uintptr_t RsiLoad = Function && !Load ? FindPattern(Function, Function + 0x40, { 0x48, 0x8B, 0xF1, 0x48, 0x8B, 0xB9, -1, -1, 0x00, 0x00 }) : 0;
        Load = Load ? Load : RsiLoad;
        if (Load && !FloodFill)
        {
            FloodFill = Function;
            PathSearchLoad = Load + 6;
        }
    }
    if (!PathSearchBody && !bConstructPathSearch && PathSearchLoad)
    {
        // 16.00 (CL-15685441) has the constructor on its own again (0x40B5D88: lea rdi, [rcx+8]; mov [rcx], rdx; mov rbx, rcx;
        // mov rcx, rdi; call the node pool's), and another search's of the same shape (0x40DDD74): take the one whose
        // caller keeps the result as the path search (OnWorldInitialized 0x40CFB4E: call; ...; mov [rdi+540h], rax).
        const std::initializer_list<int32_t> Constructor = { 0x48, 0x8D, 0x79, 0x08, 0x48, 0x89, 0x11, 0x48, 0x8B, 0xD9, 0x48, 0x8B, 0xCF, 0xE8 };
        const int32_t PathSearchOffset = Displacement(PathSearchLoad);
        for (uintptr_t Site = FindPattern(Finder::TextBegin(), Finder::TextEnd(), Constructor); Site && !PathSearchBody; Site = FindPattern(Site + 1, Finder::TextEnd(), Constructor))
        {
            for (const uintptr_t Call : Finder::CallsTo(Finder::FunctionStart(Site), false))
            {
                if (FindPattern(Call, Call + 0x20, { 0x48, 0x89, -1, PathSearchOffset & 0xFF, (PathSearchOffset >> 8) & 0xFF, 0x00, 0x00 }))
                {
                    PathSearchBody = Site;
                }
            }
        }
    }
    // Two functions log the full queue; RequestRegistration(this, NavData, bTriggerRegistrationProcessing) is the one that
    // spills NavData (mov [rsp+10h], rdx) in its prologue, the other registers every nav data actor in the world.
    uintptr_t RequestRegistration = 0;
    const std::vector<uintptr_t> QueueFullRefs = Finder::StringRefs(L"Navigation System: registration queue full!");
    for (const uintptr_t Ref : QueueFullRefs)
    {
        const uintptr_t Function = Finder::FunctionStart(Ref);
        if (Function && !RequestRegistration && FindPattern(Function, Function + 0x10, { 0x48, 0x89, 0x54, 0x24, 0x10 }))
        {
            RequestRegistration = Function;
        }
    }
    if (!RequestRegistration && QueueFullRefs.size() == 1)
    {
        // UE 4.24 has only the virtual RequestRegistrationDeferred(NavData) (11.01 CL-9728272 0x390C7D0), which queues the
        // data for the navigation system's next tick and has no use for the third argument.
        RequestRegistration = Finder::FunctionStart(QueueFullRefs.front());
    }

    if (!InitializeGrid || !GridOriginStore || !UpdateDirtyBlocksEnd || !ClearDirtyFlag || !BlockLinksAdd || !BlockCellsLoad || !CellIndexBody || (!PathSearchBody && !bConstructPathSearch) || !FloodFill || !RequestRegistration)
    {
        UE_LOG(LogFortNavigation, Error, TEXT("Finder: AFortNavigationGraph natives not found (grid %s, origin %s, dirty %s, flags %s, links %s, cells %s, cell index %s, path search %s, flood fill %s, registration %s)"),
            (InitializeGrid != 0) ? TEXT("true") : TEXT("false"), (GridOriginStore != 0) ? TEXT("true") : TEXT("false"), (UpdateDirtyBlocksEnd != 0) ? TEXT("true") : TEXT("false"), (ClearDirtyFlag != 0) ? TEXT("true") : TEXT("false"), (BlockLinksAdd != 0) ? TEXT("true") : TEXT("false"), (BlockCellsLoad != 0) ? TEXT("true") : TEXT("false"), (CellIndexBody != 0) ? TEXT("true") : TEXT("false"), (PathSearchBody != 0 || bConstructPathSearch) ? TEXT("true") : TEXT("false"), (FloodFill != 0) ? TEXT("true") : TEXT("false"), (RequestRegistration != 0) ? TEXT("true") : TEXT("false"));
        return false;
    }

    Natives::UBuildingStructuralSupportSystem_InitializeGrid = reinterpret_cast<decltype(Natives::UBuildingStructuralSupportSystem_InitializeGrid)>(InitializeGrid);
    Natives::UBuildingStructuralSupportSystem_GridOrigin = GridOrigin;
    // Read on 6.30+ as 12 bytes before GridOrigin, the sizes came out as (Y, Z, X * Y): a 100x100x60 grid was taken for
    // 100x60x10000, the graph's cells covered only part of the zone and the navigation bounds were cut to it, so husks
    // had no path to the players, encounters found no spawn spots (#469). Builds whose stores aren't found keep 12.
    int32_t GridSize = FindGridSizeOffset(InitializeGrid, GridOrigin, false);
    if (GridSize < 0)
    {
        GridSize = FindGridSizeOffset(InitializeGrid, GridOrigin, true);
    }
    Natives::UBuildingStructuralSupportSystem_GridSize = GridSize >= 0 ? GridSize : GridOrigin - 12;
    Natives::AFortNavigationGraph_DirtyBlocks = DirtyBlocks;
    Natives::AFortNavigationGraph_Flags = Displacement(ClearDirtyFlag + 2);
    Natives::AFortNavigationGraph_BlockLinks = Displacement(BlockLinksAdd);
    Natives::AFortNavigationGraph_Cells = Displacement(BlockCellsLoad) - static_cast<int32_t>(offsetof(FNavGraphCells, BlockCells));
    Natives::AFortNavigationGraph_PathSearch = Displacement(PathSearchLoad);
    Natives::AFortNavigationGraph_UpdateDirtyBlocks = reinterpret_cast<decltype(Natives::AFortNavigationGraph_UpdateDirtyBlocks)>(UpdateDirtyBlocks);
    Natives::FNavGraphCells_GetCellIndex = reinterpret_cast<decltype(Natives::FNavGraphCells_GetCellIndex)>(Finder::FunctionStart(CellIndexBody));
    Natives::FNavGraphPathSearch_Construct = PathSearchBody ? reinterpret_cast<decltype(Natives::FNavGraphPathSearch_Construct)>(Finder::FunctionStart(PathSearchBody)) : &ConstructNavGraphPathSearch;
    Natives::UNavigationSystem_RequestRegistration = reinterpret_cast<decltype(Natives::UNavigationSystem_RequestRegistration)>(RequestRegistration);
    UE_LOG(LogFortNavigation, Log, TEXT("Finder: AFortNavigationGraph cells +0x%llX, block links +0x%llX, dirty blocks +0x%llX, flags +0x%llX, path search +0x%llX; support grid size +0x%llX, origin +0x%llX"),
        Natives::AFortNavigationGraph_Cells, Natives::AFortNavigationGraph_BlockLinks, Natives::AFortNavigationGraph_DirtyBlocks, Natives::AFortNavigationGraph_Flags, Natives::AFortNavigationGraph_PathSearch,
        Natives::UBuildingStructuralSupportSystem_GridSize, Natives::UBuildingStructuralSupportSystem_GridOrigin);
    const uintptr_t OnWorldInitialized = FindOnWorldInitialized(BuildBlockLinks);
    Natives::AFortNavigationGraph_OnWorldInitialized = reinterpret_cast<decltype(Natives::AFortNavigationGraph_OnWorldInitialized)>(OnWorldInitialized);
    if (OnWorldInitialized)
    {
        UE_LOG(LogFortNavigation, Log, TEXT("Finder: AFortNavigationGraph::OnWorldInitialized 0x%llX is the game's own (it builds the block links), so it lays the graph out"), OnWorldInitialized - Finder::ImageBase());
        return true;
    }
    UE_LOG(LogFortNavigation, Log, TEXT("Finder: AFortNavigationGraph::OnWorldInitialized not found or stripped, Core lays the graph out"));
    // Looked for with the rest (it needs the cells' offset), so a server's start shows whether the game's loader is used.
    ResolveTerrainLoader();
    return true;
}

AFortNavigationGraph* AFortNavigationGraph::GetCurrent(UWorld* World)
{
    if (!World)
    {
        return nullptr;
    }
    if (UFortNavSystem* NavSys = Cast<UFortNavSystem>(reinterpret_cast<UObject*>(World->GetNavigationSystem())))
    {
        if (AFortNavigationGraph* Graph = NavSys->NavGraphData)
        {
            return Graph;
        }
    }
    for (TObjectIterator<AFortNavigationGraph> It; It; ++It)
    {
        if (It->GetWorld() == World)
        {
            return *It;
        }
    }
    return nullptr;
}

AFortNavigationGraph* AFortNavigationGraph::FindOrSpawn(UWorld* World)
{
#if WITH_SERVER_CODE
    if (AFortNavigationGraph* Graph = GetCurrent(World))
    {
        return Graph;
    }

    UNavigationSystem* NavSys = World ? World->GetNavigationSystem() : nullptr;
    if (!NavSys)
    {
        return nullptr;
    }

    // The agent the graph is the navigation data of: the zone's FortNavSystem has one (Graph), a Battle Royale world's
    // navigation system has none.
    TStructArray<FNavDataConfig>& SupportedAgents = NavSys->SupportedAgents;
    int32_t GraphAgent = -1;
    for (int32_t Index = 0; Index < SupportedAgents.Num() && GraphAgent < 0; ++Index)
    {
        if (SupportedAgents[Index].NavigationDataClass == StaticClass())
        {
            GraphAgent = Index;
        }
    }

    // No graph: the navigation system hasn't spawned its agents' navigation data. Up to 4.5 it does by itself
    // (bAutoCreateNavigationData); from 5.0 (UE 4.21) a FortNavSystem is made with that off, and Epic's server asks for
    // them in UFortNavSystem::PrepareBoundsAndUnlock (6.00 CL-4395664 0xAF37E0: "if (!NavGraphData)
    // SpawnMissingNavigationData()"). The system's own SpawnMissingNavigationData spawns every supported agent's missing
    // data: FortNavMesh-Husk and FortNavMesh-Smasher, the husks' navmeshes, with the graph. Core needs the graph now,
    // when the support grid is laid out, so the buildings registered from here on fill its cells; the navmeshes come
    // with it, as they are there from world init on the older builds (#408: with only the graph, the husks' agent had no
    // navmesh and nothing could path).
    if (GraphAgent >= 0 && UNavigationSystem::CanSpawnMissingNavigationData())
    {
        const TArray<ANavigationData*>& NavDataSet = NavSys->NavDataSet;
        const int32_t NumNavData = NavDataSet.Num();
        NavSys->SpawnMissingNavigationData();
        NavSys->ProcessRegistrationCandidates();
        FString Names;
        for (ANavigationData* NavData : NavDataSet)
        {
            Names += Names.IsEmpty() ? L"" : L", ";
            Names += NavData ? reinterpret_cast<UObject*>(NavData)->GetName() : FString(L"none");
        }
        ANavigationData* MainNavData = NavSys->GetDefaultNavDataInstance();
        UE_LOG(LogFortNavigation, Log, TEXT("AFortNavigationGraph: the navigation system had no graph, SpawnMissingNavigationData: %d navigation data for %d agents (%d new): %s; main %s"), NavDataSet.Num(),
            SupportedAgents.Num(), NavDataSet.Num() - NumNavData, *Names, *(MainNavData ? reinterpret_cast<UObject*>(MainNavData)->GetName() : FString(L"none")));
        if (AFortNavigationGraph* Graph = GetCurrent(World))
        {
            return Graph;
        }
    }

    // Battle Royale's UAthenaNavSystem has no graph agent and Epic spawns no graph there. 10.10's AFortWorldManager lays the
    // support grid out on Battle Royale too (CL-7955722 0x16C6A10 calls InitializeGrid), 1225 x 1075 cells, more than the
    // graph's cells hold, so a graph by hand only logged "Levels bounds are too large!".
    static UClass* AthenaNavSystemClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.AthenaNavSystem");
    if (GraphAgent < 0 && AthenaNavSystemClass && reinterpret_cast<UObject*>(NavSys)->IsA(AthenaNavSystemClass))
    {
        return nullptr;
    }

    // The graph by hand, where the system's SpawnMissingNavigationData isn't found or doesn't spawn one.
    AFortNavigationGraph* Graph = World->SpawnActor<AFortNavigationGraph>(StaticClass());
    if (!Graph)
    {
        return nullptr;
    }

    if (GraphAgent >= 0)
    {
        FNavDataConfig::StaticStruct()->CopyScriptStruct(&Graph->NavDataConfig, &SupportedAgents[GraphAgent]);
        NavSys->RequestRegistration(Graph, true);
    }
    return Graph;
#else
    return nullptr;
#endif
}

bool AFortNavigationGraph::IsOnWorldInitializedIntact()
{
    return Natives::AFortNavigationGraph_OnWorldInitialized != nullptr;
}

bool AFortNavigationGraph::AreCellsInitialized() const
{
    return Natives::AFortNavigationGraph_Cells >= 0 && Cells.NumBlocks > 0 && Cells.BlockCells.Num() == Cells.NumBlocks;
}

bool AFortNavigationGraph::InitializeCells(UBuildingStructuralSupportSystem* SupportSystem)
{
#if WITH_SERVER_CODE
    FVector GridOrigin;
    int32_t GridSize[3] = {};
    if (!SupportSystem || !Natives::FNavGraphPathSearch_Construct || !SupportSystem->GetGrid(GridOrigin, GridSize))
    {
        return false;
    }

    FNavGraphCells& Grid = Cells;
    if (!AreCellsInitialized())
    {
        const float Origin[3] = { GridOrigin.X / CellSizeXY, GridOrigin.Y / CellSizeXY, GridOrigin.Z / CellSizeZ };
        int32_t Size[3] = {};
        for (int32_t Axis = 0; Axis < 3; ++Axis)
        {
            Grid.Origin[Axis] = static_cast<int32_t>(FMath::RoundHalfFromZero(Origin[Axis]));
            Size[Axis] = GridSize[Axis] < MaxGridCells ? GridSize[Axis] : MaxGridCells;
        }
        if (Size[0] != GridSize[0] || Size[1] != GridSize[1] || Size[2] != GridSize[2])
        {
            UE_LOG(LogNavigation, Error, TEXT("Levels bounds are too large! Current(x:%d y:%d z:%d) Max(x:%d y:%d z:%d). Make sure that all FortStaticMeshActors are placed in tile/foundation boundaries."),
                GridSize[0], GridSize[1], GridSize[2], MaxGridCells, MaxGridCells, MaxGridCells);
        }

        Grid.NumBlocks = 1;
        for (int32_t Axis = 0; Axis < 3; ++Axis)
        {
            Grid.Size[Axis] = Size[Axis];
            Grid.BlockShift[Axis] = BlockShift[Axis];
            Grid.BlockMask[Axis] = (1 << BlockShift[Axis]) - 1;
            Grid.Blocks[Axis] = (Size[Axis] + Grid.BlockMask[Axis]) >> BlockShift[Axis];
            Grid.NumBlocks *= Grid.Blocks[Axis];
        }
        Grid.CellsPerBlock = 1 << (BlockShift[0] + BlockShift[1] + BlockShift[2]);

        Grid.BlockCells.Reset();
        Grid.BlockCells.AddUninitialized(Grid.NumBlocks);
        for (int32_t& BlockCell : Grid.BlockCells)
        {
            BlockCell = -1;
        }
        Grid.Cells.Reset();

        TArray<TArray<uint32_t>>& Links = BlockLinks;
        Links.Reset();
        Links.AddZeroed(Grid.NumBlocks);
    }

    if (!PathSearch)
    {
        PathSearch = Natives::FNavGraphPathSearch_Construct(FMemory::Malloc(PathSearchSize), this);
    }

    GraphFlags = GraphFlags | SuspendBlockUpdates;
    SupportSystem->NavGraph = this;
    UE_LOG(LogFortNavigation, Log, TEXT("AFortNavigationGraph: cells origin (%d, %d, %d) size %dx%dx%d, %d blocks of %d cells, linked to %s"),
        Grid.Origin[0], Grid.Origin[1], Grid.Origin[2], Grid.Size[0], Grid.Size[1], Grid.Size[2], Grid.NumBlocks, Grid.CellsPerBlock, *SupportSystem->GetName());
    return true;
#else
    return false;
#endif
}

bool AFortNavigationGraph::ResolveTerrainLoader()
{
    static const bool bResolved = []
    {
        // AFortNavigationGraph::OnWorldInitialized (6.02 CL-4461277 0xAD84C0, 6.10 CL-4480234 0xB07860, 6.20 CL-4497486
        // 0xB5FDF0), the function that logs its own time, keeps `this` from its prologue (mov rbx, rcx), lays the cells out
        // over the support grid's bounds (lea rcx, [rbx+Cells]; call, 0xAD20A0) and then hands the terrain to its loader
        // with the world, the support system and itself (mov r8, rbx; mov rdx, rsi; mov rcx, r13; call 0xAD4620; 6.10
        // 0xB038E0, 6.20 0xB5BE70): the function that warns of misaligned terrain. Core lays its cells out earlier (when the
        // support grid is, so the buildings registered from then on fill them), which is why the loader is called on its
        // own; the rest of OnWorldInitialized is Core's (OnWorldInitialized below).
        const std::vector<uintptr_t> WorldInitRefs = Finder::StringRefs(L"AFortNavigationGraph::OnWorldInitialized time:%.3fms memory:%.1fkB");
        const std::vector<uintptr_t> LoaderRefs = Finder::StringRefs(L"Misaligned terrain data found in level [%s]!");
        const uintptr_t WorldInit = WorldInitRefs.size() == 1 ? Finder::FunctionStart(WorldInitRefs[0]) : 0;
        const uintptr_t WorldInitEnd = WorldInit ? Finder::FunctionEnd(WorldInit) : 0;
        if (!WorldInitEnd || LoaderRefs.empty() || Natives::AFortNavigationGraph_Cells < 0)
        {
            UE_LOG(LogFortNavigation, Log, TEXT("Finder: AFortNavigationGraph's terrain loader not looked for (OnWorldInitialized %s, %llu loader string refs), Core decodes the terrain"), (WorldInit != 0) ? TEXT("true") : TEXT("false"), LoaderRefs.size());
            return false;
        }

        // The register `this` is kept in: mov r64, rcx (REX.W 8B /r, rm = rcx).
        int32_t ThisRegister = -1;
        for (uintptr_t Site = WorldInit; Site + 3 <= WorldInit + 0x20 && ThisRegister < 0; ++Site)
        {
            const uint8_t Rex = Byte(Site);
            const uint8_t ModRm = Byte(Site + 2);
            if ((Rex == 0x48 || Rex == 0x4C) && Byte(Site + 1) == 0x8B && (ModRm & 0xC7) == 0xC1)
            {
                ThisRegister = ((ModRm >> 3) & 7) | (Rex & 0x04 ? 8 : 0);
            }
        }
        const auto IsLoader = [&LoaderRefs](uintptr_t Target)
        {
            for (const uintptr_t Ref : LoaderRefs)
            {
                if (Finder::FunctionStart(Ref) == Target)
                {
                    return true;
                }
                for (const auto& [Begin, End] : Finder::FunctionChunks(Target))
                {
                    if (Ref >= Begin && Ref < End)
                    {
                        return true;
                    }
                }
            }
            return false;
        };
        // mov <reg>, <reg> with REX.W: Rex is 48 or 49 (4C or 4D for r8 as the destination), Reg the destination.
        const auto IsMovTo = [](uintptr_t Site, bool bExtendedDestination, uint8_t Reg, int32_t& OutSource)
        {
            const uint8_t Rex = Byte(Site);
            const uint8_t ModRm = Byte(Site + 2);
            if ((Rex & 0xFE) != (bExtendedDestination ? 0x4C : 0x48) || Byte(Site + 1) != 0x8B || (ModRm & 0xF8) != (0xC0 | (Reg << 3)))
            {
                return false;
            }
            OutSource = (ModRm & 7) | (Rex & 0x01 ? 8 : 0);
            return true;
        };
        // lea rcx, [<this>+Cells] (disp32), the cells' layout, within the 0x60 bytes before the loader's call (6.02: 0x35).
        const auto LoadsCells = [ThisRegister](uintptr_t CallSite)
        {
            for (uintptr_t Site = CallSite - 0x60; Site + 7 <= CallSite; ++Site)
            {
                const uint8_t Rex = Byte(Site);
                const uint8_t ModRm = Byte(Site + 2);
                if ((Rex == 0x48 || Rex == 0x49) && Byte(Site + 1) == 0x8D && (ModRm & 0xF8) == 0x88 && ((ModRm & 7) | (Rex & 0x01 ? 8 : 0)) == ThisRegister
                    && (ModRm & 7) != 4 && Displacement(Site + 3) == static_cast<int32_t>(Natives::AFortNavigationGraph_Cells))
                {
                    return true;
                }
            }
            return false;
        };

        uintptr_t Loader = 0;
        int32_t Matches = 0;
        for (const auto& [Site, Target] : ThisRegister >= 0 ? Finder::DirectCalls(WorldInit, WorldInitEnd) : std::vector<std::pair<uintptr_t, uintptr_t>>())
        {
            int32_t GraphSource = -1;
            int32_t Ignored = -1;
            if (Site >= WorldInit + 9 && IsLoader(Target) && IsMovTo(Site - 9, true, 0, GraphSource) && GraphSource == ThisRegister && IsMovTo(Site - 6, false, 2, Ignored)
                && IsMovTo(Site - 3, false, 1, Ignored) && LoadsCells(Site))
            {
                Loader = Target;
                ++Matches;
            }
        }
        if (Matches != 1)
        {
            UE_LOG(LogFortNavigation, Log, TEXT("Finder: AFortNavigationGraph's terrain loader not found in OnWorldInitialized (0x%llX, %d matching calls, this in register %d), Core decodes the terrain"),
                WorldInit - Finder::ImageBase(), Matches, ThisRegister);
            return false;
        }
        Natives::AFortNavigationGraph_LoadTerrainCells = reinterpret_cast<decltype(Natives::AFortNavigationGraph_LoadTerrainCells)>(Loader);
        UE_LOG(LogFortNavigation, Log, TEXT("Finder: AFortNavigationGraph's terrain loader 0x%llX, called by OnWorldInitialized 0x%llX"), Loader - Finder::ImageBase(), WorldInit - Finder::ImageBase());
        return true;
    }();
    return bResolved;
}

int32_t AFortNavigationGraph::LoadTerrainCells(UWorld* World)
{
#if WITH_SERVER_CODE
    // #424: husks came up under the ground. The encounters' spawn queries (EncounterRandomDirectionQuery's
    // FortQueryGenerator_PointsFromNavGraph, GenerateItems 6.02 CL-4461277 0xA69A70) take only flat cells by default
    // (bOnlyFlatSurface, the class default's 0xCA at +0x198): a cell whose byte +18 is set is left out (0xA6A239). That
    // byte is the top byte of a WorldCells entry's location word, turned with the level, which the game's loader writes
    // with the rest of the entry: the ground links (+15), the steps (+6), the jumps (+16, the fourth word's low byte) and
    // bit 28 of the links word (+19), and it then links the cells the links word's bits 20-27 point to (0xAD59B0) and works
    // out the climbs (+17, 0xAE2B30). Core's decoding had the links and steps only, so a sloped terrain cell (a cave
    // ramp: Arid_3x3_Terrain_a's cell (0,0,1) has 0x6F there) counted as flat. The generator puts its points half a cell
    // up and projects them with a capsule trace down (ProjectionData: ExtentZ 160, PostProjectionVerticalOffset -140); on
    // a slope the capsule starts inside the ground, the trace hits where it starts, and the husk spawned 140 under it.
    AFortGameStateZone* GameState = World ? Cast<AFortGameStateZone>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    UBuildingStructuralSupportSystem* SupportSystem = GameState ? static_cast<UBuildingStructuralSupportSystem*>(GameState->StructuralSupportSystem) : nullptr;
    if (!SupportSystem || static_cast<AFortNavigationGraph*>(SupportSystem->NavGraph) != this || !ResolveTerrainLoader())
    {
        return DecodeTerrainCells(World);
    }

    Natives::AFortNavigationGraph_LoadTerrainCells(World, SupportSystem, this);
    // The cells with ground navigation, as the game tests a cell for it (0xA781D0).
    int32_t Loaded = 0;
    for (const FNavGraphCell& Cell : Cells.Cells)
    {
        if (Cell.GroundLinks || Cell.GroundSteps || Cell.GroundJumps || (Cell.Reserved19 & 1))
        {
            ++Loaded;
        }
    }
    return Loaded;
#else
    return 0;
#endif
}

// Whether the build's cells are FNavGraphCell. GetCellIndex (7.40 0xBF5C00, 14.20 0x1D9E1A0) fills a new block's: mov rax,
// [rsi+58h] (Cells); lea rcx, [rdi+rdi*4]; inc ebp; movups [rax+rcx*4], xmm0; mov [rax+rcx*4+10h], r12d. Older builds have
// other code there and are taken as they are; one after 14.20 must show it.
static bool AreCellsKnown()
{
    constexpr uint32_t LastReadChangelist = 14354056;
    const uintptr_t Function = reinterpret_cast<uintptr_t>(Natives::FNavGraphCells_GetCellIndex);
    return Packed::Changelist() <= LastReadChangelist
        || (Function && FindPattern(Function, Function + 0x180, { 0x48, 0x8B, 0x46, 0x58, 0x48, 0x8D, 0x0C, 0xBF, 0xFF, 0xC5, 0x0F, 0x11, 0x04, 0x88, 0x44, 0x89, 0x64, 0x88, 0x10 }));
}

int32_t AFortNavigationGraph::DecodeTerrainCells(UWorld* World)
{
    if (!AreCellsKnown())
    {
        UE_LOG(LogFortNavigation, Warning, TEXT("AFortNavigationGraph: the build's cells aren't as Core knows them: the terrain isn't decoded"));
        return 0;
    }
    int32_t Loaded = 0;
    for (TObjectIterator<AFortWorldSettings> It; It; ++It)
    {
        AFortWorldSettings* Settings = *It;
        if (Settings->GetWorld() != World || Settings->HasAnyFlags(RF_ArchetypeObject))
        {
            continue;
        }

        const TArray<int32_t>& WorldCells = Settings->WorldCells;
        ULevel* Level = Cast<ULevel>(Settings->GetOuter());
        if (WorldCells.Num() < 2 || WorldCells[0] != WorldCellsHeader || WorldCells[1] != WorldCellsVersion || !Level)
        {
            continue;
        }

        FTransform LevelTransform;
        for (TObjectIterator<ULevelStreaming> Streaming; Streaming; ++Streaming)
        {
            if (Streaming->LoadedLevel == Level)
            {
                LevelTransform = Streaming->LevelTransform;
                break;
            }
        }

        const FVector& Origin = Settings->WorldCellsOrigin;
        const float Yaw = TransformYaw(LevelTransform);
        const int32_t Quarter = ((static_cast<int32_t>(FMath::RoundHalfFromZero(Yaw / 90.0f)) % 4) + 4) % 4;
        float OriginX = 0.0f;
        float OriginY = 0.0f;
        RotateQuarter(Origin.X, Origin.Y, Quarter, OriginX, OriginY);
        OriginX += LevelTransform.Translation.X;
        OriginY += LevelTransform.Translation.Y;
        const float OriginZ = Origin.Z + LevelTransform.Translation.Z;
        if (FMath::Abs(Yaw - FMath::RoundHalfFromZero(Yaw / 90.0f) * 90.0f) > 1.0f || !IsAligned(OriginX, CellSizeXY) || !IsAligned(OriginY, CellSizeXY) || !IsAligned(OriginZ, CellSizeZ))
        {
            UE_LOG(LogNavigation, Warning, TEXT("Misaligned terrain data found in level [%s]!"), *Level->GetOutermost()->GetName());
            continue;
        }

        FNavGraphCells& Grid = Cells;
        const int32_t BaseX = static_cast<int32_t>(FMath::RoundHalfFromZero(OriginX / CellSizeXY)) - Grid.Origin[0];
        const int32_t BaseY = static_cast<int32_t>(FMath::RoundHalfFromZero(OriginY / CellSizeXY)) - Grid.Origin[1];
        const int32_t BaseZ = static_cast<int32_t>(FMath::RoundHalfFromZero(OriginZ / CellSizeZ)) - Grid.Origin[2];
        int32_t MaxX = 0;
        int32_t MaxY = 0;
        bool bOutside = false;
        for (int32_t Index = 2; Index + 3 < WorldCells.Num(); Index += 4)
        {
            const uint32_t Location = static_cast<uint32_t>(WorldCells[Index]);
            const uint32_t Links = static_cast<uint32_t>(WorldCells[Index + 1]);
            const uint32_t Steps = static_cast<uint32_t>(WorldCells[Index + 2]);
            const uint8_t GroundLinks = static_cast<uint8_t>(Links >> 12);
            const uint8_t StepsUp = static_cast<uint8_t>(Steps);
            const uint8_t StepsDown = static_cast<uint8_t>(Steps >> 8);
            if (!GroundLinks && !StepsUp && !StepsDown)
            {
                continue;
            }

            float CellX = 0.0f;
            float CellY = 0.0f;
            RotateQuarter(static_cast<float>(Location & 0xFFF), static_cast<float>((Location >> 12) & 0xFFF), Quarter, CellX, CellY);
            const int32_t Coords[3] = { BaseX + static_cast<int32_t>(CellX), BaseY + static_cast<int32_t>(CellY), BaseZ + static_cast<int32_t>(Links & 0xFFF) };
            if (Coords[0] < 0 || Coords[0] >= Grid.Size[0] || Coords[1] < 0 || Coords[1] >= Grid.Size[1] || Coords[2] < 0 || Coords[2] >= Grid.Size[2])
            {
                bOutside = true;
                MaxX = Coords[0] > MaxX ? Coords[0] : MaxX;
                MaxY = Coords[1] > MaxY ? Coords[1] : MaxY;
                continue;
            }

            const int32_t CellIndex = Natives::FNavGraphCells_GetCellIndex(&Grid, Coords);
            if (CellIndex < 0 || CellIndex >= Grid.Cells.Num())
            {
                continue;
            }
            FNavGraphCell& Cell = Grid.Cells[CellIndex];
            Cell.GroundLinks |= RotateDirections(GroundLinks, Quarter);
            Cell.GroundSteps |= static_cast<uint16_t>((RotateDirections(StepsUp, Quarter) << 8) | RotateDirections(StepsDown, Quarter));
            ++Loaded;
        }

        if (bOutside)
        {
            UE_LOG(LogNavigation, Warning, TEXT("Terrain in level:%s is larger than building system bounds! NewMaxX:%d NewMaxY:%d"), *Level->GetOutermost()->GetName(), MaxX, MaxY);
        }
    }
    return Loaded;
}

void AFortNavigationGraph::OnWorldInitialized()
{
#if WITH_SERVER_CODE
    // Where the build keeps Epic's, it is the whole of it: UFortNavSystem::PrepareBoundsAndUnlock calls it (12.10
    // 0x15F1BA0). Its body runs only while the cells aren't laid out (BlockCells.Num() <= 0): their layout over the
    // support grid's GridBounds widened to the loaded levels' terrain, the terrain's cells, the support system's
    // NavGraph and its buildings (0x1B2F020), every block's links, the path search, the nav areas' costs from the
    // FortNavSystem's NavArea classes, and the terrain's nav links (STAT_NavGraphTerrainLinks: an AFortNavLinkContainer
    // of UFortStaticMeshLinkComponent, 0x160DBA0). Core's copy below is for the builds that strip it (1.7.2).
    if (Natives::AFortNavigationGraph_OnWorldInitialized)
    {
        const double Started = FPlatformTime::Seconds();
        Natives::AFortNavigationGraph_OnWorldInitialized(this);
        LogWorldInitialized(L"the game's OnWorldInitialized", (FPlatformTime::Seconds() - Started) * 1000.0);
        return;
    }

    UWorld* World = GetWorld();
    if (!World || !AreCellsInitialized() || !Natives::AFortNavigationGraph_UpdateDirtyBlocks)
    {
        UE_LOG(LogFortNavigation, Warning, TEXT("AFortNavigationGraph: no cells to build (support grid not initialized)"));
        return;
    }

    UFortNavSystem* NavSys = Cast<UFortNavSystem>(reinterpret_cast<UObject*>(World->GetNavigationSystem()));
    if (NavSys && NavSys->NavGraphData != this)
    {
        NavSys->OnNavDataRegistered(this);
    }

    const double Started = FPlatformTime::Seconds();
    const int32_t TerrainCells = LoadTerrainCells(World);
    const FNavGraphCells& Grid = Cells;
    TArray<int32_t> Blocks;
    for (int32_t Block = 0; Block < Grid.BlockCells.Num(); ++Block)
    {
        if (Grid.BlockCells[Block] != -1)
        {
            Blocks.Add(Block);
        }
    }
    UE_LOG(LogFortNavigation, Log, TEXT("AFortNavigationGraph: %d terrain cells (%s), %d cells in %d blocks"), TerrainCells,
        Natives::AFortNavigationGraph_LoadTerrainCells ? L"the game's loader, cells with ground navigation" : L"Core's decoding", Grid.Cells.Num(), Blocks.Num());

    // Every block's links in one go, as Epic's OnWorldInitialized builds them (5.30 0xAF46E0: a loop over the blocks
    // calling the block link builder, then the log below, timed from its start): the intact dirty-block update (5.30
    // 0xAFD470) runs that builder for each dirty block, then empties the list.
    TArray<int32_t>& Dirty = DirtyBlocks;
    for (const int32_t Block : Blocks)
    {
        Dirty.Add(Block);
    }
    Natives::AFortNavigationGraph_UpdateDirtyBlocks(this);
    const double ElapsedMs = (FPlatformTime::Seconds() - Started) * 1000.0;

    GraphFlags = GraphFlags & ~SuspendBlockUpdates;

    const TArray<TArray<uint32_t>>& Links = BlockLinks;
    size_t Bytes = static_cast<size_t>(Grid.Cells.Max()) * sizeof(FNavGraphCell) + static_cast<size_t>(Grid.BlockCells.Max()) * sizeof(int32_t) + static_cast<size_t>(Links.Max()) * sizeof(TArray<uint32_t>);
    for (const TArray<uint32_t>& BlockLinkList : Links)
    {
        Bytes += static_cast<size_t>(BlockLinkList.Max()) * sizeof(uint32_t);
    }
    UE_LOG(LogNavigation, Log, TEXT("AFortNavigationGraph::OnWorldInitialized time:%.3fms memory:%.1fkB"), ElapsedMs, static_cast<double>(Bytes) / 1024.0);
#endif
}

void AFortNavigationGraph::LogWorldInitialized(const wchar_t* By, double ElapsedMs) const
{
    if (!AreCellsInitialized())
    {
        UE_LOG(LogFortNavigation, Warning, TEXT("AFortNavigationGraph: %s left no cells"), By);
        return;
    }
    const FNavGraphCells& Grid = Cells;
    int32_t BuiltBlocks = 0;
    int32_t NumLinks = 0;
    for (const TArray<uint32_t>& BlockLinkList : static_cast<const TArray<TArray<uint32_t>>&>(BlockLinks))
    {
        BuiltBlocks += BlockLinkList.Num() > 0 ? 1 : 0;
        NumLinks += BlockLinkList.Num();
    }
    UE_LOG(LogFortNavigation, Log, TEXT("AFortNavigationGraph: %s laid out origin (%d, %d, %d) size %dx%dx%d, %d blocks of %d cells, %d cells, %d links in %d blocks, path search %s%s"),
        By, Grid.Origin[0], Grid.Origin[1], Grid.Origin[2], Grid.Size[0], Grid.Size[1], Grid.Size[2], Grid.NumBlocks, Grid.CellsPerBlock, Grid.Cells.Num(), NumLinks, BuiltBlocks,
        PathSearch ? TEXT("made") : TEXT("missing"), *(ElapsedMs >= 0.0 ? FString::Printf(TEXT(" (%.3fms)"), ElapsedMs) : FString()));
}

bool AFortNavigationGraph::IsCellUsed(const FVector& Location) const
{
    if (!AreCellsInitialized())
    {
        return false;
    }
    const FNavGraphCells& Grid = Cells;
    const int32_t Coords[3] = {
        FMath::RoundToInt(Location.X / CellSizeXY) - Grid.Origin[0],
        FMath::RoundToInt(Location.Y / CellSizeXY) - Grid.Origin[1],
        FMath::FloorToInt(Location.Z / CellSizeZ) - Grid.Origin[2],
    };
    if (Coords[0] < 0 || Coords[0] >= Grid.Size[0] || Coords[1] < 0 || Coords[1] >= Grid.Size[1] || Coords[2] < 0 || Coords[2] >= Grid.Size[2])
    {
        return false;
    }
    const int32_t Block = (Coords[0] >> Grid.BlockShift[0]) + Grid.Blocks[0] * ((Coords[1] >> Grid.BlockShift[1]) + Grid.Blocks[1] * (Coords[2] >> Grid.BlockShift[2]));
    const int32_t FirstCell = Block >= 0 && Block < Grid.BlockCells.Num() ? Grid.BlockCells[Block] : -1;
    const int32_t CellIndex = FirstCell + ((Coords[0] & Grid.BlockMask[0]) | ((Coords[1] & Grid.BlockMask[1]) << Grid.BlockShift[0]) | ((Coords[2] & Grid.BlockMask[2]) << (Grid.BlockShift[0] + Grid.BlockShift[1])));
    if (FirstCell < 0 || CellIndex >= Grid.Cells.Num())
    {
        return false;
    }
    const FNavGraphCell& Cell = Grid.Cells[CellIndex];
    return Cell.Walls || Cell.CenterLinks || (Cell.Floors & 0xF) || Cell.GroundLinks || Cell.GroundSteps || Cell.GroundJumps || (Cell.Reserved19 & 1) || Cell.RampLinkCount || Cell.FloorLinkCount;
}

FString AFortNavigationGraph::DescribeCellAt(const FVector& Location, bool& bOutBuilt) const
{
    bOutBuilt = false;
    if (!AreCellsInitialized())
    {
        return L"no cells";
    }

    // The cell index FNavGraphCells::GetCellIndex works out (6.00 CL-4395664 0xB13940), without allocating the block it
    // allocates when the block is missing: block (x >> ShiftX) + BlocksX * ((y >> ShiftY) + BlocksY * (z >> ShiftZ)), then
    // the cell in it (x & MaskX) | (y & MaskY) << ShiftX | (z & MaskZ) << (ShiftX + ShiftY).
    const FNavGraphCells& Grid = Cells;
    const int32_t Coords[3] = {
        FMath::FloorToInt(Location.X / CellSizeXY) - Grid.Origin[0],
        FMath::FloorToInt(Location.Y / CellSizeXY) - Grid.Origin[1],
        FMath::FloorToInt(Location.Z / CellSizeZ) - Grid.Origin[2],
    };
    const FString Description = FString::Printf(L"(%d, %d, %d)", Coords[0], Coords[1], Coords[2]);
    if (Coords[0] < 0 || Coords[0] >= Grid.Size[0] || Coords[1] < 0 || Coords[1] >= Grid.Size[1] || Coords[2] < 0 || Coords[2] >= Grid.Size[2])
    {
        return Description + L" outside the grid";
    }
    const int32_t Block = (Coords[0] >> Grid.BlockShift[0]) + Grid.Blocks[0] * ((Coords[1] >> Grid.BlockShift[1]) + Grid.Blocks[1] * (Coords[2] >> Grid.BlockShift[2]));
    const int32_t FirstCell = Block >= 0 && Block < Grid.BlockCells.Num() ? Grid.BlockCells[Block] : -1;
    if (FirstCell < 0)
    {
        return Description + FString::Printf(L" in empty block %d", Block);
    }
    bOutBuilt = true;
    const int32_t CellIndex = FirstCell + ((Coords[0] & Grid.BlockMask[0]) | ((Coords[1] & Grid.BlockMask[1]) << Grid.BlockShift[0]) | ((Coords[2] & Grid.BlockMask[2]) << (Grid.BlockShift[0] + Grid.BlockShift[1])));
    if (CellIndex < 0 || CellIndex >= Grid.Cells.Num())
    {
        return Description + FString::Printf(L" in block %d, cell %d past the %d cells", Block, CellIndex, Grid.Cells.Num());
    }
    const FNavGraphCell& Cell = Grid.Cells[CellIndex];
    const TArray<TArray<uint32_t>>& Links = BlockLinks;
    const int32_t BlockLinkCount = Block < Links.Num() ? Links[Block].Num() : -1;
    return Description + FString::Printf(L" in block %d (%d links): ground links 0x%02X, steps 0x%04X, floors 0x%02X, walls 0x%02X, ramp/floor links %d/%d",
        Block, BlockLinkCount, Cell.GroundLinks, Cell.GroundSteps, Cell.Floors, Cell.Walls, Cell.RampLinkCount, Cell.FloorLinkCount);
}
