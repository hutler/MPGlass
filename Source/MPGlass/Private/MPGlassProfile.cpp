#include "MPGlassProfile.h"

namespace
{
float Range(float Value,float Min,float Max,float Default)
{
    return FMath::IsFinite(Value)?FMath::Clamp(Value,Min,Max):Default;
}
}

void FMPGlassWebSettings::Sanitize()
{
    FirstRays=FMath::Clamp(FirstRays,12,64);
    FollowupRays=FMath::Clamp(FollowupRays,6,48);
    RingSpacing=Range(RingSpacing,.5f,3,1);
    AngleJitter=Range(AngleJitter,0,1.15f,1);
    RingJitter=Range(RingJitter,0,1.5f,1);
    MinSupport=Range(MinSupport,0,1,.08f);
    MinArea=Range(MinArea,0,1,.14f);
    if (RingRadii.Num()>16) RingRadii.SetNum(16);
    RingRadii.RemoveAll([](float R){return !FMath::IsFinite(R) || R<.5f || R>100;});
    RingRadii.Sort();
    for (int32 I=RingRadii.Num()-1;I>0;--I)
        if (RingRadii[I]-RingRadii[I-1]<.1f) RingRadii.RemoveAt(I);
}

void FMPGlassShardSettings::Sanitize()
{
    MaxCells=FMath::Clamp(MaxCells,1,32);
    MaxArea=Range(MaxArea,1,10000,420);
    GroupRadius=Range(GroupRadius,1,150,29);
    KeepOneIn=FMath::Clamp(KeepOneIn,1,16);
    SpeedScale=Range(SpeedScale,0,3,1);
    ScatterScale=Range(ScatterScale,0,3,1);
    DelayScale=Range(DelayScale,0,4,1);
}
