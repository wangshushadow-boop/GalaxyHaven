#include "Players/GHPlayerTransactions.h"
#include "Players/GHProgressPlans.h"
#include "Planet/GHPlanetCharacter.h"

EGHResult GH::Skills::Purchase(UGHPlayerSession& Session, const GH::Journey::Server::FContext& C)
{
    const auto Check = Players::CheckTransaction(C, nullptr, true);
    if (Check != EGHResult::Success) return Check;
    auto Skills = C.Journal.Skills;
    auto Wallet = C.Journal.Wallet;
    const auto Result = Players::Learn(Skills, Wallet, C.Selection.Skill, C.Journal.Quest);
    if (Result != EGHResult::Success) return Result;
    // 角色授予是最后一个可拒绝步骤。授予成功才写入技能书并扣款。
    if (!C.Player.GrantSkill(C.Intent.DefinitionId)) return EGHResult::Blocked;
    Session.CommitLearning(MoveTemp(Skills), Wallet);
    return EGHResult::Success;
}
