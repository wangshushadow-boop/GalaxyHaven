#include "Building/SGHBlueprintPanel.h"
#include "Building/GHBlueprintComponent.h"
#include "Camera/CameraActor.h"
#include "Debug/GHDebug.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/GHInventoryComponent.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/SGHPlanetView.h"
#include "Widgets/Input/SEditableTextBox.h"

namespace GH::Building
{
    FReply SBlueprintPanel::Key(const FKeyEvent& Event)
    {
        const FKey K = Event.GetKey();
        if (TitleBox && (TitleBox->HasKeyboardFocus() || TitleBox->HasFocusedDescendants()))
            return K == EKeys::Escape ? FReply::Handled().SetUserFocus(View->AsShared()) : FReply::Handled();
        if (!Event.IsRepeat() && K == EKeys::B) return Exit();
        if (!Aiming()) return FReply::Handled();
        if (K == EKeys::Escape && !Event.IsRepeat()) return View->MouseLook(!View->IsMouseLook());
        if (K == EKeys::R && !Event.IsRepeat()) return Adjust(1, false);
        if (K == EKeys::LeftControl || K == EKeys::RightControl)
        {
            View->HeldKeys.Add(K);
            NextUpdate = 0;
            return FReply::Handled();
        }
        // 仅透传移动和视角键。建造、武器、交互和翻滚快捷键不会同时触发。
        if (K == EKeys::W || K == EKeys::S || K == EKeys::A || K == EKeys::D ||
            K == EKeys::Up || K == EKeys::Down || K == EKeys::Left || K == EKeys::Right ||
            K == EKeys::Home || K == EKeys::LeftShift || K == EKeys::RightShift ||
            K == EKeys::SpaceBar || K == EKeys::C) return FReply::Unhandled();
        return FReply::Handled();
    }

    FReply SBlueprintPanel::Wheel(const FPointerEvent& Mouse)
    {
        if (!Mouse.GetWheelDelta()) return FReply::Handled();
        return Adjust(Mouse.GetWheelDelta() > 0 ? 1 : -1, Mouse.IsAltDown());
    }

    FReply SBlueprintPanel::Adjust(int32 Step, bool bLift)
    {
        if (Mode != EMode::Place || Site.IsValid() || Operation || !View->Walker.IsValid()) return FReply::Handled();
        if (bLift)
        {
            if (!Candidate || !Candidate->TargetId)
                Lift = FMath::Clamp(Lift + Step, 0, Tuning(*View->Walker->GetWorld()).MaxLiftSteps);
        }
        else Turns = (Turns + Step + 24) % 24;
        NextUpdate = 0;
        return FReply::Handled();
    }

    FReply SBlueprintPanel::Press(const FPointerEvent& Mouse)
    {
        if (Mouse.GetEffectingButton() == EKeys::RightMouseButton) return Back();
        if (Aiming() && Mouse.GetEffectingButton() == EKeys::LeftMouseButton)
        {
            if (!View->IsMouseLook()) View->LastPoint = Mouse.GetScreenSpacePosition();
            Aim(true);
        }
        return FReply::Handled().SetUserFocus(View->AsShared());
    }

    FReply SBlueprintPanel::Place(FBlueprintEntry Entry)
    {
        auto* Component = Service();
        if (Operation || Registering || !Component)
        {
            Notice = TEXT("请等待上一笔请求完成");
            return FReply::Handled();
        }
        Registering = Component->Register(Entry.Design);
        if (!Registering)
        {
            Notice = TEXT("无法登记此设计，请检查版本并刷新");
            return FReply::Handled();
        }
        Deadline = FPlatformTime::Seconds() + Debug::Read(Component->GetWorld(), EGHParam::BuildReply);
        Site.Invalidate();
        bRecording = bMirror = false;
        Turns = Lift = 0;
        Notice = TEXT("正在登记「") + Entry.Name + TEXT("」");
        return Switch(EMode::Place);
    }

    FReply SBlueprintPanel::Rebuild(FGuid Id)
    {
        if (Operation || Registering || !Service())
        {
            Notice = TEXT("请等待上一笔请求完成");
            return FReply::Handled();
        }
        Site = Id;
        bMirror = false;
        Turns = Lift = 0;
        Notice.Reset();
        return Switch(EMode::Place);
    }

    void SBlueprintPanel::Poll()
    {
        const auto* Component = Service();
        if (!Component) return;
        if (Registering && Component->Completed() >= Registering)
        {
            const auto Result = Component->Result();
            Registering = 0;
            if (bRecording)
                Notice = Result == EPlacement::Ready ? TEXT("蓝图已保存，原址已登记") :
                    TEXT("蓝图已保存，原址需重新核对   ·   ") + PlacementMessage(Result).ToString();
            else
                Notice = Result == EPlacement::Ready ? FString() :
                    TEXT("登记失败，请返回后重试   ·   ") + PlacementMessage(Result).ToString();
            bRecording = false;
            NextUpdate = 0;
        }
        if (Operation)
        {
            const auto& Reply = View->Walker->GetBuildReply();
            if (Reply.Operation == Operation)
            {
                const auto* Bag = View->Player->FindComponentByClass<UGHInventoryComponent>();
                const auto* Scene = State();
                if (Reply.Result != EPlacement::Ready)
                {
                    Notice = TEXT("施工失败   ·   ") + PlacementMessage(Reply.Result).ToString();
                    Operation = 0;
                }
                else if (Bag && Scene && Scene->IsBuildingReady() && Scene->GetBuildRevision() >= Reply.Revision &&
                    Bag->GetSnapshot().Revision >= Reply.InventoryRevision)
                {
                    Notice = Reply.Action == EGHBuildAction::Rebuild ? TEXT("已补齐缺件，原有损伤保留") : TEXT("整批建成，已记录新址");
                    Operation = 0;
                }
                else Notice = TEXT("已收到回执，等待建筑和库存同步");
            }
            else if (Reply.Operation > Operation)
            {
                Notice = TEXT("已有新回执，请先核对现场和原址列表");
                Operation = 0;
            }
        }
        if (FPlatformTime::Seconds() < Deadline) return;
        if (Registering)
        {
            Registering = 0;
            Notice = bRecording ? TEXT("蓝图已保存，原址登记超时，请核对本局原址") :
                TEXT("登记超时，请返回后重新选择蓝图");
            bRecording = false;
        }
        if (Operation) Notice = TEXT("等待同步超时，请核对现场。不会自动重复提交");
    }

    void SBlueprintPanel::Update()
    {
        if (!Active() && !Registering && !Operation) return;
        if (!View->Player.IsValid() || !View->Walker.IsValid() || !View->Camera.IsValid() ||
            View->Walker->Health() <= 0 || View->Player->GetPawn() != View->Walker.Get())
        {
            Close();
            Operation = Registering = 0;
            return;
        }
        Poll();
        if (!Active()) return;
        const auto* Component = Service();
        const auto* Scene = State();
        if (!Component || !Scene || !Scene->IsBuildingReady())
        {
            Hint = TEXT("正在等待现场同步");
            Preview.Clear();
            return;
        }
        if (Mode == EMode::Browse && Tab == ETab::Sites && SiteCount != Component->Sites().Num())
        {
            SiteCount = Component->Sites().Num();
            Refresh();
        }
        const double Now = FPlatformTime::Seconds();
        if (Now < NextUpdate) return;
        NextUpdate = Now + Debug::Read(Scene->GetWorld(), EGHParam::BlueprintRefresh);
        if (Aiming()) Aim(false);
        else if (Mode == EMode::Edit && SourceRevision != INDEX_NONE)
        {
            if (Scene->GetBuildRevision() == SourceRevision && Scene->GetTerrainRevision() == TerrainRevision)
                Highlight(*Scene, 0);
            else
            {
                Preview.Clear();
                Hint = TEXT("现场已变化，本草稿仍可保存到本机。请重新采集后登记原址");
            }
        }
    }

    void SBlueprintPanel::Aim(bool bClick)
    {
        const auto* Scene = State();
        if (!Service() || !View->Walker.IsValid() || !View->Camera.IsValid() || !Scene ||
            !Scene->IsBuildingReady() || View->Walker->GetTraversal() != EGHTraversal::None ||
            !View->Walker->Actions().Allows(EGHMotion::Tool))
        {
            Candidate.Reset();
            Preview.Clear();
            return;
        }
        if (Mode == EMode::Place && (Registering || Operation)) return;
        const FVector2D Point = View->AimPoint();
        if (!View->IsMouseLook() && ChildSlot.GetWidget()->GetCachedGeometry().IsUnderLocation(Point)) return;
        FVector Eye, Direction;
        if (!View->AimRay(Point, Eye, Direction)) return;
        if (Mode == EMode::Capture) UpdateCapture(*Scene, Eye, Direction, bClick);
        else UpdatePlacement(*Scene, Eye, Direction, bClick);
    }

    void SBlueprintPanel::UpdatePlacement(const AGHGalaxyGameState& Scene, FVector Eye, FVector Direction, bool bClick)
    {
        FBlueprintPlan Plan;
        FGHBuildRequest Request;
        const bool bFree = !Site.IsValid() &&
            (View->HeldKeys.Contains(EKeys::LeftControl) || View->HeldKeys.Contains(EKeys::RightControl));
        const auto Settings = Tuning(*Scene.GetWorld());
        Lift = FMath::Min(Lift, Settings.MaxLiftSteps);
        const auto Check = Service()->Preview(Eye, Direction, Turns, bMirror, bFree, Lift, Site, Plan, Request);
        const auto* Bag = View->Player->FindComponentByClass<UGHInventoryComponent>();
        const int32 Stone = Bag ? Bag->GetSnapshot().Quantity(Inventory::Stone) : 0;
        const bool bReady = Check == EPlacement::Ready;
        FString Problem;
        int32 Missing = 0, Injured = 0, StoneWalls = 0;
        const auto* Record = Service()->Sites().FindByPredicate([this](const auto& Value){ return Value.Id == Site; });
        const auto& Parts = Record && Record->Built.Num() > Plan.Built.Num() ? Record->Built : Plan.Built;
        for (int32 I = 0; I < Parts.Num(); ++I)
        {
            const auto& Part = Parts[I];
            const FPiece* Kept = Record ? Scene.GetHomePieces().FindByPredicate([&](const auto& P)
                { return P.Fixed() && P.Id == Part.Id; }) : nullptr;
            const bool bInjured = Kept && (Kept->JointDamageA || Kept->JointDamageB || !Kept->BrokenSupports.IsEmpty() ||
                (Kept->Kind == EPart::Foundation && Kept->Contacts != FPiece{}.Contacts));
            if (!Kept)
            {
                ++Missing;
                if (Part.bStone) ++StoneWalls;
            }
            if (bInjured) ++Injured;
            const bool bProblem = Plan.Problem == I + 1;
            if (bProblem) Problem = FString::Printf(TEXT("第 %d 层  #%d  槽 %d   ·   "), Part.Level + 1, I+1, Part.Slot);
            const bool bBlocked = bProblem || (!Plan.Problem && !Kept && !bReady);
            const FLinearColor Tint = bBlocked ? FLinearColor::Red : bInjured ? FLinearColor(FColor(255,140,24)) :
                Kept ? FLinearColor(.5f,.5f,.5f) : FLinearColor::Green;
            Preview.Add(Part, Tint);
        }
        if (!Parts.IsEmpty()) Preview.MarkOrigin(Parts[0].Floor);
        Preview.Show(*View->Camera.Get());
        if (Record)
        {
            const double Range = FVector::Distance(View->Walker->GetActorLocation(), Request.ExpectedFloor);
            Hint = FString::Printf(TEXT("原址锁定  %.1f m   ·   绿 缺 %d   灰 留 %d   橙 伤 %d   红 冲突"),
                Range/100., Missing, Parts.Num()-Missing-Injured, Injured);
        }
        else
        {
            Hint = Request.TargetId ? FString::Printf(TEXT("吸附 %d°   ·   Ctrl 暂停吸附"), (Turns%4)*90) :
                FString::Printf(TEXT("独立 %d°   ·   抬高 %d cm   ·   Alt + 滚轮调高"), Turns*15,
                    Lift*Settings.LiftStepCm);
            Hint += TEXT("   ·   滚轮旋转");
        }
        // 失败计划不保留可提交的增量。按冻结设计中的缺件显示清障后的预计石材。
        const int32 Cost = bReady ? Plan.Stone : StoneWalls * int32(Debug::Read(Scene.GetWorld(), EGHParam::StoneWallCost));
        Hint += FString::Printf(TEXT("   ·   石材 %d / %d\n%s%s"), Stone, Cost, *Problem,
            bReady ? TEXT("左键确认整批施工") : *PlacementMessage(Check).ToString());

        // 点击时重新求解。场景与私有版本变化后先展示新结果，不能收取上次预览未显示的费用。
        const bool bChanged = !Candidate || Candidate->BlueprintId != Request.BlueprintId ||
            Candidate->SiteRevision != Request.SiteRevision || Candidate->Revision != Request.Revision ||
            Candidate->TerrainRevision != Request.TerrainRevision || Candidate->PlacementRevision != Request.PlacementRevision ||
            Candidate->InventoryRevision != Request.InventoryRevision;
        Candidate = Request;
        if (!bClick || !bReady || Operation || View->PendingPlacement) return;
        if (bChanged)
        {
            Notice = TEXT("现场或费用已更新，请再次确认");
            return;
        }
        Operation = View->SubmitPlacement(Request);
        if (Operation)
        {
            Deadline = View->PlacementDeadline;
            Notice = TEXT("已提交，等待服务端回执");
            Hint.Reset();
            Preview.Clear();
        }
    }
}
