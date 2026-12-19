#include "MPGlassNiagara.h"
#include "MPGlassPane.h"
#include "NiagaraComponent.h"
#include "NiagaraDataChannel.h"
#include "NiagaraDataChannelAccessor.h"
#include "NiagaraDataChannelFunctionLibrary.h"
#include "NiagaraDataInterfaceArrayFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "Engine/World.h"
#include "Features/IModularFeatures.h"

namespace
{
struct FGlassChannelWriter : FNDCWriterBase
{
    NDCVarWriter(FNiagaraPosition,MPOrigin)
    NDCVarWriter(FVector,MPVelocity)
    NDCVarWriter(FVector4,MPSizeFloorDelay)
    NDCVarWriter(FVector,MPSpin)
    NDCVarWriter(FLinearColor,MPTint)
    NDCVarWriter(int32,MPSlot)
    NDCVarWriter(int32,MPGeneration)
    NDCVarWriter(int32,MPShape)
};
}

bool UMPGlassNiagara::Prepare()
{
    if (IsValid(Component)) return true;
    if (bUnavailable || !GetWorld()->IsGameWorld() || !FApp::CanEverRender()) return false;
    bUnavailable=true;
    UNiagaraSystem* System=LoadObject<UNiagaraSystem>(nullptr,TEXT("/MPGlassNiagara/NS_MPGlass.NS_MPGlass"));
    Channel=LoadObject<UNiagaraDataChannelAsset>(nullptr,TEXT("/MPGlassNiagara/NDC_MPGlass.NDC_MPGlass"));
    if (!System || !Channel || !Channel->Get() || !UNiagaraDataChannelLibrary::GetNiagaraDataChannel(this,Channel)) return false;
    Component=NewObject<UNiagaraComponent>(GetWorld()->GetWorldSettings(),NAME_None,RF_Transient);
    Component->SetAutoActivate(false);
    Component->SetAsset(System);
    Component->SetCastShadow(false);
    Component->RegisterComponentWithWorld(GetWorld());
    Component->Activate(true);
    bUnavailable=false;
    UE_LOG(LogTemp,Display,TEXT("MPGlass GPU channel ready in %s"),*GetWorld()->GetName());
    return true;
}

void UMPGlassNiagara::Deinitialize()
{
    if(IsValid(Component)) Component->DestroyComponent();
    Component=nullptr;
    Channel=nullptr;
    Super::Deinitialize();
}

void UMPGlassNiagara::FreePane(AMPGlassPane& Pane)
{
    int32 Slot;
    if(!Slots.RemoveAndCopyValue(&Pane,Slot)) return;
    if (IsValid(Component))
    {
        Generations[Slot]=Generations[Slot]==MAX_int32?1:Generations[Slot]+1;
        UNiagaraDataInterfaceArrayFunctionLibrary::SetNiagaraArrayInt32Value(Component,TEXT("User.PaneGenerations"),Slot,Generations[Slot],true);
    }
    Free.Add(Slot);
}

void UMPGlassNiagara::Submit(TConstArrayView<FMPGlassFragmentBatch> Batches)
{
    if (!Prepare() || Batches.IsEmpty()) return;
    int32 Total=0;
    for (const auto& Batch:Batches) Total+=Batch.Fragments.Num();
    if (!Total) return;

    auto& Context=Channel->Get()->GetTransientAccessContext();
    FGlassChannelWriter Writer;
    if (!ensure(Writer.BeginWrite(this,Channel->Get(),Context,Total,false,true,true))) return;
    int32 I=0;
    bool Resize=false;
    for (const auto& Batch:Batches)
    {
        auto* Pane=Batch.Pane;
        check(Pane && Pane->GetWorld()==GetWorld());
        const auto* Found=Slots.Find(Pane);
        int32 Slot;
        if (!Found)
        {
            Slot=Free.IsEmpty()?Generations.Add(1):Free.Pop(EAllowShrinking::No);
            Slots.Add(Pane,Slot);
            UNiagaraDataInterfaceArrayFunctionLibrary::SetNiagaraArrayInt32Value(Component,TEXT("User.PaneGenerations"),Slot,Generations[Slot],true);
        }
        else Slot=*Found;
        for (const auto& F:Batch.Fragments)
        {
            Writer.WriteMPOrigin(I,F.Origin);
            Writer.WriteMPVelocity(I,F.Velocity);
            Writer.WriteMPSizeFloorDelay(I,F.SizeFloorDelay);
            Writer.WriteMPSpin(I,F.Spin);
            Writer.WriteMPTint(I,F.Tint);
            Writer.WriteMPSlot(I,Slot);
            Writer.WriteMPGeneration(I,Generations[Slot]);
            Writer.WriteMPShape(I,F.Shape);
            ++I;
        }
        const auto P=Pane->GetActorLocation();
        if (!Bounds.IsValid || !Bounds.IsInside(P))
        {
            Bounds+=FBox::BuildAABB(P,FVector(3000.));
            Resize=true;
        }
    }
    check(I==Total);
    Writer.EndWrite();
    if (Resize) Component->SetSystemFixedBounds(Bounds.ExpandBy(5000.));
#if !UE_BUILD_SHIPPING
    static const bool Stats=FParse::Param(FCommandLine::Get(),TEXT("GlassBufferStats"));
    if (Stats) UE_LOG(LogTemp,Display,TEXT("MPChannel panes %d particles %d"),Batches.Num(),Total);
#endif
}

class FMPGlassNiagaraModule final : public IModuleInterface,public IMPGlassFragmentRenderer
{
public:
    void StartupModule() override { IModularFeatures::Get().RegisterModularFeature(Feature(),this); }
    void ShutdownModule() override { IModularFeatures::Get().UnregisterModularFeature(Feature(),this); }
    bool Ready(AMPGlassPane& Pane) override
    {
        auto* FX=UWorld::GetSubsystem<UMPGlassNiagara>(Pane.GetWorld());
        return FX && FX->Prepare();
    }
    void Publish(AMPGlassPane& Pane,TConstArrayView<FMPGlassFragment> Fragments) override
    {
        const FMPGlassFragmentBatch Single{&Pane,Fragments};
        PublishBatch(MakeArrayView(&Single,1));
    }
    void PublishBatch(TConstArrayView<FMPGlassFragmentBatch> Batches) override
    {
        if (Batches.Num())
            if (auto* FX=UWorld::GetSubsystem<UMPGlassNiagara>(Batches[0].Pane->GetWorld())) FX->Submit(Batches);
    }
    void Clear(AMPGlassPane& Pane) override
    {
        if(auto* FX=UWorld::GetSubsystem<UMPGlassNiagara>(Pane.GetWorld())) FX->FreePane(Pane);
    }
};
IMPLEMENT_MODULE(FMPGlassNiagaraModule,MPGlassNiagara)
