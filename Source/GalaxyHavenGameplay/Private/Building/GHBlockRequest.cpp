#include "Planet/GHPlanetCharacter.h"
#include "Building/GHBuildPreview.h"
#include "Building/GHBuildGeometry.h"
#include "Debug/GHDebug.h"
#include "Building/GHBlockGrid.h"
#include "Building/GHBlockGeometry.h"
#include "Building/GHBlockGridInternal.h"
#include "Building/GHBlockMaterial.h"
#include "Building/GHBlockShellProbe.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/Controller.h"
#include "Inventory/GHInventoryComponent.h"

namespace GH::Building
{
    struct FBlockPlan
    {
        FWallEdit Edit;
        TArray<int32> LocalToWorld;
        Inventory::FAmounts Cost{};
        TArray<Block::FChange> Changes;
        // 仅服务端在同一笔炮击的选格和分片间传递可修改的材料表。
        TArray<uint32> ShellMaterials;
        Block::FSectionLayout Layout;
        int32 FloorId = 0;
        uint8 HitMaterial = 0;
    };

    namespace Block
    {
        static bool ActiveLayout(const TArray<FPiece>& Parts, int32 FloorId, FSectionLayout& Layout)
        {
            for (const auto& P : Parts)
                if (P.Fixed() && P.FloorId == FloorId && P.Kind == EPart::Block && !Layout.Include(P.Cells))
                    return false;
            return Layout.Prepare();
        }

        // 复用发生重叠的旧片编号。删除后的编号留作历史记录，不交给后来的新片。
        template<typename T>
        static bool Partition(const TArray<FPiece>& Parts, const FPiece& Preview, FBlockPlan& Plan,
            TArray<T>& Materials, TFunctionRef<bool(TArray<TArray<uint8>>&)> Apply)
        {
            auto& Edit = Plan.Edit;
            TArray<int32> Owner;
            auto& Layout = Plan.Layout;
            if (Materials.IsEmpty() && !ActiveLayout(Parts,Preview.FloorId,Layout)) return false;
            Owner.Init(INDEX_NONE,Layout.Num());
            TArray<int32> Sources;
            const bool bSelected = !Materials.IsEmpty();
            if (!bSelected) Materials.AddZeroed(Layout.Num());
            for (int32 I = 0; I < Parts.Num(); ++I)
            {
                const auto& P = Parts[I];
                if (!P.Fixed() || P.FloorId != Preview.FloorId) continue;
                const int32 Source = Edit.Pending.Add(P);
                Plan.LocalToWorld.Add(I);
                if (P.Kind != EPart::Block) continue;
                Sources.Add(Source);
                if (P.Cells.Num() % Stride) return false;
                for (int32 J = 0; J < P.Cells.Num(); J += Stride)
                {
                    const int32 Key = Layout.Offset(KeyAt(P.Cells,J));
                    if (!Owner.IsValidIndex(Key) || !IsSolidMaterial(MatAt(P.Cells,J)) || Owner[Key] != INDEX_NONE) return false;
                    Owner[Key] = Source;
                    if (!bSelected) Materials[Key] = MatAt(P.Cells,J);
                }
            }
#if WITH_DEV_AUTOMATION_TESTS
            if (auto* Buffers = ShellTest::Capture)
            {
                Buffers->Owner = Owner.GetAllocatedSize();
                if (!bSelected) Buffers->Materials = Materials.GetAllocatedSize();
            }
#endif

            TArray<TArray<uint8>> Components;
            if (!Apply(Components)) return false;
            if (Plan.Changes.IsEmpty()) return true; // 本次炮击只有耐久变化。
            int32 NextId = Parts.Last().Id;
            int32 NextIndex = Parts.Num();
            TBitArray<> Reused(false, Edit.Pending.Num());
            for (auto& Cells : Components)
            {
                int32 Best = INDEX_NONE, Most = 0;
                TMap<int32,int32,TInlineSetAllocator<4>> Overlaps;
                for (int32 J = 0; J < Cells.Num(); J += Stride)
                {
                    const int32 Key = Layout.Offset(KeyAt(Cells,J));
                    const int32 S = Owner.IsValidIndex(Key) ? Owner[Key] : INDEX_NONE;
                    if (S == INDEX_NONE || Reused[S]) continue;
                    const int32 N = ++Overlaps.FindOrAdd(S);
                    if (N > Most || (N == Most && S < Best)) { Most = N; Best = S; }
                }
                if (Best == INDEX_NONE)
                {
                    // 构件始终按递增 ID 追加。
                    if (NextId == MAX_int32) return false;
                    const int32 Id = ++NextId;
                    Plan.LocalToWorld.Add(NextIndex++);
                    Best = Edit.Pending.AddDefaulted();
                    auto& New = Edit.Pending[Best];
                    New.Id = Id;
                    New.FloorId = Preview.FloorId;
                    New.Floor = Preview.Floor;
                    New.Kind = EPart::Block;
                }
                else Reused[Best] = true;
                auto& Part = Edit.Pending[Best];
                if (Part.Cells == Cells) continue;
                Part.Cells = MoveTemp(Cells);
                Edit.Changed.Add(Best);
            }
            for (int32 I : Sources)
            {
                if (Reused[I]) continue;
                Edit.Pending[I].bRemoved = true;
                Edit.Pending[I].Cells.Empty();
                Edit.Changed.Add(I);
            }
            return !Edit.Changed.IsEmpty();
        }

        static bool Partition(const TArray<FPiece>& Parts, const FPiece& Preview,
            const FStroke& Stroke, FBlockPlan& Plan)
        {
            TArray<uint8> Materials;
            return Partition(Parts,Preview,Plan,Materials,[&](TArray<TArray<uint8>>& Components)
            {
                TArray<uint8> Before;
                for (int32 I = 0; I < Materials.Num(); ++I)
                    if (Materials[I]) Append(Before,Plan.Layout.KeyAtOffset(I),Materials[I]);
#if WITH_DEV_AUTOMATION_TESTS
                if (ShellTest::Capture) ShellTest::Capture->Sparse = Before.GetAllocatedSize();
#endif
                return PlanEdit(Before,Stroke,Plan.Changes,Components);
            });
        }

        // 预览和服务端从命中格出发复算范围。只查看同一地基的静态积木，客户端不持有伤痕。
        template<typename T>
        static bool SelectShell(const TArray<FPiece>& Parts, FPiece& Preview, FIntVector Origin, double Radius,
            FSectionLayout& Layout, TArray<T>& Materials)
        {
            TArray<int64> Area;
            if (!ShellArea(Origin,Radius,Area)) return false;
            if (!ActiveLayout(Parts,Preview.FloorId,Layout)) return false;
            Materials.AddZeroed(Layout.Num());
            for (const auto& Part : Parts)
            {
                if (!Part.Fixed() || Part.FloorId != Preview.FloorId || Part.Kind != EPart::Block) continue;
                if (Part.Cells.Num() % Stride) return false;
                // 先验证完整地基。命中区外的重复格也会影响伤痕和后续分片。
                int32 Last = INDEX_NONE;
                for (int32 J = 0; J < Part.Cells.Num(); J += Stride)
                {
                    const int32 Key = Layout.Offset(KeyAt(Part.Cells,J));
                    if (Key <= Last || Key >= Materials.Num() || !IsSolidMaterial(MatAt(Part.Cells,J)) || Materials[Key]) return false;
                    Materials[Key] = MatAt(Part.Cells,J);
                    Last = Key;
                }
            }
            for (const int64 I : Area)
            {
                const int32 Slot = Layout.Offset(I);
                if (Slot != INDEX_NONE && Materials[Slot]) Append(Preview.Cells,I,uint8(Materials[Slot]));
            }
#if WITH_DEV_AUTOMATION_TESTS
            if (ShellTest::Capture) ShellTest::Capture->Selection = Materials.GetAllocatedSize();
#endif
            return !Preview.Cells.IsEmpty();
        }

        static bool PartitionDamage(const TArray<FPiece>& Parts, const FPiece& Preview, FBlockPlan& Plan,
            int32 Power, TMap<int64,int32>& Scars, const UWorld* World)
        {
            // 炮击已选格，钻机则由 Partition 在建立归属表时一并填充材料。
            auto Materials = MoveTemp(Plan.ShellMaterials);
            return Partition(Parts,Preview,Plan,Materials,[&](TArray<TArray<uint8>>& Components)
            {
                return PlanSectionShell(Plan.Layout,{Materials.GetData(),size_t(Materials.Num())},Preview.Cells,
                    Power,Scars,Plan.Changes,Components,World);
            });
        }

#if WITH_DEV_AUTOMATION_TESTS
        bool ShellTest::PlanShot(const TArray<FPiece>& Parts, FIntVector Origin, double Radius, int32 Power,
            const TMap<int64,int32>& Previous, FResult& Out)
        {
            FPiece Preview;
            Preview.Kind = EPart::Block;
            Preview.FloorId = Parts[0].Id;
            Preview.Floor = Parts[0].Floor;
            FBlockPlan Plan;
            Plan.FloorId = Preview.FloorId;
            if (!SelectShell(Parts,Preview,Origin,Radius,Plan.Layout,Plan.ShellMaterials)) return false;
            auto Scars = Previous;
            if (!PartitionDamage(Parts,Preview,Plan,Power,Scars,nullptr)) return false;
            Out = {MoveTemp(Preview.Cells), MoveTemp(Scars), MoveTemp(Plan.Changes),
                MoveTemp(Plan.Edit), MoveTemp(Plan.LocalToWorld)};
            return true;
        }
#endif
    }
}

bool AGHPlanetCharacter::InspectBlock(const FGHBuildRequest& Request, int32& HP, int32& Maximum)
{
    HP = Maximum = 0;
    if (HasAuthority() || !IsLocallyControlled() || Request.Action != EGHBuildAction::Block ||
        Request.StartCell == INDEX_NONE) return false;

    // 只改伤痕时几何版本不变。本机收到新回执后丢弃所有更早的查询，其他人造成的伤害靠定期刷新。
    auto& Seen = Inspection;
    if (Seen.Revision != Request.Revision || Seen.Target != Request.TargetId ||
        Seen.Cell != Request.StartCell || Seen.Operation != LastBuildReply.Operation)
    {
        Seen.Revision = Request.Revision;
        Seen.Target = Request.TargetId;
        Seen.Cell = Request.StartCell;
        Seen.Operation = LastBuildReply.Operation;
        Seen.Accepted = Seen.Sent;
        Seen.Maximum = 0;
    }
    const double Now = FPlatformTime::Seconds();
    const double Interval = GH::Debug::Read(GetWorld(), EGHParam::BlockInspectInterval);
    if (Now >= NextBlockInspect)
    {
        NextBlockInspect = Now + Interval;
        ServerInspectBlock(++Seen.Sent, Request.Eye, Request.Aim);
    }
    if (!Seen.Maximum || Now - Seen.Updated > FMath::Max(1., 3. * Interval)) return false;
    HP = Seen.HP;
    Maximum = Seen.Maximum;
    return true;
}

void AGHPlanetCharacter::ServerInspectBlock_Implementation(uint32 Serial, FVector Eye, FVector Aim)
{
    using namespace GH::Building;
    const double Now = FPlatformTime::Seconds();
    if (Now < NextBlockInspect) return;
    // 允许网络抖动，但不允许逐帧消耗服务端射线预算。复用单格命中规则，不触发开火或扣料。
    NextBlockInspect = Now + .5 * GH::Debug::Read(GetWorld(), EGHParam::BlockInspectInterval);
    FPiece Preview;
    FGHBuildRequest Actual;
    FBlockPlan Plan;
    if (PlanBlocks(Eye, Aim, Aim, Block::ETool::Shoot, Block::Wood, Preview, Actual, Plan) != EPlacement::Ready)
        return;
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    const auto* Scars = State->BlockDamage.Find(Plan.FloorId);
    const auto* Stored = Scars ? Scars->Find(Actual.StartCell) : nullptr;
    const int32 Maximum = Block::MaxHP(Plan.HitMaterial, GetWorld());
    ClientBlockHealth(Serial, Actual.Revision, Actual.TargetId, Actual.StartCell, Stored ? *Stored : Maximum, Maximum);
}

void AGHPlanetCharacter::ClientBlockHealth_Implementation(uint32 Serial, int32 Revision, int32 Target,
    int64 Cell, int32 HP, int32 Maximum)
{
    auto& Seen = Inspection;
    if (Serial <= Seen.Accepted || Seen.Revision != Revision || Seen.Target != Target || Seen.Cell != Cell) return;
    Seen.Accepted = Serial;
    Seen.HP = HP;
    Seen.Maximum = Maximum;
    Seen.Updated = FPlatformTime::Seconds();
}

GH::Building::EPlacement AGHPlanetCharacter::PreviewBlock(FVector Eye, FVector Aim, FVector EndAim,
    GH::Building::Block::ETool Tool, uint8 Material, GH::Building::FPiece& Preview, FGHBuildRequest& Request) const
{
    GH::Building::FBlockPlan Plan;
    return PlanBlocks(Eye,Aim,EndAim,Tool,Material,Preview,Request,Plan);
}

GH::Building::EPlacement AGHPlanetCharacter::PlanBlocks(FVector Eye, FVector Aim, FVector EndAim,
    GH::Building::Block::ETool Tool, uint8 Material, GH::Building::FPiece& Preview,
    FGHBuildRequest& Request, GH::Building::FBlockPlan& Out) const
{
    using namespace GH::Building;
    using namespace GH::Building::Block;
    Preview = {};
    Request = {};
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!State || !State->IsBuildingReady() || !GetController()) return EPlacement::Stale;
    if (Tool > ETool::Shell || !IsSolidMaterial(Material) ||
        Aim.ContainsNaN() || EndAim.ContainsNaN() || !Aim.IsNormalized() || !EndAim.IsNormalized())
        return EPlacement::Invalid;
    const bool bAdd = Tool == ETool::Place || Tool == ETool::Line || Tool == ETool::Fill;
    const auto Resolve = [&](FVector Direction, FIntVector& Cell, bool bFirst)
    {
        FHitResult Hit;
        const auto Ray = PlacementFromTrace(TraceSite(Eye, Direction, Hit));
        if (Ray != EPlacement::Ready) return Ray;
        const auto* Box = Cast<UGHBuildingBox>(Hit.GetComponent());
        if (Hit.bStartPenetrating || !Box ||
            !State->HomePieces.IsValidIndex(Box->PieceIndex)) return EPlacement::Miss;
        const auto& P = State->HomePieces[Box->PieceIndex];
        if (!P.Fixed() || !P.Owns(Box) || (!bFirst && P.FloorId != Out.FloorId)) return EPlacement::Stale;
        const FVector Point = P.Floor.InverseTransformPosition(Hit.ImpactPoint);
        const FVector Normal = P.Floor.InverseTransformVectorNoScale(Hit.ImpactNormal);
        if ((P.Kind == EPart::Foundation || IsDeck(P.Kind)) && bAdd && Normal.Z > .99)
        {
            const int32 Y = IsDeck(P.Kind) ? (P.Level + 1) * Side : 0;
            Cell = FIntVector(FMath::FloorToInt(Point.Y / Size),Y,FMath::FloorToInt(-Point.X / Size));
            if (FMath::Abs(Point.Z - Y*Size) > .1 || !TouchBase(P,Cell)) return EPlacement::NeedFloor;
        }
        else if (P.Kind == EPart::Block)
        {
            if (!PickCell(P.Cells, Point, Normal, P.Floor.InverseTransformPosition(Box->GetComponentLocation()),
                Box->GetUnscaledBoxExtent(),Cell)) return EPlacement::Miss;
            if (bAdd)
                Cell += FIntVector(FMath::RoundToInt(Normal.Y), FMath::RoundToInt(Normal.Z), FMath::RoundToInt(-Normal.X));
            else if (bFirst) Out.HitMaterial = Find(P.Cells,Index(Cell));
        }
        else return bAdd ? EPlacement::NeedFloor : EPlacement::Miss;
        if (!Contains(Cell)) return EPlacement::TooFar;
        if (bFirst)
        {
            Out.FloorId = P.FloorId;
            Preview.FloorId = P.FloorId;
            Preview.Kind = EPart::Block;
            Preview.Floor = P.Floor;
            Request.Hit = Hit.ImpactPoint;
            Request.TargetId = P.Id;
        }
        return EPlacement::Ready;
    };

    FStroke Stroke{Tool,Material};
    const auto First = Resolve(Aim,Stroke.From,true);
    if (First != EPlacement::Ready) return First;
    Stroke.To = Stroke.From;
    if (Tool == ETool::Line || Tool == ETool::Fill || Tool == ETool::Erase)
    {
        if (Aim != EndAim)
        {
            const auto End = Resolve(EndAim,Stroke.To,false);
            if (End != EPlacement::Ready) return End;
        }
    }
    else if (Aim != EndAim) return EPlacement::Invalid;

    Request.Action = EGHBuildAction::Block;
    Request.Kind = uint8(EPart::Block);
    Request.BlockTool = uint8(Tool);
    Request.BlockMaterial = Material;
    Request.StartCell = Index(Stroke.From);
    Request.EndCell = Index(Stroke.To);
    Request.Eye = Eye;
    Request.Aim = Aim;
    Request.EndAim = EndAim;
    CapturePlacementVersions(Request, *State, *GetWorld());
    if (Tool == ETool::Shell)
    {
        const double Radius = GH::Debug::Read(GetWorld(),EGHParam::ShellRadiusCm);
        TArray<uint8> PreviewMaterials;
        const bool bSelected = HasAuthority() ?
            SelectShell(State->HomePieces,Preview,Stroke.From,Radius,Out.Layout,Out.ShellMaterials) :
            SelectShell(State->HomePieces,Preview,Stroke.From,Radius,Out.Layout,PreviewMaterials);
        return bSelected ? EPlacement::Ready : EPlacement::Invalid;
    }
    const auto* Bag = Tool == ETool::Shoot || Tool == ETool::Erase ? nullptr :
        GetController()->FindComponentByClass<UGHInventoryComponent>();
    if (Tool != ETool::Shoot && Tool != ETool::Erase)
    {
        if (!Bag) return EPlacement::Stale;
        Request.InventoryRevision = Bag->GetSnapshot().Revision;
    }
    if (Tool == ETool::Shoot || Tool == ETool::Repair)
    {
        Append(Preview.Cells,Request.StartCell,Out.HitMaterial);
        if (Tool == ETool::Shoot) return EPlacement::Ready;
        Out.Changes.Add({Request.StartCell,Out.HitMaterial,Out.HitMaterial});
    }
    else
    {
        if (!Partition(State->HomePieces, Preview, Stroke, Out)) return EPlacement::Invalid;
        FCollisionObjectQueryParams Objects(ECC_Pawn);
        Objects.AddObjectTypesToQuery(ECC_PhysicsBody);
        Objects.AddObjectTypesToQuery(ECC_WorldDynamic);
        Objects.AddObjectTypesToQuery(ECC_WorldStatic);
        FCollisionQueryParams Sight(SCENE_QUERY_STAT(BlockEdit), true, this);
        for (const auto& Change : Out.Changes)
            Append(Preview.Cells,Change.Index,Change.After ? Change.After : Change.Before);
        if (bAdd)
            for (const auto& Part : Out.Edit.Pending)
                if (Part.Fixed() && !Geometry::StairClearance(Preview,Part)) return EPlacement::Clearance;
        for (const auto& Change : Out.Changes)
        {
            const FVector Point = Preview.Floor.TransformPosition(Center(Coord(Change.Index)));
            if (FVector::DistSquared(GetActorLocation(),Point) > FMath::Square(GH::Debug::Read(GetWorld(),EGHParam::Reach))) return EPlacement::TooFar;
            if (!Change.Before && GetWorld()->OverlapAnyTestByObjectType(Point,Preview.Floor.GetRotation(),
                Objects,FCollisionShape::MakeBox(FVector(Size*.5-Tuning(*GetWorld()).ContactSkinCm)))) return EPlacement::Occupied;
            for (FVector Origin : {Eye, GetActorLocation() + GetActorUpVector()*50})
            {
                FHitResult Hit;
                if (!GetWorld()->LineTraceSingleByChannel(Hit,Origin,Point,ECC_Visibility,Sight)) continue;
                const auto* Box = Cast<UGHBuildingBox>(Hit.GetComponent());
                if (!Box || !State->HomePieces.IsValidIndex(Box->PieceIndex)) return EPlacement::Blocked;
                const auto& Obstacle = State->HomePieces[Box->PieceIndex];
                if (Obstacle.Kind != EPart::Block || Obstacle.FloorId != Out.FloorId ||
                    !Change.Before || !Obstacle.Owns(Box)) return EPlacement::Blocked;
            }
        }
        if (Tool != ETool::Erase &&
            !Failures(Out.Edit.Pending,Preview.Floor,nullptr,LoadRules(*GetWorld())).IsEmpty())
            return EPlacement::Overload;
    }
    if (!PlanCost(Tool,Out.Changes,Out.Cost)) return EPlacement::Invalid;
    if (Bag)
    {
        const auto& Snapshot = Bag->GetSnapshot();
        for (int32 I = 0; I < GH::Inventory::ResourceCount; ++I)
            if (Snapshot.Quantity(I) < -Out.Cost[I]) return EPlacement::Shortage;
    }
    return EPlacement::Ready;
}

bool AGHPlanetCharacter::DrillBlocks(const GH::Building::FPiece& Piece, FVector Point, double Radius)
{
    using namespace GH::Building;
    using namespace GH::Building::Block;
    const FVector Local = Piece.Pose().InverseTransformPosition(Point);
    FPiece Preview;
    Preview.Floor = Piece.Floor;
    Preview.FloorId = Piece.FloorId;
    for (int32 I = 0; I < Piece.Cells.Num(); I += Stride)
    {
        const int64 Key = KeyAt(Piece.Cells,I);
        const FBox Cell = FBox::BuildAABB(Center(Coord(Key)),FVector(Size * .5));
        if (Cell.ComputeSquaredDistanceToPoint(Local) <= Radius * Radius)
            Append(Preview.Cells,Key,MatAt(Piece.Cells,I));
    }
    FBlockPlan Plan;
    Plan.FloorId = Piece.FloorId;
    return !Preview.Cells.IsEmpty() && DamageBlocks(Preview,WallBlastPower,Plan) == EPlacement::Ready;
}

GH::Building::EPlacement AGHPlanetCharacter::DamageBlocks(const GH::Building::FPiece& Preview,
    int32 Power, GH::Building::FBlockPlan& Plan)
{
    using namespace GH::Building;
    using namespace GH::Building::Block;
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    const int32 FloorId = Plan.FloorId;
    TMap<int64,int32> Scars;
    if (const auto* Old = State->BlockDamage.Find(FloorId)) Scars = *Old;
    if (!PartitionDamage(State->HomePieces,Preview,Plan,Power,Scars,GetWorld())) return EPlacement::Invalid;

    // 先准备所有残件，再移交伤痕。ResolveSupports 随静态格清理已脱落片段的伤痕。
    const auto CommitScars = [&]()
    {
        if (Scars.IsEmpty()) State->BlockDamage.Remove(FloorId);
        else State->BlockDamage.FindOrAdd(FloorId) = MoveTemp(Scars);
        return true;
    };
    if (Plan.Changes.IsEmpty()) CommitScars();
    else if (!State->ResolveSupports(Plan.Edit.Pending,MoveTemp(Plan.Edit.Changed),{},nullptr,
        CommitScars,Plan.LocalToWorld)) return EPlacement::Stale;
    return EPlacement::Ready;
}

GH::Building::EPlacement AGHPlanetCharacter::DecideBlock(const FGHBuildRequest& Request, int32& PieceId)
{
    using namespace GH::Building;
    using namespace GH::Building::Block;
    const auto Tool = ETool(Request.BlockTool);
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    const double Now = GetWorld()->GetTimeSeconds();
    if (!HasAuthority() || !State || Request.GroupId || Request.Slot || Request.Turns ||
        Request.Kind != uint8(EPart::Block)) return EPlacement::Invalid;
    if (IsShot(Tool) && HeldItem() != EGHHeldItem::BlockGun) return EPlacement::Invalid;
    if (IsShot(Tool) && Now < NextBlockShot) return EPlacement::Cooldown;

    FPiece Preview;
    FGHBuildRequest Actual;
    FBlockPlan Plan;
    const auto Result = PlanBlocks(Request.Eye,Request.Aim,Request.EndAim,Tool,Request.BlockMaterial,Preview,Actual,Plan);
    if (Result != EPlacement::Ready) return Result;
    if (Actual.TargetId != Request.TargetId || !Actual.Hit.Equals(Request.Hit,1.) ||
        Actual.StartCell != Request.StartCell || Actual.EndCell != Request.EndCell ||
        Actual.InventoryRevision != Request.InventoryRevision) return EPlacement::Stale;

    const int64 Cell = Actual.StartCell;
    const int32 FloorId = Plan.FloorId;
    if (Tool == ETool::Shell)
    {
        const int32 Power = int32(GH::Debug::Read(GetWorld(),EGHParam::ShellDamage));
        const auto DamageResult = DamageBlocks(Preview,Power,Plan);
        if (DamageResult != EPlacement::Ready) return DamageResult;

        NextBlockShot = Now + GH::Debug::Read(GetWorld(),EGHParam::ShellInterval);
        PieceId = Actual.TargetId;
        const auto* Remaining = State->BlockDamage.Find(FloorId);
        UE_LOG(LogTemp, Display, TEXT("GalaxyHaven shell floor=%d cell=%lld radius=%.2f damage=%d hits=%d removed=%d scars=%d rev=%d"),
            FloorId,Cell,GH::Debug::Read(GetWorld(),EGHParam::ShellRadiusCm),Power,Preview.Cells.Num()/Stride,
            Plan.Changes.Num(),Remaining ? Remaining->Num() : 0,State->GetBuildRevision());
        return EPlacement::Ready;
    }
    const auto Charge = [&]()
    {
        if (Tool == ETool::Shoot || Tool == ETool::Erase) return true;
        auto* Bag = GetController()->FindComponentByClass<UGHInventoryComponent>();
        FText Error;
        return Bag && Bag->ApplyMaterials(Plan.Cost,Actual.InventoryRevision,Error);
    };
    if (Tool == ETool::Shoot || Tool == ETool::Repair)
    {
        auto* Entries = State->BlockDamage.Find(FloorId);
        const int32* Stored = Entries ? Entries->Find(Cell) : nullptr;
        if (Tool == ETool::Repair)
        {
            if (!Stored) return EPlacement::Undamaged;
            if (!Charge()) return EPlacement::Stale;
            Entries->Remove(Cell);
            if (Entries->IsEmpty()) State->BlockDamage.Remove(FloorId);
            PieceId = Actual.TargetId;
            return EPlacement::Ready;
        }
        const int32 Before = Stored ? *Stored : MaxHP(Plan.HitMaterial, GetWorld());
        const int32 HP = RemainingHP(Plan.HitMaterial, Before,
            int32(GH::Debug::Read(GetWorld(),EGHParam::ShotDamage)), GetWorld());
        if (HP < 0) return EPlacement::Invalid;
        if (HP)
        {
            if (HP < Before) State->BlockDamage.FindOrAdd(FloorId).Add(Cell,HP);
            NextBlockShot = Now + GH::Debug::Read(GetWorld(),EGHParam::ShotInterval);
            PieceId = Actual.TargetId;
            return EPlacement::Ready;
        }
        const auto P = Coord(Cell);
        if (!Partition(State->HomePieces,Preview,{ETool::Erase,0,P,P},Plan)) return EPlacement::Stale;
    }
    if (!State->ResolveSupports(Plan.Edit.Pending, MoveTemp(Plan.Edit.Changed), {}, nullptr, Charge, Plan.LocalToWorld))
        return EPlacement::Stale;
    if (Tool == ETool::Shoot) NextBlockShot = Now + GH::Debug::Read(GetWorld(),EGHParam::ShotInterval);
    if (auto* Entries = State->BlockDamage.Find(FloorId))
    {
        for (const auto& Change : Plan.Changes) Entries->Remove(Change.Index);
        if (Entries->IsEmpty()) State->BlockDamage.Remove(FloorId);
    }
    PieceId = Actual.TargetId;
    return EPlacement::Ready;
}
