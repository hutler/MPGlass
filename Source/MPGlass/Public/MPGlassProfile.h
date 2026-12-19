#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "MPGlassProfile.generated.h"

/** Geometry and support rules. Snapshotted on reset. Distances are in cm. */
USTRUCT(BlueprintType)
struct MPGLASS_API FMPGlassWebSettings
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Web", meta=(ClampMin="12",ClampMax="64"))
    int32 FirstRays=32;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Web", meta=(ClampMin="6",ClampMax="48"))
    int32 FollowupRays=24;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Web", meta=(ClampMin="0.5",ClampMax="3"))
    float RingSpacing=1.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Web", meta=(ClampMin="0",ClampMax="1.15"))
    float AngleJitter=1.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Web", meta=(ClampMin="0",ClampMax="1.5"))
    float RingJitter=1.f;

    /** Follow-up rings before energy scaling. Sorted, deduplicated and limited to 16. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Web", meta=(ClampMin="0.5",ClampMax="100"))
    TArray<float> RingRadii;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Support", meta=(ClampMin="0",ClampMax="1"))
    float MinSupport=.08f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Support", meta=(ClampMin="0",ClampMax="1"))
    float MinArea=.14f;

    FMPGlassWebSettings() : RingRadii{2.f,4.7f,8.f,12.5f,18.f,25.f,34.f,44.f} {}
    void Sanitize();
};

/** Visual controls. May be different on each machine. */
USTRUCT(BlueprintType)
struct MPGLASS_API FMPGlassShardSettings
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Shards", meta=(ClampMin="1",ClampMax="32"))
    int32 MaxCells=8;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Shards", meta=(ClampMin="1",ClampMax="10000"))
    float MaxArea=420.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Shards", meta=(ClampMin="1",ClampMax="150"))
    float GroupRadius=29.f;

    /** Select one representative from this many pieces before extra culling and LOD. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Shards", meta=(ClampMin="1",ClampMax="16"))
    int32 KeepOneIn=3;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Shards", meta=(ClampMin="0",ClampMax="3"))
    float SpeedScale=1.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Shards", meta=(ClampMin="0",ClampMax="3"))
    float ScatterScale=1.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Shards", meta=(ClampMin="0",ClampMax="4"))
    float DelayScale=1.f;

    void Sanitize();
};

UCLASS(BlueprintType)
class MPGLASS_API UMPGlassProfile : public UDataAsset
{
    GENERATED_BODY()
public:
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Glass")
    FMPGlassWebSettings Web;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Glass")
    FMPGlassShardSettings Shards;
};
