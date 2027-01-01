#include "Building/GHBuildingState.h"
#include "Engine/World.h"
#include "Algo/Unique.h"
#include "Building/GHBuildBaseline.h"
#include "Building/GHBuildingGrid.h"
#include "Building/GHBuildingDebris.h"
#include "Debug/GHDebug.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHHomeTerrain.h"
#include "TimerManager.h"

AGHHomeScene* UGHBuildingState::ActiveScene() const
{
    return CastChecked<AGHGalaxyGameState>(GetOwner())->Planet().Scene();
}

double UGHBuildingState::BlastRadius() const
{
    return GH::Debug::Read(GetWorld(), EGHParam::BlastRadius);
}

void UGHBuildingState::CloseScene(const AGHHomeScene& Scene)
{
    // 停掉旧场景回调。保留地基待办，重开后再以新碰撞复核。旧玩家的点燃授权随离场结束。
    GetWorld()->GetTimerManager().ClearTimer(FootingRetryTimer);
    GetWorld()->GetTimerManager().ClearTimer(BurnTimer);
    Burns.Reset();
    for (auto& Part : HomePieces)
    {
        Part.Body.Reset();
        if (Part.bRemoved || !Part.GroupId || Part.Id != Part.GroupId) continue;
        Part.Motion = ReadMotion(&Scene, Part);
    }
}

TSharedPtr<GH::Building::FMotion> UGHBuildingState::ReadMotion(const AGHHomeScene* Scene, const GH::Building::FPiece& Part)
{
    auto* Group = Scene ? Scene->FindDebris(Part.GroupId) : nullptr;
    if (!Group || !Group->IsActiveGroup()) return Part.Motion;
    auto* Body = CastChecked<UPrimitiveComponent>(Group->GetRootComponent());
    auto Data = MakeShared<GH::Building::FMotion>();
    Data->Pose = Group->GetActorTransform();
    const auto Velocity = Group->Motion.Read(*Body);
    Data->Velocity = Velocity.Linear;
    Data->Spin = Velocity.Angular;
    Data->bSleeping = !Group->IsWaitingForTerrain() && !Body->IsAnyRigidBodyAwake();
    Data->bFromFire = Group->FromFire();
    return Data;
}

const GH::Building::FBuildingGrid* UGHBuildingState::Grid() const
{
    return BuildingGrid && BuildingGrid->Num() == HomePieces.Num() ? BuildingGrid.Get() : nullptr;
}

const GH::Building::FPiece* UGHBuildingState::Resolve(const UGHBuildingBox* Box, bool bFixed) const
{
    if (!Box || !HomePieces.IsValidIndex(Box->PieceIndex)) return nullptr;
    const auto& Part = HomePieces[Box->PieceIndex];
    if (!Part.Owns(Box) || (bFixed ? !Part.Fixed() : !Part.Active())) return nullptr;
    return &Part;
}

void UGHBuildingState::UpdateBuildingGrid(TConstArrayView<int32> Changed)
{
    if (!BuildingGrid) BuildingGrid = MakeShared<GH::Building::FBuildingGrid>();
    if (Changed.IsEmpty()) BuildingGrid->Reset(HomePieces);
    else BuildingGrid->Update(HomePieces, Changed);
}

TConstArrayView<int32> UGHBuildingState::DebrisMembers(int32 GroupId) const
{
    if (const auto* Members = DebrisIndices.Find(GroupId)) return *Members;
    return {};
}

bool UGHBuildingState::SyncActiveBuildings(AGHHomeScene& Scene, TConstArrayView<FIntVector> ChangedKeys)
{
    if (HomePieces.IsEmpty()) return true;
    // 只查进出安装集的块。一个编号只对应一个槽位，最终需求按新集合的全部覆盖块判定。
    const auto& Frame = Scene.State->Planet().Frame();
    TSet<int32> Candidates;
    for (const auto Key : ChangedKeys)
    {
        const FBox Region = Frame.ToWorld(GH::Planet::FHomeTerrain::ChunkBoundsM(Key));
        GH::Building::FBuildingGrid::Visit(Grid(), HomePieces, Region, [&](const auto& Part)
        {
            if (Part.WorldBounds().Intersect(Region)) Candidates.Add(int32(&Part - HomePieces.GetData()));
        });
    }
    TArray<int32> Changed;
    for (const int32 I : Candidates)
    {
        const auto& Part = HomePieces[I];
        if (Part.Active() != Scene.WantsCollision(Part.WorldBounds())) Changed.Add(I);
    }
    if (Changed.IsEmpty()) return true;
    Changed.Sort();
    // 只更新现场及表现，不写修订、库存或接头，不触发结构变化事件。
    return SyncBuildings(Scene, Changed);
}

bool UGHBuildingState::SyncBuildings(AGHHomeScene& Scene, TConstArrayView<int32> Changed)
{
    const bool bAll = Changed.IsEmpty();
    if (bAll) DebrisIndices.Reset();
    TSet<int32> Groups;
    const int32 Count = bAll ? HomePieces.Num() : Changed.Num();
    for (int32 Slot = 0; Slot < Count; ++Slot)
    {
        const int32 I = bAll ? Slot : Changed[Slot];
        auto& Part = HomePieces[I];
        if (Part.Fixed() && Part.Kind == GH::Building::EPart::Module && Scene.WantsCollision(Part.WorldBounds()))
        {
            if (!Part.Body.IsValid()) Part.Body = Scene.MakeStockBody(Part);
            auto* Body = Part.Body.Get();
            if (!Body)
            {
                UE_LOG(LogTemp, Error, TEXT("GalaxyHaven missing building collision id=%d rev=%d"), Part.Id, BuildRevision);
                return false;
            }
            if (Body->PieceIndex != I) Scene.ActivateBuilding(*Body, I);
        }
        else if (auto* Body = Part.Body.Get())
        {
            Scene.RemoveBuilding(*Body);
            Part.Body.Reset();
        }
        // 重新分组会同时提交旧组首件和新片段。原组号即使不再使用，也要清理索引和刚体。
        if (!bAll && DebrisIndices.Contains(Part.Id)) Groups.Add(Part.Id);
        if (Part.GroupId && !Part.bRemoved)
        {
            DebrisIndices.FindOrAdd(Part.GroupId).Add(I);
            if (!bAll) Groups.Add(Part.GroupId);
        }
    }
    if (Scene.OnBuildingsChanged.IsBound())
    {
#if WITH_DEV_AUTOMATION_TESTS
        GH::Building::Baseline::FStage NotifyTime(&GH::Building::Baseline::FSample::NotifyBody);
#endif
        Scene.OnBuildingsChanged.Execute(HomePieces, Changed);
    }
    for (int32 Id : Groups)
    {
        auto& Members = DebrisIndices.FindChecked(Id);
        Members.RemoveAll([&](int32 I) { return HomePieces[I].GroupId != Id || HomePieces[I].bRemoved; });
        if (Members.IsEmpty()) DebrisIndices.Remove(Id);
        else
        {
            Members.Sort();
            Members.SetNum(Algo::Unique(Members), EAllowShrinking::No);
        }
    }
    Scene.SyncDebris(bAll ? nullptr : &Groups);
    Scene.RefreshFloors();
    return true;
}

bool UGHBuildingState::RestoreScene(AGHHomeScene& Scene)
{
    if (!SyncBuildings(Scene, {})) return false;
    if (!GetOwner()->HasAuthority()) return true;
    // 记录按 ID 递增追加，首项就是组根。沿用脱落时的成员相对变换，只恢复一次整组运动。
    TArray<AGHBuildingDebris*> Created;
    for (const auto& Pair : DebrisIndices)
    {
        const auto& Root = HomePieces[Pair.Value[0]];
        if (Root.Id != Pair.Key || !Root.Motion) break;
        auto* Group = GetWorld()->SpawnActor<AGHBuildingDebris>();
        if (!Group) break;
        Group->Prepare(Root, Pair.Value.Num(), Root.Motion->bFromFire);
        Group->SetActorTransform(Root.Motion->Pose, false, nullptr, ETeleportType::TeleportPhysics);
        Group->Reconcile(Scene);
        if (!Group->IsActiveGroup())
        {
            Group->Destroy();
            break;
        }
        auto* Body = CastChecked<UPrimitiveComponent>(Group->GetRootComponent());
        Body->SetPhysicsLinearVelocity(Root.Motion->Velocity);
        Body->SetPhysicsAngularVelocityInRadians(Root.Motion->Spin);
        if (Root.Motion->bSleeping) Body->PutAllRigidBodiesToSleep();
        Created.Add(Group);
    }
    if (Created.Num() != DebrisIndices.Num())
    {
        for (auto* Group : Created) Group->Destroy();
        return false;
    }
    for (const auto& Pair : DebrisIndices) HomePieces[Pair.Value[0]].Motion.Reset();
    // 先恢复原有残件，再按当前地表补做关闭前未提交的地锚复核。新脱落的组由结构提交创建。
    if (!FootingsReady()) RetryFootings();
    return true;
}
