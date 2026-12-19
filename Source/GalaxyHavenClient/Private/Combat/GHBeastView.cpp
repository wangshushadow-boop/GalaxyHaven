#include "Combat/GHBeastView.h"
#include "Combat/GHTrainingBeast.h"
#include "Components/DynamicMeshComponent.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Engine/World.h"
#include "Generators/SphereGenerator.h"
#include "Materials/MaterialInterface.h"

void UGHBeastView::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
    AGHTrainingBeast::Appeared.AddUObject(this, &UGHBeastView::Attach);
}

void UGHBeastView::Deinitialize()
{
    AGHTrainingBeast::Appeared.RemoveAll(this);
    for (auto& Model : Models)
        if (Model.Beast.IsValid()) Model.Beast->Strike.RemoveAll(this);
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
    using namespace UE::Geometry;
    auto& Model = Models.AddDefaulted_GetRef();
    Model.Beast = &Beast;
    Beast.Strike.AddUObject(this, &UGHBeastView::OnStrike, Model.Beast);

    // 无碰撞网格表现躯干、头部、能量脉冲和反击预警。顶点色按当地光照方向烘焙。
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
        Part->SetupAttachment(Beast.GetRootComponent());
        Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Part->SetCanEverAffectNavigation(false);
        Part->SetTangentsType(EDynamicMeshComponentTangentsMode::NoTangents);
        Part->SetMaterial(0, Material);
        Part->SetMesh(MoveTemp(Mesh));
        Part->RegisterComponent();
        Mesh = FDynamicMesh3();
        return Part;
    };

    const FColor Fur(45,100,98), Stripe(50,161,142), Dark(24,40,54), Gold(255,181,66), Ivory(252,236,195);
    Add({-15,0,-10}, {76,48,46}, Fur);
    Add({-64,0,-6}, {46,20,21}, Stripe, FRotator(-38,0,0));
    for (double S : {-1.,1.})
    {
        for (double X : {-57.,24.})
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
    Add({0,0,0}, {9,9,9}, Gold);
    Add({0,0,0}, {5,5,13}, Ivory);
    Model.Pulse = Finish();
    Model.Pulse->SetVisibility(false);
    const FColor Warning(255,92,31);
    Add({0,0,12}, {8,8,20}, Warning);
    Add({0,0,-20}, {7,7,7}, Gold);
    Model.Warning = Finish();
    Model.Warning->SetRelativeLocation(FVector(15,0,126));
    Model.Warning->SetVisibility(false);
}

void UGHBeastView::OnStrike(FVector PlayerPosition, bool bCounterattack, TWeakObjectPtr<AGHTrainingBeast> Beast)
{
    for (auto& Model : Models)
    {
        if (Model.Beast != Beast) continue;
        Model.Player = PlayerPosition;
        Model.LastStrike = GetWorld()->GetTimeSeconds();
        Model.bCounterattack = bCounterattack;
    }
}

void UGHBeastView::Tick(float DeltaTime)
{
    Super::Tick(DeltaTime);
    const double Now = GetWorld()->GetTimeSeconds();
    Models.RemoveAll([](const FModel& Model) { return !Model.Beast.IsValid(); });
    for (auto& Model : Models)
    {
        const double T = FMath::Clamp((Now - Model.LastStrike) / .24, 0., 1.);
        const bool bDown = Model.Beast->Health() <= 0;
        const EGHBeastPhase Phase = Model.Beast->Phase();
        const bool bWindup = Phase == EGHBeastPhase::Windup && !bDown;
        const double Crouch = bWindup ? 1. : Phase == EGHBeastPhase::Recover ? .35 : 0.;
        const double Lift = Phase == EGHBeastPhase::Alert ? 7. : 0.;
        const double Recoil = (Model.bCounterattack ? 1. : -1.) * FMath::Sin(UE_PI*T);
        const double Breath = 1.5 * FMath::Sin(3. * Now);
        Model.Body->SetRelativeScale3D(FVector(1.,1.,bDown ? .54 : 1. + Breath*.012 - .17*Crouch));
        Model.Body->SetRelativeLocation(FVector(4.*Recoil-7.*Crouch,0.,bDown ? -39. : -14.*Crouch));
        Model.Head->SetRelativeLocation(FVector(42.+13.*Recoil-9.*Crouch,0.,bDown ? -44. : 14.+Breath+Lift-25.*Crouch));
        Model.Head->SetRelativeRotation(FRotator(bDown ? -25. : Lift-10.*Recoil-18.*Crouch,0.,bDown ? 35. : 0.));
        Model.Warning->SetVisibility(bWindup);
        if (bWindup) Model.Warning->SetRelativeScale3D(FVector(1. + .17*FMath::Sin(20.*Now)));
        Model.Pulse->SetVisibility(T < 1.);
        if (T < 1.)
        {
            const FVector Target = Model.Beast->GetActorLocation();
            Model.Pulse->SetWorldLocation(FMath::Lerp(Model.Player, Target, Model.bCounterattack ? 1.-T : T));
        }
    }
}
