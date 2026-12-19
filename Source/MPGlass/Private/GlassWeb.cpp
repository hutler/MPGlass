#include "GlassSheet.h"

namespace MPGlass
{
// Insert the same vertex on both sides of a seam. A detached piece keeps its
// original polygon and edge, even when the lip of an old hole is cut again.
void FSheet::SplitEdge(int32 Id,FVector2D Point)
{
    FBond Original=Bonds[Id];
    Original.Revision=Impacts.Num();
    if (Original.Second!=INDEX_NONE &&
        (!Cells[Original.First].bAttached || !Cells[Original.Second].bAttached))
    {
        if (!Cells[Original.First].bAttached)
        {
            Swap(Original.First,Original.Second);
            Swap(Original.A,Original.B);
        }
        FCell& Loose=Cells[Original.Second];
        FBond Lip=Original;
        Lip.First=Original.Second;
        Lip.Second=INDEX_NONE;
        Swap(Lip.A,Lip.B);
        Loose.Edges[Loose.Edges.Find(Id)]=Bonds.Add(Lip);
        Original.Second=INDEX_NONE;
    }
    const int32 Tail=Bonds.Add(Original);
    Bonds[Id]=Original;
    Bonds[Id].B=Point;
    Bonds[Tail].A=Point;
    for (int32 Side:{Original.First,Original.Second})
    {
        if (Side==INDEX_NONE) continue;
        FCell& C=Cells[Side];
        C.Revision=Impacts.Num();
        const int32 K=C.Edges.Find(Id);
        const bool bForward=Side==Original.First;
        C.Polygon.Insert(Point,K+1);
        C.Edges[K]=bForward?Id:Tail;
        C.Edges.Insert(bForward?Tail:Id,K+1);
    }
}

// Cut convex polygons between boundary crossings. Propagating the inserted
// vertices to neighbours preserves the support graph without a global remesh.
void FSheet::CutSegment(FVector2D A,FVector2D B,FBond Seam,bool bFirst,TArray<int32>& Candidates)
{
    constexpr double Eps=1.e-6;
    const double Length=(B-A).Size();
    if (Length<.02) return;
    const FVector2D Axis=(B-A)/Length;
    const FBox2D Box=FBox2D(A.ComponentMin(B),A.ComponentMax(B)).ExpandBy(Eps);
    const int32 Limit=Candidates.Num();
    const float InitialStrength=Seam.Strength;
    for (int32 Index=0;Index<Limit && Cells.Num()<32768;++Index)
    {
        const int32 Id=Candidates[Index];
        const FCell& C=Cells[Id];
        if (!Box.Intersect(C.Bounds)) continue;
        FVector2D Points[2];
        int32 Edges[2]={INDEX_NONE,INDEX_NONE};
        int32 Count=0;
        bool Plus=false,Minus=false;
        for (int32 k=0;k<C.Polygon.Num() && Count<=2;++k)
        {
            const FVector2D X=C.Polygon[k], Y=C.Polygon[(k+1)%C.Polygon.Num()];
            const double U=Axis^(X-A), V=Axis^(Y-A);
            Plus|=U>Eps;
            Minus|=U<-Eps;
            if (FMath::Abs(U)<=Eps)
            {
                if (Count<2) Points[Count]=X;
                ++Count;
            }
            else if ((U>Eps && V<-Eps) || (U<-Eps && V>Eps))
            {
                if (Count<2)
                {
                    Points[Count]=X+(Y-X)*(U/(U-V));
                    Edges[Count]=C.Edges[k];
                }
                ++Count;
            }
        }
        if (!Plus || !Minus || Count!=2) continue;
        double U=Axis|(Points[0]-A), V=Axis|(Points[1]-A);
        if (V<U) { Swap(U,V); Swap(Points[0],Points[1]); Swap(Edges[0],Edges[1]); }
        // Only the first ray can start inside a face. Its short back extension
        // is a support seam, hidden after inserting the impact vertex.
        if (V<=Eps || U>=Length-Eps || (!bFirst && U<-Eps) || V-U<.0001) continue;
        if (V>Length+.001 && U>Length*.82) continue;
        Seam.Strength=InitialStrength;
        for (int k=0;k<2;++k)
        {
            if (Edges[k]==INDEX_NONE) continue;
            FBond& Old=Bonds[Edges[k]];
            if (Old.Web!=INDEX_NONE && Old.Web!=Seam.Web && Old.Second!=INDEX_NONE &&
                Cells[Old.First].bAttached && Cells[Old.Second].bAttached)
            {
                ++Junctions;
                Old.Strength-=.24f;
                Old.Visibility=FMath::Min(1.f,Old.Visibility+.18f);
                Seam.Strength=FMath::Min(Seam.Strength,.72f);
            }
            SplitEdge(Edges[k],Points[k]);
        }
        const int32 NewId=Cells.Num();
        Seam.First=Id;
        Seam.Second=NewId;
        Seam.A=Points[0];
        Seam.B=Points[1];
        const int32 Cut=Bonds.Add(Seam);
        auto Slice=[&](int32 Begin,int32 End,int32 Owner)
        {
            FCell Out;
            Out.Revision=Impacts.Num();
            for (int32 k=Begin;;k=(k+1)%C.Polygon.Num())
            {
                const auto X=C.Polygon[k];
                Out.Polygon.Add(X);
                Out.Center+=X;
                Out.Bounds+=X;
                const int32 Edge=k==End?Cut:C.Edges[k];
                Out.Edges.Add(Edge);
                if (k==End) break;
                FBond& E=Bonds[Edge];
                (E.First==Id?E.First:E.Second)=Owner;
                Out.Area+=((X-C.Polygon[Begin])^(C.Polygon[(k+1)%C.Polygon.Num()]-C.Polygon[Begin]))*.5;
            }
            Out.Center/=Out.Polygon.Num();
            return Out;
        };
        const int32 Start=C.Polygon.Find(Points[0]), Stop=C.Polygon.Find(Points[1]);
        FCell Left=Slice(Stop,Start,Id);
        FCell Right=Slice(Start,Stop,NewId);
        Cells[Id]=MoveTemp(Left);
        Cells.Add(MoveTemp(Right));
        Candidates.Add(NewId);
        ++AttachedCount;
        if (bFirst && U<-Eps)
        {
            SplitEdge(Cut,A);
            Bonds[Cut].Web=INDEX_NONE;
            Bonds[Cut].RayWeight=0;
        }
    }
}

void FSheet::CutWeb(FVector2D P,float Power)
{
    const int32 Web=Impacts.Num()-1;
    FRandomStream Stream(PatternSeed^(uint32(Web)*0x9E3779B9u));
    struct FBarrier { FVector2D A, Delta; };
    TArray<FBarrier> Barriers;
    for (const FBond& E:Bonds)
    {
        const bool First=Cells[E.First].bAttached;
        const bool Second=E.Second!=INDEX_NONE && Cells[E.Second].bAttached;
        if (!First && !Second) continue;
        const bool bBoundary=First!=Second;
        if (bBoundary || (E.Line==EFractureLine::Ray && E.Visibility>.24f && E.RayWeight>.43f)
            || (E.Line==EFractureLine::Arc && E.Visibility>.52f && E.Variation>.55f))
            Barriers.Add({E.A,E.B-E.A});
    }
    // Snapshot barriers before splitting. New spokes of this web don't
    // intercept one another, even though each cut changes the live topology.
    auto Clip=[&](FVector2D A,FVector2D D,double Length)
    {
        for (const auto& Wall:Barriers)
        {
            const double Den=D^Wall.Delta;
            if (FMath::Abs(Den)<1.e-10) continue;
            const double T=((Wall.A-A)^Wall.Delta)/Den;
            if (T<=1.e-5 || T>=Length) continue;
            const double S=((Wall.A-A)^D)/Den;
            if (S<-.000001 || S>1.000001) continue;
            Length=T;
        }
        return Length;
    };
    if (Cells.Num()>=32768) return;
    const int32 Rays=WebSettings.FollowupRays;
    TArray<FVector2D,TInlineAllocator<48>> Dir;
    TArray<double,TInlineAllocator<48>> Reach,R;
    Dir.SetNum(Rays);
    Reach.SetNum(Rays);
    R.SetNum(Rays);
    const double Phase=Stream.FRand()*2*UE_DOUBLE_PI;
    const double Scale=FMath::Sqrt(Power);
    // Collect once for the spokes and once per ring. Both children of every
    // cut remain candidates until the next pass, in stable cell order.
    TArray<int32> Candidates;
    Candidates.Reserve(AttachedCount+256);
    auto Collect=[&](double Radius)
    {
        const FBox2D Region=FBox2D(P,P).ExpandBy(Radius+1.e-5);
        Candidates.Reset();
        for (int32 Id=0;Id<Cells.Num();++Id)
            if (Cells[Id].bAttached && Region.Intersect(Cells[Id].Bounds)) Candidates.Add(Id);
    };
    Collect(80.*Scale);
    FBond Seam;
    Seam.Web=Web;
    Seam.Line=EFractureLine::Ray;
    for (int i=0;i<Rays;++i)
    {
        const double Angle=Phase+(i+Stream.FRandRange(-.36f,.36f)*WebSettings.AngleJitter)*2*UE_DOUBLE_PI/Rays;
        Dir[i]={FMath::Cos(Angle),FMath::Sin(Angle)};
        Seam.Variation=Stream.FRand();
        Seam.RayWeight=Stream.FRandRange(.11f,.55f)+(i%3==0?.46f:0.f);
        Seam.Strength=Stream.FRandRange(.72f,1.08f);
        Reach[i]=Clip(P,Dir[i],(22.+55.*Seam.RayWeight)*Scale);
        CutSegment(P,P+Dir[i]*Reach[i],Seam,i==0,Candidates);
    }
    Seam.Line=EFractureLine::Arc;
    Seam.RayWeight=0;
    for (double Radius:WebSettings.RingRadii)
    {
        const double Jitter=.11*WebSettings.RingJitter;
        for (int i=0;i<Rays;++i)
            R[i]=Radius*Scale*(1.+(Stream.FRandRange(.89f,1.11f)-1.)*WebSettings.RingJitter);
        Collect((1.01+Jitter)*Radius*Scale);
        for (int i=0;i<Rays;++i)
        {
            const int j=(i+1)%Rays;
            if (R[i]>=Reach[i] || R[j]>=Reach[j]) continue;
            const FVector2D A=P+Dir[i]*R[i], B=P+Dir[j]*R[j];
            if (Clip(A,B-A,1.)<.99999) continue;
            Seam.Variation=Stream.FRand();
            Seam.Strength=Stream.FRandRange(.76f,1.15f);
            CutSegment(A,B,Seam,false,Candidates);
        }
    }
}
}
