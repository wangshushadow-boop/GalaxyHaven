#include "Modules/ModuleManager.h"
#include "Algo/Count.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Debug/GHDebugAuthority.h"
#include "Debug/GHDebug.h"
#include "Building/GHBlueprintComponent.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"
#include "Combat/GHTrainingBeast.h"
#include "Journey/GHJourneyService.h"

class FGHBuildAuthority
{
public:
    static GH::Building::EPlacement Decide(AGHPlanetCharacter& Player, const FGHBuildRequest& Request, int32& PieceId)
    {
        using namespace GH::Building;
        const auto* Controller = Cast<APlayerController>(Player.GetController());
        auto* State = Player.GetWorld()->GetGameState<AGHGalaxyGameState>();
        auto* Scene = State ? State->GetHomeScene() : nullptr;
        if (!Player.HasAuthority() || Player.GetNetMode() != NM_DedicatedServer ||
            !Controller || Controller->GetPawn() != &Player || !Scene || !Scene->IsReady() ||
            Request.Hit.ContainsNaN() || Request.ExpectedFloor.ContainsNaN() ||
            Request.Aim.ContainsNaN() || !Request.Aim.IsNormalized()) return EPlacement::Invalid;
        const bool bBatch = Request.Action == EGHBuildAction::Blueprint || Request.Action == EGHBuildAction::Rebuild;
        if (Request.Action > EGHBuildAction::Rebuild ||
            (Request.Action != EGHBuildAction::Reinforce && (Request.WallDefinitionId || (!bBatch && Request.WallCatalogVersion))) ||
            (!bBatch && (Request.BlueprintId.IsValid() || Request.bMirror || Request.SiteRevision)) ||
            (Request.Action != EGHBuildAction::StrikeJoint && (Request.LowerId || Request.JointIndex)) ||
            (Request.Opening && Request.Action != EGHBuildAction::Cut) ||
            (!bBatch && Request.Action != EGHBuildAction::Place && (Request.bFreeGround || Request.LiftSteps ||
             Request.Rotation || Request.PreferredSlot != INDEX_NONE || Request.GuideId ||
             Request.ExpectedRotation || Request.HostId || Request.Level || Request.Offset != FIntPoint::ZeroValue)))
            return EPlacement::Invalid;
        // 始终允许松绳，其他施工动作要与战斗及骑乘互斥。
        if (Request.Action != EGHBuildAction::Release && !Player.Actions().Allows(EGHMotion::Tool))
            return EPlacement::Blocked;
        // 收绳和解除只依赖本人当前的绞盘，避免其他玩家施工导致无法松绳。
        if (Request.Action == EGHBuildAction::Reel || Request.Action == EGHBuildAction::Release)
            return Player.DecideWinch(Request, PieceId);
        if ((Request.Action == EGHBuildAction::Place || Request.Action == EGHBuildAction::Blast ||
             Request.Action == EGHBuildAction::Block ||
             Request.Action >= EGHBuildAction::Cut) && Request.PlacementRevision != PlacementVersion(*Player.GetWorld()))
            return EPlacement::Stale;
        if (State->GetBuildRevision() == MAX_int32) return EPlacement::Invalid;
        if (Request.Revision != State->GetBuildRevision() || Request.TerrainRevision != State->GetTerrainRevision())
            return EPlacement::Stale;
        if (bBatch)
        {
            auto* Blueprints = Controller->FindComponentByClass<UGHBlueprintComponent>();
            return Blueprints ? Blueprints->Decide(Request, PieceId) : EPlacement::Invalid;
        }
        if (Request.Action == EGHBuildAction::Winch) return Player.DecideWinch(Request, PieceId);
        if (Request.Action == EGHBuildAction::Block) return Player.DecideBlock(Request, PieceId);

        if (Request.Action == EGHBuildAction::Reinforce || Request.Action == EGHBuildAction::DoorFrame)
            return Player.DecideReplacement(Request, PieceId);

        // 不信任客户端碰撞与支撑结果。按当前角色、地面和结构独立重做射线和试放。
        FPiece Plan;
        FGHBuildRequest Actual;
        if (Request.Action == EGHBuildAction::StrikeJoint)
        {
            if (Request.JointIndex >= 2 || Request.LowerId <= 0 || Request.GroupId || Request.Turns ||
                Request.Kind != uint8(EPart::Post) || !Request.EndAim.IsZero()) return EPlacement::Invalid;
            const auto Result = Player.PreviewJoint(Request.Eye, Request.Aim, Request.JointIndex, Plan, Actual);
            if (Result != EPlacement::Ready) return Result;
            if (Actual.TargetId != Request.TargetId || Actual.Slot != Request.Slot ||
                Actual.LowerId != Request.LowerId || !Actual.Hit.Equals(Request.Hit, 1.)) return EPlacement::Stale;

            // 只暂存命中地基的静态件。移交残件失败时不发布任何伤害或断边。
            TArray<FPiece> Pending;
            TArray<int32> LocalToWorld;
            int32 Upper = INDEX_NONE, Lower = INDEX_NONE;
            for (int32 I = 0; I < State->HomePieces.Num(); ++I)
            {
                const auto& Part = State->HomePieces[I];
                if (!Part.Fixed() || Part.FloorId != Plan.FloorId) continue;
                if (Part.Id == Actual.TargetId) Upper = Pending.Num();
                if (Part.Id == Actual.LowerId) Lower = Pending.Num();
                Pending.Add(Part);
                LocalToWorld.Add(I);
            }
            if (Upper == INDEX_NONE || Lower == INDEX_NONE) return EPlacement::Stale;
            const auto Damage = StrikePostJoint(Pending[Upper], Pending[Lower], Actual.JointIndex);
            if (Damage != EPlacement::Ready) return Damage;
            const int32 Index = LocalToWorld[Upper];
            if (!State->ResolveSupports(Pending, {Upper}, {}, nullptr, [] { return true; }, LocalToWorld))
                return EPlacement::Stale;
            const auto& Post = State->HomePieces[Index];
            PieceId = Post.Id;
            UE_LOG(LogTemp, Display, TEXT("GalaxyHaven joint upper=%d lower=%d index=%d damage=%d,%d group=%d rev=%d"),
                PieceId, Actual.LowerId, Actual.JointIndex, Post.JointDamageA, Post.JointDamageB,
                Post.GroupId, State->GetBuildRevision());
            return EPlacement::Ready;
        }
        if (Request.Action == EGHBuildAction::Blast)
        {
            if (Request.GroupId || Request.Turns || !Request.EndAim.IsZero()) return EPlacement::Invalid;
            const auto Result = Player.PreviewBlast(Request.Eye, Request.Aim, Plan, Actual);
            if (Result != EPlacement::Ready) return Result;
            if (Actual.TargetId != Request.TargetId || Actual.Slot != Request.Slot ||
                Actual.Kind != Request.Kind || !Actual.Hit.Equals(Request.Hit, 1.)) return EPlacement::Stale;
            FWallEdit Edit;
            const auto Status = PlanBlast(State->HomePieces, Actual.Hit, State->GetBlastRadius(), Edit);
            if (Status != EPlacement::Ready) return Status;
            const int32 Changes = Edit.Changed.Num();
            if (!State->ResolveSupports(Edit.Pending, MoveTemp(Edit.Changed), {}, &Actual.Hit)) return EPlacement::Stale;
            PieceId = Actual.TargetId;
            UE_LOG(LogTemp, Display, TEXT("GalaxyHaven blast target=%d center=%s radius=%.1f changes=%d rev=%d"),
                PieceId, *Actual.Hit.ToString(), State->GetBlastRadius(), Changes, State->GetBuildRevision());
            return EPlacement::Ready;
        }
        if (Request.Action >= EGHBuildAction::Cut)
        {
            if (Request.GroupId || Request.Turns || Request.Kind != uint8(EPart::Wall) ||
                Request.EndAim.ContainsNaN() || !Request.EndAim.IsNormalized()) return EPlacement::Invalid;
            FWallEdit Edit;
            const auto Result = Player.PreviewWall(Request.Eye, Request.Aim, Request.EndAim, Request.Action,
                Plan, Actual, &Edit, Wall::EOpening(Request.Opening));
            if (Result != EPlacement::Ready) return Result;
            if (Actual.TargetId != Request.TargetId || Actual.Slot != Request.Slot ||
                !Actual.Hit.Equals(Request.Hit, 1.)) return EPlacement::Stale;
            if (!State->ResolveSupports(Edit.Pending, MoveTemp(Edit.Changed))) return EPlacement::Stale;
            PieceId = Plan.OriginalId();
            UE_LOG(LogTemp, Display, TEXT("GalaxyHaven wall edited id=%d action=%d cells=%d rev=%d opening=%d"),
                PieceId, int32(Request.Action), int32(Algo::Count(Plan.Cells, uint8(1))), State->GetBuildRevision(), Request.Opening);
            return EPlacement::Ready;
        }
        if (Request.Action != EGHBuildAction::Place)
        {
            const auto Result = Player.PreviewDismantle(Request.Eye, Request.Aim, Plan, Actual);
            if (Result != EPlacement::Ready) return Result;
            // 运动中的残件允许命中点变化，但服务端射线必须仍命中预览时的同一组。
            if (Actual.Action != Request.Action || Actual.GroupId != Request.GroupId ||
                Actual.TargetId != Request.TargetId || Actual.Kind != Request.Kind ||
                Actual.Slot != Request.Slot || Request.Turns ||
                (!Actual.GroupId && !Actual.Hit.Equals(Request.Hit, 1.))) return EPlacement::Stale;
            if (!State->Dismantle(Plan))
            {
                const auto Reason = CheckDismantle(*Player.GetWorld(), Plan);
                return Reason == EPlacement::Ready ? EPlacement::Stale : Reason;
            }
            PieceId = Plan.Id;
            UE_LOG(LogTemp, Display, TEXT("GalaxyHaven dismantle id=%d group=%d rev=%d"),
                PieceId, Request.GroupId, State->GetBuildRevision());
            return EPlacement::Ready;
        }
        if (Request.GroupId || !Request.EndAim.IsZero() || Request.BlockTool || Request.BlockMaterial ||
            Request.StartCell != INDEX_NONE || Request.EndCell != INDEX_NONE) return EPlacement::Invalid;
        const auto Result = Player.PreviewBuild(Request.Eye, Request.Aim, static_cast<EPart>(Request.Kind),
            Request.Turns, Plan, Actual, Request.bFreeGround, Request.LiftSteps,
            Request.Rotation, Request.PreferredSlot, Request.GuideId);
        if (Result != EPlacement::Ready) return Result;
        if (Actual.TargetId != Request.TargetId || Actual.Slot != Request.Slot ||
            Actual.HostId != Request.HostId || Actual.Level != Request.Level || Actual.Offset != Request.Offset ||
            Actual.ExpectedRotation != Request.ExpectedRotation ||
            !Actual.Hit.Equals(Request.Hit, 1.) || !Actual.ExpectedFloor.Equals(Request.ExpectedFloor, 1.))
            return EPlacement::Stale;

        Plan.GuideId = 0;
        Plan.GuideAxis = INDEX_NONE;
        const int32 Index = State->HomePieces.Add(Plan);
        Scene->SyncBuildings();
        if (!State->HomePieces[Index].Body.IsValid())
        {
            State->HomePieces.Pop();
            return EPlacement::Stale;
        }
        State->PublishPieces(MakeArrayView(&Index, 1));
        PieceId = Plan.Id;
        UE_LOG(LogTemp, Display, TEXT("GalaxyHaven building committed id=%d floor=%d kind=%d slot=%d rev=%d collision=%d"),
            PieceId, Plan.FloorId, int32(Plan.Kind), Plan.Slot, State->GetBuildRevision(),
            State->HomePieces[Index].Body.IsValid());
        return EPlacement::Ready;
    }
};

class FGalaxyHavenServerModule final : public IModuleInterface
{
public:
    virtual void StartupModule() override
    {
        GH::Debug::StartAuthority();
        AGHPlanetCharacter::BuildAuthority.BindStatic(&FGHBuildAuthority::Decide);
        UGHJourney::Authority.BindStatic(&FGHJourneyService::Decide);
        DefeatHandle = AGHTrainingBeast::Defeated.AddStatic(&FGHJourneyService::Defeated);
    }

    virtual void ShutdownModule() override
    {
        GH::Debug::StopAuthority();
        AGHPlanetCharacter::BuildAuthority.Unbind();
        UGHJourney::Authority.Unbind();
        AGHTrainingBeast::Defeated.Remove(DefeatHandle);
    }
private:
    FDelegateHandle DefeatHandle;
};

IMPLEMENT_MODULE(FGalaxyHavenServerModule, GalaxyHavenServer);
