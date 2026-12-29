#include "Building/GHBlueprintSession.h"
#include "Building/GHBlueprintComponent.h"
#include "Building/GHBuildFocus.h"
#include "Debug/GHDebug.h"

namespace GH::Building
{
    bool FBlueprintSession::Register(UGHBlueprintComponent& Component, const FPlacementSequence& Sequence,
        const FBlueprintDesign& Design, EPrepare How)
    {
        // 快捷栏允许替换正在上传的组合。组件先校验并编码新设计，成功后才撤销上一笔上传。
        if (!CanRegister(Sequence,How == EPrepare::Replace) ||
            !Start(Component,Component.Register(Design),Design.Parts.Num(),0,How == EPrepare::AdjustPlate)) return false;
        Alignment.SetShape(Design.Parts);
        return true;
    }

    bool FBlueprintSession::RegisterRefit(UGHBlueprintComponent& Component, const FPlacementSequence& Sequence,
        const FBlueprintDesign& Design, const TArray<int32>& Ids, int32 BaseId)
    {
        return CanRegister(Sequence) && Start(Component,Component.RegisterRefit(Design,Ids,BaseId),0,BaseId);
    }

    bool FBlueprintSession::Start(UGHBlueprintComponent& Component, int32 Id, int32 Parts, int32 BaseId, bool bKeepAlignment)
    {
        if (!Id) return false;
        // 板件原地调整保留当前朝向、镜像及对齐方式。
        if (!bKeepAlignment) Alignment = {};
        Serial = Id;
        SetSize = Parts;
        RefitBase = BaseId;
        bRefitSent = false;
        bRegistering = true;
        Deadline = FPlatformTime::Seconds() + Debug::Read(Component.GetWorld(), EGHParam::BuildReply);
        ResetPlacement();
        return true;
    }

    void FBlueprintSession::Close(UGHBlueprintComponent* Component)
    {
        if (bRegistering && Component) Component->CancelUpload(Serial);
        Serial = SetSize = RefitBase = 0;
        bRegistering = bRefitSent = false;
        ResetPlacement();
    }

    void FBlueprintSession::Discard(FPlacementSequence& Sequence, FObjectKey Character)
    {
        if (Operation) Sequence.Discard(Operation,Character);
        Operation = 0;
    }

    bool FBlueprintSession::WaitingForUpload(const UGHBlueprintComponent* Component) const
    {
        return FPlatformTime::Seconds() < Deadline || (Component && Component->UploadActive(Serial));
    }

    bool FBlueprintSession::Reusable(const UGHBlueprintComponent& Component) const
    {
        if (!Serial) return false;
        if (Component.Completed() == Serial) return Component.Result() == EPlacement::Ready;
        return bRegistering && Component.Completed() < Serial && WaitingForUpload(&Component);
    }

    bool FBlueprintSession::CanPreview(const UGHBlueprintComponent& Component) const
    {
        return !Busy() && !bRefitSent && Reusable(Component);
    }

    int32 FBlueprintSession::Sets(const FConstructionPlan& Plan) const
    {
        // 复用件计入完整组数，只有新增件参与报价和损耗计算。
        return SetSize > 0 ? (Plan.Added.Num() + Plan.ReusedCount) / SetSize : 1;
    }

    FBlueprintSession::FUpdate FBlueprintSession::Poll(UGHBlueprintComponent* Component,
        const FPlacementSequence& Sequence, FObjectKey Character, bool bSceneAndBagReady)
    {
        if (bRegistering)
        {
            if (Component && Component->Completed() >= Serial)
            {
                bRegistering = false;
                return {EEvent::Registered,Component->Completed() == Serial ? Component->Result() : EPlacement::Stale};
            }
            if (WaitingForUpload(Component)) return {};
            if (Component) Component->CancelUpload(Serial);
            bRegistering = false;
            return {EEvent::Timeout};
        }
        if (!Operation) return {};
        using EStatus = FPlacementSequence::EStatus;
        const auto Status = Sequence.Status(Operation,Character);
        if (Status == EStatus::Waiting) return {};
        if (Status == EStatus::Querying) return {EEvent::Querying};
        const auto Result = Sequence.Result();
        // 零库存版本不阻塞其他工具，但成功提示须等本地背包和场景可用。
        if (Status == EStatus::Syncing || (Status == EStatus::Finished && Result == EPlacement::Ready && !bSceneAndBagReady))
            return {EEvent::Syncing,Result};

        Operation = 0;
        Invalidate();
        return {Status == EStatus::Replaced ? EEvent::Replaced : EEvent::Finished,Result};
    }

    static bool SameAssemblyAnchor(const FGHBuildRequest& A, const FGHBuildRequest& B)
    {
        return A.BlueprintId == B.BlueprintId && A.bMirror == B.bMirror && FPlacementSequence::SameAnchor(A,B);
    }

    void FBlueprintSession::Show(const FGHBuildRequest& Request, EPlacement Result)
    {
        Candidate = Request;
        bReady = Result == EPlacement::Ready;
    }

    bool FBlueprintSession::MatchesBase(const FGHBuildRequest& Request) const
    {
        return (!Footprint || SameAssemblyAnchor(*Footprint,Request)) && (!Anchor || SameAssemblyAnchor(*Anchor,Request)) &&
            (!RefitBase || Request.TargetId == RefitBase);
    }

    bool FBlueprintSession::MatchesPreview(const FGHBuildRequest& Request) const
    {
        // 终点必须与最后一次可施工报价相同，基准还须与起按时一致。
        return CanConfirm() && SameAssemblyAnchor(*Candidate,Request) && FPlacementSequence::SameBatch(*Candidate,Request) &&
            MatchesBase(Request);
    }

    bool FBlueprintSession::Lock(const FGHBuildRequest& ShownAtPress, FVector2D Point)
    {
        if (Anchor || Footprint || RefitBase || !MatchesPreview(ShownAtPress)) return false;
        Gesture.Begin(Point,*Candidate);
        Anchor = Candidate;
        return true;
    }

    bool FBlueprintSession::AdjustLayers(int32 Step)
    {
        if (!Footprint || Busy()) return false;
        Footprint->Layers = FMath::Clamp(Footprint->Layers+Step,1,Construction::MaxSide);
        Invalidate();
        return true;
    }

    void FBlueprintSession::ResetPlacement()
    {
        Anchor.Reset();
        Footprint.Reset();
        Invalidate();
    }

    FGHBuildRequest FBlueprintSession::Intent(FGuid Handle, FVector Eye, FVector Aim) const
    {
        // 按下锁基准，体积锁底面。每次都用当时的对齐方式重算，不能因临时按键改变接面。
        const auto& Base = Footprint ? Footprint : Anchor;
        FGHBuildRequest Input;
        Input.Action = EGHBuildAction::Blueprint;
        Input.BlueprintId = Handle;
        Input.Eye = Base ? Base->Eye : Eye;
        Input.Aim = Base ? Base->Aim : Aim;
        if (Footprint) Input.Drag = Footprint->Drag;
        else if (Anchor) Input.Drag = Gesture.Ray;
        Alignment.ApplyTo(Input, Base);
        Input.Pattern = Alignment.Mode();
        Input.Layers = Footprint ? Footprint->Layers : 1;
        return Input;
    }

    EPlacement FBlueprintSession::Preview(const UGHBlueprintComponent& Component, const FGHBuildRequest& Input,
        FBuildFocus& Focus, bool bSourceCurrent, FConstructionPlan& Plan, FGHBuildRequest& Request) const
    {
        auto Result = Component.Preview(Input.Eye,Input.Aim,Input.Turns,Input.bMirror,Plan,Request,Input.Drag,
            Input.Grip,Input.Twist,Input.Pattern,Input.Layers,Input.SnapTargets.X,nullptr,
            Anchor || Footprint ? nullptr : Alignment.Heading());
        if (!RefitBase) Focus.Update(Request,Result);
        else if (!bSourceCurrent) return EPlacement::Stale;
        return Result == EPlacement::Ready && !MatchesBase(Request) ? EPlacement::Stale : Result;
    }

    FBlueprintSession::EDecision FBlueprintSession::Resolve(const FGHBuildRequest& Request, EPlacement Result,
        bool bClick, FPlacementSequence& Sequence, AGHPlanetCharacter& Pawn)
    {
        // 点击时重新求解。场景或私有版本变化后先展示新结果，不收取上次预览未显示的费用。
        const bool bConfirm = bClick && Result == EPlacement::Ready && !Busy() && !bRefitSent && !Sequence.Pending();
        if (!bConfirm || !MatchesPreview(Request))
        {
            Show(Request,Result);
            return bConfirm ? EDecision::Changed : EDecision::Preview;
        }
        if (!Footprint && Request.Pattern == EGHBuildPattern::Volume && Request.Drag.Aim.IsNormalized())
        {
            Footprint = Request;
            return EDecision::VolumeLocked;
        }

        Operation = Sequence.Submit(Pawn,*Candidate);
        if (!Operation) return EDecision::Preview;
        bRefitSent = RefitBase != 0;
        ResetPlacement();
        return EDecision::Submitted;
    }
}
