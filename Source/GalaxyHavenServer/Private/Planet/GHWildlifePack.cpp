#include "Planet/GHWildlife.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"

void UGHWildlife::CoordinatePack(double Now)
{
    using namespace GH::AI;
    const auto* Game = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!Game || Herd.IsEmpty()) return;

    // 本场景只有显式放出的两只狼。预警中的成员仍保留在组内，不能接新指派。
    TArray<FPackMember, TInlineAllocator<2>> Members;
    for (const auto& Walker : Herd)
    {
        const auto* Beast = Walker.Beast.Get();
        if (!Walker.bInPack || !Beast || !Beast->Health()) continue;
        const bool bAvailable = Beast->Phase() == EGHWildPhase::Chase && !Beast->StaggerEnd() && !Walker.FallSpeed;
        Members.Add({Walker.Beast, Beast->Encounter(), Beast->GetNumber(), Beast->GetActorLocation(), bAvailable});
    }
    Pack.Update(Members, Now);
    const double SightRange = GH::Debug::Read(GetWorld(), EGHParam::WildLose);
    for (const auto& Member : Members)
    {
        const auto& Beast = *Member.Beast.Get();
        auto* Target = Beast.Target();
        if (!Member.bAvailable || !IsValid(Target) || Target->Actions().Life() != Beast.TargetLife() ||
            FVector::DistSquared(Member.PositionCm, Target->GetActorLocation()) > FMath::Square(SightRange) ||
            !Scene->EnsureMovement(Member.PositionCm, Target->GetActorLocation(), 50.) ||
            !Beast.HasSight(*Target, SightRange, Cost ? &Cost->Sight : nullptr)) continue;
        Pack.Report({{Target, Beast.TargetLife()}, Target->GetActorLocation(), Now, Member});
    }

    const auto* Seen = Pack.Sighting();
    if (!Seen) return;
    const int32 Terrain = Game->Home().Revision(), Buildings = Game->Structures().Revision();
    const bool bChanged = Terrain != PackTerrainRevision || Buildings != PackBuildingRevision;
    if (!bChanged && Now < NextAssignment) return;
    // 路线排队的个体先用本步预算。世界已改变时绝不继续使用未经复核的旧位置。
    constexpr int32 NodesPerSlot = 64;
    if (RemainingRouteNodes < 4 * NodesPerSlot)
    {
        if (bChanged) Pack.Assign({}, Now);
        return;
    }
    PackTerrainRevision = Terrain;
    PackBuildingRevision = Buildings;
    NextAssignment = Now + .5;

    // 用固定领地确定进攻方向，避免每步随个体朝向旋转。只有已观测的位置可以参与计算。
    const FVector Up = (Seen->LastSeenCm - GH::Planet::HomeCenter).GetSafeNormal();
    const FVector Front = FVector::VectorPlaneProject(Herd[0].Home - Seen->LastSeenCm, Up).GetSafeNormal();
    const double Range = GH::Debug::Read(GetWorld(), EGHParam::WildBite);
    const double Leash = GH::Debug::Read(GetWorld(), EGHParam::WildLeash);
    TArray<FPackSlot, TInlineAllocator<4>> Slots;
    TArray<uint64, TInlineAllocator<2>> Deferred;
    for (const auto& Member : Members)
    {
        if (!Member.bAvailable || Front.IsNearlyZero()) continue;
        const auto& Beast = *Member.Beast.Get();
        if (Beast.Target() != Seen->Target.Pawn.Get() || Beast.TargetLife() != Seen->Target.Life) continue;
        const auto& Walker = Herd[Member.Number - 1];
        const auto* Old = Pack.OrderFor(Beast);
        // 原角色放在第二次搜索，可用同一成员另一个候选剩下的预算，总量不变。
        const auto Last = Old ? Old->Role : EPackRole::Flank;
        const auto First = Last == EPackRole::Pin ? EPackRole::Flank : EPackRole::Pin;
        int32 MemberBudget = 2 * NodesPerSlot;
        if (RemainingRouteNodes < MemberBudget) break;
        for (const auto Role : {First, Last})
        {
            if (SlotQueryId == MAX_uint64) break;
            const bool bOldRole = Old && Role == Old->Role;
            const FVector Offset = Role == EPackRole::Pin ? Front * .7 : Front.RotateAngleAxis(120., Up) * .85;
            FPathQuery Query;
            Query.Stamp = {Scene, Terrain, Buildings, Member.Beast, Member.Encounter, ++SlotQueryId, Seen->Target};
            Query.StartCm = Member.PositionCm;
            Query.Goal = {EWildGoal::Point, Seen->LastSeenCm + Offset * Range};
            Query.HomeCm = Walker.Home;
            Query.LeashCm = Leash;
            Query.NodeBudget = bOldRole ? MemberBudget : NodesPerSlot;
            const auto Route = FindRoute(Query, Cost);
            MemberBudget -= Route.Expanded;
            RemainingRouteNodes -= Route.Expanded;
            if ((Route.Status == EPathStatus::BudgetExceeded || Route.Status == EPathStatus::Pending) && !bChanged && bOldRole &&
                FVector::DistSquared(Member.PositionCm, Walker.Home) <= FMath::Square(Leash) &&
                FVector::DistSquared(Old->GoalCm, Walker.Home) <= FMath::Square(Leash))
            {
                // 本轮未能确定新位置是否可达。仍只使用上次确认的位置，提前复查但不续期。
                Deferred.Add(Old->OrderId);
                NextAssignment = Now + .25;
            }
            if (Route.Status != EPathStatus::Found) continue;
            double Length = 0.;
            FVector From = Query.StartCm;
            for (const FVector& Point : Route.PointsCm)
            {
                Length += FVector::Dist(From, Point);
                From = Point;
            }
            Slots.Add({Member.Number, Role, From, Length});
        }
    }
    Pack.Assign(Slots, Now, Deferred);
}
