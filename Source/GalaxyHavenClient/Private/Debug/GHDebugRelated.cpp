#include "Debug/GHDebugRelated.h"
#include "Action/GHActions.h"
#include "Rendering/DrawElements.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/Text/STextBlock.h"
#include <limits>

namespace GH::Debug
{
    FRelated Related(const FString& Domain,TFunctionRef<double(P)> V)
    {
        FRelated Model;
        auto& Points=Model.Points;
        const auto Add=[&](double X,double Y){ Points.Emplace(float(X),float(Y)); };
        if (Domain==TEXT("Camera"))
        {
            Model.Title=TEXT("相机定位  ·  厘米");
            Model.Keys={P::CameraArm,P::Shoulder,P::CameraHeight};
            Model.Summary=FString::Printf(TEXT("瞄准臂长 %.1f　肩位 %+.1f　目标高度 %+.1f。最终镜位还受瞄准过渡与碰撞限制。"),
                V(P::CameraArm),V(P::Shoulder),V(P::CameraHeight));
        }
        else if (Domain==TEXT("Presentation"))
        {
            Model.Title=TEXT("本机动作  ·  战斗与弓箭 / 工具与搬运 / 采集生产");
            Model.Keys={P::AnimStrikeBlendMs,P::AnimStrikePeak,P::AnimGuardRaiseMs,P::AnimCorrectionMs,
                P::AnimReactMs,P::AnimReactWeight,P::AnimWorkBlendIn,P::AnimMineBlendOut,P::AnimMineRate,
                P::AnimToolIKWeight,P::AnimCarrySpeed,P::AnimLegFadeStart,P::AnimLegFadeEnd,
                P::AnimPickupMs,P::AnimPlaceMs,P::AnimOperateMs,P::AnimStationLoopMs,
                P::BowGripY,P::BowGripZ,P::BowPull,P::BowAimInterp,P::BowRecoveryMs,
                P::BowRaise,P::BowSnap,P::BowOpen,P::BowTurn,P::BowReach,P::BowHitMs};
            const double Start=V(P::AnimLegFadeStart), End=V(P::AnimLegFadeEnd);
            Model.Valid=Start<End;
            Model.Summary=FString::Printf(TEXT("起拳 %.0f ms，峰值 %.0f%%。拾放腿部随速度 %.0f 至 %.0f cm/s 逐渐退回步态。")
                TEXT("拾取 / 放置 / 开工 %.0f / %.0f / %.0f ms。当前动作保留起始时长，握持权重可实时调整。"),
                V(P::AnimStrikeBlendMs),100*V(P::AnimStrikePeak),Start,End,
                V(P::AnimPickupMs),V(P::AnimPlaceMs),V(P::AnimOperateMs));
        }
        else if (Domain==TEXT("Placement"))
        {
            Model.Title=TEXT("吸附保持区间  ·  厘米");
            Model.Keys={P::SnapEnter,P::SnapExit};
            const double Start=V(P::SnapEnter), End=V(P::SnapExit);
            Model.Valid=Start<=End;
            Model.Summary=FString::Printf(TEXT("偏离 ≤ %.1f cm 时进入，> %.1f cm 时脱离。保持区间 %.1f cm。"),Start,End,End-Start);
        }
        else if (Domain==TEXT("Combat"))
        {
            Model.Title=TEXT("练习专用  ·  双段攻击命中窗口");
            Model.Keys={P::MultiHitDurationMs,P::FirstStartMs,P::FirstEndMs,P::SecondStartMs,P::SecondEndMs,P::MultiHitEvadeMs};
            const double Duration=V(P::MultiHitDurationMs), A=V(P::FirstStartMs), B=V(P::FirstEndMs);
            const double C=V(P::SecondStartMs), D=V(P::SecondEndMs);
            Model.Valid=A<B && B<=C && C<D && D<=Duration && V(P::MultiHitEvadeMs)<Duration;
            if (Model.Valid)
            {
                Add(0,0); Add(A/Duration,0); Add(A/Duration,1); Add(B/Duration,1); Add(B/Duration,0);
                Add(C/Duration,0); Add(C/Duration,1); Add(D/Duration,1); Add(D/Duration,0); Add(1,0);
            }
            Model.Summary=FString::Printf(TEXT("[%.0f, %.0f) 和 [%.0f, %.0f) ms　总时长 %.0f ms　%.0f ms 后可闪避"),
                A,B,C,D,Duration,V(P::MultiHitEvadeMs));
        }
        else if (Domain==TEXT("Movement"))
        {
            Model.Title=TEXT("翻滚速度  ·  随动作进度变化");
            Model.Keys={P::MoveRollMs,P::MoveRollBase,P::MoveRollPeak};
            const double Base=V(P::MoveRollBase), Peak=V(P::MoveRollPeak), Duration=V(P::MoveRollMs);
            const double Top=Base+Peak;
            for (int32 I=0; I<=64; ++I)
            {
                const double T=I/64.;
                Add(T,Top>0 ? (Base+Peak*FMath::Sin(UE_DOUBLE_PI*T))/Top : 0.);
            }
            Model.Summary=FString::Printf(TEXT("0 至 %.0f ms　峰值 %.1f cm/s　无碰撞理论位移 %.1f cm"),
                Duration,Top,(Base+2.*Peak/UE_DOUBLE_PI)*Duration/1000.);
        }
        else if (Domain==TEXT("Archery"))
        {
            Model.Title=TEXT("弓箭蓄力  ·  从按下到拉满");
            Model.Keys={P::BowPower,P::BowBonus,P::BowDrawMs,P::BowHoldMs,P::BowIntervalMs,P::BowSpeed,P::BowRange};
            const double Base=V(P::BowPower), Bonus=V(P::BowBonus), Speed=V(P::BowSpeed);
            Model.Valid=Base>0 && Bonus>=0 && Speed>0;
            if (Model.Valid)
            {
                for (int32 I=0; I<=100; ++I)
                    Add(I/100.,(Base+FMath::RoundToInt(Bonus*I/100.))/(Base+Bonus));
                Model.Summary=FString::Printf(TEXT("点射 %.0f 点，%.0f ms 拉满至 %.0f 点。最多保持 %.0f ms，射击间隔 %.0f ms，飞至射程末端需 %.2f 秒。"),
                    Base,V(P::BowDrawMs),Base+Bonus,V(P::BowHoldMs),V(P::BowIntervalMs),V(P::BowRange)/Speed);
            }
        }
        else if (Domain==TEXT("Melee"))
        {
            Model.Title=TEXT("空手三连与持剑四连  ·  曲线从轻蓄到超时前");
            Model.Keys={P::FirstPower,P::SecondPower,P::ThirdPower,P::BufferMs,P::ComboOpenMs,P::ComboCloseMs,
                P::StrikeMs,P::StrikeEvadeMs,P::HeavyDurationMs,P::HeavyEvadeMs,
                P::LightMs,P::HeavyMs,P::FullMs,P::TimeoutMs,P::ChargePower,P::ChargeStepMs,
                P::TapContactBeginMs,P::TapContactEndMs,P::ThirdContactBeginMs,P::ThirdContactEndMs,
                P::LightContactBeginMs,P::LightContactEndMs,P::HeavyContactBeginMs,P::HeavyContactEndMs,
                P::FullContactBeginMs,P::FullContactEndMs,P::SwordOffsetMs,P::SwordReachCm,P::FistReachCm};
            FGHPressRules Rules;
            Rules.Timing.LightMs=int32(V(P::LightMs));
            Rules.Timing.HeavyMs=int32(V(P::HeavyMs));
            Rules.Timing.FullMs=int32(V(P::FullMs));
            Rules.Timing.TimeoutMs=int32(V(P::TimeoutMs));
            Rules.ChargePower=int32(V(P::ChargePower));
            Rules.ChargeStepMs=int32(V(P::ChargeStepMs));
            const auto& T=Rules.Timing;
            Model.Valid=Rules.ChargeStepMs>0 && T.LightMs<T.HeavyMs && T.HeavyMs<T.FullMs && T.FullMs<T.TimeoutMs &&
                V(P::ComboOpenMs)<V(P::StrikeMs) && V(P::StrikeMs)<=V(P::ComboCloseMs) &&
                V(P::StrikeEvadeMs)<V(P::StrikeMs) && V(P::HeavyEvadeMs)<V(P::HeavyDurationMs);
            const double Offset=V(P::SwordOffsetMs);
            FString Times;
            const auto Window=[&](const TCHAR* Name,P Begin,P End,P Limit)
            {
                Model.Valid &= V(Begin)+FMath::Min(0.,Offset)>0 && V(Begin)<V(End) &&
                    V(End)+FMath::Max(0.,Offset)<=V(Limit);
                Times+=FString::Printf(TEXT("\n%s    拳 [%.0f, %.0f)   剑 [%.0f, %.0f) ms"),Name,
                    V(Begin),V(End),V(Begin)+Offset,V(End)+Offset);
            };
            Window(TEXT("普攻"),P::TapContactBeginMs,P::TapContactEndMs,P::ComboOpenMs);
            Window(TEXT("末击"),P::ThirdContactBeginMs,P::ThirdContactEndMs,P::ComboOpenMs);
            Window(TEXT("轻蓄"),P::LightContactBeginMs,P::LightContactEndMs,P::HeavyDurationMs);
            Window(TEXT("重击"),P::HeavyContactBeginMs,P::HeavyContactEndMs,P::HeavyDurationMs);
            Window(TEXT("满蓄"),P::FullContactBeginMs,P::FullContactEndMs,P::HeavyDurationMs);
            if (Model.Valid)
            {
                const int32 Maximum=Rules.Power(T.FullMs);
                for (int32 I=0; I<=100; ++I)
                {
                    const int32 Ms=T.LightMs+(T.TimeoutMs-1-T.LightMs)*I/100;
                    Add(I/100.,double(Rules.Power(Ms))/Maximum);
                }
                Model.Summary=FString::Printf(TEXT("首击 / 中段 / 末击 %.0f / %.0f / %.0f 点（剑有两次中段）\n")
                    TEXT("轻击接段 [%.0f, %.0f) ms　缓存 %.0f ms\n")
                    TEXT("轻蓄 %d ms  %d 点　重击 %d ms  %d 点　满蓄 %d ms  %d 点　按住保持（曲线至 %d ms）"),
                    V(P::FirstPower),V(P::SecondPower),V(P::ThirdPower),V(P::ComboOpenMs),V(P::ComboCloseMs),V(P::BufferMs),
                    T.LightMs,Rules.Power(T.LightMs),T.HeavyMs,Rules.Power(T.HeavyMs),T.FullMs,Maximum,T.TimeoutMs);
                Model.Summary+=Times+FString::Printf(TEXT("\n触及表面    拳 %.0f cm    剑 %.0f cm"),
                    V(P::FistReachCm),V(P::SwordReachCm));
            }
        }
        else if (Domain==TEXT("Loot"))
        {
            Model.Title=TEXT("掉落分布  ·  固定三档权重");
            Model.Keys={P::LootOne,P::LootTwo,P::LootThree};
            const double A=V(P::LootOne), B=V(P::LootTwo), C=V(P::LootThree);
            const double Sum=A+B+C;
            Model.Valid=Sum>0;
            if (Model.Valid)
                Model.Summary=FString::Printf(TEXT("一份 %.1f%%　两份 %.1f%%　三份 %.1f%%　平均 %.2f 份"),
                    100.*A/Sum,100.*B/Sum,100.*C/Sum,(A+2*B+3*C)/Sum);
        }
        else if (Domain==TEXT("BuildInput"))
        {
            Model.Title=TEXT("连放输入  ·  本机手感");
            Model.Keys={P::BuildRepeat,P::BuildReply,P::BuildPixels,P::BuildGround};
            Model.Summary=FString::Printf(TEXT("每秒最多 %.2f 次　回执超时 %.2f s　光标 %.1f px　地面 %.1f cm"),
                1./V(P::BuildRepeat),V(P::BuildReply),V(P::BuildPixels),V(P::BuildGround));
        }
        if (!Model.Valid) Model.Summary=TEXT("关联值不符合规则，请核对时段顺序、阈值或总权重。");
        return Model;
    }

    class SCurve final : public SLeafWidget
    {
    public:
        SLATE_BEGIN_ARGS(SCurve) {}
        SLATE_END_ARGS()
        void Construct(const FArguments&, TFunction<FRelated()> Preview) { Model=MoveTemp(Preview); }
        FVector2D ComputeDesiredSize(float) const override { return FVector2D(100,54); }
        int32 OnPaint(const FPaintArgs&,const FGeometry& Area,const FSlateRect&,FSlateWindowElementList& List,
            int32 LayerId,const FWidgetStyle&,bool) const override
        {
            auto Points=Model().Points;
            if (Points.Num()<2) return LayerId;
            const auto Size=Area.GetLocalSize();
            for (auto& Point : Points)
            {
                Point.X *= float(Size.X);
                Point.Y = 4.f+(1.f-Point.Y)*(float(Size.Y)-8.f);
            }
            FSlateDrawElement::MakeLines(List,LayerId,Area.ToPaintGeometry(),MoveTemp(Points),
                ESlateDrawEffect::None,FLinearColor(.24f,.88f,.76f),true,2.f);
            return LayerId;
        }
    private:
        TFunction<FRelated()> Model;
    };

    TSharedRef<SWidget> RelatedEditor(const FString& Domain,TFunction<double(P)> ReadValue,
        TFunction<void(P,double)> EditValue)
    {
        const auto Model=[Domain,ReadValue]{ return Related(Domain,ReadValue); };
        const auto Description=Model();
        const auto Fields=SNew(SWrapBox).UseAllottedSize(true);
        for (const auto Id : Description.Keys)
        {
            const auto D=Def(Id);
            Fields->AddSlot().Padding(0,5,10,4)
            [
                SNew(SBox).WidthOverride(115)
                [
                    SNew(SVerticalBox)
                    + SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Text(FText::FromString(D.Label))]
                    + SVerticalBox::Slot().AutoHeight()
                    [
                        SNew(SEditableTextBox).ToolTipText(FText::FromString(D.Key))
                        .Text_Lambda([ReadValue,Id]{ return FText::FromString(FString::Printf(TEXT("%.10g"),ReadValue(Id))); })
                        .OnTextCommitted_Lambda([EditValue,Id](const FText& Text,ETextCommit::Type Commit)
                        {
                            if (Commit==ETextCommit::OnCleared) return;
                            double N=0;
                            const auto Input=Text.ToString().TrimStartAndEnd();
                            if (!Input.IsNumeric() || !LexTryParseString(N,*Input) || !FMath::IsFinite(N))
                                EditValue(Id,std::numeric_limits<double>::quiet_NaN());
                            else EditValue(Id,N);
                        })
                    ]
                ]
            ];
        }
        auto Box=SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Text(FText::FromString(Description.Title+TEXT("     /     生效条件见下方各项")))]
            + SVerticalBox::Slot().AutoHeight()[Fields];
        if (Domain==TEXT("Combat") || Domain==TEXT("Movement") || Domain==TEXT("Melee"))
            Box->AddSlot().AutoHeight()[SNew(SCurve,Model)];
        Box->AddSlot().AutoHeight()[SNew(STextBlock).AutoWrapText(true).ColorAndOpacity(FLinearColor(.68f,.84f,.94f))
            .Text_Lambda([Model]{ return FText::FromString(Model().Summary); })];
        return SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
            .BorderBackgroundColor(FLinearColor(.026f,.1f,.14f)).Padding(10)[Box];
    }
}
