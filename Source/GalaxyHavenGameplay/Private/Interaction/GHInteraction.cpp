#include "Interaction/GHInteraction.h"
#include "Action/GHActorIntent.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"
#include <gametools/action/interaction.hpp>

namespace GH::Interaction
{
    using R = EGHResult;

    EGHResult CheckReach(const APawn& Actor, const AActor& Target, FReach Reach)
    {
        auto* World = Actor.GetWorld();
        if (!World || Target.GetWorld() != World || Actor.IsActorBeingDestroyed() || Target.IsActorBeingDestroyed())
            return R::Stale;
        const auto Eye = [&]{ return Actor.GetActorLocation() + Actor.GetActorUpVector() * Reach.EyeHeight; };
        const auto Aim = [&]{ return Target.GetActorLocation() + Target.GetActorUpVector() * Reach.TargetHeight; };
        const FVector From = Eye(), To = Aim();
        if (FVector::DistSquared(From, To) > FMath::Square(Debug::Read(World, Reach.Limit))) return R::TooFar;
        const auto* State = World->GetGameState<AGHGalaxyGameState>();
        auto* Scene = State ? State->Planet().Scene() : nullptr;
        if (!Scene || !Scene->EnsureArea(FBox(ForceInit) + From + To + Target.GetActorLocation(), 1.)) return R::NotReady;
        // 装载碰撞会触发场景回调，不能用旧位置的射线批准新位置的交互。
        if (!IsValid(&Actor) || !IsValid(&Target) || Actor.IsActorBeingDestroyed() || Target.IsActorBeingDestroyed() ||
            !IsValid(State) || !IsValid(Scene) || State->Planet().Scene() != Scene ||
            From != Eye() || To != Aim()) return R::Stale;
        FCollisionQueryParams Query(SCENE_QUERY_STAT(Interaction), Reach.bComplex, &Actor);
        Query.AddIgnoredActor(&Target);
        return World->LineTraceTestByChannel(From, To, ECC_Visibility, Query) ? R::TooFar : R::Success;
    }

    bool FOption::Consider(const AGHPlanetCharacter& Actor, AActor* Candidate, FReach Reach,
        TFunctionRef<EGHResult()> Check)
    {
        using namespace gametools::action;
        if (!IsValid(&Actor) || !IsValid(Candidate) || Candidate->IsActorBeingDestroyed() ||
            Candidate->GetWorld() != Actor.GetWorld()) return false;
        const double Distance = FVector::DistSquared(Actor.GetActorLocation(), Candidate->GetActorLocation());
        std::optional<InteractionRank> Current;
        if (Target.IsValid()) Current = InteractionRank{Available(), DistanceSquared};
        // 已有更近的可用目标时，无须为其他候选请求碰撞或追踪射线。
        if (!prefer_interaction({true, Distance}, Current)) return false;
        const auto Motion = Verb == EVerb::PickUp ? EGHMotion::Pickup : EGHMotion::Interact;
        const FGHActionEpoch Epoch(Actor);
        R Next = Actor.Actions().Allows(Motion) ? CheckReach(Actor, *Candidate, Reach) : R::Blocked;
        if (Next == R::Success)
        {
            // 工人可以没有控制器，仍需保持同一次接管与生命。
            if (Epoch != FGHActionEpoch(Actor)) Next = R::Stale;
            else Next = Actor.Actions().Allows(Motion) ? Check() : R::Blocked;
        }
        if (!prefer_interaction({Next == R::Success, Distance}, Current)) return false;
        Target = Candidate;
        DistanceSquared = Distance;
        Result = Next;
        return true;
    }

    EGHResult FOption::Status() const
    {
        if (Result == R::NoTarget) return Result;
        return Target.IsValid() && !Target->IsActorBeingDestroyed() ? Result : R::Stale;
    }

    FText Failure(EVerb Verb, EGHResult Result)
    {
        switch (Result)
        {
        case R::Success: return FText::GetEmpty();
        case R::NoTarget:
            if (Verb == EVerb::PickUp) return INVTEXT("附近没有可拾取的物品");
            if (Verb == EVerb::OpenChest) return INVTEXT("请先建造私人箱子");
            return INVTEXT("请先连接营地");
        case R::TooFar: return INVTEXT("请靠近目标并避开遮挡");
        case R::NotReady: return INVTEXT("目标暂不可用，请稍后再试");
        case R::Stale: return INVTEXT("状态已更新，请重新确认");
        case R::Blocked: return INVTEXT("当前无法执行该操作");
        case R::Already: return Verb == EVerb::OpenChest ? INVTEXT("已有私人箱子") : INVTEXT("已拥有这件物品");
        case R::Busy: return INVTEXT("请先完成并领取现有工单");
        case R::NoRoom: return INVTEXT("请先整理背包或腾出空间");
        case R::DeliveryBlocked: return INVTEXT("请先移出材料，为工单成品或退料留出空间");
        case R::JournalLimit: return INVTEXT("本局日志剩余次数不足，无法保证委托结算");
        case R::InventoryLimit: return INVTEXT("本局可用库存操作次数不足");
        case R::Missing: return INVTEXT("缺少所需物品或材料");
        default: return INVTEXT("操作无效");
        }
    }
}
