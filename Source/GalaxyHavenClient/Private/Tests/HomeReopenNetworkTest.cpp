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
#include "PlanetNetworkChecks.h"
#include "Tests/AutomationCommon.h"

namespace GH::Building::HomeReopenTest
{
    // 两根标准方块的实体盒都应随同一个残件刚体运动，模型和碰撞必须匹配原始相对姿态。
    bool Matches(const AGHBuildingDebris& Group, const FPiece& Base, const FPiece& Next)
    {
        const auto* Body = Cast<UDynamicMeshComponent>(Group.GetRootComponent());
        const auto& Members = Group.GetMembers();
        if (!Body || !Body->IsRegistered() || !Body->IsCollisionEnabled() || !Body->IsSimulatingPhysics() ||
            Group.HasAuthority() || Group.GetGroupId() != Base.Id || Members.Num() != 2 ||
            Members[0].Id != Base.Id || Members[1].Id != Next.Id ||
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
            const auto& Part = I == 0 ? Base : Next;
            if (M.Kind != EPart::Module || M.Spec != Part.Spec || M.Drill != Part.Drill ||
                !M.Relative.Equals(Part.Pose().GetRelativeTransform(Base.Pose()), .001) ||
                !(M.Relative * Base.Pose()).Equals(Part.Pose(), .01)) return false;
            const auto& Box = Body->GetSimpleCollisionShapes().BoxElems[I];
            if (!Box.Center.Equals(M.Relative.GetLocation(), .01) ||
                !Box.Rotation.Quaternion().Equals(M.Relative.GetRotation(), .001) ||
                !FVector(Box.X, Box.Y, Box.Z).Equals(FVector(20.), .01) ||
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
        const int32 Rev = State ? State->Structures().Revision() : INDEX_NONE;
        const int32 Terrain = State ? State->Home().Revision() : INDEX_NONE;
        const auto Fail = [&](const TCHAR* Reason)
        {
            AddError(FString::Printf(TEXT("重开家园后%s，建筑=%d 地形=%d 落地=%d 残件组=%d"),
                Reason, Rev, Terrain, Run->Landed, Run->Groups));
            return true;
        };
        constexpr int32 EditedTerrain = 3 + 1 + 6 + 1 + 1; // 台地施工、挖树根、填岩柱、断柱和在途开挖。
        if (Rev > 3 || Terrain > EditedTerrain) return Fail(TEXT("出现额外编辑"));
        if (Run->Done) return Now - Run->Done > 3;
        if (Now - Run->Start > 100) return Fail(TEXT("等待双端降落或恢复残件超时"));
        auto* Scene = State ? State->Home().Scene() : nullptr;
        if (!Scene || !Scene->IsReady() || World->GetNetMode() != NM_Client || !State->Structures().IsReady() ||
            Rev != 3 || Terrain != EditedTerrain || !State->Home().Terrain()) return false;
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
        const auto& Parts = State->Structures().Pieces();
        const int32 Samples = State->Home().Terrain()->GetChanges().Num();
        if (!Samples || Parts.Num() != 2 || !NetworkChecks::StaticScene(*State, 0))
            return Fail(TEXT("缺失地形或建筑记录，或存在静态重影"));
        const auto& Base = Parts[0];
        const auto& Next = Parts[1];
        if (Base.Id != 1 || Next.Id != 2 ||
            Parts.ContainsByPredicate([](const FPiece& P){
                return P.Kind != EPart::Module || P.GroupId != 1 || P.bRemoved || P.Fixed() ||
                    P.Spec.Shape != EGHShape::Cube || P.Spec.Material != 1;
            }) || !FMath::IsNearlyEqual(FVector::Dist(Base.Pose().GetLocation(), Next.Pose().GetLocation()),20.,.01))
            return Fail(TEXT("方块身份、接面或残件分组不符"));
        Run->Groups = 0;
        AGHBuildingDebris* Group = nullptr;
        for (auto* Actor : TActorRange<AGHBuildingDebris>(World))
        {
            if (!Actor->IsActiveGroup()) continue;
            ++Run->Groups;
            Group = Actor;
        }
        if (!Group || !Group->GetReplicatedMovement().bRepPhysics) return false;
        if (Run->Groups != 1 || Scene->FindDebris(Base.Id) != Group ||
            !HomeReopenTest::Matches(*Group, Base, Next))
            return Fail(TEXT("残件组、成员、模型或组合碰撞不符"));
        const auto Field = State->Home().Terrain();
        if (Field->Density(FIntVector(2,-80,0)) <= 0.) return Fail(TEXT("缺少追平期间的隧道"));
        if (Field->Trees().IsEmpty() || !Field->TreeRemoved(Field->Trees()[0].Id)) return Fail(TEXT("断根树木重新出现"));
        const FVector Root = Field->Trees()[0].RootM;
        const FVector Probe = GH::Planet::HomeCenter + Root * 100. + Root.GetSafeNormal() * 50.;
        if (World->OverlapAnyTestByObjectType(Probe, FQuat::Identity, FCollisionObjectQueryParams(ECC_WorldDynamic),
            FCollisionShape::MakeSphere(2.))) return Fail(TEXT("仍有断根树干的碰撞"));
        const int32 Rocks = GH::Planet::CountReadyRocks(*World);
        if (Rocks <= 0) return Fail(TEXT("落石缺少复制形状或碰撞"));
        UE_LOG(LogTemp, Display, TEXT("NetworkHomeReopen OK player=%d peer=%d rev=%d terrain=%d samples=%d surface=%08x rocks=%d records=%d group=%d base=%d next=%d cubes=2 boxes=2 landed=2"),
            Player, Peer, Rev, Terrain, Samples, Scene->GetSurfaceCRC(), Rocks, Parts.Num(), Group->GetGroupId(), Base.Id, Next.Id);
        Run->Done = Now;
        return false;
    }));
    return true;
}
#endif
