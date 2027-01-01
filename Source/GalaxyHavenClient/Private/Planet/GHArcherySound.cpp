#include "Planet/GHCombat.h"
#include "UI/Surface/SGHPlanetView.h"

#include "Components/AudioComponent.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Sound/SoundWaveProcedural.h"

using GH::Planet::FCombat;

void FCombat::BowSound(EBowSound Cue) const
{
    auto* World = Player() ? Player()->GetWorld() : nullptr;
    if (!World || !World->AllowAudioPlayback()) return;
    const float Volume = float(GH::Debug::Read(World,EGHParam::BowVolume));
    if (Volume <= 0.f) return;

    // 三个短音只合成一次。每次播放有独立的采样队列，近距离命中不切断松弦尾音。
    constexpr int32 Rate = 24000;
    const auto Render = [](EBowSound Kind)
    {
        const float Length = Kind == EBowSound::Draw ? .34f : .22f;
        TArray<int16> Data;
        Data.SetNumUninitialized(FMath::RoundToInt(Length*Rate));
        FRandomStream Noise(113);
        float Filtered = 0.f;
        for (int32 I=0; I<Data.Num(); ++I)
        {
            const float T = float(I)/Rate;
            const float Phase = UE_TWO_PI*T;
            const float Air = Noise.FRandRange(-1.f,1.f);
            Filtered += .18f*(Air-Filtered);
            float Value;
            if (Kind == EBowSound::Draw)
            {
                // 弓臂受力时逐渐升调的摩擦声。
                Value = (.13f*FMath::Sin(Phase*(115.f+150.f*T)) + .68f*Filtered) *
                    FMath::Sin(UE_PI*T/Length)*(.7f+.3f*FMath::Sin(Phase*35.f));
            }
            else if (Kind == EBowSound::Release)
            {
                Value = .57f*Air*FMath::Exp(-85.f*T) + .44f*FMath::Exp(-18.f*T)*
                    (FMath::Sin(Phase*(225.f-200.f*T))+.42f*FMath::Sin(Phase*462.f));
            }
            else
            {
                Value = (.6f*Air+.42f*FMath::Sin(Phase*96.f))*FMath::Exp(-45.f*T) +
                    .26f*FMath::Sin(Phase*1100.f)*FMath::Exp(-24.f*T);
            }
            const float Fade = FMath::Min(1.f,FMath::Min(T,Length-T)*600.f);
            Data[I] = int16(30000.f*Fade*FMath::Clamp(Value,-1.f,1.f));
        }
        return Data;
    };
    static const TArray<int16> Clips[] = {Render(EBowSound::Draw),Render(EBowSound::Release),Render(EBowSound::Hit)};
    const auto& Samples = Clips[int32(Cue)];
    auto* Sound = NewObject<USoundWaveProcedural>();
    Sound->SetSampleRate(Rate);
    Sound->NumChannels = 1;
    Sound->QueueAudio(reinterpret_cast<const uint8*>(Samples.GetData()),Samples.Num()*sizeof(int16));
    if (auto* Audio = UGameplayStatics::SpawnSound2D(World,Sound,Volume))
        Audio->StopDelayed(float(Samples.Num())/Rate);
}
