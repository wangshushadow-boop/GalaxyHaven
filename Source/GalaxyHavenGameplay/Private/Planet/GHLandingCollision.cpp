#include "Planet/GHHomeScene.h"
#include "Building/GHBuildingDebris.h"
#include "Building/GHBuildingGrid.h"
#include "Components/CapsuleComponent.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Misc/Crc.h"

namespace
{
    bool CollisionInstalled(const USceneComponent* Body)
    {
        return Body && Body->IsRegistered() && Body->IsPhysicsStateCreated() && Body->IsCollisionEnabled();
    }

    bool FixedBoxesInstalled(const GH::Building::FPiece& Part, int32 Index)
    {
        const auto* Root = Part.Body.Get();
        if (!CollisionInstalled(Root) || Root->PieceIndex != Index) return false;
        int32 Count = 1;
        for (const USceneComponent* Child : Root->GetAttachChildren())
        {
            const auto* Box = Cast<UGHBuildingBox>(Child);
            if (!Box) continue;
            if (!CollisionInstalled(Box) || Box->PieceIndex != Index) return false;
            ++Count;
        }
        return Count == Part.BoxCount();
    }
}

bool AGHHomeScene::LandingCollision(const TSet<FIntVector>& Keys, uint32& CRC) const
{
    const auto& Structures = State->Structures();
    const auto& Parts = Structures.Pieces();
    const auto Field = State->Home().Terrain();
    const auto Trees = Field->Trees();
    // 两端的其他观察者、缓存和临时需求不同。只取指定区块命中的唯一槽位，按记录顺序核对。
    TSet<int32> TreeIndices, FixedIndices;
    for (const auto Key : Keys)
    {
        if (const auto* Slots = TreeSlots.Find(Key)) TreeIndices.Append(*Slots);
        const auto Bounds = GH::Planet::FHomeTerrain::ChunkBounds(GH::Planet::HomeCenter, Key);
        GH::Building::FBuildingGrid::Visit(Structures.Grid(), Parts, Bounds, [&](const auto& Part)
        {
            if (Part.WorldBounds().Intersect(Bounds)) FixedIndices.Add(int32(&Part - Parts.GetData()));
        });
    }
    const auto Add = [&](int32 Value) { CRC = FCrc::MemCrc32(&Value, sizeof(Value), CRC); };
    auto Roots = TreeIndices.Array();
    Roots.Sort();
    Add(Roots.Num());
    for (int32 I : Roots)
    {
        const int32 Id = Trees[I].Id;
        const bool bRemoved = Field->TreeRemoved(Id);
        const auto* Trunk = Trunks.FindRef(Id).Get();
        if (bRemoved ? Trunk != nullptr : !CollisionInstalled(Trunk)) return false;
        Add(Id);
        Add(bRemoved);
    }
    auto Fixed = FixedIndices.Array();
    Fixed.Sort();
    Add(Fixed.Num());
    for (int32 I : Fixed)
    {
        const auto& Part = Parts[I];
        if (!FixedBoxesInstalled(Part, I)) return false;
        Add(Part.Id);
        Add(Part.BoxCount());
    }

    // 残件仍全量复制。组内只核对成员身份和形状数量，不要求两端在同一物理帧。
    TArray<int32> Groups;
    Debris.GenerateKeyArray(Groups);
    Groups.Sort();
    Add(Groups.Num());
    for (int32 Id : Groups)
    {
        const auto* Group = FindDebris(Id);
        const auto Indices = Structures.DebrisMembers(Id);
        if (!Group || !Group->IsActiveGroup() || !CollisionInstalled(Group->GetRootComponent()) ||
            Indices.IsEmpty() || Group->GetMembers().Num() != Indices.Num()) return false;
        Add(Id);
        Add(Indices.Num());
        Add(Group->FromFire());
        for (int32 I = 0; I < Indices.Num(); ++I)
        {
            const auto& Member = Group->GetMembers()[I];
            const auto& Part = Parts[Indices[I]];
            if (Member.Id != Part.Id || Member.BoxCount() != Part.BoxCount()) return false;
            Add(Member.Id);
            Add(Member.BoxCount());
        }
    }
    return true;
}
