#include "Journey/GHCampView.h"
#include "Journey/GHJourney.h"
#include "Components/DynamicMeshComponent.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Materials/MaterialInterface.h"

void GH::Camp::DrawStation(AGHFieldStation& Station)
{
    using namespace UE::Geometry;
    // 营地只在到达、耗尽或刷新时更新网格。木料和矿锭的显隐对应公共库存。
    auto* Model = Station.FindComponentByClass<UDynamicMeshComponent>();
    if (!Model)
    {
        Model = NewObject<UDynamicMeshComponent>(&Station);
        Model->SetupAttachment(Station.GetRootComponent());
        Model->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Model->SetCanEverAffectNavigation(false);
        Model->SetTangentsType(EDynamicMeshComponentTangentsMode::NoTangents);
        Model->SetMaterial(0, LoadObject<UMaterialInterface>(nullptr,
            TEXT("/Engine/EngineDebugMaterials/VertexColorViewMode_ColorOnly.VertexColorViewMode_ColorOnly")));
        Model->RegisterComponent();
    }
    FDynamicMesh3 Mesh;
    Mesh.EnableAttributes();
    Mesh.Attributes()->EnablePrimaryColors();
    auto* Colors = Mesh.Attributes()->PrimaryColors();
    const auto Beam = [&](FVector Center, FVector Extent, FColor Tint, double Pitch = 0.)
    {
        const FQuat Rotation = FRotator(Pitch, 0, 0).Quaternion();
        for (int Axis = 0; Axis < 3; ++Axis)
        for (double Sign : {-1., 1.})
        {
            FVector N = FVector::ZeroVector, U = N, V = N;
            N[Axis] = Sign;
            U[(Axis+1)%3] = Sign;
            V[(Axis+2)%3] = 1;
            const FVector D = Rotation.RotateVector(N);
            const auto Lit = FLinearColor(Tint) * float(.75 + .21*D.Z + .14*D.X - .09*D.Y);
            const int32 Base = Mesh.VertexCount();
            for (auto Corner : {N-U-V, N-U+V, N+U+V, N+U-V})
            {
                Mesh.AppendVertex(Center + Rotation.RotateVector(Corner * Extent));
                Colors->AppendElement(FVector4f(Lit.R,Lit.G,Lit.B,1));
            }
            for (auto Face : {FIndex3i(Base,Base+1,Base+2), FIndex3i(Base,Base+2,Base+3)})
                Colors->SetTriangle(Mesh.AppendTriangle(Face), Face);
        }
    };

    const FColor Steel(48,65,74), Wood(196,126,68), Edge(247,181,74), Jade(35,134,123), Ice(162,235,237);
    for (int X : {-51, 51})
    for (int Y : {-26, 26}) Beam({double(X),double(Y),23},{6,6,42},Steel);
    Beam({0,0,61},{66,38,6},Wood);
    Beam({0,0,52},{63,36,4},Steel);
    if (Station.FloorId)
    {
        Beam({0,0,71},{64,33,4},Jade);
        Beam({0,0,84},{52,10,9},Wood);
        for (int Angle = 0; Angle < 180; Angle += 15)
            Beam({15,-11,90},{24,2,3},Ice, Angle);
        Beam({15,-14,90},{6,3,6},Edge);
    }
    else
    {
        for (double X : {-55.,55.}) Beam({X,27,115},{4,4,51},Steel);
        Beam({0,0,168},{76,46,5},Jade);
        Beam({0,-46,166},{76,3,6},Edge);
        Beam({0,26,135},{20,3,14},Steel);
        Beam({0,22,135},{8,2,8},Ice,45);
        if (Station.Wood)
            for (double Y : {-18.,0.,18.}) Beam({-31,Y,75},{27,7,7},Wood);
        if (Station.Metal)
            for (double Y : {-12.,12.}) Beam({33,Y,76},{16,9,8},Ice,10);
    }
    Model->SetMesh(MoveTemp(Mesh));
}
