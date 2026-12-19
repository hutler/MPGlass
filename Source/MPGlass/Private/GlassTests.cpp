#include "GlassSheet.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "GlassRenderComponent.h"
#include "GlassGroupSubsystem.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMPGlassProfileTest,"MPGlass.Sheet.ProfileLimits",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMPGlassProfileTest::RunTest(const FString& Parameters)
{
    using namespace MPGlass;
    FMPGlassWebSettings W;
    W.FirstRays=-1;
    W.FollowupRays=9999;
    W.RingSpacing=0;
    W.RingRadii={4,2,2,999,-1,8};
    W.Sanitize();
    TestTrue(TEXT("Safe ray counts and step"),W.FirstRays==12 && W.FollowupRays==48 && W.RingSpacing==.5f);
    TestTrue(TEXT("Sorted usable rings"),W.RingRadii==TArray<float>{2,4,8});
    FMPGlassShardSettings S;
    S.MaxCells=0;
    S.KeepOneIn=0;
    S.Sanitize();
    TestTrue(TEXT("Nonzero budgets"),S.MaxCells==1 && S.KeepOneIn==1);
    for (int32 N:{12,28,64})
    for (float Spacing:{.5f,1.f,3.f})
    {
        FSheet Sheet;
        Sheet.WebSettings=W;
        Sheet.WebSettings.FirstRays=N;
        Sheet.WebSettings.RingSpacing=Spacing;
        Sheet.WebSettings.AngleJitter=1.15f;
        Sheet.WebSettings.RingJitter=1.5f;
        Sheet.WebSettings.MinSupport=1;
        Sheet.Generate({-50,97},25);
        double Area=0;
        for (auto& Cell:Sheet.Cells) Area+=Cell.Area;
        TestTrue(TEXT("Extreme web covers entire pane"),FMath::Abs(Area-26400.)<.1);
        TArray<int32> Detached;
        Sheet.Impact({-50,97},1,Detached);
        TestEqual(TEXT("One-hit support preset"),Sheet.AttachedCount,0);
        TestEqual(TEXT("Single-cell shard preset"),Sheet.GroupDebris(Detached,S).Num(),Detached.Num());
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMPAdaptiveGroupTest, "MPGlass.Render.AdaptiveGroups",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMPAdaptiveGroupTest::RunTest(const FString& Parameters)
{
    const int32 Limits[]={2,5,10,10};
    for (int32 Tier=0;Tier<4;++Tier)
    {
        TArray<int32> LOD;
        LOD.Init(Tier,10);
        const auto Parts=MPGlass::Partition(LOD);
        TestEqual(TEXT("Uniform row proxy count"),Parts.Num(),10/Limits[Tier]);
        for (auto N:Parts) TestEqual(TEXT("Uniform row width"),N,Limits[Tier]);
    }
    const int32 Mixed[]={3,3,2,2,1,0,0,2,2,3,3,3,3,3,3,3};
    for (int32 Count=2;Count<=16;++Count)
    {
        int32 Cursor=0;
        for (int32 Width:MPGlass::Partition(MakeArrayView(Mixed,Count)))
        {
            if (!TestTrue(TEXT("Valid range"),Width>0 && Cursor+Width<=Count)) return false;
            for (int32 j=0;j<Width;++j)
                TestTrue(TEXT("Closest member limits width"),Width<=Limits[Mixed[Cursor++]]);
        }
        TestEqual(TEXT("Every pane accounted for once"),Cursor,Count);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMPGlassPackingTest, "MPGlass.Render.PackedSections",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMPGlassPackingTest::RunTest(const FString& Parameters)
{
    FGlassStreams A,B;
    A.V.SetNumZeroed(65533);
    B.V.SetNumZeroed(3);
    B.I={0,1,2};
    A.Append(B);
    TestEqual(TEXT("Merged indices are rebased"),A.I.Last(),65535);
    FGlassStreams Large=A;
    A.Seal();
    TestEqual(TEXT("Compact draw count"),A.IndexCount(),3);
    TestTrue(TEXT("Last valid 16-bit vertex"),A.I.IsEmpty() && A.ShortIndices.Last()==65535);
    Large.Append(B);
    Large.Seal();
    TestTrue(TEXT("Oversized sections keep 32-bit indices"),
        Large.ShortIndices.IsEmpty() && Large.I.Last()==65538);
    TestEqual(TEXT("No lost triangles"),Large.IndexCount(),6);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMPGlassGroupTest, "MPGlass.Render.SharedSections",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMPGlassGroupTest::RunTest(const FString& Parameters)
{
    FGlassStreams S;
    S.PartVertices=65536;
    S.PartIndices=90000;
    TestEqual(TEXT("All source vertices"),S.VertexCount(),65536);
    TestEqual(TEXT("Indices counted independently"),S.IndexCount(),90000);
    TestEqual(TEXT("Last addressable 16-bit vertex"),S.Stride(),2u);
    ++S.PartVertices;
    TestEqual(TEXT("Promote group before index overflow"),S.Stride(),4u);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMPGlassFlightLayoutTest, "MPGlass.Render.FlightAppend",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMPGlassFlightLayoutTest::RunTest(const FString& Parameters)
{
    const FGlassIndexLayout A=FGlassIndexLayout::Make(120,60,384);
    TestTrue(TEXT("Ranges grow on both sides"),A.CanExtend(210,96,384));
    const FGlassIndexLayout B{A.Split,210,96};
    TestEqual(TEXT("New back indices precede the previous back bevels"),B.First()+36,A.First());
    TestEqual(TEXT("Near draw stays contiguous"),B.First()+B.Count(),B.Split+B.Main);
    TestEqual(TEXT("Far draw skips the entire rear bevel"),B.First()+B.Back,B.Split);
    TestFalse(TEXT("Reject front overflow"),A.CanExtend(300,60,384));
    TestFalse(TEXT("Reject rear overflow"),A.CanExtend(120,132,384));
    TestFalse(TEXT("Reset cannot be appended"),A.CanExtend(90,36,384));
    const FGlassIndexLayout Flat=FGlassIndexLayout::Make(15,0,64);
    TestEqual(TEXT("Flat faces start at zero"),Flat.First(),0u);
    TestTrue(TEXT("Flat faces use full capacity"),Flat.CanExtend(63,0,64));
    TestFalse(TEXT("Adding a bevel requires a fresh split"),Flat.CanExtend(18,6,64));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMPGlassSheetTest, "MPGlass.Sheet.CoverageAndDamage",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMPGlassSheetTest::RunTest(const FString& Parameters)
{
    using namespace MPGlass;
    for (const FVector2D P:{FVector2D(0,0), FVector2D(59.99,109), FVector2D(-60,-110), FVector2D(15,-7)})
    {
        FSheet Sheet;
        Sheet.Generate(P,47);
        double Area=0;
        for (const auto& Cell:Sheet.Cells)
        {
            const auto& Poly=Cell.Polygon;
            for (int i=0;i<Poly.Num();++i) Area+=(Poly[i]^Poly[(i+1)%Poly.Num()])*.5;
        }
        TestTrue(TEXT("Entire rectangle covered"), FMath::Abs(Area-120*220)<.02);
        TestTrue(TEXT("All polygons have positive area"),!Sheet.Cells.ContainsByPredicate(
            [](const FCell& C){return C.Area<=0;}));
        TestTrue(TEXT("Diagonal cuts form additional facets"),Sheet.Bonds.ContainsByPredicate(
            [](const FBond& E){return E.Line==EFractureLine::Split && E.Second!=INDEX_NONE;}));
        TestTrue(TEXT("Distinct load-bearing rays"),Sheet.Bonds.ContainsByPredicate(
            [](const FBond& E){return E.Line==EFractureLine::Ray && E.RayWeight>.6f;}));
        TestTrue(TEXT("Facet centroids remain traceable"),!Sheet.Cells.ContainsByPredicate(
            [&Sheet](const FCell& C){return Sheet.FindCell(C.Center)==INDEX_NONE;}));
        TestTrue(TEXT("Every interior edge shared"), !Sheet.Bonds.ContainsByPredicate(
            [](const FBond& E){return E.Second<0 && !E.bFrame;}));
        TArray<int32> Gone;
        Sheet.ReleaseUnsupported(Gone);
        TestTrue(TEXT("No loose glass before impact"),Gone.IsEmpty());
        Sheet.Impact(P,1,Gone);
        TestTrue(TEXT("Local chip"),Gone.Num()>0 && Gone.Num()<Sheet.Cells.Num()/3);
        TestEqual(TEXT("Hole"),Sheet.FindCell(P),INDEX_NONE);
        Gone.Reset();
        Sheet.Impact(P,1,Gone);
        TestTrue(TEXT("Repeated trace through hole"),Gone.IsEmpty());
        const FVector2D Next=P+FVector2D(0,P.Y<0?14:-14);
        Sheet.Impact(Next,1,Gone);
        TestTrue(TEXT("Second impact opens a larger area"),Gone.Num()>1);
        TestEqual(TEXT("First hole persists"),Sheet.FindCell(P),INDEX_NONE);
        for (auto& Edge:Sheet.Bonds) if (Edge.bFrame) Edge.Strength=0;
        Sheet.ReleaseUnsupported(Gone);
        TestTrue(TEXT("Without support all pieces fall"),!Sheet.Cells.ContainsByPredicate(
            [](const FCell& C){return C.bAttached;}));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMPGlassCollapseTest, "MPGlass.Sheet.ProgressiveCollapse",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMPGlassCollapseTest::RunTest(const FString& Parameters)
{
    using namespace MPGlass;
    for (int32 Seed:{30,47,64,553,1057})
    for (FVector2D Start:{FVector2D(0,16.5),FVector2D(-62,105),FVector2D(50,-77)})
    {
        FSheet Sheet;
        Sheet.HalfSize={64,107.5};
        Sheet.Generate(Start,Seed);
        const double Sign=Start.Y>0?-1.:1.;
        TBitArray<> Seen(false,Sheet.Cells.Num());
        int32 Hits=0,Total=0;
        bool Grouped=false;
        while (Sheet.AttachedCount>0 && Hits<9)
        {
            FVector2D Aim=Start;
            if (Hits==1) Aim.Y+=Sign*16;
            if (Hits>1)
            {
                // Aim into the largest surviving patch without modifying any bonds.
                double Best=-1;
                for (const FCell& Cell:Sheet.Cells)
                    if (Cell.bAttached && Cell.Area>Best) { Best=Cell.Area; Aim=Cell.Center; }
            }
            const double Before=Sheet.RemainingFraction;
            TArray<int32> Gone;
            Sheet.Impact(Aim,1,Gone);
            Seen.Add(false,Sheet.Cells.Num()-Seen.Num());
            ++Hits;
            TestTrue(TEXT("Hit reduces area"),Sheet.RemainingFraction<Before);
            if (Hits==1) TestTrue(TEXT("First impact is local"),Sheet.RemainingFraction>.94);
            if (Hits==2) TestTrue(TEXT("Partial pane after second hit"),Sheet.RemainingFraction>0 && Sheet.RemainingFraction<.985);
            for (const auto& Group:Sheet.GroupDebris(Gone))
            {
                Grouped|=Group.Num()>1;
                for (int32 Id:Group)
                {
                    if (Seen[Id]) AddError(TEXT("Cell emitted twice"));
                    Seen[Id]=true;
                    ++Total;
                }
            }
            const double Support=Sheet.SupportFraction;
            Gone.Reset();
            Sheet.Impact(Aim,1,Gone);
            TestTrue(TEXT("Empty space cannot damage frame"),Gone.IsEmpty() && Support==Sheet.SupportFraction);
        }
        TestTrue(TEXT("Collapse releases connected chunks"),Grouped);
        TestEqual(TEXT("No anchored remnants"),Sheet.AttachedCount,0);
        TestEqual(TEXT("All cells turned into debris"),Total,Sheet.Cells.Num());
        TestEqual(TEXT("No visible glass"),Sheet.RemainingFraction,0.);
        TestEqual(TEXT("No support"),Sheet.SupportFraction,0.);
        TestTrue(TEXT("All former cell centers are clear"),!Sheet.Cells.ContainsByPredicate(
            [&Sheet](const FCell& C){return Sheet.FindCell(C.Center)!=INDEX_NONE;}));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMPGlassWebTest, "MPGlass.Sheet.InteractingWebs",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMPGlassWebTest::RunTest(const FString& Parameters)
{
    using namespace MPGlass;
    for (int32 Seed=40;Seed<64;++Seed)
    {
        FSheet Sheet;
        Sheet.HalfSize={64,107.5};
        const FVector2D Shots[]={{32,49.5},{-29,2.5},{22,-52.5},{11,42.5},{-42,-75.5}};
        Sheet.Generate(Shots[0],Seed);
        TMap<int32,TArray<FVector2D>> Fallen;
        for (const FVector2D P:Shots)
        {
            if (Sheet.FindCell(P)==INDEX_NONE) continue;
            TArray<int32> Gone;
            const int32 Web=Sheet.Impacts.Num();
            Sheet.Impact(P,1,Gone);
            TestEqual(TEXT("One web per impact"),Sheet.Impacts.Num(),Web+1);
            if (Web<3)
            {
                for (int32 Source=0;Source<=Web;++Source)
                {
                    int32 Rays=0,Arcs=0;
                    for (const FBond& E:Sheet.Bonds)
                    {
                        if (E.Web!=Source || E.Visibility<=0 || E.Second==INDEX_NONE ||
                            !Sheet.Cells[E.First].bAttached || !Sheet.Cells[E.Second].bAttached) continue;
                        if (E.Line==EFractureLine::Arc) ++Arcs;
                        if (E.Line==EFractureLine::Ray)
                        {
                            ++Rays;
                            if (FMath::Abs((E.A-Shots[Source])^(E.B-E.A))>.001)
                                return TestTrue(TEXT("Each spoke points to its own hit"),false);
                        }
                    }
                    TestTrue(TEXT("Distinct surviving rays and arcs"),Rays>8 && Arcs>8);
                }
            }
            for (const auto& Pair:Fallen)
                if (Sheet.Cells[Pair.Key].Polygon!=Pair.Value) return TestTrue(TEXT("Debris geometry immutable"),false);
            for (int32 Id:Gone) Fallen.Add(Id,Sheet.Cells[Id].Polygon);
            double Area=0;
            for (int32 i=0;i<Sheet.Cells.Num();++i)
            {
                const FCell& C=Sheet.Cells[i];
                Area+=C.Area;
                if (C.Area<=0 || C.Polygon.Num()!=C.Edges.Num()) return TestTrue(TEXT("Valid cell"),false);
                for (int k=0;k<C.Edges.Num();++k)
                {
                    const FBond& E=Sheet.Bonds[C.Edges[k]];
                    if ((E.First!=i && E.Second!=i) || !(E.First==i?E.A:E.B).Equals(C.Polygon[k],.001)
                        || !(E.First==i?E.B:E.A).Equals(C.Polygon[(k+1)%C.Polygon.Num()],.001))
                        return TestTrue(TEXT("Matching directed seam on both sides"),false);
                }
            }
            TestTrue(TEXT("Area conserved by cuts"),FMath::Abs(Area-128.*215.)<.02);
            for (FVector2D Hit:Sheet.Impacts) TestEqual(TEXT("Old holes stay empty"),Sheet.FindCell(Hit),INDEX_NONE);
            Sheet.Impact(P,1,Gone);
            TestEqual(TEXT("Through-shot creates no web"),Sheet.Impacts.Num(),Web+1);
        }
        TestTrue(TEXT("Three centres reached"),Sheet.Impacts.Num()>=3);
        TestTrue(TEXT("New cracks meet old cracks"),Sheet.Junctions>0);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMPGlassGridTest,"MPGlass.Sheet.TraceGrid",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMPGlassGridTest::RunTest(const FString& Parameters)
{
    MPGlass::FSheet S;
    FRandomStream Random(71);
    for (int Seed=1;Seed<=4;++Seed)
    {
        S.Generate({0,0},Seed);
        for (auto Hit : {FVector2D(0,0),FVector2D(-29,46),FVector2D(41,-65)})
        {
            TArray<int32> Gone;
            S.Impact(Hit,1.f,Gone);
            for (int i=0;i<1400;++i)
            {
                const auto P=i<300?S.Bonds[i%S.Bonds.Num()].A:
                    FVector2D(Random.FRandRange(-60,60),Random.FRandRange(-110,110));
                int Expected=INDEX_NONE;
                if (FMath::Abs(P.X)<=60 && FMath::Abs(P.Y)<=110)
                    Expected=S.Cells.IndexOfByPredicate([P](const auto& Cell){return Cell.bAttached && Cell.Contains(P);});
                if (!TestEqual(TEXT("Grid preserves first attached hit"),S.FindCell(P),Expected)) return false;
            }
        }
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMPGlassQueries,"MPGlass.Sheet.RepeatedQueries",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMPGlassQueries::RunTest(const FString& Parameters)
{
    MPGlass::FSheet S;
    S.Generate({0,0},47);
    TArray<int32> Gone;
    S.Impact({0,0},1.f,Gone);
    FRandomStream Random(37);
    TArray<FVector2D> Positions;
    for (int I=0;I<8192;++I) Positions.Emplace(Random.FRandRange(-60,60),Random.FRandRange(-110,110));
    const double Start=FPlatformTime::Seconds();
    int64 Ref=0,Indexed=0;
    for (const auto& P:Positions)
        Ref+=S.Cells.IndexOfByPredicate([P](const auto& C){return C.bAttached && C.Contains(P);});
    const double Mid=FPlatformTime::Seconds();
    for (const auto& P:Positions) Indexed+=S.FindCell(P);
    const double End=FPlatformTime::Seconds();
    UE_LOG(LogTemp,Display,TEXT("MPGrid linear %.4f indexed %.4f"),1000*(Mid-Start),1000*(End-Mid));
    return TestEqual(TEXT("Repeated queries"),Indexed,Ref);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMPGlassBoundaryTest, "MPGlass.Sheet.BoundaryImpacts",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMPGlassBoundaryTest::RunTest(const FString& Parameters)
{
    using namespace MPGlass;
    for (int32 Seed=1;Seed<=32;++Seed)
    {
        FSheet Sheet;
        const FVector2D Start(0,0);
        Sheet.Generate(Start,Seed);
        TArray<int32> Gone;
        Sheet.Impact(Start,1,Gone);
        const FVector2D Corner(60,110);
        Sheet.Impact(Corner,1,Gone);
        TestEqual(TEXT("Second impact exactly on the frame corner"),Sheet.FindCell(Corner),INDEX_NONE);
        FRandomStream Stream(Seed);
        for (int32 i=0;i<8 && Sheet.AttachedCount>0;++i)
        {
            // Hit a shared edge, a hole boundary, or the end of an old seam.
            FVector2D Point=FVector2D::ZeroVector;
            bool Found=false;
            const int32 Offset=Stream.RandHelper(Sheet.Bonds.Num());
            for (int32 k=0;k<Sheet.Bonds.Num();++k)
            {
                const FBond& E=Sheet.Bonds[(Offset+k)%Sheet.Bonds.Num()];
                if (E.Second==INDEX_NONE || E.Web==INDEX_NONE) continue;
                const bool A=Sheet.Cells[E.First].bAttached, B=Sheet.Cells[E.Second].bAttached;
                if ((!A && !B) || (i%2 && A==B)) continue;
                Point=i%3?(E.A+E.B)*.5:E.A;
                Found=true;
                break;
            }
            if (!Found) continue;
            if (Sheet.FindCell(Point)==INDEX_NONE) return TestTrue(TEXT("Live boundary remains traceable"),false);
            Gone.Reset();
            Sheet.Impact(Point,Stream.FRandRange(.25f,1.3f),Gone);
            if (Gone.IsEmpty() || Sheet.FindCell(Point)!=INDEX_NONE)
            {
                AddError(FString::Printf(TEXT("Hit did not open boundary seed %d step %d at %s"),Seed,i,*Point.ToString()));
                return false;
            }
        }
    }
    return true;
}
#endif
