#include "Planet/GHPlanetCharacter.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "BuildingNetworkChecks.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"

namespace GH::Building::HomeReopenTest
{
    // 整墙的包围盒不能用来验证编辑过的底行。独立计算五个格子的合并盒和局部偏移。
    bool Matches(const AGHBuildingDebris& Group, const FPiece& Floor, const FPiece& Panel)
    {
        const auto* Body = Cast<UDynamicMeshComponent>(Group.GetRootComponent());
        const auto& Members = Group.GetMembers();
        if (!Body || !Body->IsRegistered() || !Body->IsCollisionEnabled() || !Body->IsSimulatingPhysics() ||
            Group.HasAuthority() || Group.GetGroupId() != Floor.Id || Members.Num() != 2 ||
            Members[0].Id != Floor.Id || Members[1].Id != Panel.Id ||
            Body->GetSimpleCollisionShapes().BoxElems.Num() != 2) return false;
        TInlineComponentArray<UDynamicMeshComponent*> Models;
        Group.GetComponents(Models);
        int32 Visible = 0;
        for (const auto* Model : Models)
            if (Model->ComponentHasTag(TEXT("HomeDebrisVisual"))) ++Visible;
        if (Visible != 2) return false;
        for (int32 I = 0; I < Members.Num(); ++I)
        {
            const auto& M = Members[I];
            const auto& Part = I == 0 ? Floor : Panel;
            if (M.Kind != uint8(Part.Kind) || M.Slot != Part.Slot || M.WallId != Part.WallId ||
                M.Rotation != Part.Rotation || M.Level != Part.Level || M.HostId != Part.HostId || M.Offset != Part.Offset ||
                M.Cells != Part.Cells || !FMath::IsNearlyEqual(M.FoundationDepth, Part.FoundationDepth, .01) ||
                !(M.Relative * Floor.Pose()).Equals(Part.Pose(), .01)) return false;
            const auto& Box = Body->GetSimpleCollisionShapes().BoxElems[I];
            const FVector Center = I == 0 ? FVector::ZeroVector : Wall::CellCenter(Wall::Columns / 2);
            const FVector Size = I == 0 ? Floor.Extent() * 2 : FVector(Wall::Thickness, 5 * Wall::CellWidth, Wall::CellHeight);
            if (!Box.Center.Equals(M.Relative.TransformPosition(Center), .01) ||
                !Box.Rotation.Quaternion().Equals(M.Relative.GetRotation(), .001) ||
                !FVector(Box.X, Box.Y, Box.Z).Equals(Size, .01) ||
                !Models.ContainsByPredicate([&](const UDynamicMeshComponent* Model)
                {
                    return Model->ComponentHasTag(TEXT("HomeDebrisVisual")) && Model->IsRegistered() &&
                        !Model->IsCollisionEnabled() && Model->GetAttachParent() == Body &&
                        Model->GetRelativeTransform().Equals(M.Relative, .01);
                })) return false;
        }
        return true;
    }
}

// 服务端完成带残件的重开后再启动两端。两端都只读取复制结果，不用新施工触发补发。
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHHomeReopenNetworkTest, "GalaxyHaven.Network.HomeReopen",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHHomeReopenNetworkTest::RunTest(const FString&)
{
    using namespace GH::Building;
    struct FRun
    {
        double Start = FPlatformTime::Seconds(), Done = 0;
        int32 Landed = 0, Groups = 0;
    };
    const auto Run = MakeShared<FRun>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Run]
    {
        const double Now = FPlatformTime::Seconds();
        auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
        auto* State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        const int32 Rev = State ? State->GetBuildRevision() : INDEX_NONE;
        const int32 Terrain = State ? State->GetTerrainRevision() : INDEX_NONE;
        const auto Fail = [&](const TCHAR* Reason)
        {
            AddError(FString::Printf(TEXT("重开家园后%s，建筑=%d 地形=%d 落地=%d 残件组=%d"),
                Reason, Rev, Terrain, Run->Landed, Run->Groups));
            return true;
        };
        // 专服 HomeScene 先填土再挖掘，每次成功都发布一个地形版本。
        constexpr int32 EditedTerrain = 2;
        if (Rev > 11 || Terrain > EditedTerrain) return Fail(TEXT("出现额外编辑"));
        if (Run->Done) return Now - Run->Done > 3;
        if (Now - Run->Start > 100) return Fail(TEXT("等待双端降落或恢复残件超时"));
        auto* Scene = State ? State->GetHomeScene() : nullptr;
        if (!Scene || !Scene->IsReady() || World->GetNetMode() != NM_Client || !State->IsBuildingReady() ||
            Rev != 11 || Terrain != EditedTerrain || !State->GetHomeTerrain()) return false;
        auto* PC = World->GetFirstPlayerController();
        auto* Local = PC ? Cast<AGHPlanetCharacter>(PC->GetPawn()) : nullptr;
        if (!Local || !Local->GetPlayerState()) return false;
        AGHPlanetCharacter* Other = nullptr;
        for (auto* Pawn : TActorRange<AGHPlanetCharacter>(World))
        {
            if (Pawn->GetLocalRole() != ROLE_SimulatedProxy || !Pawn->GetPlayerState()) continue;
            if (Other) return Fail(TEXT("存在多余的远端角色"));
            Other = Pawn;
        }
        Run->Landed = int32(Local->GetCharacterMovement()->IsMovingOnGround()) +
            int32(Other && Other->GetCharacterMovement()->IsMovingOnGround());
        if (!Other || Run->Landed != 2) return false;
        const int32 Player = Local->GetPlayerState()->GetPlayerId();
        const int32 Peer = Other->GetPlayerState()->GetPlayerId();
        if (Player == Peer) return Fail(TEXT("玩家编号重复"));
        const auto& Parts = State->GetHomePieces();
        const int32 Samples = State->GetHomeTerrain()->GetChanges().Num();
        if (!Samples || Parts.Num() != 4 || !NetworkChecks::StaticScene(*State, 0))
            return Fail(TEXT("缺失地形或建筑记录，或存在静态重影"));
        const FPiece* Floor = nullptr;
        const FPiece* Panel = nullptr;
        for (const auto& Part : Parts)
        {
            if (Part.bRemoved) continue;
            if (Part.Kind == EPart::Foundation && !Floor) Floor = &Part;
            else if (Part.Kind == EPart::Wall && !Panel) Panel = &Part;
            else return Fail(TEXT("活动成员多于地基和墙体"));
        }
        if (!Floor || !Panel || Floor->FloorId != Floor->Id || Floor->GroupId != Floor->Id ||
            Panel->GroupId != Floor->Id || Panel->FloorId != Floor->Id || Panel->WallId != Panel->Id ||
            !Panel->Floor.Equals(Floor->Floor, .01) || Panel->Cells.Num() != Wall::Count)
            return Fail(TEXT("地基和墙体的编号或分组不符"));
        for (int32 I = 0; I < Wall::Count; ++I)
            if (Panel->Cells[I] != uint8(FMath::Abs(I - Wall::Columns / 2) <= 2))
                return Fail(TEXT("底行五格与原墙不符"));
        Run->Groups = 0;
        AGHBuildingDebris* Group = nullptr;
        for (auto* Actor : TActorRange<AGHBuildingDebris>(World))
        {
            if (!Actor->IsActiveGroup()) continue;
            ++Run->Groups;
            Group = Actor;
        }
        if (!Group || !Group->GetReplicatedMovement().bRepPhysics) return false;
        if (Run->Groups != 1 || Scene->FindDebris(Floor->Id) != Group ||
            !HomeReopenTest::Matches(*Group, *Floor, *Panel))
            return Fail(TEXT("残件组、成员、模型或组合碰撞不符"));
        UE_LOG(LogTemp, Display, TEXT("NetworkHomeReopen OK player=%d peer=%d rev=%d terrain=%d samples=%d surface=%08x records=%d group=%d floor=%d wall=%d cells=5 boxes=2 landed=2"),
            Player, Peer, Rev, Terrain, Samples, Scene->GetSurfaceCRC(), Parts.Num(), Group->GetGroupId(), Floor->Id, Panel->Id);
        Run->Done = Now;
        return false;
    }));
    return true;
}
#endif
