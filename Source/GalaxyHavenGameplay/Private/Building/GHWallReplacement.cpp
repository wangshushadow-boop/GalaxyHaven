#include "Building/GHWallReplacement.h"
#include "Building/GHBuildGeometry.h"
#include "Building/GHBuildingLoad.h"
#include "Building/GHWallCatalog.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/Controller.h"
#include "Inventory/GHInventoryComponent.h"
#include "Planet/GHPlanetCharacter.h"
#include <gametools/building/replacement.hpp>

namespace GH::Building
{
    namespace
    {
        namespace B = gametools::building;

        // 在根地基局部整数厘米格描述墙底承载边和墙顶梁座。翻面不移动边，楼上墙底对接实际楼板。
        B::Socket WallSocket(const FPiece& Part, bool bTop)
        {
            const auto Point = Geometry::WallPin(Part.Slot);
            const double Z = Geometry::Storey * Part.Level + (bTop ? Geometry::WallHeight : 0.);
            return {{uint64(Part.Id), uint64(bTop)},
                {FMath::RoundToInt64(Point.X), FMath::RoundToInt64(Point.Y), FMath::RoundToInt64(Z)},
                uint32(bTop ? EPart::Beam : EPart::Wall), bTop ? 3 : -3};
        }

        EPlacement CheckReplacement(const TArray<FPiece>& Pieces, const FPiece& Old, const FPiece& Next)
        {
            Geometry::FSlotTable Slots;
            Slots.Add(Geometry::SlotKey(Next));
            TSet<Geometry::FSlotKey> Occupied;
            B::Socket Local[] = {WallSocket(Old, false), WallSocket(Old, true)};
            const B::Socket Fresh[] = {WallSocket(Next, false), WallSocket(Next, true)};
            std::vector<B::SlotId> Taken;
            std::vector<B::Socket> Neighbors;
            std::vector<B::IncidentJoint> Links;
            std::vector<B::JointRemap> Remap;
            for (const auto& P : Pieces)
            {
                if (!P.Fixed()) continue;
                // 墙面附件绑定原编号。换墙只迁移标准梁座，不能把附件误判成顶梁，或让换件割断宿主。
                if (P.Kind == EPart::Module && (P.HostId == Old.Id || P.LinkId == Old.Id))
                    return EPlacement::NeedSupport;
                if (P.FloorId != Old.FloorId || P.Kind == EPart::Block) continue;
                if (P.Kind == EPart::Wall && (P.Slot < 0 || P.Slot >= 4)) return EPlacement::Invalid;
                const auto Key = Geometry::SlotKey(P);
                if (Occupied.Contains(Key))
                {
                    // 其他墙的多个片段共享一槽。目标是未切整墙，同槽不允许还有别的墙片。
                    if (P.Kind != EPart::Wall || Key == Geometry::SlotKey(Old)) return EPlacement::Occupied;
                    continue;
                }
                Occupied.Add(Key);
                Slots.Add(Key);
                const bool bTop = Old.Supports(P);
                if (!bTop && !P.Supports(Old)) continue;
                if (!P.Floor.Equals(Old.Floor, .01)) return EPlacement::Invalid;
                auto& Seat = Local[bTop ? 1 : 0];
                auto Neighbor = Seat;
                Neighbor.key = {uint64(P.Id), uint64(Old.Slot)};
                Neighbor.direction = -Seat.direction;
                Neighbor.used = 1;
                Neighbors.push_back(Neighbor);
                ++Seat.used;
                const auto Id = bTop ? JointId(P, Old) : JointId(Old, P);
                Links.push_back({Id, Seat.key, Neighbor.key});
                // 门框不提供梁座。漏掉必保边由 B3 拒绝，即使还有别的柱子能托梁。
                if (bTop ? Next.Supports(P) : P.Supports(Next))
                    Remap.push_back({Id, bTop ? JointId(P, Next) : JointId(Next, P), Fresh[bTop ? 1 : 0].key});
            }
            if (!Local[0].used) return EPlacement::NeedSupport;
            Slots.Seal();
            const B::SlotId Before = Slots.Id(Geometry::SlotKey(Old)), After = Slots.Id(Geometry::SlotKey(Next));
            for (const auto& Key : Occupied) Taken.push_back(Slots.Id(Key));
            const B::PartSnapshot Current{{uint64(Old.Id), {&Before,1}, Local}, Neighbors, Links};
            const B::PlacedPart Replacement{uint64(Next.Id), {&After,1}, {Fresh, Next.bDoorFrame ? 1u : 2u}};
            const auto Change = B::plan_replacement(Current, Replacement, Remap, Taken);
            switch (Change.status)
            {
            case B::ChangeStatus::Success: return EPlacement::Ready;
            case B::ChangeStatus::RequiredJoint: return EPlacement::NeedSupport;
            case B::ChangeStatus::Occupied: return EPlacement::Occupied;
            default: return EPlacement::Invalid;
            }
        }
    }

    EPlacement PlanWallReplacement(const TArray<FPiece>& Pieces, int32 TargetId, bool bDoor,
        FPiece& Preview, FWallEdit* Edit, FLoadRules Rules, EGHWallSurface Surface, int32 DefinitionId)
    {
        if (!ValidSurface(Surface, !bDoor) || (!bDoor && DefinitionId <= 0)) return EPlacement::Invalid;
        const auto* Old = Pieces.FindByPredicate([TargetId](const FPiece& P) { return P.Id == TargetId; });
        if (!Old || !Old->Fixed()) return EPlacement::Stale;
        if (Old->Kind != EPart::Wall || Old->bStone || Old->bDoorFrame || !Wall::IsWhole(Old->Cells))
            return EPlacement::NeedWholeWall;
        if (Old->Id <= 0 || Old->Slot < 0 || Old->Slot > 3 || !ValidLevel(Old->Kind, Old->Level)) return EPlacement::Invalid;
        int32 LastId = 0;
        for (const auto& P : Pieces) LastId = FMath::Max(LastId, P.Id);
        if (LastId == MAX_int32) return EPlacement::Invalid;

        Preview = *Old;
        Preview.Id = LastId + 1;
        Preview.Body.Reset();
        // 新墙拥有新编号，不能把旧墙的编辑归属交给新件。
        Preview.WallId = 0;
        Preview.Cells.Reset();
        Preview.WallDamage.Reset();
        Preview.WallCoverCuts = 0;
        Preview.WallCover = Wall::CoverMask(Pieces, Preview);
        Preview.bStone = !bDoor;
        Preview.Surface = Surface;
        Preview.WallDefinitionId = bDoor ? 0 : DefinitionId;
        Preview.bDoorFrame = bDoor;
        if (bDoor)
        {
            TArray<uint8> Removed;
            TArray<TArray<uint8>> Components;
            if (!Wall::Edit(Old->Cells, FVector::ZeroVector, FVector::ZeroVector, Wall::EStroke::Cut,
                Removed, Components, Wall::EOpening::Door) || Components.Num() != 1) return EPlacement::Invalid;
            Preview.WallId = Preview.Id;
            Preview.Cells = MoveTemp(Components[0]);
        }
        const auto Check = CheckReplacement(Pieces, *Old, Preview);
        if (Check != EPlacement::Ready) return Check;

        // 改建不增加占用体积。预览复核跨根结构，提交时保留世界下标供原子更新。
        FWallEdit Staged;
        if (Edit) Staged.Pending = Pieces;
        else
        {
            TSet<int32> Domain{Old->FloorId};
            Load::ExpandFloors(Domain, Pieces);
            for (const auto& P : Pieces)
                if (P.Fixed() && Domain.Contains(P.FloorId)) Staged.Pending.Add(P);
        }
        for (int32 I = 0; I < Staged.Pending.Num(); ++I)
        {
            auto& P = Staged.Pending[I];
            if (P.Id == TargetId)
            {
                P.bRemoved = true;
                Staged.Changed.Add(I);
            }
            else if (P.Fixed() && P.FloorId == Old->FloorId && P.Kind == EPart::Beam)
            {
                // 断开的旧边不在 B3 的活动连接中，也必须迁移，否则换件会悄悄修好断梁。
                const int32 Broken = P.BrokenSupports.Find(TargetId);
                if (Broken == INDEX_NONE) continue;
                P.BrokenSupports[Broken] = Preview.Id;
                Staged.Changed.Add(I);
            }
        }
        Staged.Changed.Add(Staged.Pending.Add(Preview));
        if (!DetachedGroups(Staged.Pending, Old->FloorId, {}, Rules).IsEmpty()) return EPlacement::Overload;
        if (Edit) *Edit = MoveTemp(Staged);
        return EPlacement::Ready;
    }
}

GH::Building::EPlacement AGHPlanetCharacter::PreviewReplacement(FVector Eye, FVector Aim, bool bDoor,
    GH::Building::FPiece& Preview, FGHBuildRequest& Request, int32 WallDefinitionId, GH::Building::FWallEdit* Edit) const
{
    using namespace GH::Building;
    // 与拆除共用距离、角色视线、真实命中和版本检查。
    const auto Trace = PreviewDismantle(Eye, Aim, Preview, Request);
    if (Trace != EPlacement::Ready) return Trace;
    if (Request.Action != EGHBuildAction::Dismantle || Preview.Kind != EPart::Wall)
    {
        Request = {};
        Preview = {};
        return EPlacement::NeedWholeWall;
    }
    Request.Action = bDoor ? EGHBuildAction::DoorFrame : EGHBuildAction::Reinforce;
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    // 预览和服务端提交都从当前目录取材质，客户端只提交方案编号。
    const auto& Catalog = State->GetWallCatalog();
    if (!bDoor && !Catalog.Version) return EPlacement::Stale;
    const auto* Definition = bDoor ? nullptr : Catalog.Find(WallDefinitionId);
    if (!bDoor && !Definition) return EPlacement::Invalid;
    FWallEdit Staged;
    const auto Result = PlanWallReplacement(State->HomePieces, Request.TargetId, bDoor, Preview,
        Edit ? &Staged : nullptr, LoadRules(*GetWorld()), Definition ? Definition->Surface : EGHWallSurface::Stone,
        Definition ? Definition->Id : 0);
    if (Result != EPlacement::Ready) return Result;
    if (Definition)
    {
        if (Definition->Costs.Num() != GH::Inventory::ResourceCount) return EPlacement::Stale;
        const auto* Bag = GetController()->FindComponentByClass<UGHInventoryComponent>();
        if (!Bag) return EPlacement::Stale;
        Request.WallDefinitionId = Definition->Id;
        Request.WallCatalogVersion = Catalog.Version;
        Request.InventoryRevision = Bag->GetSnapshot().Revision;
        for (int32 Item = 0; Item < GH::Inventory::ResourceCount; ++Item)
            if (Bag->GetSnapshot().Quantity(Item) < Definition->Costs[Item]) return EPlacement::Shortage;
    }
    if (Edit) *Edit = MoveTemp(Staged);
    return EPlacement::Ready;
}

GH::Building::EPlacement AGHPlanetCharacter::DecideReplacement(const FGHBuildRequest& Request, int32& PieceId)
{
    using namespace GH::Building;
    const bool bDoor = Request.Action == EGHBuildAction::DoorFrame;
    if (!HasAuthority() || (!bDoor && Request.Action != EGHBuildAction::Reinforce) ||
        Request.Kind != uint8(EPart::Wall) || Request.Turns || Request.GroupId || !Request.EndAim.IsZero() ||
        !Request.ExpectedFloor.IsZero() || Request.WinchSerial || Request.BlockMaterial || Request.BlockTool ||
        Request.StartCell != INDEX_NONE || Request.EndCell != INDEX_NONE) return EPlacement::Invalid;

    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!State || (!bDoor && Request.WallCatalogVersion != State->GetWallCatalog().Version))
        return EPlacement::Stale;
    FGHBuildRequest Actual;
    FPiece Preview;
    FWallEdit Edit;
    const auto Result = PreviewReplacement(Request.Eye, Request.Aim, bDoor, Preview, Actual, Request.WallDefinitionId, &Edit);
    if (Result != EPlacement::Ready) return Result;
    if (Actual.TargetId != Request.TargetId || Actual.Slot != Request.Slot ||
        Actual.InventoryRevision != Request.InventoryRevision || !Actual.Hit.Equals(Request.Hit, 1.))
        return EPlacement::Stale;

    const auto Charge = [&]()
    {
        if (bDoor) return true;
        const auto* Definition = State->GetWallCatalog().Find(Actual.WallDefinitionId);
        if (!Definition) return false;
        auto* Bag = GetController()->FindComponentByClass<UGHInventoryComponent>();
        GH::Inventory::FAmounts Cost{};
        for (int32 Item = 0; Item < GH::Inventory::ResourceCount; ++Item)
            Cost[Item] = -Definition->Costs[Item];
        FText Error;
        return Bag && Bag->ApplyMaterials(Cost, Actual.InventoryRevision, Error);
    };
    if (!State->ResolveSupports(Edit.Pending, MoveTemp(Edit.Changed), {}, nullptr, Charge)) return EPlacement::Stale;
    PieceId = Preview.Id;
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven wall replaced old=%d new=%d door=%d rev=%d wall=%d catalog=%d"),
        Actual.TargetId, PieceId, bDoor, State->GetBuildRevision(), Actual.WallDefinitionId, Actual.WallCatalogVersion);
    return EPlacement::Ready;
}
