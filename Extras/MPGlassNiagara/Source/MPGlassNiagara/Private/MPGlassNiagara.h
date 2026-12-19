#pragma once
#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "MPGlassEffects.h"
#include "MPGlassNiagara.generated.h"

class UNiagaraComponent;
class UNiagaraDataChannelAsset;

/** One global data channel and one GPU emitter per game world. */
UCLASS()
class UMPGlassNiagara : public UWorldSubsystem
{
    GENERATED_BODY()
public:
    bool Prepare();
    void FreePane(AMPGlassPane& Pane);
    void Submit(TConstArrayView<FMPGlassFragmentBatch> Batches);
    virtual void Deinitialize() override;
private:
    UPROPERTY(Transient)
    TObjectPtr<UNiagaraComponent> Component;
    UPROPERTY(Transient)
    TObjectPtr<UNiagaraDataChannelAsset> Channel;
    TMap<TWeakObjectPtr<AMPGlassPane>,int32> Slots;
    TArray<int32> Generations,Free;
    bool bUnavailable=false;
    FBox Bounds{ForceInit};
};
