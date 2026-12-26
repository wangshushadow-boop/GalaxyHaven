#include "Planet/SGHPlanetView.h"
#include "Building/GHBlockMaterial.h"
#include "Building/GHBuildText.h"
#include "Engine/World.h"
#include "Misc/ScopeExit.h"
#include "Debug/GHDebug.h"
#include "Camera/CameraActor.h"
#include "Materials/MaterialInterface.h"
#include "Planet/GHPlanetCharacter.h"

void SGHPlanetView::AimBlock(FVector Eye, FVector Aim, FVector2D Position, FGHBuildRequest* Start)
{
    using namespace GH::Building;
    using Block::ETool;
    const ETool Mode = IsShooting() ? (bShell ? ETool::Shell : ETool::Shoot) : ETool::Repair;
    PreviewPoint = Position;
    FPiece Plan;
    FGHBuildRequest Request;
    // 修复只作用于按下时命中的方材，滑动鼠标不会扩大修复范围。
    const auto Result = Walker->PreviewBlock(StrokeStart ? StrokeStart->Eye : Eye,
        StrokeStart ? StrokeStart->Aim : Aim,Mode,Plan,Request);
    if (Start && Result == EPlacement::Ready) *Start = Request;
    BuildPreview.Reset();
    bool bShowBlocked = false;
    ON_SCOPE_EXIT { Construction.Outlines.ReportPreview(bShowBlocked,TEXT("Block"),Result,{},Request); };
    if (StrokeStart && !FPlacementSequence::SamePlacement(*StrokeStart,Request))
    {
        BrushHint = BuildText::Reason(EPlacement::Stale);
        return Buildings.HidePreview();
    }

    EOutline Style = IsShooting() ? EOutline::Cut : EOutline::Ready;
    int32 HP = 0, Maximum = 0;
    if (Result == EPlacement::Ready || Result == EPlacement::Shortage || Result == EPlacement::Undamaged)
    {
        const bool bKnown = Walker->InspectBlock(Request, HP, Maximum);
        if (Mode == ETool::Repair && !bKnown)
        {
            BrushHint = BuildText::Label(TEXT("正在核对零件耐久"),TEXT("Checking durability"));
            return Buildings.HidePreview();
        }
        // 炮击范围可能同时包含不同伤势，只给单根方材着色。重伤取当前试射枪能否一击击穿。
        if (bKnown && Mode != ETool::Shell)
        {
            const int32 Damage = int32(GH::Debug::Read(Walker->GetWorld(), EGHParam::ShotDamage));
            const uint8 Material = Plan.Spec.Material;
            const bool bLethal = Block::RemainingHP(Material, HP, Damage, Walker->GetWorld()) == 0;
            Style = HP == Maximum ? EOutline::IntactBlock :
                bLethal ? EOutline::FragileBlock : EOutline::DamagedBlock;
        }
        if (Mode == ETool::Repair && (HP == Maximum || Result == EPlacement::Shortage))
        {
            BrushHint = FText::Format(BuildText::Label(TEXT("耐久 {0}/{1}  ·  {2}"),TEXT("Durability {0}/{1}  ·  {2}")),
                HP, Maximum, BuildText::Reason(HP == Maximum ? EPlacement::Undamaged : Result));
            return Buildings.ShowPreview(*Camera.Get(), TerrainMaterial.Get(), Plan, Style);
        }
    }

    if (Result != EPlacement::Ready)
    {
        BrushHint = Result == EPlacement::Miss || Result == EPlacement::NeedFloor ?
            BuildText::Label(TEXT("请瞄准已建好的零件"),TEXT("Aim at a placed piece")) : BuildText::Reason(Result);
        if (Block::IsShot(Mode) && Result == EPlacement::TooFar)
            BrushHint = BuildText::Label(TEXT("超出试射射程"),TEXT("Out of firing range"));
        if (!Request.TargetId || !Module::ValidSpec(Plan.Spec)) return Buildings.HidePreview();
        bShowBlocked = true;
        return Buildings.ShowPreview(*Camera.Get(), TerrainMaterial.Get(), Plan, EOutline::Blocked);
    }

    BuildPreview = Request;
    PreviewPoint = Position;
    if (Mode == ETool::Shell)
        BrushHint = FText::Format(BuildText::Label(TEXT("炮击  ·  半径 {0} cm  ·  基础伤害 {1} 点"),
            TEXT("Shell  ·  Radius {0} cm  ·  Base damage {1}")),
            int32(GH::Debug::Read(Walker->GetWorld(), EGHParam::ShellRadiusCm)),
            int32(GH::Debug::Read(Walker->GetWorld(), EGHParam::ShellDamage)));
    else if (Mode == ETool::Shoot)
        BrushHint = BuildText::Label(TEXT("单发试射，击穿后可瞄准后方"),TEXT("Single shot. Destroy the target to fire through."));
    else if (Mode == ETool::Repair)
        BrushHint = FText::Format(BuildText::Label(TEXT("修复  ·  消耗 1 组{0}材料，保留切口与断开的接面"),
            TEXT("Repair  ·  1 set of {0}. Cuts and broken joints remain.")),
            BuildText::Material(Plan.Spec.Material));
    if (Maximum)
        BrushHint = FText::Format(BuildText::Label(TEXT("目标耐久 {0}/{1}  ·  {2}"),TEXT("Durability {0}/{1}  ·  {2}")),
            HP, Maximum, BrushHint);
    Buildings.ShowPreview(*Camera.Get(), TerrainMaterial.Get(), Plan, Style);
}
