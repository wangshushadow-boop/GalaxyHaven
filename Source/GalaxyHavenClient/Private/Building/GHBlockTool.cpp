#include "Building/GHConstructionTarget.h"
#include "Building/GHBuildingView.h"
#include "Building/GHPlacementSequence.h"
#include "Settings/GHPlayerSettings.h"
#include "Building/GHBlockMaterial.h"
#include "UI/Building/GHBuildText.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Misc/ScopeExit.h"
#include "Debug/GHDebug.h"
#include "Camera/GHCamera.h"
#include "Materials/MaterialInterface.h"
#include "Planet/GHPlanetCharacter.h"

using namespace GH::Building;

void FConstructionTarget::AimBlock(FVector Eye, FVector Aim, bool bShot, FGHBuildRequest* Start)
{
    using Block::ETool;
    const ETool Mode = bShot ? (bShell ? ETool::Shell : ETool::Shoot) : ETool::Repair;
    FPiece Plan;
    FGHBuildRequest Request;
    // 修复只作用于按下时命中的方材，滑动鼠标不会扩大修复范围。
    const auto Result = Pawn.Construction().PreviewBlock(Tool.Draft().Stroke ? Tool.Draft().Stroke->Eye : Eye,
        Tool.Draft().Stroke ? Tool.Draft().Stroke->Aim : Aim,Mode,Plan,Request);
    if (Start && Result == EPlacement::Ready) *Start = Request;
    bool bShowBlocked = false;
    ON_SCOPE_EXIT { Buildings.Outlines.ReportPreview(bShowBlocked,TEXT("Block"),Result,{},Request); };
    if (Tool.Draft().Stroke && !FPlacementSequence::SamePlacement(*Tool.Draft().Stroke,Request))
    {
        BrushHint = BuildText::Reason(EPlacement::Stale);
        return Buildings.HidePreview();
    }

    EOutline Style = EOutline::Ready;
    int32 HP = 0, Maximum = 0;
    if (Result == EPlacement::Ready || Result == EPlacement::Shortage || Result == EPlacement::Undamaged)
    {
        // 只显示本地操作者本次射线命中的构件，版本变化时等待下一次预览。
        const auto* State = Pawn.GetWorld()->GetGameState<AGHGalaxyGameState>();
        if (!Pawn.HasAuthority() && Pawn.IsLocallyControlled() && State && State->Structures().Revision() == Request.Revision)
        {
            Maximum = Block::MaxHP(Plan.Spec.Material,Pawn.GetWorld());
            HP = Maximum-Plan.ModuleDamage;
        }
        if (Mode == ETool::Repair && HP <= 0)
        {
            BrushHint = BuildText::Label(TEXT("正在核对零件耐久"),TEXT("Checking durability"));
            return Buildings.HidePreview();
        }
        // 仅建造模式下的修复工具显示耐久线框。
        if (Mode == ETool::Repair)
        {
            const int32 Damage = int32(GH::Debug::Read(Pawn.GetWorld(), EGHParam::ShotDamage));
            const bool bLethal = Block::RemainingHP(Plan.Spec.Material, HP, Damage, Pawn.GetWorld()) == 0;
            Style = HP == Maximum ? EOutline::IntactBlock :
                bLethal ? EOutline::FragileBlock : EOutline::DamagedBlock;
        }
        if (Mode == ETool::Repair && (HP == Maximum || Result == EPlacement::Shortage))
        {
            BrushHint = FText::Format(BuildText::Label(TEXT("耐久 {0}/{1}  ·  {2}"),TEXT("Durability {0}/{1}  ·  {2}")),
                HP, Maximum, BuildText::Reason(HP == Maximum ? EPlacement::Undamaged : Result));
            return Buildings.ShowPreview(*Camera.Actor(), Material, Plan, Style);
        }
    }

    if (Result != EPlacement::Ready)
    {
        BrushHint = Result == EPlacement::Miss || Result == EPlacement::NeedFloor ?
            BuildText::Label(TEXT("请瞄准已建好的零件"),TEXT("Aim at a placed piece")) : BuildText::Reason(Result);
        if (bShot && Result == EPlacement::TooFar)
            BrushHint = BuildText::Label(TEXT("超出试射射程"),TEXT("Out of firing range"));
        if (bShot || !Request.TargetId || !Module::ValidSpec(Plan.Spec)) return Buildings.HidePreview();
        bShowBlocked = true;
        return Buildings.ShowPreview(*Camera.Actor(), Material, Plan, EOutline::Blocked);
    }

    Tool.Show(Request);
    if (Mode == ETool::Shell)
        BrushHint = FText::Format(BuildText::Label(TEXT("炮击  ·  半径 {0} cm  ·  基础伤害 {1} 点"),
            TEXT("Shell  ·  Radius {0} cm  ·  Base damage {1}")),
            int32(GH::Debug::Read(Pawn.GetWorld(), EGHParam::ShellRadiusCm)),
            int32(GH::Debug::Read(Pawn.GetWorld(), EGHParam::ShellDamage)));
    else if (Mode == ETool::Shoot)
        BrushHint = BuildText::Label(TEXT("单发试射，击穿后可瞄准后方"),TEXT("Single shot. Destroy the target to fire through."));
    else if (Mode == ETool::Repair)
        BrushHint = FText::Format(BuildText::Label(TEXT("修复  ·  消耗 1 组{0}材料，保留切口与断开的接面"),
            TEXT("Repair  ·  1 set of {0}. Cuts and broken joints remain.")),
            BuildText::Material(Plan.Spec.Material));
    if (Maximum)
        BrushHint = FText::Format(BuildText::Label(TEXT("目标耐久 {0}/{1}  ·  {2}"),TEXT("Durability {0}/{1}  ·  {2}")),
            HP, Maximum, BrushHint);
    if (bShot) return Buildings.HidePreview();
    Buildings.ShowPreview(*Camera.Actor(), Material, Plan, Style);
}
