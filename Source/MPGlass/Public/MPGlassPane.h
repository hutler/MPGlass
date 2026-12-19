#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "MPGlassPane.generated.h"

class UGlassRenderComponent;
class UMaterialInterface;
struct FMPGlassState;
struct FMPGlassWork;
class AMPGlassPane;

struct FMPGlassShot
{
    AMPGlassPane* Pane;
    FVector Start, End;
    float Energy=1.f;
};

UENUM(BlueprintType)
enum class EMPGlassDebris : uint8
{
    FullFlight,      // All fly, only selected pieces stay on the ground.
    SparseFlight,    // Only selected pieces are emitted.
    Adaptive         // Full flight near any local player, sparse in the distance.
};

/** Local XZ pane centered on the actor. Dimensions are in centimetres. */
UCLASS(Blueprintable)
class MPGLASS_API AMPGlassPane : public AActor
{
    GENERATED_BODY()
public:
    AMPGlassPane();
    virtual void PostLoad() override;
    virtual void OnConstruction(const FTransform& Transform) override;
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Glass", meta=(ClampMin="10",ClampMax="1000"))
    FVector2D Size = FVector2D(124,220);

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Glass")
    int32 Seed = 47;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Glass")
    float FloorWorldZ = 0.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Glass|Performance")
    EMPGlassDebris DebrisMode = EMPGlassDebris::SparseFlight;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Glass|Performance", meta=(ClampMin="0",Units="cm"))
    float SparseDistance = 1500.f;

    /** In-plane size about the shard pivot. Does not scale thickness or the hole. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Glass|Performance", meta=(ClampMin="0.1",ClampMax="4"))
    float ShardScale = 2.f;

    /** Additional percentage removed after selecting one representative per triple. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Glass|Performance", meta=(ClampMin="0",ClampMax="99"))
    int32 ExtraCullPercent = 20;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Glass")
    FLinearColor Tint = FLinearColor(.24f,.56f,.68f,.135f);

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Glass")
    TObjectPtr<UMaterialInterface> GlassMaterial;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Glass")
    TObjectPtr<UMaterialInterface> EdgeMaterial;

    UFUNCTION(BlueprintCallable, Category="Glass")
    void ResetGlass();

    /** Returns false for empty space, including existing holes. */
    UFUNCTION(BlueprintPure, Category="Glass")
    bool TraceGlass(FVector Start, FVector End, FVector& HitPoint) const;

    UFUNCTION(BlueprintCallable, Category="Glass")
    bool ShootGlass(FVector Start, FVector End, float Energy=1.f);

    /** Share one renderer for 2–16 stationary panes with identical rotation, unit scale and materials. */
    UFUNCTION(BlueprintCallable, Category="Glass|Performance")
    static bool GroupRendering(const TArray<AMPGlassPane*>& Panes);

    /** Ordered neighbors. Adapt proxy sizes as the local camera changes LOD. */
    UFUNCTION(BlueprintCallable, Category="Glass|Performance")
    static bool GroupRenderingAdaptive(const TArray<AMPGlassPane*>& Panes);

    /** Number of panes in this renderer, or zero when rendered independently. */
    UFUNCTION(BlueprintPure, Category="Glass|Performance")
    int32 GetRenderGroupSize() const { return RenderGroupSize; }

    /** Synchronous game-thread entry. Independent panes prepare cuts in parallel. */
    static int32 ShootBatch(TConstArrayView<FMPGlassShot> Shots);

    UFUNCTION(BlueprintPure, Category="Glass")
    int32 GetDetachedCount() const;

    /** Independent rigid pieces emitted, including those already on the floor. */
    UFUNCTION(BlueprintPure, Category="Glass")
    int32 GetShardCount() const;

    /** Pieces selected for the floor, including ones still airborne. */
    UFUNCTION(BlueprintPure, Category="Glass")
    int32 GetRetainedShardCount() const;

    /** Current visual tier. Logical impacts and trace holes are independent of this value. */
    UFUNCTION(BlueprintPure, Category="Glass|Performance")
    int32 GetGlassLOD() const;

    int32 GetFlyingBatchCount() const;
    int32 GetSettledBatchCount() const;
    int32 GetLastUpdatedRegionCount() const;

    /** Number of hits on solid glass since the last reset. */
    UFUNCTION(BlueprintPure, Category="Glass")
    int32 GetImpactCount() const;

    /** Area still carried by the frame, from 1 (intact) to 0 (open). */
    UFUNCTION(BlueprintPure, Category="Glass")
    float GetRemainingGlassFraction() const;

    UFUNCTION(BlueprintPure, Category="Glass")
    bool IsFullyShattered() const;

private:
    friend class UGlassGroupSubsystem;
    double FlightStart() const;
    UPROPERTY(VisibleAnywhere, Category="Glass")
    TObjectPtr<UGlassRenderComponent> RenderSurface;
    UPROPERTY()
    TObjectPtr<USceneComponent> SheetMesh_DEPRECATED;

    UPROPERTY()
    TObjectPtr<UMaterialInterface> FlightGlass;
    UPROPERTY()
    TObjectPtr<UMaterialInterface> FlightRim;
    UPROPERTY(Transient)
    TObjectPtr<UMaterialInterface> FlightInstance;
    UPROPERTY(Transient)
    TObjectPtr<UGlassRenderComponent> FlightMesh;

    UPROPERTY(Transient)
    TObjectPtr<UGlassRenderComponent> Ground;

    TSharedPtr<FMPGlassState> State;
    FTimerHandle ViewTimer;
    int32 RenderGroupSize=0;
    int32 EstimateLOD(int32 Previous) const;
    int32 ChooseLOD() const;
    void RefreshLOD();
    void UpdateGround();
    void ApplyHit(FMPGlassWork& Work);
};
