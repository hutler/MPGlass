#include "GlassSheet.h"

namespace MPGlass
{
namespace
{
void Clip(TArray<FVector2D>& P, int Axis, double Limit, double Sign)
{
    TArray<FVector2D> Out;
    for (int i=0; i<P.Num(); ++i)
    {
        const FVector2D A=P[i], B=P[(i+1)%P.Num()];
        const double U=Sign*(A[Axis]-Limit), V=Sign*(B[Axis]-Limit);
        if (U>=0) Out.Add(A);
        if ((U<0)!=(V<0)) Out.Add(A+(B-A)*(U/(U-V)));
    }
    P=MoveTemp(Out);
}

FIntPoint VertexKey(FVector2D P)
{
    return FIntPoint(FMath::RoundToInt(P.X*1000), FMath::RoundToInt(P.Y*1000));
}
}

void FSheet::Generate(FVector2D Origin, int32 Seed)
{
    Grid.Empty();
    Queries=Indexed=0;
    Cells.Reset();
    Bonds.Reset();
    Impacts.Reset();
    Junctions=0;
    PatternSeed=Seed;
    RemainingFraction=SupportFraction=1;
    FRandomStream Stream(Seed);
    WebSettings.Sanitize();
    const int32 Rays=WebSettings.FirstRays;
    TArray<FVector2D,TInlineAllocator<64>> Directions,Inner,Outer;
    TArray<float,TInlineAllocator<64>> RayWeight;
    Directions.SetNum(Rays);
    Inner.SetNum(Rays);
    Outer.SetNum(Rays);
    RayWeight.SetNum(Rays);
    FRandomStream Pattern(Seed^0x375A9);
    const double Phase=Stream.FRand()*2*UE_DOUBLE_PI;
    for (int i=0;i<Rays;++i)
    {
        const double Angle=Phase+(i+Pattern.FRandRange(-.41f,.41f)*WebSettings.AngleJitter)*2*UE_DOUBLE_PI/Rays;
        Directions[i]=FVector2D(FMath::Cos(Angle),FMath::Sin(Angle));
        RayWeight[i]=Pattern.FRandRange(.05f,.56f)+(i%3==0?.48f:0.f);
        Inner[i]=Origin;
    }
    TMap<FIntPoint,int32> Vertices;
    TMap<FIntPoint,int32> Shared;
    auto Id=[&](FVector2D P)
    {
        const FIntPoint Key=VertexKey(P);
        if (const int32* Found=Vertices.Find(Key)) return *Found;
        const int32 Next=Vertices.Num();
        Vertices.Add(Key,Next);
        return Next;
    };

    // Both halves of a diagonal use the same clipped vertices. This keeps the
    // support graph, silhouette and hit test on one continuous tessellation.
    auto AddCell=[&](TArray<FVector2D> Polygon,int Sector,FVector2D SplitA,FVector2D SplitB)
    {
            for (int Axis=0;Axis<2;++Axis)
            {
                Clip(Polygon,Axis,HalfSize[Axis],-1);
                Clip(Polygon,Axis,-HalfSize[Axis],1);
            }
            for (int k=Polygon.Num()-1;k>=0;--k)
                if (VertexKey(Polygon[k])==VertexKey(Polygon[(k+1)%Polygon.Num()]))
                    Polygon.RemoveAt(k);
            if (Polygon.Num()<3) return;
            const int32 Index=Cells.AddDefaulted();
            FCell& C=Cells[Index];
            C.Polygon=MoveTemp(Polygon);
            for (int k=0;k<C.Polygon.Num();++k)
            {
                const FVector2D A=C.Polygon[k], B=C.Polygon[(k+1)%C.Polygon.Num()];
                C.Center+=A;
                C.Bounds+=A;
                C.Area+=(A^B)*.5;
                const int32 U=Id(A), V=Id(B);
                const FIntPoint Key(FMath::Min(U,V),FMath::Max(U,V));
                if (const int32* Found=Shared.Find(Key))
                {
                    Bonds[*Found].Second=Index;
                    C.Edges.Add(*Found);
                    continue;
                }
                const int32 Edge=Bonds.AddDefaulted();
                C.Edges.Add(Edge);
                Shared.Add(Key,Edge);
                FBond& E=Bonds[Edge];
                E.A=A; E.B=B; E.First=Index;
                E.Variation=Stream.FRand();
                E.Strength=.80f+.40f*Stream.FRand();
                for (int R:{Sector,(Sector+1)%Rays})
                {
                    if (FMath::Abs((A-Origin)^Directions[R])<1e-6 &&
                        FMath::Abs((B-Origin)^Directions[R])<1e-6)
                    {
                        E.Line=EFractureLine::Ray;
                        E.RayWeight=RayWeight[R];
                    }
                }
                if (SplitA!=SplitB && FMath::Abs((A-SplitA)^(SplitB-SplitA))<1e-6 &&
                    FMath::Abs((B-SplitA)^(SplitB-SplitA))<1e-6)
                    E.Line=EFractureLine::Split;
                for (int Axis=0;Axis<2;++Axis)
                    E.bFrame |= FMath::Abs(A[Axis]-B[Axis])<1e-5 &&
                        FMath::Abs(FMath::Abs(A[Axis])-HalfSize[Axis])<1e-5;
            }
            C.Center/=C.Polygon.Num();
    };
    // Coherent undulations shift several neighbouring arc segments together.
    // Jitter stays smaller than half a ring interval to keep each wedge convex.
    for (double Radius=1.65; ; Radius+=WebSettings.RingSpacing*FMath::Min(18.0,1.9+Radius*.169))
    {
        const double Ripple=Pattern.FRand()*2*UE_DOUBLE_PI;
        const double Amplitude=FMath::Min(4.4,Radius*.081+.19)
            *FMath::Min(WebSettings.RingJitter,1.35f*WebSettings.RingSpacing);
        for (int i=0;i<Rays;++i)
        {
            const double Wave=FMath::Sin(i*6*UE_DOUBLE_PI/Rays+Ripple);
            const double Offset=Amplitude*(Wave*.51+Pattern.FRandRange(-.61f,.61f));
            Outer[i]=Origin+Directions[i]*(Radius+Offset);
        }
        for (int i=0;i<Rays;++i)
        {
            const int j=(i+1)%Rays;
            const auto A=Inner[i], B=Outer[i], C=Outer[j], D=Inner[j];
            const float Chance=Radius<9?0.f:(Radius<44?.24f:.49f);
            if (Pattern.FRand()>=Chance)
                AddCell({A,B,C,D},i,A,A);
            else if (Pattern.FRand()<.5f)
            {
                AddCell({A,B,C},i,A,C);
                AddCell({A,C,D},i,A,C);
            }
            else
            {
                AddCell({A,B,D},i,B,D);
                AddCell({B,C,D},i,B,D);
            }
        }
        if (Radius>(Rays<16?2.45:2.2)*HalfSize.Size()+5) break;
        for (int i=0;i<Rays;++i) Inner[i]=Outer[i];
    }
    AttachedCount=Cells.Num();
}

bool FCell::Contains(FVector2D P) const
{
    if (!Bounds.ExpandBy(1.e-7).IsInsideOrOn(P)) return false;
    for (int k=0;k<Polygon.Num();++k)
        if (((Polygon[(k+1)%Polygon.Num()]-Polygon[k])^(P-Polygon[k])) < -1.e-6)
            return false;
    return true;
}

int32 FSheet::FindCell(FVector2D P) const
{
    if (FMath::Abs(P.X)>HalfSize.X || FMath::Abs(P.Y)>HalfSize.Y) return INDEX_NONE;
    static const bool Linear=FParse::Param(FCommandLine::Get(),TEXT("GlassLinear"));
    if (!Linear && Cells.Num()>=256 && (Grid.Num() || ++Queries>=32))
    {
        if (!Grid.Num()) Grid.SetNum(GridSide*GridSide);
        const auto Bin=[this](FVector2D Pt)
        {
            return FIntPoint(FMath::Clamp(int((Pt.X/HalfSize.X+1.)*GridSide*.5),0,GridSide-1),
                             FMath::Clamp(int((Pt.Y/HalfSize.Y+1.)*GridSide*.5),0,GridSide-1));
        };
        for (;Indexed<Cells.Num();++Indexed)
        {
            const auto& Cell=Cells[Indexed];
            if (!Cell.bAttached) continue;
            const auto Box=Cell.Bounds.ExpandBy(1.e-7);
            const auto Min=Bin(Box.Min),Max=Bin(Box.Max);
            for (int Y=Min.Y;Y<=Max.Y;++Y)
                for (int X=Min.X;X<=Max.X;++X) Grid[Y*GridSide+X].Add(Indexed);
        }
        const auto At=Bin(P);
        for (int i:Grid[At.Y*GridSide+At.X])
            if (Cells[i].bAttached && Cells[i].Contains(P)) return i;
        return INDEX_NONE;
    }
    for (int i=0;i<Cells.Num();++i)
        if (Cells[i].bAttached && Cells[i].Contains(P)) return i;
    return INDEX_NONE;
}

void FSheet::Impact(FVector2D P, float Energy, TArray<int32>& Detached)
{
    static const bool Profile=FParse::Param(FCommandLine::Get(),TEXT("GlassBench"));
    const double Start=Profile?FPlatformTime::Seconds():0;
    if (Energy<=0) return;
    int32 Hit=FindCell(P);
    if (Hit==INDEX_NONE) return;
    const bool bClose=Impacts.ContainsByPredicate([P](FVector2D Prev)
        { return FVector2D::DistSquared(P,Prev)<32.*32.; });
    const float Power=FMath::Clamp(Energy,.25f,3.f);
    const int32 Web=Impacts.Add(P);
    if (Web>0)
    {
        const double Cut=Profile?FPlatformTime::Seconds():0;
        CutWeb(P,Power);
        const double Lookup=Profile?FPlatformTime::Seconds():0;
        Hit=FindCell(P);
        if (Profile) UE_LOG(LogTemp,Display,TEXT("MPCut %.6f %.6f"),1000*(Lookup-Cut),1000*(FPlatformTime::Seconds()-Lookup+Cut-Start));
        check(Hit!=INDEX_NONE);
    }
    const double Fatigue=1.-SupportFraction;
    const double Span=HalfSize.Size();
    // The impact near an existing crack opens a much wider, uneven bite.
    // Once the frame is stressed even the uncracked strips start to come off.
    const bool bSpread=bClose || Fatigue>.37;
    const double Radius=(bSpread?40.+50.*Fatigue:5.)*Power;
    const double Phase=Cells[Hit].Center.X*.11+Cells[Hit].Center.Y*.07;
    for (FBond& E:Bonds)
    {
        const FVector2D Delta=(E.A+E.B)*.5-P;
        const double D=Delta.Size();
        double Reach=Radius;
        if (bSpread)
        {
            const double Angle=FMath::Atan2(Delta.Y,Delta.X);
            Reach*=1.+.21*FMath::Cos(3.*Angle+Phase)+.13*FMath::Sin(7.*Angle-Phase);
        }
        const double Range=FMath::Max(Reach*1.35,(31+E.Variation*27+Fatigue*48)*FMath::Sqrt(Power));
        const double VisibleRange=E.Line==EFractureLine::Ray?
            FMath::Max(Reach,(22.+E.RayWeight*55.+Fatigue*39.)*FMath::Sqrt(Power)):Range;
        if (!Web && D<VisibleRange && !E.bFrame) E.Web=0;
        if (E.Web==Web)
            E.Visibility=FMath::Max(.21f,float(1-.80*D/VisibleRange));
        if (E.bFrame)
        {
            // Shock reaches the entire perimeter, with a larger impulse on the near side.
            const double Nearness=FMath::Clamp(1.-D/(2.*Span),0.,1.);
            E.Strength-=float((.075+.08*Nearness)*Power);
        }
        if (D<Range)
        {
            E.Strength-=.36f*float(1-D/Range);
        }
        if (D<Reach) E.Strength-=2.2f*float(1-D/Reach);
    }
    // At a corner or a pre-existing seam several polygons own the contact.
    // Leaving even one attached would let the same shot hit the hole again.
    for (const FCell& Cell:Cells)
        if (Cell.bAttached && Cell.Contains(P))
            for (int32 Id:Cell.Edges) Bonds[Id].Strength=0;
    if (!bSpread)
    {
        // Break a narrow wedge out of the first rosette instead of a circular plug.
        const auto Direction=(Cells[Hit].Center-P).GetSafeNormal();
        for (const FCell& Cell:Cells)
        {
            const auto Delta=Cell.Center-P;
            if (Delta.SizeSquared()<(185+58*FMath::Cos(Cell.Center.X))*Power && (Delta.GetSafeNormal()|Direction)>.956)
                for (int32 Id:Cell.Edges) Bonds[Id].Strength=0;
        }
    }
    ReleaseUnsupported(Detached);
}

void FSheet::ReleaseUnsupported(TArray<int32>& Detached)
{
    TBitArray<> Supported(false,Cells.Num());
    TArray<int32> Queue;
    auto Visit=[&](int32 Id)
    {
        if (Id!=INDEX_NONE && Cells[Id].bAttached && !Supported[Id])
        {
            Supported[Id]=true;
            Queue.Add(Id);
        }
    };
    // Measure usable support by length and strength, not the number of cells.
    // A few tiny pieces of border cannot hold the whole pane in place.
    double Support=0;
    for (const FBond& E:Bonds)
    {
        if (!E.bFrame || E.Strength<=0 || !Cells[E.First].bAttached) continue;
        Visit(E.First);
        Support+=FVector2D::Distance(E.A,E.B)*FMath::Min(1.f,E.Strength);
    }
    SupportFraction=FMath::Clamp(Support/(4.*(HalfSize.X+HalfSize.Y)),0.,1.);
    for (int i=0;i<Queue.Num();++i)
    {
        const int32 Id=Queue[i];
        for (int32 Edge:Cells[Id].Edges)
        {
            const FBond& E=Bonds[Edge];
            if (E.Strength>0) Visit(E.First==Id?E.Second:E.First);
        }
    }
    double Area=0;
    for (int32 Id:Queue) Area+=Cells[Id].Area;
    RemainingFraction=FMath::Clamp(Area/(4.*HalfSize.X*HalfSize.Y),0.,1.);
    // A remote approximation cannot remove the whole pane before the host does.
    if (bPreservePane && Queue.IsEmpty())
    {
        RemainingFraction=0;
        for (const auto& Cell:Cells)
            if (Cell.bAttached) RemainingFraction+=Cell.Area/(4.*HalfSize.X*HalfSize.Y);
        return;
    }
    if (!bPreservePane && (SupportFraction<WebSettings.MinSupport || RemainingFraction<WebSettings.MinArea))
    {
        // The last rim sheds as actual debris, including formerly anchored cells.
        for (FBond& E:Bonds) if (E.bFrame) E.Strength=0;
        Supported.Init(false,Cells.Num());
        SupportFraction=RemainingFraction=0;
    }
    for (int i=0;i<Cells.Num();++i)
        if (Cells[i].bAttached && !Supported[i])
        {
            Cells[i].bAttached=false;
            --AttachedCount;
            Detached.Add(i);
        }
}

TArray<TArray<int32>> FSheet::GroupDebris(const TArray<int32>& Detached,const FMPGlassShardSettings& Settings) const
{
    TArray<TArray<int32>> Groups;
    TBitArray<> Loose(false,Cells.Num());
    for (int32 Id:Detached) Loose[Id]=true;
    for (int32 Root:Detached)
    {
        if (!Loose[Root]) continue;
        auto& Group=Groups.AddDefaulted_GetRef();
        Group.Add(Root);
        Loose[Root]=false;
        // Keep large unsupported islands in manageable chunks. Near the bullet,
        // the severed bonds naturally produce individual splinters.
        double Area=Cells[Root].Area;
        for (int i=0;i<Group.Num() && Group.Num()<Settings.MaxCells;++i)
        {
            const int32 Id=Group[i];
            for (int32 Edge:Cells[Id].Edges)
            {
                const FBond& E=Bonds[Edge];
                const int32 Other=E.First==Id?E.Second:E.First;
                if (E.Strength<=0 || Other==INDEX_NONE || !Loose[Other]) continue;
                if (E.Line==EFractureLine::Ray && E.RayWeight>.43f) continue;
                if (E.Line==EFractureLine::Split && E.Variation>.23f) continue;
                if (Area+Cells[Other].Area>Settings.MaxArea ||
                    FVector2D::DistSquared(Cells[Root].Center,Cells[Other].Center)>FMath::Square(Settings.GroupRadius)) continue;
                Group.Add(Other);
                Area+=Cells[Other].Area;
                Loose[Other]=false;
                if (Group.Num()>=Settings.MaxCells) break;
            }
        }
    }
    return Groups;
}
}
