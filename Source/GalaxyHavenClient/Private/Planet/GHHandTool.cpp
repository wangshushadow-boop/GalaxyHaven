#include "Planet/GHExplorerSuit.h"
#include "Combat/GHArrow.h"
#include "Inventory/GHItemCatalog.h"
#include "Inventory/GHItemProfiles.h"
#include "Planet/GHPlanetCharacter.h"
#include "Components/DynamicMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Components/StaticMeshComponent.h"
#include "Misc/PackageName.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/Texture2D.h"

namespace GH::Planet
{
    using namespace UE::Geometry;

    // 工具沿局部 X 轴朝前，原点在握柄中心。只在换装时生成小型外观网格。
    static FDynamicMesh3 BuildHandTool(EGHHeldItem Item, bool bBit = false)
    {
        FDynamicMesh3 Mesh;
        Mesh.EnableAttributes();
        Mesh.Attributes()->EnablePrimaryColors();
        auto* Colors = Mesh.Attributes()->PrimaryColors();
        const FColor Grip(44,65,83), Steel(190,219,226), Gold(247,156,42), Aqua(34,230,212);
        const auto Face = [&](FVector A, FVector B, FVector C, FVector D, FColor Tint)
        {
            const FVector N = ((C-A) ^ (B-A)).GetSafeNormal();
            const FLinearColor Color = FLinearColor(Tint) * float(.68 + N.Z*.24 + N.X*.08);
            const int32 I = Mesh.VertexCount();
            for (const auto& V : {A,B,C,D})
            {
                Mesh.AppendVertex(V);
                Colors->AppendElement(FVector4f(Color.R,Color.G,Color.B,1));
            }
            for (const auto& T : {FIndex3i(I,I+1,I+2),FIndex3i(I,I+2,I+3)})
                Colors->SetTriangle(Mesh.AppendTriangle(T),T);
        };
        const auto Part = [&](FVector A, FVector B, double W, double H, FColor Color, double Scale = 1.)
        {
            const FVector Axis = (B-A).GetSafeNormal();
            const FVector Y = FVector::RightVector * W, Z = (Axis ^ FVector::RightVector) * H;
            const FVector Corners[] = {-Y-Z,Y-Z,Y+Z,-Y+Z};
            for (int32 I = 0; I < 4; ++I)
            {
                const FVector L = Corners[I], R = Corners[(I+1)%4];
                Face(A+L,B+L*Scale,B+R*Scale,A+R,Color);
            }
            Face(A-Y-Z,A+Y-Z,A+Y+Z,A-Y+Z,Color);
            Face(B-(Y+Z)*Scale,B-(Y-Z)*Scale,B+(Y+Z)*Scale,B+(Y-Z)*Scale,Color);
        };
        if (Item == EGHHeldItem::Sword)
        {
            Part({0,0,7},{0,0,-7},1.7,1.7,Grip);
            Part({0,0,-6},{0,0,-9},10,1.5,Gold);
            Part({0,0,-9},{0,0,-80},3,.8,Steel,.65);
            Part({0,0,-80},{0,0,-94},2,.6,Aqua,.02);
        }
        else if (Item == EGHHeldItem::Bow && bBit)
        {
            Part({0,0,0},{76,0,0},.45,.45,Gold);
            Part({76,0,0},{83,0,0},1.5,1,Steel,.01);
        }
        else if (Item == EGHHeldItem::Bow)
        {
            for (double S : {-1.,1.})
            {
                Part({0,0,0},{0,2,32*S},1.7,1.5,Grip);
                Part({0,2,32*S},{0,12,68*S},1.5,1.4,Steel);
                Part({0,12,68*S},{0,18,84*S},1.2,1,Aqua,.6);
            }
        }
        else if (Item == EGHHeldItem::Empty)
        {
            // 单位长度的弓弦，姿态求解后从搭箭点分别拉向两端。
            Part({0,0,0},{1,0,0},.15,.15,Gold);
        }
        else if (bBit)
        {
            for (int32 I = 0; I < 5; ++I)
                Part({I*4.,0,0},{4.+I*4,0,0},5.7-I,5.7-I,I%2 ? Grip : Steel,.45);
            Part({0,0,5.8},{12,0,2.8},1.6,.7,Aqua,.6);
        }
        else if (Item == EGHHeldItem::Pickaxe || Item == EGHHeldItem::Shovel)
        {
            Part({-19,0,0},{41,0,0},1.6,1.6,Steel);
            Part({-18,0,0},{10,0,0},2,2,Grip);
            Part({9,0,0},{12,0,0},2.1,2.1,Item == EGHHeldItem::Pickaxe ? Gold : Aqua);
            if (Item == EGHHeldItem::Pickaxe)
            {
                Part({38,0,-5},{38,0,5},3,3.8,Gold);
                for (int Side : {-1,1})
                    Part({38,0,Side*4.},{32,0,Side*22.},2.6,3.1,Steel,.13);
            }
            else
            {
                Part({34,0,0},{42,0,0},2,.6,Aqua,4.);
                Part({42,0,0},{57,0,0},8,2.4,Steel,.8);
                Part({57,0,0},{61,0,0},6.4,1.92,Grip,.45);
            }
        }
        else
        {
            Part({-2,0,-8},{2,0,8},2.1,2.5,Grip);
            const bool bDrill = Item == EGHHeldItem::Drill;
            Part({-6,0,8},{19,0,8},bDrill ? 6 : 3.4,bDrill ? 6 : 3.8,bDrill ? Gold : Steel);
            Part({-2,0,8},{2,0,8},bDrill ? 6.3 : 3.6,bDrill ? 6.3 : 4.,Aqua);
            if (!bDrill)
            {
                Part({19,0,8},{31,0,8},2.3,2.3,Grip);
                Part({28,0,8},{30,0,8},2.6,2.6,Gold);
                Part({-3,0,13},{7,0,13},1.5,1.5,Grip);
            }
        }
        return Mesh;
    }

    static UDynamicMeshComponent* NewPart(AActor& Owner, FName Tag, USceneComponent* Parent, FName Socket = NAME_None)
    {
        auto* Part = NewObject<UDynamicMeshComponent>(&Owner);
        Part->ComponentTags.Add(Tag);
        Part->SetupAttachment(Parent,Socket);
        Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Part->SetGenerateOverlapEvents(false);
        Part->SetCastShadow(false);
        Part->SetTangentsType(EDynamicMeshComponentTangentsMode::NoTangents);
        Part->SetMaterial(0,LoadObject<UMaterialInterface>(nullptr,
            TEXT("/Engine/EngineDebugMaterials/VertexColorViewMode_ColorOnly.VertexColorViewMode_ColorOnly")));
        Part->RegisterComponent();
        return Part;
    }

    // 按横截面生成圆角护具，沿局部高度收边。头盔与护盾使用不同的面罩和灯带。
    static FDynamicMesh3 BuildArmor(const FVector& Size, uint8 Slot)
    {
        FDynamicMesh3 Mesh;
        Mesh.EnableAttributes();
        Mesh.Attributes()->EnablePrimaryColors();
        auto* Colors = Mesh.Attributes()->PrimaryColors();
        constexpr int32 Sides = 16;
        constexpr double Height[] = {-1,-.86,-.56,.08,.22,.60,.87,1};
        constexpr double Radius[] = {.38,.76,.94,1,1,.93,.74,.38};
        const auto Surface = [&](int32 Row, int32 Side)
        {
            const double Angle = 2*UE_PI*Side/Sides;
            const auto Curve = [Slot](double V){return FMath::Sign(V)*FMath::Pow(FMath::Abs(V),Slot == 5 ? .45 : .85);};
            const double R = Radius[Row];
            return Size * FVector(Curve(FMath::Cos(Angle))*R,Curve(FMath::Sin(Angle))*R,Height[Row]);
        };
        for (int32 Row = 0; Row < UE_ARRAY_COUNT(Height)-1; ++Row)
            for (int32 I = 0; I < Sides; ++I)
            {
                const FVector A = Surface(Row,I), B = Surface(Row+1,I);
                const FVector C = Surface(Row+1,I+1), D = Surface(Row,I+1);
                const auto Normal = ((C-A)^(B-A)).GetSafeNormal();
                const bool bVisor = Slot == 0 && Normal.Y > .2 && Row >= 2 && Row <= 4;
                const bool bStrip = (Row == 3 && (Slot != 0 || bVisor)) || Slot == 4;
                FColor Base = bVisor ? FColor(17,41,66) : Slot == 8 ? FColor(237,155,49) : Slot == 5 ? FColor(62,89,114) :
                    Slot == 6 ? FColor(38,155,186) : FColor(174,201,216);
                if (Slot == 5 && Normal.X > .65 && Row == 2) Base = FColor(254,168,63);
                const FLinearColor Tint = bStrip ? FLinearColor(FColor(44,241,236)) :
                    FLinearColor(Base)*float(.5+.28*Normal.Z+.14*Normal.Y+.09*Normal.X);
                const int32 First = Mesh.VertexCount();
                for (const FVector& V : {A,B,C,D})
                {
                    Mesh.AppendVertex(V);
                    Colors->AppendElement(FVector4f(Tint.R,Tint.G,Tint.B,1));
                }
                for (const auto& Tri : {FIndex3i(First,First+1,First+2),FIndex3i(First,First+2,First+3)})
                    Colors->SetTriangle(Mesh.AppendTriangle(Tri),Tri);
            }
        return Mesh;
    }

    // 每个部位的外观只在首次穿戴时创建；之后只更新可见性，不改变胶囊或命中。
    static void ShowArmor(AGHPlanetCharacter& Character)
    {
        struct FPiece
        {
            uint8 Slot;
            const TCHAR* Bone;
            FVector Center, HalfSize;
        };
        static const FPiece Parts[] = {
            {0,TEXT("head"),{0,2,7},{10,11,11.8}},
            {1,TEXT("spine_05"),{0,7,-3},{14,6,10}},
            {2,TEXT("hand_r"),{0,0,0},{4.8,4.8,4.8}}, {2,TEXT("hand_l"),{0,0,0},{4.8,4.8,4.8}},
            {3,TEXT("calf_r"),{0,3,-11},{6,5,10}}, {3,TEXT("calf_l"),{0,3,-11},{6,5,10}},
            {4,TEXT("spine_05"),{0,14,-3},{2.7,1.4,3.6}},
            {5,TEXT("spine_03"),{0,-13,3},{14,8,19}},
            {6,TEXT("lowerarm_l"),{0,0,-11},{7,7,8}},
            {7,TEXT("foot_r"),{0,1,0},{6,7,5}}, {7,TEXT("foot_l"),{0,1,0},{6,7,5}},
            {8,TEXT("spine_03"),{-13,-14,-1},{4,6,11}}, {8,TEXT("spine_03"),{13,-14,-1},{4,6,11}}
        };
        auto* Mesh = Character.GetMesh();
        const auto& Bones = Mesh->GetSkeletalMeshAsset()->GetRefSkeleton();
        const uint16 Mask = Character.Hands().Appearance();
        for (int32 I = 0; I < UE_ARRAY_COUNT(Parts); ++I)
        {
            const auto& P = Parts[I];
            const FName Tag(*FString::Printf(TEXT("Wear%d"),I));
            auto* Part = Character.FindComponentByTag<UDynamicMeshComponent>(Tag);
            const bool bWorn = (Mask & (1 << P.Slot)) != 0;
            if (!Part && bWorn)
            {
                const int32 Index = Bones.FindBoneIndex(P.Bone);
                if (Index < 0) continue;
                // 把模型轴向的配件偏移变换到对应骨骼的参考姿态空间。
                FTransform Bone = Bones.GetRefBonePose()[Index];
                for (int32 Parent = Bones.GetParentIndex(Index); Parent >= 0; Parent = Bones.GetParentIndex(Parent))
                    Bone *= Bones.GetRefBonePose()[Parent];
                Part = NewPart(Character,Tag,Mesh,P.Bone);
                Part->SetRelativeTransform(FTransform(Bone.GetRotation().Inverse(),Bone.InverseTransformVector(P.Center)));
                Part->SetMesh(BuildArmor(P.HalfSize,P.Slot));
            }
            if (Part)
            {
                Part->SetVisibility(bWorn);
                Part->SetHiddenInGame(Mesh->bHiddenInGame);
            }
        }
    }

    struct FWeaponPart
    {
        EGHHeldItem Kind;
        const TCHAR* Tag;
        const TCHAR* Name;
        FName Socket;
        const TCHAR* Texture;
    };
    static const FWeaponPart ArrowPart = {
        EGHHeldItem::Bow,TEXT("NockedArrow"),TEXT("SM_Arrow_A"),NAME_None,TEXT("T_Arrow_A")
    };

    // 飞箭与手上搭的箭使用同一套模型和材质。游戏逻辑只复制箭头及弹道。
    static UMeshComponent* MakeWeapon(AActor& Character, USceneComponent* Body, const FWeaponPart& Part)
    {
        const FString Package = FString(TEXT("/Game/MRPGT/StaticMeshes/Weapons/")) + Part.Name;
        auto* Asset = FPackageName::DoesPackageExist(Package) ? LoadObject<UStaticMesh>(nullptr,*Package) : nullptr;
        if (Asset)
        {
            auto* Component = NewObject<UStaticMeshComponent>(&Character);
            Component->ComponentTags.Add(Part.Tag);
            Component->SetupAttachment(Body,Part.Socket);
            Component->SetStaticMesh(Asset);
            const FString Prefix = FString(TEXT("/Game/MRPGT/Textures/")) + Part.Texture;
            auto* Color = LoadObject<UTexture2D>(nullptr,*(Prefix + TEXT("_BaseColor")));
            auto* Normal = LoadObject<UTexture2D>(nullptr,*(Prefix + TEXT("_Normal")));
            auto* Surface = LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/GalaxyHaven/Weapons/M_GHWeapon"));
            if (Color && Normal && Surface)
            {
                auto* Material = Component->CreateDynamicMaterialInstance(0,Surface);
                Material->SetTextureParameterValue(TEXT("WeaponColor"),Color);
                Material->SetTextureParameterValue(TEXT("WeaponNormal"),Normal);
            }
            Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Component->SetGenerateOverlapEvents(false);
            Component->SetCanEverAffectNavigation(false);
            Component->RegisterComponent();
            return Component;
        }
        auto* Simple = NewPart(Character,Part.Tag,Body,Part.Socket);
        Simple->SetMesh(BuildHandTool(Part.Kind,Part.Socket.IsNone()));
        return Simple;
    }

    void FExplorerSuit::ShowArrow(AGHArrow& Arrow)
    {
        auto* Model = MakeWeapon(Arrow,Arrow.GetRootComponent(),ArrowPart);
        Model->SetRelativeLocation(FVector(-83.,0.,0.));
    }

    static void ShowFirearm(AGHPlanetCharacter& Character, EGHHeldItem Item)
    {
        auto* Body = Character.GetMesh();
        auto* Gun = Character.FindComponentByTag<UStaticMeshComponent>(TEXT("Firearm"));
        if (Item != EGHHeldItem::Firearm)
        {
            if (Gun) Gun->SetVisibility(false);
            return;
        }
        const auto Entry = Pack::EEntry(Character.Hands().HeldEntry());
        const bool bRifle = Entry == Pack::EEntry::Rifle;
        const bool bLong = Entry == Pack::EEntry::LongPistol;
        const TCHAR* Name = bRifle ? TEXT("Rifle") : bLong ? TEXT("LongPistol") : TEXT("Pistol");
        const FString Path = FString::Printf(TEXT("/Game/TechPreview/%s/%s/StaticMeshes/%s"),Name,Name,Name);
        auto* Mesh = LoadObject<UStaticMesh>(nullptr,*Path);
        if (!Mesh)
        {
            if (Gun) Gun->SetVisibility(false);
            return;
        }
        if (!Gun)
        {
            Gun = NewObject<UStaticMeshComponent>(&Character);
            Gun->ComponentTags.Add(TEXT("Firearm"));
            Gun->SetupAttachment(Body,TEXT("hand_r"));
            Gun->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Gun->SetGenerateOverlapEvents(false);
            Gun->SetCanEverAffectNavigation(false);
            Gun->RegisterComponent();
        }
        // 动画烘焙时使用同一套右掌坐标。长管手枪的原点位于枪管，需要单独移到握把。
        const FTransform Grip = bRifle ?
            FTransform(FQuat(-.103714,-.081582,.991231,-.006964).GetNormalized(),FVector(-6.48825,3.43613,-.81352)) :
            FTransform(FQuat(-.022873,-.024093,.995902,.084119).GetNormalized(),FVector(-7.15028,2.94203,.26185));
        const double Scale = bRifle ? .101 : bLong ? .096 : .103;
        const FVector Pivot = bLong ? FVector(0,148,1) : FVector::ZeroVector;
        const FQuat Align = FRotator(0,90,0).Quaternion();
        Gun->SetStaticMesh(Mesh);
        Gun->SetRelativeTransform(FTransform(Align,Align.RotateVector(-Pivot*Scale),FVector(Scale))*Grip);
        Gun->SetHiddenInGame(Body->bHiddenInGame);
        Gun->SetVisibility(true);
    }

    static void ShowWeapon(AGHPlanetCharacter& Character, EGHHeldItem Item)
    {
        auto* Body = Character.GetMesh();
        const auto* Definition = Pack::FindItem(Pack::EEntry(Character.Hands().HeldEntry()));
        const auto* Visual = Definition ? Pack::FindWeaponVisual(Definition->Visual) : nullptr;
        // 骨骼和组件标签沿用原动作约定。换同类武器时按外观键更新模型。
        for (const auto Kind : {EGHHeldItem::Sword, EGHHeldItem::Bow})
        {
            const bool bSword = Kind == EGHHeldItem::Sword;
            const TCHAR* Tag = bSword ? TEXT("KnightSword") : TEXT("LongBow");
            auto* Model = Character.FindComponentByTag<UMeshComponent>(Tag);
            const bool bActive = Item == Kind && Visual && Visual->Hand == Kind;
            if (bActive)
            {
                const FName VisualTag(*FString::Printf(TEXT("WeaponVisual_%s"), *Visual->Key.ToString()));
                if (Model && !Model->ComponentHasTag(VisualTag))
                {
                    Model->DestroyComponent();
                    Model = nullptr;
                }
                if (!Model)
                {
                    const FName Socket = bSword ? TEXT("hand_r") : TEXT("hand_l");
                    Model = MakeWeapon(Character, Body, {Kind, Tag, *Visual->Mesh, Socket, *Visual->Texture});
                    Model->ComponentTags.Add(VisualTag);
                    auto Grip = FExplorerSuit::Grip(Item);
                    Grip.MultiplyScale3D(FVector(Visual->Scale));
                    Model->SetRelativeTransform(Grip);
                }
            }
            if (Model)
            {
                Model->SetHiddenInGame(Body->bHiddenInGame);
                Model->SetVisibility(bActive);
            }
        }
        auto* Arrow = Character.FindComponentByTag<UMeshComponent>(ArrowPart.Tag);
        if (!Arrow && Item == EGHHeldItem::Bow) Arrow = MakeWeapon(Character, Body, ArrowPart);
        if (Arrow)
        {
            Arrow->SetHiddenInGame(Body->bHiddenInGame);
            Arrow->SetVisibility(false);
        }

        for (const FName Tag : {FName(TEXT("UpperString")),FName(TEXT("LowerString"))})
        {
            auto* Strand = Character.FindComponentByTag<UDynamicMeshComponent>(Tag);
            if (!Strand && Item == EGHHeldItem::Bow)
            {
                Strand = NewPart(Character,Tag,Body);
                Strand->SetMesh(BuildHandTool(EGHHeldItem::Empty));
            }
            if (Strand) Strand->SetVisibility(false);
        }
    }

    void FExplorerSuit::ShowEquipment(AGHPlanetCharacter& Character)
    {
        auto* Mesh = Character.GetMesh();
        if (Mesh->GetSkeletalMeshAsset()) ShowArmor(Character);
        const auto Item = Character.HeldItem();
        auto* Model = Character.FindComponentByTag<UDynamicMeshComponent>(TEXT("HandTool"));
        auto* Bit = Character.FindComponentByTag<UDynamicMeshComponent>(TEXT("DrillBit"));
        if (Bit) Bit->SetVisibility(false);
        ShowWeapon(Character,Item);
        ShowFirearm(Character,Item);
        if (Item == EGHHeldItem::Empty || Item == EGHHeldItem::Sword || IsRanged(Item))
        {
            if (Model) Model->SetVisibility(false);
            return;
        }
        if (!Model) Model = NewPart(Character,TEXT("HandTool"),Mesh,TEXT("hand_r"));
        // 握点固定在手骨的局部空间。不依赖换装那一帧刚好处于跑步还是站立。
        Model->SetRelativeTransform(Grip(Item));
        Model->SetHiddenInGame(Mesh->bHiddenInGame);
        Model->SetMesh(BuildHandTool(Item));
        Model->SetVisibility(true);
        if (Item == EGHHeldItem::Drill)
        {
            if (!Bit)
            {
                Bit = NewPart(Character,TEXT("DrillBit"),Model);
                Bit->SetMesh(BuildHandTool(Item,true));
            }
            Bit->SetRelativeLocationAndRotation(FVector(19,0,8),FQuat::Identity);
            Bit->SetHiddenInGame(Mesh->bHiddenInGame);
            Bit->SetVisibility(true);
        }
    }
}
