#include "UI/Surface/SGHPlanetView.h"
#include "UI/Building/GHBuildText.h"
#include "Camera/CameraActor.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "UI/GHUIStyle.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/PlayerController.h"
#include "UI/Inventory/GHFieldPack.h"
#include "Inventory/GHInventoryComponent.h"
#include "Planet/GHPlanetCharacter.h"
#include "Players/GHPlayerSession.h"

#define LOCTEXT_NAMESPACE "GHFlightHUD"

FText SGHPlanetView::HeldItemLabel() const
{
    if (Walker.IsValid() && Walker->IsPiloting())
    {
        const auto* Session = Player.IsValid() ? Player->FindComponentByClass<UGHPlayerSession>() : nullptr;
        return FText::FromString(FString::Printf(TEXT("飞船  燃料 %d"), Session ? Session->State().Ship.Fuel : 0));
    }
    if (Walker.IsValid() && Walker->AntiGravity().Active())
        return FText::FromString(FString::Printf(TEXT("反重力  %.1f 秒"), Walker->AntiGravity().SecondsLeft()));
    const FText Name = GH::Pack::Label(HeldEntry());
    if (!HasTerrainTool()) return Name;
    const auto Tool = GH::Planet::TerrainTool(Walker->HeldItem()).GetValue();
    auto Brush = BrushInput.Settings(Tool);
    if (Walker.IsValid()) Brush.Tune(Walker->GetWorld());
    if (BrushInput.Target() && BrushInput.Target()->TargetPiece > 0)
        return FText::FromString(FString::Printf(TEXT("钻机   半径 %g cm"),Brush.CuttingRadiusCm()));
    return FText::FromString(FString::Printf(TEXT("%s   半径 %.1f m"),*Name.ToString(),Brush.RadiusM()));
}

FText SGHPlanetView::HeldItemHint() const
{
    using GH::Pack::EEntry;
    const auto* Character = Walker.Get();
    const auto Held = Character ? Character->HeldItem() : EGHHeldItem::Empty;
    if (Character && Character->IsShipLanding()) return INVTEXT("飞船正在自动降落，着地后恢复操作");
    if (Character && (Character->IsPiloting() || Character->AntiGravity().Active()))
        return FText::Format(LOCTEXT("FlightControl", "W A S D 移动    {0} 上升    C 下降    {1}"),
            Preferences->Label(EKeys::SpaceBar), Character->IsPiloting() ?
                INVTEXT("O 降落    每 10 秒消耗 1 燃料") : INVTEXT("P 关闭"));
    if (Character && Held == EGHHeldItem::Empty && Character->AntiGravity().EquippedPack() &&
        !Character->Mount().IsMounted() && Character->CanFlyHere())
        return FText::FromString(FString::Printf(TEXT("P 反重力    续航 %.1f 秒    保护区外起飞"),
            Character->AntiGravity().SecondsLeft()));
    if (bNetworkPlayer && IsMouseLook() && Character &&
        GH::Planet::CanMelee(Held) && !Character->Mount().IsMounted())
    {
        if (FPlatformTime::Seconds() < MeleeNoticeUntil) return MeleeNotice;
        const auto View = Character->Actions().View();
        const auto& Move = View.Frame;
        if (Held == EGHHeldItem::Sword && Character->RiposteReady())
            return GuardActor.Control ? INVTEXT("招架成功    松开右键，左键反击") :
                INVTEXT("反击就绪    左键出剑，下一刀强化");
        if (bGuardConfirmed && Move.Motion == EGHMotion::Guard && Move.bSword)
            return INVTEXT("正面防御中    松开右键收剑    Ctrl 翻滚");
        if (View.NextLightStep > 1 && !View.bHasBuffer)
            return INVTEXT("现在轻点左键接招");
        if (LockedTarget.IsValid())
            return Held == EGHHeldItem::Sword ?
                INVTEXT("右键防御    Q 切换目标    Esc 解除锁定") :
                INVTEXT("左键连击    Q 切换目标    Esc 解除锁定");
        if (Held == EGHHeldItem::Empty)
            return INVTEXT("左键攻击    Q 索敌    Tab 选择装备");
    }
    if (Held == EGHHeldItem::Sword)
        return INVTEXT("左键攻击    右键防御    Q 索敌    X 收起");
    if (Held == EGHHeldItem::Firearm)
    {
        const auto& Gun = Character->Ranged();
        const auto Ammo = Gun.MagazineView();
        const TCHAR* Hint = Gun.Reloading() ? TEXT("换弹中") :
            !Ammo.Rounds ? (Ammo.bCanReload ? TEXT("左键或 R 换弹") : TEXT("弹药耗尽")) :
            Ammo.bCanReload ? TEXT("左键开火    右键瞄准    R 换弹    X 收起") :
            Ammo.bHasReserve ? TEXT("左键开火    右键瞄准    X 收起") : TEXT("左键开火    无备弹    X 收起");
        return FText::FromString(FString::Printf(TEXT("%d / %d    %s"),Ammo.Rounds,Ammo.Capacity,Hint));
    }
    switch (HeldEntry())
    {
    case EEntry::Fill: return INVTEXT("左键 填充    X 收起");
    case EEntry::Tunnel: return INVTEXT("左键作业    长按连续    Shift + 滚轮调范围    X 收起");
    case EEntry::Bow: return BowHint();
    case EEntry::Gun: return BlockGun.Shell() ? INVTEXT("左键 炮击零件    R 换单发    X 收起") :
        INVTEXT("左键 试射零件    R 换炮击    X 收起");
    default: return INVTEXT("Tab 选择装备");
    }
}

FText SGHPlanetView::BowHint() const
{
    using GH::Pack::EEntry;
    const auto* Bag = Player.IsValid() ? Player->FindComponentByClass<UGHInventoryComponent>() : nullptr;
    if (!Bag || !Walker.IsValid()) return FText::GetEmpty();
    const auto& Ranged = Walker->Ranged();
    const auto& Seat = Walker->Mount();
    const int32 Count = Bag->ArrowCount();
    const FText Notice = Ranged.BowNotice();
    if (Bow.Pending() && Count)
        return FText::FromString(FString::Printf(TEXT("箭 %d    %s"),Count,
            Bow.Pending()->Request ? TEXT("拉弓中") : TEXT("准备下一箭")));
    if (Ranged.DrawingBow())
        return FText::FromString(FString::Printf(TEXT("箭 %d    蓄力 %d%%    剩 %.1f 秒    %s"),
            Count,FMath::RoundToInt(Ranged.BowCharge()*100),Ranged.BowRemaining(),
            Notice.IsEmpty() ? TEXT("松手发射    X 收弓") : *Notice.ToString()));
    if (!Notice.IsEmpty())
        return FText::Format(INVTEXT("箭 {0}    {1}"),FText::AsNumber(Count),Notice);
    if (const auto Cooldown = Count ? Ranged.BowCooldown() : 0.; Cooldown > 0.)
        return FText::FromString(FString::Printf(TEXT("箭 %d    再次开弓 %.1f 秒"),Count,Cooldown));
    const bool bMounted = Seat.IsMounted();
    const TCHAR* Hint = bMounted && !Seat.CanHoldBow() ? TEXT("当前座位不允许骑射") :
        bOutsideBowSeat ? TEXT("超出骑射角度") : !Count ? TEXT("箭已用完") :
        LockedTarget.IsValid() ? TEXT("Q 切换    Esc 解除    左键拉弓") :
        !IsMouseLook() ? TEXT("按住左键拉弓    松开发射") :
        bMounted ? TEXT("按住左键拉弓    右键瞄准") : TEXT("左键拉弓    右键瞄准    Q 索敌");
    const int32 Cost = int32(GH::Debug::Read(Walker->GetWorld(),EGHParam::BowWood));
    const FString Refill = bMounted ? TEXT("下车制箭") :
        FString::Printf(TEXT("R 制箭（%d %s）"), Cost, *GH::Pack::Label(EEntry::Wood).ToString());
    return FText::FromString(FString::Printf(TEXT("箭 %d    %s    %s"),Count,Hint,*Refill));
}

FText SGHPlanetView::SurfaceStatus() const
{
    if (bCharacterFailed) return LOCTEXT("NoCharacter","角色资源加载失败，请重新构建项目。");
    if (bLandingFailed) return LOCTEXT("NoGround","未找到安全落点，请稍后重试。");
    if (bNetworkPlayer && Scene.IsValid() && Scene->IsReady())
    {
        const auto* State = Scene->GetWorld()->GetGameState<AGHGalaxyGameState>();
        if (State && !State->Planet().Error().IsEmpty()) return State->Planet().Error();
        if (WaitingForOrbit())
            return LOCTEXT("AwaitSurfaceView","正在生成星球远景…");
        if (!Camera.Actor()) return LOCTEXT("AwaitPawn","地表已就绪，等待服务端分配角色…");
    }
    if (Camera.Actor()) return FText::GetEmpty();
    return Scene.IsValid() && Scene->IsLoading() ? LOCTEXT("Loading","正在生成星球地形…")
        : LOCTEXT("Failed","地形生成失败，请返回星图重试。");
}

FLinearColor SGHPlanetView::StrokeColor() const
{
    using namespace GH::UIStyle;
    return !Construction.Shown() ? Alert : IsDestructive() ? Gold : Cyan;
}

FLinearColor SGHPlanetView::BuildFeedbackColor() const
{
    using namespace GH::UIStyle;
    if (Placements.Pending()) return Gold;
    if (FPlatformTime::Seconds() < SelectionNoticeUntil) return Alert;
    if (Modes.Action() == EGHBuildAction::StrikeJoint && Walker.IsValid() &&
        Walker->Construction().GetBuildReply().Action == Modes.Action() && Walker->WasToolRejected() &&
        !Walker->GetToolFeedback().IsEmpty()) return Alert;
    if (Modes.Action() == EGHBuildAction::Blast || Modes.Action() == EGHBuildAction::StrikeJoint)
        return Construction.Shown().IsSet() ? Gold : Alert;
    if (Modes.Building() && Construction.Risky()) return Gold;
    if (Construction.Draft().Stroke) return StrokeColor();
    if (Walker.IsValid() && !Walker->GetToolFeedback().IsEmpty())
        return Walker->WasToolRejected() || (Modes.Building() && !Construction.Shown().IsSet()) ? Alert : Light;
    if (Modes.Action() == EGHBuildAction::Winch) return Cyan;
    return Modes.Building() && !Construction.Shown().IsSet() ? Alert : Light;
}

FText SGHPlanetView::BuildFeedback() const
{
    if (!Camera.OnSurface() || !Walker.IsValid()) return FText::GetEmpty();
    if (Placements.Pending())
        return GH::Building::BuildText::Label(TEXT("等待建造确认，正在同步现场与库存"),TEXT("Pending · syncing the scene and inventory"));
    // 确认前的用料、返料和风险属于本笔报价，不随操作帮助一起隐藏。
    if (Modes.Building() && (Construction.Draft().Frozen || (Construction.Risky()))) return BrushHint;
    if (FPlatformTime::Seconds() < SelectionNoticeUntil) return SelectionNotice;
    const FText Feedback = Walker->GetToolFeedback();
    const bool bFailure = Modes.Building() && (!Construction.Shown() || (!Feedback.IsEmpty() && Walker->WasToolRejected()));
    if (bFailure && !Preferences->On(GH::Options::EId::Errors)) return FText::GetEmpty();

    const bool bPiece = Modes.Placing();
    const FText Tip = bPiece ? (bFailure || Preferences->On(GH::Options::EId::Hints) ? BrushHint : FText::GetEmpty()) :
        Preferences->Hint(BrushHint, bFailure);
    if (Feedback.IsEmpty() || Construction.Draft().Stroke || EntryDrag().Pulling()) return Tip;
    // 回执和下一件预览分别标示，避免把下一件的接面数误当作已提交结果。
    if (bPiece)
    {
        using namespace GH::Building;
        const auto& Reply = Walker->Construction().GetBuildReply();
        if (Reply.Action != Modes.Action() || !Reply.Operation) return Tip;
        if (Walker->WasToolRejected()) return BuildText::Reason(Reply.Result);
        return Tip.IsEmpty() ? BuildText::Label(TEXT("已放置"),TEXT("Placed")) :
            FText::Format(BuildText::Label(TEXT("已放置    ·    下一件  {0}"),TEXT("Placed    ·    Next  {0}")),Tip);
    }
    // 爆破和敲击接头只展示当前工具的回执。
    if ((Modes.Action() == EGHBuildAction::Blast || Modes.Action() == EGHBuildAction::StrikeJoint) &&
        Walker->Construction().GetBuildReply().Action != Modes.Action())
        return Tip;
    if (Tip.IsEmpty()) return Feedback;
    if (Modes.Action() == EGHBuildAction::Winch || Modes.Action() == EGHBuildAction::StrikeJoint ||
        Modes.Action() == EGHBuildAction::Shorten || Modes.Action() == EGHBuildAction::Dismantle || UsingBlockGun())
        return FText::Format(LOCTEXT("ToolNotice","{0}   ·   {1}"), Feedback, Tip);
    if (Modes.Action() == EGHBuildAction::Blast && Construction.Shown())
        return FText::Format(LOCTEXT("RemovalNotice","{0}   ·   {1}"), Feedback, Tip);
    return Feedback;
}

#undef LOCTEXT_NAMESPACE
