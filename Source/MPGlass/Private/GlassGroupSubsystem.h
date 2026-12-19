#pragma once

#include "Subsystems/WorldSubsystem.h"
#include "GlassGroupSubsystem.generated.h"

class AMPGlassPane;
struct FGlassGroup;
struct FGlassRow;

// Input is in spatial order, outputs are the lengths of consecutive groups.
namespace MPGlass
{
    TArray<int32,TInlineAllocator<16>> Partition(TConstArrayView<int32> Tiers);
}

UCLASS()
class UGlassGroupSubsystem final : public UWorldSubsystem
{
    GENERATED_BODY()
public:
    bool Add(const TArray<AMPGlassPane*>& Panes,bool bAdaptive);
    virtual void Deinitialize() override;
private:
    TArray<TSharedPtr<FGlassRow>> Rows;
    TSharedPtr<FGlassGroup> Create(FGlassRow& Row,int32 First,int32 Count);
    void Repartition(FGlassRow& Row);
    bool Update(FGlassRow& Row,double Now);
    FDelegateHandle Handle;
    void Flush(UWorld* World,ELevelTick TickType,float Delta);
    void Release(FGlassGroup& Group);
};
