#pragma once

#include "Components/DynamicMeshComponent.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"

namespace GH::Visual
{
    inline UMaterialInterface* VertexMaterial()
    {
        return LoadObject<UMaterialInterface>(nullptr,
            TEXT("/Engine/EngineDebugMaterials/VertexColorViewMode_ColorOnly.VertexColorViewMode_ColorOnly"));
    }

    // 外观只由客户端注册。挂接、阴影和生命周期由各自的表现模块决定。
    inline UDynamicMeshComponent* NewMesh(AActor& Owner, UMaterialInterface* Material, EObjectFlags Flags = RF_NoFlags)
    {
        auto* Part = NewObject<UDynamicMeshComponent>(&Owner, NAME_None, Flags);
        Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Part->SetCanEverAffectNavigation(false);
        Part->SetTangentsType(EDynamicMeshComponentTangentsMode::NoTangents);
        Part->SetMaterial(0, Material);
        return Part;
    }

    inline UDynamicMeshComponent* NewScenery(AActor& Owner, UMaterialInterface* Material, EObjectFlags Flags = RF_NoFlags)
    {
        auto* Part = NewMesh(Owner, Material, Flags);
        Part->SetGenerateOverlapEvents(false);
        Part->SetDeferredCollisionUpdatesEnabled(true, false);
        Part->SetCastShadow(false);
        return Part;
    }

    // 连续追加的显示网格每个顶点对应一个颜色元素，三角形共用同一组下标。
    struct FColoredMesh
    {
        UE::Geometry::FDynamicMesh3& Mesh;

        explicit FColoredMesh(UE::Geometry::FDynamicMesh3& InMesh) : Mesh(InMesh)
        {
            if (!Mesh.HasAttributes()) Mesh.EnableAttributes();
            if (!Mesh.Attributes()->HasPrimaryColors()) Mesh.Attributes()->EnablePrimaryColors();
        }

        int32 Vertex(FVector Point, FVector4f Color)
        {
            const int32 Id = Mesh.AppendVertex(Point);
            Mesh.Attributes()->PrimaryColors()->AppendElement(Color);
            return Id;
        }

        int32 Vertex(FVector Point, FLinearColor Color)
        {
            return Vertex(Point, FVector4f(Color.R, Color.G, Color.B, 1));
        }

        int32 Face(UE::Geometry::FIndex3i Indices)
        {
            const int32 Id = Mesh.AppendTriangle(Indices);
            if (Id >= 0) Mesh.Attributes()->PrimaryColors()->SetTriangle(Id, Indices);
            return Id;
        }

        int32 Face(int32 A, int32 B, int32 C) { return Face(UE::Geometry::FIndex3i(A,B,C)); }

        void Quad(FVector A, FVector B, FVector C, FVector D, FLinearColor Tint)
        {
            const int32 I = Mesh.VertexCount();
            for (const FVector& Point : {A,B,C,D}) Vertex(Point, Tint);
            Face(I,I+1,I+2);
            Face(I,I+2,I+3);
        }
    };

    // 端面方向由模型给定，工具与载具各自保留原光照和截面朝向。
    inline void Prism(FVector A, FVector B, FVector Y, FVector Z, double Scale, auto Quad)
    {
        const FVector Corners[] = {-Y-Z,Y-Z,Y+Z,-Y+Z};
        for (int32 I = 0; I < 4; ++I)
        {
            const FVector L = Corners[I], R = Corners[(I+1)%4];
            Quad(A+L,B+L*Scale,B+R*Scale,A+R);
        }
        Quad(A-Y-Z,A+Y-Z,A+Y+Z,A-Y+Z);
        Quad(B-(Y+Z)*Scale,B-(Y-Z)*Scale,B+(Y+Z)*Scale,B+(Y-Z)*Scale);
    }
}
