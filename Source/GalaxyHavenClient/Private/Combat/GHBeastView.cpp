#include "Combat/GHBeastView.h"
#include "Combat/GHImpactRouter.h"
#include "Debug/GHDebug.h"
#include "Combat/GHTrainingBeast.h"
#include "Components/DynamicMeshComponent.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Engine/World.h"
#include "Generators/SphereGenerator.h"
#include "Materials/MaterialInterface.h"
#include "Planet/GHWildBeast.h"

void UGHBeastView::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
    if (auto* Router = Collection.InitializeDependency<UGHImpactRouter>())
        Router->OnTargetReaction.AddUObject(this, &UGHBeastView::React);
    AGHTrainingBeast::Appeared.AddUObject(this, &UGHBeastView::Attach);
    AGHWildBeast::Appeared.AddUObject(this, &UGHBeastView::AttachWild);
}

void UGHBeastView::Deinitialize()
{
    if (auto* Router = GetWorld()->GetSubsystem<UGHImpactRouter>()) Router->OnTargetReaction.RemoveAll(this);
    AGHTrainingBeast::Appeared.RemoveAll(this);
    AGHWildBeast::Appeared.RemoveAll(this);
    Models.Reset();
    Super::Deinitialize();
}

TStatId UGHBeastView::GetStatId() const
{
    RETURN_QUICK_DECLARE_CYCLE_STAT(UGHBeastView, STATGROUP_Tickables);
}

void UGHBeastView::Attach(AGHTrainingBeast& Beast)
{
    if (GetWorld() != Beast.GetWorld()) return;
    auto& Model = Models.AddDefaulted_GetRef();
    Model.Beast = &Beast;
    Model.Volley = Beast.Counterattacks();
    Build(Model, Beast, Beast.GetRootComponent());
}

void UGHBeastView::AttachWild(AGHWildBeast& Beast)
{
    if (GetWorld() != Beast.GetWorld()) return;
    auto& Model = Models.AddDefaulted_GetRef();
    Model.Wild = &Beast;
    // 保持复制根节点的权威姿态，只对绝对坐标下的模型插值。
    auto* Pivot = NewObject<USceneComponent>(&Beast);
    Pivot->SetupAttachment(Beast.GetRootComponent());
    Pivot->SetAbsolute(true, true, false);
    Pivot->SetWorldTransform(Beast.GetActorTransform());
    Pivot->RegisterComponent();
    Model.Pivot = Pivot;
    Build(Model, Beast, Pivot);
}

void UGHBeastView::Build(FModel& Model, AActor& Beast, USceneComponent* Parent)
{
    using namespace UE::Geometry;
    const bool bWild = Model.Wild.IsValid();

    // 无碰撞网格表现躯干、头部和反击预警。顶点色按当地光照方向烘焙。
    auto* Material = LoadObject<UMaterialInterface>(nullptr,
        TEXT("/Engine/EngineDebugMaterials/VertexColorViewMode_ColorOnly.VertexColorViewMode_ColorOnly"));
    FSphereGenerator Sphere;
    Sphere.NumPhi = 8;
    Sphere.NumTheta = 12;
    Sphere.Radius = 1;
    Sphere.Generate();
    const FDynamicMesh3 Unit(&Sphere);
    FDynamicMesh3 Mesh;
    const auto Add = [&](FVector Center, FVector Radius, FColor Tint, FRotator Turn = FRotator::ZeroRotator)
    {
        if (!Mesh.HasAttributes())
        {
            Mesh.EnableAttributes();
            Mesh.Attributes()->EnablePrimaryColors();
        }
        auto* Colors = Mesh.Attributes()->PrimaryColors();
        const int32 Base = Mesh.VertexCount();
        for (int32 Index : Unit.VertexIndicesItr())
        {
            const FVector P = Unit.GetVertex(Index);
            Mesh.AppendVertex(Center + Turn.RotateVector(P * Radius));
            const FVector N = Turn.RotateVector(P / Radius).GetSafeNormal();
            const FLinearColor C = FLinearColor(Tint) * float(.72 + .29*N.Z + .12*N.X - .12*N.Y);
            Colors->AppendElement(FVector4f(C.R,C.G,C.B,1));
        }
        for (int32 Index : Unit.TriangleIndicesItr())
        {
            const auto T = Unit.GetTriangle(Index);
            const FIndex3i Tri(Base + T.A, Base + T.B, Base + T.C);
            Colors->SetTriangle(Mesh.AppendTriangle(Tri), Tri);
        }
    };
    const auto Finish = [&]()
    {
        auto* Part = NewObject<UDynamicMeshComponent>(&Beast);
        Part->SetupAttachment(Parent);
        Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Part->SetCanEverAffectNavigation(false);
        Part->SetTangentsType(EDynamicMeshComponentTangentsMode::NoTangents);
        Part->SetMaterial(0, Material);
        Part->SetMesh(MoveTemp(Mesh));
        Part->RegisterComponent();
        Mesh = FDynamicMesh3();
        return Part;
    };

    const FColor Fur = bWild ? FColor(148,68,45) : FColor(45,100,98);
    const FColor Stripe = bWild ? FColor(235,142,57) : FColor(50,161,142);
    const FColor Dark(24,40,54), Gold(255,181,66), Ivory(252,236,195);
    Add({-15,0,-10}, {76,48,46}, Fur);
    Add({-64,0,-6}, {46,20,21}, Stripe, FRotator(-38,0,0));
    for (double S : {-1.,1.})
    {
        if (!bWild) for (double X : {-57.,24.})
        {
            Add({X,S*25,-46}, {19,17,31}, Fur);
            Add({X+2,S*25,-73}, {18,16,12}, Dark);
        }
        for (int32 I = 0; I < 3; ++I)
            Add({-54.+I*24,S*28.,17.}, {16,14,28}, Stripe, FRotator(-25,0,S*34));
    }
    Model.Body = Finish();
    Add({0,0,0}, {43,48,40}, Stripe);
    Add({34,0,-12}, {22,33,18}, Ivory);
    Add({51,0,-6}, {11,18,10}, Dark);
    for (double S : {-1.,1.})
    {
        Add({-15,S*31,34}, {13,14,27}, Dark, FRotator(-32,0,S*28));
        Add({1,S*19,41}, {8,8,26}, Gold, FRotator(-23,0,S*20));
        Add({33,S*24,6}, {10,11,12}, Dark);
        Add({40,S*24,7}, {4,6,8}, Gold);
        Add({42,S*22,10}, {2,3,3}, Ivory);
        Add({37,S*29,-10}, {5,6,15}, Ivory, FRotator(19,0,S*12));
    }
    Model.Head = Finish();
    if (bWild)
    {
        for (int32 I = 0; I < 4; ++I)
        {
            Add({0,0,-22}, {19,17,31}, Fur);
            Add({2,0,-49}, {18,16,12}, Dark);
            Model.Legs[I] = Finish();
            Model.Legs[I]->SetRelativeLocation(FVector(I < 2 ? -57. : 24., I % 2 ? 25. : -25., -24.));
        }
        Model.Head->SetRelativeLocation(FVector(42,0,14));
        return;
    }
    const FColor Warning(255,92,31);
    Add({0,0,12}, {8,8,20}, Warning);
    Add({0,0,-20}, {7,7,7}, Gold);
    Model.Warning = Finish();
    Model.Warning->SetRelativeLocation(FVector(15,0,126));
    Model.Warning->SetVisibility(false);
}

double UGHBeastView::FModel::Reaction(double Now, int32 Current, bool bDown, double& Height) const
{
    Height = 0.;
    if (bDown || Encounter!=Current || Duration<=0) return 0.;
    const double T = FMath::Clamp((Now-Start-Hold)/Duration,0.,1.);
    Height = Lift*4.*T*(1.-T);
    // 远程命中先明显偏身，再带一点反向回摆。起势由命中回执触发，不依赖移动同步。
    if (bRanged) return (1.-FMath::SmoothStep(0.,.72,T)) - .12*FMath::Sin(UE_PI*FMath::Clamp((T-.52)/.48,0.,1.));
    return FMath::Square(1.-T);
}

void UGHBeastView::React(AActor& Actor, const FGHTargetReaction& Hit)
{
    const auto* Target = Cast<AGHBeast>(&Actor);
    if (!Target) return;
    const auto& Beast = *Target;
    const double Now = GetWorld()->GetTimeSeconds();
    for (auto& Model : Models)
    {
        if (Model.Beast.Get()!=&Beast && Model.Wild.Get()!=&Beast) continue;
        double Height;
        const double Previous = Model.Reaction(Now,Beast.Encounter(),false,Height);
        const float Limit = float(GH::Debug::Read(GetWorld(),EGHParam::FlinchDeg));
        Model.Angle = FMath::Min(Limit,FMath::Max(Limit*Hit.Strength,float(Model.Angle*Previous)));
        Model.Away = -Beast.GetActorQuat().UnrotateVector(Hit.Normal).GetSafeNormal2D();
        if (Hit.bRanged && Model.Away.IsNearlyZero()) Model.Away.X = -1.;
        Model.bRanged = Hit.bRanged;
        Model.Lift = Hit.bLift && Model.Wild.IsValid() ? float(GH::Debug::Read(GetWorld(),EGHParam::LiftCm)) : 0.f;
        Model.Encounter = Beast.Encounter();
        Model.Start = Now-Hit.Late;
        Model.Hold = Hit.Hold;
        Model.Duration = Hit.Duration;
        return;
    }
}

void UGHBeastView::AnimateWild(FModel& Model, float DeltaTime)
{
    const FTransform Target = Model.Wild->GetActorTransform();
    const FTransform Old = Model.Pivot->GetComponentTransform();
    if (FVector::DistSquared(Old.GetLocation(), Target.GetLocation()) > FMath::Square(200.))
    {
        Model.Pivot->SetWorldTransform(Target);
        return;
    }
    FTransform Pose;
    Pose.Blend(Old, Target, 1. - FMath::Exp(-10. * DeltaTime));
    Model.Pivot->SetWorldTransform(Pose);
    // 按实际显示的行程摆腿，停步时四脚归位。对角腿同相。
    const double Travel = FVector::VectorPlaneProject(Pose.GetLocation()-Old.GetLocation(), Model.Wild->GetActorUpVector()).Size();
    const double Weight = FMath::Clamp(Travel / FMath::Max(DeltaTime * 90., .001), 0., 1.);
    Model.Gait += Travel * UE_TWO_PI / 115.;
    const double Now = GetWorld()->GetTimeSeconds();
    const auto Phase = Model.Wild->Phase();
    const bool bDown = !Model.Wild->Health();
    if (Model.bWindingUp && Phase == EGHWildPhase::Recover) Model.BiteStart = Now;
    Model.bWindingUp = Phase == EGHWildPhase::Windup;
    const double Bite = FMath::Sin(UE_PI * FMath::Clamp((Now - Model.BiteStart) / .32, 0., 1.));
    double Lift;
    const double Flinch = Model.Angle * Model.Reaction(Now,Model.Wild->Encounter(),bDown,Lift);
    const FVector Lean = Model.Away*Flinch*(Model.bRanged ? 1.05 : .6);
    const double Crouch = Model.bWindingUp ? 1. : 0.;
    const double Bounce = Weight * 2.5 * FMath::Abs(FMath::Sin(Model.Gait)) - Crouch * 13.;
    const double Lunge = 24. * Bite - 6. * Crouch;
    Model.Body->SetRelativeRotation(FRotator(-Model.Away.X*Flinch,0.,Model.Away.Y*Flinch));
    Model.Body->SetRelativeLocation(bDown ? FVector(0,0,-46) : FVector(Lunge, 0, Bounce + Lift)+Lean);
    Model.Body->SetRelativeScale3D(FVector(1., 1., bDown ? .53 : 1. - .12 * Crouch));
    Model.Head->SetRelativeLocation(bDown ? FVector(42,0,-40) : FVector(42 + Lunge * 1.6, 0, 14 + Bounce * 1.4 + Lift)+Lean*1.4);
    Model.Head->SetRelativeRotation(bDown ? FRotator(-22.,0.,42.) :
        FRotator((Model.bRanged ? -Model.Away.X : 1.)*Flinch - 24.*Crouch + 12.*Bite,
            Model.bRanged ? Model.Away.Y*Flinch : 0.,Model.Away.Y*Flinch));
    for (int32 I = 0; I < 4; ++I)
    {
        const double Side = (I == 0 || I == 3) ? 1. : -1.;
        Model.Legs[I]->SetVisibility(!bDown);
        Model.Legs[I]->SetRelativeLocation(FVector(I<2 ? -57. : 24., I%2 ? 25. : -25.,-24.+Lift));
        Model.Legs[I]->SetRelativeRotation(FRotator(Side * Weight * 24. * FMath::Sin(Model.Gait), 0., 0.));
    }
}

void UGHBeastView::Tick(float DeltaTime)
{
    Super::Tick(DeltaTime);
    const double Now = GetWorld()->GetTimeSeconds();
    Models.RemoveAll([](const FModel& Model) { return !Model.Beast.IsValid() && !Model.Wild.IsValid(); });
    for (auto& Model : Models)
    {
        if (Model.Wild.IsValid())
        {
            AnimateWild(Model, DeltaTime);
            continue;
        }
        // 出牙按反击轮次表现，不视为命中。受击只来自去重后的权威结果。
        if (Model.Volley!=Model.Beast->Counterattacks())
        {
            Model.Volley = Model.Beast->Counterattacks();
            Model.BiteStart = Now;
        }
        const double T = FMath::Clamp((Now - Model.BiteStart) / .24, 0., 1.);
        const bool bDown = Model.Beast->Health() <= 0;
        const EGHBeastPhase Phase = Model.Beast->Phase();
        const bool bWindup = Phase == EGHBeastPhase::Windup && !bDown;
        const double Crouch = bWindup ? 1. : Phase == EGHBeastPhase::Recover ? .35 : 0.;
        const double Lift = Phase == EGHBeastPhase::Alert ? 7. : 0.;
        double Ignore;
        const double Flinch = Model.Angle * Model.Reaction(Now,Model.Beast->Encounter(),bDown,Ignore);
        const FVector Lean = Model.Away*Flinch*(Model.bRanged ? 1.2 : .65);
        const double Recoil = bDown ? 0. : FMath::Sin(UE_PI*T);
        Model.Body->SetRelativeRotation(FRotator(-Model.Away.X*Flinch,0.,Model.Away.Y*Flinch));
        const double Breath = 1.5 * FMath::Sin(3. * Now);
        Model.Body->SetRelativeScale3D(FVector(1.,1.,bDown ? .54 : 1. + Breath*.012 - .17*Crouch));
        Model.Body->SetRelativeLocation(FVector(4.*Recoil-7.*Crouch,0.,bDown ? -39. : -14.*Crouch)+Lean);
        Model.Head->SetRelativeLocation(FVector(42.+13.*Recoil-9.*Crouch,0.,bDown ? -44. : 14.+Breath+Lift-25.*Crouch)+Lean*1.4);
        Model.Head->SetRelativeRotation(FRotator(bDown ? -25. : Lift-10.*Recoil-18.*Crouch+
            (Model.bRanged ? -Model.Away.X : 1.)*Flinch,Model.bRanged ? Model.Away.Y*Flinch : 0.,
            bDown ? 35. : Model.Away.Y*Flinch));
        Model.Warning->SetVisibility(bWindup);
        if (bWindup) Model.Warning->SetRelativeScale3D(FVector(1. + .17*FMath::Sin(20.*Now)));
    }
}
