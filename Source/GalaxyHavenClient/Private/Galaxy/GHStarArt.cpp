#include "Galaxy/GHStarArt.h"

namespace GH::StarArt
{
    FLinearColor Tint(const FGHChartPlanet& Planet)
    {
        if (Planet.HomeSeed) return FColor(112, 255, 200);
        if (Planet.Arm.IsEmpty()) return FColor(255, 198, 103);
        if (Planet.Id.StartsWith(TEXT("A"))) return FColor(90, 237, 196);
        if (Planet.Id.StartsWith(TEXT("B"))) return FColor(255, 139, 110);
        if (Planet.Id.StartsWith(TEXT("C"))) return FColor(100, 185, 255);
        return FColor(255, 218, 130);
    }

    FVector2f RoutePoint(FVector2f A, FVector2f B, bool bDirect, float T)
    {
        const auto Delta = B - A;
        const float Bend = bDirect ? 0.f : .32f * T * (1.f - T);
        return A + Delta * T + FVector2f(-Delta.Y, Delta.X) * Bend;
    }

    void FSprite::SetPixels(int32 Width, const TArray<FColor>& Pixels)
    {
        Texture.Reset(UTexture2D::CreateTransient(Width, Width, PF_B8G8R8A8, NAME_None,
            TConstArrayView64<uint8>(reinterpret_cast<const uint8*>(Pixels.GetData()), Pixels.Num() * sizeof(FColor))));
        Texture->NeverStream = true;
        Texture->UpdateResource();
        Brush.SetResourceObject(Texture.Get());
    }

    // 仅绘制导航用的球体插画，明暗来自球面法线。与可登陆地形无关。
    void FSprite::MakePlanet(const FGHChartPlanet& Planet)
    {
        constexpr int32 N = 192;
        const FLinearColor Base = Tint(Planet);
        const bool bCore = Planet.Previous == INDEX_NONE;
        const FVector Light = FVector(-.64, -.55, .46).GetSafeNormal();
        const float Shift = float(GetTypeHash(Planet.Id) % 4096) / 64.f;
        TArray<FColor> Pixels;
        Pixels.Reserve(N * N);
        for (int32 Y = 0; Y < N; ++Y)
        {
            for (int32 X = 0; X < N; ++X)
            {
                const FVector2f XY = (FVector2f(X + .5f, Y + .5f) - N * .5f) / (N * .375f);
                const float D = XY.Size();
                if (D >= 1)
                {
                    const float Halo = FMath::Pow(FMath::Max(0.f, 1.f - (D - 1.f) * 3.f), 4.f);
                    Pixels.Add(Base.CopyWithNewOpacity(Halo * .46f).ToFColorSRGB());
                    continue;
                }
                const FVector Normal(XY.X, XY.Y, FMath::Sqrt(1.f - D * D));
                const FVector P = Normal * 3.6 + FVector(Shift, 0, 0);
                const float Noise = FMath::PerlinNoise3D(P) + .46f * FMath::PerlinNoise3D(P * 3)
                                    + .22f * FMath::PerlinNoise3D(P * 9);
                const float Sun = FMath::Clamp(float(Normal.Dot(Light)) + .14f, 0.f, 1.f);
                const float Rim = FMath::Pow(D, 12.f);
                const auto Surface = FMath::Lerp(Base * .16f, Base, FMath::SmoothStep(-.12f, .14f, Noise));
                const auto Color = bCore
                    ? FMath::Lerp(FLinearColor(.85f, .21f, .04f), FLinearColor(1.25f, 1.f, .55f), .8f - .62f * Rim + Noise * .73f)
                    : Surface * (.05f + Sun) + Base * Rim * (.2f + .75f * Sun)
                      + FLinearColor(.42f, .52f, .65f) * FMath::Max(0.f, Noise + .08f) * Sun;
                Pixels.Add(Color.CopyWithNewOpacity(1).ToFColorSRGB());
            }
        }
        SetPixels(N, Pixels);
    }

    void FSprite::MakeSky(const FGHGalaxyChart& Chart, FSprite& Background)
    {
        constexpr int32 N = 1024;
        TArray<FColor> Pixels;
        Pixels.Init(FColor(5, 12, 26), N * N);
        FRandomStream Stars(Chart.Seed);
        const auto Scatter = [&](FVector2f Point, FLinearColor Color)
        {
            const int32 X = FMath::RoundToInt(Point.X);
            const int32 Y = FMath::RoundToInt(Point.Y);
            if (X >= 0 && X < N && Y >= 0 && Y < N)
            {
                Pixels[Y * N + X] = Color.ToFColorSRGB();
            }
        };
        for (int32 I = 0; I < 3600; ++I)
        {
            Scatter(FVector2f(Stars.FRand(), Stars.FRand()) * N,
                    FLinearColor(.32f, .48f, .75f) * FMath::Pow(Stars.FRand(), 5.f));
        }
        Background.SetPixels(N, Pixels);
        Pixels.Init(FColor::Transparent, N * N);
        // 星尘沿航线生成一次，缩放和拖动时只改变纹理的位置和大小。
        for (const auto& Planet : Chart.Planets)
        {
            if (!Chart.Planets.IsValidIndex(Planet.Previous)) continue;
            const auto A = Chart.Planets[Planet.Previous].Position;
            const auto Color = Tint(Planet);
            for (int32 I = 0; I < 1350; ++I)
            {
                const auto P = RoutePoint(A, Planet.Position, Planet.Previous == 0, Stars.FRand());
                const auto Jitter = FVector2f(Stars.FRand() - Stars.FRand(), Stars.FRand() - Stars.FRand());
                Scatter(FVector2f(N * .5f) + FVector2f(P.X, -P.Y) * (N * .5f)
                        + Jitter * Stars.FRandRange(14.f, 93.f),
                        (Color * Stars.FRandRange(.02f, .33f)).CopyWithNewOpacity(.58f));
            }
        }
        SetPixels(N, Pixels);
    }
}
