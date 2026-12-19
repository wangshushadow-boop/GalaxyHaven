#include "Modules/ModuleManager.h"
#include "Algo/Count.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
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
        if (Request.Action > EGHBuildAction::Block || (Request.Opening && Request.Action != EGHBuildAction::Cut) ||
            ((Request.bFreeGround || Request.LiftSteps) &&
             (Request.Action != EGHBuildAction::Place || Request.Kind != uint8(EPart::Foundation))))
            return EPlacement::Invalid;
        // 始终允许松绳，其他施工动作要与战斗及骑乘互斥。
        if (Request.Action != EGHBuildAction::Release && !Player.Actions().Allows(EGHMotion::Tool))
            return EPlacement::Blocked;
        // 收绳和解除只依赖本人当前的绞盘，避免其他玩家施工导致无法松绳。
        if (Request.Action == EGHBuildAction::Reel || Request.Action == EGHBuildAction::Release)
            return Player.DecideWinch(Request, PieceId);
        if (State->GetBuildRevision() == MAX_int32) return EPlacement::Invalid;
        if (Request.Revision != State->GetBuildRevision() || Request.TerrainRevision != State->GetTerrainRevision())
            return EPlacement::Stale;
        if (Request.Action == EGHBuildAction::Winch) return Player.DecideWinch(Request, PieceId);
        if (Request.Action == EGHBuildAction::Block) return Player.DecideBlock(Request, PieceId);

        // 不信任客户端碰撞与支撑结果。按当前角色、地面和结构独立重做射线和试放。
        FPiece Plan;
        FGHBuildRequest Actual;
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
            if (!State->Dismantle(Plan)) return EPlacement::Stale;
            PieceId = Plan.Id;
            UE_LOG(LogTemp, Display, TEXT("GalaxyHaven dismantle id=%d group=%d rev=%d"),
                PieceId, Request.GroupId, State->GetBuildRevision());
            return EPlacement::Ready;
        }
        if (Request.GroupId) return EPlacement::Invalid;
        const auto Result = Player.PreviewBuild(Request.Eye, Request.Aim, static_cast<EPart>(Request.Kind),
            Request.Turns, Plan, Actual, Request.bFreeGround, Request.LiftSteps);
        if (Result != EPlacement::Ready) return Result;
        if (Actual.TargetId != Request.TargetId || Actual.Slot != Request.Slot ||
            !Actual.Hit.Equals(Request.Hit, 1.) || !Actual.ExpectedFloor.Equals(Request.ExpectedFloor, 1.))
            return EPlacement::Stale;

        const int32 Index = State->HomePieces.Add(Plan);
        Scene->SyncBuildings();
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
        AGHPlanetCharacter::BuildAuthority.BindStatic(&FGHBuildAuthority::Decide);
        UGHJourney::Authority.BindStatic(&FGHJourneyService::Decide);
        DefeatHandle = AGHTrainingBeast::Defeated.AddStatic(&FGHJourneyService::Defeated);
    }

    virtual void ShutdownModule() override
    {
        AGHPlanetCharacter::BuildAuthority.Unbind();
        UGHJourney::Authority.Unbind();
        AGHTrainingBeast::Defeated.Remove(DefeatHandle);
    }
private:
    FDelegateHandle DefeatHandle;
};

IMPLEMENT_MODULE(FGalaxyHavenServerModule, GalaxyHavenServer);
